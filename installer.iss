; FluidicWall Inno Setup Script

#define MyAppName "FluidicWall"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "FluidicWall"
#define MyAppURL "https://github.com/OpticalChalk100/fluidic-wall"
#define MyAppExeName "FluidicWall.exe"

[Setup]
AppId={{7F3A2C91-5E84-4B1D-9A42-6D18F42B0001}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
DefaultDirName={localappdata}\FluidicWallApp
DefaultGroupName=FluidicWall
AllowNoIcons=yes
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
AppMutex=Local\FluidicWallSingleInstance
CloseApplications=yes
OutputDir=releases
OutputBaseFilename=FluidicWall-Setup-{#MyAppVersion}
SetupIconFile=assets\fluidicwall.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "build\FluidicWall.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "assets\fluidicwall.ico"; DestDir: "{app}\assets"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\FluidicWall"; Filename: "{app}\{#MyAppExeName}"
Name: "{autoprograms}\Uninstall FluidicWall"; Filename: "{uninstallexe}"
Name: "{autodesktop}\FluidicWall"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: dirifempty; Name: "{app}\assets"

[UninstallRun]
Filename: "schtasks.exe"; Parameters: "/Delete /TN ""FluidicWall"" /F"; Flags: runhidden

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueName: "FluidicWall"; Flags: deletevalue uninsdeletevalue
Root: HKCU; Subkey: "Software\FluidicWall"; Flags: uninsdeletekey
