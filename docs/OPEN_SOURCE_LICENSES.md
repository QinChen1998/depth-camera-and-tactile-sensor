# Model rights and third-party materials

This project retains the provenance and license material belonging to its sensor modules.

| Component | Local material |
|---|---|
| Inno Setup 6.7.3 | Both editions use the stock compiler to build the installer. Retain existing copyright notices and website addresses in the setup and uninstall binaries. See the [Inno Setup license](https://jrsoftware.org/files/is/license.txt) and the [commercial licensing FAQ](https://jrsoftware.org/inno-setup/purchase). |
| Fusion640 local research runtime | [Implementation and scope](FUSION640.md). The optional local runtime contains three TensorRT plans, an in-house worker, Qt Core and NVIDIA runtime libraries. Checksums are recorded in the local runtime manifest. Review dataset rights, model rights and runtime redistribution terms before distribution. |
| DEPTHOR local research profiles | [Integration and scope](DEPTHOR.md). Local use of the ZJU Large and Small checkpoints, Depth Anything V2 ViT-S, and fine-tuned parameters from development experiments on NYUv2 backgrounds. Review model, dataset and NVIDIA redistribution terms before any distribution. No new distribution rights are implied. |
| Depth Pro 2-S local research runtime | `DepthPro2Runtime/Apple-Model-LICENSE.txt` and `runtime.json`. The runtime contains the local TensorRT plan and NVIDIA runtime libraries. |
| Historical native RV worker, libssh2 and OpenSSL | `tools/rv_control/upstream.lock.json`, `x64/rv_control/<Configuration>/runtime/licenses/`, `implementation.json` |
| dToF tuner payload | `tools/dtof_tuner/payload/LICENSE-MIT.TXT`, `provenance.json`; the same files are hashed in the deployed worker manifest |
| FFmpeg 7.1.3 headers and provenance | `third_party/ffmpeg_7_1_3/` |
| Microsoft Visual C++ 2022 x64 CRT and DirectX Shader Compiler | The desktop deployment uses the VC143 CRT from the selected Visual Studio redistributable directory and `dxcompiler.dll` and `dxil.dll` from the Windows SDK D3D x64 redistributables. |
| Qt 6.11.1 Widgets, multimedia and serial runtime | `windeployqt` collects the required DLLs and plugins. The installer includes the corresponding notices and SBOM files. |
| CXWL Depth Camera SDK for Windows x64, 3.4.0 | Camera builds link `CxwlDepthSdk.dll` (ABI v3). Both Base and IMU packages contain the same core library. The installed SDK retains the product license, decoder notices and component licenses in `cxwl-depth-sdk/`. |
| CXWL USB 1.0.0 extension (ABI 1) | Camera builds use only the standalone USB library and configuration helper from the Windows 3.1.2 package. Its license and manifest are installed under `cxwl-depth-sdk/usb/`. |
| Adapted CXWL SDK Qt Viewer examples | The MIT notice in `third_party/cxwl-depth-sdk-example/LICENSE` applies to the adapted capture client, device manager, point-cloud canvas and the RGB-D reference calibration in `assets/camera/tof_to_rgb_sdk330.json`. |
| Orbbec SDK v2 (Gemini 335 measurement) | Uses the separately installed Windows SDK and its own license materials |
| CXWL Touch Glove SDK 2.4.0 | The glove module loads the Windows x64 ABI 2 library from `cxwl-glove-sdk/`. The package provides `Third-Party-Notices.txt`, the finger mapping profiles and interpolation tables. The workbench defines the two palm grids. The optional Python tools use the SDK package. |
| CXWL Tactile Sensor SDK 1.1.1 | Magnetic tactile builds link `CxwlTactile.dll` (ABI 1) and install `cxwl-tactile-sdk/Third-Party-Notices.txt`. |

Retired UniDepth model, ONNX Runtime, DirectML and OpenVINO notices remain with their historical runtime copies. The desktop installer stages SDK capture components. The local Depth Pro 2-S engine is subject to the Apple research model license.

USB enrollment uses the camera's preinstalled device service through SDK 3.4.0. The SDK product license and third-party notices travel with the dynamically linked Windows runtime in `cxwl-depth-sdk/`.

The SPI driver build helper `tools/rv_control/prepare_spi_driver.py` copies the local vendor source into an isolated build directory and retains its notices and source SHA256 manifest. The wrapper adds explicit software ray-table selection and an atomic per-generation calibration receipt, preserving the independently read sensor FOV. It does not modify vendor originals, model weights, sensor EEPROM or saved settings. The product driver accepts the informational bits `0x08` and `0x10` individually and together under `observe-0x08`.

The local Depth Pro 2-S research runtime manifest records the SHA-256 identities of its engine, worker, bundled libraries and model license. The installer collects notices for the SDK, Qt, FFmpeg and Visual C++ runtime. The board camera stack and standard C/C++ runtime come from the firmware.

The former experimental LiteSR port and its RKNN/OpenSSL payload were retired from the product on 2026-11-12.

Qt/FFmpeg and Microsoft runtime binaries retain the terms of the respective installed dependencies. No new application-code license is assigned by this migration. Mechanical-hand, MediaPipe and retargeting components are not part of this application.

## Offline visual-inertial experiments

The source-tree tools in `tools/motion_lab/` use locally installed NumPy and OpenCV. The SLAM and calibration paths require no recognition weights or external SLAM runtime. The optional [EuRoC MAV benchmark](https://projects.asl.ethz.ch/datasets/euroc-mav/) reads a user-supplied ASL recording. Datasets, reference poses and generated evaluation reports stay outside the source and installer. The offline trajectory viewer uses the browser's built-in SVG support.

## Retired Tiny NV12 128×80 deployment (2026-11-06)

Removed completely from the current host source/runtime on 2026-11-08, including dedicated camera migration code; historical v1.1.6 packages and their notices remain unchanged in the local validation archive. This section records historical provenance only. The independent Tiny package was derived from the locally maintained `E:/WORK/dToF` TinyNV12 implementation and the pinned checkpoint/RKNN identities in `E:/WORK/dToF/models/tiny_nv12_128x80/manifest.json`. Its dataset/training provenance remains recorded in `E:/WORK/dToF/docs/TINY_NV12_128X80.md`; adding encryption does not change or independently verify that provenance. The ARM runtime used the firmware RKNN/OpenSSL libraries and the locally deployed RKNN runtime already documented above. It did not add a downloaded model or redistribute training data.
