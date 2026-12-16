/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware Aggiornamento (DRMW00002) — installazione vera e ritorno indietro (vedi installa.h).
 *
 * Chi fa cosa: il motore del core (dw_oi_avanti, dw_oi_indietro, dw_oi_solo_segni) fa i controlli, scrive il
 * giornale e versione.in_prova riletti (R1) e sposta i file; i suoi richiami (su_voce e su_op, agganciati con
 * dwi_aggancio) disegnano "File i di n", dicono al guardiano quando un file è a metà e rispondono al PC. Fra la
 * cancellazione e la rinomina dello stesso file (op->zona_critica) nessun accesso alla scheda (R5).
 *
 * Solo dal thread principale. Niente scritture in ux0:data/dreamware (R4).
 */
#include "installa.h"

#include "aggiorna.h"
#include "lingua.h"
#include "menu_logica.h"
#include "schermo.h"

#include "ota_condizioni.h"
#include "ota_stato_vita.h"

#include "dw/log.h"

#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if DW_AGG_SVILUPPO
#include "otaprova_tappa4.h"

#include <psp2/power.h>
#endif

#define ATTESA_CHIUSA_MS 10000u  /* R3: Dreamware deve chiudersi entro tanto */
#define CONTO_S 5                /* messaggio finale */
#define RISVEGLIO_US 1000000ULL  /* orologio avanti di tanto più del processo: c'è stato uno standby (main.c) */

static dw_oi_giornale g_giornale; /* circa 10 KB: mai sullo stack */
static dw_oi_rapporto g_rapporto; /* com'è andato l'ultimo lavoro */

/* risvegli dallo standby durante un lavoro: riga in ota.log dopo l'operazione K (sezione 14) */
static struct {
	uint64_t rtc, proc;
	unsigned k;        /* ultima operazione vista */
	unsigned dopo_k;
	bool da_scrivere;  /* visto nella zona critica: la riga aspetta */
} g_risveglio;

/* ------------------------------------------------------------ schermo */

static void mostra(int titolo, const char *riga, int fascia, int fatti, int tutti)
{
	int l = ag_lingua();
	ags_lavoro s = {
		.titolo = agm_testo(l, titolo),
		.riga = riga,
		.avviso = agm_testo(l, AGM_T_NON_SPEGNERE),
		.fascia = fascia >= 0 ? agm_testo(l, fascia) : NULL,
		.fatti = fatti,
		.tutti = tutti,
	};
	ags_disegna_lavoro(&g_schermo, &s);
}

/* Messaggio finale per CONTO_S secondi (i secondi che restano sono il %d del testo, se c'è); con x_chiude X lo
 * chiude. Rete e comandi dal PC intanto vanno. */
static void messaggio_finale(int titolo, int testo, const char *ver, int fascia, bool riuscito, bool x_chiude)
{
	int l = ag_lingua(), mostrati = -1;
	SceCtrlData pad;
	memset(&pad, 0, sizeof(pad));
	sceCtrlPeekBufferPositive(0, &pad, 1);
	unsigned prec = pad.buttons; /* X già tenuto all'inizio non conta */
	uint64_t t0 = proc_us();
	for (;;) {
		uint64_t el = proc_us() - t0, tot = CONTO_S * 1000000ULL;
		if (el >= tot)
			break;
		int left = (int)((tot - el + 999999) / 1000000);
		if (left != mostrati) {
			char riga[96];
			mostrati = left;
			agm_componi(riga, sizeof(riga), l, testo, ver, left, 0);
			ags_lavoro s = {
				.titolo = agm_testo(l, titolo),
				.riga = riga,
				.fascia = fascia >= 0 ? agm_testo(l, fascia) : NULL,
				.fatti = 1,
				.tutti = riuscito ? 1 : 0,
			};
			ags_disegna_lavoro(&g_schermo, &s);
			ag_stato_testo("fine del lavoro: %s", riga);
		}
		ag_servizio();
		memset(&pad, 0, sizeof(pad));
		if (x_chiude && sceCtrlPeekBufferPositive(0, &pad, 1) >= 0) {
			if ((pad.buttons & SCE_CTRL_CROSS) && !(prec & SCE_CTRL_CROSS)) {
				DW_LOGI("aggiorna: X premuto: niente attesa");
				break;
			}
			prec = pad.buttons;
		}
		sceKernelDelayThread(50000);
	}
}

/* ------------------------------------------------------------ registro */

static void giornale_riga(char *out, size_t cap, int letto, bool elenco, const dw_oi_giornale *g)
{
	if (letto != 1 && !elenco) {
		snprintf(out, cap, "giornale %s", letto == 0 ? "assente" : "illeggibile e nessun elenco");
		return;
	}
	snprintf(out, cap,
	         "%s %s, id %02x%02x%02x%02x, da %s (%u) a %s (%u), %u file, riprese %u, avvii %u, partite %u, partita_ok %d, "
	         "fermo %d%s%s",
	         elenco ? "giornale illeggibile, elenco" : "giornale", elenco ? "buono" : dw_oi_fase_nome(g->fase), g->id[0],
	         g->id[1], g->id[2], g->id[3], g->da.versione, (unsigned)g->da.serie, g->a.versione, (unsigned)g->a.serie,
	         (unsigned)g->n_voci, (unsigned)g->riprese, (unsigned)g->avvii, (unsigned)g->partite, g->partita_ok ? 1 : 0,
	         g->fermo ? 1 : 0, g->causa != DW_OI_CAUSA_NESSUNA ? ", causa " : "", dw_oi_causa_nome(g->causa));
}

/* C'è stato uno standby dall'ultima volta? scrivi = si può toccare la scheda. */
static void risveglio_controlla(bool scrivi)
{
	uint64_t r = rtc_us(), p = proc_us();
	if (g_risveglio.rtc && r >= g_risveglio.rtc && r - g_risveglio.rtc >= p - g_risveglio.proc + RISVEGLIO_US) {
		g_risveglio.da_scrivere = true;
		g_risveglio.dopo_k = g_risveglio.k;
	}
	g_risveglio.rtc = r;
	g_risveglio.proc = p;
	if (scrivi && g_risveglio.da_scrivere) {
		g_risveglio.da_scrivere = false;
		dwi_log("risveglio dopo l'operazione %u: il lavoro continua", g_risveglio.dopo_k);
	}
}

/* ------------------------------------------------------------ interruzioni di prova */

#if DW_AGG_SVILUPPO
/* SOLO SVILUPPO (otaprova_tappa4.h): "otaprova installa interrompi=K modo=..." del client lascia qui le opzioni */
static ot4_opzioni g_prova;

static void prova_leggi(bool a_mano)
{
	char t[OT4_TESTO_MAX + 1];
	memset(&g_prova, 0, sizeof(g_prova));
	if (ag_read_small(OT4_INSTALLA_OPZIONI, t, sizeof(t)) < 0)
		return;
	bool ok = ot4_opzioni_leggi(t, true, &g_prova);
	/* una volta sola, salvo sempre=1; una scelta fatta a mano nel menu finisce sempre il lavoro (prova B4) */
	if (!ok || a_mano || !g_prova.sempre)
		ag_remove(OT4_INSTALLA_OPZIONI);
	if (!ok || a_mano) {
		dwi_log("PROVA: opzioni %s: ignorate e tolte", ok ? "di prima, ma il lavoro è scelto a mano" : "non valide");
		memset(&g_prova, 0, sizeof(g_prova));
	} else if (g_prova.interrompi) {
		dwi_log("PROVA: interruzione dopo l'operazione %u (%s%s)", g_prova.interrompi, OT4_MODI[g_prova.modo],
		        g_prova.sempre ? ", sempre" : "");
	}
}

static void prova_schermo(const char *riga)
{
	ags_lavoro s = {.titolo = "PROVA", .riga = riga, .avviso = "Interruzione voluta (solo sviluppo)."};
	ags_disegna_lavoro(&g_schermo, &s);
}

/* Nel richiamo dopo ogni operazione, anche nella zona critica: lì niente righe in ota.log. */
static void prova_interrompi(const dw_oi_op *op)
{
	if (!ot4_interrompi(&g_prova, false, op->k))
		return;
	const char *modo = OT4_MODI[g_prova.modo];
	if (op->zona_critica)
		DW_LOGW("aggiorna: PROVA: interruzione dopo l'operazione %u (%s), nella zona critica", op->k, modo);
	else
		dwi_log("PROVA: interruzione adesso, dopo l'operazione %u (%s)", op->k, modo);
	switch (g_prova.modo) {
	case OT4_ESCI:
		sceKernelExitProcess(0);
		break;
	case OT4_CRASH:
		sceKernelDelayThread(200000); /* il registro dal PC */
		*(volatile uint32_t *)0 = 0xDEAD; /* crash voluto, come in otaprova.self */
		break;
	case OT4_RIAVVIA:
		scePowerRequestColdReset();
		for (int i = 0; i < 300; i++)
			sceKernelDelayThread(100000);
		sceKernelExitProcess(0);
		break;
	case OT4_ATTENDI:
		/* blocchi e tick restano, come in un'installazione vera; il tetto assoluto del guardiano vale lo stesso */
		ag_guardiano_ferma(true);
		prova_schermo("PROVA: spegni ora tenendo premuto il tasto di accensione");
		for (;;) {
			if (!op->zona_critica)
				ag_servizio();
			sceKernelDelayThread(100000);
		}
	default: { /* OT4_STANDBY */
		ag_guardiano_ferma(true);
		prova_schermo("PROVA: premi brevemente il tasto di accensione");
		uint64_t r0 = rtc_us(), p0 = proc_us();
		while (rtc_us() - r0 < proc_us() - p0 + RISVEGLIO_US)
			sceKernelDelayThread(100000);
		ag_guardiano_ferma(false);
		break;
	}
	}
}
#endif

/* ------------------------------------------------------------ richiami del motore */

/* Prima di ogni file, fuori dalla zona critica. Da qui alla fine della sua rinomina il guardiano non chiude l'app. */
static void su_voce(void *ctx, unsigned i, unsigned n, const dw_oi_voce *v, const dw_oi_stato_voce *s, bool avanti)
{
	(void)ctx;
	ag_zona(false);
	risveglio_controlla(true);
	ag_servizio();
	char riga[64];
	agm_componi(riga, sizeof(riga), ag_lingua(), AGM_T_FILE, NULL, (int)i, (int)n);
	mostra(avanti ? AGM_T_INSTALLAZIONE : AGM_T_RIPRISTINO, riga, -1, (int)i - 1, (int)n);
	ag_stato_testo("%s: file %u di %u, %s", avanti ? "installazione" : "ritorno indietro", i, n, v->nome);
	ag_zona(s->classe == DW_OI_C_DA_FARE || s->classe == DW_OI_C_A_META);
}

static void su_op(void *ctx, const dw_oi_op *op, uint32_t us)
{
	(void)ctx;
	(void)us;
	/* il file è di nuovo intero al suo posto (o non è mai stato tolto). Con una rinomina rifiutata no: il motore
	 * passa alla copia e la zona resta */
	if ((op->tipo == DW_OI_OP_RINOMINA && op->esito == 0) || (op->tipo == DW_OI_OP_CANCELLA && !op->zona_critica) ||
	    op->tipo == DW_OI_OP_SALVA)
		ag_zona(false);
	risveglio_controlla(!op->zona_critica);
	g_risveglio.k = op->k;
#if DW_AGG_SVILUPPO
	prova_interrompi(op);
	risveglio_controlla(!op->zona_critica);
#endif
	if (!op->zona_critica)
		ag_servizio();
}

/* ------------------------------------------------------------ riverifica (sezione 10) */

typedef struct {
	uint8_t testo[DW_OTA_MANIFESTO_MAX];
	uint8_t firma[DW_OTA_FIRMA_MAX];
	char pronto[DW_OTA_PRONTO_TESTO_MAX];
	dw_ota_manifesto m;
	dw_ota_stato stato;
	dw_ota_verifica_out out;
} lavoro_verifica;

/* annullato per la batteria: prima a schermo c'era solo "non riuscito", il motivo solo in ota.log */
static bool g_batteria_bassa;

static void no(dw_oi_verificato *v, int stato, dw_oi_causa causa, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void no(dw_oi_verificato *v, int stato, dw_oi_causa causa, const char *fmt, ...)
{
	char t[sizeof(v->motivo)];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(t, sizeof(t), fmt, ap);
	va_end(ap);
	v->stato = stato;
	v->causa = causa;
	memcpy(v->motivo, t, sizeof(t)); /* un carattere UTF-8 tagliato lo sistema il core, quando scrive motivo= */
}

/* Un file della cartella di scarico: false con v già scritto (manca o è troppo lungo = rifiuto, errore di lettura =
 * si riprova). */
static bool leggi(const char *p, const char *nome, void *buf, size_t cap, size_t *n, dw_oi_verificato *v)
{
	dw_oi_fs *fs = dwi_fs(DW_OI_AGGIORNA);
	uint64_t byte = 0;
	if (fs && fs->stat(fs->ctx, p, &byte) == 0 && byte > cap) { /* dwi_leggi_file lo darebbe come errore di lettura */
		no(v, DW_OI_V_NO, DW_OI_CAUSA_RIFIUTO, "%s troppo lungo", nome);
		return false;
	}
	int r = dwi_leggi_file(p, buf, cap, n);
	if (r == 0)
		return true;
	if (r == DW_OI_FS_ASSENTE)
		no(v, DW_OI_V_NO, DW_OI_CAUSA_RIFIUTO, "%s manca", nome);
	else
		no(v, DW_OI_V_ILLEGGIBILE, DW_OI_CAUSA_RIFIUTO, "%s non letto (0x%08x)", nome, (unsigned)r);
	return false;
}

static void verifica_con(lavoro_verifica *w, const dw_oi_giornale *g, dw_oi_verificato *v)
{
	const bool prep = g->fase == DW_OI_PREPARATO, prova = dw_ota_chiave_prova_compilata();
	size_t nm = 0, nf = 0, np = 0;
	uint8_t id[DW_SHA256_SIZE];
	if (!leggi(DW_OTA_SCARICO_MANIFESTO, "manifest.txt", w->testo, sizeof(w->testo), &nm, v) ||
	    !leggi(DW_OTA_SCARICO_FIRMA, "manifest.sig", w->firma, sizeof(w->firma), &nf, v))
		return;
	if (dw_sha256(w->testo, nm, id) != DW_OK) {
		no(v, DW_OI_V_ILLEGGIBILE, DW_OI_CAUSA_RIFIUTO, "impronta di manifest.txt non calcolata");
		return;
	}
	if (memcmp(id, g->id, sizeof(id)) != 0) {
		no(v, DW_OI_V_NO, DW_OI_CAUSA_RIFIUTO, "manifest.txt non è quello del giornale");
		return;
	}
	if (prep) { /* in una ripresa pronto.txt non serve più: metà dei file se n'è già andata da scarico/ */
		dw_ota_pronto p;
		if (!leggi(DW_OTA_PRONTO, "pronto.txt", w->pronto, sizeof(w->pronto), &np, v))
			return;
		if (!dw_ota_pronto_leggi(w->pronto, np, &p) || memcmp(p.manifesto, id, sizeof(id)) != 0) {
			no(v, DW_OI_V_NO, DW_OI_CAUSA_RIFIUTO, "pronto.txt non valido o di un altro manifesto");
			return;
		}
	}
	/* dwo_stato_leggi apre i file da sé: la guardia prima (R10) */
	static const char *const STATO[] = {DW_OTA_SERIE_VISTA, DW_OTA_SERIE_VISTA ".tmp", DW_OTA_REVOCATE, DW_OTA_REVOCATE ".tmp"};
	for (size_t i = 0; i < sizeof(STATO) / sizeof(STATO[0]); i++)
		if (!dw_oi_lettura_ok(DW_OI_AGGIORNA, STATO[i])) {
			no(v, DW_OI_V_ILLEGGIBILE, DW_OI_CAUSA_RIFIUTO, "stato della verifica fuori dalla guardia");
			return;
		}
	if (!dwo_stato_leggi(&w->stato, g->da.serie, false)) {
		no(v, DW_OI_V_ILLEGGIBILE, DW_OI_CAUSA_RIFIUTO, "stato della verifica non letto");
		return;
	}
	dw_ota_chiave chiavi[DW_OTA_CHIAVI_MAX];
	dw_ota_verifica_in in;
	memset(&in, 0, sizeof(in));
	in.chiavi = chiavi;
	in.stato = &w->stato;
	in.serie_installata = g->da.serie;
	in.modello = dwo_modello();
	in.sviluppo = prova;
	if (dw_ota_chiavi_compilate(prova, chiavi, &in.n_chiavi) != DW_OK || in.n_chiavi == 0) {
		no(v, DW_OI_V_NO, DW_OI_CAUSA_RIFIUTO, "nessuna chiave fidata in questa versione");
		return;
	}
	dw_ota_esito e = dw_ota_verifica(w->testo, nm, w->firma, nf, &in, &w->m, &w->out);
	if (e == DW_OTA_ERRORE) { /* memoria o Mbed TLS: non dice niente del pacchetto */
		no(v, DW_OI_V_ILLEGGIBILE, DW_OI_CAUSA_RIFIUTO, "verifica non riuscita: %s", w->out.motivo);
		return;
	}
	if (e != DW_OTA_OK) {
		no(v, DW_OI_V_NO, DW_OI_CAUSA_RIFIUTO, "%s: %s", dw_ota_esito_nome(e), w->out.motivo);
		return;
	}
	char mot[DW_OI_MOTIVO_MAX + 1];
	if (!dw_oi_giornale_coerente(g, &w->m, mot, sizeof(mot))) {
		no(v, DW_OI_V_NO, DW_OI_CAUSA_RIFIUTO, "%s", mot);
		return;
	}
	if (prep) { /* a metà delle rinomine fermarsi è peggio che andare avanti */
		dw_ota_condizioni con;
		memset(&con, 0, sizeof(con));
		dwo_batteria_leggi(&con); /* non il Wi-Fi: nella build pubblica qui la rete non è accesa */
		dwi_log("batteria %d%%, caricatore %s", con.batteria, con.alimentatore ? "sì" : "no");
		if (!dw_ota_condizioni_valuta(&con).batteria) {
			g_batteria_bassa = true; /* concludi lo dice a schermo (controllo 1.0, D3) */
			no(v, DW_OI_V_NO, DW_OI_CAUSA_INTERROTTO, "batteria al %d%% senza caricatore: serve almeno il %d%%", con.batteria,
			   DW_OTA_BATTERIA_MIN);
		}
	}
}

/* Firma, giornale e, prima di cominciare, batteria. Mai nel ritorno indietro. */
static void verifica(const dw_oi_giornale *g, dw_oi_verificato *v)
{
	memset(v, 0, sizeof(*v));
	v->stato = DW_OI_V_OK;
	lavoro_verifica *w = (lavoro_verifica *)malloc(sizeof(*w)); /* circa 30 KB */
	uint64_t t0 = sys_us();
	if (w) {
		memset(w, 0, sizeof(*w));
		w->out.chiave = -1;
		verifica_con(w, g, v);
	} else {
		no(v, DW_OI_V_ILLEGGIBILE, DW_OI_CAUSA_RIFIUTO, "memoria insufficiente per la verifica");
	}
	bool ch = w && w->out.chiave >= 0;
	dwi_log("verifica: %s%s%s, chiave %02x%02x%02x%02x, serie %u (installata %u), %s ms",
	        v->stato == DW_OI_V_OK ? "ok" : v->stato == DW_OI_V_NO ? "RIFIUTATO" : "non fatta", v->motivo[0] ? ": " : "",
	        v->motivo, ch ? w->out.impronta[0] : 0, ch ? w->out.impronta[1] : 0, ch ? w->out.impronta[2] : 0,
	        ch ? w->out.impronta[3] : 0, (unsigned)g->a.serie, (unsigned)g->da.serie, ms1(sys_us() - t0));
	free(w);
}

/* ------------------------------------------------------------ lavoro */

static const char *da_nome(dw_oi_da da)
{
	return da == DW_OI_R_DWBOOT ? "dwboot" : da == DW_OI_R_INSTALLA ? "installa" : da == DW_OI_R_RIPRISTINA ? "ripristina" : "menu";
}

/* Schermo, registro e passo seguente per ogni uscita del motore. */
static agi_dopo concludi(dw_oi_uscita u, int titolo, int *avviso)
{
	const dw_oi_giornale *g = &g_giornale;
	dwi_log("fine: %s%s%s (%u operazioni)", dw_oi_uscita_nome(u), g_rapporto.motivo[0] ? ": " : "", g_rapporto.motivo,
	        g_risveglio.k);
	switch (u) {
	case DW_OI_U_RIAVVIA:
		/* il giornale è già in PROVA: da qui in poi una corrente che manca vale come il riavvio */
		dwi_togli_verificato(DW_OTA_IN_CORSO);
		dwi_log_dwboot();
		messaggio_finale(AGM_T_INSTALLAZIONE, AGM_T_INSTALLATO, NULL, AGM_T_FASCIA_RIAVVIA, true, true);
		return AGI_RIAVVIA;
	case DW_OI_U_RIPRISTINATO:
		if (dw_oi_riavvio_dopo_ritorno(g)) { /* R11: il plugin nuovo resta in memoria fino al riavvio */
			dwi_togli_verificato(DW_OTA_IN_CORSO); /* come sopra: il giornale è già in RIPRISTINATO */
			dwi_log_dwboot();
			messaggio_finale(AGM_T_RIPRISTINO, AGM_T_RIPRISTINATA_RIAVVIO, g->da.versione, AGM_T_FASCIA_RIAVVIA, true,
			                 true);
			return AGI_RIAVVIA;
		}
		messaggio_finale(AGM_T_RIPRISTINO, AGM_T_RIPRISTINATA, g->da.versione, -1, true, false);
		return AGI_DREAMWARE;
	case DW_OI_U_ANNULLATO:
		messaggio_finale(titolo,
		                 g->causa == DW_OI_CAUSA_RIFIUTO                           ? AGM_T_NON_VALIDO
		                 : g->causa == DW_OI_CAUSA_INTERROTTO && g_batteria_bassa ? AGM_T_BATTERIA
		                                                                          : AGM_T_NON_RIUSCITO,
		                 NULL, -1, false, false);
		return AGI_DREAMWARE;
	case DW_OI_U_MENU_PIENA:
		*avviso = AGM_T_PIENA;
		return AGI_MENU;
	case DW_OI_U_MENU_FERMO:
		*avviso = AGM_T_INTERVENTO;
		return AGI_MENU;
	case DW_OI_U_MENU_NESSUNA:
		*avviso = AGM_T_NESSUNA_PRECEDENTE;
		return AGI_MENU;
	default: /* DW_OI_U_DREAMWARE: solo i segni, o un errore di lettura (il client conta la ripresa) */
		return AGI_DREAMWARE;
	}
}

agi_dopo agi_esegui(dw_oi_da da, dw_oi_causa causa, bool a_mano, int *avviso)
{
	dw_oi_giornale *g = &g_giornale;
	const dw_oi_cartelle *c = dw_oi_cartelle_psvita();
	dw_oi_fs *fs = dwi_fs(DW_OI_AGGIORNA);
	int titolo = da == DW_OI_R_INSTALLA ? AGM_T_INSTALLAZIONE : AGM_T_RIPRISTINO;
	char riga[320];
	ags_menu_init(&g_schermo); /* font piccolo e simboli della fascia; la seconda volta non fa niente */
	mostra(titolo, NULL, -1, 0, 0);
	ag_stato_testo("lavoro: %s", da_nome(da));
	if (!fs) /* senza memoria niente si può fare: il client conta la ripresa */
		return AGI_DREAMWARE;

	/* R3: la cartella di Dreamware si tocca solo con Dreamware chiuso davvero */
	uint64_t t0 = sys_us();
	if (!dwi_app_chiusa(DW_DREAMWARE_TITLEID, ATTESA_CHIUSA_MS)) {
		dwi_log("lavoro %s: Dreamware non si chiude: niente toccato, lo riapro", da_nome(da));
		return AGI_DREAMWARE;
	}

	int letto = dwi_giornale_leggi(g);
	bool elenco = letto < 0 && dwi_elenco_leggi(g);
	giornale_riga(riga, sizeof(riga), letto, elenco, g);
	dwi_log("lavoro: %s%s%s%s, Dreamware chiuso dopo %s ms; %s", da_nome(da), a_mano ? " (a mano)" : "",
	        causa != DW_OI_CAUSA_NESSUNA ? ", causa " : "", dw_oi_causa_nome(causa), ms1(sys_us() - t0), riga);
#if DW_AGG_SVILUPPO
	prova_leggi(a_mano);
	if (da == DW_OI_R_DWBOOT)
		ag_remove(OTA_CRASH_CONTATORE); /* prova 4 ("otaprova crashavvio"): altrimenti Dreamware si richiude da solo */
#endif

	dw_oi_aggiorna_azione az = dw_oi_decidi_aggiorna(letto == 1 ? g : NULL, letto < 0, elenco, da, false);
	dw_oi_uscita u = DW_OI_U_DREAMWARE;
	memset(&g_rapporto, 0, sizeof(g_rapporto));
	memset(&g_risveglio, 0, sizeof(g_risveglio));
	risveglio_controlla(false);
	dwi_aggancio(su_op, su_voce, NULL);
	switch (az) {
	case DW_OI_G_AVANTI: {
		dw_oi_verificato v;
		verifica(g, &v);
		fs->k = 0; /* le operazioni si contano da qui: i numeri di "otaprova installa elenco=1" */
		u = dw_oi_avanti(fs, c, g, &v, a_mano, &g_rapporto);
		break;
	}
	case DW_OI_G_INDIETRO:
	case DW_OI_G_INDIETRO_ELENCO:
		titolo = AGM_T_RIPRISTINO;
		mostra(titolo, NULL, -1, 0, 0);
		fs->k = 0;
		u = dw_oi_indietro(fs, c, g, causa, a_mano, &g_rapporto);
		break;
	case DW_OI_G_SOLO_SEGNI:
		dwi_log("niente da rimettere: solo i segni");
		u = dw_oi_solo_segni(fs, c, letto == 1 ? g : NULL);
		break;
	default: /* RIFIUTA: richiesta fuori posto (MENU non arriva qui: lo apre main.c) */
		dwi_log("richiesta fuori posto: niente toccato");
		break;
	}
	ag_zona(false);
	risveglio_controlla(true);
	dwi_aggancio(NULL, NULL, NULL);
	return concludi(u, titolo, avviso);
}

/* ------------------------------------------------------------ menu di emergenza */

void agi_per_menu(agi_stato_menu *s)
{
	memset(s, 0, sizeof(*s));
	dw_oi_fs *fs = dwi_fs(DW_OI_AGGIORNA);
	if (!fs)
		return;
	int letto = dwi_giornale_leggi(&g_giornale);
	bool elenco = letto < 0 && dwi_elenco_leggi(&g_giornale);
	s->interrotto = letto == 1 && dw_oi_interrotto(&g_giornale);
	s->precedente = (letto == 1 || elenco) && dw_oi_precedente(fs, dw_oi_cartelle_psvita(), &g_giornale, elenco, s->versione,
	                                                           sizeof(s->versione));
	s->perde = s->precedente && (letto == 1 ? dw_oi_ritorno_perde(&g_giornale)
	                                        : g_giornale.da.formato_dati < g_giornale.a.formato_dati); /* nel dubbio si avvisa */
	char riga[320];
	giornale_riga(riga, sizeof(riga), letto, elenco, &g_giornale);
	dwi_log("menu di emergenza: %s; continua %s, versione precedente %s", riga, s->interrotto ? "sì" : "no",
	        s->precedente ? s->versione : "nessuna");
}

void agi_apri_dreamware(void)
{
	dw_oi_fs *fs = dwi_fs(DW_OI_AGGIORNA);
	if (!fs || dwi_giornale_leggi(&g_giornale) != 1 || !dw_oi_interrotto(&g_giornale))
		return;
	/* se non si salva si apre lo stesso, l'ha scelto l'utente: il client passa di qua solo se riesce a scrivere */
	bool ok = dw_oi_ferma(fs, dw_oi_cartelle_psvita(), &g_giornale);
	dwi_log("Dreamware aperto a metà del lavoro (%s): fermo=1 %s", dw_oi_fase_nome(g_giornale.fase), ok ? "salvato" : "NON salvato");
}
