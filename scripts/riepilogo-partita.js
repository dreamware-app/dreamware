#!/usr/bin/env node
// SPDX-License-Identifier: AGPL-3.0-or-later
// Dreamware - riepilogo dell'ultima partita (per le prove in casa e fuori casa).
//
// Scarica ux0:data/dreamware/ultima_partita.log dalla Vita via FTP (vitacompanion, porta
// 1337, con curl) oppure legge un file gia' scaricato, e stampa: percorso e tempi della
// connessione, perdite per secondo, obiettivo della PS5 (CONNECTIONQUALITY), andata e
// ritorno, pause della ricezione, frame persi per causa, audio e riepiloghi di fine partita.
// Audio di gioco (dal 2026-12-10): righe "stats: audio modo M: ..." una al secondo, divise per
// modo (comando di prova audiomodo 0|1), con l'eta' al prelievo; --confronta ALTRO.log mette
// accanto l'audio di due registri (es. stessa scena con audiomodo 0 e con audiomodo 1).
// Il registro non contiene segreti (niente token, codici o ID account).
//
// Uso:
//   node scripts/riepilogo-partita.js                  (PSVITA: vita_ip di locale.txt, vedi locale.esempio.txt)
//   node scripts/riepilogo-partita.js --ip 192.168.1.50
//   node scripts/riepilogo-partita.js --file ultima_partita.log
//   node scripts/riepilogo-partita.js --salva copia.log   (tiene anche il file scaricato)
//   node scripts/riepilogo-partita.js --secondi            (stampa anche tutte le righe "stats")
//   node scripts/riepilogo-partita.js --file modo1.log --confronta modo0.log   (audio a confronto)
'use strict';

const fs = require('fs');
const os = require('os');
const path = require('path');
const { execFileSync } = require('child_process');
const { trovaVitaIp } = require('./locale.js');

function args() {
	const a = { ip: '', file: '', salva: '', secondi: false, confronta: '' };
	const v = process.argv.slice(2);
	for (let i = 0; i < v.length; i++) {
		if (v[i] === '--ip') a.ip = v[++i];
		else if (v[i] === '--file') a.file = v[++i];
		else if (v[i] === '--salva') a.salva = v[++i];
		else if (v[i] === '--secondi') a.secondi = true;
		else if (v[i] === '--confronta') a.confronta = v[++i];
		else if (v[i] === '--help' || v[i] === '-h') {
			console.log('uso: node scripts/riepilogo-partita.js [--ip IP] [--file FILE] [--salva FILE] [--secondi] [--confronta ALTRO.log]');
			process.exit(0);
		} else {
			console.error('argomento sconosciuto: ' + v[i]);
			process.exit(2);
		}
	}
	// prima di scaricare: un nome sbagliato non deve far perdere il download
	for (const [opt, f] of [['--file', a.file], ['--confronta', a.confronta]]) {
		if (f && !fs.existsSync(f)) {
			console.error('file non trovato (' + opt + '): ' + f);
			process.exit(2);
		}
	}
	return a;
}

function download(ip, dest) {
	const url = 'ftp://' + ip + ':1337/ux0:/data/dreamware/ultima_partita.log';
	const curl = process.platform === 'win32' ? 'curl.exe' : 'curl';
	try {
		execFileSync(curl, ['-sS', '-m', '30', '-o', dest, url], { stdio: ['ignore', 'ignore', 'pipe'] });
	} catch (e) {
		console.error('Download non riuscito da ' + ip + ' (la Vita e\' accesa, con vitacompanion e sulla stessa rete?)');
		if (e.stderr) console.error(String(e.stderr).trim());
		process.exit(1);
	}
}

// --- piccole statistiche
function pct(sorted, p) {
	if (!sorted.length) return 0;
	return sorted[Math.min(sorted.length - 1, Math.floor((sorted.length - 1) * p / 100))];
}
function num(s) { return parseFloat(String(s).replace(',', '.')); }
function f1(x) { return (Math.round(x * 10) / 10).toString().replace('.', ','); }
function mmss(t) {
	const s = Math.floor(t);
	return Math.floor(s / 60) + ':' + String(s % 60).padStart(2, '0');
}

// --- audio di gioco
const AUDIO_KEYS = [
	['underrun', 'underrun (coda vuota, PLC)'],
	['plcVero', 'passaggi PLC -> vero'],
	['plcSil', 'passaggi PLC -> silenzio (> 100 ms)'],
	['stale', 'gia\' mascherati scartati (stale)'],
	['tardi', 'tenuti in ritardo (modo 1: ritardo cronico)'],
	['dietro', 'tolti per non restare dietro al modo 0'],
	['deriva', 'scarti per deriva'],
	['rafMasch', 'raffica: gia\' mascherati tolti'],
	['rafOrario', 'raffica: in orario tolti'],
	['secchi', 'scarti secchi dopo audio vero'],
	['dissolvenze', 'scarti con dissolvenza'],
	['gradini', 'gradini (salti a un confine)'],
	['xrun', 'xrun (dispositivo a secco)'],
];

function parseAudio(lines) {
	const reT = /^\[\s*(\d+)\.(\d+) ([EWIDV])\] (.*)$/;
	// "dietro" c'e' dalla rifinitura del 2026-12-10: nei registri di prima manca (0)
	const reA = /^stats: audio modo (\d): underrun \+(\d+), stale \+(\d+), raffica \+(\d+)\/\+(\d+), deriva \+(\d+), tenuti tardi \+(\d+), (?:dietro \+(\d+), )?dissolvenze \+(\d+), secchi \+(\d+), PLC->vero \+(\d+), PLC->silenzio \+(\d+), gradini \+(\d+), xrun \+(\d+), et\S+ (?:([\d,]+)\/([\d,]+)\/([\d,]+) ms|-)/;
	const reP = /^stats: \d+ fps, .*pause>=50ms (\d+)/;
	const out = { secs: [], modes: [], summary: [], t0: null };
	let lastPause = null, newPauses = 0;
	for (const l of lines) {
		const m = reT.exec(l);
		if (!m) continue;
		const t = parseInt(m[1], 10) + parseInt(m[2], 10) / 1000;
		const msg = m[4];
		let s;
		if ((s = reP.exec(msg))) {
			if (out.t0 === null) out.t0 = t;
			const p = +s[1];
			newPauses = lastPause === null ? 0 : Math.max(0, p - lastPause);
			lastPause = p;
			continue;
		}
		if ((s = reA.exec(msg))) {
			const r = { t, mode: +s[1], pauses: newPauses };
			['underrun', 'stale', 'rafMasch', 'rafOrario', 'deriva', 'tardi', 'dietro', 'dissolvenze', 'secchi', 'plcVero', 'plcSil', 'gradini', 'xrun']
				.forEach((k, i) => { r[k] = s[2 + i] !== undefined ? +s[2 + i] : 0; });
			r.age = s[15] !== undefined ? [num(s[15]), num(s[16]), num(s[17])] : null;
			newPauses = 0; // le pause del secondo vanno con la prima riga audio dopo
			out.secs.push(r);
			continue;
		}
		if ((s = /^audio: pronto, .*; modo (\d)/.exec(msg))) out.modes.push({ t, mode: +s[1], what: 'inizio partita' });
		else if ((s = /^audio: modo (\d) /.exec(msg))) out.modes.push({ t, mode: +s[1], what: 'comando audiomodo' });
		if (msg.startsWith('riepilogo: audio')) out.summary.push(msg);
	}
	return out;
}

function median(v) {
	const x = v.slice().sort((p, q) => p - q);
	return x.length ? pct(x, 50) : 0;
}

// gruppi per modo: somme, secondi, eta' al prelievo dei secondi, underrun nei secondi con pause
function audioGroups(au) {
	const g = new Map();
	for (const r of au.secs) {
		if (!g.has(r.mode)) g.set(r.mode, { mode: r.mode, n: 0, sum: {}, min: [], med: [], p90: [], pauseSecs: 0, underrunPause: 0 });
		const x = g.get(r.mode);
		x.n++;
		for (const [k] of AUDIO_KEYS) x.sum[k] = (x.sum[k] || 0) + r[k];
		if (r.age) { x.min.push(r.age[0]); x.med.push(r.age[1]); x.p90.push(r.age[2]); }
		if (r.pauses > 0) { x.pauseSecs++; x.underrunPause += r.underrun; }
	}
	return [...g.values()].sort((p, q) => p.mode - q.mode);
}

// colonne affiancate: per minuto ed eta' al prelievo (dei valori al secondo)
function printAudioTable(cols) {
	const w = 16;
	const pad = (x) => String(x).padStart(w);
	console.log('  ' + 'al minuto, salvo dove detto'.padEnd(44) + cols.map((c) => pad(c.label)).join(''));
	console.log('  ' + 'secondi'.padEnd(44) + cols.map((c) => pad(c.g.n)).join(''));
	for (const [k, label] of AUDIO_KEYS)
		console.log('  ' + label.padEnd(44) + cols.map((c) => pad(f1(c.g.n ? c.g.sum[k] * 60 / c.g.n : 0))).join(''));
	const age = (c, f) => (c.g.med.length ? f1(f(c.g)) + ' ms' : '-');
	console.log('  ' + 'eta\' al prelievo: minimo dei secondi'.padEnd(44) + cols.map((c) => pad(age(c, (g) => Math.min(...g.min)))).join(''));
	console.log('  ' + 'eta\' al prelievo: mediana (dei secondi)'.padEnd(44) + cols.map((c) => pad(age(c, (g) => median(g.med)))).join(''));
	console.log('  ' + 'eta\' al prelievo: p90 (mediana dei sec.)'.padEnd(44) + cols.map((c) => pad(age(c, (g) => median(g.p90)))).join(''));
	console.log('  ' + 'eta\' al prelievo: p90 peggiore'.padEnd(44) + cols.map((c) => pad(age(c, (g) => Math.max(...g.p90)))).join(''));
	console.log('  ' + 'underrun nei secondi con pause >= 50 ms'.padEnd(44) +
		cols.map((c) => pad(c.g.sum.underrun ? Math.round(100 * c.g.underrunPause / c.g.sum.underrun) + '%' : '-')).join(''));
}

function printAudio(au, rel) {
	console.log('');
	console.log('-- Audio di gioco (PSVITA, righe "stats: audio" al secondo)');
	for (const e of au.modes) console.log('  ' + rel(e.t) + 'modo ' + e.mode + ' (' + e.what + ')');
	if (!au.secs.length) {
		console.log('  nessuna riga "stats: audio" (versione di Dreamware precedente al 2026-12-10?)');
		return;
	}
	const groups = audioGroups(au);
	printAudioTable(groups.map((g) => ({ label: 'modo ' + g.mode, g })));
	console.log('  (modo 0 = come prima, 1 = niente frame tenuti dopo le pause, mai dietro al modo 0, dissolvenze,');
	console.log('   silenzi morbidi; eta\' al prelievo = adesso - arrivo dei frame suonati: piu\' bassa = audio meno in');
	console.log('   ritardo; xrun deve restare 0)');
	printAudioTrend(au);
}

// Partite lunghe in un modo solo: primo e ultimo tratto a confronto (il registro tiene inizio e
// fine). Se col passare dei minuti underrun e PLC->vero crescono, il margine si sta consumando.
function printAudioTrend(au) {
	for (const mode of [...new Set(au.secs.map((r) => r.mode))].sort()) {
		const v = au.secs.filter((r) => r.mode === mode);
		if (v.length < 120 || v[v.length - 1].t - v[0].t < 600) continue;
		const n = Math.min(300, Math.floor(v.length / 2));
		const part = (w) => {
			const s = (k) => w.reduce((x, r) => x + r[k], 0) * 60 / w.length;
			const med = w.filter((r) => r.age).map((r) => r.age[1]);
			return { u: s('underrun'), p: s('plcVero'), a: med.length ? median(med) : null, from: w[0].t, to: w[w.length - 1].t };
		};
		const a = part(v.slice(0, n)), b = part(v.slice(v.length - n));
		const t0 = v[0].t;
		const when = (x) => mmss(x.from - t0) + '-' + mmss(x.to - t0);
		const age = (x) => (x.a === null ? '-' : f1(x.a) + ' ms');
		console.log('  modo ' + mode + ', inizio (' + when(a) + ') contro fine (' + when(b) + '), al minuto: underrun ' + f1(a.u) +
			' -> ' + f1(b.u) + ', PLC->vero ' + f1(a.p) + ' -> ' + f1(b.p) + ', eta\' mediana ' + age(a) + ' -> ' + age(b));
	}
}

function main() {
	const a = args();
	let file = a.file;
	let tmp = '';
	if (!file) {
		tmp = path.join(os.tmpdir(), 'dreamware_ultima_partita_' + process.pid + '.log');
		download(trovaVitaIp(a.ip), tmp);
		file = tmp;
	}
	const text = fs.readFileSync(file, 'utf8');
	if (a.salva) fs.writeFileSync(a.salva, text, 'utf8');
	if (tmp) fs.unlinkSync(tmp);
	const lines = text.split(/\r?\n/);

	const re = {
		time: /^\[\s*(\d+)\.(\d+) ([EWIDV])\] (.*)$/,
		stats: /stats: (\d+) fps, (\d+) kbit\/s, persi (\d+) \(\+(\d+)\), Wi-Fi (-?\d+)% (-?\d+) dBm, rete a\/r (\d+),(\d) ms, pause>=50ms (\d+)(?:; unit\S* perse (\d+)\/(\d+), FEC (\d+), tardi (\d+), a\/r (\d+),(\d)-(\d+),(\d) ms, coda (\d+) KB)?(?:; PS5 obiettivo (\d+) kbit\/s, perdita (\d+)\/(\d+) \((-?[\d,]+)%\), rtt (-?[\d,]+))?/,
		lost: /video: frame (\d+) perso \(([^)]+)\): k (\d+), m (\d+), arrivate (\d+) di (\d+), mancanti (\d+) \(unit\S* (\d+)-(\d+), (\d+) gruppi\)/,
		skipped: /video: frame (\d+)\.\.(\d+) mai arrivati/,
	};
	const ev = []; // eventi da mostrare in ordine
	const sec = [];
	const losses = [];
	const skipped = [];
	const summaries = [];
	const menu = [];
	let t0 = null;
	let lastPause = null;
	let rcvKB = 0, rcvDefKB = 0; // buffer di ricezione impostato e di serie (KB)
	let mtu = 0, mtuTest = false, viaPsn = false, dgramMax = 0; // MTU chiesto (prova "mtu N"), datagramma piu' grande
	for (const l of lines) {
		const m = re.time.exec(l);
		if (!m) continue;
		const t = parseInt(m[1], 10) + parseInt(m[2], 10) / 1000;
		const msg = m[4];
		let s;
		if ((s = /^stream: buffer di ricezione (\d+) KB \(chiesti \d+ KB, di serie (\d+) KB/.exec(msg))) {
			rcvKB = +s[1]; rcvDefKB = +s[2];
		}
		if ((s = /^stream: (via PSN, )?chiedo .*, MTU (\d+)( \(prova mtu\))?/.exec(msg))) {
			viaPsn = !!s[1]; mtu = +s[2]; mtuTest = !!s[3];
			dgramMax = 0; // partita nuova: il datagramma piu' grande e' quello del suo riepilogo, non di quella prima
		}
		if ((s = /^riepilogo: rete: .*datagramma pi\S* grande (\d+) byte/.exec(msg))) dgramMax = +s[1];
		if ((s = re.stats.exec(msg))) {
			if (t0 === null) t0 = t;
			const r = {
				t, fps: +s[1], kbps: +s[2], lostTot: +s[3], lost: +s[4], wifi: +s[5], dbm: +s[6],
				rtt: num(s[7] + '.' + s[8]), pauses: +s[9],
			};
			if (s[10] !== undefined) {
				r.ulost = +s[10]; r.units = +s[11]; r.fec = +s[12]; r.late = +s[13];
				r.rttMin = num(s[14] + '.' + s[15]); r.rttMax = num(s[16] + '.' + s[17]); r.queueKB = +s[18];
			}
			if (s[19] !== undefined) {
				r.target = +s[19]; r.psLoss = +s[20]; r.psUnits = +s[21]; r.psPct = num(s[22]); r.psRtt = num(s[23]);
			}
			r.newPauses = lastPause === null ? 0 : Math.max(0, r.pauses - lastPause);
			lastPause = r.pauses;
			sec.push(r);
			continue;
		}
		if ((s = re.lost.exec(msg))) {
			losses.push({ t, frame: +s[1], cause: s[2], k: +s[3], m: +s[4], got: +s[5], total: +s[6], miss: +s[7],
				first: +s[8], last: +s[9], groups: +s[10] });
			continue;
		}
		if ((s = re.skipped.exec(msg))) {
			skipped.push({ t, n: ((+s[2] - +s[1] + 65536) % 65536) + 1 });
			continue;
		}
		if (msg.startsWith('riepilogo: ') || msg.startsWith('gioco: fine') || msg.startsWith('gioco: video:') ||
			msg.startsWith('gioco: Wi-Fi:') || msg.startsWith('gioco: rete:') || msg.startsWith('rete: pool') ||
			msg.startsWith('batteria: ') && msg.includes('consumo medio')) {
			summaries.push(msg);
			continue;
		}
		if (msg.startsWith('menu: aperto') || msg.startsWith('menu: chiuso')) {
			menu.push({ t, msg });
			continue;
		}
		if (/^gioco: (connessione a|.*messa a riposo da Dreamware|.*non trovata in casa|.*trovata in casa adesso|.*non risponde in casa|.*mai risposto alla sveglia|primo fotogramma|riposo di)/.test(msg) ||
			/^connessione: /.test(msg) || /^stream: (buffer di ricezione|chiedo|via PSN, chiedo|console in riposo)/.test(msg) ||
			/candidato scelto/.test(msg) || /^psn: primo fotogramma/.test(msg) || /^gioco: via Internet non riuscita/.test(msg) ||
			/^stream: interrotto/.test(msg) || /^stream: la console chiude/.test(msg) || /^stream: coda nel socket oltre/.test(msg)) {
			ev.push({ t, msg });
		}
	}

	const rel = (t) => (t0 === null ? '' : '+' + mmss(Math.max(0, t - t0)) + ' ');
	console.log('=== Dreamware: riepilogo dell\'ultima partita ===');
	console.log('');
	console.log('-- Connessione');
	if (!ev.length) console.log('  (nessuna riga di connessione: registro vuoto o di un\'altra versione?)');
	for (const e of ev) console.log('  [' + e.t.toFixed(1).replace('.', ',') + ' s] ' + e.msg);
	if (mtu) {
		// percorso sempre scritto: nel piano della prova due partite forzate hanno MTU diversi e percorsi diversi
		console.log('  MTU chiesto alla PS5: ' + mtu + (mtuTest ? ' (prova mtu, ' : ' (di serie, ') + (viaPsn ? 'via PSN' : 'in casa') + ')' +
			(dgramMax ? ', datagramma piu\' grande ricevuto ' + dgramMax + ' byte (MTU ' +
				(dgramMax <= mtu ? '- ' + (mtu - dgramMax) : '+ ' + (dgramMax - mtu)) + ')' : ''));
	}

	if (!sec.length) {
		console.log('');
		console.log('Nessuna riga "stats": la partita non e\' partita (vedi le righe qui sopra).');
		for (const s of summaries) console.log('  ' + s);
		return;
	}

	// --- per secondo
	const n = sec.length;
	const lostSecs = sec.filter((r) => r.lost > 0);
	const totLost = sec.reduce((x, r) => x + r.lost, 0);
	const kb = sec.map((r) => r.kbps).sort((x, y) => x - y);
	console.log('');
	console.log('-- Secondi di gioco: ' + n + ' (' + mmss(n) + ')');
	console.log('  frame persi: ' + totLost + ' in ' + lostSecs.length + ' secondi (' + f1(100 * lostSecs.length / n) + '% dei secondi), ' +
		f1(totLost * 60 / n) + ' al minuto');
	console.log('  dati: media ' + f1(kb.reduce((x, y) => x + y, 0) / n / 1000) + ' Mbit/s, mediana ' + f1(pct(kb, 50) / 1000) +
		', p90 ' + f1(pct(kb, 90) / 1000) + ', massimo ' + f1(kb[n - 1] / 1000) + ' Mbit/s');
	// perdite per fascia di bitrate
	const bands = [[0, 3000], [3000, 6000], [6000, 10000], [10000, 14000], [14000, 1e9]];
	const bandTxt = [];
	for (const [lo, hi] of bands) {
		const inb = sec.filter((r) => r.kbps >= lo && r.kbps < hi);
		if (!inb.length) continue;
		const wl = inb.filter((r) => r.lost > 0).length;
		bandTxt.push((lo / 1000) + '-' + (hi >= 1e9 ? 'oltre' : hi / 1000) + ' Mbit/s: ' + inb.length + ' s, con perdite ' + wl);
	}
	console.log('  perdite per fascia di dati: ' + bandTxt.join('; '));
	const worst = lostSecs.slice().sort((x, y) => y.lost - x.lost || y.kbps - x.kbps).slice(0, 10);
	if (worst.length) {
		console.log('  secondi peggiori (frame persi, dati, Wi-Fi, a/r):');
		for (const r of worst)
			console.log('    ' + rel(r.t) + r.lost + ' persi, ' + f1(r.kbps / 1000) + ' Mbit/s, ' + r.wifi + '% ' + r.dbm + ' dBm, a/r ' +
				f1(r.rtt) + ' ms' + (r.ulost !== undefined ? ', unita\' perse ' + r.ulost + '/' + r.units + ', FEC ' + r.fec : ''));
	}
	const withUnits = sec.filter((r) => r.ulost !== undefined);
	if (withUnits.length) {
		const ul = withUnits.reduce((x, r) => x + r.ulost, 0), ut = withUnits.reduce((x, r) => x + r.units, 0);
		const fec = withUnits.reduce((x, r) => x + r.fec, 0), late = withUnits.reduce((x, r) => x + r.late, 0);
		const q = withUnits.map((r) => r.queueKB).sort((x, y) => x - y);
		console.log('  unita\' video perse (grezze, anche quelle riparate): ' + ul + ' su ' + ut + ' (' + f1(ut ? 100 * ul / ut : 0) +
			'%); frame riparati dalla FEC ' + fec + '; pacchetti arrivati tardi ' + late);
		console.log('  coda nel socket (letta di fila, per secondo): mediana ' + pct(q, 50) + ' KB, p90 ' + pct(q, 90) +
			' KB, massimo ' + q[q.length - 1] + ' KB');
		if (rcvDefKB && rcvKB > rcvDefKB) {
			// oltre il buffer di serie per secondi di fila: il thread dello stream resta indietro e con il
			// buffer grande la coda diventa ritardo (da decidere: tetto piu' basso o margine contro le perdite)
			let over = 0, run = 0, runMax = 0;
			for (const r of withUnits) {
				if (r.queueKB > rcvDefKB) { over++; run++; runMax = Math.max(runMax, run); } else run = 0;
			}
			console.log('  secondi con la coda oltre i ' + rcvDefKB + ' KB di serie (buffer ' + rcvKB + ' KB): ' + over +
				', di fila al massimo ' + runMax + (runMax >= 2 ? '  <-- il thread resta indietro: e\' ritardo' : ''));
		}
	}

	// --- andata e ritorno
	const rt = sec.map((r) => r.rtt).filter((x) => x > 0).sort((x, y) => x - y);
	const rmax = withUnits.map((r) => r.rttMax).filter((x) => x > 0).sort((x, y) => x - y);
	console.log('');
	console.log('-- Andata e ritorno (Vita -> PS5 -> Vita, DATA confermati)');
	if (rt.length)
		console.log('  ultimo del secondo: mediana ' + f1(pct(rt, 50)) + ' ms, p90 ' + f1(pct(rt, 90)) + ' ms, massimo ' + f1(rt[rt.length - 1]) + ' ms');
	if (rmax.length)
		console.log('  massimo del secondo: mediana ' + f1(pct(rmax, 50)) + ' ms, p90 ' + f1(pct(rmax, 90)) + ' ms, il peggiore ' +
			f1(rmax[rmax.length - 1]) + ' ms');

	// --- PS5
	const wt = sec.filter((r) => r.target !== undefined);
	console.log('');
	console.log('-- PS5 (CONNECTIONQUALITY, circa una volta al secondo)');
	if (!wt.length) {
		console.log('  nessun valore (versione di Dreamware senza la lettura di CONNECTIONQUALITY?)');
	} else {
		const tg = wt.map((r) => r.target).sort((x, y) => x - y);
		console.log('  obiettivo del codificatore: minimo ' + tg[0] + ', mediana ' + pct(tg, 50) + ', massimo ' + tg[tg.length - 1] + ' kbit/s');
		const changes = [];
		let prev = null;
		for (const r of wt) {
			if (r.target !== prev) changes.push(rel(r.t) + r.target);
			prev = r.target;
		}
		if (changes.length > 1) {
			console.log('  cambi dell\'obiettivo (' + (changes.length - 1) + '): ' + changes.slice(0, 40).join(' -> ') +
				(changes.length > 40 ? ' ...' : ''));
		} else {
			console.log('  obiettivo fermo per tutta la partita: la PS5 non ha abbassato il bitrate');
		}
		const pl = wt.reduce((x, r) => x + r.psLoss, 0), pu = wt.reduce((x, r) => x + r.psUnits, 0);
		const pp = wt.map((r) => r.psPct).sort((x, y) => x - y);
		console.log('  perdite che la PS5 ha ricevuto da noi: ' + pl + ' unita\' su ' + pu + ' (' + f1(pu ? 100 * pl / pu : 0) +
			'%); percentuale del secondo peggiore ' + f1(pp[pp.length - 1]) + '%');
		// l'obiettivo dopo i secondi con perdite: scende? di quanto e quanto in fretta risale?
		const drops = [];
		for (let i = 1; i < wt.length; i++)
			if (wt[i].target < wt[i - 1].target) drops.push(rel(wt[i].t).trim() + ' ' + wt[i - 1].target + '->' + wt[i].target +
				' (perdita prima ' + f1(wt[i - 1].psPct) + '%)');
		if (drops.length) console.log('  discese dell\'obiettivo: ' + drops.slice(0, 15).join('; ') + (drops.length > 15 ? ' ...' : ''));
	}

	// --- pause
	const ps = sec.filter((r) => r.newPauses > 0);
	console.log('');
	console.log('-- Pause della ricezione (>= 50 ms senza pacchetti)');
	console.log('  ' + (sec[n - 1].pauses) + ' in tutto; secondi con pause nuove: ' + ps.length +
		(ps.length ? ' (' + ps.slice(0, 15).map((r) => rel(r.t).trim() + (r.newPauses > 1 ? 'x' + r.newPauses : '')).join(', ') +
			(ps.length > 15 ? ', ...' : '') + ')' : ''));
	const lowSig = sec.filter((r) => r.dbm < -70 && r.dbm > -128).length;
	const dbm = sec.map((r) => r.dbm).filter((x) => x < 0 && x > -128).sort((x, y) => x - y);
	if (dbm.length)
		console.log('  segnale Wi-Fi: mediana ' + pct(dbm, 50) + ' dBm, il peggiore ' + dbm[0] + ' dBm; secondi sotto -70 dBm: ' + lowSig);
	if (menu.length)
		console.log('  segnaposto (menu Start+Select): ' + menu.map((e) => rel(e.t).trim() + ' ' + e.msg.replace('menu: ', '')).join(', '));

	// --- frame persi
	console.log('');
	console.log('-- Frame persi uno per uno');
	if (!losses.length && !skipped.length) {
		console.log('  nessuno (o registro senza le righe di livello D)');
	} else {
		const byCause = {};
		for (const x of losses) byCause[x.cause] = (byCause[x.cause] || 0) + 1;
		const skippedN = skipped.reduce((x, s) => x + s.n, 0);
		const parts = Object.keys(byCause).map((k) => k + ' ' + byCause[k]);
		if (skippedN) parts.push('mai arrivati ' + skippedN);
		console.log('  per causa: ' + parts.join(', '));
		const fecShort = losses.filter((x) => x.got < x.k).length;
		const tail = losses.filter((x) => x.miss > 0 && x.last === x.total - 1 && x.groups === 1).length;
		const single = losses.filter((x) => x.miss === 1).length;
		const multi = losses.filter((x) => x.groups > 1).length;
		console.log('  arrivate meno di k (la FEC non poteva bastare): ' + fecShort + ' su ' + losses.length);
		console.log('  schema delle mancanti: una sola ' + single + ', di fila fino all\'ultima (raffica in coda) ' + tail +
			', in piu\' gruppi (sparse) ' + multi);
		const gaps = [];
		const all = losses.map((x) => x.t).concat(skipped.map((x) => x.t)).sort((x, y) => x - y);
		for (let i = 1; i < all.length; i++) gaps.push(all[i] - all[i - 1]);
		gaps.sort((x, y) => x - y);
		if (gaps.length) console.log('  tempo fra due perdite: mediana ' + f1(pct(gaps, 50)) + ' s, minimo ' + f1(gaps[0]) + ' s');
		for (const x of losses.slice(0, 12))
			console.log('    ' + rel(x.t) + 'frame ' + x.frame + ': ' + x.cause + ', k ' + x.k + ' m ' + x.m + ', arrivate ' + x.got + '/' +
				x.total + ', mancanti ' + x.miss + ' (' + x.first + '-' + x.last + ', ' + x.groups + ' gruppi)');
		if (losses.length > 12) console.log('    ... altre ' + (losses.length - 12));
	}

	// --- audio di gioco
	const audio = parseAudio(lines);
	printAudio(audio, rel);

	// --- fine partita
	console.log('');
	console.log('-- Fine partita');
	for (const s of summaries) console.log('  ' + s);

	if (a.confronta) {
		const other = parseAudio(fs.readFileSync(a.confronta, 'utf8').split(/\r?\n/));
		const name = (p) => path.basename(p);
		console.log('');
		console.log('-- Confronto audio: ' + (a.file ? name(a.file) : 'ultima partita') + ' contro ' + name(a.confronta));
		const cols = [];
		for (const g of audioGroups(audio)) cols.push({ label: 'A modo ' + g.mode, g });
		for (const g of audioGroups(other)) cols.push({ label: 'B modo ' + g.mode, g });
		if (!cols.length) console.log('  nessuna riga "stats: audio" nei due registri');
		else {
			console.log('  A = ' + (a.file ? name(a.file) : 'ultima partita') + ', B = ' + name(a.confronta));
			printAudioTable(cols);
			for (const sm of other.summary) console.log('  B: ' + sm);
		}
	}

	if (a.secondi) {
		console.log('');
		console.log('-- Tutti i secondi');
		for (const r of sec)
			console.log('  ' + rel(r.t) + r.fps + ' fps ' + f1(r.kbps / 1000) + ' Mbit/s persi +' + r.lost +
				(r.ulost !== undefined ? ' unita\' ' + r.ulost + '/' + r.units + ' FEC ' + r.fec + ' coda ' + r.queueKB + ' KB' : '') +
				' a/r ' + f1(r.rtt) + (r.target !== undefined ? ' obiettivo ' + r.target : '') + ' ' + r.dbm + ' dBm');
	}
}

main();
