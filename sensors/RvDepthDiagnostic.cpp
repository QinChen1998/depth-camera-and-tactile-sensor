#include "RvDepthDiagnostic.h"
#include "RvInferenceRuntime.h"
#include "RvCameraView.h"
#include "DepthColorScale.h"
#include <QtCore/QCryptographicHash>
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>
#include <QtGui/QPainter>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <thread>

namespace RvDepthDiagnostic {
namespace {
constexpr char ArchivedGRevision[] = "global_scale_fresh_rgb_portrait_v1";

bool archivedG(const QJsonObject &metadata)
{
    return metadata["assist_experiment"] == "G"
        && metadata["assist_fusion_revision"] == QLatin1String(ArchivedGRevision);
}

bool matchingNativeIdentity(const QJsonObject &metadata,const RvTofFrame &native)
{
    if (metadata["dtof_present"] != true || !RvAssistFusion::NativeProjectionSettings(metadata).valid)
        return false;
    for (const auto *key : {"frame_id", "generation", "source_generation", "boot_id", "tof_sequence",
                           "tof_timestamp_ns", "tof_reused", "pairing_policy", "rectify_map_sha256",
                           "dtof_fov_correction", "tof_fov_correction", "pair_delta_ms", "tof_warning_flags",
                           "pair_clock_uncertainty_ms", "rgb_timestamp_ns", "source_protocol",
                           RvAssistFusion::NativeProjectionField, RvAssistFusion::ProjectionOffsetField}) {
        if (metadata.value(key) != native.metadata.value(key))
            return false;
    }
    return true;
}

std::vector<float> decode(const QByteArray &bytes){
    std::vector<float> out(bytes.size()/4);
    for(int i=0;i<int(out.size());++i){const auto bits=qFromLittleEndian<quint32>(bytes.constData()+4*i);std::memcpy(&out[i],&bits,4);}return out;
}
QByteArray floats(const std::vector<float> &values){
    QByteArray out(int(values.size())*4,0);for(int i=0;i<int(values.size());++i){quint32 bits;std::memcpy(&bits,&values[i],4);qToLittleEndian(bits,out.data()+4*i);}return out;
}
QByteArray digest(const QByteArray &data){return QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex();}
double sample(const std::vector<float> &z,double u,double v,const QSize &size){
    const int width=size.width(),height=size.height();
    if(z.size()!=Pixels||u<0||u>width-1||v<0||v>height-1)return 0;
    const int x=int(u),y=int(v);double value=0;
    for(int dy=0;dy<2;++dy)for(int dx=0;dx<2;++dx){const double w=(dx?u-x:1-u+x)*(dy?v-y:1-v+y);
        const float a=z[std::min(y+dy,height-1)*width+std::min(x+dx,width-1)];if(w>0&&a<=0)return 0;value+=w*a;}return value;
}
QImage paint(const std::vector<float> &z,const QSize &size,double lo,double hi,bool black){
    QImage image(size,QImage::Format_RGB32);for(int y=0;y<size.height();++y){auto *p=reinterpret_cast<QRgb*>(image.scanLine(y));
        for(int x=0;x<size.width();++x)p[x]=DepthColorScale::color(z[y*size.width()+x],lo,hi,true,black);}return image;
}
const RvCameraView::Profile &frameProfile(const QJsonObject &metadata) {
    if(const auto *runtime=RvCameraView::recordedDepthPro2Runtime(metadata["assist_host_model"].toString()))
        return runtime->view;
    return RvCameraView::isPortrait(metadata)?RvCameraView::Portrait:RvCameraView::Rgb672VgaFp16;
}
bool frameGridValid(const QJsonObject &metadata) {
    const auto model=metadata["assist_host_model"].toString();
    if(model==QLatin1String(RvCameraView::LegacyNative16Model))
        return !metadata.contains("assist_output_grid")&&metadata["width"]==640&&metadata["height"]==480;
    return RvCameraView::isHostDepth(model)&&RvCameraView::validOutputGrid(metadata);
}
bool validModelMetadata(const QJsonObject &metadata) {
    const auto model=metadata["assist_host_model"].toString();
    const auto *runtime=RvCameraView::recordedDepthPro2Runtime(model);
    if(!runtime)return RvInferenceRuntime::validGraphMetadata(metadata);
    if(metadata["assist_backend"]!=QLatin1String(RvCameraView::DepthPro2Backend)
        ||metadata["assist_execution_device"]!=QLatin1String(RvCameraView::DepthPro2Backend))return false;
    const auto identity=RvCameraView::depthPro2Identity(model,*runtime);
    for(auto it=identity.begin();it!=identity.end();++it)
        if(metadata["assist_"+it.key()]!=it.value())return false;
    return true;
}
bool write(const QString &path,const QByteArray &bytes){QSaveFile f(path);return f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size()&&f.commit();}
bool png(const QString &path,const QImage &image){QSaveFile f(path);return f.open(QIODevice::WriteOnly)&&image.save(&f,"PNG")&&f.commit();}
}
QByteArray encode(const std::vector<float> &mono,const RvAssistFusion::Result &result,int nativeCount){
    if((mono.size()!=Pixels&&mono.size()!=640*480)||(nativeCount!=ReasonBytes&&nativeCount!=256))return {};
    const int depthBytes=int(mono.size())*4;
    QByteArray out(depthBytes+2*ReasonBytes,Qt::Uninitialized);auto *data=out.data();
    qToLittleEndian<quint32>(mono.data(),qsizetype(mono.size()),data);
    const auto reasons=[&](const QByteArray &source,int offset){
        std::memset(data+offset,RvAssistFusion::NoMeasurement,ReasonBytes);
        if(source.size()==ReasonBytes||source.size()==nativeCount)std::memcpy(data+offset,source.constData(),nativeCount);
    };
    reasons(result.globalReasons,depthBytes);reasons(result.localReasons,depthBytes+ReasonBytes);return out;
}
bool validPayload(const QByteArray &p,int depthBytes,bool allowMissing){
    if((depthBytes!=DepthBytes&&depthBytes!=640*480*4)||p.size()!=depthBytes+2*ReasonBytes)return false;
    const auto *data=p.constData();
    for(int i=0;i<depthBytes/4;++i){const auto bits=qFromLittleEndian<quint32>(data+4*i);float z;std::memcpy(&z,&bits,4);
        if(!std::isfinite(z)||z<0||(!allowMissing&&z==0))return false;}
    for(int i=depthBytes;i<p.size();++i)if(quint8(data[i])>RvAssistFusion::AlreadySupported)return false;
    return true;
}
QByteArray monocularDepth(const QByteArray &payload,const QJsonObject &metadata){
    if(RvCameraView::isBenefit(metadata["assist_host_model"].toString()))
        return RvCameraView::validOutputGrid(metadata) && metadata["assist_diagnostic_payload"]=="benefit_mono_z"
            && payload.size()==RvCameraView::BenefitCamera.depthBytes() ? payload : QByteArray{};
    if(!RvCameraView::validOutputGrid(metadata)
        ||metadata["assist_diagnostic_payload"]!="mono_reasons_v1"
        ||payload.size()!=PayloadBytes)return {};
    return payload.first(DepthBytes);
}
bool matchesPairedNative(const QJsonObject &metadata,const RvTofFrame &native)
{
    return matchingNativeIdentity(metadata,native) && native.isValidForHostFusion();
}

bool Snapshot::valid()const{
    const auto &m=output.metadata;
    const auto &profile=frameProfile(m);
    const bool depthPro2=RvCameraView::isDepthPro2(m["assist_host_model"].toString());
    if(!frameGridValid(m)||!validPayload(payload,DepthBytes,depthPro2)||output.metresFloat32LE.size()!=DepthBytes
       ||output.cameraImage.size()!=profile.outputSize()||m["depth_unit"]!="camera-Z_m_float32")return false;
    if(profile.provisional&&(m["assist_provisional_model"]!=true||m["assist_candidate_parity_mean_limit"]!=profile.parityMeanLimit))return false;
    if(m["rectify_map_sha256"]!=QLatin1String(profile.mapSha)||!validModelMetadata(m)
       ||m["depth_K"].toArray()!=RvCameraView::intrinsics(profile)
       ||m["assist_output_restored_to_calibrated_grid"]!=true
       ||(m["assist_input_rotation_degrees"]!=0&&m["assist_input_rotation_degrees"]!=180))return false;
    for(float z:decode(output.metresFloat32LE))if(!std::isfinite(z)||z<0)return false;
    const bool legacy=m["assist_host_model"]==QLatin1String(RvCameraView::LegacyNative16Model);
    if(m["assist_diagnostic_native_count"]!=(legacy?256:ReasonBytes))return false;
    if(legacy){
        for(int i=256;i<ReasonBytes;++i)if(payload[DepthBytes+i]!=0||payload[DepthBytes+ReasonBytes+i]!=0)return false;
    }
    if(native.samples.isEmpty())return m["dtof_present"]==false&&!m.contains(RvAssistFusion::NativeProjectionField)
        &&RvAssistFusion::NativeProjectionSettings(m).valid;
    if(native.columns()!=(legacy?16:48)||native.rows()!=(legacy?16:32))return false;
    if(matchesPairedNative(m,native))return true;
    // The retired G revision accepted these informational flags. Only a saved
    // diagnostic may use that contract, and its original flags stay intact.
    const auto warning=native.metadata["tof_warning_flags"];
    if(!archivedG(m)||(warning!=8&&warning!=16)||!matchingNativeIdentity(m,native))return false;
    auto archived=native;
    archived.metadata["tof_warning_flags"]=0;
    return archived.isValidForHostFusion();
}
bool Snapshot::save(const QString &parent,QString *result)const{
    const auto fail=[&](const QString &s){if(result)*result=s;return false;};
    if(!valid())return fail("No complete, matching host depth diagnostic snapshot");
    if(!QDir().mkpath(parent))return fail("Cannot create diagnostic directory");
    QTemporaryDir stage(QDir(parent).filePath(".host-depth-diagnostic-XXXXXX"));if(!stage.isValid())return fail("Cannot stage diagnostic snapshot");
    const auto &m=output.metadata;const auto fit=m["assist_fusion"].toObject();
    auto mono=decode(payload.left(DepthBytes)),final=decode(output.metresFloat32LE),base=mono;
    const double scale=fit["scale"].toDouble(1);for(auto &z:base)z=float(z*scale);
    const auto &view=frameProfile(m);
    const auto size=view.outputSize();
    const int fov=(m.contains("dtof_fov_correction")?m["dtof_fov_correction"]:m["tof_fov_correction"]).toInt(m["assist_tof_fov_correction"].toInt(-1));
    const auto &cal=RvAssistFusion::calibrationForNativeGrid(fov,native.columns(),native.rows());if(!native.samples.isEmpty()&&!cal.valid)return fail("Unknown diagnostic FOV");
    const double lo=m["display_minimum_m"].toDouble(0),hi=m["display_maximum_m"].toDouble(3);const bool black=m["display_out_of_range_black"].toBool();
    auto rgb=output.cameraImage.convertToFormat(QImage::Format_RGB32);QPainter painter(&rgb);painter.setRenderHint(QPainter::Antialiasing);
    QByteArray csv="native_id,row,column,valid,snr,radial_m,u,v,tof_camera_z_m,mono_z_m,global_z_m,final_z_m,final_minus_tof_m,global_reason,local_reason\n";
    const RvAssistFusion::NativeProjectionSettings projection(native.metadata);
    for(int n=0;n<native.sampleCount();++n){
        const char g=payload[DepthBytes+n],l=payload[DepthBytes+ReasonBytes+n];
        const double radius=native.distanceMm(n)/1000.;
        const auto point=RvAssistFusion::projectNativePoint(radius,n,cal,view,projection);
        const double u=point.pixel.x(),v=point.pixel.y(),z=point.cameraZ;
        const double f=sample(final,u,v,size);
        QStringList row{QString::number(n),QString::number(n/native.columns()),QString::number(n%native.columns()),QString::number(native.valid(n)),QString::number(native.snr(n)),
            QString::number(radius,'g',12),QString::number(u,'g',12),QString::number(v,'g',12),QString::number(z,'g',12),
            QString::number(sample(mono,u,v,size),'g',12),QString::number(sample(base,u,v,size),'g',12),QString::number(f,'g',12),
            f>0?QString::number(f-z,'g',12):QString(),RvAssistFusion::pointReasonName(g),RvAssistFusion::pointReasonName(l)};
        csv+=row.join(',').toUtf8()+'\n';
        if(native.valid(n)&&u>=0&&u<size.width()&&v>=0&&v<size.height()){
            QColor color=l==RvAssistFusion::Adopted?QColor("#ff62ed"):g==RvAssistFusion::Adopted?QColor("#ffe344"):
                l==RvAssistFusion::Boundary?QColor("#ff8800"):(g==RvAssistFusion::GlobalOutlier||l==RvAssistFusion::LocalConflict)?QColor("#ff3333"):QColor("#bbbbbb");
            painter.setBrush(color);painter.setPen(QPen(Qt::black,.6));painter.drawEllipse(QPointF(u+.5,v+.5),1.8,1.8);
        }
    }
    painter.end();
    const auto inference=m["assist_input_rotation_degrees"]==180?output.cameraImage.transformed(QTransform().rotate(180)):output.cameraImage;
    const bool depthPro2=RvCameraView::isDepthPro2(m["assist_host_model"].toString());
    QJsonObject manifest{{"schema",2},{"kind",depthPro2?"depthpro2_diagnostic":"unidepth_diagnostic"},{"captured_utc",output.capturedUtc.toString(Qt::ISODateWithMs)},
        {"saved_utc",QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},{"metadata",m},{"native_metadata",native.metadata},
        {"reference","same paired RGB and ToF; adopted agreement is not independent ground truth"},
        {"comparison_scale","Recorded applied global scale"},
        {"depth_encoding",QStringLiteral("%1x%2 row-major float32 little-endian camera-Z metres").arg(size.width()).arg(size.height())},
        {"tof_encoding",QString::number(native.sampleCount())+" native IDs; each: range_uq2 uint16 LE (0.25 mm), SNR uint8, valid uint8; no rotation or resampling"},
        {"reasons_encoding","uint8 global[1536] followed by local[1536]; names are in points.csv"},
        {"coordinates","Metric arrays and paired RGB use the same calibrated grid. The oriented RGB crop follows model input orientation."},
        {"image_legend","paired_points.png: magenta local, yellow global, orange boundary rejected, red global ratio/local conflict, grey other rejected; native pixel centers, no snapping"}};
    manifest["reason_active_native_ids"]=m["assist_diagnostic_native_count"];
    QJsonObject hashes;const auto data=[&](const char *name,const QByteArray &b){hashes[name]=QString::fromLatin1(digest(b));return write(stage.filePath(name),b);};
    if(!data("mono.f32",payload.left(DepthBytes))||!data("global.f32",floats(base))||!data("depth.f32",output.metresFloat32LE)
       ||!data("tof.bin",native.samples)||!data("reasons.bin",payload.mid(DepthBytes))||!data("points.csv",csv)
       ||!png(stage.filePath("paired_rgb.png"),output.cameraImage)||!png(stage.filePath("paired_points.png"),rgb)||!png(stage.filePath("inference_rgb.png"),inference)
       ||!png(stage.filePath("mono.png"),paint(mono,size,lo,hi,black))||!png(stage.filePath("global.png"),paint(base,size,lo,hi,black))
       ||!png(stage.filePath("depth.png"),paint(final,size,lo,hi,black))||(!viewport.isNull()&&!png(stage.filePath("viewport.png"),viewport)))return fail("Cannot write diagnostic files");
    for(const auto *name:{"paired_rgb.png","paired_points.png","inference_rgb.png","mono.png","global.png","depth.png","viewport.png"}){
        QFile f(stage.filePath(name));if(f.open(QIODevice::ReadOnly))hashes[name]=QString::fromLatin1(digest(f.readAll()));}
    QFile geometry(fov==6?RvCalibration::GeometryResource:fov==2?":/camera/dtof_m48_geometry_f2.bin":":/camera/dtof_m48_geometry.bin");
    if(geometry.open(QIODevice::ReadOnly))manifest["geometry_sha256"]=QString::fromLatin1(digest(geometry.readAll()));
    manifest["files_sha256"]=hashes;
    if(!write(stage.filePath("manifest.json"),QJsonDocument(manifest).toJson()))return fail("Cannot write diagnostic manifest");
    const auto name="host_depth_"+output.capturedUtc.toString("yyyyMMdd_HHmmss_zzz")+'_'+QUuid::createUuid().toString(QUuid::Id128).left(8);
    const auto destination=QDir(parent).filePath(name);
    if(!QDir().rename(stage.path(),destination))return fail("Cannot publish diagnostic snapshot");
    stage.setAutoRemove(false);if(result)*result=destination;return true;
}

struct SequenceRecorder::State {
    struct Frame {
        QByteArray depth, diagnostic;
        QJsonObject metadata;
        QImage input;
        RvTofFrame native;
        qint64 elapsedMs;
    };

    QJsonObject summary() const
    {
        return {{"schema",1},{"kind","h_fusion_sequence"},{"folder",folder},{"frames",frames},
            {"dropped_frames",dropped},{"bytes",double(bytes)},{"complete",complete},{"error",error},
            {"elapsed_ms",double(clock.elapsed())},
            {"packet_encoding","uint32le JSON byte count, JSON UTF-8, then packed RGB888, mono+reasons, native, final f32"},
            {"rgb_coordinates","Calibrated input before model rotation; each packet gives the input size and depth grid"}};
    }

    void run()
    {
        QFile file(QDir(folder).filePath("frames.bin"));
        QString writeError;
        if (!file.open(QIODevice::WriteOnly)) {
            writeError = file.errorString();
        } else {
            for (;;) {
                Frame frame;
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    available.wait(lock,[this] { return stopping || !queue.empty(); });
                    if (queue.empty())
                        break;
                    frame = std::move(queue.front());
                    queue.pop_front();
                }
                const auto rgb = frame.input.convertToFormat(QImage::Format_RGB888);
                const QByteArray input = QByteArray::fromRawData(
                    reinterpret_cast<const char *>(rgb.constBits()),rgb.sizeInBytes());
                const QJsonObject header{{"metadata",frame.metadata},{"native_metadata",frame.native.metadata},
                    {"elapsed_ms",double(frame.elapsedMs)},{"input_width",rgb.width()},{"input_height",rgb.height()},
                    {"input_stride",rgb.bytesPerLine()},{"rgb_bytes",input.size()},{"diagnostic_bytes",frame.diagnostic.size()},
                    {"native_bytes",frame.native.samples.size()},{"depth_bytes",frame.depth.size()}};
                const auto json = QJsonDocument(header).toJson(QJsonDocument::Compact);
                char length[4];
                qToLittleEndian<quint32>(quint32(json.size()),length);
                bool ok = file.write(length,4)==4;
                for (const auto &block : {json,input,frame.diagnostic,frame.native.samples,frame.depth})
                    ok = ok && file.write(block)==block.size();
                if (!ok) {
                    writeError = file.errorString();
                    break;
                }
                std::lock_guard<std::mutex> lock(mutex);
                ++frames;
                bytes = file.pos();
            }
            if (!file.flush() && writeError.isEmpty())
                writeError = file.errorString();
            file.close();
        }
        std::lock_guard<std::mutex> lock(mutex);
        if (!writeError.isEmpty())
            error = writeError;
        queue.clear();
        complete = true;
        if (!write(QDir(folder).filePath("recording.json"),QJsonDocument(summary()).toJson()))
            error = "Cannot write recording manifest";
    }

    std::mutex mutex;
    std::condition_variable available;
    std::thread writer;
    std::deque<Frame> queue;
    QString folder, error;
    QElapsedTimer clock;
    bool stopping = false, complete = false;
    int frames = 0, dropped = 0;
    qint64 bytes = 0, lastFrame = -1;
    QJsonObject identity;
};

SequenceRecorder::SequenceRecorder() = default;

SequenceRecorder::~SequenceRecorder()
{
    stop();
    if (state && state->writer.joinable())
        state->writer.join();
}

bool SequenceRecorder::start(const QString &parent,QString *error)
{
    if (state) {
        if (error)
            *error = "Recorder already used";
        return false;
    }
    auto recording = std::make_unique<State>();
    recording->folder = QDir(parent).filePath("h_sequence_"+QDateTime::currentDateTimeUtc().toString("yyyyMMdd_HHmmss_zzz")
        +'_'+QUuid::createUuid().toString(QUuid::Id128).left(8));
    recording->clock.start();
    if (!QDir().mkpath(recording->folder)
        || !write(QDir(recording->folder).filePath("recording.json"),QJsonDocument(recording->summary()).toJson())) {
        if (error)
            *error = "Cannot create recording manifest";
        return false;
    }
    try {
        recording->writer = std::thread([writer = recording.get()] { writer->run(); });
    } catch (const std::system_error &) {
        if (error)
            *error = "Cannot start recording writer";
        return false;
    }
    state = std::move(recording);
    return true;
}

void SequenceRecorder::append(const QByteArray &depth,const QJsonObject &metadata,const QImage &input,
                              const RvTofFrame &native,const QByteArray &diagnostic)
{
    if (!state)
        return;
    std::lock_guard<std::mutex> lock(state->mutex);
    if (state->stopping || state->complete)
        return;
    const auto elapsed = state->clock.elapsed();
    if (elapsed >= DurationMs) {
        state->stopping = true;
        state->available.notify_one();
        return;
    }
    const auto frame = metadata["frame_id"].toInteger(-1);
    const auto mode = metadata["assist_experiment"].toString();
    const auto model = metadata["assist_host_model"].toString();
    const bool depthPro2 = RvCameraView::isDepthPro2(model);
    const bool split = metadata[RvAssistFusion::SplitCorrectionField] == true;
    const auto revision = model == QLatin1String(RvCameraView::DepthPro2Model)
        ? RvAssistFusion::DepthPro2PortraitRevision
        : depthPro2 ? RvAssistFusion::vgaRevision(mode) : RvAssistFusion::portraitRevision(mode,split);
    // Let the recorder absorb short disk stalls without blocking inference.
    const auto queueLimit = depthPro2 ? 32u : 8u;
    const bool pairValid = native.samples.isEmpty() ? metadata["dtof_present"] == false && RvAssistFusion::NativeProjectionSettings(metadata).valid
                                                     : matchesPairedNative(metadata,native);
    if (frame <= state->lastFrame || state->queue.size() >= queueLimit || !pairValid
        || !RvTofFrame::isHostFusionExperiment(mode) || !RvCameraView::validOutputGrid(metadata)
        || metadata["assist_fusion_revision"] != QLatin1String(revision)
        || metadata["assist_diagnostic_payload"] != "mono_reasons_v1" || depth.size() != DepthBytes
        || diagnostic.size() != PayloadBytes || input.size() != RvCameraView::profile(model).inputSize()) {
        ++state->dropped;
        return;
    }
    const QJsonObject identity{{"generation",metadata["generation"]},{"boot_id",metadata["boot_id"]},
        {"source_generation",metadata["source_generation"]},{"input_rotation",metadata["assist_input_rotation_degrees"]},
        {"fusion_revision",metadata["assist_fusion_revision"]},{"graph_sha256",metadata["assist_graph_sha256"]}};
    if (!state->identity.isEmpty() && identity != state->identity) {
        state->error = "Capture session changed during recording";
        state->stopping = true;
        state->available.notify_one();
        return;
    }
    state->identity = identity;
    state->lastFrame = frame;
    state->queue.push_back({depth,diagnostic,metadata,input,native,elapsed});
    state->available.notify_one();
}

void SequenceRecorder::stop()
{
    if (!state)
        return;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->stopping = true;
    }
    state->available.notify_one();
}

QJsonObject SequenceRecorder::status() const
{
    if (!state)
        return {};
    std::lock_guard<std::mutex> lock(state->mutex);
    return state->summary();
}

int replay(const QString &folder,const QString &reportPath,const QString &comparisonDirectory){
    QJsonObject report{{"pass",false},{"input",folder},{"hardware_started",false}};
    try{
        const auto require=[](bool ok,const char *s){if(!ok)throw std::runtime_error(s);};
        QFile f(QDir(folder).filePath("manifest.json"));require(f.open(QIODevice::ReadOnly)&&f.size()<262144,"Invalid diagnostic manifest");
        const auto manifest=QJsonDocument::fromJson(f.readAll()).object();
        const auto m=manifest["metadata"].toObject();
        const bool depthPro2=RvCameraView::isDepthPro2(m["assist_host_model"].toString());
        require(depthPro2?(manifest["schema"]==2&&manifest["kind"]=="depthpro2_diagnostic"):
                ((manifest["schema"]==1||manifest["schema"]==2)&&manifest["kind"]=="unidepth_diagnostic"),
                "Unsupported diagnostic schema");
        const auto load=[&](const char *name,int size){QFile file(QDir(folder).filePath(name));require(file.open(QIODevice::ReadOnly)&&file.size()==size,"Invalid diagnostic binary length");
            const auto bytes=file.readAll();require(manifest["files_sha256"].toObject()[name]==QString::fromLatin1(digest(bytes)),"Diagnostic fingerprint mismatch");return bytes;};
        require(frameGridValid(m),"Unknown diagnostic model or grid");
        const auto &profile=frameProfile(m);
        require(m["rectify_map_sha256"]==QLatin1String(profile.mapSha)&&validModelMetadata(m),"Diagnostic model or view mismatch");
        const auto nativeMeta=manifest["native_metadata"].toObject();
        const RvTofFrame tof{load("tof.bin",nativeMeta["dtof_bytes"].toInt()),nativeMeta};
        const auto monoBytes=load("mono.f32",DepthBytes),savedBytes=load("depth.f32",DepthBytes),reasons=load("reasons.bin",2*ReasonBytes);
        const auto mono=decode(monoBytes),saved=decode(savedBytes);
        QFile imageFile(QDir(folder).filePath("paired_rgb.png"));require(imageFile.open(QIODevice::ReadOnly)&&imageFile.size()<4*1024*1024,"Invalid paired RGB file");
        const auto imageBytes=imageFile.readAll();require(manifest["files_sha256"].toObject()["paired_rgb.png"]==QString::fromLatin1(digest(imageBytes)),"Paired RGB fingerprint mismatch");
        const QImage rgb=QImage::fromData(imageBytes);require(rgb.size()==profile.outputSize(),"Invalid paired RGB");
        Snapshot snapshot{{savedBytes,{},rgb,m,QDateTime::currentDateTimeUtc()},tof,monoBytes+reasons,{}};require(snapshot.valid(),"Diagnostic measurement identity mismatch");
        const int fov=(m.contains("dtof_fov_correction")?m["dtof_fov_correction"]:m["tof_fov_correction"]).toInt(m["assist_tof_fov_correction"].toInt(-1));
        const bool paired=!tof.samples.isEmpty();
        const auto &cal=paired?RvAssistFusion::calibrationForNativeGrid(fov,tof.columns(),tof.rows()):RvAssistFusion::calibrationForFov(fov);
        QFile geometry(fov==6?RvCalibration::GeometryResource:fov==2?":/camera/dtof_m48_geometry_f2.bin":":/camera/dtof_m48_geometry.bin");require(geometry.open(QIODevice::ReadOnly)&&manifest["geometry_sha256"]==QString::fromLatin1(digest(geometry.readAll())),"Diagnostic calibration mismatch");
        const auto mode=m["assist_experiment"].toString();
        const bool portrait=RvCameraView::isPortrait(m);
        const bool current=portrait||depthPro2;
        require(m["assist_fusion_revision"]!=QLatin1String(RvAssistFusion::SplitCorrectionRevision),
                "Split G replay requires the preceding RGB and ToF frame sequence");
        const auto revision=depthPro2?(m["assist_host_model"]==QLatin1String(RvCameraView::DepthPro2Model)
            ? RvAssistFusion::DepthPro2PortraitRevision : RvAssistFusion::vgaRevision(mode)):
            (portrait?RvAssistFusion::portraitRevision(mode):"global_scale_latest_native_rgb_v2");
        require((portrait&&archivedG(m))||((current?RvTofFrame::isHostFusionExperiment(mode):mode=="H")
                &&m["assist_fusion_revision"]==QLatin1String(revision)),
                "Unsupported recorded correction revision");
        const auto fit=m["assist_fusion"].toObject();
        if(!paired){
            const auto fusionMode=fit["fusion_mode"];
            require(current&&(fusionMode=="held_scale"||fusionMode=="monocular")&&fit["dtof_corrected"]==false
                &&fit["used_native_indices"].toArray().isEmpty()&&fit["global_used_native_indices"].toArray().isEmpty()
                &&fit["local_used_native_indices"].toArray().isEmpty()&&reasons==QByteArray(2*ReasonBytes,RvAssistFusion::NoMeasurement),
                "RGB-only replay contains current ToF correction points");
        }
        const double recorded=fit["scale"].toDouble(0);
        require(std::isfinite(recorded)&&recorded>0,"Invalid recorded scale");
        RvAssistFusion::Result repaired;
        double measured=0;
        std::vector<float> values;
        const bool reconstruct=current&&(!paired||(portrait&&archivedG(m))||fit.contains("measured_scale"));
        if(reconstruct){
            measured=fit.contains("measured_scale")?fit["measured_scale"].toDouble(0):1.;
            require(std::isfinite(measured)&&measured>0,"Invalid recorded measured scale");
            values=mono;
            for(auto &value:values)value=float(value*measured);
            repaired.diagnostics=fit;
            repaired.globalReasons=reasons.first(ReasonBytes);
            repaired.localReasons=reasons.sliced(ReasonBytes);
        }else{
            repaired=RvAssistFusion::fuseGlobalScale(mono,tof,cal,profile);
            require(repaired.ok(),"Recorded global scale fit rejected");
            measured=repaired.diagnostics["scale"].toDouble(0);
            require(std::isfinite(measured)&&measured>0,"Invalid refitted scale");
            values=decode(repaired.depth);
        }
        for(auto &v:values)v=float(v*(recorded/measured));
        repaired.depth=floats(values);repaired.diagnostics["scale"]=recorded;
        const auto policy=m["assist_output_policy"];
        if(policy==QLatin1String(RvAssistFusion::FieldOfViewPolicy))
            repaired=RvAssistFusion::limitTofFieldOfView(std::move(repaired),cal,profile);
        else if(policy==QLatin1String(RvAssistFusion::SupportPolicy))
            repaired=RvAssistFusion::limitTofSupport(std::move(repaired),tof,cal,profile);
        else require(policy.isUndefined(),"Unknown recorded output policy");
        require(repaired.ok(),"Invalid recorded output geometry");
        if(reconstruct)require(repaired.depth==savedBytes,"Reconstructed G/B depth differs from the snapshot");
        const auto candidate=decode(repaired.depth);double difference=0,maximum=0;
        for(int i=0;i<Pixels;++i){const auto d=std::abs(double(candidate[i])-saved[i]);difference+=d;maximum=std::max(maximum,d);}
        report["replayed_correction"]=mode;report["replayed_fusion_revision"]=m["assist_fusion_revision"];
        report["used_recorded_scale"]=reconstruct;
        report["repaired_fusion"]=repaired.diagnostics;
        report["repaired_agreement"]=RvAssistFusion::agreement(mono,repaired,tof,cal,profile);
        report["repaired_vs_saved_mean_m"]=difference/Pixels;report["repaired_vs_saved_max_m"]=maximum;
        if(!comparisonDirectory.isEmpty()){
            const auto output=QDir::cleanPath(QFileInfo(comparisonDirectory).absoluteFilePath());
            const auto source=QDir::cleanPath(QFileInfo(folder).canonicalFilePath());
            require(output.compare(source,Qt::CaseInsensitive)!=0&&!output.startsWith(source+"/",Qt::CaseInsensitive)
                    &&!QFileInfo::exists(output),"Comparison directory must be new and outside the original snapshot");
            require(QDir().mkpath(output),"Cannot create comparison directory");const QDir dir(output);
            const double lo=m["display_minimum_m"].toDouble(0),hi=m["display_maximum_m"].toDouble(3);
            const bool black=m["display_out_of_range_black"].toBool();
            require(write(dir.filePath("current_depth.f32"),repaired.depth)
                    &&write(dir.filePath("current_reasons.bin"),repaired.globalReasons+repaired.localReasons)
                    &&png(dir.filePath("current_depth.png"),paint(candidate,profile.outputSize(),lo,hi,black)),"Cannot export comparison depth");
            report["comparison_directory"]=output;
        }
        report["pass"]=true;
    }catch(const std::exception &e){report["error"]=QString::fromUtf8(e.what());}
    return write(reportPath,QJsonDocument(report).toJson())?(report["pass"].toBool()?0:2):3;
}
}
