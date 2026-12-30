#include "MotionData.h"
#include <QMatrix3x3>
#include <QJsonArray>
#include <QtMath>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>

namespace Motion {
namespace {
constexpr float Gravity = 9.80665f;
constexpr quint64 MaxStepNs = 5000000; // Discard long intervals instead of integrating across a gap.
constexpr quint64 PoseSkewNs = 50000000;
const QVector3D Up(0, -1, 0);
const QVector3D Forward(0, 0, 1);
QVector3D vectorOf(const float a[3]) { return {a[0], a[1], a[2]}; }
bool finite(const QVector3D &v) {
    return std::isfinite(v.x()) && std::isfinite(v.y()) && std::isfinite(v.z());
}
bool clipped(const QVector3D &a, float limit) {
    return std::max({std::abs(a.x()), std::abs(a.y()), std::abs(a.z())}) >= limit;
}
bool atRawLimit(const int16_t (&axis)[3]) {
    for (auto value : axis)
        if (value == std::numeric_limits<int16_t>::min() || value == std::numeric_limits<int16_t>::max())
            return true;
    return false;
}
bool copyPlane(QByteArray &out, const CxwlDepthImage &image, QSize grid, uint32_t format, int bytes) {
    const auto stride = quint64(grid.width()) * bytes;
    if (grid.isEmpty() || grid.width() > 48 || grid.height() > 32 || !image.data
        || image.width != uint32_t(grid.width()) || image.height != uint32_t(grid.height())
        || image.pixel_format != format || image.row_stride_bytes < stride
        || image.byte_count < quint64(grid.height() - 1) * image.row_stride_bytes + stride) return false;
    out.resize(grid.height() * stride);
    for (int y = 0; y < grid.height(); ++y)
        std::memcpy(out.data() + y * stride,
                    static_cast<const char *>(image.data) + quint64(y) * image.row_stride_bytes, stride);
    return true;
}
}

qint64 Packet::nowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

Packet Packet::fromImage(const CxwlDepthFrame &frame) {
    Packet p;
    p.arrivalNs = nowNs();
    p.stream = frame.stream == CXWL_DEPTH_STREAM_VIDEO ? Stream::Rgb : Stream::Tof;
    p.generation = QString::fromUtf8(frame.capture_generation_utf8);
    p.sessionEpoch = frame.session_epoch;
    p.sequence = frame.sequence;
    p.sourceNs = frame.timestamp_ns;
    p.mode = frame.mode;
    return p;
}

bool Packet::validSync(Stream stream, quint64 sequence, quint64 ns, int hz, const QJsonObject &g) {
    if (hz!=0 && hz!=15 && hz!=30) return false;
    if (!hz || stream==Stream::Imu) return g.isEmpty();
    if (g.isEmpty()) return stream==Stream::Rgb && hz==30;
    const auto rgb=g["rgb_ns"].toInteger(), tof=g["tof_ns"].toInteger(), imu=g["imu_ns"].toInteger();
    if (rgb<=0 || tof<=0 || imu<=0 || g["rgb_sequence"].toInteger()<=0 || g["tof_sequence"].toInteger()<=0
        || g["imu_sequence"].toInteger()<=0 || g["imu_epoch"].toInteger(-1)<0
        || g["tick24"].toInteger(-1)<0 || g["tick24"].toInteger()>0xffffff) return false;
    const auto span=std::max({rgb,tof,imu})-std::min({rgb,tof,imu});
    if (span!=g["span_ns"].toInteger(-1) || g["bound_ns"].toInteger(-1)<span
        || g["bound_ns"].toInteger()>=5000000 || std::abs(rgb-imu)>=1000000) return false;
    for (const auto key:{"gyro_rad_s","specific_force_m_s2"}) {
        const auto axes=g[key].toArray();
        if (axes.size()!=3) return false;
        for (const auto &axis:axes) if (!axis.isDouble() || !std::isfinite(axis.toDouble())) return false;
    }
    return stream==Stream::Rgb ? rgb==qint64(ns) && g["rgb_sequence"].toInteger()==qint64(sequence)
                              : tof==qint64(ns) && g["tof_sequence"].toInteger()==qint64(sequence);
}

bool Packet::readSync(const CxwlDepthFrameEx &frame, const QJsonObject &meta, int hz) {
    const auto &f=frame.frame;
    if (!hz || stream==Stream::Imu || f.clock_domain!=CXWL_DEPTH_CLOCK_BOARD_MONOTONIC
        || f.session_epoch!=sessionEpoch || f.sequence!=sequence || f.timestamp_ns!=sourceNs
        || f.mode!=mode || generation!=QString::fromUtf8(f.capture_generation_utf8)
        || meta["protocol"]!="SYN1" || meta["rgb_hz"]!=hz || meta["source_generation"]!=generation) return false;
    const auto group=meta["sync"].toObject();
    if (!validSync(stream,sequence,sourceNs,hz,group)) return false;
    const auto *color=CxwlDepth_SynchronizedColor(&frame);
    const auto *pair=CxwlDepth_SynchronizedFrame(&frame);
    if (group.isEmpty()) {
        if (meta.contains("sync") || meta["sync_role"]!="intermediate" || color || pair
            || frame.size!=sizeof(frame) || f.stream!=CXWL_DEPTH_STREAM_VIDEO
            || meta["rgb_ns"].toInteger()!=qint64(sourceNs) || meta["rgb_sequence"].toInteger()!=qint64(sequence)) return false;
    } else {
        if (meta["sync_role"]!="paired" || meta["tof_sequence"]!=group["tof_sequence"]
            || meta["tof_timestamp_ns"]!=group["tof_ns"] || meta["tof_reused"]!=false) return false;
        if (stream==Stream::Rgb) {
            if (!color || qint64(color->tof_sequence)!=group["tof_sequence"].toInteger()
                || qint64(color->tof_ns)!=group["tof_ns"].toInteger()) return false;
        } else {
            if (!pair || qint64(pair->rgb_ns)!=group["rgb_ns"].toInteger()
                || pair->rgb_sequence!=group["rgb_sequence"].toInteger()
                || pair->imu_epoch!=group["imu_epoch"].toInteger()
                || qint64(pair->imu.sequence)!=group["imu_sequence"].toInteger()
                || qint64(pair->imu.timestamp_ns)!=group["imu_ns"].toInteger()
                || pair->imu.tick24!=group["tick24"].toInteger()
                || qint64(pair->span_ns)!=group["span_ns"].toInteger()
                || qint64(pair->bound_ns)!=group["bound_ns"].toInteger()
                || pair->warning!=group["warning"].toInteger(-1)) return false;
            for (int i=0;i<3;++i) {
                if (float(group["gyro_rad_s"].toArray().at(i).toDouble())!=pair->imu.gyro_rad_s[i]
                    || float(group["specific_force_m_s2"].toArray().at(i).toDouble())!=pair->imu.specific_force_m_s2[i])
                    return false;
            }
        }
    }
    sync=group; syncRgbHz=hz;
    return true;
}

bool Packet::pairedWith(const Packet &other) const {
    return stream==Stream::Tof && other.stream==Stream::Rgb && syncRgbHz && syncRgbHz==other.syncRgbHz
        && sessionEpoch==other.sessionEpoch && generation==other.generation && mode==other.mode
        && !sync.isEmpty() && sync==other.sync && sync["rgb_sequence"].toInteger()==qint64(other.sequence)
        && sync["tof_sequence"].toInteger()==qint64(sequence) && sync["tof_ns"].toInteger()==qint64(sourceNs)
        && sync["rgb_ns"].toInteger()==qint64(other.sourceNs);
}

bool Packet::setTof(const CxwlDepthFrameEx &frame, const QByteArray &depth, const CxwlDepthFrame &cloud) {
    const auto &f = frame.frame;
    if (frame.size<sizeof(frame) || f.size<sizeof(f) || cloud.size<sizeof(cloud)
        || f.session_epoch!=sessionEpoch || f.mode!=mode || f.sequence!=sequence || f.timestamp_ns!=sourceNs
        || generation!=QString::fromUtf8(f.capture_generation_utf8)
        || qstrcmp(f.device_id_utf8,cloud.device_id_utf8)!=0) return false;
    grid = QSize(int(f.image.width), int(f.image.height));
    if (stream != Stream::Tof || f.stream != CXWL_DEPTH_STREAM_DEPTH || cloud.stream!=CXWL_DEPTH_STREAM_POINT_CLOUD
        || cloud.coordinate!=CXWL_DEPTH_COORDINATE_SENSOR_XYZ || f.clock_domain != CXWL_DEPTH_CLOCK_BOARD_MONOTONIC
        || f.coordinate != CXWL_DEPTH_COORDINATE_SENSOR_RADIAL
        || f.image.pixel_format != CXWL_DEPTH_PIXEL_F32_LE || cloud.clock_domain != f.clock_domain
        || cloud.session_epoch != sessionEpoch || cloud.mode != mode || cloud.sequence != sequence
        || cloud.timestamp_ns != sourceNs || generation != QString::fromUtf8(cloud.capture_generation_utf8)
        || !copyPlane(snr, frame.snr, grid, CXWL_DEPTH_PIXEL_U8, 1)
        || !copyPlane(mask, frame.valid_mask, grid, CXWL_DEPTH_PIXEL_U8, 1)
        || !copyPlane(xyz, cloud.image, grid, CXWL_DEPTH_PIXEL_XYZ_F32_LE, 12)) return false;
    radial = depth;
    return valid();
}

Packet Packet::fromImu(const CxwlDepthImuBatch &batch, quint32 mode) {
    Packet p;
    if (batch.size < sizeof(batch) || !batch.samples || !batch.count || batch.count > 24) return p;
    p.arrivalNs = nowNs();
    p.sessionEpoch = batch.session_epoch;
    p.generation = QString::fromUtf8(batch.capture_generation_utf8);
    p.mode = mode;
    p.sequence = batch.first_sequence;
    p.sourceNs = batch.fifo_done_ns;
    p.imuEpoch = batch.imu_epoch;
    p.discontinuity = batch.discontinuity;
    p.missing = batch.known_missing_before;
    p.samples = QVector<CxwlDepthImuSample>(batch.samples, batch.samples + batch.count);
    return p;
}

bool Packet::valid() const {
    // The on-disk JSON stores signed 64-bit clock and sequence values.
    if (mode < 1 || mode > 6 || !sequence || sequence>INT64_MAX-24 || !sourceNs || sourceNs>INT64_MAX
        || sessionEpoch>INT64_MAX || missing>INT64_MAX || arrivalNs <= 0
        || generation.isEmpty() || generation.size() > 128
        || !validSync(stream,sequence,sourceNs,syncRgbHz,sync)) return false;
    if (stream == Stream::Rgb)
        return !rgb.isNull() && rgb.format() == QImage::Format_RGB888
            && rgb.width() <= 2304 && rgb.height() <= 1296;
    if (stream == Stream::Tof) {
        if (grid != (mode <= 2 ? QSize(48,32) : mode <= 4 ? QSize(8,8) : QSize(16,16))) return false;
        const qsizetype n = grid.width() * grid.height();
        if (radial.size()!=4*n || snr.size()!=n || mask.size()!=n || xyz.size()!=12*n) return false;
        for (qsizetype i=0;i<n;++i) {
            float range=0;
            std::memcpy(&range,radial.constData()+4*i,4);
            if (quint8(mask[i])>1 || !std::isfinite(range) || range<0 || range>16.384f || (!mask[i] && range>0)) return false;
        }
        return true;
    }
    if (stream!=Stream::Imu || samples.isEmpty() || samples.size() > 24) return false;
    for (qsizetype i = 0; i < samples.size(); ++i) {
        const auto &s = samples[i];
        if (s.sequence != sequence + i || s.tick24 > 0xffffffu
            || !finite(vectorOf(s.specific_force_m_s2)) || !finite(vectorOf(s.gyro_rad_s))
            || ((s.flags & CXWL_IMU_TIME_VALID) && !s.timestamp_ns)
            || ((s.flags & CXWL_IMU_INTERVAL_VALID)
                && (!(s.flags & CXWL_IMU_TIME_VALID) || s.earliest_ns > s.timestamp_ns || s.latest_ns < s.timestamp_ns)))
            return false;
    }
    return true;
}

qsizetype Packet::memoryCost() const {
    return sizeof(Packet) + (sync.isEmpty()?0:2048) + generation.size()*2 + rgb.sizeInBytes() + radial.size() + snr.size() + mask.size()
        + xyz.size() + samples.size()*sizeof(CxwlDepthImuSample);
}

double Pose::roll() const {
    const auto up = orientation.conjugated().rotatedVector(Up);
    return qRadiansToDegrees(std::atan2(-up.x(), -up.y()));
}
double Pose::pitch() const {
    const auto up = orientation.conjugated().rotatedVector(Up);
    return qRadiansToDegrees(std::asin(std::clamp(up.z(), -1.f, 1.f)));
}
double Pose::heading() const {
    const auto front = orientation.rotatedVector(Forward);
    return qRadiansToDegrees(std::atan2(front.x(), front.z()));
}
QVector3D Pose::levelUp(LevelReference reference) const {
    const auto up=orientation.conjugated().rotatedVector(Up);
    // With USB above the two windows, +X is up. Express gravity in the
    // selected in-plane basis before estimating tilt, keeping optical Z.
    return reference==LevelReference::UsbUp ? QVector3D(up.y(),-up.x(),up.z()) : up;
}
QQuaternion Pose::cloudLevelRotation(LevelReference reference) const {
    // The SDK image is mirrored. The scene uses -XYZ with +Y pointing up.
    const auto up=-levelUp(reference);
    const double radius=std::hypot(double(up.x()),double(up.z()));
    // Near 180 degrees rotationTo() can snap to an arbitrary flip axis.
    // atan2 keeps the measured tilt and the cross product gives up × +Y.
    if (radius<1.e-7) return up.y()<0 ? QQuaternion(0,0,0,1) : QQuaternion();
    const QVector3D axis(float(-up.z()/radius),0,float(up.x()/radius));
    return QQuaternion::fromAxisAndAngle(axis,float(qRadiansToDegrees(std::atan2(radius,up.y()))));
}
QQuaternion Pose::levelRotation() const {
    // Shortest rotation removes tilt, without using the drifting integrated heading.
    return QQuaternion::rotationTo(orientation.conjugated().rotatedVector(Up), Up).normalized();
}

bool validRotation(const QQuaternion &q) {
    return std::isfinite(q.lengthSquared()) && std::abs(q.lengthSquared() - 1.f) < .001f;
}

std::optional<QQuaternion> solveMount(QVector3D ahead, QVector3D overhead) {
    if (!finite(ahead) || !finite(overhead) || std::abs(ahead.length() - Gravity) > .65f
        || std::abs(overhead.length() - Gravity) > .65f) return {};
    const auto y = -ahead.normalized();
    if (std::abs(QVector3D::dotProduct(y, overhead.normalized())) > .18f) return {};
    const auto x = QVector3D::crossProduct(y, overhead).normalized();
    const auto z = QVector3D::crossProduct(x, y).normalized();
    QMatrix3x3 transform;
    for (int i = 0; i < 3; ++i) {
        transform(0,i) = x[i]; transform(1,i) = y[i]; transform(2,i) = z[i];
    }
    auto q = QQuaternion::fromRotationMatrix(transform).normalized();
    if (!validRotation(q)) return {};
    return q;
}

bool AttitudeSeed::valid() const {
    return sequence && boardNs && validRotation(orientation) && finite(bias) && bias.length()<.2f;
}
AttitudeSeed Attitude::snapshot() const {
    if (!m_pose.valid || m_pendingTick) return {};
    return {m_pose.orientation, m_bias, m_lastNs, m_lastSequence, m_lastEpoch};
}
void Attitude::restore(const AttitudeSeed &seed) {
    reset();
    if (!seed.valid()) return;
    m_pose.valid=true;
    m_pose.orientation=seed.orientation.normalized();
    m_pose.boardNs=m_lastNs=seed.boardNs;
    m_lastSequence=seed.sequence;
    m_lastEpoch=seed.imuEpoch;
    m_bias=seed.bias;
    m_history.push_back(m_pose);
}
void Attitude::reset() {
    const auto mount = m_mount;
    const auto correction = m_correction;
    *this = Attitude{};
    m_mount = mount;
    m_correction = correction;
    if (m_correction) m_bias=m_mount.rotatedVector(m_correction->gyro);
}
void Attitude::setMount(QQuaternion q,std::optional<ImuCorrection> correction) {
    if (!validRotation(q) || (correction && !correction->valid())) return;
    m_mount = q.normalized();
    m_correction=correction;
    reset();
}
void Attitude::loseContinuity() {
    if (m_lastNs || m_pose.valid) ++m_resets;
    m_history.clear();
    m_pendingTick = false;
    m_lastNs = 0;
    m_pose = {};
    m_bias = m_correction ? m_mount.rotatedVector(m_correction->gyro) : QVector3D{};
    clearRest();
}
void Attitude::clearRest() {
    m_restGyro = m_restAccel = {};
    m_tiltReady=false;
    m_gyroVariance = m_accelVariance = 0;
    m_quietCount = 0;
    m_quietSeconds = 0;
}

bool Attitude::updateRest(const QVector3D &rawAccel, const QVector3D &gyro, double dt) {
    // A quiet sensor can have a DC offset close to the bias limit. Apply that
    // limit to the mean, with independent bounds on spikes and vibration.
    m_tiltReady=false;
    if (std::abs(rawAccel.length() - Gravity) >= .30f ||
        (gyro - m_bias).length() >= (m_pose.valid || m_correction ? .05f : .11f) ||
        (m_quietCount && (rawAccel - m_restAccel).length() >= .42f)) {
        clearRest();
        return false;
    }
    // Online vector variance. Cap the weight of the history so the reference
    // can track slowly changing bias without accumulating an unbounded buffer.
    if (m_quietCount) m_quietSeconds += dt;
    m_quietCount = std::min(m_quietCount+1, 500);
    const float weight = 1.f / m_quietCount;
    auto update = [weight](const QVector3D &value, QVector3D &mean, float &variance) {
        const auto delta = value - mean;
        mean += weight * delta;
        variance = (1.f - weight) * (variance + weight * delta.lengthSquared());
    };
    update(gyro, m_restGyro, m_gyroVariance);
    update(rawAccel, m_restAccel, m_accelVariance);
    if (m_quietSeconds < .32) return false;
    // LSM6DS3TR-C Table 3 gives a typical zero-rate level per chip
    // axis. A static vector can exceed 0.055 rad/s even while each axis
    // stays below 3 deg/s. Retain an additional bound on the vector norm.
    const bool rateTooHigh = m_pose.valid || m_correction
        ? (m_restGyro - m_bias).length() >= .010f
        : m_restGyro.length() >= .070f ||
          clipped(m_mount.conjugated().rotatedVector(m_restGyro), qDegreesToRadians(3.f));
    // With a measured prior, small oscillations can leave a reliable gravity
    // direction but cannot establish a new zero rate. Require a longer valid
    // interval, a tight mean residual and low force noise. Never mark it still.
    if (!m_pose.valid && m_correction && m_gyroVariance>=.015f*.015f
        && m_gyroVariance<.022f*.022f && m_accelVariance<.065f*.065f
        && (m_restGyro-m_bias).length()<.005f && std::abs(m_restAccel.length()-Gravity)<.12f) {
        m_tiltReady=m_quietSeconds>=.75;
        return false;
    }
    if (rateTooHigh ||
        m_gyroVariance >= .015f*.015f || m_accelVariance >= .09f*.09f ||
        std::abs(m_restAccel.length() - Gravity) >= .30f) {
        clearRest();
        return false;
    }
    return true;
}
void Attitude::zeroHeading() {
    if (!m_pose.valid || std::abs(m_pose.pitch()) > 88) return;
    const auto offset = QQuaternion::fromAxisAndAngle(0, 1, 0, -float(m_pose.heading()));
    m_pose.orientation = (offset * m_pose.orientation).normalized();
    for (auto &p : m_history) p.orientation = (offset * p.orientation).normalized();
}

bool validImuTime(const CxwlDepthImuSample &s) {
    return (s.flags & CXWL_IMU_TIME_VALID) && !(s.flags & (CXWL_IMU_CLOCK_RESET | CXWL_IMU_TIME_WARMUP
                                                        | CXWL_IMU_NO_FIT | CXWL_IMU_TICK_REJECTED));
}
bool rawImuLimit(const CxwlDepthImuSample &s) {
    return atRawLimit(s.accel_raw) || atRawLimit(s.gyro_raw);
}
bool Attitude::nearRest(const CxwlDepthImuSample &s) const {
    const auto raw=vectorOf(s.specific_force_m_s2);
    return m_pose.valid && m_pose.stationary && !rawImuLimit(s)
        && ((m_correction?m_correction->apply(raw):raw) - m_restAccel).length() < .18f
        && (m_mount.rotatedVector(vectorOf(s.gyro_rad_s)) - m_bias).length() < .04f;
}

void Attitude::push(const Packet &p) {
    if (p.stream != Stream::Imu || !p.valid()) return;
    if (p.discontinuity || p.missing || (m_lastSequence && (m_lastEpoch != p.imuEpoch || p.sequence != m_lastSequence + 1)))
        loseContinuity();
    m_lastEpoch = p.imuEpoch;
    for (const auto &s : p.samples) {
        m_lastSequence = s.sequence;
        if (!validImuTime(s)) {
            ++m_invalidTimes;
            // A single rejected counter is not proof of lost measurements.
            // Keep the last *dated* pose while waiting for a second good
            // anchor. Never integrate this sample or give it a timestamp.
            if (!m_pendingTick && s.flags == CXWL_IMU_TICK_REJECTED && nearRest(s)) {
                m_pendingTick = true;
                continue;
            }
            loseContinuity();
            continue;
        }
        step(s);
    }
}

void Attitude::step(const CxwlDepthImuSample &s) {
    if (m_pendingTick) {
        // Unthrottled SDK IMU at ~1.72 kHz, 24-bit chip counter. Both real
        // endpoints must agree on two sample periods, including at wrap.
        const auto elapsed = s.timestamp_ns - m_lastNs;
        const auto ticks = (s.tick24 - m_lastTick) & 0xffffffu;
        m_pendingTick = false;
        if (s.timestamp_ns <= m_lastNs || elapsed < 1000000 || elapsed > 1300000
            || ticks < 44 || ticks > 52 || !nearRest(s))
            loseContinuity();
        else
            ++m_isolatedTicks;
    }
    if (m_lastNs && (s.timestamp_ns <= m_lastNs || s.timestamp_ns - m_lastNs > MaxStepNs)) loseContinuity();
    const double dt = m_lastNs ? (s.timestamp_ns - m_lastNs)*1e-9 : 0.;
    m_lastNs = s.timestamp_ns;
    m_lastTick = s.tick24;
    const auto rawAccel = vectorOf(s.specific_force_m_s2);
    const auto rawGyro = vectorOf(s.gyro_rad_s);
    // At 0.061 mg/LSB even +32767 falls just below 1.999 g.
    if (rawImuLimit(s)
        || clipped(rawAccel, 1.999f * Gravity) || clipped(rawGyro, qDegreesToRadians(249.9f))) {
        loseContinuity();
        m_pose.saturated = true;
        return;
    }
    m_pose.saturated = false;
    m_pose.boardNs = m_lastNs;
    const auto corrected=m_correction?m_correction->apply(rawAccel):rawAccel;
    const auto a = m_mount.rotatedVector(corrected);
    const auto w = m_mount.rotatedVector(rawGyro);
    m_pose.acceleration = a;
    m_pose.angularRate = m_correction ? w-m_bias : w;
    const float deviation = std::abs(a.length() - Gravity);
    m_pose.stationary = updateRest(corrected, w, dt);
    m_pose.rawGravity = m_restAccel;
    if (!m_pose.valid) {
        if (!m_pose.stationary && !m_tiltReady) return;
        if (m_pose.stationary) m_bias = m_restGyro;
        m_pose.orientation = QQuaternion::rotationTo(m_mount.rotatedVector(m_restAccel), Up).normalized();
        m_pose.valid = true;
    } else {
        if (m_pose.stationary)
            m_bias += (m_restGyro - m_bias) * float(1.-std::exp(-dt/8.));
        const auto omega = w - m_bias;
        auto &q = m_pose.orientation;
        const float rate = omega.length();
        if (rate > 1e-6f)
            q = (q * QQuaternion::fromAxisAndAngle(omega/rate, qRadiansToDegrees(float(rate*dt)))).normalized();
        // Complementary tilt correction. Withhold gravity correction during acceleration.
        if (deviation < .8f) {
            const auto predicted = q.rotatedVector(a.normalized());
            const auto alignment = QVector3D::dotProduct(predicted, Up);
            if (m_pose.stationary || alignment > .966f) {
                const auto correction = QQuaternion::rotationTo(predicted, Up);
                const float gain = float(1.-std::exp(-dt*(m_pose.stationary ? 5. : 1.5))) * (1.f-deviation/.8f);
                q = (QQuaternion::slerp(QQuaternion(), correction, gain) * q).normalized();
            }
        }
        if (!validRotation(q)) { loseContinuity(); return; }
    }
    // Retain fine-grained poses for time matching, independent of UI refresh.
    if (m_history.empty() || m_pose.boardNs - m_history.back().boardNs >= 2000000)
        m_history.push_back(m_pose);
    while (!m_history.empty() && m_pose.boardNs - m_history.front().boardNs > 1500000000)
        m_history.pop_front();
}

std::optional<Pose> Attitude::at(quint64 ns) const {
    if (!ns || m_history.empty() || !m_pose.valid || (m_pendingTick && ns > m_pose.boardNs)) return {};
    if (ns >= m_pose.boardNs) return ns - m_pose.boardNs <= PoseSkewNs ? std::optional<Pose>(m_pose) : std::nullopt;
    const auto hi = std::lower_bound(m_history.cbegin(), m_history.cend(), ns,
        [](const Pose &p, quint64 t){return p.boardNs < t;});
    if (hi == m_history.cbegin()) return hi->boardNs - ns <= PoseSkewNs ? std::optional<Pose>(*hi) : std::nullopt;
    const auto &b = hi == m_history.cend() ? m_pose : *hi;
    auto p = *std::prev(hi);
    if (ns - p.boardNs > PoseSkewNs || b.boardNs - ns > PoseSkewNs) return {};
    p.orientation = QQuaternion::slerp(p.orientation, b.orientation,
        float(ns - p.boardNs)/float(b.boardNs - p.boardNs)).normalized();
    p.boardNs = ns;
    return p;
}

} // namespace Motion
