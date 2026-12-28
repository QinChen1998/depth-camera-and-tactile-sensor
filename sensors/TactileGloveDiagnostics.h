#pragma once
#include "TactileGloveRecording.h"
#include <QDateTime>
#include <QMap>
#include <vector>

namespace tactileGlove {

// Owned by the reader while collecting. Only endTrace() transfers it to the
// report writer. No port is opened by the writer or from the GUI thread.
struct GloveDiagnostic {
    static constexpr int DurationMs = 8000;
    struct Snapshot { qint64 at; CxgUsbDiagnostics stats; };
    QDateTime started = QDateTime::currentDateTimeUtc();
    qint64 startUs = 0, elapsedMs = 0;
    int hz = CXG_USB_MAX_HZ, hand = 0;
    bool legacy = false, strict = false, probe = false, offline = false;
    QString previousError, snapshotError, sessionError;
    CxgResult result = CXG_OK;
    InstallationMap mapping;
    bool wholeHandZero = false;
    std::array<std::optional<ArrayReadings>, RegionsPerHand> zero;
    QJsonObject streamBefore;
    std::vector<GloveReader::Sample> frames;
    std::vector<Snapshot> snapshots;
    unsigned dropped = 0;
    void append(const CxgFrame &frame, qint64 at);
    void snapshot(const CxgUsbDiagnostics &stats, qint64 at);
    QMap<QString,QByteArray> files(QString &summary) const;
    QString write(const QString &file, QString &summary) const;
};
} // namespace tactileGlove
