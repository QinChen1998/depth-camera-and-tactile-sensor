#include "TactileSerialSource.h"
#include "TactileSdk.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QWaitCondition>
#include <atomic>

namespace tactile {
namespace {
struct ZeroReply { Frame baseline; QString error; };
struct CloseSession {
    void operator()(CxtSession *session) const
    {
        Cxt_Stop(session);
        Cxt_Close(session);
    }
};
}

struct SerialWorkerState {
    SerialSettings settings;
    bool probeFirst = false, autoZero = false;
    QUuid session;
    quint64 generation = 0;
    std::atomic_bool stop{true}, closing{false}, paused{false}, configBusy{false}, zeroRequested{false};
    std::atomic<quint64> revision{0}, configCommand{0};
    std::atomic_int intervalMs{10}, respondingAddress{1};
    ConfigExchange exchangeForTests;
    LatestSensorFrameBuffer<SerialSample> latest;
    LatestSensorFrameBuffer<DeviceConfigResult> configResults;
    LatestSensorFrameBuffer<ZeroReply> zeroResults;
    QMutex mutex;
    QWaitCondition changed;

    void wake() { QMutexLocker lock(&mutex); changed.wakeAll(); }

    // Cxt_ReadFrame owns the wire pacing. Sleep outside the non-cancellable
    // call for long gaps, leaving the final 20 ms to the SDK. The remaining
    // read budget always includes the full configured response timeout.
    void waitUntilReady(const QElapsedTimer &previous, bool pendingZero)
    {
        QMutexLocker lock(&mutex);
        if (stop || configCommand || zeroRequested) return;
        if (paused) {
            changed.wait(&mutex);
        } else if (previous.isValid() && !pendingZero) {
            const auto remaining = intervalMs.load() - previous.elapsed() - 20;
            if (remaining > 0) changed.wait(&mutex, static_cast<unsigned long>(remaining));
        }
    }
};

TactileSerialSource::TactileSerialSource(QObject *parent)
    : QObject(parent), m_state(std::make_shared<SerialWorkerState>()) {}

bool TactileSerialSource::begin(const SerialSettings &s, bool probeFirst, bool autoZero)
{
    if (isRunning()) return false;
    stop();
    auto state = std::make_shared<SerialWorkerState>();
    state->settings = s;
    state->session = m_session = QUuid::createUuid();
    state->generation = ++m_generation;
    state->intervalMs = s.intervalMs;
    state->respondingAddress = s.slave;
    state->exchangeForTests = m_exchangeForTests;
    state->probeFirst = probeFirst;
    state->autoZero = autoZero;
    state->stop = false;
    state->revision = 1;
    m_state = state;
    // No parent and no capture of this: a blocked driver may outlive the panel.
    auto *worker = QThread::create([state] { run(state); });
    m_worker = worker;
    connect(worker, &QThread::started, this, &TactileSerialSource::started, Qt::DirectConnection);
    connect(worker, &QThread::finished, this, [this, worker] { if (m_worker == worker) emit finished(); });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
    return true;
}

void TactileSerialSource::stop()
{
    m_state->stop = true;
    ++m_state->revision;
    m_state->latest.clear();
    m_state->configCommand = 0;
    m_state->configBusy = false;
    m_state->configResults.clear();
    m_state->zeroRequested = false;
    m_state->zeroResults.clear();
    m_state->wake();
}
bool TactileSerialSource::isRunning() const { return m_worker && m_worker->isRunning(); }
bool TactileSerialSource::stopping() const { return isRunning() && (m_state->stop || m_state->closing); }
bool TactileSerialSource::wait(unsigned long timeoutMs) { return !m_worker || m_worker->wait(timeoutMs); }

bool TactileSerialSource::requestZero()
{
    if (!isRunning() || stopping() || configBusy() || m_state->paused || m_state->zeroRequested.exchange(true))
        return false;
    m_state->wake();
    return true;
}
bool TactileSerialSource::takeZeroResult(Frame &baseline, QString &error)
{
    ZeroReply reply;
    if (m_state->stop || !m_state->zeroResults.takeLatest(&reply)) return false;
    baseline = reply.baseline;
    error = reply.error;
    return true;
}

void TactileSerialSource::setPaused(bool value)
{
    if (m_state->paused.exchange(value) != value) {
        ++m_state->revision;
        m_state->latest.clear();
        m_state->wake();
    }
}
bool TactileSerialSource::setIntervalMs(int value)
{
    if (value < 10 || value > 60000) return false;
    m_state->intervalMs = value;
    m_state->wake();
    return true;
}
bool TactileSerialSource::takeLatest(SerialSample &sample)
{
    return !m_state->stop && m_state->latest.takeLatest(&sample) && sample.revision == m_state->revision.load();
}
bool TactileSerialSource::configBusy() const { return !m_state->stop && m_state->configBusy; }
bool TactileSerialSource::takeConfigResult(DeviceConfigResult &result)
{
    return !m_state->stop && m_state->configResults.takeLatest(&result);
}
bool TactileSerialSource::requestDeviceConfig(int target, SaveCandidate save, int baud)
{
    if (!isRunning() || stopping() || m_state->zeroRequested ||
        !validConfigRequest(m_state->respondingAddress.load(), m_state->settings.baud, target, save, baud)
        || m_state->configBusy.exchange(true)) return false;
    m_state->configResults.clear();
    ++m_state->revision;
    m_state->latest.clear();
    m_state->configCommand = 1 + quint64(target) + (quint64(save) << 8) + (quint64(baud) << 16);
    m_state->wake();
    return true;
}

void TactileSerialSource::run(const std::shared_ptr<SerialWorkerState> &state)
{
    if (state->stop) return;
    auto settings = state->settings;
    const auto fail = [&](const QString &message) {
        SerialSample failure;
        failure.settings = settings;
        failure.error = message;
        failure.revision = state->revision.load();
        if (!state->stop) state->latest.publish(failure);
    };
    if (!settings.valid()) return fail(QStringLiteral("Invalid serial settings"));
    if (!sdkCompatible()) return fail(QStringLiteral("CxwlTactile.dll 1.1.1 / ABI 1 required"));
    if (!state->exchangeForTests && qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1")
        return fail(QStringLiteral("RV_TEST_OFFLINE_ONLY"));

    const auto options = sdkOptions(settings, state->autoZero);
    CxtSession *handle = nullptr;
    CxtResult rc;
    do {
        rc = state->exchangeForTests
            ? Cxt_OpenTransport(fixtureExchange, &state->exchangeForTests, &options, &handle)
            : Cxt_OpenSerial(settings.port.toUtf8().constData(), &options, &handle);
        if (rc == CXT_OK) break;
        // A newly enumerated USB device may still be powering up. The UI
        // bounds initial identification and owns every reconnect attempt.
        if (state->probeFirst || rc == CXT_OPEN_FAILED || rc == CXT_IO_ERROR || rc == CXT_INVALID_ARGUMENT)
            return fail(sdkError(rc));
        QThread::msleep(30);
    } while (!state->stop);
    std::unique_ptr<CxtSession, CloseSession> session(handle);
    if (state->stop) return;
    CxtInfo info{sizeof(CxtInfo)};
    rc = Cxt_GetInfo(handle, &info);
    if (rc != CXT_OK) return fail(sdkError(rc));
    settings.type = int(info.model) - 1;
    settings.slave = int(info.address);
    if (!settings.valid() || info.point_count != sensorLayout(settings.type).points.size())
        return fail(QStringLiteral("Unsupported tactile model"));
    state->respondingAddress = settings.slave;
    rc = Cxt_Start(handle);
    if (rc != CXT_OK) return fail(sdkError(rc));

    AutoZeroResult zero;
    if (state->autoZero) zero.phase = AutoZeroPhase::Collecting;
    quint64 firstUs = 0, lastRequests = 0;
    QElapsedTimer previous, clock;
    clock.start();
    Frame last;
    while (!state->stop) {
        const bool collecting = zero.phase == AutoZeroPhase::Collecting;
        state->waitUntilReady(previous, collecting);
        if (state->stop) break;
        const auto command = state->configCommand.exchange(0);
        if (command) {
            state->closing = true;
            Cxt_Stop(handle);
            const auto value = command - 1;
            const auto result = sdkConfigure(handle, info, int(value & 255), SaveCandidate((value >> 8) & 255),
                                             int(value >> 16));
            if (!state->stop) state->configResults.publish(result);
            state->configBusy = false;
            break; // Never reuse a stopped or possibly retired session.
        }
        if (state->zeroRequested.exchange(false)) {
            const auto result = Cxt_Zero(handle);
            ZeroReply reply;
            if (result == CXT_OK) reply.baseline = last;
            else reply.error = sdkError(result);
            if (!state->stop) state->zeroResults.publish(reply);
        }
        if (state->paused) continue;
        const auto interval = state->intervalMs.load();
        if (interval != settings.intervalMs) {
            rc = Cxt_SetInterval(handle, interval);
            if (rc != CXT_OK) return fail(sdkError(rc));
            settings.intervalMs = interval;
        }
        if (!collecting && previous.isValid() && previous.elapsed() + 20 < interval) continue;
        const auto revision = state->revision.load();
        CxtFrame raw{sizeof(CxtFrame)};
        rc = Cxt_ReadFrame(handle, settings.timeoutMs + 25, &raw);
        if (state->stop) break;
        const auto error = rc == CXT_OK ? QString{} : sdkError(rc);
        CxtDiagnostics diag{sizeof(CxtDiagnostics)};
        const auto diagCode = Cxt_GetDiagnostics(handle, &diag);
        if (diagCode != CXT_OK) return fail(sdkError(diagCode));
        if (rc == CXT_TIMEOUT && diag.requests == lastRequests) continue; // Only the SDK request gap elapsed.
        previous.start();
        lastRequests = diag.requests;
        SerialSample sample;
        sample.revision = revision;
        sample.settings = settings;
        sample.portOpen = rc != CXT_IO_ERROR && rc != CXT_BAD_STATE && rc != CXT_INTERNAL_ERROR;
        sample.modelIdentified = true;
        sample.accepted = sample.crcOk = rc == CXT_OK;
        sample.error = error;
        sample.tx = QByteArray(reinterpret_cast<const char *>(diag.tx), diag.tx_bytes);
        sample.rx = QByteArray(reinterpret_cast<const char *>(diag.rx), diag.rx_bytes);
        sample.requests = diag.requests;
        sample.acceptedCount = diag.accepted;
        sample.crcErrors = diag.crc_errors;
        sample.timeouts = diag.timeouts + diag.short_frames;
        sample.protocolErrors = diag.protocol_errors;
        sample.effectiveIntervalMs = collecting ? 10 : int(diag.effective_interval_ms);
        sample.receivedMs = clock.msecsSinceReference() + clock.elapsed();
        sample.frame.sessionId = state->session;
        sample.frame.generation = state->generation;
        sample.frame.hardwareType = settings.type;
        if (sample.accepted) {
            sample.rangeOk = !raw.out_of_range_mask;
            if (!sample.rangeOk) sample.error = QStringLiteral("Values outside manual range; raw values retained");
            sample.registers = QVector<quint16>(std::begin(raw.registers), std::end(raw.registers));
            sample.frame = sdkFrame(raw, state->session, state->generation);
            last = sample.frame;
            if (collecting && sample.rangeOk) {
                if (!zero.started) {
                    firstUs = raw.timestamp_us;
                    zero.started = true;
                }
                zero.elapsedMs = int(raw.timestamp_us / 1000 - firstUs / 1000);
                if (raw.flags & CXT_ZERO_VALID) {
                    zero.phase = AutoZeroPhase::Complete;
                    zero.sampleCount = int(raw.zero_samples);
                    zero.baseline = sdkFrame(raw, state->session, state->generation, true);
                }
            }
        }
        sample.autoZero = zero;
        if (revision == state->revision.load() && !state->stop) state->latest.publish(sample);
        if (!sample.portOpen || (state->probeFirst && (!sample.accepted || !sample.rangeOk))) break;
        state->probeFirst = false;
    }
    state->closing = true;
}
} // namespace tactile
