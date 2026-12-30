param(
    [Parameter(Mandatory = $true, Position = 0)]
    [string]$Media,
    [string]$VlcExe = 'C:\Program Files\VideoLAN\VLC\vlc.exe',
    [string]$FfmpegDir,
    [string]$PluginDll,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$VlcOptions
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $FfmpegDir) { $FfmpegDir = Join-Path $root '.deps\ffmpeg' }
if (-not $PluginDll) { $PluginDll = Join-Path $root 'build\bin\Release\libvlc360_plugin.dll' }
if (-not (Test-Path $PluginDll)) { throw "Plugin not built: $PluginDll (run tools\build.ps1)" }
if (-not (Test-Path (Join-Path $FfmpegDir 'bin\avcodec-63.dll'))) {
    throw "FFmpeg runtime not found in $FfmpegDir\bin (run tools\fetch-ffmpeg.ps1)"
}

# VLC scans every DLL in VLC_PLUGIN_PATH as a module, so expose only the
# plugin DLL in a dedicated directory.
$pluginDir = Join-Path $root 'build\run-plugin'
New-Item -ItemType Directory -Force -Path $pluginDir | Out-Null
Copy-Item $PluginDll (Join-Path $pluginDir 'libvlc360_plugin.dll') -Force

$env:VLC_PLUGIN_PATH = $pluginDir
$env:INSV360_FFMPEG_DIR = Join-Path $FfmpegDir 'bin'

$vlcArgs = @('--no-plugins-cache', '--no-crashdump', '--demux=insv360') + $VlcOptions + @($Media)
& $VlcExe @vlcArgs
