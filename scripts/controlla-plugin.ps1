# SPDX-License-Identifier: AGPL-3.0-or-later
# Byte di un plugin cambiati = numero alzato (piano_tappa5.md, regola R13). Il client riconosce il plugin nuovo
# dal numero: con un numero dimenticato prenderebbe quello vecchio per quello nuovo e confermerebbe
# l'aggiornamento senza averlo visto partire. Confronta i plugin compilati con plugins\impronte.txt.
# Uso:  powershell -ExecutionPolicy Bypass -File scripts\controlla-plugin.ps1 -Cartella DIR [-Pubblica]
#  -Cartella: dove stanno dwps.skprx e dwboot.suprx (<build>\vita, <build>\rilascio\dreamware)
#  -Pubblica: un problema ferma lo script; senza, e' solo un avviso (anche un altro VitaSDK da' altri byte)
#  -ProvaDwps, -ProvaDwboot: quel plugin e' una variante di prova (build-vita.ps1). Il controllo e' al
#   contrario: i suoi byte devono essere diversi da tutti quelli di impronte.txt. Mai con -Pubblica
# Alla fine dice se, rispetto all'ultimo tag v* diverso dalla versione di adesso, l'aggiornamento e' delicato.
param([Parameter(Mandatory = $true)][string]$Cartella, [switch]$Pubblica, [switch]$ProvaDwps, [switch]$ProvaDwboot)
$ErrorActionPreference = 'Stop'
if ($Pubblica -and ($ProvaDwps -or $ProvaDwboot)) { throw 'varianti di prova dei plugin: mai con -Pubblica' }
$root = Split-Path -Parent $PSScriptRoot
$plugin = @(
    @{ Nome = 'dwps'; File = 'dwps.skprx'; Sorgente = 'plugins\dwps\dwps.h'; Define = 'DWPS_VERSION'; Prova = $ProvaDwps },
    @{ Nome = 'dwboot'; File = 'dwboot.suprx'; Sorgente = 'plugins\dwboot\dwboot_ota.h'; Define = 'DW_DWBOOT_NUMERO'; Prova = $ProvaDwboot }
)
$problemi = @()

# righe di impronte.txt: "dwps 3" -> impronta
function Leggi-Impronte([string[]]$righe, [string]$da) {
    $t = @{}
    foreach ($r in $righe) {
        if (-not $r.Trim() -or $r.StartsWith('#')) { continue }
        if ($r -cnotmatch '^(dwps|dwboot) ([1-9][0-9]*) ([0-9a-f]{64})\s*$') { throw "${da}: riga non capita: $r" }
        $chiave = "$($Matches[1]) $($Matches[2])"
        if ($t.ContainsKey($chiave)) { throw "${da}: due righe per $chiave" }
        $t[$chiave] = $Matches[3]
    }
    return $t
}
$impronte = Leggi-Impronte ([IO.File]::ReadAllLines("$root\plugins\impronte.txt")) 'plugins\impronte.txt'

foreach ($p in $plugin) {
    $testo = [IO.File]::ReadAllText("$root\$($p.Sorgente)")
    if ($testo -cnotmatch "(?m)^#define $($p.Define) ([1-9][0-9]*)\s*$") { throw "$($p.Sorgente): #define $($p.Define) non trovato" }
    $chiave = "$($p.Nome) $($Matches[1])"
    $numero = [int]$Matches[1]
    $h = (Get-FileHash -LiteralPath (Join-Path $Cartella $p.File) -Algorithm SHA256).Hash.ToLower()
    $p.Impronta = $h
    $uguale = @($impronte.Keys | Where-Object { $_.StartsWith("$($p.Nome) ") -and $impronte[$_] -ceq $h })
    if ($p.Prova) {
        if ($uguale) { throw "$($p.File): doveva essere una variante di prova, ma ha i byte di $($uguale[0])" }
        Write-Host "$($p.File): variante di prova, impronta $h"
        continue
    }
    if ($impronte[$chiave] -ceq $h) {
        Write-Host "${chiave}: impronta giusta ($($h.Substring(0, 8)))"
    } elseif ($impronte.ContainsKey($chiave)) {
        $problemi += "${chiave}: stesso numero e byte diversi ($h): alza il numero ($($p.Define) in $($p.Sorgente)). Se plugins\ non e' cambiata, il compilatore non e' quello di plugins\impronte.txt"
    } elseif ($uguale) {
        $problemi += "${chiave}: numero nuovo, ma i byte sono quelli di $($uguale[0]) (build vecchia?)"
    } else {
        $problemi += "${chiave}: numero nuovo, in plugins\impronte.txt manca la riga:`n$chiave $h"
    }
    # il client accetta anche un dwboot piu' nuovo del suo (numero >= DW_DWBOOT_NUMERO): tornando a un numero di
    # prima, quello ancora in memoria varrebbe come quello appena installato
    $massimo = ($impronte.Keys | Where-Object { $_.StartsWith("$($p.Nome) ") } | ForEach-Object { [int]$_.Split(' ')[1] } | Measure-Object -Maximum).Maximum
    if ($numero -lt $massimo) {
        $problemi += "${chiave}: in plugins\impronte.txt c'e' gia' $($p.Nome) ${massimo}: il numero cresce sempre, anche per tornare al codice di prima"
    }
    # la prima versione che cambia dwboot deve contare l'accensione prima di aprire Dreamware
    if ($p.Nome -eq 'dwboot' -and $numero -gt 15 -and
        -not (Select-String -Path "$root\plugins\dwboot\*.[ch]" -Pattern '^\s*#define\s+DW_DWBOOT_CONTA_PRIMA\b' -CaseSensitive -Quiet)) {
        $problemi += "${chiave}: senza #define DW_DWBOOT_CONTA_PRIMA: dal 16 in poi serve il contatore delle accensioni prima della riga di config.txt"
    }
}

# L'ultimo rilascio PRIMA di quello che si sta preparando, il cui tag c'e' gia' (docs/FIRMA.md, 6.1) e puo' non
# stare sull'ultimo commit: si riconosce dalla versione. Senza git o senza tag niente confronto (stderr: come in
# build-vita.ps1).
if ([IO.File]::ReadAllText("$root\CMakeLists.txt") -cnotmatch '(?m)^set\(DW_VERSIONE "([0-9.]+)"\)') { throw 'DW_VERSIONE non trovata nel CMakeLists.txt' }
$versione = $Matches[1]
$ErrorActionPreference = 'Continue'
$tag = (git -C $root describe --tags --abbrev=0 --match 'v*' --exclude "v$versione" HEAD 2>$null)
if ($tag) { $righeTag = @(git -C $root show "${tag}:plugins/impronte.txt" 2>$null) } else { $righeTag = @() }
$ErrorActionPreference = 'Stop'
if ($righeTag.Count -eq 0) {
    Write-Host "Nessun rilascio v* con plugins\impronte.txt prima di v${versione}: niente confronto"
} else {
    $uscite = Leggi-Impronte $righeTag $tag
    foreach ($k in @($uscite.Keys | Sort-Object)) {
        if ($impronte[$k] -cne $uscite[$k]) { $problemi += "plugins\impronte.txt: la riga di $k, gia' uscita in $tag, e' cambiata" }
    }
    $cambiati = @()
    foreach ($p in $plugin) {
        $n = ($uscite.Keys | Where-Object { $_.StartsWith("$($p.Nome) ") } | ForEach-Object { [int]$_.Split(' ')[1] } | Measure-Object -Maximum).Maximum
        if ($uscite["$($p.Nome) $n"] -cne $p.Impronta) { $cambiati += $p.File }
    }
    if ($cambiati) {
        Write-Host "Rispetto a ${tag}: aggiornamento DELICATO, cambia $($cambiati -join ' e ')"
    } else {
        Write-Host "Rispetto a ${tag}: plugin uguali, aggiornamento normale"
    }
}

if ($problemi -and $Pubblica) { throw ("controllo dei plugin non superato:`n" + ($problemi -join "`n")) }
$problemi | ForEach-Object { Write-Warning $_ }
exit 0
