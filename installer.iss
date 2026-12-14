; PulseWall Inno Setup Script

#define MyAppName "PulseWall"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "PulseWall"
#define MyAppURL "https://github.com/OpticalChalk100/pulse-wall"
#define MyAppExeName "PulseWall.exe"

[Setup]
AppId={{8D6B4F7A-92B1-4E9B-8122-4C9456E90001}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
DefaultDirName={localappdata}\PulseWallApp
DefaultGroupName=PulseWall
AllowNoIcons=yes
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
AppMutex=Local\PulseWallSingleInstance
CloseApplications=yes
OutputDir=releases
OutputBaseFilename=PulseWall-Setup-{#MyAppVersion}
SetupIconFile=assets\pulsewall.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "build\PulseWall.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "assets\pulsewall.ico"; DestDir: "{app}\assets"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\PulseWall"; Filename: "{app}\{#MyAppExeName}"
Name: "{autoprograms}\Uninstall PulseWall"; Filename: "{uninstallexe}"
Name: "{autodesktop}\PulseWall"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: dirifempty; Name: "{app}\assets"

[UninstallRun]
Filename: "schtasks.exe"; Parameters: "/Delete /TN ""PulseWall"" /F"; Flags: runhidden

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueName: "PulseWall"; Flags: deletevalue uninsdeletevalue
Root: HKCU; Subkey: "Software\PulseWall"; Flags: uninsdeletekey
