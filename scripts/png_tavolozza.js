// SPDX-License-Identifier: AGPL-3.0-or-later
// Immagini della bolla e della pagina di una app della PSVITA: PNG a 8 bit con tavolozza (tipo di colore 3), al massimo
// 256 colori, senza trasparenza. Edge salva PNG a colori pieni (tipo 2 o 6): cosi' come sono l'installazione del VPK puo'
// fallire con 0x8010113D. Solo Node, niente Python ne' pacchetti. Le immagini stanno in vita/sce_sys/client e
// vita/sce_sys/aggiorna: icon0.png 128x128, pic0.png 960x544 e, in livearea/contents, bg.png 840x500 e startup.png
// 280x158. scripts/build-vita.ps1 le controlla con "controlla" prima di metterle nei VPK.
// Uso:  node scripts/png_tavolozza.js converti INGRESSO.png USCITA.png LARGHEZZAxALTEZZA
//       node scripts/png_tavolozza.js controlla FILE.png LARGHEZZAxALTEZZA        (uscita 1 se non va bene)
const fs = require('fs'), zlib = require('zlib');
const FIRMA = Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]);
const fuori = m => { console.error('ERRORE: ' + m); process.exit(1); };

function pezzi(b) {
  if (!b.subarray(0, 8).equals(FIRMA)) fuori('non e\' un PNG');
  const r = [];
  for (let p = 8; p + 12 <= b.length;) {
    const n = b.readUInt32BE(p), t = b.toString('latin1', p + 4, p + 8);
    const c = b.readUInt32BE(p + 8 + n);
    if (c !== zlib.crc32(b.subarray(p + 4, p + 8 + n))) fuori('CRC sbagliato in ' + t);
    r.push({ t, d: b.subarray(p + 8, p + 8 + n) });
    p += 12 + n;
  }
  return r;
}
function testa(b) {
  const h = pezzi(b).find(x => x.t === 'IHDR').d;
  return { l: h.readUInt32BE(0), a: h.readUInt32BE(4), bit: h[8], tipo: h[9], intreccio: h[12] };
}
function leggi(b) {
  const h = testa(b), P = pezzi(b);
  if (h.bit !== 8 || (h.tipo !== 2 && h.tipo !== 6) || h.intreccio) fuori(`ingresso non previsto (bit ${h.bit}, tipo ${h.tipo})`);
  const bpp = h.tipo === 6 ? 4 : 3, riga = h.l * bpp;
  const g = zlib.inflateSync(Buffer.concat(P.filter(x => x.t === 'IDAT').map(x => x.d)));
  const o = Buffer.alloc(riga * h.a), rgb = Buffer.alloc(h.l * h.a * 3);
  for (let y = 0; y < h.a; y++) {
    const f = g[y * (riga + 1)];
    for (let x = 0; x < riga; x++) {
      const A = x >= bpp ? o[y * riga + x - bpp] : 0, B = y ? o[(y - 1) * riga + x] : 0, C = y && x >= bpp ? o[(y - 1) * riga + x - bpp] : 0;
      const pa = Math.abs(B - C), pb = Math.abs(A - C), pc = Math.abs(A + B - 2 * C);
      const s = [0, A, B, (A + B) >> 1, pa <= pb && pa <= pc ? A : pb <= pc ? B : C][f];
      o[y * riga + x] = g[y * (riga + 1) + 1 + x] + s;
    }
  }
  for (let i = 0; i < h.l * h.a; i++) {
    if (bpp === 4 && o[i * 4 + 3] !== 255) fuori('ci sono punti trasparenti: serve uno sfondo pieno');
    o.copy(rgb, i * 3, i * bpp, i * bpp + 3);
  }
  return { ...h, rgb };
}
// taglio mediano: si divide sempre la scatola con piu' errore, finche' i colori sono 256
function tavolozza(rgb) {
  const n = new Map();
  for (let i = 0; i < rgb.length; i += 3) { const k = rgb.readUIntBE(i, 3); n.set(k, (n.get(k) || 0) + 1); }
  const col = [...n].map(([k, q]) => ({ c: [k >> 16, (k >> 8) & 255, k & 255], q }));
  const misura = v => {
    const tot = v.reduce((s, x) => s + x.q, 0), m = [0, 1, 2].map(j => v.reduce((s, x) => s + x.c[j] * x.q, 0) / tot);
    const e = [0, 1, 2].map(j => v.reduce((s, x) => s + (x.c[j] - m[j]) ** 2 * x.q, 0));
    return { v, m, e, tot, max: Math.max(...e) };
  };
  let S = [misura(col)];
  while (S.length < 256) {
    const s = S.filter(x => x.v.length > 1).sort((a, b) => b.max - a.max)[0];
    if (!s) break;
    const j = s.e.indexOf(s.max), v = [...s.v].sort((a, b) => a.c[j] - b.c[j]);
    let i = 1; while (i < v.length - 1 && v[i].c[j] <= s.m[j]) i++;
    S = S.filter(x => x !== s).concat(misura(v.slice(0, i)), misura(v.slice(i)));
  }
  return { colori: S.map(s => s.m.map(Math.round)), quanti: n.size };
}
function converti(da, a, mis) {
  const im = leggi(fs.readFileSync(da));
  if (`${im.l}x${im.a}` !== mis) fuori(`misure ${im.l}x${im.a}, servono ${mis}`);
  const { colori, quanti } = tavolozza(im.rgb), memo = new Map(), righe = Buffer.alloc((im.l + 1) * im.a);
  let peggio = 0;
  for (let i = 0; i < im.l * im.a; i++) {
    const k = im.rgb.readUIntBE(i * 3, 3);
    if (!memo.has(k)) {
      const c = [k >> 16, (k >> 8) & 255, k & 255]; let m = 1e9, q = 0;
      colori.forEach((p, j) => { const e = (p[0] - c[0]) ** 2 + (p[1] - c[1]) ** 2 + (p[2] - c[2]) ** 2; if (e < m) { m = e; q = j; } });
      memo.set(k, q); peggio = Math.max(peggio, Math.sqrt(m));
    }
    righe[(im.l + 1) * ((i / im.l) | 0) + 1 + i % im.l] = memo.get(k);
  }
  const pz = (t, d) => { const x = Buffer.concat([Buffer.from(t, 'latin1'), d]), l = Buffer.alloc(4), c = Buffer.alloc(4); l.writeUInt32BE(d.length); c.writeUInt32BE(zlib.crc32(x)); return Buffer.concat([l, x, c]); };
  const h = Buffer.alloc(13); h.writeUInt32BE(im.l, 0); h.writeUInt32BE(im.a, 4); h[8] = 8; h[9] = 3;
  fs.writeFileSync(a, Buffer.concat([FIRMA, pz('IHDR', h), pz('PLTE', Buffer.from(colori.flat())), pz('IDAT', zlib.deflateSync(righe, { level: 9 })), pz('IEND', Buffer.alloc(0))]));
  console.log(`${a}: ${mis}, ${quanti} colori diventati ${colori.length}, differenza massima ${peggio.toFixed(1)} su 441`);
}
function controlla(f, mis) {
  const b = fs.readFileSync(f), h = testa(b), P = pezzi(b), no = [];
  if (`${h.l}x${h.a}` !== mis) no.push(`misure ${h.l}x${h.a}, servono ${mis}`);
  if (h.tipo !== 3 || h.bit !== 8) no.push(`tipo di colore ${h.tipo} a ${h.bit} bit, serve 3 (tavolozza) a 8 bit`);
  if (h.intreccio) no.push('interlacciato');
  if (P.some(x => x.t === 'tRNS')) no.push('trasparenza');
  if (no.length) fuori(`${f}: ${no.join('; ')}`);
  console.log(`${f}: va bene (${mis}, 8 bit con tavolozza, niente trasparenza)`);
}
const [, , cosa, ...r] = process.argv;
if (cosa === 'converti' && r.length === 3) { converti(...r); controlla(r[1], r[2]); }
else if (cosa === 'controlla' && r.length === 2) controlla(...r);
else fuori('uso: converti INGRESSO USCITA LxA | controlla FILE LxA');
