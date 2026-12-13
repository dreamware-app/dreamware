/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — installazione degli aggiornamenti OTA sulla PSVITA (tappe 4 e 5): il file system vero per il motore
 * del core (dw/ota_installa.h), i file piccoli della cartella ux0:data/dreamware-ota, il registro ota.log, lo
 * stato di dwboot e il controllo "l'altra app è chiusa". Specifica: piano_tappa4.md, sezioni 1, 2, 14 e 19.
 *
 * Lo usano il client (vita/client/ota_installa.c, con DW_OI_CLIENT) e Dreamware Aggiornamento
 * (vita/aggiorna/installa.c, con DW_OI_AGGIORNA). Ogni percorso passa dalla guardia di ota_percorsi.h: uno fuori
 * dall'elenco chiuso dà DWI_RIFIUTATO e una riga nel registro, mai una chiamata al sistema.
 *
 * Solo dal thread principale, mai durante una partita (R7). Uso tipico:
 *
 *	dw_oi_fs *fs = dwi_fs(DW_OI_CLIENT);              // NULL = memoria
 *	const dw_oi_cartelle *c = dw_oi_cartelle_psvita();
 *	static dw_oi_giornale g;                          // ~10 KB: mai sullo stack di un thread piccolo
 *	dw_oi_client_avvio(fs, c, &in, &g, &e);
 *	...
 *	dwi_libera();                                     // quando non serve più (circa 80 KB)
 */
#ifndef DW_VITA_OTA_INSTALLA_VITA_H
#define DW_VITA_OTA_INSTALLA_VITA_H

#include "ota_percorsi.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DWI_RIFIUTATO (-0x0D0D) /* percorso fuori dalla guardia */

/* ---- motore ---- */
/* Il file system della PSVITA per il motore, con l'identità di questo processo (decide la guardia e il nome nelle
 * righe di ota.log). La prima chiamata prende circa 80 KB (spazio di lavoro e buffer di lettura); le altre danno
 * lo stesso puntatore, con il conto delle operazioni che continua. NULL se manca la memoria. Ogni operazione e
 * ogni voce scrivono una riga in ota.log ("op 7: rinomina ... = 0x0 (3,1 ms)", "file 3/9 ..."); nella zona
 * critica la riga resta in memoria e si scrive dopo la rinomina (R5). */
dw_oi_fs *dwi_fs(dw_oi_chi chi);
/* Restituisce la memoria di dwi_fs (e scrive le righe in sospeso). */
void dwi_libera(void);

/* Richiami di chi usa il motore, dopo la riga del registro (NULL = nessuno): op dopo ogni operazione (us: quanto
 * è durata; con op->zona_critica niente I/O), voce prima di ogni file ("File i di n"). */
typedef void (*dwi_gancio_op)(void *ctx, const dw_oi_op *op, uint32_t us);
typedef void (*dwi_gancio_voce)(void *ctx, unsigned i, unsigned n, const dw_oi_voce *v, const dw_oi_stato_voce *s,
                                bool avanti);
void dwi_aggancio(dwi_gancio_op su_op, dwi_gancio_voce su_voce, void *ctx);

/* ---- file piccoli (serve dwi_fs riuscita) ---- */
/* Giornale: 1 letto, 0 non c'è, -1 illeggibile. */
int dwi_giornale_leggi(dw_oi_giornale *g);
bool dwi_giornale_salva(const dw_oi_giornale *g); /* R1: riletto */
bool dwi_elenco_leggi(dw_oi_giornale *g);

/* Un file intero in buf (al massimo cap byte, senza NUL): 0, DW_OI_FS_ASSENTE o errore. Per manifest.txt,
 * manifest.sig, pronto.txt, versione.txt e i file scritti con il salvataggio sicuro (se il file manca vale il suo
 * .tmp). Più lungo di cap = errore. */
int dwi_leggi_file(const char *p, void *buf, size_t cap, size_t *n);

/* R1: scrittura sicura riletta uguale / file (e .tmp) che alla fine non c'è più. */
bool dwi_salva_verificato(const char *p, const void *d, size_t n);
bool dwi_togli_verificato(const char *p);
/* Toglie una cartella con quello che contiene (solo i nomi ammessi); true se alla fine non c'è più. */
bool dwi_svuota(const char *dir);
/* Il file (o la cartella) c'è? Con un errore diverso da "non c'è" vale sì. */
bool dwi_esiste(const char *p);
/* SHA-256 e dimensione di un file: 0, DW_OI_FS_ASSENTE o errore. */
int dwi_sha_file(const char *p, uint64_t *byte, uint8_t sha[DW_SHA256_SIZE]);

/* ---- passaggio fra le due app ---- */
/* Client, subito prima del lancio: richiesta.txt (con t0a, rtc0 e pid di adesso), poi il segno
 * aggiornamento.in_corso (da: riga "da=", per il registro di dwboot). Tutte e due rilette (R1): con false chi
 * chiama le toglie (dwi_togli_verificato) e non lancia. id NULL = zeri (modo menu con giornale illeggibile). */
bool dwi_richiesta_scrivi(dw_oi_modo modo, dw_oi_causa causa, const uint8_t id[DW_SHA256_SIZE]);
bool dwi_segno_scrivi(const char *da);
/* DRMW00002, all'avvio: legge richiesta.txt e la toglie subito. */
typedef enum {
	DWI_RICHIESTA_NESSUNA = 0,
	DWI_RICHIESTA_BUONA,      /* letta, di meno di 10 minuti fa, tolta */
	DWI_RICHIESTA_VECCHIA,    /* tolta, da ignorare */
	DWI_RICHIESTA_ILLEGGIBILE, /* tolta, da ignorare */
	DWI_RICHIESTA_NON_TOLTA,  /* da ignorare: un'azione si ripeterebbe a ogni apertura */
} dwi_richiesta_esito;
dwi_richiesta_esito dwi_richiesta_prendi(dw_oi_richiesta *r);

/* versione.in_prova (il motore lo scrive e lo toglie già da solo: servono agli strumenti) */
bool dwi_in_prova_scrivi(const dw_oi_giornale *g);
bool dwi_in_prova_togli(void);

/* R3: l'app è chiusa davvero (sceAppMgrGetIdByName: 0x80802012)? Aspetta al massimo attesa_ms, guardando ogni
 * 100 ms; un codice mai visto vale "aperta". */
bool dwi_app_chiusa(const char *titleid, unsigned attesa_ms);

/* Apre l'altra app (psgm:play?titleid=...). Chi chiama esce subito con sceKernelExitProcess: r1 e r2 sono i codici
 * dei due lanci, rifiutati tutti e due = niente aperto.
 * Due lanci a 10 ms, e un'immagine già sullo schermo (dwi_fondo), perché da solo il lancio si può perdere con 0x0:
 * alla prima apertura dell'altra app dopo un'accensione, chiesta da un processo che non ha ancora mostrato niente, la
 * shell si ferma a "La seguente applicazione sarà chiusa" e la richiesta cade quando chi lancia esce (misura M3,
 * OSSERVAZIONI "Aggiornamenti OTA, tappa 4"). */
bool dwi_apri_app(const char *uri, int *r1, int *r2);
/* true: fondo grigio scuro, lo stesso di Dreamware Aggiornamento, per chi non ha ancora la grafica; false: lo toglie
 * e restituisce la memoria (2 MB di CDRAM), prima di vita2d. Senza memoria non fa niente. */
void dwi_fondo(bool si);

/* ---- registri ---- */
/* Riga "[s,d s] cliente|aggiorna <testo>" in ota.log (con sync) e nel registro di Dreamware. Al massimo
 * DW_OI_LOG_MAX byte, poi ota.log.1. Funziona anche prima di dwi_fs (allora dice "cliente"). Mai segreti. */
void dwi_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* Chi scrive, con versione e build ("Dreamware 0.2 (serie 2, build pubblica)"): la riga esce da sola prima della prima
 * riga di ogni apertura e in testa a ogni ota.log nuovo, così chi legge una segnalazione sa da dove viene. Da chiamare
 * all'avvio; senza niente da scrivere in ota.log non esce neanche questa. */
void dwi_log_chi_sono(const char *testo);
/* Righe rimaste in memoria nella zona critica: si scrivono adesso (lo fa già l'operazione seguente). */
void dwi_log_scrivi(void);
/* Le ultime righe di dwboot.log (al massimo 2 KB) in ota.log, prima di un riavvio che le cancellerebbe. */
void dwi_log_dwboot(void);
/* Stato di dwboot dal suo registro, adesso: false se il registro non si legge o non comincia come deve. */
bool dwi_dwboot_leggi(dw_oi_dwboot *s);
/* true solo se il registro non c'è proprio (per dw_oi_dwboot_valuta); un altro errore è no. */
bool dwi_dwboot_manca(void);
/* Il registro di dwboot è di questa accensione (dw_oi_registro_di_adesso, margine in µs)? Solo la data del file, non il
 * contenuto. Da chiamare all'avvio di Dreamware: dopo uno standby il conto non torna più. Data non letta = no. */
bool dwi_dwboot_di_adesso(uint64_t margine);

/* ---- tasti ---- */
/* Aspetta ms millisecondi guardando L ogni 20: true appena si vede premuto. Un tasto già premuto quando l'app si apre il
 * sistema non lo fa vedere finché non si lascia (misurato sulla Slim il 2026-12-12: L tenuto 10 s, nessun campione):
 * "L tenuto all'apertura" non esiste, conta solo una pressione nuova. */
bool dwi_attesa_l(uint32_t ms);

#endif
