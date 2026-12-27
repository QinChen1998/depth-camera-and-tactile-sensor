# 触想工作台按模块安装

在同一版本的安装向导中选择“全部安装”或“自定义安装”。首次默认全选，自定义时至少选一个设备模块。增减模块或修复时，先退出工作台，再运行同版安装器并选择原目录。向导默认恢复该目录上次安装的模块。每个版本只保留一个工作台入口，单独管理配置和卸载项。

| 模块 | 命令行标识 | 位值 | 正常版 | 客户版 |
| --- | --- | --- | --- | --- |
| 深度相机 | `depth_camera` | 1 | 可选 | 可选 |
| 磁触觉传感器 | `magnetic_tactile` | 2 | 可选 | 可选 |
| 触觉手套 | `tactile_glove` | 4 | 可选 | 无 |

静默安装或更新时可指定 `/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /TYPE=custom /COMPONENTS="depth_camera,magnetic_tactile"`。用 `/TYPE=full` 恢复全部模块。显式列表只接受本版提供的模块，拒绝重复、空列表和仅包含基础组件的选择。

## 程序和文件

- [主工程](../Depth%20Camera%20and%20Tactile%20Sensor.vcxproj) 通过 `DctsModuleMask` 编译所需模块。构建正常版的七种和客户版的三种非空组合。每个安装目录包含一个主程序、一套共用文件及所选模块的 SDK、插件和许可。修改布局、启动参数或安装记录无法启用未编译的模块。实际运行时用 `触想工作台.exe --edition-info` 核对。
- [构建脚本](../tools/installer/build.ps1) 逐个部署和检查各组合，生成 `desktop-imaging.json` 及安装清单。同一路径同一内容只打包一次。安装目录中的 `workbench-modules.ini` 保存版本、模块掩码和文件摘要。相机基础版与 IMU 版共用一个模块，功能由设备能力决定。[SDK 依赖](../SDK_SYNC_CHECKLIST.md) 列出两版需要的输入。
- [安装器](../tools/installer/Dcts.iss) 仅管理清单内的文件，减装时校验旧版文件摘要。遇到被修改的待移除依赖、冲突文件或残留备份时会停止。请保留自己的文件，检查冲突后重试。升级中途失败时恢复原组合。卸载后保留配置和非安装文件。对无模块记录的旧版，仅在原产品已登记的安装目录升级。升级 1.2.1 时会核对并移除旧手套 Python 采集文件和旧版相机许可审核记录。其他旧版本的待减装文件若无法确认摘要，请先核对并备份，再安装同版全部模块，随后重跑安装器选择需要的模块。

## 构建与验收

正常版和客户版均用 Inno Setup 6.7.3 的 `ISCC.exe` 编译安装脚本。客户运行安装包无需安装编译器。[随附许可](https://jrsoftware.org/files/is/license.txt)允许商业应用，须保留原有版权标记和网址。作者[鼓励商业用户购买许可](https://jrsoftware.org/inno-setup/purchase)，并明确购买自愿。当前两版使用随附许可。升级编译器时应复核对应版本的许可。

按[安装包构建说明](MODEL_PROTECTION.md#当前安装包) 为两版各使用一个全新目录。加 `-WithValidationInstaller` 可另外生成用于本机隔离验证的安装器。运行下列命令时，`$work` 指向相应版本的构建目录。

```powershell
python -X utf8 -B tools/installer/test_modules.py "$work" --with-suites
.\tools\installer\prepare-sandbox.ps1 -BuildDirectory "$work"
```

本机脚本使用相同载荷和模块逻辑，测试安装器仅允许写入指定的临时子目录，无需提权，不创建注册表卸载项和快捷方式。覆盖全部初装、任意组合间切换和同组合重装，校验实际文件及摘要、未安装模块、修复、占用、回滚、卸载和用户文件保留。Windows Sandbox 使用交付安装器，另测安装项、快捷方式和模块增减。可给 `prepare-sandbox.ps1` 增加 `-LegacyInstaller` 和同版 1.2.1 安装器路径，安装器旁须有对应 `.exe.sha256`。沙盒会加测直接升级到仅磁触觉、旧文件修改保护及再次卸载。隔离版安装器仅供测试，不随产品交付。

---

## 历史调研与试验

以下为正式实现前的原型、当时的 SDK 版本和测量结果。当前构建、命令与验收以上文为准。

2026-12-27 · Windows x64 · 工作区 1.2.2 · 第二轮，含触觉手套

**按用户可独立使用的设备功能划分，现有三组已经覆盖工作台。** 正常版提供深度相机、磁触觉传感器、触觉手套。客户版仅提供深度相机、磁触觉传感器。每版沿用自己的安装器、应用标识和一个工作台快捷方式。向导提供“全部安装”和“自定义安装”，自定义时至少勾选一项。建议新装默认全选，已有安装默认沿用上一次选择。

调研阶段用隔离试验程序验证了正常版 7 种、客户版 3 种组合。下文的安装数据和对象清单记录当时的原型。随后完成了[工作台内部的源码解耦](WORKSPACE_MODULES.md)，当前正式安装器仍无选择页。首轮仅验证相机和磁触觉，原始对照与历史方案见 [首轮记录](MODULAR_INSTALLATION_TWO_MODULES.md)。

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

调研时核对了 [主工程](../Depth%20Camera%20and%20Tactile%20Sensor.vcxproj) 的 85 项 C++ 编译输入（其中 12 项测试）、5 份资源清单、[启动入口](../main.cpp)、[工作台面板与菜单](../SensorMainWindow.cpp) 和安装脚本。按这些入口没有发现需要单列的第四个设备模块。

- **配置名称容易误读。** [DCTS_APP.json](../DCTS_APP.json) 里列的 `tactile / depth / camera` 把深度和原视频分开，且没有列手套。[AppEdition.cpp](../AppEdition.cpp) 读取 [嵌入资源](../SensorResources.qrc) 中的版本、成像档位和测量开关，没有用这三个字符串控制安装。正常版的五个主面板中有三个共享相机会话，另两个分别是磁触觉和手套。客户版去掉手套面板，保留两档 48×32 板端成像和测量采集。
- **另有一种可用的相机。** [测量采集](../README.md#L66) 支持 RV1103，也能调用本机另装的 Orbbec SDK v2 使用 Gemini 335。后者是测量来源，仍归深度相机。只为 Gemini 用户单独交付采集工具时才值得再拆。
- **离线分析有独立入口。** [IMU 与 RGB-D](MOTION_RGBD.md) 及 [视觉惯性 SLAM](SLAM_OFFLINE.md) 使用相机录制。正常版可通过 `--motion-offline` 单独打开，暂归相机。若将来需要给完全不装相机的分析人员使用，可再评估独立工具。[运动分析](../sensors/motion/MotionReview.cpp#L25) 和 [SLAM](../sensors/motion/MotionSlam.cpp#L45) 在安装构建中限制外部脚本，本次只验证页面与录制关联。工程调参、各成像方案、模型、Python 研究工具、历史控制程序和单独的 SDK 示例均不新增安装选项。
- **相机与手套的关联属于组合功能。** 两者都装时显示“关联手套”并按时间读取手套录制。相机单装保留自身回放，手套单装保留自身录制回放。磁触觉无须参与。

## 手套独立安装需要改什么

建议将第一轮的“每种组合编一份主程序”调整为 **每版一份工作台主程序，按选择加载设备模块 DLL**。两版分别构建外壳和允许的模块。这样正常版只维护相机、磁触觉、手套三个模块目标，客户版只构建前两个，避免为 7＋3 种选择分别维护主程序。所有组合仍要回归测试。

当前的 `--glove-only` 和 `--glove-offline` 已能单独开手套窗口。首轮拿两版原 EXE 的隔离副本做过对照，单独移走 `CxwlDepthSdk.dll`、`Qt6Multimedia.dll` 或 `Qt6SerialPort.dll`，连 `--edition-info` 都会以 `0xC0000135` 退出。主程序的启动依赖仍须拆开。参见 [Windows DLL 链接方式](https://learn.microsoft.com/en-us/cpp/build/linking-an-executable-to-a-dll?view=msvc-170)。

### 源码解耦进度

以下进度对应隔离原型之后的工作台源码。当前仍按版本构建一个 EXE，安装脚本和用户界面保持原样。后续修改设备功能时可直接参照[工作台模块维护](WORKSPACE_MODULES.md)。

1. [主窗口](../SensorMainWindow.cpp) 按版本组合模块。相机拥有共享会话、扫描、菜单和异步关闭流程，磁触觉负责默认串口与设备通知，手套管理停靠面板及独立回放。
2. 工作台按模块登记的面板布置窗口。完整组合继续使用原配置，内部子集使用隔离的布局与预设。手套只有在与磁触觉共用左列时才默认隐藏。
3. [运动分析](../sensors/motion/MotionReview.cpp) 依赖可选的[只读接口](../sensors/shared/ContactTimeline.h)。[手套模块](../sensors/modules/GloveContact.cpp) 提供录制解码和按时间取样。只启用相机时不创建关联控件。
4. [PLY 解析](../sensors/shared/PlyMesh.cpp)、力值与共用绘图工具移入共享目录。手套不再引用磁触觉串口帧，相机不再引用手套录制实现。
5. 版本信息中的 SDK 和成像字段已由[相机模块](../sensors/modules/DepthCameraCommands.cpp) 提供。正式允许不装相机时，还要处理无 SDK、空档位、首次增装时的默认偏好、全部命令入口的可用性和 [START_RELEASE.cmd](../START_RELEASE.cmd) 的依赖检查。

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

**SDK 版本需要单独看。** [手套 SDK 加载](../sensors/TactileGloveSdk.cpp#L13) 以应用目录为基准，USB 和 TGLV 解码都依赖 `cxwl-glove-sdk/CxwlGlove.dll`。本轮实测运行库为 2.1.0（ABI 2），旧脚本 `tools/touchglove/prepare_sdk.ps1` 当时仅接受 2.0.0 和 2.1.0。2.2.0 只提供额外的示例录制和映射数据。如后续升级手套 SDK，应单独更新检查和重测，不能据此认定新版 DLL 已适配。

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
- 本机试验编译器日志显示 `Non-commercial use only`。后续对随附许可和厂商说明的核对结果见[构建与验收](#构建与验收)。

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
