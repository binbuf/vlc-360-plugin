param(
    [string]$Configuration = 'Release',
    [string]$FfmpegDir,
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent

if (-not $FfmpegDir) { $FfmpegDir = Join-Path $root '.deps\ffmpeg' }
if (-not (Test-Path (Join-Path $FfmpegDir 'bin\avcodec-63.dll'))) {
    & (Join-Path $PSScriptRoot 'fetch-ffmpeg.ps1') -Destination $FfmpegDir
}

$build = Join-Path $root 'build'
if ($Clean -and (Test-Path $build)) { Remove-Item $build -Recurse -Force }

$help = (& cmake --help) -join "`n"
$generator = $null
foreach ($g in @('Visual Studio 18 2026', 'Visual Studio 17 2022', 'Visual Studio 16 2019')) {
    if ($help -match [regex]::Escape($g)) { $generator = $g; break }
}
if (-not $generator) { throw "A Visual Studio generator was not found by CMake" }

& cmake -S $root -B $build -G $generator -A x64 "-DFFMPEG_DIR=$FfmpegDir"
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }
& cmake --build $build --config $Configuration
if ($LASTEXITCODE -ne 0) { throw "Build failed" }

$dll = Join-Path $build "bin\$Configuration\libvlc360_plugin.dll"
if (-not (Test-Path $dll)) { throw "Expected plugin output was not produced: $dll" }
Write-Host "Built $dll"
