; gnucash.iss: Inno Setup script for the gnucash-shunk-ext setup program on Windows.
;
; Written 2026-12-24 for gnucash-shunk-ext, after the official GnuCash installer script
; (github.com/Gnucash/gnucash-on-windows, inno_setup/gnucash-mingw64.iss; Copyright 2004-2005
; Christian Stimming, 2017 John Ralls), for a 64-bit MSYS2 UCRT64 build.
;
; This program is free software; you can redistribute it and/or modify it under the terms of the
; GNU General Public License as published by the Free Software Foundation; either version 2 of
; the License, or (at your option) any later version.
;
; This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See
; the GNU General Public License for more details.
;
; bundle.sh runs it with /DStage, /DOutputDir, /DOutputName, /DAppVersion and /DNumericVersion.

#ifndef Stage
  #error Run bundle.sh, which defines Stage, the folder made from the install
#endif

[Setup]
; Its own id, so that it never takes the place of an official GnuCash in Windows' list of programs.
AppId={{080A43C0-4DC4-48EA-BA64-C5A549B40B27}
AppName=GnuCash (shunk-ext)
AppVersion={#AppVersion}
AppVerName=GnuCash (shunk-ext) {#AppVersion}
VersionInfoVersion={#NumericVersion}
AppPublisher=gnucash-shunk-ext, a personal fork of GnuCash
AppPublisherURL=https://github.com/cshunk/gnucash-shunk-ext
AppSupportURL=https://github.com/cshunk/gnucash-shunk-ext
DefaultDirName={autopf}\GnuCash-shunk-ext
DefaultGroupName=GnuCash (shunk-ext)
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
PrivilegesRequired=admin
ChangesAssociations=yes
Compression=lzma2
SolidCompression=yes
OutputDir={#OutputDir}
OutputBaseFilename={#OutputName}
LicenseFile={#Stage}\share\doc\gnucash\LICENSE
SetupIconFile={#Stage}\share\gnucash\pixmaps\gnucash-icon.ico
UninstallDisplayIcon={app}\share\gnucash\pixmaps\gnucash-icon.ico
WizardStyle=modern

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "association"; Description: "Open .gnucash files with this GnuCash"; GroupDescription: "Files:"

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion

[Icons]
Name: "{group}\GnuCash"; Filename: "{app}\bin\gnucash.exe"; WorkingDir: "{userdocs}"; IconFilename: "{app}\share\gnucash\pixmaps\gnucash-icon.ico"
Name: "{group}\Setting up cloud saving"; Filename: "{app}\share\doc\gnucash\cloud-saving.md"; Check: FileExists(ExpandConstant('{app}\share\doc\gnucash\cloud-saving.md'))
Name: "{group}\{cm:UninstallProgram,GnuCash (shunk-ext)}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\GnuCash"; Filename: "{app}\bin\gnucash.exe"; WorkingDir: "{userdocs}"; IconFilename: "{app}\share\gnucash\pixmaps\gnucash-icon.ico"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.gnucash"; ValueType: string; ValueName: ""; ValueData: "GnuCash.Financial.Data"; Flags: uninsdeletevalue; Tasks: association
Root: HKA; Subkey: "Software\Classes\GnuCash.Financial.Data"; ValueType: string; ValueName: ""; ValueData: "GnuCash Financial Data"; Flags: uninsdeletekey; Tasks: association
Root: HKA; Subkey: "Software\Classes\GnuCash.Financial.Data\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\share\gnucash\pixmaps\gnucash-icon.ico"; Tasks: association
Root: HKA; Subkey: "Software\Classes\GnuCash.Financial.Data\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\bin\gnucash.exe"" ""%1"""; Tasks: association

[Run]
Filename: "{app}\bin\gnucash.exe"; Description: "{cm:LaunchProgram,GnuCash}"; WorkingDir: "{userdocs}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; Guile's compiled files can be rewritten while GnuCash runs.
Type: filesandordirs; Name: "{app}\lib\guile"
Type: filesandordirs; Name: "{app}\share\guile"

[Code]
function OtherGnuCashInstalled(): Boolean;
var
  Key: String;
begin
  Key := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\GnuCash_is1';
  Result := RegKeyExists(HKLM32, Key) or RegKeyExists(HKLM64, Key) or RegKeyExists(HKCU, Key);
end;

function InitializeSetup(): Boolean;
begin
  Result := True;
  if OtherGnuCashInstalled() and not WizardSilent() then
    Result := MsgBox('An official GnuCash is installed on this computer.' + #13#10#13#10 +
      'This GnuCash installs beside it and doesn''t remove it. Both use the same preferences, and ' +
      'this one may save files that the other can''t open. To replace the other one, cancel, ' +
      'uninstall it in Settings > Apps, and run this setup again.' + #13#10#13#10 +
      'Install anyway?', mbConfirmation, MB_YESNO) = IDYES;
end;
