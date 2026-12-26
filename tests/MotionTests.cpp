#include "MotionTests.h"
#include "../AppEdition.h"
#include "../LanguageManager.h"
#include "../SensorMainWindow.h"
#include "../sensors/DepthSdkClient.h"
#include "../sensors/RvPointCloudCanvas.h"
#include "../sensors/RvSessionController.h"
#include "../sensors/motion/MotionGeometry.h"
#include "../sensors/motion/MotionWindow.h"
#ifndef DCTS_CUSTOMER_BUILD
#include "../sensors/motion/MotionReview.h"
#endif
#include <QComboBox>
#include <QTableWidget>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace {
using namespace Motion;
using Check=std::function<void(const QString &,bool)>;
constexpr qint64 Second=1000000000;
struct FakeApi {
    QString calls;
    uint32_t modes=3;
    bool refuse=false;
    static FakeApi &of(CxwlDepthSession *s) {return *reinterpret_cast<FakeApi *>(s);}
    CxwlDepthSession *session() {return reinterpret_cast<CxwlDepthSession *>(this);}
    static CxwlDepthResult CXWL_DEPTH_CALL stop(CxwlDepthSession *s) {of(s).calls+="T";return CXWL_DEPTH_OK;}
    static CxwlDepthResult CXWL_DEPTH_CALL start(CxwlDepthSession *s) {of(s).calls+="S";return CXWL_DEPTH_OK;}
    static CxwlDepthResult CXWL_DEPTH_CALL caps(CxwlDepthSession *s,CxwlDepthMotionCapabilities *c) {
        of(s).calls+="C";
        if (c->size!=sizeof(*c)) return CXWL_DEPTH_INVALID_ARGUMENT;
        c->axes=6; c->batch_capacity=24; c->tick_bits=24; c->protocol_version=1; c->imu_modes=of(s).modes;
        c->accel_range_g=2; c->gyro_range_dps=250;
        return CXWL_DEPTH_OK;
    }
    static CxwlDepthResult CXWL_DEPTH_CALL options(CxwlDepthSession *s,const CxwlDepthMotionOptions *o) {
        of(s).calls+="O";
        return !of(s).refuse && o->size==sizeof(*o) && o->profile==CXWL_MOTION_IMU && o->queue_batches==128
            && o->reserved==0?CXWL_DEPTH_OK:CXWL_DEPTH_UNAVAILABLE;
    }
    static CxwlDepthResult CXWL_DEPTH_CALL subscribe(CxwlDepthSession *s,CxwlDepthImuCallback cb,void *u) {
        of(s).calls+="B";
        return cb && u==s?CXWL_DEPTH_OK:CXWL_DEPTH_INVALID_ARGUMENT;
    }
    static void CXWL_DEPTH_CALL receive(void *,const CxwlDepthImuBatch *) {}
    Motion::Startup::Api api() {return {stop,start,caps,options,subscribe};}
};

void startup(const Check &check) {
    using Phase=Startup::Phase;
    FakeApi fake;
    Startup state;
    auto *s=fake.session();
    CxwlDepthSessionStatus status{};
    auto advance=[&] { return state.advance(s,status,1,FakeApi::receive,s,fake.api()); };
    state.begin(s,true,fake.api());
    status.state=CXWL_DEPTH_STATE_STOPPED; status.busy=1;
    advance();
    check("MOTION_SAVED_WAIT_FOR_IDLE_STOP",state.pending() && fake.calls=="T");
    status.busy=0; advance(); advance();
    check("MOTION_SAVED_CONFIGURE_SUBSCRIBE_BEFORE_START",state.phase()==Phase::Active && fake.calls=="TCOBS"
        && state.supports(1) && state.supports(2) && !state.supports(5) && !state.supports(0));
    fake={}; state.begin(s,false,fake.api()); advance();
    check("MOTION_USB_DOES_NOT_ABORT_ENROLLMENT",fake.calls.isEmpty() && state.pending());
    status.state=CXWL_DEPTH_STATE_STREAMING; advance(); advance();
    check("MOTION_USB_ONE_STOP_AFTER_READY",fake.calls=="CT" && state.phase()==Phase::WaitStopped);
    status.state=CXWL_DEPTH_STATE_STOPPED; advance();
    check("MOTION_USB_REVALIDATE_THEN_START",fake.calls=="CTCOBS" && state.phase()==Phase::Active);
    fake={}; fake.modes=0; state.begin(s,true,fake.api()); advance();
    check("MOTION_OLD_SERVICE_SAVED_RGB_TOF_FALLBACK",fake.calls=="TCS" && state.phase()==Phase::Unsupported);
    fake.calls.clear(); status.state=CXWL_DEPTH_STATE_STREAMING;
    state.begin(s,false,fake.api()); advance();
    check("MOTION_OLD_SERVICE_USB_NO_RESTART",fake.calls=="C" && state.phase()==Phase::Unsupported);
    fake={}; fake.refuse=true; status.state=CXWL_DEPTH_STATE_STOPPED;
    state.begin(s,true,fake.api());
    check("MOTION_OPTION_ERROR_NO_UNCONFIGURED_STREAM",advance()!=CXWL_DEPTH_OK && fake.calls=="TCO" && state.phase()==Phase::Failed);
    fake={}; state.begin(s,true,fake.api()); state.cancel(); advance();
    check("MOTION_STOP_CANCELS_PENDING_START",fake.calls=="T" && !state.pending());
}

double rotationError(QQuaternion a,QQuaternion b) {
    const auto d=(a.conjugated()*b).normalized();
    return 114.591559*std::atan2(d.vector().length(),std::abs(d.scalar()));
}

void data(const Check &check) {
    Demo demo;
    auto rgb=demo.next(), tof=demo.next(), imu=demo.next();
    check("MOTION_DEMO_OWNED_RGB_TOF_IMU",rgb.valid() && tof.valid() && imu.valid()
          && rgb.stream==Stream::Rgb && tof.stream==Stream::Tof && imu.samples.size()==24);
    auto generation=imu.generation.toUtf8();
    CxwlDepthImuBatch batch{};
    batch.size=sizeof(batch); batch.count=uint32_t(imu.samples.size()); batch.samples=imu.samples.constData();
    batch.fifo_done_ns=imu.sourceNs; batch.session_epoch=1; batch.capture_generation_utf8=generation.constData();
    batch.imu_epoch=1; batch.first_sequence=1;
    auto copied=Packet::fromImu(batch,1);
    imu.samples.front().sequence=1234; generation.fill('x');
    check("MOTION_BORROWED_BATCH_AND_GENERATION_COPIED",copied.valid() && copied.samples.front().sequence==1
          && copied.generation==rgb.generation && copied.sourceNs!=copied.samples.front().timestamp_ns);
    batch.count=25;
    check("MOTION_REJECT_OVERSIZE_BATCH",!Packet::fromImu(batch,1).valid());
    auto bad=copied; bad.samples[2].gyro_rad_s[1]=std::numeric_limits<float>::quiet_NaN();
    check("MOTION_REJECT_NONFINITE_SAMPLES",!bad.valid());
    bad=copied; bad.samples[2].latest_ns=1;
    check("MOTION_REJECT_IMPOSSIBLE_INTERVAL",!bad.valid());
    auto image=[](const QByteArray &bytes,uint32_t format,uint32_t stride) {
        CxwlDepthImage im{}; im.data=bytes.constData(); im.width=48; im.height=32;
        im.pixel_format=format; im.row_stride_bytes=stride; im.byte_count=uint64_t(bytes.size()); return im;
    };
    CxwlDepthFrameEx ex{}; ex.size=sizeof(ex); ex.frame.size=sizeof(ex.frame); ex.frame.stream=CXWL_DEPTH_STREAM_DEPTH;
    ex.frame.coordinate=CXWL_DEPTH_COORDINATE_SENSOR_RADIAL; ex.frame.mode=1;
    ex.frame.sequence=ex.frame.session_epoch=1; ex.frame.timestamp_ns=tof.sourceNs;
    ex.frame.clock_domain=CXWL_DEPTH_CLOCK_BOARD_MONOTONIC;
    generation=tof.generation.toUtf8(); ex.frame.capture_generation_utf8=generation.constData();
    ex.frame.image=image(tof.radial,CXWL_DEPTH_PIXEL_F32_LE,192);
    ex.snr=image(tof.snr,CXWL_DEPTH_PIXEL_U8,48); ex.valid_mask=image(tof.mask,CXWL_DEPTH_PIXEL_U8,48);
    auto pointFrame=ex.frame;
    pointFrame.stream=CXWL_DEPTH_STREAM_POINT_CLOUD;
    pointFrame.coordinate=CXWL_DEPTH_COORDINATE_SENSOR_XYZ;
    pointFrame.image=image(tof.xyz,CXWL_DEPTH_PIXEL_XYZ_F32_LE,576);
    auto borrowed=Packet::fromImage(ex.frame);
    check("MOTION_NATIVE_XYZ_WITH_SAME_FRAME_QUALITY",borrowed.setTof(ex,tof.radial,pointFrame)
          && borrowed.xyz==tof.xyz && borrowed.mask==tof.mask && borrowed.snr==tof.snr);
    pointFrame.timestamp_ns++;
    check("MOTION_REFUSE_MIXED_TOF_XYZ",!borrowed.setTof(ex,tof.radial,pointFrame));
    const auto ref=CameraModel::reference();
    const auto uv=ref.pixel(ref.toCamera({0,0,1}));
    check("MOTION_SDK_REFERENCE_PROJECTION",ref.valid && QLineF(uv,QPointF(1256.623857,687.355004)).length()<.002);
    const auto points=cloud(tof);
    const auto plane=fitPlane(points);
    const auto boxes=findTargets(points,plane,48);
    check("MOTION_PLANE_EXCLUDES_INVALID_AND_RAISED_TARGETS",points.size()==1521 && plane.inliers>1100
          && plane.rms<.001 && std::abs(plane.intercept-.86f)<.002f && plane.normal.z()<-.999);
    bool heights=boxes.size()==3;
    for (const float value:{.125f,.082f,.055f}) {
        const auto match=std::find_if(boxes.begin(),boxes.end(),[value](const Target &t){return std::abs(t.thickness-value)<.003;});
        heights &= match!=boxes.end() && match->count>=6 && match->width>match->height && match->width<.20f;
    }
    check("MOTION_THREE_COMPONENTS_METRIC_HEIGHT_AND_SPAN",heights);
    check("MOTION_NO_PLANE_OR_TARGET_ON_EMPTY_FRAME",!fitPlane({}).valid() && findTargets(points,{},48).isEmpty());
    Session pair(Session::Source::Simulation);
    pair.push(rgb); pair.push(tof);
    check("MOTION_NO_RECORDING_WITHOUT_ALL_THREE_STREAMS",!pair.tripleReady());
    pair.push(copied);
    check("MOTION_MATCH_CALLBACKS_NOT_MIXED_CLOCK_DOMAINS",pair.tripleReady() && pair.pairedVideo().sequence==1
          && rgb.sourceNs-tof.sourceNs>60*Second);
    auto old=tof; old.sourceNs+=200000000; old.arrivalNs+=200000000; ++old.sequence;
    pair.push(old);
    check("MOTION_EXPIRED_PAIR_CLEARED",!pair.pairedVideo().sequence);
    auto wrong=rgb; wrong.generation="foreign"; ++wrong.sequence;
    check("MOTION_REJECT_CROSS_CAPTURE_AND_DUPLICATE",!pair.push(wrong) && !pair.push(rgb) && !pair.push(copied));
    wrong.sessionEpoch=2;
    check("MOTION_GENERATION_CHANGE_CLEARS_HISTORY",pair.push(wrong) && !pair.depth().sequence && !pair.samplesReceived());
    const auto q=QQuaternion::fromEulerAngles(17.f,43.f,-81.f);
    auto mount=solveMount(q.conjugated().rotatedVector({0,-9.80665f,0}),q.conjugated().rotatedVector({0,0,9.80665f}));
    check("MOTION_TWO_STATIC_POSES_RECOVER_CHIP_TO_OPTICAL",mount && rotationError(*mount,q)<.01);
    check("MOTION_REFUSE_PARALLEL_AND_DYNAMIC_AXES",!solveMount({0,-9.8f,0},{0,-9.8f,0}) && !solveMount({0,-3,0},{0,0,9.8f}));
}
bool drain(Session &session) {
    session.stopRecording();
    QElapsedTimer clock; clock.start();
    while (session.draining() && clock.elapsed()<15000) QThread::msleep(3);
    return !session.recorder().open();
}

QJsonObject manifest(const QString &dir) {
    QFile f(QDir(dir).filePath("session.json"));
    return f.open(QIODevice::ReadOnly)?QJsonDocument::fromJson(f.readAll()).object():QJsonObject{};
}
void attitude(const Check &check) {
    Demo demo;
    Session motion(Session::Source::Simulation);
    auto nextImu=[&] {
        for (;;) {
            auto p=demo.next();
            if (p.stream==Stream::Imu) return p;
        }
    };
    auto p=nextImu();
    for (auto &s:p.samples) s.flags=CXWL_IMU_TIME_WARMUP;
    motion.push(p);
    check("MOTION_NO_INTEGRATION_DURING_WARMUP",!motion.pose().valid && motion.attitude().invalidTimes()==24);
    while (demo.nextNs()<270000000) motion.push(nextImu());
    check("MOTION_STARTUP_REQUIRES_STILLNESS",!motion.pose().valid);
    while (demo.nextNs()<500000000) motion.push(nextImu());
    const auto pose=motion.pose();
    check("MOTION_GRAVITY_AND_BIAS_AFTER_REST",pose.valid && pose.stationary && std::abs(pose.roll())<.1
          && std::abs(pose.pitch())<.1 && (motion.attitude().bias()-QVector3D(.002f,-.003f,.0015f)).length()<.0002f);
    check("MOTION_POSE_TIME_AND_IDENTITY_GATE",motion.poseAt(p.generation,pose.boardNs-30000000)
          && !motion.poseAt("wrong",pose.boardNs) && !motion.poseAt(p.generation,pose.boardNs+51000000)
          && !motion.poseAt(p.generation,0));
    p=nextImu(); p.missing=31; p.discontinuity=CXWL_IMU_PIPE_GAP;
    motion.push(p);
    check("MOTION_GAP_RESETS_INTEGRATOR_AND_HISTORY",!motion.pose().valid && motion.missingSamples()==31
          && !motion.levelAt(p.generation,pose.boardNs) && motion.attitude().resets()==1);
    for (int i=0;i<27;++i) motion.push(nextImu());
    check("MOTION_REACQUIRE_AFTER_GAP",motion.pose().valid);
    p=nextImu(); p.samples.back().gyro_rad_s[0]=5;
    motion.push(p);
    check("MOTION_SATURATION_SUSPENDS_POSE",!motion.pose().valid && motion.pose().saturated);
    for (int i=0;i<26;++i) motion.push(nextImu());
    p=nextImu(); ++p.imuEpoch;
    motion.push(p);
    check("MOTION_EPOCH_CHANGE_REQUIRES_REINITIALISATION",!motion.pose().valid);
    Session stale(Session::Source::Camera);
    stale.push(p); stale.refresh();
    check("MOTION_STALE_LIVE_PACKET_NOT_DISPLAYED",!stale.imuFresh() && !stale.levelAt(p.generation,p.sourceNs));
}

void recording(const Check &check,const QString &path) {
    QTemporaryDir temp(QFileInfo(path).absolutePath()+"/motion-XXXXXX");
    check("MOTION_RECORDING_TEMPORARY_FOLDER",temp.isValid());
    if (!temp.isValid()) return;
    Session s(Session::Source::Simulation);
    QString error;
    check("MOTION_NOT_READY_CANNOT_CREATE_RECORDING",!s.startRecording(temp.path(),false,error) && !error.isEmpty());
    Demo demo;
    while (demo.nextNs()<=450000000) s.push(demo.next());
    const auto seed=s.pose();
    bool started=s.startRecording(temp.path(),true,error);
    check("MOTION_START_LOSSLESS_AND_LOCK_MOUNT",started && !s.setCalibration(QQuaternion()));
    if (!started) return;
    QVector<Packet> data;
    while (demo.nextNs()<=675000000) {
        auto p=demo.next();
        if (p.stream==Stream::Rgb) p.rgb=p.rgb.scaled(81,45); // non-aligned row stride
        data.push_back(p);
        s.push(p);
    }
    auto dir=s.recorder().directory();
    check("MOTION_DRAIN_WRITES_ALL_PACKETS",drain(s) && s.recorder().error().isEmpty()
          && manifest(dir)["status"]=="complete" && manifest(dir)["events"].toInt()==data.size());
    Reader reader;
    const bool opened=reader.open(dir,error);
    bool identical=opened && reader.size()==data.size();
    for (int i=0;i<data.size() && identical;++i) {
        Packet p;
        const auto &a=data[i];
        identical=reader.read(i,p,error) && p.sequence==a.sequence && p.arrivalNs==a.arrivalNs && p.sourceNs==a.sourceNs
            && p.stream==a.stream && p.generation==a.generation && p.sessionEpoch==a.sessionEpoch && p.mode==a.mode
            && p.rgb==a.rgb && p.xyz==a.xyz && p.radial==a.radial && p.snr==a.snr && p.mask==a.mask
            && p.samples.size()==a.samples.size() && (p.samples.isEmpty() ||
                !std::memcmp(p.samples.constData(),a.samples.constData(),p.samples.size()*sizeof(CxwlDepthImuSample)));
    }
    check("MOTION_LOSSLESS_ROUNDTRIP_ALL_CLOCKS_BYTES_AND_STRIDES",identical);
    check("MOTION_SNAPSHOT_SEEDS_MIDSTREAM_PLAYBACK",opened && reader.info().initial.valid()
          && reader.info().initial.boardNs==seed.boardNs && rotationError(reader.info().initial.orientation,seed.orientation)<.001);
    reader.close();
    QFile imu(dir+"/imu.bin");
    const bool truncate=imu.open(QIODevice::ReadWrite) && imu.resize(imu.size()-1);
    imu.close();
    check("MOTION_REJECT_PARTIAL_PAYLOAD",truncate && !reader.open(dir,error));
    check("MOTION_REJECT_UNEXPECTED_NAMES",!reader.open(dir+"/frames.jsonl",error));
    s.startRecording(temp.path(),false,error);
    const auto gapDir=s.recorder().directory();
    bool flagged=false;
    while (demo.nextNs()<900000000) {
        auto p=demo.next();
        if (p.stream==Stream::Imu && !flagged) { p.discontinuity=CXWL_IMU_SOURCE_GAP; p.missing=4; flagged=true; }
        s.push(p);
    }
    check("MOTION_DISTINCT_FOLDERS_AND_FLAGGED_GAPS",drain(s) && dir!=gapDir && manifest(gapDir)["status"]=="gaps"
          && reader.open(gapDir,error) && reader.info().gaps);
    reader.close();
    QFile meta(gapDir+"/session.json");
    auto json=manifest(gapDir); json["imu_count"]=42;
    const bool edited=meta.open(QIODevice::WriteOnly) && meta.write(QJsonDocument(json).toJson())>0;
    meta.close();
    check("MOTION_REJECT_TRAILER_COUNT_MISMATCH",edited && !reader.open(gapDir,error));
    s.startRecording(temp.path(),false,error);
    s.push(demo.next());
    check("MOTION_EARLY_STOP_MARKED_INCOMPLETE",drain(s) && !s.recorder().error().isEmpty()
          && manifest(s.recorder().directory())["status"]=="incomplete"
          && !reader.open(s.recorder().directory(),error));
    Recorder rec;
    rec.start(temp.path(),s.info(),error);
    auto changed=data.front(); ++changed.sessionEpoch;
    const bool rejected=!rec.submit(changed);
    rec.join();
    check("MOTION_REFUSE_CAPTURE_CHANGE_DURING_RECORDING",rejected && !rec.error().isEmpty());
}
bool waitForSeek(Player *player) {
    QElapsedTimer timeout; timeout.start();
    while (player->seeking() && timeout.elapsed()<6000) {
        QApplication::processEvents();
        QThread::msleep(1);
    }
    QApplication::processEvents();
    return !player->seeking();
}
void demoAndReplay(const Check &check,LanguageManager &language,const QString &path) {
    const auto original=language.language();
    language.setLanguage(LanguageManager::Language::English,false);
    Window w;
    w.player()->pause(true);
    w.show();
    auto *player=w.player();
    auto *s=w.session();
    auto *tabs=w.findChild<QTabWidget *>("motionTabs");
    auto *record=w.findChild<QPushButton *>("motionRecord");
    auto *overlay=w.findChild<QWidget *>("motionRgbOverlay");
    auto *canvas=w.findChild<RvPointCloudCanvas *>("motionCloud");
    auto *clear=w.findChild<QPushButton *>("motionResume");
    auto *level=w.findChild<QCheckBox *>("motionLevelCloud");
    auto *readout=w.findChild<QLabel *>("motionReadout");
    QApplication::processEvents();
    const bool ui=tabs && record && overlay && canvas && clear && level && readout;
    check("MOTION_OFFLINE_CONTROLS_NO_HARDWARE",ui && !record->isEnabled() && player && player->paused()
          && s->source()==Session::Source::Simulation && s->info().simulated);
    if (!ui) { language.setLanguage(original,false); return; }
    QString error;
    while (player->positionNs()<500000000 && player->step()) {}
    s->refresh();
    const auto begin=s->video().sequence;
    bool ok=s->startRecording(QFileInfo(path).absolutePath(),false,error);
    check("MOTION_DEMO_RECORD_STARTED",ok);
    if (!ok) { language.setLanguage(original,false); return; }
    const auto root=s->recorder().directory();
    QElapsedTimer time; time.start();
    double peak=0, peakTilt=0;
    auto advance=[&](qint64 target) {
        while (ok && player->positionNs()<target && time.elapsed()<60000) {
            if (s->video().sequence>begin+s->recorder().count(Stream::Rgb)+12) {
                if (!s->recorder().writing()) { ok=false; break; }
                QThread::msleep(1); continue;
            }
            ok=player->step() && s->pose().valid;
            const double t=s->pose().boardNs*1.e-9-1.;
            peak=std::max(peak,rotationError(s->pose().orientation,Demo::orientation(t)));
            peakTilt=std::max(peakTilt,std::abs(s->pose().roll()));
        }
        s->refresh();
        return ok && player->positionNs()>=target;
    };
    advance(7050000000);
    const auto pose=s->pose();
    const auto leveling=s->levelAt(s->depth().generation,s->depth().sourceNs);
    const auto ground=-Demo::orientation(s->depth().sourceNs*1.e-9-1).conjugated().rotatedVector({0,-1,0});
    check("MOTION_GRAVITY_LEVELS_DISPLAY_AFTER_REFLECTION",leveling &&
          (leveling->rotatedVector(ground)-QVector3D(0,1,0)).length()<.025);
    const auto current=QFileInfo(path).absolutePath();
    const auto image=[&](const QString &name){
        QApplication::processEvents();
        return w.grab().save(current+"/motion-"+name+".png");
    };
    check("MOTION_ENGLISH_LIVE_INSTRUMENT",tabs->tabText(0)=="Orientation and level" && image("pose-en"));
    language.setLanguage(LanguageManager::Language::SimplifiedChinese,false);
    QApplication::processEvents();
    check("MOTION_CHINESE_OFFLINE_INSTRUMENT",tabs->tabText(0)==QStringLiteral("姿态与水平仪")
          && image("pose-zh"));
    tabs->setCurrentIndex(1); QApplication::processEvents();
    const auto before=s->depth().xyz;
    const auto target=canvas->property("cameraTarget"); const auto yaw=canvas->property("orbitYaw");
    const auto tilted=canvas->grabFramebuffer();
    check("MOTION_LEVELLED_CLOUD_VISIBLE",!canvas->levelRotation().isIdentity() && image("cloud-zh"));
    level->click();
    check("MOTION_LEVEL_TOGGLE_PRESERVES_RAW_POINTS_AND_ORBIT",canvas->levelRotation().isIdentity()
          && before==s->depth().xyz && target==canvas->property("cameraTarget") && yaw==canvas->property("orbitYaw")
          && canvas->grabFramebuffer()!=tilted);
    level->click();
    const auto points=cloud(s->depth());
    const auto pick=[&](int cell) {
        const auto p=std::find_if(points.begin(),points.end(),[=](const Point &v){return v.cell==cell;});
        if (p==points.end()) return false;
        const auto size=QSizeF(2304,1296).scaled(overlay->size(),Qt::KeepAspectRatioByExpanding);
        const auto pos=QPointF((overlay->width()-size.width())*.5+p->uv.x()*size.width(),
                               (overlay->height()-size.height())*.5+p->uv.y()*size.height());
        if (!overlay->rect().contains(pos.toPoint())) return false;
        QMouseEvent event(QEvent::MouseButtonPress,pos,overlay->mapToGlobal(pos),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(overlay,&event);
        return true;
    };
    bool measured=pick(14*48+19) && clear->isEnabled();
    advance(7300000000);
    measured=measured && pick(19*48+24) && readout->text().contains(QStringLiteral("A–B"));
    check("MOTION_TWO_PICKS_FREEZE_ONE_FRAME",measured && image("measure-zh"));
    clear->click();
    check("MOTION_CLEAR_RETURNS_TO_CURRENT_CAPTURE",!clear->isEnabled() && !readout->text().contains(QStringLiteral("A–B")));
    tabs->setCurrentIndex(2);
    check("MOTION_RECORDING_SCREEN",image("record-zh"));
    const bool complete=advance(16500000000);
    const auto finalPose=s->pose(); const auto lastDepth=s->depth();
    const bool saved=drain(*s);
    const auto meta=manifest(root);
    check("MOTION_TRAJECTORY_PEAK_ERROR_UNDER_ONE_DEGREE",complete && peak<1. && peakTilt>18.);
    check("MOTION_SIMULATED_SESSION_MANIFEST",saved && s->recorder().error().isEmpty()
          && meta["status"]=="complete" && meta["simulated"].toBool() && !meta["hardware_synchronized"].toBool(true)
          && meta["rgb_count"].toInt()>=479 && meta["tof_count"].toInt()>=239 && meta["imu_count"].toInt()>=27480);
    const auto stats=QJsonObject{{"recording",QFileInfo(root).fileName()},{"peak_attitude_error_deg",peak},
        {"peak_roll_deg",peakTilt},{"seconds",meta["elapsed_ns"].toDouble()/1.e9},
        {"roll_deg_at_capture",pose.roll()},{"pitch_deg_at_capture",pose.pitch()},{"yaw_deg_at_capture",pose.heading()}};
    QFile metrics(current+"/motion-metrics.json");
    check("MOTION_TRAJECTORY_METRICS",metrics.open(QIODevice::WriteOnly) && metrics.write(QJsonDocument(stats).toJson())>0);
    metrics.close();
    tabs->setCurrentIndex(0);
    const bool opened=w.play(root+"/session.json"); player->pause(true);
    check("MOTION_PLAYBACK_READ_ONLY",opened && s->source()==Session::Source::Playback && !record->isEnabled()
          && !s->startRecording(current,false,error));
    bool played=opened;
    while (played && !player->ended()) played=player->step();
    s->refresh();
    check("MOTION_REPLAY_PRESERVES_POSE_AND_METRIC_DATA",played && player->ended() && s->pose().valid
          && rotationError(finalPose.orientation,s->pose().orientation)<.002 && s->depth().xyz==lastDepth.xyz
          && s->depth().sourceNs==lastDepth.sourceNs && s->depth().snr==lastDepth.snr && !s->video().rgb.isNull());
    check("MOTION_PLAYBACK_SCREEN",image("replay-zh"));
    if (opened) {
        player->restart(); player->pause(true);
        check("MOTION_RESTART_CLEARS_ALL_PREVIOUS_STREAMS",!s->samplesReceived() && !s->depth().sequence
              && !s->video().sequence && player->positionNs()==0 && !player->ended());
        while (player->positionNs()<6*Second && player->step()) {}
        auto previous=s->pose();
        const auto beforeSeek=s->depth();
        const auto targetTime=player->positionNs();
        player->seek(10500000000);
        const bool forward=waitForSeek(player) && s->depth().sequence>beforeSeek.sequence && player->paused();
        player->seek(targetTime);
        check("MOTION_SEEK_REBUILDS_IMU_AND_PAIR_IN_BOTH_DIRECTIONS",forward && waitForSeek(player)
              && s->depth().sequence==beforeSeek.sequence && s->depth().xyz==beforeSeek.xyz
              && !s->pairedVideo().rgb.isNull() && s->pose().valid
              && rotationError(previous.orientation,s->pose().orientation)<.001);
        player->stepDepth(1);
        const bool stepped=waitForSeek(player) && s->depth().sequence==beforeSeek.sequence+1;
        player->stepDepth(-1);
        check("MOTION_PAUSED_STEP_BY_DEPTH_FRAME",stepped && waitForSeek(player)
              && s->depth().sequence==beforeSeek.sequence && player->paused());
        previous=s->pose();
        s->zeroHeading();
        check("MOTION_YAW_ZERO_PRESERVES_GRAVITY",std::abs(previous.heading())>.5 && std::abs(s->pose().heading())<.05
              && std::abs(previous.pitch()-s->pose().pitch())<.05 && std::abs(previous.roll()-s->pose().roll())<.05);
        w.resize(760,550);
        check("MOTION_COMPACT_LAYOUT",image("compact-zh") && w.width()<=770 && w.height()<=570);
    }
#ifndef DCTS_CUSTOMER_BUILD
    auto *review=w.findChild<Review *>();
    auto *selector=w.findChild<QComboBox *>("motionReviewMode");
    check("MOTION_OFFLINE_ANALYSIS_TAB",review && tabs->count()==4 && selector && selector->count()==4);
    auto result=qEnvironmentVariable("CXWL_MOTION_REVIEW_DIR");
    auto source=qEnvironmentVariable("CXWL_MOTION_RECORDING_DIR");
    if (!result.isEmpty() || !source.isEmpty()) {
        const auto manifest=QDir(result).filePath("analysis.json");
        Analysis lab;
        check("MOTION_ANALYSIS_REJECTS_WRONG_RECORDING",!lab.open(root+"/session.json",manifest));
        const bool linked=lab.open(QDir(source).filePath("session.json"),manifest);
        const auto row=lab.row(90);
        check("MOTION_ANALYSIS_SYNTHETIC_CLOSURE_AND_CANDIDATES",linked && lab.summary()["source_simulated"].toBool()
              && lab.summary()["inertial_edges"].toInt()>200 && lab.summary()["closure"].isObject()
              && !row["regions"].toArray().isEmpty() && lab.nearest(50000000000)==-1);
        check("MOTION_ANALYSIS_READ_BOUNDED_IMAGES_AND_NATIVE_SCAN",!lab.comparison(90).isNull()
              && !lab.depth(row["depth_keyframe"].toInt()).isNull() && lab.map().size()>5000);
        if (review && selector && linked && w.play(source)) {
            player->pause(true); player->seek(6000000000);
            w.resize(1060,745); tabs->setCurrentIndex(3);
            check("MOTION_LOAD_ATTACHED_ANALYSIS",waitForSeek(player) && review->load(manifest));
            for (int i=0;i<4;++i) {
                selector->setCurrentIndex(i);
                check(QString("MOTION_ANALYSIS_SCREEN_%1").arg(i),image(QString("lab%1-zh").arg(i)));
            }
            auto *table=review->findChild<QTableWidget *>();
            check("MOTION_ANALYSIS_DISPLAYS_SURFACE_TABLE",table && table->rowCount()>=2);
            selector->setCurrentIndex(0);
            w.resize(760,550);
            check("MOTION_LAB_COMPACT_LAYOUT",image("lab-compact-zh") && w.width()<801 && w.height()<590);
        } else check("MOTION_LOAD_ATTACHED_ANALYSIS",false);
    }
#endif
    w.close();
    language.setLanguage(original,false); QApplication::processEvents();
}
}

void runMotionTests(SensorMainWindow &window,LanguageManager &language,const QString &path,const Check &check) {
    auto *display=window.findChild<QAction *>("motionDisplayAction");
    auto *record=window.findChild<QAction *>("motionRecordingAction");
    if (AppEdition::Customer) {
        check("MOTION_CUSTOMER_RETAINS_RESTRICTED_MENUS",!display && !record); return;
    }
    check("MOTION_OFFLINE_GUARD",qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")=="1");
    if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")!="1") return;
    check("MOTION_SDK_VERSION_320",QString::fromLatin1(CXWL_DEPTH_VERSION)=="3.2.0");
    startup(check); data(check); attitude(check); recording(check,path);
    if (display) display->trigger();
    QApplication::processEvents();
    auto *view=window.findChild<Motion::Window *>("motionWindow");
    auto *tabs=view?view->findChild<QTabWidget *>("motionTabs"):nullptr;
    auto *start=view?view->findChild<QPushButton *>("motionCapture"):nullptr;
    check("MOTION_MENU_REUSES_ONE_STOPPED_SESSION",view && tabs && tabs->currentIndex()==0 &&
          view->session()==window.session()->depthSdk()->motion() && !view->player() && start && !start->isEnabled());
    if (record) record->trigger();
    check("MOTION_RECORD_MENU_AND_CLOUD_CONTROL",tabs && tabs->currentIndex()==2 &&
          window.findChild<QCheckBox *>("rvPointCloudAutoLevel") && window.session()->userStopped());
    if (view) view->close();
    demoAndReplay(check,language,path);
}
