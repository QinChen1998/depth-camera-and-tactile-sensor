// The worker has no camera access. It consumes one identified RGB + projected SDK ToF pair.
#include "UniLocal.h"
#include "../depthor/DepthorEdge.h"
#include "../depthor/DepthorNear.h"

#include <NvInferPlugin.h>
#include <NvInferRuntime.h>
#include <cuda_runtime_api.h>

#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QtEndian>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <memory>
#include <stdexcept>
#include <type_traits>

namespace {
constexpr int Width = Fusion640::Width;
constexpr int Height = Fusion640::Height;
constexpr int Pixels = Width * Height;
constexpr int RgbBytes = Pixels * 3;
constexpr int DepthBytes = Pixels * sizeof(float);
constexpr char PixelTensor[] = "rgb";
constexpr char GeometryTensor[] = "geo";
constexpr char DepthTensor[] = "residual";

void require(bool passed, const char *message)
{
    if (!passed)
        throw std::runtime_error(message);
}

void checkCuda(cudaError_t status, const char *operation)
{
    if (status != cudaSuccess)
        throw std::runtime_error(std::string(operation) + ": " + cudaGetErrorString(status));
}

class Logger final : public nvinfer1::ILogger {
public:
    void log(Severity severity, const char *message) noexcept override
    {
        if (severity <= Severity::kWARNING)
            std::fprintf(stderr, "%s\n", message);
    }
};

// The three graphs share a CUDA stream. RGB and the sparse geometry are uploaded
// once, including when the hybrid uses the Large residual as an extra input.
struct Buffer {
    std::unique_ptr<void,decltype(&cudaFree)> gpu{nullptr,cudaFree};
    std::unique_ptr<void,decltype(&cudaFreeHost)> host{nullptr,cudaFreeHost};
    size_t bytes=0;
    void allocate(size_t size) {
        if (bytes) { require(size==bytes,"Incompatible shared tensor size"); return; }
        void *p=nullptr;
        checkCuda(cudaMalloc(&p,size),"Allocate CUDA tensor");
        gpu.reset(p);
        checkCuda(cudaMallocHost(&p,size),"Allocate pinned host tensor");
        host.reset(p);
        bytes=size;
    }
    float *data() const {return static_cast<float *>(host.get());}
    void upload(cudaStream_t s) {
        checkCuda(cudaMemcpyAsync(gpu.get(),host.get(),bytes,cudaMemcpyHostToDevice,s),"Upload input tensor");
    }
    void download(cudaStream_t s) {
        checkCuda(cudaMemcpyAsync(host.get(),gpu.get(),bytes,cudaMemcpyDeviceToHost,s),"Read output tensor");
    }
};

struct Plan {
    std::unique_ptr<nvinfer1::ICudaEngine> engine;
    std::unique_ptr<nvinfer1::IExecutionContext> context;
    void load(nvinfer1::IRuntime &runtime,const QDir &root,const Fusion640::Engine &asset,int count) {
        QFile file(root.filePath(QLatin1String(asset.file)));
        require(file.open(QIODevice::ReadOnly) && file.size()>0 && file.size()<=512*1024*1024,
                "Cannot read the selected engine");
        const auto plan=file.readAll();
        require(QCryptographicHash::hash(plan,QCryptographicHash::Sha256).toHex()==asset.plan,
                "TensorRT engine fingerprint mismatch");
        engine.reset(runtime.deserializeCudaEngine(plan.constData(),size_t(plan.size())));
        require(engine && engine->getNbIOTensors()==count,"Invalid TensorRT plan or I/O count");
        context.reset(engine->createExecutionContext());
        require(bool(context),"Cannot create TensorRT execution context");
    }
    void bind(const char *name,Buffer &buffer,std::array<int,4> shape,bool output=false,bool bytes=false) {
        const auto dims=engine->getTensorShape(name);
        require(dims.nbDims==4 && std::equal(shape.begin(),shape.end(),dims.d)
            && engine->getTensorIOMode(name)==(output?nvinfer1::TensorIOMode::kOUTPUT:nvinfer1::TensorIOMode::kINPUT)
            && engine->getTensorDataType(name)==(bytes?nvinfer1::DataType::kUINT8:nvinfer1::DataType::kFLOAT)
            && engine->getTensorFormat(name)==nvinfer1::TensorFormat::kLINEAR
            && engine->getTensorLocation(name)==nvinfer1::TensorLocation::kDEVICE,
            "TensorRT tensor layout mismatch");
        buffer.allocate(size_t(shape[0])*shape[1]*shape[2]*shape[3]*(bytes?1:sizeof(float)));
        require(context->setTensorAddress(name,buffer.gpu.get()),"Cannot bind TensorRT tensor");
    }
    void enqueue(cudaStream_t s) {
        require(context->enqueueV3(s),"TensorRT inference failed");
    }
};

class DepthEngine final {
    Logger logger;
    std::unique_ptr<nvinfer1::IRuntime> runtime;
    std::unique_ptr<std::remove_pointer_t<cudaStream_t>,decltype(&cudaStreamDestroy)> stream{nullptr,cudaStreamDestroy};
    Buffer rgb,geo,residual,wide,wideDepth,mono,local,large,corrected,relative;
    Plan fusion,prior,head;
    Fusion640::Geometry geometry;
    std::vector<float> metres=std::vector<float>(Pixels);
    std::vector<float> nearSupport;
public:
    DepthEngine(const QString &folder,const Fusion640::Profile &profile)
    {
        require(getInferLibVersion() == NV_TENSORRT_VERSION, "TensorRT runtime version mismatch");
        int count=0, selected=-1;
        checkCuda(cudaGetDeviceCount(&count), "Enumerate CUDA devices");
        for (int i=0;i<count;++i) {
            cudaDeviceProp props{};
            checkCuda(cudaGetDeviceProperties(&props,i), "Check NVIDIA device");
            if (std::strcmp(props.name,Fusion640::Gpu)==0 && props.major==8 && props.minor==6) {
                selected=i;
                break;
            }
        }
        require(selected>=0, "Fusion640 requires an NVIDIA GeForce RTX 3080 Ti");
        checkCuda(cudaSetDevice(selected), "Select NVIDIA device");
        require(initLibNvInferPlugins(&logger, ""), "TensorRT plugin initialization failed");
        runtime.reset(nvinfer1::createInferRuntime(logger));
        require(bool(runtime), "Cannot create the TensorRT runtime");
        cudaStream_t active=nullptr;
        checkCuda(cudaStreamCreateWithFlags(&active,cudaStreamNonBlocking),"Create CUDA stream");
        stream.reset(active);
        const QDir root(folder);
        if (profile.depthor()) {
            require(!profile.python(),"Invalid native DEPTHOR profile");
            head.load(*runtime,root,*profile.engine,profile.edge?4:3);
            head.bind(PixelTensor,rgb,{1,3,Height,Width});
            head.bind("sparse",geo,{1,1,Height,Width});
            head.bind("z",corrected,{1,1,Height,Width},true);
            if (profile.edge) head.bind("relative_inv",relative,{1,1,Height,Width},true);
        } else if (!profile.prior || profile.large) {
            fusion.load(*runtime,root,profile.large?*profile.large:*profile.engine,3);
            fusion.bind(PixelTensor,rgb,{1,3,Height,Width});
            fusion.bind(GeometryTensor,geo,{1,16,Height/4,Width/4});
            fusion.bind(DepthTensor,residual,{1,4,Height/2,Width/2},true);
        }
        if (profile.prior) {
            prior.load(*runtime,root,*profile.prior,2);
            prior.bind("rgb",wide,{1,3,Fusion640::PriorHeight,Fusion640::PriorWidth},false,true);
            prior.bind("depth",wideDepth,{1,1,480,640},true);
            head.load(*runtime,root,*profile.engine,profile.large?6:5);
            head.bind(PixelTensor,rgb,{1,3,Height,Width});
            head.bind("mono",mono,{1,1,Height,Width});
            head.bind(GeometryTensor,geo,{1,16,Height/4,Width/4});
            head.bind("local",local,{1,12,Height/4,Width/4});
            if (profile.large) head.bind("large",large,{1,1,Height,Width});
            head.bind("z",corrected,{1,1,Height,Width},true);
        }
        checkCuda(cudaStreamSynchronize(active),"Initialize CUDA bindings");
        QByteArray probe(profile.inputBytes(),Qt::Uninitialized);
        for (int i=0;i<probe.size();++i) probe[i]=char((i/7+i/Width)&255);
        QJsonObject startup;
        infer(probe,{{239.5f,319.5f,.5f,0}},0,profile,startup);
    }

    // Project() already transformed the sensor rays and selected nearest Z.
    // Keep the same rounded pixel and the same optional 180-degree input flip as PyTorch.
    int inferDepthor(const std::vector<Fusion640::Anchor> &points,int rotation,
                     const Fusion640::Profile &profile,DepthorEdge::Evidence &evidence,int &protectedPixels) {
        if (points.empty()) {
            std::fill(metres.begin(),metres.end(),0.f);
            return 0;
        }
        std::array<bool,256> seen{};
        float *sparse=geo.data();
        std::fill_n(sparse,Pixels,0.f);
        for (const auto &a:points) {
            require(a.index<seen.size() && !seen[a.index] && a.u>=0 && a.u<Width-.5f
                && a.v>=0 && a.v<Height-.5f && a.z>.015f && a.z<=4.f,"Invalid DEPTHOR anchor");
            seen[a.index]=true;
            const int idx=int(a.v+.5f)*Width+int(a.u+.5f);
            float &z=sparse[rotation?Pixels-1-idx:idx];
            require(z==0.f,"Duplicate DEPTHOR pixel");
            z=a.z;
        }
        const auto s=stream.get();
        rgb.upload(s);
        geo.upload(s);
        head.enqueue(s);
        corrected.download(s);
        if (profile.edge) relative.download(s);
        checkCuda(cudaStreamSynchronize(s),"Read DEPTHOR Z");
        auto *z=corrected.data();
        if (rotation) std::reverse(z,z+Pixels);
        if (profile.edge) {
            auto *q=relative.data();
            if (rotation) std::reverse(q,q+Pixels);
            // Both outputs have returned to camera coordinates. The output buffer
            // is unused until range masking, so it can hold the pre-correction Z.
            if (profile.nearTuned()) std::copy_n(z,Pixels,metres.data());
            evidence=DepthorEdge::refine(z,q,points);
            if (profile.nearTuned() && evidence.applied)
                protectedPixels=DepthorNear::protect(metres.data(),z,points,nearSupport);
        }
        int valid=0;
        for (int i=0;i<Pixels;++i) {
            require(std::isfinite(z[i]),"Nonfinite DEPTHOR output");
            const bool ok=z[i]>=.05f && z[i]<=profile.limit;
            metres[i]=ok?z[i]:0.f;
            valid+=ok;
        }
        return valid;
    }

    QByteArray infer(const QByteArray &planar,const std::vector<Fusion640::Anchor> &points,int rotation,
                     const Fusion640::Profile &profile,QJsonObject &metadata)
    {
        require(planar.size()==profile.inputBytes() && (rotation==0 || rotation==180),"Invalid RGB input");
        const auto s=stream.get();
        const auto *source=reinterpret_cast<const unsigned char *>(planar.constData());
        if (profile.prior && !points.empty()) {
            const auto n=Fusion640::PriorPixels;
            auto *dest=static_cast<unsigned char *>(wide.host.get());
            if (!rotation) std::memcpy(dest,source+RgbBytes,3*n);
            else for (int c=0;c<3;++c) {
                const auto *plane=source+RgbBytes+c*n;
                std::reverse_copy(plane,plane+n,dest+c*n);
            }
            wide.upload(s);
            prior.enqueue(s);
            wideDepth.download(s);
        }
        for (int c=0;c<3;++c) {
            const auto *plane=source+c*Pixels;
            float *dest=rgb.data()+c*Pixels;
            if (profile.depthor()) {
                // PyTorch CUDA normalizes by multiplying the rounded FP32 reciprocal.
                // Dividing each channel separately differs by 1 ULP for 126 byte values.
                constexpr float scale=1.f/255.f;
                for (int i=0;i<Pixels;++i) dest[i]=float(plane[rotation?Pixels-1-i:i])*scale;
            } else {
                for (int i=0;i<Pixels;++i) dest[i]=float(plane[rotation?Pixels-1-i:i])/255.f;
            }
        }
        if (profile.depthor()) {
            DepthorEdge::Evidence evidence;
            int protectedPixels=0;
            const int valid=inferDepthor(points,rotation,profile,evidence,protectedPixels);
            QJsonObject details{{"fusion_mode",profile.method()},{"dtof_corrected",!points.empty()},
                {"native_points",int(points.size())},{"valid_pixels",valid},{"invalid_value_m",0.}};
            if (profile.edge) {
                details["relative_guidance"]="depthor_edge_v1";
                details["relative_applied"]=evidence.applied;
                details["coherent_zones"]=evidence.anchors;
                details["affine_inliers"]=evidence.inliers;
                if (profile.nearTuned()) {
                    details["near_protection"]="depthor_near_v1";
                    details["protected_pixels"]=protectedPixels;
                }
            }
            metadata["assist_fusion"]=details;
            return QByteArray(reinterpret_cast<const char *>(metres.data()),DepthBytes);
        }
        const int supported=geometry.prepare(points,rotation,profile);
        require(supported>=0,"Invalid Fusion640 anchor data");
        geometry.tensor(geo.data());
        rgb.upload(s); geo.upload(s);
        int valid=0;
        QJsonObject details{{"fusion_mode",profile.method()},{"dtof_corrected",!points.empty()},
            {"native_points",int(points.size())},{"radius_px",profile.radius()},
            {"supported_pixels",supported*16},{"invalid_value_m",0.}};
        if (profile.prior) {
            // assist_precision describes the local correction graph. The source
            // prior ONNX contains half weights and both half and float casts.
            details["prior_source_precision"]="fp16_fp32";
            details["head_precision"]="fp32";
            checkCuda(cudaStreamSynchronize(s),"Read UniDepth prior");
        }
        if (!profile.prior || (profile.large && !points.empty())) {
            fusion.enqueue(s);
            residual.download(s);
        }
        if (!profile.prior) {
            checkCuda(cudaStreamSynchronize(s),"Read signed residual");
            valid=geometry.reconstruct(residual.data(),rotation,float(profile.limit),metres.data());
            require(valid>=0,"Nonfinite Fusion640 residual");
        } else if (points.empty()) {
            std::fill(metres.begin(),metres.end(),0.f);
            details["scale_status"]="no_anchors";
        } else {
            const auto fit=Fusion640::UniLocal::prepare(wideDepth.data(),points,rotation,geometry,mono.data(),local.data());
            details["scale"]=fit.scale;
            details["scale_status"]=fit.reason;
            details["scale_inliers"]=fit.count;
            if (profile.large) {
                checkCuda(cudaStreamSynchronize(s),"Read Large signed residual");
                // All branches are still in model orientation. Undo rotation only after the last head.
                const int n=geometry.reconstruct(residual.data(),0,float(profile.limit),large.data());
                require(n>=0,"Nonfinite Large residual");
                details["large_valid_pixels"]=n;
                large.upload(s);
            }
            mono.upload(s); local.upload(s);
            head.enqueue(s);
            corrected.download(s);
            checkCuda(cudaStreamSynchronize(s),"Read UniDepth corrected Z");
            for (int i=0;i<Pixels;++i) {
                const float z=corrected.data()[i];
                require(std::isfinite(z),"Nonfinite corrected depth");
                const bool ok=z>=.05f && z<=profile.limit;
                metres[rotation?Pixels-1-i:i]=ok?z:0.f;
                valid+=ok;
            }
        }
        details["valid_pixels"]=valid;
        metadata["assist_fusion"]=details;
        return QByteArray(reinterpret_cast<const char *>(metres.data()),DepthBytes);
    }
};

bool send(const QJsonObject &header, const QByteArray &bytes = {})
{
    const auto json = QJsonDocument(header).toJson(QJsonDocument::Compact);
    std::array<quint32, 3> prefix = {qToLittleEndian(quint32(json.size())),
                                    qToLittleEndian(quint32(bytes.size())), 0};
    return std::fwrite(prefix.data(), 1, sizeof(prefix), stdout) == sizeof(prefix)
        && std::fwrite(json.constData(), 1, size_t(json.size()), stdout) == size_t(json.size())
        && (bytes.isEmpty() || std::fwrite(bytes.constData(), 1, size_t(bytes.size()), stdout) == size_t(bytes.size()))
        && std::fflush(stdout) == 0;
}

bool read(QJsonObject &request, QByteArray &pixels, std::vector<Fusion640::Anchor> &points, int countLimit)
{
    std::array<quint32, 3> prefix{};
    const auto count = std::fread(prefix.data(), 1, sizeof(prefix), stdin);
    if (count == 0 && std::feof(stdin))
        return false;
    require(count == sizeof(prefix), "Incomplete Fusion640 request prefix");
    const auto size = qFromLittleEndian(prefix[0]);
    const auto nbytes=qFromLittleEndian(prefix[2]);
    require(nbytes<=countLimit*sizeof(Fusion640::Anchor) && nbytes%sizeof(Fusion640::Anchor)==0,
            "Invalid Fusion640 native packet");
    points.resize(nbytes/sizeof(Fusion640::Anchor));
    require(size > 0 && size <= 65536 && qFromLittleEndian(prefix[1]) == pixels.size(), "Invalid Fusion640 request sizes");
    QByteArray json(int(size), Qt::Uninitialized);
    require(std::fread(json.data(), 1, size, stdin) == size
            && std::fread(pixels.data(), 1, size_t(pixels.size()), stdin) == size_t(pixels.size())
            && (!nbytes || std::fread(points.data(),1,nbytes,stdin)==nbytes),
            "Incomplete Fusion640 request");
    const auto document = QJsonDocument::fromJson(json);
    require(document.isObject(), "Invalid Fusion640 request JSON");
    request = document.object();
    return true;
}

int run(const QString &root, const QString &token, const QString &model,
        const Fusion640::Profile &profile)
{
    try {
        DepthEngine engine(root,profile);
        const auto identity=profile.identity();
        QJsonObject ready = identity;
        ready["protocol"] = 1;
        ready["type"] = "ready";
        ready["token"] = token;
        ready["model_loading"] = QJsonObject{{"provider", "TensorRT"},
            {"device", Fusion640::Backend}, {"tensorrt_version", "10.16.1.11"}};
        if (!send(ready))
            return 3;

        QJsonObject request;
        QByteArray pixels(profile.inputBytes(), Qt::Uninitialized);
        std::vector<Fusion640::Anchor> points;
        while (read(request,pixels,points,profile.columns()*profile.rows())) {
            auto metadata = request["metadata"].toObject();
            const int rotation = metadata["assist_input_rotation_degrees"].toInt(-1);
            require(request["protocol"] == 1 && request["type"] == "infer" && request["token"] == token
                && request["host_model"] == model
                && request["request"].toInteger() > 0 && request["epoch"].toInteger() > 0
                && metadata["rgb_width"] == Width && metadata["rgb_height"] == Height
                && profile.matchesSource(metadata) && metadata["fusion_points"]==int(points.size())
                && metadata["tof_sequence"].toInteger()>0 && metadata["frame_id"].toInteger()>0
                && metadata["generation"]==request["epoch"], "Fusion640 request identity mismatch");
            QElapsedTimer elapsed;
            elapsed.start();
            const auto depth = engine.infer(pixels,points,rotation,profile,metadata);
            metadata["assist_inference_ms"] = elapsed.nsecsElapsed() / 1e6;
            for (auto item = identity.begin(); item != identity.end(); ++item)
                metadata["assist_" + item.key()] = item.value();
            metadata["assist_backend"] = Fusion640::Backend;
            metadata["assist_execution_device"] = Fusion640::Backend;
            metadata["assist_output_grid"] = Fusion640::Grid;
            metadata["assist_output_restored_to_calibrated_grid"] = true;
            metadata["assist_input_orientation_checked"] = true;
            metadata["depth_K"] = Fusion640::intrinsics(Fusion640::window(metadata));
            metadata["width"] = Width;
            metadata["height"] = Height;
            metadata["depth_stride"] = Width * int(sizeof(float));
            metadata["depth_unit"] = "camera-Z_m_float32";
            metadata["depth_location"] = "host";
            metadata["depth_method"]=(profile.prior||profile.depthor())?profile.method():"rgb_sdk_tof_fusion640";
            metadata["depth_source"]=profile.depthor()?"depthor":profile.prior?"uni16":"fusion640";
            metadata["valid_z_m"]=QJsonArray{.05,profile.limit};
            metadata["fusion_gpu"]=Fusion640::Gpu;
            metadata["fusion_size"]=profile.engine->name;
            metadata["assist_output_policy"]=(profile.prior||profile.depthor())?"dense_with_frame_anchors":"valid_local_measurement_support";
            if (!send({{"protocol", 1}, {"type", "result"}, {"token", token},
                       {"request", request["request"]}, {"epoch", request["epoch"]}, {"metadata", metadata}}, depth))
                return 3;
        }
        return 0;
    } catch (const std::exception &error) {
        send({{"protocol", 1}, {"type", "fatal"}, {"token", token}, {"error", QString::fromUtf8(error.what())}});
        return 2;
    }
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 5 || args[1] != "--rv-assist-worker" || args[3].isEmpty())
        return 3;
    const auto *asset = Fusion640::find(args[4]);
    if (!asset || asset->python())
        return 3;
    if (_setmode(_fileno(stdin), _O_BINARY) == -1 || _setmode(_fileno(stdout), _O_BINARY) == -1)
        return 3;
    return run(args[2], args[3], args[4], *asset);
}
