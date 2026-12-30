param(
    [string]$VlcDir = 'C:\Program Files\VideoLAN\VLC',
    [string]$FfmpegDir,
    [string]$PluginDll,
    [string]$Configuration = 'Release',
    [switch]$SkipCache
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $FfmpegDir) { $FfmpegDir = Join-Path $root '.deps\ffmpeg' }
if (-not $PluginDll) {
    $PluginDll = Join-Path $root "build\bin\$Configuration\libvlc360_plugin.dll"
}
if (-not (Test-Path (Join-Path $VlcDir 'vlc.exe'))) {
    throw "VLC installation not found at $VlcDir"
}
if (-not (Test-Path $PluginDll)) {
    throw "Plugin DLL not found: $PluginDll (run tools\build.ps1 first)"
}

$ffmpegNames = @(
    'avutil-61.dll',
    'swresample-7.dll',
    'swscale-10.dll',
    'avcodec-63.dll',
    'avformat-63.dll'
)
foreach ($name in $ffmpegNames) {
    if (-not (Test-Path (Join-Path $FfmpegDir "bin\$name"))) {
        throw "Missing FFmpeg runtime $name in $FfmpegDir\bin (run tools\fetch-ffmpeg.ps1)"
    }
}

$pluginTarget = Join-Path $VlcDir 'plugins\demux\libvlc360_plugin.dll'
try {
    Copy-Item $PluginDll $pluginTarget -Force
    # FFmpeg DLLs go beside vlc.exe, not into the plugin scan directory.
    foreach ($name in $ffmpegNames) {
        Copy-Item (Join-Path $FfmpegDir "bin\$name") (Join-Path $VlcDir $name) -Force
    }
} catch {
    throw "Cannot write to $VlcDir. Run PowerShell as Administrator, or use the development VLC_PLUGIN_PATH/INSV360_FFMPEG_DIR setup described in README.md."
}

if (-not $SkipCache) {
    $cacheGen = Join-Path $VlcDir 'vlc-cache-gen.exe'
    if (Test-Path $cacheGen) {
        & $cacheGen (Join-Path $VlcDir 'plugins')
        if ($LASTEXITCODE -ne 0) {
            Write-Warning "vlc-cache-gen failed; run VLC once with --no-plugins-cache or regenerate the cache manually."
        }
    }
}
Write-Host "Installed plugin to $pluginTarget"
Write-Host "Installed FFmpeg runtime DLLs beside $VlcDir\vlc.exe"
