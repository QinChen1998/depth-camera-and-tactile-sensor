#include "RvSessionController.h"
#include "../AppEdition.h"
#include "DepthSdkClient.h"
#include "RvAssistDepth.h"
#include "RvAssistFusion.h"
#include "RvCameraView.h"
#include "RvHdVideoStream.h"
#include <QSettings>
#include <cmath>
#include <cstring>
#include <limits>

namespace {
QString orientationKey(const RvDeviceProfile &device)
{
    if (device.serial.isEmpty()) return "depth/sdkProductRotation/" + device.id;
    return "depth/sdkUsbInputRotation/" + device.serial;
}

struct SdkPair {
    const RvTofFrame *tof = nullptr;
    qint64 deltaNs = 0;
    double uncertaintyMs = 0;
    double ageMs = 0;
};

SdkPair selectSdkPair(const std::deque<RvTofFrame> &frames, qint64 rgbNs, qint64 nowNs,
                      bool reuseLatest, qint64 lastUsed)
{
    SdkPair selected;
    for (const auto &frame : frames) {
        const auto &m = frame.metadata;
        const auto sequence = m["tof_sequence"].toInteger();
        if (!reuseLatest && sequence <= lastUsed) continue;
        const double boardAge = m["raw_board_age_ms"].toDouble(-1);
        const double roundtrip = m["raw_request_roundtrip_ms"].toDouble(-1);
        const qint64 dispatch = m["raw_host_dispatch_ns"].toString().toLongLong();
        const double uncertainty = roundtrip * .5;
        if (dispatch <= 0 || dispatch > nowNs || !std::isfinite(boardAge) || boardAge < 0 || boardAge > 220
            || !std::isfinite(roundtrip) || roundtrip < 0 || uncertainty > RvTofFrame::PairClockUncertaintyMs) continue;
        const qint64 sampleNs = dispatch - std::llround((boardAge + uncertainty) * 1e6);
        const qint64 delta = sampleNs - rgbNs;
        const double age = (nowNs - sampleNs) / 1e6 + uncertainty;
        const double distance = std::abs(delta) / 1e6 + uncertainty;
        if (age > 1000 || distance > RvTofFrame::FreshRgbPairBudgetMs) continue;
        if (selected.tof) {
            if (reuseLatest && sequence <= selected.tof->metadata["tof_sequence"].toInteger()) continue;
            if (!reuseLatest && distance >= std::abs(selected.deltaNs) / 1e6 + selected.uncertaintyMs) continue;
        }
        selected = {&frame, delta, uncertainty, age};
    }
    return selected;
}
}

bool RvSessionController::usesDepthSdk() const
{
    return m_sdk && qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") != "1";
}

bool RvSessionController::busy() const
{
    return m_benefitPending || m_benefitStopping || (m_benefitProcess && m_assistLoadingState==1)
        || m_tunerExclusive || m_controlPending || m_waitingForSelectedFrame || m_transitioning
        || (usesDepthSdk() && m_sdk->busy());
}

bool RvSessionController::retainingRecoveryDisplay() const
{
    return !m_destroying && !m_userStopped && (usesDepthSdk() ? m_sdk->retainingRecoveryDisplay()
                                                               : m_recoveryDisplayTimer.isActive());
}

void RvSessionController::initializeDepthSdk()
{
    if (m_sdk) return;
    if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") != "1") {
        try {
            const RvDeviceStore store(m_deviceStorePath);
            QSettings settings;
            for (const auto &profile : store.profiles()) {
                const auto key = orientationKey(profile);
                if (!settings.contains(key)) {
                    const auto previous = "depth/sdkInputRotation/" + profile.fingerprint();
                    settings.setValue(key, settings.value(previous, effectiveHostInputRotation(profile)));
                }
            }
            settings.sync();
        } catch (const std::exception &ex) {
            m_deviceError = QString::fromUtf8(ex.what());
        }
    }
    m_sdk = new DepthSdkClient(m_deviceStorePath, this);
    // The SDK's host-assisted flag suppresses SYN1 for legacy models only.
    if (const auto mode = RvDtofCandidates::sdkMode(m_dtofMode))
        m_sdk->setMode(mode, hostHdAssist() && !fusion640Selected());
    connect(m_sdk, &DepthSdkClient::deviceChanged, this, &RvSessionController::loadSdkDevice);
    connect(m_sdk, &DepthSdkClient::stateChanged, this, &RvSessionController::updateSdkState);
    connect(m_sdk, &DepthSdkClient::depthFrameReady, this, &RvSessionController::acceptSdkDepth);
    connect(m_sdk, &DepthSdkClient::cameraFrameReady, this, &RvSessionController::acceptSdkVideo);
    connect(m_sdk, &DepthSdkClient::streamCleared, this, [this] {
        if (usesDepthSdk() && !benefitSelected()) resetSdkPresentation(tr("Waiting for SDK camera frames..."));
    });
    connect(m_sdk, &DepthSdkClient::depthStreamCleared, this, [this](const QString &reason) {
        if (usesDepthSdk() && !benefitSelected()) resetSdkPresentation(reason);
    });
    connect(m_sdk, &DepthSdkClient::recoveryDisplayExpired, this, &RvSessionController::recoveryDisplayExpired);
    connect(m_sdk, &DepthSdkClient::imagingSwitchAborted, this, [this] {
        cancelImagingSwitch(tr("The SDK imaging switch did not complete."));
    });
    loadSdkDevice();
}

void RvSessionController::loadSdkDevice()
{
    if (!usesDepthSdk() || m_destroying) return;
    try {
        RvDeviceProfile active;
        const auto &product=m_sdk->selectedProduct();
        if (product.id.isEmpty()) {
            // The SDK registration ID is opaque. Match the identified CX2
            // camera by USB serial, never by an unrelated active profile.
            const RvDeviceStore store(m_deviceStorePath);
            if (const auto info = m_sdk->sessionDeviceInfo(); info && info->profile_ready) {
                const auto serial = QString::fromUtf8(info->serial_utf8);
                for (const auto &profile : store.profiles()) {
                    if (!serial.isEmpty() && profile.serial == serial) {
                        active = profile;
                        break;
                    }
                }
            } else if (!store.activeId().isEmpty()) {
                active = store.active();
            }
        } else {
            // Presentation only. Never inherit a legacy device's connection
            // details, mount overrides or inference settings for a CX3 camera.
            active.id="cx3-"+product.id;
            active.name=product.label();
            active.legacyCoordinator=false;
            active.inputRotation=0;
        }
        if (!active.id.isEmpty()) {
            const int fallback = effectiveHostInputRotation(active);
            const int rotation = QSettings().value(orientationKey(active), fallback).toInt();
            active.inputRotation = rotation == 180 ? 180 : 0;
        }
        m_deviceError.clear();
        if (m_device.json() == active.json() && m_assist->inputRotationDegrees() == active.inputRotation) return;
        resetSdkPresentation(tr("Device changed"));
        m_device = std::move(active);
        QUrl direct;
        if (!m_device.serviceInstance.isEmpty()) {
            direct.setScheme(QStringLiteral("cx2"));
            direct.setHost(m_device.host);
            direct.setPort(8943);
        }
        m_streamUrl = direct.toString();
        if (!m_device.id.isEmpty()) m_assist->setInputRotationDegrees(m_device.inputRotation);
        emit deviceChanged();
        emit configurationChanged();
    } catch (const std::exception &ex) {
        m_deviceError = QString::fromUtf8(ex.what());
        setState(tr("Error"), m_deviceError);
    }
}

void RvSessionController::setSdkInputRotation(int degrees)
{
    if (AppEdition::Customer || !usesDepthSdk() || m_device.id.isEmpty() || !userStopped() || busy()
        || (degrees != 0 && degrees != 180)) return;
    QSettings().setValue(orientationKey(m_device), degrees);
    loadSdkDevice();
}

void RvSessionController::updateSdkState()
{
    if (!usesDepthSdk() || m_destroying) return;
    if (benefitSelected()) { updateState(); return; }
    m_userStopped = m_sdk->userStopped() || m_sdk->stopping();
    m_videoFps = m_sdk->videoFps();
    switch (m_sdk->connectionStage()) {
    case CXWL_DEPTH_STAGE_CHECKING: setAutomaticConnectionStage(AutomaticConnectionStage::CheckingDevice); break;
    case CXWL_DEPTH_STAGE_STARTING: setAutomaticConnectionStage(AutomaticConnectionStage::StartingCapture); break;
    case CXWL_DEPTH_STAGE_WAITING_FOR_DEPTH: setAutomaticConnectionStage(AutomaticConnectionStage::WaitingForDepth); break;
    default: setAutomaticConnectionStage(AutomaticConnectionStage::Idle); break;
    }
    const auto status = m_sdk->captureStatus();
    if (status == DepthSdkClient::CaptureStatus::Failed || status == DepthSdkClient::CaptureStatus::StopFailed) {
        cancelImagingSwitch(m_sdk->captureStatusText());
        setState(tr("Error"), m_sdk->captureStatusText());
    } else if (m_sdk->stopping()) setState(tr("Stopping"), m_sdk->captureStatusText());
    else if (m_userStopped) setState(tr("Stopped"), tr("Camera is not started"));
    else if (m_sdk->recovering()) setState(tr("Connecting"), tr("Recovering the SDK capture session..."));
    else if (status == DepthSdkClient::CaptureStatus::Running) {
        const auto grid = RvDtofCandidates::nativeDepthGrid(m_dtofMode);
        setState(tr("Playing"), tr("H.265 video and native %1×%2 ToF").arg(grid.width()).arg(grid.height()));
    } else setState(tr("Connecting"), m_sdk->captureStatusText());
    updateState();
}

void RvSessionController::resetSdkPresentation(const QString &reason)
{
    ++m_presentationEpoch;
    m_sdkGeneration.clear();
    m_sdkBoot.clear();
    m_dtofToken.clear();
    m_dtofReceipt = {};
    clearCurrentFrame(reason);
}

bool RvSessionController::acceptSdkIdentity(const QString &generation, quint64 epoch)
{
    if (benefitSelected() || !usesDepthSdk() || m_userStopped || m_sdk->stopping()
        || generation.isEmpty()) return false;
    if (m_sdkGeneration != generation || m_sdkEpoch != epoch) {
        resetSdkPresentation(tr("Waiting for the current SDK capture generation..."));
        m_sdkGeneration = generation;
        m_sdkEpoch = epoch;
        m_dtofToken = generation;
    }
    return !m_userStopped && !m_sdk->stopping();
}

void RvSessionController::acceptSdkDepth(const QByteArray &depth, QJsonObject metadata, const RvTofFrame &native)
{
    const auto generation = metadata["source_generation"].toString();
    const auto grid = RvDtofCandidates::nativeDepthGrid(m_dtofMode);
    if (grid.isEmpty() || metadata["candidate_mode"] != m_dtofMode
        || metadata["width"] != grid.width() || metadata["height"] != grid.height()
        || metadata["sensor_mode"] != RvDtofCandidates::nativeSensorMode(m_dtofMode)
        || metadata["dtof_fov_correction"] != RvCalibration::Fov || depth.size() != grid.width() * grid.height() * 4
        || !acceptSdkIdentity(generation, quint64(metadata["generation"].toInteger()))) return;
    if (const auto *p=Fusion640::find(m_hostAssistScheme); p && p->depthor()) {
        const auto sync=metadata["sync"].toObject();
        const bool synced=metadata["protocol"]=="SYN1";
        const auto warning=synced ? sync.value("warning") : metadata.value("tof_warning_flags");
        m_pairHealth.tof=RvHdVideoStream::nowNs();
        m_pairHealth.warning=warning.toInt(-1);
        if (HostTofWarnings::accepted(warning)) m_pairHealth.acceptedTof=m_pairHealth.tof;
        // Count actual positive SDK radial samples before pair filtering.
        // A missing group, a warning and a group with no returns are distinct.
        int measured=0,near100=0;
        float closest=std::numeric_limits<float>::infinity();
        for (qsizetype i=0;i<depth.size();i+=4) {
            float metres;
            std::memcpy(&metres,depth.constData()+i,4);
            if (!std::isfinite(metres) || metres<=0) continue;
            ++measured;
            near100+=metres<.1f;
            closest=std::min(closest,metres);
        }
        emit depthorDiagnosticEvent({{"type","tof"},{"synced",synced},{"sequence",metadata["tof_sequence"]},
            {"positive_ranges",measured},{"under_100mm",near100},{"min_range_m",measured?QJsonValue(double(closest)):QJsonValue(QJsonValue::Null)},
            {"tof_ns",metadata["tof_timestamp_ns"]},{"warning",warning},{"frame_status",metadata.value("tof_frame_status")},
            {"rejected",sync["rejected"]},{"host_dropped",sync["host_dropped"]},{"bound_ns",sync["bound_ns"]},
            {"rgb_ns",sync["rgb_ns"]},{"rgb_sequence",sync["rgb_sequence"]},
            {"board_age_ms",metadata.value("raw_board_age_ms")},{"rtt_ms",metadata.value("raw_request_roundtrip_ms")}});
    }
    if (metadata["protocol"]=="SYN1") {
        const auto *motion=m_sdk->motion();
        const auto &packet=motion->depth();
        if ((hostHdAssist() && !fusion640Selected()) || !m_sdk->activeSyncHz() || packet.syncRgbHz!=m_sdk->activeSyncHz()
            || packet.sessionEpoch!=m_sdkEpoch || packet.generation!=generation || packet.radial!=depth
            || packet.sync!=metadata["sync"].toObject() || !packet.pairedWith(motion->pairedVideo())) return;
        setProperty("rvRawTofSequence", metadata["tof_sequence"].toVariant());
        if (fusion640Selected()) {
            acceptFusionSync(metadata);
            return;
        }
    } else {
        const auto boot = metadata["boot_id"].toString();
        // Only the local host fusion path requires a board boot receipt.
        if ((hostHdAssist() && boot.isEmpty()) || (!m_sdkBoot.isEmpty() && boot != m_sdkBoot)) return;
        m_sdkBoot = boot;
        m_dtofReceipt["boot_id"] = boot;
    }
    const auto epoch = m_presentationEpoch;
    if (native.isValid()) {
        if (hostHdAssist() && HostTofWarnings::accepted(native.metadata["tof_warning_flags"])) {
            if (m_hdNativeFrames.size() == 16) m_hdNativeFrames.pop_front();
            m_hdNativeFrames.push_back(native);
        }
        setProperty("rvRawTofSequence", native.metadata["tof_sequence"].toVariant());
        emit tofFrameReady(native);
    }
    if (m_userStopped || epoch != m_presentationEpoch || hostHdAssist()) return;
    metadata["sdk_session_epoch"] = metadata["generation"];
    metadata["generation"] = qint64(epoch);
    metadata["imaging_scheme"] = currentImagingScheme();
    m_currentMetadata = metadata;
    finishImagingSwitch();
    if (m_userStopped || epoch != m_presentationEpoch) return;
    emit depthFrameReady(depth, metadata);
    if (!m_userStopped && epoch == m_presentationEpoch) emit depthSnapshotReady(depth, metadata, {});
}

// SYN1 groups have two board-clock timestamps. Consume the owned RGB paired
// with this exact ToF frame. A 30 Hz intermediate frame is for video only.
void RvSessionController::acceptFusionSync(QJsonObject metadata)
{
    if (!fusion640Selected() || !hostHdAssist() || !assistDepthEnabled()) return;
    const auto *motion=m_sdk->motion();
    const auto caps=motion->deviceCapabilities();
    if (!caps.size || caps.tof_mount_degrees!=CXWL_TOF_MOUNT_90
        || metadata["tof_index"]!=0 || metadata["tof_mount_degrees"]!=90) {
        if (caps.size && m_assistInfo!=tr("Fusion640 needs a verified 90° ToF mount.")) {
            m_assistInfo=tr("Fusion640 needs a verified 90° ToF mount.");
            emit assistStateChanged();
        }
        return;
    }
    const auto &d=motion->depth(), &color=motion->pairedVideo();
    const auto samples=DepthSdkFrames::synchronizedSamples(metadata,d,color);
    if (samples.isEmpty() || d.xyz.size()!=3*samples.size() || !HostTofWarnings::accepted(d.sync["warning"])
        || d.mode!=RvDtofCandidates::sdkMode(m_dtofMode) || color.rgb.size()!=QSize(2304,1296)
        || d.sessionEpoch!=m_sdkEpoch || d.generation!=m_sdkGeneration) return;
    QVector<RvTofFrame::SensorPoint> xyz(samples.size()/4);
    static_assert(sizeof(RvTofFrame::SensorPoint)==12);
    std::memcpy(xyz.data(),d.xyz.constData(),size_t(d.xyz.size()));
    const auto now=RvHdVideoStream::nowNs();
    if (d.arrivalNs>now || color.arrivalNs>now || now-std::min(d.arrivalNs,color.arrivalNs)>1000000000) return;
    const auto epoch=m_presentationEpoch;
    // Keep the sync receipt. SYN1 does not publish a legacy boot_id or
    // transport-delay estimate. Host age here measures time since delivery.
    metadata["source_protocol"]="SYN1";
    metadata["source_transport"]="cxwl_depth_sdk";
    metadata["device_transport"]="cx2_usb";
    metadata["source_rgb_width"]=color.rgb.width();
    metadata["source_rgb_height"]=color.rgb.height();
    metadata["rgb_width"]=Fusion640::Width;
    metadata["rgb_height"]=Fusion640::Height;
    metadata["model"]="Native";
    metadata["width"]=0;
    metadata["height"]=0;
    metadata["work_mode"]="rgb_tof";
    metadata["dtof_present"]=true;
    metadata["assist_experiment"]=assistExperiment();
    metadata["generation"]=qint64(epoch);
    metadata["generation_source"]="host_presentation_epoch";
    metadata["source_candidate_mode"]=m_dtofMode;
    metadata["frame_id"]=qint64(color.sequence);
    metadata["video_decoder_sequence"]=qint64(color.sequence);
    metadata["host_decoded_monotonic_ns"]=color.arrivalNs;
    metadata["frame_age_origin"]="sdk_callback_arrival";
    metadata["rectify_map_sha256"]=Fusion640::Map;
    metadata["assist_camera_profile"]="fusion640";
    metadata["assist_tof_fov_correction"]=RvCalibration::Fov;
    metadata["tof_mount_source"]=int(caps.mount_source);
    metadata["fusion_calibration_sha256"]=Fusion640::Calibration;
    metadata["camera_coordinate_frame"]="sdk_rgb_rectified_right_down_forward";
    metadata["rgb_readout_reflection"]=true;
    metadata["dtof_width"]=d.grid.width();
    metadata["dtof_height"]=d.grid.height();
    metadata["dtof_bytes"]=int(samples.size());
    metadata["dtof_format"]="range_uq2_u16le_snr_u8_valid_u8";
    metadata["dtof_range_unit"]="0.25_mm";
    metadata["dtof_source"]="tmf8829_ipc_first_peak";
    metadata["dtof_coordinate"]="sensor_radial_native";
    metadata["native_range_source"]="sdk_radial_f32_and_quality";
    metadata["tof_warning_flags"]=d.sync["warning"];
    metadata["rgb_timestamp_ns"]=qint64(color.sourceNs);
    metadata["pair_delta_ms"]=(qint64(d.sourceNs)-qint64(color.sourceNs))/1e6;
    metadata["pair_clock_uncertainty_ms"]=d.sync["bound_ns"].toDouble()/1e6;
    metadata["pair_clock_source"]=Fusion640::SyncClock;
    metadata["pairing_policy"]=Fusion640::SyncPolicy;
    metadata["measurement_age_at_pair_ms"]=(now-d.arrivalNs)/1e6;
    if (!Fusion640::synchronizedPair(metadata)) return;
    m_currentMetadata=metadata;
    setProperty("rvFrameId",qulonglong(color.sequence));
    prepareHostHdFrame(color.rgb,metadata,epoch,samples,xyz);
}

void RvSessionController::acceptSdkVideo(const QImage &image, quint64 sequence, qint64 decodedNs,
                                        quint64 epoch, const QString &generation)
{
    if (!acceptSdkIdentity(generation, epoch)) return;
    const auto presentation = m_presentationEpoch;
    setProperty("rvTransport", "cxwl_depth_sdk");
    setProperty("rvGeneration", generation);
    setProperty("rvBootId", m_sdkBoot);
    m_pairHealth.rgb=RvHdVideoStream::nowNs();
    setProperty("rvDecodedSequence", sequence);
    setProperty("rvPresentedFrames", property("rvPresentedFrames").toULongLong() + 1);
    emit cameraFrameReady(image);
    if (m_userStopped || presentation != m_presentationEpoch || !hostHdAssist()
        || !assistDepthEnabled() || m_sdkBoot.isEmpty() || decodedNs <= 0) return;

    const auto model = assistHostModel();
    const auto *fusion = Fusion640::find(model);
    const auto &view = RvCameraView::profile(model);
    QJsonObject source{{"source_protocol", "HDA1"}, {"source_transport", "cxwl_depth_sdk"},
        {"sdk_version", CXWL_DEPTH_VERSION}, {"device_transport", "cx2_usb"},
        {"source_rgb_width", image.width()}, {"source_rgb_height", image.height()},
        {"rgb_width", view.inputWidth}, {"rgb_height", view.inputHeight}, {"model", "Native"},
        {"camera_coordinate_frame", "calibrated_reference"}, {"camera_mount_rotation_degrees", m_device.cameraMountRotation},
        {"work_mode", "host_rgb"}, {"dtof_present", false}, {"assist_experiment", assistExperiment()},
        {"generation", qint64(presentation)}, {"generation_source", "host_presentation_epoch"},
        {"source_generation", generation}, {"source_candidate_mode", m_dtofMode},
        {"source_engine", RvCaptureContract::NativeEngine}, {"boot_id", m_sdkBoot},
        {"frame_id", qint64(sequence)}, {"video_decoder_sequence", qint64(sequence)},
        {"host_decoded_monotonic_ns", decodedNs}, {"rectify_map_sha256", QLatin1String(view.mapSha)},
        {"width", 0}, {"height", 0}, {"assist_camera_profile", "wide"},
        {"assist_tof_fov_correction", RvCalibration::Fov}};

    const auto pair = selectSdkPair(m_hdNativeFrames, decodedNs, RvHdVideoStream::nowNs(),
                                    fusion || assistExperiment() == "B", m_assist->lastPairedTofSequence());
    if (fusion) {
        const auto caps=m_sdk->motion()->deviceCapabilities();
        if (!caps.size || caps.tof_mount_degrees!=CXWL_TOF_MOUNT_90) {
            if (caps.size && m_assistInfo!=tr("Fusion640 needs a verified 90° ToF mount.")) {
                m_assistInfo=tr("Fusion640 needs a verified 90° ToF mount.");
                emit assistStateChanged();
            }
            return;
        }
        if (!pair.tof || pair.tof->sensorXyz.size()!=pair.tof->sampleCount()
            || pair.tof->metadata["source_generation"]!=generation
            || pair.tof->metadata["sdk_session_epoch"]!=qint64(epoch)
            || pair.tof->metadata["boot_id"]!=m_sdkBoot) return;
        source["tof_mount_degrees"]=caps.tof_mount_degrees;
        source["tof_mount_source"]=int(caps.mount_source);
        source["fusion_calibration_sha256"]=Fusion640::Calibration;
        source["assist_camera_profile"]="fusion640";
        source["camera_coordinate_frame"]="sdk_rgb_rectified_right_down_forward";
        source["rgb_readout_reflection"]=true;
        source["sdk_session_epoch"]=qint64(epoch);
        for (const auto *key:{"sensor_mode","sdk_mode","tof_frame_status","native_order","sensor_fov_correction"})
            source[key]=pair.tof->metadata.value(key);
    }
    QByteArray samples;
    if (pair.tof && pair.tof->metadata["tof_timestamp_ns"].toInteger() > pair.deltaNs) {
        const auto &measurement = pair.tof->metadata;
        for (const auto *key : {"tof_sequence", "tof_timestamp_ns", "tof_reused", "dtof_width", "dtof_height",
             "dtof_bytes", "dtof_format", "dtof_range_unit", "dtof_source", "dtof_coordinate", "dtof_fov_correction",
             "tof_warning_flags", "processing_fov_correction", "native_range_source"}) source[key] = measurement[key];
        source["work_mode"] = "rgb_tof";
        source["dtof_present"] = true;
        source["rgb_timestamp_ns"] = measurement["tof_timestamp_ns"].toInteger() - pair.deltaNs;
        source["pair_delta_ms"] = pair.deltaNs / 1e6;
        source["pair_clock_uncertainty_ms"] = pair.uncertaintyMs;
        source["pair_clock_source"] = QLatin1String(RvTofFrame::SdkPairClock);
        source["pairing_policy"] = QLatin1String(RvTofFrame::FreshRgbReusePolicy);
        source["measurement_age_at_pair_ms"] = pair.ageMs;
        samples = pair.tof->samples;
    }
    m_currentMetadata = source;
    setProperty("rvFrameId", sequence);
    if (fusion && samples.isEmpty()) return;
    prepareHostHdFrame(image, source, presentation, samples, fusion ? pair.tof->sensorXyz : QVector<RvTofFrame::SensorPoint>{});
}
