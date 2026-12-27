#include "TactileSdk.h"

#include <QSerialPortInfo>
#include <cstring>

namespace tactile {
namespace {
static_assert(CXT_ABI_VERSION == 1 && sizeof(CxtFrame) == 688);
static_assert(CXT_MODEL_F == 1 && CXT_MODEL_G == 2 && CXT_MODEL_S == 3);
bool validBaud(int baud) { return baud == 38400 || baud == 115200 || baud == 921600; }
}

bool sdkCompatible()
{
    return Cxt_AbiVersion() == CXT_ABI_VERSION && QByteArray(Cxt_Version()) == "1.1.1";
}

QStringList sdkSerialPorts()
{
    QStringList names;
    CxtPorts candidates{};
    candidates.size = sizeof(candidates);
    if (!sdkCompatible() || Cxt_Enumerate(&candidates) != CXT_OK || candidates.count > CXT_MAX_PORTS) return names;
    // CxtPorts contains COM names only. Exclude the glove bridge and its spare
    // channel using Windows metadata. This never opens or probes a serial port.
    const auto metadata = QSerialPortInfo::availablePorts();
    for (uint32_t i = 0; i < candidates.count; ++i) {
        const auto name = QString::fromUtf8(candidates.names[i]);
        bool gloveBridge = false;
        for (const auto &port : metadata) {
            if (port.portName().compare(name, Qt::CaseInsensitive)) continue;
            gloveBridge = (port.vendorIdentifier() == 0x1a86 && port.productIdentifier() == 0x55d9)
                || port.description().contains(QStringLiteral("WCH USB-SERIAL Ch "), Qt::CaseInsensitive);
            break;
        }
        if (!gloveBridge && !name.isEmpty()) names.append(name);
    }
    return names;
}

bool SerialSettings::valid() const
{
    return verifyCrc && !port.trimmed().isEmpty() && validBaud(baud) && slave >= 0 && slave <= 127
        && type >= 0 && type < 3 && timeoutMs >= 50 && timeoutMs <= 5000 && intervalMs >= 10 && intervalMs <= 60000;
}

CxtOptions sdkOptions(const SerialSettings &settings, bool autoZero)
{
    CxtOptions options{};
    options.size = sizeof(options);
    options.address = settings.slave;
    options.baud = settings.baud;
    options.interval_ms = settings.intervalMs;
    options.reply_timeout_ms = settings.timeoutMs;
    options.flags = CXT_SINGLE_DEVICE | (autoZero ? CXT_AUTO_ZERO : 0);
    return options;
}

CxtResult CXT_CALL fixtureExchange(void *user, const uint8_t *tx, uint32_t txBytes,
    uint8_t *rx, uint32_t capacity, uint32_t *rxBytes, uint32_t) noexcept
{
    *rxBytes = 0;
    try {
        const auto &exchange = *static_cast<const ConfigExchange *>(user);
        const auto reply = exchange(QByteArray(reinterpret_cast<const char *>(tx), txBytes));
        if (reply.isEmpty()) return CXT_TIMEOUT;
        if (reply.size() > capacity) return CXT_IO_ERROR;
        *rxBytes = uint32_t(reply.size());
        std::memcpy(rx, reply.constData(), *rxBytes);
        return CXT_OK;
    } catch (...) {
        return CXT_IO_ERROR;
    }
}

QString sdkError(CxtResult code)
{
    if (code == CXT_CRC_ERROR) return QStringLiteral("CRC mismatch");
    const auto detail = QString::fromUtf8(Cxt_LastError());
    return detail.isEmpty() ? QString::fromLatin1(Cxt_ResultName(code)) : detail;
}

Frame sdkFrame(const CxtFrame &native, const QUuid &session, quint64 generation, bool baseline)
{
    Frame frame;
    frame.hardwareType = int(native.model) - 1;
    frame.sessionId = session;
    frame.generation = generation;
    frame.sequence = native.sequence;
    frame.monotonicNs = qint64(native.timestamp_us) * 1000;
    frame.rangeOk = !native.out_of_range_mask;
    if (native.model < CXT_MODEL_F || native.model > CXT_MODEL_S ||
        native.point_count != sensorLayout(frame.hardwareType).points.size() ||
        (baseline && (!(native.flags & CXT_ZERO_VALID) || !frame.rangeOk))) return frame;
    for (int type = 0; type < 3; ++type) {
        Finger finger;
        finger.id = sensorLayout().fingerIds[type];
        finger.valid = type == frame.hardwareType;
        if (finger.valid) {
            Module module;
            module.id = QStringLiteral("M1");
            for (uint32_t p = 0; p < native.point_count; ++p) {
                const auto v = native.raw[p];
                // Recover the SDK's actual reference for historical samples and
                // animated display. No independent averaging or tare estimator.
                const auto d = baseline ? native.delta[p] : CxtVector{};
                const Force force{double(v.x - d.x), double(v.y - d.y), double(v.z - d.z)};
                module.points.append({sensorLayout(type).points[p].pointId, force, true});
                module.resultant += force;
            }
            finger.resultant = module.resultant;
            finger.modules.append(module);
        }
        frame.fingers.append(finger);
    }
    if (!baseline) frame.sdk = std::make_shared<const CxtFrame>(native);
    frame.valid = true;
    return frame;
}

bool validConfigRequest(int current, int currentBaud, int target, SaveCandidate save, int baud)
{
    if (current < 0 || current > 127 || target < 0 || target > 127 || !validBaud(currentBaud)) return false;
    if (!target && !baud) return save == SaveCandidate::None;
    return save == SaveCandidate::Decimal18013 && (!target || target != current)
        && (!baud || (validBaud(baud) && baud != currentBaud));
}

DeviceConfigResult sdkConfigure(CxtSession *session, const CxtInfo &info, int target, SaveCandidate save, int baud)
{
    DeviceConfigResult result;
    result.requestedAddress = target;
    result.requestedBaud = baud;
    result.candidate = save;
    result.respondingAddress = int(info.address);
    if (!validConfigRequest(info.address, info.baud, target, save, baud)) {
        result.error = QStringLiteral("Invalid or unchanged configuration");
        return result;
    }
    CxtConfig expected{sizeof(CxtConfig)};
    auto code = Cxt_ReadConfig(session, &expected);
    if (code == CXT_OK) {
        result.readOk = true;
        result.configuredAddress = int(expected.address);
        result.originalBaud = result.configuredBaud = int(expected.baud);
        if (save == SaveCandidate::Decimal18013) {
            CxtConfig requested = expected;
            if (target) requested.address = target;
            if (baud) requested.baud = baud;
            CxtConfigReport report{sizeof(CxtConfigReport)};
            // ApplyConfig checks the current link and repeats its own preflight.
            // A write attempt retires the handle, even if the reply is lost.
            code = Cxt_ApplyConfig(session, &expected, &requested, CXT_CONFIRM_SAVE, &report);
            result.writeAttempted = report.write_attempted;
            result.addressVerified = report.address_verified;
            result.baudVerified = report.baud_verified;
            result.writeAcknowledged = result.writeAttempted && (!target || result.addressVerified)
                && (!baud || result.baudVerified);
            result.saveAttempted = report.save_attempted;
            result.saveAcknowledged = report.save_acknowledged;
            if (report.write_attempted) result.respondingAddress = int(report.responding_address);
            if (report.address_verified) result.configuredAddress = target;
            if (report.baud_verified) result.configuredBaud = baud;
        }
    }
    if (code != CXT_OK) result.error = sdkError(code);
    CxtDiagnostics diag{sizeof(CxtDiagnostics)};
    if (Cxt_GetDiagnostics(session, &diag) == CXT_OK && diag.tx_bytes) {
        result.requests.append(QByteArray(reinterpret_cast<const char *>(diag.tx), diag.tx_bytes));
        result.responses.append(QByteArray(reinterpret_cast<const char *>(diag.rx), diag.rx_bytes));
    }
    return result;
}
} // namespace tactile
