#define Version "0.8.0"
[Setup]
AppId=Paperly
AppName=Paperly
AppVersion={#Version}
VersionInfoVersion={#Version}.0
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
DefaultDirName={localappdata}\Programs\Paperly
DisableDirPage=yes
DisableProgramGroupPage=yes
UsePreviousAppDir=no
DisableReadyPage=no
UninstallDisplayIcon={app}\Paperly.exe
CreateUninstallRegKey=RegisterInstallation
CloseApplications=no
RestartApplications=no
WizardStyle=modern
OutputBaseFilename=Paperly-{#Version}-x64-Setup
Compression=lzma2/fast
SolidCompression=yes
SetupLogging=yes
#ifdef PublisherSigning
SignTool=publisher
SignedUninstaller=yes
#endif

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Excludes: "Install-Paperly.ps1"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{code:Menu}\Paperly"; Filename: "{app}\Paperly.exe"; WorkingDir: "{app}"
Name: "{code:Menu}\Paperly Quick Note"; Filename: "{app}\Paperly.exe"; Parameters: "--quick"; WorkingDir: "{app}"

[Code]
function RegisterInstallation: Boolean;
begin
  Result := ExpandConstant('{param:PaperlyLab|0}') <> '1';
end;

function Menu(Param: String): String;
begin
  if RegisterInstallation then Result := ExpandConstant('{userprograms}')
  else Result := ExpandConstant('{app}\menu');
end;
