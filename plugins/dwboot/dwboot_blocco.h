/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — la schermata di blocco di Sony tolta da dwboot (dwboot 16), per tutti e senza chiederlo.
 *
 * Cosa si cambia viene da NoLockScreen di VitaTweaks, Copyright (C) 2018 TheFloW, GPL-3.0 o successiva
 * (https://github.com/TheOfficialFloW/VitaTweaks): NID della shell, i due punti e l'istruzione sono i suoi. In due punti di
 * SceShell si scrive "ritorna 1", e la schermata non si apre più, né all'accensione né al risveglio: resta quella
 * di Dreamware. La modifica sta solo in memoria: senza questo plugin, all'accensione dopo torna tutto.
 *
 * Chi ha messo un codice di sblocco lo tiene: con la schermata di Sony sparirebbe anche il codice, quindi lì non si tocca niente. Il
 * registro di sistema non ha un "sì o no": si guarda se il codice è vuoto e lo si cancella subito dalla memoria, senza scriverlo da
 * nessuna parte.
 *
 * Solo la shell del 3.65 (retail), l'unica che la guida accetta e su cui si prova. Un'altra: non si tocca niente.
 *
 * Protezione, in due tempi, finché l'utente non la richiede dal menu (la voce c'è solo in quel caso):
 * - prima di modificare si alza un contatore (DW_BLOCCO_PROVE), tolto quando dwboot gira da 8 secondi: se due accensioni di fila non ci
 *   arrivano (la shell va in crash subito), dalla terza la modifica si salta;
 * - dopo gli 8 secondi, o con la shell ferma ma viva, conta boot_fail (dwboot_ota.h), che torna a zero solo con Dreamware aperto da
 *   30 secondi: quando arriva a 3 la modifica si salta (dw_blocco_prove).
 * Se boot_fail in questa accensione non conta (la prima volta, prima che Dreamware abbia creato autoboot.on) la modifica si rimanda.
 * Resta sempre L tenuto all'accensione, che salta tutti i plugin.
 *
 * In comune fra dwboot, client e test sul PC: niente include e niente libreria C, come dwboot_ota.h.
 */
#ifndef DW_DWBOOT_BLOCCO_H
#define DW_DWBOOT_BLOCCO_H

#define DW_BLOCCO_PROVE "ux0:data/dreamware/blocco_sony.prove" /* accensioni con la modifica, di fila, non arrivate a 8 s */
#define DW_BLOCCO_PROVE_MAX 2

#define DW_BLOCCO_NID 0x5549BF1Fu      /* SceShell 3.65 retail */
#define DW_BLOCCO_PUNTO_1 0x23556Eu    /* dall'inizio del primo segmento */
#define DW_BLOCCO_PUNTO_2 0x23626Eu
#define DW_BLOCCO_CODICE 0xBF002001u   /* Thumb: movs r0, #1; nop */

/* Com'è la schermata di blocco di Sony in questa accensione */
typedef enum {
	DW_BLOCCO_IGNOTO = 0,   /* dwboot non l'ha detto (non c'è, o è più vecchio di 16) */
	DW_BLOCCO_LASCIATO,     /* la PSVITA ha un codice di sblocco, o non si sa */
	DW_BLOCCO_RIMANDATO,    /* boot_fail non conta questa accensione (manca autoboot.on): senza protezione non si tocca niente */
	DW_BLOCCO_TOLTO,        /* da dwboot */
	DW_BLOCCO_TOLTO_ALTRO,  /* da un altro plugin, per esempio NoLockScreen */
	DW_BLOCCO_NON_QUI,      /* una shell che non si conosce */
	DW_BLOCCO_SOSPESO,      /* troppe accensioni non finite: non la si fa più */
	DW_BLOCCO_ERRORE,       /* la modifica non è riuscita */
	DW_BLOCCO_STATI
} dw_blocco;

/* Le prove da considerare: quelle del contatore, o il massimo se anche boot_fail dice che le accensioni non arrivano in fondo.
 * fail_letto e fail: come in dw_conta_prima, prima di alzarlo in questa accensione. */
static inline int dw_blocco_prove(int prove, int fail_letto, int fail, int fail_max)
{
	return fail_letto < 0 || fail >= fail_max ? DW_BLOCCO_PROVE_MAX : prove;
}

/* All'accensione si modifica? vuole: 1 = niente codice di sblocco, 0 = c'è, -1 = rimandato; prove: 0 se il contatore non c'è, negativo se non si legge; nid della
 * shell; adesso: i 4 byte che ci sono nei due punti. Se c'è già il codice nuovo l'ha messo un altro plugin. */
static inline int dw_blocco_da_fare(int vuole, int prove, unsigned nid, const unsigned adesso[2])
{
	return vuole > 0 && prove >= 0 && prove < DW_BLOCCO_PROVE_MAX && nid == DW_BLOCCO_NID &&
	       !(adesso[0] == DW_BLOCCO_CODICE && adesso[1] == DW_BLOCCO_CODICE);
}

/* Com'è andata, guardando la memoria a shell avviata. Sospeso, rimandato e lasciato vengono prima: lì la shell non si è neanche
 * guardata, e nid è 0. */
static inline dw_blocco dw_blocco_stato(int vuole, int prove, unsigned nid, const unsigned adesso[2], int nostro)
{
	if (prove < 0 || prove >= DW_BLOCCO_PROVE_MAX)
		return DW_BLOCCO_SOSPESO;
	if (vuole <= 0)
		return vuole < 0 ? DW_BLOCCO_RIMANDATO : DW_BLOCCO_LASCIATO;
	if (nid != DW_BLOCCO_NID)
		return DW_BLOCCO_NON_QUI;
	if (adesso[0] == DW_BLOCCO_CODICE && adesso[1] == DW_BLOCCO_CODICE)
		return nostro ? DW_BLOCCO_TOLTO : DW_BLOCCO_TOLTO_ALTRO;
	return DW_BLOCCO_ERRORE;
}

/* La riga di dwboot.log: "[s,d s] blocco di Sony: PAROLA". Il client la legge da lì: le parole non si cambiano. */
#define DW_BLOCCO_RIGA "blocco di Sony: "

static inline const char *dw_blocco_parola(dw_blocco b)
{
	switch (b) {
	case DW_BLOCCO_RIMANDATO: return "rimandato, apertura automatica non ancora attiva";
	case DW_BLOCCO_LASCIATO: return "lasciato, c'è un codice di sblocco";
	case DW_BLOCCO_TOLTO: return "tolto";
	case DW_BLOCCO_TOLTO_ALTRO: return "già tolto da un altro plugin";
	case DW_BLOCCO_NON_QUI: return "shell non conosciuta, non lo tocco";
	case DW_BLOCCO_SOSPESO: return "sospeso, troppe accensioni non finite";
	case DW_BLOCCO_ERRORE: return "modifica non riuscita";
	default: return "?";
	}
}

/* Quello che dice un dwboot.log (testo con lo zero in fondo). DW_BLOCCO_IGNOTO se la riga non c'è o non è intera. */
static inline dw_blocco dw_blocco_dal_registro(const char *t)
{
	const char *r = DW_BLOCCO_RIGA;
	for (; t && *t; t++) {
		int i = 0;
		while (r[i] && t[i] == r[i])
			i++;
		if (r[i])
			continue;
		for (int b = DW_BLOCCO_LASCIATO; b < DW_BLOCCO_STATI; b++) {
			const char *p = dw_blocco_parola((dw_blocco)b);
			int k = 0;
			while (p[k] && t[i + k] == p[k])
				k++;
			if (!p[k] && t[i + k] == '\n')
				return (dw_blocco)b;
		}
		return DW_BLOCCO_IGNOTO;
	}
	return DW_BLOCCO_IGNOTO;
}

#endif /* DW_DWBOOT_BLOCCO_H */
