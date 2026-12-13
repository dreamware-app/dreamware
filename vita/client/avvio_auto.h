/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — Dreamware > Apertura automatica: la riga del plugin d'avvio (dwboot) messa da Dreamware nel config.txt dei
 * plugin, al posto delle due righe scritte a mano (guida, parte D). Le finestre e la voce del menu sono in main.c, i testi in
 * ota_testi.h, le regole del file in dw/avvio_riga.h.
 *
 * Quali file. taiHEN legge ux0:tai/config.txt e, solo se non si apre, ur0:tai/config.txt. Quale dei due valga all'accensione
 * dipende anche da quando viene montata ux0: (microSD), e da qui non si vede: la riga va in tutti quelli che ci sono, e ne
 * viene letto uno solo. Un file che non c'è non si crea mai: un ux0:tai/config.txt nuovo nasconderebbe quello di ur0: con
 * tutti i suoi plugin. Se uno dei due è strano (dw_avvio_esito) o non si legge non si tocca niente.
 *
 * Come si scrive. Prima le copie accanto (config.txt.dreamware), rilette; poi solo in fondo al file, con una scrittura sola,
 * mai troncandolo, rinominandolo o cancellandolo; poi si rilegge tutto e si confronta. Se manca la corrente a metà resta una
 * riga tronca in fondo, che taiHEN ignora, e la volta dopo si riparte da un a capo. boot_config.txt, le altre righe e gli
 * altri file di quelle cartelle non si toccano.
 *
 * Solo dal thread principale, nel menu. Si prova anche sul PC, con le funzioni Sce finte e i guasti
 * (core/tests/test_avvio_auto.c).
 */
#ifndef DW_VITA_CLIENT_AVVIO_AUTO_H
#define DW_VITA_CLIENT_AVVIO_AUTO_H

#include <stdbool.h>

typedef enum {
	AVV_ATTIVA = 0,   /* dwboot è partito in questa accensione */
	AVV_DA_RIAVVIARE, /* la riga c'è, dwboot non si è visto: appena scritta, accensione con L, o la PSVITA legge un altro file */
	AVV_DA_ATTIVARE,  /* la riga manca */
	AVV_NON_SI_PUO,   /* solo a mano: il perché è un avv_esito */
} avv_stato;

typedef enum {
	AVV_OK = 0,
	AVV_MANCA,     /* nessuno dei due config.txt */
	AVV_STRANO,    /* dw_avvio_esito: STRANO o FERMO */
	AVV_LETTURA,   /* non si legge */
	AVV_COPIA,     /* copia di sicurezza non riuscita: nessun config.txt toccato */
	AVV_SCRITTURA, /* aggiunta non riuscita, config.txt è com'era (riletto); se sono due, nel primo la riga può esserci già */
	AVV_ROVINATO,  /* aggiunta non riuscita, e config.txt non si è potuto rimettere com'era: resta la copia */
	AVV_ESITI
} avv_esito;

/* Legge i config.txt e dice com'è messa la riga. dwboot_visto = dwo_dwboot_acceso(): allora non legge niente. perche (può
 * essere NULL): AVV_OK, o il motivo di AVV_NON_SI_PUO. Non si ricorda niente: il menu ne tiene una copia (main.c). */
avv_stato avv_guarda(bool dwboot_visto, avv_esito *perche);
/* Mette la riga nei config.txt dove manca. AVV_OK = riletta in tutti quelli che ci sono, anche se c'era già; serve un riavvio. */
avv_esito avv_attiva(void);

#endif
