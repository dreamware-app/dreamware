/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "input_vita.h"

#include "dw/log.h"
#include "dwps.h" /* bit del tasto PS aggiunti dal plugin kernel dwps */
#include "dw/net.h" /* dw_time_ms */

#include <psp2/ctrl.h>
#include <psp2/touch.h>

#include <stdio.h>
#include <string.h>

#define EXIT_COMBO (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER | SCE_CTRL_START | SCE_CTRL_SELECT)
#define PS_COMBO (SCE_CTRL_START | SCE_CTRL_SELECT)
#define DEADZONE 10 /* su 128: le levette della Vita non tornano mai esattamente al centro */
#define CLICK_MIN_MS 60 /* clic del touchpad tenuto almeno così: un tocco brevissimo la console non lo vede */
/* Start/Select (Options, Share, PS) partono dopo questa attesa: chi preme
 * L+R+Start+Select per uscire non manda alla console tasti di menu. Un tocco
 * più breve parte comunque al rilascio, tenuto MENU_MIN_MS. */
#define MENU_DELAY_MS 120
#define MENU_MIN_MS 60
/* Gesti di Start+Select (client). Un "episodio" va dal primo dei due tasti
 * premuto al rilascio di entrambi; se dentro l'episodio si sono visti tutti e
 * due è una pressione della combinazione, anche se le dita li toccano e li
 * lasciano in momenti un po' diversi (o uno dei due perde il contatto un attimo).
 * Due pressioni con meno di DOUBLE_MS fra il rilascio della prima e l'inizio
 * della seconda = menu di Dreamware; tenuta oltre HOLD_MS = PS tenuto (almeno
 * TAP_MS); una sola = PS breve per TAP_MS, quando la finestra è scaduta. Con i
 * gesti Options/Share da soli aspettano GESTURE_MENU_DELAY_MS: è il tempo
 * concesso al secondo dito per arrivare (con le dita dell'utente il secondo
 * tasto è arrivato al massimo 66 ms dopo il primo; un tocco più breve parte al
 * rilascio). Con il tasto PS vero (plugin dwps) il PS va alla console così com'è
 * e Start+Select sono di Dreamware: insieme e rilasciati = menu, tenuti
 * BACK_HOLD_MS = fine della partita. */
#define DOUBLE_MS 260
#define HOLD_MS 320
#define TAP_MS 100
#define GESTURE_MENU_DELAY_MS 100
#define BACK_HOLD_MS 1000
#define BOTH_GAP_MS 40 /* Start+Select: uno stacco più breve (contatto che balla) non azzera il secondo */
#define MAX_CONTACTS SCE_TOUCH_MAX_REPORT
#define MAX_INJECT 8

/* ruolo di un dito sullo schermo, deciso dove si appoggia e tenuto finché non
 * si solleva (scivolando in un'altra zona non cambia tasto) */
enum { ROLE_TOUCHPAD, ROLE_L3, ROLE_R3, ROLE_NONE /* dito già giù alla chiusura di un menu: ignorato */ };

typedef struct {
	int min_x, min_y, max_x, max_y;
} panel;

static struct {
	panel front, back;
	dw_touch_tracker tracker;
	struct {
		uint8_t id, role;
	} roles[MAX_CONTACTS];
	unsigned nroles;
	/* clic in corso: dita da tenere ferme se si sollevano prima del minimo */
	bool clicking;
	uint64_t click_t0;
	dw_touch_contact held[MAX_CONTACTS];
	unsigned nheld;
	/* episodio di Start/Select: dal primo premuto al rilascio di entrambi */
	bool ep_active;
	uint64_t ep_t0;
	unsigned ep_seen;
	/* tasto di menu breve, mandato al rilascio */
	uint64_t menu_tail_until;
	uint32_t menu_tail;
	/* tasto di menu mandato adesso e da quando (0 = niente in questo episodio) */
	uint32_t menu_on;
	uint64_t menu_on_t;
	/* ultimo campione letto bene (se una lettura fallisce si riusa) */
	SceCtrlData last_pad;
	bool have_pad;
	/* gesti di Start+Select */
	bool gestures, ps_down, ps_swallow, ps_holding, tap_pending, menu_event;
	uint64_t ps_t0, ps_release_t, tap_until;
	/* per i log: ultimi Start/Select letti e ultimo PS mandato */
	unsigned last_menu_raw;
	uint32_t last_menu_out;
	/* tasti tenuti alla chiusura di un menu: ignorati finché non si rilasciano */
	unsigned ignore;
	/* tasto PS vero (plugin dwps): PS diretto, Start+Select = menu o fine partita */
	bool ps_real, back_event, back_fired;
	uint64_t both_t0, both_last; /* Start e Select giù insieme: da quando, ultima volta */
	/* tasti simulati dal PC (prove): attivi da t0 a t1 */
	struct {
		unsigned buttons;
		uint64_t t0, t1;
	} inject[MAX_INJECT];
	/* pannello posteriore: le dita viste alla lettura prima e la zona in cui si sono
	 * posate (0 nessuna, 1 L1, 2 R1); back_started: prima lettura fatta (le dita già
	 * appoggiate all'inizio o alla chiusura del menu non contano) */
	struct {
		uint8_t id, zone;
	} back_fingers[MAX_CONTACTS];
	unsigned nback;
	bool back_started;
} in;

static panel panel_info(SceUInt32 port, int def_min_y, int def_max_y)
{
	panel p = {0, def_min_y, 1919, def_max_y};
	SceTouchPanelInfo info;
	memset(&info, 0, sizeof(info));
	if (sceTouchGetPanelInfo(port, &info) >= 0 && info.maxAaX > info.minAaX && info.maxAaY > info.minAaY) {
		p.min_x = info.minAaX;
		p.min_y = info.minAaY;
		p.max_x = info.maxAaX;
		p.max_y = info.maxAaY;
	}
	return p;
}

void dwi_init(void)
{
	bool gestures = in.gestures, ps_real = in.ps_real;
	__typeof__(in.inject) inject; /* le prove dal PC in coda restano */
	memcpy(inject, in.inject, sizeof(inject));
	memset(&in, 0, sizeof(in));
	in.gestures = gestures;
	in.ps_real = ps_real;
	memcpy(in.inject, inject, sizeof(inject));
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
	sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
	sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
	in.front = panel_info(SCE_TOUCH_PORT_FRONT, 0, 1087);
	in.back = panel_info(SCE_TOUCH_PORT_BACK, 108, 889);
	dw_touch_tracker_init(&in.tracker);
	DW_LOGI("input: schermo %d..%d x %d..%d, retro %d..%d x %d..%d", in.front.min_x, in.front.max_x, in.front.min_y,
	        in.front.max_y, in.back.min_x, in.back.max_x, in.back.min_y, in.back.max_y);
}

/* levetta 0..255 (centro 128) -> -32768..32767, con zona morta */
static int16_t stick(unsigned char raw)
{
	int v = (int)raw - 128;
	if (v > -DEADZONE && v < DEADZONE)
		return 0;
	long s = (long)v * 32767 / 127;
	if (s > 32767)
		s = 32767;
	if (s < -32768)
		s = -32768;
	return (int16_t)s;
}

bool dwi_exit_combo(void)
{
	SceCtrlData pad;
	if (sceCtrlPeekBufferPositive(0, &pad, 1) < 0)
		return false;
	return (pad.buttons & EXIT_COMBO) == EXIT_COMBO;
}

static int mid_x(const panel *p)
{
	return (p->min_x + p->max_x + 1) / 2;
}

static int mid_y(const panel *p)
{
	return (p->min_y + p->max_y + 1) / 2;
}

/* valore in [lo, hi] -> 0..out_max, limitato */
static uint16_t scale(int v, int lo, int hi, int out_max)
{
	if (hi <= lo)
		return 0;
	long r = (long)(v - lo) * out_max / (hi - lo);
	if (r < 0)
		r = 0;
	if (r > out_max)
		r = out_max;
	return (uint16_t)r;
}

/* Ruolo di un contatto dello schermo: quello che aveva già, oppure dalla zona
 * in cui si appoggia. Metà alta: touchpad; metà bassa: R3 a sinistra e L3 a
 * destra (invertiti: R3 col pollice sinistro mentre si usa lo stick destro). */
static unsigned role_of(const SceTouchReport *r)
{
	for (unsigned i = 0; i < in.nroles; i++)
		if (in.roles[i].id == r->id)
			return in.roles[i].role;
	if (r->y < mid_y(&in.front))
		return ROLE_TOUCHPAD;
	return r->x < mid_x(&in.front) ? ROLE_R3 : ROLE_L3;
}

/* schermo: touchpad (con la posizione del dito) nella metà alta, L3/R3 in basso */
static void read_front(dw_controller_state *s)
{
	SceTouchData t;
	dw_touch_contact c[MAX_CONTACTS]; /* tutti: il terzo dito lo scarta il tracker, che tiene quelli già appoggiati */
	unsigned nc = 0, nseen = 0;
	uint8_t seen_id[MAX_CONTACTS], seen_role[MAX_CONTACTS];
	if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &t, 1) > 0) {
		for (unsigned i = 0; i < t.reportNum && i < SCE_TOUCH_MAX_REPORT; i++) {
			const SceTouchReport *r = &t.report[i];
			unsigned role = role_of(r);
			seen_id[nseen] = r->id;
			seen_role[nseen] = (uint8_t)role;
			nseen++;
			if (role == ROLE_NONE) {
				/* resta ignorato finché non si solleva */
			} else if (role == ROLE_L3) {
				s->buttons |= DW_BTN_L3;
			} else if (role == ROLE_R3) {
				s->buttons |= DW_BTN_R3;
			} else {
				/* la metà alta dello schermo è tutto il touchpad */
				c[nc].src = r->id;
				c[nc].x = scale(r->x, in.front.min_x, in.front.max_x, DW_TOUCHPAD_W - 1);
				c[nc].y = scale(r->y, in.front.min_y, mid_y(&in.front) - 1, DW_TOUCHPAD_H - 1);
				nc++;
			}
		}
	}
	/* si ricordano i ruoli dei soli contatti ancora presenti */
	in.nroles = nseen;
	for (unsigned i = 0; i < nseen; i++) {
		in.roles[i].id = seen_id[i];
		in.roles[i].role = seen_role[i];
	}

	/* Toccare il touchpad è premerlo (clic), con il dito nella sua posizione:
	 * così la console distingue il lato sinistro dal destro. Il clic dura
	 * almeno CLICK_MIN_MS: se il dito si solleva prima, resta fermo dov'era. */
	uint64_t now = dw_time_ms();
	if (nc > 0) {
		if (!in.clicking) {
			in.clicking = true;
			in.click_t0 = now;
		}
		memcpy(in.held, c, nc * sizeof(c[0]));
		in.nheld = nc;
	} else if (in.clicking && now - in.click_t0 < CLICK_MIN_MS) {
		memcpy(c, in.held, in.nheld * sizeof(c[0]));
		nc = in.nheld;
	} else {
		in.clicking = false;
		in.nheld = 0;
	}
	dw_touch_tracker_update(&in.tracker, c, nc, s);
	if (nc > 0)
		s->buttons |= DW_BTN_TOUCHPAD;
}

/* Mappa del pannello posteriore (per ridisegnare le zone L1/R1 sui dati): in
 * partita, a ogni lettura, quali celle di una griglia BACK_GX x BACK_GY hanno un
 * dito, dove le dita si posano e quanto restano attivi L1 e R1. Fuori da `in`:
 * dwi_init (alla chiusura del menu) non la azzera; la azzera dwi_back_map_reset. */
#define BACK_GX 12
#define BACK_GY 6
static struct {
	uint32_t samples;                 /* letture del pannello in partita */
	uint32_t cell[BACK_GY][BACK_GX];  /* letture con un dito nella cella */
	uint32_t down[BACK_GY][BACK_GX];  /* dita che si posano nella cella */
	uint32_t l1, r1;                  /* letture con L1 / R1 attivi (zone attuali) */
	uint8_t ids[MAX_CONTACTS];
	unsigned nids;
} g_back;

static void back_cell(const SceTouchReport *r, int *cx, int *cy)
{
	int x = (r->x - in.back.min_x) * BACK_GX / (in.back.max_x - in.back.min_x + 1);
	int y = (r->y - in.back.min_y) * BACK_GY / (in.back.max_y - in.back.min_y + 1);
	*cx = x < 0 ? 0 : x >= BACK_GX ? BACK_GX - 1 : x;
	*cy = y < 0 ? 0 : y >= BACK_GY ? BACK_GY - 1 : y;
}

static bool g_swap_lr; /* fuori da in: dwi_init non lo azzera */

void dwi_set_swap_lr(bool swap)
{
	g_swap_lr = swap;
}

/* Zone del pannello posteriore, in millesimi (x0, y0, x1, y1; vista dal davanti, y 0 =
 * bordo alto). Di serie decise con l'utente il 2026-12-08 sui dati: le dita appoggiate
 * in partita stanno ai lati a metà altezza e in basso; le pressioni comode volute in
 * alto, un po' dentro dagli angoli (L1 17-27%, R1 80-85%). Uguali per tutti e
 * simmetriche; il pannello non misura la pressione (forza 0). L'utente le può spostare. */
static int g_zone[2][4] = {{DWI_ZONE_L_DEFAULT}, {DWI_ZONE_R_DEFAULT}}; /* fuori da in */

void dwi_set_back_zones(const int left[4], const int right[4])
{
	memcpy(g_zone[0], left, sizeof(g_zone[0]));
	memcpy(g_zone[1], right, sizeof(g_zone[1]));
}

static int back_zone_at(const SceTouchReport *r)
{
	int w = in.back.max_x - in.back.min_x, h = in.back.max_y - in.back.min_y;
	if (w <= 0 || h <= 0)
		return 0;
	int px = (r->x - in.back.min_x) * 1000 / w, py = (r->y - in.back.min_y) * 1000 / h;
	for (int z = 0; z < 2; z++)
		if (px >= g_zone[z][0] && px < g_zone[z][2] && py >= g_zone[z][1] && py < g_zone[z][3])
			return z + 1;
	return 0;
}

/* Pannello posteriore: L1 e R1 solo per un dito che si POSA dentro la loro zona; resta
 * premuto finché non si solleva, anche se scivola un po'. Un dito appoggiato altrove
 * che ci scivola dentro non fa niente (contro i tocchi per sbaglio). */
static void read_back(dw_controller_state *s)
{
	SceTouchData t;
	if (sceTouchPeek(SCE_TOUCH_PORT_BACK, &t, 1) <= 0)
		return;
	g_back.samples++;
	bool seen[BACK_GY][BACK_GX] = {{false}};
	uint8_t ids[MAX_CONTACTS];
	unsigned nids = 0;
	bool zl = false, zr = false; /* zona sinistra / destra attiva */
	__typeof__(in.back_fingers) fingers;
	unsigned nf = 0;
	for (unsigned i = 0; i < t.reportNum && i < SCE_TOUCH_MAX_REPORT; i++) {
		const SceTouchReport *r = &t.report[i];
		int cx, cy;
		back_cell(r, &cx, &cy);
		seen[cy][cx] = true;
		bool known = false;
		for (unsigned j = 0; j < g_back.nids; j++)
			known = known || g_back.ids[j] == r->id;
		if (!known)
			g_back.down[cy][cx]++; /* dito appena posato */
		if (nids < MAX_CONTACTS)
			ids[nids++] = r->id;
		/* zona: quella in cui il dito si è posato (dito nuovo: dove si trova adesso) */
		int zone = -1;
		for (unsigned j = 0; j < in.nback && zone < 0; j++)
			if (in.back_fingers[j].id == r->id)
				zone = in.back_fingers[j].zone;
		if (zone < 0)
			zone = in.back_started ? back_zone_at(r) : 0; /* già appoggiato all'inizio: niente */
		if (nf < MAX_CONTACTS) {
			fingers[nf].id = r->id;
			fingers[nf].zone = (uint8_t)zone;
			nf++;
		}
		zl = zl || zone == 1;
		zr = zr || zone == 2;
	}
	if (zl) { /* di serie L1, con i tasti scambiati L2 */
		if (g_swap_lr)
			s->l2 = 255;
		else
			s->buttons |= DW_BTN_L1;
	}
	if (zr) {
		if (g_swap_lr)
			s->r2 = 255;
		else
			s->buttons |= DW_BTN_R1;
	}
	memcpy(in.back_fingers, fingers, nf * sizeof(fingers[0]));
	in.nback = nf;
	in.back_started = true;
	for (int y = 0; y < BACK_GY; y++)
		for (int x = 0; x < BACK_GX; x++)
			g_back.cell[y][x] += seen[y][x];
	memcpy(g_back.ids, ids, nids);
	g_back.nids = nids;
	if (zl)
		g_back.l1++; /* zona sinistra attiva (L1, o L2 con i tasti scambiati) */
	if (zr)
		g_back.r1++;
}

#if DW_STRUMENTI
void dwi_back_map_reset(void)
{
	memset(&g_back, 0, sizeof(g_back));
}

/* A fine partita: la mappa nel registro (in % del tempo, vista dal davanti come
 * le zone L1/R1, in alto il bordo superiore) e sommata a quella delle partite di
 * prima in path (contatori grezzi, per decidere le zone su più partite). */
void dwi_back_map_save(const char *path)
{
	if (g_back.samples == 0)
		return;
	uint32_t total = g_back.samples;
	struct {
		uint32_t samples, cell[BACK_GY][BACK_GX], down[BACK_GY][BACK_GX], l1, r1;
	} acc;
	memset(&acc, 0, sizeof(acc));
	FILE *f = fopen(path, "rb");
	if (f) {
		if (fread(&acc, sizeof(acc), 1, f) != 1)
			memset(&acc, 0, sizeof(acc));
		fclose(f);
	}
	acc.samples += total;
	acc.l1 += g_back.l1;
	acc.r1 += g_back.r1;
	for (int y = 0; y < BACK_GY; y++)
		for (int x = 0; x < BACK_GX; x++) {
			acc.cell[y][x] += g_back.cell[y][x];
			acc.down[y][x] += g_back.down[y][x];
		}
	f = fopen(path, "wb");
	if (f) {
		fwrite(&acc, sizeof(acc), 1, f);
		fclose(f);
	}
	DW_LOGI("retro: mappa delle dita in questa partita (%% del tempo con un dito nella zona; 12 x 6, vista dal "
	        "davanti, in alto il bordo superiore)");
	for (int y = 0; y < BACK_GY; y++) {
		char row[BACK_GX * 4 + 1];
		size_t n = 0;
		for (int x = 0; x < BACK_GX; x++)
			n += (size_t)snprintf(row + n, sizeof(row) - n, "%4u", (unsigned)(100ull * g_back.cell[y][x] / total));
		DW_LOGI("retro: %s", row);
	}
	DW_LOGI("retro: dita posate per zona (numero di appoggi)");
	for (int y = 0; y < BACK_GY; y++) {
		char row[BACK_GX * 5 + 1];
		size_t n = 0;
		for (int x = 0; x < BACK_GX; x++)
			n += (size_t)snprintf(row + n, sizeof(row) - n, "%5u", (unsigned)g_back.down[y][x]);
		DW_LOGI("retro: %s", row);
	}
	DW_LOGI("retro: zona sinistra attiva il %u%% del tempo, destra il %u%%; totale di %u "
	        "letture in %s",
	        (unsigned)(100ull * g_back.l1 / total), (unsigned)(100ull * g_back.r1 / total), (unsigned)acc.samples, path);
}
#endif

/* Start, Select o entrambi -> Options, Share o PS (con i gesti il PS lo decide ps_gesture) */
static uint32_t menu_map(unsigned m)
{
	if ((m & PS_COMBO) == PS_COMBO)
		return in.gestures ? 0 : DW_BTN_PS;
	return (m & SCE_CTRL_START) ? DW_BTN_OPTIONS : (m & SCE_CTRL_SELECT) ? DW_BTN_SHARE : 0;
}

static unsigned menu_delay(void)
{
	return in.gestures ? GESTURE_MENU_DELAY_MS : MENU_DELAY_MS;
}

/* aggiorna l'episodio di Start/Select; true se è finito in questo campione */
static bool track_episode(unsigned m, uint64_t now)
{
	if (m) {
		if (!in.ep_active) {
			in.ep_active = true;
			in.ep_t0 = now;
			in.ep_seen = 0;
		}
		in.ep_seen |= m;
		return false;
	}
	bool ended = in.ep_active;
	in.ep_active = false;
	return ended;
}

/* Start, Select o entrambi -> Options, Share o PS. Visti insieme almeno una
 * volta nell'episodio: fino al rilascio di entrambi vale solo la combinazione
 * (le dita non lasciano mai i due tasti nello stesso istante: senza questo, nei
 * ms fra i due rilasci partirebbe Share o Options da solo). Alla console il
 * tasto arriva sempre per almeno MENU_MIN_MS, contati da quando parte: un
 * tocco rilasciato poco dopo l'attesa darebbe un impulso troppo corto o nullo. */
static uint32_t menu_buttons(unsigned m, uint64_t now, bool ended)
{
	uint32_t out = 0;
	if (m) {
		in.menu_tail_until = 0;
		if (now - in.ep_t0 >= menu_delay())
			out = menu_map(in.ep_seen == PS_COMBO ? PS_COMBO : m);
		if (out && !in.menu_on_t)
			in.menu_on_t = now;
		in.menu_on = out; /* 0 se nel frattempo è diventata la combinazione */
	} else {
		if (ended) {
			if (!in.menu_on_t) {
				/* tocco breve, ancora niente alla console: parte adesso */
				in.menu_tail = menu_map(in.ep_seen);
				in.menu_tail_until = now + MENU_MIN_MS;
			} else if (in.menu_on && now < in.menu_on_t + MENU_MIN_MS) {
				/* partito da poco: dura fino a MENU_MIN_MS */
				in.menu_tail = in.menu_on;
				in.menu_tail_until = in.menu_on_t + MENU_MIN_MS;
			}
			in.menu_on = 0;
			in.menu_on_t = 0;
		}
		if (now < in.menu_tail_until)
			out = in.menu_tail;
	}
	return out;
}

/* Gesti del tasto PS fatto con Start+Select (senza plugin dwps): breve, tenuto
 * o doppio. combo = premuti insieme adesso, active/t0 = episodio in corso e suo
 * inizio, ended = appena rilasciati. */
static uint32_t ps_gesture(uint64_t now, bool combo, bool active, uint64_t t0, bool ended)
{
	const char *src = "Start+Select";
	if (combo && !in.ps_down) { /* pressione: i due tasti visti insieme */
		in.ps_down = true;
		if (in.tap_pending && (int64_t)(t0 - in.ps_release_t) < DOUBLE_MS) {
			in.tap_pending = false;
			in.menu_event = true; /* doppia: menu di Dreamware, alla console niente */
			in.ps_swallow = true;
			DW_LOGI("input: %s due volte -> menu di Dreamware", src);
		} else {
			in.ps_swallow = false;
			in.ps_t0 = now;
		}
	}
	if (ended && in.ps_down) { /* rilascio: tutti e due su */
		if (!in.ps_swallow && !in.ps_holding) {
			in.tap_pending = true; /* breve: si aspetta un'eventuale seconda pressione */
			in.ps_release_t = now;
		}
		in.ps_down = false;
		in.ps_holding = false;
		in.ps_swallow = false;
	}
	if (in.ps_down && !in.ps_swallow && !in.ps_holding && now - in.ps_t0 >= HOLD_MS) {
		in.ps_holding = true;         /* tenuto: PS premuto finché non si rilascia */
		in.tap_until = now + TAP_MS;  /* e almeno TAP_MS, anche se si rilascia subito */
		DW_LOGI("input: %s tenuto -> PS tenuto", src);
	}
	if (in.tap_pending && now - in.ps_release_t >= DOUBLE_MS) {
		/* finestra scaduta: PS breve, a meno che una seconda pressione sia
		 * cominciata in tempo e aspetti ancora l'altro dito */
		bool waiting = active && (int64_t)(t0 - in.ps_release_t) < DOUBLE_MS &&
		               now - t0 < menu_delay();
		if (!waiting) {
			in.tap_pending = false;
			in.tap_until = now + TAP_MS;
			DW_LOGI("input: %s premuto una volta -> PS", src);
		}
	}
	return in.ps_holding || now < in.tap_until ? DW_BTN_PS : 0;
}

#if DW_STRUMENTI
void dwi_inject(unsigned vita_buttons, unsigned delay_ms, unsigned hold_ms)
{
	uint64_t now = dw_time_ms();
	for (int i = 0; i < MAX_INJECT; i++)
		if (now >= in.inject[i].t1) { /* libero */
			in.inject[i].buttons = vita_buttons;
			in.inject[i].t0 = now + delay_ms;
			in.inject[i].t1 = now + delay_ms + hold_ms;
			return;
		}
	DW_LOGW("input: troppi tasti simulati in coda");
}
#endif

void dwi_ignore_held(unsigned vita_buttons)
{
	in.ignore = vita_buttons;
}

void dwi_ignore_touch_held(void)
{
	SceTouchData t;
	in.nroles = 0;
	if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &t, 1) <= 0)
		return;
	for (unsigned i = 0; i < t.reportNum && i < SCE_TOUCH_MAX_REPORT && in.nroles < MAX_CONTACTS; i++) {
		in.roles[in.nroles].id = t.report[i].id;
		in.roles[in.nroles].role = ROLE_NONE;
		in.nroles++;
	}
}

unsigned dwi_peek_buttons(void)
{
	SceCtrlData pad;
	unsigned b = sceCtrlPeekBufferPositive(0, &pad, 1) >= 0 ? pad.buttons : 0;
	uint64_t now = dw_time_ms();
	for (int i = 0; i < MAX_INJECT; i++)
		if (now >= in.inject[i].t0 && now < in.inject[i].t1)
			b |= in.inject[i].buttons;
	return b;
}

void dwi_set_ps_button(bool real)
{
	in.ps_real = real;
}

bool dwi_take_back_event(void)
{
	bool e = in.back_event;
	in.back_event = false;
	return e;
}

void dwi_set_gestures(bool on)
{
	in.gestures = on;
}

bool dwi_take_menu_event(void)
{
	bool e = in.menu_event;
	in.menu_event = false;
	return e;
}

bool dwi_read(dw_controller_state *s)
{
	dw_controller_idle(s);
	SceCtrlData pad;
	if (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0) {
		in.last_pad = pad;
		in.have_pad = true;
	} else if (in.have_pad) {
		pad = in.last_pad; /* lettura persa: restano i tasti di prima (niente rilasci finti) */
	} else {
		memset(&pad, 0, sizeof(pad));
		pad.lx = pad.ly = pad.rx = pad.ry = 128;
	}
	unsigned b = pad.buttons;
	uint64_t now = dw_time_ms();
	for (int i = 0; i < MAX_INJECT; i++)
		if (now >= in.inject[i].t0 && now < in.inject[i].t1)
			b |= in.inject[i].buttons;
	in.ignore &= b; /* un tasto ignorato torna normale appena si rilascia */
	b &= ~in.ignore;
	if ((b & PS_COMBO) != in.last_menu_raw) { /* per capire dal log cosa legge la Vita */
		in.last_menu_raw = b & PS_COMBO;
		DW_LOGD("input: Start %s, Select %s", (b & SCE_CTRL_START) ? "giù" : "su", (b & SCE_CTRL_SELECT) ? "giù" : "su");
	}
	if ((b & EXIT_COMBO) == EXIT_COMBO)
		return false;
	static const struct {
		unsigned vita;
		uint32_t ds;
	} map[] = {
		{SCE_CTRL_CROSS, DW_BTN_CROSS},   {SCE_CTRL_CIRCLE, DW_BTN_CIRCLE}, {SCE_CTRL_SQUARE, DW_BTN_SQUARE},
		{SCE_CTRL_TRIANGLE, DW_BTN_TRIANGLE}, {SCE_CTRL_LEFT, DW_BTN_LEFT}, {SCE_CTRL_RIGHT, DW_BTN_RIGHT},
		{SCE_CTRL_UP, DW_BTN_UP},         {SCE_CTRL_DOWN, DW_BTN_DOWN},
	};
	for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++)
		if (b & map[i].vita)
			s->buttons |= map[i].ds;
	/* L e R della Vita sono i grilletti L2/R2 (i più usati nei giochi); con i tasti
	 * dorsali scambiati sono L1/R1 (e le zone dietro L2/R2) */
	if (b & SCE_CTRL_LTRIGGER) {
		if (g_swap_lr)
			s->buttons |= DW_BTN_L1;
		else
			s->l2 = 255;
	}
	if (b & SCE_CTRL_RTRIGGER) {
		if (g_swap_lr)
			s->buttons |= DW_BTN_R1;
		else
			s->r2 = 255;
	}
	bool ended = track_episode(b & PS_COMBO, now);
	s->buttons |= menu_buttons(b & PS_COMBO, now, ended); /* Start + Select: niente Options né Share */
	/* Start e Select giù insieme: da quando (uno stacco breve non azzera il
	 * conto) e, la prima volta nella pressione, dopo quanto è arrivato il secondo */
	if ((b & PS_COMBO) == PS_COMBO) {
		if (in.both_last < in.ep_t0)
			DW_LOGD("input: Start+Select insieme, il secondo dopo %u ms", (unsigned)(now - in.ep_t0));
		if (now - in.both_last > BOTH_GAP_MS)
			in.both_t0 = now;
		in.both_last = now;
	}
	if (in.gestures && in.ps_real) {
		/* tasto PS vero: alla console così com'è, senza attese (breve, doppio e
		 * tenuto li riconosce la PS5, come con il suo controller) */
		if (b & DW_CTRL_PS)
			s->buttons |= DW_BTN_PS;
		/* Start+Select sono di Dreamware: tenuti insieme BACK_HOLD_MS = fine della
		 * partita (una volta per pressione); insieme e rilasciati prima = menu */
		if ((b & PS_COMBO) == PS_COMBO && !in.back_fired && now - in.both_t0 >= BACK_HOLD_MS) {
			in.back_fired = true;
			in.back_event = true;
			DW_LOGI("input: Start+Select tenuti -> torna a Dreamware");
		}
		if (ended) {
			if (!in.back_fired && in.both_last >= in.ep_t0) {
				in.menu_event = true;
				DW_LOGI("input: Start+Select -> menu di Dreamware");
			}
			in.back_fired = false;
		}
	} else if (in.gestures) {
		s->buttons |= ps_gesture(now, in.ep_active && in.ep_seen == PS_COMBO, in.ep_active, in.ep_t0, ended);
	}
	uint32_t menu_out = s->buttons & (DW_BTN_PS | DW_BTN_OPTIONS | DW_BTN_SHARE);
	if (menu_out != in.last_menu_out) {
		in.last_menu_out = menu_out;
		DW_LOGD("input: alla console PS %s, Options %s, Share %s", (menu_out & DW_BTN_PS) ? "giù" : "su",
		        (menu_out & DW_BTN_OPTIONS) ? "giù" : "su", (menu_out & DW_BTN_SHARE) ? "giù" : "su");
	}
	s->lx = stick(pad.lx);
	s->ly = stick(pad.ly);
	s->rx = stick(pad.rx);
	s->ry = stick(pad.ry);
	read_front(s);
	read_back(s);
	return true;
}
