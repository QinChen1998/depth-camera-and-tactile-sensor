# Fusion640 六档深度图与 UniDepth U+、H

正常版还提供 [DEPTHOR 竖幅实验与离线对照](DEPTHOR.md)，沿用 16×16 的标定投影，可选 Large 的 PyTorch 基准、Large 和 Small 的 TensorRT FP32 版及各自的边界约束试验项。

在正常版打开「深度图 → 成像方案」，选择 **Fusion640 Medium · 0.05–1 m** 开始观察近处物体。需要更远的背景时改选 **0.05–3 m**。先确认本地运行包存在并且相机为已登记、SDK 能报告 90° ToF 装配的兼容设备。客户版沿用原有两个 48×32 选项。

| 实际选项 | 近距 0.05–1 m | 扩展 0.05–3 m | 本地引擎 |
|---|---|---|---|
| Small | `host_fusion640_s_1m` | `host_fusion640_s_3m` | S.engine |
| Medium | `host_fusion640_m_1m` | `host_fusion640_m_3m` | M.engine |
| Large | `host_fusion640_l_1m` | `host_fusion640_l_3m` | L.engine |
| 传感器普通档 | 48×32，SDK 1，mode24，传感器 11 | 16×16，SDK 5，mode32，传感器 5 | 第二档切换真实采集模式 |
| 局部邻域半径 | 34 px | 76 px | 两档均输出宽 480、高 640 |

三个尺寸各用一份双量程权重。改变上限会改变传感器模式、输入几何和有效深度区间。量程表示输出策略，实测可用范围还取决于光照、表面、距离和测点覆盖。超量程、无邻域支持和非有限深度写 0。黑色区域请结合「显示 ToF 测点」、有效比例和固定色标判断，动态直方图均衡的颜色不能跨帧直接比距离。

## UniDepth U+ 与 H 的三档对照

正常版「深度图 → 成像方案」中的 Fusion640 Large 扩展档、UniDepth U+ 和 H 可直接对比，均为 16×16 普通 ToF、0.05–3 m、宽 480 × 高 640。保留现有选项及默认选择。建议保持「本机对齐」开启，在同一位置查看「ToF / RGB 对照」和「显示 ToF 测点」。查看较远背景时，把固定色标范围设为 0.05–3 m，再点「应用」。若上限为 1.4 m，超出部分会饱和或留黑。改色标不改变米制深度。

| 菜单 | 内部标识 | 实际使用的引擎 |
|---|---|---|
| Fusion640 Large · 0.05–3 m | `host_fusion640_l_3m` | L |
| UniDepth U+ · 0.05–3 m | `host_uni16_uplus_3m` | Prior、Uplus |
| UniDepth H · 0.05–3 m | `host_uni16_h_3m` | Prior、L、H |

- U+ 对应 `extra01/ep13.pt`，H 对应 `h01/ep17.pt`。两者共用 UniDepthV2-Small 先验、16 通道几何、局部 10 邻点特征与 4×4 单元的浮点深度基准。H 额外读取同帧 Large 的有效米制结果。校正头只执行一次全局尺度估计和一次学习型校正，不再经过旧 G/B 路径。投影点全部缺失时输出全零。投影点稀少时可能使用尺度 1，详见 `assist_fusion.scale_status`。有有效点的帧允许在局部缺测处预测，需区分预测值和真实测点。
- 使用同一帧 SDK 原始 RGB 直接投影到两个网格。主输入和保存结果为 480×640 竖幅。单目输入为 672×504 的 RGB8 平面数据，从 640×480 先验输出取列区间 `[140,500)`，按像素中心双线性恢复至 480×640。其视野随本机窗口一起移动，宽视野边缘超出原图时复制边界。输入为 180° 时两个 RGB 输入与几何点一起旋转，H 在模型方向读取 Large，最后一次性还原输出。显示旋转独立。
- `assist_experiment` 和 `assist_output_grid` 标识复用的 Fusion640 配对及投影流程。以 `imaging_scheme`、`depth_method`、`assist_fusion.fusion_mode`、各分支摘要区分模型。新路径的 `assist_precision` 表示校正头 FP32。原始单目 ONNX 含半精度权重与 FP16/FP32 类型转换，单独记录为 `assist_fusion.prior_source_precision`。三种引擎均未启用 TF32。没有可用的 48×32 近距校正头。
- [构建 U+ 和 H](../tools/fusion640/build_uni16.py) 接受 dToF 研究根目录和一个新的输出目录。需要 `experiments/uni_local16_20261228`、`output/uni_local16_20261228/weights`、`check_triplet.npz` 和工作台原有的 `UniDepthRuntimeRgb672VgaFP16RTX/unidepthv2-small-rgb672-vga.onnx`。仅构建、验证需要研究环境。给 [build.ps1](../tools/fusion640/build.ps1) 增传 `-Uni16Engines <该目录>`，保留原 `-Engines` 三套计划和本机对齐文件。引擎摘要可能随构建变化，单独验证后再固定，勿直接覆盖已验收的引擎。旧运行包缺少新文件时，原六档仍可独立使用。
- 在下方离线或实机专项进程增设 `DCTS_FUSION_UNI16=1`，即可选择三档对照。离线专项覆盖两种视野和两个输入角度。实机顺序为 L3、U+、H、L3、普通原生。返回原生会切换传感器模式。保留输入后用 [独立复核](../tools/fusion640/verify_uni16.py) 执行 `--capture <回执目录> --research <dToF根目录> --engines <含L.onnx目录> --uni16 <含两张校正图目录> --output <新文件.json>`。实机验证只对已授权的同一空闲设备执行。

## 看画面和保存数据

- **ToF / RGB 对照** 显示生成当前深度图使用的同一张去畸变 RGB。原视频页保留完整的 2304×1296 视频，两者视野不同。灰显时请先等到有效配对。
- **显示 ToF 测点** 复用实际进入几何编码的投影。深度图是连续预测，只有这些测点来自传感器。单目预览和依赖单目诊断数据的录制在本方案下隐藏。
- **本机对齐** 仅在识别出相机专用的有效文件时显示。勾选后使用这台设备的测点补偿和共用 RGB 窗口。按方向键按钮移动一个像素，按住 Shift 移动五个像素。手动值按设备和 ToF 网格保存，S/M/L 共享。要查看纯参考投影，取消勾选并点「偏移归零」。对齐开关与手动值互相独立，不改变旧模型的偏移。
- 勾选「同时保存图片」并点击「保存深度图」。同一快照下有 `depth_*.f32`、深度预览 PNG、配对相机 PNG、`metadata_*.json`。深度按行排列，读取示例为 `np.fromfile(path, "<f4").reshape(640, 480)`，单位为米，含义为 RGB 相机 Z。不要从预览颜色反算距离。深度和配对 RGB 使用未加显示旋转的同一坐标。点云以该帧 `depth_K` 反投影。
- **同步配对** 只使用同一 SYN1 组的 RGB、ToF、XYZ 和质量数据。RGB 30 Hz 时跳过中间视频帧，深度约 15 Hz。使用方法见 [IMU 与 RGB-D](MOTION_RGBD.md)。IMU 数值未输入模型。**软件配对** 用 SDK 板端与主机时间估算，允许在 200 ms 总预算内使用最新合格测量，时钟不确定度至多 35 ms。**软件复用** 表示再次使用上一 ToF 测量。涉及运动边界时优先使用同步模式。
- 状态栏的毫秒数包括工作进程内几何编码、GPU 推理和重建。帧差符号为 ToF 时间减 RGB 时间。两者都不能直接当作从曝光到屏幕的延迟。跨量程切换会重新采集与同步，耗时长于同量程换模型。

## 几何和模型合同

1. [参考标定](../assets/camera/tof_to_rgb_sdk330.json) 的来源是 90° 装配的原生 SDK XYZ。与实时设备回执和资源摘要核对后，按 `P_rgb = R @ P_tof + t_m` 变换到 RGB 光学系。只使用同次 SDK 采集中的有效测点，SNR 至少为 6，XYZ 范数与径向测量相差小于 2 mm。参考数据标注的是 48×32。16×16 复用同装配的 XYZ 坐标系和外参，原生方向由 SDK 提供，仍需独立的物理精标定。
2. 原始 RGB 用 Brown 模型和 SDK 读出反射做一次反向采样。局部画布沿读出方向，参考主点为 `(239.5, 319.5)`，`fx = fy = 513.58024691358`。定义裁剪原点移动量 `w`，新的主点为 `c - w`。测点对应 `u = cx - wx - fx X/Z + dx`、`v = cy - wy + fy Y/Z + dy`，其中 `d` 为机身补偿和手动偏移之和。Z 缓冲保留近点。不要再旋转 90°、重复镜像、应用旧的 M 或直接插值 ToF 网格。
3. 输入为 NCHW `[1,3,640,480]` 的 RGB / 255 和 `[1,16,160,120]` 的几何特征 / 255。保留浮点基准和尺度。输出 `[1,4,320,240]` 按 2×2 子像素交错恢复，计算 `Z = base + scale * residual`，保留有符号残差。输入方向为 180° 时对 RGB 和测点一起旋转，输出按相反方向恢复。历史宽 640、高 320 的训练图使用相同卷积权重，本次按竖幅重新导出，未做拉伸或额外训练。
4. 参考与本机视野各有独立去畸变查找表摘要。可选的 `Fusion640Runtime/local_calibration/<camera_sha256>.json` 仅限本地。键由小写序列号、零字节、小写服务实例拼接后计算 SHA-256。匹配条件包括设备、网格、参考摘要、装配角及 FOV。当前可选窗口为 `(-88,24)`，新主点 `(327.5,295.5)`，每档测点补偿从文件单独读取。无匹配时使用 SDK 参考，未知装配拒绝推理。补偿是对二维偏移的估计，不能代替相机内外参标定。
5. 每次切换清理上一代结果。模型、量程、测点序号、同组时间、会话代次、配对来源和投影参数随帧核对。保存结果中检查 `imaging_scheme`、`depth_K`、`valid_z_m`、`fusion_alignment`、`fusion_window_xy_px`、`fusion_unit_offset_px`、`assist_tof_projection_offset_px`、`pairing_policy`、`tof_reused` 和引擎摘要。

## 开发目录与验证方法

当前版本供本地工程验证，使用 Windows x64、Qt 6.11.1、GeForce RTX 3080 Ti 和 TensorRT 10.16.1.11，Fusion640 与两套校正头使用 FP32 并关闭 TF32。普通使用直接运行仓库根目录的 `START_RELEASE.cmd`。无需 Python、训练目录、网络或板端模型。运行库在未纳入版本控制的 `Fusion640Runtime/`，也可用 `RV_FUSION640_ROOT` 指向隔离运行目录。不要把原始录制、设备配置、权重、明文引擎或该目录放入安装包。商用前另行复核训练数据、模型及运行库授权，参见 [依赖与许可](OPEN_SOURCE_LICENSES.md)。

- [导出脚本](../tools/fusion640/build_engines.py) 接受 dToF 研究工程根目录和一个不存在的输出目录。需要本地 `experiments/fusion640_20261227`、`output/fusion640_20261227` 的 checkpoint、模型清单和原始 ONNX，以及 PyTorch、OpenCV、ONNX、ORT、对应 TensorRT Python 依赖。原始投影算例只用于回归。引擎重新构建后可能产生不同摘要，应先核对模型来源与数值一致性，再更新 [引擎合同](../sensors/Fusion640.h)。
- [工作进程构建](../tools/fusion640/build.ps1) 需要参数 `-Engines`、`-TensorRtSdk`、`-TensorRtLibraries`、`-CudaRoot`、`-CudaCrtInclude`。它检查引擎身份并组装 Qt Core、CUDA Runtime、TensorRT、三个计划及 `DctsFusion640Worker.exe`。再用 `tools/build_desktop.ps1 -Edition Normal -Configuration Release` 构建桌面端。缺包时选项禁用，加载错误会提示，禁止把其他后端或原生回退结果记成 Fusion640。
- [离线专项](../tests/Fusion640Validation.cpp) 在新进程设置 `RV_TEST_OFFLINE_ONLY=1`，运行 `触想工作台.exe --fusion640-path-test <新目录>/report.json`。覆盖启动恢复、两种窗口与输入角度、空帧、错位和无效装配。设置 `DCTS_FUSION_SAVE_FIXTURES=1` 可保存显式标为合成的输入与输出。留存文件只写到新验证目录。
- 实机专项 `--fusion640-live-validation <新目录>/report.json` 仅用于已授权、空闲且已有 SDK 登记的单台设备。遵守 [实机专项](TESTING.md#实机专项) 的使能、序列号和切档授权规则，在隔离配置副本中运行。可选 `DCTS_FUSION_SYNC_HZ` 为 0、15 或 30，`DCTS_FUSION_FRAMES` 为每段 24–600 帧。显式设置 `DCTS_FUSION_SAVE_FRAMES=1` 会在本地保存原始 RGB、原生测量和深度证据，并回读标准快照。测试依次运行 S1、M1、L1、L3、M3、S3、S1，再回到普通原生档并停采。请核对停止、应用退出、原设置和设备连接状态。实拍材料仅在本机保留。
- [独立复核](../tools/fusion640/verify_capture.py) 的用法为 `python -B tools/fusion640/verify_capture.py --capture <含report.json的目录> --engines <竖幅ONNX目录> --output <新文件.json>`。使用留存帧时，按 SDK 原始 XYZ、径向距离、SNR、原图和标定独立重算，核对朝向、查找表、相机 Z、几何编码和 ORT FP32 结果。这些检查只衡量接入与数值一致性。物理精度需另用带真值的数据验证。
