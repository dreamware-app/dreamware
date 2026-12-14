// SPDX-License-Identifier: AGPL-3.0-or-later
// La copia di Dreamware Update che viaggia dentro dreamware.vpk (update/): Dreamware la installa da sola se Dreamware Update
// manca (vita/client/installa_update.h). La fa scripts/build-vita.ps1 a ogni build, da dwaggiorna.vpk gia' composto.
// Uso:  node scripts/copia-update.js FILE.vpk CARTELLA TITLEID
// Scrive in CARTELLA:
//  dreamware-update.vpk  gli stessi file di FILE.vpk piu' sce_sys/package/head.bin, senza compressione (la comprime gia' il VPK
//                        di Dreamware) e con una data fissa. E' un VPK intero: si installa anche a mano con VitaShell;
//  dreamware-update.txt  i suoi byte e il suo SHA-256: Dreamware li controlla prima di usarlo.
// head.bin: senza, il sistema della PSVITA non installa una cartella. E' l'intestazione di un pacchetto finto, con dentro il
// CONTENT_ID dell'app e tre codici di controllo. Il modello e il calcolo vengono da VitaShell (GPL-3.0, THIRD_PARTY.md):
// resources/head.bin, e makeHeadBin e fpkg_hmac di package_installer.c.
const fs = require('fs'), path = require('path'), zlib = require('zlib'), crypto = require('crypto');
const fuori = m => { console.error('ERRORE: copia-update: ' + m); process.exit(1); };

// resources/head.bin di VitaShell, com'e'
const MODELLO = Buffer.from([
  '7f504b4700000001000002800000000b000001900000000300000000000190000000000000000a900000000000000310',
  '000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000',
  'a689943819f2dd058794b0b67fc93076dc2f22f22540c6df94cbb778f8a254958ce6fd74810cf79d47b286603c2e00bb',
  'a2075951e795a4ed835035bc6563fe708bab0c49739da3c91f7448227093fce940ca7497baf1de1caa67b74178d71568',
  '7f65787400000001000000400000018000000100000004100000000000000de000000000c00000020000042000000000',
  '00000000000000000000000000000000ffffffffffffffffffffffffffffffff0aa2cb218b37062d3e05fa1172728885',
  'c97b0399a0709cf8cf9d4101d6179fd3577967f9b6f8563dcafca198e2c7cfd62e1bd61bbe6fc192bee0b3c2e5655a45',
  'd988b4975e16313da23e16aed4b7d536e3ac808f18fead1a8520ceeeda5db7954634cc495209f6eba50ae57cb57faf6f',
  '4c068ce4d85a03af924e955bbce0c2acff12953192ad06e8172cb1dc36a4c39be23e2bec6553eb588449090bf4c6b402',
  '70f36458751400f86888467e5cbcbe8b5face0e4a6f577ddd9e5af05f05dae227fb4d11c7fcc3e9855b969d2d2105545',
  '4b3c9570b7c3dbfe23afcd27a2d3ac8c1109bff6b2016209c1dafda747a948f4462606f2764dfe6f3f10b01c1ade738b',
  '14733c39b6c61ba16599b833acb816b4e6a5ec020b5b7023eb241af78cda5596dd4b1c85834901b239bc313be8f15a49',
  'cccf0f855f5479e8318d571bb1c29387e2e656cf9251fc4994cdb5041b0447f7b4d2673154f0ad3ad4258cede99b12fc',
  '471cfc6e81298b39abbbf035008788870000000100000004000000020000000200000004000000150000000300000004',
  '0000000e0000000400000008000000000001900000000005000000041967010000000008000000080000000000000000',
  '000000090000000800000000002400000000000d0000002800000000000000b01a920704610c9d14558e1774b644d25c',
  '93f3c1580f91222ffdb442aa64fc8ad00000000f00000048000005900000032000000000000000000000000001010101',
  '00000000000000000000000000000000be9a07261a91d63593cd59f4132334055bc4f5c331f3f9f17edb7f530f1a0a79',
  '000000100000003800000a3000000060c2000000000000010000000000000000c32aa0f73a41847cb866437bcacd685e',
  '44abd985c96bad33a9bc88c675c5239e0000001100000028017200000000000000000000000000000000000000000000',
  '000000000000000000000000000000007afef57930af76e046fc75df084eb8453d4fcbf43d9bfa5f61996ade9c2e1a9c',
  '1915101d71e6c05a843d20e8ae1e1c7194eebc734d2c46bf3cf35b303ac31820ffffffffffffffffffffffffffffffff',
  'ffffffffffffffffffffffffffffffff'
].join(''), 'hex');
if (MODELLO.length !== 1072) fuori('modello di head.bin rovinato');

// ---------- lo zip di partenza

function leggiZip(b) {
  const f = b.lastIndexOf(Buffer.from('PK\x05\x06', 'latin1'));
  if (f < 0) fuori('non e\' uno zip');
  const voci = new Map();
  for (let i = b.readUInt16LE(f + 10), p = b.readUInt32LE(f + 16); i > 0; i--) {
    if (b.readUInt32LE(p) !== 0x02014b50) fuori('elenco dello zip rovinato');
    const modo = b.readUInt16LE(p + 10), crc = b.readUInt32LE(p + 16), corto = b.readUInt32LE(p + 20), da = b.readUInt32LE(p + 42);
    const ln = b.readUInt16LE(p + 28), nome = b.toString('latin1', p + 46, p + 46 + ln);
    const inizio = da + 30 + b.readUInt16LE(da + 26) + b.readUInt16LE(da + 28), pezzo = b.subarray(inizio, inizio + corto);
    if (modo !== 0 && modo !== 8) fuori(nome + ': compressione ' + modo);
    const dati = modo === 8 ? zlib.inflateRawSync(pezzo) : pezzo;
    if (zlib.crc32(dati) !== crc) fuori(nome + ': CRC sbagliato');
    // gli stessi limiti di vpk_prossima e nome_ok (installa_update.c)
    if (nome.length >= 64 || !/^[A-Za-z0-9_-][A-Za-z0-9._-]*(\/[A-Za-z0-9_-][A-Za-z0-9._-]*)*$/.test(nome)) fuori('nome non previsto: ' + nome);
    if (voci.has(nome)) fuori('nome doppio: ' + nome);
    voci.set(nome, dati);
    p += 46 + ln + b.readUInt16LE(p + 30) + b.readUInt16LE(p + 32);
  }
  return voci;
}

// Un testo del param.sfo, '' se non c'e'
function testoSfo(b, chiave) {
  if (b.readUInt32LE(0) !== 0x46535000) fuori('param.sfo non riconosciuto');
  const nomi = b.readUInt32LE(8), valori = b.readUInt32LE(12);
  const testo = p => b.toString('latin1', p, b.indexOf(0, p));
  for (let i = 0, p = 20; i < b.readUInt32LE(16); i++, p += 16)
    if (testo(nomi + b.readUInt16LE(p)) === chiave) return testo(valori + b.readUInt32LE(p + 12));
  return '';
}

// ---------- head.bin

// Il codice di controllo dei pacchetti finti: due volte SHA-1, con i byte rimescolati
function controllo(b) {
  const sha1 = x => crypto.createHash('sha1').update(x).digest();
  const s = sha1(b), m = Buffer.alloc(64);
  s.copy(m, 0, 4, 12);
  s.copy(m, 8, 4, 12);
  s.copy(m, 16, 12, 16);
  m[20] = s[16];
  m[21] = s[1];
  m[22] = s[2];
  m[23] = s[3];
  m.copy(m, 24, 16, 24);
  return sha1(m).subarray(0, 16);
}

function headBin(titolo, contenuto) {
  const h = Buffer.from(MODELLO), id = contenuto || `EP9000-${titolo}_00-0000000000000000`;
  if (id.length !== 36) fuori('CONTENT_ID non previsto: ' + id);
  h.fill(0, 0x30, 0x60);
  h.write(id, 0x30, 'latin1');
  const be = p => h.readUInt32BE(p);
  controllo(h.subarray(0, be(0xd0))).copy(h, be(0xd0));                            // intestazione
  controllo(h.subarray(be(0x08), be(0x08) + be(0x10) - 64)).copy(h, be(0xd4));     // informazioni
  controllo(h.subarray(0, be(0xe8))).copy(h, be(0xe8));                            // tutto
  return h;
}

// ---------- lo zip della copia

function scriviZip(voci) {
  const corpo = [], elenco = [];
  let pos = 0;
  for (const [nome, dati] of voci) {
    const n = Buffer.from(nome, 'latin1'), t = Buffer.alloc(30), c = Buffer.alloc(46);
    t.writeUInt32LE(0x04034b50, 0);
    t.writeUInt16LE(20, 4);       // versione dello zip
    t.writeUInt16LE(0x0021, 12);  // 1 gennaio 1980: la copia dipende solo dai suoi file
    t.writeUInt32LE(zlib.crc32(dati), 14);
    t.writeUInt32LE(dati.length, 18);
    t.writeUInt32LE(dati.length, 22);
    t.writeUInt16LE(n.length, 26);
    c.writeUInt32LE(0x02014b50, 0);
    c.writeUInt16LE(20, 4);
    t.copy(c, 6, 4, 30);          // gli stessi campi, da "versione" in poi
    c.writeUInt32LE(pos, 42);
    corpo.push(t, n, dati);
    elenco.push(c, n);
    pos += t.length + n.length + dati.length;
  }
  const e = Buffer.concat(elenco), f = Buffer.alloc(22);
  f.writeUInt32LE(0x06054b50, 0);
  f.writeUInt16LE(voci.size, 8);
  f.writeUInt16LE(voci.size, 10);
  f.writeUInt32LE(e.length, 12);
  f.writeUInt32LE(pos, 16);
  return Buffer.concat([...corpo, e, f]);
}

const [, , ingresso, cartella, titolo] = process.argv;
if (!titolo) fuori('uso: node copia-update.js FILE.vpk CARTELLA TITLEID');
const voci = leggiZip(fs.readFileSync(ingresso));
for (const n of ['eboot.bin', 'versione.txt', 'sce_sys/param.sfo']) if (!voci.has(n)) fuori('nel VPK manca ' + n);
const sfo = voci.get('sce_sys/param.sfo');
if (testoSfo(sfo, 'TITLE_ID') !== titolo) fuori(`nel VPK c'e' ${testoSfo(sfo, 'TITLE_ID')}, non ${titolo}`);
if (voci.has('sce_sys/package/head.bin')) fuori('nel VPK c\'e\' gia\' head.bin');
voci.set('sce_sys/package/head.bin', headBin(titolo, testoSfo(sfo, 'CONTENT_ID')));
const zip = scriviZip(voci), sha = crypto.createHash('sha256').update(zip).digest('hex');
if (zip.length > 4 * 1024 * 1024) fuori('la copia supera 4 MB (VPK_MAX in installa_update.c)');
fs.mkdirSync(cartella, { recursive: true });
fs.writeFileSync(path.join(cartella, 'dreamware-update.vpk'), zip);
fs.writeFileSync(path.join(cartella, 'dreamware-update.txt'), `formato=1\nbyte=${zip.length}\nsha256=${sha}\n`);
console.log(`Copia di ${titolo} per dreamware.vpk: ${voci.size} file, ${zip.length} byte, SHA-256 ${sha.slice(0, 16)}`);
