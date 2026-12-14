/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — i dati segreti sulla PSVITA (vedi segreti.h). Si prova anche sul PC, con la scheda e la memoria interna finte e la
 * corrente tolta a ogni passo (core/tests/test_segreti.c).
 */
#include "segreti.h"

#include "dw/crypto.h"
#include "dw/log.h"
#include "dw/psn.h"

#ifdef __vita__
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/openpsid.h>
#include <psp2/kernel/threadmgr.h>
#else
#include "finto_sceio.h" /* prove sul PC: core/tests */
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CARTELLA "ux0:data/dreamware"
#define INTERNA "ur0:data/dreamware"
#define TMP ".tmp"
#define PERCORSO_MAX (sizeof(CARTELLA) + SGR_STRANO_NOME + 8)

#define SCE_MANCA ((int)0x80010002) /* non c'è (il file o la cartella): ogni altro errore vuol dire "non si sa" */
#define TENTATIVI 3
#define PAUSA_US 20000

#define FILE_CAP (SGR_TESTO_MAX + DW_SIG_EXTRA)

/* Quello che deve durare sta qui, con 8 KB vuoti prima e dopo: nel file di un blocco il sistema mette 8 KB attorno a ogni
 * indirizzo che trova nei registri, e così quella finestra non arriva qui partendo da un'altra variabile (piano, sezione 11). Altri 8
 * KB fra la fonte e i posti: gli indirizzi dei posti escono da qui (play, dw_regist), e un blocco mentre ci si collega non deve
 * portarsi dietro il segreto, cioè l'accesso PSN. */
static struct {
	uint8_t prima[8192];
	dw_sig_fonte fonte;
	uint8_t mezzo[8192];
	dw_registration posto[SGR_POSTI];
	uint8_t dopo[8192];
} B;

static SceKernelLwMutexWork g_mtx;
static bool g_avviato, g_sigilla;
static char g_segno[DW_SIG_SEGNO_TESTO]; /* di questa PSVITA; "" se il numero non si legge. Pubblico: sta nei nomi dei file */

static void guarda(sgr_elenco *e);

static void blocca(void) { sceKernelLockLwMutex(&g_mtx, 1, NULL); }
static void sblocca(void) { sceKernelUnlockLwMutex(&g_mtx, 1); }

/* tutto quello che passa in chiaro o quasi durante un'operazione: nello heap, azzerato alla fine */
typedef struct {
	uint8_t file[FILE_CAP], due[FILE_CAP], busta[FILE_CAP];
	uint8_t testo[SGR_TESTO_MAX]; /* sempre con il NUL in fondo */
	dw_registration reg;
	dw_psn_tokens tok;
} banco;

static banco *banco_nuovo(void)
{
	banco *b = (banco *)malloc(sizeof(*b));
	if (b)
		b->testo[0] = 0;
	return b;
}

static void banco_via(banco *b)
{
	dw_psn_wipe(b, b ? sizeof(*b) : 0);
	free(b);
}

static const char *const COSA[] = {"?", "una PS5", "accesso PSN", "ID account"}; /* per il registro: mai nomi di file */

const char *sgr_esito_nome(sgr_esito e)
{
	static const char *const N[] = {"ok", "manca", "non adesso", "più nuovo", "chiave persa", "rovinato"};
	return (unsigned)e < DW_ARRAY_LEN(N) ? N[e] : "?";
}

/* ------------------------------------------------------------ file */

typedef enum { L_LETTO, L_MANCA, L_ERRORE } letto;

/* Un giro di lettura. Al massimo cap byte; *tutto = il file finisce lì. Un file che dà meno byte di quelli che dichiara è un
 * errore della scheda, non un file corto. */
static letto leggi_giro(const char *p, uint8_t *b, size_t cap, size_t *n, bool *tutto)
{
	*n = 0;
	SceUID fd = sceIoOpen(p, SCE_O_RDONLY, 0);
	if (fd < 0)
		return fd == SCE_MANCA ? L_MANCA : L_ERRORE;
	const SceOff lungo = sceIoLseek(fd, 0, SCE_SEEK_END);
	letto r = L_ERRORE;
	if (lungo >= 0 && sceIoLseek(fd, 0, SCE_SEEK_SET) == 0) {
		const size_t vuole = (uint64_t)lungo > cap ? cap : (size_t)lungo;
		int k = 1;
		while (*n < vuole && (k = sceIoRead(fd, b + *n, (SceSize)(vuole - *n))) > 0)
			*n += (size_t)k;
		*tutto = (uint64_t)lungo <= cap;
		r = k >= 0 && *n == vuole ? L_LETTO : L_ERRORE;
	}
	if (sceIoClose(fd) < 0)
		r = L_ERRORE;
	return r;
}

static letto leggi_file(const char *p, uint8_t *b, size_t cap, size_t *n, bool *tutto)
{
	letto r = L_ERRORE;
	for (int i = 0; i < TENTATIVI && r == L_ERRORE; i++) {
		if (i)
			sceKernelDelayThread(PAUSA_US);
		r = leggi_giro(p, b, cap, n, tutto);
	}
	return r;
}

/* La seconda lettura dà gli stessi byte della prima? Solo allora un file che non si apre è davvero rovinato. */
static bool riletto_uguale(const char *p, const uint8_t *b, size_t n, uint8_t *due)
{
	size_t m = 0;
	bool tutto = false;
	return leggi_file(p, due, FILE_CAP, &m, &tutto) == L_LETTO && m == n && memcmp(b, due, n) == 0;
}

/* C'è? 1 sì, 0 no, -1 non si sa */
static int c_e(const char *p)
{
	SceIoStat st;
	const int r = sceIoGetstat(p, &st);
	return r >= 0 ? 1 : r == SCE_MANCA ? 0 : -1;
}

static bool togli_file(const char *p)
{
	const int r = sceIoRemove(p);
	return r >= 0 || r == SCE_MANCA;
}

static bool svuota_file(const char *p)
{
	SceUID fd = sceIoOpen(p, SCE_O_WRONLY | SCE_O_TRUNC, 0666);
	if (fd < 0)
		return fd == SCE_MANCA;
	sceIoSyncByFd(fd, 0);
	sceIoClose(fd);
	SceIoStat st;
	return sceIoGetstat(p, &st) >= 0 && st.st_size == 0;
}

/* Un gemello in chiaro: se non si lascia togliere lo si svuota, e vuoto non vale più */
static bool via_chiaro(const char *p) { return togli_file(p) || svuota_file(p); }

/* Scrive, sincronizza, chiude, rilegge e confronta. modo: in più a SCE_O_WRONLY. sync (può essere NULL): è riuscito anche lui? */
static bool scrivi_riletto(const char *p, int modo, const uint8_t *b, size_t n, uint8_t *due, bool *sync)
{
	SceUID fd = sceIoOpen(p, SCE_O_WRONLY | modo, 0666);
	if (fd < 0)
		return false;
	size_t fatti = 0;
	while (fatti < n) {
		const int k = sceIoWrite(fd, b + fatti, (SceSize)(n - fatti));
		if (k <= 0)
			break;
		fatti += (size_t)k;
	}
	const bool s = sceIoSyncByFd(fd, 0) >= 0, c = sceIoClose(fd) >= 0;
	if (sync)
		*sync = s;
	return fatti == n && c && riletto_uguale(p, b, n, due);
}

/* ------------------------------------------------------------ numero e segreto */

static const char *const COPIA[2] = {INTERNA "/chiave-1.dat", INTERNA "/chiave-2.dat"};
typedef enum { C_BUONA, C_MANCA, C_ROVINATA, C_ERRORE } copia;

static dw_sig_esito prova_busta(const char *p, dw_sig_tipo tipo, const uint8_t mac[6], banco *b, size_t *n, int *ricetta);
static void percorso(char *out, dw_sig_tipo tipo, const uint8_t mac[6], bool sigillato, bool tmp);

static void numero_leggi(void)
{
	_Static_assert(sizeof(SceKernelOpenPsId) == DW_SIG_NUMERO, "numero della PSVITA");
	g_segno[0] = '\0';
	B.fonte.numero_letto = sceKernelGetOpenPsId((SceKernelOpenPsId *)B.fonte.numero) >= 0 && dw_sig_numero_valido(B.fonte.numero);
	if (B.fonte.numero_letto && dw_sig_segno_testo(&B.fonte, g_segno) == DW_OK)
		return;
	B.fonte.numero_letto = false;
	g_segno[0] = '\0';
	dw_psn_wipe(B.fonte.numero, sizeof(B.fonte.numero));
}

static copia copia_leggi(int i, uint8_t segreto[DW_SIG_SEGRETO], banco *b)
{
	size_t n = 0;
	bool tutto = false;
	const letto r = leggi_file(COPIA[i], b->file, FILE_CAP, &n, &tutto);
	if (r != L_LETTO)
		return r == L_MANCA ? C_MANCA : C_ERRORE;
	if (tutto && dw_sig_copia_leggi(b->file, n, segreto))
		return C_BUONA;
	if (dw_sig_copia_altra(b->file, n))
		return C_ERRORE; /* scritta da una versione più nuova: non si tocca e non se ne fa nascere un'altra */
	return riletto_uguale(COPIA[i], b->file, n, b->due) ? C_ROVINATA : C_ERRORE;
}

/* Una copia nuova, dove non ce n'è. Se non riesce si toglie quello che ha lasciato a metà. */
static bool copia_scrivi(int i, const uint8_t segreto[DW_SIG_SEGRETO], banco *b)
{
	bool sync = false;
	if (dw_sig_copia_scrivi(segreto, b->busta) != DW_OK || c_e(COPIA[i]) != 0)
		return false;
	if (scrivi_riletto(COPIA[i], SCE_O_CREAT | SCE_O_EXCL, b->busta, DW_SIG_COPIA, b->due, &sync) && sync)
		return true;
	sceIoRemove(COPIA[i]);
	return false;
}

/* Due copie buone ma diverse: vale quella con cui si apre l'accesso PSN, se no la prima. Nessuna delle due si tocca. */
static bool meglio_la_seconda(const uint8_t due[DW_SIG_SEGRETO], banco *b)
{
	char p[PERCORSO_MAX];
	size_t n;
	int ric;
	bool si = false, no = false;
	uint8_t *prima = (uint8_t *)malloc(DW_SIG_SEGRETO);
	if (!prima)
		return false;
	memcpy(prima, B.fonte.segreto, DW_SIG_SEGRETO);
	for (int tmp = 1; tmp >= 0 && !si && !no; tmp--) {
		percorso(p, DW_SIG_TOKEN, NULL, true, tmp != 0);
		no = prova_busta(p, DW_SIG_TOKEN, NULL, b, &n, &ric) == DW_SIG_OK;
		memcpy(B.fonte.segreto, due, DW_SIG_SEGRETO);
		si = !no && prova_busta(p, DW_SIG_TOKEN, NULL, b, &n, &ric) == DW_SIG_OK;
		memcpy(B.fonte.segreto, prima, DW_SIG_SEGRETO);
	}
	dw_psn_wipe(prima, DW_SIG_SEGRETO);
	free(prima);
	DW_LOGW("segreti: due chiavi diverse nella memoria interna: vale la %s", si ? "seconda" : "prima");
	return si;
}

/* Legge le due copie. Una basta: se l'altra manca o è rovinata la riscrive. Con un errore di lettura e nessuna copia buona non si
 * scrive niente: "non lo leggo" non vuol dire "non c'è". */
static void segreto_leggi(banco *b)
{
	uint8_t *s = (uint8_t *)malloc(2 * DW_SIG_SEGRETO); /* mai sulla pila */
	B.fonte.segreto_stato = DW_SIG_SEG_ERRORE;
	dw_psn_wipe(B.fonte.segreto, sizeof(B.fonte.segreto));
	if (!s)
		return;
	uint8_t *const s1 = s, *const s2 = s + DW_SIG_SEGRETO;
	const copia c1 = copia_leggi(0, s1, b), c2 = copia_leggi(1, s2, b);
	if (c1 == C_BUONA || c2 == C_BUONA) {
		memcpy(B.fonte.segreto, c1 == C_BUONA ? s1 : s2, DW_SIG_SEGRETO);
		B.fonte.segreto_stato = DW_SIG_SEG_BUONO;
		if (c1 == c2) {
			if (memcmp(s1, s2, DW_SIG_SEGRETO) != 0 && g_segno[0] && meglio_la_seconda(s2, b))
				memcpy(B.fonte.segreto, s2, DW_SIG_SEGRETO);
		} else {
			const int altra = c1 == C_BUONA ? 1 : 0;
			const copia c = altra ? c2 : c1;
			if (c == C_MANCA || (c == C_ROVINATA && togli_file(COPIA[altra])))
				DW_LOGI("segreti: seconda copia della chiave interna %s",
				        copia_scrivi(altra, B.fonte.segreto, b) ? "rimessa" : "NON rimessa");
		}
	} else if (c1 != C_ERRORE && c2 != C_ERRORE) {
		B.fonte.segreto_stato = DW_SIG_SEG_MANCA;
	}
	dw_psn_wipe(s, 2 * DW_SIG_SEGRETO);
	free(s);
}

/* Un segreto nuovo: solo se si sa per certo che non ce n'è uno. false = si va avanti senza (ricetta 1). */
static bool segreto_nasce(banco *b)
{
	if (B.fonte.segreto_stato != DW_SIG_SEG_MANCA)
		return B.fonte.segreto_stato == DW_SIG_SEG_BUONO;
	sceIoMkdir("ur0:data", 0777); /* se ci sono già: errore innocuo */
	sceIoMkdir(INTERNA, 0777);
	/* qui le copie mancano o sono rovinate: nessuna è buona */
	if (!togli_file(COPIA[0]) || !togli_file(COPIA[1]) || dw_random_bytes(B.fonte.segreto, DW_SIG_SEGRETO) != DW_OK ||
	    !copia_scrivi(0, B.fonte.segreto, b)) {
		dw_psn_wipe(B.fonte.segreto, sizeof(B.fonte.segreto));
		DW_LOGW("segreti: la memoria interna non accetta la chiave: protezione ridotta");
		return false;
	}
	const bool due = copia_scrivi(1, B.fonte.segreto, b);
	B.fonte.segreto_stato = DW_SIG_SEG_BUONO;
	DW_LOGI("segreti: chiave nuova nella memoria interna (%s)", due ? "due copie" : "una copia sola");
	return true;
}

/* ------------------------------------------------------------ quale file vale */

/* percorso di uno dei quattro file. Con sigillato serve g_segno. out: PERCORSO_MAX */
static void percorso(char *out, dw_sig_tipo tipo, const uint8_t mac[6], bool sigillato, bool tmp)
{
	char nome[DW_SIG_NOME_MAX];
	dw_sig_nome(tipo, mac, sigillato ? g_segno : NULL, nome, sizeof(nome));
	snprintf(out, PERCORSO_MAX, "%s/%s%s", CARTELLA, nome, tmp ? TMP : "");
}

/* Il testo in b->testo è di questo tipo? mac (può essere NULL): e di questa PS5? */
static bool testo_valido(dw_sig_tipo tipo, const uint8_t mac[6], banco *b, size_t n)
{
	const char *t = (const char *)b->testo;
	if (tipo == DW_SIG_REGISTRAZIONE)
		return dw_registration_from_text(t, n, &b->reg) == DW_OK && (!mac || memcmp(b->reg.mac, mac, 6) == 0);
	if (tipo == DW_SIG_TOKEN)
		return dw_psn_tokens_from_text(t, n, &b->tok) == DW_OK;
	uint8_t id[DW_PSN_ACCOUNT_ID_SIZE];
	char s[24];
	while (n && (t[n - 1] == '\n' || t[n - 1] == '\r' || t[n - 1] == ' '))
		n--;
	if (n >= sizeof(s))
		return false;
	memcpy(s, t, n);
	s[n] = '\0';
	const bool ok = dw_account_id_parse(s, id) == DW_OK;
	dw_psn_wipe(s, sizeof(s));
	dw_psn_wipe(id, sizeof(id));
	return ok;
}

/* Un file in chiaro della 1.0 in b->testo. *vuoto: c'è ma è di zero byte (svuotato da noi): non vale e non conta. */
static sgr_esito prova_chiaro(const char *p, dw_sig_tipo tipo, banco *b, size_t *n, bool *vuoto)
{
	bool tutto = false;
	const letto r = leggi_file(p, b->testo, sizeof(b->testo) - 1, n, &tutto);
	b->testo[r == L_LETTO ? *n : 0] = 0;
	*vuoto = r == L_LETTO && *n == 0;
	if (r != L_LETTO)
		return r == L_MANCA ? SGR_MANCA : SGR_NON_ADESSO;
	if (*vuoto)
		return SGR_ROVINATO;
	if (tutto && testo_valido(tipo, NULL, b, *n))
		return SGR_OK;
	return tutto && !riletto_uguale(p, b->testo, *n, b->due) ? SGR_NON_ADESSO : SGR_ROVINATO;
}

/* Un file sigillato in b->testo. *ricetta: quella del file aperto, 0 se non si è aperto, -1 se il file manca. */
static dw_sig_esito prova_busta(const char *p, dw_sig_tipo tipo, const uint8_t mac[6], banco *b, size_t *n, int *ricetta)
{
	size_t nf = 0;
	bool tutto = false;
	*n = 0;
	*ricetta = 0;
	b->testo[0] = 0;
	const letto r = leggi_file(p, b->file, FILE_CAP, &nf, &tutto);
	if (r != L_LETTO) {
		*ricetta = r == L_MANCA ? -1 : 0;
		return DW_SIG_NON_ADESSO;
	}
	dw_sig_esito e = dw_sig_apri(&B.fonte, tipo, b->file, nf, b->testo, sizeof(b->testo) - 1, n);
	if (e == DW_SIG_OK) {
		b->testo[*n] = 0;
		if (testo_valido(tipo, mac, b, *n)) {
			*ricetta = dw_sig_ricetta_di(b->file, nf);
			return DW_SIG_OK;
		}
		/* Autentico, quindi l'ha scritto Dreamware così: se non si capisce è di una versione più nuova, e non si offre di
		 * toglierlo. Se invece si capisce, è la registrazione di un'altra PS5: nome scambiato */
		e = tipo == DW_SIG_REGISTRAZIONE && testo_valido(tipo, NULL, b, *n) ? DW_SIG_ROVINATO : DW_SIG_PIU_NUOVO;
		dw_psn_wipe(b->testo, *n);
		*n = 0;
	}
	if (e == DW_SIG_ROVINATO && !tutto && dw_sig_e_busta(b->file, nf))
		e = DW_SIG_PIU_NUOVO; /* più lungo di quanto scriva questa versione */
	else if (e == DW_SIG_ROVINATO && tutto && !riletto_uguale(p, b->file, nf, b->due))
		e = DW_SIG_NON_ADESSO;
	return e;
}

typedef enum { V_NIENTE, V_CHIARO, V_CHIARO_TMP, V_SIGILLATO_TMP, V_SIGILLATO } quale;

typedef struct {
	quale vale;
	sgr_esito e;
	size_t n;      /* byte in b->testo */
	int ricetta;   /* di quello sigillato che vale */
	bool svuotato; /* c'è un gemello in chiaro di zero byte */
} scelta;

static sgr_esito da_busta(dw_sig_esito e)
{
	static const sgr_esito E[] = {SGR_OK, SGR_NON_ADESSO, SGR_PIU_NUOVO, SGR_CHIAVE_PERSA, SGR_ROVINATO};
	return (unsigned)e < DW_ARRAY_LEN(E) ? E[e] : SGR_ROVINATO;
}

/* Nella cartella non c'è nessun file sigillato, di nessuno? (serve solo senza il numero) */
static bool sigillati_assenti(void)
{
	sgr_elenco *e = (sgr_elenco *)malloc(sizeof(*e));
	if (e)
		guarda(e);
	const bool si = e && e->intero && !e->altri;
	free(e);
	return si;
}

/* L'ordine spiegato in segreti.h. Non scrive niente. */
static scelta scegli(dw_sig_tipo tipo, const uint8_t mac[6], banco *b)
{
	scelta s = {V_NIENTE, SGR_MANCA, 0, 0, false};
	char p[PERCORSO_MAX];
	bool v;
	percorso(p, tipo, mac, false, false);
	sgr_esito c = prova_chiaro(p, tipo, b, &s.n, &s.svuotato);
	if (c == SGR_MANCA) {
		percorso(p, tipo, mac, false, true);
		const sgr_esito ct = prova_chiaro(p, tipo, b, &s.n, &v);
		if (ct == SGR_OK || ct == SGR_NON_ADESSO) {
			s.vale = ct == SGR_OK ? V_CHIARO_TMP : V_NIENTE;
			s.e = ct;
			return s;
		}
	} else if (c == SGR_OK || c == SGR_NON_ADESSO) { /* non si legge adesso: può essere lui quello che vale */
		s.vale = c == SGR_OK ? V_CHIARO : V_NIENTE;
		s.e = c;
		return s;
	}
	if (s.svuotato)
		c = SGR_MANCA;
	b->testo[0] = 0;
	s.n = 0;
	if (!g_segno[0]) { /* senza numero non si sa neanche come si chiamano: solo se ce ne sono */
		s.e = sigillati_assenti() ? c : SGR_NON_ADESSO;
		return s;
	}
	int rt, rs;
	percorso(p, tipo, mac, true, true);
	const dw_sig_esito st = prova_busta(p, tipo, mac, b, &s.n, &rt);
	if (st == DW_SIG_OK) {
		s.vale = V_SIGILLATO_TMP;
		s.ricetta = rt;
		s.e = SGR_OK;
		return s;
	}
	percorso(p, tipo, mac, true, false);
	const dw_sig_esito e = prova_busta(p, tipo, mac, b, &s.n, &rs);
	if (e == DW_SIG_OK) { /* un .tmp accanto che non si apre è un salvataggio mai finito */
		s.vale = V_SIGILLATO;
		s.ricetta = rs;
		s.e = SGR_OK;
	} else if (rs >= 0) {
		s.e = da_busta(e);
	} else if (rt >= 0 && st != DW_SIG_ROVINATO) { /* solo il .tmp: se è rovinato è il primo salvataggio, mai finito: niente */
		s.e = da_busta(st);
	} else {
		s.e = c;
	}
	return s;
}

/* ------------------------------------------------------------ scrivere e togliere */

/* Il .tmp sigillato che si apre, al suo posto. Senza un .tmp così non fa niente. false = l'operazione non è riuscita. */
static bool finisci_tmp(dw_sig_tipo tipo, const uint8_t mac[6], banco *b)
{
	char p[PERCORSO_MAX], t[PERCORSO_MAX];
	size_t n;
	int ric;
	percorso(t, tipo, mac, true, true);
	if (prova_busta(t, tipo, mac, b, &n, &ric) != DW_SIG_OK)
		return true;
	percorso(p, tipo, mac, true, false);
	return togli_file(p) && sceIoRename(t, p) >= 0;
}

/* testo: mai dentro b, che qui si riscrive tutto */
static bool salva_sigillato(dw_sig_tipo tipo, const uint8_t mac[6], const uint8_t *testo, size_t n, dw_sig_ricetta ricetta, banco *b,
                            bool *sync)
{
	char p[PERCORSO_MAX], t[PERCORSO_MAX];
	size_t nb = 0, nt = 0;
	if (!finisci_tmp(tipo, mac, b))
		return false;
	if (dw_sig_chiudi(&B.fonte, ricetta, tipo, testo, n, b->busta, sizeof(b->busta), &nb) != DW_OK ||
	    dw_sig_apri(&B.fonte, tipo, b->busta, nb, b->due, sizeof(b->due), &nt) != DW_SIG_OK || nt != n || memcmp(b->due, testo, n) != 0)
		return false;
	percorso(p, tipo, mac, true, false);
	percorso(t, tipo, mac, true, true);
	if (!scrivi_riletto(t, SCE_O_CREAT | SCE_O_TRUNC, b->busta, nb, b->due, sync)) {
		sceIoRemove(t);
		return false;
	}
	if (!togli_file(p) || sceIoRename(t, p) < 0)
		return false;
	/* per ultimo il gemello in chiaro, e prima il suo .tmp: se no, tolto lui, varrebbe il .tmp. Chi converte (sync) non lo toglie se la
	 * scheda non ha confermato la scrittura: resta lui a valere, e si riprova alla prossima apertura */
	percorso(p, tipo, mac, false, false);
	percorso(t, tipo, mac, false, true);
	if (sync && !*sync && (c_e(p) != 0 || c_e(t) != 0))
		return false;
	return via_chiaro(t) && via_chiaro(p);
}

/* Come lo fa la 1.0 (dwf_salva), con la rilettura in più */
static bool salva_chiaro(dw_sig_tipo tipo, const uint8_t mac[6], const uint8_t *testo, size_t n, banco *b)
{
	char p[PERCORSO_MAX], t[PERCORSO_MAX];
	percorso(p, tipo, mac, false, false);
	percorso(t, tipo, mac, false, true);
	if (c_e(p) == 0 && c_e(t) == 1 && sceIoRename(t, p) < 0)
		return false; /* il .tmp può essere l'unica copia */
	if (!scrivi_riletto(t, SCE_O_CREAT | SCE_O_TRUNC, testo, n, b->due, NULL)) {
		sceIoRemove(t);
		return false;
	}
	return togli_file(p) && sceIoRename(t, p) >= 0;
}

/* di_prima: la ricetta del file che c'è, 0 se non ce n'è uno che si apre */
static dw_sig_ricetta ricetta_per(dw_sig_tipo tipo, int di_prima, bool nuovo, banco *b)
{
	if (tipo != DW_SIG_TOKEN)
		return DW_SIG_R_NUMERO;
	if (nuovo)
		return segreto_nasce(b) ? DW_SIG_R_SEGRETO : DW_SIG_R_NUMERO;
	if (di_prima)
		return (dw_sig_ricetta)di_prima;
	return B.fonte.segreto_stato == DW_SIG_SEG_BUONO ? DW_SIG_R_SEGRETO : DW_SIG_R_NUMERO;
}

static bool salva(dw_sig_tipo tipo, const uint8_t mac[6], const char *testo, size_t n, bool nuovo, banco *b)
{
	char p[PERCORSO_MAX];
	int ric = 0;
	for (int tmp = 1; tmp >= 0 && ric <= 0 && g_segno[0]; tmp--) {
		size_t k;
		percorso(p, tipo, mac, true, tmp != 0);
		prova_busta(p, tipo, mac, b, &k, &ric);
	}
	ric = ric > 0 ? ric : 0;
	bool sigilla = g_sigilla;
	if (!sigilla) {
		/* la 1.0 può tornare da sola: un file che c'è resta nel suo formato, uno nuovo nasce in chiaro */
		percorso(p, tipo, mac, false, false);
		const int c = c_e(p);
		percorso(p, tipo, mac, false, true);
		const int ct = c_e(p);
		if (c < 0 || ct < 0)
			return false;
		sigilla = !c && !ct && ric;
	}
	if (!sigilla)
		return salva_chiaro(tipo, mac, (const uint8_t *)testo, n, b);
	if (!g_segno[0])
		return false; /* mai un ripiego in chiaro */
	return salva_sigillato(tipo, mac, (const uint8_t *)testo, n, ricetta_per(tipo, ric, nuovo, b), b, NULL);
}

static bool togli(dw_sig_tipo tipo, const uint8_t mac[6])
{
	/* l'ultimo è quello che vale: se la corrente manca a metà non ricompare una copia più vecchia */
	static const struct {
		bool sigillato, tmp;
	} ORDINE[] = {{true, false}, {true, true}, {false, true}, {false, false}};
	char p[PERCORSO_MAX];
	for (size_t i = g_segno[0] ? 0 : 2; i < DW_ARRAY_LEN(ORDINE); i++) { /* senza numero: solo quelli in chiaro */
		percorso(p, tipo, mac, ORDINE[i].sigillato, ORDINE[i].tmp);
		if (!(ORDINE[i].sigillato ? togli_file(p) : via_chiaro(p)))
			return false;
	}
	return g_segno[0] || sigillati_assenti();
}

/* ------------------------------------------------------------ elenco della cartella */

/* s finisce con "con" (minuscolo), maiuscole o no */
static bool finisce(const char *s, const char *con)
{
	const size_t l = strlen(s), k = strlen(con);
	if (l < k)
		return false;
	for (size_t i = 0; i < k; i++) {
		const char a = s[l - k + i];
		if ((a >= 'A' && a <= 'Z' ? (char)(a - 'A' + 'a') : a) != con[i])
			return false;
	}
	return true;
}

static void metti(sgr_elenco *e, const char *nome)
{
	dw_sig_nome_letto n;
	if (!dw_sig_nome_leggi(nome, &n)) {
		if (finisce(nome, ".dwreg") && strlen(nome) < SGR_STRANO_NOME && e->strani < SGR_STRANI_MAX)
			memcpy(e->strano[e->strani++], nome, strlen(nome) + 1);
		return;
	}
	if (n.sigillato && strcmp(n.segno, g_segno) != 0) {
		e->altri++;
		return;
	}
	if (n.tipo != DW_SIG_REGISTRAZIONE) {
		*(n.tipo == DW_SIG_TOKEN ? &e->token : &e->account) = true;
		return;
	}
	for (int i = 0; i < e->n; i++)
		if (memcmp(e->mac[i], n.mac, 6) == 0)
			return;
	if (e->n < SGR_PS5_MAX)
		memcpy(e->mac[e->n++], n.mac, 6);
}

/* Prima l'elenco intero, poi si toccano i file: mai mentre si legge la cartella. Un errore a metà non è la fine dell'elenco. */
static void guarda(sgr_elenco *e)
{
	SceIoDirent *d = (SceIoDirent *)malloc(sizeof(*d));
	memset(e, 0, sizeof(*e));
	for (int giro = 0; d && giro < 2 && !e->intero; giro++) {
		memset(e, 0, sizeof(*e));
		const SceUID c = sceIoDopen(CARTELLA);
		int r = c == SCE_MANCA ? 0 : (int)c; /* PSVITA nuova: la cartella non c'è ancora */
		if (c >= 0) {
			memset(d, 0, sizeof(*d));
			while ((r = sceIoDread(c, d)) > 0)
				metti(e, d->d_name);
			sceIoDclose(c);
		}
		e->intero = r == 0;
		if (!e->intero) {
			DW_LOGW("segreti: la cartella non si legge (0x%08x)%s", (unsigned)r, giro ? "" : ", riprovo");
			sceKernelDelayThread(PAUSA_US);
		}
	}
	free(d);
}

/* ------------------------------------------------------------ conversione */

/* Una cosa sola: finisce il .tmp, converte quello in chiaro, e per l'accesso PSN passa alla protezione piena. */
static void sistema_uno(dw_sig_tipo tipo, const uint8_t mac[6], banco *b, uint8_t *copia_testo, sgr_conto *k)
{
	const scelta s = scegli(tipo, mac, b);
	char p[PERCORSO_MAX];
	if (s.vale == V_NIENTE) {
		k->restano += s.e == SGR_NON_ADESSO;
		return;
	}
	const bool chiaro = s.vale == V_CHIARO || s.vale == V_CHIARO_TMP;
	if (chiaro && !testo_valido(tipo, mac, b, s.n))
		return; /* il nome non è quello della PS5 che ha dentro: si legge così com'è */
	if (!chiaro) {
		if (s.svuotato) { /* il gemello di zero byte: prima il suo .tmp, che senza di lui varrebbe, ed è più vecchio */
			percorso(p, tipo, mac, false, true);
			const bool tmp_via = via_chiaro(p);
			percorso(p, tipo, mac, false, false);
			if (tmp_via)
				sceIoRemove(p);
		}
		if (tipo != DW_SIG_TOKEN || s.ricetta != DW_SIG_R_NUMERO || B.fonte.segreto_stato == DW_SIG_SEG_ERRORE) {
			k->restano += s.vale == V_SIGILLATO_TMP && !finisci_tmp(tipo, mac, b);
			return;
		}
	}
	memcpy(copia_testo, b->testo, s.n); /* b serve a tutto il resto */
	const dw_sig_ricetta ric = ricetta_per(tipo, 0, true, b);
	bool sync = false;
	if (chiaro || ric == DW_SIG_R_SEGRETO) { /* se no resta la ricetta 1: si riprova alla prossima apertura */
		const bool ok = salva_sigillato(tipo, mac, copia_testo, s.n, ric, b, &sync);
		*(!ok ? &k->restano : chiaro ? &k->convertiti : &k->ricetta) += 1;
		if (!ok || !sync)
			DW_LOGW("segreti: %s: cifratura %s%s", COSA[tipo], ok ? "fatta" : "NON riuscita", sync ? "" : ", sync non riuscito");
	}
	dw_psn_wipe(copia_testo, s.n);
}

sgr_conto sgr_sistema(void)
{
	sgr_conto k = {0, 0, 0};
	blocca();
	if (g_sigilla && g_segno[0]) {
		banco *b = banco_nuovo();
		uint8_t *testo = (uint8_t *)malloc(SGR_TESTO_MAX);
		sgr_elenco *e = (sgr_elenco *)malloc(sizeof(*e));
		if (b && testo && e)
			guarda(e);
		if (b && testo && e && e->intero) {
			for (int i = 0; i < e->n; i++)
				sistema_uno(DW_SIG_REGISTRAZIONE, e->mac[i], b, testo, &k);
			if (e->account)
				sistema_uno(DW_SIG_ACCOUNT, NULL, b, testo, &k);
			if (e->token)
				sistema_uno(DW_SIG_TOKEN, NULL, b, testo, &k);
		} else {
			k.restano++;
		}
		free(testo); /* già azzerato */
		free(e);
		banco_via(b);
	}
	sblocca();
	if (k.convertiti || k.ricetta || k.restano)
		DW_LOGI("segreti: cifrati adesso %d, protezione piena %d, rimasti da fare %d", k.convertiti, k.ricetta, k.restano);
	return k;
}

/* ------------------------------------------------------------ per gli altri */

void sgr_avvio(void)
{
	if (g_avviato)
		return;
	sceKernelCreateLwMutex(&g_mtx, "dw_segreti", 0, 0, NULL);
	g_avviato = true;
	g_sigilla = false;
	B.fonte.segreto_stato = DW_SIG_SEG_ERRORE;
	numero_leggi();
	banco *b = banco_nuovo();
	if (b)
		segreto_leggi(b);
	banco_via(b);
	static const char *const S[] = {"non c'è", "non si legge", "pronta"};
	DW_LOGI("segreti: numero della PSVITA %s, chiave interna %s", B.fonte.numero_letto ? "letto" : "NON letto",
	        S[B.fonte.segreto_stato]);
}

bool sgr_pronto(void)
{
	blocca();
	if (!B.fonte.numero_letto)
		numero_leggi();
	const bool ok = B.fonte.numero_letto;
	sblocca();
	return ok;
}

bool sgr_prova(void)
{
	static const char TESTO[] = "prova della cifratura";
	size_t n = 0, m = 0;
	sgr_pronto();
	banco *b = banco_nuovo();
	if (!b)
		return false;
	blocca();
	const bool ok = dw_sig_chiudi(&B.fonte, DW_SIG_R_NUMERO, DW_SIG_ACCOUNT, TESTO, sizeof(TESTO), b->busta, sizeof(b->busta), &n) == DW_OK &&
	                dw_sig_apri(&B.fonte, DW_SIG_ACCOUNT, b->busta, n, b->due, sizeof(b->due), &m) == DW_SIG_OK && m == sizeof(TESTO) &&
	                memcmp(b->due, TESTO, m) == 0;
	sblocca();
	banco_via(b);
	if (!ok)
		DW_LOGW("segreti: su questa PSVITA la cifratura non funziona (numero %s): i dati restano come nella 1.1",
		        B.fonte.numero_letto ? "letto" : "NON letto");
	return ok;
}

void sgr_segreto_riprova(void)
{
	blocca();
	banco *b = B.fonte.segreto_stato == DW_SIG_SEG_ERRORE ? banco_nuovo() : NULL;
	if (b)
		segreto_leggi(b);
	banco_via(b);
	sblocca();
}

void sgr_modo(bool sigilla)
{
	blocca();
	const bool cambia = g_sigilla != sigilla;
	g_sigilla = sigilla;
	sblocca();
	if (cambia)
		DW_LOGI("segreti: da adesso %s", sigilla ? "si salva cifrato" : "ogni file resta nel suo formato");
}

sgr_esito sgr_leggi(dw_sig_tipo tipo, const uint8_t mac[6], char *out, size_t cap, size_t *len)
{
	*len = 0;
	if (cap)
		out[0] = '\0';
	banco *b = banco_nuovo();
	if (!b)
		return SGR_NON_ADESSO;
	blocca();
	scelta s = scegli(tipo, mac, b);
	sblocca();
	if (s.e == SGR_OK && s.n < cap) {
		memcpy(out, b->testo, s.n + 1);
		*len = s.n;
	} else if (s.e == SGR_OK) {
		s.e = SGR_ROVINATO;
	}
	banco_via(b);
	if (s.e != SGR_OK && s.e != SGR_MANCA)
		DW_LOGW("segreti: %s: %s", COSA[tipo], sgr_esito_nome(s.e));
	else if (s.vale == V_SIGILLATO_TMP || s.vale == V_CHIARO_TMP)
		DW_LOGW("segreti: %s: vale il file temporaneo (salvataggio interrotto)", COSA[tipo]);
	return s.e;
}

bool sgr_salva(dw_sig_tipo tipo, const uint8_t mac[6], const char *testo, size_t len, bool nuovo)
{
	banco *b = len && len < SGR_TESTO_MAX ? banco_nuovo() : NULL;
	if (!b)
		return false;
	blocca();
	sceIoMkdir(CARTELLA, 0777); /* se c'è già: errore innocuo */
	const bool ok = salva(tipo, mac, testo, len, nuovo, b);
	sblocca();
	banco_via(b);
	if (!ok)
		DW_LOGE("segreti: %s: NON salvato%s", COSA[tipo], g_segno[0] ? "" : " (numero della PSVITA non letto)");
	return ok;
}

bool sgr_togli(dw_sig_tipo tipo, const uint8_t mac[6])
{
	blocca();
	const bool ok = togli(tipo, mac);
	sblocca();
	if (!ok)
		DW_LOGE("segreti: %s: NON tolto", COSA[tipo]);
	return ok;
}

bool sgr_protezione_ridotta(void)
{
	banco *b = banco_nuovo();
	if (!b)
		return false;
	blocca();
	const scelta s = scegli(DW_SIG_TOKEN, NULL, b);
	sblocca();
	banco_via(b);
	return s.vale != V_NIENTE && s.ricetta != DW_SIG_R_SEGRETO; /* in chiaro: ricetta 0 */
}

void sgr_guarda(sgr_elenco *e)
{
	blocca();
	guarda(e);
	sblocca();
}

sgr_esito sgr_leggi_strano(const char *nome, char *out, size_t cap, size_t *len)
{
	char p[PERCORSO_MAX];
	bool vuoto = false;
	size_t n = 0;
	*len = 0;
	if (cap)
		out[0] = '\0';
	banco *b = strlen(nome) < SGR_STRANO_NOME ? banco_nuovo() : NULL;
	if (!b)
		return SGR_NON_ADESSO;
	snprintf(p, sizeof(p), "%s/%s", CARTELLA, nome);
	blocca();
	sgr_esito e = prova_chiaro(p, DW_SIG_REGISTRAZIONE, b, &n, &vuoto);
	sblocca();
	if (e == SGR_OK && n < cap) {
		memcpy(out, b->testo, n + 1);
		*len = n;
	} else if (e == SGR_OK) {
		e = SGR_ROVINATO;
	}
	banco_via(b);
	return e;
}

bool sgr_togli_se(dw_sig_tipo tipo, const uint8_t mac[6], sgr_esito esito)
{
	banco *b = banco_nuovo();
	if (!b)
		return false;
	blocca();
	const scelta s = scegli(tipo, mac, b);
	const bool ok = s.vale == V_NIENTE && s.e == esito && (esito == SGR_ROVINATO || esito == SGR_CHIAVE_PERSA) && togli(tipo, mac);
	sblocca();
	banco_via(b);
	return ok;
}

/* Scorre la cartella e toglie i file per cui dice = true. La si rilegge da capo dopo ogni file tolto: non si cancella mentre si
 * legge l'elenco. Quelli che non si lasciano togliere si svuotano e si saltano. */
static bool svuota(bool (*dice)(const char *nome, const dw_sig_nome_letto *n))
{
	const size_t lungo = sizeof(CARTELLA) + 256;
	SceIoDirent *d = (SceIoDirent *)malloc(sizeof(*d));
	char *p = (char *)malloc(lungo);
	bool ok = d && p, altro = ok;
	int fermi = 0;
	for (int giro = 0; altro && giro < 512; giro++) {
		altro = false;
		const SceUID c = sceIoDopen(CARTELLA);
		if (c < 0) {
			ok = ok && c == SCE_MANCA;
			break;
		}
		int r, visti = 0;
		memset(d, 0, sizeof(*d));
		while (!altro && (r = sceIoDread(c, d)) > 0) {
			dw_sig_nome_letto n;
			const bool noto = dw_sig_nome_leggi(d->d_name, &n);
			altro = dice(d->d_name, noto ? &n : NULL) && ++visti > fermi;
		}
		sceIoDclose(c);
		if (altro) {
			snprintf(p, lungo, "%s/%s", CARTELLA, d->d_name);
			if (!togli_file(p)) {
				svuota_file(p);
				fermi++;
				ok = false;
			}
		} else if (r < 0) {
			ok = false;
		}
	}
	free(p);
	free(d);
	return ok && !altro;
}

static bool di_altri(const char *nome, const dw_sig_nome_letto *n)
{
	(void)nome;
	return n && n->sigillato && strcmp(n->segno, g_segno) != 0;
}

/* anche i .dwreg con un nome qualunque (chiavi in chiaro) */
static bool miei(const char *nome, const dw_sig_nome_letto *n)
{
	if (n)
		return !n->sigillato || strcmp(n->segno, g_segno) == 0;
	return finisce(nome, ".dwreg") || finisce(nome, ".dwreg.tmp");
}

bool sgr_togli_altri(void)
{
	blocca();
	const bool ok = g_segno[0] && svuota(di_altri);
	sblocca();
	return ok;
}

bool sgr_cancella_tutto(void)
{
	static const uint8_t ZERI[DW_SIG_COPIA];
	bool ok = true;
	blocca();
	for (int i = 0; i < 2; i++) { /* prima gli zeri: se non si lascia togliere, almeno non si legge più */
		SceUID fd = sceIoOpen(COPIA[i], SCE_O_WRONLY, 0666);
		if (fd >= 0) {
			sceIoWrite(fd, ZERI, sizeof(ZERI));
			sceIoSyncByFd(fd, 0);
			sceIoClose(fd);
		}
		ok = togli_file(COPIA[i]) && ok;
	}
	dw_psn_wipe(B.fonte.segreto, sizeof(B.fonte.segreto));
	B.fonte.segreto_stato = ok ? DW_SIG_SEG_MANCA : DW_SIG_SEG_ERRORE;
	dw_psn_wipe(B.posto, sizeof(B.posto));
	ok = svuota(miei) && (g_segno[0] || sigillati_assenti()) && ok;
	sblocca();
	DW_LOGI("segreti: cancella i miei dati: %s", ok ? "fatto" : "NON tutto");
	return ok;
}

dw_registration *sgr_posto(int i) { return i >= 0 && i < SGR_POSTI ? &B.posto[i] : NULL; }
