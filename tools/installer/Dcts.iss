#define AppExe "触想工作台.exe"
#define Inventory "workbench-modules.ini"
#ifndef Edition
  #define Edition "Normal"
#endif
#if Edition == "Customer"
  #define AppName "触想工作台-客户版"
  #define SetupName AppName
  #define FullMask 3
  #define AppGuid "782875EB-5F59-4117-AD83-F4BE96E724A3"
#else
  #define AppName "触想工作台"
  #define SetupName "触想工作台-内测版"
  #define FullMask 7
  #define AppGuid "E927DDB5-704F-4F63-AEC3-54D67D2B1177"
#endif

[Setup]
#ifdef Validation
AppId=Dcts-Offline-Test-{#Edition}
PrivilegesRequired=lowest
DefaultDirName={src}\case-0
UsePreviousAppDir=no
CreateUninstallRegKey=no
OutputBaseFilename=validate-modules
CloseApplications=no
#else
AppId={{{#AppGuid}}
PrivilegesRequired=admin
DefaultDirName={autopf}\{#AppName}
OutputBaseFilename={#SetupName}-v{#Version}-x64
CloseApplications=yes
#endif
RestartApplications=no
AppName={#AppName}
AppVersion={#Version}
DefaultGroupName={#AppName}
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.19041
WizardStyle=modern
DisableProgramGroupPage=yes
UsePreviousSetupType=yes
ShowLanguageDialog=no
OutputDir={#Output}
Compression=lzma2/fast
SolidCompression=yes
UninstallDisplayIcon={app}\{#AppExe}
SetupIconFile={#IconPath}

[Languages]
Name: "zh_CN"; MessagesFile: "{#ChineseMessages}"

[LangOptions]
DialogFontName=Microsoft YaHei UI
WelcomeFontName=Microsoft YaHei UI

[Types]
Name: "full"; Description: "全部安装"
Name: "custom"; Description: "自定义安装"; Flags: iscustom

[Components]
Name: "core"; Description: "工作台基础组件"; Types: full custom; Flags: fixed
Name: "depth_camera"; Description: "深度相机（深度、RGB、点云和测量）"; Types: full
Name: "magnetic_tactile"; Description: "磁触觉传感器（串口、三维力和曲线）"; Types: full
#if Edition == "Normal"
Name: "tactile_glove"; Description: "触觉手套（手形显示、录制和回放）"; Types: full
#endif

#include SourceLists + "\files.iss"

#ifdef Validation
; Exercise Inno's actual file-copy failure and rollback after all files changed.
[Files]
Source: "{src}\unavailable-test-file"; DestDir: "{app}"; Flags: external ignoreversion; ExternalSize: 1; Check: FailAfterCopy
#else
[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExe}"; WorkingDir: "{app}"
Name: "{group}\卸载{#AppName}"; Filename: "{uninstallexe}"
Name: "{commondesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; WorkingDir: "{app}"

[Run]
Filename: "{app}\{#AppExe}"; WorkingDir: "{app}"; Description: "启动{#AppName}"; Flags: nowait postinstall skipifsilent runasoriginaluser
#endif

[Code]
type
  TManagedFile = record
    Relative, Path, Digest, Backup: String;
    Wanted, MoveAside, Moved: Boolean;
  end;

var
  Payload: array of TManagedFile;
  BackupDir, PreviousRecord, SelectionDirectory: String;
  ExplicitSelection, ReplacingCudaRuntime, BackupCreated, Committed: Boolean;
  RequestedMask: Integer;

function Selection: Integer;
begin
  Result := 0;
  if WizardIsComponentSelected('depth_camera') then Result := Result + 1;
  if WizardIsComponentSelected('magnetic_tactile') then Result := Result + 2;
#if Edition == "Normal"
  if WizardIsComponentSelected('tactile_glove') then Result := Result + 4;
#endif
end;

function Selected(Masks: String): Boolean;
begin
  Result := Pos(IntToStr(Selection), Masks) > 0;
end;

function ParseSelection(S: String): Integer;
var
  Seen, Token: String;
  I, Mask: Integer;
begin
  Result := 0;
  Seen := ',';
  Mask := 0;
  S := Lowercase(S) + ',';
  while S <> '' do begin
    I := Pos(',', S);
    Token := Copy(S, 1, I - 1);
    Delete(S, 1, I);
    if Pos(',' + Token + ',', Seen) <> 0 then Exit;
    Seen := Seen + Token + ',';
    if Token = 'depth_camera' then Mask := Mask + 1
    else if Token = 'magnetic_tactile' then Mask := Mask + 2
#if Edition == "Normal"
    else if Token = 'tactile_glove' then Mask := Mask + 4
#endif
    else if Token <> 'core' then Exit;
  end;
  Result := Mask;
end;

function ValidParameters: Boolean;
var
  I: Integer;
  S, Kind: String;
  HasList: Boolean;
begin
  Result := False;
  Kind := '';
  HasList := False;
  RequestedMask := 0;
  for I := 1 to ParamCount do begin
    S := Lowercase(ParamStr(I));
    if Pos('/type=', S) = 1 then begin
      if Kind <> '' then Exit;
      Kind := Copy(S, 7, Length(S));
      if (Kind <> 'full') and (Kind <> 'custom') then Exit;
    end else if Pos('/components=', S) = 1 then begin
      if HasList then Exit;
      HasList := True;
      RequestedMask := ParseSelection(Copy(S, 13, Length(S)));
      if RequestedMask = 0 then Exit;
    end else if (S = '/components') or (S = '/type') then Exit;
  end;
  if Kind = 'full' then begin
    if HasList then Exit;
    RequestedMask := {#FullMask};
  end;
  ExplicitSelection := HasList or (Kind <> '');
  Result := True;
end;

function InitializeSetup: Boolean;
begin
  Result := ValidParameters;
  if not Result then
    SuppressibleMsgBox('安装参数无效。请指定全部安装，或仅列出本版本支持的设备模块。', mbError, MB_OK, IDOK);
end;

function SameEdition(RecordPath: String): Boolean;
begin
  Result := (GetIniString('installation', 'schema', '', RecordPath) = '1') and
            (GetIniString('installation', 'edition', '', RecordPath) = '{#Edition}');
end;

procedure CurPageChanged(CurPageID: Integer);
var
  RecordPath, List: String;
  Mask: Integer;
begin
  if ExplicitSelection or (CurPageID <> wpSelectComponents) or
     (SelectionDirectory = WizardDirValue) then Exit;
  SelectionDirectory := WizardDirValue;
  RecordPath := AddBackslash(SelectionDirectory) + '{#Inventory}';
  if not SameEdition(RecordPath) then Exit;
  List := GetIniString('installation', 'components', '', RecordPath);
  Mask := ParseSelection(List);
  if (Mask > 0) and (Mask = GetIniInt('installation', 'mask', 0, 1, {#FullMask}, RecordPath)) then begin
    Log('Restoring installed components: ' + List);
    { WizardSelectComponents changes the named items only. Clear the
      previous selection before applying a stored subset. }
#if Edition == "Normal"
    WizardSelectComponents('!depth_camera,!magnetic_tactile,!tactile_glove');
#else
    WizardSelectComponents('!depth_camera,!magnetic_tactile');
#endif
    WizardSelectComponents(List);
  end;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := (CurPageID <> wpSelectComponents) or (Selection > 0);
  if not Result then SuppressibleMsgBox('请至少选择一种设备模块。', mbError, MB_OK, IDOK);
end;

procedure Track(Relative: String; Wanted: Boolean; Digest: String);
var
  N: Integer;
begin
  N := GetArrayLength(Payload);
  SetArrayLength(Payload, N + 1);
  Payload[N].Relative := Relative;
  StringChangeEx(Relative, '/', '\', True);
  Payload[N].Path := ExpandConstant('{app}\') + Relative;
  Payload[N].Digest := Digest;
  Payload[N].Wanted := Wanted;
  Payload[N].Backup := AddBackslash(BackupDir) + IntToStr(N);
end;

#include SourceLists + "\inventory.iss"

function FileAttributes(Path: String): LongWord;
  external 'GetFileAttributesW@kernel32.dll stdcall';

function IsLink(Path: String): Boolean;
var
  Attr: LongWord;
begin
  Attr := FileAttributes(Path);
  Result := (Attr <> $FFFFFFFF) and ((Attr and $400) <> 0);
end;

// A pre-modular upgrade must belong to this edition and this directory.
// Never accept another program's unins000.* as evidence of ownership.
function RegisteredLegacy(Root: String): Boolean;
var
  Registered: String;
begin
#ifdef Validation
  Result := False;
#else
  Result := RegQueryStringValue(HKLM64,
    'Software\Microsoft\Windows\CurrentVersion\Uninstall\{{#AppGuid}}_is1',
    'InstallLocation', Registered) and
    (CompareText(AddBackslash(Registered), AddBackslash(Root)) = 0);
#endif
end;

// Hashes from the 1.2.1 installer receipt. Only a registered pre-inventory
// upgrade can retire these paths. Never enumerate the old Python directory.
procedure TrackRetiredFiles;
begin
  Track('cxwl-depth-sdk/Licenses/runtime-license-audit.json', False, '51e2b27490d712481e7d6e2f8ca0fac2e9c80f4cede2a0bc49b0902391c810ef');
#if Edition == "Normal"
  Track('TouchGloveRuntime/capture.py', False, 'c8f6960b2ab6221d5a3557f4ed9639085cf983db47fdb7e46d668caf92163ada');
  Track('TouchGloveRuntime/LICENSE-pyserial.txt', False, 'f91cb9813de6a5b142b8f7f2dede630b5134160aedaeaf55f4d6a7e2593ca3f3');
  Track('TouchGloveRuntime/serial/__init__.py', False, '5dec897fdef45a0eaf63eacda1e01d62e1e75490302584ae0238f75376592344');
  Track('TouchGloveRuntime/serial/serialutil.py', False, '3c84f8c7c319f161a85d6f8db5bedc4f65255714589bdcbeee6f2daf65a17c0a');
  Track('TouchGloveRuntime/serial/serialwin32.py', False, '17681ea9a650120c71db1aae9b8881301a40d38c47b34bb0da050e3f5bfbbe00');
  Track('TouchGloveRuntime/serial/tools/__init__.py', False, 'e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855');
  Track('TouchGloveRuntime/serial/tools/list_ports.py', False, '7830e8c888684b77fd0f7095a6d86a95052a891da5f97d154c618e063b8ce1ec');
  Track('TouchGloveRuntime/serial/tools/list_ports_common.py', False, 'c791c88211b8348cfe5dfe625fa1a4ef165f75e69db36b6a0ac7f226187721fb');
  Track('TouchGloveRuntime/serial/tools/list_ports_windows.py', False, '53813370e02253ae8b5a83dd317236a0e3382c2779bcac0edc381e4d3e8cdea7');
  Track('TouchGloveRuntime/serial/win32.py', False, '964eaba1df661e4ab381c8666aa077ca08939260164cd434d0827df39663bd32');
  Track('TouchGloveRuntime/touchglove_udp.py', False, 'a89582e9528a3cd439b0ea58079beaf4ca5898a3dfd048cb41adc3ef748d123d');
#endif
end;

function KnownLegacyCameraFile(Relative, Actual: String): Boolean;
begin
  Result :=
    ((Relative = 'CxwlDepthSdk.dll') and
      (CompareText(Actual, '61c456a9d0830d9c557a19e940c249de796c8e6d7787e88deae026f6b4e44a63') = 0)) or
    ((Relative = 'cxwl-depth-sdk/LICENSE') and
      (CompareText(Actual, '02a173a44c5b0b9a7b8694620bc59375f85f7d1dddf6b5cd430852ef1ea8dde7') = 0)) or
    ((Relative = 'cxwl-depth-sdk/sdk-manifest.json') and
      (CompareText(Actual, 'a88713c5063b1083d9d9ce88dd525b2f8c5f66a69960f5a7e9708a5d2feca6ae') = 0)) or
    ((Relative = 'cxwl-depth-sdk/Licenses/Third-Party-Notices.txt') and
      (CompareText(Actual, 'c72002d74e1b0ba45eac37a122101dc1deb37878f64be1192ea1bf3d561195db') = 0));
end;

// Only paths compiled into the offline installer can be touched. Old inventory
// entries provide expected hashes, never paths to enumerate or delete.
function InspectPayload: String;
var
  I: Integer;
  Folder, Expected, Actual, Root: String;
  Existing, Legacy: Boolean;
begin
  Root := ExpandConstant('{app}');
  BackupDir := AddBackslash(Root) + '.dcts-rollback';
  PreviousRecord := AddBackslash(Root) + '{#Inventory}';
  Result := '安装目录内存在链接、其他版本或未完成的更新。请检查安装路径。';
  if IsLink(Root) or IsLink(PreviousRecord) or DirExists(BackupDir) or FileExists(BackupDir) then Exit;
  Existing := FileExists(AddBackslash(Root) + 'unins000.dat') and FileExists(AddBackslash(Root) + 'unins000.exe');
  Legacy := Existing and not FileExists(PreviousRecord) and FileExists(AddBackslash(Root) + '{#AppExe}') and RegisteredLegacy(Root);
  if FileExists(PreviousRecord) and (not Existing or not SameEdition(PreviousRecord)) then Exit;
  if Existing and not Legacy and not FileExists(PreviousRecord) then Exit;
  SetArrayLength(Payload, 0);
  DefinePayload;
  if Legacy then TrackRetiredFiles;
  for I := 0 to GetArrayLength(Payload) - 1 do begin
    Result := '安装文件冲突，请先备份并检查此路径。' + #13#10 + Payload[I].Path;
    Folder := ExtractFileDir(Payload[I].Path);
    while Length(Folder) > Length(Root) do begin
      if IsLink(Folder) or FileExists(Folder) then Exit;
      Folder := ExtractFileDir(Folder);
    end;
    if IsLink(Payload[I].Path) or DirExists(Payload[I].Path) then Exit;
    if not FileExists(Payload[I].Path) then Continue;
    if not Existing then Exit;
    Expected := GetIniString('files', Payload[I].Relative, '', PreviousRecord);
    if not Legacy and (Expected = '') and (Payload[I].Relative <> '{#Inventory}') then Exit;
    if not Payload[I].Wanted then begin
      try
        Actual := GetSHA256OfFile(Payload[I].Path);
      except
        Result := '无法检查旧组件，请关闭占用文件的程序。' + #13#10 + Payload[I].Path;
        Exit;
      end;
      if Legacy then Expected := Payload[I].Digest;
      if CompareText(Actual, Expected) <> 0 then
        if not (Legacy and KnownLegacyCameraFile(Payload[I].Relative, Actual)) then Exit;
    end;
    Payload[I].MoveAside := True;
  end;
  Result := '';
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Manifest: AnsiString;
#ifdef Validation
  I: Integer;
  Allowed: Boolean;
#endif
begin
  Result := '请至少选择一种本版本支持的设备模块。';
  if (Selection = 0) or not WizardIsComponentSelected('core') then Exit;
  if WizardSilent and (RequestedMask <> 0) and (Selection <> RequestedMask) then Exit;
#ifdef Validation
  Result := '仅可安装到专用测试目录。';
  Allowed := False;
  for I := 0 to 9 do
    if CompareText(ExpandConstant('{app}'), ExpandConstant('{src}\case-') + IntToStr(I)) = 0 then Allowed := True;
  if not Allowed or not FileExists(ExpandConstant('{src}\validation-only.flag')) then Exit;
  if (WizardForm.TypesCombo.Items.Count <> 2) or
     (WizardForm.ComponentsList.Items.Count <> {#FullMask == 7 ? 4 : 3}) then Exit;
  if (WizardForm.ComponentsList.Checked[1] <> WizardIsComponentSelected('depth_camera')) or
     (WizardForm.ComponentsList.Checked[2] <> WizardIsComponentSelected('magnetic_tactile')) then Exit;
#if Edition == "Normal"
  if WizardForm.ComponentsList.Checked[3] <> WizardIsComponentSelected('tactile_glove') then Exit;
#endif
#endif
  Log('Selected modules: ' + WizardSelectedComponents(False));
  Result := InspectPayload;
  if Result <> '' then Exit;
  ReplacingCudaRuntime := False;
  if FileExists(ExpandConstant('{app}\unins000.dat')) then
    if LoadStringFromFile(ExpandConstant('{app}\UniDepthRuntimeWide576FP16\runtime.json'), Manifest) then
      ReplacingCudaRuntime := Pos('"onnxruntime-cuda"', String(Manifest)) > 0;
end;

procedure BackupPrevious;
var
  I: Integer;
begin
  for I := 0 to GetArrayLength(Payload) - 1 do begin
    if not Payload[I].MoveAside then Continue;
    if not BackupCreated then begin
      if not CreateDir(BackupDir) then begin
        SuppressibleMsgBox('无法创建安装备份目录。', mbError, MB_OK, IDOK);
        Abort;
      end;
      BackupCreated := True;
    end;
    if not RenameFile(Payload[I].Path, Payload[I].Backup) then begin
      SuppressibleMsgBox('无法更换文件，请退出工作台并关闭占用它的程序。' + #13#10 + Payload[I].Path, mbError, MB_OK, IDOK);
      Abort;
    end;
    Payload[I].Moved := True;
  end;
end;

#ifdef Validation
function FailAfterCopy: Boolean;
begin
  Result := ExpandConstant('{param:FailAfterCopy|0}') = '1';
end;
#endif

procedure FinishUpdate;
var
  I: Integer;
  Folder, Root: String;
begin
  Root := ExpandConstant('{app}');
  Committed := True;
  for I := 0 to GetArrayLength(Payload) - 1 do begin
    if not Payload[I].Moved then Continue;
    if not DeleteFile(Payload[I].Backup) then Log('Could not remove backup: ' + Payload[I].Backup);
    if Payload[I].Wanted then Continue;
    Folder := ExtractFileDir(Payload[I].Path);
    while Length(Folder) > Length(Root) do begin
      if not RemoveDir(Folder) then Break;
      Folder := ExtractFileDir(Folder);
    end;
  end;
  if BackupCreated then RemoveDir(BackupDir);
end;

procedure DeinitializeSetup;
var
  I: Integer;
begin
  if Committed or not BackupCreated then Exit;
  for I := GetArrayLength(Payload) - 1 downto 0 do begin
    if not Payload[I].Moved then Continue;
    if not ForceDirectories(ExtractFileDir(Payload[I].Path)) or
       not RenameFile(Payload[I].Backup, Payload[I].Path) then
      Log('Preserved rollback copy for ' + Payload[I].Path + ' in ' + Payload[I].Backup);
  end;
  if BackupCreated then RemoveDir(BackupDir);
end;

procedure RemoveLegacyCuda;
var
  Names: TArrayOfString;
  I: Integer;
  FileName: String;
begin
  if not ReplacingCudaRuntime then Exit;
  Names := [
    'onnxruntime_providers_cuda.dll', 'cublas64_12.dll', 'cublasLt64_12.dll', 'cufft64_11.dll',
    'cudnn64_9.dll', 'cudnn_adv64_9.dll', 'cudnn_cnn64_9.dll', 'cudnn_engines_precompiled64_9.dll',
    'cudnn_engines_runtime_compiled64_9.dll', 'cudnn_graph64_9.dll', 'cudnn_heuristic64_9.dll',
    'cudnn_ops64_9.dll', 'nvrtc-builtins64_124.dll', 'nvrtc64_120_0.dll', 'zlibwapi.dll'
  ];
  for I := 0 to GetArrayLength(Names) - 1 do
  begin
    FileName := ExpandConstant('{app}\UniDepthRuntimeWide576FP16\bin\') + Names[I];
    if FileExists(FileName) and not DeleteFile(FileName) then
      RestartReplace(FileName, '');
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssInstall then BackupPrevious;
  if CurStep = ssPostInstall then begin
    FinishUpdate;
    RemoveLegacyCuda;
  end;
end;
