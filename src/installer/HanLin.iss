#define HanLinProduct "IME"
#define HanLinAppIcon "..\HanLin\icons\hanlin.ico"
#define MyAppName "寒淋输入法"
#ifndef MyAppVersion
#define MyAppVersion "2.2.0"
#endif
#define MyAppVersionQuad MyAppVersion + ".0"
#define MyAppPublisher "TangSong777"
#define MyAppURL "https://github.com/TangSong777/HanLin-IME"
#define SetupIntroZh "寒淋是 Windows 本地拼音输入法。安装程序需要管理员权限来注册输入服务。"
#define SetupIntroEn "HanLin is a local Pinyin input method. Windows requires administrator permission to register the input service."

#ifndef PayloadDir
  #error Use build-installer.ps1 to prepare PayloadDir.
#endif

#define Tip64Hash GetSHA256OfFile(PayloadDir + "\x64\HanLinTip.dll")
#define Tip86Hash GetSHA256OfFile(PayloadDir + "\x86\HanLinTip.dll")
#define Tip64Name "HanLinTip-" + MyAppVersion + "-" + Copy(Tip64Hash, 1, 12) + ".dll"
#define Tip86Name "HanLinTip-" + MyAppVersion + "-" + Copy(Tip86Hash, 1, 12) + ".dll"

#include "Brand\HanLinWizard.iss"

[Setup]
AppId={{8F3A7C21-4D6B-4E59-9A2F-7C1B5E8D3A04}
AppVersion={#MyAppVersion}
VersionInfoVersion={#MyAppVersionQuad}
VersionInfoProductName={#MyAppName}
VersionInfoDescription={#MyAppName} 安装程序
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
DefaultDirName={code:DefaultInstallDir}
UsePreviousAppDir=no
LicenseFile=payload\LICENSE.txt
OutputDir=output
OutputBaseFilename=HanLin-Setup-{#MyAppVersion}
PrivilegesRequired=admin
UninstallDisplayIcon={app}\HanLinHost.exe

[Files]
Source: "{#PayloadDir}\HanLinHost.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\HanLinTools.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\HanLinTools.exe.config"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\Sync-HanLin.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\rime.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\Migrate-HanLinUserData.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\x86\HanLinTip.dll"; DestDir: "{app}\x86"; DestName: "{#Tip86Name}"; Flags: onlyifdoesntexist regserver 32bit uninsrestartdelete
Source: "{#PayloadDir}\x64\HanLinTip.dll"; DestDir: "{app}\x64"; DestName: "{#Tip64Name}"; Flags: onlyifdoesntexist regserver 64bit uninsrestartdelete
Source: "{#PayloadDir}\data\*"; DestDir: "{app}\RuntimeData"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#PayloadDir}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion recursesubdirs

[InstallDelete]
Type: files; Name: "{app}\tools\WordManager.vbs"
Type: files; Name: "{app}\tools\WordManager.ps1"
Type: files; Name: "{app}\tools\WordManagerData.ps1"
Type: files; Name: "{app}\tools\WordManagerDeployment.ps1"
Type: files; Name: "{app}\tools\gen-mixed-tokens.ps1"

[Registry]
Root: HKLM64; Subkey: "SOFTWARE\HanLin"; ValueType: string; ValueName: "InstallRoot"; ValueData: "{app}"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKLM32; Subkey: "SOFTWARE\HanLin"; ValueType: string; ValueName: "InstallRoot"; ValueData: "{app}"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKLM64; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "HanLin"; ValueData: """{app}\HanLinHost.exe"""; Flags: uninsdeletevalue

[Icons]
Name: "{group}\启动寒淋输入法"; Filename: "{app}\HanLinHost.exe"
Name: "{group}\设置"; Filename: "{app}\HanLinTools.exe"; Parameters: "--settings"
Name: "{group}\自定义词条"; Filename: "{app}\HanLinTools.exe"; Parameters: "--words"
Name: "{group}\打字统计"; Filename: "{app}\HanLinTools.exe"; Parameters: "--stats"
Name: "{group}\卸载寒淋输入法"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}\HanLinHost.exe"; Parameters: "--enable-profile"; Flags: runasoriginaluser runhidden waituntilterminated; Check: StartAfterSetup
Filename: "{app}\HanLinHost.exe"; Description: "{cm:HanLinLaunch,{cm:HanLinIMEName}}"; Flags: postinstall runasoriginaluser nowait skipifsilent; Check: StartAfterSetup
Filename: "{app}\HanLinHost.exe"; Flags: runasoriginaluser nowait skipifnotsilent; Check: StartAfterSetup

[UninstallRun]
Filename: "{app}\HanLinHost.exe"; Parameters: "--stop"; Flags: runhidden waituntilterminated; RunOnceId: "StopHanLinHost"

[Code]
function StartAfterSetup: Boolean;
begin
  Result := ExpandConstant('{param:HANLINDEFERSTART|0}') <> '1';
end;

function DefaultInstallDir(Param: string): string;
begin
  if not RegQueryStringValue(HKLM64, 'SOFTWARE\HanLin', 'InstallRoot', Result) or (Result = '') then
    Result := ExpandConstant('{autopf}\HanLin');
end;

function PrepareToInstall(var NeedsRestart: Boolean): string;
var
  AppDir, ExistingHost, Tip64, Tip86: string;
  ResultCode: Integer;
begin
  Result := '';
  AppDir := WizardDirValue;
  Tip64 := AddBackslash(AppDir) + 'x64\{#Tip64Name}';
  Tip86 := AddBackslash(AppDir) + 'x86\{#Tip86Name}';
  if (FileExists(Tip64) and (CompareText(GetSHA256OfFile(Tip64), '{#Tip64Hash}') <> 0)) or
     (FileExists(Tip86) and (CompareText(GetSHA256OfFile(Tip86), '{#Tip86Hash}') <> 0)) then
  begin
    Result := '已安装的寒淋输入组件摘要异常。';
    exit;
  end;
  ExistingHost := AddBackslash(AppDir) + 'HanLinHost.exe';
  if FileExists(ExistingHost) then
  begin
    ExtractTemporaryFile('HanLinHost.exe');
    if not Exec(ExpandConstant('{tmp}\HanLinHost.exe'), '--stop', ExpandConstant('{tmp}'), SW_HIDE,
                ewWaitUntilTerminated, ResultCode) or (ResultCode <> 0) then
      Result := '寒淋后端尚未退出。请关闭后重试。';
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  ClassKey, ProfileKey, Registered, Tip64, Tip86: string;
  IconIndex: Cardinal;
begin
  if CurStep <> ssPostInstall then exit;
  ClassKey := 'Software\Classes\CLSID\{0857A4AE-7B77-47F3-98EC-FC98F5980111}\InprocServer32';
  Tip64 := ExpandConstant('{app}\x64\{#Tip64Name}');
  Tip86 := ExpandConstant('{app}\x86\{#Tip86Name}');
  if not RegQueryStringValue(HKLM32, ClassKey, '', Registered) or (CompareText(Registered, Tip86) <> 0) then
    RegisterServer(False, Tip86, False);
  { The two architectures share a profile. Repair it also on reinstall, when DLL copying may be skipped. }
  ProfileKey := 'SOFTWARE\Microsoft\CTF\TIP\{0857A4AE-7B77-47F3-98EC-FC98F5980111}\LanguageProfile\0x00000804\{0EDFAE44-206D-4A8C-89FE-52873569623A}';
  if not RegQueryStringValue(HKLM64, ClassKey, '', Registered) or (CompareText(Registered, Tip64) <> 0) or
     not RegQueryStringValue(HKLM64, ProfileKey, 'IconFile', Registered) or (CompareText(Registered, Tip64) <> 0) or
     not RegQueryDWordValue(HKLM64, ProfileKey, 'IconIndex', IconIndex) or (IconIndex <> $FFFFFF9C) then
    RegisterServer(True, Tip64, False);
end;
