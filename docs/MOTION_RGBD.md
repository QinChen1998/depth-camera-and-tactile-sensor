# 触想工作台 SDK 3.3.0 与 IMU、RGB、ToF 开发交接

正常版提供实时姿态与空间测量、三流录制、文件回放、离线分析和[视觉惯性 SLAM](SLAM_OFFLINE.md)。下文保留原机与 2026-12-26 的离线结果。模拟、EuRoC 和实际设备验证的适用范围不同。静置可以检查收流、零偏、时间连续性和静态漂移，不能替代两姿态标定、带真值的运动轨迹或空间精度测试。

- 交接分支为 `backup/motion-sdk-3.2.0-20261226`，工作台开发基线为 `f8707d46e8b2930940de6e80dc8c95eabb5313e5`。本轮以测试过的工作树为准，未合并交接时远端 `main` 的 `6e7db7c114591c3c1e3c917393f9add49cc88731`。
- 此分支保存源码、工程、测试、中文翻译、SDK 公开参考标定和本文。未发布安装包。SDK 运行库、模型、原机配置、录像、测试图片和本机验证输出均单独保留。
- 正常版新增操作入口。客户版只同步深度 SDK 并保留已有产品入口。双距离 Benefit 预览占用独立相机会话，需要先切回单相机成像方案。

## SDK 3.3.0 实机静置验证

2026-12-27 在 Windows x64 正常版上使用一台已登记的 IMU 相机。六档都验证了 RGB、ToF 与 IMU 同时到达，另测切回首档、重连、关闭和重新启用 IMU、停采及关闭会话。静置时能获取芯片六轴读数。工作台拒绝将同一姿态用作两次安装标定，未写入虚假外参。点云的未标定调平保护和叠加测量的冻结、选点、恢复均通过。

- 三段约 30 秒的 JPEG 和两段约 2 秒的 RGB8 完成了帧号、时间、索引、载荷和回放检查。五次选点都用原生 XYZ 复算，与界面按毫米取整后的值一致。没有标准尺，尚不能报告绝对测距误差。
- 原算法在三段静置录像中测得的 RGB-D 位移 P95 分别为 6.07、2.14、51.36 mm。改进小位移估计后，对同一批原始数据复算为 0.76、0.60、3.59 mm，定位帧分别为 898/898、898/898、888/889。每段以首个有效位姿为原点。第三段首帧没有配对深度，仍保留失跟标记。以上数值描述固定场景的重复性，未用外部真值验证移动精度。
- 主录制有 898 帧 RGB、450 帧原生 48×32 ToF 和 51,456 个有效 IMU 样本。没有 IMU 安装旋转，另外两个含深度的方案沿用 RGB-D，纯 RGB + IMU 未建立米制轨迹。时差复核未应用修正。最后一段 JPEG 虽然没有无效时间，但有一个计数间隔偏差超出静置噪声分析的限制，未采用这段估算噪声。
- 20 分钟完整复测收到 2,054,208 个样本，序号缺失和姿态重置均为 0。35 个样本的芯片计数未通过邻点校验，整段原始时间连续性未通过。另有一次在 456.75 秒触发三路连续性保护，单独保留失败记录。相机已在测试后停流。
- 分析页的 450 组配对完成防抖、空间分割、扫描、深度补全、手与物体检测。手、物体和 AprilTag 在这段实录中均没有阳性结果。几何抓取候选不能视为识别正确或抓取成功。手套触觉接触仍需同步实拍。
- 实测数据、临时配置、异常复现、两次完整长测和一次中断留在本机 `x64/validation/imu-330-1227/`。查看 `REPORT.md` 时区分收到样本、具备有效时间、姿态持续可用和相机坐标已经标定四项条件。

## 实现范围和缺口

| 阶段 | 已完成的内容 | 剩余工作 |
| --- | --- | --- |
| 1 · 接入与姿态 | Windows x64 SDK 3.3.0 IMU / ABI v3，按设备和档位探测 IMU 能力、停采配置、订阅、异常状态提示与无 IMU 时继续使用 RGB / ToF。六轴原始量及 SI 数据、静置估零偏、四元数姿态、三维相机、电子水平仪、两姿态轴向标定和相对航向。 | 量程、采样率、时间有效性和静态漂移已有单机记录。待核对安装方向、旧服务兼容性和长时间运动恢复。六轴偏航会漂移，无法提供绝对航向。 |
| 2 · 空间测量与三路记录 | 正常版点云和网格可按重力方向自动调平，仅改变显示，保留原始米制测点。支持 RGB 叠加、冻结选点、两点距离、相对平面高度与法线。RGB、ToF、IMU 独立写入，支持模拟、文件回放、暂停、定位和按 ToF 帧步进。 | 以真实标靶验证投影、安装变换、水平面和已知尺寸。高码率短片、切档、主动重连和回放已有单机记录。仍需实测拔线恢复和持续写盘。当前没有曝光级硬同步保证。 |
| 3 · 手、物体和触觉 | 离线试验支持手掌与 21 关键点、YOLOX 物体检测和短时跟踪、AprilTag 36h11 位姿、凸起分割、基于有效测点的抓取候选。可关联已有手套 TGLV 录制，调节相对时间偏移与双指接触阈值。 | 需要同步采集的真手、目标、接触与遮挡样本，核对手眼坐标和手套延迟。接触值为传感器计数，抓取点仅供观察。尚无在线融合、稳定长期跟踪或机器人控制。 |
| 4 · 标定、防抖、定位与扫描 | 保留离线分析页的防抖、首尾约束、扫描和深度补全。独立的[视觉惯性 SLAM](SLAM_OFFLINE.md) 页提供四种轨迹、原生深度与估计地标分离、多个回环和中断后重定位。配套脚本支持棋盘格旋转、平移、时差、逐行读出及静置噪声检查。 | 尚待实物多轴标定、独立轨迹真值、曝光时延、低纹理和多路径验收。当前为离线实验，紧耦合实时 VIO、跨录制地图复用和稠密重建仍未完成。 |

## 换机准备

1. 使用[官方 v3.3.0 Release](https://github.com/QinChen1998/Cxwl-Depth-Camera-SDK/releases/tag/v3.3.0) 的 `CXWL-Depth-SDK-3.3.0-IMU-Windows-x64.zip` 和配套 `.sha256`。先核对压缩包，解压后将 `DCTS_DEPTH_SDK_DIR` 指向包含 `sdk-manifest.json` 的文件夹。
2. 工程从 `tools/depth_sdk.psd1` 读取固定清单，首次构建把所需文件校验并复制到 `x64/sdk-dependencies/CXWL-Depth-SDK-3.3.0-IMU-Windows-x64`。旧的 `CxwlDepthSdkRoot` 覆盖项须取消或指向同一版本。版本、文件摘要和来源见 [SDK 同步记录](../SDK_SYNC_CHECKLIST.md)。
3. 已登记设备使用保存的身份。更换服务实例时，先备份原记录并核实同一台实体设备，保留其他参数。SDK 的 ToF 方向记录按设备身份绑定。方向未知时先查看原始数据。确认硬件和参考外参适用后才能进行 RGB 投影。IMU 的两姿态标定单独保存。
4. 使用 VS 2022 v143、Windows SDK 10.0.22621.0、Qt 6.11.1 MSVC x64、QtMsBuild。正常版还需 CXWL Glove SDK 2.1.0，默认读取同级 `../CXWL-Glove-SDK`，也可指定 `DCTS_GLOVE_SDK_DIR`。详见 [开发说明](../README.md#开发)。

在项目根目录用 PowerShell 运行，示例中的 Qt 路径按新机器实际位置调整。

```powershell
$qt = 'D:/Qt/6.11.1/msvc2022_64'
$env:RV_TEST_OFFLINE_ONLY = '1'
./tools/build_desktop.ps1 -Configuration Release -QtRoot $qt
./START_MOTION_OFFLINE.cmd
```

独立脚本进入模拟模式，不创建相机、手套或串口会话。可切到录制页选择新目录，录制一段后停止，再把该目录的 `session.json` 拖到脚本上回放。在正常版主窗口，入口为「视图 → IMU 姿态与水平仪」和「文件 → RGB、ToF 与 IMU 三路录制」。点云窗口可单独勾选「自动调平」。

### 姿态模型

正常版「姿态与水平仪」的共享成像窗口、离线模拟和录制回放共用 [MotionInstrument](../sensors/motion/MotionInstrument.cpp) 和 [MotionCameraBody](../sensors/motion/MotionCameraBody.cpp)。[Component_motion.qrc](../Component_motion.qrc) 仅在正常版编入四份二进制 PLY，运行时无需查找 CAD 原件。客户版保留原有功能范围。

源文件 `MicroRGBD模块.STEP` 的 SHA-256 为 `5b6c38f06cccb3ffbf11880d9fbd472d9616de0cf1d9772a312dfa9aca4d1ae2`。按 STEP 装配变换保留外壳、前盖和两块独立光窗，保留侧面接口和安装孔。64 个曲面离散为 2,784 个三角面，装配包围盒约 28.559 × 20 × 15 mm。网格以米存储，统一减去装配包围盒中心，保留零件间的偏移。更新模型时须统一转换全部零件，避免单独居中。

显示采用相机光学坐标，前盖朝 +Z，侧面接口朝 +X，+Y 向下。光窗着色和反光是显示效果。姿态四元数同时驱动壳体和局部坐标轴，背景参考网格固定。此显示约定不改变 IMU 安装标定、重力解算、RGB / ToF 投影或保存的测点。物理安装方向尚待实机核对。

### 静置初始化与时钟

静置至少 0.32 秒后估算零偏。初始判定同时核对芯片各轴的角速度均值、三轴向量长度、加速度和角速度波动。LSM6DS3TR-C 数据手册表 3 给出的典型零速偏置为每轴 ±3°/s。程序把该值用作启动筛选，并再限制合成角速度均值小于 0.070 rad/s。估算完成后，更新零偏要求残余角速度均值小于 0.010 rad/s。恒定慢转与零偏可能混淆，启动时请保持静止。阈值是本机算法参数，不能用作传感器合格判据。

SDK 标记时间无效时，录制保留原样本及标志。已静止的姿态解算器遇到单个 `CXWL_IMU_TICK_REJECTED` 时，保留上一有效时刻的姿态，等待下一有效样本。期间不使用被拒样本积分，也不写入伪造的时间或姿态种子。仅当序号连续、静置条件仍满足、两端板端时间差在 1.0 至 1.3 ms 之间且芯片计数差为 44 至 52 时，才按两个有效时间继续。该范围适用于当前约 1.72 kHz 的 SDK IMU 档位。连续拒绝、运动时拒绝、饱和、重置、换代及缺包会使原解算失效。文件分析仍按无效时间切段。未完成两姿态标定时，仪表保留芯片读数，关闭相机角度、相对航向置零和重力调平。

### 数据和分析

- 一次录制包含 `session.json`、`frames.jsonl`、`rgb.bin`、`tof.bin`、`imu.bin`。请整体移动目录。RGB 可选 JPEG 或无损 RGB8，ToF 保留径向距离、SNR、掩码和原生 XYZ，IMU 保留原始值、SI 值、时间和状态。检查会话完整性和缺帧记录后再用于分析。
- JPEG 质量保持 95。遇到写入积压时最多并行编码三张，三路载荷及索引仍由同一个线程按采集到达顺序写入。无损 RGB8 保留原通道顺序。队列仍限制在 192 MiB 和 1024 个包以内。请同时核对文件状态、各路序号缺口和 `imu_invalid_times`。完整写入并不保证每个时间戳均可用于积分。
- RGB 解码到达时间、ToF 设备时间、IMU 设备时间要分开理解。RGB 与 ToF 最近到达配对允许最多 120 ms 偏差，姿态查询容差为 50 ms。回放和算法界面的配对结果不能用来证明曝光同步。
- 打开三路录制后，可在分析页运行几何分析或打开对应的 `analysis.json`。离线工具本轮使用 Python 3.8、NumPy 1.24.4、OpenCV 5.0.0。标记位姿需要 `cv2.aruco`。可用 `DCTS_MOTION_PYTHON` 指定解释器路径。
- 手与物体识别按需使用 [掌心检测](https://huggingface.co/opencv/palm_detection_mediapipe)、[手部关键点](https://huggingface.co/opencv/handpose_estimation_mediapipe) 和 [YOLOX](https://huggingface.co/opencv/object_detection_yolox)。已备好的模型可从原机 `x64/sdk-dependencies/motion-lab/` 单独迁移。需要联网获取时运行 `python -B tools/motion_lab/models.py prepare`，随后用 `python -B tools/motion_lab/models.py verify` 核对。基础界面与几何演示无需这些模型。
- 命令行示例为 `python -B tools/motion_lab/run.py "<录制目录>" --output "<分析父目录>"`。按需增加 `--hands --objects`，标记黑边实测为 45 mm 时才使用 `--tag-mm 45`。结果目录含分析索引、逐帧结果、轨迹 CSV、防抖对照图、PLY 地图及补全深度和掩码。掩码 0 表示未知，1 为插值，2 为原生测量。扫描只使用原生测点。

### 录制中断与回放检查

回放按照文件的相对时间判断数据是否过期。暂停会冻结该时间，拖到没有新包的区间也会重新判断。IMU 中断达到 250 ms 后清空姿态和调平历史，保留会话内的异常统计，待恢复静止后重新估计姿态。任意一路图像中断达到 500 ms 后不再视为新鲜。录制中发生单路超时、采集被替换或设备报告故障时，已入队数据写完后标记为 `incomplete`，拒绝回放和分析。正常停止仍按实际缺帧情况保存为 `complete` 或 `gaps`。

新录制的 `frames.jsonl` 首行带有会话、采集代次、档位、模拟标记与起始时间。`session.json` 中的 `index_sha256` 校验录制索引，`analysis.json` 中的同名字段校验分析索引。加载结果时还核对当前回放已读取的会话头摘要，防止串用同路径下后来替换的录制。摘要只覆盖相应索引和会话头。独立的图像、点云等载荷仍按各自格式检查。旧版 schema 1 录制若完全没有新绑定字段，仍可通过结构、时序、计数和缺帧校验后打开。

## 原机证据

以下为原机运行结果。完整报告位于原机 `x64/validation/motion_320_20261226/`，未随 Git 推送。离线测试明确禁用硬件。

| 验证 | 结果 | 报告相对路径 |
| --- | --- | --- |
| SDK C ABI | 55 个预期导出匹配，7 项 ABI 测试通过 | `sdk-exports.log`、`abi-cabi/` |
| 正常版 Release | 8 组均通过，合计 1,855 项断言，含已有模块的回归 | `lab-release-1/summary.json` |
| 客户版 Release | 仅 UI 冒烟、USB 登记 2 组，51 + 6 项通过 | `customer-release-1/summary.json` |
| 模拟姿态 | 约 16 秒，峰值姿态误差 0.3124° | `lab-release-1/motion-metrics.json` |
| 离线分析 | 31 项通过，覆盖合成轨迹、遮挡、标记、公开图片识别及补全支持区域 | `lab-check02.json` |

16 秒示例录制含 480 张 RGB、240 帧 ToF、27,528 个 IMU 样本。分析得到 240 组配对。合成轨迹施加单次首尾约束后，位置误差 P95 约 1.56 mm，旋转误差 P95 约 0.040°。附加 67 ms 偏移的测试恢复了 67 ms。真实设备仍需重新评估所有指标。

若能访问原机，示例文件夹位于上述报告目录下的 `ui-test01/RGB-ToF-IMU_20261226_161149_524_ddeef873` 和 `analysis02/MotionLab_20261226_163117_3a1e905c`。复制时保留两个目录内的文件。没有这些文件时仍可运行内置模拟并重新录制。

在新机器复查，按 [测试说明](TESTING.md) 使用统一运行器。可选环境变量 `CXWL_MOTION_RECORDING_DIR` 和 `CXWL_MOTION_REVIEW_DIR` 需同时指向匹配的录制目录和分析目录，才能重跑本轮额外的回放及四种分析视图检查。未指定时断言数量会不同。

```powershell
$env:RV_TEST_OFFLINE_ONLY = '1'
$out = Join-Path $PWD ('x64/validation/motion-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
python -B tools/run_offline_tests.py --configuration Release --qt-root $qt --local-runtime --output "$out/Release"
```

完整 16 秒合成示例可另用 `python -B tools/motion_lab/check_demo.py "<录制目录>" "<分析目录>" --output "<新报告.json>"` 验证。要重现 31 项检查需再传 `--fixtures "<图片目录>"`，包含 `right_hands.jpg`、`thumb_up.jpg`、`cats_and_dogs.jpg`，并已准备上述模型。手套接触判定另由 C++ 测试覆盖。

## 换机离线复测（2026-12-26）

在交接分支 `ebd991af` 基础上补测长缺口、录制异常中止、索引损坏和会话身份，修正回放、录制及读取器行为。换机后使用同一 SDK 提交的[离线重建副本](../SDK_SYNC_CHECKLIST.md#换机后的离线复测)，分析环境为 Python 3.12.14、NumPy 2.3.5、OpenCV 5.0.0。结果保存在本机 `x64/validation/motion-1226-offline/`，以 `verification.json` 中列出的最终报告为准。目录内另保留修复前的失败复现和过程记录。

| 构建 | 离线专项 | 断言 | 最终报告 |
| --- | --- | --- | --- |
| 正常版 Release | 8 / 8 | 1,891 | `final-Normal-Release/summary.json` |
| 正常版 Debug | 8 / 8 | 1,891 | `complete-Normal-Debug/summary.json` |
| 客户版 Release | 8 / 8 | 1,257 | `final-Customer-Release/summary.json` |
| 客户版 Debug | 8 / 8 | 1,257 | `complete-Customer-Debug/summary.json` |

正常版 Release 生成约 16 秒合成录制。以默认间隔和逐帧两种方式运行 `--hands --objects`，分别检测 80、240 组配对，两次均通过 31 项检查，含三张公开样图和合成深度支持区域的 7 项识别验证。两次各有一个未确认的物体候选，均未进入确认结果。合成轨迹的首尾约束后位置误差 P95 为 1.56 mm，旋转误差 P95 为 0.040°。另有 66 项 Python 测试、模拟 UDP 回归与三条主机推理路径通过。客户版不开放 IMU 菜单和调平操作。

上述 12 月 26 日离线回归未连接真实设备。实机静置验证单独记录，安装包与合并到 `main` 后的兼容性仍待验证。

## 后续工作

1. **更新依赖后复测。** 按[测试说明](TESTING.md)核对实际加载的 DLL、两种版本的入口和文件回放。原分支与上游其他功能的合并另行处理。
2. **补齐需要移动的实机验证。** 换机、更新服务或更新 SDK 后重测六档、量程、时间戳、丢样和重连。另测旧服务降级。静置后依次采集机身正立镜头水平、镜头朝上两姿态。用已知倾角核对滚转、俯仰、相对偏航和调平方向。
3. **校正空间和时序。** 固定平面与已知尺寸目标，检查 RGB 投影、测量误差和调平前后原生数据不变。录制静止、多轴运动、遮挡、长时间写盘及断开重连，逐路检查时间、有效率、缺口、配对偏差和回放一致性。
4. **再推进实验功能。** 用同步手套和相机记录评估接触时差与抓取候选。用真实标定目标和独立参考轨迹评估标定、防抖、里程计、回环与补全，确认误差和失败模式后再决定实时化范围。

| 继续开发的入口 | 文件 |
| --- | --- |
| 设备能力、订阅、帧身份 | [DepthSdkClient.cpp](../sensors/DepthSdkClient.cpp)、[MotionStartup.h](../sensors/motion/MotionStartup.h) |
| 姿态、会话、录制与离线模拟 | [sensors/motion](../sensors/motion/)，重点看 `MotionData`、`MotionSession`、`MotionRecording`、`MotionPlayer` |
| 窗口和调平 | [MotionWindow.cpp](../sensors/motion/MotionWindow.cpp)、[RvPointCloudWidget.cpp](../sensors/RvPointCloudWidget.cpp) |
| 分析与手套关联 | [tools/motion_lab](../tools/motion_lab/)、[MotionReview.cpp](../sensors/motion/MotionReview.cpp)、[只读时间线](../sensors/shared/ContactTimeline.h)、[手套录制读取](../sensors/modules/GloveContact.cpp) |
| 回归检查 | [MotionTests.cpp](../tests/MotionTests.cpp)、[TactileGloveRecordingTests.cpp](../tests/TactileGloveRecordingTests.cpp)、[check_demo.py](../tools/motion_lab/check_demo.py) |
