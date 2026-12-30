#pragma once

#include "MotionCalibration.h"
#include <DepthSdk.h>
#include <QByteArray>
#include <QImage>
#include <QJsonObject>
#include <QQuaternion>
#include <QVector>
#include <deque>
#include <optional>

namespace Motion {

// Immutable after leaving the SDK owner thread. No SDK callback pointer survives.
enum class Stream { Rgb, Tof, Imu };
struct Packet {
    Stream stream = Stream::Imu;
    QString generation;
    quint64 sessionEpoch = 0, sequence = 0, sourceNs = 0;
    qint64 arrivalNs = 0;
    quint32 mode = 0;
    // SYN1 image callbacks share the same group descriptor. A 30 Hz
    // intermediate RGB image has an empty descriptor and no matching depth.
    int syncRgbHz = 0;
    QJsonObject sync;
    QImage rgb;
    QSize grid;
    QByteArray radial, snr, mask, xyz;
    quint32 imuEpoch = 0, discontinuity = 0;
    quint64 missing = 0;
    QVector<CxwlDepthImuSample> samples;

    static qint64 nowNs();
    static Packet fromImu(const CxwlDepthImuBatch &batch, quint32 mode);
    static Packet fromImage(const CxwlDepthFrame &frame);
    bool readSync(const CxwlDepthFrameEx &frame, const QJsonObject &metadata, int hz);
    static bool validSync(Stream stream, quint64 sequence, quint64 ns, int hz, const QJsonObject &group);
    bool pairedWith(const Packet &other) const;
    bool setTof(const CxwlDepthFrameEx &frame, const QByteArray &depth, const CxwlDepthFrame &cloud);
    bool valid() const;
    qsizetype memoryCost() const;
};

// Display choice shared by the level and the spatial cloud. The measured
// pose, camera model, RGB projection and recorded optical axes stay physical.
enum class LevelReference { UsbUp, Landscape };

struct Pose {
    QQuaternion orientation; // optical axes (right, down, forward) to a gravity-aligned frame
    QVector3D acceleration, angularRate, rawGravity;
    quint64 boardNs = 0;
    bool valid = false, stationary = false, saturated = false;
    double roll() const;
    double pitch() const;
    double heading() const;
    QVector3D levelUp(LevelReference reference) const;
    QQuaternion cloudLevelRotation(LevelReference reference) const;
    QQuaternion levelRotation() const;
};

// A stationary upright look ahead, followed by a stationary look at the ceiling.
// Inputs are raw specific force on the chip axes, not gravity-compensated data.
std::optional<QQuaternion> solveMount(QVector3D forwardPose, QVector3D upwardPose);
bool validRotation(const QQuaternion &q);
bool validImuTime(const CxwlDepthImuSample &sample);
bool rawImuLimit(const CxwlDepthImuSample &sample);

struct AttitudeSeed {
    QQuaternion orientation;
    QVector3D bias;
    quint64 boardNs=0, sequence=0;
    quint32 imuEpoch=0;
    bool valid() const;
};

class Attitude {
public:
    void reset();
    // Invalidate the current solution, retaining diagnostics for this capture.
    void loseContinuity();
    void setMount(QQuaternion sensorToOptical, std::optional<ImuCorrection> correction={});
    AttitudeSeed snapshot() const;
    void restore(const AttitudeSeed &seed);
    void zeroHeading();
    void push(const Packet &packet);
    const Pose &latest() const { return m_pose; }
    std::optional<Pose> at(quint64 boardNs) const;
    quint64 resets() const { return m_resets; }
    quint64 invalidTimes() const { return m_invalidTimes; }
    quint64 isolatedTicks() const { return m_isolatedTicks; }
    const QVector3D &bias() const { return m_bias; }
private:
    void step(const CxwlDepthImuSample &s);
    bool nearRest(const CxwlDepthImuSample &s) const;
    void clearRest();
    bool updateRest(const QVector3D &rawAccel, const QVector3D &gyro, double dt);
    QQuaternion m_mount;
    std::optional<ImuCorrection> m_correction;
    QVector3D m_bias, m_restGyro, m_restAccel;
    Pose m_pose;
    std::deque<Pose> m_history;
    quint64 m_lastSequence = 0, m_lastNs = 0, m_resets = 0, m_invalidTimes = 0;
    quint64 m_isolatedTicks = 0;
    quint32 m_lastEpoch = 0, m_lastTick = 0;
    bool m_pendingTick = false;
    bool m_tiltReady = false;
    float m_gyroVariance = 0, m_accelVariance = 0;
    double m_quietSeconds = 0;
    int m_quietCount = 0;
};

} // namespace Motion
