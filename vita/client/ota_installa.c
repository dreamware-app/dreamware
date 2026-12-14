/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — installazione degli aggiornamenti OTA, parte del client (vedi ota_installa.h).
 *
 * Niente thread: tutto dal thread principale, nel menu o all'avvio. Lo spazio di lavoro del motore (circa 80 KB) si
 * tiene solo finché c'è qualcosa in sospeso. Ogni percorso passa dalla guardia di ota_percorsi.h (dentro dwi_*),
 * tranne i due file di ux0:data/dreamware che il client toglieva già prima all'avvio.
 */
#include "ota_installa.h"

#include "avvio_auto.h"      /* manca la riga in config.txt? */
#include "ota_condizioni.h"  /* batteria e spazio libero */
#include "ota_rete.h"        /* ricorda.txt e il canale di questa build */
#include "ota_stato_vita.h"  /* stato della verifica, in sola lettura */
#include "ota_testi.h"       /* tutte le frasi */
#include "lingua_vita.h"

#include "dw/https.h" /* dw_clock_now_unix */
#include "dw/log.h"

#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* tolti a ogni avvio, come prima faceva main.c */
#define AUTOBOOT_SKIP "ux0:data/dreamware/autoboot.skip"
#define SETTINGS_OPEN "ux0:data/dreamware/settings.open"

#define CHIUSA_AVVIO_MS 3000u      /* all'avvio si aspetta al massimo tanto che DRMW00002 si chiuda, poi nel menu */
#define RIPROVA_CHIUDI_US 5000000  /* metà aggiorna rimandata: un giro ogni 5 s */
#define RIPROVA_CONFERMA_US 10000000 /* conferma non scritta: ogni 10 s */
#define PLUGIN_OGNI_US 2000000     /* plugin nuovi visti? Si guarda da DW_OI_MESSAGGIO_US di menu, ogni 2 s... */
#define PLUGIN_FINE_US 15000000    /* ...fino a 15 s, poi lo si dice (T5 5.3) */
#define VERIFICA_MEMORIA (64u * 1024u) /* quanta ne deve restare libera per la verifica della firma */
#define SCHEDA_PIENA ((int)0x8001001C) /* ENOSPC */

/* cosa resta da fare nel menu */
typedef enum {
	RESTA_NIENTE = 0,
	RESTA_PROVA,  /* versione nuova da confermare: O.g è il suo giornale */
	RESTA_CHIUDI, /* metà aggiorna da rimettere: O.g è il giornale da chiudere */
	RESTA_VALUTA, /* preparazione finita a metà: si rifà il giro dell'avvio (PREPARATO -> ANNULLATO -> chiuso) */
} resta_cosa;

static struct {
	dwo_ganci ganci;
	bool nel_menu; /* ganci dati: grafica e rete ci sono */
	bool attivo;   /* c'è qualcosa da fare in dwo_passo_menu (l'unico controllo di un giro normale) */
	resta_cosa resta;
	dw_oi_giornale g; /* circa 10 KB */
	bool vale;        /* g è il giornale di adesso */
	dw_oi_messaggio msg; /* da mostrare alla prima occasione */
	char versione[6];
	bool finestra; /* "Aggiornamento non finito" da mostrare */
	bool apri;     /* ha scelto Apri: si passa appena si può */
	bool buttare;  /* giornale ed elenco illeggibili: "Aggiornamento non riconosciuto" da mostrare */
	bool saluto;   /* messaggio "aggiornato" già chiesto in questo avvio */
	bool piena;    /* "scheda piena" già detto per la conferma */
	bool risvegli_noti;
	unsigned risvegli;
	uint64_t risveglio_us, riprova_us;
	/* plugin nuovi (T5) */
	dwo_dwps_esito dwps;   /* com'è andata all'avvio */
	bool registro_adesso;  /* il registro di dwboot è di questa accensione: guardato una volta, all'avvio */
	bool visti;            /* tutti quelli fra le voci si sono visti partire: il sì resta */
	bool non_visti_detto;  /* "Riavvia la PSVITA..." o la finestra già chiesti in questo avvio */
	uint64_t guarda_us;
	bool da_provare;       /* dw_oi_plugin_da_provare, anche in OK quando g non è in memoria */
	bool contata;          /* partita cominciata e contata */
	uint32_t avvii_prima, partite_prima;
	/* pagina Aggiornamenti (T6) */
	dwo_esito esito;       /* dell'ultima dwo_installa, dwo_ripristina o dwo_condizioni */
	unsigned cambi;        /* dwo_cambi */
	bool tieni_in_prova;   /* di dwo_avvio: vale anche nei giri dal menu */
} O;

#if DW_BUILD_SVILUPPO
static const dwo_prove *g_prove;

void dwo_prova_imposta(const dwo_prove *p) { g_prove = p; }
#endif

static uint64_t proc_us(void) { return (uint64_t)sceKernelGetProcessTimeWide(); }

static const char *id8(const uint8_t id[DW_SHA256_SIZE])
{
	static char t[9];
	snprintf(t, sizeof(t), "%02x%02x%02x%02x", id[0], id[1], id[2], id[3]);
	return t;
}

/* senza niente in sospeso il giornale letto non serve più e si restituisce la memoria del motore */
static void fine_lettura(void)
{
	if (O.resta == RESTA_NIENTE) {
		O.vale = false;
		dwi_libera();
	}
}

/* dopo ogni cambio di stato */
static void aggiorna_attivo(void)
{
	O.attivo = O.resta != RESTA_NIENTE || O.msg != DW_OI_M_NESSUNO || O.finestra || O.apri || O.buttare;
	O.cambi++;
	fine_lettura();
}

/* Giornale rimasto PREPARATO senza passaggio, o chiusura ferma che l'utente riprova: fra 5 s (il messaggio di adesso si
 * deve leggere) il giro dell'avvio */
static void rivaluta(void)
{
	O.resta = RESTA_VALUTA;
	O.riprova_us = proc_us() + RIPROVA_CHIUDI_US;
	O.attivo = true;
}

/* ------------------------------------------------------------ messaggi (sezione 13) */

static void messaggio_metti(dw_oi_messaggio m, const char *versione)
{
	O.msg = m;
	dw_strlcpy(O.versione, versione ? versione : "", sizeof(O.versione));
	O.attivo = true;
}

static void messaggio_mostra(void)
{
	char t[160];
	dw_oi_messaggio m = O.msg;
	O.msg = DW_OI_M_NESSUNO;
	bool avviso = ott_messaggio(t, sizeof(t), lng_lingua(), m, O.versione);
	O.ganci.messaggio(avviso, t);
	dwi_log("messaggio: %s", t);
	dw_oi_fs *fs = m == DW_OI_M_AGGIORNATO && O.resta == RESTA_PROVA ? dwi_fs(DW_OI_CLIENT) : NULL;
	if (fs && !dw_oi_client_mostrato(fs, dw_oi_cartelle_psvita(), &O.g))
		dwi_log("mostrato=1 non salvato: il messaggio tornerà al prossimo avvio");
}

/* ------------------------------------------------------------ giro dell'avvio */

/* R3: DRMW00002 chiusa, aspettando (avvio) o adesso (menu, già guardato da agg_viva) */
static bool chiusa_avvio(void *ctx)
{
	(void)ctx;
	return dwi_app_chiusa(DW_AGG_TITLEID, CHIUSA_AVVIO_MS);
}

static bool chiusa_menu(void *ctx)
{
	(void)ctx;
	return dwi_app_chiusa(DW_AGG_TITLEID, 0);
}

static bool agg_viva(void) /* senza righe nel registro: si guarda ogni pochi secondi */
{
	SceUID pid = 0;
	return sceAppMgrGetIdByName(&pid, DW_AGG_TITLEID) != DW_APPMGR_NON_TROVATA;
}

/* La versione tornata indietro in ricorda.txt: la pagina non la propone più da sola (T6 6.2). Il giornale è già stato
 * tolto: se manca la corrente proprio qui, il danno è un annuncio in più. */
static void tornata_salva(const dw_oi_client_esito *e)
{
	dw_ota_ricorda r;
	dwo_ricorda_leggi(&r); /* se non c'è o non vale si riparte da zero */
	dw_ota_ricorda_tornata(&r, e->tornata, e->tornata_versione, e->tornata_mano);
	bool ok = dwo_ricorda_salva(&r);
	dwi_log("la %s (serie %u) è tornata indietro%s: %s", e->tornata_versione, (unsigned)e->tornata,
	        e->tornata_mano ? " a mano" : "", ok ? "non si propone più da sola" : "ricorda.txt NON salvato");
}

/* cosa resta dopo dw_oi_client_avvio o dw_oi_client_chiudi */
static void prendi_esito(const dw_oi_client_esito *e)
{
	if (e->tornata)
		tornata_salva(e);
	if (e->messaggio != DW_OI_M_NESSUNO)
		messaggio_metti(e->messaggio, e->versione);
	O.finestra = O.finestra || e->finestra;
	O.buttare = e->scartabile;
	O.resta = e->seguito == DW_OI_CL_PROVA         ? RESTA_PROVA
	          : e->seguito == DW_OI_CL_DA_CHIUDERE ? RESTA_CHIUDI
	                                               : RESTA_NIENTE;
	O.vale = e->seguito != DW_OI_CL_NIENTE;
	O.da_provare = e->plugin_da_provare;
	if (e->rapporto.esito != DW_OI_E_OK)
		dwi_log("metà aggiorna: %s, %s%s", dw_oi_esito_nome(e->rapporto.esito), e->rapporto.motivo,
		        e->seguito == DW_OI_CL_DA_CHIUDERE ? "; si riprova nel menu" : "");
	else if (e->messaggio == DW_OI_M_SENZA_RITORNO)
		dwi_log("ritorno indietro impossibile: %s; la versione nuova si tiene", e->rapporto.motivo);
}

/* Tabella della sezione 6 (dw_oi_client_avvio): decide, scrive e pulisce. avvio: quello che sa main.c, NULL nel menu
 * (lì c'è solo una preparazione finita a metà). true = c'è un passaggio da fare subito. */
static bool valuta(const dw_oi_client_avvio_in *avvio, dw_oi_client_esito *e)
{
	static const char *const AZIONI[] = {"niente",          "pulizia dei resti",  "giornale illeggibile",
	                                     "fermo, finestra", "riprese finite, fermo", "annullato",
	                                     "passaggio",       "in prova",           "conferma da finire",
	                                     "segno tolto",     "chiusura",           "scartato (serie che non torna)"};
	_Static_assert(sizeof(AZIONI) / sizeof(AZIONI[0]) == DW_OI_A_SCARTA + 1, "AZIONI: una per dw_oi_avvio_azione");
	memset(e, 0, sizeof(*e));
	dw_oi_fs *fs = dwi_fs(DW_OI_CLIENT);
	if (!fs)
		return false; /* memoria: niente di toccato, si riprova al prossimo avvio */
	dw_oi_client_avvio_in in;
	memset(&in, 0, sizeof(in));
	if (avvio)
		in = *avvio;
	in.serie = DW_SERIE;
	in.tieni_in_prova = O.tieni_in_prova;
	in.aggiorna_chiusa = avvio ? chiusa_avvio : chiusa_menu;
	O.g.n_voci = 0;
	fs->k = 0;
	dw_oi_client_avvio(fs, dw_oi_cartelle_psvita(), &in, &O.g, e);
	prendi_esito(e);
	/* con una versione confermata e niente da fare (il caso normale dopo un aggiornamento) nessuna scrittura */
	if (e->azione != DW_OI_A_NIENTE || e->piena)
		dwi_log("%s di %s (serie %d): giornale %s%s%s, %s", avvio ? "avvio" : "menu", DW_VERSIONE, DW_SERIE,
		        e->giornale == 1 ? dw_oi_fase_nome(e->fase_prima) : e->giornale == 0 ? "assente" : "illeggibile",
		        in.richiesta_rimasta ? ", richiesta non letta da DRMW00002" : "", e->piena ? ", SCHEDA PIENA" : "",
		        AZIONI[e->azione]);
	if (O.vale)
		dwi_log("id %s, %s (%u) -> %s (%u), %s: riprese %u, avvii %u, tentativi_agg %u, partite %u, partita_ok %d, fermo "
		        "%d, causa %s",
		        id8(O.g.id), O.g.da.versione, (unsigned)O.g.da.serie, O.g.a.versione, (unsigned)O.g.a.serie,
		        dw_oi_fase_nome(O.g.fase), (unsigned)O.g.riprese, (unsigned)O.g.avvii, (unsigned)O.g.tentativi_agg,
		        (unsigned)O.g.partite, O.g.partita_ok ? 1 : 0, O.g.fermo ? 1 : 0,
		        O.g.causa != DW_OI_CAUSA_NESSUNA ? dw_oi_causa_nome(O.g.causa) : "nessuna");
	return e->seguito == DW_OI_CL_PASSA;
}

/* Prima di un passaggio all'avvio (5.3): il processo ha almeno 3 s e dwboot sorveglia da almeno 2 s, così riapre
 * Dreamware se DRMW00002 muore. Al massimo 10 s di processo: se la riga non arriva dwboot non sorveglia, e chi ha
 * aperto Dreamware dalla LiveArea ci torna da solo. true = in questo tempo l'utente ha premuto L: niente passaggio. */
static bool attesa_sorveglianza(void)
{
	while (proc_us() < DW_OI_ATTESA_MIN_US)
		if (dwi_attesa_l(50))
			return true;
	dw_oi_dwboot s;
	bool ok;
	for (;;) {
		ok = dwi_dwboot_leggi(&s) && dw_oi_dwboot_sorveglia(&s, DW_OI_DWBOOT_MINIMO, DW_OI_SORVEGLIANZA_ETA_US);
		if (ok || proc_us() >= DW_OI_ATTESA_MAX_US)
			break;
		if (dwi_attesa_l(250))
			return true;
	}
	uint64_t t = proc_us();
	dwi_log("dwboot %d: %s dopo %u,%u s di processo", s.numero,
	        ok        ? "sorveglianza attiva"
	        : s.fermo ? "si è fermato, passo lo stesso"
	                  : "sorveglianza non vista, passo lo stesso",
	        (unsigned)(t / 1000000), (unsigned)(t / 100000 % 10));
	return false;
}

/* ------------------------------------------------------------ conti e plugin nuovi (T5 5.2, 5.3) */

/* avvii, partite e partita_ok in una scrittura sola, niente se non cambiano. Se non riesce si va avanti lo stesso. */
static void conti_salva(const char *perche, uint32_t avvii, uint32_t partite, bool partita_ok)
{
	const dw_oi_conti k = {avvii, partite, partita_ok};
	if (O.g.avvii == avvii && O.g.partite == partite && O.g.partita_ok == partita_ok)
		return;
	uint64_t t0 = proc_us();
	dw_oi_fs *fs = dwi_fs(DW_OI_CLIENT);
	bool ok = fs && dw_oi_client_conti(fs, dw_oi_cartelle_psvita(), &O.g, &k);
	O.cambi++; /* la pagina guarda anche avvii */
	uint32_t us = (uint32_t)(proc_us() - t0);
	dwi_log("avvii=%u partite=%u partita_ok=%d (%s): %s in %u,%u ms", (unsigned)avvii, (unsigned)partite, partita_ok ? 1 : 0,
	        perche, ok ? "salvato" : "NON salvato", (unsigned)(us / 1000), (unsigned)(us / 100 % 10));
}

/* I plugin nuovi fra le voci di O.g si sono visti partire? */
static bool plugin_visti(void)
{
	dw_oi_dwboot s;
	if (!O.visti)
		O.visti = (!dw_oi_cambia(&O.g, DW_OI_DWPS) || O.dwps == DWO_DWPS_ATTIVO) &&
		          (!dw_oi_cambia(&O.g, DW_OI_DWBOOT) ||
		           (O.registro_adesso && dwi_dwboot_leggi(&s) && dw_oi_dwboot_sorveglia(&s, DW_DWBOOT_NUMERO, 0)));
	return O.visti;
}

/* R12: avvii si può rimettere a zero? Guarda adesso, se i plugin non si sono ancora visti */
static bool vale_come_riuscito(void) { return !dw_oi_plugin_da_vedere(&O.g) || plugin_visti(); }

bool dwo_dwboot_acceso(void) { return O.registro_adesso; }

void dwo_dwps(dwo_dwps_esito esito, int codice)
{
	static const char *const ESITI[] = {"non attivo", "saltato", "attivo quello vecchio, manca il riavvio", "attivo quello nuovo"};
	_Static_assert(sizeof(ESITI) / sizeof(ESITI[0]) == DWO_DWPS_ATTIVO + 1, "ESITI: uno per dwo_dwps_esito");
	O.dwps = esito;
	if (O.da_provare)
		dwi_log("dwps: %s (0x%x)", ESITI[esito], (unsigned)codice);
	aggiorna_attivo(); /* senza niente in sospeso restituisce la memoria di dwi_sha_file */
}

/* ------------------------------------------------------------ avvio */

/* segno di ux0:data/dreamware-ota rimasto: Dreamware è aperto, niente è in corso né in attesa */
static void segno_via(const char *p, const char *cosa)
{
	if (dw_oi_rimozione_ok(DW_OI_CLIENT, p) && sceIoRemove(p) >= 0)
		DW_LOGI("ota: avvio: %s: tolto", cosa);
}

void dwo_avvio(bool tieni_in_prova, const char *dwps_pending, bool (*dwps_salta)(void *ctx, const char *testo), int boot_fail)
{
	uint64_t t0 = proc_us();
	O.tieni_in_prova = tieni_in_prova;
	dwi_log_chi_sono(DW_VERSIONE_TESTO);
	O.registro_adesso = dwi_dwboot_di_adesso(0);
	segno_via(DW_OTA_IN_CORSO, "segno aggiornamento.in_corso rimasto");
	segno_via(DW_OTA_RIPRISTINA, "richiesta di ripristino di dwboot rimasta");
	sceIoRemove(AUTOBOOT_SKIP); /* Dreamware riaperto: l'uscita alla LiveArea non vale più */
	sceIoRemove(SETTINGS_OPEN); /* appena aperto: non è dietro le Impostazioni */
	dw_oi_richiesta r;
	dwi_richiesta_esito q = dwi_richiesta_prendi(&r);
	const bool giornale = dwi_esiste(DW_OI_GIORNALE) || dwi_esiste(DW_OI_GIORNALE ".tmp");
	if (q != DWI_RICHIESTA_NESSUNA)
		dwi_log("avvio: richiesta.txt ancora qui: DRMW00002 non l'ha letta%s", q == DWI_RICHIESTA_NON_TOLTA ? " (NON tolta)" : "");
	if (!giornale && !dwi_esiste(DW_OTA_IN_PROVA) && !dwi_esiste(DW_OI_PRECEDENTE) && !dwi_esiste(DW_OI_PRECEDENTE_NUOVA)) {
		uint32_t us = (uint32_t)(proc_us() - t0);
		DW_LOGI("ota: avvio: nessun aggiornamento in sospeso (%u,%u ms)", (unsigned)(us / 1000), (unsigned)(us / 100 % 10));
		return;
	}
	dw_oi_client_esito e;
	dw_oi_client_avvio_in in;
	memset(&in, 0, sizeof(in));
	in.richiesta_rimasta = q != DWI_RICHIESTA_NESSUNA;
	in.dwps_pending = dwps_pending;
	in.dwps_salta = dwps_salta;
	if (boot_fail >= DW_BOOT_FAIL_MAX) { /* dwboot non è partito, o ha rinunciato; se invece ha appena aperto Dreamware va bene */
		dw_oi_dwboot s;
		in.dwboot_fermo = !O.registro_adesso || !dwi_dwboot_leggi(&s) || s.rinuncia;
		dwi_log("boot_fail a %d: dwboot %s", boot_fail, in.dwboot_fermo ? "non ha aperto Dreamware" : "ha aperto Dreamware");
	}
	if (valuta(&in, &e)) {
		bool l = false; /* passaggio fermato dall'utente */
		if (dwi_esiste(DW_AGG_EBOOT)) { /* senza DRMW00002 dwo_passa torna subito: niente attesa */
			dwi_fondo(true); /* un'immagine prima del lancio: vedi dwi_apri_app */
			l = attesa_sorveglianza();
		}
		if (l)
			dwi_log("L premuto: niente passaggio (giornale %s)", dw_oi_fase_nome(O.g.fase));
		if (l || !dwo_passa(e.modo, e.causa)) {
			const bool prova = O.g.fase == DW_OI_PROVA, ok = O.g.fase == DW_OI_OK;
			dwi_fondo(false); /* Dreamware si apre come sempre */
			if (O.msg == DW_OI_M_NESSUNO && !(l && ok))
				O.finestra = true; /* L, o lancio rifiutato: lo si può chiedere dal menu */
			O.non_visti_detto = true; /* un avviso basta */
			if (prova)
				O.resta = RESTA_PROVA; /* questo avvio funziona: può ancora confermare la versione nuova */
			if (l && (prova || ok)) { /* l'utente tiene la versione: il ritorno non riparte alla prossima apertura */
				conti_salva("L premuto", 0, O.g.partite, true);
				O.da_provare = dw_oi_plugin_da_provare(&O.g);
			}
		}
	}
	aggiorna_attivo();
	uint32_t us = (uint32_t)(proc_us() - t0);
	DW_LOGI("ota: avvio: %s in %u,%u ms", O.attivo ? "aggiornamento in sospeso" : "fatto", (unsigned)(us / 1000),
	        (unsigned)(us / 100 % 10));
}

/* ------------------------------------------------------------ ciclo del menu */

void dwo_imposta(const dwo_ganci *g)
{
	O.ganci = *g;
	O.nel_menu = true;
}

/* in PROVA: manca ancora un plugin nuovo? */
static bool plugin_mancano(void) { return !O.visti && dw_oi_plugin_da_vedere(&O.g); }

/* Plugin nuovi non ancora visti: si guarda ogni 2 s fino a 15 s di menu (almeno una volta, anche se un'altra finestra ha
 * preso più tempo), poi lo si dice, una volta per avvio (T5 5.3). false = niente "aggiornato" né conferma (R12). Alla
 * terza apertura ci pensa avvii. */
static bool passo_plugin(uint64_t ora, uint64_t menu_da)
{
	if (!plugin_mancano())
		return true;
	if (ora < menu_da + DW_OI_MESSAGGIO_US || ora < O.guarda_us)
		return false;
	O.guarda_us = ora + PLUGIN_OGNI_US;
	if (plugin_visti()) {
		dwi_log("plugin nuovi visti partire");
		return true;
	}
	if (ora < menu_da + PLUGIN_FINE_US || O.msg != DW_OI_M_NESSUNO) /* prima quello che aspetta lo sblocco */
		return false;
	O.guarda_us = UINT64_MAX; /* non cambia più */
	O.cambi++;
	dw_oi_dwboot s;
	dwi_dwboot_leggi(&s);
	dwi_log("plugin nuovi NON visti, avvio %u: dwps %s; dwboot %d (atteso %d), registro di questa accensione %s, sorveglianza %s",
	        (unsigned)O.g.avvii, O.dwps == DWO_DWPS_ATTIVO ? "sì" : "no", s.numero, DW_DWBOOT_NUMERO,
	        O.registro_adesso ? "sì" : "no", s.sorveglia && !s.fermo ? "sì" : "no");
	if (O.non_visti_detto) /* passaggio non riuscito all'avvio: l'avviso c'è già stato */
		return false;
	O.non_visti_detto = true;
	if (O.g.avvii <= 1)
		messaggio_metti(DW_OI_M_RIAVVIA, NULL);
	else
		O.finestra = true;
	return false;
}

/* versione nuova da confermare: messaggio a 5 s, conferma a 90 s dall'avvio o dall'ultimo risveglio (5.6) */
static void passo_prova(uint64_t ora, uint64_t menu_da)
{
	uint64_t da = O.risveglio_us > menu_da ? O.risveglio_us : menu_da;
	if (!passo_plugin(ora, menu_da))
		return;
	if (!O.saluto && O.msg == DW_OI_M_NESSUNO && ora >= menu_da + DW_OI_MESSAGGIO_US) {
		O.saluto = true;
		if (!O.g.mostrato)
			messaggio_metti(DW_OI_M_AGGIORNATO, O.g.a.versione);
	}
	if (ora < da + DW_OI_CONFERMA_US || ora < O.riprova_us)
		return;
	dw_oi_fs *fs = dwi_fs(DW_OI_CLIENT);
	bool ok = fs && dw_oi_client_conferma(fs, dw_oi_cartelle_psvita(), &O.g);
	dwi_log("conferma dopo %u,%u s: %s", (unsigned)((ora - da) / 1000000), (unsigned)((ora - da) / 100000 % 10),
	        ok ? "versione confermata (OK)" : "NON scritta, riprovo fra 10 s");
	if (ok) {
		O.da_provare = dw_oi_plugin_da_provare(&O.g); /* in OK si contano ancora le partite */
		O.resta = RESTA_NIENTE;
		aggiorna_attivo();
		return;
	}
	O.riprova_us = ora + RIPROVA_CONFERMA_US;
	if (!O.piena && O.msg == DW_OI_M_NESSUNO) {
		O.piena = true;
		messaggio_metti(DW_OI_M_PIENA, NULL);
	}
}

/* metà aggiorna rimandata (DRMW00002 era viva, un tentativo non riuscito o una preparazione finita a metà) */
static void passo_chiudi(uint64_t ora)
{
	O.riprova_us = ora + RIPROVA_CHIUDI_US;
	if (agg_viva())
		return;
	dw_oi_client_esito e;
	if (O.resta == RESTA_VALUTA) {
		valuta(NULL, &e);
	} else {
		dw_oi_fs *fs = dwi_fs(DW_OI_CLIENT);
		if (!fs)
			return;
		dw_oi_client_avvio_in in;
		memset(&in, 0, sizeof(in));
		in.serie = DW_SERIE;
		in.aggiorna_chiusa = chiusa_menu;
		memset(&e, 0, sizeof(e));
		dw_oi_client_chiudi(fs, dw_oi_cartelle_psvita(), &in, &O.g, &e);
		prendi_esito(&e);
	}
	dwi_log("metà aggiorna rimandata: %s", O.resta == RESTA_NIENTE ? "fatta, aggiornamento chiuso" : "ancora da finire");
	aggiorna_attivo();
}

/* "Aggiornamento non finito", Apri o Più tardi: si passa a Dreamware Aggiornamento appena si può */
static void passo_finestra(void)
{
	O.finestra = false;
	O.apri = O.ganci.finestra(false);
	dwi_log("finestra \"Aggiornamento non finito\": %s", O.apri ? "Apri" : "Più tardi");
}

/* Giornale ed elenco illeggibili: si buttano solo se lo chiede l'utente (R6). Con "Più tardi" la finestra torna al
 * prossimo avvio, o dalla pagina Aggiornamenti (dwo_continua). */
static void passo_buttare(void)
{
	O.buttare = false;
	bool si = O.ganci.finestra(true);
	dwi_log("finestra \"Aggiornamento non riconosciuto\": %s", si ? "Togli" : "Più tardi");
	if (!si)
		return;
	dw_oi_fs *fs = dwi_app_chiusa(DW_AGG_TITLEID, 500) ? dwi_fs(DW_OI_CLIENT) : NULL;
	bool ok = fs && dw_oi_client_scarta_illeggibile(fs, dw_oi_cartelle_psvita(), DW_SERIE, &O.g);
	dwi_log("giornale illeggibile: %s", ok ? "tolto, con scarico/ e precedente/" : "NON tolto");
	if (!ok)
		O.ganci.messaggio(true, ott_testo(lng_lingua(), OTT_T_NON_TOLTO));
}

void dwo_passo_menu(uint64_t ora, uint64_t menu_da, unsigned risvegli, bool bloccato)
{
	if (!O.attivo)
		return;
	if (!O.risvegli_noti || risvegli != O.risvegli) {
		if (O.risvegli_noti)
			O.risveglio_us = ora;
		O.risvegli_noti = true;
		O.risvegli = risvegli;
	}
	if (O.resta == RESTA_PROVA) {
		if (!O.apri && !O.finestra) /* prima la risposta alla finestra e l'eventuale passaggio */
			passo_prova(ora, menu_da);
	} else if (O.resta != RESTA_NIENTE && ora >= O.riprova_us) {
		passo_chiudi(ora);
	}
	/* dietro la schermata di blocco nessuno legge: messaggi e finestra dopo lo sblocco */
	if (bloccato || !O.nel_menu)
		return;
	if (O.msg != DW_OI_M_NESSUNO) {
		messaggio_mostra();
	} else if (O.finestra) {
		passo_finestra();
	} else if (O.buttare) {
		passo_buttare();
	} else if (O.apri && !O.ganci.occupato(false)) {
		O.apri = false;
		O.vale = dwi_giornale_leggi(&O.g) == 1;
		dwo_passa(DW_OI_MODO_MENU, DW_OI_CAUSA_NESSUNA);
	} else {
		return;
	}
	aggiorna_attivo();
}

bool dwo_messaggio_in_arrivo(void)
{
	return O.attivo && (O.msg != DW_OI_M_NESSUNO || (O.resta == RESTA_PROVA && !O.saluto && !O.g.mostrato &&
	                                                 !(O.non_visti_detto && plugin_mancano())));
}

/* ------------------------------------------------------------ partite e uscite (T5 5.2) */

/* O.g è il giornale di adesso? In PROVA è già in memoria, in OK si rilegge (e poi giornale_fine restituisce la memoria).
 * Falso in ogni altro caso: con la metà aggiorna da rimettere O.g serve ancora. */
static bool giornale_qui(void)
{
	if (O.resta == RESTA_PROVA)
		return true;
	if (O.resta != RESTA_NIENTE || !O.da_provare)
		return false;
	int r = dwi_giornale_leggi(&O.g);
	if (r == 1)
		return true;
	dwi_log("partita: giornale %s", r == 0 ? "assente" : "non letto");
	O.da_provare = r < 0; /* assente: l'ha tolto un'installazione non riuscita */
	dwi_libera();
	return false;
}

static void giornale_fine(void)
{
	O.da_provare = dw_oi_plugin_da_provare(&O.g);
	if (O.resta != RESTA_PROVA)
		dwi_libera();
}

void dwo_prima_di_giocare(void)
{
	O.contata = false;
	if (!giornale_qui())
		return;
	O.contata = dw_oi_plugin_da_provare(&O.g);
	O.avvii_prima = O.g.avvii;
	O.partite_prima = O.g.partite;
	conti_salva("partita", vale_come_riuscito() ? 0 : O.g.avvii, O.g.partite + (O.contata ? 1u : 0u), O.g.partita_ok);
	giornale_fine();
}

void dwo_dopo_partita(bool buona)
{
	if (!O.contata || !giornale_qui())
		return;
	O.contata = false;
	if (buona && (!dw_oi_cambia(&O.g, DW_OI_DWPS) || O.dwps == DWO_DWPS_ATTIVO))
		conti_salva("partita finita bene", O.g.avvii, 0, plugin_visti()); /* un dwboot non partito resta da provare */
	else /* anche avvii: un tentativo di collegarsi non fa valere questo avvio */
		conti_salva("partita che non conta", O.avvii_prima, O.partite_prima, O.g.partita_ok);
	giornale_fine();
}

void dwo_uscita_pulita(void)
{
	if (O.resta != RESTA_PROVA || O.g.avvii == 0)
		return;
	if (vale_come_riuscito())
		conti_salva("uscita voluta", 0, O.g.partite, O.g.partita_ok);
	else
		dwi_log("uscita voluta: plugin nuovi non visti, avvii resta %u", (unsigned)O.g.avvii);
}

bool dwo_dati_nuovi(void)
{
	const bool qui = O.vale; /* già in memoria */
	const int r = qui ? 1 : dwi_giornale_leggi(&O.g);
	const bool si = dw_oi_dati_nuovi(r, &O.g, DW_FORMATO_DATI);
	if (!qui)
		dwi_libera();
	return si;
}

/* ------------------------------------------------------------ esito per la pagina (T6 6.1 e 7) */

static void esito_inizia(void) { memset(&O.esito, 0, sizeof(O.esito)); } /* PRONTA, niente da dire */

/* Segna il tipo e la riga dei messaggi e dà la frase breve */
static const char *no(dwo_tipo tipo, dw_ota_avviso avviso, int testo)
{
	O.esito.tipo = tipo;
	O.esito.avviso = avviso;
	return ott_testo(lng_lingua(), testo);
}

/* pronto.txt per primo: una cartella a metà non deve mai sembrare pronta */
static void pacchetto_togli(void)
{
	dwi_togli_verificato(DW_OTA_PRONTO);
	dwi_togli_verificato(DW_OTA_SCARICO_MANIFESTO);
}

/* Il pacchetto non è più buono: via pronto.txt e manifest.txt, così la pagina non lo propone più e si riscarica */
static const char *riscarica(int testo)
{
	pacchetto_togli();
	return no(DWO_RISCARICA, DW_OTA_AV_RISCARICA, testo);
}

/* Questa versione da qui non si installerà mai: via tutta scarico/ */
static const char *a_mano(void)
{
	dwi_togli_verificato(DW_OTA_PRONTO);
	bool vuota = dwi_svuota(DW_OTA_SCARICO);
	dwi_log("da installare a mano: scarico/ %s", vuota ? "svuotata" : "NON svuotata del tutto");
	return no(DWO_A_MANO, DW_OTA_AV_A_MANO, OTT_T_MSG_NON_VALIDO);
}

/* Dreamware è libero di chiudersi? */
static const char *occupato(bool installazione)
{
	const char *p = O.nel_menu ? O.ganci.occupato(installazione) : ott_testo(lng_lingua(), OTT_T_PERCHE_APRE);
	if (p) {
		O.esito.tipo = DWO_NON_ADESSO;
		O.esito.avviso = DW_OTA_AV_OCCUPATO;
	}
	return p;
}

static const char *spazio(int64_t libero, uint64_t serve)
{
	if (libero >= 0 && (uint64_t)libero >= serve)
		return NULL;
	O.esito.servono = serve;
	O.esito.liberi = libero < 0 ? 0 : (uint64_t)libero;
	dwi_log("spazio: servono %llu MB, liberi %lld", (unsigned long long)((serve + OTT_MB - 1) / OTT_MB),
	        (long long)(libero < 0 ? -1 : libero / (int64_t)OTT_MB));
	return no(DWO_NON_ADESSO, libero < 0 ? DW_OTA_AV_SCHEDA_ERRORE : DW_OTA_AV_SPAZIO, OTT_T_PERCHE_PIENA);
}

const dwo_esito *dwo_esito_ultimo(void) { return &O.esito; }

/* ------------------------------------------------------------ installazione */

/* il pacchetto di scarico/, verificato da capo (passo 2 della sezione 5.1) */
typedef struct {
	uint8_t testo[DW_OTA_MANIFESTO_MAX], firma[DW_OTA_FIRMA_MAX];
	size_t testo_n, firma_n;
	dw_ota_pronto pronto;
	dw_ota_stato stato;
	dw_ota_manifesto m; /* vale solo con DW_OTA_PK_BUONO */
	dw_ota_verifica_out esito;
	dw_ota_avviso avviso; /* perché non è buono: riga della sezione 7 */
} pacchetto;

static dw_ota_pacchetto non_letto(pacchetto *k, dw_ota_avviso avviso)
{
	k->avviso = avviso;
	return DW_OTA_PK_NON_LETTO;
}

/* pronto.txt da solo: basta per il sottotitolo */
static dw_ota_pacchetto pronto_leggi(dw_ota_pronto *p)
{
	char t[DW_OTA_PRONTO_TESTO_MAX];
	size_t n = 0;
	int r = dwi_leggi_file(DW_OTA_PRONTO, t, sizeof(t), &n);
	if (r == DW_OI_FS_ASSENTE)
		return DW_OTA_PK_ASSENTE;
	bool ok = r == 0 && dw_ota_pronto_leggi(t, n, p);
	/* senza pronto.txt si è letto il suo .tmp a metà (corrente mancata scrivendolo la prima volta): i file ci sono, è un
	 * download da riprendere e manifest.txt deve restare. Il .tmp lo toglie il prossimo scaricamento */
	if (r == 0 && !ok && !dwi_esiste(DW_OTA_PRONTO)) {
		dwi_log("installazione: pronto.txt a metà: download da riprendere");
		return DW_OTA_PK_ASSENTE;
	}
	if (!ok)
		dwi_log("installazione: pronto.txt %s (0x%08x)", r == 0 ? "non valido" : "non letto", (unsigned)r);
	return r != 0 ? DW_OTA_PK_NON_LETTO : ok ? DW_OTA_PK_DA_VERIFICARE : DW_OTA_PK_RIFIUTATO;
}

/* Senza memoria Mbed TLS dice "firma non valida", e un pacchetto buono sparirebbe: si guarda prima se ce n'è. */
static bool memoria_c_e(size_t n)
{
	volatile uint8_t *p = (volatile uint8_t *)malloc(n);
	if (!p)
		return false;
	p[0] = 0; /* senza, il compilatore può togliere malloc e free */
	free((void *)p);
	return true;
}

/* Il pacchetto passa la verifica adesso? RIFIUTATO solo se lo dice lei o se un file manca davvero: chi chiama allora lo
 * toglie. Un errore di lettura o di memoria è NON_LETTO, e non si tocca niente (R6). */
static dw_ota_pacchetto pacchetto_verifica(pacchetto *k)
{
	k->avviso = DW_OTA_AV_RISCARICA;
	dw_ota_pacchetto p = pronto_leggi(&k->pronto);
	if (p == DW_OTA_PK_NON_LETTO)
		return non_letto(k, DW_OTA_AV_SCHEDA_ERRORE);
	if (p != DW_OTA_PK_DA_VERIFICARE)
		return p;
	int rm = dwi_leggi_file(DW_OTA_SCARICO_MANIFESTO, k->testo, sizeof(k->testo), &k->testo_n),
	    rf = dwi_leggi_file(DW_OTA_SCARICO_FIRMA, k->firma, sizeof(k->firma), &k->firma_n);
	if (rm != 0 || rf != 0) {
		dwi_log("installazione: manifest.txt o manifest.sig non letti (0x%08x, 0x%08x)", (unsigned)rm, (unsigned)rf);
		/* rifiutato solo se manca davvero almeno uno dei due e nessuno ha dato errore */
		return (rm == 0 || rm == DW_OI_FS_ASSENTE) && (rf == 0 || rf == DW_OI_FS_ASSENTE)
		           ? DW_OTA_PK_RIFIUTATO
		           : non_letto(k, DW_OTA_AV_SCHEDA_ERRORE);
	}
	/* lo stato della verifica lo legge ota_stato_vita.c con sceIo diretto: prima la guardia (R10) */
	static const char *const STATO[] = {DW_OTA_SERIE_VISTA, DW_OTA_SERIE_VISTA ".tmp", DW_OTA_REVOCATE,
	                                    DW_OTA_REVOCATE ".tmp"};
	for (size_t i = 0; i < sizeof(STATO) / sizeof(STATO[0]); i++)
		if (!dw_oi_lettura_ok(DW_OI_CLIENT, STATO[i]))
			return non_letto(k, DW_OTA_AV_SCHEDA_ERRORE);
	if (!dwo_stato_leggi(&k->stato, DW_SERIE, false)) {
		dwi_log("installazione: stato della verifica non letto");
		return non_letto(k, DW_OTA_AV_SCHEDA_ERRORE);
	}
	dw_ota_chiave ch[DW_OTA_CHIAVI_MAX];
	dw_ota_verifica_in in;
	memset(&in, 0, sizeof(in));
	if (!memoria_c_e(VERIFICA_MEMORIA) || dw_ota_chiavi_compilate(DW_BUILD_SVILUPPO != 0, ch, &in.n_chiavi) != DW_OK) {
		dwi_log("installazione: verifica non fatta: memoria insufficiente");
		return non_letto(k, DW_OTA_AV_MEMORIA);
	}
	in.chiavi = ch;
	in.stato = &k->stato;
	in.serie_installata = DW_SERIE;
	in.modello = dwo_modello();
	in.sviluppo = DW_BUILD_SVILUPPO != 0;
	uint64_t t0 = proc_us();
	dw_ota_esito e = dw_ota_verifica(k->testo, k->testo_n, k->firma, k->firma_n, &in, &k->m, &k->esito);
	dwi_log("verifica: %s%s%s; id %s, chiave %s, serie %u, %u ms", dw_ota_esito_nome(e), k->esito.motivo[0] ? ", " : "",
	        k->esito.motivo, id8(k->esito.sha256),
	        k->esito.chiave >= 0 && (size_t)k->esito.chiave < in.n_chiavi ? dw_ota_ruolo_nome(ch[k->esito.chiave].ruolo)
	                                                                     : "nessuna",
	        e == DW_OTA_OK ? (unsigned)k->m.serie : 0u, (unsigned)((proc_us() - t0) / 1000));
	if (e == DW_OTA_OK)
		return DW_OTA_PK_BUONO;
	dw_ota_avviso av = dw_ota_avviso_verifica(e, k->m.serie, DW_SERIE, true);
	if (av == DW_OTA_AV_MEMORIA)
		return non_letto(k, av);
	if (av == DW_OTA_AV_A_MANO) /* serie minima, firmware o regole nuove: riscaricarla non servirebbe */
		k->avviso = av;
	return DW_OTA_PK_RIFIUTATO;
}

/* Frase per l'utente, o NULL se il pacchetto è buono; quello rifiutato si toglie */
static const char *pacchetto_no(pacchetto *k)
{
	switch (pacchetto_verifica(k)) {
	case DW_OTA_PK_BUONO:
		return NULL;
	case DW_OTA_PK_ASSENTE: /* un manifest.txt da solo è un download a metà, che riprende: niente da togliere */
		dwi_log("installazione: manca pronto.txt");
		return no(DWO_RISCARICA, DW_OTA_AV_RISCARICA, OTT_T_PERCHE_NIENTE);
	case DW_OTA_PK_NON_LETTO:
		return no(DWO_NON_ADESSO, k->avviso,
		          k->avviso == DW_OTA_AV_MEMORIA ? OTT_T_PERCHE_MEMORIA : OTT_T_PERCHE_LETTURA);
	default:
		return k->avviso == DW_OTA_AV_A_MANO ? a_mano() : riscarica(OTT_T_MSG_NON_VALIDO);
	}
}

/* Passo 1 della sezione 5.1: frase per l'utente, o NULL. serve = byte liberi, 0 = si guarderà dopo il piano. */
static const char *condizioni(bool forza, uint64_t serve)
{
	if (!dwo_scarico_libero()) {
		dwi_log("installazione rifiutata: c'è un aggiornamento aperto (giornale o versione.in_prova)");
		return no(DWO_NON_ADESSO, DW_OTA_AV_OCCUPATO, OTT_T_PERCHE_APERTO);
	}
	if (!dwi_esiste(DW_AGG_EBOOT)) {
		dwi_log("installazione rifiutata: DRMW00002 non installata");
		return no(DWO_NON_ADESSO, DW_OTA_AV_REINSTALLA, OTT_T_MSG_REINSTALLA);
	}
	if (!dwi_app_chiusa(DW_AGG_TITLEID, 500)) /* la riga nel registro la scrive lei */
		return no(DWO_NON_ADESSO, DW_OTA_AV_AGG_APERTA, OTT_T_PERCHE_CHIUDI_AGG);
	dw_oi_dwboot s;
	const bool letto = dwi_dwboot_leggi(&s);
	const dw_oi_dwboot_esito db = dw_oi_dwboot_valuta(letto ? &s : NULL, !letto && dwi_dwboot_manca(), DW_OI_DWBOOT_MINIMO);
	if (db != DW_OI_DWBOOT_PRONTO) {
		dwi_log("dwboot: %s (numero %d), serve almeno dwboot %d partito in questa accensione%s",
		        db == DW_OI_DWBOOT_MAI ? "mai partito su questa PSVITA, il registro non c'è"
		        : !letto               ? "registro non letto"
		        : s.futuro             ? "registro di un'accensione precedente"
		                               : "troppo vecchio",
		        s.numero, DW_OI_DWBOOT_MINIMO, forza ? ": vado avanti lo stesso (prova)" : "");
		/* senza la riga riavviare non serve, anche se il registro c'è (config.txt rifatto, dati di prima rimasti) */
		if (!forza)
			return db == DW_OI_DWBOOT_MAI || avv_guarda(O.registro_adesso, NULL) == AVV_DA_ATTIVARE
			                              ? no(DWO_NON_ADESSO, DW_OTA_AV_DWBOOT_MAI, OTT_T_PERCHE_DWBOOT_MAI)
			                              : no(DWO_NON_ADESSO, DW_OTA_AV_DWBOOT, OTT_T_PERCHE_DWBOOT);
	}
	dw_ota_condizioni c;
	dwo_condizioni_controlla(0, &c, NULL);
	if (c.batteria < DW_OTA_BATTERIA_MIN && !c.alimentatore) {
		dwi_log("installazione rifiutata: batteria %d%% senza caricatore", c.batteria);
		return no(DWO_NON_ADESSO, DW_OTA_AV_BATTERIA, OTT_T_PERCHE_BATTERIA);
	}
	return serve ? spazio(c.libero, serve) : NULL;
}

bool dwo_condizioni(uint64_t serve)
{
	esito_inizia();
	return condizioni(false, serve) == NULL;
}

/* Un programma della PSVITA comincia sempre con "SCE". Il rilascio finto di pubblica-prova.ps1 no: firma e impronte
 * tornano, ma al posto di Dreamware Aggiornamento non deve finirci mai. 1 = sì, 0 = no, < 0 = non letto (R6). */
static int programmi_veri(const dw_oi_giornale *g)
{
	static const char *const NOMI[] = {"eboot.bin", DW_OI_DWPS, DW_OI_DWBOOT};
	for (size_t i = 0; i < g->n_voci; i++)
		for (size_t k = 0; k < sizeof(NOMI) / sizeof(NOMI[0]); k++) {
			if (strcmp(g->voce[i].nome, NOMI[k]) != 0)
				continue;
			char p[128], inizio[3];
			snprintf(p, sizeof(p), DW_OTA_SCARICO "/%s/%s", dw_ota_app_nome(g->voce[i].app), NOMI[k]);
			SceUID fd = dw_oi_lettura_ok(DW_OI_CLIENT, p) ? sceIoOpen(p, SCE_O_RDONLY, 0) : -1;
			int n = fd < 0 ? fd : sceIoRead(fd, inizio, sizeof(inizio));
			if (fd >= 0)
				sceIoClose(fd);
			if (n != (int)sizeof(inizio) || memcmp(inizio, "SCE", sizeof(inizio)) != 0) {
				dwi_log("installazione rifiutata: %s non è un programma (0x%08x)", p, (unsigned)n);
				return n < 0 ? n : 0;
			}
		}
	return 1;
}

/* Passi 4-7 della sezione 5.1 con il pacchetto già verificato: frase per l'utente, o NULL = pronto a passare. */
static const char *prepara(dw_oi_fs *fs, const pacchetto *k)
{
	const dw_oi_cartelle *c = dw_oi_cartelle_psvita();
	char motivo[DW_OI_MOTIVO_MAX + 1];
	dw_oi_versione da;
	memset(&da, 0, sizeof(da));
	dw_strlcpy(da.versione, DW_VERSIONE, sizeof(da.versione));
	da.serie = DW_SERIE;
	da.formato_dati = DW_FORMATO_DATI;
	dw_oi_piano_esito pe = dw_oi_piano(fs, c, &k->m, k->esito.sha256, &k->pronto, &da, &O.g, motivo, sizeof(motivo));
	if (pe != DW_OI_PIANO_OK) {
		dwi_log("piano rifiutato: %s", motivo);
		return pe == DW_OI_PIANO_ERRORE        ? no(DWO_NON_ADESSO, DW_OTA_AV_SCHEDA_ERRORE, OTT_T_PERCHE_LETTURA)
		       : pe == DW_OI_PIANO_NON_AMMESSO ? a_mano()
		                                       : riscarica(OTT_T_PERCHE_ROVINATO);
	}
	int veri = programmi_veri(&O.g);
	if (veri <= 0)
		return veri < 0 ? no(DWO_NON_ADESSO, DW_OTA_AV_SCHEDA_ERRORE, OTT_T_PERCHE_LETTURA) : a_mano();
	uint64_t copie = dw_oi_byte_copie(&O.g);
	dw_ota_condizioni cd;
	dwo_condizioni_controlla(0, &cd, NULL);
	dwi_log("piano: %s (%u) -> %s (%u), %u file (%u aggiorna, %u dreamware), copie %llu KB, liberi %lld MB",
	        O.g.da.versione, (unsigned)O.g.da.serie, O.g.a.versione, (unsigned)O.g.a.serie, (unsigned)O.g.n_voci,
	        (unsigned)dw_oi_voci_app(&O.g, DW_OTA_APP_AGGIORNA), (unsigned)dw_oi_voci_app(&O.g, DW_OTA_APP_DREAMWARE),
	        (unsigned long long)(copie / 1024u), (long long)(cd.libero < 0 ? -1 : cd.libero / (1024 * 1024)));
	const char *pieno = spazio(cd.libero, copie + DW_OI_SPAZIO_MARGINE);
	if (pieno)
		return pieno;
	/* l'avviso dopo tutti i controlli (non lo si legge per niente) e prima di toccare qualunque file */
	const bool dwps = dw_oi_cambia(&O.g, DW_OI_DWPS) != NULL, dwboot = dw_oi_cambia(&O.g, DW_OI_DWBOOT) != NULL;
	if (dwps || dwboot) {
		bool si = O.ganci.delicato(dwps, dwboot, O.g.a.versione);
		dwi_log("aggiornamento delicato: cambia%s%s; %s", dwps ? " dwps" : "", dwboot ? " dwboot" : "",
		        si ? "si va avanti" : "fermato, il pacchetto resta pronto");
		if (!si)
			return no(DWO_RIMANDATA, DW_OTA_AV_NESSUNO, OTT_T_NIENTE);
		/* la pagina può restare aperta a lungo: R3 vale subito prima di toccare DRMW00002 */
		if (!dwi_app_chiusa(DW_AGG_TITLEID, 500))
			return no(DWO_NON_ADESSO, DW_OTA_AV_AGG_APERTA, OTT_T_PERCHE_CHIUDI_AGG);
	}
	dw_oi_rapporto r;
	memset(&r, 0, sizeof(r));
#if DW_BUILD_SVILUPPO
	if (g_prove && g_prove->solo_elenco) {
		g_prove->solo_elenco(fs, c, &O.g);
		return no(DWO_RIMANDATA, DW_OTA_AV_NESSUNO, OTT_T_NIENTE);
	}
	dwi_aggancio(g_prove ? g_prove->su_op : NULL, NULL, NULL);
#endif
	fs->k = 0; /* i numeri delle operazioni nel registro ripartono da 1 */
	uint64_t t0 = proc_us();
	dw_oi_prepara_esito e = dw_oi_prepara(fs, c, &O.g, &r);
	dwi_aggancio(NULL, NULL, NULL);
	unsigned ms = (unsigned)((proc_us() - t0) / 1000);
	if (e == DW_OI_PREP_PRONTO) {
		O.vale = true;
		dwi_log("preparazione finita in %u ms: PREPARATO, Dreamware Aggiornamento %s installata%s", ms, O.g.a.versione,
		        fs->usa_copia ? " (con le copie: rinomina rifiutata)" : "");
		return NULL;
	}
	dwi_log("preparazione non riuscita in %u ms (%s): %s", ms,
	        e == DW_OI_PREP_NIENTE      ? "nessun file delle app toccato"
	        : e == DW_OI_PREP_ANNULLATO ? "metà aggiorna rimessa com'era"
	                                    : "metà aggiorna ancora da rimettere",
	        r.motivo[0] ? r.motivo : "-");
	if (e == DW_OI_PREP_DA_CHIUDERE)
		rivaluta();
	return no(DWO_NON_RIUSCITA, DW_OTA_AV_NON_RIUSCITO,
	          e == DW_OI_PREP_NIENTE && (r.esito == DW_OI_E_SCRITTURA || r.codice == SCHEDA_PIENA) ? OTT_T_MSG_PIENA
	                                                                                              : OTT_T_MSG_NON_RIUSCITO);
}

/* Fine di dwo_installa e dwo_ripristina: true = pronti a passare; motivo = NULL o la frase. */
static bool finisci(const char *cosa, const char *motivo, char *perche, size_t cap)
{
	static const char *const TIPI[] = {"pronta", "rimandata", "non adesso", "non riuscita", "da riscaricare", "a mano"};
	_Static_assert(sizeof(TIPI) / sizeof(TIPI[0]) == DWO_A_MANO + 1, "TIPI: uno per dwo_tipo");
	if (perche && cap)
		dw_strlcpy(perche, motivo ? motivo : "", cap);
	if (!motivo)
		return true;
	dwi_log("%s: %s%s%s", cosa, TIPI[O.esito.tipo], motivo[0] ? ": " : "", motivo);
	aggiorna_attivo();
	return false;
}

bool dwo_installa(char *perche, size_t cap)
{
	bool forza = false;
#if DW_BUILD_SVILUPPO
	forza = g_prove && g_prove->forza;
#endif
	esito_inizia();
	const char *motivo = occupato(true);
	if (!motivo)
		motivo = condizioni(forza, 0);
	if (!motivo) {
		dw_oi_fs *fs = dwi_fs(DW_OI_CLIENT);
		pacchetto *k = fs ? (pacchetto *)calloc(1, sizeof(*k)) : NULL;
		motivo = k ? pacchetto_no(k) : no(DWO_NON_ADESSO, DW_OTA_AV_MEMORIA, OTT_T_PERCHE_MEMORIA);
#if DW_BUILD_SVILUPPO
		if (!motivo && g_prove && g_prove->prima_del_piano)
			g_prove->prima_del_piano();
#endif
		if (!motivo)
			motivo = prepara(fs, k);
		free(k);
	}
	if (!finisci("installazione", motivo, perche, cap))
		return false;
#if DW_BUILD_SVILUPPO
	if (g_prove && g_prove->pronta)
		g_prove->pronta();
#endif
	return true;
}

/* ------------------------------------------------------------ ritorno indietro a mano */

/* Il giornale di adesso in O.g, come dw_oi_giornale_carica. In PROVA e con una metà aggiorna da rimettere è già in
 * memoria e serve ancora: non si rilegge. */
static int giornale_adesso(void)
{
	if (O.vale && (O.resta == RESTA_PROVA || O.resta == RESTA_CHIUDI))
		return 1;
	int r = dwi_giornale_leggi(&O.g);
	O.vale = r == 1;
	return r;
}

/* c'è una versione precedente a cui tornare, con O.g appena letto? Non mentre si chiude un altro aggiornamento */
static bool precedente_c_e(dw_oi_fs *fs, char *v, size_t cap)
{
	return O.vale && (O.resta == RESTA_PROVA || O.resta == RESTA_NIENTE) &&
	       dw_oi_precedente(fs, dw_oi_cartelle_psvita(), &O.g, false, v, cap);
}

bool dwo_precedente(char *versione, size_t cap, bool *riavvio, bool *perde)
{
	char v[6] = "";
	dw_oi_fs *fs = dwi_fs(DW_OI_CLIENT);
	bool si = fs && giornale_adesso() == 1 && precedente_c_e(fs, v, sizeof(v));
	if (versione && cap)
		dw_strlcpy(versione, v, cap);
	if (riavvio)
		*riavvio = si && dw_oi_riavvio_dopo_ritorno(&O.g);
	if (perde)
		*perde = si && dw_oi_ritorno_perde(&O.g);
	fine_lettura();
	return si;
}

bool dwo_ripristina(char *perche, size_t cap)
{
	char v[6] = "";
	esito_inizia();
	const char *motivo = occupato(false);
	dw_oi_fs *fs = motivo ? NULL : dwi_fs(DW_OI_CLIENT);
	if (!motivo && !fs)
		motivo = no(DWO_NON_ADESSO, DW_OTA_AV_MEMORIA, OTT_T_PERCHE_MEMORIA);
	if (!motivo && (giornale_adesso() != 1 || !precedente_c_e(fs, v, sizeof(v))))
		motivo = no(DWO_NON_ADESSO, DW_OTA_AV_SENZA_PRECEDENTE, OTT_T_PERCHE_PRECEDENTE);
	if (!motivo && !dwi_esiste(DW_AGG_EBOOT))
		motivo = no(DWO_NON_ADESSO, DW_OTA_AV_REINSTALLA, OTT_T_MSG_REINSTALLA);
	if (!motivo && !dwi_app_chiusa(DW_AGG_TITLEID, 500))
		motivo = no(DWO_NON_ADESSO, DW_OTA_AV_AGG_APERTA, OTT_T_PERCHE_CHIUDI_AGG);
	if (!finisci("ritorno indietro a mano", motivo, perche, cap))
		return false;
	dwi_log("ritorno indietro a mano: alla versione %s", v);
	return true;
}

/* ------------------------------------------------------------ pagina Aggiornamenti (T6 3 e 6.2) */

/* righe 10-14: il pacchetto di scarico/. verifica = false: solo pronto.txt */
static void situazione_pacchetto(dw_ota_disco *d, bool verifica)
{
	dw_ota_pronto p;
	if (!verifica) {
		d->pacchetto = pronto_leggi(&p);
		d->pacchetto_serie = d->pacchetto == DW_OTA_PK_DA_VERIFICARE ? p.serie : 0;
		return;
	}
	pacchetto *k = (pacchetto *)calloc(1, sizeof(*k));
	if (!k) {
		d->pacchetto = DW_OTA_PK_NON_LETTO;
		return;
	}
	d->pacchetto = pacchetto_verifica(k);
	if (d->pacchetto == DW_OTA_PK_BUONO &&
	    (memcmp(k->pronto.manifesto, k->esito.sha256, DW_SHA256_SIZE) != 0 || k->pronto.serie != k->m.serie)) {
		dwi_log("installazione: pronto.txt è di un altro manifesto"); /* il piano lo rifiuterebbe */
		d->pacchetto = DW_OTA_PK_RIFIUTATO;
	}
	if (d->pacchetto == DW_OTA_PK_BUONO) {
		d->pacchetto_serie = d->manifesto_serie = k->m.serie;
		dw_strlcpy(d->pacchetto_versione, k->m.versione, sizeof(d->pacchetto_versione));
	} else if (d->pacchetto == DW_OTA_PK_ASSENTE) {
		/* download a metà: la firma la riguarda CERCA prima di riprendere */
		char motivo[8];
		if (dwi_leggi_file(DW_OTA_SCARICO_MANIFESTO, k->testo, sizeof(k->testo), &k->testo_n) == 0 &&
		    dw_ota_manifesto_analizza(k->testo, k->testo_n, false, &k->m, motivo, sizeof(motivo)))
			d->manifesto_serie = k->m.serie;
	}
	free(k);
}

bool dwo_situazione(dw_ota_disco *d, const dw_ota_ricorda *r, bool verifica)
{
	const dw_oi_cartelle *c = dw_oi_cartelle_psvita();
	memset(d, 0, sizeof(*d));
	d->serie_installata = DW_SERIE;
	d->canale = dwo_rete_possibile();
	d->ora = dw_clock_now_unix();
	d->ricorda = r;
	dw_oi_fs *fs = dwi_fs(DW_OI_CLIENT);
	if (!fs)
		return false; /* senza memoria il giornale sembrerebbe illeggibile */
	d->giornale = giornale_adesso();
	if (d->giornale == 1) {
		d->fase = O.g.fase;
		d->fermo = O.g.fermo;
		d->avvii = O.g.avvii;
		if (O.resta == RESTA_CHIUDI && d->fase != DW_OI_RIPRISTINATO)
			d->fase = DW_OI_ANNULLATO; /* anche un giornale da buttare (VPK messo a mano) è una chiusura da finire */
		d->precedente = precedente_c_e(fs, NULL, 0);
		d->plugin_non_visti = O.resta == RESTA_PROVA && O.guarda_us == UINT64_MAX && plugin_mancano();
	} else if (d->giornale < 0) {
		d->elenco = dw_oi_elenco_carica(fs, c, &O.g);
		d->scartabile = !d->elenco && dw_oi_client_scartabile(fs, c, DW_SERIE, &O.g);
	}
	d->al_lavoro = O.resta == RESTA_CHIUDI || O.resta == RESTA_VALUTA;
	d->aggiorna_aperta = agg_viva();
	d->in_prova = dwi_esiste(DW_OTA_IN_PROVA);
	d->aggiorna_installata = dwi_esiste(DW_AGG_EBOOT);
	/* con un aggiornamento aperto scarico/ è suo, e senza DRMW00002 non si installa niente: lì non si guarda */
	if ((d->giornale == 0 || (d->giornale == 1 && d->fase == DW_OI_OK)) && !d->in_prova && d->aggiorna_installata)
		situazione_pacchetto(d, verifica);
	fine_lettura();
	return true;
}

void dwo_pacchetto_togli(void)
{
	if (!dwo_scarico_libero())
		return;
	dwi_log("pacchetto in scarico/ superato o non valido: tolti pronto.txt e manifest.txt");
	pacchetto_togli();
	fine_lettura();
}

void dwo_continua(void)
{
	dw_ota_disco d;
	if (!O.nel_menu)
		return;
	if (!dwo_situazione(&d, NULL, false)) {
		O.ganci.messaggio(true, ott_testo(lng_lingua(), OTT_T_PERCHE_MEMORIA));
		return;
	}
	switch (dw_ota_scegli(&d).schermata) {
	case DW_OTA_SC_NON_FINITO:
		passo_finestra();
		break;
	case DW_OTA_SC_ILLEGGIBILE:
		passo_buttare();
		break;
	case DW_OTA_SC_CHIUSURA_FERMA:
		dwi_log("chiusura dell'aggiornamento di prima: riprova l'utente");
		rivaluta();
		break;
	default:
		return; /* intanto è cambiato qualcosa: chi chiama rilegge */
	}
	aggiorna_attivo();
}

unsigned dwo_cambi(void) { return O.cambi; }

/* ------------------------------------------------------------ passaggio a Dreamware Aggiornamento (5.3) */

static void passaggio_via(void) /* richiesta e segno tolti: nessun passaggio in corso */
{
	dwi_togli_verificato(DW_OI_RICHIESTA);
	dwi_togli_verificato(DW_OTA_IN_CORSO);
}

bool dwo_passa(dw_oi_modo modo, dw_oi_causa causa)
{
	char da[48];
	snprintf(da, sizeof(da), "Dreamware %s, %s%s%s", DW_VERSIONE, dw_oi_modo_nome(modo),
	         causa != DW_OI_CAUSA_NESSUNA ? " " : "", causa != DW_OI_CAUSA_NESSUNA ? dw_oi_causa_nome(causa) : "");
	if (!dwi_esiste(DW_AGG_EBOOT)) {
		dwi_log("passaggio a DRMW00002 (%s) fermato: non è installata", da);
		messaggio_metti(DW_OI_M_REINSTALLA, NULL);
		if (O.nel_menu && modo == DW_OI_MODO_INSTALLA)
			rivaluta();
		return false;
	}
	if (!dwi_richiesta_scrivi(modo, causa, O.vale ? O.g.id : NULL) || !dwi_segno_scrivi(da)) {
		passaggio_via();
		dwi_log("passaggio a DRMW00002 (%s) fermato: richiesta.txt o segno non scritti", da);
		messaggio_metti(DW_OI_M_PIENA, NULL);
		if (O.nel_menu && modo == DW_OI_MODO_INSTALLA) /* PREPARATO con la metà aggiorna nuova: si rimette */
			rivaluta();
		return false;
	}
	dwi_log("passaggio a DRMW00002: %s, id %s", da, O.vale ? id8(O.g.id) : "nessuno");
	if (O.nel_menu) {
		sceIoRemove(AUTOBOOT_SKIP); /* può averlo messo main.c (dwboot_check): da qui dwboot deve sorvegliare */
		O.ganci.chiudi(da);
		dwi_fondo(true); /* vita2d ha appena restituito il suo schermo */
	}
	int r1 = 0, r2 = 0;
	if (dwi_apri_app(DW_AGG_URI, &r1, &r2))
		sceKernelExitProcess(0); /* R3: chi lancia esce subito */
	passaggio_via();
	dwi_log("lancio di DRMW00002 rifiutato (0x%08x, 0x%08x): richiesta e segno tolti%s", (unsigned)r1, (unsigned)r2,
	        O.nel_menu ? ", esco (dwboot riapre Dreamware)" : "");
	if (O.nel_menu)
		sceKernelExitProcess(0); /* grafica e rete già chiuse */
	return false;
}

/* ------------------------------------------------------------ R8 */

bool dwo_scarico_libero(void)
{
	if (O.resta != RESTA_NIENTE || O.finestra || O.apri || dwi_esiste(DW_OTA_IN_PROVA))
		return false;
	if (!dwi_esiste(DW_OI_GIORNALE) && !dwi_esiste(DW_OI_GIORNALE ".tmp"))
		return true;
	int r = dwi_giornale_leggi(&O.g);
	bool libero = dw_oi_scarico_libero(r == 1 ? &O.g : NULL, r < 0);
	dwi_libera(); /* niente in sospeso: la memoria non serve */
	return libero;
}

#if DW_BUILD_SVILUPPO
void dwo_prova_dimentica(void)
{
	O.resta = RESTA_NIENTE;
	O.msg = DW_OI_M_NESSUNO;
	O.finestra = O.apri = O.buttare = O.da_provare = false;
	aggiorna_attivo();
}
#endif
