#pragma once

#include <CxwlGlove.h>
#include <QByteArray>
#include <QElapsedTimer>
#include <QMutex>
#include <QThread>
#include <array>
#include <deque>
#include <memory>

struct CxgHealthTracker; // Opaque tracker type is absent from SDK 2.0 headers.

namespace tactileGlove {

// Resolve the app-local DLL only when the glove is used. The other sensors and simulation
// remain usable if the optional hardware runtime is missing or incompatible.
QString gloveSdkError();
QString gloveSdkVersion();
bool gloveSdkSupportsHealth();
bool decodeSdkFrame(const QByteArray &packet, CxgFrame &frame);
QByteArray encodeSdkFrame(const CxgFrame &frame);

struct InstallationMap;

// SDK 2.1 diagnostics are advisory. Keep their masks in wire-slot coordinates until
// the UI has selected an installation map and a physical point.
class GloveHealth {
public:
    struct Region {
        quint32 stuck = 0, jump = 0, saturated = 0;
        quint32 warnings() const { return stuck | jump | saturated; }
    };
    void configure(const InstallationMap &mapping);
    void reset();
    void observe(const CxgFrame &frame);
    std::array<Region, CXG_REGION_COUNT> regions{}; // anatomical order
    quint32 lostChannels = 0;
    bool valid = false;
private:
    struct Release { void operator()(CxgHealthTracker *handle) const noexcept; };
    std::unique_ptr<CxgHealthTracker, Release> m_tracker;
};

// One owner performs every operation on the session, including stop and close.
// No USB operation is performed by the UI thread.
class GloveReader final : public QThread {
    Q_OBJECT
public:
    struct Sample {
        CxgFrame frame;
        qint64 arrivalUs;
    };

    explicit GloveReader(QElapsedTimer clock, QObject *parent = nullptr, const QString &recording = {}, bool strict = false);
    ~GloveReader() override;
    std::deque<Sample> takePending();

    // Read only after finished(). Copy LastError on the worker before any other SDK call.
    CxgResult result = CXG_OK;
    QString detail;

signals:
    void framesReady();

protected:
    void run() override;

private:
    QElapsedTimer m_clock;
    QString m_recording;
    bool m_strict;
    QMutex m_lock;
    std::deque<Sample> m_pending;
};

} // namespace tactileGlove
