#pragma once
#include "../sensors/TactileSdk.h"

namespace tactile {
// Independent CRC generator for producing fixture replies only. The real SDK
// builds the requests and accepts or rejects every response, including tests.
inline quint16 tactileCrc(const QByteArray &bytes)
{
    quint16 crc = 0xffff;
    for (unsigned char b : bytes) {
        crc ^= b;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc & 1) ? (crc >> 1) ^ 0xa001 : crc >> 1;
    }
    return crc;
}

inline QByteArray sealReply(QByteArray packet)
{
    const auto crc = tactileCrc(packet);
    packet.append(char(crc));
    packet.append(char(crc >> 8));
    return packet;
}

inline QByteArray tactileReadRequest(int address)
{
    QByteArray packet(8, Qt::Uninitialized);
    if (Cxt_BuildRequest(address, reinterpret_cast<uint8_t *>(packet.data()), 8) != CXT_OK) return {};
    return packet;
}

inline SerialSample decodeTactileResponse(const QByteArray &rx, const SerialSettings &settings)
{
    SerialSample sample;
    sample.settings = settings;
    sample.rx = rx;
    if (!settings.valid()) return sample;
    CxtFrame f{sizeof(CxtFrame)};
    const auto code = Cxt_DecodeRtu(reinterpret_cast<const uint8_t *>(rx.constData()), uint32_t(rx.size()),
                                    settings.slave, settings.type + 1, &f);
    if (code == CXT_OK) {
        sample.accepted = sample.crcOk = true;
        sample.rangeOk = !f.out_of_range_mask;
        sample.registers = QVector<quint16>(std::begin(f.registers), std::end(f.registers));
        sample.frame = sdkFrame(f, {}, 0);
    } else sample.error = sdkError(code);
    return sample;
}

inline Frame serialFrame(const SerialSample &sample, const SerialSettings &settings, const QUuid &id,
                         quint64 generation, quint64 sequence, qint64 monotonicNs)
{
    if (!sample.accepted || !sample.crcOk || !sample.verifyCrc) return {};
    Frame frame = sample.frame;
    if (!frame.valid && sample.registers.size() == CXT_REGISTERS) {
        QByteArray bytes = QByteArray::fromHex("010380");
        bytes[0] = char(settings.slave);
        for (auto word : sample.registers) {
            bytes.append(char(word >> 8));
            bytes.append(char(word));
        }
        frame = decodeTactileResponse(sealReply(bytes), settings).frame;
    }
    frame.sessionId = id;
    frame.generation = generation;
    frame.sequence = sequence;
    frame.monotonicNs = monotonicNs;
    return frame;
}

struct DeviceIdentity { int type = -1, address = -1; };
inline DeviceIdentity identifyTactileDevice(int address, ConfigExchange exchange)
{
    SerialSettings settings;
    settings.slave = address;
    const auto options = sdkOptions(settings, false);
    CxtSession *session = nullptr;
    if (Cxt_OpenTransport(fixtureExchange, &exchange, &options, &session) != CXT_OK) return {};
    CxtInfo info{sizeof(CxtInfo)};
    const auto result = Cxt_GetInfo(session, &info);
    Cxt_Close(session);
    return result == CXT_OK ? DeviceIdentity{int(info.model) - 1, int(info.address)} : DeviceIdentity{};
}

inline DeviceConfigResult configureTactileDevice(int current, int target, SaveCandidate save,
    const ConfigExchange &exchange, int currentBaud = 921600, int newBaud = 0)
{
    if (!validConfigRequest(current, currentBaud, target, save, newBaud)) return {};
    SerialSettings settings;
    settings.slave = current;
    settings.baud = currentBaud;
    const auto options = sdkOptions(settings, false);
    ConfigExchange bus = [&](const QByteArray &tx) {
        if (tx.mid(2, 2) != QByteArray::fromHex("44c0")) return exchange(tx);
        QByteArray model = QByteArray::fromHex("0103020001");
        model[0] = tx[0];
        return sealReply(model);
    };
    CxtSession *session = nullptr;
    if (Cxt_OpenTransport(fixtureExchange, &bus, &options, &session) != CXT_OK) return {};
    CxtInfo info{sizeof(CxtInfo)};
    DeviceConfigResult result;
    if (Cxt_GetInfo(session, &info) == CXT_OK)
        result = sdkConfigure(session, info, target, save, newBaud);
    Cxt_Close(session);
    return result;
}
} // namespace tactile
