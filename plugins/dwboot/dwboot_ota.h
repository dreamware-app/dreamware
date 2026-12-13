/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — segni degli aggiornamenti OTA condivisi fra dwboot (plugins/dwboot/main.c), il client
 * (vita/client), Dreamware Aggiornamento (DRMW00002, vita/aggiorna) e i test sul PC
 * (core/tests/test_otaprova.c). Strada B di research_notes/Aggiornamenti OTA.
 *
 * Nessun include e nessuna funzione della libreria C: dwboot si compila con -nostdlib -fno-builtin.
 * Niente NULL: i puntatori si confrontano con 0.
 *
 * Cartella ux0:data/dreamware-ota (DW_OTA_DIR), tre segni a nomi fissi:
 * - aggiornamento.in_corso: lo scrive il client prima di aprire DRMW00002. Prima riga: µs
 *   dall'accensione (sceKernelGetSystemTimeWide, lo stesso orologio in ogni processo e nella shell);
 *   righe seguenti libere, per esempio "rtc=..." e "da=...". Finché è recente (meno di
 *   DW_OTA_IN_CORSO_MAX_US, 2 minuti) dwboot non riapre Dreamware, ma da solo vale solo per i primi
 *   DW_OTA_SEGNO_SOLO_SCANS controlli dopo la chiusura di Dreamware: se DRMW00002 non compare
 *   (lancio non riuscito, crash prima di main) dwboot fa come prima (dw_ota_attesa). Da dwboot 13 il
 *   segno conta solo finché non si sa niente di DRMW00002: viva (anche sospesa) = mai Dreamware sopra,
 *   chiusa davvero = Dreamware dopo 5-7 controlli (DW_OTA_AGG_FINE_SCANS). Lo tolgono DRMW00002 alla fine, il
 *   suo guardiano, il client se il lancio fallisce e il client a ogni avvio.
 * - versione.in_prova: versione di Dreamware non ancora confermata (nelle prove lo scrive "otaprova
 *   crashavvio"). Con questo segno, dopo 3 riaperture senza un minuto di funzionamento (o con la
 *   riapertura rifiutata per 10 secondi), dwboot apre DRMW00002 per il ripristino invece di fermarsi
 *   (al massimo un ripristino comparso per accensione; un'apertura persa si può ritentare al crash dopo).
 * - ripristina.richiesta: la scrive solo dwboot ("dwboot\ns=<secondi dall'accensione>\n") subito
 *   prima di aprire DRMW00002 per il ripristino; DRMW00002 la legge e la toglie, e la accetta solo se
 *   fresca (dw_ota_ripristina_fresca). Vale solo nell'accensione che l'ha scritta: la tolgono anche
 *   dwboot all'accensione e il client a ogni avvio e prima di "otaprova seconda".
 */
#ifndef DW_DWBOOT_OTA_H
#define DW_DWBOOT_OTA_H

/* numero di dwboot nella prima riga di dwboot.log ("dwboot 15: partito, apertura attiva": il client legge il
 * numero dall'inizio; la versione di Dreamware non c'è, resta fuori dai byte di dwboot). Un dwboot nuovo conta
 * solo dopo un riavvio. 12 = build di misura (le regole di 11 più le righe "misura: "); 13 = correzione dopo la
 * misura: app sospesa o chiusa, crash con il messaggio di Sony, aperture perse (dw_app_stato e seguenti);
 * 14 = rifinitura di 13 dopo le prove sulla Slim: dopo l'OK al messaggio di crash si apre al primo controllo
 * con Dreamware chiuso, ma non prima del 2º controllo dal crash visto, e con il messaggio giù anche per la
 * shell (dw_crash_su_aspetta); la prima verifica dell'apertura che segue un crash si fa dopo 3 controlli invece
 * di 10 (DW_RIPROVA_SCANS_DOPO_OK); un nuovo tentativo rimandato per il messaggio di Sony si ricontrolla a ogni
 * controllo (dw_rimando); 15 = rifinitura di 14 dopo le prove sulla Slim: dopo l'OK al messaggio di crash la
 * prima apertura si fa alla 3ª assenza contata dall'OK, come una chiusura normale (dw_riapri), ~2-3 s dopo OK; 16 = le
 * regole di 15, e in più toglie la schermata di blocco di Sony (dwboot_blocco.h).
 * Numero d'interfaccia, non la versione di Dreamware (DW_VERSIONE, generata da CMake): il client lo confronta
 * con quello nel registro (DW_DWBOOT_MINIMO, avviso di un dwboot più vecchio), quindi cresce solo quando
 * cambia dwboot. */
#define DW_DWBOOT_NUMERO 16
#ifdef DW_PROVA_DWBOOT
/* varianti di prova (solo sviluppo, CMakeLists.txt principale): numero vero + 100 */
enum { DW_DWBOOT_NUMERO_PROVA = DW_DWBOOT_NUMERO + 100 };
#undef DW_DWBOOT_NUMERO
#define DW_DWBOOT_NUMERO DW_DWBOOT_NUMERO_PROVA
#endif
/* il client vuole almeno questo nel registro per le prove della strada B (10 = prima della revisione, con
 * le regole vecchie; 11 e 12 hanno le stesse regole, da 13 a 16 le correggono senza cambiare i segni) */
#define DW_DWBOOT_MINIMO 11

/* dwboot 16: boot_fail si alza appena parte, prima di aspettare la shell, non più solo quando l'apertura riesce. Così conta anche
 * una shell che va in crash nei primi secondi: alla quarta accensione non si apre niente, e un aggiornamento in prova torna indietro
 * (dw_oi_client_avvio_in.dwboot_fermo). Se poi dwboot non apre Dreamware (SELECT, un'altra app, lancio rifiutato) rimette quello di
 * prima. scripts/controlla-plugin.ps1 ferma un dwboot dal 16 in poi senza questo #define.
 * Valore da scrivere, o -1 = non scrivere. letto: 1 = valore è quello del file, 0 = il file non c'è, -1 = non si legge. */
#define DW_DWBOOT_CONTA_PRIMA 1
#define DW_BOOT_FAIL_MAX 3
/* fine della riga con cui dwboot dice che per questo non apre Dreamware: il client la cerca (dw_oi_dwboot_stato) */
#define DW_RIGA_RINUNCIA "niente apertura (Dreamware lo azzera)"
static inline int dw_conta_prima(int on, int eboot, int letto, int valore)
{
	return on && eboot && letto >= 0 && valore < DW_BOOT_FAIL_MAX ? valore + 1 : -1;
}

/* Righe di misura di dwboot 12 ("[s,d s] misura: ..."): solo osservazione, nessuna decisione. dwboot 13
 * non le scrive più; il client le salta ancora nei conteggi del riepilogo (dw_riga_misura), per un
 * registro di dwboot 12 letto prima del riavvio. */
#define DW_MISURA "misura: "

/* 1 se una riga di dwboot.log, con o senza l'istante "[s,d s] " davanti, è una riga di misura. */
static inline int dw_riga_misura(const char *riga)
{
	if (riga == 0)
		return 0;
	if (riga[0] == '[') {
		int i = 1;
		while (riga[i] != '\0' && riga[i] != ']')
			i++;
		if (riga[i] != ']' || riga[i + 1] != ' ')
			return 0;
		riga += i + 2;
	}
	const char *p = DW_MISURA;
	for (int i = 0; p[i] != '\0'; i++)
		if (riga[i] != p[i])
			return 0;
	return 1;
}

#define DW_AGG_TITLEID "DRMW00002"
#define DW_AGG_NOME "Dreamware Aggiornamento"
#define DW_AGG_URI "psgm:play?titleid=" DW_AGG_TITLEID
#define DW_AGG_EBOOT "ux0:app/" DW_AGG_TITLEID "/eboot.bin"
#define DW_DREAMWARE_TITLEID "DRMW00001"
#define DW_DREAMWARE_URI "psgm:play?titleid=" DW_DREAMWARE_TITLEID

/* flag di sceAppMgrLaunchAppByUri: 0x20000 provato dalla shell (dwboot, vitacompanion); 0xFFFFF
 * provato dal client verso settings_dlg:, verso psgm:play da un'app non ancora provato (secondo
 * psp2/appmgr.h del VitaSDK con un flag diverso da 0x20000 si apre la LiveArea dell'app, non l'app) */
#define DW_LANCIO_FLAG 0x20000
#define DW_LANCIO_FLAG_RIPIEGO 0xFFFFF

#define DW_OTA_DIR "ux0:data/dreamware-ota"
#define DW_OTA_IN_CORSO DW_OTA_DIR "/aggiornamento.in_corso"
#define DW_OTA_IN_PROVA DW_OTA_DIR "/versione.in_prova"
#define DW_OTA_RIPRISTINA DW_OTA_DIR "/ripristina.richiesta" /* la scrive solo dwboot */
/* Stato della verifica dei manifesti, nella stessa cartella (specifica OTA tappa 2, punto 5): li scrive
 * il client con il salvataggio sicuro (.tmp, cancella, rinomina: vita/common/ota_stato_vita.c), oggi
 * solo con "otaprova manifesto salva=1"; dwboot non li tocca. */
#define DW_OTA_SERIE_VISTA DW_OTA_DIR "/serie_vista.txt" /* "stabile=N" e "prova=N" */
#define DW_OTA_REVOCATE DW_OTA_DIR "/revocate.txt"       /* "revoca=<64 esadecimali>", al massimo 64 */
/* Scaricamento (specifica OTA tappa 3, punto 4): i file cambiati arrivano in scarico/<app>/<nome> (app
 * "dreamware" o "aggiorna", nome dell'elenco chiuso; "<nome>.part" mentre arriva), accanto manifest.txt e
 * manifest.sig così come sono arrivati e pronto.txt (dw/ota_piano.h) quando tutto è verificato. Oggi li
 * scrive solo "otaprova scarica" (sviluppo); la tappa 4 li installerà. dwboot non li tocca. */
#define DW_OTA_SCARICO DW_OTA_DIR "/scarico"
#define DW_OTA_SCARICO_MANIFESTO DW_OTA_SCARICO "/manifest.txt"
#define DW_OTA_SCARICO_FIRMA DW_OTA_SCARICO "/manifest.sig"
#define DW_OTA_PRONTO DW_OTA_SCARICO "/pronto.txt"

#define DW_OTA_IN_CORSO_MAX_US 120000000ULL /* 2 minuti */
#define DW_OTA_RIPRISTINA_MAX_S 300ULL      /* richiesta di ripristino: valida per 5 minuti */

/* ---- dwboot 13: un'app che manca dall'elenco delle app è sospesa o chiusa? ----
 * Misura di dwboot 12 sul 3.65 (docs/OSSERVAZIONI.md, "dwboot 12 di misura"), sempre coerente:
 * - app sospesa (standby, tasto PS, Impostazioni di Sony davanti): manca dall'elenco, ma
 *   sceAppMgrGetIdByName(&pid, titolo) trova il suo processo e sceAppMgrGetNameById(ultimo pid visto)
 *   dà ancora il titolo;
 * - app chiusa davvero (uscita, passaggio all'altra app, fine): per nome 0x80802012 e ultimo pid
 *   0x80802002, già al primo controllo;
 * - crash: il processo resta (per nome e per ultimo pid) finché c'è il messaggio d'errore di Sony; sparisce
 *   quando l'utente preme OK;
 * - un'app che parte si trova per nome un controllo prima che compaia in elenco (con un pid provvisorio,
 *   diverso da quello che avrà in elenco, e l'ultimo pid ancora sparito: l'unico caso misto misurato).
 * Valori misurati: ricerca per nome riuscita = ritorno 0x0 e pid > 0; ultimo pid vivo = ritorno 0x0 e il
 * titolo; tutto il resto non è mai stato visto. */
#define DW_APPMGR_NON_TROVATA ((int)0x80802012u) /* sceAppMgrGetIdByName: app o processo non trovato */
#define DW_APPMGR_PID_SPARITO ((int)0x80802002u) /* sceAppMgrGetNameById sul pid di un processo finito */

#define DW_APP_CHIUSA 0  /* processo sparito: chiusa davvero */
#define DW_APP_VIVA 1    /* in elenco, o fuori dall'elenco con il processo ancora vivo */
#define DW_APP_INCERTA 2 /* codici mai visti: si fa come dwboot 11 (come se mancasse) */

/* nome letto sull'ultimo pid (sceAppMgrGetNameById) */
#define DW_NOME_ALTRO 0  /* il titolo di un'altra app (pid riusato) */
#define DW_NOME_STESSO 1 /* il titolo dell'app */
#define DW_NOME_VUOTO 2  /* nome vuoto */

/* Stato di un'app. in_lista: è nell'elenco delle app; r_nome e pid_nome: ritorno e pid di
 * sceAppMgrGetIdByName; ultimo_noto: un pid dell'app è stato visto in elenco; r_ultimo: ritorno di
 * sceAppMgrGetNameById su quel pid; ultimo_nome: DW_NOME_*.
 * - Viva solo con i valori misurati: ricerca per nome riuscita (0x0 e pid > 0), oppure 0x0 per nome e
 *   l'ultimo pid che dà ancora il titolo.
 * - Chiusa solo con 0x80802012 per nome e in più l'ultimo pid mai visto, sparito (0x80802002), oppure letto
 *   con nome vuoto o di un'altra app.
 * - Tutto il resto incerta, cioè come dwboot 11. Per Dreamware incerta è la parte sicura (la riapertura di
 *   un Dreamware vivo lo riporta davanti, prova 5a); per DRMW00002 la parte sicura è viva (mai Dreamware
 *   sopra l'aggiornamento, entro il tetto dei ~40 minuti): con viva_se_dubbio, se una delle due ricerche
 *   la trova ancora (ritorno >= 0, o l'ultimo pid col titolo) conta viva. */
static inline int dw_app_stato(int in_lista, int r_nome, int pid_nome, int ultimo_noto, int r_ultimo, int ultimo_nome,
                               int viva_se_dubbio)
{
	if (in_lista)
		return DW_APP_VIVA;
	int ultimo_vivo = ultimo_noto && r_ultimo == 0 && ultimo_nome == DW_NOME_STESSO;
	if (r_nome == 0 && (pid_nome > 0 || ultimo_vivo))
		return DW_APP_VIVA; /* sospesa, nelle Impostazioni, in crash col messaggio su, o appena partita */
	if (r_nome == DW_APPMGR_NON_TROVATA &&
	    (!ultimo_noto || r_ultimo == DW_APPMGR_PID_SPARITO || (r_ultimo == 0 && ultimo_nome != DW_NOME_STESSO)))
		return DW_APP_CHIUSA;
	if (viva_se_dubbio && (r_nome >= 0 || (ultimo_noto && r_ultimo >= 0 && ultimo_nome == DW_NOME_STESSO)))
		return DW_APP_VIVA;
	return DW_APP_INCERTA;
}

/* Controlli di fila senza Dreamware dopo questo (la riapertura la decide dw_riapri): contano solo quelli con
 * Dreamware chiuso o incerto; vivo fuori dall'elenco (sospeso, Impostazioni, messaggio di crash) azzera. */
static inline int dw_assenze(int absent, int stato_dreamware)
{
	return stato_dreamware == DW_APP_VIVA ? 0 : absent + 1;
}

/* Riaprire Dreamware adesso (o aprire il ripristino)? absent: dw_assenze, contato questo controllo.
 * Sempre dopo DW_ASSENZE_SCANS assenze di fila: al risveglio per un attimo l'app non c'è, e un Dreamware vivo
 * fuori dall'elenco (sospeso, Impostazioni, messaggio di crash di Sony su) azzera il conto. Dopo un crash visto
 * le assenze cominciano quando l'utente preme OK (il processo in crash sparisce): la prima apertura (riapertura
 * o ripristino) arriva al 3º controllo con Dreamware chiuso, ~2-3 s dopo OK, come una chiusura normale; con
 * Dreamware incerto come dwboot 11 (dwboot 15).
 * Prove sulla Slim (docs/OSSERVAZIONI.md, "dwboot 13 sulla Slim" e "dwboot 14 sulla Slim", 2026-12-11): l'apertura
 * chiesta nello stesso secondo in cui il processo in crash sparisce si perde spesso, a qualunque distanza dal
 * crash (dwboot 13 al primo controllo dopo OK; dwboot 14 al primo ma non prima del 2º dal crash: persa 4 volte
 * su 5); il nuovo tentativo 3 controlli dopo è arrivato sempre (5 su 5) e la riapertura di una chiusura
 * normale (3ª assenza) funziona sempre. Se l'utente preme "Avvia" prima della 3ª assenza, Dreamware si trova
 * per nome (vivo), le assenze ripartono e dwboot non apre niente. */
#define DW_ASSENZE_SCANS 3
static inline int dw_riapri(int absent)
{
	return absent >= DW_ASSENZE_SCANS;
}

#define DW_RIAPERTURE_MAX 3 /* regola b): riaperture di fila senza un minuto di funzionamento, poi ripristino o basta */

/* Regola b): riaperture senza un minuto di funzionamento prima di questa chiusura. Un crash si conta quando
 * si vede (così conta anche se poi l'utente riapre Dreamware da solo con "Avvia") e la riapertura che lo segue
 * no; il crash che aspetta ancora la sua riapertura qui non conta, così i numeri restano quelli di dwboot 11:
 * ripristino al 4º crash dopo un riavvio, al 3º dopo exit. */
static inline unsigned dw_riaperture_prima(unsigned riaperture, int crash_da_riaprire)
{
	return crash_da_riaprire && riaperture > 0 ? riaperture - 1 : riaperture;
}

/* Crash di un'app con il messaggio di Sony su? r e cd_pid: ritorno e pid di
 * sceAppMgrGetCoredumpStateForShell (misura: 0x0 e il pid dell'app finché c'è il messaggio, 0x80802013
 * senza crash e dopo OK); pid_nome: pid trovato per nome (-1 se no); ultimo: ultimo pid visto in elenco
 * (-1 = mai). L'ultimo pid vale solo se la ricerca per nome non trova niente: se trova un altro processo
 * vivo, il crash è di un processo vecchio. */
static inline int dw_crash_app(int r, int cd_pid, int pid_nome, int ultimo)
{
	if (r != 0 || cd_pid <= 0)
		return 0;
	if (pid_nome > 0)
		return cd_pid == pid_nome;
	return ultimo > 0 && cd_pid == ultimo;
}

/* dwboot 14: prima di aprire dopo un crash visto (riapertura o ripristino, dw_riapri) si rilegge lo stato del
 * core dump. Con un messaggio di crash di Sony ancora su per la shell (cd_r 0x0: con il processo sparito mai
 * visto, misura M4) si aspetta un controllo senza consumare niente, al massimo DW_CRASH_SU_MAX_SCANS volte,
 * poi si apre lo stesso. attese: controlli già aspettati così dopo questo crash. Il ritorno della lettura va
 * nel registro, così un'apertura persa si può confrontare con lo stato del messaggio. */
#define DW_CRASH_SU_MAX_SCANS 3
static inline int dw_crash_su_aspetta(int cd_r, unsigned attese)
{
	return cd_r == 0 && attese < DW_CRASH_SU_MAX_SCANS;
}

/* Rete di sicurezza: controlli di fila con Dreamware vivo fuori dall'elenco senza nessun messaggio di crash
 * (lettura del core dump diversa da 0x0) e senza crash visto. Arrivati a DW_VIVO_MAX_SCANS, Dreamware conta
 * come incerto, cioè come dwboot 11 (3 assenze e riapertura: psgm:play su un Dreamware sospeso lo riporta
 * davanti, prova 5a). Contati in controlli riusciti: senza nosleep la shell in standby non gira.
 * n: conteggio di prima; in_lista e stato: Dreamware adesso; crash_visto: crash di Dreamware già visto;
 * cd_r: ritorno della lettura del core dump in questo controllo (diverso da 0 se non letta). */
#define DW_VIVO_MAX_SCANS 300 /* ~5 minuti */
static inline unsigned dw_vivo_fermo(unsigned n, int in_lista, int stato, int crash_visto, int cd_r)
{
	if (in_lista || stato != DW_APP_VIVA)
		return 0;
	if (crash_visto || cd_r == 0)
		return n; /* messaggio di crash su (anche di un pid diverso): non conta e non azzera */
	return n < DW_VIVO_MAX_SCANS ? n + 1 : n;
}

/* Aperture perse (dwboot 13): dopo un'apertura accettata (ritorno >= 0) di Dreamware o di DRMW00002 per il
 * ripristino, se l'app non compare dopo DW_RIPROVA_SCANS controlli, si apre di nuovo; al massimo
 * DW_RIPROVA_MAX volte in più per apertura, non contate come riaperture, e solo se l'app risulta chiusa
 * davvero. Comparsa: Dreamware in elenco o in crash (un Dreamware vivo fuori dall'elenco ferma il conto),
 * DRMW00002 in elenco o viva.
 * dwboot 14: l'apertura che segue un crash (riapertura dopo OK, o ripristino aperto dopo OK) si verifica la
 * prima volta dopo DW_RIPROVA_SCANS_DOPO_OK controlli: è quella che si perdeva (prove sulla Slim, T5), e con 10
 * controlli l'utente vedeva ~10 s di pagina LiveArea (dwboot 15 la tiene anche con l'apertura alla 3ª assenza
 * dall'OK, dw_riapri: se si perde ancora, il nuovo tentativo arriva ~5-6 s dopo OK). Un'app che parte si trova
 * per nome già un controllo prima di comparire in elenco (misura di dwboot 12), e un Dreamware vivo fuori
 * dall'elenco non consuma i controlli: 3 bastano. I nuovi tentativi, e tutte le altre aperture, si verificano dopo DW_RIPROVA_SCANS: una seconda
 * perdita avrebbe altre cause, e i tentativi coprono 3+10+10+10 = 33 controlli (40 le altre aperture). */
#define DW_RIPROVA_SCANS 10
#define DW_RIPROVA_SCANS_DOPO_OK 3
#define DW_RIPROVA_MAX 3
_Static_assert(DW_RIPROVA_SCANS_DOPO_OK >= 2 && DW_RIPROVA_SCANS_DOPO_OK <= DW_RIPROVA_SCANS,
               "verifica dopo un crash fra 2 controlli e quella normale");

/* Controlli d'attesa dopo l'apertura del ripristino (hold_scans di dw_ota_attesa; ROLLBACK_HOLD_SCANS in
 * plugins/dwboot/main.c): più di ogni verifica (DW_RIPROVA_SCANS_DOPO_OK non supera DW_RIPROVA_SCANS), così
 * un'apertura persa del ripristino si ripete prima che finisca l'attesa (altrimenti la regola a) riaprirebbe
 * Dreamware prima del nuovo tentativo). */
#define DW_RIPRISTINO_ATTESA_SCANS 15
_Static_assert(DW_RIPRISTINO_ATTESA_SCANS > DW_RIPROVA_SCANS, "attesa del ripristino più corta dei controlli di verifica");

#define DW_RIPROVA_ASPETTA 0  /* ancora dentro i controlli d'attesa */
#define DW_RIPROVA_COMPARSA 1 /* l'app c'è: fine */
#define DW_RIPROVA_SI 2       /* riaprire adesso */
#define DW_RIPROVA_BASTA 3    /* tentativi finiti: come prima */

/* Controlli di verifica: DW_RIPROVA_SCANS_DOPO_OK per la prima verifica di un'apertura che segue un crash
 * (dopo_crash), DW_RIPROVA_SCANS per le altre aperture e per i nuovi tentativi (prove: aperture in più già
 * fatte). */
static inline unsigned dw_riprova_soglia(int dopo_crash, unsigned prove)
{
	return dopo_crash && prove == 0 ? DW_RIPROVA_SCANS_DOPO_OK : DW_RIPROVA_SCANS;
}

/* comparsa: l'app c'è in questo controllo; scans: controlli contati dall'ultima apertura, questo compreso;
 * prove: aperture in più già fatte; soglia: controlli di verifica (dw_riprova_soglia; 0 o più di
 * DW_RIPROVA_SCANS vale DW_RIPROVA_SCANS, come dwboot 13). */
static inline int dw_riprova(int comparsa, unsigned scans, unsigned prove, unsigned soglia)
{
	if (comparsa)
		return DW_RIPROVA_COMPARSA;
	if (soglia == 0 || soglia > DW_RIPROVA_SCANS)
		soglia = DW_RIPROVA_SCANS;
	if (scans < soglia)
		return DW_RIPROVA_ASPETTA;
	return prove < DW_RIPROVA_MAX ? DW_RIPROVA_SI : DW_RIPROVA_BASTA;
}

/* Nuovo tentativo (DW_RIPROVA_SI) con un messaggio di crash di Sony: un crash non riconosciuto come di
 * Dreamware (prova T9), o di un'altra app. cd_r: lettura del core dump adesso; su_prima: il messaggio era su
 * al controllo di prima. Con il messaggio su il tentativo si rimanda e si ricontrolla al controllo dopo (dwboot
 * 13: dopo un'altra verifica intera, cioè da 1 a 10 s dopo OK); appena chiuso si aspetta ancora un controllo:
 * il crash qui non si conosce e può essere recente, così il tentativo parte almeno 2 controlli dopo l'ultimo con
 * il messaggio su (~1-2 s dopo OK; la prima apertura dopo un crash visto aspetta invece 3 assenze, dw_riapri di
 * dwboot 15: qui si tratta già di un nuovo tentativo, regola rimasta quella di dwboot 14). Il rimando non
 * consuma tentativi. */
#define DW_RIMANDO_VIA 0    /* nuovo tentativo adesso */
#define DW_RIMANDO_SU 1     /* messaggio su: si rimanda, ricontrollo al prossimo controllo */
#define DW_RIMANDO_CHIUSO 2 /* messaggio appena chiuso: tentativo al prossimo controllo */
static inline int dw_rimando(int cd_r, int su_prima)
{
	if (cd_r == 0)
		return DW_RIMANDO_SU;
	return su_prima ? DW_RIMANDO_CHIUSO : DW_RIMANDO_VIA;
}

/* regola a) di dwboot, contata in controlli riusciti della lista delle app (uno al secondo) */
#define DW_OTA_UPD_GRACE_SCANS 3    /* DRMW00002 "presente" se vista in uno degli ultimi 3 controlli */
#define DW_OTA_SEGNO_SOLO_SCANS 10  /* il segno da solo vale per 10 controlli senza Dreamware */
#define DW_OTA_AGG_FINE_SCANS 5     /* DRMW00002 chiusa davvero: controlli prima di riaprire Dreamware (il
                                     * Dreamware aperto da lei si trova per nome prima che in elenco) */
#define DW_OTA_ATTESA_MAX_SCANS 2400 /* ~40 minuti senza Dreamware: oltre il guardiano più lungo
                                      * di DRMW00002 (1900 + 120 s di tempo attivo) */

#define DW_OTA_ATTESA_NO 0              /* nessun aggiornamento: come prima */
#define DW_OTA_ATTESA_SI 1              /* aggiornamento in corso: niente riapertura */
#define DW_OTA_ATTESA_SEGNO_IGNORATO 2  /* segno recente, ma DRMW00002 mai comparsa: come prima */
#define DW_OTA_ATTESA_TROPPO_LUNGA 3    /* oltre DW_OTA_ATTESA_MAX_SCANS: come prima */
#define DW_OTA_ATTESA_FINITA 4          /* DRMW00002 chiusa davvero: si riapre Dreamware come prima, senza
                                         * aspettare il segno */

/* Regola a): dwboot aspetta invece di riaprire Dreamware? upd_stato: stato di DRMW00002 (dw_app_stato);
 * upd_absent: controlli da quando DRMW00002 non è presente, in elenco o viva (1000 = mai vista);
 * upd_chiusa: controlli di fila con DRMW00002 chiusa; hold_scans: controlli d'attesa rimasti dopo
 * l'apertura del ripristino; segno_recente: aggiornamento.in_corso recente; upd_vista: DRMW00002
 * presente almeno una volta da quando Dreamware non c'è (o dall'apertura del ripristino); gone_scans:
 * controlli da quando Dreamware non c'è. Solo DW_OTA_ATTESA_SI ferma la riapertura; tutto il resto è il
 * comportamento di prima.
 * - DRMW00002 viva (in elenco o sospesa): mai Dreamware sopra, qualunque sia l'età del segno; resta solo
 *   il tetto dei ~40 minuti.
 * - Vista e poi chiusa davvero: DW_OTA_AGG_FINE_SCANS controlli, poi si riapre Dreamware (FINITA).
 * - Incerta, o chiusa e mai vista: le regole di dwboot 11 (segno nei primi 10 controlli, ripristino). */
static inline int dw_ota_attesa(int upd_stato, unsigned upd_absent, unsigned upd_chiusa, unsigned hold_scans,
                                int segno_recente, int upd_vista, unsigned gone_scans)
{
	if (gone_scans >= DW_OTA_ATTESA_MAX_SCANS)
		return DW_OTA_ATTESA_TROPPO_LUNGA;
	if (upd_stato == DW_APP_VIVA)
		return DW_OTA_ATTESA_SI;
	if (upd_stato == DW_APP_CHIUSA && upd_vista)
		return upd_chiusa < DW_OTA_AGG_FINE_SCANS ? DW_OTA_ATTESA_SI : DW_OTA_ATTESA_FINITA;
	if (upd_absent < DW_OTA_UPD_GRACE_SCANS || hold_scans > 0)
		return DW_OTA_ATTESA_SI;
	if (segno_recente)
		return upd_vista || gone_scans < DW_OTA_SEGNO_SOLO_SCANS ? DW_OTA_ATTESA_SI : DW_OTA_ATTESA_SEGNO_IGNORATO;
	return DW_OTA_ATTESA_NO;
}

/* Richiesta di ripristino di dwboot scritta a s secondi dall'accensione (ha_s: la riga "s=" c'era),
 * letta adesso a ora_s: valida solo se non viene dal futuro (accensione precedente) e ha meno di
 * DW_OTA_RIPRISTINA_MAX_S secondi. */
static inline int dw_ota_ripristina_fresca(int ha_s, unsigned long long s, unsigned long long ora_s)
{
	return ha_s && s <= ora_s && ora_s - s < DW_OTA_RIPRISTINA_MAX_S;
}

#define DW_OTA_SEGNO_ASSENTE 0
#define DW_OTA_SEGNO_RECENTE 1
#define DW_OTA_SEGNO_VECCHIO (-2)
#define DW_OTA_SEGNO_ILLEGGIBILE (-3)

/* Stato di un segno letto (b, n byte): all'inizio da 1 a 19 cifre decimali (µs dall'accensione),
 * subito dopo la fine dei dati, '\n' o '\r'. Più vecchio di t_min o più nuovo di now: vecchio
 * (di un'accensione precedente o scritto prima della partenza di dwboot); età >= max_us: vecchio.
 * Altrimenti recente, e l'età va in *eta_us (se eta_us non è 0). */
static inline int dw_ota_segno_stato(const char *b, int n, unsigned long long now, unsigned long long t_min,
                                     unsigned long long max_us, unsigned long long *eta_us)
{
	if (b == 0 || n <= 0)
		return DW_OTA_SEGNO_ILLEGGIBILE;
	unsigned long long t = 0;
	int i = 0;
	while (i < n && b[i] >= '0' && b[i] <= '9') {
		if (i >= 19)
			return DW_OTA_SEGNO_ILLEGGIBILE; /* 20 cifre o più: non sta in 64 bit con certezza */
		t = t * 10ULL + (unsigned long long)(b[i] - '0');
		i++;
	}
	if (i == 0)
		return DW_OTA_SEGNO_ILLEGGIBILE;
	if (i < n && b[i] != '\n' && b[i] != '\r')
		return DW_OTA_SEGNO_ILLEGGIBILE;
	if (t < t_min || t > now)
		return DW_OTA_SEGNO_VECCHIO;
	if (now - t >= max_us)
		return DW_OTA_SEGNO_VECCHIO;
	if (eta_us != 0)
		*eta_us = now - t;
	return DW_OTA_SEGNO_RECENTE;
}

#endif
