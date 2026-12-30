#pragma once

#include "MotionData.h"
#include <QFile>
#include <QCoreApplication>
#include <QJsonObject>
#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace Motion {

struct RecordingInfo {
    QString generation;
    quint64 epoch = 0;
    quint32 mode = 0;
    bool simulated = false, calibrated = false, lossless = false;
    QQuaternion mount;
    std::optional<ImuCorrection> correction;
    AttitudeSeed initial;
    bool gaps=false;
    int tofMount=CXWL_TOF_MOUNT_UNKNOWN;
    int syncRgbHz=0;
    bool referenceProjectionAllowed() const {
        // The demo uses this exact rig. A physical camera needs a known mount.
        return tofMount==CXWL_TOF_MOUNT_90 || (simulated && tofMount==CXWL_TOF_MOUNT_UNKNOWN);
    }
    bool accepts(const Packet &p) const {
        return p.sessionEpoch == epoch && p.generation == generation && p.mode == mode && p.syncRgbHz == syncRgbHz;
    }
};

class Recorder {
    Q_DECLARE_TR_FUNCTIONS(Motion::Recorder)
public:
    ~Recorder();
    bool start(const QString &parent, const RecordingInfo &info, QString &error);
    bool submit(const Packet &packet);
    void stop(const QString &fault = {});
    bool open() const { return m_thread.joinable(); }
    bool writing() const { return open() && !m_stop; }
    bool finished() const { return m_finished; }
    void join();
    QString directory() const { return m_directory; }
    quint64 count(Stream stream) const { return m_counts[int(stream)].load(); }
    QString error() const;
    qint64 elapsedNs() const { return m_elapsedNs.load(); }
private:
    void run();
    void write();
    RecordingInfo m_info;
    std::thread m_thread;
    std::atomic<qint64> m_elapsedNs{0};
    std::atomic_bool m_stop{false}, m_finished{false};
    std::array<std::atomic<quint64>,3> m_counts{};
    mutable std::mutex m_mutex;
    std::condition_variable m_ready;
    std::deque<Packet> m_queue;
    qsizetype m_bytes = 0;
    QString m_directory, m_error;
};

// File names are fixed by the format. No paths from the JSON are opened.
class Reader {
    Q_DECLARE_TR_FUNCTIONS(Motion::Reader)
public:
    bool open(const QString &fileOrDirectory, QString &error);
    void close();
    const RecordingInfo &info() const { return m_info; }
    const QByteArray &sessionHash() const { return m_sessionHash; }
    qsizetype size() const { return m_index.size(); }
    qint64 rgbFrames() const { return m_rgbFrames; }
    qint64 invalidImuTimes() const { return m_invalidImuTimes; }
    quint64 sequence(qsizetype index) const { return m_index.at(index).sequence; }
    Stream stream(qsizetype index) const { return m_index.at(index).stream; }
    qint64 elapsed(qsizetype index) const { return m_index.at(index).elapsedNs; }
    qint64 duration() const { return m_index.isEmpty() ? 0 : m_index.back().elapsedNs; }
    qint64 startNs() const { return m_start; }
    bool read(qsizetype index, Packet &packet, QString &error);
private:
    struct Entry {
        qint64 elapsedNs = 0, offset = 0;
        int length = 0;
        Stream stream = Stream::Imu;
        quint64 sequence = 0, sourceNs = 0, missing = 0;
        quint32 imuEpoch = 0, discontinuity = 0;
        QJsonObject sync;
    };
    RecordingInfo m_info;
    QVector<Entry> m_index;
    QByteArray m_sessionHash;
    std::array<QFile,3> m_files;
    qint64 m_start = 0, m_rgbFrames = 0, m_invalidImuTimes = 0;
    QSize m_rgbSize;
};

} // namespace Motion
