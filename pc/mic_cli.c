/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "mic_cli.h"
#include "dw/log.h"
#include "dw/net.h"

#include <stdio.h>
#include <string.h>

#define FRAME_MS 10

bool dw_mic_cli_open(dw_mic_cli *m, const dw_mic_cli_opts *o)
{
	memset(m, 0, sizeof(*m));
	m->o = *o;
	if (!dw_ogg_in_load(&m->in, o->path)) {
		fprintf(stderr, "File del microfono %s: %s\n", o->path, m->in.err);
		return false;
	}
	/* tutti i pacchetti come quelli del microfono di Dreamware: 40 byte, un frame da 10 ms */
	size_t wrong_len = 0, wrong_toc = 0, stereo = 0;
	int bw_count[5] = {0, 0, 0, 0, 0};
	for (size_t i = 0; i < m->in.count; i++) {
		const uint8_t *p = m->in.data + m->in.off[i];
		dw_opus_toc t;
		dw_opus_toc_parse(p[0], &t);
		if (m->in.len[i] != DW_MIC_UNIT)
			wrong_len++;
		if (t.frame_us != 10000 || t.code != 0)
			wrong_toc++;
		stereo += t.stereo;
		if (t.bandwidth >= 0 && t.bandwidth < 5)
			bw_count[t.bandwidth]++;
	}
	dw_opus_toc t0;
	dw_opus_toc_parse(m->in.data[0], &t0);
	int bw_main = 0;
	for (int b = 1; b < 5; b++)
		if (bw_count[b] > bw_count[bw_main])
			bw_main = b;
	printf("File del microfono %s: %zu pacchetti (%.1f s), %u canali dichiarati, %u Hz in origine;\n"
	       "  pacchetti %s, %s, %s, frame da %.1f ms\n",
	       o->path, m->in.count, m->in.count * FRAME_MS / 1000.0, m->in.channels, m->in.input_rate,
	       dw_opus_mode_name(t0.mode), dw_opus_bw_name(bw_main),
	       stereo == m->in.count ? "stereo" : stereo == 0 ? "mono" : "mono e stereo misti", t0.frame_us / 1000.0);
	if (wrong_len || wrong_toc) {
		fprintf(stderr,
		        "Il file non va bene per il microfono: %zu pacchetti non da 40 byte, %zu non da un frame di 10 ms.\n"
		        "Rifallo con scripts\\mic-file.ps1 (ffmpeg: -b:a 32k -vbr off -frame_duration 10 -application lowdelay).\n",
		        wrong_len, wrong_toc);
		dw_ogg_in_free(&m->in);
		return false;
	}
	if (t0.mode != 2)
		printf("  attenzione: non è CELT (il microfono di chiaki-ng e di Dreamware usa solo CELT, -application lowdelay)\n");
	return true;
}

void dw_mic_cli_attach(dw_mic_cli *m, dw_stream *st)
{
	m->st = st;
	st->mic.active_byte = (uint8_t)(m->o.active_byte ? 1 : 0);
	st->mic.startup_mutes = m->o.startup_mutes;
	m->want = true;
	dw_stream_mic_enable(st, true);
	m->next_toggle = m->o.toggle_s > 0 ? dw_time_ms() + (uint64_t)m->o.toggle_s * 1000u : UINT64_MAX;
	DW_LOGI("dwcli: microfono acceso (terzo byte di \"attivo\" %d%s%s%s): parte dopo il primo audio della partita",
	        m->o.active_byte ? 1 : 0, m->o.startup_mutes ? ", due \"muto\" iniziali" : "",
	        m->o.gap_on_ms > 0 ? ", con buchi" : "", m->o.toggle_s > 0 ? ", alterna attivo e muto" : "");
}

void dw_mic_cli_tick(dw_mic_cli *m)
{
	if (!m->st)
		return;
	dw_stream *st = m->st;
	uint64_t now = dw_time_ms();
	if (now >= m->next_toggle) {
		m->want = !m->want;
		m->toggles++;
		dw_stream_mic_enable(st, m->want);
		m->next_toggle = now + (uint64_t)m->o.toggle_s * 1000u;
		DW_LOGI("dwcli: microfono %s (cambio n. %u)", m->want ? "attivo" : "muto", (unsigned)m->toggles);
	}
	bool active = dw_stream_mic_state(st) == DW_MIC_ACTIVE;
	if (!m->running) {
		if (!active)
			return;
		m->running = true; /* il file parte quando la PS5 sa che il microfono è attivo */
		m->t0 = now;
		m->k = 0;
		DW_LOGI("dwcli: il file del microfono parte (%zu pacchetti, poi ricomincia)", m->in.count);
	}
	uint64_t due = (now - m->t0) / FRAME_MS + 1; /* frame il cui momento è arrivato */
	if (due > m->k + DW_MIC_BACKLOG_MAX) {
		/* ciclo rimasto indietro: si salta avanti invece di mandare voce in ritardo */
		m->behind += (uint32_t)(due - DW_MIC_BACKLOG_MAX - m->k);
		m->k = due - DW_MIC_BACKLOG_MAX;
	}
	uint32_t period = (uint32_t)(m->o.gap_on_ms + m->o.gap_off_ms);
	for (; m->k < due; m->k++) {
		size_t idx = (size_t)(m->k % m->in.count);
		if (idx == 0 && m->k > 0)
			m->laps++;
		bool gap = m->o.gap_on_ms > 0 && period > 0 && (m->k * FRAME_MS) % period >= (uint64_t)m->o.gap_on_ms;
		if (!active)
			m->off_skipped++;
		else if (gap)
			m->gap_skipped++;
		else if (dw_stream_mic_push(st, m->in.data + m->in.off[idx], m->in.len[idx]))
			m->pushed++;
		else
			m->refused++;
	}
}

void dw_mic_cli_report(const dw_mic_cli *m, const dw_stream *st)
{
	printf("Microfono: stato finale \"%s\"; MIC_CONNECT %s, MIC_TOGGLE mandati %u (terzo byte di \"attivo\" %u)\n",
	       dw_mic_state_name(dw_stream_mic_state(st)), st->mic.connected ? "mandato" : "NON mandato",
	       (unsigned)st->mic.toggles, st->mic.active_byte ? 1u : 0u);
	if (st->mic.first_ms)
		printf("  primo pacchetto %.1f s dopo l'avvio dello stream\n",
		       (double)(st->mic.first_ms - st->started_ms) / 1000.0);
	else
		printf("  nessun pacchetto mandato (%s)\n",
		       st->audio_packets ? "controlla gli errori sopra" : "dalla PS5 non è mai arrivato audio");
	printf("  pacchetti alla PS5 %u (%.1f s di voce), frame dal file %u, saltati per i buchi %u, col muto %u,\n"
	       "  rimasti indietro %u (dwcli) + %u (core), coda piena %u, giri del file %u\n",
	       (unsigned)st->mic.packets, st->mic.packets * FRAME_MS / 1000.0, (unsigned)m->pushed,
	       (unsigned)m->gap_skipped, (unsigned)m->off_skipped, (unsigned)m->behind, (unsigned)st->mic.late,
	       (unsigned)m->refused, (unsigned)m->laps);
	if (st->mic.packets)
		printf("  cifratura, firma e invio: %.1f µs per pacchetto in media\n",
		       (double)st->mic.us_send / st->mic.packets);
}

void dw_mic_cli_close(dw_mic_cli *m)
{
	dw_ogg_in_free(&m->in);
	m->st = NULL;
}
