; SPDX-License-Identifier: GPL-3.0-or-later
#ifndef AppVersion
  #error AppVersion must be supplied by release-windows.ps1
#endif
[Setup]
AppId={{7F8718EC-B8DD-4FC0-95D8-81A347679F68}
AppName=shDigital
AppVersion={#AppVersion}
AppPublisher=AA5SH
DefaultDirName={localappdata}\Programs\shDigital
DefaultGroupName=shDigital
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#ReleaseDir}
OutputBaseFilename={#OutputBase}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\shDigital.exe
CloseApplications=yes
[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
[Icons]
Name: "{group}\shDigital"; Filename: "{app}\shDigital.exe"
[Run]
Filename: "{app}\shDigital.exe"; Description: "Launch shDigital"; Flags: nowait postinstall skipifsilent
