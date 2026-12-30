param(
    [string]$Version = '0.0.0',
    [string]$FfmpegDir,
    [string]$BuildDir,
    [string]$OutputDir
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if ($Version.StartsWith('v') -or $Version.StartsWith('V')) { $Version = $Version.Substring(1) }
if (-not $Version) { throw "Version is empty" }
if (-not $FfmpegDir) { $FfmpegDir = Join-Path $root '.deps\ffmpeg' }
if (-not $BuildDir) { $BuildDir = Join-Path $root 'build\bin\Release' }
if (-not $OutputDir) { $OutputDir = Join-Path $root 'dist' }

$plugin = Join-Path $BuildDir 'libvlc360_plugin.dll'
if (-not (Test-Path $plugin)) { throw "Plugin DLL not found: $plugin (run tools\build.ps1)" }
foreach ($name in @('avutil-61.dll', 'swresample-7.dll', 'swscale-10.dll', 'avcodec-63.dll', 'avformat-63.dll')) {
    if (-not (Test-Path (Join-Path $FfmpegDir "bin\$name"))) {
        throw "Missing FFmpeg runtime $name in $FfmpegDir\bin (run tools\fetch-ffmpeg.ps1)"
    }
}

$iscc = $null
$cmd = Get-Command iscc.exe -ErrorAction SilentlyContinue
if ($cmd) { $iscc = $cmd.Source }
if (-not $iscc) {
    foreach ($candidate in @(
        'D:\Program Files (x86)\Inno Setup 6\ISCC.exe',
        'C:\Program Files (x86)\Inno Setup 6\ISCC.exe',
        'C:\Program Files\Inno Setup 6\ISCC.exe'
    )) {
        if (Test-Path $candidate) { $iscc = $candidate; break }
    }
}
if (-not $iscc) { throw "Inno Setup 6 (ISCC.exe) not found. Install Inno Setup 6 first." }

New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
$iss = Join-Path $root 'installer\vlc360.iss'
& $iscc "/DAppVersion=$Version" "/O$OutputDir" $iss
if ($LASTEXITCODE -ne 0) { throw "Inno Setup compilation failed" }

$installer = Join-Path $OutputDir "vlc360-plugin-$Version-setup.exe"
if (-not (Test-Path $installer)) { throw "Expected installer not produced: $installer" }
Write-Host "Built $installer"
