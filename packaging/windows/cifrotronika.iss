#ifndef ARCH
  #define ARCH "x64"
#endif
#ifndef VERSION
  #define VERSION "1.0.0"
#endif
#ifndef ARTIFACTS_DIR
  #define ARTIFACTS_DIR "build/cifrotronika_artefacts/Release"
#endif
#ifndef REPO_ROOT
  #define REPO_ROOT "../.."
#endif

[Setup]
AppId={{8D6B2A1E-9C4F-4E3A-B1B4-7D8E2F4A1C01}
AppName=cifrotronika
AppVersion={#VERSION}
AppPublisher=DakMega
AppPublisherURL=https://t.me/cifrotronika_bot
DefaultDirName={autopf}\cifrotronika
DefaultGroupName=cifrotronika
LicenseFile={#REPO_ROOT}\EULA.md
OutputDir={#REPO_ROOT}\dist
OutputBaseFilename=cifrotronika-Setup-Windows-{#ARCH}-v{#VERSION}
Compression=lzma2/ultra64
SolidCompression=yes
ArchitecturesInstallIn64BitMode=x64compatible arm64
WizardStyle=modern
PrivilegesRequired=admin

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"

[Types]
Name: "full"; Description: "Full installation (VST3 Plugin + Standalone App + Free TDK Demo Profiles)"
Name: "vst3"; Description: "VST3 Plugin + Free TDK Demo Profiles"
Name: "custom"; Description: "Custom installation"; Flags: iscustom

[Components]
Name: "vst3"; Description: "cifrotronika VST3 Plugin"; Types: full vst3 custom
Name: "standalone"; Description: "cifrotronika Standalone Application"; Types: full custom
Name: "profiles"; Description: "Free Demo Tape Profiles (Elektronika-004 TDK LX & Technics RS-4 TDK-FE)"; Types: full vst3 custom

[Files]
; VST3 Bundle
Source: "{#ARTIFACTS_DIR}\VST3\cifrotronika.vst3\*"; DestDir: "{commoncf64}\VST3\cifrotronika.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
; Standalone Executable
Source: "{#ARTIFACTS_DIR}\Standalone\cifrotronika.exe"; DestDir: "{app}"; Components: standalone; Flags: ignoreversion
; Free Demo .tpdb Tape Profiles
Source: "{#REPO_ROOT}\packaging\demo_profiles\*.tpdb"; DestDir: "{commonappdata}\DakMega\cifrotronika\TapeProfiles"; Components: profiles; Flags: ignoreversion
; Legal & Licensing Documents
Source: "{#REPO_ROOT}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#REPO_ROOT}\LICENSES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#REPO_ROOT}\EULA.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#REPO_ROOT}\DISCLAIMER.md"; DestDir: "{app}"; Flags: ignoreversion

[Dirs]
Name: "{userdocs}\cifrotronika\TapeProfiles"; Flags: uninsneveruninstall

[Icons]
Name: "{group}\cifrotronika (Standalone)"; Filename: "{app}\cifrotronika.exe"; Components: standalone
Name: "{group}\Uninstall cifrotronika"; Filename: "{uninstallexe}"

[Code]
var
  RemoveUserDataCheck: Boolean;

procedure AskRemoveUserData();
var
  Form: TSetupForm;
  CheckBox: TNewCheckBox;
  OkButton: TNewButton;
  IsRus: Boolean;
begin
  RemoveUserDataCheck := False;
  if UninstallSilent then
    Exit;

  IsRus := (ActiveLanguage = 'russian');
  Form := CreateCustomForm();
  try
    Form.ClientWidth := ScaleX(400);
    Form.ClientHeight := ScaleY(104);
    Form.Position := poScreenCenter;
    if IsRus then
      Form.Caption := 'Удаление cifrotronika — данные пользователя'
    else
      Form.Caption := 'Uninstall cifrotronika — User Data';

    CheckBox := TNewCheckBox.Create(Form);
    CheckBox.Parent := Form;
    CheckBox.Left := ScaleX(16);
    CheckBox.Top := ScaleY(20);
    CheckBox.Width := ScaleX(368);
    CheckBox.Height := ScaleY(24);
    CheckBox.Checked := False;
    if IsRus then
      CheckBox.Caption := 'Удалить базу профилей ленты (.tpdb) и файлы лицензий'
    else
      CheckBox.Caption := 'Delete Tape Profiles database (.tpdb) and license files';

    OkButton := TNewButton.Create(Form);
    OkButton.Parent := Form;
    OkButton.Left := ScaleX(296);
    OkButton.Top := ScaleY(62);
    OkButton.Width := ScaleX(88);
    OkButton.Height := ScaleY(26);
    if IsRus then
      OkButton.Caption := 'Продолжить'
    else
      OkButton.Caption := 'Continue';
    OkButton.ModalResult := mrOk;
    OkButton.Default := True;

    Form.ShowModal();
    RemoveUserDataCheck := CheckBox.Checked;
  finally
    Form.Free();
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
  begin
    AskRemoveUserData();
  end
  else if CurUninstallStep = usPostUninstall then
  begin
    if RemoveUserDataCheck then
    begin
      DelTree(ExpandConstant('{userdocs}\cifrotronika'), True, True, True);
      DelTree(ExpandConstant('{userappdata}\DakMega\cifrotronika'), True, True, True);
      DelTree(ExpandConstant('{commonappdata}\DakMega\cifrotronika'), True, True, True);
    end;
  end;
end;
