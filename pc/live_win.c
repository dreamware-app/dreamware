/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "live.h"

#ifdef _WIN32
#include <windows.h>
#include <xinput.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------ scrittore */

/* Anello davanti alla pipe: il produttore (ciclo dello stream) accoda senza
 * bloccare, il thread scrittore svuota con WriteFile, che può bloccarsi se
 * ffplay è indietro (finestra trascinata, menu di sistema...). */
struct dw_writer {
	HANDLE pipe;
	HANDLE thread;
	CRITICAL_SECTION cs;
	CONDITION_VARIABLE cv;
	uint8_t *buf;
	size_t cap, head, len; /* dati in [head, head+len) modulo cap */
	bool stop, broken;
};

static DWORD WINAPI writer_thread(LPVOID arg)
{
	struct dw_writer *w = (struct dw_writer *)arg;
	EnterCriticalSection(&w->cs);
	for (;;) {
		while (w->len == 0 && !w->stop)
			SleepConditionVariableCS(&w->cv, &w->cs, INFINITE);
		if (w->len == 0)
			break; /* fermato e svuotato */
		size_t chunk = w->len < w->cap - w->head ? w->len : w->cap - w->head;
		const uint8_t *p = w->buf + w->head;
		LeaveCriticalSection(&w->cs);
		/* il produttore scrive solo oltre head+len: questa zona resta ferma */
		DWORD wrote = 0;
		BOOL ok = WriteFile(w->pipe, p, (DWORD)chunk, &wrote, NULL);
		EnterCriticalSection(&w->cs);
		if (!ok || wrote == 0) {
			w->broken = true;
			w->len = 0;
			break;
		}
		w->head = (w->head + wrote) % w->cap;
		w->len -= wrote;
	}
	LeaveCriticalSection(&w->cs);
	return 0;
}

static struct dw_writer *writer_new(HANDLE pipe, size_t cap)
{
	struct dw_writer *w = (struct dw_writer *)calloc(1, sizeof(*w));
	if (!w)
		return NULL;
	w->buf = (uint8_t *)malloc(cap);
	if (!w->buf) {
		free(w);
		return NULL;
	}
	w->pipe = pipe;
	w->cap = cap;
	InitializeCriticalSection(&w->cs);
	InitializeConditionVariable(&w->cv);
	w->thread = CreateThread(NULL, 0, writer_thread, w, 0, NULL);
	if (!w->thread) {
		DeleteCriticalSection(&w->cs);
		free(w->buf);
		free(w);
		return NULL;
	}
	return w;
}

/* Ferma il thread dopo aver svuotato l'anello (al massimo wait_ms), chiude la
 * pipe e libera. */
static void writer_free(struct dw_writer *w, unsigned wait_ms)
{
	if (!w)
		return;
	EnterCriticalSection(&w->cs);
	w->stop = true;
	WakeConditionVariable(&w->cv);
	LeaveCriticalSection(&w->cs);
	if (WaitForSingleObject(w->thread, wait_ms) == WAIT_TIMEOUT) {
		/* WriteFile bloccata su un processo fermo: la si annulla */
		CancelSynchronousIo(w->thread);
		if (WaitForSingleObject(w->thread, 500) == WAIT_TIMEOUT)
			TerminateThread(w->thread, 0);
	}
	CloseHandle(w->thread);
	CloseHandle(w->pipe);
	DeleteCriticalSection(&w->cs);
	free(w->buf);
	free(w);
}

static void ring_copy(struct dw_writer *w, size_t at, const void *src, size_t n)
{
	size_t first = n < w->cap - at ? n : w->cap - at;
	memcpy(w->buf + at, src, first);
	memcpy(w->buf, (const uint8_t *)src + first, n - first);
}

bool dw_child_write(dw_child *c, const void *a, size_t na, const void *b, size_t nb)
{
	struct dw_writer *w = c->w;
	if (!w)
		return false;
	if (!b)
		nb = 0;
	EnterCriticalSection(&w->cs);
	bool ok = !w->broken && !w->stop && na + nb <= w->cap - w->len;
	if (ok) {
		size_t tail = (w->head + w->len) % w->cap;
		ring_copy(w, tail, a, na);
		if (nb)
			ring_copy(w, (tail + na) % w->cap, b, nb);
		w->len += na + nb;
		WakeConditionVariable(&w->cv);
	}
	LeaveCriticalSection(&w->cs);
	return ok;
}

size_t dw_child_queued(const dw_child *c)
{
	struct dw_writer *w = c->w;
	if (!w)
		return 0;
	EnterCriticalSection(&w->cs);
	size_t n = w->len;
	LeaveCriticalSection(&w->cs);
	return n;
}

bool dw_child_broken(const dw_child *c)
{
	struct dw_writer *w = c->w;
	if (!w)
		return true;
	EnterCriticalSection(&w->cs);
	bool b = w->broken;
	LeaveCriticalSection(&w->cs);
	return b;
}

/* ------------------------------------------------------------ processi */

/* Un job con KILL_ON_JOB_CLOSE: se dwcli esce (anche male) i ffplay si chiudono. */
static HANDLE kids_job(void)
{
	static HANDLE job;
	static bool tried;
	if (!tried) {
		tried = true;
		job = CreateJobObjectA(NULL, NULL);
		if (job) {
			JOBOBJECT_EXTENDED_LIMIT_INFORMATION li;
			memset(&li, 0, sizeof(li));
			li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
			if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof(li))) {
				CloseHandle(job);
				job = NULL;
			}
		}
	}
	return job;
}

bool dw_child_spawn(dw_child *c, const char *cmdline, unsigned pipe_size, size_t ring_size, const char *log_path)
{
	memset(c, 0, sizeof(*c));
	SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
	HANDLE rd, wr;
	if (!CreatePipe(&rd, &wr, &sa, pipe_size))
		return false;
	/* il figlio eredita solo il lato di lettura (e gli standard output/error):
	 * va avviato prima di aprire i socket, che su Windows sono ereditabili */
	SetHandleInformation(wr, HANDLE_FLAG_INHERIT, 0);
	HANDLE log = INVALID_HANDLE_VALUE;
	if (log_path)
		log = CreateFileA(log_path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS,
		                  FILE_ATTRIBUTE_NORMAL, NULL);
	STARTUPINFOA si;
	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdInput = rd;
	si.hStdOutput = log != INVALID_HANDLE_VALUE ? log : GetStdHandle(STD_OUTPUT_HANDLE);
	si.hStdError = log != INVALID_HANDLE_VALUE ? log : GetStdHandle(STD_ERROR_HANDLE);
	PROCESS_INFORMATION pi;
	char cmd[1024];
	strncpy(cmd, cmdline, sizeof(cmd) - 1);
	cmd[sizeof(cmd) - 1] = '\0';
	/* sospeso finché non è nel job */
	BOOL ok = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &si, &pi);
	if (log != INVALID_HANDLE_VALUE)
		CloseHandle(log); /* il figlio ha la sua copia */
	CloseHandle(rd);
	if (!ok) {
		CloseHandle(wr);
		return false;
	}
	HANDLE job = kids_job();
	if (job)
		AssignProcessToJobObject(job, pi.hProcess); /* se fallisce si va avanti senza */
	ResumeThread(pi.hThread);
	CloseHandle(pi.hThread);
	c->proc = pi.hProcess;
	c->pid = pi.dwProcessId;
	c->started = true;
	c->w = writer_new(wr, ring_size);
	if (!c->w) {
		CloseHandle(wr);
		dw_child_close(c, 0);
		return false;
	}
	return true;
}

bool dw_child_alive(const dw_child *c)
{
	return c->started && WaitForSingleObject((HANDLE)c->proc, 0) == WAIT_TIMEOUT;
}

void dw_child_close(dw_child *c, unsigned wait_ms)
{
	writer_free(c->w, wait_ms);
	if (c->proc) {
		if (WaitForSingleObject((HANDLE)c->proc, wait_ms) == WAIT_TIMEOUT)
			TerminateProcess((HANDLE)c->proc, 0);
		CloseHandle((HANDLE)c->proc);
	}
	memset(c, 0, sizeof(*c));
}

/* ------------------------------------------------------------ fuoco e tastiera */

/* Processi le cui finestre contano come "nostre" (i ffplay e i processi del job,
 * che coprono anche un ffplay avviato tramite uno shim), per il fuoco e per
 * l'intercettazione dei tasti. */
#define MAX_KIDS 8
static volatile LONG kid_pids[MAX_KIDS];

enum { FG_OTHER, FG_CONSOLE, FG_PLAYER };

/* FG_CONSOLE: questo processo o la sua console classica; FG_PLAYER: un ffplay. */
static int foreground_kind(void)
{
	HWND w = GetForegroundWindow();
	if (!w)
		return FG_OTHER;
	DWORD pid = 0;
	GetWindowThreadProcessId(w, &pid);
	for (int i = 0; i < MAX_KIDS; i++)
		if (kid_pids[i] && pid == (DWORD)kid_pids[i])
			return FG_PLAYER;
	if (pid == GetCurrentProcessId() || w == GetConsoleWindow())
		return FG_CONSOLE;
	return FG_OTHER;
}

/* Intercettazione della tastiera. ffplay usa per sé molti tasti (Esc e Q
 * chiudono la finestra, Spazio e P mettono in pausa, S avanza di un frame e
 * mette in pausa, F va a schermo intero, le frecce cercano di saltare) e li
 * riconosce anche con Ctrl o Alt premuti: con la finestra del video in primo
 * piano un hook di basso livello glieli toglie e ne tiene lo stato qui. */
static volatile LONG key_down[256];   /* tasti tolti al sistema e premuti */
static volatile LONG key_passed[256]; /* l'ultima pressione è passata al sistema */
static volatile LONG quit_key;        /* Ctrl+C nella finestra del video */
static volatile LONG hook_ok;
static volatile LONG prev_focus;
static HANDLE hook_thread;
static DWORD hook_thread_id;

static bool captured_key(DWORD vk)
{
	if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
		return true;
	switch (vk) {
	case VK_ESCAPE: case VK_SPACE: case VK_RETURN: case VK_BACK: case VK_TAB:
	case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT:
	case VK_HOME: case VK_END: case VK_MULTIPLY: case VK_DIVIDE: case VK_ADD: case VK_SUBTRACT:
	case VK_OEM_2: case VK_F10:
		return true;
	default:
		return false;
	}
}

static bool sys_down(int vk)
{
	return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

/* La decisione si prende alla pressione (anche quelle ripetute dalla tastiera)
 * e il rilascio la segue: un tasto passato al sistema si rilascia nel sistema,
 * uno tolto si rilascia qui. Solo i tasti tolti valgono per il controller: le
 * scorciatoie lasciate al sistema (Ctrl+C, Alt+Tab, Win+...) non premono niente
 * sulla PS5. */
static LRESULT CALLBACK kb_proc(int code, WPARAM wp, LPARAM lp)
{
	if (code == HC_ACTION) {
		const KBDLLHOOKSTRUCT *k = (const KBDLLHOOKSTRUCT *)lp;
		bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
		DWORD vk = k->vkCode & 0xff;
		if (!down) {
			InterlockedExchange(&key_down[vk], 0);
			if (!key_passed[vk]) {
				InterlockedExchange(&key_passed[vk], 1);
				return 1;
			}
			return CallNextHookEx(NULL, code, wp, lp);
		}
		bool take = false, controller = false;
		int kind = captured_key(vk) ? foreground_kind() : FG_OTHER;
		if (kind != FG_OTHER) {
			/* Ctrl, Alt e Win dallo stato del sistema: non vengono mai tolti */
			bool alt = (k->flags & LLKHF_ALTDOWN) != 0;
			bool ctrl = sys_down(VK_CONTROL);
			bool win = sys_down(VK_LWIN) || sys_down(VK_RWIN);
			bool pass = win;
			if (kind == FG_CONSOLE) /* Ctrl+C, Alt+Tab; Esc chiude una selezione */
				pass = pass || alt || ctrl || vk == VK_ESCAPE;
			else /* finestra di ffplay: passano solo Alt+Tab, Alt+Esc e Ctrl+Esc */
				pass = pass || (alt && (vk == VK_TAB || vk == VK_ESCAPE)) || (ctrl && vk == VK_ESCAPE);
			take = !pass;
			/* con Ctrl o Alt il tasto si toglie a ffplay ma non è un tasto del
			 * controller; Ctrl+C nella finestra del video chiede l'uscita */
			controller = take && !ctrl && !alt;
			if (take && ctrl && vk == 'C')
				InterlockedExchange(&quit_key, 1);
		}
		InterlockedExchange(&key_passed[vk], take ? 0 : 1);
		InterlockedExchange(&key_down[vk], controller ? 1 : 0);
		if (take)
			return 1;
	}
	return CallNextHookEx(NULL, code, wp, lp);
}

static DWORD WINAPI kb_thread(LPVOID arg)
{
	HANDLE ready = (HANDLE)arg;
	MSG m;
	PeekMessageW(&m, NULL, WM_USER, WM_USER, PM_NOREMOVE); /* crea la coda dei messaggi */
	HHOOK h = SetWindowsHookExW(WH_KEYBOARD_LL, kb_proc, GetModuleHandleW(NULL), 0);
	InterlockedExchange(&hook_ok, h ? 1 : 0);
	SetEvent(ready);
	if (!h)
		return 1;
	/* un hook di basso livello richiede che il thread elabori i messaggi */
	while (GetMessageW(&m, NULL, 0, 0) > 0) {
		TranslateMessage(&m);
		DispatchMessageW(&m);
	}
	UnhookWindowsHookEx(h);
	InterlockedExchange(&hook_ok, 0);
	return 0;
}

bool dw_live_start(void)
{
	if (hook_thread)
		return hook_ok != 0;
	for (int i = 0; i < 256; i++) { /* un rilascio di un tasto premuto prima passa */
		InterlockedExchange(&key_passed[i], 1);
		InterlockedExchange(&key_down[i], 0);
	}
	InterlockedExchange(&quit_key, 0);
	HANDLE ready = CreateEventW(NULL, TRUE, FALSE, NULL);
	if (!ready)
		return false;
	hook_thread = CreateThread(NULL, 0, kb_thread, ready, 0, &hook_thread_id);
	if (hook_thread) {
		/* priorità alta: il sistema scavalca un hook che risponde in ritardo */
		SetThreadPriority(hook_thread, THREAD_PRIORITY_TIME_CRITICAL);
		WaitForSingleObject(ready, 2000);
	}
	CloseHandle(ready);
	return hook_ok != 0;
}

void dw_live_stop(void)
{
	if (!hook_thread)
		return;
	PostThreadMessageW(hook_thread_id, WM_QUIT, 0, 0);
	if (WaitForSingleObject(hook_thread, 1000) == WAIT_TIMEOUT)
		TerminateThread(hook_thread, 0);
	CloseHandle(hook_thread);
	hook_thread = NULL;
	hook_thread_id = 0;
	for (int i = 0; i < 256; i++)
		InterlockedExchange(&key_down[i], 0);
}

/* pid dei figli diretti più quelli del job (aggiornati ogni 250 ms) */
static void update_kid_pids(const dw_child *kids, int n)
{
	static DWORD last_tick;
	static bool have;
	DWORD now = GetTickCount();
	if (have && now - last_tick < 250)
		return;
	have = true;
	last_tick = now;
	LONG pids[MAX_KIDS];
	int m = 0;
	for (int i = 0; i < n && m < MAX_KIDS; i++)
		if (kids[i].started)
			pids[m++] = (LONG)kids[i].pid;
	HANDLE job = kids_job();
	if (job) {
		struct {
			JOBOBJECT_BASIC_PROCESS_ID_LIST h;
			ULONG_PTR more[MAX_KIDS];
		} list;
		memset(&list, 0, sizeof(list));
		if (QueryInformationJobObject(job, JobObjectBasicProcessIdList, &list, sizeof(list), NULL) ||
		    GetLastError() == ERROR_MORE_DATA) {
			for (DWORD i = 0; i < list.h.NumberOfProcessIdsInList && i <= MAX_KIDS && m < MAX_KIDS; i++) {
				LONG pid = (LONG)list.h.ProcessIdList[i];
				bool dup = false;
				for (int j = 0; j < m; j++)
					dup = dup || pids[j] == pid;
				if (!dup)
					pids[m++] = pid;
			}
		}
	}
	for (int i = 0; i < MAX_KIDS; i++)
		InterlockedExchange(&kid_pids[i], i < m ? pids[i] : 0);
}

void dw_live_resync(void)
{
	InterlockedExchange(&prev_focus, 0);
}

bool dw_live_focus(const dw_child *kids, int n)
{
	update_kid_pids(kids, n);
	bool focus = foreground_kind() != FG_OTHER;
	if (focus && !prev_focus) {
		/* Il fuoco torna: un rilascio avvenuto altrove senza passare dall'hook
		 * (Win+L, Ctrl+Alt+Canc, finestra UAC: desktop protetto) lascerebbe il
		 * tasto premuto. Si azzerano quelli che per il sistema sono rilasciati.
		 * Un tasto tolto a ffplay risulta sempre rilasciato per il sistema: chi
		 * lo tiene durante il cambio di finestra lo deve ripremere (o arriva la
		 * ripetizione automatica). */
		for (int vk = 0; vk < 256; vk++)
			if (key_down[vk] && !sys_down(vk))
				InterlockedExchange(&key_down[vk], 0);
	}
	InterlockedExchange(&prev_focus, focus ? 1 : 0);
	return focus;
}

static bool key(int vk)
{
	if (hook_ok)
		return key_down[vk & 0xff] != 0; /* tasti tolti a ffplay: stato dall'hook */
	return sys_down(vk);
}

static int16_t axis(bool neg, bool pos)
{
	return (int16_t)((pos ? 32767 : 0) - (neg ? 32767 : 0));
}

/* stick XInput -> DualShock (y verso il basso), con zona morta radiale */
static void pad_stick(SHORT x, SHORT y, int deadzone, int16_t *ox, int16_t *oy)
{
	/* a 64 bit: nell'angolo (-32768, -32768) la somma supera 2^31 */
	int64_t mag2 = (int64_t)x * x + (int64_t)y * y;
	if (mag2 < (int64_t)deadzone * deadzone)
		return;
	*ox = x;
	*oy = (int16_t)(y == -32768 ? 32767 : -y);
}

/* Controller XInput collegati: XInputGetState su uno slot vuoto è lento, quindi
 * gli slot si ricontrollano solo ogni 2 secondi. */
static int pad_slot = -1;
static DWORD pad_scan_tick = 0;

static void read_pad(dw_controller_state *s)
{
	DWORD now = GetTickCount();
	XINPUT_STATE xs;
	if (pad_slot < 0) {
		if (now - pad_scan_tick < 2000 && pad_scan_tick != 0)
			return;
		pad_scan_tick = now;
		for (DWORD i = 0; i < XUSER_MAX_COUNT && pad_slot < 0; i++)
			if (XInputGetState(i, &xs) == ERROR_SUCCESS)
				pad_slot = (int)i;
		if (pad_slot < 0)
			return;
	}
	if (XInputGetState((DWORD)pad_slot, &xs) != ERROR_SUCCESS) {
		pad_slot = -1;
		return;
	}
	static const struct {
		WORD x;
		uint32_t b;
	} map[] = {
		{XINPUT_GAMEPAD_A, DW_BTN_CROSS},           {XINPUT_GAMEPAD_B, DW_BTN_CIRCLE},
		{XINPUT_GAMEPAD_X, DW_BTN_SQUARE},          {XINPUT_GAMEPAD_Y, DW_BTN_TRIANGLE},
		{XINPUT_GAMEPAD_DPAD_LEFT, DW_BTN_LEFT},    {XINPUT_GAMEPAD_DPAD_RIGHT, DW_BTN_RIGHT},
		{XINPUT_GAMEPAD_DPAD_UP, DW_BTN_UP},        {XINPUT_GAMEPAD_DPAD_DOWN, DW_BTN_DOWN},
		{XINPUT_GAMEPAD_LEFT_SHOULDER, DW_BTN_L1},  {XINPUT_GAMEPAD_RIGHT_SHOULDER, DW_BTN_R1},
		{XINPUT_GAMEPAD_LEFT_THUMB, DW_BTN_L3},     {XINPUT_GAMEPAD_RIGHT_THUMB, DW_BTN_R3},
		{XINPUT_GAMEPAD_START, DW_BTN_OPTIONS},     {XINPUT_GAMEPAD_BACK, DW_BTN_SHARE},
	};
	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
		if (xs.Gamepad.wButtons & map[i].x)
			s->buttons |= map[i].b;
	if (xs.Gamepad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD && xs.Gamepad.bLeftTrigger > s->l2)
		s->l2 = xs.Gamepad.bLeftTrigger;
	if (xs.Gamepad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD && xs.Gamepad.bRightTrigger > s->r2)
		s->r2 = xs.Gamepad.bRightTrigger;
	pad_stick(xs.Gamepad.sThumbLX, xs.Gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE, &s->lx, &s->ly);
	pad_stick(xs.Gamepad.sThumbRX, xs.Gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE, &s->rx, &s->ry);
}

bool dw_live_read_input(dw_controller_state *s, bool keyboard)
{
	dw_controller_idle(s);
	if (quit_key)
		return false; /* Ctrl+C nella finestra del video */
	if (!keyboard)
		return true; /* finestra non in primo piano: controller a riposo */
	if (key(VK_F10))
		return false;
	static const struct {
		int vk;
		uint32_t b;
	} map[] = {
		{VK_RETURN, DW_BTN_CROSS}, {VK_SPACE, DW_BTN_CROSS}, {VK_BACK, DW_BTN_CIRCLE},  {'R', DW_BTN_SQUARE},
		{'F', DW_BTN_TRIANGLE},    {VK_LEFT, DW_BTN_LEFT},   {VK_RIGHT, DW_BTN_RIGHT},  {VK_UP, DW_BTN_UP},
		{VK_DOWN, DW_BTN_DOWN},    {'Q', DW_BTN_L1},         {'E', DW_BTN_R1},          {'G', DW_BTN_L3},
		{'H', DW_BTN_R3},          {'O', DW_BTN_OPTIONS},    {'Y', DW_BTN_SHARE},       {'T', DW_BTN_TOUCHPAD},
		{'P', DW_BTN_PS},
	};
	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
		if (key(map[i].vk))
			s->buttons |= map[i].b;
	if (key('Z'))
		s->l2 = 255;
	if (key('C'))
		s->r2 = 255;
	s->lx = axis(key('A'), key('D'));
	s->ly = axis(key('W'), key('S'));
	s->rx = axis(key('J'), key('L'));
	s->ry = axis(key('I'), key('K'));
	read_pad(s); /* il controller si somma alla tastiera */
	return true;
}

/* ------------------------------------------------------------ uscita e console */

static volatile LONG quit_flag, quit_count, loop_active;
static HANDLE quit_done_event;

static BOOL WINAPI on_console_ctrl(DWORD type)
{
	bool brk = type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT;
	/* fuori dal ciclo (connessione, avvio dello stream: chiamate bloccanti) o al
	 * secondo Ctrl+C: uscita immediata come di consueto, il job chiude i ffplay */
	if (!loop_active || (brk && InterlockedIncrement(&quit_count) > 1)) {
		dw_live_console_restore();
		return FALSE;
	}
	InterlockedExchange(&quit_flag, 1);
	if (!brk && quit_done_event) {
		/* chiusura della finestra, disconnessione, spegnimento: al ritorno il
		 * sistema termina il processo, quindi si aspetta la chiusura pulita
		 * (DISCONNECT) entro il margine che il sistema concede */
		WaitForSingleObject(quit_done_event, 4000);
	}
	return TRUE;
}

void dw_live_install_quit_handler(void)
{
	if (!quit_done_event)
		quit_done_event = CreateEventW(NULL, TRUE, FALSE, NULL);
	SetConsoleCtrlHandler(on_console_ctrl, TRUE);
}

void dw_live_set_loop_active(bool active)
{
	InterlockedExchange(&loop_active, active ? 1 : 0);
}

bool dw_live_quit_requested(void)
{
	return quit_flag != 0;
}

void dw_live_quit_done(void)
{
	if (quit_done_event)
		SetEvent(quit_done_event);
}

static DWORD saved_out_mode, saved_in_mode;
static volatile LONG saved_out, saved_in;

void dw_live_console_init(void)
{
	HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE), in = GetStdHandle(STD_INPUT_HANDLE);
	DWORD mode = 0;
	if (GetConsoleMode(out, &mode)) {
		saved_out_mode = mode;
		InterlockedExchange(&saved_out, 1);
		SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
	}
	if (GetConsoleMode(in, &mode)) {
		/* una selezione rapida col mouse bloccherebbe le scritture sulla console */
		saved_in_mode = mode;
		InterlockedExchange(&saved_in, 1);
		SetConsoleMode(in, (mode | ENABLE_EXTENDED_FLAGS) & ~(DWORD)ENABLE_QUICK_EDIT_MODE);
	}
}

void dw_live_console_restore(void)
{
	if (InterlockedExchange(&saved_in, 0))
		SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), saved_in_mode);
	if (InterlockedExchange(&saved_out, 0))
		SetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), saved_out_mode);
}

/* ---- stampa da un thread a parte */
static struct {
	CRITICAL_SECTION cs;
	CONDITION_VARIABLE cv;
	HANDLE thread;
	char status[384];
	bool status_dirty;
	char logs[16384];
	size_t log_len;
	unsigned dropped;
	bool stop;
} pr;

static DWORD WINAPI printer_thread(LPVOID arg)
{
	(void)arg;
	static char logs[sizeof(pr.logs)], status[sizeof(pr.status)];
	EnterCriticalSection(&pr.cs);
	for (;;) {
		while (!pr.status_dirty && pr.log_len == 0 && !pr.stop)
			SleepConditionVariableCS(&pr.cv, &pr.cs, INFINITE);
		size_t ln = pr.log_len;
		memcpy(logs, pr.logs, ln);
		pr.log_len = 0;
		unsigned dropped = pr.dropped;
		pr.dropped = 0;
		bool show = pr.status_dirty || ln > 0 || dropped > 0;
		memcpy(status, pr.status, sizeof(status));
		pr.status_dirty = false;
		bool stop = pr.stop;
		LeaveCriticalSection(&pr.cs);
		/* le scritture possono bloccarsi (selezione nella console): qui non
		 * fermano lo stream */
		if (ln) {
			fputs("\r\x1b[K", stdout);
			fwrite(logs, 1, ln, stdout);
		}
		if (dropped)
			printf("\r\x1b[K(%u righe di log perse)\n", dropped);
		if (show && status[0]) {
			int width = dw_live_console_width() - 1;
			if (width < (int)sizeof(status) - 1)
				status[width] = '\0';
			printf("\r%s\x1b[K", status);
		}
		fflush(stdout);
		EnterCriticalSection(&pr.cs);
		if (stop && pr.log_len == 0 && !pr.status_dirty)
			break;
	}
	LeaveCriticalSection(&pr.cs);
	return 0;
}

void dw_live_print_start(void)
{
	if (pr.thread)
		return;
	InitializeCriticalSection(&pr.cs);
	InitializeConditionVariable(&pr.cv);
	pr.status[0] = '\0';
	pr.status_dirty = false;
	pr.log_len = 0;
	pr.dropped = 0;
	pr.stop = false;
	pr.thread = CreateThread(NULL, 0, printer_thread, NULL, 0, NULL);
	if (!pr.thread)
		DeleteCriticalSection(&pr.cs);
}

void dw_live_print_status(const char *line)
{
	if (!pr.thread)
		return;
	EnterCriticalSection(&pr.cs);
	if (strncmp(pr.status, line, sizeof(pr.status) - 1) != 0) {
		strncpy(pr.status, line, sizeof(pr.status) - 1);
		pr.status[sizeof(pr.status) - 1] = '\0';
		pr.status_dirty = true;
		WakeConditionVariable(&pr.cv);
	}
	LeaveCriticalSection(&pr.cs);
}

void dw_live_print_log(const char *line)
{
	if (!pr.thread) {
		fprintf(stderr, "%s\n", line);
		return;
	}
	size_t n = strlen(line);
	EnterCriticalSection(&pr.cs);
	if (pr.log_len + n + 1 <= sizeof(pr.logs)) {
		memcpy(pr.logs + pr.log_len, line, n);
		pr.logs[pr.log_len + n] = '\n';
		pr.log_len += n + 1;
	} else {
		pr.dropped++;
	}
	WakeConditionVariable(&pr.cv);
	LeaveCriticalSection(&pr.cs);
}

void dw_live_print_stop(void)
{
	if (!pr.thread)
		return;
	EnterCriticalSection(&pr.cs);
	pr.stop = true;
	WakeConditionVariable(&pr.cv);
	LeaveCriticalSection(&pr.cs);
	if (WaitForSingleObject(pr.thread, 2000) == WAIT_TIMEOUT)
		TerminateThread(pr.thread, 0); /* console bloccata: si rinuncia alle ultime righe */
	CloseHandle(pr.thread);
	pr.thread = NULL;
	DeleteCriticalSection(&pr.cs);
	printf("\n");
}

int dw_live_console_width(void)
{
	CONSOLE_SCREEN_BUFFER_INFO info;
	if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
		int w = info.srWindow.Right - info.srWindow.Left + 1;
		if (w >= 20)
			return w;
	}
	return 80;
}

#else /* !_WIN32 */

bool dw_child_spawn(dw_child *c, const char *cmdline, unsigned pipe_size, size_t ring_size, const char *log_path)
{
	(void)c;
	(void)cmdline;
	(void)pipe_size;
	(void)ring_size;
	(void)log_path;
	return false;
}
bool dw_child_write(dw_child *c, const void *a, size_t na, const void *b, size_t nb)
{
	(void)c; (void)a; (void)na; (void)b; (void)nb;
	return false;
}
size_t dw_child_queued(const dw_child *c) { (void)c; return 0; }
bool dw_child_broken(const dw_child *c) { (void)c; return true; }
bool dw_child_alive(const dw_child *c) { (void)c; return false; }
void dw_child_close(dw_child *c, unsigned wait_ms) { (void)c; (void)wait_ms; }
bool dw_live_focus(const dw_child *kids, int n) { (void)kids; (void)n; return false; }
bool dw_live_start(void) { return false; }
void dw_live_stop(void) {}
bool dw_live_read_input(dw_controller_state *s, bool keyboard)
{
	(void)keyboard;
	dw_controller_idle(s);
	return true;
}
void dw_live_resync(void) {}
void dw_live_install_quit_handler(void) {}
void dw_live_set_loop_active(bool active) { (void)active; }
bool dw_live_quit_requested(void) { return false; }
void dw_live_quit_done(void) {}
void dw_live_console_init(void) {}
void dw_live_console_restore(void) {}
int dw_live_console_width(void) { return 80; }
void dw_live_print_start(void) {}
void dw_live_print_status(const char *line) { printf("\r%s\x1b[K", line); fflush(stdout); }
void dw_live_print_log(const char *line) { fprintf(stderr, "%s\n", line); }
void dw_live_print_stop(void) { printf("\n"); }
#endif

const char *dw_live_help(void)
{
	return "Comandi (con la finestra del video in primo piano):\n"
	       "  WASD  stick sinistro        IJKL   stick destro\n"
	       "  frecce croce direzionale    Invio/Spazio  X (croce)\n"
	       "  Backspace  cerchio          R  quadrato        F  triangolo\n"
	       "  Q/E  L1/R1                  Z/C  L2/R2         G/H  L3/R3\n"
	       "  O  Options    Y  Share      T  touchpad        P  tasto PS\n"
	       "  F10 o Ctrl+C esci (anche nel terminale, o chiudendo la finestra; Esc non fa nulla)\n"
	       "  Un controller del PC (XInput, es. Xbox) funziona insieme alla tastiera.\n";
}
