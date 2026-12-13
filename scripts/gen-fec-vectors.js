// SPDX-License-Identifier: AGPL-3.0-or-later
// Estrae in modo meccanico un sottoinsieme dei casi FEC reali di chiaki-ng
// (test/fec_test_cases.inl) in un header C per i nostri test.
// Uso: node scripts/gen-fec-vectors.js <fec_test_cases.inl> <out.h> [max_casi]
const fs = require('fs');
const [, , inPath, outPath, maxArg] = process.argv;
const max = parseInt(maxArg || '12', 10);
const src = fs.readFileSync(inPath, 'utf8');
const re = /\{\s*(\d+),\s*(\d+),\s*\{([^}]*)\},\s*((?:"[^"]*"\s*)+),\s*(\d+)\s*\}/g;
const cases = [];
let m;
while ((m = re.exec(src))) {
	const b64 = m[4].match(/"([^"]*)"/g).map(s => s.slice(1, -1)).join('');
	cases.push({ k: +m[1], m: +m[2], er: m[3].trim(), b64, unit: +m[5] });
}
// i più piccoli per dimensione, ma con varietà di k e m
cases.sort((a, b) => a.b64.length - b.b64.length);
const picked = [];
const seen = new Set();
for (const c of cases) {
	const key = `${c.k}/${c.m}/${c.er.split(',').length}`;
	if (seen.has(key)) continue;
	seen.add(key);
	picked.push(c);
	if (picked.length >= max) break;
}
const lines = picked.map(c => {
	const chunks = c.b64.match(/.{1,100}/g).map(s => `"${s}"`).join('\n\t\t');
	return `\t{ ${c.k}, ${c.m}, { ${c.er} }, ${c.unit},\n\t\t${chunks} },`;
});
const out = `/* Casi FEC reali estratti in modo meccanico (scripts/gen-fec-vectors.js) da chiaki-ng
 * test/fec_test_cases.inl (https://github.com/streetpea/chiaki-ng), licenza AGPL-3.0:
 * dati usati solo per verificare la nostra implementazione (vedi THIRD_PARTY.md).
 * Ogni caso: k sorgenti, m parità, unità perse (terminate da -1), dimensione
 * dell'unità, frame completo (k+m unità) in base64. ${picked.length} casi su ${cases.length}. */
#ifndef DW_TEST_VECTORS_FEC_H
#define DW_TEST_VECTORS_FEC_H

typedef struct {
	unsigned k, m;
	int erasures[16];
	unsigned unit_size;
	const char *frame_b64;
} dw_fec_case;

static const dw_fec_case fec_cases[] = {
${lines.join('\n')}
};

#endif
`;
fs.writeFileSync(outPath, out);
console.log(`${picked.length} casi su ${cases.length} scritti in ${outPath}`);
