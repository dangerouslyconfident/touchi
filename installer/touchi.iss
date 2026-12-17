; touchi's installer, built with Inno Setup 6.7 or later. Build it through CMake,
; which passes the version and file locations:
;
;   cmake --build build --target installer
;
; It installs for the current user only (no admin rights needed) into
; %LOCALAPPDATA%\Programs\touchi, adds a Start menu entry and an entry in
; Settings > Apps for uninstalling, and can start touchi at sign-in.

#if Ver < EncodeVer(6, 7, 0)
  #error Inno Setup 6.7 or later is needed (for the dynamic light/dark style and PNG artwork)
#endif
#ifndef AppVersion
  #error Build this through CMake: cmake --build build --target installer
#endif
; Identifies the app to Windows across versions: never change it.
#define AppGuid "5BBBA2F8-AC52-4043-975A-2CA98BCEB466"

[Setup]
AppId={{{#AppGuid}}
AppName=touchi
AppVersion={#AppVersion}
AppVerName=touchi {#AppVersion}
#ifdef AppPublisher
AppPublisher={#AppPublisher}
#endif
#ifdef AppURL
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}/issues
AppUpdatesURL={#AppURL}/releases
#endif
VersionInfoVersion={#AppVersion}
VersionInfoProductName=touchi
VersionInfoDescription=touchi Setup

PrivilegesRequired=lowest
DefaultDirName={autopf}\touchi
DisableDirPage=auto
DisableProgramGroupPage=yes
DisableReadyPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0

; Windows 11 look, light or dark to match Windows, with touchi's own artwork
; (drawn by `touchi-diag installer-art`).
WizardStyle=modern dynamic windows11
#define WizardImages ArtDir + "\wizard-202.png," + ArtDir + "\wizard-336.png," + ArtDir + "\wizard-534.png"
#define SmallImages ArtDir + "\small-58.png," + ArtDir + "\small-97.png," + ArtDir + "\small-159.png"
WizardImageFile={#WizardImages}
WizardSmallImageFile={#SmallImages}
WizardSmallImageBackColor=none
; Dynamic mode has a separate set for when Windows is dark; the artwork suits both.
WizardImageFileDynamicDark={#WizardImages}
WizardSmallImageFileDynamicDark={#SmallImages}
WizardSmallImageBackColorDynamicDark=none
SetupIconFile=..\res\app.ico
UninstallDisplayIcon={app}\touchi.exe
UninstallDisplayName=touchi

OutputBaseFilename=touchi-setup-{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
; [Code] below asks a running touchi to quit before its files are replaced;
; Restart Manager is only the fallback.
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
SelectTasksLabel2=Choose what else Setup should do, then click Install.
FinishedHeadingLabel=touchi is ready
FinishedLabel=touchi runs in the notification area. Slide a finger along an edge of your touchpad to try it.
FinishedLabelNoIcons=touchi runs in the notification area. Slide a finger along an edge of your touchpad to try it.

[Tasks]
; Only offered on a fresh install. Later, these belong to the app's own settings.
Name: "startup"; Description: "Start touchi when I sign in"; Check: not IsUpgrade
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked; Check: not IsUpgrade

[Files]
Source: "{#AppExe}"; DestDir: "{app}"; DestName: "touchi.exe"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\touchi"; Filename: "{app}\touchi.exe"; Parameters: "--settings"; Comment: "Edge gestures for your touchpad"
Name: "{autodesktop}\touchi"; Filename: "{app}\touchi.exe"; Parameters: "--settings"; Comment: "Edge gestures for your touchpad"; Tasks: desktopicon

[Registry]
; The same entry touchi's own "Start with Windows" switch writes, so the two agree.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "touchi"; ValueData: """{app}\touchi.exe"" --background"; Tasks: startup

[Run]
Filename: "{app}\touchi.exe"; Description: "Open touchi"; Flags: nowait postinstall skipifsilent
; A silent upgrade (winget, for example) puts back the copy it closed.
Filename: "{app}\touchi.exe"; Parameters: "--background"; Flags: nowait; Check: RelaunchSilently

[UninstallRun]
; Closes touchi and turns off "Start with Windows" for this copy.
Filename: "{app}\touchi.exe"; Parameters: "--uninstall"; Flags: runhidden waituntilterminated; RunOnceId: "TouchiCleanup"

[Code]
var
  WasRunning: Boolean;

function IsUpgrade: Boolean;
begin
  Result := RegValueExists(HKCU,
    'Software\Microsoft\Windows\CurrentVersion\Uninstall\' + '{' + '{#AppGuid}' + '}_is1',
    'UninstallString');
end;

function RelaunchSilently: Boolean;
begin
  Result := WizardSilent and WasRunning;
end;

// Windows won't replace a running .exe, so ask touchi to quit first. The new
// copy does the asking, which also reaches one running as administrator.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  ResultCode: Integer;
begin
  Result := '';
  WasRunning := FindWindowByClassName('TouchiMain') <> 0;
  if WasRunning then
  begin
    ExtractTemporaryFile('touchi.exe');
    Exec(ExpandConstant('{tmp}\touchi.exe'), '--quit', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  end;
end;

// With the Ready page skipped, the last page before installing says "Install".
// (Upgrades show no other pages, so they still get the Ready page.)
procedure CurPageChanged(CurPageID: Integer);
begin
  if (CurPageID = wpSelectTasks) or (CurPageID = wpReady) then
    WizardForm.NextButton.Caption := SetupMessage(msgButtonInstall)
  else if CurPageID = wpFinished then
    WizardForm.NextButton.Caption := SetupMessage(msgButtonFinish)
  else
    WizardForm.NextButton.Caption := SetupMessage(msgButtonNext);
end;

// Settings live outside the install folder; offer to remove them too.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  SettingsDir: String;
begin
  if CurUninstallStep <> usPostUninstall then Exit;
  SettingsDir := ExpandConstant('{userappdata}\touchi');
  if DirExists(SettingsDir) and not UninstallSilent then
    if MsgBox('Also delete your touchi settings?' + #13#10#13#10 +
              'Keep them if you might install touchi again.',
              mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
      DelTree(SettingsDir, True, True, True);
end;
