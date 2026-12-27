# 触想工作台两模块试验记录（首轮归档）

> **本页仅保留第一轮的试验条件、对照数据和复现方式。** 现行方案见 [三模块调研与后续实施清单](MODULAR_INSTALLATION.md)。正常版已确定手套可独立勾选，客户版保留相机和磁触觉。本页关于三份主程序、三选一以及手套待定的建议均已被第二轮结论取代。

2026-12-27 · Windows x64 · 工作区版本 1.2.2 · 本文记录方案和离线试验，现行安装器尚未启用模块选择。

**可以做成一个安装器、三种选择、一个工作台快捷方式。** 建议每个发行版本沿用自己的安装器和 AppId。安装者选硬件模块，无需了解 RGB、ToF、解码器或串口驱动。后续改界面时优先把相机和磁触觉的创建、启停、销毁分开。等模块稳定，再把同一份主工程按三种组合构建，由安装器选装其中一份主程序和相应依赖。

| 安装向导中的选择 | 可用功能 | 不应发生的行为 |
|---|---|---|
| 仅安装深度相机 | 深度图、RGB 原视频、点云、深度保存、相机设备管理与登记、测量采集。正常版已有的 IMU、调平、三路录制随相机走 | 不创建磁触觉面板，不枚举、尝试连接或重连磁触觉串口 |
| 仅安装磁触觉传感器 | 串口连接、型号识别、置零、三维力、曲线、列表与相关设置 | 不加载相机 SDK 和多媒体库，不扫相机 USB，不读相机档案，不显示相机菜单或启动推理 |
| 全部安装 | 同一窗口内提供上述两组功能。深度、RGB、点云共用一个相机会话 | 不重复打开相机，不因某一设备缺席而禁用另一组功能 |

三种选择都保留工作台外壳、语言、渲染、布局与关于。建议首次默认全装以兼容现有体验，重装默认沿用上次选择并允许修改。单个离线安装器需要携带所有可选内容，选装主要改变落盘内容与运行行为，下载大小不会随用户选择变化。

**版本和手套的边界**　本轮把“全部”限定为题述两项。若优先验证这两项，建议先用未启用手套的客户版。正常版目前另外提供触觉手套，它有独立 SDK、录制和回放链路。正式改正常版前需要确认手套独立可选、保留在特定组合还是另行交付。现有正常版升级时不得静默取消原有手套功能。试验未创建手套界面，也未交付手套 SDK。两版保持各自成像权限，客户版仍限两档 48×32 板端模式。模型、Python 工具和研发用分析脚本不随“全部安装”加入。

## 哪些部分已经验证

| 验证层次 | 结果 | 能据此判断什么 |
|---|---|---|
| 现有两版 Release EXE 隔离副本 | 10 个对照符合预期。两版基线和旁放修改版 `DCTS_APP.json` 均返回原始版本信息。每版分别缺少 `CxwlDepthSdk.dll`、`Qt6Multimedia.dll` 或 `Qt6SerialPort.dll` 时，`--edition-info` 均以 `0xC0000135` 退出，未写出报告 | 现有 EXE 对三者均有启动期依赖。旁放配置或少复制 DLL 无法完成拆分 |
| Inno Setup 6.7.3 中文试验脚本 | 只装文本标记和一份选择记录。静默运行时核对向导的三个中文选项和组件勾选状态。三种全新安装、默认选择、三个同目录切换和两个非法参数共 9 个场景符合预期 | 三选一可直接用现有打包工具。全装改仅磁触觉时仍留有 5 个相机标记文件，取消选择不会自动清除旧文件 |
| 真实组件的精简 Qt 窗口 | 正常版、客户版各 3 种组合，6/6 通过。两种单模块分别从链接输入中排除另一模块的专用库和资源，检查导入表、实际已加载 DLL、面板、布局恢复、启动和关闭 | 可实现物理拆分。仅磁触觉目录无深度 SDK、Qt Multimedia、FFmpeg，仅相机目录无 Qt SerialPort。相机页检查同一会话和 SDK 空闲状态 |
| 复用现有离线专项 | 每版仅磁触觉 348 项、仅相机 471 项、全装 819 项。共 20 次专项、3,276 次断言通过，含不同组合重复运行 | 覆盖串口协议、三维显示、渲染、深度恢复与调参协议。测试使用离线输入，未测设备精度或实物采集 |
| 换装计划模拟 | 每版 3×3，共 18 个同版本转换。另测 6 个文件冲突中止和 2 个缺失共享库补装 | 在内存中按清单计算差集，保留未知文件与模拟用户数据。没有执行生产目录删除、真实升级、回滚或卸载 |

试验基于本地 `backup/motion-sdk-3.2.0-20261226`，HEAD 为 `ebd991af76fb`，包含既有未提交修改。已读取两个实际 EXE 的版本，均为 1.2.2、SDK 3.3.0、ABI 3。独立窗口另写了最小入口，复用已有 Release 对象文件，使用 `RV_TEST_OFFLINE_ONLY=1` 和 Qt 离屏平台。它没有编译或替换正式的 `main.cpp` 和 `SensorMainWindow`。试验脚本通过静默参数运行，未手动点击向导，未运行完整八组回归、Windows Sandbox、实机安装或硬件验收。

### 选装对体积的影响

按各组合的 Qt 6.11.1 `windeployqt --dry-run --list relative` 输出、固定 SDK 清单及本机文件实际字节数核算。对相同目标路径校验 SHA-256 后取交集和差集，正常版和客户版本次得到相同的依赖分组。

| 文件组 | 个数 | 未压缩大小 | 典型内容 |
|---|---:|---:|---|
| 两组共用 | 23 | 54.92 MiB | Qt Core、Gui、Widgets、Network、图像和平台插件、TLS、网络信息、软件渲染库 |
| 选择相机才需要 | 24 | 41.38 MiB | 相机 SDK、清单和配套许可、Qt Multimedia、媒体插件、两处 FFmpeg |
| 选择磁触觉才需要 | 1 | 0.13 MiB | Qt SerialPort |

相对全装，仅磁触觉在上述范围可少装约 **41.38 MiB**。仅相机的主要收益是避免无关面板和串口活动。表中不含主 EXE 及其内嵌资源、VC++ 运行库、手套、安装器额外通知和卸载器，不能直接当作成品体积。Qt 部署工具此次给磁触觉也列出了 Network、TLS、网络信息插件，不能按“网络属于相机”整组移除。相机的 5 个解码器分别位于根目录和 `cxwl-depth-sdk/`，两份合计 35.79 MiB。保留两处版本和摘要检查，防止 SDK 与 Qt 解析到不同文件。

## 方案选择

| 路径 | 能做到的程度 | 适用时机 |
|---|---|---|
| 一份 EXE，运行时按配置启用模块 | 改造启动和窗口后，能按选择提供功能。现有导入表要求基础 DLL 仍然在场，代码和资源也仍在 EXE 内 | 模块还在变化、只希望验证交互和后台是否停用时 |
| **同一主工程编译三种组合，一个版本一个安装器** | 两个单模块分别去掉无关的链接库和资源，全装仍用同一个工作台。可复用共享对象和公共安装文件 | **当前两组功能的推荐落地方式**。代价是三份主程序的构建、测试和打包开销 |
| 独立 Qt 模块或插件 | 外壳按实际安装加载，适合模块独立迭代和按需增删。需要定义接口、依赖定位、版本兼容和关闭顺序 | 如果手套等以后也要自由组合，三组已有 7 种非空组合，届时再评估插件化 |

推荐方式沿用一套源代码。每个版本的安装包携带三个互斥的 EXE，目标名都为 `触想工作台.exe`，一次只写一个。三个独立构建目录使用同一源码指纹和版本。安装时按选项写一个可审计的记录，启动时以编译能力为上限。修改记录不能打开未编入的功能。

## 后续改模块时先处理的边界

1. **将安装模块和产品版本分开。** [产品配置](../DCTS_APP.json) 中已有 `tactile/depth/camera`，由 [资源表](../SensorResources.qrc) 编入 EXE。[AppEdition](../AppEdition.cpp) 从资源读取版本、成像档位和测量开关，当前没有按 `modules` 选择安装的逻辑。建议增加独立构建项 `DctsProfile=full|camera|tactile`，与既有 `DctsEdition=Normal|Customer` 组合。安装层仅使用稳定 ID `depth_camera` 和 `magnetic_tactile`，内部 `depth` 与 `camera` 统一归前者。试验中的配置文件只记录选择，不负责授权。
2. **先让主窗口可以缺任一模块。** [SensorMainWindow.cpp](../SensorMainWindow.cpp#L64) 现在启动即创建相机会话、SDK、2.5 秒扫描定时器和各面板。建议把相机和磁触觉分别封装为创建面板、注册菜单、启动设备、请求停止和释放资源的单元。只构造已选单元，`m_docks` 只保存实际对象。相机单元持有唯一的 `RvSessionController`，统一处理原视频、深度、点云、测量、设备管理、IMU 和录制。关闭时仍要等待测量写盘、调参退出、预览结束和 SDK 异步关闭，先销毁页面再释放会话。
3. **检查启动、快捷入口和空模块。** [main.cpp](../main.cpp#L63) 的版本报告直接调用 SDK，启动会拒绝空成像清单，首次配置还会取第一档。仅磁触觉要跳过这些相机路径，过滤 [首次运行设置](../config/first-run-settings.ini) 中的相机项，不写伪默认档。仅相机要跳过 [默认串口连接](../main.cpp#L355)、串口热插拔和扫描。磁触觉在已安装且正常启动时保留首次可见后的单次连接及有效回包置零。离线模式始终禁止开硬件。命令行中的推理子进程、诊断回放、IMU、手套和专项也要在分发前限制，避免绕过菜单。
4. **分开存布局，保留设备资料。** [布局、翻译与退出](../SensorMainWindow.cpp#L300) 当前直接访问两个模块，`updateCameraVisibility()` 还会主动显示相机。按实际面板生成视图菜单并处理空指针，单模块占满工作区。建议按 `workspace/<profile>/` 隔离布局和预设，旧布局只迁移到兼容的全装组合。恢复失败或无可见面板时回退到该组合默认布局。设备、标定偏移、偏好、录制与凭据不参与模块清理。
5. **把共享代码与硬件能力分开。** 正常版 [相机外壳网格](../sensors/motion/MotionCameraBody.cpp#L33) 调用旧版 `TactileMesh`（现为 [PlyMesh](../sensors/shared/PlyMesh.cpp)）的 PLY 读取器，建议提为通用工具。正常版 [运动回放](../sensors/motion/MotionReview.cpp) 关联 [手套录制](../sensors/modules/GloveContact.cpp)，解码最终调用 [动态加载的手套 SDK](../sensors/TactileGloveSdk.cpp#L13)。本次仅相机窗口保留了该映射和读取所需的部分对象，没有使用手套 DLL 或验证联动。正式版缺少手套能力时应同时关闭联动入口和相关依赖，或明确另行提供只读解码能力。不能按 `Tactile*` 前缀一刀切。

## 模块定版后如何制作安装器

### 一、按组合构建和暂存

- 在 [主工程](../Depth%20Camera%20and%20Tactile%20Sensor.vcxproj) 将相机源文件、MOC、`Component_depth.qrc`、正常版 `Component_motion.qrc`、SDK 的 include/lib 和 Prepare/Deploy 目标、Qt Multimedia 一起条件化。磁触觉同理处理串口源、面板、`Component_tactile.qrc` 和 Qt SerialPort。同步维护 filters。保留公共翻译、图标和基础设置。生产构建以主工程为准，不复用试验入口或开发目录的旧对象。
- [构建脚本](../tools/installer/build.ps1#L76) 现有 `Assert-EditionInfo` 和 `Get-DesktopFiles` 要求每份程序都有成像档位和固定相机 SDK。改为按版本和组合核对编译能力。建议 `--edition-info` 增加 `profile`、`modules`，仅磁触觉返回空档位、默认档和 SDK 信息为 `null`、测量关闭，且此路径完全不引用相机 SDK。含相机时继续核对 [固定版本、ABI 和摘要](../tools/depth_sdk.psd1)。把上位机推理、手套与测量可用性分别报告。
- 每个组合使用独立的 `OutDir`、`IntDir` 和全新暂存目录，分别运行 `windeployqt` 并补齐 SDK、VC++ 和许可材料。按规范化的目标相对路径及 SHA-256 合并完全相同的文件。不同内容的同名文件只能在互斥分支出现，否则构建失败。记录所有实际文件，不能直接递归收集日常 `x64/Release`。保留源码指纹、复用暂存复核、模型与开发文件拒绝规则。参见 [打包约定](MODEL_PROTECTION.md) 和 [许可记录](OPEN_SOURCE_LICENSES.md)。
- 每个组合分别保存完整回执，含版本、组合、模块、来源指纹、主程序摘要、文件路径和摘要。安装目录只写本次选中的记录，例如 `installed-modules.json`。缺失或与程序不符时提示修复，不根据残留 DLL 自动开启功能。不要将机器级安装选择存入某个用户的偏好。

### 二、复用 Inno Setup 选择页

[现有 Dcts.iss](../tools/installer/Dcts.iss#L40) 的 `[Files]` 递归复制整份 payload。正式实现要用分组条目取代这行，不能同时保留未加条件的总复制。以下是试验用的三选一结构，安装者选一项，向导列出包含的组件。没有声明 `iscustom`，避免空选或单独拆出 RGB。

```ini
[Types]
Name: "full"; Description: "全部安装（深度相机和磁触觉传感器）"
Name: "camera"; Description: "仅安装深度相机"
Name: "tactile"; Description: "仅安装磁触觉传感器"

[Components]
Name: "core"; Description: "工作台基础组件"; Types: full camera tactile; Flags: fixed
Name: "depth_camera"; Description: "深度相机（深度图、RGB 原视频、点云和测量采集）"; Types: full camera
Name: "magnetic_tactile"; Description: "磁触觉传感器（串口、三维力和曲线）"; Types: full tactile
```

| 文件组 | `[Files]` 的 `Components` 条件 |
|---|---|
| 公共运行库和基础文件 | `core` |
| 相机独占依赖 | `depth_camera` |
| 磁触觉独占依赖 | `magnetic_tactile` |
| 仅相机主程序和记录 | `depth_camera and not magnetic_tactile` |
| 仅磁触觉主程序和记录 | `magnetic_tactile and not depth_camera` |
| 全装主程序和记录 | `depth_camera and magnetic_tactile` |

静默测试分别传 `/TYPE=camera`、`/TYPE=tactile`、`/TYPE=full`。按 [Inno Setup 类型](https://jrsoftware.org/inno-setup/documentation/topic_typessection.htm) 和 [参数规则](https://jrsoftware.org/inno-setup/documentation/topic_setupcmdline.htm)，无自定义类型时原生会忽略 `/COMPONENTS`。试验另加校验，拒绝未知类型和非空 `/COMPONENTS`，避免错误命令悄悄变成全装。将来若改为两个可直接勾选的复选框，再增加自定义类型并在交互和静默两条路径校验至少选一项。保留现有两版独立的目录、AppId、快捷方式与历史迁移处理。

### 三、增减模块与验收

1. 保留同一版本系列的应用身份，重装可用 [UsePreviousSetupType](https://jrsoftware.org/inno-setup/documentation/topic_setup_useprevioussetuptype.htm) 恢复已有选择。旧版没有模块回执时，先识别旧发行版并匹配已知文件清单。找不到可信清单时只建议保留原功能升级，或先走原卸载器后重装，禁止按文件夹名猜测归属。
2. 保存旧安装记录，停采并等待退出，再暂存和核对新文件。按旧清单减新清单计算待移除路径。仅处理可信旧清单中、仍与原摘要匹配的安装文件。共享文件、未知文件、用户配置、登记凭据和录制一律保留。发现同名内容冲突、文件占用或者路径越出安装根目录时停止改装并提示处理。切换前准备可恢复副本，校验新 EXE、依赖及选择记录一致后再完成清理，失败恢复旧组合。若首期没有可靠回滚，可先支持增装，减装走卸载重装并说明配置保留范围。
3. [Inno Setup 组件规则](https://jrsoftware.org/inno-setup/documentation/topic_componentssection.htm) 提醒取消选择不会自动卸掉旧内容。[安装顺序](https://jrsoftware.org/inno-setup/documentation/topic_installorder.htm) 中 `[InstallDelete]` 早于新文件复制，不能把通配删除当作事务。实际换装还需验证升级中断、文件锁和卸载日志的行为。
4. 更新 [沙盒准备](../tools/installer/prepare-sandbox.ps1) 和 [验收脚本](../tools/installer/sandbox-test.ps1#L62)，按组合传入安装参数、选择回执、核对实际文件和 EXE 功能。现有 [整体 UI 测试](../tests/PortSmokeTests.cpp#L1907) 假定四个停靠面板都存在，[磁触觉界面测试](../tests/TactileVisualizationTests.cpp#L509) 也会建立完整主窗口。拆出可按模块运行的断言，并检查未选模块无入口、无错误提示、无后台连接。保留全装的八组专项和现有判定标准。
5. 正式验收覆盖三种新装、旧版升级、原组合修复、六种跨组合切换、卸载及重装。检查安装后换 Windows 用户、旧布局、语言切换、最大化、关闭最后一个面板、设备拔插、录制中退出。客户版按项目要求用同一最终安装器在 Windows Sandbox 和本机 Windows 分别安装、卸载并核对 SHA-256。再用对应硬件验证相机流、点云、测量、串口与置零，检查两种设备同时连接时未选设备确实没有被打开。

本机试验编译器日志显示 `Non-commercial use only`。正式对外交付前核对打包环境的授权情况，可查 [Inno Setup 厂商说明](https://jrsoftware.org/inno-setup/purchase)。本轮未核实组织持有的授权。

## 本地复查

试验、脚本和日志集中在 `x64/validation/installation-modules-20261227/`，由 Git 忽略。保留脚本、日志、报告及临时二进制的摘要。合成的二进制测试数据归入 `suite-binary-fixtures.zip`，试验用程序和运行库副本已清理。下列结果只对应这一轮对象文件，模块改动后要重建并复测。

| 相对试验目录的路径 | 用途 |
|---|---|
| `current/results.json` | 两版原 EXE 摘要、旁放配置和逐个缺 DLL 的退出码 |
| `selection.iss`、`inno-ui/results.json` | 中文三选一、文件条件、非法参数拒绝和同目录残留复现。各 `.log` 的 `LAB verified` 行记录控件实测 |
| `probe.cpp`、`build_probe.py`、`profiles/summary.json` | 离线精简入口、分组链接输入、导入表与六种组合的检查结果 |
| `suites/summary.json` | 通过项目离线运行器复用的专项。各子目录含原始断言 |
| `profiles/dependency-delta.json`、`profiles/plan-changes.json` | 文件级体积差异与同版本切换模拟 |

在本机原有工具链、SDK、本项目两版 Release 对象均可用时，从项目根目录执行。各脚本要求新的输出子目录。无需运行工作台安装器。

```powershell
$lab = 'x64/validation/installation-modules-20261227'
$tag = Get-Date -Format 'yyyyMMdd-HHmmss'
python -X utf8 -B "$lab/probe_current.py" "current-$tag"
python -X utf8 -B "$lab/test_selection.py" "inno-$tag"
python -X utf8 -B "$lab/build_probe.py" "profiles-$tag"
python -X utf8 -B "$lab/run_suites.py" "profiles-$tag" "suites-$tag"
python -X utf8 -B "$lab/dep_delta.py" "profiles-$tag"
python -X utf8 -B "$lab/plan_changes.py" "profiles-$tag" "inno-$tag"
```

参考 [Microsoft 对启动期 DLL 依赖的说明](https://learn.microsoft.com/en-us/cpp/build/linking-an-executable-to-a-dll?view=msvc-170) 与 [Qt 6.11 Windows 部署文档](https://doc.qt.io/qt-6.11/windows-deployment.html)。
