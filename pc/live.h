/* SPDX-License-Identifier: AGPL-3.0-or-later
 * dwcli — visione dal vivo e input dal PC (solo Windows, per i test).
 *
 *  - video e audio vanno a due processi ffplay attraverso pipe sullo standard
 *    input (H.264 Annex-B e Ogg Opus), con le opzioni a bassa latenza. Ogni
 *    pipe ha un thread scrittore con un anello limitato: il ciclo dello stream
 *    non si blocca mai su ffplay (se l'anello è pieno il dato si scarta);
 *  - tastiera e controller XInput del PC diventano uno stato del controller
 *    PS5; l'input si legge solo quando la finestra del video è in primo piano.
 */
#ifndef DW_LIVE_H
#define DW_LIVE_H

#include "dw/input.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

struct dw_writer;

typedef struct {
	void *proc; /* HANDLE del processo */
	unsigned long pid;
	struct dw_writer *w; /* thread scrittore verso lo standard input del processo */
	bool started;
} dw_child;

/* Avvia cmdline con lo standard input collegato a una pipe (buffer del sistema
 * di pipe_size byte, anello di ring_size byte davanti). Con log_path standard
 * output ed errore vanno in quel file (diagnostica), altrimenti nella console.
 * I processi avviati si chiudono comunque quando esce dwcli. */
bool dw_child_spawn(dw_child *c, const char *cmdline, unsigned pipe_size, size_t ring_size, const char *log_path);
/* Accoda a + b (b può essere NULL) senza bloccare, tutto o niente: false se
 * l'anello non ha spazio (il processo è indietro) o se la pipe è rotta. */
bool dw_child_write(dw_child *c, const void *a, size_t na, const void *b, size_t nb);
/* Byte ancora da scrivere nella pipe. */
size_t dw_child_queued(const dw_child *c);
/* La pipe è rotta (il processo ha chiuso lo standard input o è uscito). */
bool dw_child_broken(const dw_child *c);
bool dw_child_alive(const dw_child *c);
/* Svuota l'anello e chiude la pipe (il processo vede la fine del flusso), poi
 * attende fino a wait_ms che esca e altrimenti lo termina. */
void dw_child_close(dw_child *c, unsigned wait_ms);

/* true se la finestra in primo piano appartiene a uno dei processi (o a
 * questo, o alla sua console). Aggiorna anche l'elenco usato dall'hook e, quando
 * il fuoco torna, riallinea lo stato dei tasti. */
bool dw_live_focus(const dw_child *kids, int n);

/* Avvia l'intercettazione della tastiera: con una nostra finestra in primo
 * piano i tasti del controller (lettere, cifre, frecce, Invio, Spazio,
 * Backspace, Esc, F10...) non arrivano a ffplay, che altrimenti li userebbe
 * per chiudersi, andare in pausa o a schermo intero. false se l'hook non si è
 * potuto installare (si torna a GetAsyncKeyState). */
bool dw_live_start(void);
void dw_live_stop(void);

/* Legge tastiera e controller XInput e compone lo stato. Ritorna false se è
 * stato premuto il tasto di uscita (F10). */
bool dw_live_read_input(dw_controller_state *s, bool keyboard);

/* Rilegge lo stato dei tasti dal sistema al prossimo dw_live_focus (dopo una
 * lunga pausa del ciclo, es. l'avvio dello stream). */
void dw_live_resync(void);

/* Ctrl+C, Ctrl+Interr e chiusura della console. Prima di dw_live_set_loop_active
 * (true) vale il comportamento predefinito: il processo esce subito e il job
 * chiude i ffplay. Durante il ciclo invece si chiede l'uscita al ciclo, che
 * manda il DISCONNECT alla console; un secondo Ctrl+C forza l'uscita. Alla
 * chiusura della finestra il sistema concede pochi secondi: il gestore attende
 * dw_live_quit_done(). */
void dw_live_install_quit_handler(void);
void dw_live_set_loop_active(bool active);
bool dw_live_quit_requested(void);
void dw_live_quit_done(void);

/* Console: sequenze VT attive e selezione rapida (QuickEdit) spenta, perché una
 * selezione blocca le scritture; dw_live_console_restore rimette i modi
 * originali. Larghezza in colonne (80 se sconosciuta). */
void dw_live_console_init(void);
void dw_live_console_restore(void);
int dw_live_console_width(void);

/* Stampa sulla console da un thread a parte: il ciclo dello stream non scrive
 * mai sulla console, che può bloccarsi (selezione, Pausa, barra di scorrimento
 * trascinata). La riga di stato si riscrive sul posto; le righe di log le
 * passano sopra. */
void dw_live_print_start(void);
void dw_live_print_status(const char *line);
void dw_live_print_log(const char *line);
void dw_live_print_stop(void);

/* Testo d'aiuto con i comandi. */
const char *dw_live_help(void);

#endif
