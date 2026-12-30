#pragma once

#include "TactileGloveMapping.h"
#include <QFile>
#include <QTemporaryDir>
#include <functional>
#include <memory>

namespace tactileGlove {

struct RecordingContext {
    bool rightHand = false;
    InstallationMap mapping;
    std::array<std::optional<ArrayReadings>, RegionsPerHand> zero;
    bool wholeHandZero = false;
    QString source;
    quint64 missingPublishedFrames = 0;
};

QJsonObject describeRecording(const RecordingContext &context);

// The recording contains unchanged TGLV packets. The sibling JSON is the context for interpreting them.
class GloveRecordingWriter {
public:
    bool start(const QString &directory, const RecordingContext &context, QString &error);
    bool append(const QByteArray &packet, quint32 seq, quint64 publishedUs, QString &error);
    QString finish(QString &error);
    bool active() const { return bool(m_directory); }
    qint64 frames() const { return m_frames; }

private:
    std::unique_ptr<QTemporaryDir> m_directory;
    QFile m_file;
    QJsonObject m_metadata;
    qint64 m_frames = 0;
    quint64 m_firstUs = 0, m_lastUs = 0, m_gaps = 0;
    quint32 m_lastSeq = 0;
};

class GloveRecordingReader {
public:
    bool open(const QString &path, QString &error);
    void close();
    bool read(int index, QByteArray &packet, WireFrame &frame);
    bool readNative(int index, CxgFrame &frame);
    bool isOpen() const { return m_file && m_file->isOpen(); }
    int frames() const { return m_frames; }
    quint64 firstUs() const { return m_firstUs; }
    quint64 durationUs() const { return m_lastUs - m_firstUs; }
    const std::optional<RecordingContext> &context() const { return m_context; }

private:
    bool readPacket(int index, QByteArray &packet);
    std::unique_ptr<QFile> m_file;
    int m_frames = 0;
    char m_version = 0;
    quint64 m_firstUs = 0, m_lastUs = 0;
    std::optional<RecordingContext> m_context;
};

// The callback receives the completed and total frame counts and returns false to cancel.
bool exportGloveRecording(const QString &recording, const QString &csv, bool fallbackRightHand,
                          QString &error, const std::function<bool(int, int)> &progress = {});

} // namespace tactileGlove
