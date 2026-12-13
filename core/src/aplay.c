/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Riproduzione dell'audio di gioco, parte pura: vedi dw/aplay.h. */
#include "dw/aplay.h"
#include "dw/audio.h" /* DW_AUDIO_MAX_CONCEAL */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TAKE_EMPTY (-1) /* coda vuota: il frame atteso non è arrivato */
#define TAKE_WAIT (-2)  /* si sta riempiendo la coda (avvio o dopo un silenzio lungo) */

/* cosa c'era in un posto da un frame */
enum { KIND_SILENT, KIND_PLC, KIND_REAL };

/* gradini: salto al confine oltre STEP_RATIO volte il più grande dei vicini, e oltre
 * STEP_FLOOR (differenza seconda, ~ -42 dBFS): i piccoli scatti del silenzio non contano */
#define STEP_RATIO 3
#define STEP_FLOOR 256

#define Q15_ONE 32768

#if DW_APLAY_FADE_IN != DW_APLAY_XFADE
#error "salita e dissolvenza usano la stessa tabella (ramp)"
#endif
#if DW_APLAY_STALE_RANGE != DW_AUDIO_MAX_CONCEAL + 1
#error "DW_APLAY_STALE_RANGE va tenuto a DW_AUDIO_MAX_CONCEAL + 1 (salti all'indietro che il ricevitore lascia passare)"
#endif

static void q_lock(dw_aplay *p)
{
	if (p->io.lock)
		p->io.lock(p->io.user);
}

static void q_unlock(dw_aplay *p)
{
	if (p->io.unlock)
		p->io.unlock(p->io.user);
}

static uint64_t now_us(dw_aplay *p)
{
	return p->io.now_us ? p->io.now_us(p->io.user) : 0;
}

bool dw_aplay_init(dw_aplay *p, const dw_aplay_io *io, unsigned frame_samples, unsigned target, int mode)
{
	memset(p, 0, sizeof(*p));
	/* il PLC deve durare esattamente un frame, multiplo di 2,5 ms (120 campioni) */
	if (!io || !io->decode || frame_samples == 0 || frame_samples > DW_APLAY_MAX_FRAME || frame_samples % 120 != 0)
		return false;
	p->io = *io;
	p->frame_samples = frame_samples;
	p->target = target < 1 ? 1 : target > DW_APLAY_TARGET_MAX ? DW_APLAY_TARGET_MAX : target;
	p->restart = true;
	p->win_min = ~0u;
	p->sh.restart = true;
	p->sh.win_min = ~0u;
	dw_aplay_set_mode(p, mode);
	p->st.mode = (uint32_t)p->mode_req;
	p->last_kind = KIND_SILENT;
	p->faded = true; /* all'avvio il dispositivo parte dal silenzio */
	p->st.age_min_us = UINT32_MAX;
	const double half_pi = 1.57079632679489661923;
	for (unsigned i = 0; i < DW_APLAY_XFADE; i++) {
		double s = sin(half_pi * ((double)i + 0.5) / DW_APLAY_XFADE);
		p->ramp[i] = (uint16_t)(s * s * Q15_ONE + 0.5);
	}
	for (unsigned i = 0; i < frame_samples; i++) {
		double c = cos(half_pi * ((double)i + 0.5) / frame_samples);
		p->fade_out[i] = (uint16_t)(c * c * Q15_ONE + 0.5);
	}
	return true;
}

static void drop_head(dw_aplay *p, unsigned n)
{
	p->head = (p->head + n) % DW_APLAY_SLOTS;
	p->count -= n;
}

/* frame nel posto i della coda il cui posto di riproduzione è già passato (coperto da PLC
 * o silenzio); da DW_APLAY_STALE_RANGE indietro è una numerazione nuova, non un ritardo */
static bool stale_at(const dw_aplay *p, unsigned i)
{
	if (!p->have_seq)
		return false;
	int d = (int16_t)(uint16_t)(p->seq[i] - p->play_seq);
	return d < 0 && d > -DW_APLAY_STALE_RANGE;
}

/* ------------------------------------------------------------ modo 0 ombra */

static void sh_drop(dw_aplay_shadow *s, unsigned n)
{
	s->head = (s->head + n) % DW_APLAY_SLOTS;
	s->count -= n;
}

static bool sh_stale(const dw_aplay_shadow *s, unsigned i)
{
	if (!s->have_seq)
		return false;
	int d = (int16_t)(uint16_t)(s->seq[i] - s->play_seq);
	return d < 0 && d > -DW_APLAY_STALE_RANGE;
}

/* take() del modo 0 sui soli numeri (sotto lock): TAKE_EMPTY / TAKE_WAIT, 0 perso, 1 vero */
static int sh_take(dw_aplay *p, uint16_t *seq)
{
	dw_aplay_shadow *s = &p->sh;
	if (s->count > p->target + DW_APLAY_BURST_EXTRA)
		sh_drop(s, s->count - p->target);
	if (s->restart) {
		if (s->count < p->target)
			return TAKE_WAIT;
		s->restart = false;
		s->have_seq = false;
		s->win_n = 0;
		s->win_min = ~0u;
	}
	while (s->have_seq && s->count > 0 && sh_stale(s, s->head)) {
		if (s->real[s->head] && s->count <= p->target + 1)
			break;
		sh_drop(s, 1);
	}
	if (s->count < s->win_min)
		s->win_min = s->count;
	if (++s->win_n >= DW_APLAY_WINDOW) {
		if (s->win_min > p->target && s->count > p->target)
			sh_drop(s, 1);
		s->win_n = 0;
		s->win_min = ~0u;
	}
	if (s->count == 0)
		return TAKE_EMPTY;
	*seq = s->seq[s->head];
	int r = s->real[s->head] ? 1 : 0;
	sh_drop(s, 1);
	return r;
}

/* il posto successivo dell'ombra, come next_chunk() nel modo 0 (i pacchetti rifiutati da
 * libopus contano come veri: l'ombra non decodifica) */
static void sh_next(dw_aplay *p, uint64_t blk_pos, unsigned filled)
{
	dw_aplay_shadow *s = &p->sh;
	uint16_t seq = 0;
	q_lock(p);
	int n = sh_take(p, &seq);
	q_unlock(p);
	if (n >= 0) {
		s->have_seq = true;
		s->play_seq = (uint16_t)(seq + 1);
	} else if (n == TAKE_EMPTY && s->have_seq) {
		s->play_seq++;
	}
	s->pend_off = 0;
	if (n == TAKE_WAIT) {
		s->pend_len = DW_APLAY_GRAIN - filled;
		return;
	}
	s->pend_len = p->frame_samples;
	if (n > 0) {
		s->missing = 0;
		s->have_last = true;
		s->last_seq = seq;
		s->last_pos = blk_pos + filled;
		return;
	}
	if (++s->missing > DW_APLAY_SILENCE_AFTER && n == TAKE_EMPTY)
		s->restart = true;
}

/* l'ombra prepara il suo blocco (senza campioni) prima di quello vero */
static void sh_block(dw_aplay *p)
{
	dw_aplay_shadow *s = &p->sh;
	unsigned filled = 0;
	while (filled < DW_APLAY_GRAIN) {
		if (s->pend_off >= s->pend_len)
			sh_next(p, s->pos, filled);
		unsigned n = s->pend_len - s->pend_off;
		if (n > DW_APLAY_GRAIN - filled)
			n = DW_APLAY_GRAIN - filled;
		filled += n;
		s->pend_off += n;
	}
}

/* ------------------------------------------------------------ coda */

/* deriva: minimo per finestra di (posizione d'uscita − posizione del frame nella numerazione)
 * al suo arrivo, cioè il frame arrivato col ritardo più piccolo (la variazione e le pause
 * allungano il ritardo, non lo accorciano); la prima finestra non conta (l'uscita sta partendo) */
static void drift_note(dw_aplay *p, uint16_t seq)
{
	if (p->dr_have) {
		int d = (int16_t)(uint16_t)(seq - p->dr_last_seq);
		if (d <= 0) { /* numerazione ripartita: la misura riparte da capo */
			p->dr_have = false;
			p->st.drift_windows = 0;
		} else {
			p->dr_useq += d;
		}
	}
	if (!p->dr_have) {
		p->dr_have = true;
		p->dr_useq = 0;
		p->dr_n = 0;
		p->dr_min = INT64_MAX;
	}
	p->dr_last_seq = seq;
	uint32_t blocks = p->st.blocks; /* scritto dal thread audio: basta un valore recente */
	int64_t e = (int64_t)blocks * DW_APLAY_GRAIN - p->dr_useq * (int64_t)p->frame_samples;
	if (e < p->dr_min)
		p->dr_min = e;
	if (++p->dr_n < DW_APLAY_DRIFT_WIN)
		return;
	p->st.drift_windows++;
	if (p->st.drift_windows == 2) {
		p->st.drift_first = p->dr_min;
		p->st.drift_first_blocks = blocks;
	} else if (p->st.drift_windows > 2) {
		p->st.drift_last = p->dr_min;
		p->st.drift_last_blocks = blocks;
	}
	p->dr_n = 0;
	p->dr_min = INT64_MAX;
}

void dw_aplay_push(dw_aplay *p, const uint8_t *opus, size_t len, uint16_t seq)
{
	uint64_t t = now_us(p);
	q_lock(p);
	if (opus && (len == 0 || len > DW_APLAY_SLOT_SIZE)) {
		opus = NULL; /* frame inutilizzabile: si maschera */
		p->st.bad++;
	}
	if (p->count == DW_APLAY_SLOTS) { /* piena (il thread audio è fermo?): si scarta il più vecchio */
		drop_head(p, 1);
		p->st.dropped++;
		p->st.full_drops++;
	}
	unsigned i = (p->head + p->count) % DW_APLAY_SLOTS;
	p->len[i] = opus ? (uint16_t)len : 0;
	p->seq[i] = seq;
	p->t_us[i] = t;
	if (opus)
		memcpy(p->data[i], opus, len);
	p->count++;
	if (p->count > p->st.queue_max)
		p->st.queue_max = p->count;
	p->st.pushed++;
	/* lo stesso frame all'ombra */
	dw_aplay_shadow *s = &p->sh;
	if (s->count == DW_APLAY_SLOTS)
		sh_drop(s, 1);
	unsigned j = (s->head + s->count) % DW_APLAY_SLOTS;
	s->seq[j] = seq;
	s->real[j] = opus != NULL;
	s->count++;
	drift_note(p, seq);
	q_unlock(p);
}

/* frame in orario tolti a un prelievo (raffica, deriva, ombra) */
typedef struct {
	unsigned live;
	bool d_first; /* il primo era D, già decodificato */
	unsigned skip; /* ombra: campioni iniziali del frame da saltare (il modo 0 l'ha cominciato prima) */
} take_info;

static void note_live(const dw_aplay *p, take_info *ti, unsigned i)
{
	if (ti->live == 0 && p->d_ready && p->seq[i] == p->d_seq)
		ti->d_first = true;
	ti->live++;
}

/* modo 1: al prelievo numero take_n un frame stale potrebbe essere tenuto (ritardo cronico) */
static bool chronic_at(const dw_aplay *p, unsigned take_n)
{
	return p->late_seen && take_n - p->late_at <= DW_APLAY_CHRONIC;
}

/* Prossimo frame dalla coda: TAKE_EMPTY / TAKE_WAIT, 0 frame perso, altrimenti la lunghezza
 * copiata in buf (*seq indice, *t_arr arrivo). Qui si tiene limitato il ritardo. at: campione
 * d'uscita in cui comincerebbe il frame (per l'ombra). */
static int take(dw_aplay *p, int mode, uint64_t at, uint8_t *buf, uint16_t *seq, uint64_t *t_arr, take_info *ti)
{
	q_lock(p);
	int r = TAKE_EMPTY;
	p->take_n++;
	if (p->count > p->target + DW_APLAY_BURST_EXTRA) {
		/* raffica: si torna subito all'obiettivo togliendo i più vecchi, cioè prima i frame
		 * già mascherati e poi, se non basta, quelli ancora in orario (stessi frame in tutti
		 * e due i modi) */
		unsigned n = p->count - p->target;
		p->st.dropped += n;
		for (unsigned k = 0; k < n; k++) {
			if (stale_at(p, p->head)) {
				p->st.burst_stale++;
			} else {
				p->st.burst_live++;
				note_live(p, ti, p->head);
			}
			drop_head(p, 1);
		}
	}
	if (p->restart) {
		if (p->count < p->target) {
			r = TAKE_WAIT;
			goto out;
		}
		/* modo 1: si riparte dall'obiettivo, non dal più vecchio della coda (fino a target +
		 * DW_APLAY_BURST_EXTRA frame, 40 ms in più finché la deriva non li toglie uno al
		 * secondo); prima c'è silenzio e dopo la salita, quindi nessun raccordo da fare */
		if (mode == DW_APLAY_MODE_NEW && p->count > p->target) {
			unsigned n = p->count - p->target;
			p->st.dropped += n;
			p->st.restart_trim += n;
			drop_head(p, n);
		}
		p->restart = false;
		p->have_seq = false; /* si riallinea sul primo frame */
		p->win_n = 0;
		p->win_min = ~0u;
	}
	/* Frame il cui posto è già passato: il ricevitore segnala i frame persi solo quando
	 * arriva il successivo, quindi dopo un buco arrivano tardi. Mascherarli di nuovo
	 * raddoppierebbe il PLC e lascerebbe ritardo in coda: si scartano. */
	if (mode == DW_APLAY_MODE_OLD) {
		/* modo 0: dei frame veri in ritardo se ne tiene uno se la coda è corta, e si suona
		 * tardi (ritardo aggiunto, che poi la deriva toglie) */
		while (p->have_seq && p->count > 0) {
			if (!stale_at(p, p->head))
				break; /* in orario (o numerazione ripartita: si riallinea al prelievo) */
			if (p->len[p->head] != 0 && p->count <= p->target + 1)
				break;
			drop_head(p, 1);
			p->st.stale++;
		}
	} else if (p->have_seq) {
		/* modo 1: si scartano, salvo ritardo cronico. Un prelievo con un solo frame stale vero
		 * è un frame arrivato tardi da solo (rete più lenta, orologio della PSVITA più veloce,
		 * griglia dei prelievi a 8/12 ms); una pausa del Wi-Fi ne porta diversi insieme, col
		 * frame in orario subito dietro. Se c'era un altro prelievo con un solo frame stale
		 * entro DW_APLAY_CHRONIC prelievi, si tiene il più nuovo dei frame stale veri con al
		 * massimo target frame dietro: il margine sale del minimo (il modo 0 tiene il più
		 * vecchio). Senza, il margine non tornerebbe più e quasi ogni frame arriverebbe tardi. */
		unsigned ns = 0, nreal = 0, keep = DW_APLAY_SLOTS;
		while (ns < p->count && stale_at(p, (p->head + ns) % DW_APLAY_SLOTS)) {
			if (p->len[(p->head + ns) % DW_APLAY_SLOTS] != 0) {
				nreal++;
				if (p->count - ns <= p->target + 1)
					keep = ns;
			}
			ns++;
		}
		bool chronic = chronic_at(p, p->take_n);
		if (nreal == 1) {
			p->st.late_single++;
			p->late_seen = true;
			p->late_at = p->take_n;
		} else if (nreal > 1) {
			p->st.late_multi++;
		}
		unsigned nd = chronic && keep < DW_APLAY_SLOTS ? keep : ns;
		drop_head(p, nd);
		p->st.stale += nd;
	}
	/* Deriva lenta: se in un secondo intero la coda non è mai scesa sotto obiettivo+1,
	 * quel frame in più è solo ritardo: se ne scarta uno. */
	if (p->count < p->win_min)
		p->win_min = p->count;
	if (++p->win_n >= DW_APLAY_WINDOW) {
		p->st.queue_min = p->win_min;
		if (p->win_min > p->target && p->count > p->target) {
			if (!stale_at(p, p->head))
				note_live(p, ti, p->head);
			drop_head(p, 1);
			p->st.trimmed++;
		}
		p->win_n = 0;
		p->win_min = ~0u;
	}
	/* Modo 1, mai dietro al modo 0 (dopo la deriva, che l'ombra fa negli stessi prelievi: prima
	 * toglierebbe un frame in più): un frame che l'ombra ha già cominciato prima di questo punto
	 * dell'uscita non si suona più (né i precedenti). Se è l'ultimo cominciato
	 * dall'ombra, meno di un frame fa, si suona dal punto in cui è l'ombra (i primi campioni
	 * si saltano): ogni campione esce dove esce nel modo 0 e i posti tornano allineati ai suoi
	 * (dopo una ripartenza solo nel modo 1 la griglia è sfasata di qualche ms; saltare il
	 * frame intero toglierebbe 10 ms di margine). */
	if (mode == DW_APLAY_MODE_NEW && p->sh.have_last) {
		uint16_t floor = p->sh.last_pos < at ? (uint16_t)(p->sh.last_seq + 1) : p->sh.last_seq;
		uint64_t late = at > p->sh.last_pos ? at - p->sh.last_pos : 0;
		while (p->count > 0) {
			int d = (int16_t)(uint16_t)(p->seq[p->head] - floor);
			if (d >= 0 || d <= -DW_APLAY_STALE_RANGE)
				break; /* non dietro (o un'altra numerazione) */
			if (late > 0 && late < p->frame_samples && p->seq[p->head] == p->sh.last_seq && p->len[p->head] != 0) {
				ti->skip = (unsigned)late;
				break;
			}
			if (!stale_at(p, p->head))
				note_live(p, ti, p->head);
			drop_head(p, 1);
			p->st.behind++;
		}
	}
	if (p->count > 0) {
		unsigned i = p->head;
		if (p->len[i] != 0 && stale_at(p, i))
			p->st.kept_late++; /* suonato in ritardo */
		r = p->len[i];
		*seq = p->seq[i];
		*t_arr = p->t_us[i];
		memcpy(buf, p->data[i], (size_t)r);
		drop_head(p, 1);
	}
out:
	q_unlock(p);
	return r;
}

/* Modo 1, nell'ultimo blocco senza decodifiche prima del prelievo: il primo frame in orario
 * della coda (D) si decodifica adesso in dbuf. Al prelievo D o si suona (niente libopus in
 * quel blocco) o è il primo frame tolto da raffica, deriva od ombra (dissolvenza verso il
 * frame dopo): lo stato del decoder resta continuo e le decisioni non cambiano. Non quando
 * al prelievo un frame stale potrebbe essere tenuto: verrebbe prima di D. */
static void pre_take(dw_aplay *p)
{
	if (p->mode_req != DW_APLAY_MODE_NEW || p->d_ready || p->restart || !p->have_seq)
		return;
	if (chronic_at(p, p->take_n + 1))
		return;
	uint8_t buf[DW_APLAY_SLOT_SIZE];
	int n = 0;
	uint16_t seq = 0;
	q_lock(p);
	unsigned k = 0;
	while (k < p->count && stale_at(p, (p->head + k) % DW_APLAY_SLOTS))
		k++;
	if (k < p->count) {
		unsigned i = (p->head + k) % DW_APLAY_SLOTS;
		n = p->len[i]; /* un frame perso in orario resta al PLC del prelievo */
		seq = p->seq[i];
		if (n > 0)
			memcpy(buf, p->data[i], (size_t)n);
	}
	q_unlock(p);
	if (n <= 0)
		return;
	p->d_len = p->io.decode(p->io.user, buf, n, p->dbuf, DW_APLAY_MAX_FRAME);
	p->d_ready = true;
	p->d_seq = seq;
	p->st.pre_decodes++;
}

static int q15(int x, unsigned g)
{
	return (x * (int)g + (Q15_ONE / 2)) >> 15;
}

/* indice in una tabella di len valori per il campione i di n (len == n: senza divisioni,
 * altrimenti un passo in virgola fissa) */
typedef struct {
	bool same;
	uint32_t step; /* len / n in 16.16 */
} tab_step;

static tab_step tab_for(unsigned len, unsigned n)
{
	tab_step t = {len == n, 0};
	if (!t.same && n > 0)
		t.step = (uint32_t)(((uint64_t)len << 16) / n);
	return t;
}

static unsigned tab_idx(tab_step t, unsigned i)
{
	return t.same ? i : (unsigned)(((uint64_t)i * t.step) >> 16);
}

/* Frame mancante (perso, non arrivato o rifiutato dal decoder): PLC, oppure silenzio (0)
 * dopo DW_APLAY_SILENCE_AFTER frame di fila, perché il PLC lungo diventa rumore. Modo 1:
 * il 10° PLC scende a coseno fino a zero (prima il silenzio arrivava netto). */
static int conceal_or_silence(dw_aplay *p, int mode)
{
	p->missing++;
	if (p->missing > DW_APLAY_SILENCE_AFTER) {
		p->st.silent++;
		return 0;
	}
	int got = p->io.decode(p->io.user, NULL, 0, p->pend, (int)p->frame_samples);
	if (got > 0 && mode == DW_APLAY_MODE_NEW && p->missing == DW_APLAY_SILENCE_AFTER) {
		unsigned n = (unsigned)got;
		tab_step ts = tab_for(p->frame_samples, n);
		for (unsigned i = 0; i < n; i++) {
			unsigned g = p->fade_out[tab_idx(ts, i)];
			p->pend[i * 2] = (int16_t)q15(p->pend[i * 2], g);
			p->pend[i * 2 + 1] = (int16_t)q15(p->pend[i * 2 + 1], g);
		}
		p->pend[(n - 1) * 2] = p->pend[(n - 1) * 2 + 1] = 0; /* finisce a zero esatto */
		p->ends_faded = true;
		p->st.fade_outs++;
	}
	return got;
}

static void age_add(dw_aplay_stats *st, uint64_t age_us)
{
	uint32_t a = age_us > UINT32_MAX ? UINT32_MAX : (uint32_t)age_us;
	unsigned b = a / DW_APLAY_AGE_BIN_US;
	if (b >= DW_APLAY_AGE_BINS)
		b = DW_APLAY_AGE_BINS - 1;
	st->age_hist[b]++;
	st->age_n++;
	st->age_sum_us += a;
	if (a < st->age_min_us)
		st->age_min_us = a;
	if (a > st->age_max_us)
		st->age_max_us = a;
}

/* Il posto successivo (un frame, o il resto del blocco di silenzio mentre si riempie la coda)
 * in pend. at: campione d'uscita del blocco che si sta preparando; filled: campioni già nel
 * blocco. */
static void next_chunk(dw_aplay *p, uint64_t at, unsigned filled)
{
	/* con D pronto il prelievo resta nel modo 1 anche se il modo è appena cambiato */
	int mode = p->d_ready ? DW_APLAY_MODE_NEW : p->mode_req;
	if ((uint32_t)mode != p->st.mode) {
		p->st.mode = (uint32_t)mode;
		p->st.mode_switches++;
	}
	uint8_t buf[DW_APLAY_SLOT_SIZE];
	uint16_t seq = 0;
	uint64_t t_arr = 0;
	take_info ti = {0, false, 0};
	int n = take(p, mode, at + filled, buf, &seq, &t_arr, &ti);
	if (n >= 0) {
		p->have_seq = true;
		p->play_seq = (uint16_t)(seq + 1);
	} else if (n == TAKE_EMPTY && p->have_seq) {
		p->play_seq++; /* il posto di questo frame passa comunque */
	}
	p->ends_faded = false;
	bool d_used = false;
	int kind;
	int got;
	if (n == TAKE_WAIT) {
		/* coda in riempimento: silenzio solo fino alla fine di questo blocco, così la coda
		 * si ricontrolla ogni 4 ms e si parte appena è pronta (con 10 ms di silenzio la
		 * partenza slitterebbe fino a 10 ms, per tutta la sessione) */
		p->st.waiting++;
		got = (int)(DW_APLAY_GRAIN - filled);
		kind = KIND_SILENT;
		memset(p->pend, 0, (size_t)got * 2 * sizeof(int16_t));
	} else if (n > 0) {
		uint64_t now = now_us(p); /* prima della decodifica: la sua durata non è ritardo di coda */
		if (p->d_ready && !ti.d_first && seq == p->d_seq) {
			got = p->d_len; /* decodificato in anticipo: niente libopus in questo blocco */
			if (got > 0)
				memcpy(p->pend, p->dbuf, (size_t)got * 2 * sizeof(int16_t));
			d_used = true;
		} else {
			got = p->io.decode(p->io.user, buf, n, p->pend, DW_APLAY_MAX_FRAME);
		}
		if (got > 0) {
			/* età solo dei frame veri suonati (un pacchetto rifiutato diventa PLC) */
			uint64_t age = now > t_arr ? now - t_arr : 0;
			age_add(&p->st, age);
			if (p->io.on_play)
				p->io.on_play(p->io.user, seq, age);
			p->missing = 0;
			p->st.decoded++;
			kind = KIND_REAL;
		} else { /* pacchetto rifiutato: si maschera come un frame perso */
			p->st.errors++;
			p->st.last_error = got;
			got = conceal_or_silence(p, mode);
			kind = KIND_PLC;
		}
	} else {
		/* perso (n == 0) o non ancora arrivato (TAKE_EMPTY) */
		if (n == 0)
			p->st.lost++;
		else
			p->st.underruns++;
		got = conceal_or_silence(p, mode);
		kind = KIND_PLC;
		/* niente audio da oltre 100 ms e coda vuota: si riparte riempiendo la coda come
		 * all'avvio */
		if (got == 0 && n == TAKE_EMPTY)
			p->restart = true;
	}
	if (got <= 0) {
		if (got < 0) {
			p->st.errors++;
			p->st.last_error = got;
		}
		got = (int)p->frame_samples;
		kind = KIND_SILENT;
		p->ends_faded = false;
		memset(p->pend, 0, (size_t)got * 2 * sizeof(int16_t));
	}
	/* ombra: il frame comincia dal punto in cui l'ha già portato il modo 0 (vedi take). Dopo
	 * audio (vero o PLC) dissolvenza dal suo inizio, che sarebbe il seguito naturale; dopo il
	 * silenzio basta la salita. */
	p->pend_skip = 0;
	if (kind == KIND_REAL && ti.skip > 0 && ti.skip < (unsigned)got) {
		unsigned skip = ti.skip, rest = (unsigned)got - skip, l = 0;
		int16_t head[DW_APLAY_XFADE * 2];
		if (!p->faded) {
			l = DW_APLAY_XFADE < rest ? DW_APLAY_XFADE : rest;
			memcpy(head, p->pend, (size_t)l * 2 * sizeof(int16_t));
		}
		memmove(p->pend, p->pend + skip * 2, (size_t)rest * 2 * sizeof(int16_t));
		tab_step ts = tab_for(DW_APLAY_XFADE, l);
		for (unsigned i = 0; i < l; i++) {
			unsigned w = p->ramp[tab_idx(ts, i)];
			for (unsigned c = 0; c < 2; c++) {
				int h = head[i * 2 + c], x = p->pend[i * 2 + c];
				p->pend[i * 2 + c] = (int16_t)((h * (int)(Q15_ONE - w) + x * (int)w + (Q15_ONE / 2)) >> 15);
			}
		}
		got = (int)rest;
		p->pend_skip = skip;
		p->st.aligns++;
	}
	p->pend_off = 0;
	p->pend_len = (unsigned)got;

	/* frame in orario tolti a questo prelievo: con D decodificato in anticipo il frame nuovo
	 * parte con una dissolvenza dall'inizio di D (stesso campione d'uscita di prima);
	 * altrimenti, dopo audio vero, è uno scarto secco */
	if (ti.live > 0) {
		if (ti.d_first && p->d_len > 0 && kind != KIND_SILENT) {
			unsigned l = DW_APLAY_XFADE;
			if (l > (unsigned)p->d_len)
				l = (unsigned)p->d_len;
			if (l > p->pend_len)
				l = p->pend_len;
			tab_step ts = tab_for(DW_APLAY_XFADE, l);
			for (unsigned i = 0; i < l; i++) {
				unsigned w = p->ramp[tab_idx(ts, i)];
				for (unsigned c = 0; c < 2; c++) {
					int d = p->dbuf[i * 2 + c], x = p->pend[i * 2 + c];
					p->pend[i * 2 + c] = (int16_t)((d * (int)(Q15_ONE - w) + x * (int)w + (Q15_ONE / 2)) >> 15);
				}
			}
			d_used = true;
			p->st.xfades++;
		} else if (p->last_kind == KIND_REAL) {
			p->st.hard_drops++;
		}
	}
	if (p->d_ready) {
		if (!d_used)
			p->st.pre_unused++;
		p->d_ready = false;
	}

	if (kind == KIND_REAL && p->last_kind == KIND_PLC)
		p->st.plc_to_real++;
	if (kind == KIND_SILENT && p->last_kind == KIND_PLC)
		p->st.plc_to_silence++;
	/* modo 1: salita sul primo audio dopo silenzio, discesa, ripartenza o avvio */
	if (mode == DW_APLAY_MODE_NEW && p->faded && kind != KIND_SILENT) {
		unsigned l = DW_APLAY_FADE_IN < p->pend_len ? DW_APLAY_FADE_IN : p->pend_len;
		tab_step ts = tab_for(DW_APLAY_FADE_IN, l);
		for (unsigned i = 0; i < l; i++) {
			unsigned g = p->ramp[tab_idx(ts, i)];
			p->pend[i * 2] = (int16_t)q15(p->pend[i * 2], g);
			p->pend[i * 2 + 1] = (int16_t)q15(p->pend[i * 2 + 1], g);
		}
		p->st.fade_ins++;
	}
	p->faded = kind == KIND_SILENT || p->ends_faded;
	unsigned na = p->pend_len < DW_APLAY_STEP_CTX ? p->pend_len : DW_APLAY_STEP_CTX;
	if (dw_aplay_step(p->hist, p->hist_n, p->pend, na))
		p->st.steps++;
	p->last_kind = kind;
}

/* ultimi DW_APLAY_STEP_CTX campioni usciti */
static void hist_push(dw_aplay *p, const int16_t *s, unsigned n)
{
	const unsigned cap = DW_APLAY_STEP_CTX;
	if (n >= cap) {
		memcpy(p->hist, s + (n - cap) * 2, cap * 2 * sizeof(int16_t));
		p->hist_n = cap;
		return;
	}
	unsigned keep = p->hist_n + n > cap ? cap - n : p->hist_n;
	memmove(p->hist, p->hist + (p->hist_n - keep) * 2, keep * 2 * sizeof(int16_t));
	memcpy(p->hist + keep * 2, s, n * 2 * sizeof(int16_t));
	p->hist_n = keep + n;
}

void dw_aplay_block(dw_aplay *p, int16_t out[DW_APLAY_GRAIN * 2])
{
	/* prima l'ombra: per il blocco vero le sue decisioni di questo blocco sono già prese */
	sh_block(p);
	uint64_t at = p->sh.pos;
	/* il prelievo cade nel blocco dopo: questo non ne ha, decodifica di D adesso */
	unsigned rem = p->pend_len - p->pend_off;
	if (rem >= DW_APLAY_GRAIN && rem < 2 * DW_APLAY_GRAIN)
		pre_take(p);
	unsigned filled = 0;
	while (filled < DW_APLAY_GRAIN) {
		if (p->pend_off >= p->pend_len)
			next_chunk(p, at, filled);
		unsigned n = p->pend_len - p->pend_off;
		if (n > DW_APLAY_GRAIN - filled)
			n = DW_APLAY_GRAIN - filled;
		const int16_t *src = p->pend + p->pend_off * 2;
		memcpy(out + filled * 2, src, (size_t)n * 2 * sizeof(int16_t));
		hist_push(p, src, n);
		filled += n;
		p->pend_off += n;
	}
	p->sh.pos += DW_APLAY_GRAIN;
	p->st.blocks++;
}

bool dw_aplay_step(const int16_t *before, unsigned nb, const int16_t *after, unsigned na)
{
	if (nb < 2 || na < 1)
		return false;
	unsigned total = nb + na;
	for (unsigned c = 0; c < 2; c++) {
		int jump = 0, near = 0;
		for (unsigned k = 2; k < total; k++) {
			int s0 = k < nb ? before[k * 2 + c] : after[(k - nb) * 2 + c];
			int s1 = k - 1 < nb ? before[(k - 1) * 2 + c] : after[(k - 1 - nb) * 2 + c];
			int s2 = k - 2 < nb ? before[(k - 2) * 2 + c] : after[(k - 2 - nb) * 2 + c];
			int e = abs(s0 - 2 * s1 + s2);
			if (k == nb || k == nb + 1) {
				if (e > jump)
					jump = e;
			} else if (e > near) {
				near = e;
			}
		}
		if (jump > STEP_RATIO * near + STEP_FLOOR)
			return true;
	}
	return false;
}

bool dw_aplay_age_pct(const dw_aplay_stats *now, const dw_aplay_stats *prev, uint32_t out_us[3])
{
	uint32_t n = now->age_n - (prev ? prev->age_n : 0);
	if (n == 0)
		return false;
	uint32_t want_med = (n + 1) / 2, want_p90 = (9 * n + 9) / 10; /* rango più vicino */
	uint32_t cum = 0;
	bool have_min = false, have_med = false, have_p90 = false;
	unsigned last = 0;
	for (unsigned b = 0; b < DW_APLAY_AGE_BINS; b++) {
		uint32_t c = now->age_hist[b] - (prev ? prev->age_hist[b] : 0);
		if (c == 0)
			continue;
		last = b;
		if (!have_min) {
			out_us[0] = b * DW_APLAY_AGE_BIN_US;
			have_min = true;
		}
		cum += c;
		if (!have_med && cum >= want_med) {
			out_us[1] = b * DW_APLAY_AGE_BIN_US;
			have_med = true;
		}
		if (!have_p90 && cum >= want_p90) {
			out_us[2] = b * DW_APLAY_AGE_BIN_US;
			have_p90 = true;
		}
	}
	if (!have_min)
		return false;
	/* copia letta senza lock mentre il thread audio scrive: i conti possono non tornare */
	if (!have_med)
		out_us[1] = last * DW_APLAY_AGE_BIN_US;
	if (!have_p90)
		out_us[2] = last * DW_APLAY_AGE_BIN_US;
	return true;
}

bool dw_aplay_drift_ppm(const dw_aplay_stats *st, int32_t *ppm)
{
	if (st->drift_windows < 3)
		return false;
	int64_t span = (int64_t)(uint32_t)(st->drift_last_blocks - st->drift_first_blocks) * DW_APLAY_GRAIN;
	if (span < 60 * 48000)
		return false;
	/* il ritardo più piccolo cala se la PS5 manda più in fretta di quanto l'uscita consuma */
	int64_t d = st->drift_first - st->drift_last;
	*ppm = (int32_t)(d * 1000000 / span);
	return true;
}
