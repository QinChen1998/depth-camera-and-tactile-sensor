<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE TS>
<TS version="2.1" language="zh_CN" sourcelanguage="en_US">
  <context>
    <name>DepthMapWidget</name>
    <message><source>Record RGB + depth (10 s)</source><translation>录制 RGB + 深度（10 秒）</translation></message>
    <message><source>Stop recording · %1 s</source><translation>停止录制 · 剩余 %1 秒</translation></message>
    <message><source>Saving clip…</source><translation>正在保存录像…</translation></message>
    <message><source>Save an MP4 preview, calibrated RGB, native ToF, XYZ, depth and timestamps. Allow 1 GiB. Click again to stop.</source><translation>保存并排 MP4、校正 RGB、原生 ToF、XYZ、深度和时间戳。请预留 1 GiB，录制时可再次点击停止。</translation></message>
    <message><source>Small can overestimate depth in narrow gaps or leave them empty. Prefer Large for distant backgrounds.</source><translation>Small 在窄缝处可能估得过远或留下空洞。关注远处背景时建议先试 Large。</translation></message>
    <message><source>%1 · TensorRT · Near (trial) · 0.05–3 m</source><translation>%1 · TensorRT · 近物增强（试验）· 0.05–3 m</translation></message>
    <message><source>Fine-tuned for close objects. Uses 16×16 ToF, edge correction and near-surface protection. Depth in gaps remains an estimate.</source><translation>针对近距离遮挡微调。使用 16×16 ToF、边界修正和近物保护。窄缝深度仍为估计值。</translation></message>
    <message><source>%1 · TensorRT · Edge (trial) · 0.05–3 m</source><translation>%1 · TensorRT · 边界约束（试验）· 0.05–3 m</translation></message>
    <message><source>Experimental. Same DEPTHOR pass with relative depth and robust ToF corrections. Small gaps may remain unreliable.</source><translation>试验版。利用同一次 DEPTHOR 推理的相对深度，结合 ToF 做局部校正。窄缝仍可能判断错误。</translation></message>
    <message><source>For DEPTHOR, also save the paired ToF samples and projected points for offline replay.</source><translation>使用 DEPTHOR 时，一并保存配对的 ToF 测区数据和投影点，以供离线回放。</translation></message>
    <message><source>DEPTHOR · %1 FP32 · RGB + 16×16 ToF → 480×640 camera Z. Depth between samples is predicted.</source><translation>DEPTHOR · %1 FP32 · RGB + 16×16 ToF → 480×640 相机 Z 深度。测点之间的深度由模型预测。</translation></message>
    <message><source>RTX 3080 Ti · %1 + 16×16 ToF → 480×640 camera Z. May predict beyond local ToF support.</source><translation>RTX 3080 Ti · %1 + 16×16 ToF → 480×640 相机 Z 深度。局部没有 ToF 测点的区域也可能有预测值。</translation></message>
    <message><source>RTX 3080 Ti · FP32 · %1×%2 ToF + RGB → 480×640 camera Z. Missing depth remains invalid.</source><translation>RTX 3080 Ti · FP32 · %1×%2 ToF + RGB → 480×640 相机 Z 深度。无有效测距支撑的区域留空。</translation></message>
    <message><source>Dual ToF Benefit (preview)</source><translation>双距离 Benefit（预览）</translation></message>
    <message><source>UniDepth V2 with two ToF returns and SNR. Uses the local GPU and fixed camera calibration.</source><translation>UniDepth V2 融合双距离和逐峰 SNR，使用本机 GPU 和固定相机标定。</translation></message>
    <message><source>Unit alignment</source><translation>本机对齐</translation></message>
    <message><source>Apply this camera’s measured offset and shared RGB crop. Disable for the SDK reference. Reset the manual offset separately.</source><translation>使用这台相机实测的偏移量和两档共用的 RGB 裁剪窗口。取消勾选后使用 SDK 参考标定，手动偏移量需另行归零。</translation></message>
    <message><source>Fixed calibration</source><translation>固定标定</translation></message>
    <message><source>Move ToF points left</source><translation>向左移动 ToF 测点</translation></message>
    <message><source>Move ToF points right</source><translation>向右移动 ToF 测点</translation></message>
    <message><source>Move ToF points up</source><translation>向上移动 ToF 测点</translation></message>
    <message><source>Move ToF points down</source><translation>向下移动 ToF 测点</translation></message>
    <message><source>ToF Δx %1, Δy %2 px</source><translation>ToF 偏移 Δx %1，Δy %2 px</translation></message>
    <message><source>Reset offset</source><translation>偏移归零</translation></message>
    <message><source>Move by one grid pixel, or five with Shift. Δx and Δy use the unrotated 480×640 grid. The depth map and point cloud use this alignment.</source><translation>沿画面方向每次移动 1 个网格像素，按住 Shift 移动 5 个。Δx 和 Δy 按未旋转的 480×640 网格显示。深度图与点云共用此校正。</translation></message>
    <message><source>Waiting for the next aligned frame...</source><translation>等待按新偏移校正的帧…</translation></message>



    <message><source>Fixed color range</source><translation>固定色标</translation></message>
    <message><source>Dynamic + histogram equalization</source><translation>动态＋直方图均衡</translation></message>
    <message><source>Depth map color mode</source><translation>深度图上色方式</translation></message>
    <message><source>Equalize depths from 0.10 to 10.00 m in each frame. Colors can vary across frames.</source><translation>逐帧均衡 0.10–10.00 m 的有效深度。同一深度的颜色可能随帧变化。</translation></message>
    <message><source>Show monocular depth only</source><translation>仅显示单目深度</translation></message>
    <message><source>Restore corrected depth</source><translation>恢复校正深度</translation></message>
    <message><source>Show the same frame before ToF correction in the depth map and point cloud.</source><translation>在深度图和点云中查看同一帧的校正前单目结果。</translation></message>

    <message><source>Show ToF points</source><translation>显示 ToF 测点</translation></message>
    <message><source>Hide ToF points</source><translation>隐藏 ToF 测点</translation></message>
    <message><source>Point centers use the measured depth color. White outlines mark points used to correct this frame.</source><translation>点的颜色表示测量深度，白圈标记参与本帧校正的测点。</translation></message>
    <message><source>ToF / RGB alignment</source><translation>ToF / RGB 对照</translation></message>
    <message><source>Return to depth</source><translation>返回深度图</translation></message>
    <message><source>Show projected ToF points on the RGB image paired with this depth frame.</source><translation>在与当前深度帧配对的 RGB 图上显示 ToF 投影测点。</translation></message>
    <message><source>Record diagnostic (10 s)</source><translation>录制诊断（10秒）</translation></message>
    <message><source>Record paired RGB, native ToF, monocular and corrected depth for 10 seconds (about 1 GB).</source><translation>录制 10 秒配对 RGB、原生 ToF、单目深度和校正深度，约占 1 GB。</translation></message>
    <message><source>Open recording folder</source><translation>打开录制目录</translation></message>
    <message><source>Select diagnostic recording folder</source><translation>选择诊断录制目录</translation></message>
    <message><source>Wait for a fresh host-assisted depth frame.</source><translation>请等待上位机辅助推理产生新的深度帧。</translation></message>
    <message><source>Recording failed: %1</source><translation>录制失败：%1</translation></message>
    <message><source>Recording %1 s</source><translation>还剩 %1 秒</translation></message>
    <message><source>Recording: %1 frames, %2 dropped</source><translation>录制中，已写入 %1 帧，丢弃 %2 帧</translation></message>
    <message><source>Saved %1 frames (%2 dropped) to %3</source><translation>已保存 %1 帧（丢弃 %2 帧）到 %3</translation></message>


    <message><source>Input angle (%1°)</source><translation>输入角度（%1°）</translation></message>
    <message><source>Native ToF angle</source><translation>原生 ToF 角度</translation></message>
    <message><source>Clockwise angle (0–359°):</source><translation>顺时针角度（0–359°）：</translation></message>
    <message><source>Rotate both native ToF displays clockwise. UniDepth, raw measurements and saved images keep their orientation.</source><translation>顺时针旋转两档原生 ToF 显示。UniDepth、原始测量和保存图像的方向保持不变。</translation></message>

    <message><source>Ordinary 48×32 ToF with 1200K main integration.</source><translation>48×32 普通 ToF，主积分为 1200K。</translation></message>

    <message><source>High-accuracy 48×32 ToF with 1200K main integration.</source><translation>48×32 高精度 ToF，主积分为 1200K。</translation></message>
    <message><source>Native 48×32 ToF radial depth; no neural inference.</source><translation>原生 48×32 ToF 径向深度，不执行神经网络推理。</translation></message>
    <message>
      <source>16x16 depth and same-frame photon input; 128x128 output. Camera disabled. Selecting another model restores its capture configuration.</source>
      <translation>使用 16×16 深度和同帧光子强度，输出 128×128 深度。此模式关闭相机；选择其他模型会切换到对应的采集配置。</translation>
    </message>
    <message>
      <source>48x32 depth and photon input; 384x256 output. Same sensor field of view. Experimental weight reuse; physical accuracy is unverified.</source>
      <translation>48×32 深度和光子计数输入，384×256 输出，保持传感器原视场。实验性权重复用，实物精度尚未验证。</translation>
    </message>




    <message>
      <source>Cannot open the folder. Please copy the path and open it manually.</source>
      <translation>无法打开文件夹，请复制地址后手动打开。</translation>
    </message>
    <message>
      <source>Raw network prediction | radial m | unfiltered | 256 x 256</source>
      <translation>网络原始预测 | 径向米 | 未筛选 | 256 x 256</translation>
    </message>
    <message>
      <source>Display: filtered depth</source>
      <translation>显示：筛选后深度</translation>
    </message>
    <message>
      <source>Display: raw network output</source>
      <translation>显示：网络原始输出</translation>
    </message>
    <message>
      <source>Depth output display</source>
      <translation>深度输出显示</translation>
    </message>
    <message>
      <source>Raw prediction without output masks or range rejection. Color limits saturate; nonfinite values are magenta. Input preprocessing is unchanged.</source>
      <translation>原始预测，不应用输出掩码或量程筛选。超出色标范围使用端点颜色，非有限值显示为品红色。输入预处理保持一致。</translation>
    </message>
    <message>
      <source>Switching imaging scheme...</source>
      <translation>正在切换成像方案…</translation>
    </message>
    <message>
      <source>Waiting for the new depth image...</source>
      <translation>正在等待新深度画面…</translation>
    </message>
    <message>
      <source>Switch complete</source>
      <translation>切换完成</translation>
    </message>
    <message>
      <source>Imaging scheme switch progress</source>
      <translation>成像方案切换进度</translation>
    </message>
    <message>
      <source>Estimated progress. Completion waits for a valid new depth image.</source>
      <translation>预估进度；收到有效的新深度图后完成。</translation>
    </message>
    <message>
      <source>GeoFuse-189K runs on the RV1103 NPU: native M48 dToF, 144 x 81 depth.</source>
      <translation>GeoFuse-189K 在 RV1103 的 NPU 推理：原生 M48 dToF，144×81 深度。</translation>
    </message>
    <message>
      <source>Restoring camera and depth...</source>
      <translation>正在恢复相机和深度…</translation>
    </message>
    <message>
      <source>Raw dToF projection follows native range; depth processing unchanged</source>
      <translation>原始 dToF 投影跟随左侧范围；深度处理保持不变</translation>
    </message>
    <message>
      <source>All visible raw points | yellow: contour | magenta: matching native ID</source>
      <translation>全部可见原始点｜黄色：轮廓｜紫色：同一原生 ID</translation>
    </message>
    <message>
      <source>No fresh dToF data</source>
      <translation>等待新的 dToF 数据</translation>
    </message>
    <message>
      <source>Board depth output:</source>
      <translation>板端深度输出：</translation>
    </message>
    <message>
      <source>Host assisted depth inference</source>
      <translation>上位机辅助深度推理</translation>
    </message>
    <message>
      <source>Host assisted depth inference (wide view, experimental)</source>
      <translation>上位机辅助深度推理 宽视野（试验）</translation>
    </message>
    <message>
      <source>Host assisted depth / camera-Z</source>
      <translation>上位机辅助深度 / 相机 Z</translation>
    </message>
    <message>
      <source>Board depth</source>
      <translation>板端深度</translation>
    </message>
    <message>
      <source>Host assisted depth</source>
      <translation>上位机辅助深度</translation>
    </message>
    <message>
      <source>Invalid host assisted depth result</source>
      <translation>上位机辅助深度结果无效</translation>
    </message>
    <message>
      <source>Depth output:</source>
      <translation>深度输出：</translation>
    </message>
    <message>
      <source>Raw 144×81</source>
      <translation>原始144×81</translation>
    </message>
    <message>
      <source>576×324 (Host)</source>
      <translation>576×324（上位机）</translation>
    </message>
    <message>
      <source>Process on RV1103</source>
      <translation>在RV1103上处理</translation>
    </message>
    <message>
      <source>On RV1103</source>
      <translation>在RV1103上处理</translation>
    </message>
    <message>
      <source>Bilinear</source>
      <translation>双线性</translation>
    </message>
    <message>
      <source>Guided</source>
      <translation>引导候选</translation>
    </message>
    <message>
      <source>Bilinear uses valid depth values. Guided is a candidate requiring a 576×324 camera and processing on this computer.</source>
      <translation>双线性仅使用有效深度值。引导是候选方法，需要576×324相机并在上位机处理。</translation>
    </message>
    <message>
      <source>Depth enhancement method</source>
      <translation>深度增强方法</translation>
    </message>
    <message>
      <source>Depth output size is independent of camera size. The 2304×1296 camera-only mode has no depth; F models support original depth only.</source>
      <translation>深度输出尺寸与相机尺寸独立。2304×1296仅相机模式没有深度；F模型仅支持原始深度。</translation>
    </message>
    <message>
      <source>Process enhanced depth on RV1103 when checked, or on this computer when unchecked. 576×324 depth requires processing on this computer.</source>
      <translation>勾选时在RV1103上增强深度，取消勾选时在上位机处理。576×324深度仅支持上位机处理。</translation>
    </message>
    <message>
      <source>RV session changed</source>
      <translation>RV会话已更换</translation>
    </message>
    <message>
      <source>RV session unavailable</source>
      <translation>RV会话不可用</translation>
    </message>
    <message>
      <source>Unavailable for the current model and processing settings</source>
      <translation>当前模型和处理设置下不可用</translation>
    </message>
    <message>
      <source>Unavailable for the current camera and processing location</source>
      <translation>当前相机和处理位置下不可用</translation>
    </message>
    <message>
      <source>Camera-only mode: no depth</source>
      <translation>仅相机模式：无深度</translation>
    </message>
    <message>
      <source>Requested depth: %1×%2 | %3 | %4 / %5</source>
      <translation>请求深度：%1×%2 | %3 | %4 / %5</translation>
    </message>
    <message>
      <source>Save</source>
      <translation>保存</translation>
    </message>
    <message>
      <source>Save camera image too</source>
      <translation>同时保存图片</translation>
    </message>
    <message>
      <source>Save depth map</source>
      <translation>保存深度图</translation>
    </message>
    <message>
      <source>Select capture folder</source>
      <translation>选择保存目录</translation>
    </message>
    <message>
      <source>Save failed: %1</source>
      <translation>保存失败：%1</translation>
    </message>
    <message>
      <source>Saved to %1</source>
      <translation>已保存到 %1</translation>
    </message>
    <message>
      <source>No current depth or paired camera image. Start a camera + depth mode and wait for a frame.</source>
      <translation>当前没有深度图或配对的相机图片。请启动相机＋深度模式并等待新帧。</translation>
    </message>
    <message>
      <source>Start the camera stream to receive depth</source>
      <translation>请在摄像头原视频中点击开始，以接收深度</translation>
    </message>
    <message>
      <source>Invalid depth packet</source>
      <translation>深度数据包无效</translation>
    </message>
    <message>
      <source>RV1103 inferred depth / camera-Z</source>
      <translation>RV1103推理深度／camera-Z</translation>
    </message>
    <message>
      <source>RV1103 depth: no current data</source>
      <translation>RV1103深度：当前无数据</translation>
    </message>
    <message>
      <source>Disconnected / No data</source>
      <translation>未连接 / 无数据</translation>
    </message>
    <message>
      <source>Row %1, Column %2</source>
      <translation>第 %1 行，第 %2 列</translation>
    </message>
    <message>
      <source>Invalid / no return</source>
      <translation>无效 / 无回波</translation>
    </message>
    <message>
      <source>Distance: %1 mm</source>
      <translation>距离：%1 mm</translation>
    </message>
    <message>
      <source>SNR / confidence: %1</source>
      <translation>信噪比 / 置信度：%1</translation>
    </message>
    <message>
      <source>Signal: %1</source>
      <translation>信号：%1</translation>
    </message>
    <message>
      <source>Noise: %1</source>
      <translation>噪声：%1</translation>
    </message>
    <message>
      <source>Xtalk: %1</source>
      <translation>串扰：%1</translation>
    </message>
    <message>
      <source>Depth Map — MOCK / SIMULATED</source>
      <translation>深度图 — 模拟 / 仿真</translation>
    </message>
    <message>
      <source>Depth Map — OFFLINE PLAYBACK</source>
      <translation>深度图 — 离线回放</translation>
    </message>
    <message>
      <source>Depth Map — CONNECTED</source>
      <translation>深度图 — 已连接</translation>
    </message>
    <message>
      <source>Depth Map — DISCONNECTED / NO DATA</source>
      <translation>深度图 — 未连接 / 无数据</translation>
    </message>
    <message>
      <source>none</source>
      <translation>无</translation>
    </message>
    <message>
      <source>%1–%2 mm</source>
      <translation>%1–%2 mm</translation>
    </message>
    <message>
      <source>%1 x %2 | %3 fps | Frame %4 | %5 | Valid depth %6 | Dropped %7</source>
      <translation>%1 x %2 | %3 fps | 帧 %4 | %5 | 有效深度 %6 | 丢弃 %7</translation>
    </message>
    <message>
      <source>Imaging scheme:</source>
      <translation>成像方案：</translation>
    </message>
    <message>
      <source>UniDepth input: rotate 180 deg</source>
      <translation>推理输入：旋转 180°</translation>
    </message>
    <message>
      <source>UniDepth input: original</source>
      <translation>推理输入：原方向</translation>
    </message>
    <message>
      <source>UniDepth input orientation</source>
      <translation>UniDepth 推理输入方向</translation>
    </message>
    <message>
      <source>Applied after camera mounting correction. Rotate RGB for model inference; restore the prediction before dToF fusion. Display rotation is independent.</source>
      <translation>在摄像头安装角度校正后生效。为模型推理旋转RGB，预测会先恢复到标定坐标再与dToF融合；与显示旋转独立。</translation>
    </message>
    <message>
      <source>Select B0, F_LNCA, GeoFuse-189K, host assisted inference or V1 fast depth.</source>
      <translation>选择 B0、F_LNCA、GeoFuse-189K、上位机辅助推理或 V1 快速深度。</translation>
    </message>
    <message>
      <source>Source</source>
      <translation>数据源</translation>
    </message>
    <message>
      <source>Resolution</source>
      <translation>分辨率</translation>
    </message>
    <message>
      <source>Display</source>
      <translation>显示</translation>
    </message>
    <message>
      <source>Mock</source>
      <translation>模拟</translation>
    </message>
    <message>
      <source>Offline JSON...</source>
      <translation>离线 JSON...</translation>
    </message>
    <message>
      <source>Hardware (Unavailable)</source>
      <translation>硬件（不可用）</translation>
    </message>
    <message>
      <source>Depth</source>
      <translation>深度</translation>
    </message>
    <message>
      <source>SNR / Confidence</source>
      <translation>信噪比 / 置信度</translation>
    </message>
    <message>
      <source>Signal</source>
      <translation>信号</translation>
    </message>
    <message>
      <source>Noise</source>
      <translation>噪声</translation>
    </message>
    <message>
      <source>Xtalk</source>
      <translation>串扰</translation>
    </message>
    <message>
      <source>Pause</source>
      <translation>暂停</translation>
    </message>
    <message>
      <source>Image settings...</source>
      <translation>成像设置…</translation>
    </message>
    <message>
      <source>RV1103 computation | %1 | 384×256</source>
      <translation>RV1103 板端计算 | %1 | 384×256</translation>
    </message>
    <message>
      <source>Latest dToF image | replaced when a new frame arrives</source>
      <translation>最近一帧 dToF 图像 | 新帧到达后更新</translation>
    </message>
    <message>
      <source>V1 fast depth</source>
      <translation>V1 快速深度</translation>
    </message>
    <message>
      <source>DELTAR (needs measured standard deviation)</source>
      <translation>DELTAR（需要实测标准差）</translation>
    </message>
    <message>
      <source>The current stream provides distance and SNR, not the measured standard deviation required by DELTAR.</source>
      <translation>当前数据流仅提供距离和 SNR，缺少 DELTAR 所需的实测标准差。</translation>
    </message>
    <message>
      <source>Model input: rotate 180 deg</source>
      <translation>推理输入：旋转 180°</translation>
    </message>
    <message>
      <source>Model input: original</source>
      <translation>推理输入：原方向</translation>
    </message>
    <message>
      <source>Host depth preview</source>
      <translation>上位机深度预览</translation>
    </message>
    <message>
      <source>Repair settings...</source>
      <translation>修复设置…</translation>
    </message>
    <message>
      <source>Board depth repair settings</source>
      <translation>板端深度修复设置</translation>
    </message>
    <message>
      <source>Fill invalid regions:</source>
      <translation>无效区域填充：</translation>
    </message>
    <message>
      <source>Off</source>
      <translation>关闭</translation>
    </message>
    <message>
      <source>Small regions (up to 4 native cells)</source>
      <translation>小范围（最多 4 个原生格）</translation>
    </message>
    <message>
      <source>Larger regions (up to 64 native cells)</source>
      <translation>较大范围（最多 64 个原生格）</translation>
    </message>
    <message>
      <source>Repair isolated outliers (1-2 native cells)</source>
      <translation>修复孤立异常深度（1–2 个原生格）</translation>
    </message>
    <message>
      <source>Region sizes use the original 48 x 32 ToF grid. Fill from this frame's surrounding board depth with linear interpolation. Mixed foreground/background and unsupported regions stay invalid. Isolated small real objects may also be smoothed by outlier repair.</source>
      <translation>区域大小按原生 48×32 ToF 网格计算。从本帧周围的板端深度做线性插值填充。混合前后景或缺少支持的区域仍保持无效。孤立的小型真实物体也可能被异常修复平滑。</translation>
    </message>
    <message>
      <source>Apply</source>
      <translation>应用</translation>
    </message>
    <message>
      <source>Cancel</source>
      <translation>取消</translation>
    </message>
    <message>
      <source>Host FP32, same-frame native distance and first-peak photon counts. Experimental counts-to-luminance mapping; radial 256 x 256, no RGB or intensity output. Not calibrated accuracy.</source>
      <translation>上位机 FP32 推理，使用同帧原生距离和首峰光子计数。采用实验性计数到亮度代理映射；输出 256×256 径向深度，不接 RGB、不输出强度超分。未经精度标定。</translation>
    </message>
    <message>
      <source>Counts white:</source>
      <translation>计数白点：</translation>
    </message>
    <message>
      <source>Fixed experimental mapping: intensity = min(counts / white, 1). Shared across candidates; not per-frame auto range or physical calibration.</source>
      <translation>固定实验映射：强度 = min（计数 / 白点，1）。所有候选共用；不是逐帧自动范围，也不是物理标定。</translation>
    </message>
    <message>
      <source>Native D/I: original</source>
      <translation>原生 D/I：原方向</translation>
    </message>
    <message>
      <source>Native D/I: rotate 180 deg</source>
      <translation>原生 D/I：旋转 180°</translation>
    </message>
    <message>
      <source>Rotate both native D and I together for inference, then restore output. Independent of RGB and display rotation.</source>
      <translation>推理前同时旋转原生距离和强度，输出再逆向还原。独立于 RGB 和显示旋转。</translation>
    </message>
    <message>
      <source>Select host-assisted or on-board depth inference.</source>
      <translation>选择上位机辅助推理或板端推理。</translation>
    </message>
    <message>
      <source>Host contour optimization</source>
      <translation>上位机轮廓优化</translation>
    </message>
    <message>
      <source>Contour settings...</source>
      <translation>轮廓设置…</translation>
    </message>
    <message>
      <source>Host contour refinement settings</source>
      <translation>上位机轮廓优化设置</translation>
    </message>
    <message>
      <source>RV1103 inference + host contour | %1 | %2×256</source>
      <translation>RV1103 推理＋上位机轮廓优化 | %1 | %2×256</translation>
    </message>
    <message>
      <source>RV1103 runs the full on-board INT8 model. The PC refines its depth with matched native input; no host neural network is started. The separate board contour option keeps all processing on RV1103.</source>
      <translation>RV1103 运行板端完整版 INT8 模型，上位机根据同帧原生数据优化轮廓，无需启动上位机神经网络。另一个板端轮廓选项仍全部在 RV1103 计算。</translation>
    </message>
    <message>
      <source>Runs on the PC: 7 x 7 edge-preserving smoothing, four tangent passes and contour antialiasing. Smoothing adjusts depth by at most 12 mm after repairs. Positive valid depths below 10 cm remain supported.</source>
      <translation>在上位机执行：7×7 保边平滑、4 次切向迭代与轮廓抗锯齿。修复后的平滑调整不超过 12 mm，保留小于 10 cm 的有效正深度。</translation>
    </message>
    <message>
      <source>Official near-depth post-training, 1-140 cm input and output. INT8 inference runs on RV1103; matched contour refinement and display run on the PC. Real near-depth accuracy is unverified. RGB is not a model input.</source>
      <translation>官方近距数据后训练，输入和输出范围 1–140 cm。RV1103 运行 INT8 推理，上位机进行同帧轮廓优化与显示。实物近距精度尚未验证，RGB 不参与推理。</translation>
    </message>
    <message>
      <source>Same-frame native ToF and photon counts, host FP32 inference, 1-140 cm. No near-range repair. Experimental signal mapping; physical accuracy is unverified.</source>
      <translation>同帧原始 ToF 和光子计数，上位机 FP32 推理，范围 1–140 cm，不做近距数值修补。光强映射为实验方案，实机精度尚未验证。</translation>
    </message>
    <message>
      <source>Diagnostic clip saved to:
%1</source>
      <translation>诊断短序列已保存到：
%1</translation>
    </message>
    <message>
      <source>Diagnostic clip could not be completed:
%1</source>
      <translation>诊断短序列未能完成：
%1</translation>
    </message>
    <message>
      <source>512 x 512 model output using the same near-depth weights. INT8 inference runs on RV1103; matched contour and display run on the PC. Real accuracy, especially the 1 cm boundary, is unverified. RGB video pauses in this mode and resumes when switching to another model.</source>
      <translation>复用近距权重原生输出512×512；RV1103执行INT8推理，上位机处理同帧轮廓并显示。真实精度，尤其1厘米边界，尚未验收。此模式暂停RGB视频，切回其他模型时恢复。</translation>
    </message>
    <message>
      <source>RV1103 inference + host contour | %1 | %2×%3</source>
      <translation>RV1103 推理＋上位机轮廓 | %1 | %2×%3</translation>
    </message>
    <message>
      <source>RV1103 computation | %1 | %2×%3</source>
      <translation>RV1103 计算 | %1 | %2×%3</translation>
    </message>
    <message>
      <source>DEPTHOR Small V3 FP32 (experimental)</source>
      <translation>DEPTHOR Small V3 FP32（实验）</translation>
    </message>
    <message>
      <source>DEPTHOR Small V3 FP16 (experimental)</source>
      <translation>DEPTHOR Small V3 FP16（实验）</translation>
    </message>
    <message>
      <source>DEPTHOR Small V3 INT8 (accuracy degraded, experimental)</source>
      <translation>DEPTHOR Small V3 INT8（精度退化，实验）</translation>
    </message>
    <message>
      <source>Host-assisted inference</source>
      <translation>上位机辅助推理</translation>
    </message>
    <message><source>Host-assisted inference G</source><translation>上位机辅助推理G</translation></message>
    <message><source>Host-assisted inference B</source><translation>上位机辅助推理B</translation></message>
    <message>
      <source>Requires saved 16 x 16 ordinary or high accuracy ToF settings with one target and Noise off. Does not change saved sensor settings.</source>
      <translation>要求设备已保存为16×16普通或高精度ToF模式、单目标、Noise关；不会自动改写已保存的传感器参数。</translation>
    </message>
    <message>
      <source>Host-assisted inference model</source>
      <translation>上位机辅助推理模型</translation>
    </message>
    <message>
      <source>Start</source>
      <translation>开始</translation>
    </message>
    <message>
      <source>Stop</source>
      <translation>停止</translation>
    </message>
    <message>
      <source>Reconnect now</source>
      <translation>立即重连</translation>
    </message>
    <message>
      <source>Start, Stop and Reconnect apply to the shared camera + depth stream.</source>
      <translation>开始、停止和立即重连同时作用于原视频与深度图。</translation>
    </message>
    <message>
      <source>Black outside range</source>
      <translation>超范围黑色</translation>
    </message>
    <message>
      <source>Minimum (m)</source>
      <translation>最小值（m）</translation>
    </message>
    <message>
      <source>Maximum (m)</source>
      <translation>最大值（m）</translation>
    </message>
    <message>
      <source>Model input orientation</source>
      <translation>模型输入朝向</translation>
    </message>
    <message>
      <source>Turn RGB and projected dToF upright for the selected model. Output returns to the calibrated sensor grid; display rotation is independent.</source>
      <translation>将 RGB 与投影后的 dToF 转正后输入所选模型。输出还原至标定网格；显示旋转独立。</translation>
    </message>
    <message>
      <source>On-board INT8 inference and all depth processing run on RV1103. Same-frame native D/I, 256 x 256 output displayed at the native ToF aspect ratio. Positive near returns are interpolated separately below the trained 10 cm minimum.</source>
      <translation>板端 INT8 推理及全部深度处理均在 RV1103 上进行。同帧原生 D/I 输入，256×256 输出按原生 ToF 比例显示。低于训练下限 10 厘米的有效正距离单独插值。</translation>
    </message>
    <message>
      <source>RV1103 computation | %1 | %2×256</source>
      <translation>RV1103 板端计算 | %1 | %2×256</translation>
    </message>
    <message>
      <source>UniDepth correction mode</source>
      <translation>UniDepth 校正方案</translation>
    </message>
    <message>
      <source>A: Current fusion / RGB</source>
      <translation>A：原融合 / RGB 触发</translation>
    </message>
    <message>
      <source>B: Current fusion / ToF</source>
      <translation>B：原融合 / ToF 触发</translation>
    </message>
    <message>
      <source>UniDepth only. A uses the original RGB inference cadence; B uses current fusion on each new ToF measurement; C adds edge-preserving residual correction. RGB preview stays independent. Switching clears old depth and waits for fresh input. C has not shown better held-out real-scene accuracy.</source>
      <translation>仅用于 UniDepth。A 保持原 RGB 推理节奏；B 在每次新 ToF 测量时使用原融合；C 增加保边残差校正。RGB 预览保持独立。切换后清除旧深度并等待新输入。C 尚未证明实景留出点精度更好。</translation>
    </message>
    <message>
      <source>B: Fusion + local recovery / ToF</source>
      <translation>B：原融合 + 局部恢复 / ToF 触发</translation>
    </message>
    <message>
      <source>G: Global scale only / RGB (fast trial)</source>
      <translation>G：仅全局尺度 / RGB 触发（快速试验）</translation>
    </message>
    <message>
      <source>Host assisted depth inference (wide RGB 576, fast trial)</source>
      <translation>上位机辅助深度推理 宽视野 RGB 576（快速试验）</translation>
    </message>
    <message>
      <source>Host assisted depth inference (wide RGB 576 FP16, temporary candidate)</source>
      <translation>上位机辅助深度推理 宽视野 RGB 576 FP16（临时候选）</translation>
    </message>
    <message>
      <source>UniDepth only. A uses original fusion at RGB cadence. B recovers coherent unsupported local groups on new ToF measurements. G uses global scale only at RGB cadence; it omits local corrections and can lose local metric accuracy. A fresh RGB prediction may use a clearly identified historical scale between ToF measurements. Diagnostic snapshots save one matched input only when clicked.</source>
      <translation>仅用于 UniDepth。A 按 RGB 节奏运行原融合；B 在新 ToF 测量到达时恢复可信局部测点组；G 按 RGB 节奏只校正全局尺度，省略局部校正，局部米制精度可能降低。两次 ToF 测量之间的新 RGB 预测可能使用明确标记的历史尺度。诊断快照仅在点击时保存一份配对输入。</translation>
    </message>
    <message>
      <source>UniDepth only. A uses original fusion at RGB cadence. B recovers coherent unsupported local groups on new ToF measurements. RGB preview stays independent. Diagnostic snapshots save one matched input only when clicked.</source>
      <translation>仅用于 UniDepth。A 按 RGB 节奏运行原融合；B 在新 ToF 测量到达时恢复可信的局部测点组。RGB 预览独立。诊断快照仅在点击时保存一份配对输入。</translation>
    </message>
    <message>
      <source>UniDepth only. A keeps the original fusion and RGB cadence. B keeps supported original results and recovers coherent unsupported local groups on new ToF measurements. C uses the full edge-residual experiment. RGB preview stays independent. Diagnostic snapshots save one matched input only when clicked.</source>
      <translation>仅用于 UniDepth。A 保留旧融合与 RGB 节奏；B 保留已有支持的旧结果，在新 ToF 测量中恢复一致但缺少局部支持的区域；C 保留全分辨率残差试验。RGB 预览独立。只有点击诊断快照才保存一次配对输入。</translation>
    </message>
    <message>
      <source>Diagnostic snapshot saved to:
%1</source>
      <translation>诊断快照已保存到：
%1</translation>
    </message>
    <message>
      <source>Cannot save a complete current diagnostic snapshot:
%1</source>
      <translation>无法保存完整的当前诊断快照：
%1</translation>
    </message>
    <message>
      <source>H: Global scale / RGB + latest dToF reuse</source>
      <translation>H：全局尺度 / RGB 配最新 dToF（可复用）</translation>
    </message>
    <message>
      <source>H uses global scale at RGB cadence and may reuse the newest dToF measurement within 100 ms. Reuse is labeled; it is not a new measurement. Without a valid pair, only the historical scale is retained.</source>
      <translation>H 按 RGB 节奏做全局尺度校正，允许复用配对时间差 100 ms 内最新的 dToF 测量。界面标注复用，不视为新测量；没有有效配对时仅沿用历史尺度。</translation>
    </message>
    <message>
    <source>Select the imaging scheme for the shared depth and camera session.</source>
    <translation>选择深度图和原视频共享会话的成像方案。</translation>
  </message>
    <message>
      <source>Connecting to RV1103 automatically...</source>
      <translation>正在自动连接 RV1103…</translation>
    </message>
    <message>
      <source>RV1103 connected</source>
      <translation>RV1103 已连接</translation>
    </message>
    <message>
      <source>Checking the USB connection and board files...</source>
      <translation>正在检查 USB 连接和板端文件…</translation>
    </message>
    <message>
      <source>RV1103 detected. Checking available inference devices...</source>
      <translation>已检测到 RV1103，正在识别可用的推理设备…</translation>
    </message>
    <message>
      <source>Loading the inference model...</source>
      <translation>正在加载推理模型…</translation>
    </message>
    <message>
      <source>Starting camera and depth capture...</source>
      <translation>正在启动摄像头和深度采集…</translation>
    </message>
    <message>
      <source>Waiting for the first depth image...</source>
      <translation>正在等待首帧深度图…</translation>
    </message>
    <message>
      <source>RV1103 connection progress</source>
      <translation>RV1103 连接进度</translation>
    </message>
    <message><source>Select how the depth map is generated.</source><translation>选择深度图的生成方式。</translation></message>
    <message><source>Board inference</source><translation>板端推理</translation></message>
    <message><source>Board inference high accuracy</source><translation>板端推理高精度</translation></message>
    <message><source>%1×%1 ToF standard</source><translation>原生 ToF %1×%1 普通</translation></message>
    <message><source>%1×%1 ToF high accuracy</source><translation>原生 ToF %1×%1 高精度</translation></message>
    <message><source>Native %1×%1 ToF radial depth and RGB video.</source><translation>原生 %1×%1 ToF 径向深度和 RGB 原视频。</translation></message>
    <message><source>Depth Pro 2-S uses 480×640 RGB and the latest eligible ToF measurement.</source><translation>Depth Pro 2-S 使用 480×640 RGB 和最新的合格 ToF 测量。</translation></message>
    <message><source>UniDepth V2 uses each eligible ToF measurement once.</source><translation>UniDepth V2 对每次合格的 ToF 测量只校正一次。</translation></message>
    <message><source>UniDepth V2 reuses the latest eligible ToF measurement.</source><translation>UniDepth V2 在配对时间窗内复用最新的合格 ToF 测量。</translation></message>
  </context>
  <context>
    <name>ImagePresentation</name>
    <message>
      <source>0° (Original)</source>
      <translation>0°（原方向）</translation>
    </message>
    <message>
      <source>90° clockwise</source>
      <translation>顺时针 90°</translation>
    </message>
    <message>
      <source>180°</source>
      <translation>180°</translation>
    </message>
    <message>
      <source>270° clockwise</source>
      <translation>顺时针 270°</translation>
    </message>
    <message>
      <source>Display rotation</source>
      <translation>画面旋转</translation>
    </message>
    <message>
      <source>Rotate both depth and camera displays on this computer. Source data and saved images keep their original orientation.</source>
      <translation>在上位机同步旋转深度图与摄像头画面。源数据和保存的图片保持原方向。</translation>
    </message>
  </context>
  <context>
    <name>QObject</name>
    <message>
      <source>Rename failed</source>
      <translation>重命名失败</translation>
    </message>
    <message>
      <source>Copy failed</source>
      <translation>另存副本失败</translation>
    </message>
    <message>
      <source> (copy)</source>
      <translation>（副本）</translation>
    </message>
    <message>
      <source>Delete failed</source>
      <translation>删除失败</translation>
    </message>
    <message>
      <source>Delete reference</source>
      <translation>删除参考</translation>
    </message>
    <message>
      <source>Delete %1 permanently?</source>
      <translation>永久删除“%1”？</translation>
    </message>
    <message>
      <source>File changed or could not be deleted</source>
      <translation>文件已被修改或无法删除</translation>
    </message>
    <message>
      <source>Import pose reference</source>
      <translation>导入参考姿态</translation>
    </message>
    <message>
      <source>Import failed</source>
      <translation>导入失败</translation>
    </message>
    <message>
      <source>Export failed</source>
      <translation>导出失败</translation>
    </message>
    <message>
      <source>Export pose reference</source>
      <translation>导出参考姿态</translation>
    </message>
    <message>
      <source>Choose an export location outside the managed pose library</source>
      <translation>请选择姿态库管理目录以外的导出位置</translation>
    </message>
  </context>
  <context>
    <name>RtspCameraPage</name>
    <message>
      <source>Restoring camera and depth...</source>
      <translation>正在恢复相机和深度…</translation>
    </message>
    <message>
      <source>Start or Reconnect resets a latched sensor fault after preserving diagnostics and verifying capture ownership, then waits for fresh camera + depth data.</source>
      <translation>点击“开始”或“立即重连”将保存故障日志、核对采集所有权后复位传感器，并等待新的相机和深度数据。</translation>
    </message>
    <message>
      <source>Start, Stop and Reconnect apply to the shared camera + depth stream.</source>
      <translation>开始、停止和重连作用于相机与深度的共享数据流。</translation>
    </message>
    <message>
      <source>Start</source>
      <translation>开始</translation>
    </message>
    <message>
      <source>Stop</source>
      <translation>停止</translation>
    </message>
    <message>
      <source>Reconnect now</source>
      <translation>立即重连</translation>
    </message>
    <message>
      <source>Stopped</source>
      <translation>已停止</translation>
    </message>
    <message>
      <source>2304 x 1296 H.265 + host depth</source>
      <translation>2304 x 1296 H.265＋上位机深度</translation>
    </message>
    <message>
      <source>Resolution: %1 | FPS: %2</source>
      <translation>分辨率：%1 | FPS：%2</translation>
    </message>
    <message>
      <source>Display rotation</source>
      <translation>画面旋转</translation>
    </message>
    <message>
      <source>Rotate the camera video and depth display together.</source>
      <translation>联动旋转摄像头原视频和深度图。</translation>
    </message>
      <message><source>Record camera…</source><translation>实机录制…</translation></message>
</context>
  <context>
    <name>RuntimeDiscovery</name>
    <message>
      <source>The %1 display component is missing, damaged or incompatible. Close the application and update or reinstall the component using MaintenanceTool.</source>
      <translation>%1 显示组件缺失、损坏或不兼容。请关闭程序，使用维护工具更新或重新安装该组件。</translation>
    </message>
  </context>
  <context>
    <name>RvAssistDepth</name>
    <message><source>DEPTHOR requires the local PyTorch runtime and verified weights.</source><translation>DEPTHOR 需要本机 PyTorch 环境和经校验的权重。</translation></message>
    <message><source>Fusion640 worker verification failed.</source><translation>Fusion640 推理程序校验失败。</translation></message>
    <message><source>Fusion640 result does not match its paired measurement.</source><translation>Fusion640 结果与配对测量帧不一致。</translation></message>
    <message><source>Cannot prepare the host inference process.</source><translation>无法准备上位机推理进程。</translation></message>
    <message><source>The %1 TensorRT runtime is missing or invalid.</source><translation>%1 的 TensorRT 运行包缺失或无效。</translation></message>
    <message><source>%1 requires a compatible NVIDIA GPU.</source><translation>%1 需要兼容的 NVIDIA GPU。</translation></message>
    <message>
      <source>Host inference worker identity mismatch</source>
      <translation>上位机推理进程身份校验失败。</translation>
    </message>
    <message>
      <source>No NVIDIA GPU was detected. This version requires a supported NVIDIA RTX GPU.</source>
      <translation>未检测到 NVIDIA 显卡。本版本需要受支持的 NVIDIA RTX 显卡。</translation>
    </message>
    <message>
      <source>The required inference runtime or encrypted model files are missing or invalid.</source>
      <translation>推理运行库或加密模型文件缺失或无效。</translation>
    </message>
    <message>
      <source>The NVIDIA CUDA driver is missing or could not be loaded.</source>
      <translation>NVIDIA CUDA 驱动缺失或无法加载。</translation>
    </message>
    <message>
      <source>The NVIDIA driver is too old for the bundled CUDA 12.9 runtime. Update the driver.</source>
      <translation>NVIDIA 驱动版本过旧，无法使用随软件提供的 CUDA 12.9 运行库。请更新驱动。</translation>
    </message>
    <message>
      <source>The NVIDIA driver could not initialize a CUDA device. Check the driver and whether the GPU is enabled.</source>
      <translation>NVIDIA 驱动未能初始化 CUDA 设备。请检查驱动及显卡是否已启用。</translation>
    </message>
    <message>
      <source>The detected NVIDIA GPU architecture is unsupported. TensorRT-RTX requires a supported RTX GPU from the Ampere generation or later.</source>
      <translation>检测到的 NVIDIA 显卡架构不受支持。TensorRT-RTX 需要受支持的 Ampere 或更新架构 RTX 显卡。</translation>
    </message>
    <message>
      <source>TensorRT-RTX did not accept any GPU. Check the GPU model, driver and Windows environment.</source>
      <translation>TensorRT-RTX 未找到可用的显卡。请检查显卡型号、驱动及 Windows 运行环境。</translation>
    </message>
    <message>
      <source>There is insufficient GPU memory to run the model. Close other GPU-intensive applications and try again.</source>
      <translation>显存不足，无法运行模型。请关闭占用显卡的其他程序后重试。</translation>
    </message>
    <message>
      <source>The encrypted model or a runtime file failed integrity verification. Reinstall the application.</source>
      <translation>加密模型或运行库文件未通过完整性校验。请重新安装软件。</translation>
    </message>
    <message>
      <source>Model initialization or inference timed out.</source>
      <translation>模型初始化或推理超时。</translation>
    </message>
    <message>
      <source>A required inference runtime component could not be loaded or initialized.</source>
      <translation>推理所需的运行库组件无法加载或初始化。</translation>
    </message>
    <message>
      <source>The host inference worker failed to initialize or run the model.</source>
      <translation>上位机推理进程无法初始化或运行模型。</translation>
    </message>
    <message>
      <source>Depth display changed; waiting for a new paired frame</source>
      <translation>板端推理 显示已切换，等待新配对帧</translation>
    </message>
    <message>
      <source>Unsupported host model</source>
      <translation>不支持的主机模型</translation>
    </message>
    <message>
      <source>Host inference input orientation changed; waiting for a new paired frame</source>
      <translation>上位机辅助推理 输入方向已改变，等待新的配对帧</translation>
    </message>
    <message>
      <source>Host depth result belongs to another input orientation</source>
      <translation>上位机深度结果属于另一种输入方向</translation>
    </message>
    <message>
      <source>Loading UniDepthV2-Small (FP16) on the GPU...</source>
      <translation>正在 GPU 上加载 UniDepthV2-Small（FP16）…</translation>
    </message>
    <message>
      <source>Host depth result does not match the selected model</source>
      <translation>上位机深度结果与所选模型不符</translation>
    </message>
    <message>
      <source>Host model ready; waiting for a reliable paired frame</source>
      <translation>上位机模型已就绪，等待可靠的配对帧</translation>
    </message>
    <message>
      <source>Host assisted depth timed out; disable and enable it to retry</source>
      <translation>上位机辅助深度超时，请关闭再开启此选项重试</translation>
    </message>
    <message>
      <source>Host assisted depth process exited (%1): %2</source>
      <translation>上位机辅助深度进程退出（%1）：%2</translation>
    </message>
    <message>
      <source>Host assisted depth is disabled</source>
      <translation>上位机辅助深度已关闭</translation>
    </message>
    <message>
      <source>No paired 576×324 camera and native dToF frame</source>
      <translation>没有配对的 576×324 相机和原生 dToF 帧</translation>
    </message>
    <message>
      <source>UniDepth native runtime is missing; prepare the optional runtime first</source>
      <translation>缺少 UniDepth 原生运行文件，请先准备可选运行环境</translation>
    </message>
    <message>
      <source>Paired frame expired before host inference</source>
      <translation>配对帧在上位机推理前已过期</translation>
    </message>
    <message>
      <source>Cannot send paired frame to host depth process</source>
      <translation>无法将配对帧发送给上位机深度进程</translation>
    </message>
    <message>
      <source>Host depth protocol exceeded its bound</source>
      <translation>上位机深度协议超出大小限制</translation>
    </message>
    <message>
      <source>Invalid host depth packet size</source>
      <translation>上位机深度数据包大小无效</translation>
    </message>
    <message>
      <source>Host depth protocol identity mismatch</source>
      <translation>上位机深度协议身份不匹配</translation>
    </message>
    <message>
      <source>Unexpected host depth result</source>
      <translation>上位机深度结果与当前请求不符</translation>
    </message>
    <message>
      <source>Host depth result belongs to another RGB/dToF pair</source>
      <translation>上位机深度结果属于另一组 RGB/dToF 帧</translation>
    </message>
    <message>
      <source>Host assisted depth result expired</source>
      <translation>上位机辅助深度结果已过期</translation>
    </message>
    <message>
      <source>Invalid host assisted depth result</source>
      <translation>上位机辅助深度结果无效</translation>
    </message>
    <message>
      <source>Host model changed; waiting for a new paired frame</source>
      <translation>推理模型已切换，等待新的配对帧</translation>
    </message>
    <message>
      <source>Selected host model runtime is missing; prepare the optional runtime first</source>
      <translation>所选模型的推理包缺失，请先准备可选推理包</translation>
    </message>
    <message>
      <source>Selected host runtime manifest is invalid</source>
      <translation>所选模型的推理包清单无效</translation>
    </message>
    <message>
      <source>Selected GPU Python environment or model runtime is unavailable</source>
      <translation>所选 GPU Python 环境或模型推理包不可用</translation>
    </message>
    <message>
      <source>Loading %1 on the GPU...</source>
      <translation>正在 GPU 上加载 %1…</translation>
    </message>
    <message>
      <source>Host depth result belongs to another selected model</source>
      <translation>深度结果不属于当前选定模型</translation>
    </message>
    <message>
      <source>Invalid model depth or crop boundary</source>
      <translation>模型深度值或裁剪边界无效</translation>
    </message>
    <message>
      <source>Invalid managed H.265 model input</source>
      <translation>受管 H.265 模型输入无效</translation>
    </message>
    <message>
      <source>Host depth result belongs to another H.265 frame</source>
      <translation>上位机深度结果属于其他 H.265 帧</translation>
    </message>
    <message>
      <source>Host depth result belongs to another native grid</source>
      <translation>主机深度结果属于其他原生测量网格</translation>
    </message>
    <message>
      <source>Loading the host-assisted inference model on the GPU...</source>
      <translation>正在 GPU 上加载上位机辅助推理模型…</translation>
    </message>
    <message>
      <source>Host model ready; waiting for input</source>
      <translation>上位机模型已就绪，等待输入</translation>
    </message>
    <message>
      <source>Invalid dToF output support contract</source>
      <translation>dToF 输出支持范围契约无效</translation>
    </message>
    <message>
      <source>Host depth correction mode changed; waiting for a new measurement</source>
      <translation>上位机深度校正方案已切换，等待新测量</translation>
    </message>
    <message>
      <source>Invalid host depth diagnostic payload</source>
      <translation>主机深度诊断负载无效</translation>
    </message>
    <message>
      <source>The TensorRT-RTX worker executable is missing or unreadable in the installation folder.</source>
      <translation>安装目录中缺少 TensorRT-RTX 推理程序，或当前用户无法读取该文件。</translation>
    </message>
    <message>
      <source>Could not prepare a readable TensorRT-RTX worker and model path.</source>
      <translation>无法为 TensorRT-RTX 推理程序和模型准备可读的运行路径。</translation>
    </message>
      <message><source>Inference device changed; waiting for a new paired frame</source><translation>推理设备已切换，等待新的配对帧</translation></message>
      <message><source>Host depth inference is paused during benchmarking.</source><translation>测速期间暂停上位机深度推理。</translation></message>
    <message><source>Detecting available inference devices...</source><translation>正在检测可用的推理设备…</translation></message>
    <message><source>No usable inference device was found. Open Inference Device in Settings to retry.</source><translation>未找到可用的推理设备。请打开“设置 → 推理设备”，点击“开始测速”重试。</translation></message>
    <message><source>No NVIDIA GPU was detected. Open Inference Device in Settings to select a CPU or compatible GPU.</source><translation>未检测到 NVIDIA 显卡，请在设置中的“推理设备”选择 CPU 或兼容显卡。</translation></message>
    <message><source>Loading the host-assisted inference model...</source><translation>正在加载上位机辅助推理模型…</translation></message>
</context>
  <context>
    <name>RvDepthView</name>
    <message><source>Waiting for a paired RGB frame...</source><translation>等待与深度配对的 RGB 帧…</translation></message>
    <message><source>Waiting for a fresh monocular depth frame...</source><translation>等待新的单目深度帧…</translation></message>
    <message><source>(%1, %2) monocular: %3 m camera-Z</source><translation>(%1, %2) 单目深度：%3 m 相机 Z</translation></message>
    <message>
      <source>(%1, %2) raw prediction: %3 m (radial, unfiltered)</source>
      <translation>(%1, %2) 原始预测：%3 m（径向，未筛选）</translation>
    </message>
    <message>
      <source>Waiting for RV1103 depth</source>
      <translation>等待RV1103深度数据</translation>
    </message>
    <message>
      <source>dToF (%1, %2) -&gt; RGB (%3, %4), radial %5 m</source>
      <translation>dToF (%1, %2) → RGB (%3, %4)，径向 %5 m</translation>
    </message>
    <message>
      <source>Model ready</source>
      <translation>模型已就绪</translation>
    </message>
    <message>
      <source>Model ready; waiting for the first depth frame...</source>
      <translation>模型已就绪，正在生成首帧深度…</translation>
    </message>
    <message>
      <source>Preparing GPU and model. Please wait...</source>
      <translation>正在准备 GPU 和模型，请稍候…</translation>
    </message>
    <message>
      <source>Invalid depth</source>
      <translation>无效深度</translation>
    </message>
    <message>
      <source>Last displayed frame; depth reading expired</source>
      <translation>保留的上一帧画面；深度读数已过期</translation>
    </message>
    <message>
      <source>(%1, %2) prediction: %3 m camera-Z</source>
      <translation>（%1，%2）预测：%3 m camera-Z</translation>
    </message>
    <message>
      <source>Waiting for matching correction points</source>
      <translation>等待与深度图匹配的校正点</translation>
    </message>
    <message>
      <source>Correction point data unavailable for this depth frame</source>
      <translation>本幅深度图的校正点信息不可用</translation>
    </message>
    <message>
      <source>No current dToF correction points (monocular or held scale)</source>
      <translation>本帧无当前 dToF 校正点（单目预测或沿用历史尺度）</translation>
    </message>
    <message>
      <source>ToF %1 | adopted %2 | global %3 | local %4</source>
      <translation>ToF %1 | 实际采用 %2 点 | 全局 %3 | 局部 %4</translation>
    </message>
    <message>
      <source>Yellow rings: global scale | magenta dots: local correction</source>
      <translation>黄圈：全局尺度 | 洋红点：局部校正</translation>
    </message>
    <message>
      <source>Excluded: invalid/quality %1 | boundary %2 | conflict %3 | duplicate %4 | outside %5</source>
      <translation>筛除：无效/质量 %1 | 边界 %2 | 冲突 %3 | 重复 %4 | 范围外 %5</translation>
    </message>
    <message>
      <source>Global scale + local correction</source>
      <translation>全局尺度 + 局部校正</translation>
    </message>
    <message>
      <source>Global scale only</source>
      <translation>仅参与全局尺度</translation>
    </message>
    <message>
      <source>Local correction only</source>
      <translation>仅参与局部校正</translation>
    </message>
    <message>
      <source>ToF %1 | ID %2 | row %3, column %4
%5
Radial %6 m | SNR %7
Projected camera-Z %8 m</source>
      <translation>ToF %1 | ID %2 | 行 %3，列 %4
%5
径向距离 %6 m | SNR %7
投影 camera-Z %8 m</translation>
    </message>
    <message>
      <source>Final camera-Z %1 m | final - ToF %2 m</source>
      <translation>最终 camera-Z %1 m | 最终 − ToF %2 m</translation>
    </message>
    <message>
      <source>Depth is valid but outside the color range (black)</source>
      <translation>深度有效，但超出色标范围（显示为黑色）</translation>
    </message>
    <message>
      <source>No valid final depth at this projection; check the geometric field boundary</source>
      <translation>此投影位置没有有效输出深度，请检查几何视野边界</translation>
    </message>
    <message>
      <source>Pair delta %1 ms | clock budget %2 ms</source>
      <translation>配对时差 %1 ms | 时钟预算 %2 ms</translation>
    </message>
    <message>
      <source>Agreement with an adopted point is not independent accuracy</source>
      <translation>与采用点的一致性不代表独立真值精度</translation>
    </message>
    <message>
      <source>dToF %1 | pair delta %2 ms</source>
      <translation>dToF %1 | 配对差 %2 ms</translation>
    </message>
    <message>
      <source>reused</source>
      <translation>复用测量</translation>
    </message>
    <message>
      <source>new measurement</source>
      <translation>新测量</translation>
    </message>
      <message><source>(%1, %2) dToF estimate: %3 m</source><translation>（%1，%2）dToF 补点估计 %3 m</translation></message>
</context>
  <context>
    <name>RvDtofBoardStream</name>
    <message>
      <source>Invalid candidate stream size</source>
      <translation>候选数据流长度无效</translation>
    </message>
    <message>
      <source>Invalid candidate stream header</source>
      <translation>候选数据流头无效</translation>
    </message>
    <message>
      <source>Unexpected candidate stream payload</source>
      <translation>候选数据流载荷异常</translation>
    </message>
    <message>
      <source>Candidate identity or parameters mismatch</source>
      <translation>候选会话或参数不匹配</translation>
    </message>
    <message>
      <source>Invalid candidate measurement identity</source>
      <translation>候选测量标识无效</translation>
    </message>
    <message>
      <source>Invalid candidate depth values</source>
      <translation>候选深度数值无效</translation>
    </message>
    <message>
      <source>RV1103 candidate stream disconnected</source>
      <translation>RV1103 候选数据流已断开</translation>
    </message>
    <message>
      <source>RV1103 candidate stream timed out</source>
      <translation>RV1103 候选数据流超时</translation>
    </message>
    <message>
      <source>Invalid paired board inference native measurement</source>
      <translation>板端深度与原生测量配对无效</translation>
    </message>
    <message>
      <source>Host contour processing failed</source>
      <translation>上位机轮廓优化失败</translation>
    </message>
    <message>
      <source>HD mode cannot carry a second camera stream</source>
      <translation>高清视频模式收到重复相机数据流</translation>
    </message>
    <message>
      <source>Invalid HD encoder progress or identity</source>
      <translation>高清视频编码进度或会话身份无效</translation>
    </message>
    <message>
      <source>HD encoder status expired in transit</source>
      <translation>高清视频编码状态已过期</translation>
    </message>
    <message>
      <source>Unsupported device calibration</source>
      <translation>不支持此设备标定</translation>
    </message>
  </context>
  <context>
    <name>RvSessionController</name>
    <message><source> · RGB %1 Hz / ToF 15 Hz</source><translation> · RGB %1 Hz / ToF 15 Hz</translation></message>
    <message><source> · No usable ToF projections. Check distance and coverage.</source><translation> · 本帧没有可用的 ToF 投影点，请检查距离和覆盖范围。</translation></message>
    <message><source> · No predicted depth within 0.05–3 m.</source><translation> · 本帧没有 0.05–3 m 范围内的深度。</translation></message>
    <message><source>Depth expired · No new SDK sync group. Waiting for RGB and ToF.</source><translation>深度已过期 · SDK 同步组中断，等待新的 RGB 和 ToF 配对。</translation></message>
    <message><source>Depth expired · Neither RGB nor ToF is arriving.</source><translation>深度已过期 · 暂未收到新的 RGB 和 ToF 帧。</translation></message>
    <message><source>Depth expired · No new ToF frame.</source><translation>深度已过期 · 暂未收到新的 ToF 帧。</translation></message>
    <message><source>Depth expired · No new RGB frame.</source><translation>深度已过期 · 暂未收到新的 RGB 帧。</translation></message>
    <message><source>Depth expired · ToF warning 0x%1. Try moving the object back.</source><translation>深度已过期 · ToF 持续告警 0x%1，请尝试将物体稍微移远。</translation></message>
    <message><source>Depth expired · New pairs arrived but no fresh inference result.</source><translation>深度已过期 · 已收到新配对，等待推理结果。</translation></message>
    <message><source>Depth expired · RGB and ToF are arriving without an eligible pair.</source><translation>深度已过期 · RGB 和 ToF 均在更新，暂未获得符合条件的配对。</translation></message>
    <message><source>Sync pair</source><translation>同步配对</translation></message>
    <message><source>Software pair</source><translation>软件配对</translation></message>
    <message><source>ToF reused</source><translation>软件复用</translation></message>
    <message><source> · Different sensor FOV. Using SDK reference.</source><translation> · 传感器视场与本机对齐记录不符，已使用 SDK 参考标定。</translation></message>
    <message><source>%1 · %2×%3 ToF · %4 points · %5% valid · %6 ms · Δt %7 ms</source><translation>%1 · %2×%3 ToF · %4 个测点 · 有效 %5% · %6 ms · 帧差 %7 ms</translation></message>
    <message><source>Fusion640 needs a verified 90° ToF mount.</source><translation>Fusion640 需要经确认的 90° ToF 安装方向。</translation></message>
    <message><source>Stop synchronized capture before selecting host-assisted depth.</source><translation>请先停止同步采集，再选择上位机辅助推理。</translation></message>
    <message><source>Unavailable in this edition.</source><translation>此版本不可用。</translation></message>
    <message><source>Benefit needs the local GPU runtime and weights on drive F.</source><translation>Benefit 需要 F 盘的本机 GPU 运行环境和权重。</translation></message>
    <message><source>Waiting for Benefit depth...</source><translation>等待 Benefit 深度图…</translation></message>
    <message><source>Benefit uses fixed calibration. Click Start to preview.</source><translation>Benefit 使用固定标定，点击开始即可预览。</translation></message>
    <message><source>Loading Benefit and checking camera calibration...</source><translation>正在加载 Benefit 并核对相机标定…</translation></message>
    <message><source>Benefit timed out. Check the camera and GPU.</source><translation>Benefit 超时，请检查相机和 GPU。</translation></message>
    <message><source>Benefit  %1 FPS  |  ToF %2%  |  Second return %3 px  |  Fixed alignment</source><translation>Benefit  %1 FPS  |  ToF 采纳 %2%  |  第二峰 %3 像素  |  固定对齐</translation></message>
    <message><source>Benefit stopped unexpectedly. Check the camera and GPU.</source><translation>Benefit 异常停止，请检查相机和 GPU。</translation></message>
    <message><source>Stopping Benefit and restoring the camera...</source><translation>正在停止 Benefit 并恢复相机…</translation></message>
    <message><source>Benefit stopped. See details for the cause.</source><translation>Benefit 已停止，请查看详细信息。</translation></message>
    <message><source>Invalid Benefit ToF status.</source><translation>Benefit 收到无效的 ToF 帧状态。</translation></message>
    <message><source>Waiting for native ToF depth...</source><translation>正在等待原生 ToF 深度…</translation></message>
    <message><source>Native %1×%1 ToF depth</source><translation>原生 %1×%1 ToF 深度</translation></message>
    <message><source>The sensor did not confirm 1200K main integration.</source><translation>传感器未确认主积分为 1200K。</translation></message>
    <message><source>Waiting for a new G correction frame...</source><translation>正在等待切换后的 G 校正帧…</translation></message>
    <message><source>Native ToF depth expired</source><translation>原生 ToF 深度已过期</translation></message>
    <message>
      <source>The required host inference files are missing or invalid.</source>
      <translation>上位机推理所需的文件缺失或无效。</translation>
    </message>
    <message>
      <source>Depth 256 | raw prediction (unfiltered, radial m) | inference %1 ms</source>
      <translation>深度 256 | 原始预测（未筛选，径向米）| 推理 %1 ms</translation>
    </message>
    <message>
      <source>Imaging scheme switch was not accepted</source>
      <translation>未接受此成像方案切换</translation>
    </message>
    <message>
      <source>Automatically restoring camera and depth...</source>
      <translation>正在自动恢复相机和深度…</translation>
    </message>
    <message>
      <source>Automatic recovery stopped because the board could not safely restart.</source>
      <translation>板端未能安全重启，已停止自动恢复。</translation>
    </message>
    <message>
      <source>Click Start or Reconnect to attempt a controlled sensor reset. If recovery fails, the fault and ownership remain protected.</source>
      <translation>可点击“开始”或“立即重连”尝试复位传感器。恢复失败时仍保留故障和所有权保护。</translation>
    </message>
    <message>
      <source>Host assisted depth expired; waiting for a new reliable frame</source>
      <translation>上位机辅助深度已过期，等待新的可靠帧</translation>
    </message>
    <message>
      <source>Global scale</source>
      <translation>全局尺度</translation>
    </message>
    <message>
      <source>Using last dToF scale %1 | reference %2 s ago | inference %3 ms</source>
      <translation>沿用最近 dToF 尺度 %1 | 参考距今 %2 秒 | 推理 %3 ms</translation>
    </message>
    <message>
      <source>Monocular estimate, not dToF corrected | inference %1 ms | age %2 ms</source>
      <translation>单目估计，未经 dToF 校正 | 推理 %1 ms | 帧龄 %2 ms</translation>
    </message>
    <message>
      <source>Scale + local correction</source>
      <translation>尺度和局部修正</translation>
    </message>
    <message>
      <source>ToF anchors: %1 | scale %2 | inference %3 ms | age %4 ms</source>
      <translation>ToF 锚点：%1 | 尺度 %2 | 推理 %3 ms | 帧龄 %4 ms</translation>
    </message>
    <message>
      <source>Waiting for a paired 576×324 camera and dToF frame</source>
      <translation>等待配对的 576×324 相机和 dToF 帧</translation>
    </message>
    <message>
      <source>Selected model frames did not arrive; check board status</source>
      <translation>未收到所选模型的新帧，请检查板端状态</translation>
    </message>
    <message>
      <source>Model or preview switch timed out; check board status</source>
      <translation>模型或相机配置切换超时，请检查板端状态</translation>
    </message>
    <message>
      <source>Preview switch failed; check board status</source>
      <translation>分辨率切换失败，请检查板端状态</translation>
    </message>
    <message>
      <source>Model or preview confirmation mismatch; check board status</source>
      <translation>模型或相机配置确认不一致，请检查板端状态</translation>
    </message>
    <message>
      <source>VLC 3 with H.265 support is required for the managed camera</source>
      <translation>受管相机需要支持 H.265 的 VLC 3，请检查 VLC 安装和后端设置</translation>
    </message>
    <message>
      <source>Stopped</source>
      <translation>已停止</translation>
    </message>
    <message>
      <source>Model and preview selected; click Start</source>
      <translation>模型和相机配置已选择，请点击“开始”</translation>
    </message>
    <message>
      <source>Connecting</source>
      <translation>连接中</translation>
    </message>
    <message>
      <source>Opening RTSP stream...</source>
      <translation>正在打开 RTSP 流…</translation>
    </message>
    <message>
      <source>Buffering</source>
      <translation>缓冲中</translation>
    </message>
    <message>
      <source>Waiting for H.265 video data...</source>
      <translation>正在等待 H.265 视频数据…</translation>
    </message>
    <message>
      <source>The stream is temporarily unavailable</source>
      <translation>视频流暂时不可用</translation>
    </message>
    <message>
      <source>Connected</source>
      <translation>已连接</translation>
    </message>
    <message>
      <source>Playing</source>
      <translation>播放中</translation>
    </message>
    <message>
      <source>Low-latency RTSP video</source>
      <translation>低延迟 RTSP 原视频</translation>
    </message>
    <message>
      <source>Media playback error</source>
      <translation>媒体播放错误</translation>
    </message>
    <message>
      <source>Error</source>
      <translation>错误</translation>
    </message>
    <message>
      <source>Camera is not started</source>
      <translation>摄像头未启动</translation>
    </message>
    <message>
      <source>Unsupported depth configuration: board processing requires bilinear 288/384; guided processing requires host and 576 camera.</source>
      <translation>不支持的深度配置：板端仅支持双线性288/384；引导处理需要上位机及576相机。</translation>
    </message>
    <message>
      <source>Switching work mode...</source>
      <translation>工作模式切换中…</translation>
    </message>
    <message>
      <source>Enter a valid nv12:// or rtsp:// address</source>
      <translation>请输入有效的 nv12:// 或 rtsp:// 地址</translation>
    </message>
    <message>
      <source>Managed camera confirmation is missing; click Start</source>
      <translation>缺少受管相机配置回执，请点击“开始”重新确认</translation>
    </message>
    <message>
      <source>NV12: host color conversion and rectification</source>
      <translation>NV12：上位机颜色转换与去畸变</translation>
    </message>
    <message>
      <source>Reconnecting</source>
      <translation>断线重连</translation>
    </message>
    <message>
      <source>%1; reconnect %2 in %3 ms</source>
      <translation>%1；%3 ms 后进行第 %2 次重连</translation>
    </message>
    <message>
      <source>Managed camera status changed or became unavailable</source>
      <translation>受管相机状态已变化或暂时无法查询</translation>
    </message>
    <message>
      <source>Managed camera encoder progress stopped; check board status</source>
      <translation>受管相机编码进度停止，请检查板端状态</translation>
    </message>
    <message>
      <source>Disconnected / No data</source>
      <translation>未连接 / 无数据</translation>
    </message>
    <message>
      <source>Uncompressed 2304 camera frames are no longer supported; select H.265 camera mode</source>
      <translation>不再支持未压缩的 2304 相机帧，请选择 H.265 相机模式</translation>
    </message>
    <message>
      <source>Waiting for selected model frames...</source>
      <translation>正在等待所选模型的新帧…</translation>
    </message>
    <message>
      <source>Camera-only mode; depth inference paused</source>
      <translation>仅相机模式，深度推理已暂停</translation>
    </message>
    <message>
      <source>Managed H.265 source dimensions do not match 2304 x 1296</source>
      <translation>受管 H.265 视频源尺寸与 2304 x 1296 不符</translation>
    </message>
    <message>
      <source>Candidate receipt mismatch</source>
      <translation>板端候选回执不匹配</translation>
    </message>
    <message>
      <source>Candidate confirmation is missing</source>
      <translation>缺少板端候选确认</translation>
    </message>
    <message>
      <source>RV1103 | %1 | 384×256 | compute %2 ms</source>
      <translation>RV1103 | %1 | 384×256 | 计算 %2 ms</translation>
    </message>
    <message>
      <source>Waiting for RV1103 candidate output</source>
      <translation>等待 RV1103 候选结果</translation>
    </message>
    <message>
      <source>RGB and native dToF active; B0 inference stopped</source>
      <translation>RGB 和原生 dToF 采集中；B0 推理已停止</translation>
    </message>
    <message>
      <source>RGB 576x324 | %1 FPS | native dToF active | B0 stopped</source>
      <translation>RGB 576×324 | %1 FPS | 原生 dToF 采集中 | B0 已停止</translation>
    </message>
    <message>
      <source>%1 | ToF %2 x %3 | points %4 | inference %5 ms | age %6 ms</source>
      <translation>%1 | ToF %2×%3 | 测点 %4 | 推理 %5 ms | 帧龄 %6 ms</translation>
    </message>
    <message>
      <source>Select a retained host model or RV1103 on-board inference scheme for depth inference.</source>
      <translation>请选择上位机辅助推理或板端推理。</translation>
    </message>
    <message>
      <source>RGB and native dToF active</source>
      <translation>RGB 与原生 dToF 正在运行</translation>
    </message>
    <message>
      <source>Waiting for the selected board depth settings</source>
      <translation>等待新的 板端推理 处理设置生效</translation>
    </message>
    <message>
      <source>This board runtime does not provide the same-frame native input required for host contour processing</source>
      <translation>板端程序尚未提供上位机轮廓优化所需的同帧原生数据</translation>
    </message>
    <message>
      <source> | host contour %1 ms</source>
      <translation> | 上位机轮廓优化 %1 ms</translation>
    </message>
    <message>
      <source>Device selected; click Start when ready.</source>
      <translation>设备已选择，请按需点击“开始”。</translation>
    </message>
    <message>
      <source>Device changed</source>
      <translation>设备已更换</translation>
    </message>
    <message>
      <source>Device FOV does not match the selected calibration.</source>
      <translation>设备 FOV 与所选标定配置不匹配。</translation>
    </message>
    <message>
      <source>Open Settings &gt; Device Manager to review this device.</source>
      <translation>请打开“设置 → 设备管理”核对该设备。</translation>
    </message>
    <message>
      <source>Waiting for a managed H.265 frame for host inference</source>
      <translation>等待受管 H.265 视频帧进行上位机推理</translation>
    </message>
    <message>
      <source>Host inference from H.265; no synchronized dToF</source>
      <translation>H.265 上位机推理；无同步 dToF</translation>
    </message>
    <message>
      <source>H.265 video and host inference</source>
      <translation>H.265 视频与上位机推理</translation>
    </message>
    <message>
      <source>H.265 video and native %1×%2 ToF</source>
      <translation>H.265 视频与 %1×%2 原生 ToF</translation>
    </message>
    <message>
      <source>RV1103 | %1 | %2×%3 | compute %4 ms</source>
      <translation>RV1103 | %1 | %2×%3 | 计算 %4 ms</translation>
    </message>
    <message>
      <source>RGB paused for high-resolution depth</source>
      <translation>高分辨率深度模式，RGB已暂停</translation>
    </message>
    <message>
      <source>Depth 256 | valid coverage %1% | inference %2 ms | age %3 ms</source>
      <translation>深度 256 | 有效覆盖 %1% | 推理 %2 ms | 帧龄 %3 ms</translation>
    </message>
    <message>
      <source>DEPTHOR V3 %1 | inference %2 ms | age %3 ms | experimental</source>
      <translation>DEPTHOR V3 %1 | 推理 %2 ms | 帧龄 %3 ms | 实验</translation>
    </message>
    <message>
      <source>This host depth model requires 48×32 dToF. Stop capture and save compatible settings before switching from DEPTHOR V3 with 8×8.</source>
      <translation>此主机深度模型要求 48×32 dToF。请先停止采集并保存兼容参数，再从使用 8×8 的 DEPTHOR V3 切换。</translation>
    </message>
    <message>
      <source>Selected model does not support the current %1×%2 native ToF grid. Stop capture and save compatible settings first.</source>
      <translation>所选模型不支持当前%1×%2原生ToF网格。请先停止采集并保存兼容参数。</translation>
    </message>
    <message>
      <source>Required board files are missing.</source>
      <translation>板端缺少成像所需文件。</translation>
    </message>
    <message>
      <source>The board capture script is unavailable or unsupported.</source>
      <translation>板端采集脚本不可用或不受支持。</translation>
    </message>
    <message>
      <source>The on-board inference model checksum does not match.</source>
      <translation>板端推理模型的校验值不符。</translation>
    </message>
    <message>
      <source>The on-board inference runtime is incomplete.</source>
      <translation>板端推理运行环境不完整。</translation>
    </message>
    <message>
      <source>RV1103 | %1 | %2×256 | compute %3 ms</source>
      <translation>RV1103 | %1 | %2×256 | 计算 %3 ms</translation>
    </message>
    <message>
      <source> | dToF-supported output %1%; outside support is unknown</source>
      <translation> | dToF 支持区域 %1%；区域外为未知深度</translation>
    </message>
    <message>
      <source>No connected current dToF correction support; depth is unknown</source>
      <translation>本帧没有连续的 dToF 校正支持区域；深度为未知</translation>
    </message>
    <message>
      <source>dToF Parameter Tuning</source>
      <translation>dToF 参数调试</translation>
    </message>
    <message>
      <source>Stop dToF tuning before selecting another device.</source>
      <translation>请先停止 dToF 调试，再选择其他设备。</translation>
    </message>
    <message>
      <source>RV1103 is owned by dToF tuning. Stop it before starting shared imaging.</source>
      <translation>RV1103 正由 dToF 参数调试占用，请先停止调试再启动共享成像。</translation>
    </message>
    <message>
      <source> | dToF geometric field %1%; continuous predicted depth inside</source>
      <translation> | dToF 几何视野 %1%；范围内保留连续预测深度</translation>
    </message>
    <message>
      <source> | Local recovery: %1 anchors</source>
      <translation> | 局部恢复：%1 个锚点</translation>
    </message>
    <message>
      <source> | Global fit unavailable; current local correction only</source>
      <translation> | 全局拟合未更新，仅当前局部校正</translation>
    </message>
    <message>
      <source> | ToF %1: %2 | pair delta %3 ms</source>
      <translation> | ToF %1：%2 | 配对差 %3 ms</translation>
    </message>
    <message>
      <source>reused</source>
      <translation>复用测量</translation>
    </message>
    <message>
      <source>new measurement</source>
      <translation>新测量</translation>
    </message>
    <message>
      <source>Connect a device using USB one-click connection in Device Manager.</source>
      <translation>请在「设置 → 设备管理」中使用「USB 一键连接」添加设备。</translation>
    </message>
      <message>
    <source>Select host-assisted inference for depth inference.</source>
    <translation>请选择上位机辅助推理以生成深度图。</translation>
  </message>
  <message>
    <source>The board capture runtime is incomplete.</source>
    <translation>板端采集运行文件不完整。</translation>
  </message>
    <message>
      <source>Starting camera and depth capture...</source>
      <translation>正在启动摄像头和深度采集…</translation>
    </message>
    <message><source>The previous board capture identity is unavailable. Reconnect from Device Manager.</source><translation>无法确认上一轮板端采集的身份。请在设备管理中重新连接。</translation></message>
    <message>
      <source>reused measurement</source>
      <translation>复用测量</translation>
    </message>
    <message><source>Metric depth unavailable: waiting for reliable dToF correction</source><translation>米制深度暂不可用，等待可靠的 ToF 校正</translation></message>
    <message><source>Waiting for SDK camera frames...</source><translation>等待 SDK 视频帧…</translation></message>
    <message><source>The SDK imaging switch did not complete.</source><translation>SDK 成像档位切换未完成。</translation></message>
    <message><source>Recovering the SDK capture session...</source><translation>正在恢复 SDK 采集会话…</translation></message>
    <message><source>Waiting for the current SDK capture generation...</source><translation>等待当前 SDK 采集会话的帧…</translation></message>
    <message><source>Waiting for SDK depth frames...</source><translation>等待 SDK 深度帧…</translation></message>
    <message><source>Waiting for the selected host depth frames...</source><translation>等待所选上位机模型的深度帧…</translation></message>
    <message><source>Stopping</source><translation>正在停止</translation></message>
</context>
  <context>
    <name>TactileView</name>
    <message>
      <source>Point color and lift: Z pressure</source>
      <translation>测点颜色与抬升：Z 向下压力</translation>
    </message>
    <message>
      <source>Device disconnected / data unavailable</source>
      <translation>设备未连接/数据不可用</translation>
    </message>
    <message>
      <source>Raw counts</source>
      <translation>原始计数</translation>
    </message>
    <message>
      <source>Interpolated counts</source>
      <translation>插值 counts</translation>
    </message>
    <message>
      <source>Delta counts</source>
      <translation>相对零点计数</translation>
    </message>
  </context>
  <context>
    <name>TactileVisualizationWidget</name>
    <message>
      <source>Waiting for sensor data...</source>
      <translation>正在等待传感器数据…</translation>
    </message>
    <message>
      <source>Auto zeroing... Keep the sensor unloaded.</source>
      <translation>正在自动置零，请保持传感器无受力…</translation>
    </message>
    <message>
      <source>Delta zero set</source>
      <translation>delta 置零完成</translation>
    </message>
    <message>
      <source>Display gain</source>
      <translation>显示倍率</translation>
    </message>
    <message>
      <source>Arrow thickness gain</source>
      <translation>箭头粗细倍率</translation>
    </message>
    <message>
      <source>Resultant arrow size gain</source>
      <translation>合力箭头大小倍率</translation>
    </message>
    <message>
      <source>The connected serial port was removed.</source>
      <translation>已连接的串口设备已拔出。</translation>
    </message>
    <message>
      <source>Scale the entire resultant arrow from 0.1x to 10x around its base, including the shaft and head. 1x uses the current display and thickness gains.</source>
      <translation>以箭尾为基准，将合力箭头的箭杆和箭头整体缩放至 0.1～10 倍。1 倍使用当前显示倍率和箭头粗细倍率。</translation>
    </message>
    <message>
      <source>Display jump limit</source>
      <translation>显示突变阈值</translation>
    </message>
    <message>
      <source>Noise threshold</source>
      <translation>噪声阈值</translation>
    </message>
    <message>
      <source>Display interpolation</source>
      <translation>显示插值</translation>
    </message>
    <message>
      <source>Display method</source>
      <translation>显示方式</translation>
    </message>
    <message>
      <source>Display skips: %1</source>
      <translation>显示跳过：%1</translation>
    </message>
    <message>
      <source>Zero-point delta per output · counts</source>
      <translation>各输出点零点差值 · counts</translation>
    </message>
    <message>
      <source>Zero-point delta per output · counts (held)</source>
      <translation>各输出点零点差值 · counts（保持）</translation>
    </message>
    <message>
      <source>Hardware display: X/Y components at or below this absolute threshold become zero in the model, chart and list. Z always passes through, whether suppression is on or off. Tare is subtracted first. Default: 150 counts.</source>
      <translation>硬件显示中，X、Y 分量的绝对值不超过阈值时，在模型、曲线和列表中归零。无论抑制开关状态如何，Z 分量始终正常显示。先减去零点基线，再进行抑制。默认阈值为 150 counts。</translation>
    </message>
    <message>
      <source>Only the difference from the zero baseline is shown. X/Y follow the noise threshold; Z is never noise-suppressed. -- means no valid zero baseline or data. Added points use surface interpolation.</source>
      <translation>仅显示相对零点基线的差值。X、Y 使用轻微读数阈值，Z 始终不受抑制。“--”表示没有有效零点基线或数据。新增点采用表面插值。</translation>
    </message>
    <message>
      <source>Hide chart and values list</source>
      <translation>隐藏曲线和数据列表</translation>
    </message>
    <message>
      <source>Hardware only: compare every axis with the last displayed raw frame. Reject the whole display frame above this limit; CRC/range errors are always skipped. Current readings remain in the list, following the display noise threshold. Increase the limit if a real force step is intentionally large.</source>
      <translation>仅用于硬件：逐轴与上一份已显示的原始帧比较，超出阈值时跳过整帧显示；CRC 或量程错误始终跳过。列表仍显示当前读数，并应用轻微读数抑制阈值。若确有较大的力变化，可调高此阈值。</translation>
    </message>
    <message>
      <source>%1 tactile output points</source>
      <translation>%1 触觉输出点</translation>
    </message>
    <message>
      <source>Measured point</source>
      <translation>原始测点</translation>
    </message>
    <message>
      <source>Measured points</source>
      <translation>原始测点</translation>
    </message>
    <message>
      <source>Interpolated output point</source>
      <translation>插值输出点</translation>
    </message>
    <message>
      <source>Measured points plus surface interpolation</source>
      <translation>原始测点与表面插值点</translation>
    </message>
    <message>
      <source>Choose the output point count shared by the model, chart and list.</source>
      <translation>选择模型、曲线和列表共同使用的输出点数。</translation>
    </message>
    <message>
      <source>X displayed / delta</source>
      <translation>X 显示值 / delta</translation>
    </message>
    <message>
      <source>Y displayed / delta</source>
      <translation>Y 显示值 / delta</translation>
    </message>
    <message>
      <source>Z displayed / delta</source>
      <translation>Z 显示值 / delta</translation>
    </message>
    <message>
      <source>Display / delta per point · counts</source>
      <translation>各输出点显示值 / delta · counts</translation>
    </message>
    <message>
      <source>Display / delta per point · counts (held)</source>
      <translation>各输出点显示值 / delta · counts（保持）</translation>
    </message>
    <message>
      <source>Hardware display: each axis at or below this absolute threshold becomes zero in the model, chart and list. Delta uses the original tare baseline before suppression. Raw diagnostics keep all received values. Default: 150 counts.</source>
      <translation>硬件显示中，各轴分量的绝对值不超过阈值时，模型、曲线和列表中的显示值归零。delta 先根据原始零点基线计算，再进行抑制。原始数据诊断保留全部接收值。默认阈值为 150 counts。</translation>
    </message>
    <message>
      <source>Select a row to plot that output point. Added points use surface interpolation. Display and delta columns follow the noise threshold; delta is calculated from the original baseline. -- means not tared. Full sensor values remain in Raw data / diagnostics.</source>
      <translation>选择一行查看对应输出点的曲线。新增点采用表面插值；显示值与 delta 列均使用轻微读数阈值，delta 从原始零点基线计算。“--”表示尚未设置零点。完整传感器数据可在“原始数据 / 诊断”中查看。</translation>
    </message>
    <message>
      <source>1 point per interval</source>
      <translation>一档 · 相邻点间插入 1 点</translation>
    </message>
    <message>
      <source>2 points per interval</source>
      <translation>二档 · 相邻点间插入 2 点</translation>
    </message>
    <message>
      <source>Response timeout</source>
      <translation>响应超时</translation>
    </message>
    <message>
      <source>Request gap</source>
      <translation>请求后间隔</translation>
    </message>
    <message>
      <source>x</source>
      <translation>倍</translation>
    </message>
    <message>
      <source>counts</source>
      <translation>counts</translation>
    </message>
    <message>
      <source>counts/frame</source>
      <translation>counts/帧</translation>
    </message>
    <message>
      <source>ms</source>
      <translation>ms</translation>
    </message>
    <message>
      <source>Suppress small readings (hardware only)</source>
      <translation>抑制轻微读数（仅硬件）</translation>
    </message>
    <message>
      <source>Noise threshold: </source>
      <translation>噪声阈值：</translation>
    </message>
    <message>
      <source> counts</source>
      <translation> counts</translation>
    </message>
    <message>
      <source>3D visualization only: after CRC, range and jump checks, each axis at or below this absolute threshold becomes zero. Tare is subtracted first. Tables, curves and raw diagnostics keep full readings and deltas. The default 150 counts covers the observed stationary noise; adjust it for your sensor.</source>
      <translation>仅影响三维模型：通过 CRC、量程与大跳变检查后，各轴数值的绝对值不超过阈值时归零；设置零点后先计算差值。表格、曲线与原始诊断保留完整读数及差值。默认 150 counts 覆盖本次实测静置噪声，请按传感器情况调整。</translation>
    </message>
    <message>
      <source> · noise suppression ≤ %1 counts</source>
      <translation> · 噪声抑制 ≤ %1 counts</translation>
    </message>
    <message>
      <source>P%1 · displayed counts · time (s)</source>
      <translation>P%1 · 显示值 / counts · 时间（秒）</translation>
    </message>
    <message>
      <source>X display / delta</source>
      <translation>X 显示值 / 差值</translation>
    </message>
    <message>
      <source>Y display / delta</source>
      <translation>Y 显示值 / 差值</translation>
    </message>
    <message>
      <source>Z display / delta</source>
      <translation>Z 显示值 / 差值</translation>
    </message>
    <message>
      <source>Unfiltered raw: %1. Displayed values within the noise threshold are zeroed.</source>
      <translation>未处理的原始值：%1。阈值范围内的显示读数已归零。</translation>
    </message>
    <message>
      <source>Displayed readings and deltas are noise suppressed. Original unfiltered readings are available in Raw data / diagnostics. Tare is subtracted before suppressing deltas.</source>
      <translation>显示读数和差值已进行噪声抑制。未处理的原始读数可在“原始数据 / 诊断”中查看；差值先减去原始零点，再进行噪声抑制。</translation>
    </message>
    <message>
      <source>Disconnecting...</source>
      <translation>正在断开…</translation>
    </message>
    <message>
      <source>Waiting for the serial port to close. If this persists, unplug/replug the USB device.</source>
      <translation>正在等待串口关闭。如持续未完成，请拔下再插回 USB 设备。</translation>
    </message>
    <message>
      <source>Display mode</source>
      <translation>显示模式</translation>
    </message>
    <message>
      <source>XYZ axes</source>
      <translation>XYZ 三轴</translation>
    </message>
    <message>
      <source>Dot matrix</source>
      <translation>点阵</translation>
    </message>
    <message>
      <source>Point colors show Z pressure from 0 to 2500 counts; higher values keep the maximum color. Dot matrix spheres rise outward with positive Z only. X/Y do not move the dots; zero or negative Z leaves them on the surface.</source>
      <translation>测点颜色表示 0～2500 counts 的 Z 向下压力，超过上限时保持最大颜色。点阵小球仅随正向 Z 压力向表面外侧抬升；X/Y 不影响位移，Z 为零或负值时保持在表面。</translation>
    </message>
    <message>
      <source>Display gain: </source>
      <translation>显示倍率：</translation>
    </message>
    <message>
      <source>Scale arrow lengths or dot lift from 0.1x to 100x. Dot lift scales linearly with positive Z and gain; arrow lengths remain capped. Raw data, delta and curves stay unchanged.</source>
      <translation>调节箭头长度或点阵抬升距离为 0.1～100 倍。点阵位移与正向 Z 压力及倍率成正比；箭头长度仍保留上限。原始值、相对零点值和曲线不变。</translation>
    </message>
    <message>
      <source>Copy all raw data</source>
      <translation>复制全部原始数据</translation>
    </message>
    <message>
      <source>The SDK always verifies the CRC. Corrupt replies are counted and discarded.</source>
      <translation>SDK 始终校验 CRC。校验失败的回包会计入错误统计并丢弃。</translation>
    </message>
    <message>
      <source>Zero failed. Wait for a valid reading and try again.</source>
      <translation>置零失败，请等待读数有效后重试。</translation>
    </message>
    <message>
      <source>Connection settings</source>
      <translation>连接设置</translation>
    </message>
    <message>
      <source>Could not identify the sensor model. Check the baud rate and device ID, then connect again.</source>
      <translation>无法确认传感器型号。请检查波特率和从站 ID，然后重新连接。</translation>
    </message>
    <message>
      <source>No valid sensor response. Check the serial port, baud rate and device ID.</source>
      <translation>未收到有效传感器回包，请检查串口、波特率和设备地址。</translation>
    </message>
    <message>
      <source>Delay after each completed serial request. Changes apply during acquisition; response time is additional. The display refreshes separately.</source>
      <translation>每次串口请求完成后的等待时间，采集中修改会直接生效；单次请求的响应耗时需另计。界面刷新独立进行。</translation>
    </message>
    <message>
      <source>Minimize connection settings</source>
      <translation>最小化连接设置</translation>
    </message>
    <message>
      <source>Minimize display settings</source>
      <translation>最小化显示设置</translation>
    </message>
    <message>
      <source>Connect sensor</source>
      <translation>连接传感器</translation>
    </message>
    <message>
      <source>Disconnect</source>
      <translation>断开连接</translation>
    </message>
    <message>
      <source>Raw data / diagnostics</source>
      <translation>原始数据 / 诊断</translation>
    </message>
    <message>
      <source>Refresh ports</source>
      <translation>刷新串口</translation>
    </message>
    <message>
      <source>Verify CRC</source>
      <translation>校验 CRC</translation>
    </message>
    <message>
      <source>All 64 registers and raw RTU frames</source>
      <translation>完整 64 个寄存器与原始 RTU 报文</translation>
    </message>
    <message>
      <source>Serial port</source>
      <translation>串口</translation>
    </message>
    <message>
      <source>0 is the vendor public address: single-device bus only. New device IDs must be 1-127; 0 cannot be written.</source>
      <translation>0 为厂家公共地址，仅适用于单设备总线。新设备地址必须为 1-127，不能写入 0。</translation>
    </message>
    <message>
      <source>Timeout </source>
      <translation>响应超时 </translation>
    </message>
    <message>
      <source>Gap </source>
      <translation>请求后间隔 </translation>
    </message>
    <message>
      <source> ms</source>
      <translation> ms</translation>
    </message>
    <message>
      <source>Invalid connection settings</source>
      <translation>连接参数无效</translation>
    </message>
    <message>
      <source>%1: %2</source>
      <translation>%1：%2</translation>
    </message>
    <message>
      <source>Hardware data</source>
      <translation>真实硬件数据</translation>
    </message>
    <message>
      <source>No current hardware data</source>
      <translation>当前无有效硬件数据</translation>
    </message>
    <message>
      <source>Showing last valid hardware frame</source>
      <translation>显示上一有效硬件帧</translation>
    </message>
    <message>
      <source>Reverse Z arrow direction</source>
      <translation>翻转 Z 轴箭头方向</translation>
    </message>
    <message>
      <source>Reverse only the Z direction of force arrows, including the Z component of resultants. Raw readings, tables, curves, point colors and dot displacement are unchanged.</source>
      <translation>仅翻转受力箭头的 Z 方向，包括合力的 Z 分量；原始读数、表格、曲线、测点颜色和点阵位移保持不变。</translation>
    </message>
    <message>
      <source> | %1 ID %2 | RX accepted %3/%4 | CRC errors %5 | Timeouts %6 | Protocol errors %7</source>
      <translation> | %1 ID %2 | 接受 %3/%4 | CRC 错误 %5 | 超时 %6 | 协议错误 %7</translation>
    </message>
    <message>
      <source> | CRC OFF: data unverified</source>
      <translation> | CRC 已关闭：数据未经校验</translation>
    </message>
    <message>
      <source>Latest received frame (diagnostic snapshot, not necessarily valid or current).
</source>
      <translation>最近收到的报文（诊断快照，不代表有效或当前数据）。
</translation>
    </message>
    <message>
      <source>Point</source>
      <translation>测点</translation>
    </message>
    <message>
      <source>Model visibility</source>
      <translation>模型可见度</translation>
    </message>
    <message>
      <source>0% hidden; 100% opaque. Lower visibility reveals pressure inside the model.</source>
      <translation>0% 隐藏，100% 不透明。降低可见度可查看模型内部的压力箭头。</translation>
    </message>
    <message>
      <source>XYZ components</source>
      <translation>XYZ 三轴</translation>
    </message>
    <message>
      <source>X red / Y green / Z blue; no Z display threshold. Z points into the surface.</source>
      <translation>X 红 / Y 绿 / Z 蓝；Z 无显示阈值，正压力朝向模型内部。</translation>
    </message>
    <message>
      <source>Fingertip tactile</source>
      <translation>指尖触觉</translation>
    </message>
    <message>
      <source>Terminal tactile</source>
      <translation>末端触觉</translation>
    </message>
    <message>
      <source>Ultrathin tactile</source>
      <translation>超薄触觉</translation>
    </message>
    <message>
      <source>Collapse sensor choices</source>
      <translation>收起触觉模型切换按钮</translation>
    </message>
    <message>
      <source>Expand sensor choices</source>
      <translation>展开触觉模型切换按钮</translation>
    </message>
    <message>
      <source>Tactile visualization</source>
      <translation>磁触觉可视化</translation>
    </message>
    <message>
      <source>Pause simulation</source>
      <translation>暂停模拟</translation>
    </message>
    <message>
      <source>3D view unavailable: %1</source>
      <translation>三维视图不可用：%1</translation>
    </message>
    <message>
      <source>Point forces</source>
      <translation>点力箭头</translation>
    </message>
    <message>
      <source>Resultant</source>
      <translation>合力箭头</translation>
    </message>
    <message>
      <source>Reset view</source>
      <translation>重置视角</translation>
    </message>
    <message>
      <source>Front view</source>
      <translation>正面视角</translation>
    </message>
    <message>
      <source>P%1 · raw counts · time (s)</source>
      <translation>P%1 · 原始值 / counts · 时间（秒）</translation>
    </message>
    <message>
      <source>Set delta zero point</source>
      <translation>设置 delta 零点</translation>
    </message>
    <message>
      <source>Raw / delta per point · counts</source>
      <translation>各测点原始值 / delta · counts</translation>
    </message>
    <message>
      <source>X raw / delta</source>
      <translation>X 原始 / delta</translation>
    </message>
    <message>
      <source>Y raw / delta</source>
      <translation>Y 原始 / delta</translation>
    </message>
    <message>
      <source>Z raw / delta</source>
      <translation>Z 原始 / delta</translation>
    </message>
    <message>
      <source>Select a row to plot that point. Delta = raw - tare baseline; -- means not tared. X/Y raw: -32767 to 32767; Z raw: 0 to 32767.</source>
      <translation>选择表格行查看该测点曲线。delta = 原始值 − 去皮基准；-- 表示尚未去皮。X/Y 原始范围：-32767～32767；Z：0～32767。</translation>
    </message>
    <message>
      <source>Original points</source>
      <translation>原始测点</translation>
    </message>
    <message>
      <source>Interpolation 1: insert one point per interval</source>
      <translation>一档插值：相邻点之间插入 1 点</translation>
    </message>
    <message>
      <source>Interpolation 2: insert two points per interval</source>
      <translation>二档插值：相邻点之间插入 2 点</translation>
    </message>
    <message>
      <source>Densify both directions on the model surface. Display only; raw values and resultants stay unchanged.</source>
      <translation>沿模型表面横纵加密，仅用于显示；不改变原始值与合力。</translation>
    </message>
    <message>
      <source>P%1 · delta counts · time (s)</source>
      <translation>P%1 · delta / counts · 时间（秒）</translation>
    </message>
    <message>
      <source>Display jump limit: </source>
      <translation>显示突变阈值：</translation>
    </message>
    <message>
      <source> counts/frame</source>
      <translation> counts/帧</translation>
    </message>
    <message>
      <source>Hardware only: compare every axis with the last displayed raw frame. Reject the whole display frame above this limit; CRC/range errors are always skipped. Raw table values remain visible. Increase the limit if a real force step is intentionally large.</source>
      <translation>仅用于硬件：各测点各轴与上一帧可信原始值比较，超限则整帧不更新曲线和箭头；CRC 错误或越界始终跳过，表格仍保留原始值。真实受力突变较大时可提高阈值。</translation>
    </message>
    <message>
      <source>Display skips: %1 | %2</source>
      <translation>显示跳过 %1 帧 | %2</translation>
    </message>
    <message>
      <source>Dashed line: interpolation across missing samples (up to 500 ms). Arrows interpolate trusted values over 100 ms.</source>
      <translation>虚线表示跨缺失样本的插值（最多 500 毫秒）；箭头在可信数值之间以 100 毫秒平滑过渡。</translation>
    </message>
    <message>
      <source>Display settings</source>
      <translation>显示设置</translation>
    </message>
    <message>
      <source>Hide chart and raw values list</source>
      <translation>隐藏折线图和原始值列表</translation>
    </message>
    <message>
      <source>Show communication status</source>
      <translation>显示通信状态</translation>
    </message>
    <message>
      <source>Raw / delta per point · counts (held)</source>
      <translation>各测点原始值 / delta · counts（保持）</translation>
    </message>
    <message>
      <source>Use the latest valid SDK reading as the software zero. Invalid or out-of-range readings cannot be used.</source>
      <translation>使用 SDK 最近一次有效读数设置软件零点。无效或超量程的读数无法置零。</translation>
    </message>
    <message>
      <source>Held: %1</source>
      <translation>已保持上一可信帧：%1</translation>
    </message>
    <message>
      <source>Current frame</source>
      <translation>当前帧</translation>
    </message>
    <message>
      <source>Arrow length gain: </source>
      <translation>箭头长度倍率：</translation>
    </message>
    <message>
      <source> x</source>
      <translation> 倍</translation>
    </message>
    <message>
      <source>Scale the lengths of all force arrows from 0.1x to 100x. Raw data, delta, curves and rejection limit stay unchanged. Arrow lengths remain capped; 1x restores the original length.</source>
      <translation>调节全部力箭头的长度为 0.1～100 倍。原始值、delta、曲线和过滤阈值不变。箭头保留最大长度限制；1 倍恢复原始长度。</translation>
    </message>
    <message>
      <source>Arrow thickness gain: </source>
      <translation>箭头粗细倍率：</translation>
    </message>
    <message>
      <source>Scale the shaft and head widths of all force arrows from 0.1x to 10x. Length uses its own gain; 1x restores the original thickness.</source>
      <translation>调节全部力箭头的箭杆及头部宽度为 0.1～10 倍。长度使用独立倍率；1 倍恢复原始粗细。</translation>
    </message>
    <message>
      <source>Device parameter ID %1; baud %2; responding ID %3. Parameter readback alone does not prove persistence.</source>
      <translation>设备参数地址 %1；波特率 %2；本次应答地址 %3。参数读回本身不代表已断电保存。</translation>
    </message>
    <message>
      <source>Device configuration failed: %1</source>
      <translation>设备配置失败：%1</translation>
    </message>
    <message>
      <source>Configuration interrupted; device state may have changed. Reconnect and read parameters before another write.</source>
      <translation>配置操作已中断，设备参数可能已改变。请重新连接并读取参数后再决定是否写入。</translation>
    </message>
    <message>
      <source>Power cycle required</source>
      <translation>必须重新上电</translation>
    </message>
    <message>
      <source>Device configuration uncertain</source>
      <translation>设备配置结果不确定</translation>
    </message>
    <message>
      <source>Connect only ONE sensor on %1.
Current communication ID: %2
%3
Device baud: %4 -&gt; %5
Write the selected changes and save together? Acquisition will stop. After saving, disconnect sensor power and unplug/replug ONCE, then connect using the new settings.</source>
      <translation>%1 请只连接一个传感器。
当前通信地址：%2
%3
设备波特率：%4 → %5
是否写入选中的修改并统一保存？采集将停止。保存完成后将传感器断电插拔一次，再按新参数连接。</translation>
    </message>
    <message>
      <source>Change sensor settings</source>
      <translation>修改传感器参数</translation>
    </message>
    <message>
      <source>New device IDs must be 1-127. Address 0 is only for connecting; it cannot be written back to the sensor.</source>
      <translation>新设备地址必须为 1-127。地址 0 仅用于连接，不能写回传感器。</translation>
    </message>
    <message>
      <source>Requested device ID: %1</source>
      <translation>目标设备地址：%1</translation>
    </message>
    <message>
      <source>Keep the device ID read from the sensor; only the baud rate will be changed.</source>
      <translation>保留从传感器读回的设备地址，仅修改波特率。</translation>
    </message>
    <message>
      <source>Writing selected parameters and checking readback; do not unplug yet...</source>
      <translation>正在写入所选参数并读回核对，请暂勿拔插…</translation>
    </message>
    <message>
      <source>Device state uncertain; one or both parameters may have changed. Persistence NOT verified. Do not repeat blindly. Power-cycle, then check ID %1 / baud %2; if unavailable, read using the previous settings. Details: %3</source>
      <translation>设备状态不确定，可能已修改一项或两项，尚未验证断电保存。请勿盲目重复写入。断电插拔后检查地址 %1 / 波特率 %2；若无响应，请使用原参数读取。详情：%3</translation>
    </message>
    <message>
      <source>Baud rate</source>
      <translation>波特率</translation>
    </message>
    <message>
      <source>Slave ID</source>
      <translation>从站 ID</translation>
    </message>
    <message>
      <source>Connect with the current settings first. While connected, edit these values and click Write and save to change the sensor.</source>
      <translation>请先按设备当前参数连接。连接后修改数值，点击“写入并保存”才能修改传感器。</translation>
    </message>
    <message>
      <source>Connect using the current settings; edit ID / baud while connected, then write and save. Power-cycle to apply.</source>
      <translation>先按当前参数连接；连接后修改地址 / 波特率，点击“写入并保存”，再断电插拔生效。</translation>
    </message>
    <message>
      <source>Write and save</source>
      <translation>写入并保存</translation>
    </message>
    <message>
      <source>Save changed ID and baud together, then power-cycle the sensor once.</source>
      <translation>统一保存修改后的地址和波特率，然后将传感器断电插拔一次。</translation>
    </message>
    <message>
      <source>Only one sensor may be connected when saving device settings.</source>
      <translation>保存设备参数时，总线只连接一个传感器。</translation>
    </message>
    <message>
      <source>Save and power cycle required</source>
      <translation>请保存并重新上电</translation>
    </message>
    <message>
      <source>Click 'Write and save'. Once saving succeeds, power-cycle the sensor once by unplugging and reconnecting its power, then connect using the new settings.</source>
      <translation>请点击“写入并保存”。保存成功后，将传感器断电插拔一次，再用新参数点击“连接传感器”。</translation>
    </message>
    <message>
      <source>Selected settings read back and save acknowledged: ID %1, baud %2. Power-cycle once, then click 'Connect sensor' using these new values.</source>
      <translation>参数已读回核对，保存已收到应答。地址 %1，波特率 %2。请断电插拔一次，再按这些新参数点击“连接传感器”。</translation>
    </message>
    <message>
      <source>Device settings have been written and the save command acknowledged.
Target ID: %1; target baud: %2.
You MUST disconnect sensor power and unplug/replug ONCE for all changes to take effect. Disconnecting only the software connection is not enough.
After reconnecting power, click 'Connect selected module' using the new values.</source>
      <translation>设备参数已写入，保存命令已收到应答。
目标地址：%1；目标波特率：%2。
必须将传感器断电并重新插拔一次，全部修改才会生效。仅在软件中断开连接不能替代断电。
重新上电后，请使用新参数点击“连接当前模块”。</translation>
    </message>
    <message>
      <source>ID %1 at baud %2 responds with CRC-valid sensor data. Communication with the new settings verified.</source>
      <translation>地址 %1 / 波特率 %2 已返回 CRC 正确的传感器数据，新参数通信验证通过。</translation>
    </message>
      <message><source>Tactile surface unavailable.</source><translation>触觉表面不可用。</translation></message>
</context>
  <context>
    <name>RvDeviceManagerDialog</name>
    <message><source>Connect by product S/N</source><translation>按整机 S/N 连接</translation></message>
    <message><source>Camera</source><translation>相机</translation></message>
    <message><source>Checking connected cameras…</source><translation>正在核验已连接的相机…</translation></message>
    <message><source>Could not scan cameras. Check the USB connection and try again.</source><translation>无法枚举相机，请检查 USB 连接后重试。</translation></message>
    <message><source>No verified, idle camera with a product S/N was found. Use Connect via USB for cameras that require registration.</source><translation>未找到已核验且空闲的整机 S/N 相机。需要登记的设备请使用“USB 一键连接”。</translation></message>
    <message><source>2026-11-09 calibration / F=6 (automatic)</source><translation>2026-11-09 标定 / F=6（自动应用）</translation></message>
    <message>
      <source>Read automatically when connecting</source>
      <translation>连接后自动读取</translation>
    </message>
    <message>
      <source>Connect and read</source>
      <translation>连接并读取</translation>
    </message>
    <message>
      <source>Confirm device identity</source>
      <translation>确认设备身份</translation>
    </message>
    <message>
      <source>Connect to %1:%2 as %3 to read its serial?
Check this public-key fingerprint against a trusted device record:
%4
Enter the usual device password when asked. No capture will start.</source>
      <translation>以 %3 登录 %1:%2 并读取序列号？
请与可信设备记录核对以下公钥指纹：
%4
随后输入平时登录设备的密码。此操作不会启动采集。</translation>
    </message>
    <message>
      <source>Reading cancelled. Click Connect and read to try again.</source>
      <translation>已取消读取，可点击“连接并读取”重试。</translation>
    </message>
    <message>
      <source>Log in with the usual device password to read its serial...</source>
      <translation>请输入平时登录设备的密码，软件将自动读取序列号…</translation>
    </message>
    <message>
      <source>Serial read automatically. Confirm the calibration and actual inference orientation, then save the device. No capture was started.</source>
      <translation>序列号已自动读入。请确认标定和实际推理输入朝向，再保存设备。未启动采集。</translation>
    </message>
    <message>
      <source>Automatic serial reading failed. Retry or follow the manual steps below.</source>
      <translation>序列号自动读取失败，可重试或按下方步骤手动获取。</translation>
    </message>
    <message>
      <source>Automatic reading failed: %1

Check the address, SSH port, username and password, then click Connect and read to retry. If it still fails:
1. Open Windows Terminal and run:
%2
2. After login, run:
cat /proc/cpuinfo
3. Copy the 16 hexadecimal characters after Serial into the Serial field. Save, then verify the connection.
If Serial is missing or not 16 hexadecimal characters, contact the device provider; do not invent a serial.</source>
      <translation>自动读取失败：%1

请检查地址、SSH 端口、用户名和密码，然后点击“连接并读取”重试。仍失败时：
1. 打开 Windows 终端，执行：
%2
2. 登录后执行：
cat /proc/cpuinfo
3. 复制 Serial 后的 16 位十六进制字符，填入“序列号”，保存后验证连接。
如果没有 Serial，或不是 16 位十六进制字符，请联系设备提供方，不要自行编造序列号。</translation>
    </message>
    <message>
      <source>Device details changed during reading; connect and read again</source>
      <translation>读取期间设备信息已变更，请重新连接并读取。</translation>
    </message>
    <message>
      <source>Serial response does not match the confirmed device</source>
      <translation>序列号回执与已确认的设备不一致。</translation>
    </message>
    <message>
      <source>Read serial differs from the saved device; add the new device separately</source>
      <translation>读到的序列号与已保存设备不一致，请单独添加新设备。</translation>
    </message>
    <message>
      <source>Cannot read a 16-character CPU Serial from /proc/cpuinfo</source>
      <translation>无法从 /proc/cpuinfo 读取 16 位 CPU 序列号。</translation>
    </message>
    <message>
      <source>Device returned more than one CPU Serial</source>
      <translation>设备返回了多个 CPU 序列号，无法确认身份。</translation>
    </message>
    <message>
      <source>Device response is too large.</source>
      <translation>设备回执过大，已停止读取。</translation>
    </message>
    <message>
      <source>RV SSH authentication failed</source>
      <translation>设备登录失败，请检查用户名和密码。</translation>
    </message>
    <message>
      <source>RV authentication cancelled or credentials unavailable</source>
      <translation>设备登录已取消或无法获取登录凭据。</translation>
    </message>
    <message>
      <source>0 degrees</source>
      <translation>0°</translation>
    </message>
    <message>
      <source>180 degrees</source>
      <translation>180°</translation>
    </message>
    <message>
      <source>16-character device serial</source>
      <translation>16 位设备序列号</translation>
    </message>
    <message>
      <source>2026-10-08 calibration / F=1</source>
      <translation>2026-10-08 标定 / F=1</translation>
    </message>
    <message>
      <source>2026-10-08 calibration / F=2</source>
      <translation>2026-10-08 标定 / F=2</translation>
    </message>
    <message>
      <source>Active device: %1</source>
      <translation>当前设备：%1</translation>
    </message>
    <message>
      <source>Add device</source>
      <translation>添加设备</translation>
    </message>
    <message>
      <source>Address</source>
      <translation>地址</translation>
    </message>
    <message>
      <source>Calibration</source>
      <translation>标定配置</translation>
    </message>
    <message>
      <source>Clear saved login</source>
      <translation>清除登录凭据</translation>
    </message>
    <message>
      <source>Device Manager</source>
      <translation>设备管理</translation>
    </message>
    <message>
      <source>Device details</source>
      <translation>设备信息</translation>
    </message>
    <message>
      <source>Device files (*.json)</source>
      <translation>设备配置文件 (*.json)</translation>
    </message>
    <message>
      <source>Device operation failed.</source>
      <translation>设备操作失败。</translation>
    </message>
    <message>
      <source>Device operation timed out.</source>
      <translation>设备操作超时。</translation>
    </message>
    <message>
      <source>Device profiles exported without passwords.</source>
      <translation>设备配置已导出，不包含密码。</translation>
    </message>
    <message>
      <source>Device saved. Click Use selected device to select it for imaging.</source>
      <translation>设备已保存。点击「使用所选设备」将其选为成像设备。</translation>
    </message>
    <message>
      <source>Device selected. Click Start in either imaging panel when ready.</source>
      <translation>设备已选定。就绪后可在任一成像模块点击「开始」。</translation>
    </message>
    <message>
      <source>Device trust removed.</source>
      <translation>已移除对此设备的信任。</translation>
    </message>
    <message>
      <source>Devices imported. Passwords were not imported.</source>
      <translation>设备已导入，不包含密码。</translation>
    </message>
    <message>
      <source>Enter a complete Ed25519 public key</source>
      <translation>请输入完整的 Ed25519 公钥</translation>
    </message>
    <message>
      <source>Export devices</source>
      <translation>导出设备</translation>
    </message>
    <message>
      <source>Export...</source>
      <translation>导出…</translation>
    </message>
    <message>
      <source>Fingerprint</source>
      <translation>公钥指纹</translation>
    </message>
    <message>
      <source>I verified the public key, serial, calibration and actual inference orientation.</source>
      <translation>我已核对公钥、序列号、标定配置及实际推理输入朝向。</translation>
    </message>
    <message>
      <source>Import %1 device(s) from a trusted source? Existing devices will not be overwritten.</source>
      <translation>确认从可信来源导入 %1 台设备？已有设备不会被覆盖。</translation>
    </message>
    <message>
      <source>Import devices</source>
      <translation>导入设备</translation>
    </message>
    <message>
      <source>Import...</source>
      <translation>导入…</translation>
    </message>
    <message>
      <source>Key read. Verify the fingerprint using a trusted record before saving.</source>
      <translation>公钥已读取，请与可信记录核对指纹后再保存。</translation>
    </message>
    <message>
      <source>Last connected</source>
      <translation>最近连接</translation>
    </message>
    <message>
      <source>Legacy coordinator (no automatic fault recovery)</source>
      <translation>旧版协调器（不支持自动故障恢复）</translation>
    </message>
    <message>
      <source>Login username</source>
      <translation>登录用户名</translation>
    </message>
    <message>
      <source>Name</source>
      <translation>名称</translation>
    </message>
    <message>
      <source>Never</source>
      <translation>尚未连接</translation>
    </message>
    <message>
      <source>No active device</source>
      <translation>尚未选择设备</translation>
    </message>
    <message>
      <source>Not configured</source>
      <translation>未配置</translation>
    </message>
    <message>
      <source>Not verified</source>
      <translation>未核对</translation>
    </message>
    <message>
      <source>Public key</source>
      <translation>设备公钥</translation>
    </message>
    <message>
      <source>Read device key</source>
      <translation>读取设备公钥</translation>
    </message>
    <message>
      <source>Reading a key does not establish trust. Check it against a trusted device record. Saving does not start capture; passwords stay in Windows Credential Manager.</source>
      <translation>读取公钥不会自动信任设备，请与可信设备记录核对。保存配置不会启动采集；密码保存在本机 Windows 凭据管理器中。</translation>
    </message>
    <message>
      <source>Reload</source>
      <translation>重新加载</translation>
    </message>
    <message>
      <source>Remove</source>
      <translation>移除</translation>
    </message>
    <message>
      <source>Remove device</source>
      <translation>移除设备</translation>
    </message>
    <message>
      <source>Remove the saved Windows login for this device? The next connection will ask for its password.</source>
      <translation>清除此设备在 Windows 中保存的登录凭据？下次连接时需重新输入密码。</translation>
    </message>
    <message>
      <source>Remove trust for %1? This does not change the device.</source>
      <translation>移除对“%1”的信任？设备本身不会被修改。</translation>
    </message>
    <message>
      <source>SSH port</source>
      <translation>SSH 端口</translation>
    </message>
    <message>
      <source>Save device</source>
      <translation>保存设备</translation>
    </message>
    <message>
      <source>Saved login cleared.</source>
      <translation>登录凭据已清除。</translation>
    </message>
    <message>
      <source>Select a device or add a new one.</source>
      <translation>请选择已有设备，或添加新设备。</translation>
    </message>
    <message>
      <source>Serial</source>
      <translation>序列号</translation>
    </message>
    <message>
      <source>Trust imported devices</source>
      <translation>信任导入的设备</translation>
    </message>
    <message>
      <source>Host inference input orientation</source>
      <translation>上位机推理输入朝向</translation>
    </message>
    <message>
      <source>Use selected device</source>
      <translation>使用所选设备</translation>
    </message>
    <message>
      <source>Verified %1. No capture was started.</source>
      <translation>“%1”验证通过，未启动采集。</translation>
    </message>
    <message>
      <source>Verify connection</source>
      <translation>验证连接</translation>
    </message>
    <message>
      <source>Working...</source>
      <translation>正在处理…</translation>
    </message>
    <message>
      <source>Verify the fingerprint, serial, calibration and orientation, then check the confirmation box</source>
      <translation>请先核对指纹、序列号、标定和输入朝向，再勾选确认框。</translation>
    </message>
    <message>
      <source>Confirm calibration and inference orientation before selecting this device</source>
      <translation>请先确认标定配置及推理输入朝向，再选择此设备。</translation>
    </message>
    <message>
      <source>Save the edited device before verifying or clearing its login</source>
      <translation>请先保存修改，再验证连接或清除登录凭据。</translation>
    </message>
    <message>
      <source>Device registry changed in another window; reload before saving</source>
      <translation>设备库已在其他窗口中更改，请重新加载后再保存。</translation>
    </message>
    <message>
      <source>Duplicate device ID, public key or serial; edit the existing device explicitly</source>
      <translation>设备 ID、公钥或序列号重复，请直接编辑已有设备。</translation>
    </message>
    <message>
      <source>Invalid device address</source>
      <translation>设备地址无效。</translation>
    </message>
    <message>
      <source>Device name must contain 1 to 80 characters</source>
      <translation>设备名称应为 1–80 个字符。</translation>
    </message>
    <message>
      <source>RV serial must be 16 lowercase hexadecimal characters</source>
      <translation>RV 序列号必须为 16 位十六进制字符。</translation>
    </message>
    <message>
      <source>A complete ssh-ed25519 public key is required</source>
      <translation>需要完整的 ssh-ed25519 公钥。</translation>
    </message>
    <message>
      <source>Invalid login username</source>
      <translation>登录用户名无效。</translation>
    </message>
    <message>
      <source>Device registry is busy; reload and try again</source>
      <translation>设备库正在使用中，请重新加载后重试。</translation>
    </message>
    <message>
      <source>Close</source>
      <translation>关闭</translation>
    </message>
    <message>
      <source>Import conflicts with a saved device identity; rebind it explicitly</source>
      <translation>导入配置与已保存的设备身份冲突，请明确核对并重新绑定。</translation>
    </message>
    <message>
      <source>Saved: %1
New: %2</source>
      <translation>原指纹：%1
新指纹：%2</translation>
    </message>
    <message>
      <source>Camera mounting angle</source>
      <translation>摄像头安装角度</translation>
    </message>
    <message>
      <source>Correct the camera mounting angle before display and model preprocessing. Model input orientation is a separate setting.</source>
      <translation>在显示和模型预处理之前校正摄像头安装角度，模型推理输入方向是独立设置。</translation>
    </message>
    <message>
      <source>Install protected on-board inference...</source>
      <translation>安装板端推理与自动切换…</translation>
    </message>
    <message>
      <source>Verified %1. The existing on-board inference model checksum differs.</source>
      <translation>已验证 %1。现有板端推理模型的校验值不符。</translation>
    </message>
    <message>
      <source>Verified %1. The on-board inference runtime is incomplete.</source>
      <translation>已验证 %1。板端推理运行环境不完整。</translation>
    </message>
    <message>
      <source>On-board model import is unavailable in offline mode.</source>
      <translation>离线模式下无法导入板端推理模型。</translation>
    </message>
    <message>
      <source>Select near-range on-board INT8 model</source>
      <translation>选择板端近距 INT8 模型</translation>
    </message>
    <message>
      <source>RKNN model (*.rknn)</source>
      <translation>RKNN 模型 (*.rknn)</translation>
    </message>
    <message>
      <source>Import on-board inference model</source>
      <translation>导入板端推理模型</translation>
    </message>
    <message>
      <source>Stop dToF tuning before changing trusted devices.</source>
      <translation>请先停止 dToF 调试，再修改可信设备配置。</translation>
    </message>
    <message>
      <source>Connect via USB</source>
      <translation>USB 一键连接</translation>
    </message>
    <message>
      <source>USB connection is unavailable in offline mode.</source>
      <translation>离线模式下无法通过 USB 连接设备。</translation>
    </message>
    <message>
      <source>Connecting to RV1103 via USB...</source>
      <translation>正在通过 USB 连接 RV1103…</translation>
    </message>
    <message>
      <source>The RV1103 was verified and selected for imaging.</source>
      <translation>RV1103 已通过验证并设为当前成像设备。</translation>
    </message>
    <message>
      <source>USB connection setup ended.</source>
      <translation>USB 连接设置已结束。</translation>
    </message>
    <message>
      <source>Verified %1. Automatic dToF support is missing. Use Install protected on-board inference to install the required files.</source>
      <translation>已验证 %1。缺少 dToF 自动切换支持，请点击「安装板端推理与自动切换」。</translation>
    </message>
    <message>
      <source>Verified %1. The board capture script is unavailable or unsupported.</source>
      <translation>已验证 %1。板端采集脚本缺失或版本不受支持。</translation>
    </message>
    <message>
      <source>Automatic dToF is ready. Select the on-board inference model file to enable board inference.</source>
      <translation>dToF 自动切换已就绪。选择板端推理模型文件以启用板端推理。</translation>
    </message>
    <message>
      <source>Automatic dToF is ready. The existing on-board inference model checksum differs and the file was preserved.</source>
      <translation>dToF 自动切换已就绪。现有板端推理模型校验不符，已保留原文件。</translation>
    </message>
    <message>
      <source>Automatic dToF is ready. The on-board inference runtime is incomplete.</source>
      <translation>dToF 自动切换已就绪。板端推理运行环境不完整。</translation>
    </message>
    <message>
      <source>Stop imaging before importing board files.</source>
      <translation>请先停止成像，再导入板端文件。</translation>
    </message>
    <message>
      <source>Install automatic dToF support on %1 (%2) and check the on-board inference model? If the model is missing, you can select a file to copy.</source>
      <translation>是否在 %1（%2）上安装 dToF 自动切换支持并检查板端推理模型？如模型缺失，可选择文件复制。</translation>
    </message>
      <message>
      <source>Use selected FOV calibration</source>
      <translation>使用所选 FOV 标定</translation>
    </message>
    <message>
    <source>Install board capture support...</source>
    <translation>安装板端采集支持…</translation>
  </message>
  <message>
    <source>Maintain board files</source>
    <translation>维护板端文件</translation>
  </message>
  <message>
    <source>Check the capture files against the deployment list. Replace changed or extra runtime files and archive older rollback copies on this computer.</source>
    <translation>按部署清单核对采集文件。发现变更或多余文件时更新板端运行目录，并将旧回滚副本归档到本机。</translation>
  </message>
  <message>
    <source>Board file maintenance is unavailable in offline mode.</source>
    <translation>离线模式无法维护板端文件。</translation>
  </message>
  <message>
    <source>Board files were updated and verified on %1.</source>
    <translation>已更新并核验 %1 上的板端文件。</translation>
  </message>
  <message>
    <source>Board files match the deployment list on %1.</source>
    <translation>%1 上的板端文件符合部署清单。</translation>
  </message>
  <message>
    <source>Archived %1 rollback copies to %2.</source>
    <translation>已将 %1 份回滚副本归档至 %2。</translation>
  </message>
  <message>
    <source>Verified %1. Automatic dToF support is missing. Use Install board capture support to install the required files.</source>
    <translation>已验证 %1。缺少自动 dToF 支持，请点击“安装板端采集支持”补装文件。</translation>
  </message>
  <message>
    <source>Verified %1. Native capture support is missing. Use Install board capture support.</source>
    <translation>已验证 %1。缺少原生采集支持，请点击“安装板端采集支持”。</translation>
  </message>
  <message>
    <source>Verified %1. Native capture and automatic dToF are ready.</source>
    <translation>已验证 %1。原生采集和自动 dToF 支持已就绪。</translation>
  </message>
  <message>
    <source>Verified %1. Board capture status is unavailable.</source>
    <translation>已验证 %1。板端采集状态不可用。</translation>
  </message>
  <message>
    <source>Verified %1. The board capture runtime is incomplete.</source>
    <translation>已验证 %1。板端采集运行文件不完整。</translation>
  </message>
  <message>
    <source>Native capture and automatic dToF are ready on %1. Click Start in either imaging panel.</source>
    <translation>%1 的原生采集和自动 dToF 支持已就绪，可在任一成像面板点击开始。</translation>
  </message>
  <message>
    <source>Board capture installation is unavailable in offline mode.</source>
    <translation>离线模式无法安装板端采集支持。</translation>
  </message>
  <message>
    <source>The board capture runtime is incomplete.</source>
    <translation>板端采集运行文件不完整。</translation>
  </message>
  <message>
    <source>Verified %1. The existing board capture runtime checksum differs.</source>
    <translation>已验证 %1。板端采集运行文件的校验值不匹配。</translation>
  </message>
    <message><source>Connect via USB to read the public key automatically.</source><translation>点击“USB 一键连接”后会自动读取公钥。</translation></message>
    <message><source>The RV1103 is connected. Imaging will start after inference device detection.</source><translation>RV1103 已连接，推理设备检测完成后将自动启动成像。</translation></message>
    <message><source>Correction grid progress</source><translation>矫正网格进度</translation></message>
    <message><source>CXWL Depth Camera %1</source><translation>触想深度相机 %1</translation></message>
    <message><source>%1 (current)</source><translation>%1（当前）</translation></message>
    <message><source>Could not read the saved device list.</source><translation>无法读取已登记设备。</translation></message>
    <message><source>Stop capture to switch or maintain saved devices.</source><translation>停止采集后可切换设备或维护板端文件。</translation></message>
    <message><source>Connect a CXWL Depth Camera with a USB data cable to get started.</source><translation>使用 USB 数据线连接触想深度相机。</translation></message>
    <message><source>Wait for the current device operation to finish, then try again.</source><translation>当前设备操作结束后再试。</translation></message>
    <message><source>Connecting to CXWL Depth Camera via USB...</source><translation>正在通过 USB 连接触想深度相机…</translation></message>
    <message><source>The CXWL Depth Camera was verified and selected for imaging.</source><translation>触想深度相机已验证并选为当前成像设备。</translation></message>
    <message><source>Could not select the device. Reopen Device Manager and try again.</source><translation>无法选择设备。重新打开设备管理后再试。</translation></message>
    <message><source>Remove the selected device from this computer?</source><translation>从本机移除所选设备？</translation></message>
    <message><source>Device removed.</source><translation>设备已移除。</translation></message>
    <message><source>Could not remove the device. Reopen Device Manager and try again.</source><translation>无法移除设备。重新打开设备管理后再试。</translation></message>
    <message><source>Check board files</source><translation>检查板端文件</translation></message>
    <message><source>Check the selected device, repair required files, and archive older runtime files on this computer?</source><translation>检查所选设备、修复所需文件，并将较早的运行文件归档到本机？</translation></message>
    <message><source>Correction grid calibration is unavailable in offline mode.</source><translation>离线模式下无法重算矫正网格。</translation></message>
    <message><source>Could not check the correction grid. Check the device connection.</source><translation>无法检查矫正网格，请检查设备连接。</translation></message>
    <message><source>Checking the correction grid...</source><translation>正在检查矫正网格…</translation></message>
    <message><source>Keep the depth camera still and the lighting steady. The device will collect 21 raw frames at six exposure levels to calculate the correction grid in memory. The frames will not be saved. The grid will be deployed after the ISP trial.</source><translation>请固定相机并保持光照稳定。设备将按六档曝光采集 21 帧原始图像，在内存中计算矫正网格。网格通过 ISP 试加载后部署。</translation></message>
    <message><source>Choose Skip to continue connecting with the current camera settings.</source><translation>选择「跳过」可沿用当前相机设置继续连接。</translation></message>
    <message><source>Check correction grid</source><translation>检查矫正网格</translation></message>
    <message><source>Start calibration</source><translation>开始计算</translation></message>
    <message><source>Skip</source><translation>跳过</translation></message>
    <message><source>Capturing, calculating and applying the correction grid...</source><translation>正在采集、计算并应用矫正网格…</translation></message>
    <message><source>This device does not have a compatible SC3336 correction grid.</source><translation>该设备缺少兼容的 SC3336 矫正网格。</translation></message>
    <message><source>Could not start correction grid calibration. Stop capture and try again.</source><translation>无法启动矫正网格计算。停止采集后再试。</translation></message>
    <message><source>Correction grid calibration cancelled.</source><translation>已取消矫正网格计算。</translation></message>
    <message><source>The board IQ was replaced and verified.</source><translation>板端 IQ 已替换并通过读回验证。</translation></message>
    <message><source>The board already uses this correction grid. The IQ was verified.</source><translation>板端正在使用该矫正网格，IQ 已通过验证。</translation></message>
    <message><source>Correction grid replacement failed. The RAW exposure differences were insufficient. Improve the lighting and try again.</source><translation>矫正网格替换失败。RAW 曝光差异不足，改善照明后再试。</translation></message>
    <message><source>Could not confirm the IQ replacement. Reconnect the device and check the grid status.</source><translation>无法确认 IQ 替换结果。重新连接后检查网格状态。</translation></message>
    <message><source>Correction grid replacement failed. Check the device connection and read the grid status.</source><translation>矫正网格替换失败。检查设备连接后读取网格状态。</translation></message>
    <message><source>Correction grid replacement failed. %1</source><translation>矫正网格替换失败。%1</translation></message>
    <message><source>Device recovery is unavailable in offline mode.</source><translation>离线模式下无法恢复设备。</translation></message>
    <message><source>Could not start device recovery. Stop capture and check the device connection.</source><translation>无法开始设备恢复。停止采集后检查设备连接。</translation></message>
    <message><source>Board file check failed. Check the device connection and try again.</source><translation>板端文件检查失败。核对设备连接后再试。</translation></message>
    <message><source>Recovering device...</source><translation>正在恢复设备…</translation></message>
    <message><source>Checking board files...</source><translation>正在检查板端文件…</translation></message>
    <message><source>Device recovery failed. Check the diagnostic report.</source><translation>设备恢复失败，请查看诊断报告。</translation></message>
    <message><source>Device recovered. Click Start to begin capture.</source><translation>设备已恢复。点击「开始」采集。</translation></message>
    <message><source>Board files checked. Archived rollback copies on this computer.</source><translation>已检查板端文件，并将回滚副本归档到本机。</translation></message>
    <message><source>Board files are ready.</source><translation>板端文件已就绪。</translation></message>
    <message><source>Host inference input rotation</source><translation>上位机推理输入朝向</translation></message>
    <message><source>Inference input: 0°</source><translation>推理输入朝向 0°</translation></message>
    <message><source>Inference input: 180°</source><translation>推理输入朝向 180°</translation></message>
    <message><source>Saved devices</source><translation>已登记设备</translation></message>
    <message><source>Recover device</source><translation>恢复设备</translation></message>
    <message><source>Repair the board runtime and archive older rollback copies on this computer.</source><translation>修复板端运行文件，并将较早的回滚副本归档到本机。</translation></message>
</context>
  <context>
    <name>RvTunerWidget</name>
    <message>
      <source>ID %1 | row %2, column %3 | target %4 | measurement %5
Range %6 mm (radial) | SNR %7 | slot %8 | Signal %9 | Noise encoded %10</source>
      <translation>原生 ID %1 | 行 %2，列 %3 | 目标 %4 | 测量 %5
距离 %6 mm（径向）| SNR %7 | 有效槽 %8 | Signal %9 | Noise 编码 %10</translation>
    </message>
    <message>
      <source>%1 counts, encoded 0x%2</source>
      <translation>%1 counts，编码值 0x%2</translation>
    </message>
    <message>
      <source>not enabled</source>
      <translation>未启用</translation>
    </message>
    <message>
      <source>Ordinary</source>
      <translation>普通</translation>
    </message>
    <message>
      <source>Long range</source>
      <translation>远距离</translation>
    </message>
    <message>
      <source>High accuracy</source>
      <translation>高精度</translation>
    </message>
    <message>
      <source>Dual</source>
      <translation>双模式</translation>
    </message>
    <message>
      <source>Dual long range</source>
      <translation>双模式远距离</translation>
    </message>
    <message>
      <source>not read / not applied</source>
      <translation>尚未读取／尚未应用</translation>
    </message>
    <message>
      <source>%1×%2 / mode %3 / SNR %4 / %5k / %6ms / near %7k / %8 target(s) / Signal %9 / Noise %10</source>
      <translation>%1×%2／模式 %3／SNR %4／%5k／%6ms／近距 %7k／%8 目标／Signal %9／Noise %10</translation>
    </message>
    <message>
      <source>on</source>
      <translation>开</translation>
    </message>
    <message>
      <source>off</source>
      <translation>关</translation>
    </message>
    <message>
      <source>Pending: %1</source>
      <translation>待应用：%1</translation>
    </message>
    <message>
      <source>Read the current device configuration first.</source>
      <translation>请先读取设备当前配置。</translation>
    </message>
    <message>
      <source>Experiment: %1</source>
      <translation>当前实验：%1</translation>
    </message>
    <message>
      <source>Long-term saved: %1</source>
      <translation>已长期保存：%1</translation>
    </message>
    <message>
      <source>Read the current device configuration first. Opening or restoring this dock does not start acquisition.</source>
      <translation>请先读取设备当前配置。打开模块或恢复布局不会自动采集。</translation>
    </message>
    <message>
      <source>Target %1</source>
      <translation>目标 %1</translation>
    </message>
    <message>
      <source>0 – %1 mm (radial)</source>
      <translation>0 – %1 mm（径向）</translation>
    </message>
    <message>
      <source>0 – %1 counts (%2)</source>
      <translation>0 – %1 counts（%2）</translation>
    </message>
    <message>
      <source>log</source>
      <translation>对数</translation>
    </message>
    <message>
      <source>linear</source>
      <translation>线性</translation>
    </message>
    <message>
      <source>Signal not enabled / no data. Enable Signal preview to compare both plots. Preview does not save permanent settings.</source>
      <translation>Signal 未启用／无数据。请启用 Signal 预览以比较双图。预览不会长期保存参数。</translation>
    </message>
    <message>
      <source>Valid %1/%2 (%3%) | SNR min/mean/max %4/%5/%6 | received %7 FPS | %8 °C | warnings 0x%9 | dropped %10</source>
      <translation>有效 %1/%2（%3%）| SNR 最小／均值／最大 %4/%5/%6 | 实收 %7 FPS | %8 °C | 告警 0x%9 | 丢弃 %10</translation>
    </message>
    <message>
      <source>Save experiment preset</source>
      <translation>保存实验预设</translation>
    </message>
    <message>
      <source>JSON files (*.json)</source>
      <translation>JSON 文件 (*.json)</translation>
    </message>
    <message>
      <source>Load experiment preset</source>
      <translation>加载实验预设</translation>
    </message>
    <message>
      <source>Export comparison results</source>
      <translation>导出比较结果</translation>
    </message>
    <message>
      <source>Read current</source>
      <translation>读取当前配置</translation>
    </message>
    <message>
      <source>Start</source>
      <translation>开始</translation>
    </message>
    <message>
      <source>Stop</source>
      <translation>停止</translation>
    </message>
    <message>
      <source>Apply experiment</source>
      <translation>应用实验参数</translation>
    </message>
    <message>
      <source>Long-term save</source>
      <translation>长期保存</translation>
    </message>
    <message>
      <source>Save preset</source>
      <translation>保存预设</translation>
    </message>
    <message>
      <source>Load preset</source>
      <translation>加载预设</translation>
    </message>
    <message>
      <source>Enable Signal preview</source>
      <translation>启用 Signal 预览</translation>
    </message>
    <message>
      <source>Record comparison</source>
      <translation>记录比较结果</translation>
    </message>
    <message>
      <source>Export results</source>
      <translation>导出结果</translation>
    </message>
    <message>
      <source>Resolution</source>
      <translation>分辨率</translation>
    </message>
    <message>
      <source>Mode</source>
      <translation>测量模式</translation>
    </message>
    <message>
      <source>Iterations (k)</source>
      <translation>累计次数（k）</translation>
    </message>
    <message>
      <source>SNR threshold</source>
      <translation>SNR 阈值</translation>
    </message>
    <message>
      <source>Period (ms)</source>
      <translation>测量周期（ms）</translation>
    </message>
    <message>
      <source>Dual near iterations (k)</source>
      <translation>双模式近距累计（k）</translation>
    </message>
    <message>
      <source>Targets per zone</source>
      <translation>每区域目标数</translation>
    </message>
    <message>
      <source>Signal output</source>
      <translation>输出 Signal</translation>
    </message>
    <message>
      <source>Noise output</source>
      <translation>输出 Noise</translation>
    </message>
    <message>
      <source>Log</source>
      <translation>对数</translation>
    </message>
    <message>
      <source>Native grid</source>
      <translation>原生网格</translation>
    </message>
    <message>
      <source>Aligned display</source>
      <translation>对齐显示</translation>
    </message>
    <message>
      <source>Both plots use the same complete measurement and target.</source>
      <translation>两图来自同一个完整测量和同一目标。</translation>
    </message>
    <message>
      <source>Distance display maximum; does not change measurements.</source>
      <translation>距离色标上限，不改变测量值。</translation>
    </message>
    <message>
      <source>Signal display maximum in decoded counts. Encoded values are shown on hover.</source>
      <translation>Signal 色标上限，单位为解码 counts。悬停可查看原始编码值。</translation>
    </message>
    <message>
      <source>Distance (radial)</source>
      <translation>距离图（径向）</translation>
    </message>
    <message>
      <source>Photon intensity (Signal counts)</source>
      <translation>光子强度图（Signal counts）</translation>
    </message>
    <message>
      <source>No measurement. Read configuration, then click Start.</source>
      <translation>暂无测量。请读取配置后点击“开始”。</translation>
    </message>
    <message>
      <source>Parameters</source>
      <translation>参数</translation>
    </message>
    <message>
      <source>Target</source>
      <translation>目标</translation>
    </message>
    <message>
      <source>Valid %</source>
      <translation>有效占比 %</translation>
    </message>
    <message>
      <source>Mean SNR</source>
      <translation>平均 SNR</translation>
    </message>
    <message>
      <source>Received FPS</source>
      <translation>实收 FPS</translation>
    </message>
    <message>
      <source>Measurement</source>
      <translation>测量序号</translation>
    </message>
    <message>
    <source>All supported resolutions can be saved permanently. Apply pending edits first. Both native service and host capture command lines are backed up and verified. Host-assisted imaging uses a 48×32 session preset.</source>
    <translation>所有支持的分辨率均可长期保存，请先应用待修改参数。原生服务与上位机采集命令均会备份并回读验证。上位机辅助成像使用 48×32 会话预设。</translation>
  </message>
    <message>
    <source>All supported resolutions can be saved permanently. Apply pending edits first. Both native service and host capture command lines are backed up and verified. Host-assisted imaging uses a separate 48×32 session preset.</source>
    <translation>所有支持的分辨率均可长期保存，请先应用待修改参数。原生服务与上位机采集命令均会备份并回读验证。上位机辅助成像使用独立的 48×32 会话预设。</translation>
  </message>
</context>
  <context>
    <name>RvTunerController</name>
    <message>
      <source>Device operation timed out; ownership and fault evidence are retained.</source>
      <translation>设备操作超时，保留归属和故障证据。</translation>
    </message>
    <message>
      <source>No fresh complete measurement; stopping the experiment.</source>
      <translation>没有新鲜完整测量，正在停止实验。</translation>
    </message>
    <message>
      <source>dToF Parameter Tuning</source>
      <translation>dToF 参数调试</translation>
    </message>
    <message>
      <source>Malformed device operation receipt.</source>
      <translation>设备操作回执格式错误。</translation>
    </message>
    <message>
      <source>Device identity changed; operation receipt rejected.</source>
      <translation>设备身份已变化，拒绝操作回执。</translation>
    </message>
    <message>
      <source>Device operation failed or timed out; check device logs.</source>
      <translation>设备操作失败或超时，请检查设备日志。</translation>
    </message>
    <message>
      <source>Checking parameters, installed runtime, device identity and actual capture owner...</source>
      <translation>正在核验参数、已安装运行库、设备身份及实际采集所有者…</translation>
    </message>
    <message>
      <source>Cancelled before handover; shared acquisition was left running.</source>
      <translation>接管前已取消，原共享采集保持运行。</translation>
    </message>
    <message>
      <source>Current settings read. Opening this module does not start capture.</source>
      <translation>当前参数已读取，打开模块不会自动采集。</translation>
    </message>
    <message>
      <source>Shared session changed during preflight; retry Start.</source>
      <translation>预检查期间共享会话已变化，请重新点击“开始”。</translation>
    </message>
    <message>
      <source>Stopping shared receivers and inference; waiting for the verified board owner and STOP acknowledgement...</source>
      <translation>正在停止共享接收与推理，等待已核验的板端所有者退出及 STOP 应答…</translation>
    </message>
    <message>
      <source>Experiment stopped. Shared imaging remains stopped; use Camera raw video &gt; Start.</source>
      <translation>实验已停止。普通成像保持停止，请从“摄像头原视频”手动开始。</translation>
    </message>
    <message>
      <source>Stopped</source>
      <translation>已停止</translation>
    </message>
    <message>
      <source>dToF tuning ended; start shared imaging manually.</source>
      <translation>dToF 调试已结束，请手动启动共享成像。</translation>
    </message>
    <message>
      <source>dToF settings saved. Shared imaging requires 48×32; use dToF tuning for this resolution. Saved values will not be overridden.</source>
      <translation>dToF 参数已长期保存。共享成像要求 48×32；当前分辨率请在 dToF 调试模块中使用。已保存值不会被自动覆盖。</translation>
    </message>
    <message>
      <source>Experiment receipt differs from requested settings.</source>
      <translation>实验回执与请求参数不一致。</translation>
    </message>
    <message>
      <source>Experiment running. Changes are temporary until Long-term save is clicked.</source>
      <translation>实验正在运行。点击“长期保存”前的修改仅用于当前实验。</translation>
    </message>
    <message>
      <source>Applying experiment parameters...</source>
      <translation>正在应用实验参数…</translation>
    </message>
    <message>
      <source>Stopping the current experiment and verifying a new complete measurement...</source>
      <translation>正在停止当前实验并核验新参数的完整测量…</translation>
    </message>
    <message>
      <source>Backing up and atomically saving only dToF settings; verifying both scripts...</source>
      <translation>正在备份并原子保存 dToF 参数，核验两份采集脚本…</translation>
    </message>
    <message>
      <source>Stopping dToF tuning...</source>
      <translation>正在停止 dToF 调试…</translation>
    </message>
    <message>
      <source>Waiting for normal sensor STOP and resource release...</source>
      <translation>正在等待传感器正常 STOP 及资源释放…</translation>
    </message>
    <message>
      <source>Waiting for a complete DTN1 measurement...</source>
      <translation>正在等待完整 DTN1 测量…</translation>
    </message>
    <message>
      <source>dToF settings saved. Host-assisted inference (640×480) supports these 16×16 ToF settings.</source>
      <translation>dToF参数已保存。上位机辅助推理（640×480）支持此16×16 ToF配置。</translation>
    </message>
    <message>
    <source>dToF settings saved and read back. Host-assisted imaging uses the 48×32 session preset.</source>
    <translation>dToF 参数已保存并回读验证。上位机辅助成像使用 48×32 会话预设。</translation>
  </message>
    <message>
    <source>dToF settings saved and read back. Imaging uses a 48×32 session preset without changing the saved settings.</source>
    <translation>dToF 参数已保存并回读验证。成像使用 48×32 会话预设，不修改已保存的参数。</translation>
  </message>
</context>
  <context>
    <name>RvAssistFusion</name>
    <message>
      <source>Invalid dToF output support contract</source>
      <translation>dToF 输出支持范围契约无效</translation>
    </message>
        <message><source>Too few stationary dToF anchors for a background scale update</source><translation>静止背景 ToF 点不足，暂不更新全局尺度</translation></message>
</context>
  <context>
    <name>RvPointCloudWidget</name>
    <message><source> · Leveled</source><translation> · 已调平</translation></message>
    <message><source> · Calibrate IMU first</source><translation> · 请先标定 IMU</translation></message>
    <message><source> · No matching pose</source><translation> · 没有匹配的姿态</translation></message>
    <message><source>Auto-level</source><translation>自动调平</translation></message>
    <message><source>Use calibrated gravity for this frame. Original coordinates and saved depth are unchanged.</source><translation>根据当前帧对应的重力方向调平。原始坐标和保存的深度数据保持不变。</translation></message>
    <message><source>Smooth (120×160)</source><translation>流畅（120×160）</translation></message>
    <message><source>Full (480×640)</source><translation>全分辨率（480×640）</translation></message>
    <message><source>Point cloud resolution</source><translation>点云分辨率</translation></message>
    <message><source>Point cloud sampling resolution. Depth fusion and saving use 480×640.</source><translation>调整点云绘制的采样分辨率。深度融合和保存使用 480×640。</translation></message>
    <message><source>Waiting for ToF-corrected depth...</source><translation>等待 ToF 校正深度…</translation></message>
    <message><source>Stop point cloud</source><translation>停止点云</translation></message>
    <message><source>Resume point cloud</source><translation>恢复点云</translation></message>
    <message><source>Point cloud stopped</source><translation>点云已停止</translation></message>
    <message><source>monocular depth</source><translation>单目深度</translation></message>
    <message><source>assisted depth</source><translation>辅助深度</translation></message>
    <message>
      <source>Points</source>
      <translation>点状</translation>
    </message>
    <message>
      <source>Mesh</source>
      <translation>网格</translation>
    </message>
    <message>
      <source>Point cloud display mode</source>
      <translation>点云显示方式</translation>
    </message>
    <message>
      <source>Fixed Z color range</source>
      <translation>固定 Z 色标</translation>
    </message>
    <message>
      <source>Dynamic + histogram equalization</source>
      <translation>动态＋直方图均衡</translation>
    </message>
    <message>
      <source>Point cloud color mode</source>
      <translation>点云着色模式</translation>
    </message>
    <message>
      <source>Equalize depths from 0.10 to 10.00 m in each frame. Colors can vary across frames.</source>
      <translation>逐帧均衡 0.10–10.00 m 的有效深度。同一深度的颜色可能随帧变化。</translation>
    </message>
    <message>
      <source>Depth percentile 0%</source>
      <translation>深度百分位 0%</translation>
    </message>

    <message>
      <source>%1×%2 %3 · %4 triangles</source>
      <translation>%1×%2 %3 · %4 个三角面</translation>
    </message>
    <message>
      <source>48×32 ToF · %1 triangles</source>
      <translation>48×32 ToF · %1 个三角面</translation>
    </message>



    <message>
      <source>Reset view</source>
      <translation>重置视角</translation>
    </message>
    <message>
      <source>Point diameter</source>
      <translation>点径</translation>
    </message>
    <message>
      <source>Z color range</source>
      <translation>Z 色标</translation>
    </message>
    <message>
      <source>Color minimum (m)</source>
      <translation>色标下限（米）</translation>
    </message>
    <message>
      <source>Color maximum (m)</source>
      <translation>色标上限（米）</translation>
    </message>
    <message>
      <source>Apply</source>
      <translation>应用</translation>
    </message>
    <message>
      <source>Point cloud view</source>
      <translation>点云视图</translation>
    </message>
    <message>
      <source>Drag to rotate, middle-drag to pan, and scroll to zoom.</source>
      <translation>左键拖动旋转，中键拖动平移，滚轮缩放。</translation>
    </message>
    <message>
      <source>3D view unavailable</source>
      <translation>三维视图不可用</translation>
    </message>
    <message>
      <source>F6 point cloud calibration unavailable</source>
      <translation>F6 点云标定不可用</translation>
    </message>
    <message>
      <source>48×32 ToF · %1 / %2 points</source>
      <translation>48×32 ToF · %1 / %2 点</translation>
    </message>
    <message>
      <source>%1×%2 %3 · %4 / %5 points</source>
      <translation>%1×%2 %3 · %4 / %5 点</translation>
    </message>
    <message>
      <source>Select an imaging scheme in Depth Map.</source>
      <translation>请在「深度图」中选择成像方案。</translation>
    </message>
    <message>
      <source>Start capture in Depth Map or Camera raw video.</source>
      <translation>请在「深度图」或「摄像头原视频」中开始采集。</translation>
    </message>
    <message>
      <source>Waiting for a fresh assisted depth frame...</source>
      <translation>等待新的辅助深度帧…</translation>
    </message>
    <message>
      <source>Waiting for a fresh 48×32 ToF frame...</source>
      <translation>等待新的 48×32 ToF 帧…</translation>
    </message>
      <message>
      <source>%1×%2 assisted depth · %3 / %4 points</source>
      <translation>%1×%2 辅助深度 · %3 / %4 点</translation>
    </message>
</context>
  <context>
    <name>MeasurementCaptureDialog</name>
    <message>
      <source>Measurement Capture</source>
      <translation>测量采集</translation>
    </message>
    <message>
      <source>Device</source>
      <translation>采集设备</translation>
    </message>
    <message>
      <source>Duration</source>
      <translation>录制时长</translation>
    </message>
    <message>
      <source>Measured distance</source>
      <translation>实测距离</translation>
    </message>
    <message>
      <source>Scene</source>
      <translation>场景备注</translation>
    </message>
    <message>
      <source>Output folder</source>
      <translation>保存目录</translation>
    </message>
    <message>
      <source>Select measurement folder</source>
      <translation>选择测量数据目录</translation>
    </message>
    <message>
      <source> s</source>
      <translation> 秒</translation>
    </message>
    <message>
      <source> mm</source>
      <translation> mm</translation>
    </message>
    <message>
      <source>Unspecified</source>
      <translation>未填写</translation>
    </message>
    <message>
      <source>Browse…</source>
      <translation>浏览…</translation>
    </message>
    <message>
      <source>Start recording</source>
      <translation>开始录制</translation>
    </message>
    <message>
      <source>Stop recording</source>
      <translation>停止录制</translation>
    </message>
    <message>
      <source>Open folder</source>
      <translation>打开目录</translation>
    </message>
    <message>
      <source>Hide</source>
      <translation>隐藏</translation>
    </message>
    <message>
      <source>Uses the imaging mode selected in Depth Map.</source>
      <translation>录制深度图中选定的 RV1103 成像模式。</translation>
    </message>
    <message><source>Select a 48×32 ToF scheme for RV1103 measurement recording.</source><translation>录制 RV1103 测量数据时，请选择使用 48×32 ToF 的成像档位。</translation></message>
    <message>
      <source>Records Gemini 335 native depth at 1280 × 800 and 15 FPS.</source>
      <translation>录制 Gemini 335 的 1280×800、15 FPS 原生深度。</translation>
    </message>
    <message>
      <source>Finishing recording…</source>
      <translation>正在结束录制…</translation>
    </message>
    <message>
      <source>Waiting for the first depth frame…</source>
      <translation>等待首帧深度数据…</translation>
    </message>
    <message>
      <source>Recording · %1 s · %2 frames</source>
      <translation>录制中 · %1 秒 · %2 帧</translation>
    </message>
    <message>
      <source>Saved %1 frames · %2 s</source>
      <translation>已保存 %1 帧 · %2 秒</translation>
    </message>
    <message>
      <source>Stopped · %1 frames saved</source>
      <translation>已停止 · 保存 %1 帧</translation>
    </message>
    <message>
      <source>Recording ended · %1 frames saved
%2</source>
      <translation>录制已结束 · 保存 %1 帧
%2</translation>
    </message>
    <message>
      <source>Ready</source>
      <translation>就绪</translation>
    </message>
    <message>
      <source>RV1103 depth stream ended during recording</source>
      <translation>录制期间 RV1103 深度流中断</translation>
    </message>
    <message>
      <source>RV1103 session or imaging mode changed during recording</source>
      <translation>录制期间 RV1103 会话或成像模式发生变化</translation>
    </message>
  </context>
  <context>
    <name>SensorMainWindow</name>
    <message><source>USB camera network</source><translation>USB 相机网络</translation></message>
    <message><source>Allow the SDK to set a fixed IPv4 address on the USB adapter for camera %1?</source><translation>允许 SDK 为相机 %1 的 USB 网卡设置固定 IPv4 地址吗？</translation></message>
    <message><source>Windows may request administrator permission and disable DHCP on this adapter. The address persists after restart. Gateway and DNS settings stay unchanged.</source><translation>Windows 可能请求管理员权限并关闭此网卡的 DHCP。重启后仍保留该地址，网关和 DNS 设置保持不变。</translation></message>
    <message><source>IMU orientation and level...</source><translation>IMU 姿态与水平仪…</translation></message>
    <message><source>IMU multi-position calibration...</source><translation>IMU 多面标定…</translation></message>
    <message><source>RGB, ToF and IMU recording...</source><translation>RGB、ToF 与 IMU 三路录制…</translation></message>
    <message><source>Tactile Glove</source><translation>触觉手套</translation></message>
    <message>
      <source>Measurement Capture...</source>
      <translation>测量采集…</translation>
    </message>
    <message>
      <source>RV1103 connection</source>
      <translation>RV1103 连接</translation>
    </message>
    <message>
      <source>A new RV1103 was detected. Go to Settings to add it automatically?</source>
      <translation>检测到新的 RV1103 设备，是否前往设置自动完成新设备添加？</translation>
    </message>
    <message>
      <source>RV1103 board files need updating. Go to Settings to update them automatically?</source>
      <translation>RV1103 存在板端文件更新，是否前往设置自动完成更新？</translation>
    </message>
    <message>
      <source>The RV1103 connection needs setup. Go to Settings to complete it automatically?</source>
      <translation>RV1103 连接配置尚未完成，是否前往设置自动完成配置？</translation>
    </message>
    <message>
      <source>Host-assisted inference unavailable</source>
      <translation>上位机辅助推理不可用</translation>
    </message>
    <message>
      <source>About</source>
      <translation>关于</translation>
    </message>
    <message>
      <source>Magnetic tactile sensors</source>
      <translation>磁触觉传感器</translation>
    </message>
    <message>
      <source>Depth Map</source>
      <translation>深度图</translation>
    </message>
    <message>
      <source>Point Cloud</source>
      <translation>点云</translation>
    </message>
    <message>
      <source>Camera raw video</source>
      <translation>摄像头原视频</translation>
    </message>
    <message>
      <source>dToF Parameter Tuning</source>
      <translation>dToF参数设置</translation>
    </message>
    <message>
      <source>File</source>
      <translation>文件</translation>
    </message>
    <message>
      <source>Exit</source>
      <translation>退出</translation>
    </message>
    <message>
      <source>View</source>
      <translation>视图</translation>
    </message>
    <message>
      <source>Reset layout</source>
      <translation>恢复默认布局</translation>
    </message>
    <message>
      <source>Layout Presets</source>
      <translation>布局预设</translation>
    </message>
    <message>
      <source>Save layout...</source>
      <translation>保存布局…</translation>
    </message>
    <message>
      <source>Delete layout...</source>
      <translation>删除布局…</translation>
    </message>
    <message>
      <source>Settings</source>
      <translation>设置</translation>
    </message>
    <message>
      <source>Device Manager...</source>
      <translation>设备管理…</translation>
    </message>
    <message>
      <source>Rendering Mode</source>
      <translation>渲染设置</translation>
    </message>
    <message>
      <source>Standard Mode</source>
      <translation>标准模式</translation>
    </message>
    <message>
      <source>Smooth Mode</source>
      <translation>流畅模式</translation>
    </message>
    <message>
      <source>Language</source>
      <translation>语言</translation>
    </message>
    <message>
      <source>English</source>
      <translation>English</translation>
    </message>
    <message>
      <source>Simplified Chinese</source>
      <translation>简体中文</translation>
    </message>
    <message>
      <source>Delete layout</source>
      <translation>删除布局</translation>
    </message>
    <message>
      <source>Layout name:</source>
      <translation>布局名称：</translation>
    </message>
    <message>
      <source>Save layout</source>
      <translation>保存布局</translation>
    </message>
    <message>
      <source>No saved layouts</source>
      <translation>尚无已保存布局</translation>
    </message>
    <message>
      <source>Install required board files</source>
      <translation>安装板端所需文件</translation>
    </message>
    <message>
      <source>%1 is missing required board files. Open the on-board inference model import to install them?</source>
      <translation>%1 缺少成像所需的板端文件。是否通过「安装板端推理与自动切换」进行安装？</translation>
    </message>
    <message>
    <source>Check the host inference runtime and NVIDIA GPU/driver, then click Start again.</source>
    <translation>请检查上位机推理运行文件及 NVIDIA 显卡和驱动，然后重新点击开始。</translation>
  </message>
  <message>
    <source>%1 is missing required board capture files. Open the capture support installer?</source>
    <translation>%1 缺少必需的板端采集文件。是否打开采集支持安装入口？</translation>
  </message>
    <message><source>Inference Device...</source><translation>推理设备…</translation></message>
    <message><source>Open Settings &gt; Inference Device to detect usable devices, then click Start again.</source><translation>请在“设置 → 推理设备”中检测可用设备，然后重新点击开始。</translation></message>
    <message><source>Could not connect the depth camera over USB.</source><translation>无法通过 USB 连接深度相机。</translation></message>
    <message><source>The device needs board files before capture can start. Check and repair them now?</source><translation>采集需要更新板端文件。现在检查并修复？</translation></message>
    <message><source>Record live RGB, ToF and IMU…</source><translation>实机录制 RGB、ToF 与 IMU…</translation></message>
    <message><source>Recording playback and SLAM…</source><translation>录制回放与 SLAM…</translation></message>
    <message><source>Finish or cancel the current analysis before opening another recording.</source><translation>请先完成或取消当前分析，再打开其他录制。</translation></message>
</context>
  <context>
    <name>RvUsbEnrollment</name>
    <message>
      <source>Camera mounting angle</source>
      <translation>摄像头安装角度</translation>
    </message>
    <message>
      <source>Host inference input orientation</source>
      <translation>上位机推理输入朝向</translation>
    </message>
    <message>
      <source>Add device</source>
      <translation>添加设备</translation>
    </message>
    <message>
      <source>Cancel</source>
      <translation>取消</translation>
    </message>
    <message>
      <source>Required board files will be checked and replaced when missing or different. Continue only if the camera and ToF assembly match the selected calibration.</source>
      <translation>上位机会检查板端所需文件，并替换缺失或不匹配的文件。请确认相机与 ToF 组件的装配符合所选标定，再继续。</translation>
    </message>
    <message>
      <source>Connect via USB</source>
      <translation>USB 一键连接</translation>
    </message>
    <message>
      <source>Wait for the current device operation to finish, then try again.</source>
      <translation>请等待当前设备操作完成后再试。</translation>
    </message>
    <message>
      <source>ADB was not found. Place adb.exe and its DLLs in the platform-tools folder next to the application.</source>
      <translation>未找到 ADB。请将 adb.exe 及其 DLL 放入程序旁的 platform-tools 文件夹。</translation>
    </message>
    <message>
      <source>Could not list USB devices with ADB.</source>
      <translation>无法通过 ADB 列出 USB 设备。</translation>
    </message>
    <message>
      <source>Connect exactly one RV1103 via USB and make sure ADB is enabled.</source>
      <translation>请通过 USB 只连接一台 RV1103，并确认板端已启用 ADB。</translation>
    </message>
    <message>
      <source>Could not read the RV1103 identity over USB.</source>
      <translation>无法通过 USB 读取 RV1103 身份信息。</translation>
    </message>
    <message>
      <source>The RV1103 serial number or SSH key matches a saved profile. Review that profile in Device Manager.</source>
      <translation>该 RV1103 的序列号或 SSH 公钥与已保存的档案相符，请在设备管理中核对该档案。</translation>
    </message>
    <message>
      <source>Use USB connection in Device Manager to retry.</source>
      <translation>可在设备管理中点击「USB 一键连接」重试。</translation>
    </message>
    <message>
      <source>RV1103 setup unavailable: %1</source>
      <translation>无法自动配置 RV1103：%1</translation>
    </message>
    <message>
      <source>New RV1103 detected</source>
      <translation>检测到新的 RV1103</translation>
    </message>
    <message>
      <source>Add USB device %1 and start imaging?

SSH fingerprint: %2
This uses the factory login and F=%3 calibration. Verify the two angles below. Any current imaging session will stop. Windows may ask for permission to configure the USB network adapter.</source>
      <translation>是否添加 USB 设备 %1 并开始成像？

SSH 指纹：%2
将使用出厂账号和 F=%3 标定。请核对下方两项角度。当前成像会话将停止。Windows 可能会请求配置 USB 网卡的权限。</translation>
    </message>
    <message>
      <source>Stop imaging before setting up the new RV1103.</source>
      <translation>请先停止成像，再配置新的 RV1103。</translation>
    </message>
    <message>
      <source>The RV1103 connection changed. Reconnect the board and try again.</source>
      <translation>RV1103 的连接已变化，请重新插入设备后重试。</translation>
    </message>
    <message>
      <source>Could not configure the RV1103 USB network adapter.</source>
      <translation>无法配置 RV1103 的 Windows USB 网卡。</translation>
    </message>
    <message>
      <source>Could not assign an IPv4 address to the RV1103.</source>
      <translation>无法为 RV1103 的 USB 网口设置 IPv4 地址。</translation>
    </message>
    <message>
      <source>RV1103 verification failed. Check its factory login, calibration and USB connection.</source>
      <translation>RV1103 验证失败，请检查出厂账号、标定和 USB 连接。</translation>
    </message>
    <message>
      <source>RV1103 setup failed</source>
      <translation>RV1103 配置失败</translation>
    </message>
    <message>
      <source>Reconnect the USB device to retry, or open Device Manager.</source>
      <translation>请重新插入 USB 设备重试，或打开设备管理。</translation>
    </message>
    <message>
      <source>The device was added. To use on-board inference, open Settings &gt; Device Manager and choose Install protected on-board inference.</source>
      <translation>设备已添加。缺少板端推理模型，可在“设置 → 设备管理”中选择“安装板端推理与自动切换”。</translation>
    </message>
    <message>
      <source>The device was added. The existing on-board inference model checksum differs. Review the board model before starting on-board inference.</source>
      <translation>设备已添加。现有板端推理模型的校验值不符，请核对板端模型后再启动板端推理。</translation>
    </message>
    <message>
      <source>RV1103 on-board inference model</source>
      <translation>RV1103 板端推理模型</translation>
    </message>
    <message>
      <source>The device was added. Open Settings &gt; Device Manager &gt; Install protected on-board inference to install the required files.</source>
      <translation>设备已添加。请打开「设置 → 设备管理 → 安装板端推理与自动切换」安装所需文件。</translation>
    </message>
    <message>
      <source>The device was added. The board capture script is unavailable or unsupported.</source>
      <translation>设备已添加。板端采集脚本缺失或版本不受支持。</translation>
    </message>
      <message><source>ADB did not detect any device. Check the USB data cable and the ADB Interface driver in Windows Device Manager. The USB network adapter alone is not sufficient.</source><translation>ADB 未检测到设备。请检查 USB 数据线，以及 Windows 设备管理器中的 ADB Interface 驱动；仅识别到 USB 网卡还不能完成连接。</translation></message>
    <message><source>ADB detected multiple possible RV1103 connections. Disconnect other ADB devices and reconnect this board, then retry.</source><translation>ADB 检测到多个可能的 RV1103 连接。请断开其他 ADB 设备，重新插拔本设备后再试。</translation></message>
    <message><source>The RV1103 ADB connection is offline. Wait for the board to finish booting, then reconnect its USB cable and retry.</source><translation>RV1103 的 ADB 连接处于离线状态。请等待设备启动完成，重新插拔 USB 数据线后再试。</translation></message>
    <message><source>The RV1103 ADB connection is unauthorized. Check the board's ADB authorization settings; entering an SSH public key here will not resolve it.</source><translation>RV1103 的 ADB 连接尚未授权。请检查板端 ADB 授权设置；在此输入 SSH 公钥无法解决这个问题。</translation></message>
    <message><source>ADB found the device but did not provide its USB transport ID. Restart the application and retry using the bundled platform-tools.</source><translation>ADB 检测到了设备，但未提供 USB 传输编号。请重启软件，使用安装包自带的 platform-tools 后重试。</translation></message>
    <message><source>ADB found devices, but none is a supported RV1103 USB connection. Check the ADB device list in the diagnostic report.</source><translation>ADB 检测到了设备，但没有符合要求的 RV1103 USB 连接。请查看诊断报告中的 ADB 设备列表。</translation></message>
</context>
  <context>
    <name>UiStyle</name>
    <message>
      <source>host-assisted inference model</source>
      <translation>上位机辅助推理模型</translation>
    </message>
    <message>
      <source>on-board inference model</source>
      <translation>板端推理模型</translation>
    </message>
  </context>
  <context>
    <name>RvImportDiagnosticsDialog</name>
    <message>
      <source>Close</source>
      <translation>关闭</translation>
    </message>
    <message>
      <source>RV1103 import failed</source>
      <translation>RV1103 导入失败</translation>
    </message>
    <message>
      <source>The diagnostic report could not be saved.</source>
      <translation>无法保存诊断报告。</translation>
    </message>
    <message>
      <source>Send this diagnostic report to support:
%1</source>
      <translation>请将此诊断报告发送给运维人员：
%1</translation>
    </message>
    <message>
      <source>Open containing folder</source>
      <translation>打开所在文件夹</translation>
    </message>
    <message>
      <source>Diagnostic report folder</source>
      <translation>诊断报告文件夹</translation>
    </message>
    <message>
      <source>Diagnostic reports (*.txt)</source>
      <translation>诊断报告 (*.txt)</translation>
    </message>
    <message>
      <source>Save a copy...</source>
      <translation>另存副本…</translation>
    </message>
    <message>
      <source>The diagnostic report is no longer available.</source>
      <translation>诊断报告已不可用。</translation>
    </message>
    <message>
      <source>The diagnostic report copy could not be saved.</source>
      <translation>无法保存诊断报告副本。</translation>
    </message>
  </context>

<context>
    <name>RvInferenceSettings</name>
    <message><source>Close</source><translation>关闭</translation></message>
    <message><source>CPU (compatible)</source><translation>CPU（兼容模式）</translation></message>
    <message><source>Detecting inference devices...</source><translation>正在检测推理设备…</translation></message>
    <message><source>Cannot create the inference test directory.</source><translation>无法创建推理测试目录。</translation></message>
    <message><source>Cannot prepare the bundled inference worker.</source><translation>无法准备随附的推理程序。</translation></message>
    <message><source>Benchmarking %1 (%2/%3)...</source><translation>正在为 %1 测速（%2/%3）…</translation></message>
    <message><source>The device test timed out.</source><translation>设备测试超时。</translation></message>
    <message><source>No usable inference device was found.</source><translation>未找到可用的推理设备。</translation></message>
    <message><source>Inference candidates detected. Run a benchmark to measure FPS.</source><translation>已检测到推理设备候选，可点击“开始测速”测量帧率。</translation></message>
    <message><source>Using the inference candidates found before detection timed out.</source><translation>设备检测超时，将使用已检测到的推理候选。</translation></message>
    <message><source>Benchmark complete.</source><translation>测速完成。</translation></message>
    <message><source>The selected device failed. Trying the next inference candidate.</source><translation>所选设备运行失败，正在尝试下一个推理候选。</translation></message>
    <message><source>Inference Device</source><translation>推理设备</translation></message>
    <message><source>Choose the device used for host-assisted depth. TensorRT-RTX is preferred on first use when available. Your selection is remembered.</source><translation>选择用于上位机辅助深度推理的设备。首次使用时优先选择可用的 TensorRT-RTX，之后保留您的选择。</translation></message>
    <message><source>Run Benchmark</source><translation>开始测速</translation></message>
    <message><source>CPU / OpenVINO INT8 (mixed precision)</source><translation>CPU / OpenVINO INT8（混合精度）</translation></message>
    <message><source>%1 — %2 — about %3 FPS</source><translation>%1 · %2 · 约 %3 FPS</translation></message>
    <message><source>%1 — %2 — awaiting benchmark</source><translation>%1 · %2 · 待测速</translation></message>
    <message><source>Mixed INT8 trades some depth accuracy for speed. Local testing found 1.34% mean output difference from the original model, with larger differences in some scenes. Verify it for your application.</source><translation>混合 INT8 以部分深度精度换取速度。本地测试与原模型的平均输出差异为 1.34%，部分场景差异更大，请按实际用途验证。</translation></message>
    <message><source>The benchmark estimates model FPS and pauses host depth inference while it runs.</source><translation>测速估算模型帧率，期间会暂停上位机深度推理。</translation></message>
</context>
<context>
    <name>RvPointCloudView</name>
    <message>
      <source>Grid step %1 m</source>
      <translation>网格间距 %1 m</translation>
    </message>
  </context>
<context>
    <name>DepthSdkClient</name>
    <message><source>No USB camera found. Check the cable and power.</source><translation>未检测到 USB 相机，请检查数据线和供电。</translation></message>
    <message><source>Connect only the camera you want to register.</source><translation>请只连接需要登记的那台相机。</translation></message>
    <message><source>Check the camera's USB RNDIS driver and link.</source><translation>请检查相机的 USB RNDIS 驱动和网络连接。</translation></message>
    <message><source>Check the camera adapter for an IPv4 address conflict.</source><translation>请检查相机网卡是否存在 IPv4 地址冲突。</translation></message>
    <message><source>The USB camera changed. Try connecting again.</source><translation>USB 相机已变化，请重新连接。</translation></message>
    <message><source>USB network setup was not authorized.</source><translation>USB 网络配置未获授权。</translation></message>
    <message><source>USB network is not ready (SDK error %1). Check the adapter and retry.</source><translation>USB 网络尚未就绪（SDK 错误 %1），请检查网卡后重试。</translation></message>
    <message><source>Synchronized capture failed. Check the 66 ms period. The next start will use independent streams.</source><translation>同步采集失败。请检查测距周期是否为 66 毫秒。下次启动将使用独立流。</translation></message>
    <message><source>Starting capture...</source><translation>正在开始采集…</translation></message>
    <message><source>Stopping capture...</source><translation>正在停止采集…</translation></message>
    <message><source>Capture stopped</source><translation>采集已停止</translation></message>
    <message><source>Could not start or resume capture. Check the device and try again.</source><translation>无法开始或恢复采集。检查设备后再试。</translation></message>
    <message><source>Could not confirm that capture stopped. Try again.</source><translation>无法确认采集已停止，请重试。</translation></message>
    <message><source>Camera is not started</source><translation>摄像头未启动</translation></message>
</context>
<context>
    <name>TactileCanvas</name>
    <message><source>Device disconnected / data unavailable</source><translation>设备未连接／数据不可用</translation></message>
    <message><source>Interpolated counts</source><translation>插值计数</translation></message>
    <message><source>Delta counts</source><translation>差值计数</translation></message>
    <message><source>Raw counts</source><translation>原始计数</translation></message>
</context>
  <context>
    <name>TactileGloveWidget</name>
    <message><source>Open folder</source><translation>打开所在文件夹</translation></message>
    <message><source>Finger connection issues during the check: %1.</source><translation>期间出现通信异常的指部从站为 %1。</translation></message>
    <message><source>Offline. No USB access.</source><translation>离线模式，未访问串口。</translation></message>
    <message><source>No frames. See report.txt.</source><translation>未收到状态帧，请查看 report.txt。</translation></message>
    <message><source>Last frame: %1/13 finger sensors.</source><translation>末帧指部有效 %1/13。</translation></message>
    <message><source>Last frame: %1/13 finger sensors, %2/2 optional palm sensors.</source><translation>末帧指部有效 %1/13，掌部可选 %2/2。</translation></message>
    <message><source>Save an 8 s USB report with port details and raw sensor data locally. No upload.</source><translation>采集 8 秒，在本地保存端口信息和传感器原始读数，不会自动上传。</translation></message>
    <message><source>Saving diagnostics…</source><translation>正在保存诊断包…</translation></message>
    <message><source>Save now (%1 s left)</source><translation>提前保存（剩余 %1 秒）</translation></message>
    <message><source>Diagnose USB connection…</source><translation>诊断 USB 连接…</translation></message>
    <message><source>Save local USB diagnostics including raw sensor readings</source><translation>保存 USB 诊断包（含传感器原始读数）</translation></message>
    <message><source>Diagnostic archive (*.zip)</source><translation>诊断压缩包 (*.zip)</translation></message>
    <message><source>Checking the current USB session. Recording continues.</source><translation>正在检查当前连接，不中断采集和录制。</translation></message>
    <message><source>Checking each USB channel. Temporary ports close automatically.</source><translation>正在逐路探测，结束后自动释放临时连接。</translation></message>
    <message><source>Cannot save USB report. %1</source><translation>无法保存诊断包。%1</translation></message>
    <message><source>Diagnostics saved locally. %1
%2</source><translation>诊断包已保存在本地。%1
%2</translation></message>
    <message><source>USB wiring</source><translation>USB 接线</translation></message>
    <message><source>Five channels (A–E)</source><translation>五路（A–E）</translation></message>
    <message><source>Legacy seven (A–G)</source><translation>旧七路（A–G）</translation></message>
    <message><source>Sample rate</source><translation>采样率</translation></message>
    <message><source>Select the wiring before connecting. A3 and E3 are optional palm sensors on five-channel boards.</source><translation>请按实物接线选择。五路板的 A3 和 E3 为可选掌部传感器。</translation></message>
    <message><source>Target per sensor and per frame, 1–50 Hz. Readings expire after 300 ms even at low rates.</source><translation>每个传感器的轮询和整手发布目标为 1–50 Hz。低频采样时读数仍在 300 毫秒后过期。</translation></message>
    <message><source>Not detected</source><translation>未接入</translation></message>
    <message><source>Optional palm · A3 %1 · E3 %2</source><translation>掌部（可选） · A3 %1 · E3 %2</translation></message>
    <message><source>Connect sensor</source><translation>连接传感器</translation></message>
    <message><source>Disconnect sensor</source><translation>断开传感器</translation></message>
    <message>
      <source>Invalid region sequence or time</source>
      <translation>区域样本序号、时间或载荷不一致</translation>
    </message>
    <message>
      <source>ms</source>
      <translation>ms</translation>
    </message>
    <message>
      <source>SDK Fz / counts</source>
      <translation>SDK Fz／counts</translation>
    </message>
    <message>
      <source>%1 · A3 · Thumb-side palm</source>
      <translation>%1 · A3 · 拇指侧掌区</translation>
    </message>
    <message>
      <source>%1 · E3 · Little-finger-side palm</source>
      <translation>%1 · E3 · 小指侧掌区</translation>
    </message>
    <message>
      <source>Mapped SDK readings · counts</source>
      <translation>映射后的 SDK 读数 · counts</translation>
    </message>
    <message>
      <source>Invalid map or wrong hand. Check the layout, slot IDs and axes.</source>
      <translation>安装映射无效或手别不匹配，请核对布局、槽号和轴方向。</translation>
    </message>
    <message>
      <source>Simulation</source>
      <translation>模拟</translation>
    </message>
    <message>
      <source>Data source</source>
      <translation>数据来源</translation>
    </message>
    <message>
      <source>Select a hand</source>
      <translation>请选择手别</translation>
    </message>
    <message>
      <source>Stream hand</source>
      <translation>绑定手别</translation>
    </message>
    <message>
      <source>UDP port</source>
      <translation>UDP 端口</translation>
    </message>
    <message>
      <source>Physical points (26 / 21 / 18 / 8)</source>
      <translation>物理测点（26／21／18／8）</translation>
    </message>
    <message>
      <source>delta counts</source>
      <translation>差值 counts</translation>
    </message>
    <message>
      <source>Unbound hand · offline</source>
      <translation>该手未绑定 · 离线</translation>
    </message>
    <message>
      <source>Physical layout · slot mapping unverified</source>
      <translation>物理点阵 · 槽位与点号对应关系待核准</translation>
    </message>
    <message>
      <source>Waiting for the first valid sample</source>
      <translation>等待首次有效回包</translation>
    </message>
    <message>
      <source>Software zero · selected region</source>
      <translation>软件置零差值 · 仅当前区域</translation>
    </message>
    <message>
      <source>Last valid reading · stale</source>
      <translation>上次有效读数 · 已过期</translation>
    </message>
    <message>
      <source>Cannot listen on 127.0.0.1:%1 · %2</source>
      <translation>无法监听 127.0.0.1:%1 · %2</translation>
    </message>
    <message>
      <source>Recording is unreadable or contains an incomplete packet.</source>
      <translation>无法读取录制文件，或文件包含不完整的数据包。</translation>
    </message>
    <message>
      <source>Invalid TGLV recording.</source>
      <translation>TGLV 录制报文或时间顺序无效。</translation>
    </message>
    <message>
      <source>Bind this stream to one hand.</source>
      <translation>请为这条数据流选择左手或右手。</translation>
    </message>
    <message>
      <source>Listening on 127.0.0.1:%1 · waiting for UDP · invalid %2</source>
      <translation>正在监听 127.0.0.1:%1 · 等待 UDP · 无效包 %2</translation>
    </message>
    <message>
      <source>Ready</source>
      <translation>就绪</translation>
    </message>
    <message>
      <source>Waiting for first sample</source>
      <translation>等待首次回包</translation>
    </message>
    <message>
      <source>Valid</source>
      <translation>有效</translation>
    </message>
    <message>
      <source>No response</source>
      <translation>无响应</translation>
    </message>
    <message>
      <source>Invalid reply</source>
      <translation>响应校验失败</translation>
    </message>
    <message>
      <source>Serial disconnected</source>
      <translation>串口断开</translation>
    </message>
    <message>
      <source>%1 · seq %2 · age %3 ms · reused %4 · skipped %5</source>
      <translation>%1 · 区域序号 %2 · 帧龄 %3 ms · 复用 %4 · 跳样 %5</translation>
    </message>
    <message>
      <source>Recorded time · paused</source>
      <translation>已停在录制时刻</translation>
    </message>
    <message>
      <source>Receiving</source>
      <translation>正在接收</translation>
    </message>
    <message>
      <source>Duplicate %1 · out of order %2 · restarts %3</source>
      <translation>重复包 %1 · 乱序包 %2 · 发送器重启 %3</translation>
    </message>
    <message>
      <source>Stale</source>
      <translation>已过期</translation>
    </message>
    <message>
      <source>Recorded snapshot · %1</source>
      <translation>实测快照 · %1</translation>
    </message>
    <message>
      <source>Hardware delta zero (selected region)</source>
      <translation>设区域读数零点</translation>
    </message>
    <message><source>Tare whole hand</source><translation>整手置零</translation></message>
    <message><source>Whole-hand zero set</source><translation>已整手置零</translation></message>
    <message><source>Connection settings</source><translation>连接设置</translation></message>
    <message><source>Display settings</source><translation>显示设置</translation></message>
    <message><source>Reset view</source><translation>重置视角</translation></message>
    <message><source>Front view</source><translation>正面视角</translation></message>
    <message><source>Device</source><translation>设备</translation></message>
    <message><source>Awaiting glove SDK</source><translation>等待手套 SDK</translation></message>
    <message><source>Set delta zero point</source><translation>设置 delta 零点</translation></message>
    <message><source>Minimize connection settings</source><translation>最小化连接设置</translation></message>
    <message><source>Minimize display settings</source><translation>最小化显示设置</translation></message>
    <message><source>Simulation preset</source><translation>模拟场景</translation></message>
    <message><source>Left hand</source><translation>左手</translation></message>
    <message><source>Right hand</source><translation>右手</translation></message>
    <message><source>Both hands</source><translation>双手</translation></message>
    <message><source>At rest</source><translation>静置</translation></message>
    <message><source>Fingertip contact</source><translation>指尖接触</translation></message>
    <message><source>Thumb-index pinch</source><translation>拇指食指捏合</translation></message>
    <message><source>Full-hand grip</source><translation>全手抓握</translation></message>
    <message><source>Show glove view buttons</source><translation>展开手套模型切换按钮</translation></message>
    <message><source>Hide glove view buttons</source><translation>收起手套模型切换按钮</translation></message>
    <message><source>Display mode</source><translation>显示模式</translation></message>
    <message><source>XYZ axes</source><translation>XYZ 三轴</translation></message>
    <message><source>Dot matrix</source><translation>点阵</translation></message>
    <message><source>Normal and shear forces</source><translation>法向力与切向力</translation></message>
    <message><source>Normal force heatmap and shear</source><translation>法向力热图与切向力</translation></message>
    <message><source>Heatmap sensitivity</source><translation>热图灵敏度</translation></message>
    <message><source>Shear force resultant</source><translation>切向力合力</translation></message>
    <message><source>Shear arrow direction</source><translation>切向箭头显示方案</translation></message>
    <message><source>Instantaneous direction</source><translation>实时指向</translation></message>
    <message><source>Stable direction</source><translation>稳定指向</translation></message>
    <message><source>Shear arrow threshold per point</source><translation>切向箭头起显阈值（单点）</translation></message>
    <message><source>Use model color at zero pressure</source><translation>零受力显示模型原色</translation></message>
    <message><source>Reverse Z arrow direction</source><translation>翻转 Z 轴箭头方向</translation></message>
    <message><source>Display jump limit</source><translation>显示突变阈值</translation></message>
    <message><source>Off</source><translation>关闭</translation></message>
    <message><source>counts/frame</source><translation>counts/帧</translation></message>
    <message><source>Suppress small readings</source><translation>抑制轻微读数</translation></message>
    <message><source>Noise threshold</source><translation>噪声阈值</translation></message>
    <message><source>counts</source><translation>counts</translation></message>
    <message><source>Display gain</source><translation>显示倍率</translation></message>
    <message><source>x</source><translation>倍</translation></message>
    <message><source>Arrow thickness gain</source><translation>箭头粗细倍率</translation></message>
    <message><source>Resultant arrow size gain</source><translation>合力箭头大小倍率</translation></message>
    <message><source>Display method</source><translation>显示方式</translation></message>
    <message><source>25 points per array</source><translation>每阵列 25 点</translation></message>
    <message><source>Standard interpolation</source><translation>标准插值</translation></message>
    <message><source>Dense interpolation</source><translation>稠密插值</translation></message>
    <message><source>Full finger coverage</source><translation>整指覆盖</translation></message>
    <message><source>Model visibility</source><translation>模型可见度</translation></message>
    <message><source>Resultant</source><translation>合力箭头</translation></message>
    <message><source>XYZ components</source><translation>XYZ 三轴</translation></message>
    <message><source>Point forces</source><translation>点力箭头</translation></message>
    <message><source>Show communication status</source><translation>显示通信状态</translation></message>
    <message><source>Hide chart and values list</source><translation>隐藏曲线和数据列表</translation></message>
    <message><source>Sensor array</source><translation>传感器阵列</translation></message>
    <message><source>Thumb</source><translation>大拇指</translation></message>
    <message><source>Index finger</source><translation>食指</translation></message>
    <message><source>Middle finger</source><translation>中指</translation></message>
    <message><source>Ring finger</source><translation>无名指</translation></message>
    <message><source>Little finger</source><translation>小拇指</translation></message>
    <message><source>Proximal</source><translation>近端</translation></message>
    <message><source>Middle</source><translation>中段</translation></message>
    <message><source>Fingertip</source><translation>指尖</translation></message>
    <message><source>%1 · %2 · %3</source><translation>%1 · %2 · %3</translation></message>
    <message><source>Array resultant</source><translation>阵列合力</translation></message>
    <message><source>%1 · %2 · time (s)</source><translation>%1 · %2 · 时间 (s)</translation></message>
    <message><source>simulated delta counts</source><translation>模拟差值 counts</translation></message>
    <message><source>simulated counts</source><translation>模拟 counts</translation></message>
    <message><source>Simulated zero-point deltas · counts</source><translation>模拟零点差值 · counts</translation></message>
    <message><source>Simulated XYZ readings · counts</source><translation>模拟 XYZ 读数 · counts</translation></message>
    <message><source>Simulation · %1 frames · %2 rejected</source><translation>模拟数据 · %1 帧 · 拒绝 %2 帧</translation></message>
    <message><source> · holding last accepted frame</source><translation> · 保留上一合格帧</translation></message>
    <message><source>Point</source><translation>测点</translation></message>
    <message><source>Simulated Fz / counts</source><translation>模拟 Fz / counts</translation></message>
    <message><source> (outside update window)</source><translation>（超过更新时间窗）</translation></message>
    <message><source>%1 / %2 s</source><translation>%1 / %2 秒</translation></message>
    <message><source>%1/%2 active</source><translation>有效区域 %1/%2</translation></message>
    <message><source>A USB port is busy. Close other readers. Retrying in 3 s.</source><translation>USB 端口被占用，请关闭其他采集程序。3 秒后重试。</translation></message>
    <message><source>A recording needs a bound hand and a valid point map.</source><translation>录制需要绑定手别并使用有效的点位表。</translation></message>
    <message><source>CSV export failed: %1</source><translation>CSV 导出失败：%1</translation></message>
    <message><source>CSV files (*.csv)</source><translation>CSV 文件 (*.csv)</translation></message>
    <message><source>CSV saved to %1</source><translation>CSV 已保存至 %1</translation></message>
    <message><source>Cancel</source><translation>取消</translation></message>
    <message><source>Choose a CSV file name.</source><translation>请选择以 .csv 结尾的文件名。</translation></message>
    <message><source>Choose a recording folder</source><translation>选择录制保存目录</translation></message>
    <message><source>Close recording</source><translation>关闭回放</translation></message>
    <message><source>Connecting to USB %1 at %2 Hz…</source><translation>正在连接 USB %1，目标 %2 Hz…</translation></message>
    <message><source>Connection</source><translation>连接方式</translation></message>
    <message><source>Could not finish the recording. Partial data kept at %1</source><translation>未能完成录制，部分原始数据保存在 %1</translation></message>
    <message><source>Could not start recording: %1</source><translation>无法开始录制：%1</translation></message>
    <message><source>Duplicate USB channels: %1. Connect one glove.</source><translation>USB 通道 %1 重复，请只连接一只手套。</translation></message>
    <message><source>Export CSV…</source><translation>导出 CSV…</translation></message>
    <message><source>Export all physical points</source><translation>导出全部物理测点</translation></message>
    <message><source>Exporting physical points…</source><translation>正在导出物理测点…</translation></message>
    <message><source>Frame %1 · gaps %2 · invalid %3 · update spread %4 ms</source><translation>帧 %1 · 缺帧 %2 · 无效包 %3 · 区域更新时间差 %4 ms</translation></message>
    <message><source>Glove SDK error: %1</source><translation>手套 SDK 异常：%1</translation></message>
    <message><source>Glove disconnected. Retrying in 3 s.</source><translation>手套已断开，3 秒后重试。</translation></message>
    <message><source>Index</source><translation>食指</translation></message>
    <message><source>Invalid or incomplete TGLV recording.</source><translation>TGLV 录制无效或不完整。</translation></message>
    <message><source>Invalid session.json. Check the hand, mapping, zero and frame count.</source><translation>session.json 无效，请核对手别、映射、零点和帧数。</translation></message>
    <message><source>L</source><translation>左</translation></message>
    <message><source>Little</source><translation>小指</translation></message>
    <message><source>Locate peak · %1 · P%2</source><translation>定位峰值 · %1 · P%2</translation></message>
    <message><source>Missing USB channels: %1. Retrying in 3 s.</source><translation>未找到 USB 通道 %1，3 秒后重试。</translation></message>
    <message><source>Open a glove recording</source><translation>打开手套录制</translation></message>
    <message><source>Open recording…</source><translation>打开录制文件…</translation></message>
    <message><source>Pause</source><translation>暂停</translation></message>
    <message><source>Peak Fz  %1</source><translation>Fz 峰值  %1</translation></message>
    <message><source>Play</source><translation>继续播放</translation></message>
    <message><source>Published %1 µs · last update %2 µs</source><translation>发布时间 %1 µs · 最近更新 %2 µs</translation></message>
    <message><source>R</source><translation>右</translation></message>
    <message><source>Record</source><translation>录制</translation></message>
    <message><source>Recorded gaps · %1 frames</source><translation>录制缺帧 · %1 帧</translation></message>
    <message><source>Recording</source><translation>回放</translation></message>
    <message><source>Recording contained no frames.</source><translation>本次录制没有收到帧。</translation></message>
    <message><source>Recording timeline</source><translation>回放时间轴</translation></message>
    <message><source>Recording · %1 frames</source><translation>录制中 · %1 帧</translation></message>
    <message><source>Region update window</source><translation>跨区更新时间窗</translation></message>
    <message><source>Replay</source><translation>重新播放</translation></message>
    <message><source>Ring</source><translation>无名指</translation></message>
    <message><source>Sample rate %1 Hz · update intervals P95 / P99 / max %2 / %3 / %4 ms</source><translation>有效更新率 %1 Hz · 更新间隔 P95／P99／最大 %2／%3／%4 ms</translation></message>
    <message><source>Saved %1 frames to %2</source><translation>已保存 %1 帧至 %2</translation></message>
    <message><source>Stop recording</source><translation>停止录制</translation></message>
    <message><source>Stream interrupted</source><translation>数据流中断</translation></message>
    <message><source>The source restarted. Start a new recording for the new stream.</source><translation>数据源已重启，请对新数据流重新录制。</translation></message>
    <message><source>Touch glove recordings (*.tglv)</source><translation>手套录制 (*.tglv)</translation></message>
    <message><source>USB capture stopped.</source><translation>USB 采集已停止。</translation></message>
    <message><source>USB is disabled in offline mode.</source><translation>离线模式下已禁用 USB 采集。</translation></message>
    <message><source>Unbound hand</source><translation>该手未绑定</translation></message>
    <message><source> · %1 with alerts</source><translation> · %1 区有提示</translation></message>
    <message><source>Highlighted points · %1</source><translation>高亮测点 · %1</translation></message>
    <message><source>Offline channels: %1</source><translation>离线通道：%1</translation></message>
    <message><source>P%1 · %2</source><translation>P%1 · %2</translation></message>
    <message><source>Require all selected USB channels</source><translation>要求所选 USB 通道全部在线</translation></message>
    <message><source>Saturated</source><translation>量程饱和</translation></message>
    <message><source>Sudden change</source><translation>读数突变</translation></message>
    <message><source>USB %1 offline · reconnecting these channels</source><translation>USB 通道 %1 离线，正在自动重连</translation></message>
    <message><source>Unchanged XYZ</source><translation>三轴持续不变</translation></message>
    <message><source>Frame %1 / %2</source><translation>第 %1 帧 / 共 %2 帧</translation></message>
    <message><source>Next frame</source><translation>下一帧</translation></message>
    <message><source>Previous frame</source><translation>上一帧</translation></message>
    <message><source>No recent glove frames. Check the connection and try again.</source><translation>未收到近期手套数据，请检查连接后重试。</translation></message>
    <message><source>Playback speed</source><translation>回放速度</translation></message>
    <message><source>Chart time range</source><translation>曲线时间范围</translation></message>
  </context>
  <context>
    <name>TactileGloveCanvas</name>
    <message>
      <source>SDK counts</source>
      <translation>SDK 原始单位 counts</translation>
    </message>
    <message><source>Glove surface unavailable.</source><translation>手套表面模型不可用。</translation></message>
    <message><source>Simulated counts</source><translation>模拟计数</translation></message>
    <message><source>Interpolated counts</source><translation>插值计数</translation></message>
  </context>
  <context>
    <name>Motion::Instrument</name>
    <message><source>3D orientation</source><translation>三维姿态</translation></message>
    <message><source>Electronic level</source><translation>电子水平仪</translation></message>
    <message><source>Calibrate the camera axes first</source><translation>请先标定相机轴向</translation></message>
    <message><source>Waiting for a stable pose</source><translation>等待姿态稳定</translation></message>
    <message><source>Level within 1°</source><translation>已调平，偏差在 1° 内</translation></message>
    <message><source>Moving · tilt is estimated</source><translation>运动中 · 倾角为估计值</translation></message>
    <message><source>Tilted · centre the bubble</source><translation>存在倾斜，请将水平泡移到中心</translation></message>
    <message><source>Roll</source><translation>横滚</translation></message>
    <message><source>Pitch</source><translation>俯仰</translation></message>
    <message><source>Relative yaw</source><translation>相对偏航</translation></message>
  </context>
  <context>
    <name>Motion::Overlay</name>
    <message><source>Waiting for paired RGB and 48 × 32 ToF.</source><translation>等待可配对的 RGB 和 48 × 32 ToF 数据。</translation></message>
  </context>
  <context>
    <name>Motion::Player</name>
    <message><source>Finish the recording first.</source><translation>请先结束录制。</translation></message>
    <message><source>Recording sequence or clock is invalid.</source><translation>录制文件的序号或时钟异常。</translation></message>
  </context>
  <context>
    <name>Motion::Reader</name>
    <message><source>Invalid, incomplete or unsupported recording.</source><translation>录制文件无效、不完整或格式不受支持。</translation></message>
    <message><source>Cannot read the recorded frame.</source><translation>无法读取录制帧。</translation></message>
  </context>
  <context>
    <name>Motion::Recorder</name>
    <message><source>Check the destination and available disk space.</source><translation>请检查保存目录和磁盘剩余空间。</translation></message>
    <message><source>Cannot create the recording directory.</source><translation>无法创建录制目录。</translation></message>
    <message><source>Cannot start recording.</source><translation>无法开始录制。</translation></message>
    <message><source>Stream identity or format changed.</source><translation>数据流标识或格式发生变化。</translation></message>
    <message><source>Recording stopped because the disk queue filled.</source><translation>写盘队列已满，录制已停止。</translation></message>
    <message><source>Failed to write recording.</source><translation>写入录制文件失败。</translation></message>
    <message><source>Recording size or available space limit reached.</source><translation>已达到录制上限或磁盘空间不足。</translation></message>
    <message><source>Time or sequence moved backwards.</source><translation>时间或序号回退。</translation></message>
    <message><source>Recording is missing one or more streams.</source><translation>录制缺少一路或多路数据。</translation></message>
  </context>
  <context>
    <name>Motion::Session</name>
    <message><source>Capture interrupted or changed.</source><translation>采集意外中断或会话已切换。</translation></message>
    <message><source>IMU connection lost.</source><translation>IMU 连接已断开。</translation></message>
    <message><source>Invalid sensor data.</source><translation>传感器数据无效。</translation></message>
    <message><source>Waiting for RGB, ToF and IMU from one capture.</source><translation>等待同一采集会话的 RGB、ToF 和 IMU 数据。</translation></message>
    <message><source>IMU stream expired.</source><translation>IMU 数据超时。</translation></message>
    <message><source>Image stream expired.</source><translation>图像数据超时。</translation></message>
  </context>
  <context>
    <name>Motion::SpatialView</name>
    <message><source>Waiting for a matched 48 × 32 ToF and RGB group.</source><translation>正在等待配对的 48 × 32 ToF 和 RGB 图像。</translation></message>
    <message><source>%1 / 1536 cells · %2 · SYN1 span %3 ms · %4</source><translation>%1 / 1536 个测点 · %2 · SYN1 跨度 %3 ms · %4</translation></message>
    <message><source>Pick two dots to freeze and measure. RGB uses the SDK reference projection and SYN1 group.</source><translation>点击第一点冻结画面，点击第二点测距。RGB 叠加采用 SDK 参考投影和 SYN1 同组数据。</translation></message>
    <message>
        <source>Unknown ToF mount. Confirm the hardware orientation before projecting onto RGB.</source>
        <translation>尚未确认 ToF 安装角度，请先核对硬件方向再叠加到 RGB 图像。</translation>
    </message>
    <message>
        <source>This 0° ToF mount needs a matching RGB calibration. The reference is for 90°.</source>
        <translation>本机的 ToF 安装角度为 0°，需要配套的 RGB 标定。参考参数适用于 90°。</translation>
    </message>
    <message><source>Reset view</source><translation>重置视角</translation></message>
    <message><source>Clear picks and resume</source><translation>清除选点并继续</translation></message>
    <message><source>Auto-level cloud</source><translation>点云自动调平</translation></message>
    <message><source>Show ToF cells</source><translation>显示 ToF 测点</translation></message>
    <message><source>Drag to rotate. Scroll to zoom.</source><translation>拖动旋转视角，滚轮缩放。</translation></message>
    <message><source>No reliable ToF cell here. Pick a visible dot.</source><translation>这里没有可靠的 ToF 测点，请点击可见测点。</translation></message>
    <message><source>Original axes</source><translation>原始轴向</translation></message>
    <message><source>Levelled</source><translation>已调平</translation></message>
    <message><source>No matched attitude</source><translation>没有匹配的姿态</translation></message>
    <message><source>Requires 48 × 32 ToF and RGB within 120 ms of host arrival.</source><translation>需要 48 × 32 ToF 数据，且与 RGB 到达主机的时间差在 120 ms 以内。</translation></message>
    <message><source>The reference projection requires verification on each camera.</source><translation>投影采用参考参数，需在实际相机上校验。</translation></message>
    <message><source>Plane %1 cells · RMS %2 mm</source><translation>平面内点 %1 个 · 均方根误差 %2 mm</translation></message>
    <message><source>No support plane</source><translation>未找到支撑平面</translation></message>
    <message><source>%1 / 1536 cells · %2 · arrival difference %3 ms · %4</source><translation>%1 / 1536 个测点 · %2 · 到达时间差 %3 ms · %4</translation></message>
    <message><source>Pick two dots to freeze and measure. RGB uses the SDK reference projection and host arrival times.</source><translation>点击第一点冻结画面，点击第二点测距。RGB 叠加采用 SDK 参考投影和主机到达时间。</translation></message>
    <message><source>Frozen · range %1 mm · camera Z %2 mm · SNR %3</source><translation>已冻结 · 径向距离 %1 mm · 相机 Z %2 mm · SNR %3</translation></message>
    <message><source> · height %1 mm</source><translation> · 高度 %1 mm</translation></message>
    <message><source> · A–B %1 mm</source><translation> · A–B 距离 %1 mm</translation></message>
    <message><source>No measured target selected. Heights are relative to the dominant plane.</source><translation>未选中实测目标。高度以场景主平面为基准。</translation></message>
    <message><source>#%1 · centre (%2, %3, %4) mm · measured span %5 × %6 mm · height %7 mm</source><translation>#%1 · 中心 (%2, %3, %4) mm · 实测跨度 %5 × %6 mm · 高度 %7 mm</translation></message>
    <message><source> · normal (%1, %2, %3)</source><translation> · 法向量 (%1, %2, %3)</translation></message>
  </context>
  <context>
    <name>Motion::CalibrationDialog</name>
    <message><source>IMU multi-position calibration</source><translation>IMU 多面标定</translation></message>
    <message><source>Back</source><translation>上一步</translation></message>
    <message><source>Start over</source><translation>重新开始</translation></message>
    <message><source>Use five positions</source><translation>用五面继续</translation></message>
    <message><source>Cancel</source><translation>取消</translation></message>
    <message><source>Capture position</source><translation>采集这一面</translation></message>
    <message><source>Done</source><translation>完成</translation></message>
    <message><source>Check and save</source><translation>复核并保存</translation></message>
    <message><source>Calibration saved for this camera</source><translation>已为这台相机保存标定</translation></message>
    <message><source>Check the level with USB facing up and the round window above the rectangular window.</source><translation>请竖放相机检查水平读数。USB 朝上，圆形光窗在上，长方形光窗在下。</translation></message>
    <message><source>Check the level with the windows side by side and USB on your left.</source><translation>请横放相机检查水平读数。两窗水平并排，USB 在你的左侧。</translation></message>
    <message><source>%1 positions · maximum direction residual %2°</source><translation>已用 %1 面 · 最大方向残差 %2°</translation></message>
    <message><source>Roll %1°   Pitch %2°   Corrected force %3 m/s²</source><translation>横滚 %1°   俯仰 %2°   校正后比力 %3 m/s²</translation></message>
    <message><source>Waiting for the corrected pose…</source><translation>正在等待校正后的姿态…</translation></message>
    <message><source>Check the positions</source><translation>请检查摆放方向</translation></message>
    <message><source>Check · Landscape again</source><translation>复核 · 再次横放</translation></message>
    <message><source>Position %1 of 6</source><translation>第 %1 面，共 6 面</translation></message>
    <message><source>Lay the camera on its back with both optical windows facing the ceiling.</source><translation>将相机背面平放在桌上，RGB 和 ToF 两个光窗朝天。</translation></message>
    <message><source>Face both windows down. Support the case on two equal spacers so the windows stay clear.</source><translation>让两个光窗朝下。用两条等高的垫块托住外壳边缘，让光窗悬空。</translation></message>
    <message><source>Turn the camera upside down. Face the windows towards you with the round window on your right.</source><translation>将相机倒放，两个光窗朝向你，圆形光窗在右，长方形光窗在左。</translation></message>
    <message><source>Stand the camera on its side with USB facing up. The round window is above the rectangular window.</source><translation>将相机侧立，USB 接口朝天，圆形光窗在上，长方形光窗在下。</translation></message>
    <message><source>Turn USB down and support the case without pressing on the plug. If unstable, use five positions to keep the nominal scale on the unpaired axis.</source><translation>USB 接口朝下，支撑外壳，让插头悬空。若无法放稳，可点「用五面继续」，未测反向的轴保留标称比例。</translation></message>
    <message><source>Place the camera in landscape. Face the windows towards you with USB and the round window on your left.</source><translation>将相机横放，两个光窗朝向你，USB 和圆形光窗在左，长方形光窗在右。</translation></message>
    <message><source>Could not save the calibration. Check local settings and retry.</source><translation>标定保存失败，请检查本机配置后重试。</translation></message>
    <message><source>The six readings disagree. Check the supports and retake the affected positions.</source><translation>六面读数不一致。请检查支撑，退回对应步骤重新采集。</translation></message>
    <message><source>Waiting for live IMU data. Enable IMU and restart imaging if needed.</source><translation>等待实时 IMU 数据。若未启用 IMU，请启用并重新启动成像。</translation></message>
    <message><source>Let go and hold still for one second. Motion restarts the timer.</source><translation>松手静置一秒。移动后会重新计时。</translation></message>
    <message><source>Check the direction and support. This reading does not match the requested position.</source><translation>当前读数与目标姿态不符，请检查朝向和支撑。</translation></message>
    <message><source>Stable · ready to capture</source><translation>已放稳，可以采集</translation></message>
    <message><source>Corrected force %1 m/s²   Landscape tilt %2°</source><translation>校正后比力 %1 m/s²   横放倾角 %2°</translation></message>
    <message><source>Raw force %1 m/s²</source><translation>原始比力 %1 m/s²</translation></message>
    <message><source>   USB up · Roll %1°   Pitch %2°</source><translation>   竖放基准 · 横滚 %1°   俯仰 %2°</translation></message>
    <message><source>   USB left · Roll %1°   Pitch %2°</source><translation>   横放基准 · 横滚 %1°   俯仰 %2°</translation></message>
    <message><source>Settings stay unchanged until the final upright check passes.</source><translation>最后一次正放复核通过后，才会更新本机标定。</translation></message>
  </context>
  <context>
    <name>Motion::Window</name>
    <message><source>Multi-position calibration</source><translation>多面标定</translation></message>
    <message><source>If the camera is still, use multi-position calibration to correct the IMU offset.</source><translation>若已静置，请使用「多面标定」校正 IMU 偏差。</translation></message>
    <message><source>%1 positions · IMU correction active</source><translation>%1 面标定已生效</translation></message>
    <message><source>Independent streams</source><translation>独立流</translation></message>
    <message><source>Sync · RGB 15 Hz</source><translation>三路同步 · RGB 15 Hz</translation></message>
    <message><source>Sync · RGB 30 Hz</source><translation>三路同步 · RGB 30 Hz</translation></message>
    <message><source>Applies at the next start of native depth, Fusion640 or DEPTHOR. Sync requires a 66 ms ranging period and compatible camera firmware. DEPTHOR uses only paired RGB frames.</source><translation>下次启动原生深度、Fusion640 或 DEPTHOR 时生效。三路同步需要相机固件支持，测距周期须为 66 毫秒。DEPTHOR 只使用同组的 RGB 帧。</translation></message>
    <message><source> · Waiting for sync lock…</source><translation> · 等待同步锁定…</translation></message>
    <message><source> · Sync %1 Hz · span %2 ms · bound %3 ms · warning %4</source><translation> · 同步 %1 Hz · 跨度 %2 ms · 上界 %3 ms · 告警 %4</translation></message>
    <message><source> · Sync unavailable. Using independent streams.</source><translation> · 当前同步模式不可用，已使用独立流。</translation></message>
    <message><source> · Host-assisted depth uses independent streams.</source><translation> · 上位机辅助推理使用独立流。</translation></message>
    <message><source>SYN1 uses board timestamps. Only explicitly paired RGB frames share a ToF frame and IMU sample.</source><translation>SYN1 采用板端时间戳。只有已配对的 RGB 帧才有对应的 ToF 帧和 IMU 样本。</translation></message>
    <message><source>Visual-inertial SLAM</source><translation>视觉惯性 SLAM</translation></message>
    <message><source>Analysis lab</source><translation>离线分析（实验）</translation></message>
    <message><source>Previous ToF</source><translation>上一帧 ToF</translation></message>
    <message><source>Next ToF</source><translation>下一帧 ToF</translation></message>
    <message><source>Rebuilding the pose at this time…</source><translation>正在重建所选时刻的姿态…</translation></message>
    <message><source>Open three-stream recording</source><translation>打开三路录制</translation></message>
    <message><source>Recording (session.json)</source><translation>录制文件 (session.json)</translation></message>
    <message><source>Recording saved in %1</source><translation>录制已保存至 %1</translation></message>
    <message><source>Recording incomplete. %1</source><translation>录制不完整。%1</translation></message>
    <message><source>Choose the parent folder for a new recording</source><translation>选择新录制的保存位置</translation></message>
    <message><source>The two poses must be stationary and 90° apart. Point the lens up and retry.</source><translation>两次姿态应保持静止且相差 90°。请将镜头朝正上方后重试。</translation></message>
    <message><source>Cannot save the device calibration.</source><translation>无法保存设备标定。</translation></message>
    <message><source>Camera axes saved. Hold still again to initialise the pose.</source><translation>相机轴向已保存。请再次静置，等待姿态初始化。</translation></message>
    <message><source>Select a single camera scheme to use the IMU.</source><translation>请选择单相机成像方案以使用 IMU。</translation></message>
    <message><source>Playback complete.</source><translation>回放结束。</translation></message>
    <message><source>Start shared imaging to receive the sensor streams.</source><translation>请启动共享成像以接收传感器数据。</translation></message>
    <message><source>Checking IMU support for this camera and mode…</source><translation>正在检查当前相机和档位是否支持 IMU…</translation></message>
    <message><source>IMU is off. Enable it and restart imaging.</source><translation>IMU 已关闭。勾选启用后，请重新启动成像。</translation></message>
    <message><source>This mode or camera service does not provide IMU. RGB and ToF remain available.</source><translation>当前档位或相机服务不提供 IMU，仍可使用 RGB 和 ToF。</translation></message>
    <message><source>IMU unavailable. Check the camera service or restart imaging with IMU off.</source><translation>IMU 不可用。请检查相机服务，或关闭 IMU 后重新启动成像。</translation></message>
    <message><source>Waiting for IMU samples…</source><translation>等待 IMU 样本…</translation></message>
    <message><source>No recent IMU samples. Pose and levelling suspended.</source><translation>IMU 数据超时，已暂停姿态估计和调平。</translation></message>
    <message><source>Sensor saturated. Hold still to recover.</source><translation>传感器已饱和，请静置等待恢复。</translation></message>
    <message><source>Waiting for valid IMU timestamps…</source><translation>等待有效 IMU 时间戳…</translation></message>
    <message><source>Hold the device still for at least 0.4 seconds.</source><translation>请将设备静置至少 0.4 秒。</translation></message>
    <message><source>No camera calibration in this file. Displaying chip readings only.</source><translation>文件中没有相机轴向标定，仅显示芯片读数。</translation></message>
    <message><source>Use multi-position calibration to enable the level.</source><translation>请先完成多面标定，再使用水平仪。</translation></message>
    <message><source>IMU orientation and level</source><translation>IMU 姿态与水平仪</translation></message>
    <message><source>Level and spatial measurement reference</source><translation>水平仪与空间测量的安装方向</translation></message>
    <message><source>Set the level and point cloud reference. Calibration, RGB and measurements stay unchanged.</source><translation>选择水平仪和点云调平的共同基准。标定、彩色图和测量结果保持不变。</translation></message>
    <message><source>Portrait · USB up</source><translation>竖放 · USB 朝上</translation></message>
    <message><source>Landscape · USB left</source><translation>横放 · USB 在左</translation></message>
    <message><source>Stationary · gravity reference available</source><translation>静止 · 重力参考可用</translation></message>
    <message><source>Moving · relative yaw can drift</source><translation>运动中 · 相对偏航可能漂移</translation></message>
    <message><source>IMU and RGB-D · Offline</source><translation>IMU 与 RGB-D · 离线</translation></message>
    <message><source>IMU and RGB-D</source><translation>IMU 与 RGB-D</translation></message>
    <message><source>Orientation and level</source><translation>姿态与水平仪</translation></message>
    <message><source>Spatial measurements</source><translation>空间测量</translation></message>
    <message><source>Three-stream recording</source><translation>三路录制</translation></message>
    <message><source>Enable IMU on next start</source><translation>下次启动成像时启用 IMU</translation></message>
    <message><source>Offline demo</source><translation>离线演示</translation></message>
    <message><source>Open recording…</source><translation>打开录制…</translation></message>
    <message><source>Zero yaw</source><translation>偏航归零</translation></message>
    <message><source>Restart</source><translation>重新开始</translation></message>
    <message><source>Cancel</source><translation>取消</translation></message>
    <message><source>Each recording has a new folder. It contains RGB frames, native ToF range, SNR, validity, XYZ and raw six-axis samples. Open session.json for offline replay.</source><translation>每次录制都会新建文件夹，保存 RGB 图像、ToF 原生径向距离、SNR、有效标记、XYZ 和六轴原始样本。打开 session.json 即可离线回放。</translation></message>
    <message><source>Store RGB8 without compression</source><translation>无压缩保存 RGB8</translation></message>
    <message><source>The recording folder will appear here.</source><translation>这里将显示录制目录。</translation></message>
    <message><source>Simulated replay</source><translation>模拟数据回放</translation></message>
    <message><source>File replay</source><translation>文件回放</translation></message>
    <message><source>Offline simulation</source><translation>离线模拟</translation></message>
    <message><source>Replay</source><translation>重新播放</translation></message>
    <message><source>Play</source><translation>播放</translation></message>
    <message><source>Pause</source><translation>暂停</translation></message>
    <message><source>Shared camera · %1</source><translation>共享相机 · %1</translation></message>
    <message><source>Start imaging</source><translation>开始成像</translation></message>
    <message><source>Stop imaging</source><translation>停止成像</translation></message>
    <message><source>Point the lens straight up and hold still, then capture the second pose.</source><translation>请将镜头朝正上方，静置后采集第二个姿态。</translation></message>
    <message><source> · The recording has gaps.</source><translation> · 录制数据有缺口。</translation></message>
    <message><source>2 · Lens up</source><translation>2 · 镜头朝上</translation></message>
    <message><source>1 · Landscape</source><translation>1 · 横放</translation></message>
    <message><source>Keep the camera still before saving.</source><translation>请在保存前保持相机静止。</translation></message>
    <message><source>Calibration required</source><translation>请先标定</translation></message>
    <message><source>Yaw is relative.</source><translation>偏航为相对角度</translation></message>
    <message><source>%1 · specific force %2 m/s² · angular rate %3 rad/s</source><translation>%1坐标系 · 比力 %2 m/s² · 角速度 %3 rad/s</translation></message>
    <message><source>Camera</source><translation>相机</translation></message>
    <message><source>Chip</source><translation>芯片</translation></message>
    <message><source>Waiting for valid measurements.</source><translation>等待有效测量数据。</translation></message>
    <message><source>RGB timestamps are host decode times. ToF and IMU use board time. Streams are recorded independently.</source><translation>RGB 使用主机解码时间，ToF 和 IMU 使用板端时间。三路分别记录，未做硬件同步。</translation></message>
    <message><source> RGB8 needs about 269 MB/s at 2304 × 1296 and 30 fps.</source><translation> 在 2304 × 1296、30 帧/秒时，RGB8 约需 269 MB/s 写入速度。</translation></message>
    <message><source> JPEG quality 95 saves space. ToF and IMU are lossless.</source><translation> JPEG 质量为 95，ToF 和 IMU 无损保存。</translation></message>
    <message><source>RGB %1 · ToF %2 · IMU %3</source><translation>RGB %1 帧 · ToF %2 帧 · IMU %3 个样本</translation></message>
    <message><source>Received · RGB #%1 · ToF #%2 · IMU %3</source><translation>已接收 · RGB #%1 · ToF #%2 · IMU %3 个样本</translation></message>
    <message><source>Stop recording</source><translation>停止录制</translation></message>
    <message><source>Finishing…</source><translation>正在写入…</translation></message>
    <message><source>Record RGB + ToF + IMU…</source><translation>录制 RGB + ToF + IMU…</translation></message>
    <message><source>Requires all three streams from the same capture.</source><translation>需要来自同一次采集的三路数据。</translation></message>
    <message><source>Recording %1 · %2</source><translation>录制中 %1 · %2</translation></message>
    <message><source>%1 Hz · missing %2 · invalid times %3 · pose resets %4</source><translation>%1 Hz · 缺失 %2 · 无效时间 %3 · 姿态重置 %4 次</translation></message>
      <message><source>Offline · open a recording</source><translation>离线回放 · 请选择录制</translation></message>
    <message><source>Simulation · no camera</source><translation>模拟演示 · 未使用相机</translation></message>
    <message><source>Simulated file</source><translation>模拟录制回放</translation></message>
    <message><source>Camera file</source><translation>实机录制回放</translation></message>
    <message><source>Simulate</source><translation>模拟演示</translation></message>
    <message><source>Recording camera · %1</source><translation>实机录制中 · %1</translation></message>
    <message><source>Saving camera recording…</source><translation>正在保存实机录制…</translation></message>
    <message><source>Live camera · %1</source><translation>实机 · %1</translation></message>
    <message><source>Check the scene before recording. All three streams come from this camera.</source><translation>请确认下方画面与镜头前的场景一致。三路数据来自同一台实机。</translation></message>
    <message><source>Preview only. Use the camera panel in the main window to record a real scene.</source><translation>此窗口只供回放。录制真实场景，请回主窗口点击「实机录制」。</translation></message>
    <message><source>Simulated RGB, ToF and IMU. The trajectory does not represent your movements.</source><translation>此录制的 RGB、ToF 和 IMU 均为模拟数据，轨迹与实际手持动作无关。</translation></message>
    <message><source>Record camera</source><translation>实机录制</translation></message>
    <message><source>Recording preview</source><translation>录制预览</translation></message>
    <message><source>Uncompressed RGB8</source><translation>无压缩 RGB8</translation></message>
    <message><source>Save in</source><translation>保存到</translation></message>
    <message><source>Recording</source><translation>录制文件</translation></message>
    <message><source>Change folder…</source><translation>更改目录…</translation></message>
    <message><source>Choose a folder before the first recording</source><translation>首次录制时选择保存目录</translation></message>
    <message><source>Open a session.json to play a recording</source><translation>打开录制文件夹内的 session.json</translation></message>
    <message><source>Play recording</source><translation>回放本次录制</translation></message>
    <message><source>Offline analysis</source><translation>离线分析</translation></message>
    <message><source>SLAM trajectory</source><translation>SLAM 轨迹</translation></message>
    <message><source>The camera stream changed. Check the live preview and start again.</source><translation>相机会话已变更，请确认实机预览后重新开始录制。</translation></message>
    <message><source>Camera recording saved · %1 RGB frames</source><translation>实机录制已保存 · %1 帧 RGB</translation></message>
    <message><source>No complete camera recording was found.</source><translation>未找到完整的实机录制。</translation></message>
    <message><source>Go to recording</source><translation>前往实机录制</translation></message>
    <message><source>Choose folder and record…</source><translation>选择目录并开始录制…</translation></message>
    <message><source>Records RGB, ToF and IMU from the live camera only.</source><translation>只录制当前实机的 RGB、ToF 和 IMU。</translation></message>
    <message><source>Live camera</source><translation>实机预览</translation></message>
    <message><source>Offline</source><translation>离线回放</translation></message>
    <message><source>Open a recording to see the RGB video.</source><translation>点击右上角「打开录制…」查看原始画面</translation></message>
    <message><source>Waiting for an RGB frame…</source><translation>等待 RGB 画面…</translation></message>
    <message><source>Waiting</source><translation>等待数据</translation></message>
    <message><source>%1 Hz</source><translation>%1 Hz</translation></message>
    <message><source>Receiving</source><translation>接收中</translation></message>
    <message><source>Recording three streams</source><translation>正在录制三路数据</translation></message>
    <message><source>Ready to record</source><translation>三路就绪，可开始录制</translation></message>
    <message><source>Complete or cancel calibration</source><translation>请完成或取消标定</translation></message>
    <message><source>Waiting for camera data</source><translation>等待三路数据</translation></message>
    <message><source>Waiting for a matched capture</source><translation>等待同一次采集的配对帧</translation></message>
    <message><source>Raw RGB8 needs up to 269 MB/s. ToF and IMU are lossless.</source><translation>全分辨率 RGB8 每秒约 269 MB。ToF 和 IMU 无损保存。</translation></message>
    <message><source>JPEG quality 95. Raw depth and IMU samples are saved without compression.</source><translation>彩色画面使用 JPEG 质量 95。深度和 IMU 保存原始数据。</translation></message>
    <message><source>Playback and analysis</source><translation>回放与分析</translation></message>
    <message><source>Simulated data only</source><translation>模拟数据 · 无实机输入</translation></message>
    <message><source>Recorded camera data</source><translation>实机录制数据</translation></message>
    <message><source>Choose session.json. To capture the scene, use Record camera in the main window.</source><translation>请选择录制文件夹内的 session.json。拍摄请使用主窗口的「实机录制」。</translation></message>
    <message><source>This is a generated scene. No camera is connected to this preview.</source><translation>演示画面由程序生成，与已连接的相机无关。</translation></message>
    <message><source>Choose SLAM for a trajectory, or Offline analysis for the recorded scene.</source><translation>点击「SLAM 轨迹」计算位置与地图，或点击「离线分析」查看场景。</translation></message>
    <message><source>Written · %1 RGB frames, %2 depth frames, %3 IMU samples</source><translation>已写入 %1 帧 RGB、%2 帧深度、%3 个 IMU 样本</translation></message>
    <message><source>RGB #%1 · ToF #%2
%3 IMU samples</source><translation>RGB 第 %1 帧 · ToF 第 %2 帧
已接收 %3 个 IMU 样本</translation></message>
    <message><source>For SLAM, switch to a 48 × 32 depth mode before recording.</source><translation>要做 SLAM，请先切换到 48 × 32 深度档再录制。</translation></message>
    <message><source>Over 5,400 RGB frames. SLAM will need a shorter clip.</source><translation>已超过 5400 帧，SLAM 分析需要较短的录制。</translation></message>
    <message><source>All streams will be saved. SLAM can only use RGB + IMU with this ToF mounting.</source><translation>三路都能保存。当前 ToF 安装角不匹配，SLAM 只能使用 RGB 与 IMU。</translation></message>
    <message><source>Replay only. SLAM and analysis require a 48 × 32 recording.</source><translation>仅支持回放。SLAM 和离线分析需要 48 × 32 录制。</translation></message>
    <message><source>Checking new frames…</source><translation>正在确认三路新数据…</translation></message>
    <message><source>Recording did not start. Check the three streams and retry.</source><translation>未开始录制。请检查三路接收状态后重试。</translation></message>
    <message><source>Cancel start</source><translation>取消等待</translation></message>
    <message><source>Recording now</source><translation>正在录制</translation></message>
    <message><source>Saved · %1 s · RGB %2 · ToF %3 · IMU %4</source><translation>实机已保存 · %1 秒 · RGB %2 · ToF %3 · IMU %4</translation></message>
    <message><source>Saved file</source><translation>本次文件</translation></message>
    <message><source>Record another take</source><translation>录制下一段</translation></message>
    <message><source>Start recording</source><translation>开始录制</translation></message>
    <message><source>Recording live sensor data. Press Stop recording to save and review.</source><translation>正在录制实机数据。点击「停止录制」保存，随后可回放和计算轨迹。</translation></message>
    <message><source>Since camera start · %1</source><translation>本次连接累计 · %1</translation></message>
    <message><source>Offline playback only. Start START_RELEASE.cmd and choose Record camera in the camera panel to capture live data.</source><translation>此处只供回放。要录制真实场景，请启动 START_RELEASE.cmd，在原视频窗口点击「实机录制」。</translation></message>
    <message><source>Back to camera</source><translation>返回实机</translation></message>
    <message><source>ToF ranges · %1 / %2</source><translation>ToF 有测距的点 · %1 / %2</translation></message>
    <message><source>
Under 10% coverage. The map may be sparse.</source><translation>
覆盖不足 10%，地图可能较稀疏。</translation></message>
    <message><source>Native ToF grid · green cells have a non-zero range. SLAM applies additional quality and projection checks.</source><translation>原生 ToF 网格。绿色为有非零测距的点。SLAM 还会检查质量和投影，地图点数可能更少。</translation></message>
    <message><source> · %1 invalid IMU timestamps in file</source><translation> · 文件中有 %1 个无效 IMU 时间戳</translation></message>
</context>
  <context>
    <name>Motion::ContactReader</name>
    <message><source>Use a glove recording with thumb and index zero references.</source><translation>请使用包含拇指和食指置零参考的手套录制。</translation></message>
  </context>
  <context>
    <name>Motion::Review</name>
    <message>
        <source>No matching ToF calibration. Use RGB + IMU in the SLAM tab.</source>
        <translation>缺少与 ToF 安装方向匹配的标定。可在 SLAM 页使用 RGB + IMU。</translation>
    </message>
    <message><source>Link a glove recording</source><translation>关联手套录制</translation></message>
    <message><source>Glove recording (capture.tglv)</source><translation>手套录制 (capture.tglv)</translation></message>
    <message><source>Open analysis</source><translation>打开分析结果</translation></message>
    <message><source>Analysis (analysis.json)</source><translation>分析结果 (analysis.json)</translation></message>
    <message><source>Tracking</source><translation>正在跟踪</translation></message>
    <message><source>Analysing</source><translation>正在分析</translation></message>
    <message><source>Analysis stopped. Partial results are not loaded.</source><translation>分析已停止，未加载不完整的结果。</translation></message>
    <message><source>Analysis failed. %1</source><translation>分析失败。%1</translation></message>
    <message><source>Results saved in %1</source><translation>结果已保存至 %1</translation></message>
    <message><source>Detection / stabilisation</source><translation>检测与防抖对照</translation></message>
    <message><source>Targets and grasp</source><translation>目标与抓取候选</translation></message>
    <message><source>3D scan</source><translation>三维扫描</translation></message>
    <message><source>Depth completion</source><translation>深度补全</translation></message>
    <message><source>Open results…</source><translation>打开结果…</translation></message>
    <message><source>Hands and objects</source><translation>手部与物体识别</translation></message>
    <message><source>Requires the three locally verified OpenCV Zoo models.</source><translation>需要三份通过本地校验的 OpenCV Zoo 模型。</translation></message>
    <message><source>Tag off</source><translation>关闭标签</translation></message>
    <message><source>Enter the measured edge length of the black AprilTag square. Zero disables tags.</source><translation>填写 AprilTag 黑色方框的实测边长。填 0 关闭标签检测。</translation></message>
    <message><source>Offset </source><translation>偏移 </translation></message>
    <message><source>Time on the camera timeline corresponding to the first glove frame.</source><translation>手套第一帧在相机时间轴上的位置。</translation></message>
    <message><source>Threshold </source><translation>阈值 </translation></message>
    <message><source>Minimum absolute change of thumb and index normal counts relative to recorded zero.</source><translation>拇指和食指法向计数相对录制零点的最小绝对变化量。</translation></message>
    <message><source>Track</source><translation>跟踪号</translation></message>
    <message><source>Class</source><translation>类别</translation></message>
    <message><source>Cells</source><translation>测点数</translation></message>
    <message><source>Centre (mm)</source><translation>中心 (mm)</translation></message>
    <message><source>Observation</source><translation>观测结果</translation></message>
    <message><source>Choose Python with NumPy and OpenCV</source><translation>选择已安装 NumPy 和 OpenCV 的 Python</translation></message>
    <message><source>Python (python.exe)</source><translation>Python (python.exe)</translation></message>
    <message><source>Choose the parent folder for new results</source><translation>选择新分析结果的保存位置</translation></message>
    <message><source>Starting offline analysis…</source><translation>正在启动离线分析…</translation></message>
    <message><source>These results are invalid or belong to a different recording.</source><translation>结果无效或与当前录制不匹配。</translation></message>
    <message><source>Visual + gyro · estimated offset %1 ms</source><translation>视觉与陀螺仪融合 · 估计偏移 %1 ms</translation></message>
    <message><source>Visual tracking only · no reliable IMU alignment</source><translation>仅视觉跟踪 · 未取得可靠的 IMU 对齐结果</translation></message>
    <message><source>%1 · %2 tracked intervals · %3 segments · %4</source><translation>%1 · 跟踪 %2 个间隔 · %3 段轨迹 · %4</translation></message>
    <message><source>One return constraint</source><translation>已加入一次回环约束</translation></message>
    <message><source>Open trajectory</source><translation>未做回环校正</translation></message>
    <message><source>Cancel analysis</source><translation>取消分析</translation></message>
    <message><source>Analyse…</source><translation>开始分析…</translation></message>
    <message><source>Open a recorded session.json first. The offline demo can also be recorded.</source><translation>请先打开三路录制的 session.json，也可以先录一段离线演示。</translation></message>
    <message><source>Analyse a 48 × 32 recording or open its analysis.json. The original data stays unchanged.</source><translation>可分析 48 × 32 录制或打开对应的 analysis.json。原始数据保持不变。</translation></message>
    <message><source>Experimental · camera coordinates only. Verify alignment and object identity before interpreting the results.</source><translation>实验功能 · 使用相机坐标系。请先检查对齐情况和目标身份。</translation></message>
    <message><source>%1 native scan points · segment %2 · drag to rotate, scroll to zoom</source><translation>%1 个原生点融合结果 · 第 %2 段 · 拖动旋转，滚轮缩放</translation></message>
    <message><source>No valid scan points.</source><translation>没有有效扫描点。</translation></message>
    <message><source>Map capacity reached. Some cells are omitted.</source><translation>地图容量已满，部分测点未纳入。</translation></message>
    <message><source>Static scene assumption. The scan excludes interpolated depth.</source><translation>扫描假定场景静止，仅使用原生测点。</translation></message>
    <message><source>No matching analysis frame.</source><translation>没有匹配的分析帧。</translation></message>
    <message><source>Surface centres are geometric estimates. Grasp arrows are for inspection only.</source><translation>表面中心由几何估算，抓取方向仅供观察。</translation></message>
    <message><source>Depth keyframe missing.</source><translation>缺少深度关键帧。</translation></message>
    <message><source>Keyframe %1 · white measured · colour interpolated · dark unknown</source><translation>关键帧 %1 · 白色为实测，彩色为插值，深色为未知</translation></message>
    <message><source>Held-out cells · coverage %1% · median error %2 mm · P95 %3 mm</source><translation>留出测点 · 覆盖率 %1% · 误差中位数 %2 mm · P95 %3 mm</translation></message>
    <message><source>Comparison image missing.</source><translation>缺少对照图。</translation></message>
    <message><source>Left · unmirrored RGB and estimates     Right · rotational stabilisation, crop ×%1</source><translation>左侧为取消镜像的 RGB 和检测结果，右侧为旋转防抖，裁切倍率 ×%1</translation></message>
    <message><source>ToF #%1 · segment %2 · camera %3 mm · %4 inliers · %5 raised regions</source><translation>ToF #%1 · 第 %2 段 · 相机位置 %3 mm · %4 个内点 · %5 个凸起区域</translation></message>
    <message><source>Raised surface</source><translation>凸起表面</translation></message>
    <message><source>Height %1 mm</source><translation>高度 %1 mm</translation></message>
    <message><source> · approach (%1, %2, %3)</source><translation> · 接近方向 (%1, %2, %3)</translation></message>
    <message><source>Tag pose · RMS %1 px</source><translation>标签位姿 · 均方根误差 %1 px</translation></message>
    <message><source>Hand</source><translation>手</translation></message>
    <message><source>21 keypoints · pinch ratio %1</source><translation>21 个关键点 · 捏合距离比 %1</translation></message>
    <message><source>Confidence %1%</source><translation>置信度 %1%</translation></message>
    <message><source>Unlink glove</source><translation>取消关联</translation></message>
    <message><source>Link glove…</source><translation>关联手套…</translation></message>
    <message><source>Link capture.tglv and set the relative start time to compare touch and vision.</source><translation>关联 capture.tglv 并设置相对起始时间，可对照触觉和视觉。</translation></message>
    <message><source>No matching glove sample.</source><translation>没有匹配的手套样本。</translation></message>
    <message><source>Pinch and touch candidate</source><translation>视觉捏合与触觉响应候选</translation></message>
    <message><source>Both tips over threshold</source><translation>双指超过阈值</translation></message>
    <message><source>No two-tip confirmation</source><translation>未确认双指响应</translation></message>
    <message><source>%1 · thumb / index |ΔZ| %2 / %3 counts · %4</source><translation>%1 · 拇指 / 食指 |ΔZ| %2 / %3 计数 · %4</translation></message>
    <message><source>Right</source><translation>右手</translation></message>
    <message><source>Left</source><translation>左手</translation></message>
      <message><source>Open a camera recording to analyse the scene.</source><translation>请打开实机录制，再开始场景分析。</translation></message>
    <message><source>Replay only. Analysis requires a 48 × 32 recording.</source><translation>仅支持回放。场景分析需要 48 × 32 录制。</translation></message>
    <message><source>This build can display saved results only.</source><translation>当前版本只支持打开已有结果。</translation></message>
    <message><source>Recording loaded. Select Analyse or open its analysis.json.</source><translation>已载入录制。请点击「开始分析」或打开对应的 analysis.json。</translation></message>
</context>
  <context>
    <name>Motion::SlamPanel</name>
    <message>
        <source>Neither calibrated depth nor reliable inertial tracking is available.</source>
        <translation>缺少配套的深度标定，也没有可靠的惯性跟踪结果。</translation>
    </message>
    <message><source>Run RGB + IMU…</source><translation>运行 RGB + IMU…</translation></message>
    <message>
        <source>No matching ToF calibration. This recording can use RGB and IMU only.</source>
        <translation>缺少与 ToF 安装方向匹配的标定。本次录制仅使用 RGB 和 IMU。</translation>
    </message>
    <message><source>Refine timing</source><translation>复核并修正时差</translation></message>
    <message><source>For the next comparison, adjust IMU time only if separate video intervals agree. The rig file stays unchanged.</source><translation>下次比较时，只有多个独立时间段的结果一致才会修正 IMU 时差。原始标定文件保持不变。</translation></message>
    <message><source>Checking camera and IMU timing</source><translation>正在复核图像与 IMU 的时差</translation></message>
    <message><source>IMU time adjusted by %1 ms for this result only.</source><translation>本次结果的 IMU 查询时间已调整 %1 毫秒。</translation></message>
    <message><source>Timing check kept the original IMU offset.</source><translation>时差复核后保留了原 IMU 偏移。</translation></message>
    <message><source>Offline estimate · percentages show frame coverage.</source><translation>离线估计 · 百分比表示帧覆盖率。</translation></message>
    <message><source>Jump to event…</source><translation>跳到关键时刻…</translation></message>
    <message><source>Pause at a loss, a segment start, a loop or a verified recovery.</source><translation>跳到跟踪丢失、分段起点、回环或重定位时刻并暂停。</translation></message>
    <message><source>Tracking lost</source><translation>跟踪丢失</translation></message>
    <message><source>%1 s · %2</source><translation>%1 秒 · %2</translation></message>
    <message><source>Estimating gyro bias from motion</source><translation>根据运动估计陀螺仪零偏</translation></message>
    <message><source>Possible occlusion in %1 ToF frames. %2 were withheld from depth tracking.</source><translation>检测到 %1 帧 ToF 可能受遮挡，其中 %2 帧已停用深度跟踪。</translation></message>
    <message><source>Gyro bias estimated from motion for this recording. Check against a stationary recording.</source><translation>本次使用运动数据估计陀螺仪零偏，请用静置录制复核。</translation></message>
    <message><source>RGB-D + gyro</source><translation>RGB-D + 陀螺仪</translation></message>
    <message><source>ToF scale</source><translation>ToF 定尺度</translation></message>
    <message><source>Depth anchor</source><translation>深度锚点</translation></message>
    <message><source>Offline comparison</source><translation>离线方案对比</translation></message>
    <message><source>%1 loops · %2 recoveries</source><translation>%1 次回环 · %2 次重定位</translation></message>
    <message><source>%1 m · %2 maps</source><translation>%1 米 · %2 张地图</translation></message>
    <message><source>Open a recording to compare trajectories</source><translation>打开录制，对比各方案的定位轨迹</translation></message>
    <message><source>No reliable metric trajectory</source><translation>尚无可靠的米制轨迹</translation></message>
    <message><source>Map %1</source><translation>地图 %1</translation></message>
    <message><source>Grid %1 mm</source><translation>网格 %1 毫米</translation></message>
    <message><source>%1 measured voxels</source><translation>%1 个实测体素</translation></message>
    <message><source>%1 estimated landmarks</source><translation>%1 个估计路标</translation></message>
    <message><source>No point map for this component</source><translation>当前分图没有点云</translation></message>
    <message><source>Overlaid paths share a start frame</source><translation>仅叠加起始帧一致的轨迹</translation></message>
    <message><source>White start · Gold loop · Coral recovery</source><translation>白色起点 · 金色回环 · 珊瑚色重定位</translation></message>
    <message><source>Measured camera and IMU calibration</source><translation>选择相机与 IMU 联合标定</translation></message>
    <message><source>Rig calibration (*.json)</source><translation>联合标定 (*.json)</translation></message>
    <message><source>Open SLAM results</source><translation>打开 SLAM 结果</translation></message>
    <message><source>SLAM results (slam.json)</source><translation>SLAM 结果 (slam.json)</translation></message>
    <message><source>Tracking RGB frames</source><translation>跟踪 RGB 帧</translation></message>
    <message><source>Building maps</source><translation>生成地图</translation></message>
    <message><source>SLAM stopped. No partial results were loaded.</source><translation>SLAM 已停止，未加载未完成的结果。</translation></message>
    <message><source>SLAM failed. %1</source><translation>SLAM 失败。%1</translation></message>
    <message><source>Results saved in %1</source><translation>结果已保存到 %1</translation></message>
    <message><source>Trajectory</source><translation>运动轨迹</translation></message>
    <message><source>3D map</source><translation>三维地图</translation></message>
    <message><source>Overlay paths</source><translation>叠加对比</translation></message>
    <message><source>Reset view</source><translation>复位视角</translation></message>
    <message><source>Drag to rotate, scroll to zoom, double-click to reset.</source><translation>拖动旋转，滚轮缩放，双击复位。</translation></message>
    <message><source>Load…</source><translation>打开结果…</translation></message>
    <message><source>Rig file…</source><translation>联合标定…</translation></message>
    <message><source>Clear rig</source><translation>清除标定</translation></message>
    <message><source>Optional measured rotation, lever arm and timing for the next run.</source><translation>可为下一次计算选择实测的安装旋转、平移和时间参数。</translation></message>
    <message><source>Compare RGB + IMU, ToF fusion, gyro-assisted RGB-D and RGB-D on the same recording.</source><translation>在同一段录制上对比 RGB + IMU、ToF 融合、陀螺仪辅助 RGB-D 和 RGB-D。</translation></message>
    <message><source>Choose Python with NumPy and OpenCV</source><translation>选择带 NumPy 和 OpenCV 的 Python</translation></message>
    <message><source>Python (python.exe)</source><translation>Python (python.exe)</translation></message>
    <message><source>Choose the parent folder for new results</source><translation>选择新结果的保存目录</translation></message>
    <message><source>Starting offline SLAM…</source><translation>正在启动离线 SLAM…</translation></message>
    <message><source>Invalid SLAM results or a different recording. The current view is unchanged.</source><translation>SLAM 结果无效或不属于当前录制，保留现有视图。</translation></message>
    <message><source>Cancel</source><translation>取消</translation></message>
    <message><source>Compare…</source><translation>四方案对比…</translation></message>
    <message><source>Try a 16-second demo recording, then open session.json.</source><translation>可先录制约 16 秒模拟演示，再打开录制目录中的 session.json。</translation></message>
    <message><source>Compare this recording or open its slam.json. The original files stay unchanged.</source><translation>可运行四方案对比，或打开对应的 slam.json。原始录制保持不变。</translation></message>
    <message><source>Unstable timing or no overlap. Affected sensor streams were excluded.</source><translation>时间戳不稳定或时间段不重叠，已排除对应的传感器数据。</translation></message>
    <message><source>No mounting rotation. RGB-D remains available, inertial tracking is off.</source><translation>缺少安装旋转标定，已停用惯性定位。仍可使用 RGB-D。</translation></message>
    <message><source>No reliable IMU interval or bias. Only depth-based tracking is available.</source><translation>缺少可靠的 IMU 时间段或零偏，当前只提供深度辅助定位。</translation></message>
    <message><source>Depth scale disagrees with inertial motion. Conflicting depth windows are excluded.</source><translation>深度与惯性尺度冲突，已排除冲突时段的深度数据。</translation></message>
    <message><source>Offline estimate · drag to rotate, scroll to zoom. Percentages show frame coverage, not accuracy.</source><translation>离线估计 · 拖动旋转，滚轮缩放。百分比表示可定位帧占比，不代表精度。</translation></message>
    <message><source>RGB follows visual features. Acceleration or measured ToF constrains metric scale.</source><translation>RGB 跟踪视觉特征，加速度或 ToF 实测距离提供米制尺度。</translation></message>
    <message><source>No metric solution. Check mounting, time coverage, parallax and acceleration.</source><translation>没有可靠的米制解。请检查安装标定、时间覆盖、视差和加速度变化。</translation></message>
    <message><source>No reliable pose at this time. No position is extrapolated.</source><translation>当前时刻没有可靠位姿，未外推位置。</translation></message>
    <message><source>Loop</source><translation>回环</translation></message>
    <message><source>Recovered</source><translation>重定位</translation></message>
    <message><source>Start</source><translation>起点</translation></message>
    <message><source>Tracking</source><translation>跟踪</translation></message>
    <message><source>%1 · %2 · segment %3 · XYZ (%4, %5, %6) mm · %7 inliers</source><translation>%1 · %2 · 第 %3 段 · XYZ (%4, %5, %6) 毫米 · %7 个内点</translation></message>
      <message><source>Open recording…</source><translation>打开录制…</translation></message>
    <message><source>Calculate RGB + IMU</source><translation>计算 RGB + IMU 轨迹</translation></message>
    <message><source>Calculate four trajectories</source><translation>计算四种轨迹</translation></message>
    <message><source>Computing trajectory…</source><translation>正在计算轨迹…</translation></message>
    <message><source>Choose a three-stream recording</source><translation>请选择三路录制文件</translation></message>
    <message><source>SLAM requires 48 × 32 ToF</source><translation>SLAM 需要 48 × 32 ToF 数据</translation></message>
    <message><source>SLAM requires 3 to 5,400 RGB frames</source><translation>SLAM 支持 3 至 5400 帧 RGB</translation></message>
    <message><source>Load a matching slam.json to view results</source><translation>请打开这段录制对应的 slam.json</translation></message>
    <message><source>Recording loaded · ready for SLAM</source><translation>已载入录制，可以计算轨迹</translation></message>
    <message><source>Open session.json from a camera recording. A live preview cannot be analysed.</source><translation>请打开三路录制文件夹里的 session.json。当前预览不能直接计算轨迹。</translation></message>
    <message><source>Replay only. Record in a 48 × 32 depth mode for SLAM.</source><translation>这段录制只能回放。请在 48 × 32 深度档录制后再计算轨迹。</translation></message>
    <message><source>The recording is outside the supported length. Open a shorter clip or saved results.</source><translation>帧数超出计算范围，请打开符合要求的片段或已有结果。</translation></message>
    <message><source>This build can display saved results only.</source><translation>当前版本只支持打开已有结果。</translation></message>
    <message><source>Calculate here to save a new folder beside the recording, or load an existing slam.json.</source><translation>点击画面中的按钮，结果将另存到录制文件夹旁。也可以打开已有的 slam.json。</translation></message>
    <message><source>Record live data in the main camera window.</source><translation>请从主窗口的实机录制入口采集数据。</translation></message>
    <message><source>Cannot start SLAM. Check the recording and output folder.</source><translation>SLAM 无法启动，请检查录制文件和保存目录。</translation></message>
    <message><source>Scale conflict. Only visual landmarks are shown. Choose RGB-D to inspect the depth map.</source><translation>深度与惯性尺度冲突，融合地图仅显示视觉路标。可切换到 RGB-D 查看深度点云。</translation></message>
    <message><source>Method</source><translation>定位方案</translation></message>
</context>
</TS>
