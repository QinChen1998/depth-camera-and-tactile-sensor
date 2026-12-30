#include "RvSessionController.h"
#include "../AppEdition.h"
#include "DepthSdkClient.h"
#include "RvTunerController.h"
#include "../RuntimeDiscovery.h"
#include "../UiStyle.h"
#include "RvCameraStream.h"
#include "RvHdVideoStream.h"
#include "RvAssistDepth.h"
#include "RvAssistFusion.h"
#include "RvCameraView.h"
#include "Fusion640Geometry.h"
#include "RvDtofBoardStream.h"
#include "RvCaptureCalibration.h"
#include <QtCore/QUuid>
#include <QtCore/QDateTime>

#include <QtCore/QSettings>
#include <QtCore/QProcess>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QDebug>
#include <QtCore/QUrl>
#include <QtCore/QLibrary>
#include <QtCore/QDir>
#include <QtCore/qscopeguard.h>
#include <QtCore/QScopedValueRollback>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QHostAddress>
#include <QtMultimedia/QMediaPlayer>
#include <QtMultimedia/QPlaybackOptions>
#include <QtMultimedia/QVideoFrame>
#include <QtMultimedia/QVideoSink>
#include <mutex>
#include <memory>
#include <atomic>
#include <cstring>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <optional>
#include <thread>
#include <limits>

namespace {
struct NativeDepthPreset {
    const char *id;
    int mode;
};

constexpr NativeDepthPreset NativeDepthPresets[] = {
    {RvSessionController::Native48ExtendedIntegrationScheme, RvDtofCandidates::Native48},
    {RvSessionController::Native48HighAccuracy1200KScheme, RvDtofCandidates::Native48HighAccuracy}
};

const NativeDepthPreset *nativeDepthPreset(const QString &id)
{
    if (id == "board_native_tof48") return &NativeDepthPresets[0];
    if (id == "board_native_tof48_high_accuracy") return &NativeDepthPresets[1];
    for (const auto &preset : NativeDepthPresets)
        if (id == QLatin1String(preset.id)) return &preset;
    return nullptr;
}

constexpr auto kDefaultRtspUrl = "nv12://172.32.0.93:8831";
constexpr auto kManagedRtspUrl = "rtsp://172.32.0.93/live/0";

bool isManagedRtsp(const QUrl &url,const QString &host)
{
    return !host.isEmpty() && url.scheme()=="rtsp" && url.host().compare(host,Qt::CaseInsensitive)==0 && url.port(554)==554
        && url.path()=="/live/0" && url.userInfo().isEmpty() && !url.hasQuery() && !url.hasFragment();
}

bool isControlledSource(const QUrl &url,const QString &host)
{
    if (host.isEmpty()) return false;
    return isManagedRtsp(url,host) || (url.scheme()=="nv12" && url.host().compare(host,Qt::CaseInsensitive)==0
        && url.port(8831)==8831 && (url.path().isEmpty()||url.path()=="/")
        && url.userInfo().isEmpty() && !url.hasQuery() && !url.hasFragment());
}

QStringList vlcDirectories()
{
    return RuntimeDiscovery::vlcDirectories();
}

qint64 sessionGeneration(const QJsonValue &value)
{
    if (value.isString()) {
        bool valid = false;
        const auto generation = value.toString().toLongLong(&valid);
        return valid && generation > 0 ? generation : -1;
    }
    const auto generation = value.toInteger(-1);
    return value.isDouble() && generation > 0 && value.toDouble() == double(generation)
        ? generation : -1;
}

bool validRtspStatus(const QJsonObject &status)
{
    const auto service=status["service"].toObject(),telemetry=status["telemetry"].toObject();
    const qint64 generation=sessionGeneration(service["generation"]);
    const qint64 now=status["now_monotonic_ns"].toInteger(),updated=telemetry["updated_monotonic_ns"].toInteger();
    const qint64 encoded=telemetry["frame_id"].toInteger();
    for(const auto *field:{"tof_sequence","tof_timestamp_ns","pair_delta_ms","depth_unit","tof_reused"})
        if(telemetry.contains(QString::fromLatin1(field)))return false;
    return !status["boot_id"].toString().isEmpty() && service["state"]=="running"
        && service["preview_format"]=="rtsp_h265" && service["rgb_width"].toInt()==2304 && generation>0
        && service["model"]=="Native"
        && sessionGeneration(telemetry["generation"])==generation
        && telemetry["model"]==service["model"] && telemetry["transport"]=="rtsp"
        && telemetry["pixel_format"]=="H265" && telemetry["work_mode"]=="camera_only"
        && telemetry["depth_present"].isBool() && !telemetry["depth_present"].toBool()
        && telemetry["rgb_width"].toInt()==2304 && telemetry["rgb_height"].toInt()==1296
        && encoded>0 && telemetry["encoded_frame_id"].toInteger()==encoded
        && telemetry["progress_source"]=="venc_info:chn0"
        && telemetry["encoder_retrieved_frame_id"].toInteger()>0
        && updated>0 && now>=updated && now-updated<3000000000LL;
}

bool selectedFrameMatches(const QJsonObject &frame, const QJsonObject &expected)
{
    return frame["model"] == expected["model"]
        && sessionGeneration(frame["generation"]) == sessionGeneration(expected["generation"])
        && frame["frame_id"].toDouble() > expected["frame_id"].toDouble()
        && frame["rgb_width"] == expected["rgb_width"]
        && frame["work_mode"] == expected["work_mode"]
        && frame["depth_present"] == expected["depth_present"]
        && frame["target_width"].toInt(144) == expected["target_width"].toInt(144)
        && frame["requested_location"].toString("none") == expected["requested_location"].toString("none")
        && frame["requested_method"].toString("none") == expected["requested_method"].toString("none");
}
}

// Optional libVLC 3 ABI, loaded at runtime: no additional project/link dependency.
// Decoder callbacks only replace a single image; the GUI never queues video frames.
struct RtspVlcBackend
{
    QLibrary core, library;
    void *instance = nullptr, *player = nullptr;
    void *(*create)(int, const char *const *) = nullptr;
    void (*release)(void *) = nullptr;
    void *(*mediaNew)(void *, const char *) = nullptr;
    void (*mediaOption)(void *, const char *) = nullptr;
    void (*mediaRelease)(void *) = nullptr;
    void *(*playerNew)(void *) = nullptr;
    void (*playerRelease)(void *) = nullptr;
    int (*play)(void *) = nullptr;
    void (*stop)(void *) = nullptr;
    int (*videoSize)(void *, unsigned, unsigned *, unsigned *) = nullptr;
    using Lock = void *(*)(void *, void **);
    using Unlock = void (*)(void *, void *, void *const *);
    using Display = void (*)(void *, void *);
    using Format = unsigned (*)(void **, char *, unsigned *, unsigned *, unsigned *, unsigned *);
    void (*callbacks)(void *, Lock, Unlock, Display, void *) = nullptr;
    void (*formatCallbacks)(void *, Format, void (*)(void *)) = nullptr;
    std::mutex mutex;
    QImage latest;
    unsigned width = 0, height = 0, pitch = 0, lines = 0;
    quint64 sequence = 0, presented = 0;
    // Completion of the owned QImage at the memory output, not decode-only time.
    qint64 completedNs = 0;
    double outputMs = 0, copyMs = 0;
    int cacheMs = 100, threads = 1, probeBytes = 32;
    qint64 openNs = 0, firstOutputNs = 0, firstPtsUs = -1, latestPtsUs = -1;
    QString transport = "tcp", output = "vmem";
    static qint64 nowNs() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    // libVLC 3 public ABI (libvlc_media.h); counters are independent of Qt paints.
    struct Stats { int readBytes; float inputBitrate; int demuxBytes; float demuxBitrate;
        int corrupted, discontinuity, decodedVideo, decodedAudio, displayed, lostPictures,
            playedAudio, lostAudio, sentPackets, sentBytes; float sendBitrate; };
    void *(*playerMedia)(void *) = nullptr;
    int (*mediaStats)(void *, Stats *) = nullptr;
    bool managedCamera = false;
    struct Picture { QByteArray storage; unsigned char *data; unsigned width, height, pitch; qint64 lockedNs = 0; };

    template<class T> bool resolve(T &target, const char *name) {
        target = reinterpret_cast<T>(library.resolve(name));
        return target != nullptr;
    }
    bool load(const QString &directory) {
        core.setFileName(QDir(directory).filePath("libvlccore.dll"));
        library.setFileName(QDir(directory).filePath("libvlc.dll"));
        if (!core.load() || !library.load()) return false;
        resolve(playerMedia,"libvlc_media_player_get_media");
        resolve(mediaStats,"libvlc_media_get_stats");
        auto version = reinterpret_cast<const char *(*)()>(library.resolve("libvlc_get_version"));
        if (!version || !QByteArray(version()).startsWith("3.")) return false;
        return resolve(create, "libvlc_new") && resolve(release, "libvlc_release")
            && resolve(mediaNew, "libvlc_media_new_location") && resolve(mediaOption, "libvlc_media_add_option")
            && resolve(mediaRelease, "libvlc_media_release") && resolve(playerNew, "libvlc_media_player_new_from_media")
            && resolve(playerRelease, "libvlc_media_player_release") && resolve(play, "libvlc_media_player_play")
            && resolve(stop, "libvlc_media_player_stop") && resolve(callbacks, "libvlc_video_set_callbacks")
            && resolve(videoSize, "libvlc_video_get_size")
            && resolve(formatCallbacks, "libvlc_video_set_format_callbacks");
    }
    static unsigned format(void **opaque, char *chroma, unsigned *w, unsigned *h,
                           unsigned *pitches, unsigned *rows) {
        if (!*w || !*h || *w > 8192 || *h > 8192) return 0;
        auto *self = static_cast<RtspVlcBackend *>(*opaque);
        const unsigned codedWidth=*w,codedHeight=*h;
        // Codec allocation dimensions can include padding (e.g. 1312 vs 1296).
        unsigned visibleWidth = 0, visibleHeight = 0;
        if (self->videoSize(self->player, 0, &visibleWidth, &visibleHeight) == 0
            && visibleWidth > 0 && visibleHeight > 0 && visibleWidth <= *w && visibleHeight <= *h) {
            *w = visibleWidth; *h = visibleHeight;
        }
        if(self->managedCamera) {
            // The independently checked receipt/status fixes this source at
            // 2304x1296. H.265 may negotiate 1312 coded rows before videoSize is
            // ready. Accept only that known alignment; never crop another mode
            // to impersonate the managed source. Keep rows padded for decoding.
            if(codedWidth!=2304 || (codedHeight!=1296 && codedHeight!=1312)
                    || *w!=2304 || (*h!=1296 && *h!=1312))return 0;
            *w=2304;*h=1296;
        }
        std::memcpy(chroma, "RV32", 4);
        self->width = *w; self->height = *h;
        self->pitch = pitches[0] = (*w * 4 + 31) & ~31u;
        self->lines = rows[0] = (*h + 31) & ~31u;
        return 1;
    }
    static void *lock(void *opaque, void **planes) {
        auto *self = static_cast<RtspVlcBackend *>(opaque);
        auto *picture = new Picture;
        picture->width = self->width; picture->height = self->height; picture->pitch = self->pitch;
        picture->storage.resize(qsizetype(self->pitch) * self->lines + 31);
        picture->data = reinterpret_cast<unsigned char *>((quintptr(picture->storage.data()) + 31) & ~quintptr(31));
        picture->lockedNs = nowNs();
        planes[0] = picture->data;
        return picture;
    }
    static void unlock(void *opaque, void *id, void *const *) {
        auto *self = static_cast<RtspVlcBackend *>(opaque);
        auto *picture = static_cast<Picture *>(id);
        QImage frame(picture->data, int(picture->width), int(picture->height),
                     int(picture->pitch), QImage::Format_RGB32);
        const qint64 outputDone = nowNs();
        QImage copied = frame.copy();
        const qint64 copyDone = nowNs();
        std::lock_guard<std::mutex> guard(self->mutex);
        self->latest = std::move(copied);
        self->completedNs = copyDone;
        self->outputMs = (outputDone-picture->lockedNs)/1e6;
        self->copyMs = (copyDone-outputDone)/1e6;
        ++self->sequence;
        delete picture;
    }
    // Publish at memory output completion. VLC may discard a picture without displaying it.
    static void display(void *, void *) {}
    ~RtspVlcBackend() {
        // Synchronous VLC 3 stop joins callbacks before their storage is destroyed.
        if (player) { stop(player); playerRelease(player); }
        if (instance) release(instance);
    }
};

QJsonObject RvSessionController::videoDiagnostics(bool counters) const
{
    if (usesDepthSdk()) return m_sdk->captureDiagnostics();
    if(m_hdVideo){const auto s=m_hdVideo->snapshot();return {{"output","ffmpeg_prft"},{"transport","tcp"},{"avcodec_threads",1},
        {"output_sequence",QString::number(s.sequence)},{"frame_pts_us",QString::number(s.ptsUs)},
        {"producer_realtime_us",QString::number(s.producerRealtimeUs)},{"color_conversion_ms",s.decodeMs},
        {"clock_samples",m_hdClockSamples},{"clock_offset_ns",QString::number(m_hdRealtimeOffsetNs)},
        {"error",s.error},{"frame_delivery","timer_poll"},
        {"frame_watchdog_ms",m_frameTimer.interval()},{"frame_event_wakeups",0},
        {"frame_watchdog_checks",0}};}
    if(!m_vlc)return {};
    QJsonObject result;
    {std::lock_guard<std::mutex> lock(m_vlc->mutex);
     result={{"output_sequence",QString::number(m_vlc->sequence)},
         {"memory_output_completed_ns",QString::number(m_vlc->completedNs)},
         {"output_callback_ms",m_vlc->outputMs},{"image_copy_ms",m_vlc->copyMs},
         {"network_caching_ms",m_vlc->cacheMs},{"avcodec_threads",m_vlc->threads},{"transport",m_vlc->transport},{"output",m_vlc->output}};}
    if(m_vlc->output=="qt"){
        result["qt_probe_bytes"]=m_vlc->probeBytes;
        result["qt_open_ns"]=QString::number(m_vlc->openNs);
        result["qt_first_output_ns"]=QString::number(m_vlc->firstOutputNs);
        result["qt_first_pts_us"]=QString::number(m_vlc->firstPtsUs);
        result["qt_frame_pts_us"]=QString::number(m_vlc->latestPtsUs);
    }
    if(counters&&m_vlc->playerMedia&&m_vlc->mediaStats){
        RtspVlcBackend::Stats stats{};auto* media=m_vlc->playerMedia(m_vlc->player);
        if(media&&m_vlc->mediaStats(media,&stats))result["vlc_counters"]=QJsonObject{
            {"decoded_video",stats.decodedVideo},{"lost_pictures",stats.lostPictures},
            {"displayed_pictures",stats.displayed},{"demux_corrupted",stats.corrupted},
            {"demux_discontinuity",stats.discontinuity},{"demux_bytes",stats.demuxBytes}};
        // libvlc_media_player_get_media returns a retained reference.
        if(media)m_vlc->mediaRelease(media);
    }
    return result;
}

// Pairing stays on the session thread. The worker owns a frozen RGB/ToF pair
// and can replace the pending job or completed result without a backlog.
struct RvSessionController::HdPreparer {
    struct Job {QImage image;QJsonObject source;QByteArray native;quint64 epoch=0;qint64 queuedNs=0;quint64 cancellation=0;QVector<RvTofFrame::SensorPoint> xyz;};
    struct Result {Job input;QImage preview;QByteArray planar;QString error;};
    explicit HdPreparer(RvSessionController *value):owner(value),worker([this]{run();}){}
    ~HdPreparer(){
        {std::lock_guard<std::mutex> lock(mutex);stopping=true;pending.reset();}
        wake.notify_one();worker.join();
    }
    void submit(Job job){{std::lock_guard<std::mutex> lock(mutex);job.cancellation=cancellation;pending=std::move(job);}wake.notify_one();}
    void cancel(){std::lock_guard<std::mutex> lock(mutex);++cancellation;pending.reset();completed.reset();}
    std::optional<Result> take(){
        std::lock_guard<std::mutex> lock(mutex);notificationQueued=false;
        auto result=std::move(completed);completed.reset();return result;
    }
    void run(){
        for(;;){
            Job job;
            {std::unique_lock<std::mutex> lock(mutex);wake.wait(lock,[this]{return stopping||pending.has_value();});
             if(stopping)return;job=std::move(*pending);pending.reset();}
            Result result;result.input=std::move(job);
            try{
                result.input.source["host_hd_prepare_queue_ms"]=(RvHdVideoStream::nowNs()-result.input.queuedNs)/1e6;
                QElapsedTimer clock;clock.start();
                const auto model=result.input.source["assist_host_model"].toString();
                result.preview=Fusion640::find(model)?Fusion640::rectify(result.input.image,Fusion640::window(result.input.source))
                    :RvCameraStream::prepareHostDepthInput(result.input.image,model);
                result.input.source["host_hd_prepare_ms"]=clock.nsecsElapsed()/1e6;
                clock.restart();result.planar=RvAssistDepth::preparePlanarInput(result.preview);
#ifndef DCTS_CUSTOMER_BUILD
                if (const auto *p=Fusion640::find(model); p && p->prior) {
                    // Use the same SDK source and viewport, never the displayed or downscaled image.
                    const auto w=Fusion640::window(result.input.source);
                    const auto wide=Fusion640::rectifyPrior(result.input.image,w);
                    result.planar.append(RvAssistDepth::preparePlanarInput(wide));
                    result.input.source["prior_map_sha256"]=Fusion640::priorMapFor(w);
                }
#endif
                result.input.source["assist_input_prepare_ms"]=clock.nsecsElapsed()/1e6;
            }catch(const std::exception &error){result.error=QString::fromUtf8(error.what());}
            result.input.image={};
            bool notify=false;
            {std::lock_guard<std::mutex> lock(mutex);if(stopping)return;
             if(result.input.cancellation!=cancellation)continue;
             completed=std::move(result);notify=!notificationQueued;notificationQueued=true;}
            if(notify)QMetaObject::invokeMethod(owner,[view=owner]{view->takeHostHdPrepared();},Qt::QueuedConnection);
        }
    }
    RvSessionController *owner;
    std::mutex mutex;std::condition_variable wake;
    std::optional<Job> pending;std::optional<Result> completed;
    bool stopping=false,notificationQueued=false;
    quint64 cancellation=0;
    std::thread worker;
};

RvSessionController::RvSessionController(QObject *parent,const QString &deviceStorePath)
    : QObject(parent)
    , m_previewControl(new QProcess(this))
    , m_statusNetwork(new QNetworkAccessManager(this))
{
    setObjectName(QStringLiteral("rvSessionController"));
    m_tuner=new RvTunerController(this);
    m_previewControl->setObjectName(QStringLiteral("rvPreviewControl"));
    m_deviceStorePath=deviceStorePath;
    try { RvDeviceStore store(m_deviceStorePath);m_device=store.active(); }
    catch(const std::exception &e){m_deviceError=QString::fromUtf8(e.what());}
    QSettings settings;
    m_streamUrl = m_device.streamUrl();
    // Retired persisted model names never re-enable old inference.
    m_config.model = QStringLiteral("Native");
    auto storedScheme = settings.value("depth/imagingScheme").toString();
    // The local preview must be explicitly selected on each launch.
    if (storedScheme == QLatin1String(BenefitScheme)) storedScheme.clear();
    if (const auto *migration = nativeDepthPreset(storedScheme))
        storedScheme = QLatin1String(migration->id);
    if (!AppEdition::imagingSchemes().contains(storedScheme))
        storedScheme = AppEdition::imagingSchemes().constFirst();
    settings.setValue("depth/imagingScheme", storedScheme);
    const auto *preset=nativeDepthPreset(storedScheme);
    const auto *sensorPreset=RvDtofCandidates::sensorDepthPreset(storedScheme);
    if (!AppEdition::Customer && !sensorPreset && !preset) {
        if (hostInferencePreflightError(storedScheme).isEmpty()) m_hostAssistScheme=storedScheme;
        else preset=&NativeDepthPresets[0];
    }
    for(const auto *key:{"depth/hostModel","depth/uniDepthExperiment","depth/boardLiteSrHostContourEnabled",
                         "depth/boardLiteSrHostHoleMode","depth/boardLiteSrHostOutliers"})settings.remove(key);
    m_config.cameraWidth=2304;
    m_dtofMode=sensorPreset?sensorPreset->mode:preset?preset->mode:RvCameraView::captureMode(assistHostModel());
    m_native48ExtendedIntegration=preset!=nullptr;
    m_dtofOptions=nativeCaptureOptions(m_dtofSettings);

    m_controlTimeout.setSingleShot(true);
    m_controlTimeout.setInterval(60000);
    m_switchFrameTimeout.setSingleShot(true);
    m_switchFrameTimeout.setInterval(15000);
    connect(&m_switchFrameTimeout, &QTimer::timeout, this, [this] {
        failPreviewControl(tr("Selected model frames did not arrive; check board status"), true);
    });
    connect(&m_controlTimeout, &QTimer::timeout, this, [this] {
        if (!m_controlPending) return;
        m_controlTimedOut = true;
        if (m_previewControl->state() != QProcess::NotRunning) m_previewControl->kill();
        else failPreviewControl(tr("Model or preview switch timed out; check board status"), true);
    });
    connect(m_previewControl, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && m_controlPending) failPreviewControl(m_previewControl->errorString());
    });
    connect(m_previewControl, &QProcess::finished, this, [this](int code, QProcess::ExitStatus result) {
        m_controlTimeout.stop();
        if (!m_controlPending || m_destroying) return;
        const QString error = QString::fromUtf8(m_previewControl->readAllStandardError()).trimmed();
        if (code != 0 || result != QProcess::NormalExit) {
            QString detail = error.isEmpty() ? tr("Preview switch failed; check board status") : error;
            if (code == 2 && m_previewControl->arguments().contains("--recover-stream-fault"))
                detail = tr("Automatic recovery stopped because the board could not safely restart.") + " " + m_lastReconnectReason + " " + detail;
            if(code==2 && (error.contains("key",Qt::CaseInsensitive)||error.contains("registry",Qt::CaseInsensitive)||error.contains("calibration",Qt::CaseInsensitive)||error.contains("serial",Qt::CaseInsensitive)))
                detail+=" "+tr("Open Settings > Device Manager to review this device.");
            else if (code == 2) detail += " " + tr("Click Start or Reconnect to attempt a controlled sensor reset. If recovery fails, the fault and ownership remain protected.");
            failPreviewControl(m_controlTimedOut ? tr("Model or preview switch timed out; check board status")
                : detail, code != 2 && !m_previewControl->arguments().contains("--automatic-start"));
            return;
        }
        QJsonParseError parseError;
        const auto document = QJsonDocument::fromJson(m_previewControl->readAllStandardOutput(), &parseError);
        const auto status = document.object();
        try {
            RvDeviceStore store(m_deviceStorePath);
            if(store.revision()!=m_deviceRevision || status["device_registry_revision"]!=m_deviceRevision)
                throw std::runtime_error("Device registry changed during connection; start a new session");
            const auto identified=RvDeviceProfile::fromJson(status["trusted_device"].toObject());
            if(store.byId(identified.id).json()!=identified.json() || identified.host.compare(m_device.host,Qt::CaseInsensitive)!=0 || identified.sshPort!=m_device.sshPort || !identified.ready())
                throw std::runtime_error("Control receipt does not match a trusted device at this address");
            m_device=identified;m_assist->setInputRotationDegrees(effectiveHostInputRotation(m_device));
            emit deviceChanged();
            if(!m_controlPending)return;
        } catch(const std::exception &e){failPreviewControl(QString::fromUtf8(e.what()));return;}
        if (m_dtofMode >= 0 && status["state"] == "board_files_unavailable" && status["generation"] == m_dtofToken) {
            const auto capture = status["capture_runtime"].toString();
            const auto automaticTof = status["automatic_tof"].toString();
            const bool installable = capture=="missing"||capture=="mismatch"||automaticTof!="ready";
            const bool manual = m_previewControl->arguments().contains("--recover-fault");
            const auto device = m_device;
            const auto detail = installable ? tr("Required board files are missing.")
                : automaticTof != "ready" ? tr("The board capture script is unavailable or unsupported.")
                : tr("The board capture runtime is incomplete.");
            failPreviewControl(detail);
            if (manual && installable && m_userStopped && !busy() && m_device.json() == device.json())
                emit boardFilesRequired(device);
            return;
        }
        if(m_dtofMode>=0){
            if(parseError.error!=QJsonParseError::NoError||!dtofBoardReceipt(status,m_dtofMode,m_dtofToken,m_dtofOptions)
                ||(hostHdAssist()&&status["requested_host_model"]!=assistHostModel())){failPreviewControl(tr("Candidate receipt mismatch"));return;}
            if(m_native48ExtendedIntegration
                &&status["tof_sensor_readback"].toObject()["main_iterations_k"]!=RvCaptureContract::Native48ExtendedIntegrationK){
                failPreviewControl(tr("The sensor did not confirm 1200K main integration."));
                return;
            }
            if(m_device.temporaryFovCalibration&&!RvCaptureCalibration::valid(status["tof_calibration"].toObject(),m_dtofToken,m_device.fov(),true)){
                failPreviewControl(tr("Candidate receipt mismatch"));return;
            }
            QSettings().setValue("rvDevices/lastConnected/"+m_device.fingerprint(),QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
            m_dtofReceipt=status;m_controlPending=false;
            m_captureOwner={{"owner_boot",status["boot_id"]},{"owner_generation",m_dtofToken}};
            if(!m_userStopped){m_waitingForSelectedFrame=true;m_switchFrameTimeout.start();updateState();if(!m_userStopped)beginConnection(false);}
            return;
        }
        const auto service = status["service"].toObject(), telemetry = status["telemetry"].toObject();
        const auto model = service["model"].toString();
        const auto generation = sessionGeneration(service["generation"]);
        const int width = telemetry["rgb_width"].toInt();
        const bool cameraOnly = width == 2304;
        const bool transportValid = cameraOnly ? validRtspStatus(status) : telemetry["pixel_format"] == "NV12";
        const bool valid = parseError.error == QJsonParseError::NoError && document.isObject()
            && service["state"] == "running"
            && model == "Native"
            && (m_requestedModel.isEmpty() || model == m_requestedModel)
            && generation > 0 && sessionGeneration(telemetry["generation"]) == generation
            && telemetry["model"] == model && telemetry["frame_id"].toDouble() > 0
            && (width == 144 || width == 576 || width == 2304)
            && (m_requestedPreviewWidth == 0 || width == m_requestedPreviewWidth)
            && transportValid && telemetry["work_mode"] == (cameraOnly ? "camera_only" : "rgb_tof")
            && telemetry["depth_present"].isBool() && !telemetry["depth_present"].toBool()
            && (cameraOnly || (telemetry["capture_only"] == true && telemetry["inference_location"] == "none"))
            && telemetry["target_width"].toInt(144) == m_requestedDepthWidth
            && telemetry["requested_location"].toString("none") == m_requestedLocation
            && telemetry["requested_method"].toString("none") == m_requestedMethod;
        Configuration receipt;
        receipt.cameraWidth = width; receipt.model = model;
        receipt.depthWidth = telemetry["target_width"].toInt(144);
        receipt.location = telemetry["requested_location"].toString("none");
        receipt.method = telemetry["requested_method"].toString("none");
        if (!valid || !validConfiguration(receipt)) {
            failPreviewControl(tr("Model or preview confirmation mismatch; check board status"));
            return;
        }
        // keep-preview may discover a camera-only selection made by another client.
        if (cameraOnly && m_managedVlcDirectory.isEmpty() && !prepareManagedVlc()) {
            failPreviewControl(tr("VLC 3 with H.265 support is required for the managed camera"));
            return;
        }
        m_expectedDepthMetadata = cameraOnly ? QJsonObject() : telemetry;
        m_confirmedBoot=status["boot_id"].toString();
        m_captureOwner={{"owner_boot",m_confirmedBoot},{"owner_generation",QString::number(generation)}};
        m_expectedCameraStatus = cameraOnly ? status : QJsonObject();
        QSettings().setValue("rvDevices/lastConnected/"+m_device.fingerprint(),QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        m_config = receipt;
        m_confirmedConfig = receipt;
        m_hasConfirmedConfig = true;
        m_streamUrl = m_device.streamUrl(cameraOnly);
        QSettings settings;
        settings.setValue("camera/managedWidth", width);
        settings.setValue("camera/managedModel", model);
        if (!m_userStopped) {
            m_waitingForSelectedFrame = true;
            m_switchFrameTimeout.start();
        }
        // Publish the complete receipt while competing requests remain locked.
        // Stop remains available and can revoke reception from this callback.
        emit configurationChanged();
        m_controlPending = false;
        if (!m_userStopped) {
            updateState();
            if (!m_userStopped) beginConnection(false);
        } else {
            setProperty("rvMode", "stopped");
            m_stateText = tr("Stopped");
            m_detailText = tr("Model and preview selected; click Start");
            updateState();
        }
    });

    m_assist=new RvAssistDepth(this);
    loadTofProjectionOffset();
    connect(this, &RvSessionController::deviceChanged, this, &RvSessionController::loadTofProjectionOffset);
    connect(m_assist,&RvAssistDepth::inferenceUnavailable,this,
            [this](const QString &explanation, const QString &detail, bool initializationFailed) {
        if (m_destroying) return;
        if (initializationFailed && hostHdAssist() && usesDepthSdk()) {
            m_hostInferenceStartupErrors.insert(assistHostModel(), detail.isEmpty() ? explanation : explanation + '\n' + detail);
            if (fallBackToBoardDepth()) return;
        }
        emit hostInferenceUnavailable(explanation, detail);
    });
    m_assist->setInputRotationDegrees(effectiveHostInputRotation(m_device));
    m_assist->setHostModel(assistHostModel());
    m_assist->setEnabled(hostHdAssist());
    connect(m_assist,&RvAssistDepth::loadingStateChanged,this,[this](int state){
        if(m_destroying)return;m_assistLoadingState=state;emit assistStateChanged();
    });
    m_nativeDepthExpiry.setSingleShot(true);
    connect(&m_nativeDepthExpiry,&QTimer::timeout,this,[this]{
        if(!m_destroying)emit depthStreamCleared(tr("Native ToF depth expired"));
    });
    m_assistExpiry.setSingleShot(true);
    m_assistExpiry.setTimerType(Qt::PreciseTimer);
    connect(&m_assistExpiry,&QTimer::timeout,this,[this]{
        if(m_destroying)return;
        m_assistInfo=expiredAssistMessage();
        if (const auto *p=Fusion640::find(m_hostAssistScheme);p && p->depthor() && m_sdk) {
            const auto now=RvHdVideoStream::nowNs();
            const auto age=[now](qint64 t) {return t>0 ? (now-t)/1.e6 : -1.;};
            emit depthorDiagnosticEvent({{"type","expiry"},
                {"reason",m_pairHealth.expiredReason(now,m_sdk->activeSyncHz()!=0)},
                {"rgb_age_ms",age(m_pairHealth.rgb)},{"tof_age_ms",age(m_pairHealth.tof)},
                {"pair_age_ms",age(m_pairHealth.pair)},{"last_warning",m_pairHealth.warning}});
        }
        setProperty("rvAssistMetadata",QVariant());emit assistDepthStreamCleared(m_assistInfo);emit assistStateChanged();
    });
    connect(m_assist,&RvAssistDepth::statusChanged,this,[this](const QString &status){
        if(m_destroying)return;m_assistInfo=status;emit assistStateChanged();
    });
    connect(m_assist,&RvAssistDepth::cleared,this,[this](const QString &reason){
        m_nativeDepthExpiry.stop();m_assistExpiry.stop();
        m_lastAssistFrame=0;m_assistInfo=UiStyle::depthErrorText(reason);setProperty("rvAssistMetadata",QVariant());
        if(m_assist->failed()){
            if(m_imagingSwitchActive)cancelImagingSwitch(reason);
            else if(!m_destroying)emit imagingSwitchAborted(UiStyle::depthErrorText(reason));
        }
        if(!m_destroying){
            emit assistDepthStreamCleared(reason);emit assistStateChanged();
            if(m_assist->failed()&&m_automaticConnectionStage==AutomaticConnectionStage::WaitingForDepth)
                setAutomaticConnectionStage(AutomaticConnectionStage::Idle);
        }
    });
    connect(m_assist,&RvAssistDepth::resultReady,this,[this](const QByteArray &depth,const QJsonObject &metadata,const QImage &camera,quint64 epoch,
        const RvTofFrame &tof,const QByteArray &diagnostic,const QImage &inferenceInput){
        if(m_destroying||!assistDepthEnabled()||m_userStopped||busy()||epoch!=m_presentationEpoch
            ||!hostHdAssist()||metadata["generation"]!=m_currentMetadata["generation"]
            ||metadata.value("boot_id")!=m_currentMetadata.value("boot_id")
            ||(fusion640Selected() && (metadata["source_generation"]!=m_currentMetadata["source_generation"]
                || metadata["sdk_session_epoch"]!=m_currentMetadata["sdk_session_epoch"]
                || metadata["source_protocol"]!=m_currentMetadata["source_protocol"]))
            ||metadata["assist_input_rotation_degrees"].toInt(-1)!=assistInputRotationDegrees()
            ||metadata["assist_host_model"]!=assistHostModel()||metadata["assist_experiment"]!=assistExperiment()
            ||metadata["frame_id"].toDouble()>m_currentMetadata["frame_id"].toDouble()
            ||metadata["frame_id"].toDouble()<=m_lastAssistFrame)return;
        const RvAssistFusion::NativeProjectionSettings projection(metadata);
        if (!projection.valid || projection.offset != tofProjectionOffset()) return;
        if (fusion640Selected() && !Fusion640::paired(metadata,tof)) return;
        m_lastAssistFrame=metadata["frame_id"].toDouble();
        m_recoveryDisplayTimer.stop();
        const auto fit=metadata["assist_fusion"].toObject();
        const auto &outputView=RvCameraView::outputProfile(assistHostModel());
        const double outputPixels=outputView.outputWidth*outputView.outputHeight;
        if (fusion640Selected()) {
            m_assistInfo=tr("%1 · %2×%3 ToF · %4 points · %5% valid · %6 ms · Δt %7 ms")
                .arg(metadata["fusion_size"].toString()).arg(tof.columns()).arg(tof.rows())
                .arg(fit["native_points"].toInt()).arg(100.*fit["valid_pixels"].toDouble()/outputPixels,0,'f',1)
                .arg(metadata["assist_inference_ms"].toDouble(),0,'f',1).arg(metadata["pair_delta_ms"].toDouble(),0,'f',1);
            m_assistInfo+=QStringLiteral(" · ")+(metadata["source_protocol"]=="SYN1" ? tr("Sync pair")
                : metadata["tof_reused"]==true ? tr("ToF reused") : tr("Software pair"));
            if (metadata["depth_source"]=="depthor") {
                if (metadata["source_protocol"]=="SYN1")
                    m_assistInfo+=tr(" · RGB %1 Hz / ToF 15 Hz").arg(metadata["rgb_hz"].toInt());
                if (fit["native_points"]==0)
                    m_assistInfo+=tr(" · No usable ToF projections. Check distance and coverage.");
                else if (fit["valid_pixels"]==0)
                    m_assistInfo+=tr(" · No predicted depth within 0.05–3 m.");
            }
            if (fusionUnitEnabled() && metadata["fusion_alignment"]!="local_edge_fit")
                m_assistInfo+=tr(" · Different sensor FOV. Using SDK reference.");
        } else {
            m_assistInfo=tr("ToF anchors: %1 | scale %2 | inference %3 ms | age %4 ms")
                .arg(fit["participating_unique_native_points"].toInt(fit["anchors_inlier"].toInt())).arg(fit["scale"].toDouble(),0,'f',3)
                .arg(metadata["assist_inference_ms"].toDouble(),0,'f',1).arg(metadata["assist_frame_age_ms"].toDouble(),0,'f',0);
            if(fit["fusion_mode"]=="held_scale")
                m_assistInfo=tr("Using last dToF scale %1 | reference %2 s ago | inference %3 ms")
                    .arg(fit["scale"].toDouble(),0,'f',3).arg(fit["scale_reference_age_ms"].toDouble()/1000,0,'f',1)
                    .arg(metadata["assist_inference_ms"].toDouble(),0,'f',1);
            else if(fit["fusion_mode"]=="unavailable")
                m_assistInfo=tr("Metric depth unavailable: waiting for reliable dToF correction");
            else if(fit["fusion_mode"]=="monocular")
                m_assistInfo=tr("Monocular estimate, not dToF corrected | inference %1 ms | age %2 ms")
                    .arg(metadata["assist_inference_ms"].toDouble(),0,'f',1).arg(metadata["assist_frame_age_ms"].toDouble(),0,'f',0);
            else m_assistInfo+=QStringLiteral(" | ")+(fit["fusion_mode"]=="global_scale"?tr("Global scale"):tr("Scale + local correction"));
            if(metadata["dtof_present"]==true)m_assistInfo+=tr(" | ToF %1: %2 | pair delta %3 ms")
                .arg(metadata["tof_sequence"].toInteger()).arg(tr(metadata["tof_reused"]==true?"reused":"new measurement"))
                .arg(metadata["pair_delta_ms"].toDouble(),0,'f',1);
            if((fit["fusion_mode"]=="held_scale"||fit["fusion_mode"]=="monocular"||fit["fusion_mode"]=="unavailable")
               &&!fit["fallback_reason"].toString().isEmpty()){
                const auto reason=fit["fallback_reason"].toString().toUtf8();m_assistInfo+='\n'+QCoreApplication::translate("RvAssistFusion",reason.constData());
            }
            if(metadata["assist_output_policy"]==QLatin1String(RvAssistFusion::FieldOfViewPolicy))
                m_assistInfo+=tr(" | dToF geometric field %1%; continuous predicted depth inside")
                    .arg(100.*fit["fov_pixels"].toDouble()/outputPixels,0,'f',1);
        }
        setProperty("rvAssistMetadata",metadata.toVariantMap());
        const double sourceAge=std::max(metadata["assist_frame_age_ms"].toDouble(),metadata["assist_measurement_age_ms"].toDouble());
        const int processingBudget=std::clamp(metadata["assist_processing_budget_ms"].toInt(1000),1000,120000);
        m_assistExpiry.start(std::max(1,processingBudget-int(std::ceil(sourceAge))));
        finishImagingSwitch();
        emit assistDepthSnapshotReady(depth,metadata,camera,tof,diagnostic,inferenceInput);
        if(epoch==m_presentationEpoch&&m_automaticConnectionStage==AutomaticConnectionStage::WaitingForDepth)
            setAutomaticConnectionStage(AutomaticConnectionStage::Idle);
        if(!m_destroying&&epoch==m_presentationEpoch)emit assistStateChanged();
    });
    resetQtPlayer();
    m_frameTimer.setInterval(15);
    m_frameTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_frameTimer,&QTimer::timeout,this,[this]{presentVlcFrame();});
    m_reconnectTimer.setSingleShot(true);
    m_reconnectTimer.setObjectName(QStringLiteral("rvReconnectTimer"));
    m_frameTimer.setObjectName(QStringLiteral("rvFrameTimer"));
    m_switchFrameTimeout.setObjectName(QStringLiteral("rvSelectedFrameTimeout"));
    m_statusNetwork->setProxy(QNetworkProxy::NoProxy);
    m_statusTimer.setInterval(1000);
    connect(&m_statusTimer, &QTimer::timeout, this, &RvSessionController::pollManagedStatus);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &RvSessionController::retryConnection);
    m_recoveryDisplayTimer.setSingleShot(true);
    m_recoveryDisplayTimer.setInterval(15000);
    m_recoveryDisplayTimer.setObjectName(QStringLiteral("rvRecoveryDisplayTimer"));
    connect(&m_recoveryDisplayTimer, &QTimer::timeout, this, [this] {
        m_recoveryDisplayTimer.stop();
        if (!m_destroying) { emit recoveryDisplayExpired(); updateState(); }
    });
    m_stateText = tr("Stopped");
    m_detailText = tr("Camera is not started");
    setProperty("rvMode", "stopped");
}

void RvSessionController::resetQtPlayer()
{
    // Each connection owns its sink/player and a fixed presentation epoch.
    // Disconnect before teardown: delayed events from a retired decoder must
    // never publish a frame or reset the new connection's watchdog.
    if (m_videoSink) m_videoSink->disconnect(this);
    if (m_player) {
        m_player->disconnect(this);
        m_player->stop(); m_player->setSource(QUrl()); m_player->setVideoSink(nullptr);
        delete m_player;
    }
    delete m_videoSink;
    m_player = new QMediaPlayer(this);
    m_videoSink = new QVideoSink(this);
    m_player->setObjectName(QStringLiteral("rvQtPlayer"));
    m_videoSink->setObjectName(QStringLiteral("rvQtVideoSink"));
    m_player->setVideoSink(m_videoSink);
    const quint64 epoch = m_presentationEpoch;
    connect(m_player, &QMediaPlayer::mediaStatusChanged, this, [this, epoch](QMediaPlayer::MediaStatus status) {
        if (m_destroying || epoch != m_presentationEpoch || m_userStopped || m_controlPending
            || m_transitioning || m_reconnectTimer.isActive() || m_vlc || m_nv12) return;
        if (status == QMediaPlayer::LoadingMedia) setState(tr("Connecting"), tr("Opening RTSP stream..."));
        else if (status == QMediaPlayer::BufferingMedia || status == QMediaPlayer::StalledMedia)
            setState(tr("Buffering"), tr("Waiting for H.265 video data..."));
        else if (status == QMediaPlayer::InvalidMedia || status == QMediaPlayer::EndOfMedia)
            scheduleReconnect(tr("The stream is temporarily unavailable"));
    });
    connect(m_player, &QMediaPlayer::playbackStateChanged, this, [this, epoch](QMediaPlayer::PlaybackState state) {
        if (!m_destroying && epoch == m_presentationEpoch && !m_userStopped && !m_controlPending
            && !m_transitioning && !m_reconnectTimer.isActive()
            && !m_vlc && !m_nv12 && state == QMediaPlayer::PlayingState) {
            setState(tr("Connecting"), tr("Waiting for H.265 video data..."));
        }
    });
    connect(m_player, &QMediaPlayer::errorOccurred, this, [this, epoch](QMediaPlayer::Error error, const QString &description) {
        if (m_destroying || epoch != m_presentationEpoch || m_userStopped || m_controlPending
            || m_transitioning || m_reconnectTimer.isActive()
            || m_vlc || m_nv12 || error == QMediaPlayer::NoError) return;
        const QString reason = description.isEmpty() ? tr("Media playback error") : description;
        if (error == QMediaPlayer::NetworkError || error == QMediaPlayer::ResourceError) scheduleReconnect(reason);
        else setState(tr("Error"), reason);
    });
    connect(m_videoSink, &QVideoSink::videoFrameChanged, this, [this, epoch](const QVideoFrame &frame) {
        if (!m_destroying && epoch == m_presentationEpoch) handleFrame(frame);
    });
}

RvSessionController::~RvSessionController()
{
    // QObject destroys children after member timers. Tear down every callback
    // source first so process/media/network completion cannot enter dead timers.
    if (m_benefitProcess) {
        m_benefitProcess->disconnect(this);
        m_benefitProcess->closeWriteChannel();
        m_benefitProcess->waitForFinished(-1);
    }
    m_destroying = true;
    saveTofProjectionOffset();
    if (m_sdk) {
        m_sdk->disconnect(this);
        delete m_sdk;
        m_sdk = nullptr;
    }
    m_hdPreparer.reset();
    delete m_tuner;m_tuner=nullptr;
    m_recoveryDisplayTimer.stop(); m_recoveryDisplayTimer.disconnect(this);
    m_nativeDepthExpiry.stop();m_assistExpiry.stop();m_assistExpiry.disconnect(this);
    if(m_assist){m_assist->disconnect(this);delete m_assist;m_assist=nullptr;}
    clearCurrentFrame(tr("Disconnected / No data"));
    m_reconnectTimer.stop(); m_frameTimer.stop(); m_controlTimeout.stop();
    m_switchFrameTimeout.stop(); m_statusTimer.stop();
    m_reconnectTimer.disconnect(this); m_frameTimer.disconnect(this);
    m_controlTimeout.disconnect(this); m_switchFrameTimeout.disconnect(this); m_statusTimer.disconnect(this);
    m_userStopped = true; m_controlPending = false; m_waitingForSelectedFrame = false;
    m_previewControl->disconnect(this);
    if (m_previewControl->state() != QProcess::NotRunning) {
        m_previewControl->kill(); m_previewControl->waitForFinished(2000);
    }
    m_player->disconnect(this); m_videoSink->disconnect(this);
    if (m_statusReply) m_statusReply->disconnect(this);
    // A session may die before its display widgets. Clear their snapshots now,
    // and retain QObject::destroyed observers so they can disable their controls.
    emit streamCleared();
    emit depthStreamCleared(tr("Camera is not started"));
    stopVlc();
    m_player->stop(); m_player->setSource(QUrl()); m_player->setVideoSink(nullptr);
    // Explicitly delete these children while all session members are alive.
    delete m_previewControl; m_previewControl = nullptr;
    delete m_videoSink; m_videoSink = nullptr;
    delete m_player; m_player = nullptr;
    delete m_statusNetwork; m_statusNetwork = nullptr;
}

bool RvSessionController::controlledSource() const
{
    if (usesDepthSdk()) return m_sdk->available();
    return isControlledSource(QUrl(m_streamUrl.trimmed()),m_device.host);
}

bool RvSessionController::validConfiguration(const Configuration &candidate)
{
    return candidate.model == "Native"
        && (candidate.cameraWidth == 144 || candidate.cameraWidth == 576 || candidate.cameraWidth == 2304)
        && candidate.depthWidth == 144 && candidate.location == "none" && candidate.method == "none";
}

RvSessionController::Configuration RvSessionController::withCameraWidth(int width) const
{
    Configuration candidate = m_config;
    candidate.cameraWidth = width;
    if (width == 2304) { candidate.depthWidth = 144; candidate.location = "none"; candidate.method = "none"; }
    return candidate;
}

RvSessionController::Configuration RvSessionController::withDepthWidth(int width) const
{
    Configuration candidate = m_config;
    candidate.depthWidth = width;
    if (width == 144) { candidate.location = "none"; candidate.method = "none"; }
    else if (m_config.depthWidth == 144) { candidate.location = "host"; candidate.method = "bilinear_valid"; }
    return candidate;
}

bool RvSessionController::canSelectDepthWidth(int width) const
{
    if(m_dtofMode>=0)return false;
    return controlledSource() && !busy() && m_config.cameraWidth != 2304 && validConfiguration(withDepthWidth(width));
}

bool RvSessionController::canSelectDepthLocation(const QString &location) const
{
    Configuration candidate = m_config; candidate.location = location;
    return controlledSource() && !busy() && m_config.cameraWidth != 2304
        && m_config.depthWidth != 144 && validConfiguration(candidate);
}

bool RvSessionController::canSelectDepthMethod(const QString &method) const
{
    Configuration candidate = m_config; candidate.method = method;
    return controlledSource() && !busy() && m_config.cameraWidth != 2304
        && m_config.depthWidth != 144 && validConfiguration(candidate);
}

void RvSessionController::reloadDeviceProfiles()
{
    if (usesDepthSdk()) { loadSdkDevice(); return; }
    if(m_tunerExclusive){setState(tr("dToF Parameter Tuning"),tr("Stop dToF tuning before selecting another device."));return;}
    stop();
    try {
        RvDeviceStore store(m_deviceStorePath);m_device=store.active();m_deviceError.clear();
        m_streamUrl=m_device.streamUrl(m_config.cameraWidth==2304&&m_dtofMode<0);
        if(m_assist){m_assist->cancel(tr("Device changed"));m_assist->setInputRotationDegrees(effectiveHostInputRotation(m_device));}
        m_hasConfirmedConfig=false;m_confirmedBoot.clear();m_deviceRevision.clear();m_dtofReceipt={};
        m_captureOwner={};
        setState(tr("Stopped"), m_device.id.isEmpty()
            ? tr("Connect a device using USB one-click connection in Device Manager.")
            : tr("Device selected; click Start when ready."));
    }catch(const std::exception &e){m_deviceError=QString::fromUtf8(e.what());setState(tr("Error"),m_deviceError);}
    emit deviceChanged();emit configurationChanged();
}

bool RvSessionController::assistDepthEnabled() const {return benefitSelected() || (m_assist&&m_assist->enabled());}

void RvSessionController::setMonocularDisplay(bool enabled)
{
    if((enabled&&(fusion640Selected()||!hostHdAssist()||!assistDepthEnabled()))||m_monocularDisplay==enabled)return;
    m_monocularDisplay=enabled;
    emit monocularDisplayChanged(enabled);
}

QPoint RvSessionController::tofProjectionOffset() const
{
    if (const auto *p=Fusion640::find(m_hostAssistScheme))
        return p->limit==1 ? m_fusionNearManual : m_fusionReachManual;
    return m_assist && !benefitSelected() ? m_assist->projectionOffset() : QPoint{};
}

void RvSessionController::setFusionUnitEnabled(bool enabled)
{
    if (m_destroying || !fusion640Selected() || !fusionUnitAvailable() || busy() || m_imagingSwitchActive
        || enabled==m_fusionViewEnabled) return;
    m_fusionViewEnabled=enabled;
    QSettings().setValue("depth/fusion640/"+m_fusionView.key+"/enabled",enabled);
    // Invalidate the entire previous viewport, including any pending RGB and point cloud.
    if (usesDepthSdk()) resetSdkPresentation(tr("Waiting for the selected host depth frames..."));
    setProperty("rvAssistMetadata",QVariant());
    emit tofProjectionOffsetChanged(tofProjectionOffset());
    emit configurationChanged();
}

void RvSessionController::setTofProjectionOffset(QPoint offset)
{
    if (m_destroying || AppEdition::Customer || benefitSelected() || !hostHdAssist() || !assistDepthEnabled()) return;
    if (const auto *p=Fusion640::find(m_hostAssistScheme)) {
        if (busy() || m_imagingSwitchActive) return;
        offset=RvAssistFusion::boundedProjectionOffset(offset);
        if (offset==tofProjectionOffset()) return;
        (p->limit==1 ? m_fusionNearManual : m_fusionReachManual)=offset;
        if (!m_fusionView.key.isEmpty())
            QSettings().setValue("depth/fusion640/"+m_fusionView.key+(p->limit==1?"/48x32":"/16x16"),offset);
        setProperty("rvAssistMetadata",QVariant());
        emit tofProjectionOffsetChanged(offset);
        return;
    }
    applyTofProjectionOffset(offset);
}

void RvSessionController::loadTofProjectionOffset()
{
    if (AppEdition::Customer) return;
    m_fusionView=Fusion640::loadUnitView(RuntimeDiscovery::rvAssistModelRoot("host_fusion640_s_1m"),
                                         m_device.serial,m_device.serviceInstance);
    const auto root="depth/fusion640/"+m_fusionView.key;
    const QSettings settings;
    const auto manual=[&](const QString &slot) {
        if (m_fusionView.key.isEmpty()) return QPoint{};
        const auto value=settings.value(root+slot);
        const auto p=value.toPoint();
        return value.metaType().id()==QMetaType::QPoint && RvAssistFusion::boundedProjectionOffset(p)==p ? p : QPoint{};
    };
    m_fusionViewEnabled=settings.value(root+"/enabled",true).toBool();
    m_fusionNearManual=manual("/48x32");
    m_fusionReachManual=manual("/16x16");
    auto identity = m_device.serial;
    if (identity.isEmpty() && m_sdk && !m_sdk->selectedProduct().id.isEmpty())
        identity = m_device.id;
    const auto key = QStringLiteral("depth/tofProjectionOffset/")
        + (identity.isEmpty() ? QStringLiteral("unassigned") : identity);
    if (key == m_tofProjectionSettingsKey) return;

    saveTofProjectionOffset();
    m_tofProjectionSettingsKey = key;
    const QVariant saved = QSettings().value(key);
    const QPoint offset = saved.toPoint();
    const bool valid = saved.metaType().id() == QMetaType::QPoint
        && RvAssistFusion::boundedProjectionOffset(offset) == offset;
    m_loadedTofProjectionOffset = valid ? offset : RvAssistFusion::DefaultProjectionOffset;
    applyTofProjectionOffset(m_loadedTofProjectionOffset);
}

void RvSessionController::saveTofProjectionOffset() const
{
    if (m_assist && !m_tofProjectionSettingsKey.isEmpty() && m_assist->projectionOffset() != m_loadedTofProjectionOffset)
        QSettings().setValue(m_tofProjectionSettingsKey, m_assist->projectionOffset());
}

void RvSessionController::applyTofProjectionOffset(QPoint offset)
{
    if (!m_assist->setProjectionOffset(offset)) return;

    // If the source stalls during adjustment, the last visible frame must still expire.
    setProperty("rvAssistMetadata", QVariant());
    emit tofProjectionOffsetChanged(m_assist->projectionOffset());
    setMonocularDisplay(false);
}
QString RvSessionController::legacyHostInputRotationKey(const RvDeviceProfile &device) {
    return "depth/device/"+device.id+(device.cameraMountRotation==180?"/cameraMount180":"")+"/inputRotation";
}
int RvSessionController::effectiveHostInputRotation(const RvDeviceProfile &device) {
    // Keep the former depth-panel choice until this device is saved in Device Manager.
    if(device.inputRotation<0)return device.inputRotation;
    bool valid=false;
    const int legacy=QSettings().value(legacyHostInputRotationKey(device)).toInt(&valid);
    return valid&&(legacy==0||legacy==180)?legacy:device.inputRotation;
}
QImage RvSessionController::cameraInCalibrationFrame(const QImage &image) const {
    return m_device.calibration==QLatin1String(RvCalibration::Id)?image:RvCameraStream::correctCameraMounting(image,m_device.cameraMountRotation);
}
int RvSessionController::assistInputRotationDegrees() const {return m_assist?m_assist->inputRotationDegrees():180;}
QString RvSessionController::hostModelForImagingScheme(const QString &scheme)
{
    if (Fusion640::find(scheme)) return scheme;
    if (!AppEdition::Customer && scheme == QLatin1String(BenefitScheme)) return QLatin1String(RvCameraView::BenefitModel);
    if (scheme == QLatin1String(GlobalRgbImagingScheme) || scheme == QLatin1String(ReuseLatestTofImagingScheme))
        return QLatin1String(RvCameraView::UniDepthVgaNative48);
    if (scheme == QLatin1String(HostAssistImagingScheme)) return QLatin1String(RvCameraView::DepthPro2Model);
    return {};
}
QString RvSessionController::assistHostModel() const
{
    return hostModelForImagingScheme(m_hostAssistScheme.isEmpty()?QLatin1String(HostAssistImagingScheme):m_hostAssistScheme);
}
QString RvSessionController::hostInferencePreflightError(const QString &scheme) const
{
    const auto model = scheme.isEmpty() ? assistHostModel() : hostModelForImagingScheme(scheme);
    if (model==QLatin1String(RvCameraView::BenefitModel)) return benefitPreflight();
    if (m_sdk && m_sdk->activeSyncHz() && !Fusion640::find(model))
        return tr("Stop synchronized capture before selecting host-assisted depth.");
    const auto startupError = m_hostInferenceStartupErrors.constFind(model);
    return startupError != m_hostInferenceStartupErrors.constEnd() ? startupError.value() : RvAssistDepth::preflightError(model);
}
QString RvSessionController::assistExperiment() const
{
    if (fusion640Selected()) return QStringLiteral("Fusion640");
    if (benefitSelected()) return QStringLiteral("Benefit");
    return m_hostAssistScheme == QLatin1String(GlobalRgbImagingScheme) ? QStringLiteral("G") : QStringLiteral("B");
}
void RvSessionController::setAssistDepthEnabled(bool enabled)
{
    if (benefitSelected()) return;
    if(m_destroying||!m_assist)return;
    if(enabled&&(!hostHdAssist()||busy()))return;
    if(!enabled&&m_hdPreparer)m_hdPreparer->cancel();
    m_assist->setEnabled(enabled);
    if(!enabled)setMonocularDisplay(false);
    if(enabled)m_assistInfo=m_config.cameraWidth==2304?tr("Waiting for a managed H.265 frame for host inference"):
        tr("Waiting for a paired 576×324 camera and dToF frame");
    emit assistStateChanged();
}

bool RvSessionController::setDtofCandidate(int mode,const RvDtofCandidates::Settings& settings)
{
    if(AppEdition::Customer||m_imagingSwitchActive)return false;
    return applyDtofCandidate(mode,settings);
}

bool RvSessionController::applyDtofCandidate(int mode,const RvDtofCandidates::Settings& settings)
{
    if(m_destroying||!RvDtofCandidates::supports(mode))return false;
    QString options;
    try{if(mode>=0)options=nativeCaptureOptions(settings);}catch(...){return false;}
    if(!m_native48ExtendedIntegration&&mode==m_dtofMode&&(mode<0||options==m_dtofOptions))return true;
    if(busy()||!controlledSource())return false;
    if(!m_userStopped&&!prepareManagedVlc()){m_depthConfigError=tr("VLC 3 with H.265 support is required for the managed camera");emit configurationChanged();return false;}
    m_dtofMode=mode;m_dtofOptions=options;m_dtofSettings=settings;m_dtofReceipt={};
    m_native48ExtendedIntegration=false;
    if(mode>=0){m_config.cameraWidth=2304;m_config.depthWidth=144;m_config.location="none";m_config.method="none";m_streamUrl=m_device.streamUrl();}
    m_hostAssistScheme.clear();
    setAssistDepthEnabled(false);
    emit dtofCandidateSelectionChanged();
    emit configurationChanged();
    return true;
}

void RvSessionController::setDepthModel(const QString &model)
{
    if (AppEdition::Customer || m_destroying || busy() || m_imagingSwitchActive) return;
    Configuration candidate = m_config;
    if (candidate.model != model) {
        candidate.depthWidth = 144; candidate.location = "none"; candidate.method = "none";
    }
    candidate.model = model;
    if (!controlledSource() || !validConfiguration(candidate)) { rejectConfiguration(); return; }
    if(m_dtofMode>=0){
        m_hostAssistScheme.clear();
        m_dtofMode=-1;m_native48ExtendedIntegration=false;m_dtofReceipt={};
        setAssistDepthEnabled(false);
        emit dtofCandidateSelectionChanged();
    }
    const bool freshSameModel = model == m_config.model && !m_userStopped && (m_nv12 || m_managedRtsp)
        && m_lastFrameClock.isValid() && m_lastFrameClock.elapsed() <= 3000 && property("rvModel").toString() == model;
    if (freshSameModel) { emit configurationChanged(); return; }
    rejectConfiguration();
}

bool RvSessionController::selectNativeDepth(const char *scheme, int mode, const RvDtofCandidates::Settings &settings,
                                          bool rememberSelection)
{
    const bool extendedIntegration = mode == RvDtofCandidates::Native48 || mode == RvDtofCandidates::Native48HighAccuracy;
    const bool alreadySelected = m_dtofMode == mode && m_hostAssistScheme.isEmpty()
        && m_native48ExtendedIntegration == extendedIntegration;
    const bool sdk = usesDepthSdk();
    if (!alreadySelected && m_sdk && !m_sdk->setMode(RvDtofCandidates::sdkMode(mode))) {
        emit configurationChanged();
        return false;
    }
    if (rememberSelection) QSettings().setValue("depth/imagingScheme", QLatin1String(scheme));
    if (alreadySelected) return true;

    if (!m_userStopped) beginImagingSwitch(QLatin1String(scheme), !sdk || m_dtofMode != mode);
    m_hostAssistScheme.clear();
    m_assist->setEnabled(false);
    setMonocularDisplay(false);
    m_dtofMode = mode;
    m_dtofOptions = nativeCaptureOptions(settings);
    m_dtofSettings = settings;
    m_dtofReceipt = {};
    m_native48ExtendedIntegration = extendedIntegration;
    m_config = withCameraWidth(2304);
    if (!sdk) m_streamUrl = m_device.streamUrl();
    emit dtofCandidateSelectionChanged();
    if (sdk) resetSdkPresentation(tr("Waiting for SDK depth frames..."));
    emit configurationChanged();
    updateState();
    return true;
}

bool RvSessionController::fallBackToBoardDepth()
{
    const auto &ordinary = NativeDepthPresets[0];
    return selectNativeDepth(ordinary.id, ordinary.mode, m_dtofSettings, false);
}

void RvSessionController::selectImagingScheme(const QString& scheme,const RvDtofCandidates::Settings& settings)
{
    const auto *preset=nativeDepthPreset(scheme);
    const auto *sensorPreset=RvDtofCandidates::sensorDepthPreset(scheme);
    const auto canonical = preset ? QString(QLatin1String(preset->id)) : scheme;
    if (!AppEdition::imagingSchemes().contains(canonical)
        || (!sensorPreset && !preset && (AppEdition::Customer || hostModelForImagingScheme(scheme).isEmpty()))) return;
    if(m_destroying||busy()||automaticConnecting()||m_imagingSwitchActive||!controlledSource())return;
    if (scheme==QLatin1String(BenefitScheme)) { selectBenefit(); return; }
    if (benefitSelected()) {
        if (!preset && !sensorPreset && !hostInferencePreflightError(scheme).isEmpty()) return;
        if (benefitActive()) {
            m_benefitNext=scheme;
            m_benefitSettings=settings;
            stopBenefit();
            return;
        }
        m_sdk->setExternalCapture(false);
        m_hostAssistScheme.clear();
        setMonocularDisplay(false);
        m_assistLoadingState=0;
        emit tofProjectionOffsetChanged(tofProjectionOffset());
    }
    if (sensorPreset) {
        selectNativeDepth(sensorPreset->id, sensorPreset->mode, settings, true);
        return;
    }
    if(preset){
        selectNativeDepth(preset->id, preset->mode, settings, true);
        return;
    }
    if (!hostInferencePreflightError(scheme).isEmpty()) {
        if (currentImagingScheme() == scheme) fallBackToBoardDepth();
        else emit configurationChanged();
        return;
    }
    const auto options = nativeCaptureOptions(settings);
    if (currentImagingScheme() == scheme && m_dtofOptions == options && assistDepthEnabled() && !m_assist->failed()) return;

    const bool sdk = usesDepthSdk();
    const int mode = RvCameraView::captureMode(hostModelForImagingScheme(scheme));
    const bool boardRestart = !sdk || m_dtofMode != mode;
    if (m_sdk && !m_sdk->setMode(RvDtofCandidates::sdkMode(mode), !Fusion640::find(scheme))) {
        emit configurationChanged();
        return;
    }
    if (!m_userStopped) beginImagingSwitch(scheme, boardRestart);
    QSettings().setValue("depth/imagingScheme", scheme);
    const bool changedFusion = fusion640Selected() || Fusion640::find(scheme);
    m_hostAssistScheme = scheme;
    m_native48ExtendedIntegration = false;
    m_dtofMode = mode;
    if (fusion640Selected()) setMonocularDisplay(false);
    if (changedFusion) emit tofProjectionOffsetChanged(tofProjectionOffset());
    m_dtofOptions = options;
    m_dtofSettings = settings;
    m_dtofReceipt = {};
    m_config = withCameraWidth(2304);
    if (!sdk) m_streamUrl = m_device.streamUrl();
    m_assist->setEnabled(false);
    m_assist->setHostModel(assistHostModel());
    m_assist->setEnabled(true);
    if (sdk) resetSdkPresentation(tr("Waiting for the selected host depth frames..."));
    emit dtofCandidateSelectionChanged();
    emit configurationChanged();
    updateState();
}

QString RvSessionController::currentImagingScheme() const
{
    if (hostHdAssist()) return m_hostAssistScheme;
    for(const auto &preset:NativeDepthPresets)
        if(preset.mode==m_dtofMode&&m_native48ExtendedIntegration)return QLatin1String(preset.id);
    if(m_dtofMode>=0)return RvDtofCandidates::name(m_dtofMode);
    return {};
}

void RvSessionController::beginImagingSwitch(const QString &scheme,bool boardRestart)
{
    if(m_destroying||m_userStopped)return;
    if(m_hdPreparer)m_hdPreparer->cancel();
    m_imagingSwitchScheme=scheme;m_imagingSwitchBoardRestart=boardRestart;
    // Retained Small timings include cold file caches, plus capture handover.
    const int hostMs=5500;
    const int fallback=scheme.startsWith("board_")?12000:hostMs+(boardRestart?9500:0);
    const QString key="depth/imagingSwitchMs/"+m_device.id+"/"+(boardRestart?"capture/":"host/")+scheme;
    m_imagingSwitchEstimateMs=std::clamp(QSettings().value(key,fallback).toInt(),1000,60000);
    m_imagingSwitchActive=true;m_imagingSwitchClock.restart();
    emit imagingSwitchStarted(scheme,m_imagingSwitchEstimateMs);
}

void RvSessionController::finishImagingSwitch()
{
    if(!m_imagingSwitchActive||m_userStopped||currentImagingScheme()!=m_imagingSwitchScheme)return;
    const auto elapsed=m_imagingSwitchClock.elapsed();const auto scheme=m_imagingSwitchScheme;
    m_imagingSwitchActive=false;
    m_lastImagingSwitch={{"scheme",scheme},{"completed",true},{"elapsed_ms",double(elapsed)},
        {"board_restart",m_imagingSwitchBoardRestart},{"capture_generation",m_dtofToken}};
    // Non-const operator[] would insert a null boot_id in SYN1's empty receipt,
    // changing the identity seen by every preparation job after the first result.
    if (m_dtofReceipt.contains("boot_id")) m_lastImagingSwitch["boot_id"]=m_dtofReceipt.value("boot_id");
    if(elapsed>=100&&elapsed<=60000){
        const QString key="depth/imagingSwitchMs/"+m_device.id+"/"+(m_imagingSwitchBoardRestart?"capture/":"host/")+scheme;
        QSettings settings;const int prior=settings.value(key,int(elapsed)).toInt();
        settings.setValue(key,std::clamp(int(.65*prior+.35*elapsed),1000,60000));
    }
    emit imagingSwitchFinished(scheme,elapsed);
}

void RvSessionController::cancelImagingSwitch(const QString &reason)
{
    if(!m_imagingSwitchActive)return;
    m_imagingSwitchActive=false;
    m_lastImagingSwitch={{"scheme",m_imagingSwitchScheme},{"completed",false},
        {"elapsed_ms",double(m_imagingSwitchClock.elapsed())},{"reason",reason}};
    if(!m_destroying)emit imagingSwitchAborted(UiStyle::depthErrorText(reason));
}

QJsonObject RvSessionController::imagingSwitchDiagnostics() const
{
    return {{"active",m_imagingSwitchActive},{"scheme",m_imagingSwitchScheme},
        {"estimated_ms",m_imagingSwitchEstimateMs},{"elapsed_ms",m_imagingSwitchClock.isValid()?double(m_imagingSwitchClock.elapsed()):0.},
        {"board_restart",m_imagingSwitchBoardRestart},{"last",m_lastImagingSwitch}};
}

void RvSessionController::setDepthWidth(int width)
{
    if (m_destroying || busy() || m_imagingSwitchActive) return;
    if (!canSelectDepthWidth(width)) { rejectConfiguration(); return; }
    rejectConfiguration();
}

void RvSessionController::setDepthLocation(const QString &location)
{
    if (m_destroying || busy() || m_imagingSwitchActive) return;
    if (!canSelectDepthLocation(location)) { rejectConfiguration(); return; }
    Configuration candidate = m_config; candidate.location = location;
    rejectConfiguration();
}

void RvSessionController::setDepthMethod(const QString &method)
{
    if (m_destroying || busy() || m_imagingSwitchActive) return;
    if (!canSelectDepthMethod(method)) { rejectConfiguration(); return; }
    Configuration candidate = m_config; candidate.method = method;
    rejectConfiguration();
}

void RvSessionController::rejectConfiguration()
{
    // A rejected request does not stop or relabel the running stream.
    m_depthConfigError = tr("Select host-assisted inference for depth inference.");
    m_depthInfoText = m_depthConfigError;
    setState(tr("Error"), m_depthConfigError);
    emit configurationChanged();
}

void RvSessionController::setDepthConfiguration(int width, const QString &location, const QString &method)
{
    if (m_destroying || busy() || m_imagingSwitchActive) return;
    Configuration candidate = m_config;
    candidate.depthWidth = width;
    candidate.location = location;
    candidate.method = method;
    if (!controlledSource() || m_config.cameraWidth == 2304 || !validConfiguration(candidate)) {
        rejectConfiguration();
        return;
    }
    rejectConfiguration();
}

void RvSessionController::setConfiguration(int cameraWidth, const QString &model, int depthWidth,
                                         const QString &location, const QString &method)
{
    if (m_destroying || busy() || m_imagingSwitchActive) return;
    Configuration candidate;
    candidate.cameraWidth = cameraWidth;
    candidate.model = model;
    candidate.depthWidth = depthWidth;
    candidate.location = location;
    candidate.method = method;
    if (!controlledSource() || !validConfiguration(candidate)) { rejectConfiguration(); return; }
    rejectConfiguration();
}

void RvSessionController::syncConfiguration(const QJsonObject &metadata)
{
    Configuration config;
    config.model = metadata["model"].toString();
    config.cameraWidth = metadata["rgb_width"].toInt();
    config.depthWidth = metadata["target_width"].toInt(144);
    config.location = metadata["requested_location"].toString("none");
    config.method = metadata["requested_method"].toString("none");
    if (!validConfiguration(config)) return;
    const bool changed = config.model != m_config.model || config.cameraWidth != m_config.cameraWidth
        || config.depthWidth != m_config.depthWidth || config.location != m_config.location || config.method != m_config.method;
    m_config = config; m_confirmedConfig = config; m_hasConfirmedConfig = true;
    if(config.cameraWidth!=576&&config.cameraWidth!=2304)setAssistDepthEnabled(false);
    if (changed) emit configurationChanged();
    updateState();
}

void RvSessionController::updateState()
{
    setProperty("rvControlPending", busy());
    setProperty("rvReconnectPending", m_reconnectTimer.isActive());
    setProperty("rvReconnectAttempt", m_reconnectAttempt);
    setProperty("rvReconnectDelayMs", m_reconnectTimer.isActive() ? m_reconnectTimer.interval() : 0);
    if (!m_destroying) emit stateChanged();
}

void RvSessionController::failPreviewControl(const QString &reason, bool retry)
{
    if (m_destroying) return;
    cancelImagingSwitch(reason);
    if (retry && !m_userStopped) {
        m_controlPending = false;
        scheduleReconnect(reason);
        return;
    }
    const bool previousTransition = m_transitioning;
    m_transitioning = true;
    const auto transition = qScopeGuard([this, previousTransition] {
        m_transitioning = previousTransition; updateState();
    });
    m_controlTimeout.stop(); m_switchFrameTimeout.stop();
    m_controlPending = false; m_waitingForSelectedFrame = false;
    m_expectedDepthMetadata = QJsonObject(); m_expectedCameraStatus = QJsonObject(); m_userStopped = true;
    m_recoveryDisplayTimer.stop();
    m_reconnectTimer.stop(); stopVlc(); m_player->stop(); m_player->setSource(QUrl());
    if (m_hasConfirmedConfig) m_config = m_confirmedConfig;
    emit configurationChanged(); updateState(); setProperty("rvMode", "error");
    setState(tr("Error"), reason); emit depthStreamCleared(reason);
    if(automaticConnecting()&&assistDepthEnabled())emit assistDepthStreamCleared(reason);
    setAutomaticConnectionStage(AutomaticConnectionStage::Idle);
}

void RvSessionController::setState(const QString &state, const QString &detail)
{
    const auto displayDetail = UiStyle::depthErrorText(detail);
    if (m_stateText == state && m_detailText == displayDetail) return;
    m_stateText = state; m_detailText = displayDetail;
    if (!m_destroying) emit stateChanged();
}

void RvSessionController::retranslateState()
{
    if (m_destroying) return;
    if (m_userStopped && !busy()) {
        setState(tr("Stopped"), tr("Camera is not started"));
    }
}

void RvSessionController::start()
{
    if (benefitSelected()) { startBenefit(); return; }
    if (usesDepthSdk()) {
        if (m_destroying || m_tunerExclusive || busy() || !m_userStopped) return;
        const auto stopRevision = m_stopRevision;
        if (hostHdAssist() && assistDepthEnabled() && !hostInferencePreflightError().isEmpty()
            && !fallBackToBoardDepth()) return;
        if (stopRevision == m_stopRevision) m_sdk->start();
        return;
    }
    if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1"
        && !lowResolutionTofSelected() && !automaticConnecting()) startImaging();
}

void RvSessionController::setAutomaticConnectionStage(AutomaticConnectionStage stage)
{
    if (m_automaticConnectionStage == stage) return;
    m_automaticConnectionStage = stage;
    if (!m_destroying) emit stateChanged();
}

bool RvSessionController::automaticStartAllowed(const QString &deviceId) const
{
    return qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")!="1" && !m_destroying
        && m_userStopped && !busy() && !m_tunerExclusive && !deviceId.isEmpty()
        && m_autoStartAttemptedDevice!=deviceId;
}

void RvSessionController::startAutomatically(bool, const QString &)
{
    if (usesDepthSdk()) start();
}

void RvSessionController::deviceUnreachable(const QString &deviceId)
{
    if (m_autoStartAttemptedDevice == deviceId) m_autoStartAttemptedDevice.clear();
}

void RvSessionController::startImaging()
{
    if (m_destroying) return;
    if (m_device.id.isEmpty() && m_deviceError.isEmpty()) {
        setState(tr("Stopped"),tr("Connect a device using USB one-click connection in Device Manager."));
        return;
    }
    if(m_tunerExclusive){setState(tr("dToF Parameter Tuning"),tr("RV1103 is owned by dToF tuning. Stop it before starting shared imaging."));return;}
    if(m_userStopped&&!busy()&&!m_imagingSwitchActive&&hostHdAssist()&&assistDepthEnabled()
        &&!hostInferencePreflightError().isEmpty()){
        const auto stopRevision = m_stopRevision;
        if (!fallBackToBoardDepth() || stopRevision != m_stopRevision) return;
    }
    // A saved video URL cannot bypass a missing or invalid device identity.
    if (!m_deviceError.isEmpty()) {
        failPreviewControl(m_deviceError + " " + tr("Open Settings > Device Manager to review this device."));
        return;
    }
    if(busy()||m_imagingSwitchActive)return;
    const QUrl source(m_streamUrl.trimmed());
    if (!source.isValid() || source.host().isEmpty() || (source.scheme()!=QStringLiteral("rtsp") && source.scheme()!=QStringLiteral("nv12"))) {
        setState(tr("Error"), tr("Enter a valid nv12:// or rtsp:// address"));
        return;
    }
    if (isControlledSource(source,m_device.host)) {
        failPreviewControl(tr("USB connection is unavailable in offline mode."));
        return;
    }
    m_expectedDepthMetadata=QJsonObject();m_expectedCameraStatus=QJsonObject();
    m_waitingForSelectedFrame=false;m_switchFrameTimeout.stop();
    m_userStopped = false;
    if(!m_expectedDepthMetadata.isEmpty()) {m_waitingForSelectedFrame=true;m_switchFrameTimeout.start();}
    beginConnection(true);
}

void RvSessionController::stop()
{
    ++m_stopRevision;
    if (m_destroying) return;
    if (benefitSelected()) { m_benefitNext.clear(); stopBenefit(); return; }
    if (usesDepthSdk()) {
        m_sdk->stop();
        cancelImagingSwitch(tr("Camera is not started"));
        return;
    }
    if (m_userStopped && m_transitioning) return;
    const bool previousTransition = m_transitioning;
    m_transitioning = true;
    const auto transition = qScopeGuard([this, previousTransition] {
        m_transitioning = previousTransition; updateState();
    });
    m_autoStartAttemptedDevice = m_device.id;
    m_userStopped = true;
    setAutomaticConnectionStage(AutomaticConnectionStage::Idle);
    cancelImagingSwitch(tr("Camera is not started"));
    m_recoveryDisplayTimer.stop();
    // Revoke before kill: a queued completion cannot accept a late receipt or
    // revive reception after Stop. Already submitted board configure is not undone.
    m_controlPending = false; m_controlTimeout.stop();
    if (m_previewControl->state() != QProcess::NotRunning) m_previewControl->kill();
    m_switchFrameTimeout.stop();m_waitingForSelectedFrame=false;m_expectedDepthMetadata=QJsonObject();
    m_expectedCameraStatus=QJsonObject();
    emit depthStreamCleared(tr("Camera is not started"));
    m_reconnectTimer.stop();
    stopVlc();
    m_player->stop();
    m_player->setSource(QUrl());
    updateState();
    setProperty("rvMode",m_controlPending?"switching":"stopped");
    setState(tr("Stopped"), tr("Camera is not started"));
    emit stateChanged();
}

void RvSessionController::reconnectNow()
{
    if (benefitSelected()) {
        if (benefitActive()) { m_benefitNext = currentImagingScheme(); stopBenefit(); }
        else startBenefit();
        return;
    }
    if (usesDepthSdk() && !m_userStopped && !m_tunerExclusive) { m_sdk->reconnectNow(); return; }
    start();
}

void RvSessionController::retryConnection()
{
    if (!usesDepthSdk() && !m_destroying && !m_userStopped && !busy() && !controlledSource())
        beginConnection(false);
}

void RvSessionController::beginConnection(bool resetAttempts)
{
    if (m_destroying || m_tunerExclusive || m_userStopped || m_controlPending || m_transitioning) return;
    const auto sourceHost=m_dtofMode>=0?m_device.host:QUrl(m_streamUrl).host();
    if(qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")=="1"&&sourceHost!="localhost"&&!QHostAddress(sourceHost).isLoopback()){
        failPreviewControl(QStringLiteral("Offline test forbids external camera connections"));return;
    }
    m_transitioning = true;
    const auto transition = qScopeGuard([this] { m_transitioning = false; updateState(); });
    m_reconnectTimer.stop();
    stopVlc();
    const quint64 epoch = m_presentationEpoch;
    const auto stillConnecting = [this, epoch] {
        return !m_userStopped && !m_controlPending && epoch == m_presentationEpoch;
    };
    if (!stillConnecting()) return;
    if(m_dtofMode>=0){
        if(!dtofBoardReceipt(m_dtofReceipt,m_dtofMode,m_dtofToken,m_dtofOptions)){failPreviewControl(tr("Candidate confirmation is missing"));return;}
        const bool boardDepth=RvDtofCandidates::isNativeDepth(m_dtofMode)&&!hostHdAssist();
        const auto output=boardDepth?RvDtofBoardStream::Output::BoardDepth:RvDtofBoardStream::Output::RawToF;
        auto* stream=new RvDtofBoardStream(m_dtofReceipt,output,this,m_device.host);m_dtofStream=stream;
        {
            m_rtspStatusReady=false;m_lastEncodedFrame=m_lastRetrievedFrame=0;m_hdVideoSeen=false;m_hdVideoReconnects=0;setProperty("rvVideoReconnectCount",0);
            m_encoderProgressClock.restart();m_hdFrameClock.restart();
            stream->videoProgress=[this,stream](const QJsonObject& meta){
                if(m_dtofStream!=stream||m_userStopped||m_controlPending||(!m_vlc&&!m_hdVideo))return;
                if(hostHdAssist())observeHostHdClock(meta);
                const auto encoded=meta["video_encoded_sequence"].toString().toULongLong(),retrieved=meta["video_retrieved_sequence"].toString().toULongLong();
                if(encoded>quint64(m_lastEncodedFrame)&&retrieved>quint64(m_lastRetrievedFrame)){
                    m_lastEncodedFrame=qint64(encoded);m_lastRetrievedFrame=qint64(retrieved);m_encoderProgressClock.restart();
                    if(!m_rtspStatusReady){if(m_hdVideo)m_rtspDecodeFloor=m_hdVideo->snapshot().sequence;else{std::lock_guard<std::mutex> lock(m_vlc->mutex);m_rtspDecodeFloor=m_vlc->sequence;}m_rtspStatusReady=true;}
                }
            };
        }
        const auto current=[this,stream,epoch]{
            return m_dtofStream==stream&&epoch==m_presentationEpoch&&!m_userStopped&&!m_controlPending;
        };
        const auto publishDepth=[this,current](const QByteArray& bytes,QJsonObject metadata,double age){
            if(!current())return;
            RvCaptureCalibration::annotate(metadata,m_dtofReceipt);
            metadata["source_generation"]=metadata["generation"];metadata["generation"]=double(m_presentationEpoch);
            metadata["calibration_release"]=RvCalibration::Release;
            metadata["sensor_mode"]=RvCaptureContract::sensorMode(m_dtofMode);
            m_nativeDepthExpiry.start(std::max(1,RvCaptureContract::FreshMs-int(std::ceil(age))));
            if(m_waitingForSelectedFrame){m_waitingForSelectedFrame=false;m_switchFrameTimeout.stop();updateState();}
            if(!current())return;
            finishImagingSwitch();
            if(!current())return;
            emit depthFrameReady(bytes,metadata);
            if(!current())return;
            emit depthSnapshotReady(bytes,metadata,QImage());
            if(current()&&m_automaticConnectionStage==AutomaticConnectionStage::WaitingForDepth)
                setAutomaticConnectionStage(AutomaticConnectionStage::Idle);
        };
        stream->rawFrame=[this,current,publishDepth](const RvTofFrame& received,const QByteArray& holeFillRanges){
            if(!current())return;
            auto raw=received;RvCaptureCalibration::annotate(raw.metadata,m_dtofReceipt);
            const auto sensor=m_dtofReceipt["tof_sensor_readback"].toObject();
            if(!sensor.isEmpty())raw.metadata["tof_sensor_readback"]=sensor;
            if(hostHdAssist()){
                if(m_hdNativeFrames.size()==16)m_hdNativeFrames.pop_front();m_hdNativeFrames.push_back(raw);
            }
            setProperty("rvRawTofSequence",raw.metadata["tof_sequence"].toVariant());emit tofFrameReady(raw);
            if(current()&&RvDtofCandidates::isNativeDepth(m_dtofMode)&&!hostHdAssist()){
                QJsonArray filledIndices;
                const auto bytes=raw.radialMetres(holeFillRanges,&filledIndices);if(bytes.isEmpty())return;
                auto metadata=raw.metadata;
                metadata["model"]=RvDtofCandidates::name(m_dtofMode);metadata["width"]=48;metadata["height"]=32;
                metadata["imaging_scheme"]=currentImagingScheme();
                metadata["depth_unit"]="sensor_radial_m_float32";metadata["depth_location"]="native_sensor";
                metadata["native_order"]=true;metadata["interpolation"]=!filledIndices.isEmpty();
                if(!filledIndices.isEmpty())metadata["native_hole_fill_indices"]=filledIndices;
                publishDepth(bytes,metadata,metadata["raw_age_ms"].toDouble());
            }
        };
        stream->error=[this,stream,epoch](const QString& reason){
            if(m_dtofStream!=stream||m_userStopped)return;
            const QPointer<RvDtofBoardStream> alive(stream);
            QTimer::singleShot(0,this,[this,alive,epoch,reason]{
                if(alive&&m_dtofStream==alive&&epoch==m_presentationEpoch&&!m_userStopped)failPreviewControl(reason,true);
            });
        };
        m_connectionClock.restart();m_framesInWindow=0;m_fpsClock.restart();
        m_hdVideo=new RvHdVideoStream(m_device.streamUrl(true));m_hdVideoSequence=0;m_hdOutputSequence=0;
        m_hdVideo->start();m_frameTimer.start();
        setState(tr("Connecting"),tr("Waiting for RV1103 candidate output"));
        if(m_automaticConnectionStage==AutomaticConnectionStage::StartingCapture)
            setAutomaticConnectionStage(AutomaticConnectionStage::WaitingForDepth);
        return;
    }
    if (resetAttempts) { m_reconnectAttempt = 0; m_nextReconnectDelayMs = 1000; }
    m_framesInWindow = 0;
    m_fpsClock.restart();
    m_connectionClock.restart();
    m_lastFrameClock.restart();
    m_player->stop();
    m_player->setSource(QUrl());

    setProperty("rvMode", m_waitingForSelectedFrame ? "switching" : "connecting");
    updateState();
    if (!stillConnecting()) return;
    const QUrl streamUrl(m_streamUrl.trimmed());
    if(isManagedRtsp(streamUrl,m_device.host)) {
        if(m_expectedCameraStatus.isEmpty()){failPreviewControl(tr("Managed camera confirmation is missing; click Start"));return;}
        m_managedRtsp=true;m_rtspStatusReady=false;
        m_lastEncodedFrame=m_expectedCameraStatus["telemetry"].toObject()["frame_id"].toInteger();
        m_lastRetrievedFrame=m_expectedCameraStatus["telemetry"].toObject()["encoder_retrieved_frame_id"].toInteger();
        m_encoderProgressClock.restart();
        m_waitingForSelectedFrame=true;m_switchFrameTimeout.start();updateState();
        if (!stillConnecting()) return;
    }
    if (streamUrl.scheme()==QStringLiteral("nv12")) {
        m_nv12 = new RvCameraStream;
        m_nv12->host = streamUrl.host();
        m_nv12->port = quint16(streamUrl.port(8831));
        m_nv12Sequence = 0;
        m_nv12->start(); m_frameTimer.start();
        setState(tr("Connecting"), tr("NV12: host color conversion and rectification"));
        return;
    }
    if (startVlc(QUrl(m_streamUrl.trimmed()))) {
        setState(tr("Connecting"), QStringLiteral("VLC / TCP / 100 ms"));
        if(m_managedRtsp){m_statusTimer.start();pollManagedStatus();}
        return;
    }
    if(m_managedRtsp){failPreviewControl(tr("VLC 3 with H.265 support is required for the managed camera"));return;}

    QPlaybackOptions options;
    options.setNetworkTimeout(std::chrono::milliseconds(5000));
    options.setProbeSize(128 * 1024);
    options.setPlaybackIntent(QPlaybackOptions::PlaybackIntent::LowLatencyStreaming);
    resetQtPlayer();
    m_player->setPlaybackOptions(options);
    // Qt can remain stalled without emitting a network error. The same timer
    // that polls VLC also bounds Qt's wait for an initial/subsequent real frame.
    m_frameTimer.start();
    m_player->setSource(QUrl(m_streamUrl.trimmed()));
    m_player->play();
    setState(tr("Connecting"), tr("Opening RTSP stream..."));
}

void RvSessionController::scheduleReconnect(const QString &reason)
{
    if (m_destroying || m_tunerExclusive || m_userStopped || m_controlPending || m_reconnectTimer.isActive())
        return;
    cancelImagingSwitch(reason);
    if(m_userStopped)return;
    m_lastReconnectReason=reason;
    const bool previousTransition = m_transitioning;
    m_transitioning = true;
    const auto transition = qScopeGuard([this, previousTransition] {
        m_transitioning = previousTransition; updateState();
    });
    if (m_reconnectAttempt < std::numeric_limits<int>::max()) ++m_reconnectAttempt;
    const int delayMs = m_nextReconnectDelayMs;
    m_nextReconnectDelayMs = std::min(delayMs * 2, 5000);
    m_controlTimeout.stop(); m_switchFrameTimeout.stop();
    m_waitingForSelectedFrame = false;
    m_expectedDepthMetadata = {}; m_expectedCameraStatus = {};
    // Keep only the last displayed pixels during this bounded recovery window.
    // All source metadata, metric arrays and worker epochs are still revoked.
    if (!m_recoveryDisplayTimer.isActive() && (!m_currentMetadata.isEmpty() || property("rvSourceWidth").isValid()))
        m_recoveryDisplayTimer.start();
    stopVlc();
    setAutomaticConnectionStage(AutomaticConnectionStage::Idle);
    const quint64 epoch = m_presentationEpoch;
    if (m_userStopped || m_controlPending) return;
    m_player->stop();
    m_player->setSource(QUrl());
    setProperty("rvMode", "reconnecting");
    setState(tr("Reconnecting"),
             tr("%1; reconnect %2 in %3 ms").arg(reason).arg(m_reconnectAttempt).arg(delayMs));
    if (m_userStopped || m_controlPending || epoch != m_presentationEpoch) return;
    m_reconnectTimer.start(delayMs);
}

void RvSessionController::handleFrame(const QVideoFrame &frame)
{
    if(m_vlc&&m_vlc->output=="qt"){
        if(m_userStopped||m_controlPending||m_transitioning||m_reconnectTimer.isActive()
                ||!frame.isValid())return;
        const qint64 started=RtspVlcBackend::nowNs();
        const QImage image=frame.toImage();
        if(image.isNull())return;
        const qint64 completed=RtspVlcBackend::nowNs();
        std::lock_guard<std::mutex> lock(m_vlc->mutex);
        m_vlc->latest=image;m_vlc->completedNs=completed;m_vlc->outputMs=(completed-started)/1e6;
        m_vlc->copyMs=0;m_vlc->latestPtsUs=frame.startTime();
        if(!m_vlc->sequence){
            m_vlc->firstOutputNs=completed;m_vlc->firstPtsUs=frame.startTime();
            if(qEnvironmentVariable("RV_VIDEO_LATENCY_TEST")=="1")
                qInfo().noquote()<<"RV_QT_FIRST_OUTPUT qpc_ns="<<completed
                    <<" pts_us="<<frame.startTime()<<" open_to_output_ms="<<(completed-m_vlc->openNs)/1e6
                    <<" probe_bytes="<<m_vlc->probeBytes;
        }
        ++m_vlc->sequence;
        return; // the managed presenter applies all source checks.
    }
    if (m_userStopped || m_controlPending || m_transitioning || m_reconnectTimer.isActive() || m_vlc || m_nv12)
        return;
    const quint64 epoch = m_presentationEpoch;
    // Qt emits an empty frame when its video output is cleared.
    if (!frame.isValid() || !frame.size().isValid() || frame.size().isEmpty()) {
        clearCurrentFrame(tr("Disconnected / No data"));
        return;
    }
    const QImage image = cameraInCalibrationFrame(frame.toImage());
    if (image.isNull()) {
        clearCurrentFrame(tr("Disconnected / No data"));
        return;
    }
    m_recoveryDisplayTimer.stop();
    emit cameraFrameReady(image);
    if (m_userStopped || m_controlPending || epoch != m_presentationEpoch) return;
    m_lastFrameClock.restart();
    m_nextReconnectDelayMs = 1000;
    setState(tr("Playing"), tr("Low-latency RTSP video"));
    if (m_userStopped || m_controlPending || epoch != m_presentationEpoch) return;
    setProperty("rvSourceWidth", image.width());setProperty("rvSourceHeight", image.height());
    setProperty("rvPresentedFrames", property("rvPresentedFrames").toULongLong() + 1);
    ++m_framesInWindow;
    const qint64 elapsed = m_fpsClock.elapsed();
    if (elapsed >= 1000) {
        m_videoFps = m_framesInWindow * 1000.0 / elapsed;
        m_framesInWindow = 0;
        m_fpsClock.restart();
        emit stateChanged();
    }
}

bool RvSessionController::startVlc(const QUrl &source)
{
    // HD uses Qt/FFmpeg low-latency playback. The prior VLC path remains
    // available via the process-local RV_RTSP_OUTPUT=vmem override.
    // Both receivers feed the same bounded mailbox; only the existing generation,
    // VENC progress gate and freshness watchdog authorize presentation.
    if(RvDtofCandidates::supports(m_dtofMode)&&qEnvironmentVariable("RV_RTSP_OUTPUT")!="vmem"){
        auto backend=std::make_unique<RtspVlcBackend>();
        backend->managedCamera=true;backend->output="qt";backend->cacheMs=-1;backend->threads=-1;
        backend->transport="qt_ffmpeg_default";
        resetQtPlayer();
        QPlaybackOptions options;
        options.setNetworkTimeout(std::chrono::milliseconds(5000));
        bool probeOk=false;
        const int probe=qEnvironmentVariableIntValue("RV_RTSP_QT_PROBE_BYTES",&probeOk);
        if(probeOk&&probe>=32&&probe<=1048576)backend->probeBytes=probe;
        // This fixed managed stream already advertises H.265 parameters in SDP.
        // A larger probe consumes initial packets; Qt anchors playback at zero
        // after probing, retaining that PTS gap as steady live latency.
        // Keep receipt/dimension/freshness validation before any presentation.
        options.setProbeSize(backend->probeBytes);
        options.setPlaybackIntent(QPlaybackOptions::PlaybackIntent::LowLatencyStreaming);
        m_player->setPlaybackOptions(options);
        m_vlc=backend.release();
        m_lastFrameClock.restart();m_frameTimer.start();
        m_vlc->openNs=RtspVlcBackend::nowNs();
        m_player->setSource(source);m_player->play();
        return true;
    }
    // Optional A/B comparison without changing the project or persistent settings.
    if (qEnvironmentVariable("RTSP_CAMERA_BACKEND").compare(QStringLiteral("qt"), Qt::CaseInsensitive) == 0)
        return false;
    const QStringList directories=(m_managedRtsp||RvDtofCandidates::supports(m_dtofMode))?QStringList{m_managedVlcDirectory}:vlcDirectories();
    for (const auto &directory : directories) {
        if (directory.isEmpty()) continue;
        auto backend = std::make_unique<RtspVlcBackend>();
        if (!backend->load(directory)) continue;
        backend->managedCamera=m_managedRtsp||RvDtofCandidates::supports(m_dtofMode);
        const char *args[] = {"--no-audio", "--no-video-title-show", "--avcodec-hw=none"};
        backend->instance = backend->create(3, args);
        if (!backend->instance) continue;
        void *media = backend->mediaNew(backend->instance, source.toEncoded().constData());
        if (!media) continue;
        // Session-local A/B overrides; invalid values fail back to tested defaults.
        bool cacheOk=false, threadsOk=false;
        const int cache=qEnvironmentVariableIntValue("RV_RTSP_NETWORK_CACHING_MS",&cacheOk);
        const int threads=qEnvironmentVariableIntValue("RV_RTSP_AVCODEC_THREADS",&threadsOk);
        if(cacheOk&&cache>=0&&cache<=1000)backend->cacheMs=cache;
        if(threadsOk&&threads>=1&&threads<=8)backend->threads=threads;
        if(qEnvironmentVariable("RV_RTSP_TRANSPORT")=="udp")backend->transport="udp";
        backend->mediaOption(media,backend->transport=="tcp"?":rtsp-tcp":":no-rtsp-tcp");
        const QByteArray cacheOption=":network-caching="+QByteArray::number(backend->cacheMs);
        const QByteArray threadOption=":avcodec-threads="+QByteArray::number(backend->threads);
        backend->mediaOption(media,cacheOption.constData());backend->mediaOption(media,threadOption.constData());
        for(const char* option:{":clock-jitter=0",":clock-synchro=0",":drop-late-frames",":skip-frames"})
            backend->mediaOption(media,option);
        backend->player = backend->playerNew(media);
        backend->mediaRelease(media);
        if (!backend->player) continue;
        backend->callbacks(backend->player, RtspVlcBackend::lock, RtspVlcBackend::unlock,
                           RtspVlcBackend::display, backend.get());
        backend->formatCallbacks(backend->player, RtspVlcBackend::format, nullptr);
        if (backend->play(backend->player) != 0) continue;
        m_vlc = backend.release();
        m_lastFrameClock.restart();
        m_frameTimer.start();
        return true;
    }
    return false; // Qt Multimedia remains usable when VLC 3 is unavailable.
}

bool RvSessionController::prepareManagedVlc()
{
    m_managedVlcDirectory.clear();
    if(qEnvironmentVariable("RTSP_CAMERA_BACKEND").compare("qt",Qt::CaseInsensitive)==0)return false;
    for(const auto &directory:vlcDirectories()) {
        const QDir root(directory);
        if(!QFileInfo::exists(root.filePath("plugins/codec/libavcodec_plugin.dll"))
                ||!QFileInfo::exists(root.filePath("plugins/access/liblive555_plugin.dll")))continue;
        auto backend=std::make_unique<RtspVlcBackend>();
        if(!backend->load(directory))continue;
        qputenv("VLC_PLUGIN_PATH",root.filePath("plugins").toLocal8Bit());
        const char *args[]={"--no-audio","--no-video-title-show","--avcodec-hw=none"};
        backend->instance=backend->create(3,args);
        if(!backend->instance)continue;
        m_managedVlcDirectory=directory;
        return true;
    }
    return false;
}

void RvSessionController::stopManagedStatus()
{
    ++m_statusEpoch;
    m_statusTimer.stop();
    m_managedRtsp=false;m_rtspStatusReady=false;m_rtspDecodeFloor=0;
    if(m_statusReply) {
        auto *reply=m_statusReply.data();m_statusReply=nullptr;
        reply->abort();reply->deleteLater();
    }
}

void RvSessionController::pollManagedStatus()
{
    if(!m_managedRtsp||m_userStopped||m_statusReply||!m_vlc)return;
    QUrl endpoint;endpoint.setScheme("http");endpoint.setHost(m_device.host);endpoint.setPort(8837);endpoint.setPath("/status");
    QNetworkRequest request(endpoint);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,QNetworkRequest::AlwaysNetwork);
    request.setRawHeader("Cache-Control","no-cache");
    request.setTransferTimeout(2000);
    auto *reply=m_statusNetwork->get(request);
    reply->setReadBufferSize(65537);
    m_statusReply=reply;
    const quint64 epoch=m_statusEpoch;
    connect(reply,&QNetworkReply::readyRead,reply,[reply]{if(reply->bytesAvailable()>65536)reply->abort();});
    connect(reply,&QNetworkReply::finished,this,[this,reply,epoch]{
        reply->deleteLater();
        if(epoch!=m_statusEpoch)return;
        m_statusReply=nullptr;
        if(!m_managedRtsp||m_userStopped||!m_vlc)return;
        const auto body=reply->readAll();
        QJsonParseError parse;
        const auto document=QJsonDocument::fromJson(body,&parse);
        const auto status=document.object();
        const auto service=status["service"].toObject();
        const auto expected=m_expectedCameraStatus["service"].toObject();
        const bool valid=reply->error()==QNetworkReply::NoError
            && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()==200
            && body.size()<=65536 && parse.error==QJsonParseError::NoError && document.isObject()
            && validRtspStatus(status) && status["boot_id"]==m_expectedCameraStatus["boot_id"]
            && service["model"]==expected["model"]
            && sessionGeneration(service["generation"])==sessionGeneration(expected["generation"]);
        if(!valid){failPreviewControl(tr("Managed camera status changed or became unavailable"), true);return;}
        const auto frame=status["telemetry"].toObject()["encoded_frame_id"].toInteger();
        const auto retrieved=status["telemetry"].toObject()["encoder_retrieved_frame_id"].toInteger();
        const bool progressed=frame>m_lastEncodedFrame && retrieved>m_lastRetrievedFrame;
        if(frame<m_lastEncodedFrame || retrieved<m_lastRetrievedFrame
                || (!progressed&&m_encoderProgressClock.elapsed()>=3000)) {
            failPreviewControl(tr("Managed camera encoder progress stopped; check board status"), true);return;
        }
        if(progressed) {
            m_lastEncodedFrame=frame;m_lastRetrievedFrame=retrieved;m_encoderProgressClock.restart();
            if(!m_rtspStatusReady) {
                std::lock_guard<std::mutex> guard(m_vlc->mutex);
                m_rtspDecodeFloor=m_vlc->sequence;
                m_rtspStatusReady=true;
            }
        }
    });
}

void RvSessionController::stopVlc(bool retainBoardReceiver)
{
    ++m_presentationEpoch;
    m_hdVideoSeen=false;
    stopManagedStatus();
    m_frameTimer.stop();
    // Detach ownership before deleting or notifying: direct observers can Stop
    // again without touching either receiver while its destructor is running.
    auto *nv12 = m_nv12; m_nv12 = nullptr;
    auto *hdVideo=m_hdVideo;m_hdVideo=nullptr;delete hdVideo;
    auto *vlc = m_vlc; m_vlc = nullptr;
    if(vlc&&vlc->output=="qt"){m_player->stop();m_player->setSource(QUrl());}
    auto* dtof=m_dtofStream;m_dtofStream=nullptr;
    if(retainBoardReceiver&&dtof){
        auto *previous=m_retiringDtofStream.data();m_retiringDtofStream=dtof;
        if(previous!=dtof)delete previous;
    }else{
        auto *previous=m_retiringDtofStream.data();m_retiringDtofStream=nullptr;
        delete dtof;if(previous!=dtof)delete previous;
    }
    delete nv12;
    delete vlc;
    clearCurrentFrame(tr("Disconnected / No data"));
}

// Only describe observations from the current session. These times are local
// arrivals, unrelated to the board timestamps used for SYN1 matching.
QString RvSessionController::PairHealth::expiredReason(qint64 now,bool synced) const
{
    const auto recent=[now](qint64 t){return t>0 && t<=now && now-t<500000000;};
    if (synced && !recent(tof)) return "sync_gap";
    if (!recent(rgb) && !recent(tof)) return "both_gap";
    if (!recent(tof)) return "tof_gap";
    if (warning>0 && !HostTofWarnings::accepted(warning) && !recent(acceptedTof)) return "tof_warning";
    if (!recent(rgb)) return "rgb_gap";
    return recent(pair) ? "result_gap" : "pair_gap";
}

QString RvSessionController::expiredAssistMessage() const
{
    const auto *p=Fusion640::find(m_hostAssistScheme);
    if (!p || !p->depthor() || !m_sdk)
        return tr("Host assisted depth expired; waiting for a new reliable frame");
    const auto why=m_pairHealth.expiredReason(RvHdVideoStream::nowNs(),m_sdk->activeSyncHz()!=0);
    if (why=="sync_gap") return tr("Depth expired · No new SDK sync group. Waiting for RGB and ToF.");
    if (why=="both_gap") return tr("Depth expired · Neither RGB nor ToF is arriving.");
    if (why=="tof_gap") return tr("Depth expired · No new ToF frame.");
    if (why=="rgb_gap") return tr("Depth expired · No new RGB frame.");
    if (why=="tof_warning") return tr("Depth expired · ToF warning 0x%1. Try moving the object back.").arg(m_pairHealth.warning,2,16,QChar('0'));
    if (why=="result_gap") return tr("Depth expired · New pairs arrived but no fresh inference result.");
    return tr("Depth expired · RGB and ToF are arriving without an eligible pair.");
}

void RvSessionController::clearCurrentFrame(const QString &reason)
{
    m_pairHealth={};
    if(m_hdPreparer)m_hdPreparer->cancel();
    m_videoFps = 0;
    m_nativeDepthExpiry.stop();m_assistExpiry.stop();
    if(m_assist)m_assist->cancel(reason);
    m_lastAssistFrame=0;
    m_currentMetadata = {};
    m_hdNativeFrames.clear();
    m_hdRealtimeOffsetNs=m_hdBoardSampleNs=m_hdSampleReceivedNs=0;m_hdClockSamples=0;
    m_depthInfoText.clear();
    for(const auto* name:{"rvDepthMetadata","rvModel","rvFrameId","rvGeneration","rvWidth","rvRawTofSequence","rvRgbSequence",
            "rvTransport","rvIdentitySource","rvBootId","rvSourceWidth","rvSourceHeight",
            "rvDecodedSequence","rvEncodedSequence","rvFirstFrameMs","rvReconnectCount"})setProperty(name,QVariant());
    if (!m_destroying) {
        emit depthStreamCleared(reason);
        emit streamCleared();
    }
}

bool RvSessionController::reconnectHostHdVideo()
{
    // An RTSP decoder can join before parameter sets/IDR arrive. Renew only
    // that receiver once; retain native capture and the board generation.
    if(!RvDtofCandidates::supports(m_dtofMode)||!m_dtofStream||m_hdVideoReconnects>=1||m_encoderProgressClock.elapsed()>=3000)return false;
    if(m_hdPreparer)m_hdPreparer->cancel();
    ++m_hdVideoReconnects;setProperty("rvVideoReconnectCount",m_hdVideoReconnects);
    if(m_hdVideo){auto *old=m_hdVideo;m_hdVideo=nullptr;delete old;
        m_hdVideo=new RvHdVideoStream(m_device.streamUrl(true));m_hdVideoSequence=0;
        m_hdVideoSeen=false;m_rtspStatusReady=false;m_hdFrameClock.restart();m_hdVideo->start();return true;}
    auto* old=m_vlc;m_vlc=nullptr;delete old;
    m_hdVideoSeen=false;m_rtspStatusReady=false;m_hdFrameClock.restart();
    return startVlc(QUrl(m_device.streamUrl(true)));
}

void RvSessionController::observeHostHdClock(const QJsonObject &m)
{
    bool validReal=false,validMono=false;
    const auto real=m["server_realtime_ns"].toString().toLongLong(&validReal);
    const auto mono=m["server_monotonic_ns"].toString().toLongLong(&validMono);
    if(!validReal||!validMono||real<=0||mono<=0||m["boot_id"]!=m_dtofReceipt["boot_id"]||m["generation"]!=m_dtofToken){
        m_hdClockSamples=0;m_hdNativeFrames.clear();return;
    }
    if(mono<=m_hdBoardSampleNs)return;
    const auto offset=real-mono;
    // RTCP and the native ToF timestamps originate on this board. A wall-clock
    // step invalidates the mapping; require two fresh, stable samples again.
    if(m_hdClockSamples&&std::abs(offset-m_hdRealtimeOffsetNs)>1000000LL){m_hdClockSamples=0;m_hdNativeFrames.clear();}
    m_hdRealtimeOffsetNs=offset;m_hdBoardSampleNs=mono;m_hdSampleReceivedNs=RvHdVideoStream::nowNs();
    m_hdClockSamples=std::min(m_hdClockSamples+1,1000000);
}

bool RvSessionController::testHostHdPreparation()
{
    QImage rgb(2304,1296,QImage::Format_RGB888);
    rgb.fill(qRgb(13,127,241));
    HdPreparer preparer(this);
    preparer.submit({rgb,{{"frame_id",1},{"tof_sequence",31}},QByteArray("old"),1,RvHdVideoStream::nowNs()});
    preparer.cancel();
    preparer.submit({rgb,{{"frame_id",2},{"tof_sequence",32},{"assist_host_model",RvCameraView::DepthPro2Model}},
        QByteArray("new"),2,RvHdVideoStream::nowNs()});
    const auto expected=RvCameraStream::prepareHostDepthInput(rgb);
    QElapsedTimer timeout;timeout.start();
    while(timeout.elapsed()<3000){
        if(const auto result=preparer.take())
            return result->error.isEmpty()&&result->input.epoch==2&&result->input.source["frame_id"]==2
                &&result->input.source["tof_sequence"]==32&&result->input.native=="new"
                &&result->preview==expected&&result->planar==RvAssistDepth::preparePlanarInput(expected);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

const RvTofFrame *RvSessionController::pairedHostTof(qint64 rgbNs,qint64 now) const
{
    constexpr qint64 limitNs=qint64((RvTofFrame::FreshRgbPairBudgetMs-RvTofFrame::PairClockUncertaintyMs)*1e6);
    const auto boardNow=m_hdBoardSampleNs+now-m_hdSampleReceivedNs;
    const RvTofFrame *selected=nullptr;
    qint64 latestTimestamp=0;
    for(const auto &raw:m_hdNativeFrames){
        const auto &m=raw.metadata;
        const auto tofNs=m["tof_timestamp_ns"].toInteger();
        const auto delta=std::abs(rgbNs-tofNs);
        if(delta>limitNs||tofNs<=0||boardNow-tofNs>1000000000LL||tofNs-boardNow>200000000LL
            ||m["boot_id"]!=m_dtofReceipt["boot_id"]||m["generation"]!=m_dtofToken
            ||m["dtof_fov_correction"].toInt(-1)!=m_device.fov()||!HostTofWarnings::accepted(m["tof_warning_flags"])||!raw.isValid())
            continue;
        if(tofNs>latestTimestamp){
            selected=&raw;
            latestTimestamp=tofNs;
        }
    }
    return selected;
}

void RvSessionController::prepareHostHdFrame(const QImage &image,const QJsonObject &source,quint64 epoch,const QByteArray &native,
                                             const QVector<RvTofFrame::SensorPoint> &xyz)
{
    if(!m_hdPreparer)m_hdPreparer=std::make_unique<HdPreparer>(this);
    const auto now=RvHdVideoStream::nowNs();auto paired=source;
    paired["assist_host_model"]=assistHostModel();
    paired["imaging_scheme"]=currentImagingScheme();
    if (const auto *p=Fusion640::find(assistHostModel())) {
        const bool adjusted=fusionUnitEnabled() && paired.value("sensor_fov_correction")==14;
        const auto w=adjusted?Fusion640::OverlapWindow:QPoint{};
        const auto shift=p->limit==1?m_fusionView.nearPx:m_fusionView.reachPx;
        paired["fusion_window_xy_px"]=Fusion640::xy(w);
        paired["rectify_map_sha256"]=Fusion640::mapFor(w);
        paired["fusion_alignment"]=adjusted?"local_edge_fit":"sdk_reference";
        paired["fusion_unit_offset_px"]=Fusion640::xy(adjusted?shift:QPoint{});
        paired[Fusion640::Manual]=Fusion640::xy(tofProjectionOffset());
        if (adjusted) paired["fusion_unit_sha256"]=m_fusionView.digest;
        m_currentMetadata=paired;
    }
    m_pairHealth.pair=now;
    paired["host_pair_enqueued_ms"]=double(now/1000000);
    m_hdPreparer->submit({image,paired,native,epoch,now,0,xyz});
}
void RvSessionController::takeHostHdPrepared()
{
    if(!m_hdPreparer)return;
    auto result=m_hdPreparer->take();
    if(!result||m_destroying||m_userStopped||m_controlPending||m_transitioning||!m_assist
        ||!assistDepthEnabled()||!hostHdAssist()||result->input.epoch!=m_presentationEpoch
        ||result->input.source["assist_experiment"]!=assistExperiment()
        ||result->input.source["source_generation"]!=m_dtofToken
        ||(result->input.source["source_protocol"]=="SYN1"
            ? !fusion640Selected() || result->input.source["sdk_session_epoch"]!=qint64(m_sdkEpoch)
                || !Fusion640::synchronizedPair(result->input.source)
            : result->input.source.value("boot_id")!=m_dtofReceipt.value("boot_id"))
        ||result->input.source["assist_host_model"]!=assistHostModel())return;
    if(!result->error.isEmpty()){failPreviewControl(result->error);return;}
    m_assist->submitHd(result->preview,result->input.source,result->input.epoch,result->input.native,result->planar,result->input.xyz);
}

void RvSessionController::presentHostHdVideo()
{
    if(!m_hdVideo||!m_dtofStream||m_userStopped||m_controlPending||m_transitioning)return;
    if(m_encoderProgressClock.elapsed()>=3000){failPreviewControl(tr("Managed camera encoder progress stopped; check board status"),true);return;}
    auto s=m_hdVideo->snapshot();
    if(!s.error.isEmpty()){if(!reconnectHostHdVideo())failPreviewControl(s.error,true);return;}
    if(s.sequence==m_hdVideoSequence||s.image.isNull()){
        if(m_hdFrameClock.elapsed()>(m_hdVideoSeen?3000:15000)&&!reconnectHostHdVideo())failPreviewControl(tr("The stream is temporarily unavailable"),true);
        return;
    }
    m_hdVideoSequence=s.sequence;
    if(!m_rtspStatusReady||s.sequence<=m_rtspDecodeFloor)return;
    s.image=cameraInCalibrationFrame(s.image);
    const auto sourceSequence=++m_hdOutputSequence;
    m_hdVideoSeen=true;m_hdFrameClock.restart();m_lastFrameClock.restart();
    if(m_waitingForSelectedFrame){m_waitingForSelectedFrame=false;m_switchFrameTimeout.stop();updateState();}
    setProperty("rvMode","host_hd");setProperty("rvTransport","rtsp_h265+lsg2");
    setProperty("rvIdentitySource","lsg2_receipt_and_venc_progress");setProperty("rvBootId",m_dtofReceipt["boot_id"].toString());
    setProperty("rvGeneration",m_dtofToken);setProperty("rvModel","Native");setProperty("rvWidth",2304);
    setProperty("rvSourceWidth",2304);setProperty("rvSourceHeight",1296);setProperty("rvDecodedSequence",s.sequence);
    setProperty("rvEncodedSequence",m_lastEncodedFrame);setProperty("rvPresentedFrames",property("rvPresentedFrames").toULongLong()+1);
    const auto epoch=m_presentationEpoch;emit cameraFrameReady(s.image);
    if(m_userStopped||epoch!=m_presentationEpoch)return;
    if(!hostHdAssist()||!assistDepthEnabled()){
        if(!m_waitingForSelectedFrame)
            setState(tr("Playing"),tr("H.265 video and native 48x32 ToF"));
        ++m_framesInWindow;
        if(m_fpsClock.elapsed()>=1000){m_videoFps=m_framesInWindow*1000.0/m_fpsClock.elapsed();
            m_framesInWindow=0;m_fpsClock.restart();emit stateChanged();}
        return;
    }
    try{
        const auto model=assistHostModel();
        const auto &view=RvCameraView::profile(model);
        const auto &calibration=RvCameraStream::hdVgaCalibration();
        RvCameraStream::require(calibration.sha256()==view.mapSha,"HD model calibration fingerprint mismatch");
        QJsonObject source{{"source_protocol","HDA1"},{"source_transport","rtsp_h265"},
            {"source_rgb_width",2304},{"source_rgb_height",1296},{"rgb_width",view.inputWidth},{"rgb_height",view.inputHeight},
            {"camera_mount_rotation_degrees",m_device.cameraMountRotation},{"camera_coordinate_frame","calibrated_reference"},
            {"model","Native"},{"work_mode","host_rgb"},{"dtof_present",false},{"assist_experiment",assistExperiment()},
            {"generation",double(epoch)},{"generation_source","host_presentation_epoch"},{"source_generation",m_dtofToken},
            {"source_candidate_mode",m_dtofMode},{"source_engine",RvCaptureContract::NativeEngine},{"boot_id",m_dtofReceipt["boot_id"]},
            {"frame_id",double(sourceSequence)},{"video_decoder_sequence",double(s.sequence)},{"host_decoded_monotonic_ns",double(s.receivedNs)},
            {"rectify_map_sha256",QLatin1String(view.mapSha)},{"width",0},{"height",0},{"video_pts_us",double(s.ptsUs)},
            {"video_producer_realtime_us",QString::number(s.producerRealtimeUs)},{"assist_camera_profile","wide"},
            {"assist_tof_fov_correction",m_device.fov()}};
        RvCaptureCalibration::annotate(source,m_dtofReceipt);
        QByteArray samples;
        const auto now=RvHdVideoStream::nowNs();
        if(s.producerRealtimeUs>0&&m_hdClockSamples>=2&&now-m_hdSampleReceivedNs<1500000000LL){
            const qint64 rgbNs=s.producerRealtimeUs*1000-m_hdRealtimeOffsetNs;
            const auto *matched=rgbNs>0&&std::abs(rgbNs-m_hdBoardSampleNs)<2000000000LL?pairedHostTof(rgbNs,now):nullptr;
            if(matched){
                const auto &m=matched->metadata;
                for(const auto *key:{"tof_sequence","tof_timestamp_ns","tof_reused","dtof_width","dtof_height","dtof_bytes","dtof_format",
                        "dtof_range_unit","dtof_source","dtof_coordinate","dtof_fov_correction","tof_warning_flags"})source[key]=m[key];
                source["work_mode"]="rgb_tof";source["dtof_present"]=true;source["rgb_timestamp_ns"]=double(rgbNs);
                source["pair_delta_ms"]=(m["tof_timestamp_ns"].toInteger()-rgbNs)/1e6;
                source["pair_clock_uncertainty_ms"]=RvTofFrame::PairClockUncertaintyMs;
                source["pair_clock_source"]="rtcp_prft_board_realtime_monotonic";
                source["pairing_policy"]=RvTofFrame::FreshRgbReusePolicy;
                source["measurement_age_at_pair_ms"]=std::max(0.,(m_hdBoardSampleNs+now-m_hdSampleReceivedNs-m["tof_timestamp_ns"].toInteger())/1e6);
                samples=matched->samples;
            }
        }
        m_currentMetadata=source;setProperty("rvFrameId",sourceSequence);
        prepareHostHdFrame(s.image,source,epoch,samples);
    }catch(const std::exception &error){failPreviewControl(QString::fromUtf8(error.what()));return;}
    if(m_userStopped||epoch!=m_presentationEpoch)return;
    setState(tr("Playing"),tr("H.265 video and host inference"));
    ++m_framesInWindow;
    if(m_fpsClock.elapsed()>=1000){m_videoFps = m_framesInWindow * 1000.0 / m_fpsClock.elapsed();
        m_framesInWindow=0;m_fpsClock.restart();emit stateChanged();}
}

void RvSessionController::presentVlcFrame()
{
    // Poll the bounded latest-frame mailbox promptly without duplicating
    // inputs or creating a catch-up queue.
    const int pollMs=(hostHdAssist()&&assistDepthEnabled()&&RvCameraView::profile(assistHostModel()).networkProfile?5:15);
    if(m_frameTimer.interval()!=pollMs)m_frameTimer.setInterval(pollMs);
    if (m_userStopped || m_controlPending || m_transitioning) return;
    if(RvDtofCandidates::supports(m_dtofMode)){presentHostHdVideo();return;}
    const quint64 epoch = m_presentationEpoch;
    const auto stillCurrent = [this, epoch] {
        return !m_userStopped && !m_controlPending && epoch == m_presentationEpoch;
    };
    if (m_nv12) {
        auto snap=m_nv12->snapshot();
        snap.image=cameraInCalibrationFrame(snap.image);
        snap.metadata["camera_mount_rotation_degrees"]=m_device.cameraMountRotation;
        if (snap.sequence==m_nv12Sequence) return;
        m_nv12Sequence=snap.sequence;
        // The bounded mailbox may already contain a recovered frame when the
        // GUI polls, hiding the intermediate empty snapshot. Still renew the
        // managed receipt after any transport/processing failure.
        if (controlledSource() && snap.reconnects > 0) {
            scheduleReconnect(snap.image.isNull() ? snap.status : tr("The stream is temporarily unavailable"));
            return;
        }
        if(controlledSource()&&snap.tof.isValid()) {
            const auto fov=snap.tof.metadata.contains("dtof_fov_correction")?snap.tof.metadata["dtof_fov_correction"]:snap.tof.metadata["tof_fov_correction"];
            if(fov.toInt(-1)!=m_device.fov()){failPreviewControl(tr("Device FOV does not match the selected calibration."));return;}
        }
        if(snap.image.width()==2304){failPreviewControl(tr("Uncompressed 2304 camera frames are no longer supported; select H.265 camera mode"));return;}
        if (snap.image.isNull()) {
            if (controlledSource()) {
                scheduleReconnect(snap.status);
                return;
            }
            clearCurrentFrame(snap.status);
            if (!stillCurrent()) return;
            setState(tr("Reconnecting"), snap.status);
            return;
        }
        if(!m_expectedDepthMetadata.isEmpty()&&!selectedFrameMatches(snap.metadata,m_expectedDepthMetadata)){
            if (!m_waitingForSelectedFrame && controlledSource()) {
                scheduleReconnect(tr("Waiting for selected model frames..."));
                return;
            }
            if(!m_waitingForSelectedFrame){m_waitingForSelectedFrame=true;m_switchFrameTimeout.start();updateState();}
            if (!stillCurrent()) return;
            clearCurrentFrame(tr("Waiting for selected model frames..."));
            if (!stillCurrent()) return;
            setProperty("rvMode","switching");setState(tr("Connecting"),tr("Waiting for selected model frames..."));return;
        }
        if(m_waitingForSelectedFrame){m_waitingForSelectedFrame=false;m_switchFrameTimeout.stop();}
        m_lastFrameClock.restart();
        m_nextReconnectDelayMs = 1000;
        syncConfiguration(snap.metadata);
        if (!stillCurrent()) return;
        m_currentMetadata = snap.metadata;
        m_depthInfoText = (QString("%1 | %2 x %3 | %4").arg(snap.metadata["depth_location"].toString("none")).arg(snap.metadata["width"].toInt()).arg(snap.metadata["height"].toInt()).arg(snap.metadata["depth_method"].toString("none"))+m_depthConfigError);
        setProperty("rvDepthMetadata",snap.metadata.toVariantMap());setProperty("rvReceived",snap.received);setProperty("rvPostDropped",snap.dropped);
        const bool cameraOnly=snap.metadata["work_mode"]=="camera_only";
        if (!assistDepthEnabled()) m_recoveryDisplayTimer.stop();
        setProperty("rvMode",cameraOnly?"camera_only":"rgb_tof");
        setProperty("rvFrameId",snap.metadata["frame_id"].toDouble());setProperty("rvGeneration",snap.metadata["generation"].toDouble());
        setProperty("rvModel",snap.metadata["model"].toString());setProperty("rvWidth",snap.image.width());
        setProperty("rvTransport","nv12");setProperty("rvIdentitySource","can_packet");
        setProperty("rvSourceWidth",snap.image.width());setProperty("rvSourceHeight",snap.image.height());
        setProperty("rvReconnectCount",qulonglong(m_reconnectAttempt) + qulonglong(snap.reconnects));
        setProperty("rvPresentedFrames",property("rvPresentedFrames").toULongLong()+1);
        emit cameraFrameReady(snap.image);
        if (!stillCurrent()) return;
        setState(tr("Playing"), tr("NV12: host color conversion and rectification"));
        if (!stillCurrent()) return;
        ++m_framesInWindow;
        if(m_fpsClock.elapsed()>=1000) {
            m_videoFps = m_framesInWindow * 1000.0 / m_fpsClock.elapsed();
            m_framesInWindow=0; m_fpsClock.restart();
            emit stateChanged();
        }
        if (!stillCurrent()) return;
        if(cameraOnly)emit depthStreamCleared(tr("Camera-only mode; depth inference paused"));
        else {
            // Native capture publishes no inferred-depth snapshot.
            if (!snap.depth.isEmpty()) emit depthSnapshotReady(snap.depth,snap.metadata,snap.image);
            if(stillCurrent()&&!m_waitingForSelectedFrame)emit tofFrameReady(snap.tof);
            if(stillCurrent()&&!m_waitingForSelectedFrame&&!snap.depth.isEmpty())emit depthFrameReady(snap.depth,snap.metadata);

        }
        return;
    }
    if (!m_vlc) {
        if (m_lastFrameClock.isValid() && m_lastFrameClock.elapsed() >= 10000)
            scheduleReconnect(tr("The stream is temporarily unavailable"));
        return;
    }
    QImage frame;
    quint64 decodedSequence=0;
    {
        std::lock_guard<std::mutex> guard(m_vlc->mutex);
        if (m_vlc->presented != m_vlc->sequence) {
            frame = m_vlc->latest;
            m_vlc->presented = m_vlc->sequence;
            decodedSequence=m_vlc->sequence;
        }
    }
    if(m_managedRtsp && !frame.isNull()) {
        if(frame.size()!=QSize(2304,1296)){failPreviewControl(tr("Managed H.265 source dimensions do not match 2304 x 1296"));return;}
        if(!m_rtspStatusReady || decodedSequence<=m_rtspDecodeFloor)return;
        if(m_waitingForSelectedFrame){m_waitingForSelectedFrame=false;m_switchFrameTimeout.stop();updateState();}
        if (!stillCurrent()) return;
        const auto service=m_expectedCameraStatus["service"].toObject();
        setProperty("rvMode","camera_only");setProperty("rvTransport","rtsp");
        setProperty("rvIdentitySource","control_receipt_and_http_status");
        setProperty("rvModel",service["model"].toString());setProperty("rvGeneration",sessionGeneration(service["generation"]));
        setProperty("rvBootId",m_expectedCameraStatus["boot_id"].toString());
        setProperty("rvEncodedSequence",m_lastEncodedFrame);
        // The decoded sequence identifies a host RGB frame, never a CAN/ToF pair.
        m_depthInfoText=tr("Camera-only mode; depth inference paused");
    }
    if (frame.isNull()) {
        // Keep the selected-first-frame deadline absolute for this connection;
        // reconnecting before it expires would indefinitely restart that timer.
        if(m_managedRtsp&&m_waitingForSelectedFrame)return;
        if (m_lastFrameClock.elapsed() > (m_managedRtsp?3000:10000))
            scheduleReconnect(tr("The stream is temporarily unavailable"));
        return;
    }
    m_lastFrameClock.restart();
    m_nextReconnectDelayMs = 1000;
    setProperty("rvSourceWidth",frame.width());setProperty("rvSourceHeight",frame.height());
    setProperty("rvWidth",frame.width());setProperty("rvDecodedSequence",decodedSequence);
    setProperty("rvReconnectCount",m_reconnectAttempt);
    if(!property("rvFirstFrameMs").isValid())setProperty("rvFirstFrameMs",m_connectionClock.elapsed());
    setProperty("rvPresentedFrames",property("rvPresentedFrames").toULongLong()+1);
    m_recoveryDisplayTimer.stop();
    frame=cameraInCalibrationFrame(frame);
    emit cameraFrameReady(frame);
    if (!stillCurrent()) return;
    setState(tr("Playing"),QStringLiteral("VLC / TCP / 100 ms"));
    if (!stillCurrent()) return;
    ++m_framesInWindow;
    if (m_fpsClock.elapsed() >= 1000) {
        m_videoFps = m_framesInWindow * 1000.0 / m_fpsClock.elapsed();
        m_framesInWindow = 0;
        m_fpsClock.restart();
        emit stateChanged();
    }
}
