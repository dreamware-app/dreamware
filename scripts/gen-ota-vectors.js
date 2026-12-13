// SPDX-License-Identifier: AGPL-3.0-or-later
// Vettori di prova degli aggiornamenti OTA (tappa 2) per core/tests/vectors_ota.h.
// Le coppie di chiavi (P-256, più una secp256k1 per il controllo della curva) nascono in memoria con
// node:crypto e non si salvano mai: nel file finiscono solo le chiavi pubbliche (DER
// SubjectPublicKeyInfo), i manifesti e le firme. Ogni firma è ricontrollata con crypto.verify
// (OpenSSL di node) prima di scriverla. A ogni esecuzione le chiavi cambiano: il file cambia tutto.
// Uso: node scripts/gen-ota-vectors.js [core/tests/vectors_ota.h]
'use strict';
const crypto = require('crypto');
const fs = require('fs');
const out = process.argv[2] || 'core/tests/vectors_ota.h';

// --- chiavi ---
const ORDINE = ['principale', 'riserva', 'prova', 'estranea', 'k1'];
const K = {};
for (const n of ORDINE)
	K[n] = crypto.generateKeyPairSync('ec', { namedCurve: n === 'k1' ? 'secp256k1' : 'P-256' });
const der = n => K[n].publicKey.export({ type: 'spki', format: 'der' });
const impronta = n => crypto.createHash('sha256').update(der(n)).digest('hex');
for (const n of ORDINE) {
	const l = der(n).length;
	if (l !== (n === 'k1' ? 88 : 91)) throw new Error(`DER di ${n}: ${l} byte`);
}

function firma(n, dati, enc = 'der') {
	const s = crypto.sign('sha256', dati, { key: K[n].privateKey, dsaEncoding: enc });
	if (!crypto.verify('sha256', dati, { key: K[n].publicKey, dsaEncoding: enc }, s))
		throw new Error('firma non verificata da crypto.verify: ' + n);
	return s;
}

// variante "s alta" (n - s) della stessa firma DER: anche lei valida per ECDSA
const N_P256 = BigInt('0xffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551');
function derInt(x) {
	let h = x.toString(16);
	if (h.length % 2) h = '0' + h;
	let b = Buffer.from(h, 'hex');
	if (b[0] & 0x80) b = Buffer.concat([Buffer.from([0]), b]);
	return Buffer.concat([Buffer.from([0x02, b.length]), b]);
}
function altaS(sig) {
	if (sig[0] !== 0x30 || sig[1] !== sig.length - 2) throw new Error('DER inatteso');
	let i = 2;
	const lr = sig[i + 1];
	const r = BigInt('0x' + sig.subarray(i + 2, i + 2 + lr).toString('hex'));
	i += 2 + lr;
	const ls = sig[i + 1];
	const s = BigInt('0x' + sig.subarray(i + 2, i + 2 + ls).toString('hex'));
	const corpo = Buffer.concat([derInt(r), derInt(N_P256 - s)]);
	return Buffer.concat([Buffer.from([0x30, corpo.length]), corpo]);
}

// --- manifesti ---
const finto = s => crypto.createHash('sha256').update('dreamware-vettori:' + s).digest('hex');
const FILE = [
	['dreamware', 'eboot.bin', 1693333],
	['dreamware', 'dwps.skprx', 9216],
	['dreamware', 'dwboot.suprx', 13568],
	['dreamware', 'versione.txt', 64],
	['dreamware', 'certs/psn-ca.pem', 6011],
	['dreamware', 'fonts/IBMPlexSans.ttf', 200284],
	['dreamware', 'licenses/THIRD_PARTY.md', 9120],
	['dreamware', 'licenses/LICENSE-Dreamware.txt', 34523],
	['aggiorna', 'eboot.bin', 421337],
	['aggiorna', 'versione.txt', 64],
	['aggiorna', 'licenses/LICENSE-Dreamware.txt', 34523],
];
const FILE_PROVA = FILE.concat([['dreamware', 'otaprova.self', 301234]]);

function manifesto(o = {}) {
	const c = Object.assign({
		canale: 'stabile', serie: 12, versione: '0.3', formato_dati: 1, data: '2027-01-15', tag: 'v0.3', dsm: 10,
		firmware: '3.60,3.65,3.68', modelli: 'fat,slim', chiave: 'principale', file: FILE, extra: [],
	}, o);
	const r = ['formato=1', 'prodotto=dreamware', `canale=${c.canale}`, `serie=${c.serie}`, `versione=${c.versione}`,
		`formato_dati=${c.formato_dati}`, `data=${c.data}`, `tag=${c.tag}`, `da_serie_minima=${c.dsm}`,
		`firmware=${c.firmware}`, `modelli=${c.modelli}`, `chiave=${impronta(c.chiave)}`];
	for (const [a, n, b] of c.file) r.push(`file=${a} ${n} ${b} ${finto(a + '/' + n)}`);
	r.push('nota_it=Tasto PS più reattivo.', 'nota_en=Faster PS button.');
	r.push(...c.extra);
	return Buffer.from(r.join('\n') + '\n', 'utf8');
}

// --- vettori di firma (dw_ecdsa_p256_verify) ---
const F = [];
const msg = Buffer.from('Dreamware OTA: vettore di firma\n', 'utf8');
const msgCambiato = Buffer.from(msg);
msgCambiato[3] ^= 0x01;
const sigP = firma('principale', msg);
if (crypto.verify('sha256', msgCambiato, { key: K.principale.publicKey, dsaEncoding: 'der' }, sigP))
	throw new Error('il messaggio cambiato verifica');
const sigAlta = altaS(sigP);
if (!crypto.verify('sha256', msg, { key: K.principale.publicKey, dsaEncoding: 'der' }, sigAlta))
	throw new Error('la firma con s alta non verifica');
F.push({ nome: 'p256_valida', chiave: 'principale', msg, sig: sigP, atteso: 'DW_OK' });
F.push({ nome: 'p256_s_alta_valida', chiave: 'principale', msg, sig: sigAlta, atteso: 'DW_OK' });
F.push({ nome: 'p256_messaggio_cambiato', chiave: 'principale', msg: msgCambiato, sig: sigP, atteso: 'DW_ERR_CRYPTO' });
F.push({ nome: 'p256_chiave_sbagliata', chiave: 'riserva', msg, sig: sigP, atteso: 'DW_ERR_CRYPTO' });
F.push({ nome: 'p256_firma_rs_grezza', chiave: 'principale', msg, sig: firma('principale', msg, 'ieee-p1363'),
	atteso: 'DW_ERR_CRYPTO' });
// firma secp256k1 valida (crypto.verify) con la sua chiave: solo il controllo della curva la ferma
F.push({ nome: 'k1_curva_sbagliata', chiave: 'k1', msg, sig: firma('k1', msg), atteso: 'DW_ERR_INVALID' });

// --- vettori di manifesto (dw_ota_verifica) ---
const M = [];
const CTX = { installata: 10, vista_stabile: 10, vista_prova: 10, modello: 0, sviluppo: 1, rigido: 0, revocata: null };
// lo stesso testo firmato con la stessa chiave si firma una volta sola: nell'header un solo array
const firmati = new Map();
function vm(nome, testo, chi, ctx, esito, usata = null, ritirata = 0, enc = 'der') {
	const k = `${chi}/${enc}/${testo.toString('hex')}`;
	if (!firmati.has(k)) firmati.set(k, { i: firmati.size, testo, sig: firma(chi, testo, enc), nomi: [] });
	const f = firmati.get(k);
	f.nomi.push(nome);
	M.push({ nome, f, ctx: Object.assign({}, CTX, ctx), esito, usata, ritirata });
}
const base = manifesto();
const baseRiserva = manifesto({ chiave: 'riserva' });
const salto = manifesto({ serie: 1005, dsm: 1 });
const soloFat = manifesto({ modelli: 'fat' });
const ritirate = manifesto({ extra: ['ritirate=9,10'] });
const prova = manifesto({ canale: 'prova', chiave: 'prova', file: FILE_PROVA });
const sconosciuta = manifesto({ extra: ['futuro=1'] });

vm('stabile_principale', base, 'principale', {}, 'DW_OTA_OK', 'principale');
vm('stabile_principale_pubblica', base, 'principale', { sviluppo: 0 }, 'DW_OTA_OK', 'principale');
vm('stabile_riserva', baseRiserva, 'riserva', {}, 'DW_OTA_OK', 'riserva');
vm('serie_uguale_installata', base, 'principale', { installata: 12 }, 'DW_OTA_RIFIUTO_SERIE');
vm('serie_sotto_vista', base, 'principale', { vista_stabile: 13 }, 'DW_OTA_RIFIUTO_SERIE');
vm('serie_uguale_vista', base, 'principale', { vista_stabile: 12 }, 'DW_OTA_OK', 'principale');
vm('vista_altro_canale', base, 'principale', { vista_prova: 500 }, 'DW_OTA_OK', 'principale');
vm('salto_oltre_tetto', salto, 'principale', { installata: 4, vista_stabile: 4, vista_prova: 4 }, 'DW_OTA_RIFIUTO_SERIE');
vm('salto_al_tetto', salto, 'principale', { installata: 5, vista_stabile: 5, vista_prova: 5 }, 'DW_OTA_OK', 'principale');
vm('da_serie_minima_oltre', manifesto({ dsm: 11 }), 'principale', {}, 'DW_OTA_RIFIUTO_COMPATIBILE');
vm('modello_slim_escluso', soloFat, 'principale', { modello: 2 }, 'DW_OTA_RIFIUTO_COMPATIBILE');
vm('modello_fat', soloFat, 'principale', { modello: 1 }, 'DW_OTA_OK', 'principale');
vm('modello_ignoto', soloFat, 'principale', { modello: 0 }, 'DW_OTA_OK', 'principale');
vm('installata_ritirata', ritirate, 'principale', {}, 'DW_OTA_OK', 'principale', 1);
vm('installata_non_ritirata', ritirate, 'principale', { installata: 11, vista_stabile: 11, vista_prova: 11 }, 'DW_OTA_OK',
	'principale', 0);
vm('chiave_diversa', baseRiserva, 'principale', {}, 'DW_OTA_RIFIUTO_CHIAVE');
vm('stabile_con_chiave_prova', manifesto({ chiave: 'prova' }), 'prova', {}, 'DW_OTA_RIFIUTO_CANALE');
vm('prova_con_principale', manifesto({ canale: 'prova', file: FILE_PROVA }), 'principale', {}, 'DW_OTA_RIFIUTO_CANALE');
vm('prova_sviluppo', prova, 'prova', {}, 'DW_OTA_OK', 'prova');
vm('prova_build_pubblica', prova, 'prova', { sviluppo: 0 }, 'DW_OTA_RIFIUTO_FIRMA');
vm('revoca_propria', manifesto({ extra: ['revoca=' + impronta('principale')] }), 'principale', {}, 'DW_OTA_RIFIUTO_REVOCA');
vm('prova_con_revoca', manifesto({ canale: 'prova', chiave: 'prova', file: FILE_PROVA,
	extra: ['revoca=' + impronta('estranea')] }), 'prova', {}, 'DW_OTA_RIFIUTO_REVOCA');
vm('riserva_revoca_principale', manifesto({ chiave: 'riserva', extra: ['revoca=' + impronta('principale')] }), 'riserva', {},
	'DW_OTA_OK', 'riserva');
vm('principale_revocata', base, 'principale', { revocata: 'principale' }, 'DW_OTA_RIFIUTO_REVOCA');
vm('riserva_con_principale_revocata', baseRiserva, 'riserva', { revocata: 'principale' }, 'DW_OTA_OK', 'riserva');
vm('chiave_estranea', manifesto({ chiave: 'estranea' }), 'estranea', {}, 'DW_OTA_RIFIUTO_FIRMA');
vm('firma_rs_grezza', base, 'principale', {}, 'DW_OTA_RIFIUTO_FIRMA', null, 0, 'ieee-p1363');
vm('otaprova_nel_canale_stabile', manifesto({ file: FILE_PROVA }), 'principale', {}, 'DW_OTA_RIFIUTO_FORMATO');
vm('sconosciuta_psvita', sconosciuta, 'principale', { rigido: 0 }, 'DW_OTA_OK', 'principale');
vm('sconosciuta_dwcli', sconosciuta, 'principale', { rigido: 1 }, 'DW_OTA_RIFIUTO_FORMATO');
vm('riga_doppia_firmata', manifesto({ extra: ['serie=12'] }), 'principale', {}, 'DW_OTA_RIFIUTO_FORMATO');
vm('crlf_firmato', Buffer.from(base.toString('utf8').replace(/\n/g, '\r\n'), 'utf8'), 'principale', {},
	'DW_OTA_RIFIUTO_FORMATO');
vm('firmware_senza_365', manifesto({ firmware: '3.60,3.68' }), 'principale', {}, 'DW_OTA_RIFIUTO_FORMATO');
vm('maiuscole_firmato', manifesto({ file: FILE.concat([['dreamware', 'EBOOT.BIN', 10]]) }), 'principale', {},
	'DW_OTA_RIFIUTO_FORMATO');

// --- scrittura dell'header ---
function cBytes(buf, rientro = '\t') {
	const righe = [];
	for (let i = 0; i < buf.length; i += 12)
		righe.push(rientro + Array.from(buf.subarray(i, i + 12), b => '0x' + b.toString(16).padStart(2, '0')).join(', '));
	return righe.join(',\n');
}
// testo come stringa C: una riga del manifesto per riga del sorgente, byte non ASCII in ottale
function cTesto(buf) {
	const s = [];
	let cur = '';
	for (const b of buf) {
		if (b === 0x0a) { cur += '\\n'; s.push(cur); cur = ''; continue; }
		if (b === 0x0d) cur += '\\r';
		else if (b === 0x22) cur += '\\"';
		else if (b === 0x5c) cur += '\\\\';
		else if (b < 0x20 || b > 0x7e || b === 0x3f) cur += '\\' + b.toString(8).padStart(3, '0');
		else cur += String.fromCharCode(b);
	}
	if (cur) s.push(cur);
	return s.map(x => `\t"${x}"`).join('\n');
}
const idx = n => n === null ? -1 : `OTA_V_${n.toUpperCase()}`;

let h = `/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Vettori di prova degli aggiornamenti OTA (tappa 2), generati da scripts/gen-ota-vectors.js: non
 * modificare a mano, rigenerare. Le chiavi sono nate in memoria e non sono mai state salvate: qui solo
 * le pubbliche (DER SubjectPublicKeyInfo), i manifesti e le firme, ricontrollate con crypto.verify di
 * node (OpenSSL) prima di scriverle. Nessuna è una chiave vera di Dreamware.
 *
 * Li eseguono test_ota.c sul PC e "otaprova vettori" sulla PSVITA, tutti e due con
 * ota_vettori_esegui.h: gli esiti devono essere uguali (Mbed TLS 3.6.7 sul PC, 3.6.5 sulla PSVITA).
 * ${F.length} vettori di firma, ${M.length} vettori di manifesto (${firmati.size} manifesti firmati diversi).
 */
#ifndef DW_VECTORS_OTA_H
#define DW_VECTORS_OTA_H

#include "dw/ota_manifesto.h"

/* chiavi: principale, riserva e prova fanno da chiavi fidate nei vettori di manifesto; estranea non è
 * mai fidata; k1 è una chiave secp256k1 (256 bit anche lei, ma la curva sbagliata) */
enum { ${ORDINE.map(n => 'OTA_V_' + n.toUpperCase()).join(', ')}, OTA_V_CHIAVI };

`;
for (const n of ORDINE)
	h += `static const uint8_t ota_v_der_${n}[${der(n).length}] = {\n${cBytes(der(n))}};\n`;
h += `
typedef struct {
	const char *nome;
	const uint8_t *der;
	unsigned len;
	const char *impronta; /* SHA-256 del DER, calcolata da node */
} ota_v_chiave;

static const ota_v_chiave ota_v_chiavi[OTA_V_CHIAVI] = {
${ORDINE.map(n => `\t{"${n}", ota_v_der_${n}, sizeof(ota_v_der_${n}), "${impronta(n)}"},`).join('\n')}
};

/* --- firme: dw_ecdsa_p256_verify(chiave, SHA-256(msg), firma) deve dare "atteso" --- */
typedef struct {
	const char *nome;
	int chiave; /* OTA_V_* */
	const uint8_t *msg;
	unsigned msg_len;
	const uint8_t *firma;
	unsigned firma_len;
	dw_err atteso;
} ota_v_firma;

`;
F.forEach((f, i) => {
	h += `static const uint8_t ota_v_f${i}_msg[${f.msg.length}] = {\n${cBytes(f.msg)}};\n`;
	h += `static const uint8_t ota_v_f${i}_firma[${f.sig.length}] = {\n${cBytes(f.sig)}};\n`;
});
h += `
static const ota_v_firma ota_v_firme[] = {
${F.map((f, i) => `\t{"${f.nome}", ${idx(f.chiave)}, ota_v_f${i}_msg, sizeof(ota_v_f${i}_msg), ota_v_f${i}_firma, sizeof(ota_v_f${i}_firma), ${f.atteso}},`).join('\n')}
};

/* --- manifesti: dw_ota_verifica con le chiavi fidate principale, riserva (e prova se sviluppo=1),
 * la serie installata, le serie viste, il modello e la chiave in revocate.txt del vettore --- */
typedef struct {
	const char *nome;
	const char *testo;
	unsigned len;
	const uint8_t *firma;
	unsigned firma_len;
	unsigned installata, vista_stabile, vista_prova;
	unsigned modello;   /* 0 non si sa, DW_OTA_MODELLO_FAT, DW_OTA_MODELLO_SLIM */
	int sviluppo;       /* 1: fidate principale, riserva, prova; 0: principale e riserva */
	int rigido;         /* 1: chiavi sconosciute = errore (dwcli) */
	int revocata;       /* -1, oppure OTA_V_* scritta in revocate.txt */
	dw_ota_esito esito;
	int usata;          /* con DW_OTA_OK: OTA_V_* della chiave che ha verificato, altrimenti -1 */
	int ritirata;       /* avviso atteso */
} ota_v_manifesto;

`;
for (const f of firmati.values()) {
	h += `/* ${f.nomi.join(', ')} */\nstatic const char ota_v_m${f.i}_testo[] =\n${cTesto(f.testo)};\n`;
	h += `static const uint8_t ota_v_m${f.i}_firma[${f.sig.length}] = {\n${cBytes(f.sig)}};\n`;
}
h += `
static const ota_v_manifesto ota_v_manifesti[] = {
${M.map(m => `\t{"${m.nome}", ota_v_m${m.f.i}_testo, sizeof(ota_v_m${m.f.i}_testo) - 1, ota_v_m${m.f.i}_firma, sizeof(ota_v_m${m.f.i}_firma),\n\t ${m.ctx.installata}, ${m.ctx.vista_stabile}, ${m.ctx.vista_prova}, ${m.ctx.modello}, ${m.ctx.sviluppo}, ${m.ctx.rigido}, ${idx(m.ctx.revocata)}, ${m.esito}, ${idx(m.usata)}, ${m.ritirata}},`).join('\n')}
};

#endif /* DW_VECTORS_OTA_H */
`;
fs.writeFileSync(out, h);
console.log(`${out}: ${F.length} vettori di firma, ${M.length} di manifesto`);
