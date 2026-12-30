#pragma once

#include "MotionRecording.h"
#include <QTimer>

namespace Motion {

// One instance per shared camera, or a separate instance for a file/demo.
// All input methods are owner-thread only. SDK callbacks never call the UI.
class Session final : public QObject {
    Q_OBJECT
public:
    enum class Source { Camera, Simulation, Playback };
    enum class Link { Idle, Disabled, Checking, Unsupported, Failed, Starting, Receiving };
    explicit Session(Source source, QObject *parent=nullptr);
    Source source() const { return m_source; }
    Link link() const { return m_link; }
    void setLink(Link link);
    void selectDevice(const QString &device);
    void setStatus(const CxwlDepthMotionStatus &status);
    void setDeviceCapabilities(const CxwlDepthDeviceCapabilities &caps);
    const CxwlDepthDeviceCapabilities &deviceCapabilities() const { return m_deviceCaps; }
    void clearDeviceCapabilities();
    bool hasImu(uint32_t mode) const;
    void clearCapture(const QString &fault={});
    bool push(Packet p);
    const Pose &pose() const { return m_attitude.latest(); }
    const Packet &video() const { return m_video; }
    const Packet &pairedVideo() const { return m_pairedVideo; }
    bool rgbFresh() const;
    bool tofFresh() const;
    bool imagesFresh() const;
    quint64 captureSerial() const { return m_serial; }
    const Packet &depth() const { return m_depth; }
    const RecordingInfo &info() const { return m_info; }
    const Attitude &attitude() const { return m_attitude; }
    const CxwlDepthMotionStatus &status() const { return m_status; }
    quint64 samplesReceived() const { return m_samples; }
    quint64 missingSamples() const { return m_missing; }
    double rate() const;
    bool imuFresh() const;
    bool tripleReady() const;
    void zeroHeading();
    bool setCalibration(QQuaternion q);
    bool setFaceCalibration(const FaceCalibration &fit, const RestSample &upright);
    void clearCalibration();
    // Board time and the physical capture generation must both match.
    std::optional<Pose> poseAt(const QString &generation, quint64 ns) const;
    std::optional<QQuaternion> levelAt(const QString &generation, quint64 ns) const;
    bool startRecording(const QString &parent, bool lossless, QString &error);
    void stopRecording();
    bool draining();
    const Recorder &recorder() const { return m_recorder; }
    void refresh();
signals:
    void updated();
    // Samples are owned by the packet. Copy what is needed before returning.
    void imuBatchAccepted(const Motion::Packet &packet);
    void recordingFinished(const QString &path, const QString &fault);
private:
    friend class Player;
    void applyMount(QQuaternion q, bool calibrated, std::optional<ImuCorrection> correction={});
    bool saveCalibration(QQuaternion q, std::optional<ImuCorrection> correction);
    void resetStreams();
    qint64 clockNs() const;
    void advanceTime(qint64 arrivalNs);
    Source m_source;
    Link m_link=Link::Idle;
    CxwlDepthMotionStatus m_status{};
    CxwlDepthDeviceCapabilities m_deviceCaps{};
    RecordingInfo m_info;
    QString m_device;
    Packet m_video, m_depth, m_pairedVideo;
    quint64 m_serial=0;
    Attitude m_attitude;
    Recorder m_recorder;
    quint64 m_samples=0, m_missing=0, m_firstFifo=0, m_latestFifo=0, m_firstCount=0, m_lastSample=0;
    qint64 m_imuArrival=0, m_virtualNow=0;
    bool m_dirty=false, m_fresh=false, m_rgbFresh=false, m_tofFresh=false;
    QTimer m_notify;
};

} // namespace Motion
