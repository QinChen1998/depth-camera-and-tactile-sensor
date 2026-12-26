# 触想工作台 SDK 3.2.0 与 IMU、RGB、ToF 开发交接

**截至 2026-12-26，本轮停在离线验证阶段。** 正常版已能模拟、录制、回放并运行离线分析。尚未接入实物，所有精度数字仅描述合成场景。换机后先准备下文的 SDK 依赖，再复现离线演示。接入设备后从第 1、2 阶段的采集和时序验收开始。

- 交接分支为 `backup/motion-sdk-3.2.0-20261226`，工作台开发基线为 `f8707d46e8b2930940de6e80dc8c95eabb5313e5`。本轮以测试过的工作树为准，未合并交接时远端 `main` 的 `6e7db7c114591c3c1e3c917393f9add49cc88731`。
- 此分支保存源码、工程、测试、中文翻译、SDK 公开参考标定和本文。未发布安装包。SDK 运行库、模型、原机配置、录像、测试图片和本机验证输出均单独保留。
- 正常版新增操作入口。客户版只同步深度 SDK 并保留已有产品入口。双距离 Benefit 预览占用独立相机会话，需要先切回单相机成像方案。

## 实现范围和缺口

| 阶段 | 已完成的内容 | 剩余工作 |
| --- | --- | --- |
| 1 · 接入与姿态 | Windows x64 SDK 3.2.0 / ABI v3，按设备和档位探测 IMU 能力、停采配置、订阅、异常状态提示与无 IMU 时继续使用 RGB / ToF。六轴原始量及 SI 数据、静置估零偏、四元数姿态、三维相机、电子水平仪、两姿态轴向标定和相对航向。 | 用真实设备核对板端服务、量程、采样率、时间戳、安装方向与旧服务兼容性。检查静态漂移和长时间运动恢复。六轴偏航会漂移，无法提供绝对航向。 |
| 2 · 空间测量与三路记录 | 正常版点云和网格可按重力方向自动调平，仅改变显示，保留原始米制测点。支持 RGB 叠加、冻结选点、两点距离、相对平面高度与法线。RGB、ToF、IMU 独立写入，支持模拟、文件回放、暂停、定位和按 ToF 帧步进。 | 以真实标靶验证投影、安装变换、水平面和已知尺寸。验证高码率写盘、切档、断连、缺帧标识及回放。当前没有曝光级硬同步保证。 |
| 3 · 手、物体和触觉 | 离线试验支持手掌与 21 关键点、YOLOX 物体检测和短时跟踪、AprilTag 36h11 位姿、凸起分割、基于有效测点的抓取候选。可关联已有手套 TGLV 录制，调节相对时间偏移与双指接触阈值。 | 需要同步采集的真手、目标、接触与遮挡样本，核对手眼坐标和手套延迟。接触值为传感器计数，抓取点仅供观察。尚无在线融合、稳定长期跟踪或机器人控制。 |
| 4 · 标定、防抖、定位与扫描 | 离线估算相机与 IMU 的相对旋转和时间偏移，提供旋转防抖对照、视觉里程计、陀螺仪辅助旋转、单次首尾回环约束、最长连续片段的体素点云及关键帧深度补全。运动激励不足时退回纯视觉。 | 需实测多轴标定、曝光时延、长序列漂移、低纹理断轨和多路径噪声。相机与 IMU 的完整平移外参、紧耦合实时 VIO、通用多回环 SLAM 和可度量的稠密重建仍未完成。 |

## 换机准备

1. 切到交接分支，保留该基线。远端 `main` 比该基线多两次提交，`aa226cc` 和 `6e7db7c` 引入 SDK 3.1.2。后续在独立集成分支核对 `tools/depth_sdk.psd1` 与构建脚本、USB 只读检查和显式配置确认、设备与会话身份、同帧深度 / 质量 / XYZ、测量与推理路径。保留 3.2.0 IMU 接口并合入适用的修复，然后重新生成中文翻译和回归。
2. **另行复制已校验的深度 SDK 目录。** 原机相对项目路径为 `x64/sdk-dependencies/Cxwl-Depth-Camera-SDK-v3.2.0-windows-x64/`，也可从原机 `x64/validation/motion_320_20261226/Cxwl-Depth-Camera-SDK-v3.2.0-windows-x64/` 取工作台包。整个目录需包含 `sdk-manifest.json`、`SDK`、`Licenses` 和 `LICENSE`。在新机器放回同一相对路径，或将 `DCTS_DEPTH_SDK_DIR` 指向包含清单的目录。
3. 本轮未取得官方 3.2.0 发布包。所用 DLL 来自 SDK 源码 `830100b7cecfd22178670b5d3604a7906019b6a6` 的独立构建。清单 SHA-256 为 `4aa07e465f3810ceea19063a2341e37257d5b6a1423f72b5fcda2bb5613c6dea`。只有本仓库源码时，首次构建会缺少该依赖。若切换官方包或重新构建，请按 [SDK 同步记录](../SDK_SYNC_CHECKLIST.md) 核对 ABI、导出、运行库和许可后更新固定清单。
4. 使用 VS 2022 v143、Windows SDK 10.0.22621.0、Qt 6.11.1 MSVC x64、QtMsBuild。正常版还需 CXWL Glove SDK 2.1.0，默认读取同级 `../CXWL-Glove-SDK`，也可指定 `DCTS_GLOVE_SDK_DIR`。详见 [开发说明](../README.md#开发)。

在项目根目录用 PowerShell 运行，示例中的 Qt 路径按新机器实际位置调整。

```powershell
$qt = 'D:/Qt/6.11.1/msvc2022_64'
$env:RV_TEST_OFFLINE_ONLY = '1'
./tools/build_desktop.ps1 -Configuration Release -QtRoot $qt
./START_MOTION_OFFLINE.cmd
```

独立脚本进入模拟模式，不创建相机、手套或串口会话。可切到录制页选择新目录，录制一段后停止，再把该目录的 `session.json` 拖到脚本上回放。在正常版主窗口，入口为「视图 → IMU 姿态与水平仪」和「文件 → RGB、ToF 与 IMU 三路录制」。点云窗口可单独勾选「自动调平」。

### 数据和分析

- 一次录制包含 `session.json`、`frames.jsonl`、`rgb.bin`、`tof.bin`、`imu.bin`。请整体移动目录。RGB 可选 JPEG 或无损 RGB8，ToF 保留径向距离、SNR、掩码和原生 XYZ，IMU 保留原始值、SI 值、时间和状态。检查会话完整性和缺帧记录后再用于分析。
- RGB 解码到达时间、ToF 设备时间、IMU 设备时间要分开理解。RGB 与 ToF 最近到达配对允许最多 120 ms 偏差，姿态查询容差为 50 ms。回放和算法界面的配对结果不能用来证明曝光同步。
- 打开三路录制后，可在分析页运行几何分析或打开对应的 `analysis.json`。离线工具本轮使用 Python 3.8、NumPy 1.24.4、OpenCV 5.0.0。标记位姿需要 `cv2.aruco`。可用 `DCTS_MOTION_PYTHON` 指定解释器路径。
- 手与物体识别按需使用 [掌心检测](https://huggingface.co/opencv/palm_detection_mediapipe)、[手部关键点](https://huggingface.co/opencv/handpose_estimation_mediapipe) 和 [YOLOX](https://huggingface.co/opencv/object_detection_yolox)。已备好的模型可从原机 `x64/sdk-dependencies/motion-lab/` 单独迁移。需要联网获取时运行 `python -B tools/motion_lab/models.py prepare`，随后用 `python -B tools/motion_lab/models.py verify` 核对。基础界面与几何演示无需这些模型。
- 命令行示例为 `python -B tools/motion_lab/run.py "<录制目录>" --output "<分析父目录>"`。按需增加 `--hands --objects`，标记黑边实测为 45 mm 时才使用 `--tag-mm 45`。结果目录含分析索引、逐帧结果、轨迹 CSV、防抖对照图、PLY 地图及补全深度和掩码。掩码 0 表示未知，1 为插值，2 为原生测量。扫描只使用原生测点。

## 本轮证据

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

## 下一轮按顺序执行

1. **先还原环境。** 核对包哈希，复现正常版 Release。补做 Debug 构建与八组离线回归、客户版其余适用回归、源码审计和合并后的复测。本轮未验证安装包。补查回放长缺口时的姿态过期、异常断流时录制状态、损坏索引和会话身份拒绝。
2. **连接实物后检查采集。** 从单设备、原生 48×32 开始，确认服务版本、IMU 支持档位、量程、时间戳连续性与丢包。测试旧服务降级、换档、停止、重连和关闭。静置后依次采集机身正立镜头水平、镜头朝上两姿态。用已知倾角核对滚转、俯仰、相对偏航和调平方向。
3. **校正空间和时序。** 固定平面与已知尺寸目标，检查 RGB 投影、测量误差和调平前后原生数据不变。录制静止、多轴运动、遮挡、长时间写盘及断开重连，逐路检查时间、有效率、缺口、配对偏差和回放一致性。
4. **再推进实验功能。** 用同步手套和相机记录评估接触时差与抓取候选。用真实标定目标和独立参考轨迹评估标定、防抖、里程计、回环与补全，确认误差和失败模式后再决定实时化范围。

| 继续开发的入口 | 文件 |
| --- | --- |
| 设备能力、订阅、帧身份 | [DepthSdkClient.cpp](../sensors/DepthSdkClient.cpp)、[MotionStartup.h](../sensors/motion/MotionStartup.h) |
| 姿态、会话、录制与离线模拟 | [sensors/motion](../sensors/motion/)，重点看 `MotionData`、`MotionSession`、`MotionRecording`、`MotionPlayer` |
| 窗口和调平 | [MotionWindow.cpp](../sensors/motion/MotionWindow.cpp)、[RvPointCloudWidget.cpp](../sensors/RvPointCloudWidget.cpp) |
| 分析与手套关联 | [tools/motion_lab](../tools/motion_lab/)、[MotionReview.cpp](../sensors/motion/MotionReview.cpp)、[MotionContact.cpp](../sensors/motion/MotionContact.cpp) |
| 回归检查 | [MotionTests.cpp](../tests/MotionTests.cpp)、[TactileGloveRecordingTests.cpp](../tests/TactileGloveRecordingTests.cpp)、[check_demo.py](../tools/motion_lab/check_demo.py) |
