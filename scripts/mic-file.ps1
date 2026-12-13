# SPDX-License-Identifier: AGPL-3.0-or-later
# Prepara il file di prova del microfono per dwcli (--mic): la voce sintetica di Windows
# (System.Speech) dice una frase in italiano, ripetuta con una pausa per circa 60 s, poi
# ffmpeg la codifica in Opus come il microfono di Dreamware e di chiaki-ng: solo CELT
# (application lowdelay), CBR a 32 kbit/s, frame da 10 ms, quindi pacchetti da 40 byte.
#
# Uso (da PowerShell, nella cartella del progetto):
#   powershell -ExecutionPolicy Bypass -File scripts\mic-file.ps1
#   powershell -ExecutionPolicy Bypass -File scripts\mic-file.ps1 -Canali 1 -Frequenza 16000
# Parametri: -Canali 1|2 (2 di serie, come chiaki-ng), -Frequenza 48000|16000 (48000 di
# serie), -Secondi N (60), -PausaMs N (1500), -Frase "...", -Uscita FILE.opus (di serie
# prova_mic_<canali>ch_<kHz>k.opus nella cartella corrente).
# Controllo del file: .\build\pc\dwcli.exe mic-file --mic FILE.opus
param(
    [ValidateSet(1, 2)][int]$Canali = 2,
    [ValidateSet(48000, 16000)][int]$Frequenza = 48000,
    [ValidateRange(5, 600)][int]$Secondi = 60,
    [ValidateRange(0, 10000)][int]$PausaMs = 1500,
    [string]$Frase = 'Prova del microfono di Dreamware, uno due tre.',
    [string]$Uscita = ''
)
$ErrorActionPreference = 'Stop'

if (-not $Uscita) {
    $Uscita = 'prova_mic_' + $Canali + 'ch_' + [int]($Frequenza / 1000) + 'k.opus'
}
if (-not (Get-Command ffmpeg -ErrorAction SilentlyContinue)) {
    Write-Error 'ffmpeg non trovato nel PATH (winget install Gyan.FFmpeg)'
    exit 1
}

Add-Type -AssemblyName System.Speech
$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ('dw_mic_' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tmp | Out-Null
try {
    # 1. la frase con la voce italiana di Windows, se c'e'
    $syn = New-Object System.Speech.Synthesis.SpeechSynthesizer
    $voce = $syn.GetInstalledVoices() | Where-Object { $_.Enabled -and $_.VoiceInfo.Culture.Name -eq 'it-IT' } |
        Select-Object -First 1
    if ($voce) {
        $syn.SelectVoice($voce.VoiceInfo.Name)
        Write-Host ('Voce: ' + $voce.VoiceInfo.Name)
    } else {
        Write-Warning ('Nessuna voce italiana installata: uso ' + $syn.Voice.Name +
            ' (per aggiungerla: Impostazioni di Windows > Ora e lingua > Voce)')
    }
    $frase = Join-Path $tmp 'frase.wav'
    $syn.SetOutputToWaveFile($frase)
    $syn.Speak($Frase)
    $syn.SetOutputToNull()
    $syn.Dispose()

    # 2. frase + pausa, ripetute fino alla durata chiesta
    $giro = Join-Path $tmp 'giro.wav'
    & ffmpeg -hide_banner -loglevel error -y -i $frase -af ('apad=pad_dur=' + $PausaMs + 'ms') $giro
    if ($LASTEXITCODE -ne 0) { throw 'ffmpeg (pausa) non riuscito' }

    # 3. Opus come il microfono: CELT, CBR 32 kbit/s, frame da 10 ms (40 byte ciascuno)
    & ffmpeg -hide_banner -loglevel error -y -stream_loop -1 -i $giro -t $Secondi -ac $Canali -ar $Frequenza `
        -c:a libopus -b:a 32k -vbr off -frame_duration 10 -application lowdelay $Uscita
    if ($LASTEXITCODE -ne 0) { throw 'ffmpeg (Opus) non riuscito' }
} finally {
    Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
}

$size = (Get-Item $Uscita).Length
Write-Host ('Creato ' + $Uscita + ' (' + $size + ' byte, ' + $Secondi + ' s, ' + $Canali + ' canali, ' +
    $Frequenza + ' Hz in origine)')
Write-Host ('Controllo: .\build\pc\dwcli.exe mic-file --mic ' + $Uscita)
exit 0
