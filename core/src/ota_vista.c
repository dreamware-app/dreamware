/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware: aggiornamenti OTA, tappa 6: le scelte della pagina Aggiornamenti (vedi dw/ota_vista.h). Niente I/O.
 */
#include "dw/ota_vista.h"

#include <stdio.h>
#include <string.h>

/* ---------- ricorda.txt ---------- */

#define CONTROLLO_MAX 99999999999u /* 11 cifre: oltre l'anno 5000 */

static const char *const CANALI[DW_OTA_CANALI] = {"stabile", "prova"};

/* numero decimale senza zeri iniziali, 0..max */
static bool numero(const char *s, size_t n, uint64_t max, uint64_t *out)
{
	if (n == 0 || n > 11 || (n > 1 && s[0] == '0'))
		return false;
	uint64_t v = 0;
	for (size_t i = 0; i < n; i++) {
		if (s[i] < '0' || s[i] > '9')
			return false;
		v = v * 10u + (uint64_t)(s[i] - '0');
	}
	if (v > max)
		return false;
	*out = v;
	return true;
}

/* "maggiore.minore", ognuno da 0 a 99, come nel manifesto */
static bool versione_ok(const char *s, size_t n)
{
	const char *p = memchr(s, '.', n);
	uint64_t x;
	if (!p)
		return false;
	size_t a = (size_t)(p - s);
	return numero(s, a, 99, &x) && numero(p + 1, n - a - 1, 99, &x);
}

void dw_ota_ricorda_iniziale(dw_ota_ricorda *r, dw_ota_canale canale)
{
	memset(r, 0, sizeof(*r));
	r->canale = canale;
}

static bool ricorda_analizza(const char *testo, size_t len, dw_ota_ricorda *r)
{
	enum { K_FORMATO, K_CANALE, K_CONTROLLO, K_TROVATA, K_VERSIONE, K_AVVISATA, K_SALTATA, K_MANO, K_FINE, K_N };
	static const char *const CHIAVI[K_N] = {"formato",  "canale",  "controllo",    "trovata", "versione",
	                                        "avvisata", "saltata", "saltata_mano", "fine"};
	if (!testo || len == 0 || len > DW_OTA_RICORDA_TESTO_MAX || testo[len - 1] != '\n')
		return false;
	memset(r, 0, sizeof(*r));
	bool visto[K_N] = {false};
	size_t i = 0;
	while (i < len) {
		const char *riga = testo + i;
		const char *fine = memchr(riga, '\n', len - i);
		size_t rl = (size_t)(fine - riga);
		i += rl + 1;
		const char *uguale = memchr(riga, '=', rl);
		if (!uguale || uguale == riga)
			return false;
		size_t kl = (size_t)(uguale - riga), vl = rl - kl - 1;
		const char *v = uguale + 1;
		for (size_t k = 0; k < kl; k++)
			if (!((riga[k] >= 'a' && riga[k] <= 'z') || riga[k] == '_'))
				return false;
		int chi = -1;
		for (int k = 0; k < K_N; k++)
			if (strlen(CHIAVI[k]) == kl && memcmp(riga, CHIAVI[k], kl) == 0)
				chi = k;
		if (chi < 0)
			continue; /* chiave di una versione successiva: ignorata */
		if (visto[chi])
			return false;
		visto[chi] = true;
		uint64_t n = 0;
		bool ok;
		switch (chi) {
		case K_CANALE:
			ok = false;
			for (int c = 0; c < DW_OTA_CANALI; c++) {
				if (strlen(CANALI[c]) == vl && memcmp(v, CANALI[c], vl) == 0) {
					r->canale = (dw_ota_canale)c;
					ok = true;
				}
			}
			break;
		case K_CONTROLLO:
			ok = numero(v, vl, CONTROLLO_MAX, &n);
			r->controllo = (int64_t)n;
			break;
		case K_TROVATA:
			ok = numero(v, vl, DW_OTA_SERIE_MAX, &n);
			r->trovata = (uint32_t)n;
			break;
		case K_VERSIONE:
			ok = vl == 0 || (vl < sizeof(r->versione) && versione_ok(v, vl));
			if (ok)
				memcpy(r->versione, v, vl);
			break;
		case K_AVVISATA:
			ok = numero(v, vl, DW_OTA_SERIE_MAX, &n);
			r->avvisata = (uint32_t)n;
			break;
		case K_SALTATA:
			ok = numero(v, vl, DW_OTA_SERIE_MAX, &n);
			r->saltata = (uint32_t)n;
			break;
		case K_MANO:
			ok = numero(v, vl, 1, &n);
			r->saltata_mano = n == 1;
			break;
		case K_FINE:
			ok = vl == 1 && v[0] == '1' && i == len;
			break;
		default: /* K_FORMATO */
			ok = vl == 1 && v[0] == '1';
			break;
		}
		if (!ok)
			return false;
	}
	for (int k = 0; k < K_N; k++)
		if (!visto[k])
			return false;
	return r->trovata == 0 || r->versione[0] != '\0';
}

bool dw_ota_ricorda_leggi(const char *testo, size_t len, dw_ota_canale canale, dw_ota_ricorda *r)
{
	dw_ota_ricorda t;
	dw_ota_ricorda_iniziale(r, canale);
	if (!ricorda_analizza(testo, len, &t) || t.canale != canale)
		return false;
	*r = t;
	return true;
}

size_t dw_ota_ricorda_testo(const dw_ota_ricorda *r, char *out, size_t cap)
{
	if (!out || cap == 0)
		return 0;
	out[0] = '\0';
	if (!r || (unsigned)r->canale >= DW_OTA_CANALI || r->controllo < 0 || r->controllo > (int64_t)CONTROLLO_MAX ||
	    r->trovata > DW_OTA_SERIE_MAX || r->avvisata > DW_OTA_SERIE_MAX || r->saltata > DW_OTA_SERIE_MAX)
		return 0;
	if (r->versione[0] ? !versione_ok(r->versione, strlen(r->versione)) : r->trovata != 0)
		return 0;
	int n = snprintf(out, cap,
	                 "formato=1\ncanale=%s\ncontrollo=%lld\ntrovata=%u\nversione=%s\navvisata=%u\nsaltata=%u\n"
	                 "saltata_mano=%d\nfine=1\n",
	                 CANALI[r->canale], (long long)r->controllo, (unsigned)r->trovata, r->versione,
	                 (unsigned)r->avvisata, (unsigned)r->saltata, r->saltata_mano ? 1 : 0);
	if (n < 0 || (size_t)n >= cap) {
		out[0] = '\0';
		return 0;
	}
	return (size_t)n;
}

bool dw_ota_ricorda_cercato(dw_ota_ricorda *r, dw_ota_esito e, uint32_t serie, const char *versione, int64_t ora)
{
	if (e != DW_OTA_OK && e != DW_OTA_RIFIUTO_SERIE && e != DW_OTA_RIFIUTO_COMPATIBILE)
		return false;
	bool nuova = e != DW_OTA_RIFIUTO_SERIE;
	r->controllo = ora;
	r->trovata = nuova ? serie : 0;
	dw_strlcpy(r->versione, nuova ? versione : "", sizeof(r->versione));
	return true;
}

void dw_ota_ricorda_tornata(dw_ota_ricorda *r, uint32_t serie, const char *versione, bool mano)
{
	r->saltata = serie;
	r->saltata_mano = mano;
	if (r->trovata < serie) {
		r->trovata = serie;
		dw_strlcpy(r->versione, versione, sizeof(r->versione));
	}
}

/* ---------- schermata ---------- */

static bool chiusura(dw_oi_fase f)
{
	return f == DW_OI_PREPARATO || f == DW_OI_ANNULLATO || f == DW_OI_RIPRISTINATO;
}

/* righe 1-9: un aggiornamento aperto, o Dreamware Aggiornamento che manca. false = si guarda sotto */
static bool scegli_giornale(const dw_ota_disco *d, dw_ota_schermata *s)
{
	if (d->giornale < 0) {
		*s = d->elenco       ? DW_OTA_SC_NON_FINITO
		     : d->scartabile ? DW_OTA_SC_ILLEGGIBILE
		                     : DW_OTA_SC_ILLEGGIBILE_FERMO;
		return true;
	}
	if (d->giornale > 0 && (d->fase == DW_OI_INSTALLA || d->fase == DW_OI_RIPRISTINO)) {
		*s = DW_OTA_SC_NON_FINITO;
		return true;
	}
	if (d->giornale > 0 && chiusura(d->fase)) {
		*s = d->fermo             ? DW_OTA_SC_REINSTALLA
		     : d->aggiorna_aperta ? DW_OTA_SC_RIAVVIA /* finché è aperta il client non può chiudere niente */
		     : d->al_lavoro       ? DW_OTA_SC_SI_CHIUDE
		                          : DW_OTA_SC_CHIUSURA_FERMA;
		return true;
	}
	if (d->giornale > 0 && d->fase == DW_OI_PROVA) {
		/* dalla 2ª apertura con un plugin non visto si propone di tornare indietro (tappa 5, 5.3) */
		*s = !d->plugin_non_visti ? DW_OTA_SC_IN_PROVA
		     : d->avvii >= 2      ? DW_OTA_SC_NON_FINITO
		                          : DW_OTA_SC_IN_PROVA_RIAVVIA;
		return true;
	}
	if (d->in_prova) {
		*s = DW_OTA_SC_CHIUSURA_FERMA;
		return true;
	}
	if (!d->aggiorna_installata) {
		*s = DW_OTA_SC_REINSTALLA;
		return true;
	}
	return false;
}

/* righe 10-18: quale versione proporre */
static dw_ota_schermata scegli_versione(const dw_ota_disco *d, const dw_ota_ricorda *r, dw_ota_scelta *e)
{
	bool letto = d->pacchetto == DW_OTA_PK_BUONO || d->pacchetto == DW_OTA_PK_DA_VERIFICARE;
	bool vale = letto && d->pacchetto_serie > d->serie_installata && d->pacchetto_serie >= r->trovata;
	if (vale) {
		e->serie = d->pacchetto_serie;
		dw_strlcpy(e->versione,
		           d->pacchetto_versione[0]            ? d->pacchetto_versione
		           : d->pacchetto_serie == r->trovata ? r->versione
		                                               : "",
		           sizeof(e->versione));
		return DW_OTA_SC_PRONTA;
	}
	/* superato o non valido: non deve restare a promettere un'installazione che sarebbe rifiutata. Con un errore di
	 * lettura, o prima della verifica, non si tocca niente (R6) */
	e->togli_pacchetto = d->pacchetto == DW_OTA_PK_BUONO || d->pacchetto == DW_OTA_PK_RIFIUTATO;
	if (r->trovata > d->serie_installata) {
		e->serie = r->trovata;
		dw_strlcpy(e->versione, r->versione, sizeof(e->versione));
		if (r->trovata == r->saltata)
			return r->saltata_mano ? DW_OTA_SC_TORNATA_MANO : DW_OTA_SC_TORNATA_GUASTO;
		return d->pacchetto == DW_OTA_PK_ASSENTE && d->manifesto_serie == r->trovata ? DW_OTA_SC_A_META
		                                                                             : DW_OTA_SC_DISPONIBILE;
	}
	if (!d->canale)
		return DW_OTA_SC_SENZA_CANALE;
	return dw_ota_controllo_recente(d->ora, r->controllo) ? DW_OTA_SC_AGGIORNATA : DW_OTA_SC_RIPOSO;
}

dw_ota_scelta dw_ota_scegli(const dw_ota_disco *d)
{
	/* sottotitolo e pulsanti di ogni schermata (S1, S2); torna = "Torna alla P" è previsto sul triangolo */
	static const struct {
		dw_ota_sottotitolo sotto;
		dw_ota_pulsante x, o;
		bool torna;
	} T[DW_OTA_SCHERMATE] = {
		[DW_OTA_SC_SENZA_CANALE] = {DW_OTA_ST_VERSIONE, DW_OTA_P_HO_CAPITO, DW_OTA_P_CHIUDI, true},
		[DW_OTA_SC_RIPOSO] = {DW_OTA_ST_CERCA, DW_OTA_P_CERCA, DW_OTA_P_CHIUDI, true},
		[DW_OTA_SC_AGGIORNATA] = {DW_OTA_ST_RECENTE, DW_OTA_P_CERCA, DW_OTA_P_CHIUDI, true},
		[DW_OTA_SC_DISPONIBILE] = {DW_OTA_ST_DISPONIBILE, DW_OTA_P_AGGIORNA, DW_OTA_P_CHIUDI, true},
		[DW_OTA_SC_A_META] = {DW_OTA_ST_DISPONIBILE, DW_OTA_P_RIPRENDI, DW_OTA_P_CHIUDI, true},
		[DW_OTA_SC_PRONTA] = {DW_OTA_ST_PRONTA, DW_OTA_P_INSTALLA, DW_OTA_P_PIU_TARDI, true},
		[DW_OTA_SC_IN_PROVA] = {DW_OTA_ST_IN_PROVA, DW_OTA_P_HO_CAPITO, DW_OTA_P_CHIUDI, true},
		[DW_OTA_SC_IN_PROVA_RIAVVIA] = {DW_OTA_ST_IN_PROVA, DW_OTA_P_HO_CAPITO, DW_OTA_P_CHIUDI, true},
		[DW_OTA_SC_NON_FINITO] = {DW_OTA_ST_NON_FINITO, DW_OTA_P_APRI, DW_OTA_P_PIU_TARDI, false},
		[DW_OTA_SC_SI_CHIUDE] = {DW_OTA_ST_NON_FINITO, DW_OTA_P_HO_CAPITO, DW_OTA_P_NIENTE, false},
		[DW_OTA_SC_CHIUSURA_FERMA] = {DW_OTA_ST_NON_FINITO, DW_OTA_P_RIPROVA, DW_OTA_P_CHIUDI, false},
		[DW_OTA_SC_RIAVVIA] = {DW_OTA_ST_NON_FINITO, DW_OTA_P_HO_CAPITO, DW_OTA_P_NIENTE, false},
		[DW_OTA_SC_REINSTALLA] = {DW_OTA_ST_INTERVENTO, DW_OTA_P_HO_CAPITO, DW_OTA_P_NIENTE, false},
		[DW_OTA_SC_TORNATA_GUASTO] = {DW_OTA_ST_TOLTA, DW_OTA_P_RIPROVA, DW_OTA_P_CHIUDI, true},
		[DW_OTA_SC_TORNATA_MANO] = {DW_OTA_ST_TOLTA, DW_OTA_P_RIMETTI, DW_OTA_P_CHIUDI, true},
		[DW_OTA_SC_ILLEGGIBILE] = {DW_OTA_ST_INTERVENTO, DW_OTA_P_TOGLI, DW_OTA_P_PIU_TARDI, false},
		[DW_OTA_SC_ILLEGGIBILE_FERMO] = {DW_OTA_ST_INTERVENTO, DW_OTA_P_HO_CAPITO, DW_OTA_P_NIENTE, false},
	};
	dw_ota_ricorda vuoto;
	dw_ota_ricorda_iniziale(&vuoto, DW_OTA_CANALE_STABILE);
	const dw_ota_ricorda *r = d->ricorda ? d->ricorda : &vuoto;
	dw_ota_scelta e;
	memset(&e, 0, sizeof(e));
	if (!scegli_giornale(d, &e.schermata))
		e.schermata = scegli_versione(d, r, &e);
	e.sottotitolo = T[e.schermata].sotto;
	e.x = T[e.schermata].x;
	e.o = T[e.schermata].o;
	if (T[e.schermata].torna && d->precedente)
		e.triangolo = DW_OTA_P_TORNA;
	else if (e.x == DW_OTA_P_HO_CAPITO)
		e.o = DW_OTA_P_NIENTE; /* "Ho capito" e "Chiudi" da soli sarebbero la stessa cosa due volte */
	if (e.schermata == DW_OTA_SC_PRONTA && d->pacchetto != DW_OTA_PK_BUONO)
		e.x = DW_OTA_P_NIENTE;
	e.pallino = e.sottotitolo == DW_OTA_ST_DISPONIBILE || e.sottotitolo == DW_OTA_ST_PRONTA ||
	            e.sottotitolo == DW_OTA_ST_NON_FINITO || e.sottotitolo == DW_OTA_ST_INTERVENTO;
	if (e.serie != 0 && e.serie == r->saltata)
		e.pallino = false; /* già tornata indietro una volta: si può rimettere, ma non si ricorda da sola */
	return e;
}

/* ---------- barra e tempo ---------- */

uint32_t dw_ota_barra(const dw_ota_avanzamento *a, uint32_t prima)
{
	uint64_t byte = a->byte_fatti + a->byte_ora;
	uint32_t file = a->file_fatti + (a->byte_ora > 0 ? 1u : 0u); /* il primo byte arriva finiti i rimandi */
	if (byte > a->byte)
		byte = a->byte;
	if (file > a->file)
		file = a->file;
	uint64_t tutto = a->byte + (uint64_t)a->file * DW_OTA_BARRA_FISSO;
	uint32_t ora = tutto ? (uint32_t)((byte + (uint64_t)file * DW_OTA_BARRA_FISSO) * DW_OTA_BARRA_PIENA / tutto) : 0;
	return ora > prima ? ora : prima;
}

uint32_t dw_ota_tempo(uint32_t inizio, uint32_t barra, uint64_t passati_ms)
{
	if (passati_ms < 2000u || barra <= inizio || barra >= DW_OTA_BARRA_PIENA)
		return 0;
	uint64_t resta = passati_ms * (DW_OTA_BARRA_PIENA - barra) / (barra - inizio);
	if (resta < 5000u)
		return 0;
	if (resta > 90000u)
		return (uint32_t)((resta + 30000u) / 60000u * 60u);
	return (uint32_t)((resta + 2500u) / 5000u * 5u);
}

/* ---------- controllo automatico ---------- */

bool dw_ota_controllo_recente(int64_t ora, int64_t controllo)
{
	return controllo > 0 && controllo <= ora && ora - controllo < DW_OTA_AUTO_OGNI_S;
}

bool dw_ota_auto_giro(dw_ota_auto *a, const dw_ota_auto_in *in)
{
	if (in->risvegli != a->risvegli) {
		a->risvegli = in->risvegli;
		a->fallito = false;
		a->conta = false;
	}
	if (in->ora_us < a->giro_us || in->ora_us - a->giro_us > DW_OTA_AUTO_BUCO_US || !in->wifi)
		a->conta = false;
	a->giro_us = in->ora_us;
	if (!a->conta) {
		a->conta = in->wifi;
		a->da_us = in->ora_us;
		return false;
	}
	if (in->ora_us - a->da_us < DW_OTA_AUTO_ATTESA_US || a->fallito || !in->acceso || !in->canale || !in->avviato ||
	    !in->ora_ok || in->occupato || dw_ota_controllo_recente(in->ora, in->controllo))
		return false;
	a->conta = false;
	return true;
}

bool dw_ota_da_annunciare(const dw_ota_ricorda *r, uint32_t serie_installata)
{
	return r && r->trovata > serie_installata && r->trovata > r->avvisata && r->trovata != r->saltata;
}

/* ---------- messaggi ---------- */

#define SCHEDA_MARGINE (1024u * 1024u)

static dw_ota_avviso avviso_scheda(int64_t libero, uint64_t mancano)
{
	return libero >= 0 && (uint64_t)libero < mancano + SCHEDA_MARGINE ? DW_OTA_AV_SCHEDA_PIENA
	                                                                  : DW_OTA_AV_SCHEDA_ERRORE;
}

static dw_ota_avviso avviso_rete(bool file) { return file ? DW_OTA_AV_INTERROTTO : DW_OTA_AV_CONNESSIONE; }

static dw_ota_avviso avviso_err(bool file, dw_err e, int64_t libero, uint64_t mancano)
{
	switch (e) {
	case DW_OK:
	case DW_ERR_CANCELLED:
		return DW_OTA_AV_NESSUNO;
	case DW_ERR_NETWORK:
	case DW_ERR_TIMEOUT:
		return avviso_rete(file);
	case DW_ERR_CLOCK:
		return DW_OTA_AV_ORA;
	case DW_ERR_CRYPTO:
		return DW_OTA_AV_SERVER;
	case DW_ERR_BUFFER:
		return DW_OTA_AV_MEMORIA;
	case DW_ERR_UNKNOWN:
		return avviso_scheda(libero, mancano);
	case DW_ERR_PARSE:
	case DW_ERR_INVALID:
	case DW_ERR_REFUSED:
	case DW_ERR_UNSUPPORTED:
		break;
	}
	return DW_OTA_AV_RISPOSTA;
}

dw_ota_avviso dw_ota_avviso_scarico(bool file, dw_err e, dw_scarico_fine fine, int64_t libero, uint64_t mancano)
{
	switch (fine) { /* senza default: un codice nuovo di dw/scarico.h si fa notare dal compilatore */
	case DW_SCARICO_FATTO:
	case DW_SCARICO_RETE:
		return avviso_err(file, e, libero, mancano);
	case DW_SCARICO_CORTO:
	case DW_SCARICO_TEMPO:
		return avviso_rete(file);
	case DW_SCARICO_ANNULLATO:
	case DW_SCARICO_FERMATO:
		return DW_OTA_AV_NESSUNO;
	case DW_SCARICO_FILE:
		return avviso_scheda(libero, mancano);
	case DW_SCARICO_MEMORIA:
		return DW_OTA_AV_MEMORIA;
	case DW_SCARICO_URL:
	case DW_SCARICO_RIMANDO:
	case DW_SCARICO_TROPPI_RIMANDI:
	case DW_SCARICO_HTTP:
	case DW_SCARICO_RISPOSTA:
	case DW_SCARICO_NON_SUPPORTATO:
	case DW_SCARICO_RANGE:
	case DW_SCARICO_TROPPO_GRANDE:
	case DW_SCARICO_DIMENSIONE:
	case DW_SCARICO_PARAMETRI:
		break;
	}
	return DW_OTA_AV_RISPOSTA;
}

dw_ota_avviso dw_ota_avviso_verifica(dw_ota_esito e, uint32_t serie, uint32_t serie_installata, bool formato_ok)
{
	switch (e) {
	case DW_OTA_OK:
		return formato_ok ? DW_OTA_AV_NESSUNO : DW_OTA_AV_A_MANO;
	case DW_OTA_RIFIUTO_SERIE: /* più alta dell'installata: sotto una già vista, o oltre il tetto */
		return serie <= serie_installata ? DW_OTA_AV_GIA_RECENTE : DW_OTA_AV_NIENTE_DI_NUOVO;
	case DW_OTA_RIFIUTO_COMPATIBILE:
	case DW_OTA_RIFIUTO_FORMATO: /* qui la firma è già buona (manifesto e firma spaiati danno RIFIUTO_FIRMA): il rilascio è
	                              * vero, ma con regole nate dopo questa versione. Riprovare non serve */
		return DW_OTA_AV_A_MANO;
	case DW_OTA_ERRORE: /* errore di Mbed TLS: in pratica la memoria */
		return DW_OTA_AV_MEMORIA;
	case DW_OTA_RIFIUTO_DIMENSIONI:
	case DW_OTA_RIFIUTO_FIRMA:
	case DW_OTA_RIFIUTO_CHIAVE:
	case DW_OTA_RIFIUTO_CANALE:
	case DW_OTA_RIFIUTO_REVOCA:
		break;
	}
	return DW_OTA_AV_NON_AUTENTICO;
}
