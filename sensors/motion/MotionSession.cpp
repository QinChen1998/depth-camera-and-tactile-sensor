#include "MotionSession.h"
#include <QSettings>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <cmath>

namespace Motion {
namespace {
constexpr qint64 ImuLifetimeNs=250000000;
constexpr qint64 ImageLifetimeNs=500000000;
bool recent(qint64 now, qint64 arrival, qint64 lifetime) {
    return arrival>0 && now>=arrival && now-arrival<lifetime;
}
bool supportsImu(const CxwlDepthDeviceCapabilities &c, uint32_t mode) {
    // Both SDK distributions use the same runtime. Check the current sources
    // and intersect the two mode masks before offering any live IMU tools.
    return c.size>=sizeof(c) && c.rgb_count && c.tof_count && c.imu_count==1
        && mode>=1 && mode<=6 && (c.depth_modes & c.imu_modes & (1u<<(mode-1)));
}
QString settingName(const QString &id) {
    return "motion/chipToOptical/" + QString::fromLatin1(
        QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex());
}
}

Session::Session(Source source, QObject *parent) : QObject(parent), m_source(source) {
    if (source==Source::Simulation) {
        m_info.simulated=true;
        m_info.calibrated=true;
    }
    m_notify.setInterval(33);
    connect(&m_notify, &QTimer::timeout, this, &Session::refresh);
    m_notify.start();
}

void Session::setLink(Link link) {
    if (m_link==link) return;
    m_link=link; m_dirty=true;
}

void Session::selectDevice(const QString &device) {
    if (m_source!=Source::Camera || m_device==device) return;
    clearCapture();
    m_device=device;
    const auto values = QSettings().value(settingName(device)).toList();
    QQuaternion q;
    std::optional<ImuCorrection> correction;
    if (values.size()==5)
        correction=ImuCorrection::read(QJsonDocument::fromJson(values[4].toByteArray()).object());
    const bool complete=values.size()==4 || correction.has_value();
    bool numeric=complete;
    if (complete) {
        float v[4]{};
        for (int i=0;i<4;++i) {
            bool ok=false;
            v[i]=values[i].toFloat(&ok);
            numeric &= ok;
        }
        q=QQuaternion(v[0],v[1],v[2],v[3]);
    }
    const bool calibrated=!device.isEmpty() && numeric && validRotation(q);
    applyMount(calibrated?q:QQuaternion(),calibrated,calibrated?correction:std::nullopt);
}
void Session::applyMount(QQuaternion q, bool calibrated,std::optional<ImuCorrection> correction) {
    m_info.calibrated=calibrated;
    m_info.mount=q;
    m_info.correction=correction;
    m_attitude.setMount(q,correction);
    m_dirty=true;
}
bool Session::setCalibration(QQuaternion q) {
    return saveCalibration(q,m_info.correction);
}
bool Session::setFaceCalibration(const FaceCalibration &fit,const RestSample &upright) {
    if (m_source!=Source::Camera || !imuFresh() || !hasImu(m_info.mode)
        || !verifyUpright(fit,upright)) return false;
    if (!saveCalibration(fit.mount,fit.correction)) return false;
    // A pending two-pose measurement used the previous chip correction.
    // Invalidate that first pose and any frozen overlay in other windows.
    ++m_serial;
    return true;
}
bool Session::saveCalibration(QQuaternion q,std::optional<ImuCorrection> correction) {
    if (!validRotation(q) || m_recorder.open() || m_source==Source::Playback
        || (m_source==Source::Camera && m_device.isEmpty())) return false;
    if (m_source==Source::Camera) {
        QSettings settings;
        // Keep the old four-value mounting record readable. A single key
        // commits the new axes and their matching correction together.
        QVariantList record{q.scalar(),q.x(),q.y(),q.z()};
        if (correction) record.append(QJsonDocument(correction->json()).toJson(QJsonDocument::Compact));
        settings.setValue(settingName(m_device),record);
        settings.sync();
        if (settings.status()!=QSettings::NoError) return false;
    }
    applyMount(q,true,correction);
    return true;
}
void Session::clearCalibration() {
    if (m_source==Source::Playback || m_recorder.open()) return;
    if (m_source==Source::Camera && !m_device.isEmpty()) QSettings().remove(settingName(m_device));
    applyMount({},m_source==Source::Simulation);
}
void Session::zeroHeading() { if (!m_recorder.open()) { m_attitude.zeroHeading(); m_dirty=true; } }

void Session::setDeviceCapabilities(const CxwlDepthDeviceCapabilities &caps) {
    if (m_source!=Source::Camera) return;
    if (caps.size<sizeof(caps)) { clearDeviceCapabilities(); return; }
    if (hasImu(m_info.mode) && !supportsImu(caps,m_info.mode)) clearCapture();
    // A late capability reply can invalidate even an already frozen RGB overlay.
    // Rebuild presentation only. The actual raw capture remains valid.
    if (m_info.tofMount!=caps.tof_mount_degrees) ++m_serial;
    m_deviceCaps=caps;
    m_info.tofMount=caps.tof_mount_degrees;
    m_dirty=true;
}

void Session::clearDeviceCapabilities() {
    // A lost status snapshot can precede the SDK's stream-cleared event.
    // Invalidate frozen views and interrupt the recording before the UI hides.
    if (m_deviceCaps.size) clearCapture();
}

bool Session::hasImu(uint32_t mode) const {
    return supportsImu(m_deviceCaps,mode);
}

void Session::setStatus(const CxwlDepthMotionStatus &status) {
    if (!m_info.generation.isEmpty() && status.session_epoch!=m_info.epoch) return;
    m_status=status; m_dirty=true;
    if (status.state==CXWL_MOTION_FAULT) {
        clearCapture(tr("IMU connection lost."));
        setLink(Link::Failed);
    }
}

void Session::resetStreams() {
    ++m_serial;
    m_attitude.reset(); m_status={}; m_video={}; m_depth={}; m_pairedVideo={}; m_rgbFresh=m_tofFresh=false;
    m_lastSample=m_samples=m_missing=m_firstFifo=m_latestFifo=m_firstCount=0;
    m_imuArrival=m_virtualNow=0; m_fresh=false;
    m_dirty=true;
}
void Session::clearCapture(const QString &fault) {
    // An intentional stop finishes the recorder before clearing the streams.
    if (m_recorder.writing())
        m_recorder.stop(fault.isEmpty()?tr("Capture interrupted or changed."):fault);
    resetStreams();
    m_deviceCaps={};
    m_info.tofMount=CXWL_TOF_MOUNT_UNKNOWN;
    m_info.generation.clear();
    m_info.epoch=0; m_info.mode=0; m_info.syncRgbHz=0;
    if (m_link==Link::Receiving) setLink(Link::Starting);
}

bool Session::push(Packet p) {
    if (!p.valid()) {
        if (m_recorder.writing()) m_recorder.stop(tr("Invalid sensor data."));
        return false;
    }
    if (!m_info.accepts(p)) {
        if (m_source==Source::Playback) return false;
        if (!m_info.generation.isEmpty()) {
            if (p.sessionEpoch<=m_info.epoch) return false;
            clearCapture();
        }
        m_info.generation=p.generation; m_info.epoch=p.sessionEpoch; m_info.mode=p.mode; m_info.syncRgbHz=p.syncRgbHz;
    }
    if (p.stream==Stream::Imu) {
        if (p.sequence<=m_lastSample || p.sourceNs<=m_latestFifo) return false;
        advanceTime(p.arrivalNs);
        m_missing+=std::max(m_lastSample?p.sequence-m_lastSample-1:quint64(0),p.missing);
        m_lastSample=p.samples.back().sequence;
        if (!m_samples) { m_firstFifo=p.sourceNs; m_firstCount=p.samples.size(); }
        m_samples+=p.samples.size(); m_latestFifo=p.sourceNs;
        m_imuArrival=p.arrivalNs;
        m_attitude.push(p);
        setLink(Link::Receiving);
    } else {
        auto &last = p.stream==Stream::Rgb ? m_video : m_depth;
        if (p.sequence<=last.sequence || p.sourceNs<last.sourceNs) return false;
        advanceTime(p.arrivalNs);
        last=p;
        if (p.stream==Stream::Tof) m_pairedVideo={};
        if (p.syncRgbHz) {
            // An intermediate color must never replace the group's matched image.
            if (m_depth.pairedWith(m_video)) m_pairedVideo=m_video;
        } else if (m_video.sequence && m_depth.sequence) {
            const auto delta=std::abs(m_video.arrivalNs-m_depth.arrivalNs);
            if (delta<=120000000 && (!m_pairedVideo.sequence || delta<std::abs(m_pairedVideo.arrivalNs-m_depth.arrivalNs)))
                m_pairedVideo=m_video;
        }
    }
    if (m_recorder.writing()) m_recorder.submit(p);
    if (p.stream==Stream::Imu && m_source==Source::Camera) emit imuBatchAccepted(p);
    m_dirty=true;
    return true;
}
double Session::rate() const {
    if (m_status.measured_hz>0 && std::isfinite(m_status.measured_hz)) return m_status.measured_hz;
    return m_latestFifo>m_firstFifo ? (m_samples-m_firstCount)*1.e9/(m_latestFifo-m_firstFifo) : 0.;
}
qint64 Session::clockNs() const {
    return m_source==Source::Camera ? Packet::nowNs() : m_virtualNow;
}
void Session::advanceTime(qint64 now) {
    // File time also advances between callbacks. Never bridge a dropout just
    // because seeking or a busy event loop skipped the 33 ms UI timer.
    if (m_source!=Source::Camera && m_virtualNow!=now) {
        m_virtualNow=now;
        m_dirty=true;
    }
    if (m_imuArrival && now-m_imuArrival>=ImuLifetimeNs) {
        m_imuArrival=0;
        m_attitude.loseContinuity();
        m_dirty=true;
        if (m_recorder.writing()) m_recorder.stop(tr("IMU stream expired."));
    }
    if (m_recorder.writing() && (now-m_video.arrivalNs>=ImageLifetimeNs
                              || now-m_depth.arrivalNs>=ImageLifetimeNs))
        m_recorder.stop(tr("Image stream expired."));
}
bool Session::imuFresh() const {
    return recent(clockNs(),m_imuArrival,ImuLifetimeNs);
}
bool Session::tripleReady() const {
    return m_source!=Source::Playback && imuFresh() && imagesFresh()
        && (m_source!=Source::Camera || hasImu(m_info.mode))
        && (!m_info.syncRgbHz || m_depth.pairedWith(m_pairedVideo));
}
bool Session::rgbFresh() const { return recent(clockNs(),m_video.arrivalNs,ImageLifetimeNs); }
bool Session::tofFresh() const { return recent(clockNs(),m_depth.arrivalNs,ImageLifetimeNs); }
bool Session::imagesFresh() const {
    const auto now=clockNs();
    return recent(now,m_video.arrivalNs,ImageLifetimeNs) && recent(now,m_depth.arrivalNs,ImageLifetimeNs);
}
std::optional<Pose> Session::poseAt(const QString &generation, quint64 ns) const {
    if (!m_info.calibrated || !imuFresh() || generation.isEmpty() || generation!=m_info.generation) return {};
    return m_attitude.at(ns);
}
std::optional<QQuaternion> Session::levelAt(const QString &generation, quint64 ns) const {
    const auto matched=poseAt(generation,ns);
    if (!matched) return {};
    // Board XYZ is projected into the mirrored SDK image. The workspace cloud
    // then converts camera +Y down, +Z forward to renderer +Y up, -Z forward.
    auto up=matched->orientation.conjugated().rotatedVector({0,-1,0});
    return QQuaternion::rotationTo(-up,{0,1,0}).normalized();
}

bool Session::startRecording(const QString &parent, bool lossless, QString &error) {
    if (!tripleReady()) { error=tr("Waiting for RGB, ToF and IMU from one capture."); return false; }
    auto info=m_info; info.lossless=lossless; info.initial=m_attitude.snapshot();
    m_dirty=true;
    return m_recorder.start(parent,info,error);
}
void Session::stopRecording() { if (m_recorder.writing()) m_recorder.stop(); m_dirty=true; }
bool Session::draining() {
    if (!m_recorder.open()) return false;
    if (!m_recorder.finished()) return true;
    m_recorder.join();
    emit recordingFinished(m_recorder.directory(),m_recorder.error());
    m_dirty=true;
    return false;
}
void Session::refresh() {
    if (m_recorder.finished() && m_recorder.open()) draining();
    advanceTime(clockNs());
    const bool fresh=imuFresh();
    const bool rgb=rgbFresh(),tof=tofFresh();
    if (!m_dirty && fresh==m_fresh && rgb==m_rgbFresh && tof==m_tofFresh) return;
    m_rgbFresh=rgb; m_tofFresh=tof;
    m_fresh=fresh; m_dirty=false;
    emit updated();
}
} // namespace Motion
