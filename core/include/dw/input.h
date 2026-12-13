/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Dreamware — input del controller verso la console.
 *
 * Due flussi (specifica da chiaki-ng feedback.c/feedbacksender.c):
 *  - FEEDBACK_STATE (40 B): stick e sensori, payload di 28 B; si manda a ogni
 *    cambiamento (almeno 8 ms tra due invii) e comunque ogni 200 ms.
 *  - FEEDBACK_HISTORY: eventi dei pulsanti e del touchpad. Ogni evento prende il
 *    numero successivo; un pacchetto porta il numero del suo evento più nuovo e
 *    gli eventi dal più nuovo al più vecchio (il nuovo + al massimo 8 precedenti).
 *    La console applica un solo evento nuovo per pacchetto, quindi ogni evento
 *    ha il suo pacchetto; l'ultimo si ripete dopo 20, 50, 100 e 200 ms perché un
 *    rilascio perso lascerebbe il tasto premuto.
 * Eventi: 80 cc vv per croce/cerchio/quadrato/triangolo, croce direzionale, L1, R1
 * e L2/R2 (vv = 0xFF/0x00, o il valore analogico per L2/R2); 2 byte con codice
 * diverso fra pressione e rilascio per L3, R3, Options, Share, clic del
 * touchpad e PS; 5 byte per le dita sul touchpad (D0/C0 id x y, vedi
 * dw_fb_touch_event). La console ricava la lunghezza dal primo byte.
 */
#ifndef DW_INPUT_H
#define DW_INPUT_H

#include "dw/common.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
	DW_BTN_CROSS = 1u << 0,
	DW_BTN_CIRCLE = 1u << 1,
	DW_BTN_SQUARE = 1u << 2,
	DW_BTN_TRIANGLE = 1u << 3,
	DW_BTN_LEFT = 1u << 4,
	DW_BTN_RIGHT = 1u << 5,
	DW_BTN_UP = 1u << 6,
	DW_BTN_DOWN = 1u << 7,
	DW_BTN_L1 = 1u << 8,
	DW_BTN_R1 = 1u << 9,
	DW_BTN_L3 = 1u << 10,
	DW_BTN_R3 = 1u << 11,
	DW_BTN_OPTIONS = 1u << 12,
	DW_BTN_SHARE = 1u << 13,
	DW_BTN_TOUCHPAD = 1u << 14,
	DW_BTN_PS = 1u << 15,
	DW_BTN_COUNT = 16,
};

/* Touchpad: fino a 2 dita, coordinate nello spazio del controller dichiarato
 * alla console con CONTROLLERCONNECTION (stream.c): DualShock 4, touchpad
 * 1920x942, origine in alto a sinistra. Con un DualSense sarebbe 1920x1080. */
#define DW_TOUCH_MAX 2
#define DW_TOUCH_ID_MASK 0x7f
#define DW_TOUCHPAD_W 1920
#define DW_TOUCHPAD_H 942

typedef struct {
	int8_t id;     /* identificatore del dito (0..127), -1 = nessun dito */
	uint16_t x, y; /* 0..DW_TOUCHPAD_W-1, 0..DW_TOUCHPAD_H-1 */
} dw_touch;

typedef struct {
	uint32_t buttons;         /* DW_BTN_* */
	uint8_t l2, r2;           /* grilletti analogici 0..255 */
	int16_t lx, ly, rx, ry;   /* stick, -32768..32767 (y positivo = in basso) */
	float gyro[3];            /* rad/s */
	float accel[3];           /* g */
	float orient[4];          /* quaternione x, y, z, w */
	dw_touch touch[DW_TOUCH_MAX]; /* dita sul touchpad (il clic è DW_BTN_TOUCHPAD) */
} dw_controller_state;

/* Assegna gli identificatori alle dita a partire dai contatti della piattaforma
 * (pannello della Vita, mouse...). Va tenuto per tutta la sessione: ogni dito
 * nuovo prende il primo posto libero e l'identificatore successivo (modulo 128,
 * saltando quello ancora in uso nell'altro posto); lo tiene finché il contatto
 * non sparisce. Un terzo dito si ignora. */
typedef struct {
	int32_t src;   /* identificatore del contatto nella piattaforma */
	uint16_t x, y; /* già nello spazio del touchpad */
} dw_touch_contact;

typedef struct {
	struct {
		bool active;
		int32_t src;
		int8_t id;
		uint16_t x, y;
	} slot[DW_TOUCH_MAX];
	uint8_t next_id;
} dw_touch_tracker;

void dw_touch_tracker_init(dw_touch_tracker *t);
/* Contatti presenti ora (n può essere 0: tutte le dita sollevate); scrive le
 * dita in s->touch. */
void dw_touch_tracker_update(dw_touch_tracker *t, const dw_touch_contact *c, unsigned n, dw_controller_state *s);

/* Controller fermo: niente premuto, stick al centro, gravità su Y, quaternione
 * identità. Ogni stato va inizializzato così (non con memset: accelerazione e
 * orientamento a zero non sono "riposo"). */
void dw_controller_idle(dw_controller_state *s);
bool dw_controller_equal(const dw_controller_state *a, const dw_controller_state *b);
/* Uguali per FEEDBACK_STATE: stick e sensori (pulsanti e grilletti viaggiano
 * nello storico), come controller_state_equals_for_feedback_state di chiaki-ng. */
bool dw_controller_feedback_equal(const dw_controller_state *a, const dw_controller_state *b);
/* Sensori non validi riportati a riposo: gyro/accel non finiti -> 0 e (0,1,0)
 * per componente; quaternione con componenti non finite o quasi nullo ->
 * identità. Così codifica e confronti restano coerenti. */
void dw_controller_sanitize(dw_controller_state *s);

/* Payload di FEEDBACK_STATE v12 (28 B). */
void dw_feedback_state_payload(const dw_controller_state *s, uint8_t out[28]);

typedef struct {
	uint8_t buf[5];
	uint8_t len;
} dw_fb_event;

/* Evento di un pulsante (bit DW_BTN_*). value: 0xFF/0x00 per i digitali. */
bool dw_fb_button_event(uint32_t button, bool pressed, dw_fb_event *e);
/* Evento analogico di L2 (r2 = false) o R2 (r2 = true). */
void dw_fb_trigger_event(bool r2, uint8_t value, dw_fb_event *e);
/* Evento di un dito sul touchpad (5 byte): D0 dito appoggiato o spostato, C0
 * sollevato (con l'ultima posizione); id a 7 bit; x e y a 12 bit. */
void dw_fb_touch_event(bool down, uint8_t id, uint16_t x, uint16_t y, dw_fb_event *e);

#define DW_FB_HISTORY_SIZE 16
#define DW_FB_HISTORY_REPEAT 8 /* eventi precedenti ripetuti in ogni pacchetto */
#define DW_FB_HISTORY_MAX_PAYLOAD (DW_FB_HISTORY_SIZE * 5)

typedef struct {
	dw_fb_event ev[DW_FB_HISTORY_SIZE]; /* anello: ev[begin] è il più nuovo */
	unsigned begin, len;
	uint16_t next_seq; /* numero del prossimo evento */
} dw_fb_history;

/* Pacchetto di storico pronto da inviare: payload in chiaro (eventi), numero
 * dell'evento più nuovo e quanti eventi contiene. */
typedef void (*dw_fb_packet_cb)(void *user, const uint8_t *payload, size_t len, uint16_t seq, uint8_t count);

void dw_fb_history_init(dw_fb_history *h);
/* Registra gli eventi del passaggio da prev a now (rilasci, poi dita del
 * touchpad posto per posto, poi pressioni, poi L2 e R2) e chiama cb una volta
 * per evento. Così un clic con il dito appoggiato arriva dopo il dito, e il suo
 * rilascio prima che il dito si sollevi. Ritorna il numero di eventi (al
 * massimo 22: 16 pulsanti, 2 dita x (su + giù), L2, R2). */
int dw_fb_history_record(dw_fb_history *h, const dw_controller_state *prev, const dw_controller_state *now,
                         dw_fb_packet_cb cb, void *user);

#ifdef __cplusplus
}
#endif

#endif /* DW_INPUT_H */
