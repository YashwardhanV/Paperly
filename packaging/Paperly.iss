#define Version "0.9.0"
#define Label "0.9.0-beta.1"
[Setup]
AppId=Paperly
AppName=Paperly
AppVersion={#Label}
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
OutputBaseFilename=Paperly-{#Label}-x64-Setup
Compression=lzma2/fast
SolidCompression=yes
SetupLogging=yes
#ifdef PublisherSigning
SignTool=publisher
SignedUninstaller=yes
#endif

[Tasks]
Name: newui; Description: "Use the new interface (you can go back to the classic one later)"; Check: LocalKnown

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Excludes: "Install-Paperly.ps1"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{code:Menu}\Paperly"; Filename: "{app}\Paperly.exe"; WorkingDir: "{app}"
Name: "{code:Menu}\Paperly Quick Note"; Filename: "{app}\Paperly.exe"; Parameters: "--quick"; WorkingDir: "{app}"

[Dirs]
; Windows does not make the folder for a new writing.ini.
Name: "{code:SettingsFolder}"; Flags: uninsneveruninstall; Tasks: newui

[INI]
Filename: "{code:Settings}"; Section: "Editor"; Key: "chrome"; String: "new"; Tasks: newui

[Code]
{ A lab install names its own folder with /PaperlyLocal, or leaves settings alone. }
function Local: String;
begin
  Result := ExpandConstant('{param:PaperlyLocal|}');
  if (Result = '') and (ExpandConstant('{param:PaperlyLab|0}') <> '1') then Result := ExpandConstant('{localappdata}');
end;

function LocalKnown: Boolean;
begin
  Result := Local <> '';
end;

{ The folder that Paperly itself will open: libraryDirectory in src/win/text.cpp. }
function Settings(Param: String): String;
var
  Names: array[0..2] of String;
  I: Integer;
begin
  Names[0] := 'Paperly'; Names[1] := 'Pagewren'; Names[2] := 'Marginleaf';
  for I := 0 to 2 do begin
    Result := Local + '\' + Names[I];
    if FileExists(Result + '\active-library') or FileExists(Result + '\notes.sqlite3') then begin
      Result := Result + '\writing.ini';
      Exit;
    end;
  end;
  for I := 0 to 2 do begin
    Result := Local + '\' + Names[I] + '\writing.ini';
    if FileExists(Result) then Exit;
  end;
  Result := Local + '\Paperly\writing.ini';
end;

function SettingsFolder(Param: String): String;
begin
  Result := ExtractFileDir(Settings(''));
end;

function RegisterInstallation: Boolean;
begin
  Result := ExpandConstant('{param:PaperlyLab|0}') <> '1';
end;

function Menu(Param: String): String;
begin
  if RegisterInstallation then Result := ExpandConstant('{userprograms}')
  else Result := ExpandConstant('{app}\menu');
end;
