/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Le misure dell'interfaccia (dw/misure.h): rettangoli di finestre, pulsanti e messaggi. */
#include "dw/misure.h"

const dw_fin_mis DW_FIN[DW_FIN_N] = {
	[DW_FIN_NORMALE] = {640, 264, 60, 100, 128, 186},
	[DW_FIN_CASELLA] = {640, 284, 56, 92, 0, 206},
	[DW_FIN_BARRA] = {640, 264, 56, 90, 0, 186},
	[DW_FIN_ATTESA] = {640, 264, 60, 100, 0, 186},
	[DW_FIN_INTERNET] = {640, 392, 58, 94, 0, 314},
	[DW_FIN_PAGINA] = {840, 528, 46, 76, 0, 450},
	[DW_FIN_ZONE] = {840, 512, 56, 92, 118, 434},
	[DW_FIN_QR] = {928, 516, 60, 0, 0, 351},
};

dw_rett dw_msg_rett(int righe, int largo)
{
	int w = largo + DW_MSG_PAD;
	w = w < DW_XMB_BARRA_W ? DW_XMB_BARRA_W : w > DW_MSG_MAX_W ? DW_MSG_MAX_W : w;
	const bool due = righe > 1;
	return (dw_rett){DW_XMB_BARRA_X + (DW_XMB_BARRA_W - w) / 2, DW_XMB_RIGA + (due ? 27 : 86), w, due ? 122 : 64};
}

dw_rett dw_msg_zona(dw_rett m)
{
	if (m.w <= 0)
		return m;
	const int x0 = m.x < DW_XMB_TOCCO_X ? m.x : DW_XMB_TOCCO_X;
	const int x1 = m.x + m.w > DW_XMB_TOCCO_X + DW_XMB_TOCCO_W ? m.x + m.w : DW_XMB_TOCCO_X + DW_XMB_TOCCO_W;
	return (dw_rett){x0, m.y, x1 - x0, m.h};
}

dw_rett dw_fin_rett(int fin)
{
	const dw_fin_mis *f = &DW_FIN[fin];
	return (dw_rett){(DW_SCHERMO_W - f->w) / 2, (DW_SCHERMO_H - f->h) / 2, f->w, f->h};
}

dw_rett dw_fin_pulsante(int fin, int n, int i)
{
	const dw_rett r = dw_fin_rett(fin);
	if (fin == DW_FIN_QR)
		return (dw_rett){r.x + DW_QR_COL_X + (DW_QR_COL_W - DW_QR_PULS_W) / 2, r.y + (i == 0 ? DW_FIN[fin].pulsanti : DW_QR_PULS2),
		                 DW_QR_PULS_W, DW_PULS_H};
	/* tre pulsanti sono più stretti, tranne nelle zone del touch posteriore: lì la finestra è larga */
	const bool stretti = n == 3 && fin != DW_FIN_ZONE;
	const int w = stretti ? DW_PULS_W3 : DW_PULS_W, aria = stretti ? DW_PULS_ARIA3 : DW_PULS_ARIA;
	return (dw_rett){(DW_SCHERMO_W - n * w - (n - 1) * aria) / 2 + i * (w + aria), r.y + DW_FIN[fin].pulsanti, w, DW_PULS_H};
}

dw_rett dw_fin_pulsante_zona(int fin, int n, int i)
{
	dw_rett z = dw_fin_pulsante(fin, n, i);
	z.y -= DW_PULS_PAD;
	z.h += 2 * DW_PULS_PAD;
	return z;
}

int dw_fin_pulsante_a(int fin, int n, int x, int y)
{
	for (int i = 0; i < n; i++)
		if (dw_dentro(dw_fin_pulsante_zona(fin, n, i), x, y))
			return i;
	return -1;
}

dw_rett dw_fin_casella(void)
{
	const dw_rett r = dw_fin_rett(DW_FIN_CASELLA);
	return (dw_rett){r.x + 40, r.y + DW_CASELLA_Y, r.w - 80, DW_CASELLA_H};
}

dw_rett dw_fin_barra_zona(void)
{
	const dw_rett r = dw_fin_rett(DW_FIN_BARRA);
	return (dw_rett){(DW_SCHERMO_W - DW_BARRA_W) / 2 - 24, r.y + DW_BARRA_Y - 28, DW_BARRA_W + 48, DW_BARRA_H + 56};
}

int dw_fin_barra_livello(int x)
{
	const int bx = (DW_SCHERMO_W - DW_BARRA_W) / 2, l = x < bx ? 1 : (x - bx) / (DW_BARRA_SEG + DW_BARRA_SPAZIO) + 1;
	return l > 10 ? 10 : l;
}

dw_rett dw_gioco_riga(int i)
{
	return (dw_rett){DW_GIOCO_X + 14, DW_GIOCO_RIGA - DW_GIOCO_SU + i * DW_GIOCO_PASSO, DW_GIOCO_W - 28, DW_GIOCO_PASSO};
}

dw_rett dw_gioco_barra(int i)
{
	return (dw_rett){DW_GIOCO_BARRA_X - 16, DW_GIOCO_RIGA + i * DW_GIOCO_PASSO - 4, 10 * DW_GIOCO_SEG + 24, 32};
}

int dw_gioco_riga_a(int x, int y)
{
	for (int i = 0; i < DW_GIOCO_VOCI; i++)
		if (dw_dentro(dw_gioco_riga(i), x, y))
			return i;
	return -1;
}
