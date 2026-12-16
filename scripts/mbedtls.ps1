# SPDX-License-Identifier: AGPL-3.0-or-later
# Compila Mbed TLS 3.6.8 per PSVITA in build-mbedtls\vita, dall'archivio originale degli autori con la nostra modifica
# third_party\mbedtls\mbedtls-3.6.8-vita.patch. VitaSDK porta la 3.6.5, che ha difetti corretti dopo (e la 3.6.6 rifiuta
# server TLS buoni): dalla 1.6 i programmi per PSVITA usano questa. La chiama scripts\build-vita.ps1 quando manca.
# Uso:  powershell -ExecutionPolicy Bypass -File scripts\mbedtls.ps1 [-Pc] [-Archivio FILE] [-DaCapo]
#  -Pc       la stessa versione per il PC (MSYS2 UCRT64), in build-mbedtls\pc: per provare il core e i test con la
#            libreria della PSVITA. Poi: cmake ... -DDW_MBEDTLS_DIR=<progetto>/build-mbedtls/pc
#  -Archivio mbedtls-3.6.8.tar.bz2 gia' scaricato; senza, build-mbedtls\mbedtls-3.6.8.tar.bz2, scaricato se manca
#  -DaCapo   ricompila anche se la libreria c'e' gia'
# La SHA-256 dell'archivio si controlla sempre. Lo stesso archivio e la stessa modifica danno gli stessi byte in ogni cartella:
# i percorsi dei sorgenti diventano "mbedtls-3.6.8/..." (Mbed TLS scrive __FILE__ nei messaggi di debug).
[CmdletBinding(PositionalBinding = $false)]
param([switch]$Pc, [string]$Archivio = '', [switch]$DaCapo)
$ErrorActionPreference = 'Stop'
$versione = '3.6.8'
$sha = 'bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b'
$indirizzo = "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$versione/mbedtls-$versione.tar.bz2"
if (-not $env:VITASDK) { $env:VITASDK = 'C:\dev\vitasdk' }
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"
$root = Split-Path -Parent $PSScriptRoot
$cartella = "$root\build-mbedtls"
$quale = 'vita'
if ($Pc) { $quale = 'pc' }
$dest = "$cartella\$quale"
$modifica = "$root\third_party\mbedtls\mbedtls-$versione-vita.patch"
New-Item -ItemType Directory -Force $cartella | Out-Null

# Gia' fatta con questo archivio e questa modifica: niente da rifare
$hModifica = (Get-FileHash -LiteralPath $modifica -Algorithm SHA256).Hash.ToLower()
$firma = "mbedtls $versione, archivio $sha, modifica $hModifica, $quale"
$fileFirma = "$dest\dw-mbedtls.txt"
if (-not $DaCapo -and (Test-Path -LiteralPath $fileFirma) -and ([IO.File]::ReadAllText($fileFirma).Trim() -ceq $firma)) {
    Write-Host "Mbed TLS $versione per $quale gia' pronta in $dest"
    exit 0
}

if (-not $Archivio) {
    $Archivio = "$cartella\mbedtls-$versione.tar.bz2"
    if (-not (Test-Path -LiteralPath $Archivio)) {
        Write-Host "Scarico $indirizzo"
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        $ProgressPreference = 'SilentlyContinue'
        Invoke-WebRequest -UseBasicParsing -Uri $indirizzo -OutFile "$Archivio.tmp"
        Move-Item -LiteralPath "$Archivio.tmp" -Destination $Archivio -Force
    }
}
$h = (Get-FileHash -LiteralPath $Archivio -Algorithm SHA256).Hash.ToLower()
if ($h -cne $sha) { throw "$Archivio`: SHA-256 $h, attesa $sha (non e' l'archivio della $versione)" }

# Sorgenti da capo, nella cartella della piattaforma: modifica e opzioni dei thread come la ricetta di vdpm per la 3.6.5
$sorgenti = "$cartella\src-$quale"
if (Test-Path -LiteralPath $sorgenti) { Remove-Item -LiteralPath $sorgenti -Recurse -Force }
New-Item -ItemType Directory -Force $sorgenti | Out-Null
& C:\msys64\usr\bin\tar.exe --force-local -xjf ($Archivio -replace '\\', '/') -C ($sorgenti -replace '\\', '/') --strip-components=1
if ($LASTEXITCODE -ne 0) { throw "archivio non estratto: $Archivio" }
& C:\msys64\usr\bin\patch.exe -p1 -N -s -d $sorgenti -i $modifica
if ($LASTEXITCODE -ne 0) { throw "modifica non applicata: $modifica" }
$config = "$sorgenti\include\mbedtls\mbedtls_config.h"
$testo = [IO.File]::ReadAllText($config)
foreach ($opzione in @('MBEDTLS_THREADING_C', 'MBEDTLS_THREADING_PTHREAD')) {
    $spenta = "//#define $opzione`n"
    if (([regex]::Matches($testo, [regex]::Escape($spenta))).Count -ne 1) { throw "$config`: $opzione non trovata una volta sola" }
    $testo = $testo.Replace($spenta, "#define $opzione`n")
}
[IO.File]::WriteAllText($config, $testo, (New-Object Text.UTF8Encoding $false))

$costruzione = "$cartella\b-$quale"
if (Test-Path -LiteralPath $costruzione) { Remove-Item -LiteralPath $costruzione -Recurse -Force }
if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Recurse -Force }
$s = $sorgenti -replace '\\', '/'
$b = $costruzione -replace '\\', '/'
# i percorsi possono avere spazi: CMAKE_C_FLAGS li spezzerebbe, add_compile_options no (file incluso dopo project())
$prefissi = "$cartella\prefissi-$quale.cmake"
[IO.File]::WriteAllText($prefissi, "add_compile_options(`"-ffile-prefix-map=$s=mbedtls-$versione`" `"-ffile-prefix-map=$b=mbedtls-$versione`")`n")
$opzioni = @('-S', $sorgenti, '-B', $costruzione, '-G', 'Ninja', "-DCMAKE_INSTALL_PREFIX=$dest", '-DCMAKE_BUILD_TYPE=Release',
    '-DENABLE_PROGRAMS=OFF', '-DENABLE_TESTING=OFF', '-DMBEDTLS_FATAL_WARNINGS=OFF', '-Wno-deprecated', '-Wno-author',
    "-DCMAKE_PROJECT_INCLUDE=$($prefissi -replace '\\', '/')")
if ($Pc) {
    $opzioni += '-DCMAKE_C_COMPILER=gcc'
} else {
    $env:PATH = "$env:VITASDK\bin;$env:PATH"
    $opzioni += "-DCMAKE_TOOLCHAIN_FILE=$(($env:VITASDK -replace '\\', '/'))/share/vita.toolchain.cmake"
}
cmake @opzioni | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'Mbed TLS: configurazione di CMake non riuscita' }
cmake --build $costruzione | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'Mbed TLS: compilazione non riuscita' }
cmake --install $costruzione | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'Mbed TLS: installazione non riuscita' }
[IO.File]::WriteAllText($fileFirma, $firma)
Write-Host "Mbed TLS $versione per $quale pronta in $dest"
