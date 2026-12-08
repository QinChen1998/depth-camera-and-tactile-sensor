#pragma once
#include <QJsonObject>
#include <QString>
class QDir;

namespace RvInferenceRuntime {
inline constexpr char UniDepthRtxBackend[]="onnxruntime-tensorrt-rtx";
inline constexpr char UniDepthRtxDevice[]="tensorrt";
inline constexpr char UniDepthRtxProvider[]="NvTensorRTRTXExecutionProvider";
inline constexpr char UniDepthOrtVersion[]="1.31.1";
inline constexpr char UniDepthRtxLibrary[]="bin/onnxruntime_providers_nv_tensorrt_rtx.dll";
QJsonObject uniDepthRtxIdentity();
bool checkUniDepthRtxRuntime(const QDir &root, bool verifyHashes=false);
QJsonObject identity(const QString &id);
bool validGraphMetadata(const QJsonObject &metadata);
}
