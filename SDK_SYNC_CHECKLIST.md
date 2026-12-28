# 工作台 Windows x64 SDK 依赖

工作台按编译的设备模块选择 SDK。环境变量指向含 `sdk-manifest.json` 的解包根目录。没有设置环境变量时，从 `x64/sdk-dependencies/` 下的对应缓存读取。设置路径和构建命令见 [README](README.md#开发)。

| 模块 | 版本与 ABI | 环境变量 | 缓存目录 |
| --- | --- | --- | --- |
| 触觉手套，两版可选 | 2.4.0，ABI 2 | `DCTS_GLOVE_SDK_DIR` | `Cxwl-Touch-Glove-SDK-v2.4.0-windows-x64` |
| 磁触觉传感器 | 1.1.1，ABI 1 | `DCTS_TACTILE_SDK_DIR` | `Cxwl-Tactile-Sensor-SDK-v1.1.1-windows-x64` |
| 深度相机 | 3.4.0，ABI 3 | `DCTS_DEPTH_SDK_DIR` | `CXWL-Depth-SDK-3.4.0-Base-Windows-x64` 或 `CXWL-Depth-SDK-3.4.0-IMU-Windows-x64` |
| 相机 USB 网卡扩展 | 1.0.0，ABI 1 | `DCTS_DEPTH_USB_DIR` | `Cxwl-Depth-Camera-SDK-v3.1.2-usb-1.0.0-windows-x64` |

## Windows USB 网卡扩展

含相机的正常版和客户版使用独立的 USB 1.0.0。将 `DCTS_DEPTH_USB_DIR` 指向 `CXWL-Depth-Camera-SDK-3.1.2-Viewer-Host-1.2.0-Windows-x64.zip` 解包后含 `sdk-manifest.json` 的目录，也可使用表中的缓存。工作台仅从这个包读取 `DepthUsb.h`、`CxwlDepthUsb.lib`、`CxwlDepthUsb.dll`、`CxwlDepthUsbConfig.exe` 和对应许可、清单。扩展只负责检查和准备 USB 网卡。采集头文件、导入库、DLL 及解码器统一取自 3.4.0。安装器按两份独立清单校验运行库与许可。未选择相机时不使用这两项依赖。

- USB 来源 ZIP 的 SHA-256 为 `369723a136adefea208cba5446118410c7c1c5e2d8395860029899d043d56544`，解包清单固定于 [depth_sdk.psd1](tools/depth_sdk.psd1)。
- USB 检查只读。需配置固定 IPv4 地址时按相机 USB 序号和当前请求确认，停止后原确认失效。整机号选机保留 3.4.0 的独立扫描和身份复核。两版均不引入旧 Host 扩展。

## 触觉设备

[固定清单](tools/touch_sdk.psd1) 和 [准备脚本](tools/prepare_touch_sdk.ps1) 验证各自的 SDK 版本、ABI、清单和所用文件，部署运行库及第三方声明。可用 `--edition-info` 检查当前程序的模块、SDK 版本和 ABI。更换 SDK 时同时核实下列边界。

- 手套通过 SDK 枚举、USB 采集、TGLV 解码、样本跟踪及健康检查。SDK 的安装点表和标准插值表决定指部点位与权重。工作台保留手别绑定、表面渲染、显示置零和 UDP 来源管理。SDK 提供 A3、E3 原始槽，工作台按实物编号补充两块 3×7 掌贴的点位与 5×13 标准插值。SDK 原始点表及指部健康掩码保持不变。离线工具使用同版本 Python 包。
- 磁触觉通过 SDK 独占串口，识别 F、G、S 型，执行 CRC、采集、置零、配置及显示点计算。Qt 仅辅助识别串口设备信息。诊断只能显示 SDK 提供的最近一次收发。

### 磁触觉参数保存

[工作台](sensors/TactileSdk.cpp)通过 SDK 的 `Cxt_ApplyConfig` 写入并保存。SDK 1.1.1 与原工作台界面都使用十进制 18013（`0x465D`）。`0x466F` 是十进制 18031，仅用于[排查手册中不一致的地址](https://github.com/QinChen1998/depth-camera-and-tactile-sensor/blob/6d767b97ecb7afd9ba00758db7ad4f8b7719a712/sensors/TactileSerialSource.h#L42-L45)。当时设备返回异常码 3，没有依据按新旧型号区分保存地址。

在单设备总线上可用公共地址 0 连接。以 SDK 查到的存储 ID 为准，存储 ID 在 1 至 127 之间时可单独修改波特率。若设备实际存储 ID 为 0，SDK 要求同时指定 1 至 127 的新 ID。工作台不会自动分配 ID 或尝试其他保存地址。采集时的 CRC 错帧会被丢弃，不能据此判断设备是否保存过参数。

F 款已通过[修改及恢复 ID 和波特率的两次断电验证](docs/TESTING.md#磁触觉-f-款参数断电保存)。更换 SDK 后复测时，保存应答和断电后重新连接的结果应分别记录。

## 深度相机 3.4.0

[固定清单](tools/depth_sdk.psd1) 与 [准备脚本](tools/prepare_depth_sdk.ps1) 分别校验基础版和 IMU 适配版的清单、流声明、ABI、59 个导出函数的数量和使用文件的摘要。两包提供相同的 C 头文件、导入库和运行库。两份缓存均存在时，正常版优先使用 IMU 包，客户版优先使用基础包。已连接设备在当前档位上报告的能力决定是否开放正常版 IMU 操作。详见 [相机与三流录制](docs/MOTION_RGBD.md)。

| 校验对象 | SHA-256 |
| --- | --- |
| `CXWL-Depth-SDK-3.4.0-Base-Windows-x64.zip` | `97f04704cfe74a2bfd4728d04e418bc95fd514c1717cf65a7a9822fec559b122` |
| `CXWL-Depth-SDK-3.4.0-IMU-Windows-x64.zip` | `58ee5f116d5ba4a87e97b4913d3dc0ea9f8807d2b19ed9de8629c427f210b857` |
| 两包的 `SDK/bin/CxwlDepthSdk.dll` | `b1a0d57beca7faa5ba8776e72ca7ad740c57a22c422c4a55a080503b687cc228` |

参考外参 `assets/camera/tof_to_rgb_sdk330.json` 与 3.4.0 的 `Example/cpp/RgbdOverlay/parameters/tof_to_rgb.json` 相同，仅适用于对应的 90° 装配。更换 SDK 时核对 [离线专项与实机验证](docs/TESTING.md) 和 [按模块安装](docs/MODULAR_INSTALLATION.md)，分别记录硬件能力、档位、时间连续性以及安装增减结果。

## 历史交接记录 · Windows SDK 3.3.0 IMU

以下仅供旧版本复现。

正常版和客户版共用[官方 v3.3.0](https://github.com/QinChen1998/Cxwl-Depth-Camera-SDK/releases/tag/v3.3.0) 的 Windows x64 IMU 包和 ABI v3。仅正常版启用 IMU 工具。编译使用 `SDK/include` 和 `SDK/lib`，部署使用清单中列出的 DLL、解码器、网络与 TLS 插件和许可。安装载荷核对应用程序目录与 `cxwl-depth-sdk` 目录中的两份解码器。

| 校验对象 | SHA-256 或提交 |
| --- | --- |
| v3.3.0 源码 | `526d5aadb6605753391388acfb61ac5f419a517e` |
| `CXWL-Depth-SDK-3.3.0-IMU-Windows-x64.zip` | `e7e3c2f7f0c5f2e21ecfd7aa6411bd99c8894f45ff645fca8787bebaa48c89a5` |
| `sdk-manifest.json` | `5eb8abb354c7c999f838abe6b3fb4d3428cce23451b0fdbb79c8f494b23d45ba` |
| `SDK/bin/CxwlDepthSdk.dll` | `ebb9f6db6e5dd7160fa5c31da7db956e5447ce9024174c29afcb16c99d740395` |

1. 在 Release 下载上述 ZIP 和对应 `.sha256`，核对后解压。设置 `DCTS_DEPTH_SDK_DIR` 指向含清单的目录。正常版另需手套 SDK。命令见 [README](README.md#开发)。
2. [依赖定义](tools/depth_sdk.psd1)和[准备脚本](tools/prepare_depth_sdk.ps1)检查版本、IMU 版、三流声明和 59 个公开函数的清单，逐项核对实际使用的文件。应用与 SDK 使用 Qt 6.11.1 和相同版本的 FFmpeg。切换版本时保留旧目录，避免混装。
3. 构建后运行 `--edition-info` 核对实际加载的 ABI 和版本。对照发布提交的 `sdk/examples/ExpectedExports.h` 检查 DLL 的导出名。运行[离线与实机专项](docs/TESTING.md)，再记录设备、模式、连续性和测试边界。参考外参来自 `Example/cpp/RgbdOverlay/parameters/tof_to_rgb.json`，适用于 90° 装配。

## 历史交接记录 · Windows SDK 3.2.0

以下保留旧分支的依赖来源和复现命令，仅用于追溯。在现行工程使用上方的 3.4.0 清单。


当时正常版和客户版共用 SDK 3.2.0（ABI v3）。本次未取得官方 3.2.0 Windows 发布包，当前采用 [SDK 源码](https://github.com/QinChen1998/Cxwl-Depth-Camera-SDK) 提交 `830100b7cecfd22178670b5d3604a7906019b6a6` 的本地构建。清单标记为 `workbench-source-build`。普通版开放 IMU 菜单，客户版保留原有入口和采集配置。

- Windows x64、VS 2022 v143、Qt 6.11.1。使用独立源码副本构建 `CxwlDepthSdk.vcxproj`，参数为 `/p:Configuration=Release /p:Platform=x64 /p:CxwlInstallerBuild=true /p:LinkIncremental=false`，设置 `LINK=/Brepro /INCREMENTAL:NO`。核对 `ExpectedExports.h` 的 55 个公开 C 导出，运行 SDK 的 `tests/test_depth_sdk_abi.py`。
- 头文件、DLL、导入库、产品许可和第三方声明来自 3.2.0。Qt 插件、FFmpeg 7.1.3 和配套许可使用旧包内已校验的相同版本文件，逐件对照旧清单 `a88713c5063b1083d9d9ce88dd525b2f8c5f66a69960f5a7e9708a5d2feca6ae`。RGB-D 参考投影取自 `sdk/examples/RgbdOverlay/parameters/tof_to_rgb.json`。
- 工作台包 `Cxwl-Depth-Camera-SDK-v3.2.0-windows-x64` 的 `sdk-manifest.json` SHA-256 为 `4aa07e465f3810ceea19063a2341e37257d5b6a1423f72b5fcda2bb5613c6dea`。DLL SHA-256 为 `9140c597ed8b02bb643afbb4492cae497ffbd5a149c65a8c7ce63e289e29ee21`。
- 本机已准备在 `x64/sdk-dependencies/`。其他机器首次构建时，设置 `DCTS_DEPTH_SDK_DIR` 为上述工作台包解压后含清单的目录。源码不包含运行库。切换为官方发布包或不同工具链构建时，先复核 ABI、导出、运行时依赖和许可，更新 `tools/prepare_depth_sdk.ps1` 和 `tools/installer/build.ps1` 的固定清单，重新执行 [离线回归](docs/TESTING.md)。同名但清单不同的包会被拒绝。

设备协议、独立时钟和接实物检查见 [IMU 与 RGB-D](docs/MOTION_RGBD.md)。

### 换机后的离线复测

交接包缺失时，本轮从同一提交 `830100b7` 的独立源码副本重建 SDK，沿用上述 Qt、FFmpeg 及许可核对方式。55 个导出与预期列表匹配，7 项 ABI 检查通过。离线副本的清单 SHA-256 为 `dcaf3a06f2dbefb2ca326da437869863f24ef24f1f8cdb0831eeb14b6245a178`，DLL SHA-256 为 `53776605fbc0b2fe9ac0e27c39084eea195f0c5bbf1e1ee0254ae03412c16896`。这份副本没有作为官方发布包或交付依赖验收。

仅当构建进程设置 `RV_TEST_OFFLINE_ONLY=1` 时，`tools/prepare_depth_sdk.ps1` 额外接受这份清单，继续核对包内文件。普通构建和安装器仍固定原清单。复测时把 `CxwlDepthSdkRoot` 指向单独保存的副本，避免改动默认 SDK 目录。以下示例使用本机验证目录。

```powershell
$env:RV_TEST_OFFLINE_ONLY = '1'
$env:CxwlDepthSdkRoot = Join-Path $PWD 'x64/validation/motion-1226-offline/Cxwl-Depth-Camera-SDK-v3.2.0-windows-x64'
./tools/build_desktop.ps1 -Edition Normal -Configuration Release -QtRoot 'E:/Qt/6.11.1/msvc2022_64'
```

构建时的开关只约束本次进程。另开窗口测试仍须使用离线运行器或 `START_MOTION_OFFLINE.cmd`。

## 历史版本

以下记录 Windows SDK 2.2.2 接入、Depth Pro 2-S 单模型和当时的验证。[GitHub PR #3](https://github.com/QinChen1998/depth-camera-and-tactile-sensor/pull/3) 已合并到 `main` 的 `9e2c055`。

- [x] 确认原工作区在 `main`，初始 HEAD 为 `4aba887`。已有未跟踪的 `Log/`。
- [x] 核对 GitHub `main` 同为 `4aba887`，已创建 `fix/sdk-sync-and-interface-cleanup` 分支。
- [x] 已创建以 `main` 为目标的 [GitHub PR #3](https://github.com/QinChen1998/depth-camera-and-tactile-sensor/pull/3)。
- [x] 从本机 `release` 目录选定 `CXWLDepthSDK-2.2.2-win64.zip`，已核对 ZIP 的 SHA-256。
- [x] 核对 SDK ABI v2、设备样例、分流回调与 F6 几何。官方离线 SelfTest 通过，报告位于 `x64/validation/sdk-sync-20261124/sdk-self-test.json`。
- [x] 接入 SDK 的设备枚举、连接和采集，设备管理已使用 SDK 样例的操作流程。
- [x] 接通 SDK RGB、原生深度和同帧质量图，沿用 UniDepthV2 与 Depth Pro 2-S 的 F6 校正和推理链路。
- [x] 已移除两个 600K 菜单选项。旧普通和高精度方案分别迁移至对应 1200K 方案。
- [x] 接入 SDK 的 SC3336 双绿网格检查、计算、部署与结果反馈。
- [x] 保留「显示 ToF 测点」「ToF / RGB 对照」「录制诊断」及保存和测量采集，Release 首轮界面专项通过。
- [x] 点云和磁触觉三维视口使用 Qt Widgets，更新工程、翻译、资源和安装依赖。
- [x] 移除 `Depth Pro 2-B (ToF G)`、`Depth Pro 2-B (ToF B, reuse)` 及其共用的本地运行包、代码和构建入口。
- [x] 构建 Release 和 Debug。两个配置各通过 8 组离线测试、1,547 项检查。报告位于 `x64/validation/sdk-sync-20261124/` 下的 `Release-final` 和 `Debug-final`。
- [x] 检查 Windows SDK 从空目录解包、安装运行依赖和许可文件。核对两个配置均导入 `CxwlDepthSdk.dll`，部署目录均无 Qt Quick 或 QML 运行文件。
- [x] 核对提交范围与脱敏，暂存区仅包含本次源码、测试、文档、转换后的触觉网格和翻译资源。

最初提交完成了本机离线验证。USB 接入和 1200K 采集的实机结果见下方。双绿网格写入尚未进行本轮实机验收。

## Visual Studio 构建入口复核

- [x] 在找不到 `pwsh` 的构建环境复现 `MSB3073` 和退出码 `9009`。
- [x] 切换到 Windows 自带的 PowerShell。Visual Studio 已在空 SDK 目录完成 Debug 构建，错误的 SDK ZIP 摘要仍会被拒绝。
- [x] 仅提供 Debug 控制程序且没有路径覆盖文件时，离线调参专项通过 338 项检查。
- [x] 在找不到 `pwsh` 的环境中使用 Visual Studio 重新生成 `Debug|x64` 和 `Release|x64`。两个配置各通过 8 组离线测试、1,547 项检查。

复核日志和测试报告位于 `x64/validation/vs-sdk-powershell-20261124/`。

## 实机采集故障复核

- [x] SDK 2.2.2 原版 QuickStart 在当前 USB 相机收到 2304×1296 RGB 和 48×32 ToF，重连后两条流均恢复。
- [x] 在 Visual Studio 运行的 Release 上位机上复现 B 档无数据。SDK 按绝对路径在 `cxwl-depth-sdk/` 中加载 FFmpeg，构建之前只将五个 DLL 放在程序目录。
- [x] 修复部署脚本，在干净输出目录核对两个位置的五个 DLL 均与已锁定的 SDK 包哈希相符。
- [x] 在原有 Release 窗口确认 2304×1296 RGB 约 30 FPS、B 档 480×640 深度约 29 FPS 和点云输出。两个板端档均显示 48×32 深度约 14.9 FPS，实际寄存器回读均为 `iterations=1200`、`verified=true`。原始回读同时记录 `exact_match=false`。
- [x] 在 Release 上用「立即重连」恢复 RGB、B 档深度及点云。按「停止」后，窗口清空且板端的采集会话已释放。已恢复原来的 B 档选项。
- [x] Visual Studio 生成的 Debug 实机点云检查返回 0。G 档收到 304 帧 RGB、25 帧辅助深度。板端普通档收到 34 帧 RGB、18 帧 ToF，高精度档收到 30 帧 RGB、18 帧 ToF。三档均确认实际绘制，视角保持，停止后没有迟到的深度帧。
- [x] 修正实机检查的切档判据。G 切到普通档应复用板端采集代次。切到高精度应获得新的采集代次。两次切档均须更新上位机的显示代次并清除旧点云。

实机读数与日志位于 `x64/validation/sdk-live-capture-20261124/`。Release 窗口读数见 `release-ui-observations.json`，Debug 完整结果见 `debug-point-cloud-live-verified.json`。

## 上位机单模型与 480×640 输入

- [x] 核对现有 640×480 引擎、Depth Pro 2-S 权重指纹和 F6 校正网格。竖幅输入采用 F6 现有的 360×480 ToF 重叠区域，等比采样为 480×640。
- [x] 生成 480×640 的 Depth Pro 2-S 引擎，统一 RGB 取样、模型输出与 ToF 投影的网格。30 帧同输入对照覆盖 0° 和 180°，worker 与直接运行同一 TensorRT 引擎的深度逐像素一致。
- [x] 只保留复用 ToF 的上位机辅助推理。更新菜单名称、旧设置迁移、运行依赖和交付入口。旧运行包移入本机验证目录下的 `retired-runtimes/`。
- [x] 核对原视频、深度、点云、ToF 测点及诊断的帧身份和标定。Release 和 Debug 各通过 8 组离线专项、1,531 项检查，含竖幅诊断数据写入和单帧点云替换。
- [x] Visual Studio 成功构建 Release 和 Debug。在当前 RV1103 上实测三个档位均收到视频、深度和点云。Release 辅助档采集 30 秒，900 帧 RGB 对应 900 帧经 ToF 配对校正的 480×640 深度。通过主窗口的「立即重连」恢复三路显示，停止后窗口清空，实机专项未收到迟到帧。
- [x] 移除点云叠加按钮和多帧缓存。界面专项通过单帧点状、网格替换及超时清除检查。
- [x] 验证安装负载的 SDK、五个 FFmpeg DLL 和板端采集文件。负载不包含旧模型及推理进程。Depth Pro 2-S 使用本机工作区的运行包。

本轮验证位于 `x64/validation/depthpro2-portrait-20261124/`。实机报告为 `debug-point-cloud-live.json`、`release-host-live-final.json` 与 `release-ui-observations.json`。

## 上位机辅助推理分段计时

- [x] 在本地验证目录用同一 480×640 引擎构建计时 worker 副本，分别记录 CPU 预处理、CUDA 双向传输、TensorRT 流及输出整理耗时。
- [x] 当前 RV1103 实测 60 秒，输出 1,800 帧深度，平均 30.00 FPS。1,800 帧匹配到 ToF，748 帧应用了有效校正。实机专项确认停采和板端配置一致。
- [x] 同一 worker 按 30 FPS 输入和连续输入各测 900 帧。推理平均耗时依次为实机 11.84 ms、30 FPS 对照 11.31 ms、连续对照 5.01 ms。TensorRT 流区间依次为 10.09、9.42、3.34 ms。

计时报告和逐帧记录位于 `x64/validation/depthpro2-stage-profile-20261124/`，汇总为 `stage-summary.json`。

## 辅助推理不可用时的默认档位

- [x] 统一启动默认档位、设备检查和辅助档置灰逻辑。辅助推理初始化失败时使用同一采集会话切换到普通板端档。
- [x] 核对无兼容显卡的预检入口。离线验证运行包不可用时自动选中普通板端档并置灰辅助档，保留已保存的板端高精度与辅助档偏好。
- [x] Visual Studio 的 Debug 和 Release 均构建成功，各通过 8 组离线测试、1,539 项检查。
- [x] 在当前 RV1103 实测缺少运行包、引擎初始化失败及辅助推理可用三种情况。前两种无需手动切档，自动用普通板端档出图。辅助档可用时三个档位均收到原视频、深度和点云。三个场景均正常停采。

报告位于 `x64/validation/depthpro2-board-fallback-20261124/`。无辅助推理的实机验收分别使用空运行包目录和失效引擎副本。
