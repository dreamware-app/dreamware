// SPDX-License-Identifier: AGPL-3.0-or-later
// Valori di questo PC che non stanno nei sorgenti: locale.txt nella cartella del progetto, una riga chiave=valore
// (locale.esempio.txt). Come scripts/locale.ps1, per gli script in JavaScript.
'use strict';
const fs = require('fs');
const path = require('path');

// Il valore di una chiave; '' se manca il file, la riga o il valore
function leggiLocale(chiave) {
	let testo;
	try {
		testo = fs.readFileSync(path.join(__dirname, '..', 'locale.txt'), 'utf8');
	} catch (e) {
		return '';
	}
	for (const riga of testo.replace(/^\uFEFF/, '').split(/\r?\n/)) {
		const i = riga.indexOf('=');
		if (i > 0 && riga.slice(0, i).trim() === chiave) return riga.slice(i + 1).trim();
	}
	return '';
}

// L'indirizzo della PSVITA: quello scritto sulla riga di comando, poi vita_ip di locale.txt, se no ci si ferma
function trovaVitaIp(scritto) {
	const ip = scritto || leggiLocale('vita_ip');
	if (!ip) {
		console.error('Manca l\'indirizzo della PSVITA: --ip INDIRIZZO, oppure vita_ip=INDIRIZZO in locale.txt (si copia da locale.esempio.txt)');
		process.exit(2);
	}
	return ip;
}

module.exports = { leggiLocale, trovaVitaIp };
