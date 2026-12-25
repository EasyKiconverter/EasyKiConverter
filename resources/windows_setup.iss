; EasyKiConverter Inno Setup Script

#define MyAppName "EasyKiConverter"
#define MyAppPublisher "tangsangsimida"
#define MyAppURL "https://github.com/EasyKiconverter/EasyKiConverter"
#define MyAppExeName "easykiconverter.exe"
#ifndef TargetArch
#define TargetArch "x86_64"
#endif

; 这些变量将通过命令行定义传入
;#define MyAppVersion "3.0.0"
;#define SourceDir "..\build\bin\Release"
;#define AppIconPath "..\resources\icons\app_icon.ico"
;#define LicensePath "..\LICENSE"

[Setup]
; NOTE: The value of AppId uniquely identifies this application.
; Do not use the same AppId value in installers for other applications.
; (To generate a new GUID, click Tools | Generate GUID inside the IDE.)
AppId={{8C6E9E12-9A44-4F8A-8B3C-9B8D7E6F5A4B}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
DefaultDirName={autopf}\{#MyAppName}
DisableProgramGroupPage=yes
#if TargetArch == "arm64"
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
#elif TargetArch == "x86_64"
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
#else
#error Unsupported target architecture
#endif
CloseApplications=no
RestartApplications=no
UsePreviousAppDir=yes
UsePreviousTasks=yes
; 要求管理员权限
PrivilegesRequired=admin
; 卸载时显示程序图标
UninstallDisplayIcon={app}\{#MyAppExeName}
#ifdef LicensePath
LicenseFile={#LicensePath}
#else
LicenseFile=..\LICENSE
#endif
#ifdef AppIconPath
SetupIconFile={#AppIconPath}
#else
SetupIconFile=..\resources\icons\app_icon.ico
#endif
OutputBaseFilename=EasyKiConverter_{#MyAppVersion}_Setup
Compression=lzma
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
#if FileExists(AddBackslash(CompilerPath) + "Languages\ChineseSimplified.isl")
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
#endif

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
; 所有依赖文件 (递归)
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
; 注意：SourceDir 应该是已经包含所有 DLL 的目录

[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[Code]
var
  InstallLock: THandle;

function CreateInstallLock(Security: Cardinal; Owner: Boolean; Name: String): THandle;
  external 'CreateMutexW@kernel32.dll stdcall';
function CloseInstallLock(Handle: THandle): Boolean;
  external 'CloseHandle@kernel32.dll stdcall';

procedure ReleaseInstallLock();
begin
  if InstallLock <> 0 then
  begin
    CloseInstallLock(InstallLock);
    InstallLock := 0;
  end;
end;

// 先锁定最终选择的目标目录，再复查所有程序和日志进程的运行标记。
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Key: String;
  Existing, Updating, Authorized: Boolean;
  Token: String;
begin
  ReleaseInstallLock();
  Key := Lowercase(GetSHA256OfUnicodeString(Lowercase(RemoveBackslashUnlessRoot(ExpandFileName(ExpandConstant('{app}'))))));
  InstallLock := CreateInstallLock(0, False, 'Global\EasyKiConverter.Installing.' + Key);
  Existing := DLLGetLastError() = 183;
  Token := ExpandConstant('{param:EASYKIUPDATE|}');
  Updating := CheckForMutexes('Global\EasyKiConverter.Updating.' + Key);
  Authorized := (Length(Token) = 32) and Updating and
    CheckForMutexes('Global\EasyKiConverter.Transaction.' + Key) and
    CheckForMutexes('Global\EasyKiConverter.Handoff.' + Token + '.' + Key);
  if (InstallLock = 0) or Existing or
     CheckForMutexes('Global\EasyKiConverter.Running.' + Key) or
     ((Updating or (Token <> '')) and not Authorized) then
  begin
    ReleaseInstallLock();
    Result := '安装目录正在使用，请退出同目录的 EasyKiConverter 实例后重试。'#13#10 +
              'Close EasyKiConverter instances using this installation directory and try again.';
  end
  else
    Result := '';
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    ReleaseInstallLock();
end;

procedure DeinitializeSetup();
begin
  ReleaseInstallLock();
end;

// 升级及卸载仅处理安装器管理的程序文件，保留配置、日志、历史和用户导出目录。
