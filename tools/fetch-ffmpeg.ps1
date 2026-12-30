param(
    [string]$Destination = (Join-Path (Split-Path $PSScriptRoot -Parent) '.deps\ffmpeg'),
    [string]$Url = 'https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/download/autobuild-2026-12-29-12-42/ffmpeg-N-131092-gd54a7f7220-win64-gpl-shared.zip'
)

$ErrorActionPreference = 'Stop'

$required = @(
    'bin\avcodec-63.dll',
    'bin\avformat-63.dll',
    'bin\avutil-61.dll',
    'bin\swresample-7.dll',
    'bin\swscale-10.dll',
    'include\libavcodec\avcodec.h',
    'lib\msvc\avcodec.lib',
    'lib\msvc\avformat.lib',
    'lib\msvc\avutil.lib'
)

function Test-FfmpegReady([string]$root) {
    foreach ($rel in $required) {
        if (-not (Test-Path (Join-Path $root $rel))) { return $false }
    }
    return $true
}

if (Test-FfmpegReady $Destination) {
    Write-Host "FFmpeg shared development files already present at $Destination"
    exit 0
}

$cache = Join-Path $env:TEMP 'vlc360-ffmpeg-shared.zip'
if (-not (Test-Path $cache)) {
    Write-Host "Downloading FFmpeg shared development build from $Url"
    Invoke-WebRequest -Uri $Url -OutFile $cache -MaximumRedirection 5 -TimeoutSec 300
}

$extract = Join-Path $env:TEMP 'vlc360-ffmpeg-extract'
if (Test-Path $extract) { Remove-Item $extract -Recurse -Force }
New-Item -ItemType Directory -Force -Path $extract | Out-Null
Expand-Archive -Path $cache -DestinationPath $extract -Force
$root = Get-ChildItem $extract -Directory | Select-Object -First 1
if (-not $root) { throw "Unexpected FFmpeg archive layout" }

if (Test-Path $Destination) { Remove-Item $Destination -Recurse -Force }
New-Item -ItemType Directory -Force -Path (Split-Path $Destination -Parent) | Out-Null
Copy-Item $root.FullName $Destination -Recurse -Force

# The bundled .lib files are GNU import libraries. MSVC's delay-load linker
# needs MSVC-format import libraries generated from the exported .def files.
$vcvarsCandidates = @(
    "${env:ProgramFiles}\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat",
    "${env:ProgramFiles}\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
    "${env:ProgramFiles}\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat",
    "${env:ProgramFiles}\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat",
    "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars64.bat",
    "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
)
$vcvars = $vcvarsCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $vcvars) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($install) {
            $candidate = Join-Path $install 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path $candidate) { $vcvars = $candidate }
        }
    }
}
if (-not $vcvars) { throw "Visual Studio x64 C++ build tools (vcvars64.bat) not found" }

$libDir = Join-Path $Destination 'lib'
New-Item -ItemType Directory -Force -Path (Join-Path $libDir 'msvc') | Out-Null
$bat = Join-Path $env:TEMP 'vlc360-mkfflib.bat'
$script = @"
@echo off
call "$vcvars" >nul
cd /d "$libDir"
lib /nologo /machine:x64 /def:avcodec-63.def /name:avcodec-63.dll /out:msvc\avcodec.lib
lib /nologo /machine:x64 /def:avformat-63.def /name:avformat-63.dll /out:msvc\avformat.lib
lib /nologo /machine:x64 /def:avutil-61.def /name:avutil-61.dll /out:msvc\avutil.lib
"@
Set-Content -Path $bat -Value $script -Encoding ASCII
& cmd /c $bat
if ($LASTEXITCODE -ne 0) { throw "Failed to create MSVC FFmpeg import libraries" }

if (-not (Test-FfmpegReady $Destination)) { throw "FFmpeg setup incomplete at $Destination" }
Write-Host "FFmpeg shared development files ready at $Destination"

