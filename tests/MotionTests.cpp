#include "MotionTests.h"
#include "../AppEdition.h"
#include "../LanguageManager.h"
#include "../SensorMainWindow.h"
#include "../sensors/DepthSdkClient.h"
#include "../sensors/RvDtofCandidates.h"
#include <QJsonArray>
#include "../sensors/RvPointCloudCanvas.h"
#include "../sensors/RvSessionController.h"
#include "../sensors/motion/MotionGeometry.h"
#include "../sensors/motion/MotionWindow.h"
#include "../sensors/motion/MotionInstrument.h"
#include "../sensors/motion/MotionCalibrationDialog.h"
#ifndef DCTS_CUSTOMER_BUILD
#include "../sensors/motion/MotionCameraBody.h"
#include "../sensors/motion/MotionReview.h"
#include "../sensors/motion/MotionSlam.h"
#include "../sensors/motion/MotionSpatialView.h"
#endif
#include <QComboBox>
#include <QTableWidget>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QPainter>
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
    bool refuse=false, refuseCaps=false;
    int syncHz=0;
    CxwlDepthResult syncResult=CXWL_DEPTH_OK;
    static FakeApi &of(CxwlDepthSession *s) {return *reinterpret_cast<FakeApi *>(s);}
    CxwlDepthSession *session() {return reinterpret_cast<CxwlDepthSession *>(this);}
    static CxwlDepthResult CXWL_DEPTH_CALL stop(CxwlDepthSession *s) {of(s).calls+="T";return CXWL_DEPTH_OK;}
    static CxwlDepthResult CXWL_DEPTH_CALL start(CxwlDepthSession *s) {of(s).calls+="S";return CXWL_DEPTH_OK;}
    static CxwlDepthResult CXWL_DEPTH_CALL caps(CxwlDepthSession *s,CxwlDepthMotionCapabilities *c) {
        of(s).calls+="C";
        if (c->size!=sizeof(*c)) return CXWL_DEPTH_INVALID_ARGUMENT;
        if (of(s).refuseCaps) return CXWL_DEPTH_UNAVAILABLE;
        c->axes=6; c->batch_capacity=24; c->tick_bits=24; c->protocol_version=1; c->imu_modes=of(s).modes;
        c->accel_range_g=2; c->gyro_range_dps=250;
        return CXWL_DEPTH_OK;
    }
    static CxwlDepthResult CXWL_DEPTH_CALL configure(CxwlDepthSession *s,const CxwlDepthStreamOptions *o) {
        if (o->motion_profile==CXWL_MOTION_SYNC || o->motion_profile==CXWL_MOTION_SYNC_RGB30) {
            of(s).calls+="Y";
            of(s).syncHz=o->motion_profile==CXWL_MOTION_SYNC?15:30;
            if (o->size!=sizeof(CxwlDepthSyncOptions) || o->tof_index!=0 || o->mode!=1 || o->queue_batches!=256
                || reinterpret_cast<const CxwlDepthSyncOptions *>(o)->imu_max_hz!=0) return CXWL_DEPTH_INVALID_ARGUMENT;
            return of(s).syncResult;
        }
        of(s).calls+="O";
        const bool enabled=(of(s).modes & 1)!=0;
        return !of(s).refuse && o->size==sizeof(*o) && o->mode==1 && !o->tof_index
            && o->motion_profile==(enabled?CXWL_MOTION_IMU:CXWL_MOTION_OFF) && o->queue_batches==(enabled?256:0)
            ? CXWL_DEPTH_OK : CXWL_DEPTH_UNAVAILABLE;
    }
    static CxwlDepthResult CXWL_DEPTH_CALL subscribe(CxwlDepthSession *s,CxwlDepthImuCallback cb,void *u) {
        of(s).calls+="B";
        return cb && u==s?CXWL_DEPTH_OK:CXWL_DEPTH_INVALID_ARGUMENT;
    }
    static void CXWL_DEPTH_CALL receive(void *,const CxwlDepthImuBatch *) {}
    Motion::Startup::Api api() {return {stop,start,caps,configure,subscribe};}
};

void startup(const Check &check) {
    using Phase=Startup::Phase;
    FakeApi fake;
    Startup state;
    auto *s=fake.session();
    CxwlDepthSessionStatus status{};
    auto advance=[&] { return state.advance(s,status,1,FakeApi::receive,s,fake.api()); };
    state.begin(true);
    status.state=CXWL_DEPTH_STATE_STOPPED; status.busy=1;
    advance();
    check("MOTION_SAVED_WAIT_FOR_IDLE_STOP",state.pending() && fake.calls.isEmpty());
    status.busy=0; advance(); advance();
    check("MOTION_SAVED_CONFIGURE_SUBSCRIBE_BEFORE_START",state.phase()==Phase::Active && fake.calls=="COBS"
        && state.supports(1) && state.supports(2) && !state.supports(5) && !state.supports(0));
    fake={}; state.begin(false); advance();
    check("MOTION_USB_DOES_NOT_ABORT_ENROLLMENT",fake.calls.isEmpty() && state.pending());
    status.state=CXWL_DEPTH_STATE_STREAMING; advance(); advance();
    check("MOTION_USB_ONE_STOP_AFTER_READY",fake.calls=="CT" && state.phase()==Phase::WaitStopped);
    status.state=CXWL_DEPTH_STATE_STOPPED; advance();
    check("MOTION_USB_REVALIDATE_THEN_START",fake.calls=="CTCOBS" && state.phase()==Phase::Active);
    fake={}; fake.modes=0; state.begin(true); advance();
    check("MOTION_OLD_SERVICE_SAVED_RGB_TOF_FALLBACK",fake.calls=="COS" && state.phase()==Phase::Unsupported);
    fake.calls.clear(); status.state=CXWL_DEPTH_STATE_STREAMING;
    state.begin(false); advance();
    check("MOTION_OLD_SERVICE_USB_NO_RESTART",fake.calls=="C" && state.phase()==Phase::Unsupported);
    fake={}; fake.refuse=true; status.state=CXWL_DEPTH_STATE_STOPPED;
    state.begin(true);
    check("MOTION_OPTION_ERROR_NO_UNCONFIGURED_STREAM",advance()!=CXWL_DEPTH_OK && fake.calls=="CO" && state.phase()==Phase::Failed);
    fake={}; fake.refuseCaps=true; state.begin(true);
    check("MOTION_NO_START_ON_UNVERIFIED_DEVICE",advance()==CXWL_DEPTH_UNAVAILABLE && state.phase()==Phase::Failed
        && !state.supports(1) && fake.calls=="C");
    fake={}; fake.modes=2; state.begin(true);
    check("MOTION_DUAL_WHEN_CURRENT_MODE_NOT_SUPPORTED",advance()==CXWL_DEPTH_OK && state.phase()==Phase::Unsupported
        && !state.supports(1) && state.supports(2) && fake.calls=="COS");
    for (int hz:{15,30}) {
        fake={}; state.begin(true,hz);
        check("MOTION_SYNC_START_"+QString::number(hz),advance()==CXWL_DEPTH_OK && state.phase()==Phase::Active
              && fake.calls=="CYBS" && state.syncRgbHz()==hz && fake.syncHz==hz && !state.syncUnavailable());
    }
    fake={}; fake.syncResult=CXWL_DEPTH_UNAVAILABLE; state.begin(true,30);
    check("MOTION_SYNC_OLD_SERVICE_EXPLICIT_INDEPENDENT",advance()==CXWL_DEPTH_OK && state.phase()==Phase::Active
          && state.syncRgbHz()==0 && state.syncUnavailable() && fake.calls=="CYOBS");
    fake={}; fake.syncResult=CXWL_DEPTH_INVALID_ARGUMENT; state.begin(true,30);
    check("MOTION_SYNC_BAD_ARGUMENT_NO_START",advance()!=CXWL_DEPTH_OK && state.phase()==Phase::Failed && fake.calls=="CY");
    fake={}; fake.modes=0; state.begin(true,30);
    check("MOTION_SYNC_BASE_REMAINS_DUAL",advance()==CXWL_DEPTH_OK && state.phase()==Phase::Unsupported
          && !state.syncRgbHz() && !state.syncUnavailable() && fake.calls=="COS");
    fake={}; state.begin(true); state.cancel(); advance();
    check("MOTION_STOP_CANCELS_PENDING_START",fake.calls.isEmpty() && !state.pending());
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
    pointFrame.timestamp_ns=tof.sourceNs;
    ++ex.frame.sequence;
    check("MOTION_REFUSE_FOREIGN_QUALITY_FRAME",!borrowed.setTof(ex,tof.radial,pointFrame));
    --ex.frame.sequence;
    ex.frame.device_id_utf8="device-1"; pointFrame.device_id_utf8="device-2";
    check("MOTION_REFUSE_FOREIGN_CLOUD_DEVICE",!borrowed.setTof(ex,tof.radial,pointFrame));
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
    // fromImu stamps a real host callback. Replay it on the demo's arrival
    // timeline while keeping all three device/decode timestamps unchanged.
    copied.arrivalNs=imu.arrivalNs;
    pair.push(copied);
    check("MOTION_MATCH_CALLBACKS_NOT_MIXED_CLOCK_DOMAINS",pair.tripleReady() && pair.pairedVideo().sequence==1
          && rgb.sourceNs-tof.sourceNs>60*Second);
    Session delayed(Session::Source::Simulation);
    auto late=copied; late.arrivalNs=rgb.arrivalNs+500000000;
    check("MOTION_LATE_IMU_DOES_NOT_REVIVE_OLD_IMAGES",delayed.push(rgb) && delayed.push(tof)
          && delayed.push(late) && delayed.imuFresh() && !delayed.imagesFresh() && !delayed.tripleReady());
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
void multiPosition(const Check &check,LanguageManager &language,const QString &path) {
    constexpr float g=9.80665f;
    const QVector3D offset(-.2f,.13f,.35f), scale(1.f,.99f,1.002f), gyro(.028f,-.046f,-.005f);
    const auto mount=QQuaternion::fromEulerAngles(1.f,-2.f,179.f);
    QVector<RestSample> poses;
    for (const auto &axis:QVector<QVector3D>{{0,0,1},{0,0,-1},{0,-1,0},{0,1,0},{1,0,0},{-1,0,0}})
        poses.append({mount.conjugated().rotatedVector(g*axis)/scale+offset,gyro});
    for (const int count:{5,6}) {
        const auto fit=solveFaces(poses.first(count));
        check("MOTION_SOLVE_FACES_"+QString::number(count),fit && fit->correction.positions==count
              && (fit->correction.offset-offset).length()<.0001 && (fit->correction.scale-scale).length()<.0001
              && rotationError(fit->mount,mount)<.01 && verifyUpright(*fit,poses[2]) && !verifyUpright(*fit,poses[3]));
    }
    auto six=poses;
    six[4].force.setX((six[4].force.x()-offset.x())/1.04f+offset.x());
    six[5].force.setX((six[5].force.x()-offset.x())/1.04f+offset.x());
    const auto full=solveFaces(six);
    check("MOTION_SIX_FACES_FIT_SIDE_GAIN",full && std::abs(full->correction.scale.x()-1.04f)<.002f);
    auto recovery=[&](float turn,float vibration,bool calibrated) {
        Attitude sensor;
        if (calibrated && full) sensor.setMount(full->mount,full->correction);
        for (quint64 i=1;i<=1600;++i) {
            Packet p;
            p.generation="time-guard"; p.mode=1; p.sessionEpoch=p.imuEpoch=1; p.sequence=i;
            p.sourceNs=p.arrivalNs=Second+i*584000;
            CxwlDepthImuSample value{};
            value.flags=i==100?CXWL_IMU_TICK_REJECTED:CXWL_IMU_TIME_VALID;
            value.sequence=i; value.timestamp_ns=i==100?0:p.sourceNs;
            for (int k=0;k<3;++k) {
                value.gyro_rad_s[k]=gyro[k]; value.specific_force_m_s2[k]=poses[2].force[k];
            }
            value.gyro_rad_s[0]+=turn+vibration*(i%2?1.f:-1.f);
            p.samples.append(value);
            sensor.push(p);
        }
        return sensor;
    };
    const auto tilt=recovery(0,.018f,true);
    check("MOTION_CALIBRATED_TILT_REACQUIRED_WITHOUT_LEARNING_VIBRATION",tilt.latest().valid
          && !tilt.latest().stationary && tilt.invalidTimes()==1 && tilt.resets()==1
          && (tilt.bias()-mount.rotatedVector(gyro)).length()<.0001f);
    check("MOTION_TILT_REQUIRES_PRIOR_LOW_MEAN_AND_BOUNDED_NOISE",!recovery(0,.018f,false).latest().valid
          && !recovery(.012f,.018f,true).latest().valid && !recovery(0,.029f,true).latest().valid);
    check("MOTION_FACES_REJECT_DUPLICATE_WRONG_SIDE_MOTION",!fitsNextFace({poses[0]},poses[0])
          && !fitsNextFace(poses.first(4),poses[5]) && !fitsNextFace({},{{0,0,g},{0,.2f,0}}));
    Session s(Session::Source::Camera);
    s.selectDevice("imu-calibration-test");
    s.clearCalibration();
    CxwlDepthDeviceCapabilities caps{};
    caps.size=sizeof(caps); caps.rgb_count=caps.tof_count=caps.imu_count=1; caps.depth_modes=caps.imu_modes=63;
    s.setDeviceCapabilities(caps);
    const auto original=language.language();
    language.setLanguage(LanguageManager::Language::SimplifiedChinese,false);
    CalibrationDialog dialog(&s,nullptr);
    dialog.show();
    auto *capture=dialog.findChild<QPushButton *>("faceCapture");
    auto *five=dialog.findChild<QPushButton *>("faceFive");
    quint64 seq=0;
    auto feed=[&](int index, int batches=74, bool invalid=false) {
        bool ok=true;
        for (int i=0;i<batches;++i) {
            Packet p;
            p.generation="calibration"; p.sessionEpoch=1; p.imuEpoch=1; p.mode=1; p.sequence=seq+1;
            for(int j=0;j<24;++j) {
                CxwlDepthImuSample v{};
                v.sequence=++seq; v.timestamp_ns=seq*584000; v.tick24=quint32(seq*24);
                v.flags=invalid?CXWL_IMU_TIME_WARMUP:CXWL_IMU_TIME_VALID;
                for(int k=0;k<3;++k) {
                    v.gyro_rad_s[k]=gyro[k]; v.specific_force_m_s2[k]=poses[index].force[k];
                }
                p.samples.append(v);
            }
            p.arrivalNs=Packet::nowNs(); p.sourceNs=p.samples.last().timestamp_ns;
            ok=s.push(p) && ok;
        }
        s.refresh();
        return ok && capture && capture->isEnabled();
    };
    check("MOTION_CALIBRATE_WHEN_RAW_GRAVITY_OUTSIDE_FILTER",feed(0) && !s.pose().valid && !s.info().calibrated);
    check("MOTION_BAD_TIME_RESTARTS_FACE",!feed(0,1,true) && !feed(0,12));
    bool progress=true;
    for(int i=0;i<5;++i) {
        progress=feed(i) && progress;
        if (capture) capture->click();
        if (!i) progress=!feed(0) && progress;
    }
    const auto folder=QFileInfo(path).absolutePath();
    const auto *instruction=dialog.findChild<QLabel *>("faceInstruction");
    check("MOTION_FIVE_INTERACTIVE_STEPS",progress && five && five->isVisible() && five->isEnabled()
          && five->text()==QStringLiteral("用五面继续") && !s.info().calibrated
          && dialog.grab().save(folder+"/motion-faces-side.png"));
    check("MOTION_SIDE_INSTRUCTION_FITS",instruction && instruction->heightForWidth(instruction->width())<=instruction->height());
    if (five) five->click();
    check("MOTION_FIVE_NEEDS_INDEPENDENT_UPRIGHT",!feed(3) && !s.info().calibrated && feed(2));
    const auto previousSerial=s.captureSerial();
    if (capture) capture->click();
    check("MOTION_POST_SAVE_INITIALIZATION",!feed(2) && dialog.isVisible() && previousSerial!=s.captureSerial() && s.info().correction &&
        s.info().correction->positions==5 && s.pose().stationary && s.pose().valid && std::abs(s.pose().pitch())<.01
        && std::abs(s.pose().roll())<.01 && s.pose().angularRate.length()<.0001
        && std::abs(s.pose().acceleration.length()-g)<.001);
    check("MOTION_SAVED_LEVEL_USES_USB_UP",!feed(4,240) && instruction && instruction->text().contains("USB")
          && LevelReading::fromPose(s.pose(),LevelReference::UsbUp).level
          && dialog.grab().save(folder+"/motion-faces-saved.png"));
    s.selectDevice("different-imu"); s.refresh();
    check("MOTION_SWITCH_DISCARDS_PROGRESS_AND_PROFILE",!s.info().calibrated && !s.info().correction && !dialog.isVisible());
    s.selectDevice("imu-calibration-test");
    check("MOTION_REOPEN_FIVE_FACE_PROFILE",s.info().correction && s.info().calibrated
          && s.info().correction->positions==5 && (s.info().correction->gyro-gyro).length()<.0001);
    s.clearCalibration();
    check("MOTION_LEGACY_AXIS_PROFILE",s.setCalibration(mount) && !s.info().correction);
    s.selectDevice("different-imu"); s.selectDevice("imu-calibration-test");
    check("MOTION_LOAD_LEGACY_AXES",s.info().calibrated && !s.info().correction && rotationError(s.info().mount,mount)<.01);
    s.clearCalibration();
    language.setLanguage(original,false);
}

void levelReadings(const Check &check) {
    const auto portrait=LevelReference::UsbUp, landscape=LevelReference::Landscape;
    Pose pose;
    pose.valid=pose.stationary=true;
    auto at=[&](float roll,float pitch=0,float yaw=0) {
        pose.orientation=QQuaternion::fromEulerAngles(pitch,yaw,roll);
        return LevelReading::fromPose(pose,portrait);
    };
    const auto sample=at(-89.8f,.9f,-9.9f);
    const auto portraitRotation=pose.cloudLevelRotation(portrait);
    check("MOTION_PORTRAIT_CLOUD_CORRECTS_ONLY_RESIDUAL",
          std::abs(rotationError(portraitRotation,{})-sample.tilt)<.01
          && (portraitRotation.rotatedVector(-pose.levelUp(portrait))-QVector3D(0,1,0)).length()<.00001);
    check("MOTION_USB_UP_STATIC_NEAR_CENTRE",savedLevelReference()==portrait && sample.level
          && std::abs(sample.roll-.2)<.002 && std::abs(sample.pitch-.9)<.002 && std::abs(sample.tilt-.922)<.002
          && std::abs(pose.heading()+9.9)<.002 && std::abs(pose.roll()+89.8)<.002);
    const auto otherYaw=at(-89.8f,.9f,167.f);
    check("MOTION_LEVEL_INDEPENDENT_OF_YAW",std::abs(otherYaw.roll-sample.roll)<.001
          && std::abs(otherYaw.tilt-sample.tilt)<.001 && otherYaw.level
          && rotationError(pose.cloudLevelRotation(portrait),portraitRotation)<.001);
    check("MOTION_OPPOSITE_SIDE_AND_WRAP",at(90).tilt>179.99 && std::abs(at(179).roll+91.)<.002
          && std::abs(at(-179).roll+89.)<.002 && !at(-89.2f,.8f).level && !at(-90,90).level);
    const auto inverted=at(89.8f,.12f);
    const auto flip=pose.cloudLevelRotation(portrait);
    check("MOTION_SPATIAL_NEAR_INVERTED_TILT",std::abs(rotationError(flip,{})-inverted.tilt)<.001
          && (flip.rotatedVector(-pose.levelUp(portrait))-QVector3D(0,1,0)).length()<.00001);
    check("MOTION_LANDSCAPE_PRESERVES_ORIGINAL_ZERO",!at(0).level && LevelReading::fromPose(pose,landscape).level
          && pose.cloudLevelRotation(landscape).isIdentity()
          && std::abs(rotationError(pose.cloudLevelRotation(portrait),{})-90.)<.01);
    pose.stationary=false;
    check("MOTION_NO_MOVING_LEVEL",!at(-90).level);
    pose.valid=false; pose.stationary=true;
    check("MOTION_NO_INVALID_LEVEL",!at(-90).level);
}

bool feedLevelImu(Session *s) {
    const auto gravity=QQuaternion::fromEulerAngles(.9f,-9.9f,-89.8f).conjugated().rotatedVector({0,-9.80665f,0});
    bool ok=true;
    const auto base=s->samplesReceived();
    for (quint64 seq=base+1;seq<=base+960;seq+=24) {
        Packet p;
        p.generation="level"; p.sessionEpoch=p.imuEpoch=1; p.mode=1; p.sequence=seq;
        for (int i=0;i<24;++i) {
            CxwlDepthImuSample v{};
            v.sequence=seq+i; v.timestamp_ns=v.sequence*584000; v.tick24=quint32(v.sequence*24);
            v.flags=CXWL_IMU_TIME_VALID;
            for (int k=0;k<3;++k) v.specific_force_m_s2[k]=gravity[k];
            p.samples.append(v);
        }
        p.arrivalNs=Packet::nowNs(); p.sourceNs=p.samples.last().timestamp_ns;
        ok=s->push(p) && ok;
    }
    return ok;
}

void spatialReference(Window *view,QComboBox *box,const QString &folder,const Check &check) {
    auto *s=view->session();
    auto *area=view->findChild<QWidget *>("motionRgbOverlay");
    auto *canvas=view->findChild<RvPointCloudCanvas *>("motionCloud");
    auto *readout=view->findChild<QLabel *>("motionReadout");
    auto *clear=view->findChild<QPushButton *>("motionResume");
    auto *level=view->findChild<QCheckBox *>("motionLevelCloud");
    if (!area || !canvas || !readout || !clear || !level) { check("MOTION_SPATIAL_TOOLS",false); return; }
    view->showPage(1);
    QApplication::processEvents();
    Demo demo;
    auto rgb=demo.next(), depth=demo.next();
    const auto raw=depth.xyz;
    auto send=[&](Packet &p,quint64 ns) {
        p.mode=1; p.generation="level"; p.sourceNs=ns; p.arrivalNs=Packet::nowNs();
        return s->push(p);
    };
    // PNG encoding and the first canvas paint can outlast the live IMU timeout.
    // Supply a new batch at the same tilt immediately before the matched pair.
    const bool fresh=feedLevelImu(s);
    const auto ns=s->pose().boardNs;
    const bool paired=fresh && send(rgb,ns) && send(depth,ns);
    s->refresh();
    const auto initial=canvas->levelRotation();
    check("MOTION_USB_UP_CLOUD_FOLLOWS_LEVEL",paired && box->isVisible() && area->isVisible() && canvas->isVisible()
          && std::abs(rotationError(initial,{})-.922)<.02 && level->isChecked()
          && view->grab().save(folder+"/motion-spatial-usb-up.png"));
    const auto points=cloud(depth);
    auto pick=[&](int cell) {
        const auto it=std::find_if(points.begin(),points.end(),[cell](const Point &p){return p.cell==cell;});
        if (it==points.end()) return QVector3D{};
        const auto size=QSizeF(2304,1296).scaled(area->size(),Qt::KeepAspectRatioByExpanding);
        const auto pos=QPointF((area->width()-size.width())*.5+it->uv.x()*size.width(),
                               (area->height()-size.height())*.5+it->uv.y()*size.height());
        if (!area->rect().contains(pos.toPoint())) return QVector3D{};
        QMouseEvent event(QEvent::MouseButtonPress,pos,area->mapToGlobal(pos),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(area,&event);
        return it->optical;
    };
    const auto a=pick(14*48+19);
    const auto b=pick(19*48+24);
    const auto frozen=readout->text();
    const auto pixels=area->grab().toImage();
    check("MOTION_DUAL_EDITION_AB_DISTANCE",!a.isNull() && !b.isNull() && clear->isEnabled()
          && frozen.contains(QStringLiteral("A–B")) && frozen.endsWith(QStringLiteral(" %1 mm").arg(1000.*(b-a).length(),0,'f',0))
          && view->grab().save(folder+"/motion-spatial-measure.png"));
    // Lose the matched pose in the live stream while A/B stay frozen.
    ++rgb.sequence; ++depth.sequence;
    const bool advanced=send(rgb,ns+200000000) && send(depth,ns+200000000);
    s->refresh();
    box->setCurrentIndex(1);
    check("MOTION_FROZEN_SPATIAL_REFERENCE_PRESERVES_MEASUREMENT",advanced
          && std::abs(rotationError(canvas->levelRotation(),{})-89.8)<.03 && readout->text()==frozen
          && area->grab().toImage()==pixels && raw==s->depth().xyz && savedLevelReference()==LevelReference::Landscape);
    level->click();
    check("MOTION_SPATIAL_LEVEL_OFF_RETAINS_PICKS",canvas->levelRotation().isIdentity() && readout->text()==frozen);
    box->setCurrentIndex(0);
    const bool stillRaw=canvas->levelRotation().isIdentity();
    level->click();
    check("MOTION_SPATIAL_RESTORE_REFERENCE",stillRaw && canvas->levelRotation()==initial && readout->text()==frozen);
    clear->click();
    check("MOTION_SPATIAL_UNMATCHED_NO_CORRECTION",!clear->isEnabled() && canvas->levelRotation().isIdentity());
    view->showPage(0);
}

void levelWindow(Window *view,LanguageManager &language,const QString &path,const Check &check) {
    if (!view) { check("MOTION_LEVEL_WINDOW",false); return; }
    const auto original=language.language();
    language.setLanguage(LanguageManager::Language::SimplifiedChinese,false);
    auto *s=view->session();
    auto *box=view->findChild<QComboBox *>("motionLevelReference");
    auto *dial=view->findChild<Instrument *>("motionInstrument");
    const auto folder=QFileInfo(path).absolutePath();
    auto caps=s->deviceCapabilities();
    caps.tof_mount_degrees=CXWL_TOF_MOUNT_90;
    s->setDeviceCapabilities(caps);
    bool ok=s->setCalibration(QQuaternion());
    ok=feedLevelImu(s) && ok;
    s->refresh();
    QApplication::processEvents();
    const auto physical=s->pose().orientation;
    check("MOTION_LEVEL_WINDOW",ok && box && dial && dial->isVisible() && box->isVisible() && box->count()==2
          && box->currentText()==QStringLiteral("竖放 · USB 朝上") && LevelReading::fromPose(s->pose(),LevelReference::UsbUp).level
          && view->grab().save(folder+"/motion-level-usb-up.png"));
    if (box && dial) {
        const auto initial=dial->grab().toImage();
        box->setCurrentIndex(1);
        check("MOTION_LEVEL_DISPLAY_ONLY",savedLevelReference()==LevelReference::Landscape && s->pose().orientation==physical
              && s->info().calibrated && s->info().mount.isIdentity() && dial->grab().toImage()!=initial
              && view->grab().save(folder+"/motion-level-landscape.png"));
        box->setCurrentIndex(0);
        check("MOTION_LEVEL_RESTORE_USB_UP",savedLevelReference()==LevelReference::UsbUp && dial->grab().toImage()==initial);
        spatialReference(view,box,folder,check);
    }
    s->clearCalibration();
    QSettings().remove("motion/levelReference");
    language.setLanguage(original,false);
}

void noisyRest(const Check &check) {
    Demo demo;
    Attitude sensor;
    const QVector3D offset(.028f,-.045f,-.004f);
    auto run=[&](float turn,float jitter,float shake) {
        for (int i=0;i<40;++i) {
            auto batch=demo.next();
            while (batch.stream!=Stream::Imu) batch=demo.next();
            for (auto &s:batch.samples) {
                const float sign=s.sequence%2?1.f:-1.f;
                s.gyro_rad_s[0]=offset.x()+turn;
                s.gyro_rad_s[1]=offset.y()+sign*jitter;
                s.gyro_rad_s[2]=offset.z();
                s.specific_force_m_s2[0]=-9.97f;
                s.specific_force_m_s2[1]=.11f;
                s.specific_force_m_s2[2]=.24f+sign*shake;
            }
            sensor.push(batch);
        }
    };
    run(0,.008f,.04f);
    check("MOTION_NOISY_REST_BIAS",sensor.latest().valid && sensor.latest().stationary
          && (sensor.bias()-offset).length()<.0002f);
    const auto prior=sensor.bias();
    run(.025f,.006f,.04f);
    check("MOTION_TURN_NOT_LEARNED_AS_BIAS",sensor.latest().valid && !sensor.latest().stationary
          && (sensor.bias()-prior).length()<.0005f);
    sensor.reset(); run(.045f,.006f,.04f);
    check("MOTION_REJECTS_CONSTANT_STARTUP_ROTATION",!sensor.latest().valid);
    sensor.reset(); run(0,.030f,.04f);
    check("MOTION_REJECTS_OSCILLATING_RATE",!sensor.latest().valid);
    sensor.reset(); run(0,.006f,.15f);
    check("MOTION_REJECTS_OSCILLATING_ACCELERATION",!sensor.latest().valid);
    run(0,.006f,.04f);
    check("MOTION_QUIET_RECOVERY_AFTER_VIBRATION",sensor.latest().valid && sensor.latest().stationary);
}

void tickRejection(const Check &check) {
    auto sample=[](quint64 seq) {
        Packet p;
        p.stream=Stream::Imu; p.sequence=seq; p.mode=1; p.generation="counter";
        p.arrivalNs=p.sourceNs=1000000000+seq*584000;
        CxwlDepthImuSample s{};
        s.sequence=seq; s.timestamp_ns=p.sourceNs; s.flags=CXWL_IMU_TIME_VALID;
        s.tick24=quint32((0x1000000ull + seq*24 - 601*24)&0xffffff);
        s.gyro_rad_s[0]=.030f; s.gyro_rad_s[1]=-.047f; s.gyro_rad_s[2]=.003f;
        s.specific_force_m_s2[0]=-9.95f; s.specific_force_m_s2[2]=.5f;
        p.samples.append(s);
        return p;
    };
    Attitude stable;
    for (int i=1;i<=600;++i) stable.push(sample(i));
    check("MOTION_WARM_BIAS_PER_CHIP_AXIS",stable.latest().stationary && stable.latest().valid
          && stable.bias().length()>.055f);
    Attitude turned;
    turned.setMount(QQuaternion::fromAxisAndAngle(0,0,1,57));
    for (int i=1;i<=600;++i) turned.push(sample(i));
    check("MOTION_WARM_BIAS_BEFORE_MOUNT_ROTATION",turned.latest().valid);
    Attitude fast;
    for (int i=1;i<=600;++i) {
        auto p=sample(i);
        p.samples[0].gyro_rad_s[0]=0;
        p.samples[0].gyro_rad_s[1]=.056f;
        fast.push(p);
    }
    check("MOTION_REJECTS_SINGLE_AXIS_STARTUP_TURN",!fast.latest().valid);
    auto bad=sample(601);
    bad.samples[0].flags=CXWL_IMU_TICK_REJECTED; bad.samples[0].timestamp_ns=0;
    bad.samples[0].tick24=127; // rejected by the SDK
    auto hold=stable;
    hold.push(bad);
    check("MOTION_TICK_NO_FAKE_TIME_OR_SEED",hold.invalidTimes()==1 && !hold.snapshot().valid()
          && hold.latest().boardNs==stable.latest().boardNs && !hold.at(bad.sourceNs));
    auto next=sample(602);
    hold.push(next);
    check("MOTION_ISOLATED_REJECTION_THROUGH_WRAP",hold.latest().stationary && hold.latest().valid
          && hold.latest().boardNs==next.sourceNs && hold.isolatedTicks()==1 && !hold.resets()
          && hold.invalidTimes()==1 && hold.snapshot().sequence==602);
    auto resets=[&](const Packet &first,const Packet &second) {
        auto a=stable; a.push(first); a.push(second);
        return !a.latest().valid && a.resets()==1 && !a.isolatedTicks() && !a.at(stable.latest().boardNs);
    };
    auto second=next; second.samples[0].flags=CXWL_IMU_TICK_REJECTED;
    check("MOTION_REPEATED_REJECT_RESETS",resets(bad,second));
    auto invalid=bad; invalid.samples[0].flags|=CXWL_IMU_CLOCK_RESET;
    check("MOTION_REJECT_AND_CLOCK_RESET",resets(invalid,next));
    second=next; second.samples[0].timestamp_ns+=500000;
    check("MOTION_REJECT_WITH_WRONG_DURATION",resets(bad,second));
    second=next; second.samples[0].tick24+=24;
    check("MOTION_REJECT_WITH_WRONG_COUNTER",resets(bad,second));
    second=next; ++second.imuEpoch;
    check("MOTION_REJECT_THEN_EPOCH",resets(bad,second) && resets(bad,sample(603)));
    second=next; second.samples[0].gyro_rad_s[0]=.4f;
    invalid=bad; invalid.samples[0].gyro_rad_s[0]=.4f;
    check("MOTION_REJECT_DURING_MOTION",resets(invalid,next) && resets(bad,second));
    invalid=bad; invalid.samples[0].accel_raw[1]=32767;
    check("MOTION_REJECT_AT_RAIL",resets(invalid,next));
}

void attitude(const Check &check) {
    noisyRest(check);
    tickRejection(check);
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
    for (int code : {-32768, 32767}) {
        p=nextImu();
        p.samples.back().accel_raw[2]=int16_t(code);
        p.samples.back().specific_force_m_s2[2]=float(code*.000061*9.80665);
        motion.push(p);
        check(code<0?"MOTION_RAW_NEGATIVE_RAIL":"MOTION_RAW_POSITIVE_RAIL",
              !motion.pose().valid && motion.pose().saturated);
        for (int i=0;i<27;++i) motion.push(nextImu());
    }
    p=nextImu(); p.samples.back().gyro_rad_s[0]=5;
    motion.push(p);
    check("MOTION_SATURATION_SUSPENDS_POSE",!motion.pose().valid && motion.pose().saturated);
    for (int i=0;i<26;++i) motion.push(nextImu());
    p=nextImu(); ++p.imuEpoch;
    motion.push(p);
    check("MOTION_EPOCH_CHANGE_REQUIRES_REINITIALISATION",!motion.pose().valid);
    Session stale(Session::Source::Camera);
    int accepted=0;
    QObject::connect(&stale,&Session::imuBatchAccepted,&stale,[&](const Packet &packet) {
        if (packet.sequence==p.sequence && packet.samples.size()==24) ++accepted;
    });
    CxwlDepthDeviceCapabilities caps{}; caps.size=sizeof(caps);
    caps.tof_mount_degrees=CXWL_TOF_MOUNT_90; caps.mount_source=CXWL_MOUNT_SOURCE_DEVICE;
    stale.setDeviceCapabilities(caps);
    stale.push(p); stale.refresh();
    check("MOTION_LIVE_BATCH_NOT_DUPLICATED",!stale.push(p) && accepted==1);
    check("MOTION_TOF_ORIENTATION_SEPARATE_FROM_IMU",stale.info().tofMount==90 && !stale.info().calibrated);
    check("MOTION_STALE_LIVE_PACKET_NOT_DISPLAYED",!stale.imuFresh() && !stale.levelAt(p.generation,p.sourceNs));
#ifndef DCTS_CUSTOMER_BUILD
    SpatialView projection(&stale);
    projection.resize(900,540);
    projection.show();
    projection.refresh();
    auto *quality=projection.findChild<QLabel *>("motionQuality");
    const auto before=stale.captureSerial();
    caps.tof_mount_degrees=CXWL_TOF_MOUNT_0;
    stale.setDeviceCapabilities(caps);
    projection.refresh();
    check("MOTION_ZERO_MOUNT_EXPLAINS_DISABLED_OVERLAY",quality && quality->text().contains("0°")
          && quality->text().contains("90°") && stale.captureSerial()!=before && stale.samplesReceived()==24);
    caps.tof_mount_degrees=CXWL_TOF_MOUNT_90;
    stale.setDeviceCapabilities(caps);
    projection.refresh();
    check("MOTION_MATCHED_MOUNT_CLEARS_WARNING",quality && !quality->text().contains("90°"));
    projection.hide();
#endif
    stale.clearCapture();
    check("MOTION_NO_PROJECTION_FOR_UNKNOWN_HARDWARE",!stale.info().referenceProjectionAllowed());
    check("MOTION_TOF_CAPABILITIES_CLEARED",!stale.deviceCapabilities().size
        && stale.info().tofMount==CXWL_TOF_MOUNT_UNKNOWN);
}

bool writeFile(const QString &path,const QByteArray &bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.flush();
}

#ifndef DCTS_CUSTOMER_BUILD
void slamFiles(const Check &check,const QString &dir,const Reader *rec,const QString &output) {
    QTemporaryDir temp(output+"/slam-check-XXXXXX");
    auto read=[](const QString &file) {
        QFile f(file);
        return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};
    };
    auto data=QJsonDocument::fromJson(read(dir+"/slam.json")).object();
    const auto method=data["variants"].toArray().at(0);
    data["variants"]=QJsonArray{method};
    const auto poses=read(dir+"/hybrid/poses.jsonl");
    auto map=read(dir+"/hybrid/map.ply");
    const auto path=temp.filePath("slam.json");
    SlamResult result;
    const bool setup=temp.isValid() && !poses.isEmpty() && !map.isEmpty()
        && QDir(temp.path()).mkdir("hybrid") && writeFile(path,QJsonDocument(data).toJson())
        && writeFile(temp.filePath("hybrid/poses.jsonl"),poses) && writeFile(temp.filePath("hybrid/map.ply"),map)
        && result.open(rec,path) && result.paths.size()==1;
    check("MOTION_SLAM_SINGLE_METHOD",setup);
    if (!setup) return;
    auto changed=poses;
    changed.replace("\"inliers\":","\"inliers\": ");
    check("MOTION_SLAM_REJECTS_EDITED_POSES",changed!=poses
          && writeFile(temp.filePath("hybrid/poses.jsonl"),changed) && !result.open(rec,path));
    const auto end=poses.indexOf('\n');
    auto first=QJsonDocument::fromJson(poses.left(end)).object();
    first["tof_seq"]=qint64(9876543210);
    const auto foreign=QJsonDocument(first).toJson(QJsonDocument::Compact)+poses.mid(end);
    auto edited=data;
    auto variant=method.toObject();
    variant["poses_sha256"]=QString::fromLatin1(QCryptographicHash::hash(foreign,QCryptographicHash::Sha256).toHex());
    edited["variants"]=QJsonArray{variant};
    check("MOTION_SLAM_REJECTS_FOREIGN_TOF_DESPITE_HASH",writeFile(temp.filePath("hybrid/poses.jsonl"),foreign)
          && writeFile(path,QJsonDocument(edited).toJson()) && !result.open(rec,path));
    map[map.size()-1]^=1;
    check("MOTION_SLAM_REJECTS_EDITED_PLY",writeFile(path,QJsonDocument(data).toJson())
          && writeFile(temp.filePath("hybrid/poses.jsonl"),poses)
          && writeFile(temp.filePath("hybrid/map.ply"),map) && !result.open(rec,path));
    check("MOTION_SLAM_KEEPS_PRIOR_VIEW_ON_ERROR",result.paths.size()==1 && result.paths.first().located==480
          && !result.paths.first().points.isEmpty());
}

void slamWorker(const Check &check,SlamPanel *panel,QComboBox *modes,Player *player,const QString &output) {
    const auto python=qEnvironmentVariable("CXWL_MOTION_SLAM_WORKER_PYTHON");
    if (python.isEmpty()) return;
    QTemporaryDir temp(output+"/slam worker-XXXXXX");
    auto wait=[&](int ms) {
        QElapsedTimer timer; timer.start();
        while (panel->running() && timer.elapsed()<ms) {
            QApplication::processEvents();
            QThread::msleep(10);
        }
        return !panel->running();
    };
    bool started=temp.isValid() && panel->startComparison(python,temp.path());
    check("MOTION_SLAM_WORKER_EXCLUSIVE",started && player->paused() && panel->running()
          && !panel->startComparison(python,temp.path()));
    if (!started) return;
    wait(500);
    panel->stop();
    check("MOTION_SLAM_WORKER_CANCEL",wait(4000) && modes->currentIndex()==3);
    auto *clock=panel->findChild<QCheckBox *>("motionSlamClock");
    check("MOTION_SLAM_TIMING_OPT_IN",clock && clock->isEnabled() && !clock->isChecked());
    if (clock) clock->setChecked(true);
    const bool complete=panel->startComparison(python,temp.path()) && wait(60000);
    int published=0;
    for (const auto &folder:QDir(temp.path()).entryList({"Slam_*"},QDir::Dirs)) {
        SlamResult result;
        if (result.open(player->recording(),temp.filePath(folder+"/slam.json"))) {
            ++published;
            const auto timing=result.timing["clock_refinement"].toObject();
            check("MOTION_SLAM_TIMING_PROTECTS_ALIGNED_DEMO",timing["applied_ms"].toInt(1)==0
                  && timing["reason"]=="no_clear_improvement" && result.paths.first().located==480);
        }
    }
    check("MOTION_SLAM_WORKER_COMPARE_AND_LOAD",complete && published==1
          && modes->currentIndex()==0 && modes->count()==4 && player->paused());
    if (!complete) {panel->stop(); wait(4000);}
}
#endif

void indexIntegrity(const Check &check,const QString &dir) {
    const auto file=dir+"/frames.jsonl", header=dir+"/session.json";
    const auto original=manifest(dir);
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) { check("MOTION_INDEX_FIXTURE",false); return; }
    const auto bytes=f.readAll();
    f.close();
    const auto open=[&](QJsonObject meta,const QByteArray &index) {
        Reader reader;
        QString error;
        return writeFile(header,QJsonDocument(meta).toJson()) && writeFile(file,index) && reader.open(dir,error);
    };
    check("MOTION_INDEX_DIGEST",original["index_sha256"]==QString::fromLatin1(
          QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()));
    auto changed=original;
    changed["session_epoch"]=original["session_epoch"].toInteger()+1;
    check("MOTION_REJECT_FOREIGN_SESSION_EPOCH",!open(changed,bytes));
    changed=original; changed["capture_generation"]="other";
    check("MOTION_REJECT_FOREIGN_GENERATION",!open(changed,bytes));
    changed=original; changed["sdk_mode"]=2;
    check("MOTION_REJECT_FOREIGN_MODE_SAME_GRID",!open(changed,bytes));
    changed=original; changed["tof_mount_degrees"]=180;
    check("MOTION_REJECT_UNSUPPORTED_TOF_MOUNT",!open(changed,bytes));
    changed["tof_mount_degrees"]=0;
    check("MOTION_REJECT_CHANGED_TOF_MOUNT",!open(changed,bytes));
    changed=original; changed["hardware_synchronized"]=true;
    check("MOTION_REJECT_WRONG_CLOCK_CONTRACT",!open(changed,bytes));
    changed=original; changed["status"]="gaps";
    check("MOTION_REJECT_FALSE_GAP_TRAILER",!open(changed,bytes));
    auto lines=bytes.split('\n');
    auto first=QJsonDocument::fromJson(lines[0]).object();
    const auto line=[](QJsonObject entry){return QJsonDocument(entry).toJson(QJsonDocument::Compact);};
    auto zero=first; zero["tof_mount_degrees"]=0;
    lines[0]=line(zero);
    const auto rawIndex=lines.join('\n');
    changed=original; changed["tof_mount_degrees"]=0;
    changed["index_sha256"]=QString::fromLatin1(QCryptographicHash::hash(rawIndex,QCryptographicHash::Sha256).toHex());
    check("MOTION_RAW_PLAYBACK_WITHOUT_REFERENCE_ALIGNMENT",open(changed,rawIndex));
    auto other=first; other["source_ns"]=first["source_ns"].toInteger()+1;
    lines[0]=line(other);
    check("MOTION_REJECT_EDITED_INDEX_CLOCK",!open(original,lines.join('\n')));
    // Schema 1 recordings predating index binding remain readable. Validate
    // their sequence, clock and gap information even without a digest.
    changed=original; changed.remove("index_sha256");
    check("MOTION_REJECT_PARTIAL_INDEX_BINDING",!open(changed,bytes));
    changed.remove("tof_mount_degrees");
    for (const auto key:{"session_epoch","capture_generation","sdk_mode","simulated","host_start_ns","tof_mount_degrees"}) first.remove(key);
    lines[0]=line(first);
    check("MOTION_LEGACY_INDEX_REPLAY",open(changed,lines.join('\n')));
    for (int i=1;i<lines.size()-1;++i) {
        auto e=QJsonDocument::fromJson(lines[i]).object();
        if (e["stream"]!=first["stream"]) continue;
        auto bad=e; bad["source_ns"]=first["source_ns"].toInteger()-1;
        lines[i]=line(bad);
        check("MOTION_REJECT_LEGACY_BACKWARDS_SOURCE_CLOCK",!open(changed,lines.join('\n')));
        // Shift every remaining event on this stream to make a genuine gap.
        for (int j=i;j<lines.size()-1;++j) {
            auto row=QJsonDocument::fromJson(lines[j]).object();
            if (row["stream"]!=first["stream"]) continue;
            row["seq"]=row["seq"].toInteger()+1;
            lines[j]=line(row);
        }
        check("MOTION_REJECT_LEGACY_UNDECLARED_GAP",!open(changed,lines.join('\n')));
        break;
    }
    check("MOTION_RESTORE_INTACT_INDEX",open(original,bytes));
#ifndef DCTS_CUSTOMER_BUILD
    QTemporaryDir labDir(dir+"/analysis-XXXXXX");
    Reader reader;
    QString error;
    if (!labDir.isValid() || !reader.open(dir,error)) { check("MOTION_ANALYSIS_FIXTURE",false); return; }
    const auto row=QByteArrayLiteral("{\"index\":0,\"elapsed_ns\":1,\"regions\":[],\"detections\":[],\"depth_keyframe\":0}\n");
    QJsonObject summary{{"format","cxwl-motion-lab"},{"schema",1},{"status","complete"},{"frames",1},
        {"session_sha256",QString::fromLatin1(reader.sessionHash())},{"source_simulated",true},
        {"source_gaps",false},{"hardware_synchronized",false},
        {"index_sha256",QString::fromLatin1(QCryptographicHash::hash(row,QCryptographicHash::Sha256).toHex())}};
    const auto load=[&](const QByteArray &entry,const QByteArray &expected) {
        Analysis analysis;
        const auto manifest=labDir.filePath("analysis.json");
        return writeFile(manifest,QJsonDocument(summary).toJson()) && writeFile(labDir.filePath("frames.jsonl"),entry)
            && analysis.open(header,manifest,expected);
    };
    check("MOTION_ANALYSIS_BOUND_INDEX",load(row,reader.sessionHash()));
    check("MOTION_ANALYSIS_REJECTS_CHANGED_SESSION_AT_SAME_PATH",!load(row,"different"));
    check("MOTION_ANALYSIS_REJECTS_EDITED_INDEX",!load(QByteArray(row).replace(":1,",":2,"),reader.sessionHash()));
    summary.remove("index_sha256");
    check("MOTION_ANALYSIS_LEGACY_SCHEMA1",load(row,reader.sessionHash()));
    summary["source_simulated"]=false;
    check("MOTION_ANALYSIS_REFUSES_FALSE_SOURCE_LABEL",!load(row,reader.sessionHash()));
#endif
}

void jpegOrdering(const Check &check,const QString &path) {
    Demo demo;
    auto first=demo.next();
    Recorder writer;
    RecordingInfo info;
    info.simulated=true;
    info.generation=first.generation; info.mode=first.mode; info.epoch=first.sessionEpoch;
    QString error;
    QVector<Packet> batch;
    int frames=0;
    // Alternate textured and flat frames to vary encode cost. A distinct
    // luminance patch identifies each payload independently of its index.
    for (auto p=first;frames<16;p=demo.next()) {
        if (p.stream==Stream::Rgb) {
            p.rgb=p.rgb.scaled(1280,720).convertToFormat(QImage::Format_RGB888);
            if (frames%2) p.rgb.fill(Qt::black);
            QPainter paint(&p.rgb);
            const int v=15*frames++;
            paint.fillRect(0,0,96,96,QColor(v,v,v));
        }
        batch.append(p);
    }
    bool ok=writer.start(path,info,error);
    for (const auto &p:batch) ok=ok && writer.submit(p);
    writer.stop(); writer.join();
    Reader reader;
    ok=ok && writer.error().isEmpty() && reader.open(writer.directory(),error)
        && !reader.info().lossless && !reader.info().gaps && reader.size()==batch.size();
    int decoded=0;
    for (int i=0;ok && i<batch.size();++i) {
        Packet p;
        ok=reader.read(i,p,error) && p.sequence==batch[i].sequence && p.stream==batch[i].stream
            && p.arrivalNs==batch[i].arrivalNs && p.sourceNs==batch[i].sourceNs;
        if (ok && p.stream==Stream::Rgb)
            ok=std::abs(qGray(p.rgb.pixel(48,48))-15*decoded++)<=2;
    }
    check("MOTION_JPEG_DRAIN_PRESERVES_PAYLOAD_AND_INDEX_ORDER",ok && decoded==frames);
}

void synchronizedFrames(const Check &check,const QString &folder) {
    Demo demo;
    auto rgb=demo.next(), depth=demo.next(), imu=demo.next();
    const auto generation=rgb.generation.toUtf8();
    rgb.sourceNs=depth.sourceNs+500000;
    const auto rgbNs=qint64(rgb.sourceNs),tofNs=qint64(depth.sourceNs);
    QJsonObject group{{"rgb_sequence",1},{"tof_sequence",1},{"imu_sequence",1},{"imu_epoch",1},{"tick24",10},
        {"rgb_ns",rgbNs},{"tof_ns",tofNs},{"imu_ns",rgbNs-100000},{"span_ns",500000},{"bound_ns",700000},
        {"gyro_rad_s",QJsonArray{0.,0.,0.}},{"specific_force_m_s2",QJsonArray{0.,0.,9.8}},{"warning",0}};
    QJsonObject meta{{"protocol","SYN1"},{"rgb_hz",30},{"source_generation",rgb.generation},{"sync_role","paired"},
        {"tof_sequence",1},{"tof_timestamp_ns",tofNs},{"tof_reused",false},{"sync",group},{"width",48},{"height",32},
        {"native_order",true},{"sensor_mode",RvDtofCandidates::nativeSensorMode(RvDtofCandidates::Native48)},
        {"depth_unit","sensor_radial_m_float32"},{"processing_fov_correction",6}};
    CxwlDepthSyncColor match{};
    auto &f=match.color.frame;
    f.size=sizeof(f); f.stream=CXWL_DEPTH_STREAM_VIDEO; f.clock_domain=CXWL_DEPTH_CLOCK_BOARD_MONOTONIC;
    f.mode=1; f.session_epoch=1; f.sequence=1; f.timestamp_ns=rgbNs; f.capture_generation_utf8=generation.constData();
    match.color.size=sizeof(match); match.tof_sequence=1; match.tof_ns=tofNs;
    CxwlDepthSyncFrame pair{};
    pair.depth.size=sizeof(pair); pair.depth.frame=f;
    pair.depth.frame.stream=CXWL_DEPTH_STREAM_DEPTH; pair.depth.frame.timestamp_ns=tofNs;
    pair.imu.sequence=1; pair.imu.timestamp_ns=rgbNs-100000; pair.imu.tick24=10;
    pair.imu.specific_force_m_s2[2]=9.8f; pair.imu_epoch=1;
    pair.rgb_ns=rgbNs; pair.rgb_sequence=1; pair.span_ns=500000; pair.bound_ns=700000;
    const bool synced=rgb.readSync(match.color,meta,30) && depth.readSync(pair.depth,meta,30)
        && depth.pairedWith(rgb) && DepthSdkFrames::synchronizedDepth(meta,depth,rgb);
    check("MOTION_SYN1_MATCHED_GROUP_AND_BOARD_EPOCH",synced && meta["generation"]==1 && meta["frame_id"]==1
        && meta["sdk_session_epoch"]==1 && meta["sdk_mode"]==int(depth.mode) && meta["sdk_version"]==CXWL_DEPTH_VERSION
        && !meta.contains("boot_id") && !meta.contains("raw_age_ms"));
    auto reading=depth;
    const float ranges[]={1.25f,0.f};
    std::memcpy(reading.radial.data(),ranges,sizeof(ranges));
    reading.snr[0]=42; reading.snr[1]=5; reading.mask[0]=1; reading.mask[1]=0;
    const auto samples=DepthSdkFrames::synchronizedSamples(meta,reading,rgb);
    auto mismatch=meta; mismatch["tof_sequence"]=2;
    check("MOTION_SYN1_MEASUREMENT_RANGE_SNR_MASK",samples.size()==48*32*4
          && samples.left(8)==QByteArray::fromHex("88132a0100000500")
          && DepthSdkFrames::synchronizedSamples(mismatch,reading,rgb).isEmpty());
    reading.mask[0]=0;
    check("MOTION_SYN1_MEASUREMENT_REJECT_BAD_QUALITY",DepthSdkFrames::synchronizedSamples(meta,reading,rgb).isEmpty());
    ++match.tof_sequence;
    check("MOTION_SYN1_REJECT_DIFFERENT_TOF",!rgb.readSync(match.color,meta,30));
    ++pair.imu.sequence;
    check("MOTION_SYN1_REJECT_DIFFERENT_IMU",!depth.readSync(pair.depth,meta,30));
    auto other=rgb; ++other.sessionEpoch;
    check("MOTION_SYN1_REJECT_DIFFERENT_SESSION",!DepthSdkFrames::synchronizedDepth(meta,depth,other));
    other=rgb; other.generation="foreign";
    check("MOTION_SYN1_REJECT_DIFFERENT_GENERATION",!depth.pairedWith(other));
    other=rgb; other.sync["bound_ns"]=5000000;
    check("MOTION_SYN1_REJECT_BAD_TIMING",!other.valid());
    other=rgb; other.sequence=2; other.sourceNs=rgb.sourceNs+33000000; other.arrivalNs+=33000000;
    CxwlDepthFrameEx between{}; between.size=sizeof(between); between.frame=f;
    between.frame.sequence=2; between.frame.timestamp_ns=other.sourceNs;
    QJsonObject intermediate{{"protocol","SYN1"},{"sync_role","intermediate"},{"rgb_hz",30},
        {"rgb_sequence",2},{"rgb_ns",qint64(other.sourceNs)},{"source_generation",rgb.generation}};
    const bool extra=other.readSync(between,intermediate,30);
    check("MOTION_SYN1_INTERMEDIATE_NEVER_PAIRED",extra && other.valid() && !depth.pairedWith(other)
        && !other.readSync(between,intermediate,15) && !other.readSync(between,meta,30));
    imu.syncRgbHz=30;
    Session s(Session::Source::Simulation);
    check("MOTION_SYN1_SESSION_KEEPS_EXACT_COLOR",s.push(rgb) && s.push(depth) && s.push(imu) && s.push(other)
          && s.video().sequence==2 && s.pairedVideo().sequence==1 && s.info().syncRgbHz==30);
    RecordingInfo info=s.info(); info.lossless=true;
    Recorder recorder; QString error;
    bool ok=synced && extra && recorder.start(folder,info,error);
    for (const auto *p:{&rgb,&depth,&imu,&other}) ok=ok && recorder.submit(*p);
    recorder.stop(); recorder.join();
    Reader reader;
    ok=ok && recorder.error().isEmpty() && reader.open(recorder.directory(),error)
        && reader.size()==4 && reader.info().syncRgbHz==30;
    Session replay(Session::Source::Simulation);
    for (int i=0;ok && i<4;++i) {
        Packet p;
        ok=reader.read(i,p,error) && replay.push(p);
    }
    check("MOTION_SYN1_RECORD_READBACK_NO_INTERMEDIATE_REUSE",ok && replay.video().sequence==2
          && replay.depth().sync==group && replay.depth().pairedWith(replay.pairedVideo())
          && !replay.depth().pairedWith(replay.video()));
}

void capabilityLoss(const Check &check,const QString &folder) {
    for (bool base:{false,true}) {
        Session camera(Session::Source::Camera);
        Demo source;
        auto feed=[&](qint64 end){
            bool ok=true;
            while (source.nextNs()<=end) {
                auto p=source.next();
                p.arrivalNs=Packet::nowNs();
                ok=camera.push(p) && ok;
            }
            return ok;
        };
        QString error;
        const bool held=feed(100000000) && !camera.tripleReady() && !camera.startRecording(folder,true,error);
        CxwlDepthDeviceCapabilities caps{};
        caps.size=sizeof(caps); caps.rgb_count=caps.tof_count=caps.imu_count=1;
        caps.depth_modes=caps.imu_modes=63; caps.tof_mount_degrees=CXWL_TOF_MOUNT_90;
        camera.setDeviceCapabilities(caps);
        const bool started=held && camera.startRecording(folder,true,error) && feed(210000000);
        const auto serial=camera.captureSerial();
        if (base) {
            caps.imu_count=caps.imu_modes=0;
            camera.setDeviceCapabilities(caps);
        } else camera.clearDeviceCapabilities();
        const auto &rec=camera.recorder();
        check(base?"MOTION_BASE_INTERRUPTS_RECORDING":"MOTION_LOST_STATUS_INTERRUPTS_RECORDING",
              started && !rec.writing() && !camera.tripleReady() && camera.captureSerial()!=serial
              && !camera.imuFresh() && !camera.imagesFresh() && !camera.hasImu(1)
              && !camera.video().sequence && !camera.pairedVideo().sequence && !camera.depth().sequence
              && drain(camera) && !rec.error().isEmpty() && manifest(rec.directory())["status"]=="incomplete");
    }
}

void recording(const Check &check,const QString &path) {
    QTemporaryDir temp(QFileInfo(path).absolutePath()+"/motion-XXXXXX");
    check("MOTION_RECORDING_TEMPORARY_FOLDER",temp.isValid());
    if (!temp.isValid()) return;
    capabilityLoss(check,temp.path());
    synchronizedFrames(check,temp.path());
    jpegOrdering(check,temp.path());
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
    {
        Recorder calibrated;
        auto info=s.info();
        info.lossless=true;
        info.correction=ImuCorrection{{.1f,.1f,.1f},{1,.99f,1.01f},{.02f,-.04f,0},5};
        bool saved=calibrated.start(temp.path(),info,error);
        for (const auto &p:data) saved=saved && calibrated.submit(p);
        calibrated.stop(); calibrated.join();
        saved=saved && reader.open(calibrated.directory(),error) && reader.info().correction
            && reader.info().correction->json()==info.correction->json();
        for (int i=0;i<data.size() && saved;++i) {
            if (data[i].stream!=Stream::Imu) continue;
            Packet raw;
            saved=reader.read(i,raw,error) && raw.samples.size()==data[i].samples.size()
                && !std::memcmp(raw.samples.constData(),data[i].samples.constData(),raw.samples.size()*sizeof(CxwlDepthImuSample));
        }
        reader.close();
        check("MOTION_RECORD_CALIBRATION_PRESERVES_RAW_IMU",saved);
        if (saved) {
            auto meta=manifest(calibrated.directory());
            meta.remove("imu_correction");
            QFile file(calibrated.directory()+"/session.json");
            const bool changed=file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(meta).toJson())>0;
            file.close();
            check("MOTION_REJECT_UNBOUND_ACCEL_CORRECTION",changed && !reader.open(calibrated.directory(),error));
        }
    }
    indexIntegrity(check,dir);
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
    for (const auto &fault : QStringList{"CLEAR","RECONNECT","FAULT","IMU_TIMEOUT","RGB_TIMEOUT","TOF_TIMEOUT"}) {
        Session interrupted(Session::Source::Simulation);
        Demo source;
        while (source.nextNs()<=100000000) interrupted.push(source.next());
        bool ok=interrupted.startRecording(temp.path(),true,error);
        while (source.nextNs()<=200000000) ok=interrupted.push(source.next()) && ok;
        if (fault=="CLEAR") interrupted.clearCapture();
        else if (fault=="RECONNECT") {
            auto next=source.next(); ++next.sessionEpoch;
            next.generation="reconnected";
            ok=interrupted.push(next) && ok;
        } else if (fault=="FAULT") {
            CxwlDepthMotionStatus status{};
            status.session_epoch=interrupted.info().epoch;
            status.state=CXWL_MOTION_FAULT;
            interrupted.setStatus(status);
        } else {
            const auto missing=fault=="IMU_TIMEOUT"?Stream::Imu:(fault=="RGB_TIMEOUT"?Stream::Rgb:Stream::Tof);
            // No refresh timer runs here. Arrivals on the remaining streams
            // must end the recording even while the event loop is busy.
            while (source.nextNs()<=750000000 && interrupted.recorder().writing()) {
                auto p=source.next();
                if (p.stream!=missing) ok=interrupted.push(p) && ok;
            }
            ok=ok && (missing==Stream::Imu
                ? (!interrupted.imuFresh() && interrupted.imagesFresh())
                : (interrupted.imuFresh() && !interrupted.imagesFresh()));
        }
        const auto &writer=interrupted.recorder();
        const bool done=ok && !writer.writing() && drain(interrupted);
        const auto report=manifest(writer.directory());
        check(QString("MOTION_ABORT_DRAINS_AS_INCOMPLETE_%1").arg(fault),
              done && report["status"]=="incomplete" && !writer.error().isEmpty()
              && !report["error"].toString().isEmpty() && report["rgb_count"].toInt()>0
              && report["imu_count"].toInt()>0 && report["tof_count"].toInt()>0
              && !reader.open(writer.directory(),error));
    }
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
void playbackGap(const Check &check,const QString &path) {
    QTemporaryDir temp(QFileInfo(path).absolutePath()+"/motion-gap-XXXXXX");
    Recorder writer;
    Demo demo;
    QString error;
    const auto rgb=demo.next();
    RecordingInfo info;
    info.simulated=info.calibrated=info.lossless=true;
    info.generation=rgb.generation; info.mode=rgb.mode; info.epoch=rgb.sessionEpoch;
    if (!temp.isValid() || !writer.start(temp.path(),info,error)) {
        check("MOTION_GAP_FIXTURE",false); return;
    }
    auto first=rgb; first.rgb=rgb.rgb.scaled(160,90);
    bool ok=writer.submit(first);
    while (demo.nextNs()<=1650000000) {
        auto p=demo.next();
        const auto elapsed=p.arrivalNs-rgb.arrivalNs;
        if (elapsed>500000000 && elapsed<(p.stream==Stream::Imu?1200000000:1100000000)) continue;
        if (p.stream==Stream::Rgb) p.rgb=p.rgb.scaled(160,90);
        ok=writer.submit(p) && ok;
    }
    writer.stop(); writer.join();
    Session session(Session::Source::Simulation);
    Player player(&session);
    ok=ok && writer.error().isEmpty() && player.open(writer.directory(),error);
    check("MOTION_GAP_FIXTURE",ok && session.info().gaps);
    if (!ok) return;
    player.pause(true);
    const auto at=[&](qint64 ns) {
        player.seek(ns);
        return waitForSeek(&player) && player.paused() && player.positionNs()==ns;
    };
    const bool ready=at(500000000) && session.pose().valid;
    auto foreign=rgb;
    ++foreign.sessionEpoch;
    check("MOTION_REPLAY_CANNOT_SWITCH_CAPTURE",!session.push(foreign) && session.info().epoch==info.epoch);
    QThread::msleep(270);
    session.refresh();
    check("MOTION_PAUSED_REPLAY_HOLDS_SENSOR_TIME",ready && session.imuFresh() && session.imagesFresh());
    check("MOTION_SEEK_INTO_IMU_GAP_EXPIRES_LEVEL_ONLY",at(800000000) && !session.imuFresh()
          && !session.pose().valid && session.imagesFresh()
          && !session.levelAt(info.generation,session.depth().sourceNs));
    check("MOTION_TIMEOUT_COUNTS_A_SINGLE_POSE_RESET",session.attitude().resets()==1);
    check("MOTION_SEEK_INTO_IMAGE_GAP",at(1000000000) && !session.imagesFresh());
    check("MOTION_IMAGES_RETURN_BEFORE_IMU",at(1150000000) && session.imagesFresh() && !session.imuFresh());
    check("MOTION_REACQUIRE_REQUIRES_REST",at(1250000000) && session.imuFresh() && !session.pose().valid
          && session.attitude().resets()==1);
    check("MOTION_BACKWARD_SEEK_RECOVERS_FRESH_POSE",at(500000000) && session.imuFresh() && session.pose().valid
          && session.attitude().resets()==0);
    player.pause(false);
    QElapsedTimer wait; wait.start();
    while (player.positionNs()<800000000 && wait.elapsed()<1000) {
        QApplication::processEvents();
        QThread::msleep(2);
    }
    player.pause(true);
    check("MOTION_TIMED_REPLAY_ADVANCES_WITHOUT_PACKETS",player.positionNs()>=800000000
          && player.positionNs()<1000000000 && !session.imuFresh() && !session.pose().valid
          && session.imagesFresh());
}
#ifndef DCTS_CUSTOMER_BUILD
void cameraBody(const Check &check) {
    // Direct orthogonal views exercise occlusion, not just resource presence.
    CameraBody model;
    const auto render=[&](QVector3D eye) {
        QImage frame(360,360,QImage::Format_ARGB32_Premultiplied);
        frame.fill(Qt::transparent);
        QMatrix4x4 view;
        view.lookAt(eye,{0,0,0},{0,-1,0});
        QPainter painter(&frame);
        model.paint(painter,{180,180},360./39.,view);
        painter.end();
        return frame;
    };
    const auto front=render({0,0,95});
    const auto cached=render({0,0,95});
    const auto side=render({95,0,0});
    const auto back=render({0,0,-95});
    // Project the window centres (6.58 and -3.77 mm) from the STEP cover.
    const auto left=front.pixel(113,180), right=front.pixel(218,180);
    check("MOTION_MICRORGBD_BOTH_FRONT_WINDOWS",qAlpha(left)==255 && qAlpha(right)==255
          && qBlue(left)-qRed(left)>35 && qBlue(right)-qGreen(right)>20);
    check("MOTION_MICRORGBD_CONNECTOR_AND_MOUNTING_HOLES",
          qGray(side.pixel(157,180))>40 && qGray(side.pixel(128,180))<30
          && qGray(side.pixel(128,98))<30 && qGray(side.pixel(128,262))<30);
    check("MOTION_MICRORGBD_BACK_OCCLUDES_WINDOWS",qGray(back.pixel(247,180))>45
          && qGray(back.pixel(142,180))>45 && qAlpha(back.pixel(180,180))==255);
    check("MOTION_MICRORGBD_POSE_CACHE_AND_RETURN",front==cached && front!=back && front!=side
          && front==render({0,0,95}) && qAlpha(front.pixel(10,10))==0);
}
#endif

void demoAndReplay(const Check &check,LanguageManager &language,const QString &path) {
    const auto original=language.language();
    language.setLanguage(LanguageManager::Language::English,false);
    Window w(nullptr, nullptr, Workbench::contactFactoryFor());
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
    check("MOTION_OFFLINE_CONTROLS_NO_HARDWARE",ui && record->isHidden() && !record->isEnabled() && player && player->paused()
          && s->source()==Session::Source::Simulation && s->info().simulated);
    if (!ui) { language.setLanguage(original,false); return; }
    auto *demo=w.findChild<QPushButton *>("motionDemo");
    if (demo) demo->click();
    player->pause(true);
    QString error;
    while (player->positionNs()<500000000 && player->step()) {}
    s->refresh();
    record->click();
    auto *preview=w.findChild<QWidget *>("motionCapturePreview");
    check("MOTION_DEMO_HAS_NO_UI_RECORDING",demo && tabs->currentIndex()==2 && preview && preview->property("hasFrame").toBool()
          && s->tripleReady() && !record->isEnabled() && record->isHidden() && !s->recorder().open());
    tabs->setCurrentIndex(0);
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
    check("MOTION_OFFLINE_ANALYSIS_TAB",review && tabs->count()==5 && selector && selector->count()==4);
    auto *slam=w.findChild<SlamPanel *>();
    auto *modes=w.findChild<QComboBox *>("motionSlamMode");
    auto *views=w.findChild<QComboBox *>("motionSlamView");
    auto *events=w.findChild<QComboBox *>("motionSlamEvents");
    auto *clock=w.findChild<QCheckBox *>("motionSlamClock");
    check("MOTION_OFFLINE_SLAM_TAB",slam && modes && views && events && clock && views->count()==3
          && tabs->tabText(4)==QStringLiteral("视觉惯性 SLAM") && !slam->running());
    tabs->setCurrentIndex(2);
    auto *sourceLabel=w.findChild<QLabel *>("motionSource");
    auto *trajectory=w.findChild<QPushButton *>("motionSlamSaved");
    auto *analysis=w.findChild<QPushButton *>("motionAnalyseSaved");
    check("MOTION_SIMULATED_FILE_EXPLICIT",sourceLabel && sourceLabel->text().contains(QStringLiteral("模拟"))
        && record->isHidden() && trajectory && trajectory->isVisible() && analysis && analysis->isVisible()
        && image("recording-compact"));
    if (analysis) analysis->click();
    check("MOTION_ANALYSIS_SHORTCUT",tabs->currentIndex()==3 && image("analysis-ready"));
    tabs->setCurrentIndex(2);
    if (trajectory) trajectory->click();
    auto *beginSlam=w.findChild<QPushButton *>("motionSlamBegin");
    auto *runSlam=w.findChild<QPushButton *>("motionSlamRun");
    check("MOTION_SLAM_SHORTCUT",tabs->currentIndex()==4 && beginSlam && runSlam
        && beginSlam->isVisible()==runSlam->isEnabled() && image("slam-ready"));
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
    const auto slamDir=qEnvironmentVariable("CXWL_MOTION_SLAM_DIR");
    if (!slamDir.isEmpty()) {
        const auto manifest=QDir(slamDir).filePath("slam.json");
        SlamResult model;
        Reader other;
        check("MOTION_SLAM_REJECTS_DIFFERENT_RECORDING",other.open(root,error) && !model.open(&other,manifest));
        const bool ok=slam && modes && views && w.play(source);
        if (ok) {
            player->pause(true); player->seek(6000000000);
            w.resize(1090,750);
        }
        const bool loaded=ok && waitForSeek(player) && w.openSlam(manifest) && modes->count()==4
            && model.open(player->recording(),manifest) && model.paths.size()==4;
        check("MOTION_SLAM_LOAD_FOUR_METHODS",loaded);
        if (loaded) {
            const auto &fused=model.paths[0], &vio=model.paths[1];
            check("MOTION_SLAM_MATCHED_FRAMES",fused.poses.size()==480 && fused.located==480 && fused.loops>=1
                  && vio.located>=475 && model.nearest(6000000000)>=0 && model.nearest(18000000000)==-1);
            check("MOTION_SLAM_NATIVE_AND_ESTIMATED_SEPARATE",fused.mapKind=="native" && fused.vertices>5000
                  && vio.mapKind=="visual" && vio.vertices>=50 && !vio.points.isEmpty());
            check("MOTION_SLAM_SCREEN_TRAJECTORY",image("slam-route-zh"));
            auto jump=[&](const QString &label,const QString &state) {
                if (!events || !events->isEnabled()) return false;
                const int event=events->findText(label,Qt::MatchContains);
                if (event<0) return false;
                const auto time=events->itemData(event).toLongLong();
                events->setCurrentIndex(event);
                events->activated(event);
                if (!waitForSeek(player) || !player->paused() || player->positionNs()!=time) return false;
                const auto i=model.nearest(time);
                return i>=0 && model.paths[modes->currentIndex()].poses[i].state==state
                    && events->currentIndex()==-1;
            };
            check("MOTION_SLAM_JUMP_TO_LOOP",jump(QStringLiteral("回环"),"loop"));
            player->seek(6000000000);
            check("MOTION_SLAM_RETURN_TO_POSITION",waitForSeek(player));
            views->setCurrentIndex(1);
            check("MOTION_SLAM_SCREEN_CLOUD",image("slam-map-zh"));
            auto *scene=slam->findChild<QWidget *>("motionSlamCanvas");
            if (scene) {
                const QPoint point(scene->width()-100,150);
                QMouseEvent click(QEvent::MouseButtonPress,point,scene->mapToGlobal(point),
                                  Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(scene,&click);
            }
            check("MOTION_SLAM_LEGEND_SELECTS_MODE",scene && modes->currentIndex()==1);
            modes->setCurrentIndex(1);
            check("MOTION_SLAM_SCREEN_LANDMARKS",image("slam-vio-zh"));
            modes->setCurrentIndex(3); views->setCurrentIndex(2);
            check("MOTION_SLAM_SCREEN_OVERLAY",image("slam-overlay-zh"));
            language.setLanguage(LanguageManager::Language::English,false);
            w.resize(760,550);
            check("MOTION_SLAM_COMPACT_EN",image("slam-compact-en") && tabs->tabText(4)=="Visual-inertial SLAM"
                  && w.width()<801 && w.height()<590);
            const auto *heading=w.findChild<QLabel *>("motionSource");
            const auto *open=w.findChild<QPushButton *>("motionOpen");
            check("MOTION_SLAM_COMPACT_CONTROLS",open && heading
                  && open->geometry().right()<w.width() && open->width()>=open->fontMetrics().horizontalAdvance(open->text())
                  && heading->width()>=heading->fontMetrics().horizontalAdvance(heading->text()));
            language.setLanguage(LanguageManager::Language::SimplifiedChinese,false);
            check("MOTION_SLAM_COMPACT_ZH",image("slam-compact-zh") && w.width()<801 && w.height()<590);
            slamFiles(check,slamDir,player->recording(),current);
            slamWorker(check,slam,modes,player,current);
            player->demo(); player->pause(true);
            QApplication::processEvents();
            check("MOTION_SLAM_NO_STALE_SOURCE",modes->count()==0 && events && !events->count() && clock && !clock->isChecked()
                  && !slam->running() && !w.openSlam(manifest));
            const auto cases=qEnvironmentVariable("CXWL_MOTION_SLAM_CASES_DIR");
            if (!cases.isEmpty()) {
                // Load through the same immediate play/open path as the offline launcher.
                w.resize(1090,750);
                views->setCurrentIndex(0);
                for (const QString &name:QStringList{"blackout","other_scene","imu_drift","tof_drift",
                                                     "depth_burst","depth_jump","no_mount","calibrated"}) {
                    const QDir results(cases+"/"+name+"-results");
                    const auto folders=results.entryList({"Slam_*"},QDir::Dirs);
                    const QString file=folders.size()==1?results.filePath(folders.first()+"/slam.json"):QString();
                    bool opened=!file.isEmpty() && w.play(cases+"/"+name+"/session.json") && w.openSlam(file)
                        && model.open(player->recording(),file) && !model.paths.isEmpty();
                    check("MOTION_SLAM_REPLAY_"+name,opened);
                    if (!opened) continue;
                    const auto &track=model.paths.first();
                    if (name=="blackout" || name=="other_scene") {
                        const bool recovery=name=="blackout";
                        player->pause(true);
                        player->seek(recovery?6500000000LL:9000000000LL);
                        const bool positioned=waitForSeek(player);
                        const auto i=model.nearest(player->positionNs());
                        check("MOTION_SLAM_MAP_"+name,positioned && i>=0
                              && track.recovered==(recovery?1:0) && track.components==(recovery?1:2)
                              && (recovery?!track.poses[i].valid():track.poses[i].component==2)
                              && image("slam-"+name+"-zh"));
                        if (recovery) {
                            check("MOTION_SLAM_JUMP_TO_LOSS",jump(QStringLiteral("跟踪丢失"),"lost"));
                            check("MOTION_SLAM_JUMP_TO_RECOVERY",jump(QStringLiteral("重定位"),"relocalization"));
                        }
                    } else if (name=="imu_drift" || name=="tof_drift") {
                        const bool badImu=name=="imu_drift";
                        const auto reason=model.timing[badImu?"imu":"depth"].toObject()["reason"].toString();
                        const auto *notice=slam->findChild<QLabel *>("motionSlamMessage");
                        check("MOTION_SLAM_CLOCK_"+name,notice && notice->text().contains(QStringLiteral("时间戳"))
                              && reason=="unstable_clock" && model.paths.size()==4
                              && model.paths[badImu?1:3].located==0 && track.located>=475);
                    }
                }
            }
            const auto recovery=qEnvironmentVariable("CXWL_MOTION_SLAM_RECOVERY_DIR");
            if (!recovery.isEmpty()) {
                for (const QString &name:QStringList{"blank","hand"}) {
                    const QDir folder(recovery+"/"+name+"-results");
                    const auto dirs=folder.entryList({"Slam_*"},QDir::Dirs);
                    const QString file=dirs.size()==1?folder.filePath(dirs.first()+"/slam.json"):QString();
                    const bool opened=!file.isEmpty() && w.play(recovery+"/"+name+"/session.json")
                        && w.openSlam(file) && model.open(player->recording(),file) && model.paths.size()==4;
                    check("MOTION_SLAM_RECOVERY_"+name,opened);
                    if (!opened) continue;
                    player->pause(true);
                    if (name=="blank") {
                        check("MOTION_SLAM_TWO_BLANKS",model.paths[0].recovered==2
                              && jump(QStringLiteral("重定位"),"relocalization") && image("slam-return-zh"));
                    } else {
                        views->setCurrentIndex(1);
                        player->seek(6830000000LL);
                        const auto *notice=slam->findChild<QLabel *>("motionSlamMessage");
                        check("MOTION_SLAM_HAND_OCCLUSION",waitForSeek(player) && notice
                              && notice->text().contains(QStringLiteral("遮挡"))
                              && model.paths[0].located==480 && model.paths[0].components==1
                              && image("slam-occlusion-zh"));
                        modes->setCurrentIndex(3);
                        check("MOTION_SLAM_HAND_DEPTH_GAP",jump(QStringLiteral("跟踪丢失"),"lost")
                              && image("slam-occlusion-depth-zh"));
                    }
                }
            }
            const auto turns=qEnvironmentVariable("CXWL_MOTION_SLAM_TURNS_DIR");
            if (!turns.isEmpty()) {
                const QDir reports(turns+"/turns-results");
                const auto dirs=reports.entryList({"Slam_*"},QDir::Dirs);
                const auto file=dirs.size()==1?reports.filePath(dirs.first()+"/slam.json"):QString();
                const bool opened=!file.isEmpty() && w.play(turns+"/turns/session.json") && w.openSlam(file)
                    && model.open(player->recording(),file) && model.paths.size()==4;
                check("MOTION_SLAM_FAST_TURN_REPLAY",opened);
                if (opened) {
                    player->pause(true);
                    views->setCurrentIndex(2);
                    modes->setCurrentIndex(2);
                    check("MOTION_SLAM_FAST_TURN_GYRO",model.paths[2].mode=="gyro_depth"
                          && model.paths[2].located==480 && model.paths[2].components==1
                          && model.paths[2].recovered==0 && jump(QStringLiteral("回环"),"loop")
                          && image("slam-turn-zh"));
                    const auto timing=qEnvironmentVariable("CXWL_MOTION_SLAM_TIMING_DIR");
                    if (!timing.isEmpty()) {
                        const QDir root(timing);
                        const auto list=root.entryList({"Slam_*"},QDir::Dirs);
                        const auto path=list.size()==1?root.filePath(list.first()+"/slam.json"):QString();
                        const auto *notice=slam->findChild<QLabel *>("motionSlamMessage");
                        check("MOTION_SLAM_TIMING_SHIFTED_REPLAY",!path.isEmpty() && w.openSlam(path)
                              && model.open(player->recording(),path) && model.paths.size()==4
                              && model.paths[1].located>=475 && notice && notice->text().contains(QStringLiteral("毫秒"))
                              && model.timing["clock_refinement"].toObject()["applied_ms"].toInt()<=-30
                              && image("slam-timing-zh"));
                    }
                }
            }
        }
    }
#endif
    w.close();
    language.setLanguage(original,false); QApplication::processEvents();
}
}

void runMotionTests(SensorMainWindow &window,LanguageManager &language,const QString &path,const Check &check) {
    auto *display=window.findChild<QAction *>("motionDisplayAction");
    auto *record=window.findChild<QAction *>("motionRecordingAction");
    check("MOTION_OFFLINE_GUARD",qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")=="1");
    if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")!="1") return;
    auto *faces=window.findChild<QAction *>("motionFacesAction");
    check("MOTION_CALIBRATION_NEEDS_IMU",faces && !faces->isVisible() && !faces->isEnabled());
    levelReadings(check);
    multiPosition(check,language,path);
    if (AppEdition::Customer) {
        check("MOTION_CUSTOMER_LEVEL_NEEDS_IMU",display && !display->isVisible() && !display->isEnabled() && !record);
        check("MOTION_CUSTOMER_OMITS_CAMERA_ASSETS",!QDir(":/motion/microrgbd").exists());
        auto *sdk=window.session()->depthSdk();
        check("MOTION_CUSTOMER_INDEPENDENT_IMU",!window.findChild<QCheckBox *>("rvPointCloudAutoLevel")
              && sdk->motionRequested() && !sdk->requestedSyncHz());
        sdk->motion()->selectDevice("level-ui-test");
        CxwlDepthDeviceCapabilities caps{};
        caps.size=sizeof(caps); caps.rgb_count=caps.tof_count=caps.imu_count=1; caps.depth_modes=caps.imu_modes=63;
        sdk->motion()->setDeviceCapabilities(caps); sdk->motion()->refresh();
        check("MOTION_CUSTOMER_CALIBRATION_MENU",faces && faces->isVisible() && faces->isEnabled()
              && display && display->isVisible() && display->isEnabled() && !sdk->setRequestedSyncHz(15));
        if (display) display->trigger();
        auto *view=window.findChild<Window *>("motionWindow");
        auto *tabs=view?view->findChild<QTabWidget *>("motionTabs"):nullptr;
        check("MOTION_CUSTOMER_LEVEL_AND_SPATIAL",view && view->isVisible() && view->session()==sdk->motion() && !view->player()
              && tabs && tabs->count()==2 && view->findChild<QWidget *>("motionSpatialView") && !view->findChild<QComboBox *>("motionSyncProfile")
              && !view->findChild<QPushButton *>("motionRecord") && !view->findChild<QPushButton *>("motionDemo")
              && !view->findChild<QPushButton *>("motionOpen") && view->findChild<QPushButton *>("motionFaces"));
        levelWindow(view,language,path,check);
        if (faces) faces->trigger();
        auto *dialog=window.findChild<CalibrationDialog *>();
        check("MOTION_CUSTOMER_CALIBRATION_DIALOG",dialog && dialog->isVisible());
        sdk->motion()->clearCapture(); sdk->motion()->refresh();
        check("MOTION_CUSTOMER_LOSS_CLOSES_CALIBRATION_AND_LEVEL",faces && !faces->isVisible() && dialog && !dialog->isVisible()
              && display && !display->isVisible() && view && !view->isVisible());
        return;
    }
    check("MOTION_SDK_VERSION_340",QString::fromLatin1(CXWL_DEPTH_VERSION)=="3.4.0");
#ifndef DCTS_CUSTOMER_BUILD
    cameraBody(check);
#endif
    startup(check); data(check); attitude(check); recording(check,path); playbackGap(check,path);
    auto *sdk=window.session()->depthSdk();
    auto *session=sdk->motion();
    auto *level=window.findChild<QCheckBox *>("rvPointCloudAutoLevel");
    const auto hidden=[&]{ return display && !display->isVisible() && !display->isEnabled()
        && record && !record->isVisible() && !record->isEnabled() && level && level->isHidden() && !level->isEnabled(); };
    check("MOTION_NO_DEVICE_NO_TOOLS",hidden());
    session->selectDevice("level-ui-test");
    CxwlDepthDeviceCapabilities caps{};
    caps.size=sizeof(caps); caps.rgb_count=caps.tof_count=1; caps.depth_modes=63;
    auto deliver=[&]{session->setDeviceCapabilities(caps); session->refresh();};
    deliver();
    if (display) display->trigger();
    check("MOTION_BASE_NO_TOOLS",hidden() && !window.findChild<Motion::Window *>("motionWindow"));
    caps.imu_modes=63; deliver();
    check("MOTION_MISSING_SENSOR_DESPITE_MODE_BITS",hidden());
    caps.imu_count=1; caps.imu_modes=0; deliver();
    check("MOTION_NO_IMU_MODE",hidden());
    caps.imu_modes=63; caps.depth_modes=0; deliver();
    check("MOTION_DISJOINT_MODE_MASKS",hidden());
    caps.depth_modes=63; deliver();
    check("MOTION_VALID_IMU_VISIBLE",sdk->motionToolsAvailable() && display && display->isVisible() && faces && faces->isVisible()
          && record && record->isVisible() && level && !level->isHidden() && level->isEnabled()
          && !session->hasImu(0) && !session->hasImu(7) && session->hasImu(6));
    if (display) display->trigger();
    QApplication::processEvents();
    auto *view=window.findChild<Motion::Window *>("motionWindow");
    auto *tabs=view?view->findChild<QTabWidget *>("motionTabs"):nullptr;
    auto *start=view?view->findChild<QPushButton *>("motionCapture"):nullptr;
    check("MOTION_MENU_REUSES_ONE_STOPPED_SESSION",view && tabs && tabs->currentIndex()==0 &&
          view->session()==window.session()->depthSdk()->motion() && !view->player() && start && !start->isEnabled());
    levelWindow(view,language,path,check);
    if (record) record->trigger();
    check("MOTION_RECORD_MENU_AND_CLOUD_CONTROL",tabs && tabs->currentIndex()==2 &&
          window.findChild<QCheckBox *>("rvPointCloudAutoLevel") && window.session()->userStopped());
    auto *recordButton=view?view->findChild<QPushButton *>("motionRecord"):nullptr;
    check("MOTION_LIVE_NO_RECORDING_WITHOUT_FRAMES",recordButton && recordButton->isVisible()
          && !recordButton->isEnabled() && !view->findChild<QPushButton *>("motionDemo") && !session->recorder().open());
    auto *request=view?view->findChild<QCheckBox *>("motionRequested"):nullptr;
    const bool requested=sdk->motionRequested();
    auto *profiles=view?view->findChild<QComboBox *>("motionSyncProfile"):nullptr;
    const int savedHz=sdk->requestedSyncHz();
    check("MOTION_NEXT_START_ONLY",profiles && profiles->count()==3 && !sdk->setRequestedSyncHz(25)
          && sdk->setRequestedSyncHz(30) && sdk->requestedSyncHz()==30 && sdk->activeSyncHz()==0);
    sdk->setRequestedSyncHz(savedHz);
    if (request) request->click();
    check("MOTION_CAN_REENABLE_ON_IMU_ONLY",request && sdk->motionRequested()!=requested && display->isVisible());
    if (request) request->click();
    const bool wasChecked=level && level->isChecked();
    if (level) level->setChecked(true);
    caps.imu_count=caps.imu_modes=0; deliver();
    check("MOTION_IMU_TO_BASE_CLOSES_AND_PRESERVES_PREFERENCE",hidden() && view && !view->isVisible()
          && level->isChecked() && sdk->motionRequested()==requested && !sdk->setRequestedSyncHz(30));
    if (level) level->setChecked(wasChecked);
    caps.imu_count=1; caps.imu_modes=63; deliver();
    if (record) record->trigger();
    check("MOTION_BASE_TO_IMU_RESTORES_TOOLS",view && view->isVisible() && tabs && tabs->currentIndex()==2);
    caps.size=0; deliver();
    check("MOTION_BAD_CAPS_HIDE_TOOLS",hidden() && view && !view->isVisible());
    session->clearCapture(); session->refresh();
    demoAndReplay(check,language,path);
}
