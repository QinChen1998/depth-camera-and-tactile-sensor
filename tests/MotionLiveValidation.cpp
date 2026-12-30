// Developer checks on one previously registered camera. No discovery, enrollment,
// settings in the user's profile, peripheral autostart or file maintenance.
#include "../sensors/DepthSdkClient.h"
#include "../sensors/RvSessionController.h"
#include "../sensors/RvPointCloudWidget.h"
#include "../sensors/SceneInstanceBuffer.h"
#include "../sensors/modules/WorkspaceModule.h"
#include "../sensors/motion/MotionGeometry.h"
#include "../sensors/motion/MotionReview.h"
#include "../sensors/motion/MotionWindow.h"
#include "../sensors/motion/MotionSlam.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QTabWidget>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
using namespace Motion;

struct Result {
    QString path;
    QDir output;
    QJsonObject checks, data;
    bool passed=true;
    void test(const QString &name, bool ok) {
        checks[name]=ok; passed &= ok;
    }
    bool save(bool finished=false) {
        data["checks"]=checks;
        data["finished"]=finished;
        data["passed"]=finished && passed;
        QSaveFile file(path);
        const auto json=QJsonDocument(data).toJson();
        return file.open(QIODevice::WriteOnly) && file.write(json)==json.size() && file.commit();
    }
    bool grab(QWidget &widget,const QString &name) const {
        return widget.grab().save(output.filePath(name+".png"));
    }
};

template<class Condition>
bool waitUntil(int ms, Condition done) {
    QElapsedTimer clock;
    clock.start();
    do {
        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents,10);
        if (done()) return true;
        QThread::msleep(2);
    } while (clock.elapsed()<ms);
    return done();
}

QJsonArray xyz(const QVector3D &v) { return {v.x(),v.y(),v.z()}; }

QJsonObject snapshot(const Session &s) {
    const auto &imu=s.status();
    const auto &p=s.pose();
    const auto &d=s.depth();
    return {{"mode",int(s.info().mode)},{"epoch",qint64(s.info().epoch)},
        {"imu_epoch",int(imu.imu_epoch)},{"imu_profile",int(imu.profile)},{"imu_state",int(imu.state)},
        {"grid",QJsonArray{d.grid.width(),d.grid.height()}},{"tof_sequence",qint64(d.sequence)},
        {"rgb_sequence",qint64(s.video().sequence)},{"imu_samples",qint64(s.samplesReceived())},
        {"sdk_received",qint64(imu.samples_received)},{"sdk_dispatched",qint64(imu.samples_dispatched)},
        {"rate_hz",s.rate()},{"missing",qint64(s.missingSamples())},
        {"host_dropped",qint64(imu.host_dropped_samples)},{"source_missing",qint64(imu.source_missing_samples)},
        {"fifo_restarts",qint64(imu.fifo_restarts)},{"pipe_gaps",qint64(imu.pipe_gaps)},
        {"invalid_times",qint64(s.attitude().invalidTimes())},{"queue_peak",int(imu.queue_high_water)},
        {"isolated_ticks",qint64(s.attitude().isolatedTicks())},
        {"resets",qint64(s.attitude().resets())},{"mount_calibrated",s.info().calibrated},
        {"pose_valid",p.valid},{"stationary",p.stationary},{"saturated",p.saturated},
        {"board_ns",qint64(p.boardNs)},{"accel_m_s2",xyz(p.acceleration)},{"angular_rad_s",xyz(p.angularRate)},
        {"bias_rad_s",xyz(s.attitude().bias())},{"force_m_s2",p.acceleration.length()},
        {"orientation",QJsonArray{p.orientation.scalar(),p.orientation.x(),p.orientation.y(),p.orientation.z()}},
        {"roll_deg",p.roll()},{"pitch_deg",p.pitch()},{"relative_yaw_deg",p.heading()}};
}

bool continuousStream(const Session &s) {
    const auto &v=s.status();
    const auto hz=s.info().syncRgbHz;
    const auto profile=hz==30?CXWL_MOTION_SYNC_RGB30:hz==15?CXWL_MOTION_SYNC:CXWL_MOTION_IMU;
    return s.tripleReady() && s.info().epoch==v.session_epoch && v.profile==profile
        && v.state==CXWL_MOTION_RAW_READY && !s.missingSamples() && !v.host_dropped_samples
        && !v.source_missing_samples && !v.fifo_restarts && !v.pipe_gaps
        && s.rate()>0 && std::isfinite(s.rate());
}

// Inspect only measured cells within the displayed crop. The first click
// freezes the overlay, allowing us to repeat the exact same pick on replay.
void measure(Window &window, Result &out) {
    auto *s=window.session();
    auto *area=window.findChild<QWidget *>("motionRgbOverlay");
    auto *clear=window.findChild<QPushButton *>("motionResume");
    auto *label=window.findChild<QLabel *>("motionReadout");
    auto *level=window.findChild<QCheckBox *>("motionLevelCloud");
    out.test("spatial_controls",area && label && level && clear);
    if (!area || !clear || !level || !label) return;
    window.showPage(1);
    waitUntil(4000,[&]{return s->imagesFresh() && s->pairedVideo().sequence>0 && area->isVisible();});
    auto &d=s->depth();
    auto &v=s->pairedVideo();
    if (!s->info().referenceProjectionAllowed()) {
        const auto *quality=window.findChild<QLabel *>("motionQuality");
        out.test("incompatible_projection_disabled",quality && !quality->text().isEmpty() && !clear->isEnabled());
        out.data["measurement"]="incompatible ToF mount";
        return;
    }
    out.test("paired_video_available",d.grid==QSize(48,32) && v.sequence);
    if (d.grid!=QSize(48,32) || !v.sequence) {
        out.data["measurement"]="no compatible registered pair";
        return;
    }
    const auto raw=d.xyz;
    const auto range=d.radial;
    const auto points=cloud(d);
    const auto plane=fitPlane(points);
    const auto targets=findTargets(points,plane,d.grid.width());
    const auto size=QSizeF(2304,1296).scaled(area->size(),Qt::KeepAspectRatioByExpanding);
    const QPointF shift((area->width()-size.width())/2.,(area->height()-size.height())/2.);
    QVector<Point> visible;
    auto pos=[&](const Point &p) {return shift+QPointF(p.uv.x()*size.width(),p.uv.y()*size.height());};
    for (const auto &p:points)
        if (p.snr>=6 && area->rect().adjusted(3,3,-3,-3).contains(pos(p).toPoint())) visible.append(p);
    const auto delta=std::abs(v.arrivalNs-d.arrivalNs);
    out.test("paired_frame_identity",s->info().accepts(d) && s->info().accepts(v) && delta<=120000000);
    QJsonObject summary{{"points",points.size()},{"visible",visible.size()},{"plane_cells",plane.inliers},
        {"plane_rms_m",plane.rms},{"normal",xyz(plane.normal)},{"targets",targets.size()},
        {"pair_arrival_ms",delta/1.e6},{"correction_available",bool(s->poseAt(d.generation,d.sourceNs))}};
    out.test("two_reliable_cells",visible.size()>=2);
    if (visible.size()>=2) {
        const auto &a=visible.first(), &b=visible.last();
        auto pick=[&](const Point &p){
            const auto where=pos(p);
            QMouseEvent click(QEvent::MouseButtonPress,where,area->mapToGlobal(where),
                              Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(area,&click);
        };
        pick(a);
        const auto single=label->text();
        pick(b);
        summary["cells"]=QJsonArray{a.cell,b.cell};
        summary["distance_m"]=(a.optical-b.optical).length();
        summary["readout"]=label->text();
        if (plane.valid()) summary["heights_m"]=QJsonArray{plane.height(a.optical),plane.height(b.optical)};
        out.test("two_point_freeze",clear->isEnabled() && !single.isEmpty() && label->text()!=single);
        level->click();
        out.test("spatial_level_preserves_raw",d.xyz==raw && d.radial==range);
        out.test("spatial_snapshot",out.grab(window,"spatial"));
        clear->click();
        out.test("release_freeze",!clear->isEnabled());
    }
    out.data["measurement"]=summary;
}


// Optional extended IMU run. Only IMU bytes leave memory here. The callback
// copies a batch into a bounded buffer. File IO stays outside the SDK dispatch.
bool sampleImu(Session &s, Result &out,int seconds) {
    static_assert(sizeof(CxwlDepthImuSample)==80 && Q_BYTE_ORDER==Q_LITTLE_ENDIAN);
    QFile raw(out.output.filePath("still-imu.bin"));
    if (!raw.open(QIODevice::WriteOnly|QIODevice::NewOnly)) return false;
    const auto identity=s.info();
    const auto epoch=s.status().imu_epoch;
    const auto initialResets=s.attitude().resets();
    qint64 batches=0,invalidPose=0,moving=0;
    QJsonArray readings;
    QByteArray pending;
    qint64 count=0;
    quint64 last=0;
    bool continuous=true;
    QString firstFailure;
    auto fail=[&](const char *reason) {
        if (firstFailure.isEmpty()) firstFailure=QString::fromLatin1(reason);
        continuous=false;
    };
    // Delivery latency and board time describe different clocks. Sample
    // freshness at poll time without relying on the one-second UI snapshot.
    qint64 lastImu=0, maxImuGap=0, maxPollGap=0, lastPoll=Packet::nowNs();
    qint64 maxRgbAge=0, maxTofAge=0, maxImuAge=0;
    auto ages=[&](qint64 now) {
        if (lastImu) maxImuAge=std::max(maxImuAge,now-lastImu);
        if (s.video().arrivalNs) maxRgbAge=std::max(maxRgbAge,now-s.video().arrivalNs);
        if (s.depth().arrivalNs) maxTofAge=std::max(maxTofAge,now-s.depth().arrivalNs);
    };
    QObject context;
    QObject::connect(&s,&Session::imuBatchAccepted,&context,[&](const Packet &p) {
        if (!identity.accepts(p) || p.imuEpoch!=epoch) fail("generation");
        else if ((last && last+1!=p.sequence) || p.discontinuity || p.missing) fail("sequence");
        else if (pending.size()>1024*1024) fail("buffer_limit");
        if (!continuous) return;
        if (lastImu) maxImuGap=std::max(maxImuGap,p.arrivalNs-lastImu);
        lastImu=p.arrivalNs;
        last=p.samples.last().sequence;
        ++batches;
        if (!s.pose().valid || s.pose().saturated) ++invalidPose;
        else if (!s.pose().stationary) ++moving;
        count+=p.samples.size();
        pending.append(reinterpret_cast<const char *>(p.samples.constData()),p.samples.size()*80);
    });
    auto flush=[&]() {
        if (raw.write(pending)!=pending.size()) fail("write");
        pending.clear();
    };
    QElapsedTimer timer;
    timer.start();
    int next=0;
    waitUntil(seconds*1000,[&]{
        if (pending.size()>=65536) flush();
        if (timer.elapsed()>=next) {
            auto row=snapshot(s);
            row["elapsed_ms"]=timer.elapsed();
            readings.append(row);
            next+=1000;
            if (next%30000==0) {
                out.data["still_samples"]=count;
                out.data["last"]=row;
                if (!out.save()) fail("save_report");
            }
        }
        const auto now=Packet::nowNs();
        maxPollGap=std::max(maxPollGap,now-lastPoll);
        lastPoll=now;
        ages(now);
        if (!s.tripleReady()) {
            const bool imu=s.imuFresh(), images=s.imagesFresh();
            if (!imu && !images) fail("all_stale");
            else if (!imu) fail("imu_stale");
            else if (!images) fail("image_stale");
            else fail("not_ready");
        }
        return !continuous;
    });
    flush();
    out.data["still_samples"]=count;
    out.data["observations"]=readings;
    out.data["still_batches"]=batches;
    out.data["invalid_pose_batches"]=invalidPose;
    out.data["moving_batches"]=moving;
    out.test("still_attitude",batches>0 && !invalidPose && !moving && s.attitude().resets()==initialResets);
    if (timer.elapsed()<seconds*1000) fail("short_capture");
    if (!continuousStream(s) || !count) fail("final_stream_state");
    if (!raw.flush() || raw.size()!=count*80) fail("file_size");
    out.data["still_delivery"]=QJsonObject{
        {"elapsed_ms",timer.elapsed()},{"first_failure",firstFailure},
        {"max_poll_gap_ms",maxPollGap/1.e6},{"max_imu_arrival_gap_ms",maxImuGap/1.e6},
        {"max_imu_age_ms",maxImuAge/1.e6},{"max_rgb_age_ms",maxRgbAge/1.e6},
        {"max_tof_age_ms",maxTofAge/1.e6}};
    return continuous;
}

bool record(Window &window,Result &out,int seconds,bool lossless) {
    auto &s=*window.session();
    auto *recordButton=window.findChild<QPushButton *>("motionRecord");
    auto *raw=window.findChild<QCheckBox *>("motionLossless");
    auto *preview=window.findChild<QWidget *>("motionCapturePreview");
    auto *play=window.findChild<QPushButton *>("motionReplaySaved");
    auto *slam=window.findChild<QPushButton *>("motionSlamSaved");
    auto *target=window.findChild<QLineEdit *>("motionPath");
    const auto epoch=s.info().epoch;
    const auto generation=s.info().generation;
    const auto frame=s.video().sequence;
    const bool firstUse=s.info().syncRgbHz!=0;
    const bool ready=recordButton && raw && preview && play && slam && target
        && (firstUse?target->text().isEmpty():QDir(target->text())==out.output) && waitUntil(8000,[&]{
            return window.isVisible() && preview->isVisible() && preview->property("hasFrame").toBool()
                && recordButton->isEnabled() && s.tripleReady() && s.video().sequence>frame
                && s.info().epoch==epoch && s.info().generation==generation
                && s.source()==Session::Source::Camera && !s.info().simulated;
        });
    out.test("live_preview_and_fresh_streams",ready);
    if (!ready) return false;
    raw->setChecked(lossless);
    const auto previewImage=window.grab();
    const auto initialCounts=s.samplesReceived();
    QTimer choose;
    if (firstUse) {
        // Exercise the first-use folder picker in the isolated profile.
        choose.setSingleShot(true);
        QObject::connect(&choose,&QTimer::timeout,&window,[&]{
            auto *picker=window.findChild<QFileDialog *>();
            if (!picker) picker=qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            if (!picker) return;
            QTimer::singleShot(5000,picker,&QDialog::reject);
            picker->setDirectory(out.output);
            if (picker->fileMode()!=QFileDialog::Directory || QDir(picker->selectedFiles().value(0))!=out.output)
                picker->reject();
            else static_cast<QDialog *>(picker)->accept();
        });
        choose.start(300);
    }
    recordButton->click();
    if (firstUse) out.test("first_recording_folder",QDir(QSettings().value("motion/recordingParent").toString())==out.output);
    if (!waitUntil(4000,[&]{return s.recorder().writing();})) {
        if (const auto *label=window.findChild<QLabel *>("motionResult")) out.data["record_error"]=label->text();
        out.test("live_preview",previewImage.save(out.output.filePath("camera-preview.png")));
        return false;
    }
    out.test("fresh_samples_after_click",s.samplesReceived()>initialCounts && s.info().generation==generation);
    const auto &r=s.recorder();
    const auto dir=r.directory();
    out.data["recording"]=QFileInfo(dir).fileName();
    out.save();
    QPixmap recordingImage;
    const bool ended=waitUntil(seconds*1000,[&]{
        if (recordingImage.isNull() && r.elapsedNs()>700000000) {
            recordingImage=window.grab();
            out.test("recording_controls",!raw->isEnabled() && !play->isVisible() && !slam->isVisible()
                && recordButton->property("recording").toBool());
        }
        return !r.writing();
    });
    if (r.writing()) recordButton->click();
    if (r.writing()) { s.stopRecording(); out.test("stop_button",false); }
    if (!waitUntil(30000,[&]{return !s.draining();})) return false;
    out.test("live_preview",previewImage.save(out.output.filePath("camera-preview.png")));
    out.test("live_writing",recordingImage.save(out.output.filePath("camera-writing.png")));
    QString replay;
    int page=-1;
    QObject context;
    QObject::connect(&window,&Window::playbackRequested,&context,[&](const QString &path,int index){ replay=path;page=index; });
    play->click();
    out.test("camera_replay_shortcut",play->isVisible() && page==2 && QFileInfo(replay)==QFileInfo(QDir(dir).filePath("session.json"))
        && QFileInfo(target->text())==QFileInfo(replay));
    slam->click();
    out.test("camera_slam_shortcut",slam->isVisible() && page==4 && QFileInfo(replay)==QFileInfo(QDir(dir).filePath("session.json"))
             && out.grab(window,"camera-finished"));
    QFile file(QDir(dir).filePath("session.json"));
    if (!file.open(QIODevice::ReadOnly)) return false;
    const auto header=QJsonDocument::fromJson(file.readAll()).object();
    for (const auto &key:{"status","rgb_encoding","elapsed_ns","rgb_count","tof_count","imu_count",
                           "imu_discontinuities","imu_invalid_times","rgb_sequence_gaps",
                           "tof_sequence_gaps","imu_sequence_gaps","error"})
        out.data[key]=header[key];
    Reader reader;
    QString error;
    const bool readable=reader.open(dir,error);
    out.test("recording_bound_to_capture",readable && !reader.info().simulated && reader.info().mode==1 && reader.info().lossless==lossless
        && reader.info().epoch==s.info().epoch && reader.info().generation==s.info().generation
        && reader.info().tofMount==s.info().tofMount && reader.info().syncRgbHz==s.info().syncRgbHz);
    return !ended && r.error().isEmpty() && readable && header["status"]=="complete"
        && reader.duration()>(seconds-.6)*1.e9;
}

void replay(Result &out) {
    Window window(nullptr, nullptr, Workbench::contactFactoryFor());
    window.resize(1240,800);
    window.showPage(0);
    const auto file=qEnvironmentVariable("DCTS_MOTION_CAPTURE");
    auto *player=window.player();
    const auto seekDone=[&]{return waitUntil(20000,[&]{return !player->seeking();});};
    const bool loaded=player && !file.isEmpty() && window.play(file);
    out.test("open_local_recording",loaded);
    if (!loaded) return;
    player->pause(true);
    player->seek(player->durationNs()/2);
    out.test("seek_middle",seekDone() && player->paused());
    const auto *s=window.session();
    out.data["simulated"]=s->info().simulated;
    out.data["middle"]=snapshot(*s);
    out.test("replay_three_streams",s->imuFresh() && s->imagesFresh() && !s->tripleReady());
    auto *recordButton=window.findChild<QPushButton *>("motionRecord");
    out.test("read_only_replay",recordButton && !recordButton->isEnabled() && recordButton->isHidden());
    auto *back=window.findChild<QPushButton *>("motionReturnToCamera");
    out.test("standalone_no_live_switch",back && back->isHidden());
    out.test("replayed_pose",s->pose().valid);
    out.test("replay_pose_snapshot",out.grab(window,"attitude"));
    const auto before=s->depth().sequence;
    player->stepDepth(1);
    out.test("next_tof",seekDone() && player->paused() && s->depth().sequence>before);
    const auto after=s->depth().sequence;
    player->stepDepth(-1);
    out.test("previous_tof",seekDone() && player->paused() && s->depth().sequence<after);
    measure(window,out);
    window.showPage(2);
    auto *preview=window.findChild<QWidget *>("motionCapturePreview");
    auto *coverage=window.findChild<QLabel *>("motionDepthCount");
    auto *state=window.findChild<QLabel *>("motionState");
    auto *trajectory=window.findChild<QPushButton *>("motionSlamSaved");
    auto *tabs=window.findChild<QTabWidget *>("motionTabs");
    auto *path=window.findChild<QLineEdit *>("motionPath");
    out.test("recording_view",preview && preview->property("hasFrame").toBool() && path
        && QFileInfo(path->text())==QFileInfo(player->sourceFile()) && out.grab(window,"recording"));
    const auto &depth=s->depth();
    int measured=0;
    for (int i=0;i<depth.mask.size();++i) {
        float distance;
        std::memcpy(&distance,depth.radial.constData()+i*4,4);
        measured+=depth.mask.at(i) && distance>0 && distance<=16.384f;
    }
    out.data["preview_ranges"]=measured;
    out.data["file_invalid_times"]=player->recording()->invalidImuTimes();
    out.test("native_range_coverage",coverage && coverage->isVisible()
        && coverage->text().contains(QString("%1 / %2").arg(measured).arg(depth.mask.size())));
    if (player->recording()->invalidImuTimes())
        out.test("file_clock_warning",state && state->text().contains(QString::number(player->recording()->invalidImuTimes())));
    if (trajectory && trajectory->isVisible()) trajectory->click();
    auto *calculate=window.findChild<QPushButton *>("motionSlamBegin");
    auto *method=window.findChild<QComboBox *>("motionSlamMode");
    out.test("slam_for_open_recording",tabs && tabs->currentIndex()==4 && calculate && method
        && out.grab(window,"slam-ready"));
    if (qEnvironmentVariable("DCTS_MOTION_RUN_SLAM")=="1") {
        // Only compute on a private copy, so the test creates nothing beside the input.
        QDir temp(out.output.filePath("copy"));
        bool copied=temp.mkpath(".");
        const auto original=QFileInfo(player->sourceFile()).dir();
        for (const auto &name:{"session.json","frames.jsonl","rgb.bin","tof.bin","imu.bin"})
            copied=copied && QFile::copy(original.filePath(name),temp.filePath(name));
        auto *panel=window.findChild<SlamPanel *>();
        auto *open=window.findChild<QPushButton *>("motionOpen");
        const bool canRun=copied && window.play(temp.filePath("session.json")) && calculate && calculate->isVisible()
            && calculate->isEnabled() && panel && method && open && QFileInfo(qEnvironmentVariable("DCTS_MOTION_PYTHON")).isFile();
        if (canRun) calculate->click();
        const bool started=canRun && panel->running() && player->paused() && !open->isEnabled();
        out.test("slam_button_starts_and_locks_source",started);
        const bool done=started && waitUntil(150000,[&]{return !panel->running();})
            && method->count()==(s->info().referenceProjectionAllowed()?4:1) && open->isEnabled() && !calculate->isVisible();
        out.test("slam_button_loads_new_result",done && out.grab(window,"slam-computed"));
        if (!done) return;
        auto *demo=window.findChild<QPushButton *>("motionDemo");
        if (demo) demo->click();
        window.showPage(4);
        out.test("slam_clears_on_demo",!player->recording() && method->count()==0 && !recordButton->isEnabled());
        const bool reopened=window.play(file);
        player->pause(true);
        out.test("slam_remembers_matching_result",reopened && method->count()>0);
        player->seek(player->durationNs()/2);
        out.test("return_to_recording",seekDone());
    }
    if (!s->info().referenceProjectionAllowed()) {
        window.showPage(3);
        auto *run=window.findChild<QPushButton *>("motionRun");
        auto *load=window.findChild<QPushButton *>("motionLoadAnalysis");
        out.test("uncalibrated_review_disabled",run && !run->isEnabled() && load && !load->isEnabled());
    }
    const auto analysis=qEnvironmentVariable("DCTS_MOTION_ANALYSIS");
    if (!analysis.isEmpty()) {
        window.showPage(3);
        auto *panel=window.findChild<Review *>();
        auto *choice=window.findChild<QComboBox *>("motionReviewMode");
        const bool ok=panel && choice && panel->load(analysis);
        out.test("analysis_binding",ok);
        if (ok) {
            out.test("analysis_views",choice->count()>=4);
            for (int i=0;i<choice->count();++i) {
                choice->setCurrentIndex(i); panel->refresh();
                const auto name=QString("analysis-%1").arg(i);
                out.test(name,out.grab(window,name));
            }
        }
    }
    const auto slam=qEnvironmentVariable("DCTS_MOTION_SLAM");
    if (!slam.isEmpty()) {
        auto *mode=window.findChild<QComboBox *>("motionSlamMode");
        auto *view=window.findChild<QComboBox *>("motionSlamView");
        const bool ok=mode && view && window.openSlam(slam)
            && mode->count()==(s->info().referenceProjectionAllowed()?4:1) && view->count()==3;
        out.test("slam_binding",ok);
        if (ok) for (int i=0;i<mode->count();++i) {
            mode->setCurrentIndex(i);
            for (int j=0;j<view->count();++j) {
                view->setCurrentIndex(j);
                const auto name=QString("slam-%1-%2").arg(i).arg(j);
                out.test(name,out.grab(window,name));
            }
        }
    }
    player->seek(player->durationNs());
    out.test("seek_end",seekDone() && player->ended());
    player->restart();
    player->pause(true);
    out.test("restart",seekDone() && !player->ended() && player->positionNs()<player->durationNs()/2);
}


void live(Result &out,const QString &task,int seconds) {
    const bool syncRecording=task=="record15" || task=="record30";
    if (syncRecording) QSettings().remove("motion/recordingParent");
    else QSettings().setValue("motion/recordingParent",out.output.absolutePath());
    QSettings().setValue("depth/imagingScheme",QLatin1String(RvSessionController::Native48ExtendedIntegrationScheme));
    QSettings().setValue("motion/enable",true);
    const int syncHz=(task=="sync15" || task=="record15")?15:(task=="sync30" || task=="record30")?30:0;
    QSettings().setValue("motion/syncRgbHz",syncHz);
    RvSessionController controller;
    controller.initializeDepthSdk();
    auto *sdk=controller.depthSdk();
    const auto trusted=controller.deviceProfile();
    const auto selected=sdk?sdk->activeDeviceId():QString();
    const auto registered=[&]{
        return sdk && sdk->available() && !selected.isEmpty() && sdk->activeDeviceId()==selected
            && !trusted.serviceInstance.isEmpty() && trusted.serial==qEnvironmentVariable("DCTS_LIVE_SERIAL")
            && controller.deviceProfile().serviceInstance==trusted.serviceInstance
            && controller.deviceProfile().serial==trusted.serial && !controller.benefitSelected();
    };
    out.test("registered_identity",registered());
    if (!out.passed) return;
    auto &s=*sdk->motion();
    const bool survey=task=="survey";
    Window window(&controller, nullptr, Workbench::contactFactoryFor());
    window.resize(1240,800);
    if (survey) window.showPage(0);
    int errors=0;
    int rgbFrames=0, depthFrames=0, matched=0, intermediate=0;
    struct ClockCheck {
        qint64 warmup=0, noFit=0, rejected=0, resets=0, invalidAfterLock=0;
        bool locked=false;
    } times;
    qint64 firstTof=0,lastTof=0,maxBound=0,maxSpan=0;
    QObject context;
    QObject::connect(&s,&Session::imuBatchAccepted,&context,[&](const Packet &p) {
        for (const auto &sample:p.samples) {
            const auto flags=sample.flags;
            times.warmup+=bool(flags & CXWL_IMU_TIME_WARMUP);
            times.noFit+=bool(flags & CXWL_IMU_NO_FIT);
            times.rejected+=bool(flags & CXWL_IMU_TICK_REJECTED);
            times.resets+=bool(flags & CXWL_IMU_CLOCK_RESET);
            if (flags & CXWL_IMU_TIME_VALID) times.locked=true;
            else if (times.locked) ++times.invalidAfterLock;
        }
    });
    // Observe the same delivery path as the presentation widgets. A base
    // camera (or explicitly disabled IMU) has no motion session images.
    QObject::connect(&controller,&RvSessionController::cameraFrameReady,&context,[&](const QImage &image) {
        if (image.size()==QSize(2304,1296)) ++rgbFrames;
        if (sdk->activeSyncHz()==30 && s.video().sequence && s.video().sync.isEmpty()) ++intermediate;
    });
    QObject::connect(&controller,&RvSessionController::depthFrameReady,&context,
                     [&](const QByteArray &depth,const QJsonObject &meta) {
        if (depth.size()!=48*32*4 || meta["width"]!=48 || meta["height"]!=32) return;
        ++depthFrames;
        if (meta["protocol"]=="SYN1" && s.depth().radial==depth
            && DepthSdkFrames::synchronizedSamples(meta,s.depth(),s.pairedVideo()).size()==depth.size()) {
            const auto &group=s.depth().sync;
            ++matched;
            lastTof=group["tof_ns"].toInteger();
            if (!firstTof) firstTof=lastTof;
            maxSpan=std::max(maxSpan,group["span_ns"].toInteger());
            maxBound=std::max(maxBound,group["bound_ns"].toInteger());
        }
    });
    QObject::connect(sdk,&DepthSdkClient::captureError,&context,[&](const QString &category,const QJsonObject &){
        out.data["capture_error"]=category;
        ++errors;
    });
    auto stop=[&]{
        controller.stop();
        return waitUntil(30000,[&]{return sdk->userStopped() && !sdk->busy() && !s.draining();})
            && sdk->captureStatus()==DepthSdkClient::CaptureStatus::Stopped
            && !s.imuFresh() && !s.imagesFresh() && !s.pose().valid && !s.samplesReceived();
    };
    auto stream=[&](int mode,bool imu,const QString &stage,const QString &previous=QString()){
        QElapsedTimer clock; clock.start();
        const auto needsImu=[&]{return imu && (task!="profile" || s.hasImu(mode));};
        auto ready=[&] {
            if (sdk->captureStatus()!=DepthSdkClient::CaptureStatus::Running || sdk->busy()
                || !s.deviceCapabilities().size) return false;
            if (!needsImu()) return !s.imuFresh() && !s.samplesReceived() && rgbFrames>=30 && depthFrames>=10;
            // The SDK may deliver several seconds of raw IMU before the
            // first SYN1 group. Collect a real window of depth observations.
            if (syncHz && sdk->activeSyncHz()==syncHz && depthFrames<60) return false;
            return !s.info().generation.isEmpty() && s.info().generation!=previous && int(s.info().mode)==mode
                && s.imagesFresh() && s.info().accepts(s.video()) && s.info().accepts(s.depth())
                && s.video().rgb.size()==QSize(2304,1296)
                && s.depth().grid==RvDtofCandidates::nativeDepthGrid(RvDtofCandidates::modeForSdkMode(mode))
                && s.tripleReady() && s.samplesReceived()>=3456;
        };
        waitUntil(45000,[&]{return (ready() && (!needsImu() || s.pose().valid || task=="stability"))
                || errors || sdk->captureStatus()==DepthSdkClient::CaptureStatus::Failed;});
        const auto ok=ready() && registered() && !errors;
        auto row=snapshot(s);
        row["elapsed_ms"]=clock.elapsed();
        row["expected_mode"]=mode;
        row["identity_ok"]=registered();
        row["fresh"]=s.tripleReady();
        row["link"]=int(s.link());
        row["capture_state"]=int(sdk->captureStatus());
        row["controller_busy"]=controller.busy();
        row["rgb_delivered"]=rgbFrames;
        row["depth_delivered"]=depthFrames;
        row["sync_hz"]=sdk->activeSyncHz();
        row["sync_matched"]=matched;
        row["rgb_intermediate"]=intermediate;
        row["sync_unavailable"]=sdk->syncUnavailable();
        row["imu_clock"]=QJsonObject{{"warmup",times.warmup},{"no_fit",times.noFit},
            {"tick_rejected",times.rejected},{"clock_reset",times.resets},{"invalid_after_lock",times.invalidAfterLock}};
        if (lastTof>firstTof) {
            row["sync_depth_hz"]=(matched-1)*1e9/(lastTof-firstTof);
            row["max_span_ns"]=maxSpan;
            row["max_bound_ns"]=maxBound;
        }
        row["imu_controls"]=sdk->motionToolsAvailable();
        out.data[stage]=row;
        out.test(stage,ok);
        const bool attitudeReady=!needsImu() || (s.pose().valid && !s.pose().saturated);
        if (needsImu()) {
            out.test(stage+"_continuous",continuousStream(s));
            out.test(stage+"_attitude",attitudeReady);
        }
        // Retain raw data for diagnosing failed attitude initialisation. A failed
        // attitude check still fails the run, even with a continuous raw stream.
        out.save();
        return ok && (attitudeReady || task=="stability");
    };
    auto start=[&](bool motion,const QString &stage) {
        if (!registered() || !sdk->userStopped() || sdk->busy()) return false;
        if (sdk->motionRequested()!=motion && !sdk->setMotionRequested(motion)) return false;
        rgbFrames=depthFrames=matched=intermediate=0;
        times={};
        firstTof=lastTof=maxBound=maxSpan=0;
        controller.start();
        return stream(1,motion,stage);
    };
    const bool active=start(true,"start");
    out.test("initial_capture",active);
    if (active) {
        const auto &cap=sdk->motionCapabilities();
        const auto &hardware=s.deviceCapabilities();
        out.data["capabilities"]=QJsonObject{{"protocol",int(cap.protocol_version)},{"axes",int(cap.axes)},
            {"batch_capacity",int(cap.batch_capacity)},{"tick_bits",int(cap.tick_bits)},{"imu_modes",int(cap.imu_modes)},
            {"accel_range_g",cap.accel_range_g},{"gyro_range_dps",cap.gyro_range_dps},
            {"accel_si_per_lsb",cap.accel_si_per_lsb},{"gyro_si_per_lsb",cap.gyro_si_per_lsb},
            {"rgb_count",int(hardware.rgb_count)},{"tof_count",int(hardware.tof_count)},{"imu_count",int(hardware.imu_count)},
            {"depth_modes",int(hardware.depth_modes)},{"tof_mount_degrees",hardware.tof_mount_degrees},
            {"mount_source",int(hardware.mount_source)}};
        const bool capable=s.hasImu(1);
        out.test("verified_streams",hardware.rgb_count==1 && hardware.tof_count==1 && (hardware.depth_modes & 1)
            && sdk->motionToolsAvailable()==capable && (capable
              ? cap.imu_modes==hardware.imu_modes && (cap.imu_modes & 1) && cap.axes==6 && cap.tick_bits==24
                && cap.batch_capacity==24 && cap.accel_si_per_lsb>0 && cap.gyro_si_per_lsb>0
              : task=="profile" && !s.samplesReceived() && !s.tripleReady()));
        out.test("live_sample",s.source()==Session::Source::Camera && !s.info().simulated && s.imuFresh()==capable
                 && rgbFrames>0 && depthFrames>0);
        if (syncHz) {
            out.test("sync_requested_rate",sdk->activeSyncHz()==syncHz && s.info().syncRgbHz==syncHz);
            out.test("sync_measurement_groups",matched>=60 && matched==depthFrames && lastTof>firstTof);
            out.test("sync_intermediate_color",syncHz==30?intermediate>0:intermediate==0);
        }
        out.save();
        if (task=="stability") {
            window.hide();
            out.test("still_continuity",sampleImu(s,out,seconds));
        } else if (task=="record" || task=="rgb8" || (syncRecording && sdk->activeSyncHz()==syncHz)) {
            window.showPage(2);
            out.test("record_and_drain",record(window,out,seconds,task=="rgb8"));
        } else if (survey) {
            const auto modes=cap.imu_modes;
            auto *zero=window.findChild<QPushButton *>("motionZero");
            auto *cal=window.findChild<QPushButton *>("motionCalibrate");
            auto *cancel=window.findChild<QPushButton *>("motionCancel");
            auto *recordButton=window.findChild<QPushButton *>("motionRecord");
            auto *axes=window.findChild<QLabel *>("motionAxes");
            auto *request=window.findChild<QCheckBox *>("motionRequested");
            waitUntil(2000,[&]{return s.pose().stationary && cal && cal->isEnabled();});
            out.test("shared_session",window.session()==&s && request && request->isChecked() && request->isEnabled() && sdk->motionToolsAvailable());
            out.test("stationary_zero_bias",s.pose().stationary && s.pose().valid && !s.pose().saturated);
            out.test("six_axes",axes && axes->text().contains("rad/s") && !axes->text().contains("nan"));
            out.test("absolute_heading_guard",zero && (s.info().calibrated || !zero->isEnabled()));
            out.test("record_available",recordButton && recordButton->isEnabled());
            out.test("instrument",out.grab(window,"attitude"));
            out.test("calibration_controls",cal && cancel && cal->isEnabled());
            if (cal && cancel && recordButton && cal->isEnabled() && !s.info().calibrated) {
                cal->click();
                const bool waiting=cancel->isVisible() && !recordButton->isEnabled();
                cal->click();
                out.test("same_pose_calibration_rejected",waiting && !s.info().calibrated && cancel->isVisible());
                cancel->click();
                out.test("calibration_cancelled",!cancel->isVisible() && !s.info().calibrated);
            }
            out.test("wrong_generation_rejected",!s.poseAt("not-the-current-capture",s.pose().boardNs));
            out.test("time_matched_attitude",s.info().calibrated?bool(s.poseAt(s.info().generation,s.pose().boardNs)):
                !s.levelAt(s.info().generation,s.pose().boardNs));
            measure(window,out);
            window.showPage(0);
            {
                RvPointCloudWidget cloudView(&controller);
                cloudView.resize(1120,740);
                cloudView.show();
                cloudView.setRenderingActive(true);
                auto *level=cloudView.findChild<QCheckBox *>("rvPointCloudAutoLevel");
                auto *canvas=cloudView.findChild<RvPointCloudCanvas *>("rvPointCloudView");
                auto *instances=cloudView.findChild<SceneInstanceBuffer *>("rvPointCloudInstances");
                if (level) level->setChecked(true);
                waitUntil(3000,[&]{return instances && instances->count()>0;});
                out.test("auto_level_guard",level && level->isChecked() && canvas &&
                    (s.info().calibrated || canvas->levelRotation().isIdentity()));
                out.data["displayed_points"]=instances?instances->count():-1;
                out.test("point_cloud_data",instances && instances->count()>0);
                out.test("point_cloud",out.grab(cloudView,"cloud"));
                if (level) level->setChecked(false);
                cloudView.setRenderingActive(false);
            }
            for (const int mode:{2,3,4,5,6,1}) {
                if (!(modes & (1u<<(mode-1)))) continue;
                const auto old=s.info().generation;
                const auto scheme=mode==1?QLatin1String(RvSessionController::Native48ExtendedIntegrationScheme):
                    mode==2?QLatin1String(RvSessionController::Native48HighAccuracy1200KScheme):
                        QLatin1String(RvDtofCandidates::SensorDepthPresets[mode-3].id);
                controller.selectImagingScheme(scheme,{});
                if (!stream(mode,true,QString("mode_%1").arg(mode),old)) break;
            }
            if (!errors && s.info().mode==1 && registered()) {
                const auto old=s.info().generation;
                controller.reconnectNow();
                stream(1,true,"reconnect",old);
            } else out.test("reconnect",false);
        }
    }
    out.data["ending"]=snapshot(s);
    out.test("no_capture_error",!errors);
    const auto clean=stop();
    out.test("clean_stop",clean);
    if (survey && active && clean && !errors && registered()) {
        const bool dual=start(false,"dual");
        out.test("imu_disabled",dual && !s.imuFresh() && !s.samplesReceived() && !s.tripleReady());
        const bool idle=stop();
        out.test("stop_dual",idle);
        if (idle && !errors && dual) {
            out.test("imu_reenabled",start(true,"restart"));
            out.test("stop_after_restart",stop());
        }
    }
    // The final sample is taken after Disconnect has confirmed release.
    waitUntil(300,[]{return false;});
    out.test("no_late_frames",!errors && sdk->userStopped() && !s.samplesReceived() && s.info().generation.isEmpty());
    const auto failure=sdk->captureDiagnostics().value("last_capture_failure").toObject();
    if (!failure.isEmpty()) out.data["last_sdk_failure"]=QJsonObject{{"operation",failure["operation"]},
        {"result",failure["result"]},{"category",failure["error_category"]}};
    window.close();
    out.test("manager_closed",waitUntil(15000,[&]{return sdk->shutdown();}));
}
} // namespace

int runMotionValidation(const QString &path,bool hardware) {
    const auto task=hardware?qEnvironmentVariable("DCTS_MOTION_LIVE_TASK","survey"):QStringLiteral("replay");
    const auto seconds=qEnvironmentVariable("DCTS_MOTION_LIVE_SECONDS","20").toInt();
    if (hardware && (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")=="1"
        || qEnvironmentVariable("DCTS_LIVE_ENABLE")!="1" || qEnvironmentVariable("DCTS_LIVE_SERIAL").isEmpty()
        || qEnvironmentVariable("DCTS_ALLOW_SAVED_TOF_SWITCH")!="1"
        || !QStringList{"survey","probe","profile","sync15","sync30","record","record15","record30","rgb8","stability"}.contains(task)
        || seconds<2 || seconds>(task=="stability"?3600:task=="rgb8"?8:120))) return 3;
    if (!hardware && qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")!="1") return 3;
    const QFileInfo result(path);
    if (result.exists() || !result.dir().exists() || result.suffix()!="json"
        || !result.dir().isEmpty(QDir::AllEntries|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot)) return 3;
    CxwlDepthVersionInfo version{};
    version.size=sizeof(version);
    if (CxwlDepth_GetVersionInfo(&version)!=CXWL_DEPTH_OK || version.abi_version!=CXWL_DEPTH_ABI_VERSION
        || qstrcmp(version.version_utf8,CXWL_DEPTH_VERSION)!=0) return 3;
    Result out{result.absoluteFilePath(),result.absoluteDir()};
    out.data={{"task",task},{"live_requested",hardware},{"sdk",QString::fromUtf8(version.version_utf8)},
        {"abi",int(version.abi_version)},{"requested_seconds",seconds}};
    if (!out.save()) return 3;
    if (hardware) live(out,task,seconds);
    else replay(out);
    return out.save(true) && out.passed?0:1;
}
