# 触想工作台按模块安装调研

2026-12-27 · Windows x64 · 工作区 1.2.2 · 第二轮，含触觉手套

**按用户可独立使用的设备功能划分，现有三组已经覆盖工作台。** 正常版提供深度相机、磁触觉传感器、触觉手套。客户版仅提供深度相机、磁触觉传感器。每版沿用自己的安装器、应用标识和一个工作台快捷方式。向导提供“全部安装”和“自定义安装”，自定义时至少勾选一项。建议新装默认全选，已有安装默认沿用上一次选择。

已用隔离试验程序验证正常版 7 种、客户版 3 种组合，本轮没有修改正式程序、工程或安装器，也没有生成交付包。首轮仅验证相机和磁触觉，原始对照与历史方案见 [首轮记录](MODULAR_INSTALLATION_TWO_MODULES.md)。

## 安装页应该怎么分

| 给用户看的选项 | 在工作台中一起提供的功能 | 安装标识 |
|---|---|---|
| **深度相机** | 深度图与保存、RGB 原视频、ToF、点云、设备管理与登记、测量采集。正常版相机的 IMU、姿态与调平、空间测量、三路录制及回放入口也随相机提供 | `depth_camera` |
| **磁触觉传感器** | 串口连接、型号识别、置零、三维力、曲线、列表和显示设置。指尖 F、末端 G、超薄 S 是该模块支持的型号 | `magnetic_tactile` |
| **触觉手套** | 正常版独立选择。包含左手、右手、双手显示，USB、UDP、模拟、测点与受力、录制、回放、CSV 导出。单装时直接看到手套，不能依赖磁触觉面板 | `tactile_glove` |

工作台基础功能始终安装，包含语言、外观、布局、渲染设置和关于。安装时无需选择 RGB、深度、串口、手别或算法。单个离线包包含该版全部可选文件，勾选影响安装内容与运行行为，下载体积不随勾选改变。

| 新装组合 | 正常版 | 客户版 | 主窗口面板数 | 运动回放中可关联手套录制 |
|---|---|---|---:|---|
| 仅相机 | 通过 | 通过 | 3 | 否 |
| 仅磁触觉 | 通过 | 通过 | 1 | 否 |
| 仅手套 | 通过 | 不提供 | 1 | 否 |
| 相机和磁触觉 | 通过 | 通过，客户版全装 | 4 | 否 |
| 相机和手套 | 通过 | 不提供 | 4 | 是 |
| 磁触觉和手套 | 通过 | 不提供 | 2 | 否 |
| 三项全选 | 通过，正常版全装 | 不提供 | 5 | 是 |

上表的“通过”指试验安装、文件核对、离屏窗口启动和相应离线专项通过。面板数按注册数量统计，允许折叠或标签页重叠。

试验中，正常版手套单装用 `/COMPONENTS=tactile_glove`，相机和手套用 `/COMPONENTS=depth_camera,tactile_glove`，两版全装均用 `/TYPE=full`。这些参数只适用于本轮试验脚本，当前发布安装器尚未实现该选择页。

## 有没有遗漏

核对了 [主工程](../Depth%20Camera%20and%20Tactile%20Sensor.vcxproj) 的 85 项 C++ 编译输入（其中 12 项测试）、5 份资源清单、[启动入口](../main.cpp)、[工作台面板与菜单](../SensorMainWindow.cpp#L111) 和安装脚本。按这些入口没有发现需要单列的第四个设备模块。

- **配置名称容易误读。** [DCTS_APP.json](../DCTS_APP.json) 里列的 `tactile / depth / camera` 把深度和原视频分开，且没有列手套。[AppEdition.cpp](../AppEdition.cpp) 读取 [嵌入资源](../SensorResources.qrc) 中的版本、成像档位和测量开关，没有用这三个字符串控制安装。正常版的五个主面板中有三个共享相机会话，另两个分别是磁触觉和手套。客户版去掉手套面板，保留两档 48×32 板端成像和测量采集。
- **另有一种可用的相机。** [测量采集](../README.md#L66) 支持 RV1103，也能调用本机另装的 Orbbec SDK v2 使用 Gemini 335。后者是测量来源，仍归深度相机。只为 Gemini 用户单独交付采集工具时才值得再拆。
- **离线分析有独立入口。** [IMU 与 RGB-D](MOTION_RGBD.md) 及 [视觉惯性 SLAM](SLAM_OFFLINE.md) 使用相机录制。正常版可通过 `--motion-offline` 单独打开，暂归相机。若将来需要给完全不装相机的分析人员使用，可再评估独立工具。[运动分析](../sensors/motion/MotionReview.cpp#L25) 和 [SLAM](../sensors/motion/MotionSlam.cpp#L45) 在安装构建中限制外部脚本，本次只验证页面与录制关联。工程调参、各成像方案、模型、Python 研究工具、历史控制程序和单独的 SDK 示例均不新增安装选项。
- **相机与手套的关联属于组合功能。** 两者都装时显示“关联手套”并按时间读取手套录制。相机单装保留自身回放，手套单装保留自身录制回放。磁触觉无须参与。

## 手套独立安装需要改什么

建议将第一轮的“每种组合编一份主程序”调整为 **每版一份工作台主程序，按选择加载设备模块 DLL**。两版分别构建外壳和允许的模块。这样正常版只维护相机、磁触觉、手套三个模块目标，客户版只构建前两个，避免为 7＋3 种选择分别维护主程序。所有组合仍要回归测试。

当前的 `--glove-only` 和 `--glove-offline` 已能单独开手套窗口。首轮拿两版原 EXE 的隔离副本做过对照，单独移走 `CxwlDepthSdk.dll`、`Qt6Multimedia.dll` 或 `Qt6SerialPort.dll`，连 `--edition-info` 都会以 `0xC0000135` 退出。主程序的启动依赖仍须拆开。参见 [Windows DLL 链接方式](https://learn.microsoft.com/en-us/cpp/build/linking-an-executable-to-a-dll?view=msvc-170)。

### 目前改模块时优先处理

1. **把启动和退出交给各模块。** [主窗口](../SensorMainWindow.cpp#L64) 现在直接建相机会话、初始化 SDK、启动 2.5 秒 USB 扫描和创建磁触觉面板。改为由每个已选模块注册面板、菜单和命令行入口，按需启停。相机独占一个共享会话，退出等待预览、调参、测量写盘与 SDK 异步关闭。磁触觉保留普通启动首次可见后的单次串口尝试、有效回包置零和[避开手套 WCH 多串口](../sensors/TactileVisualizationWidget.cpp#L838)。手套保留[关闭面板释放采集](../sensors/TactileGloveCapture.cpp)、停止录制和等待导出。未选设备不枚举、不连接、不提示缺硬件。离线模式不得开启设备。
2. **让布局允许没有磁触觉和相机。** [重置布局](../SensorMainWindow.cpp#L322) 现在把手套叠到磁触觉上再隐藏，销毁、翻译和恢复布局也直接引用固定面板。单装手套时让手套占满工作区。相机与手套共存时可分列，两个触觉面板同时存在时才叠放。按版本和排序后的模块集合保存布局及预设，恢复失败或全部不可见时回到当前组合默认布局。保留用户偏好、设备档案、标定、凭据和录制。
3. **解除相机回放对手套的硬依赖。** [MotionReview.h](../sensors/motion/MotionReview.h#L39) 直接持有 `ContactReader`，[MotionContact.cpp](../sensors/motion/MotionContact.cpp) 依赖手套录制、映射和解码。把手套录制读取放到手套侧，向相机提供可选的打开、按时间取样和关闭接口。仅在两者可用时创建关联按钮、偏移和阈值控件。关机先断开关联再释放手套。试验已在隔离副本上跑通这条路径。
4. **分离共享工具与硬件代码。** 手套和磁触觉共用 `TactileFrame`、`TactileGlyphs` 等，正常版[相机机身显示](../sensors/motion/MotionCameraBody.cpp#L33) 也用 `TactileMesh` 读取 PLY。按能力抽出共享工具，不能按 `Tactile*` 文件名前缀整体划分。公共翻译、语言、渲染设置与布局由外壳统一管理，避免各 DLL 持有不同的全局状态。
5. **让版本、选择记录与能力各司其职。** [main.cpp](../main.cpp#L63) 在版本报告中直调相机 SDK，启动和初始化会检查成像档位或取首项。无相机时报告空档位、无默认档、无相机 SDK、关闭测量。按模块分别初始化偏好，后增装的模块也能获取默认值。所有普通、独立和测试入口都要在分发前检查模块，包括最早分发的推理子进程。更新 [START_RELEASE.cmd](../START_RELEASE.cmd) 的多媒体库前置检查，否则手套单装仍可能启动失败。

### 模块稳定后制作正式安装器

- **工程和接口。** 每个目标单独配置源码、头文件、MOC、RCC、filters、链接库和 SDK 的 Prepare/Deploy。保留 `DctsEdition` 约束。将 `Component_depth.qrc` 及正常版 `Component_motion.qrc` 归相机，`Component_tactile.qrc` 归磁触觉，`Component_tactile_glove.qrc` 归手套。检查手套资源中的测试样本用途，确保交付范围明确。试验通过同一工具链的 `QLibrary` 载入固定路径，接口含 Qt/C++ 类型。正式方案应定义接口版本、生命周期和对象归属，核对模块 ID、目标版本与兼容性，统一使用配套 Qt 与运行库。参见 [Qt 插件接口说明](https://doc.qt.io/qt-6.11/plugins-howto.html)。
- **分组打包。** [build.ps1](../tools/installer/build.ps1#L76) 当前固定检查相机 SDK 和成像档位，正常版固定检查手套。改为先按版本生成允许列表，再按模块核对源指纹、文件清单、摘要和许可。为两版各用全新目录，给 `windeployqt` 显式传入主程序与模块 DLL，只扫描外壳会漏掉 Multimedia、媒体插件和 SerialPort。另补 SDK、解码器、VC++ 运行库和实际许可材料。同路径同摘要共用，冲突则阻止构建。继续执行[打包约定](MODEL_PROTECTION.md)与[许可记录](OPEN_SOURCE_LICENSES.md)，排除研发运行包。参见 [Qt Windows 部署](https://doc.qt.io/qt-6.11/windows-deployment.html)。
- **选择页。** 用分组的 `[Files]` 取代 [Dcts.iss](../tools/installer/Dcts.iss#L40) 里无条件复制整份 payload 的条目。设置 `full` 和带 `iscustom` 的 `custom`，工作台基础项固定。客户版在编译安装脚本时排除手套项及全部手套文件。交互翻页和安装前都校验至少一项，静默参数也拒绝越界、混合或未知选择。保留原有两版的独立标识、目录、快捷方式和历史迁移逻辑。见 Inno Setup 的[类型](https://jrsoftware.org/inno-setup/documentation/topic_typessection.htm)、[组件](https://jrsoftware.org/inno-setup/documentation/topic_componentssection.htm)、[命令行](https://jrsoftware.org/inno-setup/documentation/topic_setupcmdline.htm)与[脚本事件](https://jrsoftware.org/inno-setup/documentation/topic_scriptevents.htm)。
- **安装与加载。** 写入安装级的版本、架构版本号、选中项及文件摘要，与用户偏好分开。仅加载同时符合发行版、安装记录和校验结果的模块，禁止扫描目录自动启用。客户版即使旁放手套文件也不能启用手套。试验中缺必要文件会返回错误码。正式版对损坏模块提示修复，尽量允许其他完整模块工作，缺失或矛盾的整个选择记录需提示修复。记录可用 [INI](https://jrsoftware.org/inno-setup/documentation/topic_inisection.htm) 或 JSON。
- **增减模块。** 参考 [UsePreviousSetupType](https://jrsoftware.org/inno-setup/documentation/topic_setup_useprevioussetuptype.htm) 恢复历史选择。旧整包没有选择记录时，识别版本后保留原有功能。停采退出，核对旧清单，备份并暂存新文件，按“旧清单减新清单”清理仍匹配旧摘要的专属文件。保留共享文件、未知文件和用户数据，遇到占用或冲突停止并恢复。取消勾选会留下旧文件，[安装顺序](https://jrsoftware.org/inno-setup/documentation/topic_installorder.htm) 中 `[InstallDelete]` 又早于新文件复制，不能用整目录通配删除替代回滚。在回滚可靠之前，减装可先引导卸载重装。

## 这轮实际验证了什么

基于本机 `backup/motion-sdk-3.2.0-20261226`，HEAD 为 `ebd991af76fb`，含工作区原有未提交改动。试验复用两版现有 Release 对象，另编了精简的 Qt 主窗口、接口和模块，在试验目录改编运动回放副本。正常版外壳配三个 DLL，客户版外壳配两个 DLL。试验程序强制 `RV_TEST_OFFLINE_ONLY=1` 和 Qt 离屏平台。Inno Setup 6.7.3 试验包限定在专用子目录，不提权、不写卸载注册信息、不建快捷方式。

| 检查 | 本地结果 |
|---|---|
| 新装与启动 | 10/10。每次核对安装记录、文件集合、SHA-256、实际加载的依赖、资源、面板、菜单、布局恢复和退出。手套单装目录无相机 SDK、Qt Multimedia、Qt SerialPort，也没有相机或磁触觉模块 DLL |
| 向导与静默参数 | 用 [WizardSelectComponents](https://jrsoftware.org/inno-setup/documentation/topic_isxfunc_wizardselectcomponents.htm) 驱动 15 次向导状态检查，核对勾选和“下一步”处理。两版空选均被阻止，客户版没有手套选项。另有 14 个错误参数被拒，包括客户版单选手套、相机加手套 |
| 手套专项 | 4 种含手套组合每种 93 项通过，含模拟、UDP 回环、录制、回放、导出等。手套单装另跑一次 96 项，新增比对两段 1,116 帧和 741 帧的示例录制、左右手各 502 个显示点的映射与权重 |
| 相机与手套联动 | 相机侧链接输入去掉手套专用对象。分别检查有无手套时关联入口的显示，用合成双帧录制校验时间偏移、帧值、越界和断开。没有测试真实设备同步精度 |
| 离线回归 | 复用 [项目离线运行器](../tools/run_offline_tests.py)，仅试验入口增加手套专项。相机每组合 471 项、磁触觉 348 项、手套 93 项，合计 34 次专项运行、5,286 次断言通过，含不同组合重复运行。上面的 96 项额外复测单列 |
| 同目录安装 | 正常版 7×7、客户版 3×3，实际执行 48 次改选和 10 次同组合重装。全部从全装开始连续切换，每次仅加载选中模块，模拟用户文件始终保留。正常版从全装改为仅磁触觉仍留有 27 个旧文件。另做了 58 次内存差集模拟，未实际执行减装清理或回滚 |
| 异常场景 | 28/28 符合预期。包括禁用模块命令、无记录、无效版本、缺模块或依赖、客户版旁放手套文件和篡改选择等。仅验证试验程序的拒绝或忽略行为 |

**SDK 版本需要单独看。** [手套 SDK 加载](../sensors/TactileGloveSdk.cpp#L13) 以应用目录为基准，USB 和 TGLV 解码都依赖 `cxwl-glove-sdk/CxwlGlove.dll`。本轮实测运行库为 2.1.0（ABI 2），[准备脚本](../tools/touchglove/prepare_sdk.ps1) 当前仅接受 2.0.0 和 2.1.0。2.2.0 只提供额外的示例录制和映射数据。如后续升级手套 SDK，应单独更新检查和重测，不能据此认定新版 DLL 已适配。

### 文件归属与体积

基于 Qt 6.11.1 的 Windows 部署预演和本机固定 SDK 清单，逐路径核对大小与摘要。两版同名分组结果一致。**以下只统计依赖**，不含外壳、各模块 DLL 及其内嵌资源、VC++、额外安装许可与卸载器，不能用来推算最终安装包大小。

| 分组 | 文件数 | 未压缩大小 | 备注 |
|---|---:|---:|---|
| 公共 | 23 | 54.92 MiB | 含 Qt 基础库、图像和平台插件。部署工具也给仅磁触觉列出了 Network 和 TLS，不能按设备名强行移除 |
| 深度相机 | 24 | 41.38 MiB | SDK 3.3.0、清单、许可、Multimedia、媒体插件和解码器。依 [深度 SDK 固定清单](../tools/depth_sdk.psd1) 校验根目录与 SDK 子目录两份解码器 |
| 磁触觉传感器 | 1 | 0.13 MiB | Qt SerialPort |
| 触觉手套 | 2 | 0.35 MiB | 手套 SDK 和 Third-Party-Notices.txt。手套模型与映射位于模块的内嵌资源 |

### 正式交付前的验收范围

- 重新构建两版完整 Release 和 Debug，更新 [主窗口冒烟测试](../tests/PortSmokeTests.cpp)、[触觉界面测试](../tests/TactileVisualizationTests.cpp)、[沙盒准备](../tools/installer/prepare-sandbox.ps1) 和 [沙盒验收](../tools/installer/sandbox-test.ps1)。完整组合跑[既有八组离线专项](TESTING.md)，子集按选中能力验收。检查语言、旧布局、增装初始化、所有命令行入口、升级失败与修复。
- 用正式向导人工勾选，检查空选提示、旧版升级、减装清理、占用与中断、回滚、卸载重装及换 Windows 用户。客户版用同一最终安装器在 Windows Sandbox 和本机 Windows 分别完成安装、卸载和 SHA-256 核对。
- 接实物验证相机流、测量和录制，磁触觉串口与置零，手套 USB 及其驱动、拔插与重连，三设备共用时的端口互斥、录制中退出和未选硬件不被打开。本次未进行这些操作，未把手套驱动作为试验包内容。
- 本机试验编译器日志显示 `Non-commercial use only`。正式对外交付前核对打包环境的授权，见 [Inno Setup 厂商说明](https://jrsoftware.org/inno-setup/purchase)。本轮未核实组织持有的授权。

## 本地复查与重跑

本轮记录在 `x64/validation/installation-three-20261227/`，由 Git 忽略。仅调研文档位于 `docs/`。本机保留试验源码、原始日志、摘要与报告。已清理临时安装器、运行库副本和编译中间二进制，相关摘要见 `scratch-binaries.json`。合成数据和重复的 SDK 物料清单文件压缩到 `suite-binary-fixtures.zip` 并逐项验过 SHA-256。

| 相对试验目录的路径 | 可以复查的内容 |
|---|---|
| `results.json`、`inventory.json` | 汇总结果、编译输入与面板归属、源文件摘要。数字编号按相机 1、磁触觉 2、手套 4 相加 |
| `trial.iss`、`wizard/summary.json` | 复选框、文件条件、版本限制、空选校验与控制项状态 |
| `trial.h`、`shell.cpp`、`camera.cpp`、`magnetic.cpp`、`glove.cpp`、`lab_contact.h` | 离屏主程序、模块接口及关联录制试验。最终编译输入和导入表在 `build/` |
| `matrix/Normal/`、`matrix/Customer/` | 各自的 `files.json`、`results.json`、`window-*.json`、`switches.json` 与安装日志 |
| `suites/summary.json`、`extra/Normal-4/glove-sdk-test.txt` | 十种组合的离线专项及额外手套示例数据检查 |
| `edges/negative.json`、`edges/diff-only.json`、`deployment/dependency-plan.json` | 异常用例、清理差集模拟和依赖分组 |

从项目根目录执行。依赖首轮目录 `installation-modules-20261227/build_probe.py` 中的工具链路径和对象列表、两版匹配的 Release 对象、固定 SDK、已准备好的手套运行库和本机 Inno Setup 工具。额外示例检查还用到本机 2.2.0 示例数据。源码变化后要先刷新对象、分组和运动回放适配，旧结果不能代替新一轮验收。下列命令仅构建和运行隔离试验。

```powershell
$lab = 'x64/validation/installation-three-20261227'
$tag = Get-Date -Format 'yyyyMMdd-HHmmss'
python -X utf8 -B "$lab/build.py" "build-$tag"
python -X utf8 -B "$lab/inventory.py" "build-$tag" "inventory-$tag.json"
python -X utf8 -B "$lab/matrix.py" "build-$tag" "matrix-$tag"
python -X utf8 -B "$lab/suite.py" "matrix-$tag" "suites-$tag"
python -X utf8 -B "$lab/suite.py" "matrix-$tag" "extra-$tag" Normal-4 --examples
python -X utf8 -B "$lab/edge_cases.py" "matrix-$tag" "edges-$tag"
python -X utf8 -B "$lab/switches.py" "matrix-$tag"
python -X utf8 -B "$lab/deployment.py" "matrix-$tag" "deployment-$tag"
python -X utf8 -B "$lab/wizard_check.py" "wizard-$tag"
python -X utf8 -B "$lab/check_results.py" $tag
```
