# SPDX-License-Identifier: AGPL-3.0-or-later
# Compila per PS Vita con VitaSDK (installato in C:\dev\vitasdk).
# Uso:  powershell -ExecutionPolicy Bypass -File scripts\build-vita.ps1 [-Pubblica [-Uscita]] [-BuildDir CARTELLA]
#       powershell -ExecutionPolicy Bypass -File scripts\build-vita.ps1 -ProvaSerie 12 [-ProvaAggiorna]
#           [-ProvaFormato 2] [-ProvaDwps sano|inattivo|fermo] [-ProvaDwboot sano|muto]
#  senza -Pubblica: build di SVILUPPO (DW_SVILUPPO=ON) in build-vita: strumenti di sviluppo,
#   chiave OTA di prova, canale prova, otaprova.self nel VPK
#  -Pubblica: build PUBBLICA (DW_SVILUPPO=OFF) in build-vita-pubblica: niente chiave di prova
#   nei binari, canale prova rifiutato, niente otaprova.self nel VPK, niente strumenti di sviluppo e nessuna porta
#   TCP aperta; alla fine controlla che nei programmi non ci siano la chiave di prova, il repository di prova, le
#   parole degli strumenti ne' le funzioni per aspettare un collegamento, e che nei due VPK ci siano solo i file
#   dell'elenco chiuso (in fondo)
#  -Uscita: con -Pubblica, la build che si firma e si pubblica (docs/FIRMA.md, 6.1). Si ferma se mancano
#   l'indirizzo del canale stabile (core\src\ota_piano.c) o una delle due chiavi, principale e riserva (chiavi\), e
#   alla fine controlla che siano davvero nei programmi: senza, chi installa quella versione non riceverebbe mai un
#   aggiornamento, o resterebbe fermo se la principale si perde o la rubano. Si ferma anche se la serie e' sotto 10,
#   quella della 1.0 (CMakeLists.txt), e se manca un'immagine della bolla o della pagina delle due app
#   (vita\sce_sys): un aggiornamento non le cambia mai. Alla fine scrive versione, serie e formato dei dati
#  -ProvaSerie N: build di sviluppo con la serie N (versione 0.N) al posto di quella del
#   CMakeLists.txt, in build-vita-serieN: la versione nuova delle prove di installazione degli
#   aggiornamenti (scripts\prova-locale.ps1). Da DW_SERIE+1 a 99, mai con -Pubblica. Una build cosi' che trova un
#   aggiornamento alza la serie vista anche per il canale stabile: con una serie oltre quella del prossimo rilascio
#   vero, sulla PSVITA di sviluppo va poi tolto ux0:data/dreamware-ota/serie_vista.txt, se no lo rifiuta
#  -ProvaAggiorna: con -ProvaSerie, anche l'eboot.bin di Dreamware Aggiornamento diverso (riga
#   "build di prova serie N"); senza, di quell'app cambia solo versione.txt
#  -ProvaDwps, -ProvaDwboot: con -ProvaSerie, una variante di prova del plugin, in una cartella sua
#   (build-vita-serie11-dwps_fermo; con tutte e due build-vita-serie11-sano-sano, prima dwps). Numero vero +
#   100 e: "sano" il codice di sempre; "inattivo" dwps non parte; "fermo" dwps resta 5 minuti nel
#   caricamento; "muto" dwboot non crea il thread ne' il registro
#  -ProvaFormato N: con -ProvaSerie, il formato dei dati dichiarato (versione.txt, e da li' il manifesto), da 1 a
#   9999, in build-vita-serie11-fN. I programmi non cambiano di un byte e leggono e scrivono i dati di sempre: prova
#   solo che un formato piu' alto si installa e che si torna indietro. Da una build cosi' non si aggiorna piu' via
#   rete (versione.txt e programma non dicono lo stesso formato): finita la prova si torna alla versione di prima
#  -BuildDir: un'altra cartella di build (per esempio una seconda cartella per controllare
#   che la build sia riproducibile: i programmi, i plugin e i due VPK devono uscire identici)
#  -SourceDateEpoch: la data di build (secondi Unix) quando non c'e' git, per esempio dai
#   sorgenti scaricati come zip: quella del tag
# DW_SVILUPPO, le DW_PROVA_* e DW_REPO_PROVA (vuoto: vale locale.txt) si passano sempre in modo esplicito: non decide la
# cache di CMake.
# Un'opzione scritta male ferma lo script: senza la riga qui sotto "-Usita" sarebbe ignorata in silenzio, e la build
# uscirebbe senza i controlli di -Uscita.
[CmdletBinding(PositionalBinding = $false)]
param([string]$BuildDir = '', [switch]$Pubblica, [switch]$Uscita, [string]$SourceDateEpoch = '', [int]$ProvaSerie = 0,
    [switch]$ProvaAggiorna,
    [ValidateSet('sano', 'inattivo', 'fermo', IgnoreCase = $false)][string]$ProvaDwps = '',
    [ValidateSet('sano', 'muto', IgnoreCase = $false)][string]$ProvaDwboot = '', [int]$ProvaFormato = 0)
$ErrorActionPreference = 'Stop'
if (-not $env:VITASDK) { $env:VITASDK = 'C:\dev\vitasdk' }
$env:PATH = "$env:VITASDK\bin;C:\msys64\ucrt64\bin;$env:PATH"
$root = Split-Path -Parent $PSScriptRoot
$serieDiProva = ($ProvaSerie -ne 0)
if ($Pubblica -and ($ProvaDwps -or $ProvaDwboot)) { throw '-ProvaDwps e -ProvaDwboot: solo nelle build di sviluppo, mai con -Pubblica' }
if ($Pubblica -and $serieDiProva) { throw '-ProvaSerie: solo nelle build di sviluppo, mai con -Pubblica' }
if ($Pubblica -and $ProvaFormato) { throw '-ProvaFormato: solo nelle build di sviluppo, mai con -Pubblica' }
if ($ProvaFormato -and -not $serieDiProva) { throw '-ProvaFormato: serve anche -ProvaSerie N' }
if ($ProvaFormato -lt 0 -or $ProvaFormato -gt 9999) { throw "-ProvaFormato ${ProvaFormato}: da 1 a 9999" }
if ($Uscita -and -not $Pubblica) { throw '-Uscita: serve anche -Pubblica' }
if ($ProvaAggiorna -and -not $serieDiProva) { throw '-ProvaAggiorna: serve anche -ProvaSerie N' }
if (($ProvaDwps -or $ProvaDwboot) -and -not $serieDiProva) { throw '-ProvaDwps e -ProvaDwboot: serve anche -ProvaSerie N' }
if ($serieDiProva -and ($ProvaSerie -lt 2 -or $ProvaSerie -gt 99)) { throw "-ProvaSerie ${ProvaSerie}: da DW_SERIE+1 a 99" }
if (-not $BuildDir) {
    if ($Pubblica) {
        $BuildDir = "$root\build-vita-pubblica"
    } elseif ($serieDiProva) {
        $BuildDir = "$root\build-vita-serie$ProvaSerie"
        if ($ProvaFormato) { $BuildDir += "-f$ProvaFormato" }
        # tutte e due: nome corto, se no in un worktree i percorsi degli oggetti superano i 260 caratteri di Windows
        if ($ProvaDwps -and $ProvaDwboot) { $BuildDir += "-$ProvaDwps-$ProvaDwboot" }
        elseif ($ProvaDwps) { $BuildDir += "-dwps_$ProvaDwps" }
        elseif ($ProvaDwboot) { $BuildDir += "-dwboot_$ProvaDwboot" }
    } else {
        $BuildDir = "$root\build-vita"
    }
} else {
    $BuildDir = [IO.Path]::GetFullPath($BuildDir)
}
# I byte di una chiave pubblica (DER) come testo latino, per cercarli nei programmi
$latino = [Text.Encoding]::GetEncoding(28591)
function Leggi-Chiave([string]$nome) {
    $pem = [IO.File]::ReadAllText("$root\chiavi\$nome.pub.pem") -replace '-----[A-Z ]+-----', '' -replace '\s', ''
    return $latino.GetString([Convert]::FromBase64String($pem))
}

# Il repository delle prove, proprietario/repository (repo_prova di locale.txt, '' se non c'e'): nella build di sviluppo e'
# l'indirizzo del canale prova e ci deve essere, nella pubblica e' una parola vietata (in fondo).
. "$PSScriptRoot\locale.ps1"
$repoProva = Leggi-RepoProva
if (-not $repoProva -and -not $Pubblica) {
    Write-Host 'Canale prova senza indirizzo: in locale.txt non c''e'' repo_prova (locale.esempio.txt)'
}

# L'indirizzo del canale stabile com'e' scritto in dw_ota_canale_repo: '' se non c'e' ancora. Si guarda nel
# sorgente perche' nel programma un altro indirizzo di GitHub (per esempio nei Crediti) sembrerebbe quello giusto.
function Leggi-IndirizzoStabile {
    $f = 'core\src\ota_piano.c'
    $t = [IO.File]::ReadAllText("$root\$f") -replace '\r', '' -replace '(?s)/\*.*?\*/', '' -replace '(?m)^([^"\n]*?)//.*$', '$1'
    if ($t -cnotmatch '(?s)\bdw_ota_canale_repo\([^)]*\)\s*\{(.*?)\n\}') { throw "${f}: dw_ota_canale_repo non trovata" }
    $valori = @([regex]::Matches($Matches[1], '\breturn\s+([^;]+);') | ForEach-Object { $_.Groups[1].Value.Trim() } |
        Where-Object { $_ -cne 'NULL' -and $_ -cne 'REPO_PROVA' })
    if ($valori.Count -eq 0) { return '' }
    $v = $valori[0]
    if ($v -cmatch '^\w+$' -and $t -cmatch "\b$v\[\]\s*=\s*([^;]+);") { $v = $Matches[1].Trim() }
    if ($valori.Count -ne 1 -or $v -cnotmatch '^GITHUB\s*"([A-Za-z0-9._-]+/[A-Za-z0-9._-]+)"$') {
        throw "${f}: indirizzo del canale stabile non capito (atteso GITHUB `"proprietario/repository`"): $($valori -join ', ')"
    }
    return "https://github.com/$($Matches[1])"
}

# Testi delle licenze delle librerie collegate nei programmi: third_party\licenze, nei due VPK in licenses/. Sono quelli
# della colonna "Testo" di THIRD_PARTY.md, che sta anche lui nei VPK: elenco, cartella e THIRD_PARTY.md devono dire le
# stesse cose, se no mancherebbe il testo di una licenza. Apache-2.0 sta in third_party\openssl.
$testiLicenze = @(
    'LICENSE-bzip2.txt'
    'LICENSE-FreeType.txt'
    'LICENSE-FreeType-bdf.txt'
    'LICENSE-FreeType-pcf.txt'
    'LICENSE-GCC-exception.txt'
    'LICENSE-GPL-3.0.txt'
    'LICENSE-LGPL-2.1.txt'
    'LICENSE-libpng.txt'
    'LICENSE-newlib.txt'
    'LICENSE-Opus.txt'
    'LICENSE-pthread-embedded-vita.txt'
    'LICENSE-taiHEN.txt'
    'LICENSE-vita2d.txt'
    'LICENSE-vita-headers.txt'
    'LICENSE-zlib.txt'
)
$inCartella = @(Get-ChildItem -LiteralPath "$root\third_party\licenze" -File | ForEach-Object { $_.Name })
$citati = @([regex]::Matches([IO.File]::ReadAllText("$root\THIRD_PARTY.md"), '`(LICENSE-[A-Za-z0-9._-]+\.txt)`') |
    ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique | Where-Object { $_ -cne 'LICENSE-Apache-2.0.txt' })
$male = @($testiLicenze | Where-Object { $inCartella -cnotcontains $_ } | ForEach-Object { "$_ manca in third_party\licenze" })
$male += @($inCartella | Where-Object { $testiLicenze -cnotcontains $_ } | ForEach-Object { "$_ non e' in `$testiLicenze" })
$male += @($testiLicenze | Where-Object { $citati -cnotcontains $_ } | ForEach-Object { "$_ non e' in THIRD_PARTY.md" })
$male += @($citati | Where-Object { $testiLicenze -cnotcontains $_ } | ForEach-Object { "$_, citato in THIRD_PARTY.md, non e' in `$testiLicenze" })
if ($male) { throw "Testi delle licenze: $($male -join '; ')" }

# Icona della bolla e pagina delle due app: vita\sce_sys\client (Dreamware) e vita\sce_sys\aggiorna (Dreamware Update),
# con la stessa forma che hanno nel VPK. Un aggiornamento via rete non cambia mai sce_sys: quello che entra nel VPK
# resta sulla PSVITA finche' l'app non si reinstalla. O tutte o nessuna, e con -Uscita tutte; template.xml da solo non
# entra, perche' nomina due delle immagini.
$immagini = [ordered]@{
    'sce_sys/icon0.png'                     = '128x128'
    'sce_sys/pic0.png'                      = '960x544'
    'sce_sys/livearea/contents/bg.png'      = '840x500'
    'sce_sys/livearea/contents/startup.png' = '280x158'
}
$modelloPagina = 'sce_sys/livearea/contents/template.xml'
$cartellaImmagini = @{ 'dwclient' = 'client'; 'dwaggiorna' = 'aggiorna' }
$vociImmagini = @{ 'dwclient' = [ordered]@{}; 'dwaggiorna' = [ordered]@{} } # nome nel VPK -> file; vuoto = niente
$senzaImmagini = @()
foreach ($name in @('dwclient', 'dwaggiorna')) {
    $dove = "vita\sce_sys\$($cartellaImmagini[$name])"
    $file = [ordered]@{}
    foreach ($voce in (@($immagini.Keys) + $modelloPagina)) { $file[$voce] = "$root\$dove\" + ($voce.Substring(8) -replace '/', '\') }
    $assenti = @($immagini.Keys | Where-Object { -not (Test-Path -LiteralPath $file[$_]) })
    if ($assenti.Count -eq $immagini.Count) { $senzaImmagini += $dove; continue }
    if ($assenti) { throw "${dove}: mancano $(($assenti | ForEach-Object { $_.Substring(8) }) -join ', ') (o tutte le immagini o nessuna)" }
    if (-not (Test-Path -LiteralPath $file[$modelloPagina])) { throw "${dove}: manca $($modelloPagina.Substring(8))" }
    $node = [bool](Get-Command node -ErrorAction SilentlyContinue)
    if (-not $node) {
        # chi compila i sorgenti pubblicati ha immagini gia' controllate: Node serve per forza solo a chi pubblica
        if ($Uscita) { throw "-Uscita: per controllare le immagini di $dove serve Node (node nel PATH)" }
        Write-Warning "${dove}: immagini non controllate, manca Node (node nel PATH)"
    }
    foreach ($voce in $immagini.Keys) {
        if (-not $node) { break }
        # PNG a 8 bit con tavolozza e delle misure giuste: con gli altri l'installazione del VPK puo' fallire (0x8010113D)
        node "$PSScriptRoot\png_tavolozza.js" controlla $file[$voce] $immagini[$voce] | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "${dove}: $($voce.Substring(8)) non va bene (riga sopra)" }
    }
    $xml = [xml][IO.File]::ReadAllText($file[$modelloPagina])
    foreach ($nodo in $xml.SelectNodes('//image | //startup-image')) {
        if (@('bg.png', 'startup.png') -cnotcontains $nodo.InnerText) { throw "${dove}: template.xml nomina $($nodo.InnerText), che nel VPK non c'e'" }
    }
    $vociImmagini[$name] = $file
}
if ($senzaImmagini -and -not $Uscita) {
    Write-Host "Nessuna immagine in $($senzaImmagini -join ' e '): bolla e pagina di serie (con -Uscita sono obbligatorie)"
}

if ($Uscita) {
    # prima della build, e tutte insieme le cose che mancano
    $mancano = @()
    if ($senzaImmagini) { $mancano += "le immagini di bolla e pagina ($($senzaImmagini -join ' e '))" }
    $indirizzoStabile = Leggi-IndirizzoStabile
    if (-not $indirizzoStabile) { $mancano += "l'indirizzo del canale stabile (dw_ota_canale_repo in core\src\ota_piano.c)" }
    if (-not (Test-Path "$root\chiavi\ota-principale.pub.pem")) { $mancano += 'la chiave principale (chiavi\ota-principale.pub.pem)' }
    # senza la riserva, persa o rubata la principale, questa versione non si aggiorna piu' e non riceve la revoca
    if (-not (Test-Path "$root\chiavi\ota-riserva.pub.pem")) { $mancano += 'la chiave di riserva (chiavi\ota-riserva.pub.pem)' }
    if ($mancano) { throw "-Uscita: non e' una build da pubblicare. Mancano: $($mancano -join '; ')" }
    # sotto la 10 no: una PSVITA delle prove ha gia' visto la 5 o la 6 e rifiuterebbe l'aggiornamento dopo
    if ([IO.File]::ReadAllText("$root\CMakeLists.txt") -cnotmatch '(?m)^set\(DW_SERIE ([0-9]+)\)') { throw 'DW_SERIE non trovata nel CMakeLists.txt' }
    if ([int]$Matches[1] -lt 10) { throw "-Uscita: DW_SERIE $($Matches[1]) nel CMakeLists.txt: la 1.0 e' la serie 10, poi sempre piu' alta" }
}
if ($Pubblica) { $sviluppo = 'OFF' } else { $sviluppo = 'ON' }
if ($serieDiProva) { $serieCmake = "$ProvaSerie" } else { $serieCmake = '' }
if ($ProvaAggiorna) { $aggiornaCmake = 'ON' } else { $aggiornaCmake = 'OFF' }
if ($ProvaFormato) { $formatoCmake = "$ProvaFormato" } else { $formatoCmake = '' }
# Build riproducibile: __DATE__ e __TIME__ (data minima plausibile dell'orologio in tls_vita.c e
# https.c) dall'ora dell'ultimo commit invece che da oggi. Sempre ricalcolata: un
# SOURCE_DATE_EPOCH rimasto nella finestra non conta; un altro valore solo con -SourceDateEpoch.
if ($SourceDateEpoch) {
    $epoch = $SourceDateEpoch
} else {
    # fuori da un checkout git scrive su stderr: con 'Stop' PowerShell 5.1 si fermerebbe su
    # quella riga, prima del messaggio qui sotto
    $ErrorActionPreference = 'Continue'
    $epoch = (git -C $root log -1 --format=%ct 2>$null)
    $gitOk = ($LASTEXITCODE -eq 0)
    $ErrorActionPreference = 'Stop'
    if (-not $gitOk -or -not $epoch) {
        throw "Ora dell'ultimo commit non letta (git). Senza git: -SourceDateEpoch <secondi Unix della data del tag>"
    }
}
$env:SOURCE_DATE_EPOCH = "$epoch".Trim()
if ($env:SOURCE_DATE_EPOCH -notmatch '^[0-9]+$') { throw "SOURCE_DATE_EPOCH non valido: $env:SOURCE_DATE_EPOCH" }
# __DATE__ non e' una dipendenza di ninja: con un'epoca nuova (commit nuovo) una build incrementale
# terrebbe la data vecchia. Epoca diversa dal giro prima, o non nota: build da capo.
$fileEpoca = Join-Path $BuildDir 'source_date_epoch.txt'
$daCapo = $true
if (Test-Path $fileEpoca) { $daCapo = ([IO.File]::ReadAllText($fileEpoca).Trim() -ne $env:SOURCE_DATE_EPOCH) }
$come = 'incrementale'
if ($daCapo) { $come = 'da capo' }
$quale = 'di sviluppo'
if ($Pubblica) { $quale = 'PUBBLICA' }
if ($Uscita) { $quale = "PUBBLICA da pubblicare ($indirizzoStabile)" }
if ($serieDiProva) { $quale = "di PROVA, serie $ProvaSerie" }
if ($ProvaFormato) { $quale += ", formato dei dati $ProvaFormato dichiarato" }
if ($ProvaDwps) { $quale += ", dwps $ProvaDwps" }
if ($ProvaDwboot) { $quale += ", dwboot $ProvaDwboot" }
Write-Host "build $quale in $BuildDir (SOURCE_DATE_EPOCH $env:SOURCE_DATE_EPOCH, $come)"
# Mbed TLS 3.6.8 nostra, in build-mbedtls\vita: la prima volta scripts\mbedtls.ps1 la scarica (SHA-256 controllata) e la
# compila. Quella di VitaSDK (3.6.5) non si usa piu': CMake si ferma se la versione non e' quella giusta
& "$PSScriptRoot\mbedtls.ps1"
if ($LASTEXITCODE -ne 0) { throw 'Mbed TLS non pronta (scripts\mbedtls.ps1)' }
$toolchain = ($env:VITASDK -replace '\\', '/') + '/share/vita.toolchain.cmake'
cmake -S $root -B $BuildDir -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$toolchain" "-DDW_SVILUPPO=$sviluppo" `
    "-DDW_PROVA_SERIE=$serieCmake" "-DDW_PROVA_AGGIORNA=$aggiornaCmake" `
    "-DDW_PROVA_DWPS=$ProvaDwps" "-DDW_PROVA_DWBOOT=$ProvaDwboot" "-DDW_PROVA_FORMATO=$formatoCmake" `
    '-DDW_REPO_PROVA='
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
if ($daCapo) { cmake --build $BuildDir --clean-first } else { cmake --build $BuildDir }
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
[IO.File]::WriteAllText($fileEpoca, $env:SOURCE_DATE_EPOCH)

# Byte di un plugin cambiati = numero alzato (plugins\impronte.txt): un errore ferma la build pubblica
& "$PSScriptRoot\controlla-plugin.ps1" -Cartella "$BuildDir\vita" -Pubblica:$Pubblica `
    -ProvaDwps:([bool]$ProvaDwps) -ProvaDwboot:([bool]$ProvaDwboot)

# Parole degli strumenti di prova (tappa 4: vita/otaprova/otaprova_tappa4.h; tappa 6: aggfinto e otaprova
# scarica; diario di rete: vita/client/diario_rete.c), repository di prova e chiave pubblica di prova: mai nei
# programmi della build pubblica. Si cerca nei .velf, perche' dentro i .self il programma e' compresso. "guasto" da solo no: c'e' gia' in un messaggio del
# microfono. Nella build di sviluppo chiave e parole devono esserci: se non si trovano, il controllo non vede
# piu' niente. Con -Uscita ci devono essere anche l'indirizzo del canale stabile e le due chiavi.
$chiaveProva = Leggi-Chiave 'ota-prova'
$paroleProva = @('interrompi', 'otaprova_installa', 'otaprova_guasto', 'otaprova_agg_guasto', 'agg-guasto', 'misura4', 'misura-agg', 'toastcentro',
    'aggfinto', 'otaprova scarica', 'otaprova_diario', 'otaprova diario', 'dw_dia_',
    # strumenti di sviluppo di Dreamware (DW_STRUMENTI, vita/CMakeLists.txt): comandi e registro dal PC, misure, file
    'otaprova', 'dreamware-ota-prova', 'latplay', 'dectest', 'asynctest', 'playpsn', 'psnfake', 'netfake', 'micrec',
    'impuri', 'pwrlock', 'rekeyprev', 'menuprev', 'crashavvio', 'prova2d', 'tlscheck', '# fatto', 'DRMWPROBE',
    'retro_mappa', 'debug_wd', 'DA_FARE', 'provadito', 'provatrascina', 'retefinta',
    # le loro funzioni e variabili: si trovano anche se un comando cambia nome
    'dwl_start', 'dwl_take_command', 'watchdog_thread', 'uig_capture', 'dwi_inject', 'dwm_record', 'g_bat_fake', 'g_net_fake',
    # senza queste due nessuna porta TCP puo' aspettare un collegamento (il server della 9960 e' in devlink.c)
    'sceNetListen', 'sceNetAccept')
# Anche il repository delle prove: sta in locale.txt, quindi nei sorgenti non c'e' una parola da cercare
if ($repoProva) { $paroleProva += $repoProva }
# Le prove dei segreti sigillati: per ora non ci sono neanche nella build di sviluppo, quindi li' non si cercano
$paroleNonAncora = @('dreamware-sigillo-prova')
# Mai, neanche nella build di sviluppo: il file con la risposta decifrata della PS5 alla registrazione (chiavi in chiaro)
$paroleMai = @('regist-')
# Solo per Dreamware Aggiornamento: le prove (prove.c), la cartella di prova, la rete, che serve solo al registro
# dal PC, e le righe di registro sui comandi del PC ("dal PC"). sceNetRecv, sceNetSend e sceNetSocketClose ci sono sempre: li tiene la libreria C per read, write
# e close, senza sceNetInit non fanno niente.
$paroleAggiorna = @('otaprova', 'dreamware-ota-prova', 'prova2d', 'sceNetInit', 'sceNetCtl', 'sceNetListen', 'sceNetAccept', 'dal PC')
if ($Uscita) { $chiaviUscita = [ordered]@{ 'la chiave principale' = (Leggi-Chiave 'ota-principale'); 'la chiave di riserva' = (Leggi-Chiave 'ota-riserva') } }
foreach ($name in @('dwclient', 'dwaggiorna')) {
    # "otaprova.self" non conta: e' un nome dell'elenco dei manifesti (core, ota_manifesto.c e ota_installa.c)
    $dati = $latino.GetString([IO.File]::ReadAllBytes("$BuildDir\vita\$name.velf")).Replace('otaprova.self', '')
    $chiaveC = ($dati.IndexOf($chiaveProva, [StringComparison]::Ordinal) -ge 0)
    foreach ($p in $paroleMai) {
        if ($dati.IndexOf($p, [StringComparison]::Ordinal) -ge 0) { throw "${name}: contiene `"$p`", vietata in tutte le build" }
    }
    # Mbed TLS: la 3.6.8 di scripts\mbedtls.ps1, mai la 3.6.5 di VitaSDK. I nomi dei suoi file restano nei messaggi di debug
    # del TLS, quindi si vedono solo in Dreamware: Dreamware Update usa solo la crittografia
    if ($dati.IndexOf('mbedtls-3.6.5/', [StringComparison]::Ordinal) -ge 0) { throw "${name}: contiene Mbed TLS 3.6.5 di VitaSDK" }
    if ($name -eq 'dwclient' -and $dati.IndexOf('mbedtls-3.6.8/library/', [StringComparison]::Ordinal) -lt 0) {
        throw 'dwclient: Mbed TLS 3.6.8 non trovata nel programma'
    }
    if ($name -eq 'dwaggiorna') {
        foreach ($p in $paroleAggiorna) {
            $trovata = ($dati.IndexOf($p, [StringComparison]::Ordinal) -ge 0)
            if ($Pubblica -and $trovata) {
                throw "dwaggiorna: la build pubblica contiene `"$p`" (prove o rete fuori da #if DW_AGG_SVILUPPO?)"
            }
            if (-not $Pubblica -and -not $trovata) {
                Write-Warning "dwaggiorna: `"$p`" non trovata nella build di sviluppo: per questa parola il controllo della build pubblica non vale"
            }
        }
    }
    if ($Pubblica) {
        if ($chiaveC) { throw "${name}: la build pubblica contiene la chiave OTA di prova" }
        foreach ($p in ($paroleProva + $paroleNonAncora)) {
            if ($dati.IndexOf($p, [StringComparison]::Ordinal) -ge 0) {
                throw "${name}: la build pubblica contiene `"$p`" (strumenti di prova fuori da #if DW_STRUMENTI, DW_BUILD_SVILUPPO o DW_AGG_SVILUPPO?)"
            }
        }
        if ($Uscita) {
            foreach ($k in $chiaviUscita.Keys) {
                if ($dati.IndexOf($chiaviUscita[$k], [StringComparison]::Ordinal) -lt 0) { throw "-Uscita: in $name non c'e' $($k): non saprebbe controllare un aggiornamento firmato con quella" }
            }
            # con lo zero che chiude il testo: un indirizzo piu' lungo non vale
            if ($name -eq 'dwclient' -and $dati.IndexOf("$indirizzoStabile`0", [StringComparison]::Ordinal) -lt 0) {
                throw "-Uscita: in $name non c'e' l'indirizzo del canale stabile ($indirizzoStabile)"
            }
        }
    } elseif ($name -eq 'dwclient') {
        if (-not $chiaveC) {
            Write-Warning 'dwclient: chiave OTA di prova non trovata nella build di sviluppo: il controllo della build pubblica non vale'
        }
        foreach ($p in $paroleProva) {
            if ($dati.IndexOf($p, [StringComparison]::Ordinal) -lt 0) {
                Write-Warning "dwclient: `"$p`" non trovata nella build di sviluppo: per questa parola il controllo della build pubblica non vale"
            }
        }
    }
    $dati = $null
}
if ($Pubblica) { Write-Host 'Controllo della build pubblica: niente chiave, repository o strumenti di prova, nessuna porta TCP in attesa; niente rete in dwaggiorna' }
if ($Uscita) {
    Write-Host "Controllo per l'uscita: ci sono le chiavi principale e di riserva e l'indirizzo del canale stabile, $indirizzoStabile"
    # da versione.txt, il file che va nei due VPK
    $v = @([IO.File]::ReadAllLines("$BuildDir\vita\versione.txt") | Where-Object { $_ -cmatch '^(versione|serie|formato_dati)=' })
    Write-Host "Si pubblica: $($v -join ', ')"
}
foreach ($name in @('dwclient', 'dwaggiorna')) {
    Write-Host ('{0}.self: {1} byte' -f $name, (Get-Item -LiteralPath "$BuildDir\vita\$name.self").Length)
}

# I due VPK. Un VPK e' uno zip: vita-pack-vpk ci mette sce_sys/param.sfo ed eboot.bin, il resto si aggiunge qui (non lo
# fa CMake: l'opzione FILE di vita_create_vpk non regge i percorsi con spazi). Ogni volta da capo, cosi' non resta niente
# di una build di prima, sempre nello stesso ordine e con la stessa data, quella del commit (in UTC, per non dipendere
# dal fuso orario): dallo stesso sorgente esce lo stesso VPK, byte per byte, e chi vuole puo' rifarlo e confrontarlo.
# Un file che manca ferma la build.
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
function Componi-Vpk([string]$vpk, $voci) {
    if (-not (Test-Path -LiteralPath $vpk)) { throw "VPK non trovato: $vpk" }
    $data = [DateTimeOffset]::FromUnixTimeSeconds([int64]$env:SOURCE_DATE_EPOCH)
    $z = [System.IO.Compression.ZipFile]::Open($vpk, 'Update')
    try {
        foreach ($e in @($z.Entries)) {
            if (@('sce_sys/param.sfo', 'eboot.bin') -ccontains $e.FullName) { $e.LastWriteTime = $data } else { $e.Delete() }
        }
        foreach ($nome in $voci.Keys) {
            if (-not (Test-Path -LiteralPath $voci[$nome])) { throw "$(Split-Path -Leaf $vpk): manca $($voci[$nome]), che va in $nome" }
            $e = [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, $voci[$nome], $nome)
            $e.LastWriteTime = $data
        }
    } finally {
        $z.Dispose()
    }
}

# In tutti e due: versione.txt (generato da CMake dai tre set() del CMakeLists.txt principale), che e' la versione vera
# dell'app installata, perche' il param.sfo sulla console cambia solo con un'installazione del VPK, non con il deploy
# ne' con gli aggiornamenti; e le licenze: quella di Dreamware, l'elenco dei componenti di altri (THIRD_PARTY.md) e i
# loro testi. I nomi di licenses/ devono andare bene anche per gli aggiornamenti (dw_ota_nome_ammesso e al massimo 32
# file per app: core\tests\test_ota.c).
$comuni = [ordered]@{
    'versione.txt'                    = "$BuildDir\vita\versione.txt"
    'licenses/LICENSE-Dreamware.txt'  = "$root\LICENSE"
    'licenses/THIRD_PARTY.md'         = "$root\THIRD_PARTY.md"
    'licenses/LICENSE-Apache-2.0.txt' = "$root\third_party\openssl\LICENSE.txt"
}
foreach ($nome in $testiLicenze) { $comuni["licenses/$nome"] = "$root\third_party\licenze\$nome" }

# Dreamware Aggiornamento (DRMW00002, "Dreamware Update" per l'utente): solo licenze e versione.txt, niente plugin,
# font, certificati ne' programma di prova
$voci = $vociImmagini['dwaggiorna']
foreach ($nome in $comuni.Keys) { $voci[$nome] = $comuni[$nome] }
Componi-Vpk "$BuildDir\vita\dwaggiorna.vpk" $voci

# La sua copia per il VPK di Dreamware, in update/: l'utente installa solo dreamware.vpk, e Dreamware installa l'altra app se
# manca (vita\client\installa_update.h). E' il VPK appena fatto, con head.bin. Non e' fra i file degli aggiornamenti via rete:
# rilascio.ps1 la salta.
$copiaUpdate = [ordered]@{}
if (Get-Command node -ErrorAction SilentlyContinue) {
    node "$PSScriptRoot\copia-update.js" "$BuildDir\vita\dwaggiorna.vpk" "$BuildDir\vita\update" 'DRMW00002'
    if ($LASTEXITCODE -ne 0) { throw 'Copia di Dreamware Update per dwclient.vpk non riuscita (riga sopra)' }
    foreach ($nome in @('dreamware-update.vpk', 'dreamware-update.txt')) { $copiaUpdate["update/$nome"] = "$BuildDir\vita\update\$nome" }
} elseif ($Uscita) {
    throw '-Uscita: per la copia di Dreamware Update dentro dwclient.vpk serve Node (node nel PATH)'
} else {
    Write-Warning 'dwclient.vpk senza la copia di Dreamware Update, manca Node (node nel PATH): va installato a mano anche dwaggiorna.vpk'
}

# Dreamware (DRMW00001): i plugin (kernel dwps, d'avvio dwboot), il font, i certificati e la copia di Dreamware Update; solo
# nella build di sviluppo anche il programma di prova delle prove OTA (otaprova.self)
$voci = $vociImmagini['dwclient']
$voci['dwps.skprx'] = "$BuildDir\vita\dwps.skprx"
$voci['dwboot.suprx'] = "$BuildDir\vita\dwboot.suprx"
if (-not $Pubblica) { $voci['otaprova.self'] = "$BuildDir\vita\otaprova.self" }
foreach ($nome in $comuni.Keys) { $voci[$nome] = $comuni[$nome] }
$voci['licenses/OFL-IBMPlexSans.txt'] = "$root\third_party\fonts\ibm-plex-sans\OFL.txt"
# font dei titoli (IBM Plex Sans, SIL OFL 1.1), letto da app0:fonts/
$voci['fonts/IBMPlexSans.ttf'] = "$root\third_party\fonts\ibm-plex-sans\IBMPlexSans.ttf"
# certificati CA dei server PSN (gioco fuori casa), letti da app0:certs/ (vita/common/tls_vita.h)
$voci['certs/psn-ca.pem'] = "$root\third_party\ca-certs\psn-ca.pem"
# radici dei server delle Release di GitHub (aggiornamenti OTA; aggiornabili via OTA)
$voci['certs/ota-ca.pem'] = "$root\third_party\ca-certs\ota-ca.pem"
foreach ($nome in $copiaUpdate.Keys) { $voci[$nome] = $copiaUpdate[$nome] }
Componi-Vpk "$BuildDir\vita\dwclient.vpk" $voci

# Elenco chiuso dei file dei due VPK: uno in piu', in meno o doppio ferma la build pubblica (in quella di sviluppo e' un
# avviso). Chi aggiunge un file vero lo scrive anche qui: in $vociComuni se va in tutti e due, se no nella riga della sua
# app. I testi delle licenze hanno gia' il loro elenco controllato ($testiLicenze), le immagini ci sono tutte o nessuna.
$vociComuni = @(
    'sce_sys/param.sfo'
    'eboot.bin'
    'versione.txt'
    'licenses/LICENSE-Dreamware.txt'
    'licenses/THIRD_PARTY.md'
    'licenses/LICENSE-Apache-2.0.txt'
) + @($testiLicenze | ForEach-Object { "licenses/$_" })
$vociAmmesse = @{
    'dwclient'   = $vociComuni + @(
        'dwps.skprx'
        'dwboot.suprx'
        'licenses/OFL-IBMPlexSans.txt'
        'fonts/IBMPlexSans.ttf'
        'certs/psn-ca.pem'
        'certs/ota-ca.pem'
    )
    'dwaggiorna' = $vociComuni
}
# la copia di Dreamware Update: tutti e due i file o, senza Node, nessuno
if ($copiaUpdate.Count) { $vociAmmesse['dwclient'] += @('update/dreamware-update.vpk', 'update/dreamware-update.txt') }
if (-not $Pubblica) { $vociAmmesse['dwclient'] += 'otaprova.self' }
foreach ($name in @('dwclient', 'dwaggiorna')) {
    if ($senzaImmagini -notcontains "vita\sce_sys\$($cartellaImmagini[$name])") { $vociAmmesse[$name] += @($immagini.Keys) + $modelloPagina }
    $z = [System.IO.Compression.ZipFile]::OpenRead("$BuildDir\vita\$name.vpk")
    $dentro = @($z.Entries | ForEach-Object { $_.FullName })
    $z.Dispose()
    $male = @($dentro | Where-Object { $vociAmmesse[$name] -cnotcontains $_ } | ForEach-Object { "$_ in piu'" })
    $male += @($vociAmmesse[$name] | Where-Object { $dentro -cnotcontains $_ } | ForEach-Object { "$_ manca" })
    $male += @($dentro | Group-Object -CaseSensitive | Where-Object { $_.Count -gt 1 } | ForEach-Object { "$($_.Name) doppio" })
    if ($male) {
        $testo = "$name.vpk: file diversi dall'elenco chiuso di scripts\build-vita.ps1 (`$vociAmmesse): $($male -join ', ')"
        if ($Pubblica) { throw $testo }
        Write-Warning $testo
    } else {
        Write-Host "$name.vpk: $($dentro.Count) file, quelli dell'elenco"
    }
}
exit 0
