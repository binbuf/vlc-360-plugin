#ifndef AppVersion
#define AppVersion "0.0.0"
#endif

#define AppName "VLC 360 plugin (INSV / MAX .360)"
#define AppPublisher "binbuf"

[Setup]
AppId={{7B3F6E2C-5B8B-4E2A-9D3A-4C7E1A6B9F10}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#AppPublisher}
DefaultDirName={autopf}\VideoLAN\VLC
DisableProgramGroupPage=yes
DisableDirPage=no
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputBaseFilename=vlc360-plugin-{#AppVersion}-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
UninstallDisplayName={#AppName}
LicenseFile=..\LICENSE

[Files]
Source: "..\build\bin\Release\libvlc360_plugin.dll"; DestDir: "{app}\plugins\demux"; Flags: ignoreversion
Source: "..\.deps\ffmpeg\bin\avutil-61.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\.deps\ffmpeg\bin\swresample-7.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\.deps\ffmpeg\bin\swscale-10.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\.deps\ffmpeg\bin\avcodec-63.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\.deps\ffmpeg\bin\avformat-63.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}\vlc360"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}\vlc360"; Flags: ignoreversion
Source: "..\third_party\ATTRIBUTION.md"; DestDir: "{app}\vlc360"; Flags: ignoreversion
Source: "..\third_party\vlc\COPYING.LIB"; DestDir: "{app}\vlc360"; Flags: ignoreversion
Source: "..\.deps\ffmpeg\LICENSE.txt"; DestDir: "{app}\vlc360"; DestName: "FFmpeg-LICENSE.txt"; Flags: ignoreversion

[Run]
Filename: "{app}\vlc-cache-gen.exe"; Parameters: """{app}\plugins"""; StatusMsg: "Updating VLC plugin cache..."; Flags: runhidden waituntilterminated; Check: CacheGenExists

[Code]
function CacheGenExists: Boolean;
begin
  Result := FileExists(ExpandConstant('{app}\vlc-cache-gen.exe'));
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if CurPageID = wpSelectDir then
  begin
    if not FileExists(AddBackslash(WizardForm.DirEdit.Text) + 'vlc.exe') then
    begin
      MsgBox('VLC was not found in the selected folder. Select the folder that contains vlc.exe.', mbError, MB_OK);
      Result := False;
    end;
  end;
end;
