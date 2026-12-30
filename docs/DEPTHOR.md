# DEPTHOR 竖幅实验

正常版的「深度图 → 成像方案」提供以下七项实验配置，量程均为 0.05–3 m。保留原来的默认选项与 PyTorch 标识。客户版不提供 DEPTHOR。

| 菜单中的 DEPTHOR 选项 | 内部标识 | 推理和输出 |
|---|---|---|
| Large · PyTorch | `host_depthor_16_3m` | ZJU Large 的原始接入，作为回归基准 |
| Large · TensorRT | `host_depthor_l_trt_16_3m` | 同一权重的原生 FP32 推理 |
| Small · TensorRT | `host_depthor_s_trt_16_3m` | ZJU Small 的独立权重，优先降低时延 |
| Large · TensorRT · 边界约束（试验） | `host_depthor_l_edge_16_3m` | Large 加本地约束 |
| Small · TensorRT · 边界约束（试验） | `host_depthor_s_edge_16_3m` | Small 加本地约束 |
| Large · TensorRT · 近物增强（试验） | `host_depthor_l_near_16_3m` | 推荐先试。近物微调、边界修正和近物保护 |
| Small · TensorRT · 近物增强（试验） | `host_depthor_s_near_16_3m` | 含极弱权重保护。窄缝处有偏远和空洞风险 |

要保留原始画面，先用 Large · TensorRT 和 PyTorch 对照。近物遮挡背景时，比较同一尺寸开关边界约束前后的轮廓、窄缝和远处固定物体的米制深度。试验项单独开放，不自动启用。

**刷机期间只查看离线 HTML 或运行下文限定的文件回放。** 常规启动可能连接已登记设备。文件回放入口在创建主窗口、会话、设备管理器之前返回，使用独立推理进程，无须相机。缺少运行环境时不切换推理后端。

## 同步与近距排查

正常版可在「视图 → IMU 姿态与水平仪…」勾选「下次启动成像时启用 IMU」，选择「三路同步 · RGB 15 Hz」。停止再启动成像，核对当前状态显示「同步配对」。该设置影响支持同步的采集会话。要返回独立流，在同一位置更改并重新启动成像。参见 [IMU 与 RGB-D](MOTION_RGBD.md)。

- 同步配对只处理通过质量检查的 SDK SYN1 同组信号。ToF 约 15 Hz，每组至多发布一帧新深度。选择较高的 RGB 预览速率也不会增加新的 ToF 组。IMU 数据不输入 DEPTHOR。
- 独立流由 RGB 触发软件配对，允许重复使用仍在时间预算内的 ToF。「软件配对」使用估算时间，SYN1 使用设备时钟。帧差为 ToF 时间减 RGB 时间，无法用它推算逐像素曝光差或显示延迟。
- 正常版辅助推理允许 SDK 已交付帧的 ToF 告警位 `0x08`、`0x10`、`0x20` 及其任意组合。可通过的值为 `0x00`、`0x08`、`0x10`、`0x18`、`0x20`、`0x28`、`0x30`、`0x38`。告警原值写入帧元数据和录制。SYN1 的 `sync.warning` 必须与 `tof_warning_flags` 一致。其他位、无效数据、错组和过期帧仍受原有检查。独立流还受 SDK 自身接收规则限制。
- 这七档均使用普通 16×16。高精度 16×16 对应 SDK 模式 6、候选模式 33。模型名称中的「边界约束」「近物增强」都不改变测距档。
- 辅助深度过期表示在有效时限内未得到更新。计时会扣除 RGB 和 ToF 中较老一路已有的帧龄。正常实时预算为 1 秒。提示根据最近的到帧情况区分同步组中断、缺 RGB、缺 ToF、未放行的 ToF 告警、配对和推理结果中断。单看过期提示无法确定物体是否太近。

## 录制移动和近距场景

1. 在「深度图」选择任一 DEPTHOR 方案，等到深度开始更新，点「录制 RGB + 深度（10 秒）」，选有至少 1 GiB 可用空间的目录。同步 15 Hz 满帧录制约 325 MB 原始数据，另有索引和预览。
2. 建议先静止 2 秒，再让目标横移、靠近和退回。出现过期时保持采集，让录像保留空档与恢复过程。可以再点一次手动停止。换相机、切换采集会话或更改投影偏移会结束该段录制。
3. 等保存结束，点「打开录制目录」。整个 `DEPTHOR_…` 子目录用于复查，含实际场景和设备元数据，请保留在受控位置。

| 文件 | 内容 |
|---|---|
| `preview.mp4` | H.264 视频。左为 480×640 校正 RGB，右为同帧相机 Z，固定色标 0.05–3 m。保留校正坐标方向，不跟随界面旋转。底部含帧号、配对方式、帧差和投影点数。超过 150 ms 没有新结果的部分以空画面标记。系统编码器不可用时仍保留成功写入的逐帧数据。 |
| `frames.bin` 和 `frames.jsonl` | 已发布深度对应的无损 RGB、原生 ToF、XYZ、投影点、浮点深度、元数据、发布时间和逐帧 SHA-256。未配对的原视频帧不在其中。若需三路原始流，请用「文件 → 实机录制 RGB、ToF 与 IMU…」。 |
| `recording.json` | 会话、停止原因、录制丢帧和事件。先检查 `complete`、`error`、`dropped_frames` 和 `events_lost`。 |

事件 `tof` 统计投影筛选前的正距离数、最小径向距离和小于 100 mm 的测区数，并记录告警及可用的同步拒收和主机丢帧计数。100 mm 只用于观察。结合 `expiry` 的各路帧龄、`depth_cleared` 和逐帧 `fusion_points`，可区分没有收到数据、回波减少与投影后测点减少。SDK 没有交付的组没有对应的原始数据。

在仓库根目录使用 [录制检查工具](../tools/depthor/inspect_recording.py)。`$clip` 为录制目录，`$frame` 为尚不存在的输出目录。只检查时省略 `--frame` 和 `--out`。抽帧从 0 计数，选择至少有一个有效投影点的帧，使用含 Pillow 的解释器。第二行用 [TensorRT 离线回放](../tools/depthor/replay_trt.ps1) 比较多种方案。

```powershell
& $python -I -B tools/depthor/inspect_recording.py $clip --frame 60 --out $frame
& .\tools\depthor\replay_trt.ps1 -Capture @($frame)
```

## 输入和结果

- 使用 16×16 普通测距，SDK 模式 5、候选模式 32、传感器模式 5。接入已有单距离质量筛选，保留原始网格、有效标志、SNR 和对应 SDK XYZ。未接多回波、直方图或 48×32 推理。
- 工作台按 SDK 采集几何，将 2304×1296 RGB 去畸变，按读出反射校正，输出宽 480、高 640。成对使用光学映射和偏移后的主点。设备绑定、FOV 等条件匹配才沿用本机对齐视窗，否则使用参考视窗。对齐记录仍由 `Fusion640Runtime/local_calibration` 管理。
- `Fusion640::project` 使用已包含 90° 安装关系的外参，将原生 XYZ 变换到相机坐标，按像素取最近 Z。跳过无效点、低 SNR、径向距离不符或越界的点。没有第二次旋转、反射或网格放大。模型输入的 0° 或 180° 方向同时作用于 RGB 和稀疏 Z，推理后做逆变换。界面显示旋转独立。
- DEPTHOR 的 RGB 输入为 FP32 NCHW，通道顺序 RGB，范围 0–1。稀疏 Z 以米传入，空缺为 0。内部单目分支的输入高、宽在 Large 上为 (630,490)，在 Small 上为 (322,252)。两者的特征变换尺寸为 (320,240)，逆变换尺寸为 (640,480)。模型将相对逆深度、相对深度和稀疏 Z 一同编码，融合 RGB 特征，预测带尺度的深度，再经 CSPN 细化。主模型和 Depth Anything V2 ViT-S 权重独立校验。严格加载权重，禁用 TF32，不量化。
- 外部 BpOps 扩展和所用 Python ABI 不一致。这里用 PyTorch unfold 加逐点加权求和完成 3、5、7 三种核尺寸的 CSPN 前向，零填充。单元测试与显式邻域累加对照，未验证与原 CUDA 扩展逐位等价。没有修改外部工程。
- 输出为小端 FP32 相机 Z，单位为米。保留 0.05–3 m 的值，其他位置写 0。非有限值报错。整帧没有测点时全部无效。网络可以在测点间和覆盖范围外预测。原版使用末次细化结果，不另做全局缩放、平滑或侧区填补。单测区的回波未进行显式前后景分类，窄缝或细线的清晰度不能证明距离正确。
- `assist_experiment=Fusion640` 标识共用配对与几何流程。DEPTHOR 结果用 `depth_source=depthor`、`depth_method`、`assist_host_model` 和两个权重指纹标识。`assist_backend` 区分 `pytorch-cuda-fp32` 和 `native-tensorrt-fp32`，后者还校验图与引擎指纹。

## 本地准备

使用已具备 CUDA 的 PyTorch 环境。验证组合为 Python 3.10、PyTorch 2.7.1+cu128、torchvision 0.22.1+cu128、timm 1.0.22、NumPy、OpenCV 和 Pillow。需要可访问的外部 DEPTHOR 源码及其 checkpoints 目录，具体文件名和指纹见 [worker.py](../tools/depthor/worker.py)。本机实验不包含模型分发授权或安装包。

在仓库根目录准备一次。下文 `$python` 指向解释器，`$source` 指向外部 DEPTHOR 根目录。附加依赖已在该环境中时省略 `--dependencies $packages`。

```powershell
& $python -I -B tools/depthor/worker.py --prepare $source --dependencies $packages
& $python -I -B tools/depthor/test_worker.py -v
```

预热成功后写入 Git 忽略的 `DepthorRuntime/runtime.json`，记录本机路径和脚本指纹。移动环境或更新脚本后再次准备。如指定 `--root`，给工作台设置一致的 `RV_DEPTHOR_ROOT`。无需改系统 Python 或复制外部权重。

### TensorRT FP32

本机的原生推理进程、依赖、四个引擎及校验清单位于 `DepthorRuntime/trt/`，设置 `RV_DEPTHOR_ROOT` 时从该目录下的 `trt/` 查找。现有引擎匹配 GeForce RTX 3080 Ti 和 TensorRT 10.16.1.11。运行 TensorRT 模式不启动 Python。构建、生成 HTML 和回归测试需要 Python。引擎和本机路径均不纳入源码或安装包。

[导出脚本](../tools/depthor/export_trt.py)严格加载 ZJU Large 与 Small。Small 使用与 Large 不同的源码和检查点，文件名末尾分别为 `_best.pt` 与 `_best.pt.pt`。导出器固定输入尺寸、预计算抗锯齿插值系数和位置编码，并用独热卷积提取邻域，经过 ONNX opset 17 与 TensorRT 原生算子导出。内含 Depth Anything V2，不需要再单独运行一次单目模型。禁用 TF32、FP16 和 INT8。

用至少四帧带 `host_depthor_16_3m` 输出的文件回放目录作 `$replay`。下列命令中的 `$trtDeps` 含与本机匹配的 Python 绑定和 `tensorrt_libs`，`$plans` 是本次的新目录。每个尺寸在独立进程导出，带 `--relative` 时增加相对逆深度输出。

```powershell
$env:RV_TEST_OFFLINE_ONLY = '1'
foreach ($size in 'L','S') {
    & $python -I -B tools/depthor/export_trt.py --size $size --trt-deps $trtDeps --replay $replay --out $plans
    if ($LASTEXITCODE) { throw 'DEPTHOR export failed' }
    & $python -I -B tools/depthor/export_trt.py --size $size --relative --trt-deps $trtDeps --replay $replay --out $plans
    if ($LASTEXITCODE) { throw 'DEPTHOR relative export failed' }
}
```

转换结果包括图、引擎和逐帧验证 JSON。检查与对应 PyTorch 输出的差值、有效掩码和相对逆深度。重新构建 TensorRT 可能选择不同算子实现，只有确认数值通过且与目标尺寸、输出协议一致后才能登记 [Fusion640.h](../sensors/Fusion640.h) 中的图和引擎 SHA-256。复查已有引擎时，给导出脚本追加 `--verify-existing <原始图与引擎目录>` 并用全新的输出目录。验证失败的文件不可装入运行目录。

[构建脚本](../tools/depthor/build_trt.ps1)编译独立的原生 worker，只把已校验的组件放入本机 DEPTHOR 目录。以下示例假定四份导出结果都在同一目录。若 LInv 和 SInv 分开导出，将后两个目录分别指向实际路径。

```powershell
& .\tools\depthor\build_trt.ps1 -Engines $plans -RelativeLarge $plans -RelativeSmall $plans -TensorRtSdk $sdkTrt -TensorRtLibraries "$trtDeps/tensorrt_libs" -CudaRoot $cuda -CudaCrtInclude $crt
& $python -I -B tools/depthor/test_trt.py -v
```

### 边界约束的作用范围

[DepthorEdge.h](../tools/depthor/DepthorEdge.h) 使用同一次前向得到的相对逆深度和最终 Z。以投影位置周围约 24×32 像素的稀疏采样估计混合程度，降低跨物体测区的权重。用较一致的测区拟合相对逆深度与测距的关系，在对数深度上做局部残差校正。该窗口只是近似，未标定每个测区的光学响应。输出仍可能在无测点区域预测，在细线、镜面、窄缝和整片测区都测到前景时可能出错。

该步骤在 CPU 执行，不更改原始测距，不把回波硬赋给中心像素。投影点少于 12 或一致测区少于 6 时跳过校正。帧元数据中 `assist_fusion.relative_applied`、`coherent_zones`、`affine_inliers` 区分实际是否校正、一致测区数与拟合内点数。

## 近物增强（试验）

优先比较 **Large · 近物增强** 和 **Large · 边界约束**，两者都使用 16×16 单回波、480×640 相机 Z 和同一份投影。普通 Large 仍是未经校正的基准。选择新项即启用完整组合，无需再叠加全局尺度调整。切换回原项即可恢复原推理。首次接入不改用户原先选择。

### 计算顺序与适用范围

1. 严格加载各自的 ZJU 基准检查点。按名称、形状、数据类型、有限性和散列复核第二轮近物微调的参数。更新文件只包含 `SpEncoder`、`decoder`、`depth_head` 和 `conv_out` 的新参数值，逐项替换。内部 Depth Anything V2 保持冻结。
2. 同一帧同时取米制 Z 与相对逆深度。模型输入若旋转 180°，推理后先将两份输出一起恢复到相机坐标，再用原始浮点投影点运行 [边界修正](../tools/depthor/DepthorEdge.h)。标定已有的 90° 安装关系只使用一次。
3. [近物保护](../tools/depthor/DepthorNear.h) 在 0.05–0.85 m 的近回波附近检查原始预测。只有原始深度与测距吻合且修正将近物明显推远时才减小修正。多个点的支持取最大值，随距离衰减。最终才筛选 0.05–3 m，缺测帧输出全无效。保护不改原始测点，也不缓存上一帧。
4. Small 另有一处数值保护。当某个局部传播核的非中心绝对权重和极小，分母使用 `max(权重和 + 1e-6, 3e-5)`，剩余权重留在中心。只有新 Small 使用此规则，PyTorch 参考和 TensorRT 导出同时启用，标识为 `depthor_zju_s_portrait_near_stable_v1`，元数据 `assist_kernel_min_mass` 为 0.00003。无保护的小型引擎在同一批回放中出现 42 mm 级局部偏差，未安装。
5. 原检查点和更新分别由 `assist_weights_sha256` 与 `assist_update_sha256` 标识。保存的 `assist_fusion.near_protection` 为 `depthor_near_v1`，`protected_pixels` 统计保护实际改变的像素数，发生在量程筛选之前。值为 0 可以表示当前没有需要回退的修正。

上一轮独立对照使用 NYUv2 实景背景、参考深度、模拟前景与模拟 16×16 测距。相较于 Large 原版加边界约束，Large 近物增强的缝内背景 MAE 从 233.4 降到 189.9 mm，前景内部从 39.2 降到 17.2 mm。205 个有足够缝内背景的场景里有 29 个退化。远处有效测点稀少或集中时，背景仍可能过近或过远。在其他设备的 8×8 实测数据上也有退化。以上数字不能代替 TMF8829 的实机验收，未推广到其他网格。

上位机接入另用 14 张叠加手形和模拟测距的室内开发图检查。其中 13 张在固定的缝隙小框内有足够的有效背景参考，合计 13,154 个像素。对照同尺寸的边界约束版，Large 的缝内低估超过 30 cm 的占比从 16.66% 降到 10.05%，偏远超过 30 cm 的占比从 0.81% 增至 4.71%。同时计入两个方向超过 30 cm 的误差和无效像素，Large 的失败率从 17.93% 降到 15.44%，Small 则从 13.16% 升到 25.90%。六种方法共同有效位置的缝内 MAE 在 Large 上从 165.2 增至 169.1 mm，在 Small 上从 152.7 增至 203.6 mm。这个小框和前文独立对照使用不同的图像与区域定义。请保留原版作对照，勿将试验档直接用于精密单点测量。

### 本地重新生成近物版

运行时两个近物档只使用 `DepthorRuntime/trt-near/` 里的原生 worker 和本机引擎。默认运行包 `trt/` 和原 PyTorch 清单不变。`RV_DEPTHOR_ROOT` 仍指定两者的共同父目录。目录、权重和引擎仅供本机研究。近物档不随客户版或安装包分发。

先完成上文的 PyTorch 准备。以下 `$updates` 指向 dToF 项目的本机实验输出 `output/depthor_occlusion_20261229`，`$near` 为新目录，其他依赖与原引擎相同。启动前核对 16×16 回放数据、原始 ZJU 权重和更新指纹。若重新生成的图或引擎指纹变化，独立复核精度后再登记，禁止覆盖旧引擎。

```powershell
$env:RV_TEST_OFFLINE_ONLY = '1'
& $python -I -B tools/depthor/export_trt.py --size L --relative --near-update "$updates/large01weights/L_near.pt" --trt-deps $trtDeps --replay $replay --out $near
if ($LASTEXITCODE) { throw 'Large near export failed' }
& $python -I -B tools/depthor/export_trt.py --size S --relative --near-update "$updates/small01weights/S_near.pt" --stabilize-small --cuda-filters --trt-deps $trtDeps --replay $replay --out $near
if ($LASTEXITCODE) { throw 'Small near export failed' }
& .\tools\depthor\build_trt.ps1 -Near -Engines $near -TensorRtSdk $sdkTrt -TensorRtLibraries "$trtDeps/tensorrt_libs" -CudaRoot $cuda -CudaCrtInclude $crt
& $python -I -B tools/depthor/test_trt.py -v
```

若两个规格分别导出，指定 `-Engines $largeDirectory -RelativeSmall $smallDirectory`。两份清单必须分别通过相同的 FP32 转换门限，并在程序实际保存的 `depth.f32` 上复核相对深度修正、近物保护和量程掩码。原始权重、图、引擎均留在本机。

## 离线回放和对照

正常版开发构建提供 `--depthor-offline-test`。刷机期间只用已存文件。可选以下两种输入。

- 完整 SDK 存档含 `frame.json`、`sdk.png`、`native.bin`、`xyz.f32`、`rgb.png`、`uvzi.bin`。回放核对原始几何与已存 RGB、投影点。
- 新版正常工作台在 DEPTHOR 下勾选「同时保存图片」时，保存同帧校正 RGB、深度图、浮点 Z 和元数据，并补存 `native.bin`、`xyz.f32`、`uvzi.bin` 以及校验值。回放核验数据后重投影并比对。该格式不含宽视场原图。以前只有深度和 RGB 的快照可读数，不能还原原始模型输入。

在仓库根目录执行文件对照。支持以数组传入多个存档。脚本只启用离线入口，恢复原环境变量。默认写入新的 `x64/validation/depthor-trt-*/compare.html` 及逐帧原始结果。可用 `-Python` 显式指定装有 NumPy 与 Pillow 的解释器。

```powershell
$frame = 'x64/validation/fusion640-20261228/final15/4-host_fusion640_l_3m'
& .\tools\depthor\replay_trt.ps1 -Capture @($frame)
```

在回放脚本末尾加 `-Near` 可生成新旧同帧对照。它通过 `DCTS_DEPTHOR_COMPARE=near` 运行六个 TensorRT 配置，页面的对照组可选原版或原版加边界约束。Large 与 Small 分别并排显示。八份完整历史存档与原来只有浮点深度的四张快照不同，后者缺少原生输入。

`DCTS_DEPTHOR_COMPARE=trt` 使用原来的四种 TensorRT 配置。单项测试用 `DCTS_DEPTHOR_COMPARE=0`，并把 `DCTS_DEPTHOR_MODEL` 设为表内标识，省略时为原 PyTorch。省略存档时运行参考与本机对齐视窗各 0°、180° 的合成夹具。测试中的配对时钟和序号由程序生成，保存回环中的预览占位图带有 `preview_placeholder` 标记。核对输出请读 `depth.f32`。

下例为原有 Fusion640 Large、UniDepth U+、H 与 DEPTHOR 的回放，须用完整 SDK 存档和本机对应运行环境。报告目标须是新路径。

```powershell
$env:RV_TEST_OFFLINE_ONLY = '1'
$env:DCTS_FUSION_SAVE_FIXTURES = '1'
$env:DCTS_DEPTHOR_COMPARE = '1'
$out = 'x64/validation/depthor-' + (Get-Date -Format 'yyyyMMdd-HHmmss')
$frame = 'x64/validation/fusion640-20261228/final15/4-host_fusion640_l_3m'
$process = Start-Process -FilePath '.\x64\Release\触想工作台.exe' -WindowStyle Hidden -Wait -PassThru -ArgumentList @('--depthor-offline-test', "$out/report.json", $frame)
if ($process.ExitCode -ne 0) { throw 'Offline replay failed' }
& $python -I -B tools/depthor/compare.py $out "$out/同帧对照.html"
```

网页逐组核对校正 RGB 与投影点一致，使用统一色标，可固定像素、放大局部和显示测点。U+ 与 H 还使用同一原图的宽视场先验。页面读数取整到毫米，原始浮点数据在各输出目录的 `depth.f32`。多帧可在命令末尾依次附加存档目录。

[计时脚本](../tools/depthor/benchmark.py)读取至少两帧的单项回放目录，用相同输入分开统计推理进程内部耗时与进程通信往返时间。首次加载分列，测量前每帧预热一次，每轮核对浮点深度逐字节一致。脚本使用仓库本机运行目录。文件回放无法验证相机连接、实际持续帧率、动态配准或物理测距误差。实采图片与本机报告保留在忽略的验证目录。

```powershell
$env:RV_TEST_OFFLINE_ONLY = '1'
& $python -I -B tools/depthor/benchmark.py --replay $singleProfileReplay --out $newBenchmarkDirectory --repeats 8 --models L LE LN S SE SN
```
