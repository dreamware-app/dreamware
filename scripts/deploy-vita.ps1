# SPDX-License-Identifier: AGPL-3.0-or-later
# Installa (o aggiorna) un'app sulla Vita via vitacompanion e la lancia.
#  - FTP sulla porta 1337, comandi sulla 1338 (vitacompanion).
#  - Prima installazione: carica il VPK estratto in ux0:data/dreamware/<TITLEID> e
#    lo promuove (comando "promote"). Aggiornamenti: chiude l'app, sostituisce
#    eboot.bin, versione.txt e gli altri file dell'app (mai sce_sys: il param.sfo
#    resta quello dell'installazione, la versione vera e' versione.txt) e la rilancia.
#  - Dreamware Aggiornamento (DRMW00002): solo aggiornamenti (la prima installazione
#    si fa a mano con VitaShell, docs/DA_FARE.md: "promote" passerebbe da
#    ux0:data/dreamware/, la cartella dei segreti) e mai lancio (la apre Dreamware con
#    "otaprova seconda ..."). Non aggiornarla mentre e' aperta: il quit la chiude a
#    meta' prova. Titolo o versione nuovi nel param.sfo richiedono di nuovo VitaShell.
# Uso:  powershell -ExecutionPolicy Bypass -File scripts\deploy-vita.ps1 [-VitaIp INDIRIZZO]
#       powershell -ExecutionPolicy Bypass -File scripts\deploy-vita.ps1 -TitleId DRMW00001
#       powershell -ExecutionPolicy Bypass -File scripts\deploy-vita.ps1 -TitleId DRMW00002
#  -VitaIp: l'indirizzo della PSVITA; senza, vita_ip di locale.txt (locale.esempio.txt).
#  -SoloFtp: senza comandi (porta 1338), per quando vitacompanion non c'e': PSVITA accesa tenendo L, FTP di
#   VitaShell. Solo aggiornamenti, con l'app chiusa a mano prima; alla fine si apre a mano.
#  -FormatoPiuBasso: manda anche un'app che scrive i dati in un formato piu' vecchio di quella installata. Senza, lo
#   script si ferma: l'app vecchia non leggerebbe chiavi e accesso PSN, e si rifarebbero PIN e QR.
#  -Vpk di serie per -TitleId: DRMW00001 dwclient.vpk, DRMW00002 dwaggiorna.vpk,
#   altrimenti dwprobe.vpk (in build-vita\vita).
param(
    [string]$VitaIp = '',
    [string]$TitleId = 'DRMWPROBE',
    [string]$Vpk = '',
    [switch]$Reinstall,
    [switch]$NoLaunch,
    [switch]$SoloFtp,
    [switch]$FormatoPiuBasso
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
. "$PSScriptRoot\locale.ps1"
$VitaIp = Trova-VitaIp $VitaIp
if (-not $Vpk) {
    $vpkName = switch ($TitleId) {
        'DRMW00001' { 'dwclient.vpk' }
        'DRMW00002' { 'dwaggiorna.vpk' }
        default { 'dwprobe.vpk' }
    }
    $Vpk = Join-Path $root "build-vita\vita\$vpkName"
}
if (-not (Test-Path $Vpk)) { throw "VPK non trovato: $Vpk (prima: scripts\build-vita.ps1)" }

function Send-VitaCommand([string]$cmd) {
    $client = New-Object System.Net.Sockets.TcpClient
    try {
        $client.Connect($VitaIp, 1338)
        $stream = $client.GetStream()
        $bytes = [System.Text.Encoding]::ASCII.GetBytes("$cmd`n")
        $stream.Write($bytes, 0, $bytes.Length)
        $stream.ReadTimeout = 4000
        $buf = New-Object byte[] 4096
        $text = ''
        try {
            while (($n = $stream.Read($buf, 0, $buf.Length)) -gt 0) {
                $text += [System.Text.Encoding]::ASCII.GetString($buf, 0, $n)
            }
        } catch [System.IO.IOException] { }  # timeout di lettura: risposta finita
        return $text.Trim()
    } finally {
        $client.Close()
    }
}

function Send-Ftp([string]$local, [string]$remote) {
    & curl.exe -sS --ftp-create-dirs -T $local "ftp://${VitaIp}:1337/$remote"
    if ($LASTEXITCODE -ne 0) { throw "FTP fallito ($LASTEXITCODE): $remote" }
}

# formato_dati di un versione.txt. 1 se la riga non c'e' o non e' un numero: e' il formato delle versioni di prima.
function Leggi-FormatoDati($righe) {
    foreach ($r in @($righe)) { if ("$r" -match '^\s*formato_dati=(\d{1,4})\s*$') { return [int]$Matches[1] } }
    return 1
}

# Estrae il VPK (e' uno zip) in una cartella di lavoro.
$work = Join-Path $root "build-vita\deploy\$TitleId"
if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Force $work | Out-Null
$zip = Join-Path $root "build-vita\deploy\$TitleId.zip"
Copy-Item $Vpk $zip -Force
Expand-Archive -Path $zip -DestinationPath $work -Force
Remove-Item $zip

# Installata? (la cartella dell'app esiste)
# (-s senza -S: nessun messaggio su stderr, che PowerShell 5.1 trasformerebbe in eccezione)
& curl.exe -s --list-only "ftp://${VitaIp}:1337/ux0:/app/$TitleId/" | Out-Null
$installed = ($LASTEXITCODE -eq 0) -and -not $Reinstall
if ($TitleId -eq 'DRMW00002' -and -not $installed) {
    # il ramo promote caricherebbe i file in ux0:data/dreamware/, la cartella dei segreti
    throw "Prima installazione di DRMW00002: va fatta a mano con VitaShell (il VPK, come nella guida); questo script la aggiorna dopo"
}

if ($SoloFtp -and -not $installed) {
    throw "${TitleId}: non installata, o FTP che non risponde. Con -SoloFtp niente prima installazione (serve il comando promote)"
}

# Il formato dei dati non scende mai per sbaglio (docs/FIRMA.md, 6.1). Prima di mandare qualunque cosa.
if (@('DRMW00001', 'DRMW00002') -ccontains $TitleId) {
    $remoto = & curl.exe -s "ftp://${VitaIp}:1337/ux0:/app/$TitleId/versione.txt"
    $esito = $LASTEXITCODE
    # 78 e 19: il file non c'e' (app non installata, o piu' vecchia di versione.txt)
    if ($esito -ne 0 -and $esito -ne 78 -and $esito -ne 19 -and $installed) {
        throw "versione.txt di $TitleId non si legge dalla PSVITA (curl $esito): non mando niente"
    }
    $daPsvita = if ($esito -eq 0) { Leggi-FormatoDati $remoto } else { 1 }
    $versioneVpk = Join-Path $work 'versione.txt'
    $daVpk = if (Test-Path $versioneVpk) { Leggi-FormatoDati (Get-Content -LiteralPath $versioneVpk) } else { 1 }
    if ($daVpk -lt $daPsvita -and -not $FormatoPiuBasso) {
        throw "Sulla PSVITA c'e' $TitleId con i dati nel formato $daPsvita, il VPK usa il ${daVpk}: non leggerebbe chiavi e accesso PSN. Se va bene cosi', -FormatoPiuBasso"
    }
}

if (-not $SoloFtp) { Write-Host "vitacompanion: $(Send-VitaCommand 'version')" }
if ($installed) {
    Write-Host "Aggiorno $TitleId..."
    if ($TitleId -eq 'DRMW00001') {
        # il plugin d'avvio riapre Dreamware se si chiude: non durante l'aggiornamento
        # (Dreamware cancella questo file quando riparte)
        $skip = Join-Path $work 'autoboot.skip'
        Set-Content -Path $skip -Value '1' -Encoding ascii
        Send-Ftp $skip "ux0:/data/dreamware/autoboot.skip"
        Remove-Item $skip
    }
    if (-not $SoloFtp) {
        Send-VitaCommand "quit $TitleId" | Out-Null
        Start-Sleep -Milliseconds 800
    }
    Send-Ftp (Join-Path $work 'eboot.bin') "ux0:/app/$TitleId/eboot.bin"
    # versione.txt nella radice (DRMW00001 e DRMW00002): la versione vera dell'app, perche' il
    # param.sfo (sce_sys) qui non si manda e sulla console resta quello dell'installazione
    $versione = Join-Path $work 'versione.txt'
    if (Test-Path $versione) { Send-Ftp $versione "ux0:/app/$TitleId/versione.txt" }
    # plugin kernel dell'app (es. dwps.skprx): un plugin gia' caricato resta in
    # memoria fino al riavvio della Vita, la versione nuova vale da li'
    Get-ChildItem $work -Filter *.skprx | ForEach-Object { Send-Ftp $_.FullName "ux0:/app/$TitleId/$($_.Name)" }
    # plugin d'avvio (dwboot.suprx): lo carica SceShell all'accensione, la versione
    # nuova vale dal riavvio successivo
    Get-ChildItem $work -Filter *.suprx | ForEach-Object { Send-Ftp $_.FullName "ux0:/app/$TitleId/$($_.Name)" }
    # programmi di prova nella radice dell'app (es. otaprova.self, solo sviluppo)
    Get-ChildItem $work -Filter *.self | ForEach-Object { Send-Ftp $_.FullName "ux0:/app/$TitleId/$($_.Name)" }
    # file dell'app nelle sottocartelle (font dei titoli in fonts/, licenze in licenses/,
    # certificati CA dei server PSN in certs/, copia di Dreamware Update in update/)
    foreach ($sub in @('fonts', 'licenses', 'certs', 'update')) {
        $dir = Join-Path $work $sub
        if (Test-Path $dir) {
            Get-ChildItem -File $dir | ForEach-Object { Send-Ftp $_.FullName "ux0:/app/$TitleId/$sub/$($_.Name)" }
        }
    }
} else {
    Write-Host "Prima installazione di $TitleId..."
    $dst = "ux0:/data/dreamware/$TitleId"
    Get-ChildItem -Recurse -File $work | ForEach-Object {
        $rel = $_.FullName.Substring($work.Length + 1) -replace '\\', '/'
        Send-Ftp $_.FullName "$dst/$rel"
    }
    $r = Send-VitaCommand "promote ux0:data/dreamware/$TitleId"
    Write-Host "promote: $r"
}
if ($SoloFtp) {
    Write-Host 'File mandati, nessun comando (-SoloFtp). I plugin nuovi valgono dal prossimo riavvio della PSVITA'
} elseif ($TitleId -eq 'DRMW00002') {
    Write-Host "DRMW00002 non si lancia da qui: la apre Dreamware (otaprova seconda ...)"
} elseif (-not $NoLaunch) {
    $r = Send-VitaCommand "launch $TitleId"
    Write-Host "launch: $r"
}
