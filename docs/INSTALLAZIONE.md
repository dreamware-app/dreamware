[Read in English](INSTALL.md) · [Torna al README](../README.it.md)

# Installazione e ripristino

Questa guida parte da una PSVITA mai modificata e arriva alla prima partita. Più sotto c'è cosa fare se qualcosa va male:
[Ripristino: cosa vedi, cosa fai](#ripristino-cosa-vedi-cosa-fai).

| Parte | Cosa fai | Quanto ci vuole |
|---|---|---|
| [A](#a-preparare-la-psvita) | Prepari la PSVITA, una volta sola | circa 45 minuti |
| [B](#b-solo-se-usi-una-microsd) | Solo se usi una microSD (non la scheda di memoria Sony) | circa 15 minuti, più la copia |
| [C](#c-installare-dreamware) | Installi Dreamware | meno di 10 minuti |
| [D](#d-attivare-lapertura-automatica) | Attivi l'apertura automatica: due pressioni di X | circa 2 minuti |
| [E](#e-collegare-la-ps5) | Colleghi la PS5 e giochi | circa 10 minuti |
| [F](#f-reinstallare-cancellare-i-dati-togliere-tutto) | Reinstalli, cancelli i tuoi dati o togli tutto | quando serve |

**Hai già il software 3.65 con HENkaku Enso?** Fai il passo [A7](#a7-controlla-il-risultato) e vai alla parte C. Ti serve anche
VitaShell: se non ce l'hai, fai prima il passo [A9](#a9-installa-vitashell).

## Prima di cominciare

Leggi queste righe anche se hai fretta: evitano i guai seri.

- **È una modifica della console.** La parte A cambia il software della PSVITA in modo permanente. Un errore grave può renderla
  inutilizzabile. Lo fai a tuo rischio, e non c'è nessuna garanzia.
- **Dopo la parte A non aggiornare mai il software di sistema della PSVITA.** L'aggiornamento toglie la modifica e Dreamware non parte più.
- **Tieni il caricatore collegato** per tutta la parte A. La PSVITA non deve spegnersi né andare in standby.
- **Non togliere e non cambiare i plugin che installa VitaDeploy** (i plugin sono piccole aggiunte che partono all'accensione). A Dreamware non
  danno fastidio, e alcuni servono alla memoria.
- **Dreamware è stato provato sulla Fat (PCH-1000) e sulla Slim (PCH-2000).** La PS TV non è stata provata.
- **Su una PSVITA giapponese il tasto di conferma può essere O invece di X.** Se X annulla o torna indietro, nei menu della PSVITA, in VitaDeploy e
  in VitaShell scambia i due tasti: dove la guida dice X premi O, e dove dice O premi X. Nei menu di Dreamware si conferma sempre con X.

Ti servono anche:

- un PC sulla stessa rete Wi-Fi della PSVITA, per copiare un file;
- un telefono, per entrare nel tuo account PSN;
- una rete Wi-Fi a 2,4 GHz con sicurezza WPA2: la PSVITA non vede le reti a 5 GHz;
- circa 15 MB liberi sulla PSVITA per installare, e circa 100 MB liberi per gli aggiornamenti.

## A. Preparare la PSVITA

Questa parte segue [vita.hacks.guide](https://vita.hacks.guide), una guida curata da altri. Qui trovi i passi nell'ordine giusto.
**Se le due guide dicono cose diverse, vale vita.hacks.guide:** è aggiornata più spesso.

### A1. Guarda il modello e il software

1. Accendi la PSVITA. Apri **Impostazioni > Sistema > Informazioni sul sistema**.
2. Leggi la versione del software di sistema.
3. Guarda il modello sull'etichetta dietro: PCH-1000 è la Fat, PCH-2000 è la Slim (le ultime cifre possono cambiare).

Cosa fare adesso:

| Software | Vai al passo |
|---|---|
| 3.65 con HENkaku Enso già installato | [A7](#a7-controlla-il-risultato) |
| 3.74 | [A2](#a2-metti-al-sicuro-i-tuoi-dati), poi salta A3 |
| 3.65 o 3.68 senza modifiche | [A2](#a2-metti-al-sicuro-i-tuoi-dati), poi salta A3 |
| un'altra versione sotto la 3.74 | [A2](#a2-metti-al-sicuro-i-tuoi-dati), poi A3 |

### A2. Metti al sicuro i tuoi dati

1. Copia altrove i salvataggi e le foto a cui tieni.
2. Se la PSVITA era di un'altra persona, ripristinala prima di cominciare: segui
   [Restoring System](https://vita.hacks.guide/restoring-system). **Cancella tutto quello che c'è sulla console.**

### A3. Porta il software alla 3.74

Solo se il passo A1 ti ha mandato qui. **È l'unico momento in cui si aggiorna il software di sistema: dopo, mai più.**

1. Collega la PSVITA al Wi-Fi.
2. Apri **Impostazioni > Aggiornamento del sistema** e scegli l'aggiornamento con il Wi-Fi.
3. Controlla che la versione proposta sia la **3.74**. Se è un'altra, fermati e leggi
   [Updating Firmware](https://vita.hacks.guide/updating-firmware-%283.74%29).
4. Aspetta la fine. In **Informazioni sul sistema** ora c'è scritto 3.74.

### A4. Controlla la memoria

- **Slim:** ha già 1 GB di memoria interna. Non devi fare niente.
- **Fat con una scheda di memoria Sony:** non devi fare niente.
- **Fat senza scheda:** prima crea la memoria interna con
  [Creating an internal memory card](https://vita.hacks.guide/creating-an-internal-memory-card), poi torna qui.
- **Vuoi usare una microSD:** per ora lasciala fuori. La monti nella parte B.

**Decidi adesso quale memoria usare.** Se metti una scheda Sony in una Slim dopo aver installato Dreamware, la memoria interna non si vede più: Dreamware e
i suoi dati spariscono finché non togli la scheda.

### A5. Sblocca la PSVITA con HENlo

La pagina completa è [Using HENlo](https://vita.hacks.guide/using-henlo).

1. Collega il caricatore.
2. In **Impostazioni > Impostazioni di risparmio energetico** metti lo standby automatico sul tempo più lungo.
3. Apri il browser della PSVITA e vai a `http://jailbreak.psp2.dev`.
4. Premi **Unlock my Vita**, poi **Unlock**. Compare una schermata con il titolo "henlo-bootstrap".
5. Premi X su **Install henkaku** e aspetta che finisca.
6. Premi X su **Install VitaDeploy** e aspetta che finisca.
7. Premi X su **Exit**. Fra le bolle (le icone tonde della schermata principale) ora c'è VitaDeploy.
8. Apri **Impostazioni > HENkaku Settings** e metti la spunta su **Enable Unsafe Homebrew**.

**Se va male:** se la pagina dà errore, riavvia la PSVITA, aspetta cinque minuti e riprova. Altri rimedi sono in
[Troubleshooting](https://vita.hacks.guide/troubleshooting). Se riavvii prima del passo A6, devi rifare A5: fino ad allora lo sblocco non
resta.

### A6. Passa alla 3.65 con Enso

La pagina completa è [Installing Enso](https://vita.hacks.guide/installing-enso). **È il passo delicato.** Non mettere la PSVITA in standby
e non staccare il caricatore.

1. Apri **VitaDeploy**.
2. Scegli **Install a different OS**.
3. Scegli **Quick 3.65 install**. Scarica quello che serve e apre l'installatore.
4. Leggi la riga **Factory firmware**. Deve essere 3.65 o più bassa. Se è più alta compare un errore e non cambia niente: su quella PSVITA
   Dreamware non si può usare.
5. Premi X.
6. Leggi l'avviso e aspetta 20 secondi.
7. Premi X di nuovo. Per rinunciare premi R.
8. Aspetta. La PSVITA si riavvia da sola.
9. **Se chiede di spostare i dati della memoria interna sulla scheda, rispondi No.** Se rispondi Sì, la scheda viene cancellata.

**Se va male:** se lo schermo resta nero perché la PSVITA è andata in standby, tieni premuto il tasto di accensione finché si spegne. Poi
riaccendi e ripeti questo passo.

### A7. Controlla il risultato

1. Apri **Impostazioni > Sistema > Informazioni sul sistema**: la versione deve essere **3.65**.
2. Apri **Impostazioni > HENkaku Settings** e controlla la spunta su **Enable Unsafe Homebrew**. Se manca, mettila.

### A8. Ferma gli aggiornamenti di sistema

1. Apri **Impostazioni > Sistema > Impostazioni di avvio automatico**.
2. Togli la spunta da **Scarica il file di aggiornamento del software di sistema**.
3. Se un giorno la PSVITA ti propone un aggiornamento del software di sistema, rispondi sempre di no.

### A9. Installa VitaShell

VitaShell è un programma per copiare, aprire e cancellare i file.

1. Apri **VitaDeploy** e scegli **App downloader**.
2. Scegli **VitaShell**.
3. Premi **Download the selected apps** in cima alla lista e aspetta.
4. Esci con il tasto PS. Fra le bolle ora c'è VitaShell.

### A10. Sistema Wi-Fi e ora

Dopo il passaggio alla 3.65 il Wi-Fi può cadere spesso. Questi passi lo evitano.

1. Apri **Impostazioni > Rete > Impostazioni Wi-Fi** e cancella la rete salvata.
2. Collegati di nuovo alla rete con la password.
3. Apri **Impostazioni > Impostazioni di risparmio energetico** e controlla la spunta su **Usa Wi-Fi in modalità risparmio energetico**. Se
   manca, mettila.
4. Apri **Impostazioni > Data e ora** e controlla che data e ora siano giuste. Con l'ora sbagliata l'account PSN e gli aggiornamenti non
   funzionano.

## B. Solo se usi una microSD

La microSD è la piccola scheda che si usa anche nei telefoni: sulla PSVITA funziona solo con un adattatore, chiamato SD2Vita, che va nello slot dei giochi.
**Non è la scheda di memoria Sony fatta per la PSVITA,** che ha un suo slot e non ha bisogno di adattatori.

Con la memoria interna o una scheda Sony salta questa parte. **È la scelta più tranquilla.**

### B1. Prepara la microSD

La guida completa è [YAMT](https://vita.hacks.guide/yamt). Salta la sua sezione II: YAMT c'è già dopo il passo A6.

1. Spegni la PSVITA. Metti la microSD nell'adattatore SD2Vita e l'adattatore nello slot dei giochi. Riaccendi.
2. Fai la sezione I di quella guida. **Prima di formattare controlla che Target sia SD2Vita:** con un'altra scelta cancelli la memoria sbagliata.
   Filesystem deve essere **TexFAT**.
3. Fai la sezione III: copia tutto da `ux0:` a `uma0:`.
4. Fai la sezione IV: la microSD diventa `ux0:`.
5. Riaccendi. VitaShell deve essere ancora fra le bolle.

## C. Installare Dreamware

### C1. Scarica il file

Sul PC clicca il nome, il download parte subito: [dreamware.vpk](https://github.com/dreamware-app/dreamware/releases/latest/download/dreamware.vpk)

Basta questo. Lo trovi anche nella [pagina dell'ultima versione](https://github.com/dreamware-app/dreamware/releases/latest), sotto **Assets**: gli altri file della pagina ora non ti
servono, non scaricarli.

Se vuoi, prima di copiarlo puoi controllare che sia quello vero: passo [C5](#c5-facoltativo-controlla-che-il-file-sia-quello-vero).

### C2. Collega la PSVITA al PC

1. Sulla PSVITA apri **VitaShell** e premi **START**.
2. Alla voce **SELECT button** scegli **FTP** (di serie c'è USB), poi chiudi la finestra con O.
3. Premi **SELECT**. Compare un indirizzo che comincia con `ftp://` e finisce con `:1337`.

**Lascia aperta questa schermata.** Se il Wi-Fi è spento, accendilo e premi di nuovo SELECT. Il collegamento non ha password: usalo solo a casa tua.

### C3. Copia il file

1. Sul PC apri **Esplora file** (non il browser). Scrivi l'indirizzo di VitaShell nella barra in alto e premi Invio.
2. Compare un elenco con `ux0:`, `ur0:` e altre cartelle. Apri `ux0:`, poi `data`.
3. Copia lì il file del passo C1.
4. Quando la copia è finita, premi O sulla PSVITA per chiudere il collegamento.

**Non toccare le altre cartelle.** Soprattutto `os0:`, `vs0:` e il file `boot_config.txt`: un errore lì può impedire alla PSVITA di accendersi.

### C4. Installa Dreamware

1. In VitaShell apri `ux0:`, poi `data`.
2. Vai su `dreamware.vpk` e premi X. VitaShell chiede se vuoi installare il pacchetto: premi X.
3. VitaShell avvisa che il pacchetto chiede permessi estesi. È normale: servono per i plugin, la luminosità e gli aggiornamenti. Conferma e aspetta
   la fine.
4. Esci con il tasto PS. Fra le bolle ora c'è **Dreamware**.

**Passa subito alla parte D.** Alla prima apertura Dreamware aggiunge da solo una seconda bolla, **Dreamware Update**: è l'app che installa gli
aggiornamenti e ripara Dreamware. Non devi aprirla: ti serve solo se qualcosa va male.

**Se l'installazione si ferma con un errore:** controlla il passo [A7](#a7-controlla-il-risultato) (Enable Unsafe Homebrew), poi lo spazio
libero, poi rifai C3.

**Se quando apri Dreamware compare "Dreamware Update non installata":** puoi giocare lo stesso, ma gli aggiornamenti non si installano. Se c'è
scritto anche "Scheda di memoria piena", libera spazio e riapri Dreamware. Se no scarica anche `dreamware-update.vpk` dalla
[pagina dell'ultima versione](https://github.com/dreamware-app/dreamware/releases/latest) e installalo allo stesso modo.

### C5. Facoltativo: controlla che il file sia quello vero

Per installare non serve. Serve se vuoi essere sicuro che nessuno abbia cambiato il file. Fallo dopo il passo C1, prima di copiarlo.

1. Sul PC apri la cartella del file. Fai clic destro in un punto vuoto e scegli **Apri nel terminale**.
2. Scrivi questo comando:

   ```
   Get-FileHash .\dreamware.vpk
   ```

3. Confronta il risultato con l'impronta SHA-256 scritta nella pagina della versione. Devono essere uguali (maiuscole e minuscole non contano).

**Se sono diversi:** cancella il file e scaricalo di nuovo. Se è ancora diverso non installarlo. Il controllo completo è in
[VERIFY.md](VERIFY.md).

## D. Attivare l'apertura automatica

Sono due pressioni di X: il resto lo fa Dreamware. **Questa parte serve, non è facoltativa.** Con l'apertura automatica attiva:

- la PSVITA si accende direttamente su Dreamware, senza la schermata di blocco della PSVITA;
- **gli aggiornamenti funzionano:** senza, Dreamware li rifiuta;
- se una versione nuova non parte, torna da sola quella di prima.

### D1. Premi "Attiva"

1. Apri **Dreamware** dalla sua bolla. Se la PSVITA chiede di chiudere VitaShell, conferma. La prima volta compare **Preparo Dreamware...** per qualche
   secondo: non spegnere la PSVITA. Poi compare la domanda **Attivare l'apertura automatica?**
2. Premi X su **Attiva**. Compare **Apertura automatica attivata**.
3. Premi X su **Riavvia ora**. Lo schermo resta nero per qualche secondo: è normale.
4. Dopo circa 15 secondi Dreamware è aperto, con un orologio grande: è la sua schermata di blocco. Premi X tre volte.

**Se sulla PSVITA usi un codice di sblocco,** la schermata di blocco della PSVITA resta, con il suo codice: Dreamware è lì dietro. Se il codice lo
imposti più avanti, riavvia la PSVITA: prima del riavvio non viene chiesto.

**Fatto.** Da adesso, nel menu di Dreamware, il tasto PS non porta più alle bolle. Per uscire guarda il passo [F1](#f1-esci-da-dreamware).

Se qualcosa è andato in un altro modo:

- **Hai scelto "Non ora", o la domanda non è comparsa:** nel menu vai su **Dreamware > Apertura automatica** e premi X. Se questa voce non c'è,
  l'apertura automatica è già attiva.
- **Hai scelto "Più tardi":** l'apertura automatica comincia quando riavvii la PSVITA.
- **Dopo il riavvio Dreamware non si è aperto:** aprilo dalla sua bolla e lascialo aperto un minuto. Poi riavvia la PSVITA. Se non
  basta, fai il passo D2.
- **Compare "Apertura automatica non attivata":** fai il passo D2. Se il messaggio dice che `config.txt` può essere rovinato, prima
  [rimetti il file di prima](#rimettere-il-file-di-prima).

**Cosa è cambiato sulla PSVITA:** Dreamware ha aggiunto due righe in fondo a `config.txt`, l'elenco dei plugin della PSVITA (di solito sta in
`ur0:tai`). Le altre righe restano com'erano. Accanto c'è una copia del file di prima: `config.txt.dreamware`.

**Per saltare l'apertura una volta sola,** tieni premuto SELECT mentre la PSVITA si accende.

### D2. A mano, solo se Dreamware non ci riesce

**Se Dreamware si apre da solo all'accensione, salta questo passo** e vai alla [parte E](#e-collegare-la-ps5). Qui aggiungi tu le due righe che di
solito aggiunge Dreamware. Ci vogliono circa 5 minuti.

#### Trova il file giusto

1. Apri **VitaShell**.
2. Guarda se esiste `ux0:tai/config.txt` (apri `ux0:`, poi `tai`).
3. **Se esiste,** usa quello. **Se non esiste,** usa `ur0:tai/config.txt`. Dopo il passo A6 di solito c'è solo il secondo.

**Se ci sono tutti e due,** comincia da quello in `ux0:`: la PSVITA ne legge uno solo, di solito quello. Se alla fine Dreamware non si apre da solo,
aggiungi le due righe anche all'altro. **Se non c'è nessuno dei due,** la parte A non è finita bene: ricontrolla il passo
[A7](#a7-controlla-il-risultato).

#### Fanne una copia

1. Vai su `config.txt` senza aprirlo e premi triangolo.
2. Scegli **Copy**.
3. Vai in `ux0:data`, premi triangolo e scegli **Paste**. Ora hai una copia in `ux0:data/config.txt`.

Se più avanti il file si rovina, questa copia serve a [rimettere il file di prima](#rimettere-il-file-di-prima).

#### Aggiungi due righe

**Non cambiare e non cancellare le righe che ci sono già. Nell'editor di VitaShell la freccia SINISTRA cancella la riga:** usa solo su, giù,
destra, X e O.

In fondo al file devono esserci queste due righe, uguali fino all'ultima lettera:

```
*main
ux0:app/DRMW00001/dwboot.suprx
```

1. Torna al `config.txt` di prima, quello nella cartella `tai`, e premi X. Si apre il testo.
2. Scendi fino all'ultima riga. Se le due righe ci sono già, non aggiungerle di nuovo: esci con O e riavvia.
3. Premi la freccia **DESTRA**. Sotto compare una riga vuota.
4. Vai sulla riga vuota e premi X. Scrivi `*main` e conferma. L'asterisco è fra i simboli della tastiera.
5. Premi ancora la freccia **DESTRA** e vai sulla nuova riga vuota.
6. Premi X, scrivi la seconda riga e conferma.
7. Ricontrolla la seconda riga. Dopo `DRMW` ci sono **quattro zeri** e un uno. `ux0` è minuscolo. Non ci sono spazi. Se la tastiera ha cambiato
   qualcosa, premi X sulla riga e correggi.
8. Premi **O**. VitaShell chiede se vuoi salvare: conferma con X.

Va bene anche se nel file c'è già un'altra riga `*main` più in alto: la sezione si può ripetere.

**Se Dreamware ha scritto "config.txt ha qualcosa di insolito",** le due righe in fondo possono non bastare. Guarda il testo:

- **È vuoto o pieno di segni strani:** il file è rovinato. [Rimetti il file di prima](#rimettere-il-file-di-prima).
- **C'è una riga lunghissima** (256 caratteri o più), di solito un commento che comincia con `#`: la PSVITA si ferma lì e non legge il resto. Se è
  un commento cancellalo, poi aggiungi le due righe in fondo.
- **C'è una riga `*!main` o `*!ALL`:** niente righe in fondo. Scrivi solo `ux0:app/DRMW00001/dwboot.suprx`, subito sotto quella riga.

**Se hai cancellato una riga per sbaglio:** premi O e, alla domanda sul salvataggio, rispondi **No**. Poi ricomincia.

#### Riavvia e prova

1. Chiudi VitaShell. Spegni la PSVITA e riaccendila.
2. Aspetta le bolle. **Questa prima volta Dreamware può non aprirsi da solo:** è normale. Aprilo dalla sua bolla.
3. In Dreamware apri la categoria **PSVITA** e scegli **Riavvia la PSVITA**.
4. Dopo circa 15 secondi Dreamware è aperto.

**Se non si apre:** ricontrolla le due righe, poi riavvia. Dreamware tiene un registro dell'accensione in `ux0:data/dreamware/dwboot.log`: se il file
non c'è, la riga non è stata letta.

## E. Collegare la PS5

### E1. Prepara la PS5

1. Accendi la PS5 ed entra con il tuo account PSN.
2. Apri **Impostazioni > Sistema > Riproduzione remota** e attiva **Abilita Riproduzione remota**.
3. Apri **Impostazioni > Sistema > Risparmio energetico > Funzioni disponibili in modalità di riposo**.
4. Attiva **Rimani connesso a Internet**.
5. Attiva **Abilita l'accensione della PS5 dalla rete**.

Senza gli ultimi due la PSVITA non può accendere la PS5 a riposo.

### E2. Collega il tuo account PSN

1. Su Dreamware apri **Console > Account PSN** e scegli **Collega**. Compare un codice QR.
2. Inquadra il codice con il telefono.
3. Sul telefono entra nel tuo account PSN. **È la pagina di Sony:** la password non passa da Dreamware.
4. Alla fine il telefono mostra una pagina quasi vuota. Guarda la barra dell'indirizzo: dopo `code=` ci sono **6 caratteri**.
5. Sulla PSVITA premi X su **Scrivi il codice** e scrivi quei 6 caratteri.
6. Compare **Account PSN collegato: ora puoi giocare anche fuori casa**.

**Se il codice non è accettato,** è scaduto o già usato: ricomincia dal punto 1 e scrivilo subito.

### E3. Registra la PS5

La PS5 deve essere accesa e sulla stessa rete di casa della PSVITA.

1. Su Dreamware apri **Console > Aggiungi una PS5**. Se la PS5 è già nell'elenco con scritto "da registrare", premi X su quella. Se ce n'è più di una,
   scegli la tua e premi X.
2. Sulla PS5 apri **Impostazioni > Sistema > Riproduzione remota > Associa dispositivo**. Compare un PIN
   di 8 cifre.
3. Sulla PSVITA premi X su **Inserisci il PIN** e scrivilo.
4. Aspetta qualche secondo. La PS5 risulta **registrata**.

**Se va male:**

- **"Nessuna PS5 nuova trovata":** accendi la PS5 e controlla che sia sulla stessa rete di casa.
- **"PIN errato o scaduto":** sulla PS5 chiudi e riapri la stessa pagina. Compare un PIN nuovo.
- **"ID account PSN non valido per questa PS5":** la PS5 è su un altro account. Entra con lo stesso account del passo E2.

### E4. Gioca

1. In **Console** vai sulla tua PS5 e premi X. Se è a riposo si accende da sola.
2. Aspetta l'immagine. Ora la PSVITA comanda la PS5.
3. Premi **Start e Select insieme**: compare il menu di Dreamware sopra il gioco. **Disconnetti** chiude la partita.

I tasti sono spiegati nel [README](../README.it.md#comandi).

### E5. Prova a giocare fuori casa

1. A casa, metti la PS5 a riposo. Non spegnerla del tutto: da fuori non si potrebbe accendere.
2. Fuori casa, collega la PSVITA a una rete Wi-Fi.
3. In hotel o al bar usa l'**hotspot del telefono**: quelle reti chiedono un accesso da una pagina web, e Dreamware te lo dice con "Questa rete chiede un accesso".
4. Su Dreamware premi X sulla tua PS5. Il collegamento richiede di solito circa 30 secondi.

**Se compare "Collegamento diretto non riuscito",** quella rete non lo permette. Succede con alcuni hotspot e reti pubbliche: prova un'altra rete.

**Con l'hotspot del telefono:**

- Consuma i dati del telefono: circa 2,7 GB l'ora con la qualità Risparmio. Con le qualità più alte consuma di più.
- La PSVITA vede solo le reti a 2,4 GHz. Su iPhone attiva **Massimizza compatibilità**.
- Alcuni telefoni Android possono collegarsi al Wi-Fi dell'hotel e condividerlo con l'hotspot. Così non consumi i tuoi dati, ma se la rete dell'hotel blocca il gioco resta bloccato.

## F. Reinstallare, cancellare i dati, togliere tutto

### F1. Esci da Dreamware

Con l'apertura automatica attiva, il tasto PS nel menu di Dreamware è bloccato. Per arrivare alle bolle:

1. Apri la categoria **Dreamware** e vai su **Crediti**.
2. Premi **X 20 volte**, senza fermarti più di 3 secondi. Dopo un po' compare quante ne mancano.

Dreamware si chiude. Resta chiuso finché non lo riapri dalla sua bolla o riavvii la PSVITA. **Se Dreamware non si apre proprio,** segui
[Accendere senza plugin](#accendere-senza-plugin).

### F2. Reinstalla il file VPK

Serve quando un messaggio dice "reinstalla il VPK" o "guida nel README". **Le PS5 registrate e le impostazioni restano.**

1. Esci da Dreamware (passo F1).
2. Rifai i passi da C1 a C4. Se il PC chiede di sostituire il file vecchio, rispondi di sì.
3. Riavvia la PSVITA.

L'apertura automatica resta attiva: la parte D non devi rifarla.

**Se il messaggio dice di reinstallare Dreamware Update,** prima del punto 3 installa allo stesso modo anche `dreamware-update.vpk`: lo trovi nella
[pagina dell'ultima versione](https://github.com/dreamware-app/dreamware/releases/latest).

### F3. Cancella i tuoi dati

**Fallo prima di vendere, prestare o far riparare la PSVITA.** Le PS5 registrate, l'accesso PSN e l'ID del tuo account sono salvati cifrati e legati
alla tua PSVITA: copiati altrove, o su un'altra PSVITA, non si aprono. Ma chi ha in mano la PSVITA accesa può usarli: Dreamware li apre senza password.

1. Vai su **Dreamware > Cancella i miei dati** e premi X. Compare la domanda **Cancellare PS5 e account PSN?**
2. Premi X su **Cancella**. Dreamware toglie le PS5 registrate e l'accesso PSN. Le impostazioni restano.
3. Compare **Dati cancellati**. Premi X su **Riavvia**.
4. Esci da Dreamware (passo F1), apri **VitaShell**, poi `ux0:`, poi `data`. Cancella i file che cominciano con `psp2core` e finiscono con `.psp2dmp`,
   se ci sono: premi triangolo, scegli **Delete** e conferma. Nascono quando un programma si blocca e possono contenere le stesse chiavi.

**Se dai via la PSVITA,** toglila anche dalla PS5 e dal tuo account PSN: passo [F4](#f4-hai-perso-la-scheda-o-venduto-la-psvita).

**Se Dreamware non si apre, o scrive sempre "Non ho cancellato tutto",** cancella i dati a mano:

- Esci da Dreamware (passo F1) e apri **VitaShell**.
- Apri `ux0:`, poi `data`. Vai sulla cartella `dreamware`, premi triangolo, scegli **Delete** e conferma. Così cancelli anche le impostazioni.
- Nella stessa cartella `data` cancella anche i file `psp2core`, come al punto 4 qui sopra.
- Torna indietro, apri `ur0:`, poi `data`, e cancella anche lì la cartella `dreamware`: contiene la chiave dell'accesso PSN. **In `ur0:` non toccare
  altro.**

**Hai cancellato a mano e vuoi continuare a usare Dreamware?** Aprilo una volta **prima di riavviare**: così ricrea la cartella. Poi
scegli **Dreamware > Apertura automatica** e **Riavvia ora**. Se dopo il riavvio non si apre da solo, aprilo a mano ancora una volta: da lì in poi
torna ad aprirsi da solo.

**Hai usato la versione 1.0 o 1.1?** Dopo l'aggiornamento i dati si cifrano da soli. Le copie della cartella `ux0:data/dreamware` fatte prima non
sono cifrate: cancellale. Se vuoi, per sicurezza, rifai anche l'accesso PSN (passo E2) e la registrazione della PS5 (passo E3).

### F4. Hai perso la scheda o venduto la PSVITA

Cancellare i file non basta più: devi togliere l'accesso dall'altra parte. **Fallo subito.**

Dalla versione 1.2 i dati sulla scheda sono cifrati, e chi trova solo la scheda di solito non può aprirli. Questi passi vanno fatti lo stesso se hai
perso la PSVITA intera, o se con quella scheda hai usato una versione prima della 1.2.

1. Sul telefono o sul PC apri la [gestione dell'account PSN](https://www.playstation.com/acct/management).
2. In **Sicurezza** scegli **Esci da tutti i dispositivi**.
3. Cambia la password dell'account.
4. Sulla PS5 apri **Impostazioni > Sistema > Riproduzione remota > Cronologia connessioni**. Se la tua PSVITA è nell'elenco e la PS5 ti permette di
   toglierla, toglila.
5. Se non puoi toglierla, disattiva **Abilita Riproduzione remota** finché non ti serve di nuovo.

### F5. Togli Dreamware

**Segui quest'ordine:** finché ci sono le due righe della parte D, Dreamware può riaprirsi da solo. Queste righe si tolgono a mano.
Se non hai mai fatto la parte D, salta i punti da 2 a 7.

1. Esci da Dreamware (passo F1) e apri **VitaShell**.
2. Apri `ur0:`, poi `tai`. Vai su `config.txt` e premi X.
3. In fondo ci sono le due righe di Dreamware: `*main` e `ux0:app/DRMW00001/dwboot.suprx`. Cancellale con la freccia **SINISTRA**, una volta su
   ognuna. Non toccare le altre righe. Se sotto ce ne sono altre, aggiunte dopo, cancella solo quella con `dwboot.suprx`.
4. Premi O e conferma il salvataggio.
5. Nella stessa cartella puoi cancellare `config.txt.dreamware`, se c'è: è solo la copia del file di prima.
6. Guarda se esiste anche `ux0:tai/config.txt`. Se c'è, fai lo stesso lì.
7. Spegni la PSVITA e riaccendila.
8. Cancella le bolle **Dreamware** e **Dreamware Update**: tieni il dito sulla schermata delle bolle finché si possono modificare, tocca la bolla e
   scegli **Elimina**.
9. In VitaShell cancella le cartelle `ux0:data/dreamware`, `ux0:data/dreamware-ota` e `ur0:data/dreamware`.
10. Cancella anche i file `psp2core` del passo F3.

La PSVITA resta modificata. Per tornare al software originale leggi [Uninstalling CFW](https://vita.hacks.guide/uninstalling-cfw).

## Ripristino: cosa vedi, cosa fai

| Cosa vedi | Cosa fai |
|---|---|
| Dopo un aggiornamento Dreamware si chiude e compare un messaggio di errore della PSVITA | **Premi OK ogni volta che compare.** Dreamware si riapre da solo. Al massimo dopo quattro volte torna la versione di prima, se hai fatto la parte D. Finché non premi OK non succede niente |
| Dopo un aggiornamento Dreamware resta fermo, senza messaggi | Tieni premuto il tasto di accensione finché lo schermo si spegne, poi lascia. Riaccendi. Se resta fermo ancora, ripeti: alla terza apertura torna da solo alla versione di prima |
| "Installazione da finire", quando vuoi aggiornare | L'apertura automatica non è attiva. Scegli **Dreamware > Apertura automatica**, poi **Riavvia ora**: passo [D1](#d1-premi-attiva) |
| "Apertura automatica non attivata" | Dreamware non è riuscito ad attivarla. Fallo a mano: passo [D2](#d2-a-mano-solo-se-dreamware-non-ci-riesce). Se il messaggio dice che `config.txt` può essere rovinato, prima [rimetti il file di prima](#rimettere-il-file-di-prima) |
| "Riavvia la PSVITA" e "Il plugin d'avvio non è pronto", anche dopo un riavvio | Forse hai acceso tenendo L: riavvia senza toccare niente. Se nel menu c'è **Dreamware > Apertura automatica**, premi X su quella e scegli **Riavvia ora** |
| "Aggiornamento non finito" | Premi X su **Apri**. In Dreamware Update scegli **Continua l'aggiornamento** |
| È mancata la corrente durante un aggiornamento e Dreamware non si apre | Apri **Dreamware Update** dalla sua bolla e scegli **Continua l'aggiornamento** |
| L'installazione ricomincia ogni volta che apri Dreamware | Apri Dreamware e, mentre lo schermo è grigio, premi L più volte (non tenerlo). Compare "Aggiornamento non finito" |
| Dreamware non si apre più, o funziona male dopo un aggiornamento | Apri **Dreamware Update** e scegli **Ripristina la versione precedente**. Se è una versione prima della 1.2, poi rifai l'accesso PSN e registra di nuovo la PS5: passi [E2](#e2-collega-il-tuo-account-psn) ed [E3](#e3-registra-la-ps5) |
| Un messaggio che dice "reinstalla" | Passo [F2](#f2-reinstalla-il-file-vpk) |
| "Dreamware Update non installata" | Puoi giocare lo stesso. Se c'è scritto "Scheda di memoria piena", libera spazio e riapri Dreamware. Se no installa `dreamware-update.vpk`: fine del passo [C4](#c4-installa-dreamware) |
| Dreamware non si apre più da solo all'accensione | Aprilo a mano e lascialo aperto un minuto: compare "Avvio automatico riattivato". Se non basta e nel menu c'è **Dreamware > Apertura automatica**, premi X su quella: passo [D1](#d1-premi-attiva) |
| A ogni accensione torna la schermata di blocco della PSVITA | Premi X su **Dreamware > Blocco della PSVITA**, scegli **Riprova** e riavvia la PSVITA |
| "Tasto PS disattivato" | Riprova da **Dreamware > Tasto PS**. Intanto, in gioco, Start e Select insieme fanno da tasto PS; premuti due volte aprono il menu di Dreamware |
| Sullo schermo compaiono numeri (FPS, CPU) o un menu con le frequenze | È PSVshell, un'aggiunta installata da VitaDeploy. **Select e Giù** insieme, una o più volte, lo chiude. Select e Su lo riapre. Non cambiare le frequenze: a Dreamware non serve |
| Il Wi-Fi cade di continuo, o quando lo schermo si oscura | Passo [A10](#a10-sistema-wi-fi-e-ora) |
| "L'ora della PSVITA non è giusta" | Correggi data e ora: passo [A10](#a10-sistema-wi-fi-e-ora), punto 4 |
| La PSVITA si accende ma qualcosa non va, o non arrivi alle bolle | Segui [Accendere senza plugin](#accendere-senza-plugin) |
| Lo schermo è nero o fermo e non risponde niente | Segui [Spegnere a forza](#spegnere-a-forza) |
| Compare un menu di Sony con cinque voci: riavvia, ricostruisci il database, formatta... | È la modalità provvisoria: scegli **solo la prima, "Riavvia il sistema"**. Leggi [sotto](#modalità-provvisoria) |

### Spegnere a forza

1. Tieni premuto il tasto di accensione.
2. Lascialo **appena lo schermo si spegne**: ci vogliono circa 10 secondi. Se lo tieni di più può comparire la modalità
   provvisoria.
3. Riaccendi con una pressione normale.

### Accendere senza plugin

Accesa in questo modo la PSVITA salta tutti i plugin e arriva alle bolle, anche se Dreamware non si apre.

1. Spegni la PSVITA.
2. Tieni premuto **L** e riaccendi. Lascia L quando vedi le bolle.
3. Apri **Dreamware Update** e scegli **Ripristina la versione precedente**, se il guasto è cominciato con un aggiornamento.
4. Se invece il guasto è cominciato subito dopo la parte D, [rimetti il file di prima](#rimettere-il-file-di-prima).
5. Riavvia senza toccare niente.

**Se usi una microSD** e al punto 2 Dreamware Update non c'è, la microSD è montata da un plugin: da lì il ripristino non si può fare. Puoi controllarlo prima
di averne bisogno, con i punti 1 e 2. Se non c'è, è meglio la memoria interna o una scheda Sony.

### Rimettere il file di prima

Serve solo se la PSVITA ha cominciato a dare problemi subito dopo la parte D, o se `config.txt` è rovinato. La copia che ha fatto Dreamware si
chiama `config.txt.dreamware`.

1. Apri **VitaShell**, poi `ur0:`, poi `tai`. Se qui non c'è `config.txt.dreamware`, guarda in `ux0:tai`. **Se non c'è neanche lì, non rinominare
   niente:** usa la copia fatta da te, come spiegato sotto.
2. Vai su `config.txt`, premi triangolo, scegli **Rename** e chiamalo `config-vecchio.txt`.
3. Vai su `config.txt.dreamware`, premi triangolo, scegli **Rename** e chiamalo `config.txt`.
4. Se `config.txt.dreamware` c'è in tutte e due le cartelle, fai lo stesso anche nell'altra.
5. Spegni la PSVITA e riaccendila.

**Se la copia l'hai fatta tu** (passo [D2](#d2-a-mano-solo-se-dreamware-non-ci-riesce)): in `ux0:data` vai su `config.txt`, premi triangolo e scegli
**Copy**. Poi vai nella cartella `tai` da cui l'avevi presa, premi triangolo, scegli **Paste** e conferma di sostituire il file.

### Modalità provvisoria

È un menu di Sony. Può comparire se tieni premuto troppo a lungo il tasto di accensione. **Scegli solo la prima voce, "Riavvia il sistema".** Le altre
voci possono cancellare la scheda di memoria, cancellare la memoria interna o aggiornare il software: dopo, Dreamware non funziona più.

## Da non fare mai

- Aggiornare il software di sistema dopo la parte A.
- Scegliere una voce diversa da "Riavvia il sistema" nella modalità provvisoria.
- Cambiare `boot_config.txt` o i file in `os0:` e `vs0:`.
- Tenere L o R mentre si apre l'installatore di VitaDeploy.
- Formattare da VitaDeploy senza aver controllato qual è la memoria scelta.
- Installare Enso EX seguendo altre guide: Dreamware non ne ha bisogno, e un errore lì è grave.
- Mandare a qualcuno la cartella `ux0:data/dreamware` o i file `.psp2dmp`: possono contenere le tue chiavi. Cosa mandare per segnalare un problema è nel
  [README](../README.it.md#problemi-noti-e-segnalazioni).

## Fonti

Pagine lette il 13 dicembre 2026. Se una è cambiata, vale la pagina.

- vita.hacks.guide: [Get started](https://vita.hacks.guide/get-started), [Using HENlo](https://vita.hacks.guide/using-henlo),
  [Installing Enso](https://vita.hacks.guide/installing-enso), [Finalizing setup](https://vita.hacks.guide/finalizing-setup),
  [YAMT](https://vita.hacks.guide/yamt), [Troubleshooting](https://vita.hacks.guide/troubleshooting).
- Sony: [manuale della PSVITA](https://manuals.playstation.net/document/it/psvita/settings/index.html),
  [modalità provvisoria (in giapponese)](https://www.playstation.com/ja-jp/support/hardware/psvita-safe-mode/).
- [taiHEN](https://www.gamebrew.org/wiki/TaiHEN_Vita): quale `config.txt` vale e il tasto L.
- [VitaShell](https://github.com/TheOfficialFloW/VitaShell): tasti dell'editor e collegamento FTP.
- Il resto viene dalle prove sulla Slim e sulla Fat, e dal codice di Dreamware.
