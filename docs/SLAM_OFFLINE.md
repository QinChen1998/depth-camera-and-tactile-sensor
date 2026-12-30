# 离线视觉惯性 SLAM

正常版的独立离线窗口提供「视觉惯性 SLAM」页。所有输入均来自本地文件。可在同一段录制中对比四种方法，查看位置、姿态、三维地图和重定位。未验证 MicroRGBD 实物的外参、曝光同步或定位精度。算法可以使用同一录制中较晚的图像，运行时间不能直接换算为在线延迟。

SDK 3.4.0 的 SYN1 录制使用板端时钟和明确的 RGB、ToF 配对序号。48×32 深度只参与相应的完整组。RGB 30 Hz 中间帧仍可参与视觉跟踪。下文按主机到达时刻估算偏移和最近邻配对的说明仅适用于独立流录制。

## 打开和回放

1. 拍摄实景时请启动 [START_RELEASE.cmd](../START_RELEASE.cmd)，按[实机录制步骤](MOTION_RGBD.md#正常版实机录制)保存，点击「SLAM 轨迹」。独立离线脚本无法拍摄。
2. 已有录制可从「文件 → 录制回放与 SLAM…」或 [START_MOTION_OFFLINE.cmd](../START_MOTION_OFFLINE.cmd) 打开 `session.json`，再点击「SLAM 轨迹」。核对左上角的「实机录制回放」或「模拟录制回放」。独立脚本设置 `RV_TEST_OFFLINE_ONLY=1`，相机插着也不会采集。模拟文件无法恢复实际手持动作。
3. 开发版点击画面中央的「计算四种轨迹」，结果写到录制目录旁的新 `Slam_…` 目录并自动加载。「四方案对比…」可另选保存位置。计算使用本地 Python、NumPy 和 OpenCV，支持取消。只有 RGB 和 IMU 可用时按钮为单方案计算。打开已有结果无需 Python。重新打开同一份录制时，程序会核验并恢复上一次成功加载的结果，也可用「打开结果…」指定匹配的 `slam.json`。
4. 用上方时间轴、暂停或逐帧操作定位到目标时刻。左键拖动旋转，滚轮缩放，双击复位。切换「运动轨迹」「三维地图」「轨迹叠加」。宽窗口可单击右侧图例切换方案。
5. 已有配套结果时也可运行 `.\START_MOTION_OFFLINE.cmd "<录制目录>\session.json" "<结果目录>\slam.json"`。旧分析页继续使用 `analysis.json`。

「复核并修正时差」默认关闭。若怀疑视频解码有固定延迟，先保持关闭运行一次，再勾选后重新比较。查看提示中的实际调整量、轨迹是否中断、是否分图及尺度是否一致。切换录制会清除该选项和所选标定。两次结果分目录保存。

三维地图使用通过校验的原生 ToF 测点或稀疏视觉路标。高分辨率 RGB 有助于跟踪纹理，不能直接提供每个像素的实测距离。若深度和惯性尺度冲突，融合方案可能只剩视觉路标。可以切到 RGB-D 检查深度方案。仅静置或原地旋转时，RGB＋IMU 可能无法估计米制位移。

窗口上的百分比表示获得米制位姿的 RGB 帧占比。左下角显示地图内的跟踪状态和当前约束来源。金色标记表示回环，珊瑚色标记表示通过验证的跨段重定位。丢失时不画相机，不在轨迹缺口连线。没有共同起始帧的轨迹不做绝对位置叠加。不同地图的局部原点没有可直接比较的物理关系。

右下角「跳到关键时刻…」列出所选方法的分段起点、每次丢失的首帧、回环和重定位。选择后回放暂停在对应 RGB 帧。大窗口图例下方的细线表示各方法的位姿覆盖，白色游标表示当前时间。即使帧覆盖达到 100%，中途重新起段也可能产生多张互不连通的地图，建议同时检查分段和地图数。

### ToF 安装方向

SDK 3.4.0 的参考投影对应 ToF 相对 RGB 顺时针 90°。角度只用于检查外参适用范围。实物方向为 0° 或未知时仍能录制三流、回放原始数据和检查 IMU，SLAM 界面仅运行 RGB + IMU，命令行使用 `--mode vio`。旧版实机录制未声明安装方向时同样处理。模拟样例保留原来的参考几何。不要通过修改会话文件或旋转显示画面替代标定。即使角度一致，参考投影精度仍需用实物标定板核对。

## 四种方法

| 选择 | 主要输入和尺度 | 数据缺失时的行为 |
| --- | --- | --- |
| RGB + IMU，`vio` | 单目特征轨迹、陀螺仪旋转和加速度。用视觉位移与惯性位移的二阶差分约束米制尺度 | 无安装旋转、无可靠零偏、缺少有效 IMU、平移视差或运动激励不足时保留空帧。无法建立独立尺度时整段不输出米制位姿 |
| RGB-D，`rgbd` | 由原生 ToF 支持的地标，通过双向光流、PnP 和重投影检查估计运动 | 允许在相邻深度帧之间跟踪 RGB。距离上个可用深度锚点达到 200 ms 或视觉跟踪失败时重新初始化 |
| RGB-D + 陀螺仪，`gyro_depth` | 复用原生深度观测，快转时用陀螺仪预测特征的搜索起点。双向光流和 PnP 校验后融合旋转并重算平移 | 无可靠 IMU、旋转相差至少 4°或平移改变量至少 5 cm 时沿用视觉估计。预测本身不能产生位姿 |
| RGB + IMU + ToF，`hybrid` | 优先使用受原生 ToF 约束的视觉窗口。每个窗口至少需 4 张有可靠测量支持的图像。若有独立惯性尺度且一致，按 80% 深度、20% 惯性融合 | 深度无效时可用独立视觉惯性轨迹。惯性尺度不可观测时可用可靠深度恢复尺度。缺少安装旋转时回到 RGB-D。交接需要连续的相对运动，不直接拼接两个绝对原点 |

对小幅运动，先按原有的双向光流、PnP 内点比例、空间分布、重投影和位姿范围判定。已通过的局部深度跟踪步若内点光流的第 80 百分位小于 2 像素，再按残差迭代降低离群点的权重。用重投影噪声与光流量级之比控制旋转、平移的正则化强度。只有代价下降且仍有足够分散的内点才采用新估计。弱纹理或很慢的运动仍可能低估位移。

当单步光流的第 80 百分位不超过 0.8 像素时，可另用 15 秒内的参考关键帧直接匹配当前图像，以减小连续累积误差。参考帧必须重新通过几何和光流检查。它不能延长最近有效深度的 200 ms 时限，也不能跨断点恢复位置、覆盖中间的陀螺仪更新或改变回环验证。相机静止与否不由测试模式指定。超时、失跟、遮挡时仍按原有规则处理。

仅使用满足有效掩码、信号质量、径向距离与 XYZ 一致性检查的测点。不同深度表面间不跨边界补点。深度与惯性尺度偏差超过 15% 时排除冲突帧或窗口，所有可比窗口均冲突时只保留独立视觉惯性结果。`rgbd` 与 `gyro_depth` 是独立的对照，仍能暴露原始深度偏差。门限用于实验筛选，不能检出共同偏差和所有多路径回波。

小于 15% 的系统性偏差也可能累积。融合方案另取互不重叠、能独立从加速度估计尺度的窗口，要求运动拟合相关系数至少 0.90，深度相对离散度至多 0.08。至少有 8 个合格窗口才检查整段偏差。深度与惯性尺度的对数比中位数绝对值须超过 ln(1.05)，至少 75% 的窗口偏向同一侧，且前后半段对惯性尺度图的偏差均同向超过 ln(1.04)，才判定持续冲突。此时整段融合轨迹沿用单目惯性结果，建图也排除深度。短录制和运动激励不足时只能依靠局部检查。

在 `slam.json` 的 `timing.scale_agreement` 查看所用窗口数、比例和判定。`persistent_scale_conflict` 表示持续冲突，`insufficient_independent_scales` 表示证据不足。冲突无法确定哪一侧有误，需复核距离、加速度标度、外参与时钟。若两路都存在偏差，回退后仍可能产生误差。

深度方法共同筛查临时遮挡。每条原生测量射线比较当前光学 Z 与前后各 0.85 至 1.60 秒内的中位数。两侧需都有连续数据且距离接近。若当前值比两侧都近 30% 以上且至少相差 10 cm，标为可疑。单帧至少 6 个可疑测点才开始排除，可疑比例达到 40% 时整帧停用。全程不拿历史距离填补当前帧。此方法依赖未来帧，快速经过静止的近物也可能被误判。`--raw-depth` 可关闭这项筛查以做对照，其余质量和尺度检查保持启用。

## 从命令行运行

使用带 NumPy 和 OpenCV 的本地 Python。桌面程序优先读取 `DCTS_MOTION_PYTHON` 绝对路径。SLAM 不需要手或物体识别权重。下列 PowerShell 命令从项目根目录执行，先改成已有录制和本地解释器的路径。

```powershell
$env:RV_TEST_OFFLINE_ONLY = '1'
$env:DCTS_MOTION_PYTHON = (Get-Command python.exe).Source
$py = $env:DCTS_MOTION_PYTHON
$rec = 'D:\Recordings\example'
$out = Join-Path $PWD ('x64/validation/slam-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
& $py -B -E -s -X utf8 tools/motion_lab/slam.py $rec --output "$out/compare"
& $py -B -E -s -X utf8 tools/motion_lab/slam.py $rec --output "$out/mono" --mode vio --strategy local
& $py -B -E -s -X utf8 tools/motion_lab/slam.py $rec --output "$out/timing" --refine-clock
```

- `--mode all` 为默认值。单个方法可取上表中四个英文标识。`--mode vio` 不打开 `tof.bin`，仍要求完整、可信的工作台 schema 1 头和索引，包含三路计数及 ToF 索引的字节范围。桌面回放仍需完整三路目录。纯单目 ASL 数据用下文的 EuRoC 入口。
- `--seconds N` 限定开始的 N 秒。每次处理 3 至 5,400 帧 RGB，避免无限累积特征历史。`--no-loops` 可关闭回环和重定位，保留各段独立里程计。
- `--strategy long` 选长窗口，用于持续可见、纹理稳定的场景。`--strategy local` 使用重叠短窗口、共同观测和尺度图，只有连到可靠米制锚点的窗口才可获得尺度。`auto` 默认先看长窗口实际定位帧数。若低于有效惯性覆盖的 85%，比较两条路径的定位帧数。选择过程不看 ToF 或真值。
- 已有零偏优先。无可用零偏时，先寻找图像与 IMU 共同支持的静止区间。若找不到且时长至少 10 秒，取前 30 秒以内的数据，按两视图本质矩阵给出的旋转估计陀螺仪零偏。只有多时段几何支持充分、方向可观、留出区间的误差显著下降时，才重新积分和跟踪。临时的零偏初值不用于输出位姿。`--static-only` 可禁用运动初始化。该选项不影响已有标定和正常跟踪。
- 短窗口可用互不重叠的时间区间拟合和检验小量陀螺仪零偏修正。已有米制轨迹末端可通过最近帧三角化延续至多 6 秒。每帧须重新观测到足够的同一批特征，通过视差、分布和重投影检查。初次估计受近处错误匹配干扰时，保持旋转固定，最多抽取 96 组三点估计位移并重新拟合。最终仍需至少 20 个内点，且达到原始对应点的 55%。无图像证据时停止。
- `--calibration <文件>` 显式指定本次分析的参数。窗口「联合标定…」用于选择该文件，再次点击可清除。没有参数文件时使用录制中已校准的安装旋转和可用零偏，未提供杆臂或逐行读出时间时默认取零。

### 时间和坐标约定

RGB 使用主机解码时刻，IMU 和 ToF 分别保留板端时钟。两个传感器分别与 RGB 建立到达延迟中位数模型，不使用 ToF 推断 RGB 和 IMU 的时间关系。若两路偏离各自中位数的 P95 之和超过 30 ms，禁用受影响的配对。此项检查无法识别未知的固定曝光延迟。深度配对还要求模型时间差不超过 25 ms、回调到达时间差不超过 120 ms，同一深度帧至多配一次。

`--refine-clock` 在已有有效安装旋转、陀螺仪零偏及连续 IMU 的前提下，复核剩余的固定时差。仅使用开头至多 30 秒、1,200 帧的图像及惯性数据，至少约 8 秒。以不使用陀螺仪预测的双向光流获得同名点。对同一组帧对，在正负 150 ms 范围内调整 IMU 查询时刻，比较扣除旋转后的对极几何误差。不同候选共用测点，遇时间断点不跨段。每两个连续的 2 秒区间分别用于估计与复核，另比较前后半段的粗估计。只有两个集合都显著改善、极小值明确、复核偏差不超过 3 ms 且新积分覆盖不低于原来的 95% 时才应用。时钟漂移、低纹理、运动激励不足和多解可能导致拒绝。1 ms 搜索步长无法证明实际同步精度。

修正只作用于本次使用 IMU 的方案，纯 RGB-D 和 ToF 配对不变。`diagnostics.json` 的 `clock_refinement` 包含判定原因和候选值。`slam.json` 的 `timing.clock_refinement.applied_ms` 表示本次增量，正值表示向晚查询。`timing.alignment.offset_ms` 为最终有效偏移，`rig` 继续保留原参数。未开启时不生成复核字段。应用后仍需用独立的标定和录制核对。

沿用 [SDK 光学模型](../assets/camera/tof_to_rgb_sdk330.json)，只对工作台 SDK 图像做一次水平镜像，恢复到光学像素方向。相机坐标为右、下、前，距离为米。位姿旋转将 RGB 光学系转到所在地图坐标系，位置是相机光心。所有 `wxyz` 分量按实部在前排列。显示模型、调平和渲染旋转不改变数据。

IMU 时间无效、饱和、序号或代次变化、连续样本时间差超过 5 ms 都会切断惯性积分。RGB 序号缺口、时间倒退、重复或间隔超过 150 ms 切断跟踪。逐行读出补偿覆盖的整个时间区间必须处于同一有效 IMU 段。采样单位见 [IMU 与 RGB-D 交接](MOTION_RGBD.md)。

### 输出与回环

每次写入新的 `Slam_…` 目录。全部完成后才把临时清单原子改名为 `slam.json`。取消或异常退出遗留的未完成目录不能回放。加载时核对会话头、原始帧编号、时间、深度配对、统计、位姿与地图摘要。会话摘要不覆盖每个原始二进制载荷，原始文件应成套保持不变。

| 文件 | 用途 |
| --- | --- |
| `slam.json` | 录制身份、模拟和缺口标记、时间稳定性、安装参数、各路覆盖率与地图统计 |
| `diagnostics.json` | 视觉窗口、拒绝原因、实际采用的尺度、运动初始化、零偏留出检验、陀螺仪引导成功和挽回的匹配数、几何延续帧 |
| `<方法>/trajectory.csv` | 每个 RGB 时刻的位姿、计量单位和分段。`local_x_m` 等列保留图优化前的局部位置 |
| `<方法>/poses.jsonl` | 播放器逐帧数据。`lost` 的位姿为空。`tof_seq` 只标记时间配对，是否实际参与估计另看 `method` 和诊断 |
| `<方法>/links.json` | 关键帧和通过双向验证的回环、重定位约束，含二次确认帧与约束残差 |
| `<方法>/map.ply` | 仅最大连通地图，8 mm 体素，每格至少两个样本。原生 ToF 和三角化估计地标分开，缺少可用点时不生成。体素数上限 500,000 |

`segment` 表示连续跟踪段。`component` 表示图优化后的连通地图，允许多个段共享同一地图。关键帧先检索外观，再做双向 ORB 匹配、单应性、光流和 3D 几何检验。两次查询必须给出一致的变换。累计路程较长时，超过 22 cm 的修正还需两对有基线的不同视角、更强的双向支持和更小的残差。图优化按相对位姿约束分配修正，跨段合并后不补写丢失的帧。

图优化按关键帧间实际使用的方法给相对运动加权。全程由深度约束尺度的惯性边使用 0.001 rad 和 0.002 m 归一化旋转、平移残差。包含单目惯性区间的惯性边采用 0.001 rad 和 0.004 m，其余里程计边采用 0.003 rad 和 0.002 m。以上是实验权重，不能当作传感器精度或估计置信区间。

### 遮挡后的重定位

恢复局部位姿、把两个连续段连到同一地图、验证较远的回环是三个独立事件。主回环未能连接相邻段时，单目惯性和融合方法可用 OpenCV 的 SIFT 做额外验证。没有 SIFT 的环境仍使用原有双向 ORB 检索。`links.json` 中新增约束的 `verification` 说明采用的验证方式。

| 标记 | 验证方法 |
| --- | --- |
| `multiview_imu_checked` | 仅检查边界间隔至多 2.5 秒、未跨图像时钟断点且 IMU 有效连续的缺口。分别向两侧已跟踪的图像追踪特征并三角化。两边各自估计 PnP，正反向平移闭合误差最多 35 mm，旋转误差最多 1°。另取一对不同视角复核 |
| `multiview_delayed` | 边界缺少重叠视野时，搜索缺口前后各至多 12 秒的关键帧。两次独立双向估计各需至少 60 个内点和足够的位移基线。根据两段已有轨迹倒推到遮挡边界的相对运动，重新与 IMU 核对 |
| `multiview_return` | 地图已连通以后，按第一次优化的位置查找跨段远距离返回。用原始局部位姿及两对新观测重新验证。每次求解至多复核 16 对，最多为每个连通地图增加一条约束 |

前两种检查利用缺口两侧各至多 0.6 秒的实际运动和连续 IMU，在消去初速度和恒定重力误差后估计缺口位移，仅用于拒绝矛盾的视觉结果。缺口中不插值，不把 IMU 预测作为地图连接约束。恢复后的第一帧可能远早于确认回到原地图的时刻。长遮挡、视野完全不重叠、运动模糊或重复场景仍可能导致独立分图或错误匹配。

## 棋盘格和静置检查

以下工具只读取录制，既不修改设备和工作台设置，也不自动应用结果。

```powershell
New-Item -ItemType Directory -Force -Path $out | Out-Null
& $py -B -E -s -X utf8 tools/motion_lab/calibrate_slam.py --print-target --output "$out/board.svg"
& $py -B -E -s -X utf8 tools/motion_lab/calibrate_slam.py $rec --output "$out/rig" --seconds 30
& $py -B -E -s -X utf8 tools/motion_lab/calibrate_slam.py $rec --output "$out/still" --still --seconds 30
```

- 棋盘格和静置分析分别选用相应录制。默认 A4 横向，9×6 个内角点，20 mm 方格。按实际尺寸打印并实测 100 mm 标尺和格长。参数 `--columns`、`--rows` 指内角点数，`--square-mm` 填实测边长。
- 固定平整标靶，保持完整可见，在不同位置和距离做有加减速的多轴转动和平移。单轴、匀速、反光、远处小标靶、运动模糊或时钟异常都可能使结果不可靠。静置噪声分析另用稳定、连续且尽量长的录制。
- 检查报告 `report.json` 包含留出视图重投影、旋转与时差、逐行读出时间、杆臂以及加速度零偏估计。比较互不重叠区间的结果，杆臂差达到 25 mm 时拒绝。
- 静置分析首先检查中位采样间隔的 ±5% 范围。若少数间隔超出，只在具有原始 24 位计数的连续数据中进行第二次核对。超过 5% 的比例须不大于 1%，所有间隔偏离整段平均值至多 9%，相邻计数增量偏离平均值至多两个计数。推算的计数周期应在 20 至 30 µs 之间，板端时间与计数差的偏差应在 3% 内，每个滑动的 24 个采样间隔与平均时长相差应在 1% 内。输出 `timing_check` 和 `steps_outside_5pct`。不填补无效样本，也不跨段进行统计。
- 通过检查后，分组时长取整段时间跨度除以样本间隔数，再乘以每组样本数。这能减少计数器量化带来的时间尺度偏差。报告同时给出 `median_hz` 和 `effective_hz`。
- 静置报告给出均值、分组 Allan 偏差和芯片各轴的 `chip_noise_candidates`。按 [Kalibr 的 IMU 噪声模型](https://github.com/ethz-asl/kalibr/wiki/IMU-Noise-Model)，白噪声密度用斜率 −1/2 的直线在 1 秒处的值，零偏随机游走用斜率 +1/2 的直线在 3 秒处的值。至少需要 5 个连续的倍频尺度，每个尺度至少 64 个分组。实测斜率偏差需不超过 0.10，自然对数残差标准差需不超过 0.09。静置不足 600 秒时不估计随机游走。超过 600 秒也可能缺少合适的曲线区间。证据不足的轴保留空值和原因，不自动写入设备或求解器。
- 通过全部棋盘格门限才生成 `candidate.json`。退出码 0 表示本次检查通过，2 表示证据不足或不稳定，1 表示输入或执行错误。每次指定新的输出目录。独立录制复核后再手动选择参数文件。模拟参数不得用于真实设备。
- `cxwl-slam-rig-v1` 中的 `camera_from_imu_wxyz` 从芯片坐标转到 RGB 光学系。`imu_in_camera_m` 是光心到 IMU 原点的向量，用 RGB 光学系表示。`offset_ms` 加到到达模型推算出的 IMU 查询时刻。`readout_ms` 为从上到下的读出时差，正值表示下面的行更晚，整帧以中间行为基准。`gyro_bias_rad_s` 和 `accel_bias_m_s2` 均按芯片坐标填写。内参复核值仅写入报告。

## EuRoC 单目对照

使用已有的 [ETH EuRoC MAV](https://projects.asl.ethz.ch/datasets/euroc-mav/) 单序列 ASL ZIP 或解压后的 `mav0` 目录。脚本不下载数据，不解压外来路径。估计只读 `cam0`、`imu0` 和它们的标定，不读右相机、ToF 或参考轨迹。

```powershell
$seq = 'D:\Datasets\V2_01_easy.zip'
& $py -B -E -s -X utf8 tools/motion_lab/euroc.py $seq --output "$out/euroc"
& $py -B -E -s -X utf8 tools/motion_lab/euroc.py $seq --output "$out/blind" --no-reference
Get-FileHash "$out/euroc/trajectory.csv","$out/blind/trajectory.csv"
& $py -B -E -s -X utf8 tools/motion_lab/check_starts.py $seq --output "$out/restarts" --count 6 --seconds 19
```

`--start` 和 `--seconds` 的单位为秒。先写出 `trajectory.csv`、`estimated.json`、可用的地图和诊断，再按需读取参考真值。评分版生成 `benchmark.json` 和自包含的 `review.html`。打开报告可切换投影、逐帧检查误差和跳转到回环。`--no-reference` 不读取真值，也不生成评分页面。

`check_starts.py` 将一条序列按固定时长切成不重叠的图像段。每段分别以只用静置和允许运动初始化运行，写入 `starts.json`。每次仅用该段的 IMU 和包围首尾图像的相邻样本，不沿用其他段的偏置、地标或位姿。`starts` 统计至少输出一帧米制位姿的段数，`fully_continuous` 要求整段连续。离线求解可以回看前面的帧，第一张已定位图像的时间不代表在线初始化耗时。

2026-12-27 的静置回放和运动对照详见本机 `x64/validation/imu-330-1227/REPORT.md`。三段 MicroRGBD 实录只能验证静置稳定性和未标定时的回退。以同一条 V2_01_easy 的双目稀疏网格做运动对照，启用小位移修正前后，混合与单目惯性 ATE 均分别为 4.08 和 4.58 cm（各评分 2,240 帧）。纯 RGB-D 的 ATE 从 24.98 变为 25.00 cm，仍有 8 个连通分量，只评分了 1,872 帧。双目网格不能替代本机原生 ToF 实测。

参考位姿先按传感器外参转换到相机光心，只在有足够接近的两侧参考时间时插值。最大连通地图上采用刚体 SE(3) 对齐，独立报告尺度偏差。绝对轨迹误差 ATE 以米计，1 秒相对误差 RPE 报告米和度，配对不跨跟踪段。短轨迹、断轨和覆盖率须与误差一起查看。本次仅使用一条序列开发并回放，不足以证明泛化能力。

`turns` 按相邻参考图像的平均角速度分别统计至少 30、45、60 和 90°/s 的帧对。每档报告所有有参考的帧对、同段连续定位的帧对、全程刚体对齐后的末帧位置误差和单步相对旋转误差。各档有重叠，不能相加。缺少参考或可评分数据时相应误差为空。

## 双目估算深度对照

`check_stereo.py` 复用同一条 ASL 序列的 `cam0`、`cam1` 和 `imu0`。它在两幅灰度图的时间戳完全一致时做半分辨率校正和双向 SGBM 匹配，在 48×32 个虚拟测点附近用 5×5 像素窗口筛选视差，保留 0.25 到 5 m 的深度。这些测点与单目跟踪共用左图，不能模拟真实 ToF 的多路径、干扰、曝光时间和量测噪声。独立的单目验证继续用 `euroc.py`。

```powershell
& $py -B -E -s -X utf8 tools/motion_lab/check_stereo.py $seq --output "$out/stereo10"
& $py -B -E -s -X utf8 tools/motion_lab/check_stereo.py $seq --output "$out/stereo20" --stride 1
& $py -B -E -s -X utf8 tools/motion_lab/check_stereo.py $seq --output "$out/late" --delay-frames 1
& $py -B -E -s -X utf8 tools/motion_lab/check_stereo.py $seq --output "$out/bias" --depth-scale 1.08
& $py -B -E -s -X utf8 tools/motion_lab/check_stereo.py $seq --output "$out/stereo-blind" --no-reference
Get-FileHash "$out/euroc/trajectory.csv","$out/stereo10/vio/trajectory.csv","$out/stereo-blind/vio/trajectory.csv"
```

`--stride` 默认为 2，每两帧估算一次深度。`--delay-frames` 以左图帧为单位，正数表示给后面的图像使用较早的深度，范围为 −2 到 2，禁止跨断点。`--depth-scale` 在完成匹配后乘以给定比例，范围为 0.5 至 1.5。四种方法全部保存 `trajectory.csv`、`links.json` 和总清单 `estimated.json` 后，才按需读入真值。带评分的 `review.html` 可在同一时间和投影下切换方法。断轨较多的方法可能仅在较短的范围内评分，比较时同时查看可评分帧、最长连续跟踪和地图数。

用可重复的 `--mask 起点 终点` 模拟纹理完全消失。区间以所选片段的第一张图像为零点，单位为秒，含起点、不含终点。下例同时加入 0.5、1 和 2 秒的遮挡。初始化、跟踪、双目估算和回环看到的左图在指定区间内均为均匀灰色，保留原始时间和 IMU，源文件不变。

```powershell
& $py -B -E -s -X utf8 tools/motion_lab/check_stereo.py $seq --output "$out/gaps" --mask 20 20.5 --mask 55 56 --mask 85 87
& $py -B -E -s -X utf8 tools/motion_lab/check_stereo.py $seq --output "$out/gaps-blind" --mask 20 20.5 --mask 55 56 --mask 85 87 --no-reference
Get-FileHash "$out/gaps/estimated.json","$out/gaps-blind/estimated.json"
```

点击 `review.html` 的「模拟遮挡」按钮可直接查看该段。`benchmark.json` 中各方案的 `masked_intervals` 单列空白帧数、期间输出位姿的帧数 `stale`、恢复可见后首个局部位姿的时间差 `first_pose_after_s`、是否连回原地图 `same_map` 和用于确认的图像时间差 `confirmed_after_s`。空值表示没有相应证据。二次验证会使用后续图像，时间差不含离线计算耗时。优化前后的最大地图可能覆盖不同的路段，不能只看 ATE。

## 离线复测

```powershell
& $py -B -E -s -X utf8 -m unittest discover -s tests -p 'test_motion*.py' -v
$run = Get-ChildItem "$out/compare" -Directory -Filter 'Slam_*' | Sort-Object LastWriteTime -Descending | Select-Object -First 1
& $py -B -E -s -X utf8 tools/motion_lab/check_slam.py $rec $run.FullName --output "$out/stress" --stress
& $py -B -E -s -X utf8 tools/motion_lab/check_recovery.py $rec --output "$out/recovery"
& $py -B -E -s -X utf8 tools/motion_lab/check_turns.py $rec --output "$out/turns" --factor 6 --blur
$env:CXWL_MOTION_RECORDING_DIR = $rec
$env:CXWL_MOTION_SLAM_DIR = $run.FullName
$env:CXWL_MOTION_SLAM_CASES_DIR = "$out/stress"
$env:CXWL_MOTION_SLAM_RECOVERY_DIR = "$out/recovery"
$env:CXWL_MOTION_SLAM_TURNS_DIR = "$out/turns"
$env:CXWL_MOTION_SLAM_WORKER_PYTHON = $py
```

`check_slam.py` 只接受标准的 480 帧 JPEG 模拟录制及其四方案输出。它在新目录生成缺少 ToF 载荷、旋转和时差、黑屏、IMU 中断、无平移加速度、深度失效与偏差、无安装旋转、独立时钟漂移、重复格纹换场景等样例。无 ToF 载荷时再注入 +33 ms 固定误差，检查时差复核能否恢复定位。时钟速率异常时，固定时差复核不能重新启用不可靠的 IMU。模拟真值仅用于构造和评分。桌面专项仍用[统一离线运行器](TESTING.md)，旧分析页检查需另设与录制匹配的 `CXWL_MOTION_REVIEW_DIR`。

`check_recovery.py` 生成两次无纹理白屏和动态手形遮挡。遮挡会在原生 ToF 射线上产生真实格式的前景距离，算法看不到遮挡标记。`checks.json` 记录空帧、首个可赋位姿的时刻、第二次几何确认的时刻，以及关闭临时遮挡筛查的结果。合成场景的 0.45 m 以内应无固定物体，用于统计前景残影。

`check_turns.py` 保持 RGB、ToF 与 IMU 采样频率不变，按加速后的相位选取已经渲染的视图，重算并量化角速度和比力。`--factor` 可取 2 到 8。`--blur` 用相邻的三个渲染时刻近似曝光积分。`turns.json` 汇总误差、有效参考帧对和分段情况。重复轨迹、理想同步及简化的曝光模型无法覆盖真实快速运动的全部风险。

可在上述模拟快转录制上做一次故意错配的对照。仅在本节生成的模拟目录使用 `synthetic-offset.json`，禁止将该文件用作设备标定。

```powershell
$shift = "$out/stress/synthetic-offset.json"
& $py -B -E -s -X utf8 tools/motion_lab/slam.py "$out/turns/turns" --calibration $shift --no-loops --output "$out/shifted"
& $py -B -E -s -X utf8 tools/motion_lab/slam.py "$out/turns/turns" --calibration $shift --no-loops --refine-clock --output "$out/adjusted"
$env:CXWL_MOTION_SLAM_TIMING_DIR = "$out/adjusted"
```

后续实物验收需单独安排。先检查温漂、帧身份和实际时钟，再用独立的棋盘格记录复核外参，最后用有已知距离、闭合路线和外部参考的不同场景对比四种方法。单独报告中断时间、错误回环、定位覆盖、尺度漂移和稠密地图误差。
