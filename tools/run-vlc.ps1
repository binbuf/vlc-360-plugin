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
$work = Join-Path $root 'build\run-vlc'
$VlcExe = & "$PSScriptRoot\prepare-vlc.ps1" -VlcExe $VlcExe -PluginDll $PluginDll -FfmpegDir $FfmpegDir -WorkDir $work

$vlcArgs = @('--no-plugins-cache', '--no-crashdump', '--no-one-instance', '--demux=insv360') + $VlcOptions + @($Media)
& $VlcExe @vlcArgs
