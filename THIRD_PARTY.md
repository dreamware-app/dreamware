# Componenti di terzi

Il codice di Dreamware è originale e distribuito con licenza AGPL-3.0-or-later (`LICENSE`), tranne quanto elencato qui.
Due file di dati presi da chiaki-ng (`rp_keys.c` e `psn_oauth.c`) sono AGPL-3.0-only: i programmi completi si distribuiscono
quindi con licenza AGPL-3.0.

Il protocollo Remote Play è stato capito leggendo chiaki-ng, pyremoteplay e VitaRPS5. Il codice è scritto da zero: di quei progetti ci
sono solo dati costanti e vettori di prova, elencati sotto.

Dreamware non è un prodotto di Sony e non è approvato da Sony. I nomi dei suoi prodotti servono solo a dire con cosa funziona.

## 1. Librerie dentro i programmi

Collegate in modo statico nei due programmi per PSVITA: **D** = Dreamware (DRMW00001), **A** = Dreamware Update (DRMW00002).
Sono quelle di VitaSDK 2026.08.1, il kit libero con cui si compila per PSVITA, tranne Mbed TLS: la compila `scripts/mbedtls.ps1`
dall'archivio ufficiale della 3.6.8 (SHA-256 controllata), perché VitaSDK ha la 3.6.5. Il testo di ogni licenza è nella cartella `licenses/`
dei due VPK, con il nome della colonna "Testo" (nel repository: `third_party/licenze/`).

| Libreria | Versione | Origine | Licenza | Testo | In | A cosa serve |
|---|---|---|---|---|---|---|
| Mbed TLS | 3.6.8, commit `82e69999f91126589a28b70dd75b69fbcabe2711` | https://github.com/Mbed-TLS/mbedtls | Apache-2.0 (scelta fra Apache-2.0 e GPL-2.0-or-later) | `LICENSE-Apache-2.0.txt` | D, A | Cifratura della sessione, TLS 1.2 e certificati, firma degli aggiornamenti |
| Opus | 1.6.1, commit `22244de5a79bd1d6d623c32e72bf1954b56235be` | https://opus-codec.org | BSD-3-Clause | `LICENSE-Opus.txt` | D | Audio della PS5 e voce del microfono |
| libvita2d | r188, commit `a8f15ab09d5233f0a4e4ad0e8f6ade0da888cbed` | https://github.com/xerpi/libvita2d | MIT, © 2015 Sergi Granell (xerpi) | `LICENSE-vita2d.txt` | D | Disegno dell'interfaccia con la GPU |
| FreeType | 2.15.0, commit `37515cf56ba3349656049edbed89ffc6f6466f2d` | https://freetype.org | FreeType License (FTL); i moduli BDF e PCF hanno una licenza loro, di tipo MIT | `LICENSE-FreeType.txt`, `LICENSE-FreeType-bdf.txt`, `LICENSE-FreeType-pcf.txt` | D, A | Caratteri dei titoli |
| libpng | 1.6.59, commit `cd952f49f95bb27154ae77dbb103032d95f6e580` | http://www.libpng.org/pub/png/libpng.html | PNG Reference Library License version 2 | `LICENSE-libpng.txt` | D | Collegata da libvita2d e FreeType |
| zlib | 1.4, commit `99623ef7097352da7993ba614161fd6a311e046e` | https://www.zlib.net | Zlib | `LICENSE-zlib.txt` | D | Collegata da libpng e FreeType |
| bzip2 (libbzip2) | 1.0.8 | https://sourceware.org/bzip2 | bzip2-1.0.6 (tipo BSD), © 1996-2019 Julian Seward | `LICENSE-bzip2.txt` | D | Collegata da FreeType |
| newlib (libc e libm) | 4.1.0 di VitaSDK, commit `64aa7aa33d4f380451a1f100d19589226cdad334` | https://github.com/vitasdk/newlib | Varie, quasi tutte di tipo BSD o MIT | `LICENSE-newlib.txt` | D, A | Libreria C |
| pthread-embedded | commit `11d2e5722d98c86f33c908fc47b2cf6e55205db5` | https://github.com/vitasdk/pthread-embedded | LGPL 2 o successive, © 1998 John E. Bossom, 1999-2005 Pthreads-win32 contributors, 2008 Jason Schmidlapp; la parte per PSVITA è MIT, © 2016 Davee | `LICENSE-LGPL-2.1.txt`, `LICENSE-pthread-embedded-vita.txt` | D, A | Thread per newlib e Mbed TLS |
| libgcc | GCC 15.2.0 | https://gcc.gnu.org | GPL-3.0-or-later con la GCC Runtime Library Exception 3.1 | `LICENSE-GCC-exception.txt` | D, A | Funzioni di supporto del compilatore; anche nel plugin `dwboot.suprx` |
| vita-headers (stub delle librerie di sistema) | commit `ebc8f4f7ac8313fe4f74ca95724116b224bad184` | https://github.com/vitasdk/vita-headers | MIT, © 2017 vitasdk | `LICENSE-vita-headers.txt` | D, A | Chiamate al sistema della PSVITA; anche nei plugin `dwps.skprx` e `dwboot.suprx` |
| taiHEN (solo stub) | 0.11 | https://github.com/yifanlu/taiHEN | MIT, © 2016 Yifan Lu | `LICENSE-taiHEN.txt` | D | Chiamate a taiHEN; anche nel plugin `dwps.skprx` |

Portions of this software are copyright © 2026 The FreeType Project (https://freetype.org). All rights reserved.

Modifiche ai sorgenti originali: piccoli adattamenti a PSVITA in Mbed TLS, quelli di VitaSDK (`mbedtls.patch`) portati sulla 3.6.8 in
`third_party/mbedtls/mbedtls-3.6.8-vita.patch`, più le due opzioni dei thread come nella ricetta di VitaSDK; una riga nei file di
compilazione di libpng (`libpng.patch`) e zlib (`zlib-no-pic.diff`). Stanno in https://github.com/vitasdk/packages, commit
`fcbd6ca574570fd22b5cd1fc25f02de6724eab09`, con le ricette di compilazione. FreeType, Opus, bzip2 e libvita2d sono compilati senza
modifiche. newlib e pthread-embedded sono versioni di VitaSDK: i sorgenti modificati sono quelli dei commit della tabella.

**Sorgenti.** I sorgenti di Dreamware sono nel repository, al tag della versione. Quelli delle librerie di questa tabella sono allegati
alla stessa Release, nel file `sorgenti-librerie-*.zip`.

## 2. Codice e font nel repository

| Componente | Dove | Licenza | Uso |
|---|---|---|---|
| OpenSSL, due routine in assembly: GHASH NEON (`ghash-armv4.pl`) e AES (`aes-armv4.pl`), tag `openssl-4.1.1`, commit `e6d19b7ea82019f3b12f1dc6c291e4d7bda36e39` | `third_party/openssl/`: generatori perl originali, assembly generato senza modifiche, `arm_arch.h` | Apache-2.0, © The OpenSSL Project Authors. Testo: `LICENSE-Apache-2.0.txt` | Solo nei programmi per PSVITA: cifratura e controllo dei pacchetti della partita (`core/src/gkcrypt.c`) |
| IBM Plex Sans, font variabile | `third_party/fonts/ibm-plex-sans/`, senza modifiche; nel VPK di Dreamware in `fonts/` | SIL Open Font License 1.1, © 2017 IBM Corp., nome riservato "Plex". Testo: `OFL-IBMPlexSans.txt` | Titoli dell'interfaccia |

## 3. Dati costanti

| Componente | Dove | Licenza e provenienza | Uso |
|---|---|---|---|
| Tabelle di chiavi costanti di Remote Play per **PS5** (sessione, registrazione, chiave HMAC, valore Client-Type) | `third_party/rp_keys/rp_keys.c` | AGPL-3.0-only. Dati da [chiaki-ng](https://github.com/chiaki-ng/chiaki-ng), `lib/src/rpcrypt.c` e `lib/src/regist.c`, commit `43728af2e639fecb8a7af1cd68c29820a40de973`, estratti in modo meccanico | Servono per parlare con la console. Nessun codice di chiaki-ng. Niente tabelle PS4 |
| Costanti dell'accesso PSN e del gioco fuori casa: server e percorsi, client id e segreto dell'app ufficiale, redirect URI, scope, intestazioni, nomi dei campi, formato dei messaggi di sessione | `third_party/psn_oauth/psn_oauth.c` | AGPL-3.0-only. Valori pubblici di Sony letti come dati da chiaki-ng (`gui/include/psnaccountid.h`, `gui/src/qmlbackend.cpp`, `gui/src/psntoken.cpp`, `lib/include/chiaki/remote/holepunch.h`, `lib/src/remote/holepunch.c`, stesso commit); gli stessi in [pyremoteplay](https://github.com/ktnrg45/pyremoteplay) (`oauth.py`, GPL-3.0) e in VitaRPS5 (AGPL-3.0) | Su PSVITA e su PC: accesso PSN, elenco delle console, canale push, risveglio della PS5 e collegamento via Internet. Client id e segreto identificano l'app ufficiale, non l'utente. Solo dati, nessun codice; Sony può cambiarli in qualsiasi momento |
| Certificati CA radice: DigiCert Global Root CA, DigiCert Global Root G3, COMODO RSA Certification Authority; intermedio COMODO RSA Domain Validation Secure Server CA | `third_party/ca-certs/psn-ca.pem`; nel VPK di Dreamware in `certs/` | Certificati pubblici delle CA (DigiCert, Sectigo/COMODO): le radici dal certificate store di Windows, l'intermedio dalla catena TLS di un server PSN, controllato su crt.sh. Impronte SHA-256 nel file | Controllo dei certificati dei server PSN (`core/src/https.c`) |
| Certificati CA radice: USERTrust ECC e USERTrust RSA Certification Authority, ISRG Root X1 e X2, Root YR (firmata da ISRG Root X1), Sectigo Public Server Authentication Root E46 e R46, DigiCert Global Root G2 e G3 | `third_party/ca-certs/ota-ca.pem`; nel VPK di Dreamware in `certs/` e compilati nel programma come riserva | Certificati pubblici delle CA (Sectigo/USERTrust, Internet Security Research Group, DigiCert), dall'elenco di Mozilla distribuito da MSYS2; Root YR dalla catena TLS del server dei file, controllata con ISRG Root X1. Impronte SHA-256 nel file | Controllo dei certificati dei server delle Release di GitHub per gli aggiornamenti (`core/src/scarico.c`) |
| Schermata di blocco di Sony: identificativo di SceShell 3.65, due punti da modificare e istruzione da scrivere | `plugins/dwboot/dwboot_blocco.h`; nel plugin `dwboot.suprx` | GPL-3.0-or-later, © 2018 TheFloW (`LICENSE-GPL-3.0.txt`). Dati da NoLockScreen di [VitaTweaks](https://github.com/TheOfficialFloW/VitaTweaks), `NoLockScreen/main.c`; uniti al codice AGPL-3.0 come permette la sezione 13 della GPL-3.0 | Toglie la schermata di blocco della PSVITA, se non c'è un codice di sblocco. Solo i valori, il codice attorno è di Dreamware |
| Intestazione di pacchetto `head.bin` (modello di 1072 byte) e calcolo dei suoi tre codici di controllo | `scripts/copia-update.js`; il file che ne esce è in `update/dreamware-update.vpk`, dentro il VPK di Dreamware | GPL-3.0-or-later, © 2015-2018 TheFloW (`LICENSE-GPL-3.0.txt`). Da [VitaShell](https://github.com/TheOfficialFloW/VitaShell), `resources/head.bin` e `package_installer.c` (`makeHeadBin`, `fpkg_hmac`), commit `dade3169e19a85b08975c5f5aa1fedaf8e07fb85`; uniti al codice AGPL-3.0 come permette la sezione 13 della GPL-3.0 | Senza, la PSVITA non installa Dreamware Update dalla copia che sta dentro Dreamware. Si prepara durante la compilazione. Da VitaShell viene anche l'ordine delle chiamate al sistema in `vita/client/installa_update.c`, riscritte da zero |

## 4. Vettori di prova

Non entrano nei programmi per PSVITA.

| Componente | Dove | Licenza e provenienza | Uso |
|---|---|---|---|
| Vettori ECDH, GKCrypt, GMAC e CONGESTION | `core/tests/vectors_chiaki.h` | AGPL-3.0-only. Dati da chiaki-ng, `test/gkcrypt.c` e `test/takion.c`, stesso commit, estratti in modo meccanico (`scripts/gen-test-vectors.js`) | Prova della cifratura di Dreamware |
| 11 casi FEC reali (su 64) | `core/tests/vectors_fec.h` | AGPL-3.0-only. Dati da chiaki-ng, `test/fec_test_cases.inl`, estratti in modo meccanico (`scripts/gen-fec-vectors.js`) | Prova del recupero dei pacchetti persi |
| Vettori RPCrypt (registrazione PS5) | `core/tests/test_crypto.c` | Dati da chiaki-ng, `test/rpcrypt.c`, AGPL-3.0-only | Prova della cifratura dell'abbinamento |
| Risposta STUN d'esempio IPv4 (192.0.2.1:32853) | `core/tests/test_stun.c` | RFC 5769, paragrafo 2.2 (IETF) | Prova della lettura dei messaggi STUN |

## 5. Programma per PC

`dwcli` usa Mbed TLS installato sul computer (pacchetto di MSYS2, Apache-2.0). Si distribuisce solo come codice sorgente.
