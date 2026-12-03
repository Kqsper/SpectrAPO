; SpectrAPO installer (Inno Setup 6.3 or newer) - https://jrsoftware.org/isinfo.php
; Built by .github/workflows/build.yml:
;   ISCC /DAppVersion=22 /DAppVersionNumeric=22.0.0.0 /DSourceDir=C:\path\to\dist installer\SpectrAPO.iss
;
; Why {app} is "...\SpectrAPO\app" and not "...\SpectrAPO":
;   SpectrAPO.exe copies SpectrAPO_APO.dll into "%ProgramFiles%\SpectrAPO" when the user clicks
;   "Install" on a microphone, and Windows' audio engine (audiodg.exe) keeps that copy loaded.
;   The program files therefore live in a sub-folder, so that this installer never overwrites
;   a DLL that is in use. The application updates its own APO copy at startup.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef AppVersionNumeric
  #define AppVersionNumeric "0.0.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\dist"
#endif

[Setup]
AppId={{6FFCF1D2-2520-4DE0-A7EE-4454B0479E61}
AppName=SpectrAPO
AppVersion={#AppVersion}
AppVerName=SpectrAPO {#AppVersion}
AppPublisher=Kqsper
AppPublisherURL=https://github.com/Kqsper
AppSupportURL=https://github.com/Kqsper
DefaultDirName={autopf}\SpectrAPO\app
DefaultGroupName=SpectrAPO
DisableProgramGroupPage=yes
DisableDirPage=auto
LicenseFile={#SourceDir}\LICENSE
SetupIconFile=..\app\spectrapo.ico
UninstallDisplayIcon={app}\SpectrAPO.exe
OutputDir=..\installer-out
OutputBaseFilename=SpectrAPO-Setup
VersionInfoVersion={#AppVersionNumeric}
VersionInfoCompany=Kqsper
VersionInfoDescription=SpectrAPO setup
VersionInfoProductName=SpectrAPO
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english";  MessagesFile: "compiler:Default.isl"
Name: "french";   MessagesFile: "compiler:Languages\French.isl"
Name: "spanish";  MessagesFile: "compiler:Languages\Spanish.isl"
Name: "german";   MessagesFile: "compiler:Languages\German.isl"

[CustomMessages]
english.UninstallWarn=Before uninstalling, open SpectrAPO and click "Uninstall" on each microphone where it is installed, so that Windows restores the original microphone settings.%n%nContinue with the removal of the program?
french.UninstallWarn=Avant de désinstaller, ouvrez SpectrAPO et cliquez sur « Désinstaller » pour chaque micro sur lequel il est installé, afin que Windows retrouve les réglages d'origine du micro.%n%nContinuer la suppression du programme ?
spanish.UninstallWarn=Antes de desinstalar, abra SpectrAPO y haga clic en «Desinstalar» en cada micrófono en el que esté instalado, para que Windows restaure la configuración original del micrófono.%n%n¿Continuar con la eliminación del programa?
german.UninstallWarn=Öffnen Sie vor der Deinstallation SpectrAPO und klicken Sie bei jedem Mikrofon, auf dem es installiert ist, auf „Deinstallieren“, damit Windows die ursprünglichen Mikrofoneinstellungen wiederherstellt.%n%nProgramm jetzt entfernen?
english.AfterInstall=Open SpectrAPO, choose your microphone, then click "Install on this microphone".
french.AfterInstall=Ouvrez SpectrAPO, choisissez votre micro, puis cliquez sur « Installer sur ce micro ».
spanish.AfterInstall=Abra SpectrAPO, elija su micrófono y haga clic en «Instalar en este micrófono».
german.AfterInstall=Öffnen Sie SpectrAPO, wählen Sie Ihr Mikrofon und klicken Sie auf „Auf diesem Mikrofon installieren“.

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
; SpectrAPO.exe, SpectrAPO_APO.dll, the 11 plugin DLLs, LICENSE and THIRD-PARTY-NOTICES.txt
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\SpectrAPO"; Filename: "{app}\SpectrAPO.exe"
Name: "{autodesktop}\SpectrAPO"; Filename: "{app}\SpectrAPO.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\SpectrAPO.exe"; Description: "{cm:LaunchProgram,SpectrAPO}"; Flags: nowait postinstall skipifsilent shellexec

[Code]
procedure KillApp;
var
  rc: Integer;
begin
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM SpectrAPO.exe', '', SW_HIDE, ewWaitUntilTerminated, rc);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  KillApp;            // an old SpectrAPO.exe (tray icon) would keep its files locked
  Result := '';
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and (not WizardSilent) then
    MsgBox(CustomMessage('AfterInstall'), mbInformation, MB_OK);
end;

function InitializeUninstall(): Boolean;
begin
  if UninstallSilent then
    Result := True
  else
    Result := MsgBox(CustomMessage('UninstallWarn'), mbConfirmation, MB_YESNO) = IDYES;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  rc: Integer;
begin
  if CurUninstallStep = usUninstall then
  begin
    KillApp;
    // "Start with Windows" option of SpectrAPO = scheduled task named "SpectrAPO"
    Exec(ExpandConstant('{sys}\schtasks.exe'), '/Delete /TN "SpectrAPO" /F', '', SW_HIDE, ewWaitUntilTerminated, rc);
  end;
end;
