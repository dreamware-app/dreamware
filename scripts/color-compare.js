// SPDX-License-Identifier: AGPL-3.0-or-later
// Dreamware — prova dei colori del decoder della Vita.
//
// Scarica dalla Vita (FTP di vitacompanion) la registrazione snap.h264 e le
// immagini di "cscscan" (csc<N>.rgba e yuv.nv12), poi confronta ogni immagine
// RGBA della Vita con quattro conversioni di riferimento dello stesso frame:
// BT.709 o BT.601, gamma limitata (16-235) o piena. I riferimenti si calcolano
// in due modi: con ffmpeg dalla registrazione e con le formule esatte dallo
// YUV prodotto dalla Vita stessa (così le differenze di decodifica e di
// interpolazione della crominanza non contano).
//
// Uso: node scripts/color-compare.js [--ip INDIRIZZO] [--frame 60] [--max-csc 7] [--dir logs/colors] [--no-download]
//   senza --ip: l'indirizzo vita_ip di locale.txt (locale.esempio.txt)
'use strict';
const fs = require('fs');
const path = require('path');
const { spawnSync } = require('child_process');
const { trovaVitaIp } = require('./locale.js');

const args = process.argv.slice(2);
function opt(name, def) {
	const i = args.indexOf(name);
	return i >= 0 && i + 1 < args.length ? args[i + 1] : def;
}
const FRAME = parseInt(opt('--frame', '60'), 10);
const MAX_CSC = parseInt(opt('--max-csc', '7'), 10);
const DIR = path.resolve(opt('--dir', 'logs/colors'));
const DOWNLOAD = !args.includes('--no-download');
const IP = DOWNLOAD ? trovaVitaIp(opt('--ip', '')) : '';
const W = 960, H = 540, PITCH = 960, HC = 544; // la Vita usa 960x544, la PS5 ritaglia 4 righe

fs.mkdirSync(DIR, { recursive: true });

function run(cmd, a) {
	const r = spawnSync(cmd, a, { encoding: 'buffer', maxBuffer: 64 * 1024 * 1024 });
	if (r.status !== 0)
		throw new Error(`${cmd} ${a.join(' ')} fallito: ${r.stderr ? r.stderr.toString() : r.error}`);
	return r.stdout;
}

const files = ['snap.h264', 'yuv.nv12'];
for (let c = 0; c <= MAX_CSC; c++) files.push(`csc${c}.rgba`);
if (DOWNLOAD) {
	for (const f of files) {
		const r = spawnSync('curl.exe', ['-s', '-o', path.join(DIR, f), `ftp://${IP}:1337/ux0:/data/dreamware/${f}`]);
		console.log(`${r.status === 0 ? 'scaricato ' : 'MANCANTE  '} ${f}`);
	}
}

// --- riferimenti con ffmpeg (decodifica sul PC) ---
function ffmpegRef(matrix, range) {
	const vf = `select=eq(n\\,${FRAME}),scale=in_color_matrix=${matrix}:in_range=${range}:flags=accurate_rnd+full_chroma_int+bitexact,format=rgba`;
	return run('ffmpeg', ['-v', 'error', '-i', path.join(DIR, 'snap.h264'), '-vf', vf, '-frames:v', '1', '-f', 'rawvideo', '-']);
}
function ffmpegNv12() {
	const vf = `select=eq(n\\,${FRAME}),format=nv12`;
	return run('ffmpeg', ['-v', 'error', '-i', path.join(DIR, 'snap.h264'), '-vf', vf, '-frames:v', '1', '-f', 'rawvideo', '-']);
}

// --- riferimenti con le formule, dallo YUV della Vita ---
const MATRIX = { bt709: [0.2126, 0.0722], bt601: [0.299, 0.114] };
function formulaRef(nv12, matrix, range) {
	const [kr, kb] = MATRIX[matrix];
	const kg = 1 - kr - kb;
	const out = Buffer.alloc(W * H * 4);
	for (let y = 0; y < H; y++)
		for (let x = 0; x < W; x++) {
			const Y = nv12[y * PITCH + x];
			const ci = PITCH * HC + (y >> 1) * PITCH + (x & ~1);
			const U = nv12[ci], V = nv12[ci + 1];
			let yy, u, v;
			if (range === 'tv') {
				yy = (Y - 16) / 219;
				u = (U - 128) / 224;
				v = (V - 128) / 224;
			} else {
				yy = Y / 255;
				u = (U - 128) / 255;
				v = (V - 128) / 255;
			}
			const r = yy + 2 * (1 - kr) * v;
			const b = yy + 2 * (1 - kb) * u;
			const g = (yy - kr * r - kb * b) / kg;
			const o = (y * W + x) * 4;
			out[o] = clamp(r);
			out[o + 1] = clamp(g);
			out[o + 2] = clamp(b);
			out[o + 3] = 255;
		}
	return out;
}
function clamp(v) {
	return Math.max(0, Math.min(255, Math.round(v * 255)));
}

// immagine della Vita (pitch 960, 544 righe) -> 960x540 compatta
function vitaRgba(buf) {
	const out = Buffer.alloc(W * H * 4);
	for (let y = 0; y < H; y++) buf.copy(out, y * W * 4, y * PITCH * 4, y * PITCH * 4 + W * 4);
	return out;
}

const luma = (b, o) => 0.2126 * b[o] + 0.7152 * b[o + 1] + 0.0722 * b[o + 2];
function compare(a, ref) {
	let err = 0, n = W * H;
	let darkA = 0, darkR = 0, darkN = 0;
	let sx = 0, sy = 0, sxx = 0, sxy = 0;
	for (let i = 0; i < n; i++) {
		const o = i * 4;
		err += Math.abs(a[o] - ref[o]) + Math.abs(a[o + 1] - ref[o + 1]) + Math.abs(a[o + 2] - ref[o + 2]);
		const la = luma(a, o), lr = luma(ref, o);
		if (lr < 48) {
			darkA += la;
			darkR += lr;
			darkN++;
		}
		sx += lr;
		sy += la;
		sxx += lr * lr;
		sxy += lr * la;
	}
	const slope = (n * sxy - sx * sy) / (n * sxx - sx * sx);
	const icpt = (sy - slope * sx) / n;
	return {
		mae: err / (3 * n),
		dark: darkN ? [darkA / darkN, darkR / darkN, (100 * darkN) / n] : null,
		slope,
		icpt,
	};
}

const variants = [
	['709 lim', 'bt709', 'tv'],
	['709 full', 'bt709', 'pc'],
	['601 lim', 'bt601', 'tv'],
	['601 full', 'bt601', 'pc'],
];
const refs = {};
let nv12 = null;
try {
	nv12 = fs.readFileSync(path.join(DIR, 'yuv.nv12'));
} catch (e) {
	console.log('yuv.nv12 mancante: niente riferimenti con le formule');
}
for (const [name, m, r] of variants) {
	try {
		refs['ff ' + name] = ffmpegRef(m, r);
	} catch (e) {
		console.log('ffmpeg:', e.message.split('\n')[0]);
	}
	if (nv12) refs['yuv ' + name] = formulaRef(nv12, m, r);
}

// decodifica identica? confronto dei piani YUV della Vita e di ffmpeg
if (nv12) {
	try {
		const f = ffmpegNv12();
		let dy = 0, my = 0, du = 0, mu = 0;
		for (let y = 0; y < H; y++)
			for (let x = 0; x < W; x++) {
				const d = Math.abs(nv12[y * PITCH + x] - f[y * W + x]);
				dy += d;
				my = Math.max(my, d);
			}
		for (let y = 0; y < H / 2; y++)
			for (let x = 0; x < W; x++) {
				const d = Math.abs(nv12[PITCH * HC + y * PITCH + x] - f[W * H + y * W + x]);
				du += d;
				mu = Math.max(mu, d);
			}
		console.log(
			`\nDecodifica (NV12 della Vita contro ffmpeg, frame ${FRAME}): luminanza differenza media ${(dy / (W * H)).toFixed(3)} (max ${my}), crominanza ${(du / ((W * H) / 2)).toFixed(3)} (max ${mu})`
		);
	} catch (e) {
		console.log('confronto NV12:', e.message.split('\n')[0]);
	}
}

const names = Object.keys(refs);
console.log(`\nErrore medio per canale (0-255) di ogni immagine RGBA della Vita contro i riferimenti:`);
console.log('csc  ' + names.map((n) => n.padStart(13)).join(''));
const ref709 = refs['yuv 709 lim'] || refs['ff 709 lim'];
for (let c = 0; c <= MAX_CSC; c++) {
	let buf;
	try {
		buf = fs.readFileSync(path.join(DIR, `csc${c}.rgba`));
	} catch (e) {
		console.log(`${String(c).padStart(3)}  (manca)`);
		continue;
	}
	if (buf.length < PITCH * HC * 4) {
		console.log(`${String(c).padStart(3)}  (file corto: ${buf.length} byte)`);
		continue;
	}
	const a = vitaRgba(buf);
	const row = names.map((n) => compare(a, refs[n]).mae.toFixed(2).padStart(13)).join('');
	const k = ref709 ? compare(a, ref709) : null;
	const extra = k && k.dark
		? `   scuri (ref<48, ${k.dark[2].toFixed(1)}% dei pixel): Vita ${k.dark[0].toFixed(1)} contro ${k.dark[1].toFixed(1)}; retta Vita = ${k.slope.toFixed(3)} x ref ${k.icpt >= 0 ? '+' : '-'} ${Math.abs(k.icpt).toFixed(1)}`
		: '';
	console.log(`${String(c).padStart(3)}  ${row}${extra}`);
}
console.log(`\nIl riferimento giusto per la PS5 è "709 lim" (SPS: BT.709, video_full_range_flag 0).`);
