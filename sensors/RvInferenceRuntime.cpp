#include "RvInferenceRuntime.h"
#include "RvCameraView.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>

namespace RvInferenceRuntime {
namespace {
constexpr auto Int8Sha="7dc50150c210b75e72fac35b45967ef874d85e9a883040223dbd5ebd4e01d63d";
bool validBackend(const QString &id){
    return id=="tensorrt"||id=="cpu"||id=="openvino:CPU"||id=="openvino:INT8"
        ||QRegularExpression("^directml:[0-9]{1,2}$").match(id).hasMatch()
        ||QRegularExpression("^openvino:GPU(\\.[0-9]{1,2})?$").match(id).hasMatch();
}
bool isOpenVino(const QString &id){return validBackend(id)&&id.startsWith("openvino:");}
QString backendName(const QString &id){
    if(id==QLatin1String(UniDepthRtxDevice))return QLatin1String(UniDepthRtxBackend);
    if(id=="cpu")return "onnxruntime-cpu";
    if(id.startsWith("directml:"))return "onnxruntime-directml";
    return isOpenVino(id)?QStringLiteral("openvino-native"):QString();
}
}

QJsonObject identity(const QString &id){
    const auto &p=RvCameraView::Rgb672VgaFp16;
    if(id=="openvino:INT8")return {{"graph_sha256",Int8Sha},{"precision","int8_fp32_decoder"},
        {"source_graph_sha256",p.graphSha},{"conversion","nncf_3.4.0_decoder_128calibration_v1"}};
    return {{"graph_sha256",p.graphSha},{"precision",p.precision},{"source_graph_sha256",p.sourceSha},{"conversion",p.conversion}};
}

QJsonObject uniDepthRtxIdentity()
{
    auto result=identity(QLatin1String(UniDepthRtxDevice));
    result["host_model"]=RvCameraView::UniDepthVgaNative48;
    result["weights_sha256"]=RvCameraView::Rgb672VgaFp16.weightsSha;
    return result;
}

bool checkUniDepthRtxRuntime(const QDir &root, bool verifyHashes)
{
    QFile file(root.filePath("runtime.json"));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 65536) return false;
    const auto manifest=QJsonDocument::fromJson(file.readAll()).object();
    const auto files=manifest["files"].toObject();
    const auto &view=RvCameraView::Rgb672VgaFp16;
    if (manifest["schema"] != 1 || manifest["backend"] != QLatin1String(UniDepthRtxBackend)
        || manifest["ort_version"] != QLatin1String(UniDepthOrtVersion)
        || files[QLatin1String(view.graphFile)] != QLatin1String(view.graphSha)) return false;
    for (const auto *name : {view.graphFile, "model.json", "bin/onnxruntime.dll", UniDepthRtxLibrary,
                            "bin/onnxruntime_providers_shared.dll", "bin/cudart64_12.dll",
                            "bin/tensorrt_rtx_1_7.dll", "bin/tensorrt_plugins.dll", "bin/tensorrt_onnxparser_rtx_1_7.dll"}) {
        const auto key=QLatin1String(name);
        const QFileInfo entry(root.filePath(key));
        if (files[key].toString().size()!=64 || !entry.isFile() || !entry.isReadable() || !entry.size()) return false;
    }
    if (!verifyHashes) return true;

    const auto canonicalRoot=root.canonicalPath()+ '/';
    for (auto entry=files.begin(); entry!=files.end(); ++entry) {
        const auto path=entry.key();
        const QFileInfo info(root.filePath(path));
        if (QDir::isAbsolutePath(path) || path.contains(':') || path.contains('\\') || path.split('/').contains("..")
            || !info.canonicalFilePath().startsWith(canonicalRoot, Qt::CaseInsensitive)) return false;
        QFile source(info.filePath());
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!source.open(QIODevice::ReadOnly) || !hash.addData(&source)
            || hash.result().toHex()!=entry.value().toString().toLatin1()) return false;
    }
    return true;
}
bool validGraphMetadata(const QJsonObject &m){
    const auto graph=m["assist_graph_sha256"];
    // Derived graphs carry their backend, source identity and precision.
    if(graph==QLatin1String(RvCameraView::Rgb672VgaFp16.graphSha)&&!m.contains("assist_execution_device"))return true;
    const auto id=m["assist_execution_device"].toString();
    if(!validBackend(id)||m["assist_backend"]!=backendName(id))return false;
    const auto expected=identity(id);
    for(auto it=expected.begin();it!=expected.end();++it)if(m["assist_"+it.key()]!=it.value())return false;
    return true;
}
}
