# 工作台模块维护

主工程按模块组合编译单个工作台 EXE。正常版支持三项，客户版支持深度相机和磁触觉。安装器在 [按模块安装](MODULAR_INSTALLATION.md) 所列的组合中部署一套匹配的程序、运行库和许可。

## 从哪里开始改

| 功能 | 模块入口 | 变更范围 |
|---|---|---|
| 深度相机 | [DepthCameraModule.cpp](../sensors/modules/DepthCameraModule.cpp)、[DepthCameraCommands.cpp](../sensors/modules/DepthCameraCommands.cpp) | 统一管理深度、RGB、点云、ToF、设备管理、测量采集和同一个成像会话。正常版的运动显示、录制、分析也归相机。实际算法和采集仍在原有相机源文件中 |
| 磁触觉传感器 | [MagneticTactileModule.cpp](../sensors/modules/MagneticTactileModule.cpp) | 默认串口接入、Windows 端口变更、停采和磁触觉面板。SDK 负责协议、识别、置零和显示点计算，工作台管理历史和渲染 |
| 触觉手套 | [TactileGloveModule.cpp](../sensors/modules/TactileGloveModule.cpp)、[GloveContact.cpp](../sensors/modules/GloveContact.cpp) | 独立窗口、停靠面板、采集与录制回放、只读接触数据。仅参与正常版编译 |
| 工作台 | [main.cpp](../main.cpp)、[SensorMainWindow.cpp](../SensorMainWindow.cpp)、[AppSettings.cpp](../AppSettings.cpp) | 组合允许的模块、布置面板、通用菜单、语言、布局和启动配置。主窗口兼容接口供现有验证逻辑使用，缺少对应模块时返回空指针 |

改某个设备的按钮、算法、协议时优先改它自己的实现。新面板在相应模块的 `panels()` 中登记位置和默认显示方式，新增菜单操作在 `addActions()` 内连接，标题在 `retranslate()` 内刷新。保留既有对象名、翻译上下文和配置键。新增源文件同步更新主工程、filters 及对应的 MOC 或 RCC 条目。手套的源文件、资源和 SDK 部署都要限定正常版。

## 组合与生命周期

1. [WorkspaceModule.h](../sensors/modules/WorkspaceModule.h) 定义模块集合与公共操作。默认构造函数使用本次编译的全部模块。内部入口 `SensorMainWindow::createForModules` 拒绝空集合、未知位和版本不支持的模块。安装器勾选对应 `DctsModuleMask`，相机、磁触觉、手套的位值分别为 1、2、4。
2. 主窗口拥有模块，模块负责创建和释放各自的面板。保持原来的键盘焦点顺序和“视图”菜单顺序。两个触觉面板共存时手套初始隐藏，单独启用手套时直接显示。深度图和点云共用一个标签区域，原视频在下方。
3. 完整版继续使用 `workspace/geometry`、`workspace/state` 和 `workspace/presets`，状态格式版本仍为 1。安装或测试的子集使用 `workspace/modules/<掩码>/` 下的相同键。安装器另外记录 `workbench-modules.ini`，修改文件不能开启未编译的代码。
4. 普通启动显示窗口后调用 `startDevices()`。磁触觉只尝试一次默认串口。相机模块维护原有 USB 定时扫描和自动接入条件。手套沿用原有面板显示与采集策略。离线测试设置 `RV_TEST_OFFLINE_ONLY=1`，使用临时配置，不能据此判定硬件接入成功。
5. 关闭前由 `prepareClose()` 协调异步停止。相机等待测量写入、调参、预览和 SDK 各自结束，收到完成信号后再次请求关闭。通过后保存布局并停采。销毁时先释放运动分析等订阅者，再释放相机会话，随后释放手套和磁触觉面板。

## 跨模块数据

- 相机运动分析仅使用 [ContactTimeline](../sensors/shared/ContactTimeline.h)。[工作台](../sensors/modules/WorkspaceModule.cpp) 同时启用相机、手套时才注入读取器工厂。独立运动回放和验证程序也使用同一个判断。每个回放窗口拥有自己的只读读取器。手套负责解码、零点、映射和时间筛选。关联功能不启动手套采集，也不改变两台设备的时钟。
- [共享目录](../sensors/shared/) 中的 PLY 读取、力值、绘制与投影代码不打开设备。相机机身显示共用 PLY 解析，磁触觉和手套共用力值与绘图工具。磁触觉串口帧和手套录制帧仍各自独立。
- [相机专项入口](../tests/CameraValidation.cpp) 负责实机授权条件、临时设备配置和独立回放验证。改入口时保留离线拒绝实机、版本限制、显式授权和设备身份校验。

## 回归检查

在仓库根目录使用已经构建并部署 Qt 的开发版执行以下示例。客户版改用 `x64/Customer/Release/触想工作台.exe`。Debug 同步修改配置和路径。使用 Windows 原生 Qt 平台运行窗口与串口消息测试。

```powershell
python -B tests/test_workspace_dependencies.py
$output = 'x64/validation/modules-' + (Get-Date -Format 'yyyyMMdd-HHmmss')
python -B tools/run_offline_tests.py --configuration Release --qt-root 'E:/Qt/6.11.1/msvc2022_64' --output $output --executable 'x64/Release/触想工作台.exe' --local-runtime --flags workspace-modules-test
```

第二条仅运行模块专项。去掉 `--flags workspace-modules-test` 可运行默认八组。正常版覆盖七种非空组合，客户版覆盖三种，并拒绝四种含手套的选择。测试执行两次启动请求、菜单及面板检查、语言切换、预设恢复、关闭后重开和对象释放。共享成像或交互变更还应按[测试说明](TESTING.md)复测推理、录制回放与实际设备。

安装器另用各组合独立的 EXE 核对运行依赖、未装模块、升级、修复、减装和卸载。详见 [按模块安装](MODULAR_INSTALLATION.md)。
