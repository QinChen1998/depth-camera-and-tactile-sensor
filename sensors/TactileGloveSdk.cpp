#include "TactileGloveSdk.h"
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
#ifdef CXG_USB_STRICT
    decltype(&Cxg_OpenUsbEx) openUsbEx = nullptr;
    decltype(&Cxg_DefaultHealthConfig) defaults = nullptr;
    decltype(&Cxg_CreateHealthTracker) createHealth = nullptr;
    decltype(&Cxg_UpdateHealth) updateHealth = nullptr;
    decltype(&Cxg_ResetHealthTracker) resetHealth = nullptr;
    decltype(&Cxg_DestroyHealthTracker) destroyHealth = nullptr;
#endif
    bool diagnostics = false;
    decltype(&Cxg_LastError) lastError = nullptr;
    decltype(&Cxg_OpenUsb) openUsb = nullptr;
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
            !bind(lastError, "Cxg_LastError") ||
            !bind(openUsb, "Cxg_OpenUsb") || !bind(openRecording, "Cxg_OpenRecording") ||
            !bind(start, "Cxg_Start") || !bind(read, "Cxg_ReadFrame") || !bind(stop, "Cxg_Stop") ||
            !bind(close, "Cxg_Close") || !bind(decode, "Cxg_DecodeTglv") || !bind(encode, "Cxg_EncodeTglv"))
            error = library.errorString();
        else if (abi() != CXG_ABI_VERSION)
            error = QStringLiteral("CxwlGlove.dll ABI %1 / %2").arg(abi()).arg(CXG_ABI_VERSION);
#ifdef CXG_USB_STRICT
        // ABI 2.0 and 2.1 share the packet layout. Never assume new exports from the ABI alone.
        if (error.isEmpty() && QByteArray(version()) != "2.0.0") {
            diagnostics = bind(openUsbEx, "Cxg_OpenUsbEx") && bind(defaults, "Cxg_DefaultHealthConfig") &&
                bind(createHealth, "Cxg_CreateHealthTracker") && bind(updateHealth, "Cxg_UpdateHealth") &&
                bind(resetHealth, "Cxg_ResetHealthTracker") && bind(destroyHealth, "Cxg_DestroyHealthTracker");
            if (!diagnostics) error = library.errorString();
        }
#endif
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

void GloveHealth::Release::operator()(CxgHealthTracker *handle) const noexcept
{
#ifdef CXG_USB_STRICT
    if (handle) api().destroyHealth(handle);
#else
    Q_UNUSED(handle)
#endif
}

void GloveHealth::configure(const InstallationMap &mapping)
{
    m_tracker.reset();
    reset();
#ifdef CXG_USB_STRICT
    if (!api().diagnostics) return;
    CxgHealthConfig config{};
    config.size = sizeof(config);
    if (api().defaults(&config) != CXG_OK) return;
    config.stale_ms = PositionTimeoutUs / 1000;
    for (int pos = 0; pos < GloveRegions; ++pos) {
        config.slot_masks[pos] = 0;
        for (int slot : mapping.regions[SdkToRegion[pos]].slotsByPoint)
            config.slot_masks[pos] |= 1u << slot;
    }
    CxgHealthTracker *tracker = nullptr;
    if (api().createHealth(&config, &tracker) == CXG_OK) m_tracker.reset(tracker);
#else
    Q_UNUSED(mapping)
#endif
}

void GloveHealth::reset()
{
    valid = false;
    regions = {};
    lostChannels = 0;
#ifdef CXG_USB_STRICT
    if (m_tracker) api().resetHealth(m_tracker.get());
#endif
}

void GloveHealth::observe(const CxgFrame &frame)
{
#ifdef CXG_USB_STRICT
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
    for (int pos = 0; pos < GloveRegions; ++pos) {
        const auto &r = snapshot.regions[pos];
        regions[SdkToRegion[pos]] = {r.stuck_mask, r.jump_mask, r.saturated_mask};
    }
#else
    Q_UNUSED(frame)
#endif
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

GloveReader::GloveReader(QElapsedTimer clock, QObject *parent, const QString &recording, bool strict)
    : QThread(parent), m_clock(clock), m_recording(recording), m_strict(strict)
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
    // Use the SDK default channel policy. Since 2.1 it also keeps healthy channels running during recovery.
    if (!m_recording.isEmpty())
        result = sdk.openRecording(m_recording.toUtf8().constData(), &session);
#ifdef CXG_USB_STRICT
    else if (m_strict && sdk.openUsbEx)
        result = sdk.openUsbEx(CXG_USB_STRICT, &session);
#endif
    else
        result = sdk.openUsb(&session);
    if (result == CXG_OK && !isInterruptionRequested()) result = sdk.start(session);
    while (result == CXG_OK && !isInterruptionRequested()) {
        CxgFrame frame{};
        frame.size = sizeof(frame);
        result = sdk.read(session, 25, &frame);
        if (result == CXG_TIMEOUT) {
            result = CXG_OK;
            continue;
        }
        if (result != CXG_OK) break;
        const qint64 arrived = m_clock.nsecsElapsed() / 1000;
        bool notify = false;
        {
            QMutexLocker guard(&m_lock);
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
        sdk.stop(session);
        sdk.close(session);
    }
}
} // namespace tactileGlove
