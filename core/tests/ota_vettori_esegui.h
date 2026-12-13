/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Esecuzione dei vettori OTA (vectors_ota.h) con il codice del core, uguale sul PC e sulla PSVITA:
 * la usano test_ota.c e "otaprova vettori" (vita/client/otaprova.c, solo sviluppo), così gli esiti di
 * Mbed TLS 3.6.7 (PC) e 3.6.5 (PSVITA) si confrontano caso per caso.
 *
 * Tre gruppi: impronte delle chiavi (core contro node), firme (dw_ecdsa_p256_verify), manifesti
 * (dw_ota_verifica con lo stato letto da testi come serie_vista.txt e revocate.txt).
 */
#ifndef DW_OTA_VETTORI_ESEGUI_H
#define DW_OTA_VETTORI_ESEGUI_H

#include "dw/ota_manifesto.h"
#include "vectors_ota.h"

#include <stdio.h>
#include <string.h>

/* Una riga per caso: nome, esito uguale a quello atteso, dettaglio leggibile ("ottenuto ... atteso ..."). */
typedef void (*ota_v_riga_fn)(void *ctx, const char *gruppo, const char *nome, bool uguale, const char *dettaglio);
/* Chiamata prima di ogni caso: true = fermarsi subito (sulla PSVITA una partita che parte). */
typedef bool (*ota_v_fermati_fn)(void *ctx);

static const char *ota_v_err_nome(dw_err e)
{
	switch (e) {
	case DW_OK: return "DW_OK";
	case DW_ERR_CRYPTO: return "DW_ERR_CRYPTO";
	case DW_ERR_INVALID: return "DW_ERR_INVALID";
	default: return "altro";
	}
}

/* Esegue tutti i vettori. m: spazio per un manifesto (circa 10 KB), lo dà chi chiama (sulla PSVITA non
 * sullo stack di un thread piccolo). riga e fermati possono essere NULL; se fermati risponde true si esce
 * subito, a metà (chi chiama lo sa dalla sua richiamata). Ritorna quanti casi hanno un esito diverso
 * da quello atteso: 0 = tutto uguale. */
static unsigned ota_vettori_esegui(dw_ota_manifesto *m, ota_v_riga_fn riga, void *ctx, ota_v_fermati_fn fermati)
{
	unsigned diversi = 0;
	char det[200];
	dw_ota_chiave ch[OTA_V_CHIAVI];

	/* 1) chiavi: impronta del core uguale a quella di node; la secp256k1 rifiutata */
	for (int i = 0; i < OTA_V_CHIAVI; i++) {
		if (fermati && fermati(ctx))
			return diversi;
		dw_ota_ruolo ruolo = i == OTA_V_RISERVA ? DW_OTA_RUOLO_RISERVA
		                     : i == OTA_V_PROVA ? DW_OTA_RUOLO_PROVA
		                                        : DW_OTA_RUOLO_PRINCIPALE;
		dw_err e = dw_ota_chiave_da_der(ruolo, ota_v_chiavi[i].der, ota_v_chiavi[i].len, &ch[i]);
		char hex[2 * DW_SHA256_SIZE + 1] = "";
		if (e == DW_OK)
			dw_hex_encode(ch[i].impronta, DW_SHA256_SIZE, hex, sizeof(hex));
		bool uguale = i == OTA_V_K1 ? e == DW_ERR_INVALID : (e == DW_OK && strcmp(hex, ota_v_chiavi[i].impronta) == 0);
		snprintf(det, sizeof(det), "%s %.16s", ota_v_err_nome(e), hex);
		if (!uguale)
			diversi++;
		if (riga)
			riga(ctx, "chiave", ota_v_chiavi[i].nome, uguale, det);
	}

	/* 2) firme */
	for (size_t i = 0; i < sizeof(ota_v_firme) / sizeof(ota_v_firme[0]); i++) {
		if (fermati && fermati(ctx))
			return diversi;
		const ota_v_firma *f = &ota_v_firme[i];
		uint8_t h[DW_SHA256_SIZE];
		dw_err e = dw_sha256(f->msg, f->msg_len, h);
		if (e == DW_OK)
			e = dw_ecdsa_p256_verify(ota_v_chiavi[f->chiave].der, ota_v_chiavi[f->chiave].len, h, f->firma,
			                         f->firma_len);
		bool uguale = e == f->atteso;
		snprintf(det, sizeof(det), "%s (atteso %s)", ota_v_err_nome(e), ota_v_err_nome(f->atteso));
		if (!uguale)
			diversi++;
		if (riga)
			riga(ctx, "firma", f->nome, uguale, det);
	}

	/* 3) manifesti */
	for (size_t i = 0; i < sizeof(ota_v_manifesti) / sizeof(ota_v_manifesti[0]); i++) {
		if (fermati && fermati(ctx))
			return diversi;
		const ota_v_manifesto *v = &ota_v_manifesti[i];
		dw_ota_chiave fid[3] = {ch[OTA_V_PRINCIPALE], ch[OTA_V_RISERVA], ch[OTA_V_PROVA]};
		fid[0].ruolo = DW_OTA_RUOLO_PRINCIPALE;
		fid[1].ruolo = DW_OTA_RUOLO_RISERVA;
		fid[2].ruolo = DW_OTA_RUOLO_PROVA;
		/* stato come lo leggerebbe la PSVITA da serie_vista.txt e revocate.txt */
		dw_ota_stato st;
		char t[160];
		dw_ota_stato_iniziale(&st, v->installata);
		snprintf(t, sizeof(t), "stabile=%u\nprova=%u\n", v->vista_stabile, v->vista_prova);
		dw_ota_serie_vista_leggi(&st, t, strlen(t), v->installata);
		if (v->revocata >= 0) {
			char hex[2 * DW_SHA256_SIZE + 1];
			dw_hex_encode(ch[v->revocata].impronta, DW_SHA256_SIZE, hex, sizeof(hex));
			snprintf(t, sizeof(t), "revoca=%s\n", hex);
			dw_ota_revocate_leggi(&st, t, strlen(t));
		}
		dw_ota_verifica_in in;
		memset(&in, 0, sizeof(in));
		in.chiavi = fid;
		in.n_chiavi = v->sviluppo ? 3 : 2;
		in.stato = &st;
		in.serie_installata = v->installata;
		in.modello = v->modello;
		in.sviluppo = v->sviluppo != 0;
		in.sconosciute_rifiuto = v->rigido != 0;
		dw_ota_verifica_out out;
		dw_ota_esito e = dw_ota_verifica((const uint8_t *)v->testo, v->len, v->firma, v->firma_len, &in, m, &out);
		bool uguale = e == v->esito && (int)out.ritirata == v->ritirata && (e != DW_OTA_OK || out.chiave == v->usata);
		snprintf(det, sizeof(det), "%s (atteso %s)%s%.160s", dw_ota_esito_nome(e), dw_ota_esito_nome(v->esito),
		         out.motivo[0] ? ": " : "", out.motivo);
		if (!uguale)
			diversi++;
		if (riga)
			riga(ctx, "manifesto", v->nome, uguale, det);
	}
	return diversi;
}

#endif /* DW_OTA_VETTORI_ESEGUI_H */
