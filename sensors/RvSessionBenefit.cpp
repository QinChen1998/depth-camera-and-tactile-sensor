#include "RvSessionController.h"
#include "DepthSdkClient.h"
#include "RvAssistDepth.h"
#include "RvCameraView.h"
#include "../AppEdition.h"
#include "../tools/rv_capture/StatusPolicy.h"
#include "../RuntimeDiscovery.h"
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QProcess>
#include <QtCore/QUuid>
#include <QtCore/qt_windows.h>
#include <utility>
#include <chrono>

namespace {
const QString experimentRoot = QStringLiteral("F:/Datasets/TMF8829_DualSNR_Split_20261214");
QString interpreter() { return experimentRoot + "/preview/python311/python.exe"; }
QString script() { return RuntimeDiscovery::applicationRoot() + "/tools/benefit/preview.py"; }

// The pipe carries notifications only. Never queue full images on the GUI thread.
class BenefitProcess final : public QProcess {
public:
    explicit BenefitProcess(QObject *owner) : QProcess(owner) {}
    ~BenefitProcess() override {
        if (view) UnmapViewOfFile(view);
        if (mapping) CloseHandle(mapping);
    }
    const QString id = QUuid::createUuid().toString(QUuid::Id128);
    QString failure;
    bool restored = false;
    qint64 seq = 0, rgb = -1, tof = -1, firstNs = 0;
    int received = 0;
    QTimer watchdog;
    bool copy(qint64 number, QByteArray &depth, QByteArray &mono, QImage &color) {
        if (!view) {
            const auto name = QStringLiteral("Local\\DctsBenefit_") + id;
            if (!mapping) mapping = OpenFileMappingW(FILE_MAP_READ, FALSE,
                                                       reinterpret_cast<LPCWSTR>(name.utf16()));
            if (!mapping) return false;
            view = static_cast<const char *>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,3*stride));
            if (!view) return false;
        }
        const char *slot = view + number%3*stride;
        const auto guard = reinterpret_cast<const volatile qint64 *>(slot);
        if (*guard != number) return false;
        MemoryBarrier();
        depth = QByteArray(slot+8, pixels*4);
        mono = QByteArray(slot+8+pixels*4, pixels*4);
        color = QImage(reinterpret_cast<const uchar *>(slot+8+pixels*8),
                       640,480,640*3,QImage::Format_RGB888).copy();
        MemoryBarrier();
        return *guard == number && guard[stride/8-1] == number && !color.isNull();
    }
private:
    static constexpr int pixels = 640*480, stride = 16+pixels*11;
    HANDLE mapping = nullptr;
    const char *view = nullptr;
};
}

QString RvSessionController::benefitPreflight() const
{
    if (AppEdition::Customer) return tr("Unavailable in this edition.");
    if (!QFileInfo::exists(interpreter()) || !QFileInfo::exists(script())
        || !QFileInfo::exists(QFileInfo(script()).dir().filePath("surface.py"))
        || !QFileInfo::exists(QFileInfo(script()).dir().filePath("preview_stream.py"))
        || !QFileInfo::exists(experimentRoot+"/Guard_s17/step12000.pt")
        || !QFileInfo::exists(experimentRoot+"/benefit_train.json")
        || !QFileInfo::exists(experimentRoot+"/candidate.json")
        || !QFileInfo::exists(experimentRoot+"/preview/rgb15tick-live-v1")
        || !QFileInfo::exists("E:/WORK/dToF/tools/dual_snr_round2/benchmark.py"))
        return tr("Benefit needs the local GPU runtime and weights on drive F.");
    return {};
}

void RvSessionController::selectBenefit()
{
    if (!m_sdk || benefitSelected() || AppEdition::Customer || !benefitPreflight().isEmpty() || m_tunerExclusive) return;
    const bool resume = !m_userStopped;
    if (resume) beginImagingSwitch(QLatin1String(BenefitScheme),true);
    m_assist->setEnabled(false);
    setMonocularDisplay(false);
    m_hostAssistScheme = QLatin1String(BenefitScheme);
    m_dtofMode = RvDtofCandidates::Native48;
    m_config = withCameraWidth(2304);
    m_native48ExtendedIntegration = false;
    m_sdk->setExternalCapture(true);
    resetSdkPresentation(tr("Waiting for Benefit depth..."));
    m_assistInfo = tr("Benefit uses fixed calibration. Click Start to preview.");
    emit tofProjectionOffsetChanged({});
    m_assistLoadingState = 0;
    emit dtofCandidateSelectionChanged();
    emit configurationChanged();
    emit assistStateChanged();
    if (resume) {
        m_benefitPending = true;
        m_sdk->stop();
        waitForBenefitLease();
    }
    updateState();
}

void RvSessionController::waitForBenefitLease()
{
    if (m_destroying || !m_benefitPending || !benefitSelected()) return;
    if (m_sdk->captureStatus() == DepthSdkClient::CaptureStatus::StopFailed) {
        m_benefitPending = false;
        m_userStopped = true;
        m_assistInfo = m_sdk->captureStatusText();
        cancelImagingSwitch(m_assistInfo);
        setState(tr("Error"), m_assistInfo);
        updateState();
        return;
    }
    if (!m_sdk->userStopped() || m_sdk->busy()) {
        QTimer::singleShot(80,this,&RvSessionController::waitForBenefitLease);
        return;
    }
    m_benefitPending = false;
    startBenefit();
}

void RvSessionController::startBenefit()
{
    if (m_destroying || AppEdition::Customer || !benefitSelected() || !usesDepthSdk() || m_tunerExclusive
        || m_benefitProcess || m_benefitPending || !m_sdk->userStopped() || m_sdk->busy()) return;
    const auto error = benefitPreflight();
    if (!error.isEmpty()) {
        m_userStopped = true;
        m_assistInfo = error;
        cancelImagingSwitch(error);
        emit hostInferenceUnavailable(error,{});
        updateState();
        return;
    }
    resetSdkPresentation(tr("Waiting for Benefit depth..."));
    m_userStopped = false;
    m_assistLoadingState = 1;
    m_assistInfo = tr("Loading Benefit and checking camera calibration...");
    auto *p = new BenefitProcess(this);
    m_benefitProcess = p;
    const quint64 epoch = m_presentationEpoch;
    p->watchdog.setSingleShot(true);
    connect(&p->watchdog,&QTimer::timeout,this,[this,p]{
        if (p!=m_benefitProcess || m_benefitStopping) return;
        p->failure = tr("Benefit timed out. Check the camera and GPU.");
        stopBenefit();
    });
    connect(p,&QProcess::readyReadStandardError,this,[p]{
        const auto text=p->readAllStandardError();
        if (!text.isEmpty()) qInfo().noquote() << "Benefit:" << QString::fromUtf8(text).trimmed();
    });
    connect(p,&QProcess::readyReadStandardOutput,this,[this,p,epoch]{
        QJsonObject latest;
        while (p->canReadLine()) {
            const auto obj = QJsonDocument::fromJson(p->readLine()).object();
            if (obj.contains("error")) p->failure = obj["error"].toString();
            else if (obj["stopped"].toBool()) p->restored = true;
            else if (obj.contains("seq")) latest = obj;
        }
        if (latest.isEmpty() || m_destroying || p!=m_benefitProcess || m_userStopped
            || m_benefitStopping || epoch!=m_presentationEpoch || !benefitSelected()) return;
        const auto seq=latest["seq"].toInteger(), rgb=latest["rgb"].toInteger(-1), tof=latest["tof"].toInteger(-1);
        const auto t=latest["tof_ns"].toInteger(), r=latest["rgb_ns"].toInteger(), done=latest["finished_ns"].toInteger();
        const int used=latest["accepted"].toInt(-1), second=latest["second"].toInt(-1);
        const int derived=latest["derived"].toInt(-1);
        const int rawStatus=latest["tof_status"].toInt(-1), warnings=latest["tof_warnings"].toInt(-1);
        if (!RvCaptureStatus::accept(unsigned(rawStatus),unsigned(warnings))) {
            p->failure = tr("Invalid Benefit ToF status.");
            stopBenefit();
            return;
        }
        const auto policy=latest["policy"].toString(), digest=latest["policy_sha"].toString();
        if (seq<=p->seq || rgb<=p->rgb || tof<=p->tof || t<=0 || r<=0 || done<=0
            || std::abs(r-t+30000000LL)>33000000LL || used<0 || used>640*480 || second<0 || second>used
            || derived<0 || derived>640*480-used || policy!="surface_v1" || digest.size()!=64) return;
        const qint64 now=std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        if (now-done>1000000000LL || done-now>5000000LL) return;
        QByteArray depth,mono;
        QImage color;
        if (!p->copy(seq,depth,mono,color)) return;
        p->seq=seq; p->rgb=rgb; p->tof=tof;
        if (!p->firstNs) p->firstNs=done;
        if (++p->received>1 && done>p->firstNs)
            m_videoFps=(p->received-1)*1e9/(done-p->firstNs);
        const auto &v=RvCameraView::BenefitCamera;
        const QJsonObject fit{{"fusion_mode","dual_benefit"},{"dtof_corrected",used+derived>0},
                              {"accepted_pixels",used},{"second_pixels",second},{"derived_pixels",derived},
                              {"surface_policy",policy},{"surface_sha256",digest}};
        const QJsonObject meta{{"width",640},{"height",480},{"depth_stride",2560},
            {"depth_unit","camera-Z_m_float32"},{"depth_K",RvCameraView::intrinsics(v)},
            {"benefit_checkpoint_sha256",QLatin1String(v.graphSha)},{"benefit_geometry_sha256",QLatin1String(v.mapSha)},
            {"assist_input_rotation_degrees",0},{"assist_input_orientation_checked",true},
            {"assist_host_model",assistHostModel()},{"assist_experiment","Benefit"},
            {"assist_output_grid",QLatin1String(v.networkProfile)},{"rectify_map_sha256",QLatin1String(v.mapSha)},
            {"assist_output_restored_to_calibrated_grid",true},{"assist_diagnostic_payload","benefit_mono_z"},
            {"assist_fusion",fit},{"source_transport","dual_tof_usb_adb"},{"source_generation",p->id},
            {"generation",qint64(epoch)},{"frame_id",seq},{"video_decoder_sequence",rgb},{"tof_sequence",tof},
            {"rgb_timestamp_ns",r},{"tof_timestamp_ns",t},{"pair_delta_ms",(r-t+30000000LL)/1e6},
            {"tof_frame_status",rawStatus},{"tof_warning_flags",warnings},
            {"dtof_width",48},{"dtof_height",32},{"dtof_returns",2},{"dtof_fov_correction",6}};
        m_currentMetadata=meta;
        m_lastAssistFrame=seq;
        m_assistLoadingState=2;
        m_assistInfo=tr("Benefit  %1 FPS  |  ToF %2%  |  Second return %3 px  |  Fixed alignment")
            .arg(m_videoFps,0,'f',1).arg(100.*used/(640*480),0,'f',1).arg(second);
        setProperty("rvAssistMetadata",meta.toVariantMap());
        setProperty("rvFrameId",seq);
        p->watchdog.start(8000);
        m_assistExpiry.start(1000);
        finishImagingSwitch();
        if (m_userStopped || epoch!=m_presentationEpoch) return;
        emit assistDepthSnapshotReady(depth,meta,color,{},mono);
        if (m_userStopped || epoch!=m_presentationEpoch) return;
        emit cameraFrameReady(color);
        emit assistStateChanged();
        if (seq==1 || seq%8==0) {
            setState(tr("Playing"),m_assistInfo);
            updateState();
        }
    });
    connect(p,&QProcess::errorOccurred,this,[this,p](QProcess::ProcessError error){
        if (error==QProcess::FailedToStart && p==m_benefitProcess)
            finishBenefit(p->errorString());
    });
    connect(p,&QProcess::finished,this,[this,p](int code,QProcess::ExitStatus status){
        if (p!=m_benefitProcess) return;
        const bool clean = !code && status==QProcess::NormalExit && m_benefitStopping
            && (p->restored || p->seq==0);
        finishBenefit(!p->failure.isEmpty() ? p->failure : clean ? QString()
            : tr("Benefit stopped unexpectedly. Check the camera and GPU."));
    });
    auto env=QProcessEnvironment::systemEnvironment();
    env.insert("PATH",QFileInfo(interpreter()).absolutePath()+";"+qEnvironmentVariable("SystemRoot")+"/System32;"+qEnvironmentVariable("SystemRoot"));
    p->setProcessEnvironment(env);
    p->watchdog.start(90000);
    p->start(interpreter(),{"-I","-B","-S","-u",script(),p->id});
    setState(tr("Connecting"),m_assistInfo);
    emit assistStateChanged();
    updateState();
}

void RvSessionController::stopBenefit()
{
    m_benefitPending = false;
    m_userStopped = true;
    cancelImagingSwitch(tr("Camera is not started"));
    if (m_benefitProcess && !m_benefitStopping) {
        m_benefitStopping = true;
        m_benefitProcess->closeWriteChannel(); // EOF releases the lease, including on parent exit.
    }
    resetSdkPresentation(tr("Camera is not started"));
    m_assistLoadingState = 0;
    m_assistInfo = m_benefitStopping ? tr("Stopping Benefit and restoring the camera...") : tr("Camera is not started");
    setState(m_benefitStopping ? tr("Stopping") : tr("Stopped"), m_assistInfo);
    emit assistStateChanged();
    updateState();
}

void RvSessionController::finishBenefit(const QString &error)
{
    auto *p = m_benefitProcess;
    if (!p) return;
    p->disconnect(this);
    p->deleteLater();
    m_benefitProcess = nullptr;
    m_benefitStopping = false;
    const auto next = std::exchange(m_benefitNext,QString());
    if (m_destroying) return;
    stopBenefit();
    if (!error.isEmpty()) {
        m_assistInfo = tr("Benefit stopped. See details for the cause.");
        setState(tr("Error"),m_assistInfo);
        emit assistStateChanged();
        emit hostInferenceUnavailable(m_assistInfo,error);
    } else if (!next.isEmpty()) {
        if (next!=QLatin1String(BenefitScheme)) selectImagingScheme(next,m_benefitSettings);
        if (currentImagingScheme()==next) start();
    }
    emit benefitStopped();
}
