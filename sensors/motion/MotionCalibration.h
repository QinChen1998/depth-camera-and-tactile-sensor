#pragma once

#include <QJsonObject>
#include <QQuaternion>
#include <QVector>
#include <QVector3D>
#include <optional>

namespace Motion {
struct Packet;

// SI units on the original chip axes. The gyro bias is a prior for the
// total bias, never an additional term to subtract from a recorded seed.
struct ImuCorrection {
    QVector3D offset, scale{1,1,1}, gyro;
    int positions=6;
    bool valid() const;
    QVector3D apply(QVector3D raw) const { return (raw-offset)*scale; }
    QJsonObject json() const;
    static std::optional<ImuCorrection> read(const QJsonObject &obj);
};

struct RestSample {
    QVector3D force, gyro;
};

// Independent of the attitude filter, which may have no valid pose until
// after the accelerometer bias has been measured.
class RestWindow {
public:
    void push(const Packet &packet);
    void clear();
    int progress() const;
    std::optional<RestSample> sample() const;
private:
    quint64 m_first=0, m_last=0, m_sequence=0;
    quint32 m_epoch=0;
    RestSample m_mean;
    int m_count=0;
    float m_forceVar=0, m_gyroVar=0;
};

struct FaceCalibration {
    QQuaternion mount;
    ImuCorrection correction;
    double maxAngle=0;
};

// Pairs in optical coordinates: windows up/down, upright/inverted,
// round window up/down. The independent upright check is not a fit input.
bool fitsNextFace(const QVector<RestSample> &faces, const RestSample &next);
std::optional<FaceCalibration> solveFaces(const QVector<RestSample> &faces);
bool verifyUpright(const FaceCalibration &cal, const RestSample &sample);

} // namespace Motion
