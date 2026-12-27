#pragma once
#include "TactileFrame.h"
#include "LatestSensorFrameBuffer.h"
#include <QThread>
#include <QPointer>
#include <QByteArray>
#include <functional>
#include <memory>

int runTactileSerialTests(const QString &path);
int runTactileVisualizationTests(const QString &path);

namespace tactile {
bool sdkCompatible();
QStringList sdkSerialPorts();
enum class AutoZeroPhase { Inactive, Collecting, Complete, Failed };
struct AutoZeroResult {
    AutoZeroPhase phase = AutoZeroPhase::Inactive;
    Frame baseline;
    bool started = false;
    int sampleCount = 0, elapsedMs = 0;
};
struct SerialSettings {
    QString port;
    int baud = 921600, slave = 1, type = 0, timeoutMs = 250, intervalMs = 10;
    bool verifyCrc = true;
    bool valid() const;
};
struct SerialSample {
    SerialSettings settings;
    Frame frame;
    QByteArray tx, rx;
    QVector<quint16> registers;
    QString error;
    bool portOpen = false, accepted = false, crcOk = false, verifyCrc = true, rangeOk = true;
    bool modelIdentified = false;
    AutoZeroResult autoZero;
    int effectiveIntervalMs = 10;
    quint64 requests = 0, acceptedCount = 0, crcErrors = 0, timeouts = 0, protocolErrors = 0;
    qint64 receivedMs = 0;
    quint64 revision = 0;
};
// The SDK supports one explicit save operation, with readback and no retry.
enum class SaveCandidate { None = 0, Decimal18013 = 1 };
struct DeviceConfigResult {
    int requestedAddress = 0, configuredAddress = -1, configuredBaud = 0, respondingAddress = -1;
    int requestedBaud = 0, originalBaud = 0;
    SaveCandidate candidate = SaveCandidate::None;
    bool readOk = false, writeAttempted = false, writeAcknowledged = false;
    bool addressVerified = false, saveAttempted = false, saveAcknowledged = false;
    bool baudVerified = false;
    QString error;
    QVector<QByteArray> requests, responses;
};
using ConfigExchange = std::function<QByteArray(const QByteArray &)>;
struct SerialWorkerState;
// Only the worker accesses the SDK handle. A blocked close never blocks the UI.
class TactileSerialSource final : public QObject {
    Q_OBJECT
public:
    explicit TactileSerialSource(QObject *parent = nullptr);
    ~TactileSerialSource() override { stop(); }
    // Refuse a new session until the previous worker has released the port.
    bool begin(const SerialSettings &settings,bool probeFirst=false,bool autoZero=false);
    void stop();
    bool isRunning() const;
    bool stopping() const;
    // Bounded joining is only for diagnostics/tests; never called by the UI.
    bool wait(unsigned long timeoutMs = 2000);
    bool requestZero();
    bool takeZeroResult(Frame &baseline, QString &error);
    void setPaused(bool value);
    bool setIntervalMs(int value);
    bool takeLatest(SerialSample &sample);
    bool requestDeviceConfig(int newAddress = 0, SaveCandidate candidate = SaveCandidate::None, int newBaud = 0);
    bool configBusy() const;
    bool takeConfigResult(DeviceConfigResult &result);
    QUuid sessionId() const { return m_session; }
    quint64 generation() const { return m_generation; }
signals:
    void started();
    void finished();
private:
    friend int ::runTactileSerialTests(const QString &path);
    friend int ::runTactileVisualizationTests(const QString &path);
    // The offline fixture goes through Cxt_OpenTransport and the same worker,
    // decoder, pacing and shutdown path. Empty in the normal application.
    ConfigExchange m_exchangeForTests;
    static void run(const std::shared_ptr<SerialWorkerState> &state);
    std::shared_ptr<SerialWorkerState> m_state;
    QPointer<QThread> m_worker;
    QUuid m_session;
    quint64 m_generation = 0;
};
}
