; Installer for AlienTools Unified. Build it with build-installer.ps1, which passes SourceExe.
; Everything the application needs is part of Windows, so the exe and the license are the only files.

#ifndef SourceExe
  #error Build with build-installer.ps1
#endif
#define AppName "AlienTools Unified"
#define AppExe "alien-unified.exe"
#define AppVersion GetVersionNumbersString(SourceExe)
#define AppUrl "https://github.com/BelcherG/alien-tools-unified"

[Setup]
AppId={{B3B583B0-B65B-438B-8A5D-0F589CC1DCEE}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=BelcherG
AppPublisherURL={#AppUrl}
AppSupportURL={#AppUrl}/issues
AppComments=Based on AlienTools by T-Troll
VersionInfoVersion={#AppVersion}
; The application expects this folder (Startup.cpp), and only administrators can change it. So it cannot be chosen.
DefaultDirName={commonpf}\{#AppName}
DisableDirPage=yes
DisableProgramGroupPage=yes
UsePreviousTasks=no
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
LicenseFile=..\..\LICENSE
SetupIconFile=..\..\alienrgb-gui\alien.ico
UninstallDisplayIcon={app}\{#AppExe}
WizardStyle=modern
OutputBaseFilename=AlienToolsUnified-Setup-{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
; CloseApplication below does this, so that the application can return to the earlier thermal mode.
CloseApplications=no
; Only for the settings, which the user is asked about.
UsedUserAreasWarning=no

[Tasks]
Name: startup; Description: "Start with Windows, as administrator (only the icon in the notification area shows)"; Flags: unchecked

[Files]
Source: "{#SourceExe}"; DestDir: "{app}"; DestName: "{#AppExe}"; Flags: ignoreversion
Source: "..\..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"

[Run]
; Without this flag, Windows would start it as an ordinary user, which fails because it requires administrator rights.
Filename: "{app}\{#AppExe}"; Description: "Open {#AppName}"; Flags: postinstall nowait skipifsilent runascurrentuser

[Code]
const
  WindowClass = 'AlienToolsUnified.Shell';
  RunningMutex = 'Local\AlienToolsUnified.SingleInstance';
  WM_CLOSE = $0010;
  SupportedModel = 'Alienware m16 R1 AMD';

// Asks the application to end, as its own Exit does: it then returns to the earlier thermal mode.
function CloseApplication: Boolean;
var
  Window: HWND;
  Waited: Integer;
begin
  Window := FindWindowByClassName(WindowClass);
  if Window <> 0 then
    PostMessage(Window, WM_CLOSE, 0, 0);
  Waited := 0;
  while CheckForMutexes(RunningMutex) and (Waited < 15000) do
  begin
    Sleep(200);
    Waited := Waited + 200;
  end;
  Result := not CheckForMutexes(RunningMutex);
end;

function StartupTaskExists: Boolean;
var
  Code: Integer;
begin
  Result := Exec(ExpandConstant('{sys}\schtasks.exe'), '/query /tn "{#AppName}"', '', SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
end;

// The application's own setup for this; see Startup.cpp.
function ChangeStartup(const Action: String): Boolean;
var
  Code: Integer;
begin
  Result := Exec(ExpandConstant('{app}\{#AppExe}'), '--startup=' + Action, '', SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
  Log(Format('Start with Windows, %s: exit code %d', [Action, Code]));
end;

// From WMI: the copy in the registry is empty on the m16 R1.
function ComputerModel: String;
var
  Locator, Service, Computers, Computer: Variant;
begin
  Result := 'unknown';
  try
    Locator := CreateOleObject('WbemScripting.SWbemLocator');
    Service := Locator.ConnectServer('.', 'root\CIMV2');
    Computers := Service.ExecQuery('SELECT Model FROM Win32_ComputerSystem');
    Computer := Computers.ItemIndex(0);
    Result := Computer.Model;
  except
    Log('The computer model could not be read: ' + GetExceptionMessage);
  end;
  Log('Computer model: ' + Result);
end;

function InitializeSetup: Boolean;
var
  Model: String;
begin
  Result := True;
  Model := ComputerModel;
  if CompareText(Trim(Model), SupportedModel) <> 0 then
    Result := SuppressibleMsgBox('{#AppName} was made for and tested on the ' + SupportedModel + ' only. This computer is: ' + Model + '.' + #13#10#13#10 +
      'Lighting and cooling may not work here. Install it anyway?', mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES;
end;

var
  StartupShown: Boolean;

procedure CurPageChanged(CurPageID: Integer);
begin
  if (CurPageID = wpSelectTasks) and not StartupShown then
  begin
    StartupShown := True;
    if StartupTaskExists then // It may have been turned on in the application.
      WizardSelectTasks('startup');
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if not CloseApplication then
    Result := '{#AppName} is still running. Right-click its icon in the notification area, choose Exit, then try again.';
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep <> ssPostInstall then
    exit;
  if WizardIsTaskSelected('startup') then
  begin
    if not ChangeStartup('on') then
      SuppressibleMsgBox('Starting with Windows could not be turned on. You can try again on the Settings page.', mbError, MB_OK, IDOK);
  end
  else if not WizardSilent and StartupTaskExists then
    ChangeStartup('off');
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Settings: String;
begin
  if CurUninstallStep = usUninstall then
  begin
    if not CloseApplication then
    begin
      SuppressibleMsgBox('{#AppName} is still running. Right-click its icon in the notification area, choose Exit, then try again.', mbError, MB_OK, IDOK);
      Abort;
    end;
    if StartupTaskExists then
      ChangeStartup('off');
  end;
  if CurUninstallStep = usPostUninstall then
  begin
    Settings := ExpandConstant('{localappdata}\AlienToolsUnified');
    if DirExists(Settings) and (SuppressibleMsgBox('Also delete your lighting and cooling settings and the log?' + #13#10#13#10 + Settings,
      mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES) then
      DelTree(Settings, True, True, True);
  end;
end;
