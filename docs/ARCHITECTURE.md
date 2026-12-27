# 项目架构

上位机由 `RvAssistDepth` 管理 Depth Pro 2-S 或 UniDepth V2-Small 推理子进程。应用负责同帧配对、全局尺度校正、诊断和加载错误反馈。

本项目是独立的 Windows x64 传感器上位机，主窗口提供磁触觉、深度图、点云和摄像头原视频。正常版触觉手套提供「SDK」和「模拟」，默认由原生 SDK 直连 USB，可选本机 UDP。当前安装构建与历史模型保护见 [安装包与模型保护](MODEL_PROTECTION.md)，维护约束见工作区的 AGENTS.md（仅本地保存）。

## 产品边界

主窗口提供设备管理、渲染、语言、停靠和布局预设。「文件 → 测量采集」可记录 RV1103 成像数据，也可使用已安装的 Orbbec SDK v2 采集 Gemini 335 原生深度。正常版恢复已保存的当前方案，旧的其他上位机方案迁移到「上位机辅助推理」。

| 显示名称 | 产品入口 ID | 输出 |
|---|---|---|
| 上位机辅助推理 | `host_assisted_depth` | Depth Pro 2-S 480×640 竖幅米制相机 Z，复用最新合格 48×32 ToF 测量 |
| 上位机辅助推理G | `host_unidepth_rgb672_vga_fp16_tof48_g` | UniDepth V2 480×640 竖幅米制相机 Z，每笔 48×32 ToF 最多参与一次校正 |
| 上位机辅助推理B | `host_unidepth_rgb672_vga_fp16_tof48_b` | UniDepth V2 480×640 竖幅米制相机 Z，复用最新合格 48×32 ToF 测量 |
| [双距离 Benefit（预览）](BENEFIT_PREVIEW.md) | `host_dual_tof_benefit` | 正常版开发目录独立采集，UniDepth V2-Small 与 48×32 双距离、逐峰 SNR 融合，输出 640×480 米制相机 Z |
| 板端推理 | `board_native_tof48_1200k` | 48×32 普通原生 ToF |
| 板端推理高精度 | `board_native_tof48_high_accuracy_1200k` | 48×32 高精度原生 ToF |
| 原生 ToF 8×8 普通 | `board_native_tof8` | TMF8829 普通预设原生径向深度 |
| 原生 ToF 8×8 高精度 | `board_native_tof8_high_accuracy` | TMF8829 高精度预设原生径向深度 |
| 原生 ToF 16×16 普通 | `board_native_tof16` | TMF8829 普通预设原生径向深度 |
| 原生 ToF 16×16 高精度 | `board_native_tof16_high_accuracy` | TMF8829 高精度预设原生径向深度 |

成像方案声明见 `DCTS_APP.json`。Qt 将这份配置编入 EXE，`DctsEdition` 选择正常版或客户版。每版的首个档位用于首次启动和迁移超出范围的旧设置。菜单和会话选择使用相同的档位清单。客户版的编译设置禁用主机推理、诊断入口和模型发现。板端两档沿用 SDK 出厂 1200K 默认值。旧成像方案和旧录制的模型身份用于设置迁移及诊断回放。

移植来源 `E:/WORK/Dexterous Hand Visualization` 只读。当前工程的源码、模型包、RV worker、资源和配置均独立；日常运行不依赖该来源项目目录。

## 模块与进程

```mermaid
flowchart TD
    Main[main.cpp] --> Window[SensorMainWindow]
    Window --> Magnetic[MagneticTactileModule]
    Magnetic --> Tactile[磁触觉显示与串口源]
    Window --> Glove[TactileGloveModule · 仅正常版]
    Glove --> Hand[触觉手套视口、模拟与 SDK 数据源]
    Window --> Imaging[DepthCameraModule]
    Imaging --> Session[RvSessionController 共享成像会话]
    Imaging --> Review[运动回放与离线分析 · 仅正常版]
    Review -.可选只读接口.-> Contacts[ContactTimeline]
    Glove --> Contacts
    Session --> Camera[原视频页面]
    Session --> Depth[深度页面]
    Session --> PointCloud[辅助深度和原生 ToF 点云]
    Session --> Tuner[dToF 调参控制器]
    Session --> Sdk[DepthSdkClient 与 SDK DLL]
    Sdk --> Board[设备端服务与传感器]
    Board --> Sdk
    Tuner --> Control[工程控制 worker]
    Session --> Assist[上位机推理子进程]
    Assist --> Session
```

正常版在一个工作台程序内组合深度相机、磁触觉传感器和触觉手套。客户版只组合前两项，工程不编译手套实现和资源。模块之间的接口、生命周期和测试入口见[工作台模块维护](WORKSPACE_MODULES.md)。当前安装方式保持不变。

`DepthCameraModule` 创建一个共享 `RvSessionController`，深度、原视频、点云、测量和 dToF 调参均使用同一成像会话。不能为每个页面各自启动一套采集服务。板端通过 SDK 使用 F6 的原生 ToF 采集、状态服务和 H.265 视频。单目模型、RGB 校正和融合留在主机。

| 入口或文件 | 职责 |
|---|---|
| `main.cpp`、`AppSettings.*` | 应用初始化、独立配置和命令分发 |
| `SensorMainWindow.*`、`sensors/modules/WorkspaceModule.h` | 组合模块、布置面板与菜单、恢复布局、协调退出 |
| `sensors/modules/DepthCameraModule.*`、`DepthCameraCommands.cpp` | 共享会话、相机面板和菜单、USB 扫描与提示、推理进程、异步停止和退出等待 |
| `sensors/modules/MagneticTactileModule.*`、`TactileGloveModule.*` | 分别管理磁触觉和手套的面板、接入与释放 |
| `sensors/shared/` | 只读触觉时间线、PLY 解析及共用的力值与绘制工具 |
| `TactileDockWidget.*`、`sensors/TactileVisualizationWidget.*` | 磁触觉操作、曲线、三维显示与串口连接 |
| `sensors/TactileSerialSource.*` | 串口测量、设备型号识别及有界自动置零 |
| `sensors/TactileSceneAdapter.*`、`TactileSurfaceModel.*`、`TactileCanvas.*` | 触觉场景、PLY 表面和 Qt Widgets 投影 |
| `sensors/TactileGloveSdk.*`、`TactileGloveCapture.cpp`、`TactileGloveRecording*`、`TactileGloveOverview.cpp` | 原生会话、录制回放、CSV 导出、分区概览和峰值定位 |
| `sensors/TactileGloveWidget.*`、`TactileGloveInput.cpp`、`TactileGloveStream.*` | 手套来源切换、单手绑定、USB 和本机 UDP、逐区历史与健康检查 |
| `sensors/TactileGloveLayout.*`、`TactileGloveMapping.*`、`TactileGloveModel.*`、`TactileGloveCanvas.*` | 物理点、插值拓扑、安装映射与三维显示 |
| `sensors/DepthSdkClient.*`、`sensors/RvSessionSdk.cpp` | SDK 设备管理、RGB 和深度回调、同代次质量图及配对 |
| `sensors/RvSessionController.*` | 设备身份、成像状态机、配对、结果时效、共享采集和停止 |
| `sensors/RvHdVideoStream.h`、`RvCameraStream.h`、`RvDtofBoardStream.*` | 高清视频、RGB 处理及原生 dToF 接收 |
| `sensors/RvAssistDepth.*` | 原生模型会话、worker IPC、模型输入方向、预测逆恢复和融合调用 |
| `sensors/RvAssistFusion.*`、`RvDepthDiagnostic.*`、`RvDepthCoverage.*` | 米制融合、尺度连续性、校正点和同帧诊断 |
| `sensors/RvDepthView.*`、`DepthMapWidget.*`、`RtspCameraPage.*` | 深度与视频显示、悬停数值、显示设置和快照 |
| `sensors/RvPointCloudWidget.*`、`RvPointCloudCanvas.*` | 辅助深度和原生 ToF 反投影、点云显示和视角操作 |
| `sensors/RvDeviceStore.*`、`RvDeviceManagerDialog.*` | 受信任设备档案、固定默认标定和输入方向 |
| `sensors/RvTunerController.*`、`RvTunerWidget.*`、`RvTunerProtocol.*` | 历史调参的离线协议、独占和停止回归 |
| `RvControlWorker.cpp`、`RvControlProtocol.*` | 历史独立工具源码 |
| `RuntimeDiscovery.*` | 应用根目录、运行时覆盖路径、worker 清单和依赖校验 |

点云与深度图共享成像会话。板端档订阅 `tofFrameReady`，通过 F6 GEO2 射线和相机平移得到原生测点的 XYZ。上位机辅助推理档订阅 `assistDepthSnapshotReady`，用 480×640 相机 Z 和对应内参逐像素反投影。后台一次转换一帧，转换期间保留最新待处理帧。Qt Widgets 视口用深度缓冲绘制彩色点与三角网格，上位机点径按屏幕像素设置，Z 色标使用点云自己的设置。两种数据源都使用 X 向右、Y 向上、前方为负 Z 的场景坐标。停采、切档或过期时清空数据并保留视角。

`DctsDepthPro2Worker.exe` 与正常版的 UniDepth 子进程通过同一二进制协议接收 RGB，各自检查模型指纹及张量布局。主机推理子进程单独配置 DLL 搜索路径。

原生档显示径向测量，保留原始索引和有效位。工程调参保留独占和长期保存。

普通启动由 `main.cpp` 显式请求一次磁触觉默认串口连接，待模块可见和触觉视口就绪后执行。控件构造、显示、离线专项及实机深度专项均不会自行打开磁触觉串口。默认参数优先恢复 `tactile/serial` 中上次经有效回包确认的端口、波特率、地址和模块。已保存端口缺失时保持待连接。自动、手动和重连均先以 0x03 读取 0x44C0，严格校验地址、功能码、长度、CRC 和型号值 1/2/3。优先使用当前地址，失败后在当前波特率尝试公共地址 0。公共地址恢复适用于单设备总线，需读出 0x466C 的实际地址并用该地址复读同一型号。未知型号或识别失败显示错误状态，不改变设置面板的显隐。界面按同次 session/generation 的已确认型号同步更新选中模块、硬件类型和实际地址，首帧使用实际型号的 20/16 点布局。手动修改通信参数后连接也走相同流程。

首份 CRC 正确、量程有效且身份匹配的数据到达后，停止连接响应计时并进入有界的自动 delta 置零。`TactileAutoZero` 在串口线程逐帧处理原生测量，先舍弃 150 ms 的稳定等待段，再检查最近 300 ms 的有效帧：至少 6 帧、跨度至少 200 ms、相邻有效帧间隙不超过 120 ms，每点每轴极差不超过 150 counts，前后半段均值差不超过 40 counts。最早 500 ms 完成稳定均值置零；900 ms 到期仍未形成稳定均值时，以本次连接最新一份 CRC 正确、量程有效且身份匹配的原生帧自动置零一次。兜底与正常均值置零使用同一个完成流程，不显示未完成或要求手动置零的提示。计时从首份有效测量开始；尚无有效测量、断开或显式取消不会生成零点。均值按原始单 count 精度取整并重算合力，只用作显示基线，不进入原始帧或采集历史。完成结果随最新帧持续携带，GUI 合并采样不会丢失零点。等待期间隐藏力箭头和曲线，自动置零完成后隐藏状态行并回收其布局空间，不显示完成提示、帧数或耗时，通信诊断开关也不会恢复该提示；均值置零和到期单帧置零均不改变设置面板的显隐，手动置零按钮继续可用。默认约 1.5 秒未收到首份有效数据则异步停止，较长通信超时会相应增加连接等待时间。每个连接会话只进行一次有界自动置零，完成后不跟随受力更新基线。运行中结合 Windows 串口到达与移除通知及端口列表轮询，检测到记住的端口新出现时，按当前界面上的波特率和从站 ID 尝试连接。没有记住的端口时，仅在单个串口新出现时尝试。热插拔快速探测窗口至少为 10 秒。失败后保留当前设置面板显隐，端口仍存在且被选中时，等待 3 秒后再执行一轮型号识别，当前地址和公共地址各尝试一次。识别成功且首帧有效后继续使用同一个串口采集，失败则在等待期间释放串口。端口缺失时只监测插拔。用户主动断开后，同一次插接保持停止。

“连接设置”每次启动默认展开，“显示设置”默认收起，之后只由用户手动显隐。两个面板不随连接、置零、故障、断开、重试或模块启停自动展开或收起；不保存展开状态，也不读取旧的 `tactile/display/expanded` 偏好。其余显示参数继续持久保存。

磁触觉请求后间隔默认及下限均为 10 ms，可在采集中修改。串口线程在一笔请求完整结束后用 Windows 高精度等待定时器计时，停止、配置操作和间隔编辑可唤醒等待；系统无法创建该定时器时退回有界睡眠。自动置零期间临时使用 10 ms 请求后间隔，成功、失败或取消后恢复当前用户请求间隔，界面数值和持久偏好不被临时采样覆盖。置零开始后单次响应等待受剩余 900 ms 窗口约束，避免较长通信超时拖住本次尝试。单次请求的传输和响应耗时另计，GUI 仍按独立的 33 ms 定时器读取最新数据。轻微读数抑制默认开启，用户保存的显示偏好继续生效；原始数组和串口协议不受显示置零或抑制影响。

磁触觉“显示方式”保留 gridSize 2/3/4 档，名称按当前模块的实际点数生成：F/G 为 20/65/136，S 为 16/49/100。首次启动选择最高点数档和流畅渲染，后续恢复用户选择。`TactileSurfaceModel` 的采样函数复用既有空间插值权重；列表对当前帧、零点基线采样，曲线对原始历史逐帧采样，不向 `Frame` 或 `TactileHistory` 填入伪造的原生测点。列表和曲线分别在 100 ms 和 66 ms 内合并刷新请求，三维发布和历史采样沿用原有节奏。点选、置零和密度切换即时刷新相关视图。选择超出较低密度范围时收敛到有效行。

列表仅输出从原始基线计算的 delta，轴表头为 X、Y、Z；基线或数据无效时显示“--”，不回退显示当前读数。共享 `zeroSmallComponents` 仅对 X、Y 应用原有的包容边界阈值，Z 原样通过；模型、曲线、列表及插值点均采用此策略。三维模型保持原有的基线相减及插值顺序。过滤仅影响显示，不改原始帧、串口诊断、跳变准入或历史样本。

通信状态每次启动时关闭，隐藏的状态行不占用空间。开启后，串口栏显示端口、ID、接收计数和通信错误，列表下方只在有可显示的过滤错误时出现提示。三维测点详情显示点号与数值。模拟数据源、模拟场景和底部恢复模拟/场景下拉/暂停按钮均已删除，硬件断开使用连接设置中的异步停止入口。窗口启停与可见性只控制显示刷新和串口挂起，不产生读数。无设备、断开、错误型号页面或数据失效时保留模型并显示“设备未连接/数据不可用”；其他型号不会补充模拟帧。固定原生格式样本仅存在于测试目录，用于离线渲染回归，不提供产品入口。

## 主机辅助推理数据链路

`RvCameraStream` 从原始 2304×1296 视频应用 F6 校正表，取校正网格中 `(156,12,360,480)` 的 ToF 重叠区域，等比采样到 480×640。RGB 输入张量为 `[1,3,640,480]`，米制相机 Z 输出为 `[1,640,480]`。虚拟相机内参为 `fx=fy=513.580247`、`cx=239.5`、`cy=319.5`。

UniDepth 两档将完整的 672×504 F6 校正图输入同一 ONNX 模型，先将 640×480 预测恢复到标定方向，再裁出中心 360×480 ToF 重叠区域并等比采样到相同的 480×640 输出内参。G 在时间窗内选用最近且未使用的测量，B 使用最新合格测量。两档沿用按相机保存的 ToF 投影偏移。

输入朝向由设备管理的设置决定。0°／180° 输入处理和模型输出逆恢复成对运行，独立于界面的画面旋转。F6 射线和相机平移投影到同一竖幅网格，主机使用最新合格 ToF 测量计算全局尺度。深度图、配对 RGB、ToF 测点、点云和快照跟随同一帧及同一代次。

RGB 与 ToF 的软件配对总预算为 200 ms。复用还核对原始测量的时间戳、样本与身份。没有合格测量时沿用同代次最近可靠尺度或单目预测。使用历史尺度时测点及参与校正的列表为空。

## SDK 采集与板端准入

设备枚举、USB 登记、选定设备、连接、停采和受管维护调用 SDK 3.3.0 IMU 的公开 C ABI v3。SDK 在相机的 USB RNDIS 网卡上与 CX2 设备服务通信，固定地址为 `172.32.0.93/16`。自动发现将 SDK 的 USB 检查 ID 传给连接请求，停止会撤销待执行的确认。两种软件版本的成像均共用一个 SDK 会话。

正常版对已登记设备通过 `CxwlDepth_OpenSelectedDevice` 先选机，在停采时查询能力，再由 `CxwlDepth_ConfigureStreams` 配置原生深度档、RGB 和可用的 IMU，完成订阅后启动。USB 初次准备仍走原有登记流程，支持三流时先停采并复核能力，丢弃准备阶段的旧帧。已确认不支持 IMU 的设备保留双流。能力查询失败会显式报错。客户版不启用 IMU。两版共用[同一套 SDK 依赖](../SDK_SYNC_CHECKLIST.md)。

ToF 相对 RGB 的安装角度、IMU 到相机的旋转、整机显示方向各自独立。工作台读取当前采集的能力和安装角度，不自动写入相机。角度变化使旧投影失效，原始测量保留。参考叠加仅用于声明为 90° 的实物或自带模拟场景。相机声明优先于 SDK 按设备身份保存的本地选择。

正常版的 `DepthSdkClient` 通过 `Motion::Startup` 在停采空闲时配置 IMU。已保存设备先撤销待执行的开流，USB 登记则等首次连接成功，确认当前档位有 IMU 能力才停采一次并重启。低版本服务仍使用 RGB 和 ToF。回调复制三路数据到 `Motion::Session`，IMU 的所有有效样本参与计算，窗口只按刷新率读取结果。写盘线程有独立的容量上限，异常或停采时异步排空。姿态与点云按板端采集代次和时间匹配，调平只参与渲染。独立离线入口由 `Motion::Player` 使用同一数据格式驱动独立会话。参见 [IMU 与 RGB-D](MOTION_RGBD.md)。

正常版的独立离线窗口用 `Motion::SlamPanel` 驱动文件分析子进程，`Motion::SlamResult` 校验会话、帧索引、位姿、统计和点云后才替换当前显示。`tools/motion_lab/slam.py` 将时钟、视觉惯性轨迹、原生深度约束和关键帧图分开处理。回环可合并地图，不能抹去中断。单目分支独立运行时只读 RGB、IMU 载荷。`euroc.py` 在估计落盘后才读参考真值。接口和数据边界见[离线 SLAM](SLAM_OFFLINE.md)。

普通和高精度板端档请求 mode24 和 mode25，传感器设置由配套设备服务管理。原生深度通过扩展回调取得径向米制数据、SNR 和有效图，重建测量采集和点云需要的同帧距离码。SDK 将缺测径向距离置零。使用本项目已有的 F6 射线和 RGB 校正表进行点云投影与模型校正。

SDK 回调的 RGB 解码时间属于主机单调时钟。ToF 采集时间属于板端单调时钟。主机从 ToF 请求往返和板端帧龄估计 ToF 在主机时钟的区间，再选择同代次的合格测量。诊断保留 SDK 配对来源。这个时间窗口用于软件融合，RGB 曝光同步需要单独的实测依据。

8×8 和 16×16 普通、高精度档对应 SDK 模式 3–6 和板端 mode30–33。SDK 在同一会话中发布 RGB、原生尺寸的径向米制深度及同帧质量图。工作台核对档位、尺寸和采集代次，从各行的行跨度读取数据。

## 显示和数值契约

原视频底栏的画面旋转联动原视频与深度图。原生 ToF 档位有独立的「输入角度」按钮，默认额外顺时针 90°，可保存 0–359°。画布按原始测区以最近邻放大。悬停根据显示变换反查原始测区，模型输入、标定、米制数组和保存使用原网格。

深度图底栏默认使用「固定色标」，范围为 0.01–11 m，最小值须小于最大值，点击「应用」生效。「动态＋直方图均衡」复用点云的逐帧 Jet 着色算法，用于深度图预览。深度图和点云各自保存上色方式。保存的深度图使用固定色标和校正后的米制数据。

`RvDepthView::presentationImage()` 可以使用经过同帧验证的预测补充 dToF 几何视场外的显示。深度图的「仅显示单目深度」让深度图和点云同时选用同帧 `mono_reasons_v1` 中的未校正预测。`snapshotImage()`、`depthAt()`、浮点数组和普通保存使用校正后的米制数组和掩码。

原视频和深度的启停与重连调用同一个设备会话。自动启动要求受信任设备和所选会话预设通过校验。首次 USB 登记由 SDK 校验相机身份。受管采集文件的检查、修复和恢复按设备服务权限执行。SC3336 校正使用 SDK 提供的独立工具。

## 目录和资源

| 位置 | 内容及处理方式 |
|---|---|
| 根目录 `.sln`、`.vcxproj`、`.filters` | 主构建工程；不要改为以临时项目替代主工程 |
| `sensors/` | 数据源、会话、融合、显示和调参实现 |
| `assets/camera/` | 标定、几何、校正图及来源信息 |
| `assets/camera/microrgbd/`、`Component_motion.qrc` | 正常版 IMU 姿态窗口的 MicroRGBD 外壳、前盖、圆形和矩形光窗网格。仅用于绘制，见[姿态模型说明](MOTION_RGBD.md#姿态模型) |
| `assets/tactile/`、`models/tactile/` | 磁触觉布局与 PLY 表面 |
| `archives/cad/tactile/` | 三种触觉的 STEP 原件；由 `models/tactile/surface_layouts.json` 相对定位并记录 SHA256，不参与运行 |
| `assets/tactile_glove/`、`archives/cad/tactile_glove/hollowed/` | 正常版编译的左右手镂空 PLY，以及对应的两份定版 STL |
| `archives/validation/` | 历史构建日志、验证归档、逐文件 SHA-256 清单和原路径索引 |
| `SensorResources.qrc`、`Component_depth.qrc`、`Component_tactile.qrc` | 编译进程序的翻译、相机校正图和触觉表面 |
| `translations/` | TS 源和 lrelease 生成的 QM；QM 随资源编译 |
| `DepthPro2Runtime/` | 本机 TensorRT FP16 引擎、worker、运行库和许可 |
| `config/` | 当前软件自己的设备档案和偏好，需要当前运行账户可写 |
| `tools/`、`tests/` | 构建、原生依赖准备、离线和实机验证入口 |
| `tools/rv_capture/` | Native16/Native48/SPI/H.265 纯采集源码、协议、部署资源和 F6 构建入口 |
| `x64/Release/`、`x64/Debug/` | 主程序及 Qt/FFmpeg 部署目录 |
| `x64/validation/` | 当前测试输出、安装工具和历史路径指引。历史材料按原路径查询 本地归档索引 `archives/README.md` |

新增源码、头文件和资源时同步维护编译、MOC、RCC 和 filters。修改翻译必须运行 lrelease。

`tools/prepare_glove_meshes.py` 直接从 `archives/cad/tactile_glove/hollowed/` 中的两份定版 STL 生成同名 PLY。腕口盲孔的孔口约 37 × 11 mm，中心深 52 mm。PLY 按米存储顶点，`ambient` 字段记录内腔亮度随深度的衰减。正常版通过 `Component_tactile_glove.qrc` 编入并加载 `left_glove_hollow.ply` 和 `right_glove_hollow.ply`。`TactileGloveModel.cpp` 以右手 XY 坐标定义 13 个阵列，对左右网格分别取掌面交点。

拇指指根和指尖阵列在右手网格的 XY 平面整体偏移 (+3.5, +0.4) mm，再投影到指腹表面。左手镜像该位移。阵列之间的补点、热图和合力箭头沿用调整后的位置。

手套以 100 Hz 为模拟目标频率。实机由 `TactileGloveSdk` 在单个工作线程内打开、启动、读取、停止和释放 CXWL Glove SDK 会话。读取超时 25 ms，待处理快照队列上限 256 帧，队列从空变为非空时才通知界面。阻塞超过容量会淘汰最旧帧，后续由整手序号差记录缺帧。UDP 与录制经过同一个 SDK 解码器。三种输入都使用 `GloveStream` 处理有效性、整手和分区序号、复用、重启、过期与置零。2.1 独立健康跟踪器按当前安装表启用槽位，告警只参与提示。

实测视口和曲线按 16 ms 周期合并刷新，重复保持的读数跳过视口重绘。数值表刷新间隔至少 32 ms，概览通常每 100 ms 更新，选点、置零和回放定位立即生效。曲线最多显示最近 10 秒的有效观测。录制保留原始 TGLV 包与单独的上下文，回放独立调度，拖动时先定位到目标时刻之前的可见历史再正序重建。CSV 导出在后台执行。视口概览只读已映射、过滤和置零的物理点，分区和峰值定位复用同一个选点入口。详见[手套接入与回放](TOUCHGLOVE_OFFLINE.md)。

手套每个区域引用 26、18、8 点之一的布局。P 点在三维、列表和曲线中共享局部身份。18 点指尖的标准插值在顶排两个 P 之间的三分之一和三分之二处各补一个 I，整片共 58 点。26 点拇指尖顶排取中点，各排之间分别错开补 3、4、4、4、4 个 I，整片共 46 点。两类指尖的顶排均以梯形衔接下一排。8 点贴片以中央 60% 的纵向跨度布置两排 P，分别在间距的三分之一和三分之二处插入一排 I，横向半间距采样得到 4×7 个显示点。密度偏好用 native／standard 保存，首次读取兼容旧值 25、45、49、81。

「法向力与切向力」模式用 Fz 为贴面点着色。「法向力热图与切向力」通过手套表面深度反投影，将可见指腹像素映射到阵列行列坐标。每个像素缓存最多四个原始测点的索引、插值权重和阵列外的衰减距离。视角或覆盖范围改变时重建映射。固定视角下按贴片缓存热图，只有法向读数、可见性、配对或色标改变才重绘对应像素。失效区会清除旧颜色。流畅模式在复用的透明图层上批量绘制点阵，每帧只清理、合成实际覆盖的矩形。

四种模式分别保存切向力合力开关。实测 P 的槽号和局部轴来自当前安装映射。绑定手别后默认使用顺序槽位和同向 XYZ，导入后使用文件中各区域的定义。每个点的切向分量转换到模型坐标再合成，并投影到区域参考测点的切平面。聚焦时在该指物理点绘制箭头。

「稳定指向」从每区最近 120 ms 取最多五次有效的新回包，在显示倍率生效前判定白色箭头。至少三次切向向量达到起显阈值、与中位方向相差不超过 35°，且最近两次仍有支持时，显示中位向量。整手视图的阈值为单点阈值乘以物理点数的平方根，投影合力须达到各点切向幅值之和的 30%。聚焦视图逐点判定。重复回包不累计，置零和失效区域从新回包重新确认。

实测界面固定使用物理点阵。三维显示、物理点表和曲线可按有效回包滤除突变，并在映射和软件置零后抑制轻微 X/Y 分量。实测过滤参数单独保存，默认关闭。SDK 历史保存原始协议槽位。

整指覆盖的可见点只取自同指相邻贴片间隙。两端相向的物理排限定补点范围，行距和列距按当前档位在两端之间平滑过渡。标准插值用边界排的显示列数和片内最近显示排的距离加密。两档补点均投影到指腹表面，并用原始物理点计算读数。指尖和拇指侧缘的扩大覆盖仅用于热图。热图截面按贴片的原始面片计算 P 点权重，越过贴片边缘后按距离衰减。

热图按每根手指的网格横截面求中心，用可见表面的三维位置确定掌侧角度。指身横向覆盖 ±87°，两侧最外 12° 渐隐。指尖沿指长逐渐收窄。指根与指尖的采样范围允许延伸到阵列外三个原始点距，末端用 0.65 个点距过渡到透明。视角缓存另对可见轮廓向内约 4 个逻辑像素渐隐。越过外侧点列后，距离计算纳入表面高度变化，沿侧壁继续衰减。两档点密度共用热图。

热图的「零受力显示模型原色」默认开启。实测信号以 0 counts 为显色起点，模拟信号保留 33 counts 空载带。默认 1 倍灵敏度下，从显色起点到 300 counts 平滑着色，2500 counts 达到色标上限。手动输入灵敏度后，起点以上的显色区间和色标量程按倍率反比缩放。关闭原色选项后，零受力显示蓝色，两种数据源都从 0 counts 开始计量。图例与表面着色共用量程，倍率与原色选项随手套显示设置保存。

热图在有效四边形内双线性采样，在三角形内用重心权重采样。P 点处使用该点的显示 Fz。「整指覆盖」为同指相邻贴片选择最近且时间差在窗口内的一对有效回包，点阵与热图共用这对读数。暂时缺少配对时，取有效贴片的边缘值向间隙中间衰减。原始 P 点始终使用本区最新有效值。

阵列外虚拟点从同指两块贴片相向的物理边缘估算 XYZ。实测点阵按补点行在间隙中的相对位置，以三次平滑权重混合两端带符号的显示读数。虚拟点的横向轴沿当前行的列序，纵向轴沿指腹曲面朝指尖。两轴随手别、贴片朝向和曲面法线变化。模拟接触按点距和同号分量的较弱边缘值衰减。

手套视口按指根和指尖阵列的位置给左右手的网格面片分配手指编号。相机姿态固定时复用表面图和深度缓冲，拾取使用同一投影下的手指编号。聚焦时，选中手指单独绘制表面、测点和力箭头，其他手指保留为淡化的背景。指根亮度按顶点到圆弧边界的距离渐变，相邻三角形共用顶点权重。流畅渲染在拖动和取景动画期间降低表面图的分辨率，静止后按屏幕原生分辨率绘制。

## 配置和运行时定位

`RuntimeDiscovery::applicationRoot()` 从 EXE 目录向上查找主工程文件或 `DCTS_APP.json`。安装包在 EXE 目录提供 SDK 及运行依赖，产品声明编入程序资源。

客户版安装和桌面构建共用 `%LOCALAPPDATA%/DepthCameraAndTactileSensorCustomer/config`，注册设备和偏好保存在该目录。

正常开发版可用 `RV_DEPTHPRO2_ROOT` 指定本地研究运行包。SDK 动态库位于 EXE 目录，SDK 的解码器和许可位于 `cxwl-depth-sdk/`。

`main.cpp` 将设备库定向到 `config/devices.json`，正常版安装包的 `config/` 位于 `%LOCALAPPDATA%/DepthCameraAndTactileSensor/`，正常开发版位于项目根目录。INI 偏好位于 `config/preferences/DepthCameraAndTactileSensor/`。首次启动从资源内的 `first-run-settings.ini` 补齐可移植默认值，后续沿用用户配置。旧注册表及旧 INI 的兼容导入使用 `--import-settings`。SDK 将设备服务登记凭据保存在 Windows 凭据管理器。复制设备 JSON 后，换电脑应重新通过 USB 登记。正常版保存的推理方向按相机 USB 序列号迁移。

## 构建和验证

构建环境为 VS 2022 v143、Windows SDK 10.0.22621.0、Qt 6.11.1 MSVC x64 和 QtMsBuild。根目录构建入口：

```powershell
./tools/build_desktop.ps1 -Configuration Release -QtRoot E:/Qt/6.11.1/msvc2022_64
./tools/build_desktop.ps1 -Configuration Debug -QtRoot E:/Qt/6.11.1/msvc2022_64
```

默认同时重建 RV worker，校验其依赖闭包，并部署 Qt Widgets、视频插件和 SDK 运行文件。保持 `NativeWorkersBuild=true`；主机应用构建通过不能替代 worker、模型清单和运行时依赖的验证。

离线入口 `tools/run_offline_tests.py` 覆盖 UI、调参、触觉、渲染、融合恢复及 USB 登记。模型专项核对 480×640 输入和输出、F6 网格、0°／180°、B 策略和配对范围。测试命令见 [测试与源码统计](TESTING.md)。

测试报告放入新的 `x64/validation/` 子目录。GPU 合成推理属于离线验证。实机专项按照 [测试文档](TESTING.md#实机专项) 选择程序参数并核对登记设备。

模型保护实验曾遇到沙箱内 QtMsBuild 注册表访问被拒和 VS PDB 服务错误，使用正常工具链权限后构建通过。此类错误应先按工具链访问问题核对，不据此修改模型、标定或传感器参数。

## 运行和客户环境

成像和磁触觉模块使用原生 C++/Qt、TensorRT 与原生 RV 控制。正常版手套运行时加载本地 CXWL Glove DLL。Python 仅用于开发脚本和可选的旧 UDP 发送器，部分验证需要 NumPy。

运行包需要 Qt DLL 和插件、CXWL Depth Camera SDK 和 FFmpeg、工程控制 worker 及模型运行时，以及匹配 v143 构建的 x64 VC++ 运行库。主机 FP16 模型需要兼容的 NVIDIA RTX GPU 和驱动。本地模型包携带 TensorRT 与所需的 CUDA 用户态运行库。板端需要配套原生采集服务和受信任档案。串口设备需要对应硬件驱动，配置目录需要可写。

安装包提供板端采集与显示，本地研究模型通过独立运行包启用。历史模型保护和构建入口见 [模型保护与安装包约定](MODEL_PROTECTION.md)。


2026-11-09 移除 LiteSR 板端推理的范围见 [退役板端 LiteSR 推理](HOST_ASSIST_ONLY.md)。
