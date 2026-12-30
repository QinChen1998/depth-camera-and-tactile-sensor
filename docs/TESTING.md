# 测试与源码统计

从项目根目录执行。每次测试使用新的 `x64/validation/` 子目录。下方历史记录中的路径是报告生成时的相对路径，可按 本地归档索引 `archives/README.md` 查询和恢复。

## 构建与离线专项

主工程部署 Qt Widgets、与选择匹配的三套 SDK 和对应插件。主机推理依赖独立的 `DepthPro2Runtime/` 运行包。构建命令见 [README](../README.md#开发)。

```powershell
$qt = 'E:/Qt/6.11.1/msvc2022_64'
$run = Join-Path $PWD ('x64/validation/offline-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
python -B tools/run_offline_tests.py --configuration Release --qt-root $qt --output "$run/Release"
python -B tools/run_offline_tests.py --configuration Debug --qt-root $qt --output "$run/Debug"
```

运行器默认执行八组。`--flags` 可以选择下表中的子集，也可以追加模块专项。用 `--executable` 检查隔离构建，`--local-runtime` 让测试进程使用 EXE 目录部署的 Qt。两版含手套模块时均可运行以下命令。

```powershell
python -B tools/run_offline_tests.py --configuration Release --qt-root $qt --output "$run/modules" --flags workspace-modules-test glove-sdk-test
```

完整构建的 [工作台模块专项](../tests/WorkspaceModuleTests.cpp) 在正常版和客户版中分别创建七种非空组合。检查面板顺序和标题、菜单、相机会话、手套关联、布局预设和自动恢复、退出和资源释放。每种组合保留一张默认布局截图。安装构建仅验证所选设备的可用组合和缺失模块的拒绝路径。正常版还检查基础版与 IMU 相机切换时的菜单、录制、自动调平及离线 SYN1 配对。安装增减和卸载见 [按模块安装](MODULAR_INSTALLATION.md)。运行命令和[源码依赖检查](../tests/test_workspace_dependencies.py)见[工作台模块维护](WORKSPACE_MODULES.md#回归检查)。

两版运行 `port-ui-smoke-test` 前可将 `$env:CXWL_GLOVE_TEST_DIR` 设为含 `SDK/Mapping` 和 `Example/Data` 的 SDK 2.4.0 根目录。额外对照左右两份标准点表的 1004 个坐标、编号和权重，以及 `live.tglv`（1116 帧）、`holdout.tglv`（741 帧）、`five-demo.tglv`（250 帧）和 `five-recovery.tglv`（100 帧）中的原始槽和 SDK 样本推进结果。未设置时仍会运行项目内置的采集、回放和故障测试。合成按压序列输出在报告旁的 `.glove-press.tglv`，共 241 帧，食指指尖 P9 在第 151 帧达到 2400 counts。掌区回放 `.glove-palms.tglv` 共 251 帧，依次演示 A3、E3 单独受力和两区同时受力。截图包括全手、定位和窄窗口，合成数据只用于核查显示和交互。全部专项均禁用硬件。Debug 的 `port-ui-smoke-test` 和 `tactile-visualization-test` 含未优化的软件渲染、动画和重连等待，单组上限 240 秒。其余各组和全部 Release 测试上限 150 秒。设置 `DCTS_GLOVE_SDK_DIR` 后，SDK UDP 发送器的回环回归可执行 `python -B tests/test_touchglove_capture.py tools/touchglove/capture.py`。

客户版先用 `tools/build_desktop.ps1 -Edition Customer` 构建，再将 `--executable` 指向 `x64/Customer/<配置>/触想工作台.exe`。客户版界面专项检查两个 48×32 档位、旧配置回落、主机推理及诊断入口的禁用、米制深度保存和设备管理。

两版界面专项均测 IMU 多面标定，包括五面和六面求解、时间异常和振动拒绝、复核保存、设备隔离与倾角恢复。摆放和保存状态截图为 `motion-faces-side.png`、`motion-faces-saved.png`。两版还验证竖放零位、横放切换、倒置、运动拒绝和偏航独立性，保留 `motion-level-usb-up.png` 和 `motion-level-landscape.png`。两版均验证空间测量中的点云调平、两点距离和冻结后切换方向，使用 `motion-spatial-usb-up.png`、`motion-spatial-measure.png` 检查显示。客户版验证水平仪和空间测量共用相机会话，三路录制、离线分析和主窗口点云自动调平入口保持关闭。正常版另测 IMU 姿态、暂停及缺口定位、RGB / ToF / IMU 各自超时、异常中止、损坏索引及跨会话拒绝。运行正常版时，若已备有成对的录制和分析目录，可参考 [IMU 与 RGB-D 交接](MOTION_RGBD.md) 设置额外的回放检查。首次构建缺少深度 SDK 时见 [换机后的离线复测](../SDK_SYNC_CHECKLIST.md#换机后的离线复测)。

正常版界面专项还验证主窗口的「实机录制…」入口、回放返回实机、三路未到齐时禁录、演示和模拟文件只读、回放到分析及 SLAM 的快捷操作。自动化测试可直接用模拟会话生成测试数据，用户界面只允许在实机会话开始录制。

正常版可在上述录制上追加 [SLAM 离线专项](SLAM_OFFLINE.md#离线复测)。`CXWL_MOTION_SLAM_DIR` 指向完整四方案结果目录，`CXWL_MOTION_SLAM_WORKER_PYTHON` 可选填解释器绝对路径以实测启动、取消与重新分析。`CXWL_MOTION_SLAM_CASES_DIR` 可选填 `check_slam.py --stress` 的输出目录，复核黑屏、换场景、时钟异常等文件能否由桌面程序直接加载。

`CXWL_MOTION_SLAM_RECOVERY_DIR` 接受 `check_recovery.py` 的输出，覆盖白屏、遮挡和丢失后重定位。`CXWL_MOTION_SLAM_TURNS_DIR` 接受 `check_turns.py --factor 6 --blur` 的输出，验证高速旋转下的陀螺仪辅助回放。界面检查也会从「跳到关键时刻」选择事件并核对实际暂停帧。

`CXWL_MOTION_SLAM_TIMING_DIR` 可配合快转目录使用。按[故意错配的对照步骤](SLAM_OFFLINE.md#离线复测)在快转录制上注入 +33 ms，传入开启时差复核后的结果父目录。验证加载后的修正提示、单目轨迹和截图。启用 Python 子进程测试时另检查正常模拟不被误调、切换录制清空选项。

已有 EuRoC ASL 录制时，运行[单目基准与分段启动](SLAM_OFFLINE.md#euroc-单目对照)，分别开启和关闭真值读取，核对轨迹摘要。另用 [check_stereo.py](SLAM_OFFLINE.md#双目估算深度对照) 进行同序列四方案对比、深度错帧和尺度偏差测试。此项使用双目视差估算的稀疏深度，不能代替 ToF 实物验收。上述工具均只读本地数据。

Python 录制读取器另有无设备单元测试。使用已安装 NumPy 与 OpenCV 的解释器运行 `python -B -m unittest discover -s tests -p test_motion_recording.py -v`。识别与轨迹的完整 31 项验证还需要合成录制、分析结果、三份模型和三张测试图。

用 `python -B tests/test_motion_camera_mesh.py -v` 单独核对 MicroRGBD 四个闭合实体、窗口与前盖边界、装配中心和单位。此项只读内置 PLY，无需原始 STEP。正常版的 `port-ui-smoke-test` 还直接绘制正面、接口面与背面，检查光窗、安装孔、遮挡和旋转复位。检查 `motion-pose-zh.png`、`motion-replay-zh.png` 和 `motion-compact-zh.png` 可以对照模拟、文件回放及小窗口。客户版检查不包含这些显示网格。

| 标志 | 覆盖范围 |
|---|---|
| `port-ui-smoke-test` | 核对两版手套 ABI 2 的七路和五路快照、原生 SDK 录制会话、录制元数据和 CSV、回放跳转、峰值选点、2.4.0 通道与测点健康告警、13 个指部和 2 个掌区的异步历史、回绕、无电、断流、端口占用／重连、绑定手别、安装映射及独立离线入口。三维专项检查每手 162 个指部和 42 个掌部 P 点、A3 和 E3 镜像编号与各自 5×13 插值、热图隔离与失效清除、8 点贴片的 4×7 插值、18 点指尖顶排 4 点、26 点拇指尖标准插值 46 点，以及左右手各间隙的点距和边界。另检查热图在指尖的连续性、曲面覆盖、恢复和箭头。还覆盖模块入口、设置、B 策略、深度与点云等既有 UI 检查。 |
| `rv-tuner-test` | 调参协议、互斥、异步停止、板端模式、Native16 分片、8×8 和 16×16 原生 ToF 的设置映射、米制帧与停止释放 |
| `tactile-serial-test` | 串口协议、型号、零点、失败与恢复 |
| `tactile-visualization-test` | 触觉显示、面板可见性、选择、曲线和断开 |
| `tactile-3d-test` | Qt Widgets 三维显示和生命周期 |
| `tactile-render-test` | 三维渲染、交互、显示刷新和关闭 |
| `rv-assist-recovery-test` | SDK 六档行跨度、缺测与质量图、同帧 XYZ 和身份校验、480×640/F6 Native48 米制几何、配对边界、有效测点、尺度连续性及旧 H 诊断回放 |
| `rv-usb-enrollment-test` | SDK 3.4.0（ABI v3）、USB 1.0.0（ABI v1）、六档能力、空设备库、直连档案、整机号候选过滤、身份冲突与离线扫描和连接禁用 |

界面专项使用合成请求核对 USB 网卡确认绑定、默认取消、停止撤销及离线拒绝写入，另测原生 XYZ 场景坐标和缺失清屏。实际网卡配置、UAC、设备切换及测量精度须单独实测。

运行器清理继承的 RV、DCTS、Python 和 Qt 覆盖，并设置 `RV_TEST_OFFLINE_ONLY=1`。历史调参测试使用离线夹具，SDK 加载测试禁止打开硬件，串口使用测试输入。通过需要退出码为 0、有独立 PASS 断言且无 FAIL。`BYPASS` 和 `RESULT PASS` 汇总行不计作断言。历史板端安装和回滚测试使用临时文件系统。在 Windows 上运行其 shell 夹具需要 Git Bash。

```powershell
python -B -m unittest discover -s tests -p test_board_bootstrap.py -v
```

## 主机推理与离线回放

正常版 RTX 3080 Ti 的六档见 [Fusion640 验证方法](FUSION640.md)。`--fusion640-path-test` 离线检查 6 个选项、2 个对齐窗口和 2 种输入方向，`--fusion640-live-validation` 单独检查已授权实机的切换、保存和点云。二者都不进入客户版。

`--rv-assist-path-test` 加载本机的 `DctsDepthPro2Worker.exe`，核对 480×640 米制输出、单目结果、F6 Native48 和 B 策略。设 `DCTS_TEST_REUSE_TOF=1` 时要求复用合成 ToF 测量。需要匹配的 `DepthPro2Runtime/` 和兼容 NVIDIA GPU。在独立的 PowerShell 会话中运行，判定读取 JSON 的 `pass` 和进程退出码。

```powershell
$run = New-Item -ItemType Directory -Path (Join-Path $PWD ('x64/validation/assist-' + (Get-Date -Format 'yyyyMMdd-HHmmss')))
$exe = (Resolve-Path -LiteralPath 'x64/Release/触想工作台.exe').Path
$env:RV_TEST_OFFLINE_ONLY = '1'
$env:DCTS_TEST_REUSE_TOF = '1'
$report = Join-Path $run.FullName 'reuse.json'
$process = Start-Process -FilePath $exe -ArgumentList ('--rv-assist-path-test "{0}"' -f $report) -WindowStyle Hidden -Wait -PassThru
$process.ExitCode
Get-Content -LiteralPath $report
```

`--rv-depth-diagnostic-replay <单帧诊断目录> <报告.json>` 读取已保存的诊断并离线重放。用带引号的绝对路径传入诊断目录和报告。融合专项 `rv-assist-recovery-test` 使用合成平面验证同帧投影、有效点、尺度连续性及诊断格式。

对同一 `--rv-assist-path-test` 分别设置 `DCTS_TEST_UNIDEPTH=G` 和 `DCTS_TEST_UNIDEPTH=B`，可用本地 UniDepth TensorRT-RTX 运行包验证实际模型输出。G 核对一笔测量在首帧参加配对后被丢弃，B 核对同一测量可按身份复用。

## 磁触觉 F 款连接与软件置零

离线 `tactile-visualization-test` 模拟 1 秒轮询下置零后的首帧 CRC 失败，检查诊断计数、丢弃坏帧及同一会话中零点不变，下一次轮询恢复有效数据。

实机专项单独运行 `--tactile-visualization-test <报告路径> --tactile-auto-zero-live`。在进程环境中指定 `DCTS_TACTILE_LIVE_PORT` 和 `DCTS_TACTILE_LIVE_SERIAL`，程序核对 FTDI 适配器和序列号，离线模式拒绝打开串口。只连接一台 F 款，使用 921600 波特率和 ID 1，传感器保持静止。专项只读设备，使用临时设置，报告与截图保留在本机。

10、100、1000 毫秒档分别检查下一次回包间隔和下一帧有效数据。首个回包 CRC 错误时仍须在有限时间内收到有效帧，超时、协议错误、重连或零点改变均不能通过。60000 毫秒档仅检查置零后 200 毫秒内没有提前发出新请求。

## 磁触觉 F 款参数断电保存

2026-12-27 在单设备总线上，用工作台 1.2.2 的 [`sdkConfigure`](../sensors/TactileSdk.cpp) 和磁触觉 SDK 1.1.1 实测一台 F 款。每次同时修改 ID 和波特率，收到两项读回结果和 `0x465D` 保存应答后关闭会话。断电重启后禁用公共地址回退，分别用新旧 ID 和波特率的四种组合直连。

| 断电前的操作 | 重启后唯一能连接的组合 | 两次独立连接的配置读回 | 50 次测量中有效帧 / CRC 错帧 |
| --- | --- | --- | --- |
| 写入临时参数 | ID 2，115200 | 7 次均为临时值 | 12 / 38 |
| 恢复原参数 | ID 1，921600 | 7 次均为原值 | 38 / 12 |

第一次重启后首次连接超时，随后只读复核成功，未重复写入。两次断电后均验证了配置和有效测量帧。短时采样无法确定 CRC 错帧的成因。本次仅验证 F 款两项参数同时写入，未覆盖单项写入、存储 ID 为 0 的设备或 G、S 款。

## IMU 与 RGB-D 专项

使用正常版开发构建。客户版和安装构建拒绝以下两个测试参数。每次提供一个新建的空目录，报告文件名须以 `.json` 结尾。实机测试和截图可包含现场图像，请保存在本地忽略目录。

- 离线回放使用 `--motion-replay-test <目录>/report.json`。设置 `RV_TEST_OFFLINE_ONLY=1` 和 `DCTS_MOTION_CAPTURE` 指向 `session.json`。可选 `DCTS_MOTION_ANALYSIS`、`DCTS_MOTION_SLAM` 分别指向同一录制生成的 `analysis.json`、`slam.json`，用于检查定位跳转、测量、图层显示和结果绑定。开发版可额外设置 `DCTS_MOTION_RUN_SLAM=1` 与 `DCTS_MOTION_PYTHON` 绝对路径。此时测试先复制录制到验证目录，在副本上点击计算按钮，并核对自动载入、切换到模拟时清空和重新打开后的恢复。需要足够的磁盘空间及支持计算的录制。
- 实机录制专项通过界面的开始和停止按钮写入三路数据，检查新帧、写入状态、停止后的文件、快捷入口和会话身份。仅在本机隔离目录保存实景录制与预览截图。
- 实机测试需先确认相机已空闲。使用 `--motion-live-validation <目录>/report.json`，要求在独立进程中关闭离线限制并显式提供 `DCTS_LIVE_ENABLE=1`、`DCTS_LIVE_SERIAL`、`DCTS_ALLOW_SAVED_TOF_SWITCH=1`。只使用已登记设备，测试在临时配置内运行。可用 `DCTS_MOTION_LIVE_REGISTRY` 指定设备库。测试不会为未登记设备执行配对，也不启动手套或触觉串口。
- `DCTS_MOTION_LIVE_TASK` 选择 `profile` 自动检查基础版或 IMU 版的当前能力和收流、`sync15` / `sync30` 核对 SYN1 配对和 48×32 测量数据、`probe` 短连接、`survey` 能力和切档、`record` JPEG 三流、`record15` / `record30` 同步 JPEG 三流并验证首次选目录、`rgb8` 无损三流或 `stability` 静置 IMU。`DCTS_MOTION_LIVE_SECONDS` 为录制时长。`profile`、`sync15` 和 `sync30` 仅输出检查报告，未达到指定同步档位时同步专项不会通过。请为 RGB8 显式指定时长。JPEG 支持 2 至 120 秒，RGB8 支持 2 至 8 秒，静置检查最长 3600 秒。无损录制约需 269 MB/s 的写入速度。静置检查只保存 IMU 样本和状态。
- 设备断开后，可用 `python -B tools/motion_lab/check_stationary.py <目录>/report.json --output <目录>/stationary.json` 复核功能检查和 IMU 原始计数、量程、时间界限、丢样、饱和、静置噪声和姿态变化。该脚本需要 NumPy 和 OpenCV，只读本地文件。两秒短片仅能检查数据完整性，不能产出合格的静置噪声估计。芯片坐标的稳定性数据不代表相机轴向精度。
- 先看 `report.json` 的 `still_continuity` 和 `still_attitude`，分别检查传输和每个批次结束时的静置姿态。再看 `stationary.json` 的 `imu.time_flags`、`usable_spans`、`longest_usable_span` 和 `pose`。任何无效计时都会使整段严格连续性检查失败。最长连续区间的统计仅用于排查，不能代替全段结果。`isolated_ticks` 统计经相邻有效时间确认的单次计数异常，仍计入 `invalid_times`。
- `still_delivery` 记录实机长测首次失败原因、主机最大轮询间隔、IMU 相邻回调到达时间差以及轮询时各流数据的最大年龄。上述时间使用主机单调时钟，不能用于比较曝光时刻或判断板端是否丢样。

## 实机专项

用受信任的本机设备档案运行。各入口要求 `DCTS_LIVE_ENABLE=1`、与本次设备一致的 `DCTS_LIVE_SERIAL`，并关闭 `RV_TEST_OFFLINE_ONLY`。成像切换、点云和测量采集还需 `DCTS_ALLOW_SAVED_TOF_SWITCH=1`。需要时通过 `DCTS_LIVE_CONFIG_SOURCE` 指定用于隔离测试的已保存配置目录。

| 主程序参数 | 验证内容 |
|---|---|
| `--usb-enrollment-live-validation` | USB 直连登记、同设备复用、采集和停采 |
| `--imaging-switch-validation` | 上位机辅助及 SDK 48×32 两档往返切换。设置 `DCTS_LIVE_NATIVE_SENSOR=1` 也覆盖 SDK 的四个 8×8 和 16×16 档。各阶段核对 RGB、深度、同帧 XYZ 和停采 |
| `--point-cloud-live-validation` | 正常版三档或客户版两档点云、有效测点、色标、操作及停采清屏 |
| `--host-assist-live-validation` | Depth Pro 2-S、同帧 ToF 配对、校正、渲染和停采 |
| `--measurement-live-validation` | RV1103 和 Gemini 335 测量文件的帧序号、时长、索引与有效数据 |

例如在有设备测试授权的独立 PowerShell 会话中运行成像切换，等待 GUI 进程退出后核对退出码及报告的 `passed=true`。

```powershell
$run = New-Item -ItemType Directory -Path (Join-Path $PWD ('x64/validation/live-' + (Get-Date -Format 'yyyyMMdd-HHmmss')))
$exe = (Resolve-Path -LiteralPath 'x64/Release/触想工作台.exe').Path
Remove-Item Env:RV_TEST_OFFLINE_ONLY -ErrorAction SilentlyContinue
$env:DCTS_LIVE_ENABLE = '1'
$env:DCTS_LIVE_SERIAL = Read-Host '本次已登记 RV1103 的序列号'
$env:DCTS_ALLOW_SAVED_TOF_SWITCH = '1'
$report = Join-Path $run.FullName 'imaging-switch.json'
$process = Start-Process -FilePath $exe -ArgumentList ('--imaging-switch-validation "{0}"' -f $report) -Wait -PassThru
$process.ExitCode
Get-Content -LiteralPath $report
```

原生 ToF 专项核对 SDK 档位、原始网格、有效米制深度、帧顺序、界面绘制及 RGB 收帧。设置 `DCTS_LIVE_PREPARE_BOARD=1` 时，先通过 SDK 检查和修复已登记设备的受管采集文件。离线界面专项核对 8×8 和 16×16 放大后的测区颜色、保存图像尺寸和米制数组。

客户版的同一成像切换入口执行 48×32 普通、高精度、普通三段。点云入口检查两档的同帧板端点、RGB、停采清屏和晚到帧。用正常版的设备档案验证时，将 `DCTS_LIVE_CONFIG_SOURCE` 指向正常版配置目录。

给 `--host-assist-live-validation` 设置 `DCTS_HOST_DIAGNOSTIC_DIRECTORY` 后，专项验证 ToF 测点、配对 RGB 对照、10 秒录制及重放。指定目录会保存 RGB 和测量数据。`DCTS_LIVE_SECONDS` 可设置每轮 30–300 秒的测量段。

正常版设置 `DCTS_LIVE_UNIDEPTH=1` 可逐档验证 G/B 的实际推理、配对和停采。该环境变量也可用于 `--imaging-switch-validation` 和 `--point-cloud-live-validation`，将 G/B 纳入与 Depth Pro 2-S、48×32 板端档的切换验证。

原生切档、点云、测量和 USB 登记专项在隔离设置中使用独立流。SYN1 同步由运动专项与正常版 Fusion640 实机专项分别核对。测量采集专项默认依次录制 RV1103 普通档 30 秒和 Gemini 335 60 秒。可用 `DCTS_MEASUREMENT_LIVE_SOURCE=rv1103` 或 `gemini335` 单选设备。Gemini 335 使用已安装的 Orbbec SDK v2。设置 `DCTS_MEASUREMENT_LIVE_1200K=1` 验证 RV1103 普通 1200K，设置为 `high_accuracy` 验证高精度 1200K。两档均核对 SDK 版本、模式、网格、帧序号及时间戳，按采集代次和会话逐帧比对保存的距离码、SNR 和有效位。SDK 提供主积分回读时须为 1200K，未提供时报告 `integration_read_back=false`，此时只能确认请求的档位。录制文件位于报告旁的独立目录。

### 历史 ADB 温升验证入口

`tools/thermal/run.py` 启动 `--host-thermal-live-validation`，对已登记的 RV1103 测量 30 秒空闲、600 秒 Depth Pro 2-S 辅助推理及停采后的 60 秒。板端使用只读 ADB 采样，电脑侧记录 GPU 和 CPU 负载、温度与限频。报告区分测量序号、主机接收和实际绘制速率。该命令在单独的非离线 PowerShell 会话中执行。

```powershell
$serial = Read-Host '本次已登记 RV1103 的序列号'
$run = Join-Path $PWD ('x64/validation/thermal-host-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
python -B tools/thermal/run.py --mode host --serial $serial --output $run
```

离线解析测试为 `python -B -m unittest discover -s tests -p test_thermal_analysis.py -v`。板端采样数据、推理报告及时间线分别保存在 `board.jsonl`、`inference.json` 和 `timeline.csv`，汇总见 `summary.json`。

## 有效代码行数与入口检查

```powershell
$run = Join-Path $PWD ('x64/validation/source-check-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
python -B tools/audit_source.py --root . --output "$run/source-inventory.json"
```

统计范围为根目录、`sensors/`、`tests/`、`qml/`、`tools/` 的第一方 C++/头文件/inc/QML/Python/PowerShell/shell/awk/cmd。按物理非空、非纯注释行计数，大括号、预处理和字符串算代码；Python docstring 算字符串。排除第三方、生成文件、模型、资源数据、运行包和 `x64/`。报告分别列出主机与原生支持、板端 runtime、测试、脚本及 SHA256。这是源码规模口径，不表示每行都在普通产品入口可达。

同时检查项目本地编译/MOC/RCC/资源/None 路径、filters 对应关系、RCC 内容及根目录/docs/tools/归档索引的 Markdown 本地链接，并核对触觉 CAD 来源路径及 SHA256。当前入口缺失会返回非零退出码；忽略目录中的历史验证报告缺失单独列为提示。

## 板端公共源码

当前交付使用报告标定对应的 F6 原生采集程序，入口见 [原生采集构建](../tools/rv_capture/README.md)。离线验证覆盖分片、网格／身份／告警校验、原生 ToF 会话预设及安装回滚。旧 F1/F2、多模型切换和 NPU 一致性记录属于历史。

## 历史验证记录

以下结果对应各自的旧版程序、模型、设备和测试工况。复现 UniDepth 使用当时的程序及匹配的模型包，见 [UniDepth 多后端历史记录](MULTI_BACKEND_INFERENCE.md)。

### USB 自动发现与免填参数（2026-11-09）

当时的自动发现流程使用完整文件检查回执。已保存设备仅在完整资源检查回执通过后自动选择并启动 H；新设备、文件更新或缺少 USB 网络配置时，确认后自动打开设备管理并调用同一个 USB 连接入口。新设备使用安装 180°／推理 0°，已有方向与临时 FOV 设置保留；USB 登录复用保存凭据或工厂 root 登录，不弹出密码或角度输入框。

USB 专项覆盖完整检查回执的真／假／缺失／错误类型、错误序列号和旧 boot ID，以及确认后的换板、公钥变化、重插和重启拒绝。UI 专项实际操作中英文添加／更新提示，验证取消、确认后自动进入设置与排队前停止撤销；所有入口继续受离线保护。原生 worker 自检验证检查与安装共用完整文件计划、长期参数保留、缺凭据的免提示分支及非工厂账号拒绝。Python 测试继续在映射的临时文件系统中执行安装与回滚脚本。

Release/Debug 构建均通过，两配置各八组离线专项、各 1320 个断言通过，原生 worker 各 61 项自检通过，Python 44 项测试通过。当轮源码路径审计为 0 个问题，14 个已有历史归档路径警告与上轮一致。

本轮证据在 `x64/validation/usb_auto_connect_20261109/`，最终结果见该目录 `verification.json`。全部操作仅限离线构建和模拟测试，未连接、重启或修改 RV1103，也未制作安装包或上传源码。离线通过不代表实机深度出帧、物理精度或 FPS 验收。

### USB 一键检查、修复与重复连接（2026-11-07）

本轮证据保存在 `x64/validation/usb_reconcile_20261107/`。Release/Debug 构建及各 3 组相关离线专项通过：USB 26、界面 144、调参 341，共每配置 511 个检查；两个原生 worker 各 46 项自检通过。临时文件系统中的 21 项安装/相机接管测试覆盖任意旧驱动替换、缺失文件补装、完整上传摘要、加密初始化失败、F2 能力、切换失败回滚和回滚未完成时保留原文件及故障。

随后在同步 `main` 前重新运行 Release/Debug 全部八组离线专项，每配置 1336 项检查通过，两个原生 worker 各 46 项自检通过。工作区与实际脱敏上传快照的 Python 测试各 40 项通过。源码路径审计与前次保持相同的 24 项私有源码、外部归档及 CAD 引用缺项，公开范围继续排除这些本地依赖。本次源码、脱敏清单和测试证据保存在本地 `x64/validation/github_main_20261107/`，不发布新安装包或 Release。

已在当前 F1 实机通过普通主窗口的 USB 按钮验证首次登记与已有设备重复连接。首次在隔离的本地设备档案中登记，并暂时移开受管日志脚本以触发完整补装；板端安装保持生效。首次连接收到 30 份有效 384×256 径向米制深度并实际绘制 25 帧，重复点击后选中同一档案、跳过文件写入，再收到 30 份并绘制 25 帧。两次均正常停止并核对设备空闲，本地原配置、已保存传感器参数和本次启动身份保持，未保存实景图像或测量数组。报告为 `live-release-new-repair/summary.json`。源码审计仍为既有 24 个私有源码/归档/CAD 路径问题。

### UniDepth 同输入对照

历史对照使用当时版本的 `DctsInferenceWorker.exe`、配套模型包和 `tools/verify_port.py`。同网格比较时选用相同后端，按需指定参考运行包。迁移对照使用 `--comparison monocular` 核对裁切前的预测。

竖幅方案各覆盖 25 个 F6 场景，包括 0°/180°、不同 RGB、165 ms 捕获时间边界、G/B 复用策略、错误网格/FOV/方向/有效位、低 SNR 和 RGB-only。检查裁切前预测、480×640 输出身份、米制深度、诊断及停止重启。包清单逐文件核对 SHA256。协议和合成样本共用 `tools/unidepth/native48_contract.py`。

这类测试验证代码与数据合同，不证明实际物理精度、客户显卡性能或设备安装标定。连续尺度平滑使用单调时间；逐字节比较采用固定场景，不能把不同墙钟节奏下的长流输出直接当作同一帧比较。

### 首次部署与临时 F1（2026-11-07）

2026-11-07 本轮首次部署及主机实测证据位于 `x64/validation/fresh_board_setup_20261107/`。当时的设备通过普通 USB 一键连接完成全量安装（`usb-live-REDACTED_DEVICE.json`），不再要求旧 V1.2.0 驱动哈希。原厂摄像头退出后遗留的 DHCP 进程仅在身份、参数、启动时间、RTSP 监听和摄像头 DMA 句柄均匹配时接管；原始摄像头配置及驱动已备份。

按用户明确要求，当时的设备档案开启临时 F1，模型输入 0°、相机安装 180°；传感器独立读回仍为 F=6。新版驱动使用 F1 射线表实际重建 XYZ，并保留真实 FOV 回执。`host-live-REDACTED_DEVICE-software-fov1.json` 两轮 30 秒均通过：深度 24.04 / 24.56 fps，视频约 29.94 / 29.96 fps，最大配对差 96.33 / 93.64 ms，正常停止、重新启动、无晚到结果，长期设置和脚本未改。该结果只证明临时参数下的部署与运行流程，不替代后续正式标定。

本轮最终 Release/Debug 均构建通过；各配置相关四组离线专项合计 569 个断言通过（界面 146、调参 341、H 恢复 61、USB 21），两个原生控制 worker 各 46 项通过。隔离安装/相机接管 Python 测试 13 项、离线运行器 Python 测试 4 项，以及软件 FOV/回执/告警策略 C 测试 1803 个断言通过。源码审计仍为原有 24 处缺少私有板端源码/归档/CAD 路径，本轮没有新增路径问题。当时的临时标定的开关、真实/处理 FOV 区分、过期会话拒绝和隐藏差异拒绝均纳入专项。

### 三模型切换与界面提示清理（2026-11-07）

按用户要求，深度图移除整段临时标定提示栏，主机推理运行状态也不再追加同类文字；设备管理保留“使用所选 FOV 标定”配置项。实际 FOV、处理 FOV、会话身份及标定回执校验仍保留在数据链路中。

本次 Release/Debug 重新构建并更新翻译，两配置的界面、调参协议、H 恢复专项各 546 项检查通过（144／341／61），两个原生控制 worker 各 46 项自检通过。源码审计仍有既有的 24 处私有板端源码、归档及 CAD 路径问题，相对前次审计没有新增问题。

使用当时登记的设备和实际 Release 主窗口，按 LiteSR → Tiny → H → LiteSR → H → Tiny → LiteSR → H 运行八段，各测量 30 秒，覆盖三个模型之间全部六个切换方向。八段全部通过，共接收 5300 份新深度；同时检查模型/单位/输出尺寸、原生网格、输入方向、有效米制值、相机显隐和实际绘制。

| 模型 | 深度接收 FPS | 实际绘制 FPS | 相机策略 |
|---|---:|---:|---|
| LiteSR 384×256 | 11.90–12.10 | 11.87–12.07 | 关闭并隐藏 |
| Tiny NV12 128×80 | 30.11 | 29.74–29.87 | 恢复同帧 80×128 NV12 |
| 主机 640×480 H | 25.76–27.54 | 25.13–26.97 | 恢复 2304×1296 H.265，约 30 FPS |

Tiny 两轮共 60 次颜色检查均有可见颜色，不符像素为 0，RGB/深度裁剪画幅保持。H 最大测量配对差 95.21 ms，未超过 100 ms；历史尺度帧未携带旧原生校正点。三个模型的实际界面截图均确认无临时标定提示。最终正常停止，板端空闲，停止后的晚到结果为 0；两份板端长期参数/服务脚本和本地设备档案、用户设置的 SHA256 均保持不变。

本轮记录位于 `x64/validation/model_switch_20261107/`：`live_three_models.json` 为实机明细，`live_summary.json` 核对退出码和本地配置，`offline_release/`、`offline_debug/` 为离线报告，`live_three_models.json.stage_*.png` 为真实主窗口画面。本次验证运行和切换功能，不增加物理精度结论。

### 板端 LiteSR 与主机 H 的温升对照（2026-11-07）

2026-11-07，当时设备的两轮均完整运行 600 秒并正常停止，晚到结果为 0，长期参数和脚本前后相同。板端记录在 `x64/validation/thermal_20261107_REDACTED_DEVICE_run2/`，辅助推理记录在 `x64/validation/thermal_host_20261107_REDACTED_DEVICE_run1/`，汇总与对比图在 `x64/validation/thermal_comparison_20261107/`。板端 run1 仅为 exec-out 通道不兼容的启动失败，未启动推理，不计为实测。辅助轮未再次断电，记录实际起始温度；外界温度及散热片/风扇情况未独立确认。

| 实际工况 | RV1103 峰值温度 | 全程深度输出均速 | 前／后各一分钟均速 | 模型与整帧平均耗时 |
|---|---|---|---|---|
| LiteSR 384×256，摄像头关闭 | 62.425°C | 11.733 fps | 11.931 → 11.699 fps（-1.94%） | NPU 42.853 ms，板端整帧 84.457 ms |
| 主机 H 640×480，完整 H.265 链路 | 92.647°C | 27.060 fps | 26.948 → 27.268 fps（+1.19%） | 主机模型 15.266 ms，主机整帧 21.198 ms |

两轮原生 dToF 序号速率约 15.05 fps，CPU 允许最高频率始终 1104 MHz，采用原有 ondemand。辅助轮原视频约 29.96 fps，最大配对差 98.36 ms，16191 帧含当前有效 dToF、其中 7554 帧为明确复用；9407 帧实际接受 dToF 矫正，其他帧沿用既有兜底及历史尺度规则。电脑 GPU 最高 68°C，硬件/软件热限制累计时间本轮增量均为 0，也未观察到 GPU 功耗封顶标志。该结果验证运行/热性能与协议，临时 F1 仍不代表完成正式几何标定。

没有观察到与升温一致的持续限频或吞吐下降，但辅助轮板温已超过固件配置的 75/85°C 被动点。只读核查显示 thermal_zone0 为 enabled/step_wise，标准 cooling_device 不存在，设备树 soc-thermal 没有 cooling-maps；rockchip-system-monitor 驱动已绑定，内核 config 不可读。因此不能据此宣称设备没有任何热保护，也不能把可读的温控点当作已验证的 CPU 限频保护；仍需结合实际固件源码/绑定核对。检查原件位于辅助轮的 `thermal-policy-inspection.txt` 与 `system-monitor-inspection.txt`，未修改任何温控/调频参数。两轮结束后推理和采样进程均退出，设备保持空闲降温。

### GUI 减载与实机延迟对照（2026-11-10）

当轮统一离线运行器可用 `--executable <绝对 EXE 路径>` 检查主工程的隔离构建，仍仅接受原有八组标志。Release 全八组和 Debug 相关四组分别保存报告；高 DPI 像素断言按抓图的 devicePixelRatio 换算物理像素，不改变产品镜像、旋转或渲染。

模型精度对照使用 `tools/verify_port.py`，候选和参考均指定各自的 ASCII 命名 `DctsInferenceWorker.exe` 及匹配运行包，覆盖 0°／180°、同帧身份、100 ms 边界、无效输入拒绝和停止重启，要求预测、H 深度和诊断字节一致。RGB 张量转换另检查正常／带行填充输入、180°图像及 ARGB32 来源。色表缓存对照原始 Qt 转换，遍历全部色相状态的取整边界，并检查百万组范围／像素组合及 NaN、无穷、零值和超范围黑色规则。

当轮通过 `--host-assist-live-validation` 设置进程环境 `DCTS_LIVE_SECONDS=120`：先预热 10 秒，再各测两轮，每轮限制 30–300 秒；默认行为仍为原两轮各 30 秒。扩展测量按秒记录接收与实际绘制 FPS，按绘制帧汇总 RGB 准备、父进程校验、着色排队／计算、绘制及 `source_to_paint_ms`。后者从主机解码完成时间起算，不包含传输和摄像头曝光延迟。报告只保存计数、耗时、身份及参数，不保存真实图像或测量数组。

本轮同一受信任设备、相同临时配置的基线及优化回测证据位于 `x64/validation/gui_optimization_20261110_01/`。真实 FPS 对照期间暂停「推理设备」测速和其他上位机实例；重测另记录相关进程的出现及退出，核查是否有并发测速。用户指出可能同时启动测速的一轮保留为疑似受干扰证据，排除在最终性能结论之外。每轮继续验证米制网格、实际推理后端、输入方向、原生捕获配对、复用标记、正常停止、停采后无晚到结果及板端长期文件不变。FPS 和延迟以各次实测报告为准。

最终独占对照使用 `baseline-live-06-final-exclusive`（两轮各 30 秒）和 `optimized-live-05-palette-exclusive`（两轮各 120 秒），两个进程日志均确认没有其他上位机或设备测速。按实际绘制帧数及样本数加权汇总如下：

| 指标 | 基准版 | 最终优化版 |
|---|---:|---:|
| 实际绘制 FPS | 28.89 | 29.99 |
| 解码完成至绘制平均延迟 | 84.37 ms | 56.65 ms |
| 各轮显示延迟 P95 | 95.998 / 92.937 ms | 62.358 / 65.258 ms |
| GUI 主线程单逻辑核占用（同样的 24 秒采样） | 83.47% | 71.71% |
| 后台深度着色平均耗时 | 14.47 ms | 3.35 ms |

优化版两轮分别为 30.00、29.98 FPS。240 个约一秒窗口最低 28.97 FPS；补充的五秒滚动窗口最低 29.60 FPS，P5 为 29.83 FPS，显示在本次独占实测中持续接近视频源 30 FPS。滚动窗口相互重叠，仅描述运行稳定性，不作为独立统计试验。各轮 P95 单独保留，未对分位数作错误平均。汇总为该目录的 `performance-summary.json`。

最终 Release 八组 1396 项、Debug 相关四组 632 项离线断言通过；两种构建均通过 22 用例／13 组有效深度、预测和诊断数组与基准逐字节对照，父子进程链路及输入张量校验通过。正常停止、重启、无晚到结果和板端长期文件不变均通过。已更新本地 Release／Debug 程序并保留旧二进制备份。

### 历史 UniDepth 的 CPU／集显可行性实验

[host_fallback_probe.py](../tools/host_fallback_probe.py) 用于测试历史 RGB672×504 → 640×480 UniDepth ONNX 的执行后端。只生成三组确定性 RGB、分别检查 0°／180°输入及输出逆恢复，不启动上位机普通主窗口、相机、串口或板端连接。它记录实际执行 provider、纯模型延迟、内存、输入变化及 A→B→A 重复一致性；应用层专项仍由本页的统一离线运行器执行。

可选后端为 `cpu`、`directml`、`openvino-cpu`、`openvino-gpu`、`openvino-ep-cpu`。其中最后一项使用 ORT 插件 API 显式选择 CPU，可配合 `--memory-model` 检查从模型字节创建会话。它验证内存加载可用性，尚未验证产品加密 DLL、安装构建或自动回退。

开发依赖采用独立 Python 3.11 环境。本次 ORT/OpenVINO 插件环境为 `onnxruntime==1.31.1`、`onnxruntime-ep-openvino==1.8.1`、`numpy==2.4.6`、`psutil==7.2.2`；独立 OpenVINO 运行时为 `openvino==2026.4.1`。DirectML 另用 `onnxruntime-directml==1.24.4` 的环境，避免不同 ORT wheel 共用同一个 Python 包目录。

```powershell
$model = Read-Host '已恢复的历史 UniDepth ONNX 绝对路径'
$run = Join-Path $PWD ('x64/validation/unidepth-probe-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
python -B tools/host_fallback_probe.py --model $model --backend openvino-ep-cpu --threads 8 --memory-model --output $run
```

用 `--reference <RTX同输入预测.npz>` 执行数值对照；未给参考时只报告运行功能和速度。参考须使用同一模型、六组同输入和实际方向，当轮基准由 `DctsInferenceWorker.exe` 生成，并先通过 `verify_port.py`。参考输出键为 `image{0,1,2}_r{0,180}__depth`，值为恢复到标定网格的 `[1,1,480,640]` float32 预测。平均／最大相对数值门槛沿用当前模型的 0.25%／1%；超限返回非零并保留测速，不据此宣称替换后端验收通过。

2026-11-09 实验原件位于 `x64/validation/cpu_igpu_20261109_01/`，结论见该目录 `REPORT.md` 和 `summary.json`。实验结论对应当时的 UniDepth；FP32 计算副本保留既有 FP16 权重的数值并提高计算精度，不恢复丢失的原始 FP32 权重，不改变网络结构或输入／输出尺寸。纯推理 FPS 不等于 GUI FPS；合成数值差异不等于物理测距误差。测试机只具备 RTX 3080 Ti，DirectML 运行结果不能视为 Intel／AMD 集显验收。
