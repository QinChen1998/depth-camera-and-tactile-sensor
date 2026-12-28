#include "TactileGloveSdk.h"
#include "TactileGloveDiagnostics.h"
#include "TactileGloveMapping.h"
#include <QCoreApplication>
#include <QLibrary>
#include <QMutexLocker>

namespace tactileGlove {
namespace {
static_assert(CXG_ABI_VERSION == 2 && sizeof(CxgFrame) == 2640 && sizeof(CxgRegion) == 164);
static_assert(sizeof(CxgDevices) == 236 && CXG_PACKET_BYTES == 2776);

struct Api {
    QLibrary library{QCoreApplication::applicationDirPath() + "/cxwl-glove-sdk/CxwlGlove.dll"};
    QString error;
    decltype(&Cxg_AbiVersion) abi = nullptr;
    decltype(&Cxg_Version) version = nullptr;
    decltype(&Cxg_Enumerate) enumerate = nullptr;
    decltype(&Cxg_GetUsbDiagnostics) getUsbDiagnostics = nullptr;
    decltype(&Cxg_DefaultHealthConfig) defaults = nullptr;
    decltype(&Cxg_CreateHealthTracker) createHealth = nullptr;
    decltype(&Cxg_UpdateHealth) updateHealth = nullptr;
    decltype(&Cxg_ResetHealthTracker) resetHealth = nullptr;
    decltype(&Cxg_DestroyHealthTracker) destroyHealth = nullptr;
    bool diagnostics = false;
    decltype(&Cxg_LastError) lastError = nullptr;
    decltype(&Cxg_OpenUsbWithRate) openUsb = nullptr;
    decltype(&Cxg_OpenRecording) openRecording = nullptr;
    decltype(&Cxg_Start) start = nullptr;
    decltype(&Cxg_ReadFrame) read = nullptr;
    decltype(&Cxg_Stop) stop = nullptr;
    decltype(&Cxg_Close) close = nullptr;
    decltype(&Cxg_DecodeTglv) decode = nullptr;
    decltype(&Cxg_EncodeTglv) encode = nullptr;

    template<class Function>
    bool bind(Function &fn, const char *name) {
        fn = reinterpret_cast<Function>(library.resolve(name));
        return fn != nullptr;
    }
    Api() {
        if (!library.load() || !bind(abi, "Cxg_AbiVersion") || !bind(version, "Cxg_Version") ||
            !bind(lastError, "Cxg_LastError") || !bind(enumerate, "Cxg_Enumerate") ||
            !bind(openUsb, "Cxg_OpenUsbWithRate") || !bind(getUsbDiagnostics, "Cxg_GetUsbDiagnostics") || !bind(openRecording, "Cxg_OpenRecording") ||
            !bind(start, "Cxg_Start") || !bind(read, "Cxg_ReadFrame") || !bind(stop, "Cxg_Stop") ||
            !bind(close, "Cxg_Close") || !bind(decode, "Cxg_DecodeTglv") || !bind(encode, "Cxg_EncodeTglv"))
            error = library.errorString();
        else if (abi() != CXG_ABI_VERSION)
            error = QStringLiteral("CxwlGlove.dll ABI %1 / %2").arg(abi()).arg(CXG_ABI_VERSION);
        else if (QByteArray(version()) != "2.4.0")
            error = QStringLiteral("CxwlGlove.dll %1 / 2.4.0").arg(QString::fromLatin1(version()));
        if (error.isEmpty()) {
            diagnostics = bind(defaults, "Cxg_DefaultHealthConfig") &&
                bind(createHealth, "Cxg_CreateHealthTracker") && bind(updateHealth, "Cxg_UpdateHealth") &&
                bind(resetHealth, "Cxg_ResetHealthTracker") && bind(destroyHealth, "Cxg_DestroyHealthTracker");
            if (!diagnostics) error = library.errorString();
        }
    }
};

const Api &api()
{
    static const Api instance;
    return instance;
}
} // namespace

QString gloveSdkError() { return api().error; }
QString gloveSdkVersion() { return api().error.isEmpty() ? QString::fromLatin1(api().version()) : QString(); }
bool gloveSdkSupportsHealth() { return api().diagnostics; }
bool enumerateGlovePorts(CxgDevices &devices)
{
    devices = {};
    devices.size = sizeof(devices);
    return qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") != "1" && api().error.isEmpty()
        && api().enumerate(&devices) == CXG_OK;
}

void GloveHealth::Release::operator()(CxgHealthTracker *handle) const noexcept
{
    if (handle) api().destroyHealth(handle);
}

void GloveHealth::configure(const InstallationMap &mapping)
{
    m_tracker.reset();
    reset();
    if (!api().diagnostics) return;
    CxgHealthConfig config{};
    config.size = sizeof(config);
    if (api().defaults(&config) != CXG_OK) return;
    config.stale_ms = PositionTimeoutUs / 1000;
    for (int pos = 0; pos < FingerRegions; ++pos) {
        config.slot_masks[pos] = 0;
        for (int slot : mapping.regions[SdkToRegion[pos]].slotsByPoint)
            config.slot_masks[pos] |= 1u << slot;
    }
    CxgHealthTracker *tracker = nullptr;
    if (api().createHealth(&config, &tracker) == CXG_OK) m_tracker.reset(tracker);
}

void GloveHealth::reset()
{
    valid = false;
    regions = {};
    lostChannels = 0;
    if (m_tracker) api().resetHealth(m_tracker.get());
}

void GloveHealth::observe(const CxgFrame &frame)
{
    if (!m_tracker) return;
    CxgHealth snapshot{};
    snapshot.size = sizeof(snapshot);
    if (api().updateHealth(m_tracker.get(), &frame, &snapshot) != CXG_OK ||
        snapshot.frame_seq != frame.frame_seq) {
        reset();
        return;
    }
    valid = true;
    lostChannels = snapshot.lost_channel_mask;
    for (int pos = 0; pos < FingerRegions; ++pos) {
        const auto &r = snapshot.regions[pos];
        regions[SdkToRegion[pos]] = {r.stuck_mask, r.jump_mask, r.saturated_mask};
    }
}

bool decodeSdkFrame(const QByteArray &packet, CxgFrame &frame)
{
    if (packet.size() != CXG_PACKET_BYTES || !api().error.isEmpty()) return false;
    frame.size = sizeof(frame);
    return api().decode(reinterpret_cast<const uint8_t *>(packet.constData()), CXG_PACKET_BYTES, &frame) == CXG_OK;
}

QByteArray encodeSdkFrame(const CxgFrame &frame)
{
    if (!api().error.isEmpty()) return {};
    QByteArray packet(CXG_PACKET_BYTES, Qt::Uninitialized);
    if (api().encode(&frame, reinterpret_cast<uint8_t *>(packet.data()), CXG_PACKET_BYTES) != CXG_OK) return {};
    return packet;
}

GloveReader::GloveReader(QElapsedTimer clock, QObject *parent, const QString &recording, bool strict,
                         unsigned wiring, int hz, bool probe)
    : QThread(parent), m_clock(clock), m_recording(recording),
      m_flags(wiring | (probe ? CXG_USB_DIAGNOSTIC : strict ? CXG_USB_STRICT : 0u)), m_hz(hz)
{
}

GloveReader::~GloveReader()
{
    requestInterruption();
    wait();
}

std::deque<GloveReader::Sample> GloveReader::takePending()
{
    std::deque<Sample> result;
    QMutexLocker guard(&m_lock);
    result.swap(m_pending);
    return result;
}

void GloveReader::beginTrace(std::shared_ptr<GloveDiagnostic> trace)
{
    QMutexLocker guard(&m_lock);
    m_trace = std::move(trace);
}

std::shared_ptr<GloveDiagnostic> GloveReader::endTrace()
{
    QMutexLocker guard(&m_lock);
    return std::move(m_trace);
}

void GloveReader::run()
{
    if (m_recording.isEmpty() && qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1") {
        result = CXG_INVALID_STATE;
        detail = QStringLiteral("RV_TEST_OFFLINE_ONLY");
        return;
    }
    const auto &sdk = api();
    if (!sdk.error.isEmpty()) {
        result = CXG_INTERNAL_ERROR;
        detail = sdk.error;
        return;
    }
    if (isInterruptionRequested()) return;
    CxgSession *session = nullptr;
    if (!m_recording.isEmpty())
        result = sdk.openRecording(m_recording.toUtf8().constData(), &session);
    else
        result = sdk.openUsb(m_flags, m_hz, &session);
    if (result == CXG_OK && !isInterruptionRequested()) result = sdk.start(session);
    // Only this worker calls the SDK on its session. The bounded capture is detached
    // under the same lock before a background task writes the support bundle.
    const auto observe = [&](const CxgFrame *frame, qint64 at) {
        if (!m_trace || at < m_trace->startUs || at-m_trace->startUs > GloveDiagnostic::DurationMs*1000) return;
        if (frame) m_trace->append(*frame, at);
        if (!m_recording.isEmpty()) return;
        CxgUsbDiagnostics stats{};
        stats.size = sizeof(stats);
        if (sdk.getUsbDiagnostics(session, &stats) == CXG_OK) m_trace->snapshot(stats, at);
        else m_trace->snapshotError = QString::fromUtf8(sdk.lastError());
    };
    while (result == CXG_OK && !isInterruptionRequested()) {
        CxgFrame frame{};
        frame.size = sizeof(frame);
        result = sdk.read(session, 25, &frame);
        if (result == CXG_TIMEOUT) {
            QMutexLocker guard(&m_lock);
            observe(nullptr, m_clock.nsecsElapsed() / 1000);
            result = CXG_OK;
            continue;
        }
        if (result != CXG_OK) break;
        const qint64 arrived = m_clock.nsecsElapsed() / 1000;
        bool notify = false;
        {
            QMutexLocker guard(&m_lock);
            observe(&frame, arrived);
            if (m_flags & CXG_USB_DIAGNOSTIC) continue;
            notify = m_pending.empty();
            // A blocked UI must not create unbounded queued events. The stream counts
            // missing publications from frame_seq when the consumer resumes.
            if (m_pending.size() == 256) m_pending.pop_front();
            m_pending.push_back({frame, arrived});
        }
        if (notify) emit framesReady();
    }
    if (result != CXG_OK) detail = QString::fromUtf8(sdk.lastError());
    if (session) {
        {
            QMutexLocker guard(&m_lock);
            observe(nullptr, m_clock.nsecsElapsed() / 1000);
        }
        sdk.stop(session);
        sdk.close(session);
    }
}
} // namespace tactileGlove
