# SPDX-License-Identifier: AGPL-3.0-or-later
# Pacchetto d'aggiornamento VERO per le prove d'installazione (piano_tappa4.md, sezione 16). SOLO SVILUPPO:
# mai GitHub, mai la PSVITA di tutti i giorni. Al contrario di pubblica-prova.ps1 (file finti) qui ci sono i
# programmi veri di due build di sviluppo: quella installata (-Base) e quella con la serie N.
#
# Prima:  powershell -ExecutionPolicy Bypass -File scripts\build-vita.ps1
#         powershell -ExecutionPolicy Bypass -File scripts\build-vita.ps1 -ProvaSerie 12 -ProvaAggiorna
# Uso:    powershell -ExecutionPolicy Bypass -File scripts\prova-locale.ps1 -Serie 12 [-Base build-vita]
#             [-Nuova build-vita-serie12] [-ProvaFormato N] [-Chiave FILE.key.pem] [-Carica [-VitaIp INDIRIZZO]]
# Cosa fa:
#  1. rilascio.ps1 sulle due build: <build>\rilascio\dreamware e \aggiorna;
#  2. dwcli ota-manifesto (canale prova, tag locale-N, da_serie_minima = serie della base), firma con la chiave
#     di prova (solo il percorso passato a openssl, dal suo posto) e dwcli ota-verifica: "pronto da pubblicare";
#  3. <nuova>\locale: manifest.txt, manifest.sig e solo i file diversi dalla base, cioe' quello che lo
#     scaricamento vero metterebbe in ux0:data/dreamware-ota/scarico;
#  4. con -Carica: svuota quella cartella sulla PSVITA di sviluppo e ci carica il pacchetto via FTP (porta 1337,
#     vitacompanion; -VitaIp, se no vita_ip di locale.txt). Si ferma se c'e' un aggiornamento aperto (giornale in una fase diversa da OK).
# Poi, dal PC: "otaprova scarica locale salva=1" (verifica e scrive pronto.txt), "otaprova installa".
#  -Base e -Nuova: cartelle di build, anche relative alla cartella del progetto. La base deve essere la build
#   installata sulla PSVITA: i file uguali non si caricano e il client li confronta con quelli installati.
#   Varianti di prova dei plugin (build-vita.ps1 -ProvaDwps, -ProvaDwboot): -Nuova con la loro cartella.
#  -ProvaFormato N: la build nuova deve dichiarare il formato dei dati N (build-vita.ps1 -ProvaFormato N); senza -Nuova
#   la cartella e' build-vita-serieN-fN. Il manifesto lo riprende da versione.txt. Un formato piu' basso di quello della
#   base si prepara lo stesso, con un avviso: e' la prova del rifiuto.
#  -Extra N (0 di serie, al massimo 8): in piu' N file di testo nuovi in dreamware/licenses e uno in
#   aggiorna/licenses (prova-locale-*.txt), perche' fra le due build cambiano solo eboot.bin e versione.txt:
#   servono alle prove "a meta' dei file" e ai file nuovi. Il ritorno indietro li toglie; dopo una conferma
#   restano installati (innocui) finche' l'app non si reinstalla.
param(
    [Parameter(Mandatory = $true)][int]$Serie,
    [string]$Base = 'build-vita',
    [string]$Nuova = '',
    [ValidateRange(0, 9999)][int]$ProvaFormato = 0,
    [ValidateRange(0, 8)][int]$Extra = 0,
    [string]$Chiave = '',
    [switch]$Carica,
    [string]$VitaIp = ''
)
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$openssl = 'C:\Program Files\Git\mingw64\bin\openssl.exe'
$dwcli = Join-Path $root 'build\pc\dwcli.exe'
$pubProva = Join-Path $root 'chiavi\ota-prova.pub.pem'
if (Test-Path 'C:\msys64\ucrt64\bin') { $env:PATH = "C:\msys64\ucrt64\bin;$env:PATH" } # DLL di dwcli
try { [Console]::OutputEncoding = [Text.Encoding]::UTF8 } catch { } # i testi di dwcli sono in UTF-8
$app = @('dreamware', 'aggiorna')

. "$PSScriptRoot\locale.ps1"
if ($Carica) { $VitaIp = Trova-VitaIp $VitaIp }
if (-not $Nuova) {
    $Nuova = "build-vita-serie$Serie"
    if ($ProvaFormato) { $Nuova += "-f$ProvaFormato" }
}
if (-not [IO.Path]::IsPathRooted($Base)) { $Base = Join-Path $root $Base }
if (-not [IO.Path]::IsPathRooted($Nuova)) { $Nuova = Join-Path $root $Nuova }
$Base = [IO.Path]::GetFullPath($Base)
$Nuova = [IO.Path]::GetFullPath($Nuova)

# Programma esterno: l'uscita sullo schermo (o in Uscita, con -Cattura), il codice d'uscita in Codice.
function Esegui {
    param([string]$Exe, [string[]]$Argomenti, [switch]$Cattura)
    $vecchia = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        if ($Cattura) {
            $u = & $Exe @Argomenti
        } else {
            & $Exe @Argomenti | Out-Host
            $u = @()
        }
        $c = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $vecchia
    }
    return [pscustomobject]@{ Codice = $c; Uscita = @($u) }
}

# --- strumenti e chiave ---
foreach ($p in @($dwcli, $openssl, $pubProva)) {
    if (-not (Test-Path -LiteralPath $p)) { throw "manca $p (dwcli: scripts/build-pc.sh)" }
}
if (-not $Chiave) {
    $d = $root
    while ($d) {
        $su = Split-Path -Parent $d
        if (-not $su) { break }
        $cand = Join-Path $su 'dreamware-chiave-prova\ota-prova.key.pem'
        if (Test-Path -LiteralPath $cand) { $Chiave = $cand; break }
        $d = $su
    }
    if (-not $Chiave) { throw 'chiave di prova non trovata (dreamware-chiave-prova\ota-prova.key.pem accanto al progetto): -Chiave FILE' }
}
if (-not (Test-Path -LiteralPath $Chiave)) { throw "chiave non trovata: $Chiave" }

# --- 1. le due cartelle di rilascio, e le loro versioni ---
function Prepara-Rilascio([string]$build) {
    if (-not (Test-Path -LiteralPath $build)) { throw "build non trovata: $build (scripts\build-vita.ps1)" }
    $r = Esegui 'powershell.exe' @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "$PSScriptRoot\rilascio.ps1",
        '-BuildDir', $build) -Cattura
    if ($r.Codice -ne 0) {
        $r.Uscita | ForEach-Object { Write-Host "  $_" }
        throw "rilascio.ps1 non riuscito per $build"
    }
    $ril = Join-Path $build 'rilascio'
    $v = @()
    foreach ($a in $app) {
        $t = [IO.File]::ReadAllText((Join-Path $ril "$a\versione.txt"))
        if ($t -notmatch '(?m)^versione=(\S+)$') { throw "$ril\$a\versione.txt senza versione=" }
        $ver = $Matches[1]
        if ($t -notmatch '(?m)^serie=(\d+)$') { throw "$ril\$a\versione.txt senza serie=" }
        $s = [int]$Matches[1]
        if ($t -notmatch '(?m)^formato_dati=(\d+)$') { throw "$ril\$a\versione.txt senza formato_dati=" }
        $f = [int]$Matches[1]
        if ($t -notmatch '(?m)^build=sviluppo$') { throw "${build}: non e' una build di sviluppo" }
        $v += [pscustomobject]@{ Versione = $ver; Serie = $s; Formato = $f }
    }
    if ($v[0].Serie -ne $v[1].Serie) { throw "${build}: le due app hanno serie diverse" }
    if ($v[0].Formato -ne $v[1].Formato) { throw "${build}: le due app hanno formati dei dati diversi" }
    return [pscustomobject]@{ Cartella = $ril; Versione = $v[0].Versione; Serie = $v[0].Serie; Formato = $v[0].Formato }
}
$vecchio = Prepara-Rilascio $Base
$nuovo = Prepara-Rilascio $Nuova
if ($nuovo.Serie -ne $Serie) { throw "${Nuova}: e' la serie $($nuovo.Serie), non la $Serie (build-vita.ps1 -ProvaSerie $Serie)" }
if ($nuovo.Serie -le $vecchio.Serie) { throw "la serie $Serie non e' piu' alta di quella della base ($($vecchio.Serie))" }
if ($ProvaFormato -and $nuovo.Formato -ne $ProvaFormato) {
    throw "${Nuova}: dichiara il formato dei dati $($nuovo.Formato), non $ProvaFormato (build-vita.ps1 -ProvaSerie $Serie -ProvaFormato $ProvaFormato)"
}
# una base con -ProvaFormato installata non si aggiorna: versione.txt e programma non dicono lo stesso formato
$cache = Join-Path $Base 'CMakeCache.txt'
if ((Test-Path -LiteralPath $cache) -and [IO.File]::ReadAllText($cache) -cmatch '(?m)^DW_PROVA_FORMATO:\w+=\d+\s*$') {
    throw "${Base}: e' una build con -ProvaFormato, da li' non si aggiorna: prima si torna alla versione di prima"
}
$tag = "locale-$Serie"
Write-Host "Da $($vecchio.Versione) (serie $($vecchio.Serie)) a $($nuovo.Versione) (serie $Serie), tag $tag, formato dei dati da $($vecchio.Formato) a $($nuovo.Formato)"
if ($nuovo.Formato -lt $vecchio.Formato) { Write-Warning "formato dei dati piu' basso di quello della base: la PSVITA deve rifiutarlo" }

# --- 2. manifesto, firma, verifica ---
$ril = $nuovo.Cartella
if ($Extra -gt 0) {
    $ora = Get-Date -Format 'yyyy-MM-dd HH:mm:ss' # sempre diversi da quelli rimasti da una prova di prima
    $nomiExtra = @(1..$Extra | ForEach-Object { "dreamware\licenses\prova-locale-$_.txt" }) + 'aggiorna\licenses\prova-locale-1.txt'
    foreach ($n in $nomiExtra) {
        $t = "File di prova degli aggiornamenti di Dreamware (serie $Serie, $n, $ora): si puo' cancellare.`n"
        [IO.File]::WriteAllBytes((Join-Path $ril $n), [Text.Encoding]::ASCII.GetBytes($t))
    }
}
$man = Join-Path $ril 'manifest.txt'
$sig = Join-Path $ril 'manifest.sig'
$oggi = Get-Date -Format 'yyyy-MM-dd'
$r = Esegui $dwcli @('ota-manifesto', '--dir', $ril, '--canale', 'prova', '--data', $oggi, '--tag', $tag,
    '--da-serie-minima', "$($vecchio.Serie)",
    '--nota-it', "Prova locale dell'installazione (serie $Serie).",
    '--nota-en', "Local installation test (series $Serie).") -Cattura
if ($r.Codice -ne 0) {
    $r.Uscita | ForEach-Object { Write-Host "  $_" }
    throw "dwcli ota-manifesto non riuscito (uscita $($r.Codice))"
}
$r = Esegui $openssl @('dgst', '-sha256', '-sign', $Chiave, '-passin', 'pass:', '-sigopt', 'nonce-type:1', '-out', $sig, $man)
if ($r.Codice -ne 0) {
    Remove-Item -LiteralPath $sig -ErrorAction SilentlyContinue
    throw "firma non riuscita (la chiave di prova non e' cifrata: una chiave che chiede la passphrase non e' quella giusta)"
}
$r = Esegui $openssl @('dgst', '-sha256', '-verify', $pubProva, '-signature', $sig, $man) -Cattura
if ($r.Codice -ne 0 -or (($r.Uscita -join ' ') -notmatch 'Verified OK')) {
    Remove-Item -LiteralPath $sig -ErrorAction SilentlyContinue
    throw "la firma non si verifica con chiavi\ota-prova.pub.pem: $Chiave non e' la chiave di prova"
}
$r = Esegui $dwcli @('ota-verifica', '--dir', $ril, '--serie-installata', "$($vecchio.Serie)") -Cattura
$r.Uscita | Where-Object { $_ -notmatch '^(Asset della Release|  (dreamware|aggiorna|manifest))' } | ForEach-Object { Write-Host "  $_" }
if ($r.Codice -ne 0 -or -not ($r.Uscita -contains 'pronto da pubblicare')) { throw 'dwcli ota-verifica: NON pronto da pubblicare' }

# --- 3. solo i file diversi dalla base ---
function Elenca-File([string]$dir) {
    $e = @{}
    foreach ($a in $app) {
        $b = Join-Path $dir $a
        Get-ChildItem -LiteralPath $b -Recurse -File | ForEach-Object {
            $rel = "$a/" + ($_.FullName.Substring($b.Length + 1) -replace '\\', '/')
            $e[$rel] = [pscustomobject]@{ File = $_.FullName; Byte = $_.Length
                Sha = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }
        }
    }
    return $e
}
$fv = Elenca-File $vecchio.Cartella
$fn = Elenca-File $nuovo.Cartella
$out = Join-Path $Nuova 'locale'
if (Test-Path -LiteralPath $out) { Remove-Item -LiteralPath $out -Recurse -Force }
New-Item -ItemType Directory -Force $out | Out-Null
$cambiati = @($fn.Keys | Sort-Object | Where-Object { -not $fv.ContainsKey($_) -or $fv[$_].Sha -cne $fn[$_].Sha })
$totale = 0
Write-Host "File cambiati: $($cambiati.Count) su $($fn.Count)"
foreach ($k in $cambiati) {
    $dest = Join-Path $out ($k -replace '/', '\')
    New-Item -ItemType Directory -Force (Split-Path -Parent $dest) | Out-Null
    Copy-Item -LiteralPath $fn[$k].File -Destination $dest
    $totale += $fn[$k].Byte
    if ($fv.ContainsKey($k)) { $come = 'sostituisci' } else { $come = 'nuovo' }
    Write-Host ('  {0,-44} {1,10} byte  {2}' -f $k, $fn[$k].Byte, $come)
    if ($k -match '\.(skprx|suprx)$') { Write-Warning "${k}: plugin cambiato: aggiornamento delicato" }
}
foreach ($k in @($fv.Keys | Sort-Object)) {
    if (-not $fn.ContainsKey($k)) { Write-Warning "${k}: c'e' solo nella base; l'aggiornamento non lo toglie" }
}
Copy-Item -LiteralPath $man -Destination (Join-Path $out 'manifest.txt')
Copy-Item -LiteralPath $sig -Destination (Join-Path $out 'manifest.sig')
Write-Host "SHA-256 di manifest.txt (id del giornale): $((Get-FileHash -LiteralPath $man -Algorithm SHA256).Hash.ToLower())"
Write-Host "Pronto, $totale byte: $out"
if (-not $Carica) {
    Write-Host 'Niente caricato sulla PSVITA (senza -Carica)'
    exit 0
}

# --- 4. sulla PSVITA di sviluppo, via FTP (solo sotto ux0:data/dreamware-ota) ---
$ftp = "ftp://${VitaIp}:1337"
$cartOta = 'ux0:/data/dreamware-ota'
$scarico = "$cartOta/scarico"

# file e cartelle di una cartella della PSVITA; $null se non c'e'
function Elenca-Ftp([string]$dir) {
    $r = Esegui 'curl.exe' @('-s', '--connect-timeout', '10', '--max-time', '60', "$ftp/$dir/") -Cattura
    if ($r.Codice -eq 9) { return $null }
    if ($r.Codice -ne 0) { throw "FTP: elenco di $dir non riuscito (curl $($r.Codice)): PSVITA accesa, sul menu di Dreamware, con vitacompanion?" }
    $voci = @()
    foreach ($l in $r.Uscita) {
        if (-not "$l".Trim()) { continue }
        if ($l -cnotmatch '^([d-])\S*\s+\d+\s+\S+\s+\S+\s+(\d+)\s+\S+\s+\d+\s+\S+\s+(\S.*?)\s*$') { throw "FTP: riga dell'elenco non capita: $l" }
        $voci += [pscustomobject]@{ Nome = $Matches[3]; Cartella = ($Matches[1] -ceq 'd'); Byte = [long]$Matches[2] }
    }
    return ,$voci
}
# tutti i file sotto una cartella, con il percorso intero
function Elenca-FtpTutto([string]$dir, [int]$prof) {
    $tutti = @()
    foreach ($v in (Elenca-Ftp $dir)) {
        if ($null -eq $v -or $v.Nome -eq '.' -or $v.Nome -eq '..') { continue }
        if ($v.Cartella) {
            if ($prof -gt 0) { $tutti += @(Elenca-FtpTutto "$dir/$($v.Nome)" ($prof - 1)) }
        } else {
            $tutti += [pscustomobject]@{ Percorso = "$dir/$($v.Nome)"; Byte = $v.Byte }
        }
    }
    return $tutti
}
function Togli-Ftp([string]$file) {
    if (-not $file.StartsWith("$scarico/", [StringComparison]::Ordinal)) { throw "cancellazione rifiutata: $file" }
    $r = Esegui 'curl.exe' @('-s', '--connect-timeout', '10', '--max-time', '60', '-o', 'NUL', '-Q', "DELE /$file", "$ftp/") -Cattura
    if ($r.Codice -ne 0) { throw "FTP: $file non cancellato (curl $($r.Codice))" }
}

# mai con un aggiornamento aperto: scarico/ e' la sorgente dell'installazione (regola R8)
$voci = Elenca-Ftp $cartOta
$nomi = @($voci | Where-Object { $_ } | ForEach-Object { $_.Nome })
foreach ($n in @('versione.in_prova', 'aggiornamento.in_corso', 'richiesta.txt')) {
    if ($nomi -ccontains $n) { throw "$cartOta/${n}: aggiornamento o prova in corso, non carico niente" }
}
if ($nomi -ccontains 'giornale.txt') {
    $r = Esegui 'curl.exe' @('-s', '--connect-timeout', '10', '--max-time', '60', "$ftp/$cartOta/giornale.txt") -Cattura
    $fase = '?'
    if ($r.Codice -eq 0 -and (($r.Uscita -join "`n") -cmatch '(?m)^fase=([A-Z]+)\s*$')) { $fase = $Matches[1] }
    if ($fase -cne 'OK') { throw "giornale dell'aggiornamento in fase $fase, non carico niente (riapri Dreamware, o otaprova ota-stato)" }
} elseif ($nomi -ccontains 'giornale.txt.tmp') {
    throw "giornale.txt.tmp senza giornale.txt: riapri Dreamware una volta, poi riprova"
}

# via il pacchetto di prima, pronto.txt per primo: una cartella a meta' non deve sembrare pronta
$vecchi = @(Elenca-FtpTutto $scarico 3 | ForEach-Object { $_.Percorso })
foreach ($p in @($vecchi | Where-Object { $_ -clike "$scarico/pronto.txt*" })) { Togli-Ftp $p }
foreach ($p in @($vecchi | Where-Object { $_ -cnotlike "$scarico/pronto.txt*" })) { Togli-Ftp $p }
$resto = @(Elenca-FtpTutto $scarico 3)
if ($resto.Count -ne 0) { throw "scarico/ non svuotata: $($resto[0].Percorso)" }
Write-Host "scarico/ svuotata ($($vecchi.Count) file)"

# i file delle app, poi la firma e per ultimo il manifesto
$daCaricare = @($cambiati) + @('manifest.sig', 'manifest.txt')
foreach ($k in $daCaricare) {
    $r = Esegui 'curl.exe' @('-sS', '--connect-timeout', '10', '--ftp-create-dirs', '-T', (Join-Path $out ($k -replace '/', '\')),
        "$ftp/$scarico/$k") -Cattura
    if ($r.Codice -ne 0) { throw "FTP: $k non caricato (curl $($r.Codice))" }
}
$su = @{}
foreach ($v in @(Elenca-FtpTutto $scarico 3)) { $su[$v.Percorso.Substring($scarico.Length + 1)] = $v.Byte }
foreach ($k in $daCaricare) {
    $b =(Get-Item -LiteralPath (Join-Path $out ($k -replace '/', '\'))).Length
    if (-not $su.ContainsKey($k) -or $su[$k] -ne $b) { throw "FTP: $k sulla PSVITA manca o ha un'altra dimensione" }
}
if ($su.Count -ne $daCaricare.Count) { throw 'FTP: in scarico/ ci sono file in piu''' }
Write-Host "Caricati $($daCaricare.Count) file in $scarico"
Write-Host 'Adesso, dal PC: otaprova scarica locale salva=1, poi otaprova installa'
exit 0
