# Architettura e decisioni

Com'è fatto Dreamware e perché. Per compilarlo: [BUILD.md](BUILD.md) (in inglese).

**Parole che si trovano nei commenti del codice.** "Tappa N", "fase N" e "passo N" sono i pezzi in cui è stato fatto il lavoro, nell'ordine; "prova N" e le
sigle come T5 o G1 sono le prove fatte su una PSVITA vera. I documenti che alcuni commenti nominano (OSSERVAZIONI, DA_FARE, FIRMA, `piano_*.md`,
`proposta.md`, `research_notes/`) sono appunti di lavoro e non sono pubblicati: il commento basta da solo.

## Obiettivo

Client Remote Play della PS5 per PSVITA, in casa e fuori casa: **solo Wi-Fi**, ritardo minimo, immagine migliore possibile. Nessun'altra funzione.

## Decisioni

| # | Decisione | Perché |
|---|---|---|
| D1 | Si tiene il **kernel Sony** con i suoi driver (decoder H.264 hardware, Wi-Fi, schermo) | Il decoder video hardware non è documentato: un kernel nostro sarebbe più lento, non più veloce |
| D2 | Client **scritto da zero**, senza codice di chiaki-ng | Percorso dei dati pensato solo per la PSVITA |
| D3 | Licenza **AGPL-3.0**; le tabelle di chiavi costanti e i dati dell'accesso PSN vengono da chiaki-ng, in file separati e attribuiti (`THIRD_PARTY.md`) | Non si ricavano dal protocollo |
| D4 | Software di sistema **3.65 con HENkaku Enso** | Permette l'apertura di Dreamware all'accensione; il core non dipende da Enso |
| D5 | Protocollo in una **libreria C portabile** (`core/`), provata prima **sul PC** | Ogni prova dura secondi invece di minuti |
| D6 | Supportata **solo la PS5**, niente PS4 | Meno codice, meno tabelle, un solo percorso da provare |
| D7 | Stream **960x540 H.264**, non 720p o 1080p | È quasi 1:1 con lo schermo 960x544: niente ridimensionamento, decodifica più rapida. La qualità si alza con il **bitrate**, non con la risoluzione |
| D8 | **Solo Wi-Fi**, niente Ethernet USB | La console resta portatile. Per questo durante il gioco il risparmio energetico del Wi-Fi è spento |
| D9 | Crittografia con **Mbed TLS**; sulla PSVITA GHASH e AES dello stream in assembly di **OpenSSL** | Mai scrivere crittografia a mano. Le due routine in assembly hanno tolto circa due terzi del costo (misure più sotto) |
| D10 | Interfaccia fuori dal gioco disegnata dalla **GPU con vita2d**, testo con i nostri glifi | Misurato: il processore è limitato dalla banda della memoria (una copia dello schermo circa 8,5 ms); con la GPU 60 fps a circa 1,2 ms di processore. In gioco la GPU resta ferma |
| D11 | **Menu in gioco** composto dalla GPU **solo mentre è aperto**: il decoder smette di mostrare i frame e la GPU disegna l'ultimo, scurito, con il menu sopra | Durante il gioco il percorso resta decoder, poi schermo: zero ritardo aggiunto |
| D12 | Aggiornamenti con **due app**: Dreamware scarica e verifica, **Dreamware Update** installa | Un'app non può scrivere nella propria cartella mentre è aperta |
| D13 | Meglio un frame perso che un ritardo | Uno scatto dura un attimo, il ritardo resta |

## Dove sta cosa

| Cartella | Contenuto |
|---|---|
| `core/` | libreria portabile e i suoi test: protocollo, PSN, audio, aggiornamenti |
| `pc/` | `dwcli`, il programma per il PC: prova il protocollo senza PSVITA e prepara gli aggiornamenti |
| `vita/common` | moduli comuni delle app per PSVITA (libreria `dwvita`) |
| `vita/client` | **Dreamware** (`DRMW00001`): menu, elenco delle PS5, gioco, accesso PSN, pagina Aggiornamenti |
| `vita/aggiorna` | **Dreamware Update** (`DRMW00002`): installazione, ritorno alla versione di prima, menu di emergenza. Nel codice e nei registri si chiama "Dreamware Aggiornamento" |
| `vita/probe`, `vita/otaprova` | app e programma di prova, solo nella build di sviluppo |
| `plugins/dwps` | plugin kernel: porta a Dreamware il tasto PS |
| `plugins/dwboot` | plugin d'avvio: apre Dreamware all'accensione e, se un aggiornamento non parte, fa tornare la versione di prima. Toglie la schermata di blocco di Sony, se non c'è un codice di sblocco |
| `third_party/` | codice e dati di altri, ognuno con la sua licenza |
| `chiavi/` | chiavi pubbliche degli aggiornamenti |

### Il core (`core/include/dw/`)

```
common, log, net, thread     errori, righe di registro, socket e tempo, thread di servizio (PC e PSVITA)
discovery, regist, connect   ricerca e risveglio (UDP 9302), abbinamento con il PIN, connessione in casa
crypto, rpcrypt, gkcrypt     primitive di Mbed TLS, cifrario della sessione, chiavi e firma dello stream
http, session, ctrl          richieste alla PS5 (porta 9295), avvio della sessione, canale di controllo
proto, takion, stream        messaggi protobuf, trasporto Takion (UDP 9296), stream
fec, video, h264             recupero dei pacchetti persi, frame ricostruiti, lettura dell'SPS
audio, aplay                 frame Opus in ordine; coda, dissolvenze e deriva dell'audio di gioco
input                        stato del controller ed eventi verso la PS5
mic, voice                   pacchetti del microfono e pulizia della voce
https, ws, json              client HTTPS e WebSocket, lettore JSON
psn*, stun, rudp, qr         gioco fuori casa: accesso con il codice QR, sessione PSN, collegamento diretto
scarico, ota_*               aggiornamenti: scaricamento, manifesto firmato, installazione, cosa mostra la pagina
sigillo                      file con chiavi e accessi cifrati, legati alla PSVITA che li ha scritti (dalla 1.2)
atlas, toast, uitext, sysuri parti dell'interfaccia senza GPU, provate anche sul PC
logring                      registro in memoria
stats, ping, probe           misure e protocollo degli strumenti di sviluppo
```

### I moduli per PSVITA (`vita/common`)

```
stream_run          una sessione di gioco intera: connessione, decoder, audio, tasti
video_vita          decoder H.264 hardware, frame dritti sullo schermo
audio_vita          Opus e uscita audio, attorno a dw/aplay.h
mic_vita            microfono, solo quando è acceso
input_vita          tasti, levette e touch, gesti di Start e Select
wifi_vita           risparmio energetico del Wi-Fi spento durante il gioco
psn_vita, tls_vita  accesso PSN salvato e rinnovato, certificati e orologio
ota_*               stato, condizioni e file degli aggiornamenti, con l'elenco chiuso dei percorsi ammessi
ui_gpu, font_vita, gfx, uisound   interfaccia con la GPU, glifi, disegno dal processore, suoni
file_sicuro         scrittura di un file che regge un'interruzione di corrente
registro            righe di registro in memoria e file dell'ultima partita, in tutte le build
devlink             registro e comandi dal PC, solo nella build di sviluppo
```

## Build di sviluppo e build pubblica

`scripts/build-vita.ps1` fa la build di sviluppo, con `-Pubblica` quella da distribuire. Le distingue l'opzione di CMake `DW_SVILUPPO`; per il codice C
diventa `DW_STRUMENTI` (1 o 0), definita in `vita/CMakeLists.txt`.

- **Sviluppo:** accetta comandi dal PC senza password sulla porta TCP 9960 e si fida di una chiave di prova. Va tenuta sulla propria console.
- **Pubblica:** i file che sono solo strumenti (`devlink.c`, `otaprova.c`, `asynctest.c`, `diario_rete.c`, `prove.c`) non si compilano, il resto è dentro
  `#if`. Nessuna porta TCP in ascolto, nessuna chiave di prova. Alla fine lo script cerca le parole degli strumenti nei programmi e controlla l'elenco dei file
  nei due VPK: se trova qualcosa in più si ferma.
- **Registro della pubblica:** al livello INFO e "riservato": al posto dei nomi delle PS5 scrive "PS5" e mai un indirizzo intero (`dw_log_nome`,
  `dw_log_ip`).

Lo stesso commit dà gli stessi file, in qualunque cartella: la data compilata nei programmi è quella del commit.

## Regole per il ritardo (valgono per tutto il codice dello stream)

1. Nessuna allocazione durante lo streaming: buffer preparati prima.
2. Nessuna copia inutile: dal pacchetto UDP al decoder al massimo una.
3. Un thread per compito, fisso su un core.
4. Nessuna scrittura di registro bloccante nel percorso critico.
5. Ogni passaggio misurato in microsecondi: ricezione, frame completo, decodifica, schermo.
6. Sullo schermo va sempre il frame più recente: mai una coda, mai un ritmo fisso.

## Come gira lo stream sulla PSVITA

| Core | Thread | Cosa fa |
|---|---|---|
| 0 | principale | rete, verifica e decifratura dei pacchetti, ricostruzione dei frame, tasti, tutti gli invii |
| 1 | `dw_decode` | decoder e schermo |
| 2 | `dw_audio` | Opus e uscita audio, a blocchi da 4 ms |
| 2 | `dw_mic`, priorità più bassa | microfono, solo quando è acceso |

Fuori casa c'è in più un thread di servizio che tiene vivo il canale di PSN, così una richiesta HTTPS lenta non ferma lo stream.

- **Decoder.** Con le impostazioni normali trattiene circa 2 frame. Con la configurazione 2 (`sceVideodecSetConfig`, cercata mentre il programma gira) e la
  modalità low-delay 6 ogni frame inviato restituisce subito la sua immagine: 9,4 ms invece di 35,6.
- **Schermo.** Il decoder scrive direttamente nel framebuffer. L'immagine senza tearing aspetta l'aggiornamento dello schermo e costa circa 8 ms in media; si
  può spegnere.
- **Crittografia**, pacchetto da 1454 byte: 182 µs invece dei 574 di Mbed TLS, quindi un core regge circa 64 Mbit/s. I pacchetti di recupero di un frame già
  completo non si decifrano.
- **Rete.** Il buffer del socket si allarga al massimo accettato dal sistema: evita perdite quando un frame grande arriva tutto insieme.
- **Audio.** Il thread di rete accoda, quello audio preleva. Un frame arrivato dopo che il suo posto è stato coperto si scarta: meglio un buco coperto che un
  ritardo che resta. Il dispositivo legge il buffer mentre lo suona, quindi i buffer sono due.

## Aggiornamenti

1. Dreamware scarica `manifest.txt` e `manifest.sig` dall'ultima versione pubblicata, verifica la firma (ECDSA P-256, due chiavi compilate nel programma) e che
   la versione sia più nuova di quella installata.
2. Scarica solo i file cambiati, ognuno controllato con la sua impronta SHA-256.
3. Si chiude e apre Dreamware Update, che ricontrolla tutto, mette da parte i file di prima e installa quelli nuovi. Un giornale su file fa riprendere il
   lavoro se manca la corrente.
4. La versione nuova si conferma da sola quando funziona. Dopo due avvii senza conferma, o se continua a chiudersi (lo vede `dwboot`), torna quella di prima.

Versione, serie e formato dei dati si cambiano solo nel `CMakeLists.txt` principale. I plugin hanno un numero loro e un'impronta in `plugins/impronte.txt`.
