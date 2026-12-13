/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — aggiornamenti OTA, tappa 3: il piano dello scaricamento, tutto puro (niente file né rete).
 * Specifica: research_notes/Aggiornamenti OTA/proposta.md (3.3, 4.3, 4.4, 5.6) e la specifica della
 * tappa 3 (punti 3 e 4).
 *
 *  - Indirizzi dei canali: il repository dei rilasci di ogni canale. Canale prova: il repository di chi
 *    sviluppa, da locale.txt (repo_prova), compilato sul PC e, sulla PSVITA, solo nelle build di sviluppo
 *    (DW_SVILUPPO, come la chiave di prova). Canale stabile: nessun indirizzo per ora (il repository vero
 *    non esiste ancora), quindi nessuna ricerca degli aggiornamenti stabili.
 *  - Il manifesto si prende da ".../releases/latest/download/manifest.txt" (e manifest.sig), i file dal
 *    tag scritto nel manifesto: ".../releases/download/<tag>/<asset>" (asset: dw_ota_nome_asset), così
 *    manifesto e file sono sempre della stessa uscita.
 *  - Condizioni (proposta 3.3, 4.4 punto 3): Wi-Fi collegato, batteria almeno al 50% o caricatore
 *    collegato, spazio libero su ux0 almeno 3 volte il pacchetto e mai meno di 32 MB. Le legge la
 *    PSVITA (vita/common/ota_condizioni.c), la regola è qui.
 *  - Stato "pronto" (scarico/pronto.txt sulla PSVITA): l'impronta del manifesto salvato accanto ai file
 *    scaricati e verificati, per la tappa 4 (installazione).
 */
#ifndef DW_OTA_PIANO_H
#define DW_OTA_PIANO_H

#include "dw/common.h"
#include "dw/ota_manifesto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* nomi fissi dei due file del manifesto nella Release (e nella cartella di scarico) */
#define DW_OTA_NOME_MANIFESTO "manifest.txt"
#define DW_OTA_NOME_FIRMA "manifest.sig"

/* ------------------------------------------------------------ indirizzi */

/* Repository dei rilasci del canale, "https://github.com/<proprietario>/<repository>" senza '/' finale,
 * oppure NULL: canale stabile per ora senza indirizzo; canale prova solo dove è compilato (PC e build di
 * sviluppo della PSVITA) e solo se locale.txt lo dice. */
const char *dw_ota_canale_repo(dw_ota_canale c);

/* Indirizzo stabile dell'ultima uscita: repo + "/releases/latest/download/" + nome (manifest.txt o
 * manifest.sig). false se repo non è un repository di github.com, se nome non è di soli
 * [A-Za-z0-9._-] o se cap non basta (out = ""). */
bool dw_ota_url_ultimo(const char *repo, const char *nome, char *out, size_t cap);

/* Indirizzo di un file dell'uscita del tag: repo + "/releases/download/" + tag + "/" + asset. Il tag
 * deve passare dw_ota_tag_ok e l'asset essere di soli [A-Za-z0-9._-] (dw_ota_nome_asset). false
 * altrimenti o se cap non basta (out = ""). */
bool dw_ota_url_asset(const char *repo, const char *tag, const char *asset, char *out, size_t cap);

/* ------------------------------------------------------------ cartella di scarico */

/* Suffisso del file che sta arrivando: scarico/<app>/<nome>.part, rinominato in <nome> quando dimensione e
 * SHA-256 tornano. */
#define DW_OTA_SUFFISSO_PART ".part"

/* Due file della stessa app che nella cartella di scarico finirebbero sullo stesso file: "X" e "X.part"
 * (il primo arriva come "X.part"), confrontati senza badare alle maiuscole come fa il file system di
 * ux0. L'elenco chiuso ammette nomi che finiscono con .part, quindi un manifesto così è valido ma non si
 * scarica. true con gli indici dei due file in *a ("X") e *b ("X.part"), che possono essere NULL. */
bool dw_ota_scontro_part(const dw_ota_manifesto *m, size_t *a, size_t *b);

/* ------------------------------------------------------------ condizioni */

#define DW_OTA_BATTERIA_MIN 50                     /* percentuale, senza caricatore */
#define DW_OTA_SPAZIO_MIN (32ull * 1024u * 1024u)  /* byte liberi su ux0, sempre almeno */
#define DW_OTA_SPAZIO_VOLTE 3u                     /* volte il pacchetto da scaricare */

typedef struct {
	bool wifi;          /* Wi-Fi collegato (indirizzo ottenuto) */
	int batteria;       /* percentuale 0..100, -1 = non letta */
	bool alimentatore;  /* caricatore collegato */
	int64_t libero;     /* byte liberi su ux0, -1 = non letti */
	uint64_t pacchetto; /* byte dei file da scaricare (0 = non ancora noti: vale il minimo) */
} dw_ota_condizioni;

typedef struct {
	bool wifi;                 /* Wi-Fi collegato */
	bool batteria;             /* almeno DW_OTA_BATTERIA_MIN % o caricatore collegato */
	bool spazio;               /* libero >= spazio_richiesto */
	bool tutte;                /* le tre insieme */
	uint64_t spazio_richiesto; /* dw_ota_spazio_richiesto(pacchetto) */
} dw_ota_condizioni_esito;

/* Spazio libero che serve: 3 volte il pacchetto, mai meno di 32 MB (senza traboccare). */
uint64_t dw_ota_spazio_richiesto(uint64_t pacchetto);

/* La regola: batteria o spazio non letti contano come insufficienti (il caricatore basta da solo). */
dw_ota_condizioni_esito dw_ota_condizioni_valuta(const dw_ota_condizioni *c);

/* ------------------------------------------------------------ stato "pronto" */

/* pronto.txt: a capo LF, una chiave per riga, in quest'ordine:
 *   formato=1
 *   manifesto=<64 esadecimali minuscole: SHA-256 di manifest.txt salvato accanto>
 *   canale=stabile|prova
 *   serie=N
 *   tag=TAG
 *   file=N          (file scaricati: quelli diversi dagli installati, 0..DW_OTA_FILE_MAX)
 *   byte=N          (loro byte, 0..DW_OTA_TOTALE_BYTE_MAX)
 * In lettura (l'ordine non conta): chiavi note una volta sola e tutte presenti, numeri senza zeri
 * iniziali, righe con altre chiavi [a-z_] ignorate (versioni successive), niente CR, spazi, righe vuote
 * o caratteri di controllo, l'ultima riga chiusa da LF, al massimo DW_OTA_PRONTO_TESTO_MAX byte. */
#define DW_OTA_PRONTO_TESTO_MAX 256u

typedef struct {
	uint8_t manifesto[DW_SHA256_SIZE];
	dw_ota_canale canale;
	uint32_t serie;
	char tag[DW_OTA_TAG_MAX + 1];
	uint32_t file;
	uint64_t byte;
} dw_ota_pronto;

/* Testo di pronto.txt: byte scritti (senza NUL) o 0 se p non è valido o cap non basta. */
size_t dw_ota_pronto_testo(const dw_ota_pronto *p, char *out, size_t cap);
/* Analisi severa di pronto.txt (len byte, senza NUL): true se valido. */
bool dw_ota_pronto_leggi(const char *testo, size_t len, dw_ota_pronto *p);

#ifdef __cplusplus
}
#endif

#endif /* DW_OTA_PIANO_H */
