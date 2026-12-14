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

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { OTT_IT, OTT_EN, OTT_LINGUE };

enum {
	OTT_T_NIENTE = 0,        /* nessun testo: una casella dimenticata nelle tabelle sotto si vede nel test */

	/* S1: le voci del menu e i sottotitoli (dw_ota_sottotitolo): %s = versione installata, poi quella nuova */
	OTT_T_AGGIORNAMENTI,     /* anche titolo della ricerca (S3) */
	OTT_T_SOTTO_VERSIONE,
	OTT_T_SOTTO_CERCA,
	OTT_T_SOTTO_RECENTE,
	OTT_T_SOTTO_DISPONIBILE,
	OTT_T_SOTTO_PRONTA,
	OTT_T_SOTTO_PRONTA_SENZA, /* la versione pronta non si sa ancora (dw_ota_scelta.versione vuota) */
	OTT_T_SOTTO_IN_PROVA,
	OTT_T_SOTTO_NON_FINITO,
	OTT_T_SOTTO_INTERVENTO,
	OTT_T_SOTTO_TOLTA,
	OTT_T_AUTO,
	OTT_T_AUTO_SI,
	OTT_T_AUTO_NO,

	/* S2: la finestra principale; pulsanti (dw_ota_pulsante), poi titolo e righe di ogni schermata */
	OTT_T_HO_CAPITO,
	OTT_T_CERCA_ORA,
	OTT_T_AGGIORNA,
	OTT_T_RIPRENDI,
	OTT_T_INSTALLA_ORA,
	OTT_T_RIPROVA,
	OTT_T_RIMETTI,
	OTT_T_APRI,
	OTT_T_TOGLI,
	OTT_T_TORNA,             /* %s: la versione precedente */
	OTT_T_CHIUDI,
	OTT_T_PIU_TARDI,
	OTT_T_ANNULLA,           /* questi tre non sono in dw_ota_pulsante */
	OTT_T_SCARICA,
	OTT_T_SCARICA_DI_NUOVO,
	OTT_T_DREAMWARE,         /* titolo: %s versione (S2 quella installata, S4 quella nuova) */
	OTT_T_A_1,
	OTT_T_A_2,
	OTT_T_B_1,
	OTT_T_B2_1,
	OTT_T_C_1,               /* %s, anche D */
	OTT_T_D_2,
	OTT_T_E_1,               /* %s */
	OTT_T_E_2,
	OTT_T_F_1,
	OTT_T_F_2,               /* %s: la versione precedente */
	OTT_T_G_TITOLO,          /* finestra di main.c: anche dalla 2ª apertura con un plugin non visto */
	OTT_T_G_1,
	OTT_T_G_2,
	OTT_T_I_1,
	OTT_T_I_2,
	OTT_T_I2_1,
	OTT_T_I2_2,
	OTT_T_L_1,
	OTT_T_L_2,
	OTT_T_M_1,               /* %s */
	OTT_T_M_2,
	OTT_T_M2_1,              /* %s */
	OTT_T_M2_2,
	OTT_T_N_TITOLO,          /* finestra di main.c */
	OTT_T_N_1,
	OTT_T_N_2,
	OTT_T_N2_1,
	OTT_T_N2_2,

	/* S3: ricerca (titolo OTT_T_AGGIORNAMENTI, pulsante OTT_T_ANNULLA) */
	OTT_T_CERCO,
	OTT_T_ANNULLO,           /* anche S5 */

	/* S4: novità */
	OTT_T_NOVITA_RIGA,       /* %s versione installata, %s MB */
	OTT_T_NOVITA_VUOTE,
	OTT_T_NOVITA_RITIRATA,   /* colore d'avviso, come quella sotto */
	OTT_T_NOVITA_DELICATA,

	/* S5: download */
	OTT_T_SCARICO,           /* titolo, %s */
	OTT_T_SCARICO_RIGA,      /* %s di %s MB, file %d di %d */
	OTT_T_SCARICO_SECONDI,   /* %d */
	OTT_T_SCARICO_MINUTI,    /* %d, sempre da 2 in su */
	OTT_T_SCARICO_CONTROLLO,
	OTT_T_SCARICO_RIPROVO,   /* %d di %d */

	/* S6: preparazione. S7: ritorno indietro */
	OTT_T_PREPARO,
	OTT_T_NON_SPEGNERE,
	OTT_T_ASPETTA,
	OTT_T_TORNARE,           /* %s */
	OTT_T_TORNARE_1,         /* come AGM_T_TORNARE_RIGA di vita/aggiorna/menu_logica.h */
	OTT_T_TORNARE_1_PERDE,   /* quella versione non legge i dati cifrati; come AGM_T_TORNARE_PERDE */
	OTT_T_TORNARE_2,
	OTT_T_TORNARE_2_RIAVVIO, /* fra i file c'è un plugin */
	OTT_T_RIPRISTINA,
	OTT_T_TORNO,             /* titolo dell'attesa, %s */

	/* S8: messaggi al centro. I primi tre della tappa 6, gli altri quelli di dw_oi_messaggio */
	OTT_T_MSG_DISPONIBILE,   /* %s */
	OTT_T_MSG_RITIRATA,      /* %s installata; colore d'avviso */
	OTT_T_MSG_ANNULLATO,
	OTT_T_MSG_AGGIORNATO,    /* %s */
	OTT_T_MSG_TORNATO_GUASTO, /* %s */
	OTT_T_MSG_TORNATO_MANO,  /* %s */
	OTT_T_MSG_RIMASTO,       /* %s */
	OTT_T_MSG_INTERROTTO,
	OTT_T_MSG_NON_RIUSCITO,  /* anche dwo_installa */
	OTT_T_MSG_NON_VALIDO,    /* anche dwo_installa */
	OTT_T_MSG_PIENA,         /* anche dwo_installa */
	OTT_T_MSG_REINSTALLA,    /* anche dwo_installa e dwo_ripristina */
	OTT_T_MSG_SENZA_RITORNO,
	OTT_T_MSG_RIAVVIA,       /* anche riga 1 della schermata F con un plugin non ancora visto */

	/* S9: riprova del tasto PS */
	OTT_T_PS_VOCE,
	OTT_T_PS_SOTTO,
	OTT_T_PS_TITOLO,
	OTT_T_PS_1,
	OTT_T_PS_2,
	OTT_T_PS_BENE,           /* com'è andata */
	OTT_T_PS_MALE,

	/* sezione 7 (dw_ota_avviso): titoli e righe */
	OTT_T_WIFI,
	OTT_T_WIFI_1,
	OTT_T_WIFI_2,
	OTT_T_ORA,
	OTT_T_ORA_1,
	OTT_T_ORA_2,
	OTT_T_SERVER,
	OTT_T_SERVER_1,
	OTT_T_SERVER_2,
	OTT_T_CONNESSIONE,
	OTT_T_CONNESSIONE_1,
	OTT_T_RISPOSTA,
	OTT_T_RISPOSTA_1,
	OTT_T_NON_AUTENTICO,
	OTT_T_NON_AUTENTICO_1,
	OTT_T_PER_GIORNI,        /* riga 2 delle due sopra: può essere questa versione a non capire più il server o la chiave */
	OTT_T_NIENTE_DI_NUOVO,
	OTT_T_NIENTE_DI_NUOVO_1,
	OTT_T_A_MANO,
	OTT_T_A_MANO_1,
	OTT_T_A_MANO_2,
	OTT_T_BATTERIA,
	OTT_T_BATTERIA_1,
	OTT_T_SPAZIO,
	OTT_T_SPAZIO_1,          /* %d servono, %d ce ne sono */
	OTT_T_PIENA,
	OTT_T_PIENA_1,
	OTT_T_SCHEDA,
	OTT_T_SCHEDA_1,
	OTT_T_INTERROTTO,
	OTT_T_INTERROTTO_1,
	OTT_T_ROVINATO,
	OTT_T_ROVINATO_1,
	OTT_T_RISCARICA,
	OTT_T_RISCARICA_1,
	OTT_T_RIAVVIA,           /* tre cause, lo stesso titolo */
	OTT_T_RIAVVIA_AGG,
	OTT_T_RIAVVIA_DWBOOT,
	OTT_T_RIAVVIA_MEMORIA,
	OTT_T_DA_FINIRE,         /* plugin d'avvio mai partito: titolo, OTT_T_PERCHE_DWBOOT_MAI e questa */
	OTT_T_DA_FINIRE_2,
	OTT_T_NON_RIUSCITO,
	OTT_T_NON_RIUSCITO_1,
	OTT_T_OCCUPATO,
	OTT_T_OCCUPATO_1,
	OTT_T_SENZA_PRECEDENTE,
	OTT_T_SENZA_PRECEDENTE_1,

	/* frasi della tappa 4: perché non si può installare o tornare indietro (vita/client/ota_installa.c) */
	OTT_T_PERCHE_APRE,       /* Dreamware non è ancora nel menu */
	OTT_T_PERCHE_MEMORIA,
	OTT_T_PERCHE_NIENTE,     /* manca pronto.txt */
	OTT_T_PERCHE_LETTURA,
	OTT_T_PERCHE_APERTO,     /* R8: un aggiornamento da finire */
	OTT_T_PERCHE_CHIUDI_AGG,
	OTT_T_PERCHE_DWBOOT,
	OTT_T_PERCHE_DWBOOT_MAI, /* anche riga 1 di DW_OTA_AV_DWBOOT_MAI */
	OTT_T_PERCHE_BATTERIA,
	OTT_T_PERCHE_ROVINATO,
	OTT_T_PERCHE_PIENA,      /* prima delle copie; mentre scrive è OTT_T_MSG_PIENA */
	OTT_T_PERCHE_PRECEDENTE,
	OTT_T_NON_TOLTO,         /* "Togli" non è riuscito */
	/* ... e perché Dreamware è occupato (ota_occupato in vita/client/main.c) */
	OTT_T_OCC_PARTITA,
	OTT_T_OCC_REGISTRA,
	OTT_T_OCC_PSN,
	OTT_T_OCC_PROVA,         /* solo sviluppo */
	OTT_T_OCC_POCO,

	/* Dreamware > Licenza */
	OTT_T_LICENZA,           /* voce del menu e titolo */
	OTT_T_LIC_SOTTO,
	OTT_T_LIC_RIGA,          /* %s = DW_VERSIONE */
	OTT_T_LIC_LIBERO,
	OTT_T_LIC_GARANZIA,
	OTT_T_LIC_CODICE,        /* %s = dw_ota_canale_repo del canale stabile; senza, il paragrafo non c'è */
	OTT_T_LIC_TESTI,
	OTT_T_LIC_SONY,

	/* Dreamware > Apertura automatica: la voce, i sottotitoli secondo avv_stato, le finestre */
	OTT_T_AP_VOCE,
	OTT_T_AP_SOTTO_NO,
	OTT_T_AP_SOTTO_RIAVVIA,
	OTT_T_AP_SOTTO_A_MANO,
	OTT_T_AP_CHIEDE,         /* titolo, anche alla prima apertura */
	OTT_T_AP_CHIEDE_1,
	OTT_T_AP_CHIEDE_2,
	OTT_T_AP_ATTIVA,
	OTT_T_AP_NON_ORA,
	OTT_T_AP_FATTA,          /* titolo */
	OTT_T_AP_FATTA_1,
	OTT_T_AP_FATTA_2,        /* solo se la riga c'era già: forse un riavvio non è bastato */
	OTT_T_AP_RIAVVIA,
	OTT_T_AP_NO,             /* titolo, poi il perché (avv_esito) */
	OTT_T_AP_NO_MANCA,
	OTT_T_AP_NO_STRANO,
	OTT_T_AP_NO_LETTURA,
	OTT_T_AP_NO_COPIA,
	OTT_T_AP_NO_SCRITTURA,
	OTT_T_AP_NO_ROVINATO,
	OTT_T_AP_A_MANO,         /* riga 2 */
	OTT_T_AP_RIMETTI,        /* riga 2 con AVV_ROVINATO */

	/* Dreamware > Blocco della PSVITA: la schermata di blocco di Sony che dwboot non è riuscito a togliere (dwboot_blocco.h) */
	OTT_T_BL_VOCE,
	OTT_T_BL_SOTTO_NO,
	OTT_T_BL_SOTTO_ASPETTA,
	OTT_T_BL_RIPROVA,        /* titolo */
	OTT_T_BL_RIPROVA_1,
	OTT_T_BL_RIPROVA_2,
	OTT_T_BL_RIPROVA_X,
	OTT_T_BL_FATTO,          /* titolo */

	/* Dreamware Update installata da Dreamware (installa_update.h): l'attesa alla prima apertura, e la finestra se non riesce */
	OTT_T_UP_PREPARO,        /* titolo; sotto OTT_T_NON_SPEGNERE */
	OTT_T_UP_NO,             /* titolo */
	OTT_T_UP_SERVE,
	OTT_T_UP_PIENA,
	OTT_T_UP_A_MANO,

	/* avviso "Aggiornamento delicato" (6.3); inglese già deciso insieme all'italiano (tappa 5, sezione 10) */
	OTT_T_DEL_TITOLO,
	OTT_T_DEL_DWPS,          /* la prima riga, secondo i file */
	OTT_T_DEL_DWBOOT,
	OTT_T_DEL_TUTTI,
	OTT_T_DEL_SONY,
	OTT_T_DEL_CARICA,
	OTT_T_DEL_STORTO,
	OTT_T_DEL_MICROSD,       /* solo se cambia dwboot */
	OTT_T_DEL_SE,
	OTT_T_DEL_PASSO_1,
	OTT_T_DEL_PASSO_2,
	OTT_T_DEL_PASSO_3,
	OTT_T_DEL_PASSO_4,       /* fra virgolette AGM_T_RIPRISTINA, la voce del menu di emergenza */
	OTT_T_DEL_MENU_SONY,
	OTT_T_DEL_GARANZIA,
	OTT_T_DEL_CAPITO_CONTA,  /* %d secondi: il pulsante è ancora spento */
	OTT_T_DEL_CAPITO,
	OTT_T_DEL_TARDI,
	OTT_T_N
};

/* Italiano e inglese; inglese vuoto = italiano (la colonna si riempie con le lingue). %s e %d li mette ott_componi,
 * nell'ordine: nelle due colonne devono essere gli stessi. */
static const char *const OTT_TESTI[OTT_T_N][OTT_LINGUE] = {
	[OTT_T_NIENTE] = {""},

	[OTT_T_AGGIORNAMENTI] = {"Aggiornamenti"},
	[OTT_T_SOTTO_VERSIONE] = {"Versione %s"},
	[OTT_T_SOTTO_CERCA] = {"Versione %s · cerca la versione nuova"},
	[OTT_T_SOTTO_RECENTE] = {"Versione %s · è la più recente"},
	[OTT_T_SOTTO_DISPONIBILE] = {"Versione %s · disponibile la %s"},
	[OTT_T_SOTTO_PRONTA] = {"Versione %s · la %s è pronta da installare"},
	[OTT_T_SOTTO_PRONTA_SENZA] = {"Versione %s · aggiornamento pronto da installare"},
	[OTT_T_SOTTO_IN_PROVA] = {"Versione %s · installata da poco"},
	[OTT_T_SOTTO_NON_FINITO] = {"Versione %s · aggiornamento non finito"},
	[OTT_T_SOTTO_INTERVENTO] = {"Versione %s · serve il tuo intervento"},
	[OTT_T_SOTTO_TOLTA] = {"Versione %s · la %s è stata tolta"},
	[OTT_T_AUTO] = {"Controllo automatico"},
	[OTT_T_AUTO_SI] = {"Sì: una volta al giorno, solo nel menu"},
	[OTT_T_AUTO_NO] = {"No: solo quando lo chiedi tu"},

	[OTT_T_HO_CAPITO] = {"Ho capito"},
	[OTT_T_CERCA_ORA] = {"Cerca ora"},
	[OTT_T_AGGIORNA] = {"Aggiorna"},
	[OTT_T_RIPRENDI] = {"Riprendi"},
	[OTT_T_INSTALLA_ORA] = {"Installa ora"},
	[OTT_T_RIPROVA] = {"Riprova"},
	[OTT_T_RIMETTI] = {"Rimetti"},
	[OTT_T_APRI] = {"Apri"},
	[OTT_T_TOGLI] = {"Togli"},
	[OTT_T_TORNA] = {"Torna alla %s"},
	[OTT_T_CHIUDI] = {"Chiudi"},
	[OTT_T_PIU_TARDI] = {"Più tardi"},
	[OTT_T_ANNULLA] = {"Annulla"},
	[OTT_T_SCARICA] = {"Scarica"},
	[OTT_T_SCARICA_DI_NUOVO] = {"Scarica di nuovo"},
	[OTT_T_DREAMWARE] = {"Dreamware %s"},
	[OTT_T_A_1] = {"Gli aggiornamenti via Internet non ci sono ancora."},
	[OTT_T_A_2] = {"Per ora si reinstalla il VPK (guida nel README)."},
	[OTT_T_B_1] = {"Guarda se c'è una versione nuova."},
	[OTT_T_B2_1] = {"Hai già la versione più recente."},
	[OTT_T_C_1] = {"È disponibile la %s."},
	[OTT_T_D_2] = {"Il download riprende da dove era arrivato."},
	[OTT_T_E_1] = {"La %s è pronta da installare."},
	[OTT_T_E_2] = {"Dreamware si chiude e la PSVITA si riavvia da sola."},
	[OTT_T_F_1] = {"Questa versione è installata da poco."},
	[OTT_T_F_2] = {"Se qualcosa non va puoi tornare alla %s."},
	[OTT_T_G_TITOLO] = {"Aggiornamento non finito"},
	[OTT_T_G_1] = {"Apri Dreamware Update per finirlo"},
	[OTT_T_G_2] = {"o tornare alla versione precedente."},
	[OTT_T_I_1] = {"Sto finendo l'aggiornamento di prima."},
	[OTT_T_I_2] = {"Riprova fra qualche secondo."},
	[OTT_T_I2_1] = {"L'aggiornamento di prima non è ancora chiuso."},
	[OTT_T_I2_2] = {"Se la scheda di memoria è piena libera spazio, poi riprova."},
	[OTT_T_L_1] = {"Dreamware Update, l'app che installa, manca o è rovinata."},
	[OTT_T_L_2] = {"Reinstallala dal suo VPK (guida nel README)."},
	[OTT_T_M_1] = {"La %s non ha funzionato su questa PSVITA."},
	[OTT_T_M_2] = {"Puoi riprovarla, o aspettare la prossima."},
	[OTT_T_M2_1] = {"Dalla %s sei tornato indietro tu."},
	[OTT_T_M2_2] = {"Se vuoi la puoi rimettere."},
	[OTT_T_N_TITOLO] = {"Aggiornamento non riconosciuto"},
	[OTT_T_N_1] = {"I dati dell'ultimo aggiornamento non si leggono più."},
	[OTT_T_N_2] = {"Vuoi toglierli? Dreamware e i tuoi dati non cambiano."},
	[OTT_T_N2_1] = {"I dati dell'ultimo aggiornamento non si leggono."},
	[OTT_T_N2_2] = {"Reinstalla Dreamware dal VPK (guida nel README)."},

	[OTT_T_CERCO] = {"Cerco una versione nuova..."},
	[OTT_T_ANNULLO] = {"Annullo..."},

	[OTT_T_NOVITA_RIGA] = {"Hai la %s · %s MB da scaricare"},
	[OTT_T_NOVITA_VUOTE] = {"Miglioramenti e correzioni."},
	[OTT_T_NOVITA_RITIRATA] = {"La versione che hai ha un problema: conviene aggiornare."},
	[OTT_T_NOVITA_DELICATA] = {"Cambia anche un componente di sistema: prima di installare leggerai un avviso."},

	[OTT_T_SCARICO] = {"Scarico Dreamware %s"},
	[OTT_T_SCARICO_RIGA] = {"%s di %s MB · file %d di %d"},
	[OTT_T_SCARICO_SECONDI] = {"circa %d secondi"},
	[OTT_T_SCARICO_MINUTI] = {"circa %d minuti"},
	[OTT_T_SCARICO_CONTROLLO] = {"Controllo i file..."},
	[OTT_T_SCARICO_RIPROVO] = {"Connessione persa: riprovo (%d di %d)"},

	[OTT_T_PREPARO] = {"Preparo l'installazione"},
	[OTT_T_NON_SPEGNERE] = {"Non spegnere la PSVITA."},
	[OTT_T_ASPETTA] = {"Ancora qualche secondo..."},
	[OTT_T_TORNARE] = {"Tornare alla versione %s?"},
	[OTT_T_TORNARE_1] = {"I tuoi dati e le PS5 registrate restano."},
	[OTT_T_TORNARE_1_PERDE] = {"Dovrai registrare di nuovo le PS5 e rifare l'accesso PSN."},
	[OTT_T_TORNARE_2] = {"Dreamware si chiude e si riapre da solo."},
	[OTT_T_TORNARE_2_RIAVVIO] = {"Dreamware si chiude e la PSVITA si riavvia da sola."},
	[OTT_T_RIPRISTINA] = {"Ripristina"},
	[OTT_T_TORNO] = {"Torno alla versione %s"},

	[OTT_T_MSG_DISPONIBILE] = {"È disponibile Dreamware %s: la trovi in Dreamware > Aggiornamenti."},
	[OTT_T_MSG_RITIRATA] = {"Dreamware %s ha un problema: aggiornalo da Dreamware > Aggiornamenti."},
	[OTT_T_MSG_ANNULLATO] = {"Download annullato: la prossima volta riprende da qui."},
	[OTT_T_MSG_AGGIORNATO] = {"Dreamware aggiornato alla versione %s."},
	[OTT_T_MSG_TORNATO_GUASTO] = {"Aggiornamento non riuscito: Dreamware è tornato alla versione %s. I tuoi dati sono "
	                              "al sicuro."},
	[OTT_T_MSG_TORNATO_MANO] = {"Dreamware è tornato alla versione %s."},
	[OTT_T_MSG_RIMASTO] = {"Aggiornamento non riuscito: Dreamware è rimasto alla versione %s."},
	[OTT_T_MSG_INTERROTTO] = {"Aggiornamento interrotto: niente è cambiato."},
	[OTT_T_MSG_NON_RIUSCITO] = {"Aggiornamento non riuscito: niente è cambiato."},
	[OTT_T_MSG_NON_VALIDO] = {"Aggiornamento non valido: niente è stato cambiato."},
	[OTT_T_MSG_PIENA] = {"Scheda di memoria piena: aggiornamento fermo."},
	[OTT_T_MSG_REINSTALLA] = {"Reinstalla Dreamware Update (guida nel README)."},
	[OTT_T_MSG_SENZA_RITORNO] = {"Nessuna versione precedente. Se Dreamware dà problemi reinstalla il VPK (guida nel "
	                             "README)."},
	[OTT_T_MSG_RIAVVIA] = {"Riavvia la PSVITA per completare l'aggiornamento."},

	[OTT_T_PS_VOCE] = {"Tasto PS"},
	[OTT_T_PS_SOTTO] = {"Spento dopo un blocco: {X} per riprovare"},
	[OTT_T_PS_TITOLO] = {"Riprovare il tasto PS?"},
	[OTT_T_PS_1] = {"L'ultima volta la PSVITA si era bloccata caricandolo."},
	[OTT_T_PS_2] = {"Se succede ancora riaccendila: il tasto PS resterà spento."},
	[OTT_T_PS_BENE] = {"Il tasto PS funziona di nuovo."},
	[OTT_T_PS_MALE] = {"Tasto PS disattivato: il plugin ha dato problemi (in gioco usa Start+Select)"},

	[OTT_T_WIFI] = {"Wi-Fi non collegato"},
	[OTT_T_WIFI_1] = {"Collegalo da PSVITA > Impostazioni della PSVITA,"},
	[OTT_T_WIFI_2] = {"poi cerca di nuovo gli aggiornamenti."},
	[OTT_T_ORA] = {"L'ora della PSVITA non è giusta"},
	[OTT_T_ORA_1] = {"Correggila in PSVITA > Impostazioni della PSVITA > Data e ora,"},
	[OTT_T_ORA_2] = {"poi riprova (se l'ora è giusta reinstalla il VPK: guida nel README)."},
	[OTT_T_SERVER] = {"Server non verificato"},
	[OTT_T_SERVER_1] = {"Prova un'altra rete (in hotel o al bar serve prima l'accesso dal browser)."},
	[OTT_T_SERVER_2] = {"Se succede ovunque reinstalla il VPK (guida nel README)."},
	[OTT_T_CONNESSIONE] = {"Connessione non riuscita"},
	[OTT_T_CONNESSIONE_1] = {"Controlla che questa rete Wi-Fi abbia Internet, poi riprova."},
	[OTT_T_RISPOSTA] = {"Risposta inattesa del server"},
	[OTT_T_RISPOSTA_1] = {"Riprova più tardi."},
	[OTT_T_NON_AUTENTICO] = {"Aggiornamento non autentico"},
	[OTT_T_NON_AUTENTICO_1] = {"Non è stato scaricato niente. Riprova più tardi."},
	[OTT_T_PER_GIORNI] = {"Se succede per giorni reinstalla il VPK (guida nel README)."},
	[OTT_T_NIENTE_DI_NUOVO] = {"Nessuna versione nuova"},
	[OTT_T_NIENTE_DI_NUOVO_1] = {"Non c'è niente da installare."},
	[OTT_T_A_MANO] = {"Da installare a mano"},
	[OTT_T_A_MANO_1] = {"Questa versione non si può installare da qui:"},
	[OTT_T_A_MANO_2] = {"reinstalla Dreamware dal VPK (guida nel README)."},
	[OTT_T_BATTERIA] = {"Batteria scarica"},
	[OTT_T_BATTERIA_1] = {"Collega il caricatore o ricarica la PSVITA almeno al 50%."},
	[OTT_T_SPAZIO] = {"Spazio insufficiente"},
	[OTT_T_SPAZIO_1] = {"Servono %d MB liberi sulla scheda di memoria: ce ne sono %d."},
	[OTT_T_PIENA] = {"Scheda di memoria piena"},
	[OTT_T_PIENA_1] = {"Libera spazio: il download riprende da dove era arrivato."},
	[OTT_T_SCHEDA] = {"Errore della scheda di memoria"},
	[OTT_T_SCHEDA_1] = {"Riprova. Se succede ancora, riavvia la PSVITA."},
	[OTT_T_INTERROTTO] = {"Download interrotto"},
	[OTT_T_INTERROTTO_1] = {"Quello che è arrivato resta: si riprende da lì."},
	[OTT_T_ROVINATO] = {"File scaricato rovinato"},
	[OTT_T_ROVINATO_1] = {"Non è stato installato niente."},
	[OTT_T_RISCARICA] = {"Da scaricare di nuovo"},
	[OTT_T_RISCARICA_1] = {"L'aggiornamento scaricato non è più intero."},
	[OTT_T_RIAVVIA] = {"Riavvia la PSVITA"},
	[OTT_T_RIAVVIA_AGG] = {"Dreamware Update è ancora aperta: riavvia e riprova."},
	[OTT_T_RIAVVIA_DWBOOT] = {"Il plugin d'avvio non è pronto: riavvia e riprova."},
	[OTT_T_RIAVVIA_MEMORIA] = {"Memoria insufficiente: riavvia e riprova."},
	[OTT_T_DA_FINIRE] = {"Installazione da finire"},
	[OTT_T_DA_FINIRE_2] = {"Se l'hai già attivata, riavvia la PSVITA e riprova."},
	[OTT_T_NON_RIUSCITO] = {"Aggiornamento non riuscito"},
	[OTT_T_NON_RIUSCITO_1] = {"Niente è cambiato. Riprova."},
	[OTT_T_OCCUPATO] = {"Dreamware è occupato"},
	[OTT_T_OCCUPATO_1] = {"Riprova fra un minuto."},
	[OTT_T_SENZA_PRECEDENTE] = {"Nessuna versione precedente"},
	[OTT_T_SENZA_PRECEDENTE_1] = {"Non c'è più sulla scheda di memoria."},

	[OTT_T_PERCHE_APRE] = {"Dreamware si sta ancora aprendo."},
	[OTT_T_PERCHE_MEMORIA] = {"Memoria insufficiente: riavvia la PSVITA e riprova."},
	[OTT_T_PERCHE_NIENTE] = {"Nessun aggiornamento pronto da installare."},
	[OTT_T_PERCHE_LETTURA] = {"Errore di lettura della scheda di memoria: riprova."},
	[OTT_T_PERCHE_APERTO] = {"C'è già un aggiornamento a metà: prima va finito o annullato."},
	[OTT_T_PERCHE_CHIUDI_AGG] = {"Chiudi Dreamware Update e riprova."},
	[OTT_T_PERCHE_DWBOOT] = {"Il plugin d'avvio non è pronto: riavvia la PSVITA e riprova."},
	[OTT_T_PERCHE_DWBOOT_MAI] = {"Per aggiornare attiva Dreamware > Apertura automatica."},
	[OTT_T_PERCHE_BATTERIA] = {"Batteria scarica: collega il caricatore o ricarica la PSVITA almeno al 50%."},
	[OTT_T_PERCHE_ROVINATO] = {"L'aggiornamento scaricato non è più intero: va scaricato di nuovo."},
	[OTT_T_PERCHE_PIENA] = {"Scheda di memoria piena: libera spazio e riprova."},
	[OTT_T_PERCHE_PRECEDENTE] = {"Nessuna versione precedente sulla scheda di memoria."},
	[OTT_T_NON_TOLTO] = {"Non riuscito: riapri Dreamware e riprova."},
	[OTT_T_OCC_PARTITA] = {"Partita in corso: riprova alla fine."},
	[OTT_T_OCC_REGISTRA] = {"Registrazione di una PS5 in corso: riprova fra poco."},
	[OTT_T_OCC_PSN] = {"Accesso PSN in corso: riprova fra un minuto."},
	[OTT_T_OCC_PROVA] = {"Prova di sviluppo in corso: riprova fra poco."},
	[OTT_T_OCC_POCO] = {"Dreamware è aperto da poco: riprova fra mezzo minuto."},

	[OTT_T_LICENZA] = {"Licenza"},
	[OTT_T_LIC_SOTTO] = {"AGPL-3.0, codice libero"},
	[OTT_T_LIC_RIGA] = {"Dreamware %s · AGPL-3.0"},
	[OTT_T_LIC_LIBERO] = {"Dreamware è software libero con licenza GNU AGPL, versione 3: puoi usarlo, copiarlo, modificarlo "
	                      "e ridistribuirlo alle condizioni di quella licenza."},
	[OTT_T_LIC_GARANZIA] = {"Viene dato senza nessuna garanzia."},
	[OTT_T_LIC_CODICE] = {"Il codice sorgente: %s"},
	[OTT_T_LIC_TESTI] = {"I testi della licenza, e quelli dei componenti di altri, sono sulla scheda di memoria: con VitaShell "
	                     "apri ux0:app/DRMW00001/licenses"},
	[OTT_T_LIC_SONY] = {"Dreamware è un progetto indipendente: non è fatto, approvato o sostenuto da Sony, e non è "
	                    "affiliato a Sony."},

	[OTT_T_AP_VOCE] = {"Apertura automatica"},
	[OTT_T_AP_SOTTO_NO] = {"No: {X} per attivarla"},
	[OTT_T_AP_SOTTO_RIAVVIA] = {"Riavvia la PSVITA per finire"},
	[OTT_T_AP_SOTTO_A_MANO] = {"Da attivare a mano: {X} per sapere perché"},
	[OTT_T_AP_CHIEDE] = {"Attivare l'apertura automatica?"},
	[OTT_T_AP_CHIEDE_1] = {"La PSVITA si accende direttamente su Dreamware,"},
	[OTT_T_AP_CHIEDE_2] = {"e puoi ricevere gli aggiornamenti."},
	[OTT_T_AP_ATTIVA] = {"Attiva"},
	[OTT_T_AP_NON_ORA] = {"Non ora"},
	[OTT_T_AP_FATTA] = {"Apertura automatica attivata"},
	[OTT_T_AP_FATTA_1] = {"Riavvia la PSVITA per finire."},
	[OTT_T_AP_FATTA_2] = {"Se l'hai già riavviata e non parte: guida, parte D."},
	[OTT_T_AP_RIAVVIA] = {"Riavvia ora"},
	[OTT_T_AP_NO] = {"Apertura automatica non attivata"},
	[OTT_T_AP_NO_MANCA] = {"Non trovo config.txt, il file con l'elenco dei plugin."},
	[OTT_T_AP_NO_STRANO] = {"config.txt ha qualcosa di insolito: non l'ho toccato."},
	[OTT_T_AP_NO_LETTURA] = {"Non riesco a leggere config.txt: non l'ho toccato."},
	[OTT_T_AP_NO_COPIA] = {"Non riesco a fare una copia di config.txt: non l'ho toccato."},
	[OTT_T_AP_NO_SCRITTURA] = {"Scrittura non riuscita, ma config.txt non è rovinato."},
	[OTT_T_AP_NO_ROVINATO] = {"Scrittura non riuscita, e config.txt può essere rovinato."},
	[OTT_T_AP_A_MANO] = {"Puoi farlo a mano: guida, parte D."},
	[OTT_T_AP_RIMETTI] = {"Con VitaShell rimetti la copia: config.txt.dreamware."},

	[OTT_T_BL_VOCE] = {"Blocco della PSVITA"},
	[OTT_T_BL_SOTTO_NO] = {"Non sono riuscito a toglierlo: {X} per riprovare"},
	[OTT_T_BL_SOTTO_ASPETTA] = {"Riavvia la PSVITA per riprovare"},
	[OTT_T_BL_RIPROVA] = {"Riprovare a togliere il blocco?"},
	[OTT_T_BL_RIPROVA_1] = {"L'accensione non finiva, e l'ho lasciato."},
	[OTT_T_BL_RIPROVA_2] = {"Se succede ancora, lo lascio di nuovo."},
	[OTT_T_BL_RIPROVA_X] = {"Riprova"},
	[OTT_T_BL_FATTO] = {"Vale dal prossimo riavvio"},

	[OTT_T_UP_PREPARO] = {"Preparo Dreamware...", "Getting Dreamware ready..."},
	[OTT_T_UP_NO] = {"Dreamware Update non installata", "Dreamware Update not installed"},
	[OTT_T_UP_SERVE] = {"Serve solo per gli aggiornamenti: puoi giocare lo stesso.", "It's only needed for updates: you can play anyway."},
	[OTT_T_UP_PIENA] = {"Scheda di memoria piena: libera spazio e riapri Dreamware.", "Memory card full: free up space and reopen Dreamware."},
	[OTT_T_UP_A_MANO] = {"Installa dreamware-update.vpk con VitaShell (guida nel README).",
	                     "Install dreamware-update.vpk with VitaShell (see the README)."},

	[OTT_T_DEL_TITOLO] = {"Aggiornamento delicato", "Sensitive update"},
	[OTT_T_DEL_DWPS] = {"Questo aggiornamento cambia anche il tasto PS di Dreamware.",
	                    "This update also changes Dreamware's PS button."},
	[OTT_T_DEL_DWBOOT] = {"Questo aggiornamento cambia anche l'apertura all'accensione di Dreamware.",
	                      "This update also changes Dreamware's opening at power-on."},
	[OTT_T_DEL_TUTTI] = {"Questo aggiornamento cambia anche il tasto PS e l'apertura all'accensione di Dreamware.",
	                     "This update also changes Dreamware's PS button and opening at power-on."},
	[OTT_T_DEL_SONY] = {"- Il software di sistema Sony non viene toccato.", "- Sony's system software is not touched."},
	[OTT_T_DEL_CARICA] = {"- Tieni la PSVITA in carica e non spegnerla durante l'installazione.",
	                      "- Keep the PSVITA charging and do not turn it off during the installation."},
	[OTT_T_DEL_STORTO] = {"- Se qualcosa va storto la PSVITA può bloccarsi o spegnersi, anche in partita. Di solito dopo "
	                      "uno o due blocchi Dreamware torna da solo alla versione precedente. I tuoi dati restano.",
	                      "- If something goes wrong the PSVITA may freeze or turn off, even during a game. Usually, "
	                      "after one or two freezes, Dreamware goes back to the previous version by itself. Your data "
	                      "stays."},
	[OTT_T_DEL_MICROSD] = {"- Se usi una microSD con adattatore: prima accendi una volta tenendo L. Se non trovi "
	                       "Dreamware Update, scegli Più tardi.",
	                       "- If you use a microSD with an adapter: first turn the PSVITA on once while holding L. If "
	                       "you can't find Dreamware Update, choose Later."},
	[OTT_T_DEL_SE] = {"Se la PSVITA non si avvia più bene:", "If the PSVITA no longer starts properly:"},
	[OTT_T_DEL_PASSO_1] = {"1. Tieni premuto il tasto di accensione finché si spengono lo schermo e la luce del tasto PS "
	                       "(circa 10 secondi), poi lascialo subito.",
	                       "1. Hold the power button until the screen and the PS button light turn off (about 10 "
	                       "seconds), then release it right away."},
	[OTT_T_DEL_PASSO_2] = {"2. Riaccendila tenendo premuto L (in alto a sinistra) finché compare la schermata di Sony, "
	                       "poi sbloccala.",
	                       "2. Turn it on while holding L (top left) until the Sony screen appears, then unlock it."},
	[OTT_T_DEL_PASSO_3] = {"3. Apri Dreamware Update (non Dreamware).",
	                       "3. Open Dreamware Update (not Dreamware)."},
	[OTT_T_DEL_PASSO_4] = {"4. Scegli \"Ripristina la versione precedente\": la PSVITA si riavvia da sola.",
	                       "4. Choose \"Restore the previous version\": the PSVITA restarts by itself."},
	[OTT_T_DEL_MENU_SONY] = {"Se compare un menu di Sony scegli solo \"Riavvia il sistema\", mai \"Ripristina il "
	                         "sistema\".",
	                         "If a Sony menu appears choose only \"Restart the system\", never \"Restore the system\"."},
	[OTT_T_DEL_GARANZIA] = {"Dreamware è distribuito senza garanzia (licenza AGPL-3.0).",
	                        "Dreamware comes without any warranty (AGPL-3.0 license)."},
	[OTT_T_DEL_CAPITO_CONTA] = {"Ho capito (%d)", "I understand (%d)"},
	[OTT_T_DEL_CAPITO] = {"Ho capito", "I understand"},
	[OTT_T_DEL_TARDI] = {"Più tardi", "Later"},
};

/* ------------------------------------------------------------ prendere e comporre */

/* Testo id nella lingua; senza inglese l'italiano, "" per un id sconosciuto. */
static inline const char *ott_testo(int lingua, int id)
{
	if (id < 0 || id >= OTT_T_N)
		return "";
	const char *t = lingua == OTT_IT ? NULL : OTT_TESTI[id][OTT_EN];
	if (!t || !t[0])
		t = OTT_TESTI[id][OTT_IT];
	return t ? t : "";
}

/* Accoda n byte di s a out (k = byte già scritti). false = non ci stanno: out è tagliato fra due caratteri. */
static inline bool ott_accoda(char *out, size_t cap, size_t *k, const char *s, size_t n)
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

/* Testo id con i suoi valori: v1 e poi v2 al posto dei %s, n1 e poi n2 al posto dei %d, nell'ordine in cui compaiono;
 * ogni altro '%' resta com'è ("50%"). Non passa da printf: un id sbagliato mostra la frase sbagliata, ma non legge
 * valori che non ci sono. */
static inline void ott_componi(char *out, size_t cap, int lingua, int id, const char *v1, const char *v2, int n1, int n2)
{
	const char *v[2] = {v1 ? v1 : "", v2 ? v2 : ""};
	const int n[2] = {n1, n2};
	size_t k = 0, nv = 0, nn = 0;
	if (!out || cap == 0)
		return;
	bool entra = true;
	for (const char *t = ott_testo(lingua, id); *t && entra; t++) {
		if (t[0] == '%' && t[1] == 's' && nv < 2) {
			entra = ott_accoda(out, cap, &k, v[nv], strlen(v[nv]));
			nv++;
			t++;
		} else if (t[0] == '%' && t[1] == 'd' && nn < 2) {
			char num[16];
			snprintf(num, sizeof(num), "%d", n[nn++]);
			entra = ott_accoda(out, cap, &k, num, strlen(num));
			t++;
		} else {
			entra = ott_accoda(out, cap, &k, t, 1);
		}
	}
	out[k] = '\0';
}

#define OTT_MB (1024u * 1024u)

/* Byte in MB con un decimale: "2,2" (in inglese "2.2"). Mai "0,0" se qualcosa c'è. */
static inline void ott_mb(char *out, size_t cap, int lingua, uint64_t byte)
{
	uint64_t d = (byte * 10u + OTT_MB / 2u) / OTT_MB;
	if (d == 0 && byte > 0)
		d = 1;
	snprintf(out, cap, "%u%c%u", (unsigned)(d / 10u), lingua == OTT_IT ? ',' : '.', (unsigned)(d % 10u));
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
	if (ott_accoda(out, cap, &k, t, n))
		ott_accoda(out, cap, &k, "...", passo % 4u);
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
