/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — la riga del plugin d'avvio nel config.txt di taiHEN (vedi dw/avvio_riga.h).
 */
#include "dw/avvio_riga.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define RIGA_TAIHEN 256     /* CONFIG_MAX_LINE_LENGTH: una riga lunga tanto o più ferma la lettura, anche un commento */
#define PAGINA_TAIHEN 4096u /* taiHEN arrotonda a tanto la memoria del file, senza aggiungere lo zero in fondo */

/* come isspace nella lingua "C" */
static bool spazio(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

static const char *salta_spazi(const char *p, const char *fine)
{
	while (p < fine && spazio(*p))
		p++;
	return p;
}

static bool nome(const char *p, const char *fine, const char *quale)
{
	const size_t l = strlen(quale);
	return (size_t)(fine - p) == l && memcmp(p, quale, l) == 0;
}

static char minuscola(char c) { return c >= 'A' && c <= 'Z' ? (char)(c | 0x20) : c; }

/* Il percorso di dwboot? Le schede di memoria non guardano le maiuscole, e "ux0:/app" è lo stesso posto di "ux0:app" */
static bool nostra(const char *p, const char *fine)
{
	const char *q = DW_AVVIO_RIGA;
	for (; *q && p < fine && minuscola(*p) == minuscola(*q); p++, q++)
		if (*q == ':' && p + 1 < fine && p[1] == '/')
			p++;
	return !*q && p == fine;
}

dw_avvio_esito dw_avvio_guarda(const char *testo, size_t n, char aggiunta[DW_AVVIO_AGGIUNTA_MAX])
{
	bool dentro = false, ultima = false; /* in una sezione letta dalla shell; con il '!': la lettura finisce dopo di lei */
	aggiunta[0] = '\0';
	if (n == 0 || n > DW_AVVIO_FILE_MAX || memchr(testo, '\0', n))
		return DW_AVVIO_STRANO;
	for (size_t i = 0; i < n;) {
		const char *p = testo + i, *e = p;
		while (e < testo + n && *e != '\r' && *e != '\n')
			e++;
		i = (size_t)(e - testo) + 1;
		if (e - p >= RIGA_TAIHEN)
			return DW_AVVIO_FERMO;
		p = salta_spazi(p, e);
		while (e > p && spazio(e[-1]))
			e--;
		if (p == e || *p == '#')
			continue;
		if (*p != '*') {
			if (dentro && nostra(p, e))
				return DW_AVVIO_ATTIVA;
			continue;
		}
		if (dentro && ultima)
			return DW_AVVIO_FERMO;
		p = salta_spazi(p + 1, e);
		ultima = p < e && *p == '!';
		if (ultima)
			p = salta_spazi(p + 1, e);
		dentro = nome(p, e, "main") || nome(p, e, "ALL");
	}
	if (dentro && ultima) /* la nostra sezione sarebbe la successiva */
		return DW_AVVIO_FERMO;
	const bool a_capo = testo[n - 1] != '\n' && testo[n - 1] != '\r'; /* se no si attacca all'ultima riga */
	size_t l = (size_t)snprintf(aggiunta, DW_AVVIO_AGGIUNTA_MAX, "%s*main\n" DW_AVVIO_RIGA "\n", a_capo ? "\n" : "");
	if ((n + l) % PAGINA_TAIHEN == 0) {
		aggiunta[l++] = '\n';
		aggiunta[l] = '\0';
	}
	if (n + l > DW_AVVIO_FILE_MAX) {
		aggiunta[0] = '\0';
		return DW_AVVIO_STRANO;
	}
	return DW_AVVIO_MANCA;
}
