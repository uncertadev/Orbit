; Orbit — Inno Setup 6
; Derleme: ISCC.exe installer\Orbit.iss

#define MyAppName "Orbit"
#define MyAppVersion "0.2.14"
#define MyAppPublisher "Orbit"
#define MyAppExeName "Orbit.exe"
#define MyAppURL "https://github.com/orbit-launcher"

[Setup]
AppId={{A8E3C7D1-4B2F-4E9A-9C1D-7F6E5B4A3210}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
DefaultDirName={localappdata}\Programs\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename=OrbitSetup-{#MyAppVersion}
SetupIconFile=..\assets\orbit.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=force
CloseApplicationsFilter=Orbit.exe
RestartApplications=no
AllowNoIcons=yes
InfoBeforeFile=
LicenseFile=

[Languages]
Name: "turkish"; MessagesFile: "compiler:Languages\Turkish.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "startup"; Description: "Windows ile birlikte başlat"; GroupDescription: "Başlangıç:"; Flags: unchecked
Name: "shell"; Description: "Explorer sağ tık: Orbit'e Ekle"; GroupDescription: "Dosya Gezgini:"; Flags: checkedonce
Name: "reseticons"; Description: "Simgeleri varsayılana sıfırla (yalnızca bozuksa işaretleyin)"; GroupDescription: "Kütüphane:"; Flags: unchecked

[Files]
Source: "..\build\Orbit.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\config.default.ini"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\assets\*"; DestDir: "{app}\assets"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\{cm:UninstallProgram,{#MyAppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
; Görev: Windows başlangıcı (HKCU Run)
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Orbit"; ValueData: """{app}\{#MyAppExeName}"""; Flags: uninsdeletevalue; Tasks: startup

[Run]
Filename: "{app}\{#MyAppExeName}"; Parameters: "--register-shell"; StatusMsg: "Explorer menüsü kaydediliyor…"; Flags: runhidden waituntilterminated; Tasks: shell
Filename: "{app}\{#MyAppExeName}"; Parameters: "--reset-icons"; StatusMsg: "Simgeler varsayılana sıfırlanıyor…"; Flags: runhidden waituntilterminated; Tasks: reseticons
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; WorkingDir: "{app}"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{app}\{#MyAppExeName}"; Parameters: "--unregister-shell"; RunOnceId: "UnregisterShell"; Flags: runhidden waituntilterminated
Filename: "taskkill"; Parameters: "/F /IM Orbit.exe"; RunOnceId: "KillOrbit"; Flags: runhidden waituntilterminated

[Code]
function InitializeSetup(): Boolean;
var
  ResultCode: Integer;
begin
  // Çalışan örneği kapat (dosya kilitlenmesin)
  Exec('taskkill.exe', '/F /IM Orbit.exe', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Result := True;
end;
