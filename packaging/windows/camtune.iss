; SPDX-License-Identifier: GPL-3.0-or-later
; Inno Setup script for the CamTune Windows installer. Built by
; packaging/windows/build-windows.sh:
;   iscc /DAppVersion=0.6.0 /DSourceDir=..\..\dist\CamTune /DOutputDir=..\..\dist camtune.iss

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
AppId={{6F1C2A9E-3B7D-4C55-9E0A-CA4F7D2B1E60}
AppName=CamTune
AppVersion={#AppVersion}
AppVerName=CamTune {#AppVersion}
AppPublisher=CamTune
AppPublisherURL=https://github.com/Artful-DevA/CamTune-Linux-Camera-Controls
AppSupportURL=https://github.com/Artful-DevA/CamTune-Linux-Camera-Controls/issues
DefaultDirName={autopf}\CamTune
DefaultGroupName=CamTune
DisableProgramGroupPage=yes
LicenseFile=..\..\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=CamTune-{#AppVersion}-Windows-Setup
SetupIconFile=..\..\resources\icons\camtune.ico
UninstallDisplayIcon={app}\camtune.exe
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; Registering the virtual camera (a system-wide DirectShow filter) needs
; administrator rights.
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
CloseApplications=yes
RestartApplications=no

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
; Call apps keep the filter DLL loaded while they run; replace it on restart
; if it is in use.
Source: "{#SourceDir}\camtune-vcam.dll"; DestDir: "{app}"; Flags: ignoreversion restartreplace uninsrestartdelete
Source: "{#SourceDir}\*"; Excludes: "camtune-vcam.dll"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\CamTune"; Filename: "{app}\camtune.exe"
Name: "{autodesktop}\CamTune"; Filename: "{app}\camtune.exe"; Tasks: desktopicon

[Run]
Filename: "{sys}\regsvr32.exe"; Parameters: "/s ""{app}\camtune-vcam.dll"""; StatusMsg: "Installing the CamTune virtual camera..."; Flags: runhidden waituntilterminated
Filename: "{app}\camtune.exe"; Description: "{cm:LaunchProgram,CamTune}"; Flags: nowait postinstall skipifsilent runasoriginaluser

[UninstallRun]
Filename: "{sys}\taskkill.exe"; Parameters: "/im camtune.exe /f"; Flags: runhidden; RunOnceId: "StopCamTune"
Filename: "{sys}\regsvr32.exe"; Parameters: "/u /s ""{app}\camtune-vcam.dll"""; Flags: runhidden; RunOnceId: "UnregisterVcam"

[UninstallDelete]
Type: filesandordirs; Name: "{app}"
