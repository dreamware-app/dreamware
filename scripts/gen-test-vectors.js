// SPDX-License-Identifier: AGPL-3.0-or-later
// Estrae in modo meccanico gli array di test da chiaki-ng (test/gkcrypt.c, test/takion.c)
// in un header C per i nostri test. Uso: node scripts/gen-test-vectors.js <gkcrypt.c> <takion.c> <out.h>
const fs = require('fs');
const [, , gkPath, tkPath, outPath] = process.argv;

function extract(path, wanted) {
	const lines = fs.readFileSync(path, 'utf8').split(/\r?\n/);
	let fn = null;
	const out = [];
	for (let i = 0; i < lines.length; i++) {
		const m = lines[i].match(/^static MunitResult test_(\w+)\(/);
		if (m) { fn = m[1]; continue; }
		const a = lines[i].match(/^\s*static const uint8_t (\w+)\[\] = \{(.*)$/);
		if (!a || !fn || !wanted.includes(fn)) continue;
		let body = a[2];
		while (!body.includes('};')) body += ' ' + lines[++i].trim();
		body = body.slice(0, body.indexOf('};')).replace(/\s+/g, ' ').trim();
		out.push(`static const uint8_t ${fn}_${a[1]}[] = { ${body} };`);
	}
	return out;
}

const gk = extract(gkPath, ['ecdh', 'key_stream', 'endecrypt', 'gmac', 'gen_gmac_key', 'gmac_split',
	'gmac_multiple_of_key_refresh']);
const tk = extract(tkPath, ['takion_format_congestion']);
const header = `/* Vettori di test estratti in modo meccanico (scripts/gen-test-vectors.js) dai test di
 * chiaki-ng: test/gkcrypt.c e test/takion.c (https://github.com/streetpea/chiaki-ng),
 * licenza AGPL-3.0. Sono dati, usati solo per verificare la nostra implementazione:
 * vedi THIRD_PARTY.md. Nomi: <test di origine>_<nome originale>. */
#ifndef DW_TEST_VECTORS_CHIAKI_H
#define DW_TEST_VECTORS_CHIAKI_H

#include <stdint.h>

`;
fs.writeFileSync(outPath, header + gk.join('\n') + '\n' + tk.join('\n') + '\n\n#endif\n');
console.log(`${gk.length + tk.length} array scritti in ${outPath}`);
