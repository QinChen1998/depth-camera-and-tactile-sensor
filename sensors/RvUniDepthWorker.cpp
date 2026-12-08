#include "RvCameraView.h"
#include "RvInferenceRuntime.h"
#include "../dependency_sources/onnxruntime/onnxruntime_c_api.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QLibrary>
#include <QtEndian>
#include <qscopeguard.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <stdexcept>
#include <windows.h>

namespace {
constexpr auto &Input=RvCameraView::Rgb672VgaFp16;
constexpr auto &Output=RvCameraView::Portrait;
constexpr int InputPixels=Input.inputWidth*Input.inputHeight;

void require(bool valid, const char *message)
{
    if (!valid) throw std::runtime_error(message);
}

class UniDepth final {
public:
    ~UniDepth()
    {
        if (session) api->ReleaseSession(session);
        if (memory) api->ReleaseMemoryInfo(memory);
        if (environment) api->ReleaseEnv(environment);
        library.unload();
        if (dllDirectory) RemoveDllDirectory(dllDirectory);
    }

    void initialize(const QString &path)
    {
        using namespace RvInferenceRuntime;
        const QDir root(path);
        require(checkUniDepthRtxRuntime(root, true), "UniDepth model or runtime fingerprint mismatch");
        QFile file(root.filePath("model.json"));
        require(file.open(QIODevice::ReadOnly) && file.size()<=65536, "Cannot read the UniDepth model manifest");
        const auto model=QJsonDocument::fromJson(file.readAll()).object();
        require(model["model"]==QLatin1String(Input.modelName) && model["network_profile"]==QLatin1String(Input.networkProfile)
            && model["camera_profile"]=="wide" && model["rectify_sha256"]==QLatin1String(Input.mapSha)
            && model["physical_intrinsics_sha256"]==QLatin1String(RvCalibration::IntrinsicsSha)
            && model["onnx_sha256"]==QLatin1String(Input.graphSha) && model["weights_sha256"]==QLatin1String(Input.weightsSha)
            && model["rectified_intrinsics_integer_centres"].toArray()==RvCameraView::intrinsics(Input)
            && model["input"].toArray()==QJsonArray{1,3,Input.inputHeight,Input.inputWidth} && model["input_dtype"]=="uint8"
            && model["output"].toArray()==QJsonArray{1,1,Input.outputHeight,Input.outputWidth} && model["output_dtype"]=="float32"
            && model["depth_unit"]=="camera-Z_m_float32", "UniDepth model or camera geometry mismatch");

        // Only this disposable process loads the optional ONNX Runtime DLLs.
        require(SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS), "Cannot restrict the UniDepth DLL search");
        const auto bin=root.absoluteFilePath("bin");
        dllDirectory=AddDllDirectory(reinterpret_cast<const wchar_t *>(bin.utf16()));
        require(dllDirectory, "Cannot register the UniDepth DLL directory");
        library.setFileName(root.absoluteFilePath("bin/onnxruntime.dll"));
        if (!library.load()) throw std::runtime_error(library.errorString().toStdString());
        using GetApiBase=const OrtApiBase *(ORT_API_CALL *)();
        const auto getApiBase=reinterpret_cast<GetApiBase>(library.resolve("OrtGetApiBase"));
        require(getApiBase && QByteArray(getApiBase()->GetVersionString())==UniDepthOrtVersion, "UniDepth ONNX Runtime version mismatch");
        api=getApiBase()->GetApi(ORT_API_VERSION);
        require(api, "UniDepth ONNX Runtime API unavailable");
        check(api->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "dcts-unidepth", &environment));
        OrtSessionOptions *options=nullptr;
        check(api->CreateSessionOptions(&options));
        const auto release=qScopeGuard([&] { api->ReleaseSessionOptions(options); });
        check(api->SetIntraOpNumThreads(options, 4));
        check(api->SetSessionGraphOptimizationLevel(options, ORT_ENABLE_ALL));
        const auto providerPath=root.absoluteFilePath(QLatin1String(UniDepthRtxLibrary));
        check(api->RegisterExecutionProviderLibrary(environment, UniDepthRtxProvider,
            reinterpret_cast<const wchar_t *>(providerPath.utf16())));
        const OrtEpDevice *const *devices=nullptr;
        size_t count=0;
        check(api->GetEpDevices(environment, &devices, &count));
        const OrtEpDevice *device=nullptr;
        for (size_t i=0; i<count; ++i) {
            if (QLatin1String(api->EpDevice_EpName(devices[i]))==UniDepthRtxProvider) {
                device=devices[i];
                break;
            }
        }
        require(device, "A compatible NVIDIA TensorRT-RTX device is required for UniDepth");
        const char *keys[]={"enable_cuda_graph", "nv_dump_subgraphs"};
        const char *values[]={"1", "0"};
        check(api->SessionOptionsAppendExecutionProvider_V2(options, environment, &device, 1, keys, values, 2));
        check(api->AddSessionConfigEntry(options, "ep.context_enable", "0"));
        const auto graph=root.absoluteFilePath(QLatin1String(Input.graphFile));
        check(api->CreateSession(environment, reinterpret_cast<const wchar_t *>(graph.utf16()), options, &session));
        check(api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory));
    }

    QByteArray infer(QByteArray rgb, int rotation) const
    {
        require(rotation==0 || rotation==180, "Invalid UniDepth input rotation");
        if (rotation==180) {
            auto *pixels=rgb.data();
            for (int channel=0; channel<3; ++channel)
                std::reverse(pixels+channel*InputPixels, pixels+(channel+1)*InputPixels);
        }
        const int64_t dimensions[]={1,3,Input.inputHeight,Input.inputWidth};
        OrtValue *input=nullptr, *output=nullptr;
        const auto release=qScopeGuard([&] {
            if (output) api->ReleaseValue(output);
            if (input) api->ReleaseValue(input);
        });
        check(api->CreateTensorWithDataAsOrtValue(memory, rgb.data(), size_t(rgb.size()), dimensions, 4,
            ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8, &input));
        const char *inputNames[]={"rgb"}, *outputNames[]={"depth"};
        const OrtValue *inputs[]={input};
        check(api->Run(session, nullptr, inputNames, inputs, 1, outputNames, 1, &output));
        OrtTensorTypeAndShapeInfo *shape=nullptr;
        check(api->GetTensorTypeAndShape(output, &shape));
        const auto releaseShape=qScopeGuard([&] { api->ReleaseTensorTypeAndShapeInfo(shape); });
        size_t rank=0;
        check(api->GetDimensionsCount(shape, &rank));
        require(rank==4, "Invalid UniDepth output rank");
        std::array<int64_t,4> actual{};
        check(api->GetDimensions(shape, actual.data(), actual.size()));
        ONNXTensorElementDataType type{};
        check(api->GetTensorElementType(shape, &type));
        require(actual==std::array<int64_t,4>{1,1,Input.outputHeight,Input.outputWidth}
            && type==ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, "Invalid UniDepth output tensor");
        void *data=nullptr;
        check(api->GetTensorMutableData(output, &data));
        const auto *values=static_cast<const float *>(data);
        std::vector<float> depth(values, values+Input.outputWidth*Input.outputHeight);
        require(std::all_of(depth.begin(), depth.end(), [](float z) { return std::isfinite(z) && z>0.f; }),
            "UniDepth returned an invalid camera-Z value");
        if (rotation==180) std::reverse(depth.begin(), depth.end());
        const auto portrait=RvCameraView::portraitDepth(depth);
        return QByteArray(reinterpret_cast<const char *>(portrait.data()), Output.depthBytes());
    }

private:
    void check(OrtStatus *status) const
    {
        if (!status) return;
        const auto release=qScopeGuard([&] { api->ReleaseStatus(status); });
        throw std::runtime_error(api->GetErrorMessage(status));
    }

    QLibrary library;
    DLL_DIRECTORY_COOKIE dllDirectory=nullptr;
    const OrtApi *api=nullptr;
    OrtEnv *environment=nullptr;
    OrtSession *session=nullptr;
    OrtMemoryInfo *memory=nullptr;
};

bool readRequest(QJsonObject &request, QByteArray &rgb)
{
    std::array<quint32,3> prefix{};
    const auto count=std::fread(prefix.data(), 1, sizeof(prefix), stdin);
    if (count==0 && std::feof(stdin)) return false;
    require(count==sizeof(prefix), "Incomplete UniDepth request header");
    const auto size=qFromLittleEndian(prefix[0]);
    require(size>0 && size<=65536 && qFromLittleEndian(prefix[1])==quint32(rgb.size())
        && prefix[2]==0, "Invalid UniDepth request sizes");
    QByteArray json(int(size), Qt::Uninitialized);
    require(std::fread(json.data(), 1, size, stdin)==size
        && std::fread(rgb.data(), 1, size_t(rgb.size()), stdin)==size_t(rgb.size()), "Incomplete UniDepth request");
    const auto document=QJsonDocument::fromJson(json);
    require(document.isObject(), "Invalid UniDepth request JSON");
    request=document.object();
    return true;
}

bool sendResponse(const QJsonObject &header, const QByteArray &depth={})
{
    const auto json=QJsonDocument(header).toJson(QJsonDocument::Compact);
    const std::array<quint32,3> prefix={qToLittleEndian(quint32(json.size())), qToLittleEndian(quint32(depth.size())), 0};
    return std::fwrite(prefix.data(), 1, sizeof(prefix), stdout)==sizeof(prefix)
        && std::fwrite(json.constData(), 1, size_t(json.size()), stdout)==size_t(json.size())
        && (depth.isEmpty() || std::fwrite(depth.constData(), 1, size_t(depth.size()), stdout)==size_t(depth.size()))
        && std::fflush(stdout)==0;
}
}

int runRvUniDepthWorker(const QString &root, const QString &token)
{
    using namespace RvInferenceRuntime;
    if (token.isEmpty() || _setmode(_fileno(stdin), _O_BINARY)==-1 || _setmode(_fileno(stdout), _O_BINARY)==-1)
        return 3;
    try {
        UniDepth model;
        model.initialize(root);
        QByteArray rgb(Input.rgbBytes(), Qt::Uninitialized);
        for (int i=0; i<rgb.size(); ++i) rgb[i]=char((i/7+i/Input.inputWidth)&255);
        model.infer(rgb, 0);
        const auto identity=uniDepthRtxIdentity();
        auto ready=identity;
        ready["protocol"]=1;
        ready["type"]="ready";
        ready["token"]=token;
        ready["model_loading"]=QJsonObject{{"provider",UniDepthRtxProvider},{"device",UniDepthRtxDevice},{"ort_version",UniDepthOrtVersion}};
        if (!sendResponse(ready)) return 3;

        QJsonObject request;
        while (readRequest(request, rgb)) {
            auto metadata=request["metadata"].toObject();
            const auto experiment=metadata["assist_experiment"];
            require(request["protocol"]==1 && request["type"]=="infer" && request["token"]==token
                && request["host_model"]==QLatin1String(RvCameraView::UniDepthVgaNative48)
                && request["request"].toInteger()>0 && request["epoch"].toInteger()>0 && (experiment=="G" || experiment=="B")
                && metadata["rgb_width"]==Input.inputWidth && metadata["rgb_height"]==Input.inputHeight
                && metadata["dtof_present"]==false && metadata["rectify_map_sha256"]==QLatin1String(Input.mapSha),
                "UniDepth request identity mismatch");
            QElapsedTimer elapsed;
            elapsed.start();
            const auto depth=model.infer(rgb, metadata["assist_input_rotation_degrees"].toInt(-1));
            metadata["assist_inference_ms"]=elapsed.nsecsElapsed()/1e6;
            for (auto entry=identity.begin(); entry!=identity.end(); ++entry)
                metadata["assist_"+entry.key()]=entry.value();
            metadata["assist_backend"]=UniDepthRtxBackend;
            metadata["assist_execution_device"]=UniDepthRtxDevice;
            metadata["assist_output_grid"]=RvCameraView::PortraitGrid;
            metadata["assist_output_restored_to_calibrated_grid"]=true;
            metadata["assist_input_orientation_checked"]=true;
            metadata["assist_provisional_model"]=Input.provisional;
            metadata["assist_candidate_parity_mean_limit"]=Input.parityMeanLimit;
            metadata["assist_model_depth_size"]=QJsonArray{Input.outputWidth,Input.outputHeight};
            metadata["assist_model_crop_xywh"]=QJsonArray{RvCameraView::PortraitCropX,RvCameraView::PortraitCropY,
                RvCameraView::PortraitCropWidth,RvCameraView::PortraitCropHeight};
            metadata["depth_K"]=RvCameraView::intrinsics(Output);
            metadata["width"]=Output.outputWidth;
            metadata["height"]=Output.outputHeight;
            metadata["depth_stride"]=Output.outputWidth*int(sizeof(float));
            metadata["depth_unit"]="camera-Z_m_float32";
            metadata["depth_location"]="host";
            if (!sendResponse({{"protocol",1},{"type","result"},{"token",token},
                {"request",request["request"]},{"epoch",request["epoch"]},{"metadata",metadata}}, depth)) return 3;
        }
        return 0;
    } catch (const std::exception &error) {
        sendResponse({{"protocol",1},{"type","fatal"},{"token",token},{"error",QString::fromUtf8(error.what())}});
        return 2;
    }
}
