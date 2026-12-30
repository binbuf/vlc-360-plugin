param(
    [string]$VlcExe,
    [string]$PluginDll,
    [string]$FfmpegDir,
    [string]$WorkDir
)

$ErrorActionPreference = 'Stop'
if (-not (Test-Path $VlcExe)) { throw "VLC not found: $VlcExe" }
if (-not (Test-Path $PluginDll)) { throw "Plugin not built: $PluginDll (run tools\build.ps1)" }
if (-not (Test-Path (Join-Path $FfmpegDir 'bin\avcodec-63.dll'))) {
    throw "FFmpeg runtime not found in $FfmpegDir\bin (run tools\fetch-ffmpeg.ps1)"
}

# VLC scans every DLL in its plugin paths. Keep FFmpeg outside them.
$env:INSV360_FFMPEG_DIR = (Resolve-Path (Join-Path $FfmpegDir 'bin')).Path
$vlcDir = Split-Path (Resolve-Path $VlcExe).Path -Parent
if (Test-Path (Join-Path $vlcDir 'plugins\demux\libvlc360_plugin.dll')) {
    # An installed plugin can take precedence over VLC_PLUGIN_PATH. Replace
    # only the copy in a private runtime so the installed VLC stays intact.
    $runtime = New-Item -ItemType Directory -Force -Path (Join-Path $WorkDir 'vlc')
    foreach ($file in @('vlc.exe', 'libvlc.dll', 'libvlccore.dll')) {
        Copy-Item (Join-Path $vlcDir $file) $runtime.FullName -Force
    }
    Copy-Item (Join-Path $vlcDir 'plugins') $runtime.FullName -Recurse -Force
    Copy-Item $PluginDll (Join-Path $runtime.FullName 'plugins\demux\libvlc360_plugin.dll') -Force
    $env:VLC_PLUGIN_PATH = $null
    return Join-Path $runtime.FullName 'vlc.exe'
}

$plugins = New-Item -ItemType Directory -Force -Path (Join-Path $WorkDir 'plugins')
Copy-Item $PluginDll (Join-Path $plugins.FullName 'libvlc360_plugin.dll') -Force
$env:VLC_PLUGIN_PATH = $plugins.FullName
return $VlcExe
