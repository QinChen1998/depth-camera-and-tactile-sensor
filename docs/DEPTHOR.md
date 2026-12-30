# DEPTHOR 竖幅实验

正常版的「深度图 → 成像方案 → DEPTHOR · 0.05–3 m」使用外部 DEPTHOR ZJU Large。标识为 `host_depthor_16_3m`，保持原来的默认选项。客户版没有该选项。

**刷机期间只查看离线 HTML 或运行下文限定的文件回放。** 常规启动可能连接已登记设备。文件回放入口在创建主窗口、会话、设备管理器之前返回，使用独立推理进程，无须相机。缺少运行环境时不切换推理后端。

## 输入和结果

- 使用 16×16 普通测距，SDK 模式 5、候选模式 32、传感器模式 5。接入已有单距离质量筛选，保留原始网格、有效标志、SNR 和对应 SDK XYZ。未接多回波、直方图或 48×32 推理。
- 工作台按 SDK 采集几何，将 2304×1296 RGB 去畸变，按读出反射校正，输出宽 480、高 640。成对使用光学映射和偏移后的主点。设备绑定、FOV 等条件匹配才沿用本机对齐视窗，否则使用参考视窗。对齐记录仍由 `Fusion640Runtime/local_calibration` 管理。
- `Fusion640::project` 使用已包含 90° 安装关系的外参，将原生 XYZ 变换到相机坐标，按像素取最近 Z。跳过无效点、低 SNR、径向距离不符或越界的点。没有第二次旋转、反射或网格放大。模型输入的 0° 或 180° 方向同时作用于 RGB 和稀疏 Z，推理后做逆变换。界面显示旋转独立。
- DEPTHOR 的 RGB 输入为 FP32 NCHW，通道顺序 RGB，范围 0–1。稀疏 Z 以米传入，空缺为 0。仅在推理进程内调整三个变换的高宽为 (630,490)、(320,240)、(640,480)，使用最终细化输出。主模型和 Depth Anything V2 ViT-S 权重独立校验。严格加载权重，禁用 TF32，不量化。
- 外部 BpOps 扩展和所用 Python ABI 不一致。这里用 PyTorch unfold 加逐点加权求和完成 3、5、7 三种核尺寸的 CSPN 前向，零填充。单元测试与显式邻域累加对照，未验证与原 CUDA 扩展逐位等价。没有修改外部工程。
- 输出为小端 FP32 相机 Z，单位为米。保留 0.05–3 m 的值，其他位置写 0。非有限值报错。整帧没有测点时全部无效。网络可以在测点间和覆盖范围外预测，未另做全局缩放、平滑或侧区填补。单测区的回波未进行显式前后景分类，窄缝或细线的清晰度不能证明距离正确。
- `assist_experiment=Fusion640` 标识共用配对与几何流程。结果以 `depth_source=depthor`、`depth_method=depthor_zju_l_portrait`、`assist_backend=pytorch-cuda-fp32` 及两个权重指纹区分。与 TensorRT 模型采用不同的加载握手。

## 本地准备

使用已具备 CUDA 的 PyTorch 环境。验证组合为 Python 3.10、PyTorch 2.7.1+cu128、torchvision 0.22.1+cu128、timm 1.0.22、NumPy、OpenCV 和 Pillow。需要可访问的外部 DEPTHOR 源码及其 checkpoints 目录，具体文件名和指纹见 [worker.py](../tools/depthor/worker.py)。本机实验不包含模型分发授权或安装包。

在仓库根目录准备一次。下文 `$python` 指向解释器，`$source` 指向外部 DEPTHOR 根目录。附加依赖已在该环境中时省略 `--dependencies $packages`。

```powershell
& $python -I -B tools/depthor/worker.py --prepare $source --dependencies $packages
& $python -I -B tools/depthor/test_worker.py -v
```

预热成功后写入 Git 忽略的 `DepthorRuntime/runtime.json`，记录本机路径和脚本指纹。移动环境或更新脚本后再次准备。如指定 `--root`，给工作台设置一致的 `RV_DEPTHOR_ROOT`。无需改系统 Python 或复制外部权重。

## 离线回放和对照

普通开发构建提供 `--depthor-offline-test`。报告目标须是新路径。省略存档参数可运行参考视窗、本机对齐模拟视窗及两种输入方向的四种合成夹具。实采回放需要同一帧的 `frame.json`、`sdk.png`、`native.bin`、`xyz.f32`、`rgb.png`、`uvzi.bin`。回放先核对原始几何与已存 RGB、投影点，再按录制的方向推理。配对时钟与序号由测试生成，不检验真实时序。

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

设置 `DCTS_DEPTHOR_COMPARE=1` 需要本机 Fusion640 Large、U+、H 及 UniDepth 先验。只跑 DEPTHOR 时将它设成 0 并跳过网页生成。网页逐组核对 RGB 与投影点一致，使用统一色标，可固定像素、放大局部和显示测点。U+ 与 H 还使用同一原图的宽视场先验。页面读数取整到毫米，原始浮点数据在各输出目录的 `depth.f32`。多帧可在命令末尾依次附加存档目录。

本地时延只覆盖推理进程中的单帧处理。文件回放无法验证相机连接、实际持续帧率、动态配准或物理测距误差。实采图片与本机报告保留在忽略的验证目录。
