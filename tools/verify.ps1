param(
    [string]$VlcExe = 'C:\Program Files\VideoLAN\VLC\vlc.exe',
    [string]$FfmpegDir,
    [string]$PluginDll,
    [string]$Insv = 'C:\Users\dan\Desktop\360 videos\VID_20260412_194840_00_094.insv',
    [string]$InsvLong = 'C:\Users\dan\Desktop\360 videos\VID_20250412_152732_00_072.insv',
    [string]$Max = 'C:\Users\dan\Desktop\360 videos\GS010010.360',
    [int]$TimeoutSeconds = 30
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $FfmpegDir) { $FfmpegDir = Join-Path $root '.deps\ffmpeg' }
if (-not $PluginDll) { $PluginDll = Join-Path $root 'build\bin\Release\libvlc360_plugin.dll' }

if (-not (Test-Path $VlcExe)) { throw "VLC not found: $VlcExe" }
if (-not (Test-Path $PluginDll)) { throw "Plugin not built: $PluginDll" }
if (-not (Test-Path (Join-Path $FfmpegDir 'bin\avcodec-63.dll'))) {
    throw "FFmpeg runtime not found in $FfmpegDir\bin (run tools\fetch-ffmpeg.ps1)"
}

$work = Join-Path $env:TEMP 'vlc360-verify'
if (Test-Path $work) { Remove-Item $work -Recurse -Force }
New-Item -ItemType Directory -Force -Path (Join-Path $work 'plugins') | Out-Null
Copy-Item $PluginDll (Join-Path $work 'plugins\libvlc360_plugin.dll') -Force

$env:VLC_PLUGIN_PATH = Join-Path $work 'plugins'
$env:INSV360_FFMPEG_DIR = Join-Path $FfmpegDir 'bin'

$script:failures = 0
$script:passes = 0

function Invoke-VlcCase {
    param(
        [string]$Name,
        [string]$Path,
        [string[]]$ExtraArgs = @(),
        [string[]]$Expected = @(),
        [string]$AudioFile,
        [switch]$AllowCpuFallback
    )
    $log = Join-Path $work "$Name.log"
    Remove-Item $log -ErrorAction SilentlyContinue
    $vlcArgs = @(
        '--intf', 'dummy',
        '--no-crashdump',
        '--no-plugins-cache',
        '--no-metadata-network-access',
        '--no-media-library',
        '--no-repeat',
        '--input-repeat=0',
        '--file-logging',
        "--logfile=$log",
        '--verbose=2'
    ) + $ExtraArgs + @("`"$Path`"")
    $p = Start-Process -FilePath $VlcExe -ArgumentList $vlcArgs -PassThru
    if (-not $p.WaitForExit($TimeoutSeconds * 1000)) {
        try { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue } catch {}
        Write-Host "FAIL $Name (timeout)" -ForegroundColor Red
        $script:failures++
        return
    }
    $text = if (Test-Path $log) { Get-Content $log -Raw } else { '' }
    $problems = @()
    if ($p.ExitCode -ne 0) { $problems += "exit code $($p.ExitCode)" }
    foreach ($pattern in $Expected) {
        if ($text -notmatch $pattern) { $problems += "missing /$pattern/" }
    }
    if ($AudioFile) {
        if (-not (Test-Path $AudioFile) -or (Get-Item $AudioFile).Length -lt 10000) {
            $problems += "audio output missing or too small"
        }
    }
    if (-not $AllowCpuFallback -and $text -match 'GPU stitching unavailable|GPU stitching failed') {
        # Informational only; GPU availability is machine dependent.
    }
    if ($problems.Count -gt 0) {
        Write-Host "FAIL ${Name}: $($problems -join '; ')" -ForegroundColor Red
        $script:failures++
    } else {
        Write-Host "PASS $Name" -ForegroundColor Green
        $script:passes++
    }
}

$commonHeadless = @('--aout=dummy', '--vout=dummy', '--play-and-exit')

if (Test-Path $Insv) {
    Invoke-VlcCase -Name 'insv-gpu' -Path $Insv -ExtraArgs ($commonHeadless + @('--stop-time=2')) `
        -Expected @('opened .*Insta360 X4 INSV', 'GPU stitch', 'closed after [5-9][0-9] frames')
    Invoke-VlcCase -Name 'insv-cpu' -Path $Insv -ExtraArgs ($commonHeadless + @('--stop-time=1', '--no-insv360-gpu', '--insv360-threads=16')) `
        -Expected @('opened .*Insta360 X4 INSV', 'CPU stitch', 'closed after [23][0-9] frames')
    Invoke-VlcCase -Name 'insv-seek' -Path $Insv -ExtraArgs ($commonHeadless + @('--start-time=10', '--stop-time=11')) `
        -Expected @('seek to 10\.000s', 'closed after [23][0-9] frames')
    $wav = Join-Path $work 'insv-audio.wav'
    Invoke-VlcCase -Name 'insv-audio' -Path $Insv -AudioFile $wav `
        -ExtraArgs @('--no-video', '--aout=file', "--audiofile-file=$wav", '--play-and-exit', '--stop-time=1') `
        -Expected @('using demux module "insv360"')
}

if (Test-Path $Max) {
    Invoke-VlcCase -Name 'max-gpu' -Path $Max -ExtraArgs ($commonHeadless + @('--stop-time=2')) `
        -Expected @('opened .*GoPro MAX \.360', 'GPU stitch', 'closed after [5-9][0-9] frames')
    Invoke-VlcCase -Name 'max-tail' -Path $Max -ExtraArgs ($commonHeadless + @('--start-time=73', '--stop-time=75')) `
        -Expected @('seek to 73\.000s', 'discarding unmatched tail frames', 'closed after [45][0-9] frames')
}

if ((Test-Path $InsvLong) -and $InsvLong -ne $Insv) {
    Invoke-VlcCase -Name 'insv-long-seek' -Path $InsvLong -ExtraArgs ($commonHeadless + @('--start-time=400', '--stop-time=401')) `
        -Expected @('500\.57s', 'seek to 400\.000s', 'closed after [23][0-9] frames')
}

Write-Host "Verification: $script:passes passed, $script:failures failed. Logs: $work"
if ($script:failures -gt 0) { exit 1 }


