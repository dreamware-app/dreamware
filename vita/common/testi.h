/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware: lingua, composizione dei testi e decimali.
 *
 * Solo il meccanismo: qui non c'è nessun testo e nessun #include di una tabella. Lo usano il client (testi_client.h,
 * ota_testi.h) e Dreamware Aggiornamento (menu_logica.h): così cambiare una parola nel client non cambia i byte
 * dell'altra app. Niente funzioni Sce: si prova anche sul PC (core/tests/test_testi.c). La lingua in uso sta in
 * lingua_vita.h.
 */
#ifndef DW_TESTI_H
#define DW_TESTI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

enum { DWT_IT, DWT_EN, DWT_LINGUE };
enum { DWT_AUTO, DWT_SOLO_IT, DWT_SOLO_EN, DWT_SCELTE }; /* "lingua=" in settings.txt e in lingua.txt */
#define DWT_SISTEMA_ITALIANO 5 /* SCE_SYSTEM_PARAM_LANG_ITALIAN: _Static_assert in lingua_vita.c */

/* ------------------------------------------------------------ scelta della lingua */

/* Automatica: italiano solo se la PSVITA è in italiano, inglese per tutto il resto (anche se non si legge). */
static inline int dwt_lingua(int scelta, bool letta, int di_sistema)
{
	if (scelta == DWT_SOLO_IT)
		return DWT_IT;
	if (scelta == DWT_SOLO_EN)
		return DWT_EN;
	return letta && di_sistema == DWT_SISTEMA_ITALIANO ? DWT_IT : DWT_EN;
}

/* Riga "lingua=N" di settings.txt o di lingua.txt. false = non è questa riga. Un valore che non si capisce vale
 * Automatica: mai un errore, mai una lingua a caso. */
static inline bool dwt_riga_lingua(const char *riga, int *scelta)
{
	if (!riga || strncmp(riga, "lingua=", 7) != 0)
		return false;
	const char *v = riga + 7;
	bool sola = v[0] && (v[1] == '\0' || v[1] == '\n' || v[1] == '\r');
	*scelta = sola && v[0] == '1' ? DWT_SOLO_IT : sola && v[0] == '2' ? DWT_SOLO_EN : DWT_AUTO;
	return true;
}

/* lingua.txt intero (NULL o vuoto = manca): vale solo la prima riga */
static inline int dwt_file_lingua(const char *testo)
{
	int s = DWT_AUTO;
	return dwt_riga_lingua(testo, &s) ? s : DWT_AUTO;
}

/* All'avvio del client, una volta: cosa fare di lingua.txt perché dica la stessa cosa dell'impostazione. */
typedef enum { DWT_FILE_NIENTE, DWT_FILE_SCRIVI, DWT_FILE_TOGLI } dwt_file_cosa;
static inline dwt_file_cosa dwt_file_accorda(int scelta, bool c_e, const char *testo)
{
	if (scelta != DWT_SOLO_IT && scelta != DWT_SOLO_EN)
		return c_e ? DWT_FILE_TOGLI : DWT_FILE_NIENTE;
	return c_e && dwt_file_lingua(testo) == scelta ? DWT_FILE_NIENTE : DWT_FILE_SCRIVI;
}

/* ------------------------------------------------------------ comporre */

/* Valori di un testo: i %s prendono s[], i %d e i %u prendono n[], nell'ordine in cui compaiono. Ogni altro '%' resta
 * com'è ("50%"): il segno % non si raddoppia mai. I numeri con un decimale (dwt_decimi) e quelli a due cifre si
 * preparano prima come testo. Non passa da printf: una frase sbagliata resta una frase sbagliata, non legge valori
 * che non ci sono. */
typedef struct {
	const char *s[3];
	int n[4];
} dwt_valori;

/* Accoda n byte di s a out (k = byte già scritti). false = non ci stanno: out è tagliato fra due caratteri. */
static inline bool dwt_accoda(char *out, size_t cap, size_t *k, const char *s, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		if (*k + 1 < cap) {
			out[(*k)++] = s[i];
			continue;
		}
		if (((unsigned char)s[i] & 0xC0) == 0x80) { /* a metà di un carattere UTF-8: via anche il suo inizio */
			while (*k > 0 && ((unsigned char)out[*k - 1] & 0xC0) == 0x80)
				--*k;
			if (*k > 0)
				--*k;
		}
		return false;
	}
	return true;
}

static inline void dwt_componi(char *out, size_t cap, const char *t, dwt_valori v)
{
	size_t k = 0, is = 0, in = 0;
	if (!out || cap == 0)
		return;
	for (bool entra = true; t && *t && entra; t++) {
		if (t[0] == '%' && t[1] == 's' && is < 3) {
			const char *s = v.s[is] ? v.s[is] : "";
			entra = dwt_accoda(out, cap, &k, s, strlen(s));
			is++;
			t++;
		} else if (t[0] == '%' && (t[1] == 'd' || t[1] == 'u') && in < 4) {
			char num[16];
			snprintf(num, sizeof(num), "%d", v.n[in++]);
			entra = dwt_accoda(out, cap, &k, num, strlen(num));
			t++;
		} else {
			entra = dwt_accoda(out, cap, &k, t, 1);
		}
	}
	out[k] = '\0';
}

/* 145 decimi -> "14,5" in italiano, "14.5" in inglese */
static inline const char *dwt_decimi(char *out, size_t cap, int lingua, unsigned decimi)
{
	snprintf(out, cap, "%u%c%u", decimi / 10u, lingua == DWT_IT ? ',' : '.', decimi % 10u);
	return out;
}

/* ------------------------------------------------------------ ora e data (decisione D3) */

/* In italiano sempre come oggi: "20:05". In inglese 12 ore se la PSVITA è su 12 ore: ora ("8:05") e *pm. */
static inline bool dwt_ora(char *out, size_t cap, bool dodici, unsigned h, unsigned m, bool *pm)
{
	*pm = h >= 12;
	if (dodici)
		snprintf(out, cap, "%u:%02u", h % 12 ? h % 12 : 12, m);
	else
		snprintf(out, cap, "%02u:%02u", h, m);
	return dodici;
}

#endif
