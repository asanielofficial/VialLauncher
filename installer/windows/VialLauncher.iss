; VialLauncher Windows installer (Inno Setup 6).
; Build: ISCC /DAppVersion=1.0 /DSourceExe=C:\path\VialLauncher.exe /O<out dir> installer\windows\VialLauncher.iss
#ifndef AppVersion
  #define AppVersion "1.0"
#endif
#ifndef SourceExe
  #define SourceExe "..\..\build\VialLauncher_artefacts\Release\VialLauncher.exe"
#endif

[Setup]
AppId={{9C4E1B7A-3D52-4F8B-A6E0-2B71C9D45F13}
AppName=VialLauncher
AppVersion={#AppVersion}
AppPublisher=VialFX
AppPublisherURL=https://github.com/asanielofficial/VialLauncher
DefaultDirName={autopf}\VialLauncher
DisableProgramGroupPage=yes
; Asks "install for me" or "for all users"; the second one needs administrator rights.
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
LicenseFile=..\..\LICENSE
OutputBaseFilename=VialLauncher-windows-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=classic
UninstallDisplayName=VialLauncher
UninstallDisplayIcon={app}\VialLauncher.exe

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
Source: "{#SourceExe}"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\VialLauncher"; Filename: "{app}\VialLauncher.exe"
Name: "{autodesktop}\VialLauncher"; Filename: "{app}\VialLauncher.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\VialLauncher.exe"; Description: "Start VialLauncher"; Flags: nowait postinstall skipifsilent
