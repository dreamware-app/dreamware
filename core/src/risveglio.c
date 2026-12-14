/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/risveglio.h"

void dw_risveglio_inizia(dw_risveglio *r, uint64_t adesso_ms, uint32_t falliti)
{
	r->attivo = true;
	r->contati = false;
	r->inizio_ms = adesso_ms;
	r->base = 0;
	r->falliti = falliti;
}

dw_rsv_esito dw_risveglio_guarda(dw_risveglio *r, uint64_t adesso_ms, uint32_t pacchetti, uint32_t falliti)
{
	if (!r->attivo)
		return DW_RSV_NIENTE;
	uint64_t ms = adesso_ms > r->inizio_ms ? adesso_ms - r->inizio_ms : 0;
	if (ms < DW_RSV_CODA_MS)
		return DW_RSV_ASPETTA;
	if (!r->contati) {
		r->contati = true;
		r->base = pacchetti;
	} else if (pacchetti - r->base >= DW_RSV_PACCHETTI) { /* senza segno: vale anche se il contatore fa il giro */
		r->attivo = false;
		return DW_RSV_VIVA;
	}
	const bool muta = ms >= DW_RSV_MUTA_MS && pacchetti == r->base && falliti - r->falliti >= DW_RSV_FALLITI;
	if (muta || ms >= DW_RSV_MASSIMO_MS) {
		r->attivo = false;
		return DW_RSV_PERSA;
	}
	return DW_RSV_ASPETTA;
}

dw_wifi_esito dw_wifi_giudica(int stato, uint32_t ms_sveglia, bool caduto, uint32_t ms_attesa)
{
	const bool finita = ms_attesa >= DW_WIFI_ATTESA_MS;
	if (stato == DW_WIFI_COLLEGATO)
		return !finita && !caduto && ms_sveglia < DW_WIFI_INCERTO_MS ? DW_WIFI_ASPETTA : DW_WIFI_PRONTO;
	if (finita)
		return DW_WIFI_NO;
	if (stato == 1 || stato == 2) /* si sta collegando, anche senza un risveglio */
		return DW_WIFI_ASPETTA;
	return ms_sveglia < DW_WIFI_RITORNO_MS ? DW_WIFI_ASPETTA : DW_WIFI_NO;
}
