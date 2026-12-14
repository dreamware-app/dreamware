/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — dopo uno standby: la partita c'è ancora? Il Wi-Fi è tornato?
 *
 * Solo le decisioni, senza rete né orologi: i numeri li porta chi chiama, così si provano sul PC
 * (test_risveglio.c). Misure da ricordare (OSSERVAZIONI, 2026-12-12): nello standby vero il tempo
 * del processo si ferma e il Wi-Fi cade; torna da solo in 4,4-5,5 s, e per i primi 0,4-1,7 s il
 * sistema dice ancora "collegato" ma non è vero.
 */
#ifndef DW_RISVEGLIO_H
#define DW_RISVEGLIO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------ la partita */

#define DW_RSV_CODA_MS 500     /* dopo il risveglio: pacchetti rimasti nel socket da prima, non contano */
#define DW_RSV_PACCHETTI 20u   /* pacchetti video nuovi che bastano: la PS5 manda ancora */
#define DW_RSV_MUTA_MS 1000     /* da qui, nessun pacchetto e invii che falliscono = il Wi-Fi è caduto */
#define DW_RSV_FALLITI 5u       /* invii falliti che bastano */
#define DW_RSV_MASSIMO_MS 10000 /* oltre, la PS5 non c'è più */

typedef enum {
	DW_RSV_NIENTE,  /* nessun risveglio da giudicare */
	DW_RSV_ASPETTA, /* non si sa ancora */
	DW_RSV_VIVA,    /* la PS5 manda ancora: si resta nel gioco (detto una volta sola) */
	DW_RSV_PERSA,   /* niente dalla PS5: si chiude (detto una volta sola) */
} dw_rsv_esito;

typedef struct {
	bool attivo;
	bool contati;       /* base presa, dopo DW_RSV_CODA_MS */
	uint64_t inizio_ms; /* risveglio */
	uint32_t base;      /* pacchetti video alla fine di DW_RSV_CODA_MS */
	uint32_t falliti;   /* invii falliti al risveglio */
} dw_risveglio;

/* Risveglio visto adesso. Un secondo risveglio ricomincia da capo. */
void dw_risveglio_inizia(dw_risveglio *r, uint64_t adesso_ms, uint32_t falliti);
/* Da chiamare a ogni giro della partita: senza un risveglio in corso è un confronto.
 * pacchetti = totale dei pacchetti video arrivati (cresce e può ricominciare da 0), falliti = degli invii falliti. */
dw_rsv_esito dw_risveglio_guarda(dw_risveglio *r, uint64_t adesso_ms, uint32_t pacchetti, uint32_t falliti);

/* ------------------------------------------------------------ il Wi-Fi */

/* stati di sceNetCtl: 0 scollegato, 1 si collega, 2 aspetta l'indirizzo, 3 collegato; < 0 non letto */
#define DW_WIFI_COLLEGATO 3

#define DW_WIFI_INCERTO_MS 2500u  /* dopo il risveglio "collegato" può non essere vero */
#define DW_WIFI_RITORNO_MS 10000u /* dopo il risveglio o l'accensione uno "scollegato" si aspetta */
#define DW_WIFI_ATTESA_MS 12000u  /* attesa più lunga */

typedef enum {
	DW_WIFI_PRONTO,
	DW_WIFI_ASPETTA,
	DW_WIFI_NO, /* scollegato davvero: si dice subito */
} dw_wifi_esito;

/* ms_sveglia = dal risveglio o dall'accensione (UINT32_MAX = tanto tempo fa); caduto = dopo il
 * risveglio lo si è già visto non collegato (o non c'è stato nessun risveglio); ms_attesa = da
 * quanto si aspetta (0 = si chiede adesso). */
dw_wifi_esito dw_wifi_giudica(int stato, uint32_t ms_sveglia, bool caduto, uint32_t ms_attesa);

#ifdef __cplusplus
}
#endif

#endif /* DW_RISVEGLIO_H */
