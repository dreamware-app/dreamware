/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware: tutti i testi del client sugli aggiornamenti OTA, in due lingue, e come si compongono (versione, MB,
 * secondi, minuti). Specifica: research_notes/Aggiornamenti OTA/piano_tappa6.md, sezioni 2, 6, 7 e 8 (S1..S9 sono le
 * sue schermate, le lettere A, B, B2... quelle della tabella S2); la pagina "Aggiornamento delicato" è la sezione 10 di
 * piano_tappa5.md. Cosa mostrare lo decide dw/ota_vista.h: qui ci sono solo le frasi.
 * Niente funzioni Sce: si prova anche sul PC (core/tests/test_ota_testi.c: lunghezze, "PSVITA", valori).
 *
 *  - ott_testo, ott_componi: un testo da solo, o con i suoi valori;
 *  - ott_schermata, ott_avviso, ott_novita, ott_ritorno, ott_tasto_ps: una finestra intera (ott_finestra);
 *  - ott_sottotitolo, ott_messaggio, ott_download, ott_tempo, ott_attesa: una riga;
 *  - ott_delicata: i paragrafi dell'avviso delicato;
 *  - ott_licenza: quelli di Dreamware > Licenza. Non è un testo degli aggiornamenti, ma qui c'è già tutto quello che gli
 *    serve: la finestra alta, il posto per l'inglese e i test;
 *  - ott_apertura: le finestre di Dreamware > Apertura automatica (avvio_auto.h), qui per lo stesso motivo;
 *  - ott_update: quella di Dreamware Update che non si è installata da sola (installa_update.h).
 */
#ifndef DW_VITA_CLIENT_OTA_TESTI_H
#define DW_VITA_CLIENT_OTA_TESTI_H

#include "avvio_auto.h" /* avv_esito */
#include "dw/ota_vista.h"
#include "dwboot_blocco.h" /* dw_blocco */
#include "installa_update.h" /* iup_esito */
#include "testi.h"           /* lingua, composizione, decimali */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { OTT_IT = DWT_IT, OTT_EN = DWT_EN, OTT_LINGUE = DWT_LINGUE };

/* i testi stanno in ota_testi.def: uno per riga, con il posto sullo schermo, l'italiano e l'inglese */
#define ANCHE(id, posto)
#define ESEMPIO(id, it, en)
enum {
	OTT_T_NIENTE = 0, /* nessun testo: una casella dimenticata nelle tabelle sotto si vede nel test */
#define X(id, posto, it, en) id,
#include "ota_testi.def"
#undef X
	OTT_T_N
};

/* %s e %d li mette ott_componi, nell'ordine: nelle due lingue devono essere gli stessi. */
static const char *const OTT_TESTI[OTT_T_N][OTT_LINGUE] = {
	{"", ""},
#define X(id, posto, it, en) {it, en},
#include "ota_testi.def"
#undef X
};
#undef ANCHE
#undef ESEMPIO

/* ------------------------------------------------------------ prendere e comporre */

/* Testo id nella lingua (DWT_IT, tutto il resto inglese); "" per un id sconosciuto. */
static inline const char *ott_testo(int lingua, int id)
{
	return id < 0 || id >= OTT_T_N ? "" : OTT_TESTI[id][lingua == OTT_IT ? OTT_IT : OTT_EN];
}

/* Testo id con i suoi valori, v1 e v2 al posto dei %s, n1 e n2 al posto dei %d: la composizione è quella comune (testi.h) */
static inline void ott_componi(char *out, size_t cap, int lingua, int id, const char *v1, const char *v2, int n1, int n2)
{
	dwt_componi(out, cap, ott_testo(lingua, id), (dwt_valori){.s = {v1, v2}, .n = {n1, n2}});
}

#define OTT_MB (1024u * 1024u)

/* Byte in MB con un decimale: "2,2" (in inglese "2.2"). Mai "0,0" se qualcosa c'è. */
static inline void ott_mb(char *out, size_t cap, int lingua, uint64_t byte)
{
	uint64_t d = (byte * 10u + OTT_MB / 2u) / OTT_MB;
	if (d == 0 && byte > 0)
		d = 1;
	dwt_decimi(out, cap, lingua, (unsigned)d);
}

/* ------------------------------------------------------------ S1: sottotitolo della voce Aggiornamenti */

static const int OTT_SOTTO[DW_OTA_SOTTOTITOLI] = {
	[DW_OTA_ST_VERSIONE] = OTT_T_SOTTO_VERSIONE,
	[DW_OTA_ST_CERCA] = OTT_T_SOTTO_CERCA,
	[DW_OTA_ST_RECENTE] = OTT_T_SOTTO_RECENTE,
	[DW_OTA_ST_DISPONIBILE] = OTT_T_SOTTO_DISPONIBILE,
	[DW_OTA_ST_PRONTA] = OTT_T_SOTTO_PRONTA,
	[DW_OTA_ST_IN_PROVA] = OTT_T_SOTTO_IN_PROVA,
	[DW_OTA_ST_NON_FINITO] = OTT_T_SOTTO_NON_FINITO,
	[DW_OTA_ST_INTERVENTO] = OTT_T_SOTTO_INTERVENTO,
	[DW_OTA_ST_TOLTA] = OTT_T_SOTTO_TOLTA,
};

/* installata = DW_VERSIONE */
static inline void ott_sottotitolo(char *out, size_t cap, int lingua, const dw_ota_scelta *e, const char *installata)
{
	int id = (unsigned)e->sottotitolo < DW_OTA_SOTTOTITOLI ? OTT_SOTTO[e->sottotitolo] : OTT_T_SOTTO_VERSIONE;
	if (id == OTT_T_SOTTO_PRONTA && !e->versione[0])
		id = OTT_T_SOTTO_PRONTA_SENZA;
	ott_componi(out, cap, lingua, id, installata, e->versione, 0, 0);
}

/* ------------------------------------------------------------ finestre intere */

/* Già composta; "" = quella riga o quel pulsante non c'è. Con un pulsante solo X e O lo premono tutti e due. */
typedef struct {
	char titolo[64], riga1[128], riga2[128];
	char x[32], triangolo[32], o[32];
} ott_finestra;

/* Scritta di un pulsante (OTT_T_*). Senza default: un pulsante nuovo in dw/ota_vista.h lo fa notare il compilatore. */
static inline int ott_pulsante_id(dw_ota_pulsante p)
{
	switch (p) {
	case DW_OTA_P_NIENTE: return OTT_T_NIENTE;
	case DW_OTA_P_HO_CAPITO: return OTT_T_HO_CAPITO;
	case DW_OTA_P_CERCA: return OTT_T_CERCA_ORA;
	case DW_OTA_P_AGGIORNA: return OTT_T_AGGIORNA;
	case DW_OTA_P_RIPRENDI: return OTT_T_RIPRENDI;
	case DW_OTA_P_INSTALLA: return OTT_T_INSTALLA_ORA;
	case DW_OTA_P_RIPROVA: return OTT_T_RIPROVA;
	case DW_OTA_P_RIMETTI: return OTT_T_RIMETTI;
	case DW_OTA_P_APRI: return OTT_T_APRI;
	case DW_OTA_P_TOGLI: return OTT_T_TOGLI;
	case DW_OTA_P_TORNA: return OTT_T_TORNA;
	case DW_OTA_P_CHIUDI: return OTT_T_CHIUDI;
	case DW_OTA_P_PIU_TARDI: return OTT_T_PIU_TARDI;
	}
	return OTT_T_NIENTE;
}

typedef struct {
	int titolo, riga1, riga2; /* OTT_T_*; riga2 OTT_T_NIENTE = una riga sola */
} ott_righe;

static const ott_righe OTT_SCHERMATE[DW_OTA_SCHERMATE] = {
	[DW_OTA_SC_SENZA_CANALE] = {OTT_T_DREAMWARE, OTT_T_A_1, OTT_T_A_2},
	[DW_OTA_SC_RIPOSO] = {OTT_T_DREAMWARE, OTT_T_B_1, OTT_T_NIENTE},
	[DW_OTA_SC_AGGIORNATA] = {OTT_T_DREAMWARE, OTT_T_B2_1, OTT_T_NIENTE},
	[DW_OTA_SC_DISPONIBILE] = {OTT_T_DREAMWARE, OTT_T_C_1, OTT_T_NIENTE},
	[DW_OTA_SC_A_META] = {OTT_T_DREAMWARE, OTT_T_C_1, OTT_T_D_2},
	[DW_OTA_SC_PRONTA] = {OTT_T_DREAMWARE, OTT_T_E_1, OTT_T_E_2},
	[DW_OTA_SC_IN_PROVA] = {OTT_T_DREAMWARE, OTT_T_F_1, OTT_T_F_2},
	[DW_OTA_SC_IN_PROVA_RIAVVIA] = {OTT_T_DREAMWARE, OTT_T_MSG_RIAVVIA, OTT_T_F_2},
	[DW_OTA_SC_NON_FINITO] = {OTT_T_G_TITOLO, OTT_T_G_1, OTT_T_G_2},
	[DW_OTA_SC_SI_CHIUDE] = {OTT_T_DREAMWARE, OTT_T_I_1, OTT_T_I_2},
	[DW_OTA_SC_CHIUSURA_FERMA] = {OTT_T_DREAMWARE, OTT_T_I2_1, OTT_T_I2_2},
	[DW_OTA_SC_RIAVVIA] = {OTT_T_RIAVVIA, OTT_T_RIAVVIA_AGG, OTT_T_NIENTE},
	[DW_OTA_SC_REINSTALLA] = {OTT_T_DREAMWARE, OTT_T_L_1, OTT_T_L_2},
	[DW_OTA_SC_TORNATA_GUASTO] = {OTT_T_DREAMWARE, OTT_T_M_1, OTT_T_M_2},
	[DW_OTA_SC_TORNATA_MANO] = {OTT_T_DREAMWARE, OTT_T_M2_1, OTT_T_M2_2},
	[DW_OTA_SC_ILLEGGIBILE] = {OTT_T_N_TITOLO, OTT_T_N_1, OTT_T_N_2},
	[DW_OTA_SC_ILLEGGIBILE_FERMO] = {OTT_T_DREAMWARE, OTT_T_N2_1, OTT_T_N2_2},
};

/* S2: la finestra principale. installata = DW_VERSIONE, precedente = la versione P ("" = non c'è: allora niente "puoi
 * tornare alla P", e dw_ota_scegli non mette il triangolo). */
static inline void ott_schermata(ott_finestra *f, int lingua, const dw_ota_scelta *e, const char *installata,
                                 const char *precedente)
{
	memset(f, 0, sizeof(*f));
	if ((unsigned)e->schermata >= DW_OTA_SCHERMATE)
		return;
	const ott_righe *r = &OTT_SCHERMATE[e->schermata];
	const bool indietro = r->riga2 == OTT_T_F_2; /* l'unica riga che parla della versione precedente */
	ott_componi(f->titolo, sizeof(f->titolo), lingua, r->titolo, installata, NULL, 0, 0);
	ott_componi(f->riga1, sizeof(f->riga1), lingua, r->riga1, e->versione, NULL, 0, 0);
	if (!indietro || (precedente && precedente[0]))
		ott_componi(f->riga2, sizeof(f->riga2), lingua, r->riga2, indietro ? precedente : e->versione, NULL, 0, 0);
	ott_componi(f->x, sizeof(f->x), lingua, ott_pulsante_id(e->x), precedente, NULL, 0, 0);
	ott_componi(f->triangolo, sizeof(f->triangolo), lingua, ott_pulsante_id(e->triangolo), precedente, NULL, 0, 0);
	ott_componi(f->o, sizeof(f->o), lingua, ott_pulsante_id(e->o), precedente, NULL, 0, 0);
}

/* La tabella della sezione 7; x e o = scritte dei pulsanti (OTT_T_NIENTE = solo X) */
static const struct {
	ott_righe r;
	int x, o;
} OTT_AVVISI[DW_OTA_AVVISI] = {
	[DW_OTA_AV_NESSUNO] = {{OTT_T_NIENTE, OTT_T_NIENTE, OTT_T_NIENTE}, OTT_T_NIENTE, OTT_T_NIENTE},
	[DW_OTA_AV_WIFI] = {{OTT_T_WIFI, OTT_T_WIFI_1, OTT_T_WIFI_2}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_ORA] = {{OTT_T_ORA, OTT_T_ORA_1, OTT_T_ORA_2}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_SERVER] = {{OTT_T_SERVER, OTT_T_SERVER_1, OTT_T_SERVER_2}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_CONNESSIONE] = {{OTT_T_CONNESSIONE, OTT_T_CONNESSIONE_1, OTT_T_NIENTE}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_RISPOSTA] = {{OTT_T_RISPOSTA, OTT_T_RISPOSTA_1, OTT_T_PER_GIORNI}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_NON_AUTENTICO] = {{OTT_T_NON_AUTENTICO, OTT_T_NON_AUTENTICO_1, OTT_T_PER_GIORNI},
	                             OTT_T_HO_CAPITO, OTT_T_NIENTE},
	/* i testi di B2, e per DW_OTA_AV_REINSTALLA quelli di L: per questa di solito si rilegge lo stato e si apre B2 */
	[DW_OTA_AV_GIA_RECENTE] = {{OTT_T_DREAMWARE, OTT_T_B2_1, OTT_T_NIENTE}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_NIENTE_DI_NUOVO] = {{OTT_T_NIENTE_DI_NUOVO, OTT_T_NIENTE_DI_NUOVO_1, OTT_T_NIENTE},
	                               OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_A_MANO] = {{OTT_T_A_MANO, OTT_T_A_MANO_1, OTT_T_A_MANO_2}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_BATTERIA] = {{OTT_T_BATTERIA, OTT_T_BATTERIA_1, OTT_T_NIENTE}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_SPAZIO] = {{OTT_T_SPAZIO, OTT_T_SPAZIO_1, OTT_T_NIENTE}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_SCHEDA_PIENA] = {{OTT_T_PIENA, OTT_T_PIENA_1, OTT_T_NIENTE}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_SCHEDA_ERRORE] = {{OTT_T_SCHEDA, OTT_T_SCHEDA_1, OTT_T_NIENTE}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_INTERROTTO] = {{OTT_T_INTERROTTO, OTT_T_INTERROTTO_1, OTT_T_NIENTE}, OTT_T_RIPRENDI, OTT_T_CHIUDI},
	[DW_OTA_AV_FILE_ROVINATO] = {{OTT_T_ROVINATO, OTT_T_ROVINATO_1, OTT_T_NIENTE}, OTT_T_RIPROVA, OTT_T_CHIUDI},
	[DW_OTA_AV_RISCARICA] = {{OTT_T_RISCARICA, OTT_T_RISCARICA_1, OTT_T_NIENTE}, OTT_T_SCARICA_DI_NUOVO, OTT_T_CHIUDI},
	[DW_OTA_AV_REINSTALLA] = {{OTT_T_DREAMWARE, OTT_T_L_1, OTT_T_L_2}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_AGG_APERTA] = {{OTT_T_RIAVVIA, OTT_T_RIAVVIA_AGG, OTT_T_NIENTE}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_DWBOOT] = {{OTT_T_RIAVVIA, OTT_T_RIAVVIA_DWBOOT, OTT_T_NIENTE}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_DWBOOT_MAI] = {{OTT_T_DA_FINIRE, OTT_T_PERCHE_DWBOOT_MAI, OTT_T_DA_FINIRE_2}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_MEMORIA] = {{OTT_T_RIAVVIA, OTT_T_RIAVVIA_MEMORIA, OTT_T_NIENTE}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_NON_RIUSCITO] = {{OTT_T_NON_RIUSCITO, OTT_T_NON_RIUSCITO_1, OTT_T_NIENTE},
	                            OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_OCCUPATO] = {{OTT_T_OCCUPATO, OTT_T_OCCUPATO_1, OTT_T_NIENTE}, OTT_T_HO_CAPITO, OTT_T_NIENTE},
	[DW_OTA_AV_SENZA_PRECEDENTE] = {{OTT_T_SENZA_PRECEDENTE, OTT_T_SENZA_PRECEDENTE_1, OTT_T_NIENTE},
	                                OTT_T_HO_CAPITO, OTT_T_NIENTE},
};

/* Finestra di un avviso della sezione 7. servono e liberi sono byte e si leggono solo con DW_OTA_AV_SPAZIO (i primi
 * arrotondati in su e gli altri in giù: mai "Servono 33 MB: ce ne sono 33"). false = DW_OTA_AV_NESSUNO, niente da
 * dire. */
static inline bool ott_avviso(ott_finestra *f, int lingua, dw_ota_avviso a, const char *installata, uint64_t servono,
                              uint64_t liberi)
{
	memset(f, 0, sizeof(*f));
	if (a == DW_OTA_AV_NESSUNO || (unsigned)a >= DW_OTA_AVVISI)
		return false;
	const ott_righe *r = &OTT_AVVISI[a].r;
	const int s = (int)((servono + OTT_MB - 1u) / OTT_MB), l = (int)(liberi / OTT_MB);
	ott_componi(f->titolo, sizeof(f->titolo), lingua, r->titolo, installata, NULL, 0, 0);
	ott_componi(f->riga1, sizeof(f->riga1), lingua, r->riga1, NULL, NULL, s, l);
	ott_componi(f->riga2, sizeof(f->riga2), lingua, r->riga2, NULL, NULL, 0, 0);
	ott_componi(f->x, sizeof(f->x), lingua, OTT_AVVISI[a].x, NULL, NULL, 0, 0);
	ott_componi(f->o, sizeof(f->o), lingua, OTT_AVVISI[a].o, NULL, NULL, 0, 0);
	return true;
}

/* S4, novità: titolo, riga sotto il titolo (riga1) e pulsanti. Le note vengono dal manifesto (senza: OTT_T_NOVITA_VUOTE)
 * e sotto vanno le righe d'avviso (OTT_T_NOVITA_RITIRATA, OTT_T_NOVITA_DELICATA). riprendi = stesso manifesto del
 * download a metà. */
static inline void ott_novita(ott_finestra *f, int lingua, const char *nuova, const char *installata, uint64_t byte,
                              bool riprendi)
{
	char mb[24];
	memset(f, 0, sizeof(*f));
	ott_mb(mb, sizeof(mb), lingua, byte);
	ott_componi(f->titolo, sizeof(f->titolo), lingua, OTT_T_DREAMWARE, nuova, NULL, 0, 0);
	ott_componi(f->riga1, sizeof(f->riga1), lingua, OTT_T_NOVITA_RIGA, installata, mb, 0, 0);
	ott_componi(f->x, sizeof(f->x), lingua, riprendi ? OTT_T_RIPRENDI : OTT_T_SCARICA, NULL, NULL, 0, 0);
	ott_componi(f->o, sizeof(f->o), lingua, OTT_T_PIU_TARDI, NULL, NULL, 0, 0);
}

/* S7, ritorno indietro; riavvio = fra i file c'è un plugin (dw_oi_riavvio_dopo_ritorno); perde = dw_oi_ritorno_perde. */
static inline void ott_ritorno(ott_finestra *f, int lingua, const char *precedente, bool riavvio, bool perde)
{
	memset(f, 0, sizeof(*f));
	ott_componi(f->titolo, sizeof(f->titolo), lingua, OTT_T_TORNARE, precedente, NULL, 0, 0);
	ott_componi(f->riga1, sizeof(f->riga1), lingua, perde ? OTT_T_TORNARE_1_PERDE : OTT_T_TORNARE_1, NULL, NULL, 0, 0);
	ott_componi(f->riga2, sizeof(f->riga2), lingua, riavvio ? OTT_T_TORNARE_2_RIAVVIO : OTT_T_TORNARE_2, NULL, NULL, 0, 0);
	ott_componi(f->x, sizeof(f->x), lingua, OTT_T_RIPRISTINA, NULL, NULL, 0, 0);
	ott_componi(f->o, sizeof(f->o), lingua, OTT_T_ANNULLA, NULL, NULL, 0, 0);
}

/* S9, riprova del tasto PS. */
static inline void ott_tasto_ps(ott_finestra *f, int lingua)
{
	memset(f, 0, sizeof(*f));
	ott_componi(f->titolo, sizeof(f->titolo), lingua, OTT_T_PS_TITOLO, NULL, NULL, 0, 0);
	ott_componi(f->riga1, sizeof(f->riga1), lingua, OTT_T_PS_1, NULL, NULL, 0, 0);
	ott_componi(f->riga2, sizeof(f->riga2), lingua, OTT_T_PS_2, NULL, NULL, 0, 0);
	ott_componi(f->x, sizeof(f->x), lingua, OTT_T_RIPROVA, NULL, NULL, 0, 0);
	ott_componi(f->o, sizeof(f->o), lingua, OTT_T_ANNULLA, NULL, NULL, 0, 0);
}

/* ------------------------------------------------------------ righe sole */

/* Riga con i puntini che si muovono (S3, S6): il testo id senza i suoi "..." più 0-3 puntini secondo passo, che cresce
 * di 1 ogni 400 ms come nelle altre attese del client (dw_time_ms() / 400). */
static inline void ott_attesa(char *out, size_t cap, int lingua, int id, unsigned passo)
{
	const char *t = ott_testo(lingua, id);
	size_t n = strlen(t), k = 0;
	if (!out || cap == 0)
		return;
	if (n >= 3 && strcmp(t + n - 3, "...") == 0)
		n -= 3;
	if (dwt_accoda(out, cap, &k, t, n))
		dwt_accoda(out, cap, &k, "...", passo % 4u);
	out[k] = '\0';
}

/* S5: "1,2 di 2,2 MB · file 2 di 4"; file = quello in corso, da 1. */
static inline void ott_download(char *out, size_t cap, int lingua, uint64_t fatti, uint64_t tutti, int file, int n_file)
{
	char a[24], b[24];
	ott_mb(a, sizeof(a), lingua, fatti < tutti ? fatti : tutti);
	ott_mb(b, sizeof(b), lingua, tutti);
	ott_componi(out, cap, lingua, OTT_T_SCARICO_RIGA, a, b, file, n_file);
}

/* S5: il tempo di dw_ota_tempo, già arrotondato: 0 = riga vuota, fino a 90 in secondi, oltre in minuti (120, 180...). */
static inline void ott_tempo(char *out, size_t cap, int lingua, uint32_t secondi)
{
	const bool minuti = secondi > 90u;
	const int n = (int)(minuti ? (secondi + 30u) / 60u : secondi);
	ott_componi(out, cap, lingua, secondi == 0 ? OTT_T_NIENTE : minuti ? OTT_T_SCARICO_MINUTI : OTT_T_SCARICO_SECONDI,
	            NULL, NULL, n, 0);
}

/* S8: messaggio di fine di un aggiornamento (OTT_T_*). Senza default, come ott_pulsante_id. */
static inline int ott_messaggio_id(dw_oi_messaggio m)
{
	switch (m) {
	case DW_OI_M_NESSUNO: return OTT_T_NIENTE;
	case DW_OI_M_AGGIORNATO: return OTT_T_MSG_AGGIORNATO;
	case DW_OI_M_TORNATO_GUASTO: return OTT_T_MSG_TORNATO_GUASTO;
	case DW_OI_M_TORNATO_MANO: return OTT_T_MSG_TORNATO_MANO;
	case DW_OI_M_RIMASTO: return OTT_T_MSG_RIMASTO;
	case DW_OI_M_INTERROTTO: return OTT_T_MSG_INTERROTTO;
	case DW_OI_M_NON_RIUSCITO: return OTT_T_MSG_NON_RIUSCITO;
	case DW_OI_M_NON_VALIDO: return OTT_T_MSG_NON_VALIDO;
	case DW_OI_M_PIENA: return OTT_T_MSG_PIENA;
	case DW_OI_M_REINSTALLA: return OTT_T_MSG_REINSTALLA;
	case DW_OI_M_SENZA_RITORNO: return OTT_T_MSG_SENZA_RITORNO;
	case DW_OI_M_RIAVVIA: return OTT_T_MSG_RIAVVIA;
	}
	return OTT_T_NIENTE;
}

/* Il messaggio con la sua versione; true = colore d'avviso (tutti tranne "aggiornato" e "tornato" chiesto a mano). */
static inline bool ott_messaggio(char *out, size_t cap, int lingua, dw_oi_messaggio m, const char *versione)
{
	ott_componi(out, cap, lingua, ott_messaggio_id(m), versione, NULL, 0, 0);
	return m != DW_OI_M_NESSUNO && m != DW_OI_M_AGGIORNATO && m != DW_OI_M_TORNATO_MANO;
}

/* ------------------------------------------------------------ avviso "Aggiornamento delicato" (6.3) */

#define OTT_DELICATA_MAX 12
#define OTT_DELICATA_ATTESA_S 10 /* secondi prima che X si accenda; O funziona subito */

typedef struct {
	const char *testo;
	bool stacco; /* prima un po' di spazio: meno di una riga, il testo ne occupa già fino a 17 */
} ott_paragrafo;

/* I paragrafi della pagina, dall'alto, secondo i plugin che cambiano (almeno uno). Torna quanti sono. */
static inline int ott_delicata(ott_paragrafo p[OTT_DELICATA_MAX], int lingua, bool dwps, bool dwboot)
{
	const int id[OTT_DELICATA_MAX] = {dwps && dwboot ? OTT_T_DEL_TUTTI : dwboot ? OTT_T_DEL_DWBOOT : OTT_T_DEL_DWPS,
	                                  OTT_T_DEL_SONY,    OTT_T_DEL_CARICA,    OTT_T_DEL_STORTO,
	                                  OTT_T_DEL_MICROSD, OTT_T_DEL_SE,        OTT_T_DEL_PASSO_1,
	                                  OTT_T_DEL_PASSO_2, OTT_T_DEL_PASSO_3,   OTT_T_DEL_PASSO_4,
	                                  OTT_T_DEL_MENU_SONY, OTT_T_DEL_GARANZIA};
	int n = 0;
	for (int i = 0; i < OTT_DELICATA_MAX; i++) {
		if (id[i] == OTT_T_DEL_MICROSD && !dwboot)
			continue;
		p[n].testo = ott_testo(lingua, id[i]);
		p[n].stacco = id[i] == OTT_T_DEL_SE || id[i] == OTT_T_DEL_GARANZIA;
		n++;
	}
	return n;
}

/* Scritta di X: "Ho capito (10)" finché conta, poi "Ho capito". O è OTT_T_DEL_TARDI, il titolo OTT_T_DEL_TITOLO. */
static inline void ott_delicata_x(char *out, size_t cap, int lingua, int secondi)
{
	ott_componi(out, cap, lingua, secondi > 0 ? OTT_T_DEL_CAPITO_CONTA : OTT_T_DEL_CAPITO, NULL, NULL, secondi, 0);
}

/* ------------------------------------------------------------ Dreamware > Licenza */

#define OTT_LICENZA_MAX 5

/* I paragrafi della finestra, dall'alto. repo = dw_ota_canale_repo(DW_OTA_CANALE_STABILE), l'unico posto dove sta
 * l'indirizzo: NULL o "" = la riga del codice non c'è. codice: spazio per quella riga, deve restare valido quanto p. Torna
 * quanti sono. */
static inline int ott_licenza(ott_paragrafo p[OTT_LICENZA_MAX], int lingua, const char *repo, char *codice, size_t cap)
{
	static const int ID[OTT_LICENZA_MAX] = {OTT_T_LIC_LIBERO, OTT_T_LIC_GARANZIA, OTT_T_LIC_CODICE, OTT_T_LIC_TESTI,
	                                        OTT_T_LIC_SONY};
	int n = 0;
	for (int i = 0; i < OTT_LICENZA_MAX; i++) {
		p[n].testo = ott_testo(lingua, ID[i]);
		if (ID[i] == OTT_T_LIC_CODICE) {
			if (!repo || !repo[0])
				continue;
			ott_componi(codice, cap, lingua, ID[i], repo, NULL, 0, 0);
			p[n].testo = codice;
		}
		p[n].stacco = n > 0;
		n++;
	}
	return n;
}

/* ------------------------------------------------------------ Dreamware > Apertura automatica */

/* Sottotitolo della voce (OTT_T_*); con AVV_ATTIVA la voce non c'è. */
static inline int ott_apertura_sotto(avv_stato s)
{
	return s == AVV_DA_ATTIVARE ? OTT_T_AP_SOTTO_NO : s == AVV_DA_RIAVVIARE ? OTT_T_AP_SOTTO_RIAVVIA : OTT_T_AP_SOTTO_A_MANO;
}

typedef enum {
	OTT_AP_CHIEDE, /* Attiva, Non ora */
	OTT_AP_FATTA,  /* appena attivata: Riavvia ora, Più tardi */
	OTT_AP_CERA,   /* come sopra, ma la riga c'era già */
	OTT_AP_NO,     /* non riuscita: perche dice perché */
} ott_apertura_quale;

static inline void ott_apertura(ott_finestra *f, int lingua, ott_apertura_quale q, avv_esito perche)
{
	static const int PERCHE[AVV_ESITI] = {
		[AVV_OK] = OTT_T_AP_NO_SCRITTURA, /* non capita */
		[AVV_MANCA] = OTT_T_AP_NO_MANCA,         [AVV_STRANO] = OTT_T_AP_NO_STRANO,
		[AVV_LETTURA] = OTT_T_AP_NO_LETTURA,     [AVV_COPIA] = OTT_T_AP_NO_COPIA,
		[AVV_SCRITTURA] = OTT_T_AP_NO_SCRITTURA, [AVV_ROVINATO] = OTT_T_AP_NO_ROVINATO,
	};
	const bool chiede = q == OTT_AP_CHIEDE, no = q == OTT_AP_NO;
	const int riga1 = chiede ? OTT_T_AP_CHIEDE_1 : no ? PERCHE[perche] : OTT_T_AP_FATTA_1;
	const int riga2 = chiede              ? OTT_T_AP_CHIEDE_2
	                  : q == OTT_AP_CERA  ? OTT_T_AP_FATTA_2
	                  : q == OTT_AP_FATTA ? OTT_T_NIENTE
	                                      : perche == AVV_ROVINATO ? OTT_T_AP_RIMETTI : OTT_T_AP_A_MANO;
	memset(f, 0, sizeof(*f));
	ott_componi(f->titolo, sizeof(f->titolo), lingua, chiede ? OTT_T_AP_CHIEDE : no ? OTT_T_AP_NO : OTT_T_AP_FATTA, NULL, NULL, 0, 0);
	ott_componi(f->riga1, sizeof(f->riga1), lingua, riga1, NULL, NULL, 0, 0);
	ott_componi(f->riga2, sizeof(f->riga2), lingua, riga2, NULL, NULL, 0, 0);
	ott_componi(f->x, sizeof(f->x), lingua, chiede ? OTT_T_AP_ATTIVA : no ? OTT_T_HO_CAPITO : OTT_T_AP_RIAVVIA, NULL, NULL, 0, 0);
	ott_componi(f->o, sizeof(f->o), lingua, chiede ? OTT_T_AP_NON_ORA : no ? OTT_T_NIENTE : OTT_T_PIU_TARDI, NULL, NULL, 0, 0);
}

/* ------------------------------------------------------------ Dreamware > Blocco della PSVITA */

/* La voce c'è solo se dwboot ha smesso di togliere il blocco di Sony: di solito non c'è niente da scegliere. Con DW_BLOCCO_ERRORE
 * no: lì riprova già da solo a ogni accensione */
static inline bool ott_blocco_voce(dw_blocco b) { return b == DW_BLOCCO_SOSPESO; }

/* Richiesto di nuovo, e aspetta un riavvio? prove: c'è il contatore (lo toglie chi lo richiede). */
static inline bool ott_blocco_aspetta(dw_blocco b, bool prove) { return b == DW_BLOCCO_SOSPESO && !prove; }

typedef enum {
	OTT_BL_RIPROVA, /* Riprova, Annulla */
	OTT_BL_FATTO,   /* Riavvia ora, Più tardi */
	OTT_BL_FINESTRE
} ott_blocco_quale;

static inline void ott_blocco(ott_finestra *f, int lingua, ott_blocco_quale q)
{
	static const int T[OTT_BL_FINESTRE][5] = { /* titolo, riga 1, riga 2, X, O */
		[OTT_BL_RIPROVA] = {OTT_T_BL_RIPROVA, OTT_T_BL_RIPROVA_1, OTT_T_BL_RIPROVA_2, OTT_T_BL_RIPROVA_X, OTT_T_ANNULLA},
		[OTT_BL_FATTO] = {OTT_T_BL_FATTO, OTT_T_AP_FATTA_1, OTT_T_NIENTE, OTT_T_AP_RIAVVIA, OTT_T_PIU_TARDI},
	};
	memset(f, 0, sizeof(*f));
	ott_componi(f->titolo, sizeof(f->titolo), lingua, T[q][0], NULL, NULL, 0, 0);
	ott_componi(f->riga1, sizeof(f->riga1), lingua, T[q][1], NULL, NULL, 0, 0);
	ott_componi(f->riga2, sizeof(f->riga2), lingua, T[q][2], NULL, NULL, 0, 0);
	ott_componi(f->x, sizeof(f->x), lingua, T[q][3], NULL, NULL, 0, 0);
	ott_componi(f->o, sizeof(f->o), lingua, T[q][4], NULL, NULL, 0, 0);
}

/* ------------------------------------------------------------ Dreamware Update installata da Dreamware */

/* Solo con iup_da_dire(e) */
static inline void ott_update(ott_finestra *f, int lingua, iup_esito e)
{
	memset(f, 0, sizeof(*f));
	ott_componi(f->titolo, sizeof(f->titolo), lingua, OTT_T_UP_NO, NULL, NULL, 0, 0);
	ott_componi(f->riga1, sizeof(f->riga1), lingua, OTT_T_UP_SERVE, NULL, NULL, 0, 0);
	ott_componi(f->riga2, sizeof(f->riga2), lingua, e == IUP_PIENA ? OTT_T_UP_PIENA : OTT_T_UP_A_MANO, NULL, NULL, 0, 0);
	ott_componi(f->x, sizeof(f->x), lingua, OTT_T_HO_CAPITO, NULL, NULL, 0, 0);
}

#endif /* DW_VITA_CLIENT_OTA_TESTI_H */
