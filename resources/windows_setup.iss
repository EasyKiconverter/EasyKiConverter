; EasyKiConverter Inno Setup Script

#define MyAppName "EasyKiConverter"
#define MyAppPublisher "tangsangsimida"
#define MyAppURL "https://github.com/EasyKiconverter/EasyKiConverter"
#define MyAppExeName "easykiconverter.exe"
#ifndef TargetArch
#define TargetArch "x86_64"
#endif

; 旧版实例检测的进程名规则（v3.1.16 及更早版本不创建任何互斥体，只能按进程名拦截）：
; 主程序命中 easykiconverter*.exe（忽略大小写）；更新助手及其副本、安装器自身命名必须排除。
#define AppProcessPrefix "easykiconverter"
#define AppProcessSuffix ".exe"
#define UpdateWorkerName "easyki-update-worker"
#define UpdateWorkerCopyPrefix "worker-"
#define SetupExeMarker "_setup"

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
VersionInfoProductName={#MyAppName}
VersionInfoProductTextVersion={#MyAppVersion}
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

const
  TH32CS_SNAPPROCESS = $2; // 进程快照标志（Toolhelp32）
  AppProcessPrefix = '{#AppProcessPrefix}'; // 主程序进程名前缀（旧版实例检测）
  AppProcessSuffix = '{#AppProcessSuffix}'; // 主程序进程名后缀（旧版实例检测）
  UpdateWorkerName = '{#UpdateWorkerName}'; // 更新助手进程名，不计入实例
  UpdateWorkerCopyPrefix = '{#UpdateWorkerCopyPrefix}'; // 更新助手副本名前缀，不计入实例
  SetupExeMarker = '{#SetupExeMarker}'; // 安装器自身命名标记，不计入实例

type
  // PROCESSENTRY32W（x86 布局）：Inno Setup 6 的 Setup 引擎固定为 32 位 x86，
  // ULONG_PTR 按 4 字节排布；快照对 x86/x64/arm64 进程均可见映像名，
  // 主程序文件名 easykiconverter.exe 不随 TargetArch 变化。
  TProcessEntry32W = record
    dwSize: Cardinal; // 结构大小（字节）
    cntUsage: Cardinal; // 引用计数（系统保留）
    th32ProcessID: Cardinal; // 进程 ID
    th32DefaultHeapID: Cardinal; // 默认堆 ID（x86 下 ULONG_PTR 为 4 字节）
    th32ModuleID: Cardinal; // 模块 ID（系统保留）
    cntThreads: Cardinal; // 线程数
    th32ParentProcessID: Cardinal; // 父进程 ID
    pcPriClassBase: Longint; // 基本优先级
    dwFlags: Cardinal; // 进程标志
    szExeFile: array[0..259] of Char; // 可执行文件名（MAX_PATH）
  end;

function CreateToolhelp32Snapshot(dwFlags: Cardinal; th32ProcessID: Cardinal): THandle;
  external 'CreateToolhelp32Snapshot@kernel32.dll stdcall';
function Process32FirstW(hSnapshot: THandle; var lppe: TProcessEntry32W): Boolean;
  external 'Process32FirstW@kernel32.dll stdcall';
function Process32NextW(hSnapshot: THandle; var lppe: TProcessEntry32W): Boolean;
  external 'Process32NextW@kernel32.dll stdcall';
function CloseToolSnapshot(Handle: THandle): Boolean;
  external 'CloseHandle@kernel32.dll stdcall';
function SetupProcessId(): Cardinal;
  external 'GetCurrentProcessId@kernel32.dll stdcall';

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

// 进程名是否属于须拦截的应用实例：主程序 easykiconverter*.exe，排除更新助手、助手副本和安装器自身命名。
function IsAppInstanceProcessName(ExeName: String): Boolean;
var
  Lower: String; // 小写进程名
  Tail: String; // 进程名结尾
begin
  Lower := Lowercase(ExeName);
  Tail := Copy(Lower, Length(Lower) - Length(AppProcessSuffix) + 1, Length(AppProcessSuffix));
  Result := (Pos(AppProcessPrefix, Lower) = 1) and (Tail = AppProcessSuffix) and
    (Pos(UpdateWorkerName, Lower) <> 1) and (Pos(UpdateWorkerCopyPrefix, Lower) <> 1) and
    (Pos(SetupExeMarker, Lower) = 0);
end;

// 枚举进程表查找仍在运行的应用主程序（含旧版）；跳过安装器自身进程。
function AnyAppInstanceProcessRunning(): Boolean;
var
  Snapshot: THandle; // 进程快照句柄
  Entry: TProcessEntry32W; // 当前进程记录
  ExeName: String; // 有界读取快照中的宽字符进程名
  Index: Integer; // 当前宽字符偏移
begin
  Result := False;
  Snapshot := CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  Entry.dwSize := SizeOf(Entry);
  if (Snapshot <> 0) and Process32FirstW(Snapshot, Entry) then
  begin
    repeat
      ExeName := '';
      for Index := 0 to 259 do
      begin
        if Entry.szExeFile[Index] = #0 then
          Break;
        ExeName := ExeName + Entry.szExeFile[Index];
      end;
      if (Entry.th32ProcessID <> SetupProcessId()) and IsAppInstanceProcessName(ExeName) then
      begin
        Result := True;
        Break;
      end;
    until not Process32NextW(Snapshot, Entry);
  end;
  if Snapshot <> 0 then
    CloseToolSnapshot(Snapshot);
end;

// 先锁定最终选择的目标目录，再复查所有程序和日志进程的运行标记。
// 互斥体之外补充进程名检测：v3.1.16 及更早的旧版不创建任何互斥体，仅能按进程名拦截。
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
  else if not Authorized and AnyAppInstanceProcessRunning() then
  begin
    // 授权升级链路由更新助手负责退出进程，手工安装才做进程名拦截。
    if WizardSilent() then
    begin
      // 静默安装不弹窗，直接中止，避免锁定文件中止时残留新旧混合文件。
      ReleaseInstallLock();
      Result := '检测到 EasyKiConverter 仍在运行，请退出后重新运行安装程序。'#13#10 +
                'EasyKiConverter is still running. Close it and run Setup again.';
    end
    else
    begin
      // 提示用户先关闭实例；拒绝则中止安装，不写入任何文件。
      while AnyAppInstanceProcessRunning() do
      begin
        if MsgBox('检测到 EasyKiConverter 仍在运行（含旧版实例）。'#13#10#13#10 +
                  '请先关闭所有 EasyKiConverter 实例，然后点击“重试”。'#13#10#13#10 +
                  'EasyKiConverter (including legacy versions) is still running.'#13#10#13#10 +
                  'Close all EasyKiConverter instances, then click Retry.',
                  mbConfirmation, MB_RETRYCANCEL) <> IDRETRY then
        begin
          ReleaseInstallLock();
          Result := '安装已取消：EasyKiConverter 仍在运行，未写入任何文件。'#13#10 +
                    'Installation cancelled: EasyKiConverter is still running, no files were modified.';
          Exit;
        end;
      end;
      Result := '';
    end;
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
