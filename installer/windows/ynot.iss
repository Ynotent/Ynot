; Ynot installer for Windows (Inno Setup 6). Built by CI:
;   iscc /DAppVersion=x.y.z /DSourceExe=path\to\Ynot.exe installer\windows\ynot.iss
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef SourceExe
  #define SourceExe "..\..\build\app\YnotApp_artefacts\Release\Ynot.exe"
#endif

[Setup]
AppId={{6B1E2C34-8F2A-4C1D-9E47-5A2B9D3F1C08}
AppName=Ynot
AppVersion={#AppVersion}
AppPublisher=Ynot
DefaultDirName={autopf}\Ynot
DefaultGroupName=Ynot
UninstallDisplayIcon={app}\Ynot.exe
OutputBaseFilename=Ynot-Setup
OutputDir=..\..\dist
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequiredOverridesAllowed=dialog
WizardStyle=modern

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Shortcuts:"

[Files]
Source: "{#SourceExe}"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\Ynot"; Filename: "{app}\Ynot.exe"
Name: "{group}\Uninstall Ynot"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Ynot"; Filename: "{app}\Ynot.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\Ynot.exe"; Description: "Open Ynot now"; Flags: nowait postinstall skipifsilent
