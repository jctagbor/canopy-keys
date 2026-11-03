; Inno Setup script - builds dist\Canopy-Keys-<version>-windows-setup.exe
; Installs the standalone app (Program Files) and the VST3 (Common Files\VST3).
#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif

[Setup]
AppId={{9B2E6F41-5C1A-4D8B-9F3E-2A7C0D4E8B11}
AppName=Canopy Keys
AppVersion={#AppVersion}
AppPublisher=Tagbor Audio
AppPublisherURL=https://github.com/jctagbor/canopy-keys
DefaultDirName={autopf}\Canopy Keys
DefaultGroupName=Canopy Keys
DisableProgramGroupPage=yes
OutputDir=..\dist
OutputBaseFilename=Canopy-Keys-{#AppVersion}-windows-setup
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
SetupIconFile=..\docs\icon\icon.ico
UninstallDisplayIcon={app}\Canopy Keys.exe
PrivilegesRequired=admin
UninstallDisplayName=Canopy Keys

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Additional icons:"

[Files]
Source: "..\build\CanopyKeys_artefacts\Release\Standalone\Canopy Keys.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\CanopyKeys_artefacts\Release\VST3\Canopy Keys.vst3\*"; DestDir: "{commoncf64}\VST3\Canopy Keys.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\README.md"; DestDir: "{app}"; DestName: "README.md"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\Canopy Keys"; Filename: "{app}\Canopy Keys.exe"
Name: "{autodesktop}\Canopy Keys"; Filename: "{app}\Canopy Keys.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\Canopy Keys.exe"; Description: "Open Canopy Keys now"; Flags: nowait postinstall skipifsilent

[Messages]
FinishedLabel=Canopy Keys is installed.%n%nStandalone: Start menu > Canopy Keys.%nIn your DAW (Ableton, Studio One, Reaper, FL Studio...): rescan plugins and look for Canopy Keys under Tagbor Audio.
