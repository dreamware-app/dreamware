/* SPDX-License-Identifier: AGPL-3.0-or-later
 * I dati segreti sulla PSVITA (vita/common/segreti.c) con la scheda e la memoria interna finte di finto_sceio.h, e con il
 * salvataggio vero della 1.0 (vita/common/file_sicuro.c, uguale da allora).
 *
 * La prova grande è giro_di_versioni: ogni fila di sessioni fra 1.0, 1.1 in prova e 1.1 confermata, con la corrente tolta o
 * un'operazione rifiutata a ogni passo. È lo stesso giro di research_notes/Sigillatura dei segreti/modelli/passaggio11.js, ma con
 * il codice vero. Dopo ogni passo non si deve mai perdere quello che era stato salvato, né tornare a qualcosa di più vecchio. */
#include "dwtest.h"

#define FS_N 14
#define FS_BYTE (20 * 1024)
#include "finto_sceio.h"

#include "../../vita/common/file_sicuro.c"
#include "../../vita/common/segreti.c"

#define D "ux0:data/dreamware/"

static const uint8_t PSID_A[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
static const uint8_t PSID_B[16] = {0xA1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0xB6};
static const uint8_t MAC1[6] = {0x02, 0, 0x5e, 0x10, 0x20, 0x30}, MAC2[6] = {0x02, 0, 0x5e, 0x10, 0x20, 0x31};

/* la PSVITA si riaccende: scheda e memoria interna restano, guasti e memoria no */
static void riaccendi(bool sigilla)
{
	for (int i = 0; i < 4; i++)
		FS.aperto[i].f = NULL;
	FS.guasto = FS_SANO;
	FS.quando = FS.fatte = FS.lenta = 0;
	FS.morto = FS.sync_no = false;
	dw_psn_wipe(&B, sizeof(B));
	g_avviato = false;
	sgr_avvio();
	sgr_modo(sigilla);
}

static void scheda_nuova(void)
{
	memset(&FS, 0, sizeof(FS));
	FS.cartelle_vere = true;
	strcpy(FS.cartella[0], "ux0:data");
	strcpy(FS.cartella[1], "ux0:data/dreamware");
	memcpy(FS.psid, PSID_A, sizeof(PSID_A));
}

static void guasta(fs_guasto g, int quando, size_t parte)
{
	FS.guasto = g;
	FS.quando = quando;
	FS.parte = parte;
	FS.fatte = 0;
}

static int conta_file(const char *comincia)
{
	int n = 0;
	for (int i = 0; i < FS_N; i++)
		n += FS.f[i].nome[0] && strncmp(FS.f[i].nome, comincia, strlen(comincia)) == 0;
	return n;
}

/* niente rimasto aperto e il blocco sciolto, qualunque cosa sia successa */
static void in_ordine(void)
{
	for (int i = 0; i < 4; i++)
		CHECK(FS.aperto[i].f == NULL);
	CHECK(g_mtx == 0);
}

/* contenuti: ID account e registrazioni che dicono la loro versione */
static const char *id_testo(int v)
{
	static char t[16];
	uint8_t id[8] = {(uint8_t)v, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
	dw_base64_encode(id, sizeof(id), t, sizeof(t));
	return t;
}

static int id_versione(const char *t)
{
	uint8_t id[8];
	return dw_account_id_parse(t, id) == DW_OK && id[1] == 0x11 ? id[0] : -1;
}

static int leggi_id(sgr_esito *e)
{
	char t[64];
	size_t n;
	*e = sgr_leggi(DW_SIG_ACCOUNT, NULL, t, sizeof(t), &n);
	CHECK(n == strlen(t) && (*e == SGR_OK) == (n > 0));
	return *e == SGR_OK ? id_versione(t) : 0;
}

/* ------------------------------------------------------------ il giro fra le versioni */

/* quello che leggerebbe la 1.0 (dwf_apri_lettura: il file, o il .tmp se manca), 0 = niente */
static int legge10(void)
{
	const fs_file *f = fs_cerca(D "account.txt");
	char t[32];
	if (!f)
		f = fs_cerca(D "account.txt.tmp");
	if (!f || f->n == 0 || f->n >= sizeof(t))
		return 0;
	memcpy(t, f->b, f->n);
	t[f->n] = '\0';
	const int v = id_versione(t);
	return v > 0 ? v : 0;
}

/* versione dentro un file: 0 manca, -1 non si apre */
static int dentro(const char *nome, bool sigillato)
{
	const fs_file *f = fs_cerca(nome);
	uint8_t t[64];
	size_t n;
	if (!f)
		return 0;
	if (!sigillato) {
		if (f->n == 0 || f->n >= sizeof(t))
			return -1;
		memcpy(t, f->b, f->n);
		t[f->n] = 0;
	} else {
		if (dw_sig_apri(&B.fonte, DW_SIG_ACCOUNT, f->b, f->n, t, sizeof(t) - 1, &n) != DW_SIG_OK)
			return -1;
		t[n] = 0;
	}
	return id_versione((const char *)t);
}

#define VMAX 3
#define STATI 6000
typedef struct {
	signed char f[4]; /* chiaro, chiaro.tmp, sigillato, sigillato.tmp */
	signed char conf, tent, canc;
} chiave_stato;
typedef struct {
	chiave_stato k;
	struct {
		uint8_t b[96];
		uint8_t n;
	} file[4];
	int da, az, gu, pa; /* come ci si è arrivati, per capire un errore */
} stato;
static int g_da, g_az, g_gu, g_pa;
static stato *ST;
static int n_stati;
static char NOME[4][64];

static void salva_stato(int conf, int tent, int canc)
{
	stato s;
	memset(&s, 0, sizeof(s));
	for (int i = 0; i < 4; i++) {
		const fs_file *f = fs_cerca(NOME[i]);
		s.k.f[i] = (signed char)dentro(NOME[i], i >= 2);
		if (f) {
			CHECK(f->n <= sizeof(s.file[i].b));
			memcpy(s.file[i].b, f->b, f->n);
			s.file[i].n = (uint8_t)f->n;
		}
	}
	s.k.conf = (signed char)conf;
	s.k.tent = (signed char)tent;
	s.k.canc = (signed char)canc;
	s.da = g_da, s.az = g_az, s.gu = g_gu, s.pa = g_pa;
	for (int i = 0; i < n_stati; i++)
		if (memcmp(&ST[i].k, &s.k, sizeof(s.k)) == 0)
			return;
	CHECK(n_stati < STATI);
	if (n_stati < STATI)
		ST[n_stati++] = s;
}

static void metti_stato(const stato *s)
{
	for (int i = 0; i < FS_N; i++)
		FS.f[i].nome[0] = '\0';
	for (int i = 0; i < 4; i++)
		if (s->k.f[i])
			fs_metti(NOME[i], (const char *)s->file[i].b, s->file[i].n);
	for (int i = 0; i < 4; i++)
		FS.aperto[i].f = NULL;
	guasta(FS_SANO, 0, 0);
	FS.morto = FS.sync_no = false;
	FS.lenta = 0;
}

enum { A_10_SALVA, A_PROVA_SALVA, A_PROVA_TOGLIE, A_11_APRE, A_11_SALVA, A_11_SALVA_E_BASTA, A_11_TOGLIE, AZIONI };

/* true = detto "riuscito" */
static bool fai(int a, int v)
{
	const char *t = id_testo(v);
	switch (a) {
	case A_10_SALVA: return dwf_salva(D "account.txt", t, strlen(t));
	case A_PROVA_SALVA: sgr_modo(false); return sgr_salva(DW_SIG_ACCOUNT, NULL, t, strlen(t), false);
	case A_PROVA_TOGLIE: sgr_modo(false); return sgr_togli(DW_SIG_ACCOUNT, NULL);
	case A_11_APRE: sgr_modo(true); sgr_sistema(); return true;
	case A_11_SALVA: sgr_modo(true); sgr_sistema(); return sgr_salva(DW_SIG_ACCOUNT, NULL, t, strlen(t), false);
	case A_11_SALVA_E_BASTA: sgr_modo(true); return sgr_salva(DW_SIG_ACCOUNT, NULL, t, strlen(t), false);
	default: sgr_modo(true); return sgr_togli(DW_SIG_ACCOUNT, NULL);
	}
}

static void giro_di_versioni(void)
{
	static const struct {
		fs_guasto g;
		size_t parte;
	} GUASTI[] = {{FS_CORRENTE, 0}, {FS_CORRENTE, 7}, {FS_CORRENTE, 1000}, {FS_ERRORE, 0}, {FS_PIENA, 5}};
	long prove = 0;
	ST = (stato *)calloc(STATI, sizeof(*ST));
	n_stati = 0;
	scheda_nuova();
	riaccendi(true);
	percorso(NOME[0], DW_SIG_ACCOUNT, NULL, false, false);
	percorso(NOME[1], DW_SIG_ACCOUNT, NULL, false, true);
	percorso(NOME[2], DW_SIG_ACCOUNT, NULL, true, false);
	percorso(NOME[3], DW_SIG_ACCOUNT, NULL, true, true);
	CHECK_STR(NOME[0], D "account.txt");
	salva_stato(0, 0, 0); /* PSVITA nuova */
	fs_metti(NOME[0], id_testo(1), 12);
	salva_stato(1, 0, 0); /* una 1.0 con il suo file */
	fs_cerca(NOME[0])->nome[0] = '\0';
	fs_metti(NOME[1], id_testo(1), 12);
	salva_stato(1, 0, 0); /* e con il solo .tmp */
	for (int i = 0; i < n_stati; i++) {
		const stato s = ST[i];
		metti_stato(&s);
		sgr_esito e;
		const int v = leggi_id(&e), prima10 = legge10();
		CHECK(e == SGR_OK || e == SGR_MANCA || e == SGR_ROVINATO);
		/* mai perso, mai più vecchio; qualcosa di mai confermato solo se era un salvataggio interrotto */
		CHECK(v || !s.k.conf || s.k.canc);
		CHECK(v >= s.k.conf || (!v && s.k.canc));
		if (v < s.k.conf && !s.k.canc)
			fprintf(stderr, "  stato %d (da %d, azione %d, guasto %d al passo %d): file %d %d %d %d, letto %d atteso %d\n", i, s.da, s.az, s.gu, s.pa,
			        s.k.f[0], s.k.f[1], s.k.f[2], s.k.f[3], v, s.k.conf);
		CHECK(!v || s.k.conf || v == s.k.tent);
		const int conf = v;
		int alto = conf;
		for (int k = 0; k < 4; k++)
			alto = s.k.f[k] > alto ? s.k.f[k] : alto;
		for (int a = 0; a < AZIONI; a++) {
			const bool scrive = a == A_10_SALVA || a == A_PROVA_SALVA || a == A_11_SALVA || a == A_11_SALVA_E_BASTA;
			const bool toglie = a == A_PROVA_TOGLIE || a == A_11_TOGLIE, prova = a == A_PROVA_SALVA || a == A_PROVA_TOGLIE;
			const int nuova = scrive ? alto + 1 : conf;
			if (nuova > VMAX)
				continue;
			g_da = i, g_az = a, g_gu = -1, g_pa = 0;
			metti_stato(&s);
			CHECK(fai(a, nuova));
			const int passi = FS.fatte;
			in_ordine();
			salva_stato(toglie ? 0 : nuova, 0, 0);
			for (size_t g = 0; g < DW_ARRAY_LEN(GUASTI); g++)
				for (int q = 1; q <= passi; q++) {
					g_gu = (int)g, g_pa = q;
					metti_stato(&s);
					guasta(GUASTI[g].g, q, GUASTI[g].parte);
					const bool detto = fai(a, nuova);
					prove++;
					in_ordine();
					const bool morto = FS.morto;
					guasta(FS_SANO, 0, 0);
					FS.morto = false;
					if (detto && !morto) /* con la corrente che manca nessuno ha visto "riuscito" */
						salva_stato(toglie ? 0 : nuova, 0, 0);
					else
						salva_stato(conf, scrive ? nuova : 0, toglie);
					/* la 1.0 che torna da sola ritrova quello che vede la 1.1 */
					if (prova && (prima10 || !v)) {
						const int dopo10 = legge10(), dopo11 = leggi_id(&e);
						CHECK(dopo10 == dopo11);
					}
				}
		}
	}
	printf("%d stati, %ld interruzioni  ", n_stati, prove);
	CHECK(n_stati > 100);
	free(ST);
}

/* ------------------------------------------------------------ accesso PSN e memoria interna */

#define U1 "ur0:data/dreamware/chiave-1.dat"
#define U2 "ur0:data/dreamware/chiave-2.dat"

static char g_token[2][2048];

static const char *token_testo(int i)
{
	if (!g_token[i][0]) {
		dw_psn_tokens *t = (dw_psn_tokens *)calloc(1, sizeof(*t));
		dw_strlcpy(t->access_token, i ? "accesso-finto-due" : "accesso-finto-uno", sizeof(t->access_token));
		dw_strlcpy(t->refresh_token, i ? "rinnovo-finto-due" : "rinnovo-finto-uno", sizeof(t->refresh_token));
		CHECK(dw_psn_make_duid(t->duid) == DW_OK);
		t->issued_time = 1000 + i;
		t->expires_in = 3600;
		CHECK(dw_psn_tokens_to_text(t, g_token[i], sizeof(g_token[i])) > 0);
		free(t);
	}
	return g_token[i];
}

static sgr_esito leggi_token(int *quale_token)
{
	static char t[SGR_TESTO_MAX];
	size_t n;
	const sgr_esito e = sgr_leggi(DW_SIG_TOKEN, NULL, t, sizeof(t), &n);
	*quale_token = e != SGR_OK ? -1 : strcmp(t, token_testo(0)) == 0 ? 0 : strcmp(t, token_testo(1)) == 0 ? 1 : 2;
	return e;
}

static int ricetta_scritta(void)
{
	char p[PERCORSO_MAX];
	percorso(p, DW_SIG_TOKEN, NULL, true, false);
	const fs_file *f = fs_cerca(p);
	return f ? dw_sig_ricetta_di(f->b, f->n) : 0;
}

/* com'è una copia del segreto */
enum { K_MANCA, K_A, K_B, K_ROVINATA, K_VUOTA, COPIE };
static const uint8_t SEG[3][DW_SIG_SEGRETO] = {{1, 1, 1}, {2, 2, 2}, {3, 3, 3}};

static void copia_metti(const char *nome, int come)
{
	uint8_t b[DW_SIG_COPIA];
	if (come == K_MANCA)
		return;
	dw_sig_copia_scrivi(SEG[come == K_B], b);
	b[20] ^= come == K_ROVINATA;
	fs_metti(nome, (const char *)b, come == K_VUOTA ? 0 : sizeof(b));
}

/* com'è il file dell'accesso: in chiaro, con la ricetta 1, con il segreto A, B o uno che non c'è più */
enum { T_MANCA, T_CHIARO, T_R1, T_A, T_B, T_PERSO, TOKEN };

static void token_metti(int come)
{
	uint8_t b[2048];
	size_t n = 0;
	char p[PERCORSO_MAX];
	if (come == T_MANCA)
		return;
	if (come == T_CHIARO) {
		fs_metti(D "psn-token.dat", token_testo(0), strlen(token_testo(0)));
		return;
	}
	dw_sig_fonte f;
	memset(&f, 0, sizeof(f));
	f.numero_letto = true;
	memcpy(f.numero, FS.psid, sizeof(f.numero));
	f.segreto_stato = DW_SIG_SEG_BUONO;
	memcpy(f.segreto, SEG[come == T_B ? 1 : come == T_PERSO ? 2 : 0], sizeof(f.segreto));
	CHECK(dw_sig_chiudi(&f, come == T_R1 ? DW_SIG_R_NUMERO : DW_SIG_R_SEGRETO, DW_SIG_TOKEN, token_testo(0),
	                    strlen(token_testo(0)), b, sizeof(b), &n) == DW_OK);
	dw_sig_segno_testo(&f, g_segno);
	percorso(p, DW_SIG_TOKEN, NULL, true, false);
	fs_metti(p, (const char *)b, n);
}

static bool copia_buona(const char *nome, int *quale_copia)
{
	uint8_t s[DW_SIG_SEGRETO];
	const fs_file *f = fs_cerca(nome);
	if (!f || !dw_sig_copia_leggi(f->b, f->n, s))
		return false;
	*quale_copia = memcmp(s, SEG[0], sizeof(s)) == 0 ? K_A : memcmp(s, SEG[1], sizeof(s)) == 0 ? K_B : -1;
	return true;
}

static void memoria_interna(void)
{
	/* come si comporta la memoria interna per tutta la sessione */
	static const struct {
		bool no_leggi, no_scrivi, no_togli, no_sync, senza_cartelle;
	} AMB[] = {{0, 0, 0, 0, 0}, {1, 0, 0, 0, 0}, {0, 1, 0, 0, 0}, {0, 1, 1, 0, 0}, {0, 0, 0, 1, 0}, {1, 1, 1, 1, 0}, {0, 0, 0, 0, 1}};
	long prove = 0;
	for (int c1 = 0; c1 < COPIE; c1++)
		for (int c2 = 0; c2 < COPIE; c2++)
			for (int tk = 0; tk < TOKEN; tk++)
				for (size_t a = 0; a < DW_ARRAY_LEN(AMB); a++) {
					if (AMB[a].senza_cartelle && (c1 || c2))
						continue;
					int passi = 1;
					for (int q = 0; q <= passi; q++) { /* 0 = senza togliere la corrente */
						scheda_nuova();
						if (!AMB[a].senza_cartelle) {
							strcpy(FS.cartella[2], "ur0:data");
							strcpy(FS.cartella[3], "ur0:data/dreamware");
						}
						copia_metti(U1, c1);
						copia_metti(U2, c2);
						token_metti(tk);
						FS.rotta = "ur0:";
						FS.no_leggi = AMB[a].no_leggi;
						FS.no_scrivi = AMB[a].no_scrivi;
						FS.no_togli = AMB[a].no_togli;
						FS.no_sync = AMB[a].no_sync;
						const bool buona = !FS.no_leggi && (c1 == K_A || c1 == K_B || c2 == K_A || c2 == K_B);
						const bool errore = FS.no_leggi;
						/* prima sessione: si apre, si sistema, si legge, si rifà l'accesso */
						for (int i = 0; i < 4; i++)
							FS.aperto[i].f = NULL;
						dw_psn_wipe(&B, sizeof(B));
						g_avviato = false;
						if (q)
							guasta(FS_CORRENTE, q, 9);
						FS.cambi_rotta = 0;
						sgr_avvio();
						sgr_modo(true);
						sgr_sistema();
						int qt;
						const sgr_esito e = leggi_token(&qt);
						if (!q) {
							const bool apre = tk == T_CHIARO || tk == T_R1 || (tk == T_A && buona && (c1 == K_A || c2 == K_A)) ||
							                  (tk == T_B && buona && (c1 == K_B || c2 == K_B));
							CHECK(apre ? e == SGR_OK && qt == 0
							      : tk == T_MANCA ? e == SGR_MANCA
							                      : e == (errore ? SGR_NON_ADESSO : SGR_CHIAVE_PERSA));
							if (errore && !buona)
								CHECK(FS.cambi_rotta == 0); /* non lo leggo: non tocco niente */
							/* protezione piena quando si può, e detto quando no */
							if (apre && buona)
								CHECK(ricetta_scritta() == 2 && !sgr_protezione_ridotta());
							if (apre && !buona && (errore || FS.no_scrivi || FS.no_sync))
								CHECK(ricetta_scritta() == 1 && sgr_protezione_ridotta());
						}
						const bool detto = sgr_salva(DW_SIG_TOKEN, NULL, token_testo(1), strlen(token_testo(1)), true);
						in_ordine();
						if (!q) {
							CHECK(detto); /* "Rifai l'accesso" riesce sempre */
							passi = FS.fatte;
						}
						prove++;
						/* un rinnovo non tocca mai la memoria interna */
						if (!q) {
							const int prima = FS.cambi_rotta;
							CHECK(sgr_salva(DW_SIG_TOKEN, NULL, token_testo(1), strlen(token_testo(1)), false));
							CHECK(FS.cambi_rotta == prima);
						}
						/* una copia buona non si toglie e non si cambia mai */
						int qc;
						if (c1 == K_A || c1 == K_B)
							CHECK(copia_buona(U1, &qc) && qc == c1);
						if (c2 == K_A || c2 == K_B)
							CHECK(copia_buona(U2, &qc) && qc == c2);
						/* riaperta: quello salvato si legge, con la stessa memoria interna e con una sana */
						riaccendi(true);
						sgr_sistema();
						if (!q)
							CHECK(leggi_token(&qt) == SGR_OK && qt == 1);
						FS.rotta = NULL;
						FS.no_leggi = FS.no_scrivi = FS.no_togli = FS.no_sync = false;
						riaccendi(true);
						if (!q)
							CHECK(leggi_token(&qt) == SGR_OK && qt == 1);
						/* e dopo qualunque interruzione l'accesso si può sempre rifare */
						CHECK(sgr_salva(DW_SIG_TOKEN, NULL, token_testo(0), strlen(token_testo(0)), true));
						riaccendi(true);
						CHECK(leggi_token(&qt) == SGR_OK && qt == 0 && ricetta_scritta() == 2 && !sgr_protezione_ridotta());
						CHECK(fs_cerca(D "psn-token.dat") == NULL);
					}
				}
	printf("%ld sessioni  ", prove);
}

/* ------------------------------------------------------------ PS5 registrate */

static const char *reg_testo(const uint8_t mac[6], const char *nome)
{
	static char t[1024];
	dw_registration r;
	memset(&r, 0, sizeof(r));
	r.target = DW_TARGET_PS5_1;
	dw_strlcpy(r.host_addr, "192.0.2.10", sizeof(r.host_addr));
	dw_strlcpy(r.nickname, nome, sizeof(r.nickname));
	dw_strlcpy(r.regist_key_hex, "3031323334353637", sizeof(r.regist_key_hex));
	memcpy(r.mac, mac, 6);
	memset(r.rp_key, 0x5A, sizeof(r.rp_key));
	r.key_type = 2;
	CHECK(dw_registration_to_text(&r, t, sizeof(t)) > 0);
	return t;
}

static sgr_esito leggi_reg(const uint8_t mac[6], const char *nome)
{
	static char t[2048];
	size_t n;
	const sgr_esito e = sgr_leggi(DW_SIG_REGISTRAZIONE, mac, t, sizeof(t), &n);
	if (e == SGR_OK)
		CHECK_STR(t, reg_testo(mac, nome));
	return e;
}

static bool salva_reg(const uint8_t mac[6], const char *nome)
{
	const char *t = reg_testo(mac, nome);
	return sgr_salva(DW_SIG_REGISTRAZIONE, mac, t, strlen(t), true);
}

/* impronta di tutta la scheda: per "non si tocca niente" */
static uint32_t impronta(void)
{
	uint32_t h = 2166136261u;
	for (int i = 0; i < FS_N; i++)
		if (FS.f[i].nome[0]) {
			uint32_t k = 2166136261u;
			for (const char *c = FS.f[i].nome; *c; c++)
				k = (k ^ (uint8_t)*c) * 16777619u;
			for (size_t j = 0; j < FS.f[i].n; j++)
				k = (k ^ (uint8_t)FS.f[i].b[j]) * 16777619u;
			h += k; /* l'ordine dei posti non conta */
		}
	return h;
}

static void due_psvita(void)
{
	sgr_elenco e;
	scheda_nuova();
	riaccendi(true);
	CHECK(salva_reg(MAC1, "sala") && salva_reg(MAC2, "camera"));
	CHECK(sgr_salva(DW_SIG_ACCOUNT, NULL, id_testo(1), 12, true) && sgr_salva(DW_SIG_TOKEN, NULL, token_testo(0), strlen(token_testo(0)), true));
	sgr_guarda(&e);
	CHECK(e.intero && e.n == 2 && e.token && e.account && !e.altri && !e.strani && conta_file(D) == 4);
	const uint32_t di_a = impronta();
	/* la stessa scheda nella PSVITA B, che ha la sua memoria interna */
	fs_file interna[2] = {{{0}, {0}, 0}, {{0}, {0}, 0}};
	for (int i = 0, k = 0; i < FS_N; i++)
		if (strncmp(FS.f[i].nome, "ur0:", 4) == 0) {
			interna[k++] = FS.f[i];
			FS.f[i].nome[0] = '\0';
		}
	const uint32_t senza_interna = impronta();
	memcpy(FS.psid, PSID_B, sizeof(PSID_B));
	riaccendi(true);
	sgr_sistema();
	sgr_guarda(&e);
	CHECK(e.intero && e.n == 0 && !e.token && !e.account && e.altri == 4);
	CHECK(leggi_reg(MAC1, "") == SGR_MANCA && impronta() == senza_interna);
	CHECK(salva_reg(MAC1, "da B") && sgr_salva(DW_SIG_TOKEN, NULL, token_testo(1), strlen(token_testo(1)), true));
	CHECK(leggi_reg(MAC1, "da B") == SGR_OK && conta_file(D) == 6);
	CHECK(sgr_togli(DW_SIG_TOKEN, NULL) && sgr_togli(DW_SIG_REGISTRAZIONE, MAC1) && conta_file(D) == 4);
	/* torna nella A: tutto come prima */
	for (int i = 0; i < FS_N; i++)
		if (strncmp(FS.f[i].nome, "ur0:", 4) == 0)
			FS.f[i].nome[0] = '\0';
	for (int i = 0; i < 2; i++)
		fs_metti(interna[i].nome, interna[i].b, interna[i].n);
	memcpy(FS.psid, PSID_A, sizeof(PSID_A));
	CHECK(impronta() == di_a);
	riaccendi(true);
	int q;
	CHECK(leggi_reg(MAC1, "sala") == SGR_OK && leggi_reg(MAC2, "camera") == SGR_OK && leggi_token(&q) == SGR_OK && q == 0);
	/* "Togli i dati" dell'altra: solo i suoi */
	memcpy(FS.psid, PSID_B, sizeof(PSID_B));
	riaccendi(true);
	CHECK(salva_reg(MAC2, "da B") && sgr_togli_altri() && conta_file(D) == 1 && leggi_reg(MAC2, "da B") == SGR_OK);
}

/* nel file una busta buona di questa PSVITA con un testo qualunque */
static void busta_di(fs_file *f, const char *testo)
{
	CHECK(dw_sig_chiudi(&B.fonte, DW_SIG_R_NUMERO, DW_SIG_REGISTRAZIONE, testo, strlen(testo), (uint8_t *)f->b, FS_BYTE, &f->n) == DW_OK);
}

/* Convertendo, se la scheda non conferma la scrittura (sync) il file in chiaro non si toglie: vale ancora lui, e si riprova. */
static void sync_che_non_riesce(void)
{
	scheda_nuova();
	fs_metti(D "02005e102030.dwreg", reg_testo(MAC1, "sala"), strlen(reg_testo(MAC1, "sala")));
	fs_metti(D "account.txt", id_testo(4), 12);
	FS.rotta = D;
	FS.no_sync = true;
	riaccendi(true);
	sgr_conto k = sgr_sistema();
	CHECK(!k.convertiti && k.restano == 2 && fs_cerca(D "02005e102030.dwreg") && fs_cerca(D "account.txt"));
	CHECK(leggi_reg(MAC1, "sala") == SGR_OK);
	sgr_esito e;
	CHECK(leggi_id(&e) == 4);
	/* un salvataggio nuovo vale lo stesso, anche senza sync: il testo vecchio non deve tornare */
	CHECK(salva_reg(MAC1, "camera") && !fs_cerca(D "02005e102030.dwreg") && leggi_reg(MAC1, "camera") == SGR_OK);
	FS.no_sync = false;
	riaccendi(true);
	k = sgr_sistema();
	CHECK(k.convertiti == 1 && !k.restano && !fs_cerca(D "account.txt") && leggi_id(&e) == 4 && leggi_reg(MAC1, "camera") == SGR_OK);
}

/* Una PSVITA dove il numero non si legge mai (o la cifratura non va): Dreamware se ne accorge prima di convertire e resta com'era la
 * 1.1, tutto in chiaro: si registra, si accede, si scollega e si cancella. Il giorno che il numero risponde, si converte. */
static void senza_cifratura(void)
{
	scheda_nuova();
	riaccendi(false);
	const uint32_t vuota = impronta();
	CHECK(sgr_prova() && impronta() == vuota); /* niente sulla scheda */
	FS.psid_no = true;
	fs_metti(D "02005e102030.dwreg", reg_testo(MAC1, "sala"), strlen(reg_testo(MAC1, "sala")));
	riaccendi(false);
	CHECK(!sgr_prova() && leggi_reg(MAC1, "sala") == SGR_OK && leggi_reg(MAC2, "") == SGR_MANCA);
	sgr_esito e;
	int q;
	CHECK(leggi_id(&e) < 1 && e == SGR_MANCA && leggi_token(&q) == SGR_MANCA);
	CHECK(salva_reg(MAC2, "camera") && sgr_salva(DW_SIG_ACCOUNT, NULL, id_testo(2), 12, true));
	CHECK(sgr_salva(DW_SIG_TOKEN, NULL, token_testo(0), strlen(token_testo(0)), true) && sgr_protezione_ridotta());
	CHECK(fs_cerca(D "02005e102031.dwreg") && fs_cerca(D "account.txt") && fs_cerca(D "psn-token.dat"));
	riaccendi(false);
	CHECK(leggi_token(&q) == SGR_OK && q == 0 && leggi_id(&e) == 2 && leggi_reg(MAC2, "camera") == SGR_OK);
	CHECK(sgr_togli(DW_SIG_TOKEN, NULL) && leggi_token(&q) == SGR_MANCA);
	FS.psid_no = false;
	riaccendi(false);
	CHECK(sgr_prova());
	sgr_modo(true);
	CHECK(sgr_sistema().convertiti == 3 && leggi_reg(MAC1, "sala") == SGR_OK && leggi_id(&e) == 2);
	/* con file sigillati sulla scheda, senza numero non si dice "non c'è" né "tolto" */
	FS.psid_no = true;
	riaccendi(false);
	CHECK(!sgr_prova() && leggi_reg(MAC1, "") == SGR_NON_ADESSO && !sgr_togli(DW_SIG_ACCOUNT, NULL) && !sgr_cancella_tutto());
	scheda_nuova();
	FS.psid_no = true;
	fs_metti(D "account.txt", id_testo(1), 12);
	riaccendi(false);
	CHECK(sgr_cancella_tutto() && !fs_cerca(D "account.txt"));
}

/* Un segreto scritto da una versione più nuova: non si tocca, non se ne fa nascere un altro, e l'accesso si salva lo stesso. */
static void segreto_piu_nuovo(void)
{
	for (int quante = 1; quante <= 2; quante++) {
		scheda_nuova();
		for (int i = 0; i < quante; i++) {
			copia_metti(COPIA[i], K_A);
			fs_cerca(COPIA[i])->b[4] = 2;
		}
		riaccendi(true);
		CHECK(B.fonte.segreto_stato == DW_SIG_SEG_ERRORE);
		CHECK(sgr_salva(DW_SIG_TOKEN, NULL, token_testo(0), strlen(token_testo(0)), true) && sgr_protezione_ridotta());
		for (int i = 0; i < quante; i++)
			CHECK(fs_cerca(COPIA[i]) && fs_cerca(COPIA[i])->b[4] == 2);
		CHECK(conta_file("ur0:") == quante);
		int q;
		riaccendi(true);
		CHECK(leggi_token(&q) == SGR_OK && q == 0);
	}
}

/* un file che non si apre: si dice perché, non si tocca, e lo toglie solo chi lo chiede con lo stesso perché */
static void non_si_apre(void)
{
	char p[PERCORSO_MAX], p2[PERCORSO_MAX];
	for (int caso = 0; caso < 10; caso++) {
		scheda_nuova();
		riaccendi(true);
		CHECK(salva_reg(MAC1, "sala") && salva_reg(MAC2, "camera"));
		percorso(p, DW_SIG_REGISTRAZIONE, MAC1, true, false);
		percorso(p2, DW_SIG_REGISTRAZIONE, MAC2, true, false);
		fs_file *f = fs_cerca(p), *f2 = fs_cerca(p2);
		sgr_esito atteso = SGR_ROVINATO;
		switch (caso) {
		case 0: f->b[60] ^= 1; break;            /* un bit nel contenuto */
		case 1: f->n -= 1; break;                /* tagliato */
		case 2: f->n = 0; break;                 /* vuoto */
		case 3: memcpy(f->b, f2->b, f2->n); f->n = f2->n; break; /* la registrazione di un'altra PS5 */
		case 4: f->b[4] = 3; atteso = SGR_PIU_NUOVO; break;
		case 5: f->b[5] = 3; atteso = SGR_PIU_NUOVO; break;
		case 6: memset(f->b, 'x', f->n); break;  /* né busta né testo */
		/* autentici, ma di una versione più nuova che non ha alzato il formato: mai da togliere */
		case 7: busta_di(f, "registrazione=in un altro modo\n"); atteso = SGR_PIU_NUOVO; break;
		case 8: f->n = FILE_CAP + 1; atteso = SGR_PIU_NUOVO; break;
		case 9: f->n = 30; break; /* solo l'inizio di una busta */
		}
		const uint32_t prima = impronta();
		riaccendi(true);
		CHECK(leggi_reg(MAC1, "") == atteso && leggi_reg(MAC2, "camera") == SGR_OK);
		const sgr_conto k = sgr_sistema();
		CHECK(!k.convertiti && !k.restano && impronta() == prima);
		CHECK(!sgr_togli_se(DW_SIG_REGISTRAZIONE, MAC1, SGR_CHIAVE_PERSA) && !sgr_togli_se(DW_SIG_REGISTRAZIONE, MAC2, SGR_ROVINATO));
		CHECK(!sgr_togli_se(DW_SIG_REGISTRAZIONE, MAC1, SGR_NON_ADESSO) && impronta() == prima);
		CHECK(sgr_togli_se(DW_SIG_REGISTRAZIONE, MAC1, atteso) == (atteso == SGR_ROVINATO));
		CHECK((fs_cerca(p) != NULL) == (atteso != SGR_ROVINATO) && fs_cerca(p2));
		/* registrarla di nuovo funziona sempre */
		CHECK(salva_reg(MAC1, "nuova") && leggi_reg(MAC1, "nuova") == SGR_OK);
	}
	/* la scheda che non risponde, un errore alla volta: mai "rovinato", mai "manca" */
	scheda_nuova();
	riaccendi(true);
	CHECK(salva_reg(MAC1, "sala"));
	for (int q = 1; q < 40; q++) {
		riaccendi(true);
		guasta(FS_LENTA, q, 0); /* tre attese: la terza lettura riesce, o non riesce nessuna */
		const sgr_esito e = leggi_reg(MAC1, "sala");
		CHECK(e == SGR_OK || e == SGR_NON_ADESSO);
	}
	FS.rotta = D;
	FS.no_leggi = true;
	riaccendi(true);
	CHECK(leggi_reg(MAC1, "") == SGR_NON_ADESSO);
	/* senza il numero della PSVITA: niente si apre, niente si salva, e mai in chiaro */
	FS.rotta = NULL;
	FS.no_leggi = false;
	FS.psid_no = true;
	riaccendi(true);
	const uint32_t prima = impronta();
	CHECK(!sgr_pronto() && leggi_reg(MAC1, "") == SGR_NON_ADESSO && !salva_reg(MAC2, "x") && !sgr_togli(DW_SIG_ACCOUNT, NULL));
	sgr_sistema();
	CHECK(impronta() == prima);
	FS.psid_no = false;
	CHECK(sgr_pronto() && leggi_reg(MAC1, "sala") == SGR_OK);
	for (int i = 0; i < 2; i++) { /* tutto 00 o tutto FF non è un numero */
		memset(FS.psid, i ? 0xFF : 0, sizeof(FS.psid));
		riaccendi(true);
		CHECK(!sgr_pronto() && !salva_reg(MAC2, "x"));
	}
}

/* la cartella che non si legge fino in fondo: niente si converte e niente si dice mancante */
static void elenco(void)
{
	sgr_elenco e;
	scheda_nuova();
	fs_metti(D "02005e102030.dwreg", reg_testo(MAC1, "sala"), strlen(reg_testo(MAC1, "sala")));
	fs_metti(D "account.txt", id_testo(4), 12);
	fs_metti(D "PS5 salotto.DWREG", reg_testo(MAC2, "dal PC"), strlen(reg_testo(MAC2, "dal PC")));
	fs_metti(D "settings.txt", "x", 1);
	const uint32_t prima = impronta();
	for (int dopo = 1; dopo <= 4; dopo++) {
		FS.dread_no = dopo;
		FS.dread_volte = 2;
		riaccendi(true);
		sgr_guarda(&e);
		CHECK(!e.intero);
		FS.dread_volte = 2;
		CHECK(sgr_sistema().restano == 1 && impronta() == prima);
		FS.dread_volte = 1; /* un errore solo: riprova e basta */
		sgr_guarda(&e);
		CHECK(e.intero && e.n == 1 && e.account && !e.token && e.strani == 1 && !e.altri);
		CHECK_STR(e.strano[0], "PS5 salotto.DWREG");
	}
	FS.dread_no = 0;
	char t[2048];
	size_t n;
	CHECK(sgr_leggi_strano(e.strano[0], t, sizeof(t), &n) == SGR_OK && n == strlen(reg_testo(MAC2, "dal PC")));
	/* un nome che è un MAC, ma di un'altra PS5: si legge come sempre e resta com'è */
	fs_metti(D "02005e102099.dwreg", reg_testo(MAC2, "spostata"), strlen(reg_testo(MAC2, "spostata")));
	const sgr_conto k = sgr_sistema();
	CHECK(k.convertiti == 2 && !k.restano && leggi_reg(MAC1, "sala") == SGR_OK);
	CHECK(!fs_cerca(D "02005e102030.dwreg") && !fs_cerca(D "account.txt"));
	CHECK(fs_cerca(D "02005e102099.dwreg") && fs_cerca(D "PS5 salotto.DWREG"));
	CHECK(sgr_sistema().convertiti == 0);
	/* PSVITA nuova, senza la cartella: vuota, non "non si legge"; e il primo salvataggio la crea */
	memset(&FS, 0, sizeof(FS));
	FS.cartelle_vere = true;
	strcpy(FS.cartella[0], "ux0:data");
	memcpy(FS.psid, PSID_A, sizeof(PSID_A));
	riaccendi(true);
	sgr_guarda(&e);
	CHECK(e.intero && !e.n && !sgr_sistema().restano && leggi_reg(MAC1, "") == SGR_MANCA);
	CHECK(salva_reg(MAC1, "prima") && leggi_reg(MAC1, "prima") == SGR_OK);
}

/* PS5 e ID account non dipendono mai dalla memoria interna */
static void casa_senza_interna(void)
{
	scheda_nuova();
	FS.rotta = "ur0:";
	FS.no_leggi = FS.no_scrivi = FS.no_togli = FS.no_sync = true;
	riaccendi(true);
	CHECK(salva_reg(MAC1, "sala") && sgr_salva(DW_SIG_ACCOUNT, NULL, id_testo(2), 12, true));
	riaccendi(true);
	sgr_esito e;
	CHECK(leggi_reg(MAC1, "sala") == SGR_OK && leggi_id(&e) == 2);
}

/* "Cancella i miei dati": restano solo impostazioni e dati di un'altra PSVITA; senza il segreto le copie dell'accesso non si
 * aprono più */
static void cancella_tutto(void)
{
	scheda_nuova();
	memcpy(FS.psid, PSID_B, sizeof(PSID_B));
	riaccendi(true);
	CHECK(salva_reg(MAC1, "di B"));
	memcpy(FS.psid, PSID_A, sizeof(PSID_A));
	riaccendi(true);
	CHECK(salva_reg(MAC1, "sala") && sgr_salva(DW_SIG_TOKEN, NULL, token_testo(0), strlen(token_testo(0)), true));
	char p[PERCORSO_MAX];
	percorso(p, DW_SIG_TOKEN, NULL, true, false);
	static fs_file copia_token;
	copia_token = *fs_cerca(p);
	fs_metti(D "account.txt", id_testo(1), 12);
	fs_metti(D "vecchia.dwreg", "x", 1);
	fs_metti(D "settings.txt", "tema=1", 6);
	sgr_posto(0)->rp_key[0] = 7;
	sgr_modo(true);
	CHECK(sgr_cancella_tutto() && sgr_posto(0)->rp_key[0] == 0);
	CHECK(conta_file(D) == 2 && fs_cerca(D "settings.txt") && conta_file("ur0:") == 0);
	fs_metti(copia_token.nome, copia_token.b, copia_token.n); /* una copia su un'altra scheda */
	int q;
	riaccendi(true);
	CHECK(leggi_token(&q) == SGR_CHIAVE_PERSA);
	/* un file che non si lascia togliere: lo dice, toglie gli altri e di quello non resta il contenuto */
	CHECK(salva_reg(MAC1, "sala") && salva_reg(MAC2, "camera"));
	fs_metti(D "account.txt", id_testo(1), 12);
	FS.rotta = D "account";
	FS.no_togli = true;
	CHECK(!sgr_cancella_tutto());
	CHECK(conta_file(D) == 3 && fs_cerca(D "account.txt") && fs_cerca(D "account.txt")->n == 0);
	CHECK(sgr_posto(SGR_POSTI) == NULL && sgr_posto(-1) == NULL);
}

/* il registro lo legge chiunque riceva una segnalazione: mai un MAC, un segno, un nome o un pezzo di segreto */
static long g_righe;
static void registro(dw_log_level level, const char *msg, void *user)
{
	static const char *const MAI[] = {"02005", "02:00", ".dwreg", "finto", "MTIz", "sala", "camera", "psn-token", "account-", "AREi"};
	(void)level, (void)user;
	g_righe++;
	for (size_t i = 0; i < DW_ARRAY_LEN(MAI); i++) {
		CHECK(!strstr(msg, MAI[i]));
		if (strstr(msg, MAI[i]))
			fprintf(stderr, "  registro: \"%s\" in: %s\n", MAI[i], msg);
	}
	CHECK(!g_segno[0] || !strstr(msg, g_segno));
}

TEST(test_segreti)
{
	dw_log_set_callback(registro, NULL);
	giro_di_versioni();
	memoria_interna();
	due_psvita();
	non_si_apre();
	sync_che_non_riesce();
	segreto_piu_nuovo();
	senza_cifratura();
	elenco();
	casa_senza_interna();
	cancella_tutto();
	dw_log_set_callback(NULL, NULL);
	CHECK(g_righe > 100);
}
