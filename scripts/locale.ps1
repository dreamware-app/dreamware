# SPDX-License-Identifier: AGPL-3.0-or-later
# Valori di questo PC che non stanno nei sorgenti: locale.txt nella cartella del progetto, una riga chiave=valore
# (locale.esempio.txt). Si usa dagli altri script:  . "$PSScriptRoot\locale.ps1"
# Gli stessi valori li leggono scripts/locale.js e, per repo_prova, il CMakeLists.txt principale.

# Il valore di una chiave; '' se manca il file, la riga o il valore
function Leggi-Locale([string]$chiave) {
    $f = Join-Path (Split-Path -Parent $PSScriptRoot) 'locale.txt'
    if (-not (Test-Path -LiteralPath $f)) { return '' }
    foreach ($r in [IO.File]::ReadAllLines($f)) {
        if ($r -cmatch "^\s*$([regex]::Escape($chiave))\s*=\s*(.*?)\s*$") { return $Matches[1] }
    }
    return ''
}

# L'indirizzo della PSVITA: quello scritto sulla riga di comando, poi vita_ip di locale.txt, se no ci si ferma
function Trova-VitaIp([string]$scritto) {
    $ip = $scritto
    if (-not $ip) { $ip = Leggi-Locale 'vita_ip' }
    if (-not $ip) {
        throw "Manca l'indirizzo della PSVITA: -VitaIp INDIRIZZO, oppure vita_ip=INDIRIZZO in locale.txt (si copia da locale.esempio.txt)"
    }
    return $ip
}

# Il repository delle prove degli aggiornamenti, proprietario/repository: '' se non c'e'
function Leggi-RepoProva {
    $r = Leggi-Locale 'repo_prova'
    if ($r -and $r -cnotmatch '^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$') { throw 'locale.txt: repo_prova deve essere proprietario/repository' }
    return $r
}
