# SPDX-License-Identifier: AGPL-3.0-or-later
# Stream dal vivo dalla PS5 sul PC, con tastiera e controller del PC.
# Uso:  powershell -ExecutionPolicy Bypass -File scripts\play.ps1 [-Reg file.dwreg] [-NoWake] [-Diag]
# Serve ffmpeg (ffplay) nel PATH e una registrazione .dwreg (dwcli register).
# -Diag salva in logs\ le statistiche di ffplay e gli arretrati di dwcli.
param([string]$Reg = '', [switch]$NoWake, [switch]$Diag)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH" # DLL di Mbed TLS
if (-not $Reg) {
    $found = Get-ChildItem $root -Filter *.dwreg | Select-Object -First 1
    if (-not $found) { throw 'Nessun file .dwreg: prima registra la console (dwcli register).' }
    $Reg = $found.FullName
}
$opts = @('play', '--reg', $Reg)
if (-not $NoWake) { $opts += '--wake' }
if ($Diag) { $opts += '--diag' }
Push-Location $root # i log vanno in logs\ del progetto
try { & (Join-Path $root 'build\pc\dwcli.exe') @opts } finally { Pop-Location }
exit $LASTEXITCODE
