/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Diario di rete (solo sviluppo): la parte senza funzioni Sce, vita/otaprova/otaprova_diario.h. Quali righe del registro
 * entrano nel file, gli indirizzi pubblici nascosti, quando si scrive "ancora in corso", il processo fermo, il file che si
 * gira e quello che resta dopo una scrittura andata male. In più la pausa dopo una select tornata a vuoto (dw/net.h), usata dalla connessione TCP e dal server del registro. */
#include "dwtest.h"
#include "otaprova_diario.h"
#include "otaprova_guardia.h"

#include "dw/net.h"

TEST(test_diario_file)
{
	const int W = OTA_IO_WRONLY | OTA_IO_CREAT | OTA_IO_APPEND;
	CHECK(ota_open_ok(DIA_FILE, W) && ota_write_ok(DIA_FILE));
	CHECK(ota_open_ok(DIA_FILE_PRIMA, W) && ota_write_ok(DIA_FILE_PRIMA));
	CHECK(ota_open_ok(DIA_SEGNO, W) && ota_write_ok(DIA_SEGNO));
	/* al massimo 512 KB in due file; un blocco solo più grande della metà si scrive lo stesso nel file vuoto */
	CHECK(2 * DIA_META == 512 * 1024);
	CHECK(!dia_gira(0, 100) && !dia_gira(0, DIA_META + 1));
	CHECK(!dia_gira(DIA_META - 100, 100) && dia_gira(DIA_META - 100, 101));
	/* se non si gira (rinomina fallita) si continua in coda fino alle due metà, non oltre */
	CHECK(!dia_troppo(DIA_META, 101) && !dia_troppo(2 * DIA_META - 100, 100) && dia_troppo(2 * DIA_META - 100, 101));
	CHECK(!dia_troppo(0, 2 * DIA_META + 1));
}

TEST(test_diario_resto)
{
	/* una scrittura riuscita svuota, una fallita non perde niente, una a metà tiene quello che manca, in ordine */
	char b[8];
	memcpy(b, "abcdefgh", 8);
	CHECK(dia_resto(b, 8, 8) == 0);
	CHECK(dia_resto(b, 8, (int)0x80010005) == 8 && memcmp(b, "abcdefgh", 8) == 0);
	CHECK(dia_resto(b, 8, 0) == 8 && memcmp(b, "abcdefgh", 8) == 0);
	CHECK(dia_resto(b, 8, 3) == 5 && memcmp(b, "defgh", 5) == 0);
	CHECK(dia_resto(b, 5, 99) == 0); /* più di quanti chiesti: mai sotto zero */
	CHECK(dia_resto(b, 0, 0) == 0);
}

static bool serve(dia_filtro *f, const char *r) { return dia_serve(f, r, strlen(r)); }

TEST(test_diario_righe)
{
	char l = 0;
	const char *r = "[ 1234.567 I] wifi: stato 3 -> 0 a 2233,3 s dall'accensione";
	size_t t = dia_testa(r, strlen(r), &l);
	CHECK(l == 'I' && strncmp(r + t, "wifi: stato", 11) == 0);
	r = "[    0.000 E] x";
	CHECK(dia_testa(r, strlen(r), &l) == 14 && l == 'E');
	r = "[123456.789 W] x"; /* più di cinque cifre: un'apertura di oltre un giorno */
	CHECK(dia_testa(r, strlen(r), &l) == 15 && l == 'W');
	static const char *const NO[] = {"", "[", "[ ", "[    1.23 I] x", "[    1.234 I]x", "[    1.234I] x", "[     .234 I] x",
	                                 " [   1.234 I] x", "[    1.234 I]", "ui: standby", "[0;31m rosso"};
	for (size_t i = 0; i < sizeof(NO) / sizeof(NO[0]); i++)
		CHECK(dia_testa(NO[i], strlen(NO[i]), &l) == 0);

	dia_filtro f;
	memset(&f, 0, sizeof(f));
	CHECK(!serve(&f, "una riga senza intestazione prima di tutto"));
	CHECK(serve(&f, "[    1.000 I] ui: standby (n. 1)"));
	CHECK(serve(&f, "  seguito del messaggio di prima"));
	CHECK(!serve(&f, "[    1.001 D] recvfrom fallita: 50"));
	CHECK(!serve(&f, "seguito della riga scartata"));
	CHECK(serve(&f, "[    1.002 W] connessione persa") && serve(&f, "[    1.003 E] male"));
	CHECK(!serve(&f, "[    1.004 V] rete: dns: inizio"));
	CHECK_STR(f.passo, "");
	/* i passi della rete, come li scrivono https.c, scarico.c, ota_rete.c e main.c */
	CHECK(serve(&f, "[    2.000 D] rete: dns: inizio (github.com)"));
	CHECK_STR(f.passo, "dns");
	CHECK(serve(&f, "[    2.010 D] rete: dns: fine in 10 ms: ok"));
	CHECK_STR(f.passo, "");
	CHECK(serve(&f, "[    2.011 D] rete: connect: inizio"));
	CHECK(!serve(&f, "[    2.012 D] HTTPS: connessione a github.com, porta 443"));
	CHECK_STR(f.passo, "connect");
	CHECK(serve(&f, "[    2.050 D] rete: connect: fine in 39 ms: timeout"));
	CHECK(serve(&f, "[    2.060 D] rete: chiusura: inizio"));
	CHECK_STR(f.passo, "chiusura");
	CHECK(serve(&f, "[    2.060 D] rete: risposta: inizio"));
	CHECK_STR(f.passo, "risposta");
	CHECK(serve(&f, "[    2.060 D] rete: risposta: fine in 80 ms: ok"));
	CHECK(!serve(&f, "[    2.060 D] scarico: github.com: HTTP 206 in 80 ms"));
	CHECK(serve(&f, "[    2.060 D] rete: corpo: inizio"));
	CHECK_STR(f.passo, "corpo");
	CHECK(serve(&f, "[    2.060 D] rete: corpo: fine in 9000 ms: errore di rete, 1041140 byte"));
	CHECK_STR(f.passo, "");
	CHECK(serve(&f, "[    2.060 D] rete: avvio: inizio"));
	CHECK_STR(f.passo, "avvio");
	CHECK(serve(&f, "[    2.060 D] rete: avvio: fine"));
	CHECK_STR(f.passo, "");
	CHECK(serve(&f, "[    2.060 D] rete: chiusura: inizio"));
	/* una riga "rete:" che non è un passo, e un nome troppo lungo, non lo cambiano */
	CHECK(serve(&f, "[    2.061 I] rete: pool sceNet libero 1980 KiB, minimo 1900 KiB"));
	CHECK(serve(&f, "[    2.062 D] rete: senza due punti"));
	CHECK(serve(&f, "[    2.063 D] rete: nomelunghissimo: inizio"));
	CHECK(serve(&f, "[    2.064 I] rete: dns: inizio"));
	CHECK_STR(f.passo, "chiusura");
	CHECK(!serve(&f, "[    2.065 D] rete: ")); /* niente dopo: riga di debug qualunque */
}

static const char *copia(const char *in)
{
	static char o[256];
	size_t n = dia_copia(o, sizeof(o), in, strlen(in));
	CHECK(n == strlen(o) && n <= strlen(in));
	return o;
}

TEST(test_diario_indirizzi)
{
	/* pubblici: nascosti, ovunque siano nella riga */
	CHECK_STR(copia("stun: 8.8.8.8"), "stun: x.x.x.x");
	CHECK_STR(copia("203.0.113.77:9295 risponde, poi 1.2.3.4"), "x.x.x.x:9295 risponde, poi x.x.x.x");
	CHECK_STR(copia("da 172.15.0.1 a 172.32.0.1, 192.167.1.1, 100.64.0.1"), "da x.x.x.x a x.x.x.x, x.x.x.x, x.x.x.x");
	CHECK_STR(copia("v300.8.8.8.8"), "v300.x.x.x.x");
	/* di casa e dell'hotspot: restano, servono a capire su che rete si è */
	CHECK_STR(copia("192.168.1.40, 10.0.0.2, 172.20.10.3, 127.0.0.1, 169.254.1.1, 0.0.0.0, 255.255.255.255"),
	          "192.168.1.40, 10.0.0.2, 172.20.10.3, 127.0.0.1, 169.254.1.1, 0.0.0.0, 255.255.255.255");
	CHECK_STR(copia("10.1.2.3.4"), "10.1.2.3.4");
	/* non sono indirizzi */
	CHECK_STR(copia("versione 0.2, 1.041.140 byte, 18:50:12.251, 1.2.3, 300.1.1.999, 1.2.3.4567"),
	          "versione 0.2, 1.041.140 byte, 18:50:12.251, 1.2.3, 300.1.1.999, 1.2.3.4567");
	/* caratteri di controllo, UTF-8 intero, limite del buffer */
	CHECK_STR(copia("a\tb\x1b[0m\x7f c\xc3\xa8"), "a?b?[0m? c\xc3\xa8");
	char p[8];
	CHECK(dia_copia(p, sizeof(p), "abcdefghij", 10) == 7);
	CHECK_STR(p, "abcdefg");
	CHECK(dia_copia(p, sizeof(p), "8.8.8.8", 7) == 7);
	CHECK_STR(p, "x.x.x.x");
	CHECK(dia_copia(p, sizeof(p), "a8.8.8.8", 8) <= 7 && strstr(p, "8.8") == NULL); /* mai un pezzo in chiaro */
	CHECK(dia_copia(p, 0, "a", 1) == 0);
	CHECK(dia_copia(p, 1, "a", 1) == 0 && p[0] == '\0');
	CHECK(dia_copia(p, sizeof(p), "8.8.8.8", 3) == 3); /* n, non il NUL */
}

TEST(test_diario_tempi)
{
	/* chiamata appesa: 1, 2, 5, 10, 20, 40 s, una volta sola ciascuno; una nuova ricomincia */
	dia_occhio o;
	memset(&o, 0, sizeof(o));
	static const uint32_t ATTESI[] = {1, 2, 5, 10, 20, 40, 80};
	size_t k = 0;
	CHECK(dia_in_corso(&o, 0, 500) == 0);
	for (uint32_t ora = 1000; ora <= 101000; ora += 250) {
		uint32_t s = dia_in_corso(&o, 1000, ora);
		if (s) {
			CHECK(k < 7 && s == ATTESI[k]);
			k++;
		}
	}
	CHECK(k == 7);
	CHECK(dia_in_corso(&o, 0, 101250) == 0);
	CHECK(dia_in_corso(&o, 101300, 101500) == 0);
	CHECK(dia_in_corso(&o, 101300, 102300) == 1);
	/* visto tardi: una riga sola con i secondi veri, poi la soglia dopo */
	memset(&o, 0, sizeof(o));
	CHECK(dia_in_corso(&o, 1000, 8000) == 7);
	CHECK(dia_in_corso(&o, 1000, 8250) == 0);
	CHECK(dia_in_corso(&o, 1000, 11000) == 10);
	/* cominciata un attimo dopo la lettura dell'ora, e il giro dei 32 bit (49 giorni) */
	CHECK(dia_in_corso(&o, 12000, 11999) == 0);
	CHECK(dia_in_corso(&o, 0xFFFFFF00u, 0x00000300u) == 1);

	/* processo fermo: sotto le Impostazioni va avanti il tempo di sistema, in standby almeno l'orologio */
	CHECK(dia_fermo_ms(251000, 250000, 250000) == 0);
	CHECK(dia_fermo_ms(1249000, 250000, 250000) == 0);
	CHECK(dia_fermo_ms(34250000, 250000, 34250000) == 34000);
	CHECK(dia_fermo_ms(250000, 250000, 138250000) == 138000);
	CHECK(dia_fermo_ms(250000, 250000, -3600000000LL) == 0); /* orologio rimesso indietro */

	/* il battito: rado dopo un minuto senza novità con il Wi-Fi collegato, dopo cinque senza */
	CHECK(dia_battito_ms(true, 0) == 2000 && dia_battito_ms(true, 59999) == 2000);
	CHECK(dia_battito_ms(true, 60000) == 10000);
	CHECK(dia_battito_ms(false, 60000) == 2000 && dia_battito_ms(false, 299999) == 2000);
	CHECK(dia_battito_ms(false, 300000) == 10000);
	/* il server della porta 9960 fa un giro al massimo ogni 2 s: visto fermo a 3 s, una riga sola, poi a 5 e a 10 */
	memset(&o, 0, sizeof(o));
	CHECK(dia_in_corso(&o, 0, 2900) == 0 && dia_in_corso(&o, 1000, 1000 + DIA_SRV_FERMO_MS) == 3);
	CHECK(dia_in_corso(&o, 1000, 5900) == 0 && dia_in_corso(&o, 1000, 6000) == 5 && dia_in_corso(&o, 1000, 11000) == 10);
}

TEST(test_select_a_vuoto)
{
	CHECK(dw_select_early(0, 0, 100) && dw_select_early(0, 49, 100));
	CHECK(!dw_select_early(0, 50, 100) && !dw_select_early(0, 100, 100)); /* scaduta davvero, o quasi */
	CHECK(!dw_select_early(1, 0, 100) && !dw_select_early(-1, 0, 100));   /* c'è qualcosa, o un errore */
	CHECK(!dw_select_early(0, 0, 0) && !dw_select_early(0, 0, 1) && !dw_select_early(0, 0, -1)); /* attesa nulla */
}
