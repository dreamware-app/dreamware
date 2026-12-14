# SPDX-License-Identifier: AGPL-3.0-or-later
# Cartella di rilascio degli aggiornamenti OTA (specifica OTA tappa 2, punto 6): estrae i due VPK
# della build nella cartella di build (fuori dal controllo di versione), in rilascio\dreamware
# (DRMW00001) e rilascio\aggiorna (DRMW00002), senza sce_sys (il param.sfo non si aggiorna mai via
# OTA), senza la copia di Dreamware Update (update/) e, se pubblica, senza otaprova.self. Poi (docs/FIRMA.md):
#   dwcli ota-manifesto --dir <build>\rilascio ...   scrive manifest.txt
#   openssl dgst -sha256 -sign ... -out manifest.sig manifest.txt
#   dwcli ota-verifica --dir <build>\rilascio [--pubblica]
# Uso:  powershell -ExecutionPolicy Bypass -File scripts\rilascio.ps1 [-Pubblica] [-BuildDir CARTELLA]
#  senza -Pubblica: dai VPK di build-vita (build di sviluppo: canale prova)
#  -Pubblica: dai VPK di build-vita-pubblica (build pubblica: canale stabile)
# I plugin estratti passano da controlla-plugin.ps1 (numero alzato a ogni cambio dei byte): con -Pubblica un
# errore ferma il rilascio. Dice anche se l'aggiornamento e' delicato, cioe' se un plugin cambia.
# La cartella rilascio si rifa' da capo a ogni giro: niente file rimasti da un rilascio di prima.
param([switch]$Pubblica, [string]$BuildDir = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $BuildDir) {
    if ($Pubblica) { $BuildDir = "$root\build-vita-pubblica" } else { $BuildDir = "$root\build-vita" }
} else {
    $BuildDir = [IO.Path]::GetFullPath($BuildDir)
}
$out = Join-Path $BuildDir 'rilascio'
Add-Type -AssemblyName System.IO.Compression.FileSystem

$app = @(
    @{ Nome = 'dreamware'; Vpk = 'dwclient.vpk' },
    @{ Nome = 'aggiorna'; Vpk = 'dwaggiorna.vpk' }
)
foreach ($a in $app) {
    $vpk = Join-Path $BuildDir "vita\$($a.Vpk)"
    if (-not (Test-Path $vpk)) {
        $come = 'powershell -ExecutionPolicy Bypass -File scripts\build-vita.ps1'
        if ($Pubblica) { $come += ' -Pubblica' }
        throw "VPK non trovato: $vpk (prima: $come)"
    }
}
if (Test-Path $out) { Remove-Item -Recurse -Force $out }

foreach ($a in $app) {
    $vpk = Join-Path $BuildDir "vita\$($a.Vpk)"
    $dest = Join-Path $out $a.Nome
    New-Item -ItemType Directory -Force $dest | Out-Null
    $z = [System.IO.Compression.ZipFile]::OpenRead($vpk)
    try {
        foreach ($e in $z.Entries) {
            $nome = $e.FullName -replace '\\', '/'
            if ($nome.EndsWith('/')) { continue }                     # cartella
            if ($nome -like 'sce_sys/*') { continue }                 # mai via OTA
            # la copia di Dreamware Update dentro dreamware.vpk (vita\client\installa_update.h): serve solo alla prima
            # installazione, e un manifesto con una cartella nuova la 1.0 lo rifiuta tutto (docs/FIRMA.md, 6.1)
            if ($a.Nome -eq 'dreamware' -and $nome -like 'update/*') { continue }
            if ($Pubblica -and $nome -eq 'otaprova.self') { continue } # solo sviluppo
            if ($nome.StartsWith('/') -or $nome.Contains(':') -or $nome -match '(^|/)\.\.(/|$)') {
                throw "nome non ammesso nel VPK $($a.Vpk): $nome"
            }
            $file = Join-Path $dest ($nome -replace '/', '\')
            New-Item -ItemType Directory -Force (Split-Path -Parent $file) | Out-Null
            [System.IO.Compression.ZipFileExtensions]::ExtractToFile($e, $file, $true)
        }
    } finally {
        $z.Dispose()
    }
    # versione.txt: build=pubblica nella build pubblica (dwcli ota-verifica --pubblica lo ricontrolla)
    $ver = Join-Path $dest 'versione.txt'
    if (-not (Test-Path $ver)) { throw "versione.txt mancante in $($a.Vpk)" }
    $testo = [IO.File]::ReadAllText($ver)
    if ($Pubblica -and $testo -notmatch '(?m)^build=pubblica$') {
        throw "$($a.Vpk): versione.txt senza build=pubblica: e' una build di sviluppo (powershell -ExecutionPolicy Bypass -File scripts\build-vita.ps1 -Pubblica)"
    }
}

Write-Host "Cartella di rilascio: $out"
foreach ($a in $app) {
    $dest = Join-Path $out $a.Nome
    Write-Host "  $($a.Nome):"
    Get-ChildItem -Recurse -File $dest | Sort-Object FullName | ForEach-Object {
        $rel = $_.FullName.Substring($dest.Length + 1) -replace '\\', '/'
        Write-Host ("    {0,-36} {1,10} byte" -f $rel, $_.Length)
    }
}
& "$PSScriptRoot\controlla-plugin.ps1" -Cartella (Join-Path $out 'dreamware') -Pubblica:$Pubblica
if ($Pubblica) { $canale = 'stabile' } else { $canale = 'prova' }
Write-Host "Prossimo passo: dwcli ota-manifesto --dir `"$out`" --canale $canale --data AAAA-MM-GG --tag TAG --da-serie-minima N (docs/FIRMA.md)"
exit 0
