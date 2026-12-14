// SPDX-License-Identifier: AGPL-3.0-or-later
// File sigillati congelati per core/tests/vectors_sigillo.h, fatti con node:crypto (HKDF e AES-256-GCM di OpenSSL): un
// programma diverso dal nostro che segue solo la descrizione di core/include/dw/sigillo.h.
// Numero, segreto e contenuti sono finti. Si devono aprire PER SEMPRE: i file già usciti non si rigenerano mai, per un
// formato nuovo se ne aggiungono altri.
// Uso: node scripts/gen-sigillo-vectors.js [core/tests/vectors_sigillo.h]
'use strict';
const crypto = require('crypto');
const fs = require('fs');
const out = process.argv[2] || 'core/tests/vectors_sigillo.h';

const finto = (s, n) => crypto.createHash('sha512').update('dreamware-sigillo:' + s).digest().subarray(0, n);
const NUMERO = finto('numero', 16), SEGRETO = finto('segreto', 32);
const hkdf = (ikm, sale, uso, n) => Buffer.from(crypto.hkdfSync('sha256', ikm, Buffer.from(sale), Buffer.from(uso), n));
const USO = { 1: 'registrazione', 2: 'token-psn', 3: 'account-psn' };

function busta(ricetta, tipo, testo, seme) {
	const ikm = ricetta === 2 ? Buffer.concat([NUMERO, SEGRETO]) : NUMERO;
	const sale = 'dreamware/sigillo/' + ricetta;
	const t = Buffer.alloc(40);
	t.set([0x89, 0x44, 0x57, 0x53, 2, ricetta, tipo, 0]);
	t.writeUInt32LE(testo.length, 8);
	hkdf(NUMERO, 'dreamware/segno', '', 8).copy(t, 12);
	hkdf(ikm, sale, USO[tipo] + '/impronta', 8).copy(t, 20);
	finto(seme, 12).copy(t, 28);
	const c = crypto.createCipheriv('aes-256-gcm', hkdf(ikm, sale, USO[tipo], 32), t.subarray(28, 40));
	c.setAAD(t);
	return Buffer.concat([t, c.update(testo), c.final(), c.getAuthTag()]);
}

const REG = '# Dreamware - registrazione console (dati privati: non condividere)\ntarget=1000100\nhost=192.0.2.10\n' +
	'nickname=PS5 finta\nmac=02005e102030\nregist_key=3031323334353637\nrp_key=000102030405060708090a0b0c0d0e0f\nkey_type=2\n';
const TOK = 'finto: accesso PSN, testo qualunque di una versione 1.1\n';
const ACC = 'ASNFZ4mrze8=';

const righe = b => [...b].map((x, i) => (i % 20 ? ' ' : '\n\t') + '0x' + x.toString(16).padStart(2, '0') + ',').join('');
const arr = (nome, b) => `static const uint8_t ${nome}[${b.length}] = {${righe(b)}\n};\n`;
const str = s => s.split(/(?<=\n)/).map(r => '\t"' + r.replace(/\n/g, '\\n') + '"').join('\n');
let h = `/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Generato da scripts/gen-sigillo-vectors.js: numero, segreto e contenuti finti. Sono i file del formato 2 (1.1) e si
 * devono aprire per sempre: non si rigenerano, si aggiungono. */
#ifndef DW_VECTORS_SIGILLO_H
#define DW_VECTORS_SIGILLO_H
#include <stdint.h>

`;
h += arr('SIGV_NUMERO', NUMERO) + arr('SIGV_SEGRETO', SEGRETO);
h += `#define SIGV_SEGNO "${hkdf(NUMERO, 'dreamware/segno', '', 8).subarray(0, 4).toString('hex')}"\n`;
for (const [n, t] of [['SIGV_REG_TESTO', REG], ['SIGV_TOKEN_TESTO', TOK], ['SIGV_ACCOUNT_TESTO', ACC]])
	h += `static const char ${n}[] =\n${str(t)};\n`;
h += '/* formato 2, ricetta 1 (solo il numero) */\n';
h += arr('SIGV_REG', busta(1, 1, Buffer.from(REG), 'reg')) + arr('SIGV_TOKEN1', busta(1, 2, Buffer.from(TOK), 'token1')) +
	arr('SIGV_ACCOUNT', busta(1, 3, Buffer.from(ACC), 'account'));
h += '/* formato 2, ricetta 2 (numero e segreto della memoria interna) */\n';
h += arr('SIGV_TOKEN2', busta(2, 2, Buffer.from(TOK), 'token2'));
h += '/* una copia del segreto (chiave-1.dat) */\n';
const copia = Buffer.concat([Buffer.from([0x89, 0x44, 0x57, 0x4b, 1, 0, 0, 0]), SEGRETO]);
h += arr('SIGV_COPIA', Buffer.concat([copia, crypto.createHash('sha256').update(copia).digest().subarray(0, 16)]));
h += '\n#endif\n';
fs.writeFileSync(out, h);
console.log(`${out}: ${h.length} byte`);
