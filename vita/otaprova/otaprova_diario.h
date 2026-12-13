/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — diario di rete (SOLO SVILUPPO): la parte senza funzioni Sce di vita/client/diario_rete.c, provata anche
 * sul PC (core/tests/test_diario.c). Quali righe del registro entrano nel file, gli indirizzi nascosti, quando scrivere
 * "ancora in corso" e quando il processo è stato fermo. Nomi dei file: "otaprova*" nella cartella di prova, già ammessi
 * dalla guardia (otaprova_guardia.h).
 *
 * Perché: research_notes/Aggiornamenti OTA/blocco_wifi.md (il registro in memoria si perde con uno spegnimento forzato).
 */
#ifndef DW_OTAPROVA_DIARIO_H
#define DW_OTAPROVA_DIARIO_H

#include "otaprova_comune.h" /* OTA_DIR */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define DIA_FILE OTA_DIR "/otaprova_diario.log"
#define DIA_FILE_PRIMA OTA_DIR "/otaprova_diario_prima.log" /* la metà precedente */
#define DIA_SEGNO OTA_DIR "/otaprova_diario.on"             /* con questo riparte a ogni apertura */
/* Pieno fin qui il file diventa "prima": al massimo 512 KB in tutto. Con una riga ogni 2 s una metà dura circa 1 ora e un
 * quarto, con una ogni 10 s circa 6 ore: più indietro di due metà non si torna, quindi il file si legge il giorno stesso. */
#define DIA_META (256u * 1024u)

#define DIA_LENTA_MS 100u        /* una chiamata più lunga si scrive */
#define DIA_FERMO_MS 1000u       /* processo fermo: da qui in su è un SALTO */
#define DIA_CALMA_MS 60000u      /* dopo tanto senza novità, con il Wi-Fi collegato, il battito rallenta */
#define DIA_CALMA_SENZA_MS 300000u /* e senza Wi-Fi: 5 minuti, se no una console lasciata lì si mangia l'inizio */
#define DIA_BATTITO_MS 2000u
#define DIA_BATTITO_CALMO_MS 10000u
#define DIA_SRV_FERMO_MS 3000u   /* il server della porta 9960 fa un giro almeno ogni 2 s */

/* ---- righe del registro (registro.c: "[%5u.%03u L] testo\n") ---- */

/* Dove comincia il testo della riga, e la lettera del livello; 0 = non è l'inizio di una riga del registro. */
static inline size_t dia_testa(const char *r, size_t n, char *livello)
{
	size_t i = 1, cifre = 0;
	if (n < 2 || r[0] != '[')
		return 0;
	while (i < n && r[i] == ' ')
		i++;
	for (; i < n && r[i] >= '0' && r[i] <= '9'; i++)
		cifre++;
	if (cifre == 0 || i + 8 > n || r[i] != '.')
		return 0;
	for (size_t k = i + 1; k <= i + 3; k++)
		if (r[k] < '0' || r[k] > '9')
			return 0;
	if (r[i + 4] != ' ' || r[i + 6] != ']' || r[i + 7] != ' ')
		return 0;
	*livello = r[i + 5];
	return i + 8;
}

typedef struct {
	bool dentro;    /* l'ultima riga con l'intestazione è nel diario: le sue righe di seguito pure */
	/* passo di rete in corso: "avvio", "dns", "connect", "tls", "risposta", "corpo", "chiusura", "attesa"; "" = nessuno */
	char passo[12];
} dia_filtro;

/* Una riga del registro (senza l'a capo) va nel diario? Errori, avvisi e informazioni sì; delle righe di debug solo i
 * passi della rete ("rete: <passo>: inizio" o "fine ...", core/src/https.c e scarico.c, ota_rete.c, main.c), che aggiornano
 * anche f->passo. */
static inline bool dia_serve(dia_filtro *f, const char *r, size_t n)
{
	char l = 0;
	size_t t = dia_testa(r, n, &l);
	if (!t)
		return f->dentro; /* seguito di un messaggio su più righe */
	static const char RETE[] = "rete: ";
	const size_t rl = sizeof(RETE) - 1;
	const bool rete = n - t > rl && memcmp(r + t, RETE, rl) == 0;
	if (rete && l == 'D') {
		const char *p = r + t + rl, *fine = r + n;
		const char *dp = (const char *)memchr(p, ':', (size_t)(fine - p));
		if (dp && (size_t)(dp - p) < sizeof(f->passo)) {
			if (fine - dp >= 8 && memcmp(dp, ": inizio", 8) == 0) {
				memcpy(f->passo, p, (size_t)(dp - p));
				f->passo[dp - p] = '\0';
			} else if (fine - dp >= 6 && memcmp(dp, ": fine", 6) == 0) {
				f->passo[0] = '\0';
			}
		}
	}
	f->dentro = l == 'E' || l == 'W' || l == 'I' || (l == 'D' && rete);
	return f->dentro;
}

/* ---- indirizzi ---- */

/* "a.b.c.d" all'inizio di s: quanti byte, 0 = non c'è */
static inline size_t dia_ipv4(const char *s, size_t n, unsigned ip[4])
{
	size_t i = 0;
	for (int k = 0; k < 4; k++) {
		size_t c = 0;
		ip[k] = 0;
		for (; i < n && c < 3 && s[i] >= '0' && s[i] <= '9'; i++, c++)
			ip[k] = ip[k] * 10 + (unsigned)(s[i] - '0');
		if (c == 0 || ip[k] > 255)
			return 0;
		if (k < 3 && (i >= n || s[i++] != '.'))
			return 0;
	}
	return i < n && s[i] >= '0' && s[i] <= '9' ? 0 : i;
}

/* di casa o dell'hotspot (10/8, 172.16/12, 192.168/16), di servizio (0/8, 127/8, 169.254/16) o il broadcast */
static inline bool dia_ip_privato(const unsigned ip[4])
{
	return ip[0] == 10 || ip[0] == 0 || ip[0] == 127 || (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) ||
	       (ip[0] == 192 && ip[1] == 168) || (ip[0] == 169 && ip[1] == 254) ||
	       (ip[0] == 255 && ip[1] == 255 && ip[2] == 255 && ip[3] == 255);
}

/* Copia di n byte in out (con il NUL finale): ogni altro IPv4 diventa "x.x.x.x", i caratteri di controllo '?'. Il
 * risultato non è mai più lungo di in. Ritorna i byte scritti. */
static inline size_t dia_copia(char *out, size_t cap, const char *in, size_t n)
{
	size_t o = 0;
	if (cap == 0)
		return 0;
	for (size_t i = 0; i < n && o + 1 < cap;) {
		unsigned ip[4];
		const bool inizio = in[i] >= '0' && in[i] <= '9' && (i == 0 || in[i - 1] < '0' || in[i - 1] > '9');
		const size_t l = inizio ? dia_ipv4(in + i, n - i, ip) : 0;
		if (l && !dia_ip_privato(ip)) {
			if (o + 7 >= cap)
				break;
			memcpy(out + o, "x.x.x.x", 7);
			o += 7;
			i += l;
		} else {
			/* un indirizzo privato si copia intero: "10.1.2.3.4" ricominciato da "1.2.3.4" sembrerebbe pubblico */
			for (size_t k = l ? l : 1; k > 0 && o + 1 < cap; k--, i++)
				out[o++] = (unsigned char)in[i] < 0x20 || in[i] == 0x7f ? '?' : in[i];
		}
	}
	out[o] = '\0';
	return o;
}

/* ---- tempi ---- */

/* Dopo 1 s una chiamata appesa si scrive a 1, 2, 5, 10, 20, 40, 80... secondi. */
static inline uint32_t dia_soglia_dopo(uint32_t ms)
{
	return ms < 1000 ? 1000 : ms < 2000 ? 2000 : ms < 5000 ? 5000 : ms * 2;
}

/* Quello che lo scrittore ricorda di una chiamata in corso, o del menu fermo. */
typedef struct {
	uint32_t da, soglia;
} dia_occhio;

/* da_ms = da quando è in corso (0 = non lo è), ora_ms = adesso, tutti e due nel tempo del processo: in una sospensione
 * sta fermo, quindi non sembra una chiamata appesa. Ritorna i secondi da scrivere, 0 = niente adesso. */
static inline uint32_t dia_in_corso(dia_occhio *o, uint32_t da_ms, uint32_t ora_ms)
{
	if (da_ms != o->da) {
		o->da = da_ms;
		o->soglia = dia_soglia_dopo(0);
	}
	const uint32_t eta = ora_ms - da_ms;
	if (!da_ms || (int32_t)eta < 0 || eta < o->soglia)
		return 0;
	while (o->soglia <= eta && o->soglia < 0x40000000u)
		o->soglia = dia_soglia_dopo(o->soglia);
	return eta / 1000;
}

/* Fra due giri dello scrittore il processo è stato fermo? Differenze in µs; si guarda il più avanti fra il tempo di
 * sistema e l'orologio, perché non è detto che vadano tutti e due avanti in standby. 0 = no (meno di DIA_FERMO_MS),
 * altrimenti i ms. Un orologio rimesso indietro non conta. */
static inline uint64_t dia_fermo_ms(int64_t d_sistema, int64_t d_processo, int64_t d_orologio)
{
	const int64_t avanti = (d_sistema > d_orologio ? d_sistema : d_orologio) - d_processo;
	return avanti >= (int64_t)DIA_FERMO_MS * 1000 ? (uint64_t)avanti / 1000 : 0;
}

/* Ogni quanto la riga di battito: fitta poco dopo una novità, più rada quando è tutto calmo (senza Wi-Fi ci vuole di più). */
static inline uint32_t dia_battito_ms(bool collegato, uint32_t da_novita_ms)
{
	return da_novita_ms >= (collegato ? DIA_CALMA_MS : DIA_CALMA_SENZA_MS) ? DIA_BATTITO_CALMO_MS : DIA_BATTITO_MS;
}

/* ---- file ---- */

/* Il file, di dim byte, va girato prima di aggiungerne n? */
static inline bool dia_gira(uint32_t dim, uint32_t n) { return dim > 0 && dim + n > DIA_META; }

/* Se non si riesce a girarlo si continua in coda allo stesso file, ma non oltre le due metà. */
static inline bool dia_troppo(uint32_t dim, uint32_t n) { return dim > 0 && dim + n > 2 * DIA_META; }

/* Dopo una scrittura di n byte di buf: esito = quelli scritti, o un errore negativo. Quello che manca torna in testa e non
 * si perde; ritorna quanti ne restano. */
static inline size_t dia_resto(char *buf, size_t n, int esito)
{
	const size_t fatti = esito <= 0 ? 0 : (size_t)esito < n ? (size_t)esito : n;
	memmove(buf, buf + fatti, n - fatti);
	return n - fatti;
}

#endif
