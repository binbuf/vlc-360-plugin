$ErrorActionPreference = 'Stop'
$zip = Join-Path $env:RUNNER_TEMP 'vlc.zip'
Invoke-WebRequest 'https://download.videolan.org/pub/videolan/vlc/3.0.24/win64/vlc-3.0.24-win64.zip' -OutFile $zip
if ((Get-FileHash $zip).Hash -ne 'fcf30850371ad10c9373cc4f0f4501e7dee49e3e9ae9f20c72fb2661a1ca6323') {
    throw 'VLC download checksum mismatch'
}
Expand-Archive $zip -DestinationPath $env:RUNNER_TEMP
$vlc = Join-Path $env:RUNNER_TEMP 'vlc-3.0.24'
$plugin = Join-Path $vlc 'plugins\demux\libvlc360_plugin.dll'
function Invoke-Setup([string]$Exe) {
    $process = Start-Process -FilePath $Exe -ArgumentList @('/VERYSILENT', '/SUPPRESSMSGBOXES',
        '/NORESTART', "/DIR=`"$vlc`"") -WindowStyle Hidden -PassThru -Wait
    if ($process.ExitCode) { throw "Setup failed with code $($process.ExitCode)" }
}
foreach ($pass in 'install','reinstall') {
    Invoke-Setup (Get-Item dist/*-setup.exe).FullName
    if ((Get-FileHash $plugin).Hash -ne (Get-FileHash build/bin/Release/libvlc360_plugin.dll).Hash) {
        throw 'Installed plugin mismatch'
    }
    python tests/installed.py "$vlc\vlc.exe"
    if ($LASTEXITCODE) { throw "VLC integration test failed on $pass" }
}
Invoke-Setup (Get-Item "$vlc\unins*.exe").FullName
if (Test-Path $plugin) { throw "Uninstall left the plugin behind" }
