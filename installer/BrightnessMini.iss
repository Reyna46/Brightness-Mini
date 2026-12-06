; Optional Inno Setup script for Brightness Mini (per-user, no admin required)
[Setup]
AppName=Brightness Mini
AppVersion=1.0.0
AppPublisher=Brightness Mini
DefaultDirName={localappdata}\BrightnessMini
DefaultGroupName=Brightness Mini
PrivilegesRequired=lowest
OutputDir=..\dist
OutputBaseFilename=BrightnessMiniInnoSetup
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
SetupIconFile=..\resources\brightness_mini.ico
UninstallDisplayIcon={app}\BrightnessMini.exe

[Tasks]
Name: "startup"; Description: "Run Brightness Mini at Windows startup"; Flags: checkedonce

[Files]
Source: "..\dist\BrightnessMini.exe"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\Brightness Mini"; Filename: "{app}\BrightnessMini.exe"

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "BrightnessMini"; ValueData: """{app}\BrightnessMini.exe"" --startup"; Tasks: startup; Flags: uninsdeletevalue

[Run]
Filename: "{app}\BrightnessMini.exe"; Description: "Launch Brightness Mini"; Flags: nowait postinstall skipifsilent
