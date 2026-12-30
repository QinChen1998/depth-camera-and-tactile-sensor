// Developer validation only. Live mode uses the isolated, pre-registered
// profile supplied by CameraValidation, never discovery or enrollment.
#include "../AppEdition.h"
#include "../sensors/DepthMapWidget.h"
#include "../sensors/DepthorClip.h"
#include "../sensors/DepthSdkClient.h"
#include "../sensors/Fusion640Geometry.h"
#include "../sensors/RvAssistDepth.h"
#include "../sensors/RvDepthView.h"
#include "../sensors/RvPointCloudWidget.h"
#include "../sensors/SceneInstanceBuffer.h"
#include "../sensors/motion/MotionSession.h"
#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QToolButton>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QThread>
#include <QtEndian>
#include <chrono>
#include <cmath>
#include <cstring>

namespace {
using namespace Fusion640;
// Explicit second suite so existing six-profile tests also work without the local UniDepth plans.
bool uni16() { return qEnvironmentVariable("DCTS_FUSION_UNI16")=="1"; }
QList<int> stages() { return uni16()?QList<int>{5,6,7,5}:QList<int>{0,2,4,5,3,1,0}; }
QList<int> suiteIndices() { return uni16()?QList<int>{5,6,7}:QList<int>{0,1,2,3,4,5}; }
template<class Condition>
bool waitFor(int ms, Condition done) {
    QElapsedTimer clock;
    clock.start();
    do {
        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents,10);
        if (done()) return true;
        QThread::msleep(2);
    } while (clock.elapsed()<ms);
    return done();
}
bool writeFile(const QString &file, const QByteArray &bytes) {
    QSaveFile out(file);
    return out.open(QIODevice::WriteOnly) && out.write(bytes)==bytes.size() && out.commit();
}
QJsonObject selectFields(const QJsonObject &m) {
    QJsonObject out;
    for (const auto key:{"test_fixture","sdk_version","sdk_session_epoch","generation","source_candidate_mode","sdk_mode",
        "sensor_mode","sensor_fov_correction","dtof_width","dtof_height","dtof_fov_correction",
        "tof_warning_flags","tof_frame_status","native_order","native_range_source","tof_mount_degrees",
        "tof_mount_source","source_rgb_width","source_rgb_height","camera_coordinate_frame",
        "fusion_calibration_sha256","rectify_map_sha256","imaging_scheme","assist_host_model",
        "fusion_alignment","fusion_unit_sha256","fusion_window_xy_px","fusion_unit_offset_px",
        "assist_tof_projection_offset_px","assist_precision","depth_source","depth_method","assist_output_policy",
        "prior_map_sha256","assist_prior_graph_sha256","assist_prior_engine_sha256","assist_prior_weights_sha256",
        "assist_large_engine_sha256","assist_adapter","assist_backbone_sha256","assist_update_sha256","assist_kernel_min_mass","assist_torch_version",
        "assist_input_rotation_degrees","assist_backend","assist_engine_sha256","assist_graph_sha256",
        "assist_weights_sha256","assist_output_grid","width","height","depth_K","depth_unit","valid_z_m",
        "fusion_size","fusion_gpu","fusion_points","assist_fusion","frame_id","tof_sequence","tof_reused",
        "pair_delta_ms","pair_clock_uncertainty_ms","pairing_policy","assist_frame_age_ms",
        "source_protocol","sync_role","frame_age_origin","rgb_hz","pair_clock_source",
        "assist_measurement_age_ms","assist_inference_ms","assist_drop_reasons"})
        if (m.contains(key) && (qstrcmp(key,"generation")!=0 || m[key].isDouble())) out[key]=m[key];
    if (m["source_protocol"]=="SYN1") {
        const auto sync=m["sync"].toObject();
        out["sync_bound_ns"]=sync["bound_ns"];
        out["sync_span_ns"]=sync["span_ns"];
    }
    return out;
}
int validPixels(const QByteArray &depth,const Profile &p) {
    if (depth.size()!=Pixels*4) return -1;
    int valid=0;
    for (int i=0;i<Pixels;++i) {
        float z;
        std::memcpy(&z,depth.constData()+4*i,4);
        if (z==0.f) continue;
        if (!(z>=.05f && z<=p.limit)) return -1;
        ++valid;
    }
    return valid;
}

// Deliberately synthetic geometry. Never inserted in a camera session.
RvTofFrame fixture(const Profile &p) {
    RvTofFrame input;
    input.samples.resize(p.columns()*p.rows()*4);
    input.metadata={
        {"test_fixture",true},{"source_protocol","HDA1"},{"source_transport","cxwl_depth_sdk"},
        {"source_engine","native-hd-capture-v1"},{"model","Native"},{"assist_experiment","Fusion640"},
        {"imaging_scheme",p.id},{"assist_host_model",p.id},{"source_candidate_mode",p.mode()},
        {"sensor_mode",p.sensorMode()},{"sdk_mode",p.sdkMode()},{"tof_mount_degrees",90},
        {"sdk_session_epoch",1},{"generation",1},{"generation_source","host_presentation_epoch"},
        {"boot_id","01234567-89ab-cdef-0123-456789abcdef"},{"source_generation","synthetic"},
        {"source_rgb_width",2304},{"source_rgb_height",1296},{"rgb_width",Width},{"rgb_height",Height},
        {"rectify_map_sha256",Map},{"fusion_calibration_sha256",Calibration},{"assist_camera_profile","fusion640"},
        {"fusion_alignment","sdk_reference"},{"fusion_window_xy_px",xy({})},{"sensor_fov_correction",14},
        {"fusion_unit_offset_px",xy({})},{Manual,xy({})},
        {"dtof_present",true},{"work_mode","rgb_tof"},{"dtof_format","range_uq2_u16le_snr_u8_valid_u8"},
        {"dtof_width",p.columns()},{"dtof_height",p.rows()},{"dtof_bytes",int(input.samples.size())},
        {"dtof_range_unit","0.25_mm"},{"dtof_source","tmf8829_ipc_first_peak"},{"tof_reused",false},
        {"native_range_source","sdk_radial_f32_and_quality"},{"dtof_coordinate","sensor_radial_native"},
        {"tof_warning_flags",0},{"dtof_fov_correction",6},{"pairing_policy",RvTofFrame::FreshRgbReusePolicy},
        {"pair_clock_source",RvTofFrame::SdkPairClock},{"pair_clock_uncertainty_ms",1},
        {"pair_delta_ms",-2},{"measurement_age_at_pair_ms",3}
    };
    for (int i=0;i<input.sampleCount();++i) {
        const float a=(float(i%p.columns())/(p.columns()-1)-.5f)*1.10f;
        const float b=(float(i/p.columns())/(p.rows()-1)-.5f)*.85f;
        const float z=b<-.08f && a<.27f?.35f:1.35f;
        input.sensorXyz.append(RvTofFrame::SensorPoint{a*z,b*z,z});
        qToLittleEndian(quint16(std::lround(z*std::sqrt(a*a+b*b+1)*4000)),input.samples.data()+4*i);
        input.samples[4*i+2]=9;
        input.samples[4*i+3]=1;
    }
    return input;
}
struct Evidence {
    QImage raw,rgb;
    QByteArray depth;
    RvTofFrame tof;
    QJsonObject metadata;
    bool save(const QDir &directory) const {
        static_assert(sizeof(RvTofFrame::SensorPoint)==12);
        const auto anchors=project(tof);
        const auto xyz=QByteArray::fromRawData(reinterpret_cast<const char *>(tof.sensorXyz.constData()),
                                             tof.sensorXyz.size()*sizeof(RvTofFrame::SensorPoint));
        const auto uvz=QByteArray::fromRawData(reinterpret_cast<const char *>(anchors.constData()),
                                              anchors.size()*sizeof(Anchor));
        return (raw.isNull() || raw.save(directory.filePath("sdk.png"))) && rgb.save(directory.filePath("rgb.png"))
            && writeFile(directory.filePath("depth.f32"),depth) && writeFile(directory.filePath("xyz.f32"),xyz)
            && writeFile(directory.filePath("native.bin"),tof.samples) && writeFile(directory.filePath("uvzi.bin"),uvz)
            && writeFile(directory.filePath("frame.json"),QJsonDocument(selectFields(metadata)).toJson());
    }
};

// File replay preserves the sample payload and optical geometry. The host
// pairing clock and sequence numbers come from fixture(), not a live stream.
QByteArray captureBytes(const QDir &dir,const QString &name,int maximum) {
    QFile f(dir.filePath(name));
    return f.open(QIODevice::ReadOnly) && f.size()<=maximum ? f.readAll() : QByteArray{};
}
bool recordedInput(const QDir &dir,RvTofFrame &input,QImage &raw,QImage &rgb,int &orientation) {
    const bool snapshot=!dir.exists("frame.json");
    QString json="frame.json";
    if (snapshot) {
        const auto files=dir.entryList({"metadata_*.json"},QDir::Files);
        if (files.size()!=1) return false;
        json=files.front();
    }
    const auto m=QJsonDocument::fromJson(captureBytes(dir,json,262144)).object();
    if (!HostTofWarnings::accepted(m["tof_warning_flags"])
        || (m["source_protocol"]=="SYN1" && (snapshot || m.contains("sync")) && !synchronizedPair(m))) return false;
    input.metadata["tof_warning_flags"]=m["tof_warning_flags"];
    orientation=m["assist_input_rotation_degrees"].toInt(-1);
    if (orientation!=0 && orientation!=180) return false;
    for (auto key:{"dtof_width","dtof_height","source_rgb_width","source_rgb_height","native_range_source",
                   "sdk_mode","sensor_mode","tof_mount_degrees","dtof_fov_correction",
                   "sensor_fov_correction","fusion_calibration_sha256","source_candidate_mode"})
        if (m[key]!=input.metadata[key]) return false;
    for (auto key:{"fusion_alignment","fusion_window_xy_px","fusion_unit_offset_px","fusion_unit_sha256",
                   Manual,"rectify_map_sha256"})
        if (m.contains(key)) input.metadata[key]=m[key];
    input.samples=captureBytes(dir,"native.bin",1024);
    const auto xyz=captureBytes(dir,"xyz.f32",3072);
    if (input.samples.size()!=1024 || xyz.size()!=3072 || !validView(input.metadata)) return false;
    std::memcpy(input.sensorXyz.data(),xyz.constData(),3072);
    const auto *profile=find(input.metadata["assist_host_model"].toString());
    if (!profile) return false;
    if (profile->prior) input.metadata["prior_map_sha256"]=priorMapFor(window(input.metadata));
    const auto points=project(input);
    const auto recorded=captureBytes(dir,"uvzi.bin",4096);
    if (points.isEmpty() || points.size()!=m["fusion_points"].toInt()
        || recorded!=QByteArray::fromRawData(reinterpret_cast<const char *>(points.constData()),points.size()*sizeof(Anchor)))
        return false;
    if (!snapshot) {
        raw=QImage(dir.filePath("sdk.png")).convertToFormat(QImage::Format_RGB888);
        if (raw.size()!=QSize(2304,1296)) return false;
        rgb=rectify(raw,window(input.metadata));
        return rgb==QImage(dir.filePath("rgb.png")).convertToFormat(QImage::Format_RGB888);
    }
    const auto replay=m["depthor_replay"].toObject();
    const auto *source=find(m["assist_host_model"].toString());
    if (!source || !source->depthor() || !source->matchesResult(m) || !profile->depthor()
        || replay["schema"]!=1 || replay["rgb"]!="rectified_RGB888_before_model_rotation"
        || replay["native.bin"]!=DepthSnapshot::digest(input.samples)
        || replay["xyz.f32"]!=DepthSnapshot::digest(xyz) || replay["uvzi.bin"]!=DepthSnapshot::digest(recorded))
        return false;
    // Resolve only the siblings of the selected metadata file. The saved RGB is
    // already rectified and must not be resampled a second time.
    const auto stamp=QFileInfo(json).completeBaseName().mid(9);
    const auto color="camera_"+stamp+".png";
    const auto zfile="depth_"+stamp+".f32";
    if (m["camera_file"]!=color || m["depth_file"]!=zfile || m["camera_saved"]!=true) return false;
    const auto z=captureBytes(dir,zfile,4*Pixels);
    raw={};
    rgb=QImage::fromData(captureBytes(dir,color,4*Pixels),"PNG").convertToFormat(QImage::Format_RGB888);
    return z.size()==4*Pixels && replay["depth_sha256"]==DepthSnapshot::digest(z)
        && rgb.size()==QSize(Width,Height) && replay["camera_rgb_sha256"]==DepthSnapshot::rgbDigest(rgb);
}

void syncFixture(QJsonObject &x,int i,int flags) {
    const qint64 tick=1000000000LL+i*66666667LL;
    x.remove("boot_id");x["source_protocol"]="SYN1";x["rgb_hz"]=15;
    x["frame_id"]=i;x["tof_sequence"]=i+7;x["tof_reused"]=false;
    x["pairing_policy"]=SyncPolicy;x["pair_clock_source"]=SyncClock;
    x["sync_role"]="paired";x["rgb_timestamp_ns"]=tick;x["tof_timestamp_ns"]=tick+250000;
    x["pair_delta_ms"]=.25;x["pair_clock_uncertainty_ms"]=.4;
    x["tof_warning_flags"]=flags;
    x["sync"]=QJsonObject{{"warning",flags},{"span_ns",300000},{"bound_ns",400000},
        {"rgb_sequence",i},{"tof_sequence",i+7},{"rgb_ns",tick},{"tof_ns",tick+250000}};
}

// Exercise the actual recorder with synthetic pixels and an actual model
// result. Deliberately withhold a second of output. No SDK session is opened.
bool clipTest(const QDir &out,const Evidence &src,QJsonObject &item) {
    if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")!="1" || src.metadata["test_fixture"]!=true) return false;
    auto m=src.metadata;
    auto t=src.tof;
    const bool warnings=qEnvironmentVariable("DCTS_TEST_TOF_WARNINGS")=="1";
    auto flagsAt=[&](int i){return !warnings ? 0 : i>=132 && i<=150 ? 0x08 : (i%8)*8;};
    auto sync=[&](int i) {
        for (auto *b:{&m,&t.metadata}) syncFixture(*b,i,flagsAt(i));
    };
    if (warnings) {
        for (int flags=0;flags<256;++flags) {
            syncFixture(m,1,flags);
            syncFixture(t.metadata,1,flags);
            if (paired(m,t)!=(flags<=56 && flags%8==0)) return false;
        }
        sync(1);
        m["tof_warning_flags"]=0x10;
        if (synchronizedPair(m) || paired(m,t)) return false;
        m.remove("tof_warning_flags");
        if (synchronizedPair(m)) return false;
    }
    sync(1);
    QString error;
    DepthorClip clip;
    if (!clip.start(out.absolutePath(),m,&error)) {item["clip_error"]=error;return false;}
    auto bad=t;
    bad.metadata["frame_id"]=0;
    clip.append(src.depth,m,src.rgb,bad);
    QElapsedTimer sim;
    sim.start();
    for (int i=1;i<=150;++i) {
        waitFor(90,[&]{return sim.elapsed()>=(i-1)*1000/15;});
        if (i==48) clip.event({{"type","depth_cleared"},{"reason","synthetic gap"}});
        if (i>=48 && i<66) continue;
        sync(i);
        clip.append(src.depth,m,src.rgb,t);
        if (i==1) clip.append(src.depth,m,src.rgb,t);
    }
    if (!waitFor(12000,[&]{return clip.status()["complete"].toBool();})) return false;
    const auto status=clip.status();
    item["clip"]=status;
    if (status["frames"]!=132 || status["dropped_frames"]!=2 || status["preview"]!="preview.mp4"
        || status["stop_reason"]!="duration" || !status["error"].toString().isEmpty()) return false;
    DepthorClip manual;
    if (!manual.start(out.absolutePath(),src.metadata,&error)) return false;
    manual.append(src.depth,src.metadata,src.rgb,src.tof);
    QThread::msleep(80);
    auto changed=src.metadata;
    changed[Manual]=xy({14,2});
    manual.append(src.depth,changed,src.rgb,src.tof);
    if (!waitFor(6000,[&]{return manual.status()["complete"].toBool();})) return false;
    item["short_clip"]=manual.status();
    if (manual.status()["stop_reason"]!="session_changed" || manual.status()["frames"]!=1
        || manual.status()["error"]!="" || manual.status()["preview"]!="preview.mp4") return false;

    // Connect the depth page as in the normal application, in its isolated
    // file-only test environment. No SDK manager or real source is created.
    QSettings().setValue("depth/imagingScheme",src.metadata["assist_host_model"].toString());
    RvSessionController session;
    DepthMapWidget panel;
    panel.setAttribute(Qt::WA_DontShowOnScreen);
    panel.resize(1080,910);
    panel.setSessionController(&session);
    panel.show();
    QApplication::processEvents();
    auto *record=panel.findChild<QPushButton *>("depthDiagnosticRecord");
    auto *open=panel.findChild<QPushButton *>("depthOpenRecordingFolder");
    if (!record || !open || !record->isVisible() || record->isEnabled() || session.depthSdk()) return false;
    auto send=[&](int i) {
        sync(i);
        emit session.assistDepthSnapshotReady(src.depth,m,src.rgb,t,{},src.rgb);
    };
    send(210);
    if (!record->isEnabled() || !panel.grab().save(out.filePath("clip-ready.png"))) return false;
    const QString folder=panel.startDiagnosticRecording(out.absolutePath(),&error);
    if (folder.isEmpty()) {item["clip_error"]=error;return false;}
    for (int i=211;i<=218;++i) {
        emit session.depthorDiagnosticEvent({{"type","tof"},{"sequence",i+7},{"warning",flagsAt(i)}});
        send(i);
        waitFor(65,[]{return false;});
    }
    if (!record->isEnabled() || !panel.grab().save(out.filePath("clip-running.png"))) return false;
    record->click();
    if (!waitFor(6000,[&]{return open->isEnabled();})) return false;
    const auto ui=QJsonDocument::fromJson(captureBytes(QDir(folder),"recording.json",131072)).object();
    item["ui_clip"]=out.relativeFilePath(folder);
    return ui["frames"]==8 && ui["events"].toArray().size()==8 && ui["complete"]==true
        && ui["stop_reason"]=="manual" && ui["preview"]=="preview.mp4"
        && ui["error"]=="" && ui["dropped_frames"]==0 && record->isEnabled();
}

bool offline(const QDir &out,QJsonObject &report,const QStringList *depthorFiles=nullptr) {
    const bool save=qEnvironmentVariable("DCTS_FUSION_SAVE_FIXTURES")=="1";
    report["saved_fixtures"]=save;
    QImage raw(2304,1296,QImage::Format_RGB888);
    for (int y=0;y<raw.height();++y) {
        auto *b=raw.scanLine(y);
        for (int x=0;x<raw.width();++x) {
            *b++=uchar(x/10); *b++=uchar(y/6); *b++=uchar((x/41+y/29)%128);
        }
    }
    const auto reference=rectify(raw);
    QJsonArray results;
    struct Case {const Profile *profile;bool adjusted;int orientation;QString archive;};
    QList<Case> cases;
    if (depthorFiles) {
        const auto compare=qEnvironmentVariable("DCTS_DEPTHOR_COMPARE");
        const QString id=compare=="near" ? QStringLiteral("host_depthor_l_edge_16_3m")
                         : compare=="trt" ? QString::fromLatin1(DepthorLargeId)
                         : compare=="1" ? QString::fromLatin1(DepthorId)
                         : qEnvironmentVariable("DCTS_DEPTHOR_MODEL",DepthorId);
        const auto *p=find(id);
        if (!p || !p->depthor() || !AppEdition::imagingSchemes().contains(id)) {
            report["error"]="Expected an enabled DEPTHOR profile";
            return false;
        }
        const auto error=RvAssistDepth::preflightError(id);
        if (!error.isEmpty()) { report["error"]=error; return false; }
        if (depthorFiles->isEmpty()) {
            for (bool adjusted:{false,true}) for (int rotation:{0,180})
                cases.append(Case{p,adjusted,rotation,{}});
        } else {
            QList<const Profile *> methods{p};
            QStringList extra;
            if (compare=="near")
                extra={DepthorLargeNearId,"host_depthor_s_edge_16_3m",DepthorSmallNearId,DepthorLargeId,DepthorSmallId};
            else if (compare=="trt")
                extra={"host_depthor_l_edge_16_3m",DepthorSmallId,"host_depthor_s_edge_16_3m"};
            else if (compare=="1")
                extra={"host_fusion640_l_3m","host_uni16_uplus_3m","host_uni16_h_3m"};
            for (const auto &key:extra) {
                const auto *other=find(key);
                if (!other || !AppEdition::imagingSchemes().contains(key)) return false;
                const auto problem=RvAssistDepth::preflightError(key);
                if (!problem.isEmpty()) { report["error"]=problem; return false; }
                methods.append(other);
            }
            for (const auto &path:*depthorFiles) {
                if (path.isEmpty()) return false;
                for (const auto *method:methods) cases.append(Case{method,false,0,path});
            }
        }
    } else for (int k:suiteIndices()) {
        const auto &p=Profiles[k];
        for (bool adjusted:{false,true}) for (int rotation:{0,180})
            cases.append(Case{&p,adjusted,rotation,{}});
        QSettings().setValue("depth/imagingScheme",QLatin1String(p.id));
        RvSessionController restored;
        if (!restored.fusion640Selected() || !restored.hostHdAssist() || restored.dtofCandidateMode()!=p.mode()
            || restored.currentImagingScheme()!=p.id || !restored.assistDepthEnabled()
            || !restored.tofProjectionOffset().isNull()) return false;
    }
    if (!depthorFiles) report["restored_selections"]=int(suiteIndices().size());
    for (const auto &[profile,adjusted,fixtureRotation,archive]:cases) {
        int orientation=fixtureRotation;
        const auto &p=*profile;
        auto input=fixture(p);
        QImage rgb;
        if (!archive.isEmpty()) {
            if (!recordedInput(QDir(archive),input,raw,rgb,orientation)) {
                report["error"]="Archived geometry or payload mismatch";
                return false;
            }
        } else if (adjusted) {
            auto &m=input.metadata;
            m["fusion_alignment"]="local_edge_fit";
            m["fusion_unit_sha256"]=QString(64,'a');
            m["fusion_unit_offset_px"]=xy({-90,45});
            m["fusion_window_xy_px"]=xy(OverlapWindow);
            m["rectify_map_sha256"]=OverlapMap;
            m[Manual]=xy({3,-7});
        }
        const bool warnings=archive.isEmpty() && qEnvironmentVariable("DCTS_TEST_TOF_WARNINGS")=="1";
        if (warnings) input.metadata["tof_warning_flags"]=adjusted ? (orientation ? 0x38 : 0x20) : (orientation ? 0x10 : 0x08);
        if (archive.isEmpty()) rgb=rectify(raw,window(input.metadata));
        if (rgb.size()!=QSize(Width,Height) || (archive.isEmpty() && (
            rgb.pixelColor(0,0).red()>=rgb.pixelColor(479,0).red()
            || rgb.pixelColor(0,0).green()>=rgb.pixelColor(0,639).green()
            || (rgb==reference)==adjusted))) return false;
        QByteArray prepared;
        if (p.prior) {
            const auto w=window(input.metadata);
            const auto wide=rectifyPrior(raw,w);
            if (wide.size()!=QSize(PriorWidth,PriorHeight) || (archive.isEmpty() && (
                wide.pixelColor(156,12).red()>=wide.pixelColor(515,12).red()
                || wide.pixelColor(156,12).green()>=wide.pixelColor(156,491).green()))) return false;
            input.metadata.remove("prior_map_sha256");
            prepared=RvAssistDepth::preparePlanarInput(rgb)+RvAssistDepth::preparePlanarInput(wide);
            if (prepared.size()!=p.inputBytes() || p.matchesSource(input.metadata)) return false;
            input.metadata["prior_map_sha256"]=priorMapFor(w);
        }
        const auto expected=project(input);
        if (expected.size()<(archive.isEmpty()?100:1)) return false;
        auto invalid=input;
        invalid.metadata["tof_mount_degrees"]=0;
        if (!project(invalid).isEmpty()) return false;
        invalid=input;
        invalid.metadata["fusion_window_xy_px"]=xy({-1,5});
        if (!project(invalid).isEmpty()) return false;
        invalid=input;
        invalid.sensorXyz.pop_back();
        if (!project(invalid).isEmpty()) return false;
        RvAssistDepth assist;
        assist.setHostModel(p.id);
        assist.setInputRotationDegrees(orientation);
        assist.setEnabled(true);
        QObject context;
        QJsonObject item{{"id",p.id},{"orientation",orientation},{"points",int(expected.size())}};
        item["alignment"]=input.metadata["fusion_alignment"];
        if (!archive.isEmpty()) item["archive"]=QDir(archive).absolutePath();
        Evidence sample;
        int received=0;
        bool failed=false;
        QObject::connect(&assist,&RvAssistDepth::cleared,&context,[&](const QString &reason){item["cleared"]=reason;});
        QObject::connect(&assist,&RvAssistDepth::inferenceUnavailable,&context,[&](const QString &,const QString &detail){
            item["error"]=detail;failed=true;
        });
        QObject::connect(&assist,&RvAssistDepth::resultReady,&context,
            [&](const QByteArray &depth,const QJsonObject &m,const QImage &camera,quint64 epoch,const RvTofFrame &tof) {
            const int n=validPixels(depth,p);
            const bool empty=m["fusion_points"]==0;
            item["warning"]=m["tof_warning_flags"];
            item["protocol"]=m["source_protocol"];
            failed|=m["tof_warning_flags"]!=input.metadata["tof_warning_flags"] || m["source_protocol"]!=input.metadata["source_protocol"];
            auto wrong=tof;
            wrong.metadata["tof_warning_flags"]=m["tof_warning_flags"].toInt()^0x08;
            failed|=paired(m,wrong);
            wrong=tof;
            wrong.metadata["tof_sequence"]=0;
            auto shifted=tof;
            shifted.metadata[Manual]=xy({1,0});
            auto swapped=m;
            swapped["width"]=Height;
            swapped["height"]=Width;
            failed|=epoch!=1 || !paired(m,tof) || paired(m,wrong) || paired(swapped,tof) || paired(m,shifted) || camera!=rgb
                || m["assist_input_rotation_degrees"]!=orientation || n<0
                || m["assist_fusion"].toObject()["valid_pixels"]!=n
                || (!empty && (m["fusion_points"]!=int(expected.size()) || !n)) || (empty && n);
            if (p.edge) {
                const auto details=m["assist_fusion"].toObject();
                failed|=details["relative_guidance"]!="depthor_edge_v1" || !details["relative_applied"].isBool()
                    || (empty && details["relative_applied"].toBool());
                if (p.nearTuned()) {
                    auto stale=m;
                    stale.remove("assist_update_sha256");
                    failed|=p.matchesResult(stale) || m["assist_update_sha256"]!=p.engine->parameterUpdate
                        || details["near_protection"]!="depthor_near_v1"
                        || (empty && details["protected_pixels"].toInt(-1)!=0);
                    stale=m;
                    auto invalid=details;
                    invalid["protected_pixels"]=Pixels+1;
                    stale["assist_fusion"]=invalid;
                    failed|=p.matchesResult(stale);
                }
                if (!empty) item["guidance"]=details;
            }
            if (!empty) {
                if (save && sample.depth.isEmpty()) sample={raw,camera,depth,tof,m};
                if (!item.contains("inference_ms")) item["inference_ms"]=m["assist_inference_ms"];
                item["valid"]=n; received|=1;
            }
            else { item["empty_valid"]=n; received|=2; }
        });
        int frame=0;
        auto submit=[&]{
            auto &m=input.metadata;
            m["host_decoded_monotonic_ns"]=qint64(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count());
            m["frame_id"]=++frame;
            m["tof_sequence"]=frame;
            m["tof_timestamp_ns"]=1000000000.+frame*30000000.;
            m["rgb_timestamp_ns"]=1002000000.+frame*30000000.;
            if (warnings && orientation==0) syncFixture(m,frame,m["tof_warning_flags"].toInt());
            assist.submitHd(rgb,m,1,input.samples,prepared,input.sensorXyz);
        };
        QTimer timer;
        QObject::connect(&timer,&QTimer::timeout,&context,submit);
        timer.start(60);
        submit();
        waitFor(depthorFiles?95000:12000,[&]{return failed || received;});
        if (!failed && received==1) {
            input.samples.fill(0);
            submit();
            waitFor(3000,[&]{return failed || received==3;});
        }
        timer.stop();
        if (save && !failed && received==3) {
            const auto name=archive.isEmpty()?QStringLiteral("fixture-%1-%2-%3").arg(p.id).arg(int(adjusted)).arg(orientation)
                                             :QStringLiteral("recorded-%1").arg(results.size()+1);
            item["folder"]=name;
            failed=!out.mkdir(name) || !sample.save(QDir(out.filePath(name)));
            if (!failed && depthorFiles && p.depthor()) {
                // Use the production saver and loader without a widget or camera.
                QImage preview(Width,Height,QImage::Format_RGB888);
                preview.fill(Qt::black);
                DepthSnapshot snap{sample.depth,preview,sample.rgb,sample.metadata,QDateTime::currentDateTimeUtc(),sample.tof};
                snap.metadata["test_fixture"]=true;
                snap.metadata["preview_placeholder"]=true;
                QString destination;
                auto replay=fixture(p);
                QImage absent,decoded;
                int rotation=-1;
                failed=!snap.save(out.filePath(name),true,&destination)
                    || !recordedInput(QDir(destination),replay,absent,decoded,rotation)
                    || !absent.isNull() || decoded!=sample.rgb || rotation!=orientation
                    || replay.samples!=sample.tof.samples;
                if (!failed) item["replay"]=out.relativeFilePath(destination);
                if (!failed && report["clip_test"]==true && results.isEmpty())
                    failed=!clipTest(out,sample,item);
                snap.depthorInput.metadata["tof_sequence"]=0;
                failed|=snap.save(out.filePath(name),true,nullptr);
            }
        }
        item["ok"]=!failed && received==3;
        results.append(item);
        report["tests"]=results;
        if (!item["ok"].toBool()) return false;
    }
    return true;
}

// Save through the same immutable DepthSnapshot path as the UI. Read back
// and compare while the isolated directory is still alive.
bool savedFrameMatches(const DepthSnapshot &frozen,const Profile &p) {
    QTemporaryDir temp;
    QString output;
    if (!temp.isValid() || !frozen.save(temp.path(),true,&output)) return false;
    const QDir dir(output);
    const auto json=dir.entryList({"metadata_*.json"},QDir::Files);
    if (json.size()!=1) return false;
    QFile info(dir.filePath(json.front()));
    if (!info.open(QIODevice::ReadOnly)) return false;
    const auto m=QJsonDocument::fromJson(info.readAll()).object();
    if (!p.matchesResult(m) || m["frame_id"]!=frozen.metadata["frame_id"]
        || m["tof_sequence"]!=frozen.metadata["tof_sequence"] || m["depth_K"]!=frozen.metadata["depth_K"]
        || m["camera_width"]!=Width || m["camera_height"]!=Height) return false;
    QFile values(dir.filePath(m["depth_file"].toString()));
    const auto rgb=QImage(dir.filePath(m["camera_file"].toString()));
    const auto color=QImage(dir.filePath(QFileInfo(values).completeBaseName()+".png"));
    return values.open(QIODevice::ReadOnly) && values.readAll()==frozen.metresFloat32LE
        && rgb.convertToFormat(frozen.cameraImage.format())==frozen.cameraImage
        && color.convertToFormat(frozen.depthImage.format())==frozen.depthImage;
}

// Request exactly one conversion of the current depth and project every
// resulting Qt point back onto the frame using the saved shifted intrinsics.
bool cloudMatches(RvPointCloudWidget &cloud,SceneInstanceBuffer &points,const DepthSnapshot &frozen) {
    if (points.count()!=0) return false;
    cloud.setRenderingActive(true);
    cloud.setRenderingActive(false);
    if (!waitFor(4000,[&]{return points.count()>0;})) return false;
    const auto k=frozen.metadata["depth_K"].toArray();
    if (k.size()!=4 || frozen.metresFloat32LE.size()!=4*Pixels) return false;
    int last=-1;
    for (int i=0;i<points.count();++i) {
        const auto pos=points.instancePosition(i);
        const double z=-pos.z();
        if (!(z>0 && std::isfinite(z) && std::isfinite(pos.x()) && std::isfinite(pos.y()))) return false;
        const double u=k[2].toDouble()+pos.x()*k[0].toDouble()/z;
        const double v=k[3].toDouble()-pos.y()*k[1].toDouble()/z;
        const int x=qRound(u),y=qRound(v),index=y*Width+x;
        if (x<0 || y<0 || x>=Width || y>=Height || index<=last
            || std::abs(u-x)>.001 || std::abs(v-y)>.001) return false;
        float metres;
        std::memcpy(&metres,frozen.metresFloat32LE.constData()+4*index,4);
        if (std::abs(double(metres)*1000.-z)>.001) return false;
        last=index;
    }
    return true;
}

// Timing-only validation of one registered, already selected DEPTHOR profile.
// No mode changes, recording, raw images, identifiers or screenshots in the report.
bool depthorTiming(QJsonObject &report) {
    const auto hz=qEnvironmentVariable("DCTS_FUSION_SYNC_HZ");
    if ((hz!="0" && hz!="15") || qEnvironmentVariableIsSet("DCTS_FUSION_SAVE_FRAMES")) return false;
    const auto id=QSettings().value("depth/imagingScheme").toString();
    const auto *p=find(id);
    if (!p || !p->depthor()) return false;
    QSettings().setValue("motion/syncRgbHz",hz.toInt());
    QSettings().setValue("motion/enable",true);
    RvSessionController controller;
    controller.initializeDepthSdk();
    auto *sdk=controller.depthSdk();
    const auto trusted=controller.deviceProfile();
    const auto registered=[&] {
        return sdk && sdk->available() && !sdk->activeDeviceId().isEmpty()
            && !trusted.serviceInstance.isEmpty() && trusted.serial==qEnvironmentVariable("DCTS_LIVE_SERIAL")
            && controller.deviceProfile().serviceInstance==trusted.serviceInstance
            && controller.deviceProfile().serial==trusted.serial && controller.currentImagingScheme()==id
            && controller.dtofCandidateMode()==p->mode() && controller.fusion640Selected();
    };
    report["timing_only"]=true;
    report["model"]=id;
    report["requested_hz"]=hz.toInt();
    report["registered"]=registered();
    if (!registered() || !sdk->userStopped() || sdk->busy() || !controller.hostInferencePreflightError(id).isEmpty()) return false;
    DepthMapWidget widget;
    widget.setAttribute(Qt::WA_DontShowOnScreen);
    widget.resize(1080,900);
    widget.setSessionController(&controller);
    widget.show();
    QElapsedTimer clock;
    clock.start();
    auto ms=[&] {return clock.nsecsElapsed()/1e6;};
    QJsonArray frames,video,depths,clears;
    QJsonArray expiry;
    bool ok=true;
    QObject guard;
    QObject::connect(sdk,&DepthSdkClient::captureError,&guard,[&](const QString &,const QJsonObject &){
        report["capture_error"]=true;ok=false;
    });
    QObject::connect(&controller,&RvSessionController::hostInferenceUnavailable,&guard,
        [&](const QString &,const QString &){report["inference_error"]=true;ok=false;});
    QObject::connect(sdk,&DepthSdkClient::cameraFrameReady,&guard,
        [&](const QImage &,quint64 seq) {video.append(QJsonArray{ms(),qint64(seq)});});
    QObject::connect(sdk,&DepthSdkClient::depthFrameReady,&guard,
        [&](const QByteArray &,const QJsonObject &m,const RvTofFrame &native) {
            const auto sync=m["sync"].toObject();
            depths.append(QJsonArray{ms(),m["tof_sequence"],sync.isEmpty()?m["tof_warning_flags"]:sync["warning"],
                m["tof_frame_status"],m["sdk_mode"],m["period_ms"],native.sampleCount(),sync["bound_ns"],
                sync["rejected"],sync["host_dropped"],sync["rgb_ns"],sync["tof_ns"],m["iterations"],m["threshold"],
                m["raw_request_roundtrip_ms"],m["raw_board_age_ms"]});
        });
    QObject::connect(&controller,&RvSessionController::assistDepthStreamCleared,&guard,
        [&](const QString &reason){
            clears.append(ms());
            if (!frames.isEmpty()) expiry.append(QJsonObject{{"at_ms",ms()},{"expired",reason.contains("expired") || reason.contains(QStringLiteral("过期"))}});
        });
    QObject::connect(&controller,&RvSessionController::assistDepthSnapshotReady,&guard,
        [&](const QByteArray &depth,const QJsonObject &m,const QImage &image,const RvTofFrame &tof) {
            if (!registered() || !paired(m,tof) || !p->matchesResult(m) || image.size()!=QSize(Width,Height)
                || depth.size()!=4*Pixels || (hz=="15" ? !synchronizedPair(m) || m["rgb_hz"]!=15
                                                    : m["source_protocol"]!="HDA1")) {ok=false; return;}
            if (frames.isEmpty()) {
                report["first"]=selectFields(m);
                report["unit_enabled"]=controller.fusionUnitEnabled();
            }
            frames.append(QJsonObject{{"received_ms",ms()},{"frame",m["frame_id"]},{"tof",m["tof_sequence"]},
                {"delta_ms",m["pair_delta_ms"]},{"uncertainty_ms",m["pair_clock_uncertainty_ms"]},
                {"tof_age_ms",m["assist_measurement_age_ms"]},{"age_ms",m["assist_frame_age_ms"]},
                {"reuse",m["tof_reused"]},{"worker_ms",m["assist_inference_ms"]},{"points",m["fusion_points"]},
                {"valid",m["assist_fusion"].toObject()["valid_pixels"]}});
        });
    controller.start();
    const bool started=waitFor(22000,[&]{return !ok || !frames.isEmpty();});
    if (ok && started) {
        waitFor(800,[&]{return !ok;});
        report["from_ms"]=ms();
        waitFor(12000,[&]{return !ok;});
        report["to_ms"]=ms();
    }
    report["active_hz"]=sdk->activeSyncHz();
    report["unavailable"]=sdk->syncUnavailable();
    report["frames"]=frames;
    report["rgb_ms_seq"]=video;
    report["tof_columns"]="received_ms,seq,warning,status,mode,period_ms,independent_samples,bound_ns,rejected,host_dropped,rgb_ns,tof_ns,iterations,threshold,rtt_ms,board_age_ms";
    report["tof_ms_seq_warning_status_mode_period_samples_bound"]=depths;
    report["clear_ms"]=clears;
    report["after_first_clear"]=expiry;
    report["latest_present"]=!widget.snapshot().metresFloat32LE.isEmpty();
    ok=ok && started && frames.size()>=30 && sdk->activeSyncHz()==hz.toInt() && registered();
    controller.stop();
    const bool stopped=waitFor(30000,[&]{return sdk->userStopped() && !sdk->busy() && !sdk->motion()->draining();})
        && sdk->captureStatus()==DepthSdkClient::CaptureStatus::Stopped && controller.userStopped();
    report["stopped"]=stopped;
    return ok && stopped;
}

bool live(const QDir &out,QJsonObject &report) {
    if (qEnvironmentVariable("DCTS_DEPTHOR_TIMING")=="1") return depthorTiming(report);
    const auto original=QLatin1String(RvSessionController::Native48ExtendedIntegrationScheme);
    QSettings().setValue("depth/imagingScheme",original);
    const auto hz=qEnvironmentVariable("DCTS_FUSION_SYNC_HZ");
    if (!hz.isEmpty()) {
        if (hz!="0" && hz!="15" && hz!="30") return false;
        QSettings().setValue("motion/syncRgbHz",hz.toInt());
        if (hz!="0") QSettings().setValue("motion/enable",true);
    }
    RvSessionController controller;
    controller.initializeDepthSdk();
    auto *sdk=controller.depthSdk();
    const auto trusted=controller.deviceProfile();
    const auto selected=sdk?sdk->activeDeviceId():QString();
    const auto registered=[&] {
        return sdk && sdk->available() && !selected.isEmpty() && sdk->activeDeviceId()==selected
            && !trusted.serviceInstance.isEmpty() && trusted.serial==qEnvironmentVariable("DCTS_LIVE_SERIAL")
            && controller.deviceProfile().serviceInstance==trusted.serviceInstance
            && controller.deviceProfile().serial==trusted.serial && !controller.benefitSelected();
    };
    if (!registered() || !sdk->userStopped() || sdk->busy()) return false;
    report["registered"]=true;
    report["motion_requested"]=sdk->motionRequested();
    report["requested_sync_hz"]=sdk->requestedSyncHz();
    RvPointCloudWidget cloud(&controller);
    auto *depthPoints=cloud.findChild<SceneInstanceBuffer*>("rvPointCloudDepthInstances");
    auto *mode=cloud.findChild<QComboBox*>("rvPointCloudDisplayMode");
    auto *resolution=cloud.findChild<QComboBox*>("rvPointCloudResolution");
    if (!depthPoints || !mode || !resolution) return false;
    mode->setCurrentIndex(0);
    resolution->setCurrentIndex(resolution->findData(1));
    DepthMapWidget widget;
    widget.setAttribute(Qt::WA_DontShowOnScreen);
    widget.resize(1080,900);
    widget.setSessionController(&controller);
    widget.show();
    auto *combo=widget.findChild<QComboBox*>("rvDepthModel");
    auto *showPoints=widget.findChild<QPushButton*>("depthPairedTofPoints");
    auto *showRgb=widget.findChild<QPushButton*>("depthPairedRgb");
    auto *saveButton=widget.findChild<QPushButton*>("depthMapSave");
    auto *mono=widget.findChild<QPushButton*>("depthMonocularOnly");
    auto *offset=widget.findChild<QWidget*>("tofProjectionControls");
    auto *unit=widget.findChild<QCheckBox*>("fusion640UnitAlignment");
    auto *right=widget.findChild<QToolButton*>("tofOffsetRight");
    auto *reset=widget.findChild<QPushButton*>("tofOffsetReset");
    if (!combo || !showPoints || !showRgb || !saveButton || !mono || !offset || !unit || !right || !reset) return false;
    report["unit_file_available"]=controller.fusionUnitAvailable();
    report["unit_enabled"]=controller.fusionUnitEnabled();
    const auto choose=[&](const QString &id) {
        const int index=combo->findData(id);
        if (!registered() || controller.busy() || !combo->isEnabled() || index<0
            || !(combo->model()->index(index,0).flags() & Qt::ItemIsEnabled)) return false;
        combo->setCurrentIndex(index);
        combo->activated(index);
        return controller.currentImagingScheme()==id;
    };
    for (int k:suiteIndices()) {
        const auto &p=Profiles[k];
        const auto error=controller.hostInferencePreflightError(p.id);
        if (combo->findData(p.id)<0 || !error.isEmpty()) { report["preflight"]=error; return false; }
    }
    const bool save=qEnvironmentVariable("DCTS_FUSION_SAVE_FRAMES")=="1";
    const int target=std::clamp(qEnvironmentVariableIntValue("DCTS_FUSION_FRAMES"),24,600);
    report["requested_frames"]=target;
    report["save_frames"]=save;
    QJsonArray runs;
    bool ok=true;
    QObject lifetime;
    QObject::connect(sdk,&DepthSdkClient::captureError,&lifetime,[&](const QString &reason,const QJsonObject &){
        report["capture_error"]=reason;ok=false;
    });
    QObject::connect(&controller,&RvSessionController::hostInferenceUnavailable,&lifetime,
        [&](const QString &reason,const QString &detail){report["inference_error"]=reason+" "+detail;ok=false;});
    // Exercise both host-only changes and sensor changes in one session.
    for (int k:stages()) {
        const auto &p=Profiles[k];
        const auto name=QStringLiteral("%1-%2").arg(runs.size()+1).arg(p.id);
        QJsonObject item{{"id",p.id},{"folder",name}};
        QMap<qint64,QImage> video;
        QMap<qint64,RvTofFrame> measurements;
        Evidence sample;
        QJsonArray frames;
        int rgbCount=0,tofCount=0;
        qint64 previousId=-1;
        QElapsedTimer clock;
        clock.start();
        QObject stage;
        QObject::connect(&controller,&RvSessionController::cameraFrameReady,&stage,[&](const QImage &image) {
            video.insert(controller.property("rvDecodedSequence").toLongLong(),image);
            if (video.size()>12) video.erase(video.begin());
            ++rgbCount;
        });
        QObject::connect(&controller,&RvSessionController::tofFrameReady,&stage,[&](const RvTofFrame &t) {
            measurements.insert(t.metadata["tof_sequence"].toInteger(),t);
            if (measurements.size()>36) measurements.erase(measurements.begin());
            ++tofCount;
        });
        QObject::connect(sdk,&DepthSdkClient::depthFrameReady,&stage,
            [&](const QByteArray &,const QJsonObject &metadata,const RvTofFrame &) {
            if (metadata["protocol"]!="SYN1") return;
            const auto &d=sdk->motion()->depth(), &v=sdk->motion()->pairedVideo();
            const auto samples=DepthSdkFrames::synchronizedSamples(metadata,d,v);
            if (samples.isEmpty() || d.xyz.size()!=3*samples.size() || !d.pairedWith(v)) {ok=false;return;}
            RvTofFrame native{samples,metadata};
            native.sensorXyz.resize(samples.size()/4);
            std::memcpy(native.sensorXyz.data(),d.xyz.constData(),size_t(d.xyz.size()));
            measurements.insert(qint64(d.sequence),native);
            if (measurements.size()>36) measurements.erase(measurements.begin());
            video.insert(qint64(v.sequence),v.rgb);
            if (video.size()>12) video.erase(video.begin());
            ++tofCount;
        });
        QObject::connect(&controller,&RvSessionController::assistDepthStreamCleared,&stage,
            [&](const QString &message){item["last_clear"]=message;});
        QObject::connect(&controller,&RvSessionController::assistDepthSnapshotReady,&stage,
            [&](const QByteArray &depth,const QJsonObject &m,const QImage &camera,const RvTofFrame &tof,
                const QByteArray &diagnostic,const QImage &input) {
            if (!ok || frames.size()>=target) return;
            const auto received=clock.nsecsElapsed()/1e6;
            const auto id=m["frame_id"].toInteger(), seq=m["tof_sequence"].toInteger();
            const auto &raw=video.value(id);
            const auto &native=measurements.value(seq);
            const auto fit=m["assist_fusion"].toObject();
            const int n=validPixels(depth,p);
            const bool nativeOk=sdk->activeSyncHz()
                ? synchronizedPair(m) && m["sync"]==native.metadata["sync"] && m["rgb_hz"]==sdk->activeSyncHz()
                : native.isValid();
            if (!registered() || !p.matchesResult(m) || !paired(m,tof) || !diagnostic.isEmpty()
                || m["generation"].toInteger()!=qint64(controller.presentationEpoch())
                || m["sdk_session_epoch"]!=native.metadata["sdk_session_epoch"]
                || m["source_generation"]!=native.metadata["source_generation"]
                || m["tof_timestamp_ns"]!=native.metadata["tof_timestamp_ns"]
                || camera.size()!=QSize(Width,Height) || input!=camera || !nativeOk
                || native.samples!=tof.samples || native.sensorXyz!=tof.sensorXyz
                || n<0 || fit["valid_pixels"]!=n || id<=previousId
                || raw.size()!=QSize(2304,1296) || controller.monocularDisplay()
                || m["fusion_alignment"]!=(controller.fusionUnitEnabled() && m["sensor_fov_correction"]==14?"local_edge_fit":"sdk_reference")
                || !controller.tofProjectionOffset().isNull()) {
                ok=false;
                item["bad_frame"]=selectFields(m);
                item["bad_counts"]=QJsonArray{n,int(video.size()),int(measurements.size()),int(raw.width()),
                    int(native.samples.size()),int(native.sensorXyz.size())};
                return;
            }
            previousId=id;
            if (sample.depth.isEmpty() || (n>0 && sample.metadata["assist_fusion"].toObject()["valid_pixels"]==0))
                sample={raw,camera,depth,tof,m};
            frames.append(QJsonObject{{"received_ms",received},{"frame",id},{"tof",seq},{"valid",n},
                {"points",m["fusion_points"]},{"supported",fit["supported_pixels"]},{"reuse",m["tof_reused"]},
                {"worker_ms",m["assist_inference_ms"]},{"age_ms",m["assist_frame_age_ms"]},
                {"tof_age_ms",m["assist_measurement_age_ms"]},{"delta_ms",m["pair_delta_ms"]},
                {"uncertainty_ms",m["pair_clock_uncertainty_ms"]}});
        });
        const bool selectedOk=choose(p.id);
        item["selected"]=selectedOk;
        item["cleared_before_next_frame"]=widget.snapshot().metresFloat32LE.isEmpty();
        ok=ok && selectedOk && item["cleared_before_next_frame"].toBool();
        if (ok && runs.isEmpty()) controller.start();
        if (ok) waitFor(22000+target*160,[&]{return !ok || (frames.size()>=target && !controller.busy()
            && !controller.imagingSwitchActive() && combo->isEnabled() && showRgb->isEnabled());});
        item["rgb_frames"]=rgbCount;
        item["native_frames"]=tofCount;
        item["frames"]=frames;
        const auto caps=sdk->motion()->deviceCapabilities();
        item["mount"]=int(caps.tof_mount_degrees);
        item["mount_source"]=int(caps.mount_source);
        item["active_sync_hz"]=sdk->activeSyncHz();
        item["state"]=controller.stateText();
        item["status"]=controller.assistDepthInfoText();
        item["last_source"]=selectFields(controller.metadata());
        if (!measurements.isEmpty()) {
            const auto &last=measurements.last();
            item["native"]=selectFields(last.metadata);
            item["xyz_count"]=int(last.sensorXyz.size());
        }
        const auto frozen=widget.snapshot();
        const bool ui=showRgb->isEnabled() && showPoints->isEnabled() && saveButton->isEnabled()
            && mono->isHidden() && !offset->isHidden() && offset->isEnabled() && !controller.imagingSwitchActive()
            && unit->isHidden()!=controller.fusionUnitAvailable() && unit->isChecked()==controller.fusionUnitEnabled()
            && p.matchesResult(frozen.metadata) && frozen.depthImage.size()==QSize(Width,Height)
            && frozen.cameraImage.size()==QSize(Width,Height) && validPixels(frozen.metresFloat32LE,p)>=0;
        item["widget_snapshot"]=ui;
        const bool sameRgb=!sample.raw.isNull() && rectify(sample.raw,window(sample.metadata))==sample.rgb;
        item["same_rgb"]=sameRgb;
        ok=ok && frames.size()>=target && ui && sameRgb && (hz.isEmpty() || hz.toInt()==sdk->activeSyncHz());
        if (ok && save) {
            const QDir folder(out.filePath(name));
            ok=out.mkdir(name) && sample.save(folder) && widget.grab().save(folder.filePath("depth_ui.png"));
            showPoints->click();
            ok=ok && showPoints->isChecked() && widget.grab().save(folder.filePath("points_ui.png"));
            showPoints->click();
            showRgb->click();
            ok=ok && showRgb->isChecked() && widget.grab().save(folder.filePath("rgb_ui.png"));
            showRgb->click();
        }
        if (ok && save) {
            const bool verified=savedFrameMatches(frozen,p);
            item["saved_frame_roundtrip"]=verified;
            ok=ok && verified;
        }
        if (ok) {
            const bool verified=cloudMatches(cloud,*depthPoints,frozen);
            item["cloud_backprojection"]=verified;
            item["cloud_points"]=depthPoints->count();
            ok=ok && verified;
        }
        item["ok"]=ok;
        runs.append(item);
        report["runs"]=runs;
        if (!writeFile(out.filePath("progress.json"),QJsonDocument(report).toJson()) || !ok) {ok=false;break;}
    }
    if (ok) {
        // Exercise the real controls in the isolated settings store. No mode switch or camera write.
        const auto changed=[&](bool adjusted,QPoint offsetPx) {
            if (!widget.snapshot().metresFloat32LE.isEmpty() || depthPoints->count()) return false;
            return waitFor(7000,[&]{
                const auto snap=widget.snapshot();
                const auto &m=snap.metadata;
                return Profiles[stages().last()].matchesResult(m) && !snap.metresFloat32LE.isEmpty()
                    && window(m)==(adjusted?OverlapWindow:QPoint{}) && point(m[Manual])==offsetPx
                    && (m["fusion_alignment"]=="local_edge_fit")==adjusted;
            });
        };
        const bool initial=controller.fusionUnitEnabled();
        if (initial) {
            unit->click();
            ok=ok && !unit->isChecked() && changed(false,{});
            report["reference_verified"]=ok;
        }
        if (ok) {
            right->click();
            const auto applied=controller.tofProjectionOffset();
            ok=ok && applied.manhattanLength()==1 && changed(false,applied);
            report["nudge_verified"]=ok;
            reset->click();
            ok=ok && controller.tofProjectionOffset().isNull() && changed(false,{});
            report["reset_verified"]=ok;
        }
        if (initial && !unit->isChecked()) {
            unit->click();
            ok=ok && unit->isChecked() && changed(true,{});
            report["unit_restored"]=ok;
        }
        // The original suite ends on 48x32. The comparison ends on 16x16,
        // so returning to the native scheme also restarts synchronized capture.
        QElapsedTimer restoreClock;
        restoreClock.start();
        const bool selectedNative=choose(original);
        const bool restored=selectedNative && waitFor(uni16()?36000:16000,[&]{
            return !controller.imagingSwitchActive() && !controller.busy() && !controller.hostHdAssist()
                && widget.snapshot().depthImage.size()==QSize(48,32);
        });
        report["native_selected"]=selectedNative;
        report["native_return_ms"]=restoreClock.elapsed();
        report["native_switch"]=controller.imagingSwitchDiagnostics();
        report["returned_to_native"]=restored;
        ok=ok && restored;
    }
    controller.stop();
    const bool stopped=waitFor(30000,[&]{return sdk->userStopped() && !sdk->busy() && !sdk->motion()->draining();})
        && sdk->captureStatus()==DepthSdkClient::CaptureStatus::Stopped && controller.userStopped();
    report["stopped"]=stopped;
    return ok && stopped && registered();
}
}

int runDepthorOfflineTest(const QString &reportPath,const QStringList &archives) {
    const auto folder=QFileInfo(reportPath).absolutePath();
    if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")!="1" || QFileInfo::exists(reportPath) || !QDir().mkpath(folder)) return 3;
    QJsonObject report{{"live",false},{"synthetic",archives.isEmpty()},{"synthetic_pair_clock",true}};
    bool pass=false;
    try { pass=offline(QDir(folder),report,&archives); }
    catch (const std::exception &e) { report["error"]=QString::fromUtf8(e.what()); }
    report["ok"]=pass;
    return writeFile(reportPath,QJsonDocument(report).toJson()) && pass?0:1;
}

int runFusion640Validation(const QString &reportPath,bool hardware) {
    const auto folder=QFileInfo(reportPath).absolutePath();
    if (QFileInfo::exists(reportPath) || !QDir().mkpath(folder)) return 3;
    QJsonObject report{{"live",hardware},{"synthetic",!hardware}};
    report["uni16"]=uni16();
    bool pass=false;
    try {
        if (!hardware && qEnvironmentVariable("DCTS_DEPTHOR_CLIP_TEST")=="1") {
            if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")!="1"
                || qEnvironmentVariable("DCTS_FUSION_SAVE_FIXTURES")!="1") return 3;
            const QStringList synthetic;
            report["clip_test"]=true;
            report["synthetic_pair_clock"]=true;
            pass=offline(QDir(folder),report,&synthetic);
        } else pass=hardware?live(QDir(folder),report):offline(QDir(folder),report);
    }
    catch (const std::exception &e) { report["error"]=QString::fromUtf8(e.what()); }
    report["ok"]=pass;
    return writeFile(reportPath,QJsonDocument(report).toJson()) && pass?0:1;
}
