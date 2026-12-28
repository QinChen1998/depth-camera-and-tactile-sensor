#include "TactileGloveRecording.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <limits>

namespace tactileGlove {
namespace {
constexpr auto RawName = "capture.tglv";
constexpr auto MetadataName = "session.json";
constexpr auto FormatName = "cxwl-touch-glove-recording";

QString message(const char *source)
{
    return QCoreApplication::translate("TactileGloveWidget", source);
}

} // namespace

QJsonObject describeRecording(const RecordingContext &context)
{
    QJsonArray zero;
    for (int pos = 0; pos < RegionsPerHand; ++pos) {
        const auto &baseline = context.zero[SdkToRegion[pos]];
        if (!baseline)
            continue;
        QJsonArray raw;
        for (const auto &v : *baseline)
            raw.append(QJsonArray{v.x, v.y, v.z});
        zero.append(QJsonObject{{"position_id", pos}, {"raw_xyz_counts", raw}});
    }
    return {{"schema", 1}, {"format", FormatName}, {"raw_file", RawName},
            {"source", context.source}, {"units", "counts"},
            {"hand", context.rightHand ? "right" : "left"},
            {"mapping_version", context.mapping.version}, {"mapping", context.mapping.profile(context.rightHand)},
            {"whole_hand_zero", context.wholeHandZero}, {"zero", zero},
            {"started_utc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}};
}

namespace {
QString protocolName(char version)
{
    return version == 2 ? QStringLiteral("TGLV v2") : QStringLiteral("TGLV v1");
}

std::optional<RecordingContext> parseContext(const QJsonObject &json, int frames, char version)
{
    RecordingContext context;
    const auto hand = json["hand"].toString();
    if (json["schema"].toInt(-1) != 1 || json["format"].toString() != FormatName ||
        json["raw_file"].toString() != RawName || json["protocol"].toString() != protocolName(version) ||
        json["frames"].toInteger(-1) != frames || json["units"].toString() != "counts" ||
        (hand != "left" && hand != "right") || !json["zero"].isArray() || !json["whole_hand_zero"].isBool())
        return {};
    context.rightHand = hand == "right";
    context.source = json["source"].toString();
    bool hasGapCount = false;
    context.missingPublishedFrames = json["missing_published_frames"].toString().toULongLong(&hasGapCount);
    if (!context.mapping.load(json["mapping"].toObject(), context.rightHand) ||
        context.mapping.version != json["mapping_version"].toString() || !hasGapCount)
        return {};
    // Older five-channel sessions saved the SDK's default finger map even
    // when A3/E3 samples were present in the raw packets. Upgrade only that map.
    auto &mapping = context.mapping;
    if (version == 2 && !mapping.mapped(ThumbPalm) && !mapping.mapped(LittlePalm)) {
        auto defaults = InstallationMap::sequentialDefault(context.rightHand);
        const auto same = [](const auto &a, const auto &b) {
            return a.slotsByPoint == b.slotsByPoint && a.axes == b.axes;
        };
        if (mapping.version == defaults.version && std::equal(mapping.regions.begin(),
            mapping.regions.begin() + FingerRegions, defaults.regions.begin(), same))
            mapping = std::move(defaults);
    }
    context.wholeHandZero = json["whole_hand_zero"].toBool();
    for (const auto &item : json["zero"].toArray()) {
        const auto entry = item.toObject();
        const int pos = entry["position_id"].toInt(-1);
        const auto raw = entry["raw_xyz_counts"].toArray();
        if (pos < 0 || pos >= RegionsPerHand || raw.size() != WireSlots || context.zero[SdkToRegion[pos]])
            return {};
        auto &baseline = context.zero[SdkToRegion[pos]].emplace();
        for (int i = 0; i < WireSlots; ++i) {
            const auto xyz = raw[i].toArray();
            if (xyz.size() != 3)
                return {};
            const int x = xyz[0].toInt(32768);
            const int y = xyz[1].toInt(32768);
            const int z = xyz[2].toInt(-1);
            if (x < -32768 || x > 32767 || y < -32768 || y > 32767 || z < 0 || z > 65535)
                return {};
            baseline[i] = {double(x), double(y), double(z)};
        }
    }
    if (context.wholeHandZero && std::any_of(context.zero.cbegin(), context.zero.cbegin() + FingerRegions,
                                           [](const auto &z) { return !z; }))
        return {};
    return context;
}
} // namespace

bool GloveRecordingWriter::start(const QString &directory, const RecordingContext &context, QString &error)
{
    if (active() || context.mapping.version.isEmpty()) {
        error = message("A recording needs a bound hand and a valid point map.");
        return false;
    }
    const auto stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    auto draft = std::make_unique<QTemporaryDir>(QDir(directory).filePath("TouchGlove-" + stamp + "-XXXXXX"));
    if (!draft->isValid()) {
        error = draft->errorString();
        return false;
    }
    m_file.setFileName(QDir(draft->path()).filePath(RawName));
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        error = m_file.errorString();
        return false;
    }
    // A crash or a write error must never let a temporary-directory destructor
    // recursively remove a recording. Empty captures are cleaned up explicitly.
    draft->setAutoRemove(false);
    m_directory = std::move(draft);
    m_metadata = describeRecording(context);
    m_frames = 0;
    m_firstUs = m_lastUs = m_gaps = 0;
    m_lastSeq = 0;
    return true;
}

bool GloveRecordingWriter::append(const QByteArray &packet, quint32 seq, quint64 publishedUs, QString &error)
{
    const quint32 advance = seq - m_lastSeq;
    if (!active() || packet.size() != PacketBytes || (packet[4] != 1 && packet[4] != 2) ||
        (m_frames && m_metadata["protocol"].toString() != protocolName(packet[4])) ||
        (m_frames && (publishedUs < m_lastUs || !advance || advance >= 0x80000000u))) {
        error = message("The source restarted. Start a new recording for the new stream.");
        return false;
    }
    if (!m_frames) m_metadata["protocol"] = protocolName(packet[4]);
    if (m_file.write(packet) != packet.size()) {
        error = m_file.errorString();
        m_file.resize(m_frames * PacketBytes);
        return false;
    }
    if (m_frames)
        m_gaps += advance - 1;
    else
        m_firstUs = publishedUs;
    ++m_frames;
    m_lastUs = publishedUs;
    m_lastSeq = seq;
    return true;
}

QString GloveRecordingWriter::finish(QString &error)
{
    if (!active())
        return {};
    auto directory = std::move(m_directory);
    const auto path = m_file.fileName();
    const bool flushed = m_file.flush();
    if (!flushed)
        error = m_file.errorString();
    m_file.close();
    if (!m_frames) {
        if (!QFileInfo(path).size()) {
            QFile::remove(path);
            QDir().rmdir(directory->path());
        }
        return {};
    }

    // Preserve any written data if the disk cannot finish the pair, and report the recovery path.
    QSaveFile metadata(QDir(directory->path()).filePath(MetadataName));
    m_metadata["frames"] = m_frames;
    m_metadata["missing_published_frames"] = QString::number(m_gaps);
    m_metadata["first_published_us"] = QString::number(m_firstUs);
    m_metadata["last_published_us"] = QString::number(m_lastUs);
    const auto json = QJsonDocument(m_metadata).toJson();
    if (!flushed || QFileInfo(path).size() != m_frames * PacketBytes ||
        !metadata.open(QIODevice::WriteOnly) || metadata.write(json) != json.size() || !metadata.commit()) {
        error = message("Could not finish the recording. Partial data kept at %1").arg(path);
        return {};
    }
    return path;
}

bool GloveRecordingReader::open(const QString &path, QString &error)
{
    close();
    m_file = std::make_unique<QFile>(path);
    if (!m_file->open(QIODevice::ReadOnly)) {
        error = m_file->errorString();
        return false;
    }
    const qint64 bytes = m_file->size();
    WireFrame first, last;
    const auto prefix = m_file->peek(5);
    m_version = prefix.size() == 5 ? prefix[4] : 0;
    if (bytes <= 0 || bytes % PacketBytes || bytes / PacketBytes > std::numeric_limits<int>::max() ||
        !decodeGloveFrame(m_file->read(PacketBytes), first) || !m_file->seek(bytes - PacketBytes) ||
        m_file->peek(5) != prefix || !decodeGloveFrame(m_file->read(PacketBytes), last) || last.publishedUs < first.publishedUs ||
        last.publishedUs - first.publishedUs > quint64(std::numeric_limits<qint64>::max())) {
        error = message("Invalid or incomplete TGLV recording.");
        close();
        return false;
    }
    m_frames = int(bytes / PacketBytes);
    m_firstUs = first.publishedUs;
    m_lastUs = last.publishedUs;
    const auto fileInfo = QFileInfo(path);
    QFile metadata(fileInfo.dir().filePath(MetadataName));
    if (fileInfo.fileName().compare(RawName, Qt::CaseInsensitive) == 0 && metadata.exists()) {
        if (metadata.open(QIODevice::ReadOnly) && metadata.size() <= 65536) {
            const auto json = QJsonDocument::fromJson(metadata.readAll()).object();
            if (json["first_published_us"].toString() == QString::number(m_firstUs) &&
                json["last_published_us"].toString() == QString::number(m_lastUs))
                m_context = parseContext(json, m_frames, m_version);
        }
        if (!m_context) {
            error = message("Invalid session.json. Check the hand, mapping, zero and frame count.");
            close();
            return false;
        }
    }
    return true;
}

void GloveRecordingReader::close()
{
    m_file.reset();
    m_frames = 0;
    m_firstUs = m_lastUs = 0;
    m_context.reset();
}

bool GloveRecordingReader::readPacket(int index, QByteArray &packet)
{
    if (!isOpen() || index < 0 || index >= m_frames) return false;
    const qint64 position = qint64(index) * PacketBytes;
    if (m_file->pos() != position && !m_file->seek(position)) return false;
    packet = m_file->read(PacketBytes);
    return packet.size() == PacketBytes && packet[4] == m_version;
}

bool GloveRecordingReader::readNative(int index, CxgFrame &frame)
{
    QByteArray packet;
    return readPacket(index, packet) && decodeSdkFrame(packet, frame) &&
        frame.published_us >= m_firstUs && frame.published_us <= m_lastUs;
}

bool GloveRecordingReader::read(int index, QByteArray &packet, WireFrame &frame)
{
    return readPacket(index, packet) && decodeGloveFrame(packet, frame) &&
        frame.publishedUs >= m_firstUs && frame.publishedUs <= m_lastUs;
}

bool exportGloveRecording(const QString &recording, const QString &csv, bool fallbackRightHand,
                          QString &error, const std::function<bool(int, int)> &progress)
{
    if (QFileInfo(csv).suffix().compare("csv", Qt::CaseInsensitive) != 0) {
        error = message("Choose a CSV file name.");
        return false;
    }
    GloveRecordingReader input;
    if (!input.open(recording, error))
        return false;
    const bool right = input.context() ? input.context()->rightHand : fallbackRightHand;
    const auto map = input.context() ? input.context()->mapping : InstallationMap::sequentialDefault(right);
    if (map.version.isEmpty()) {
        error = message("A recording needs a bound hand and a valid point map.");
        return false;
    }
    QSaveFile output(csv);
    if (!output.open(QIODevice::WriteOnly)) {
        error = output.errorString();
        return false;
    }
    QTextStream stream(&output);
    stream.setRealNumberPrecision(16);
    stream << "frame_seq,published_us,hand,position_id,point_id,slot_id,status,sample_seq,"
              "x_counts,y_counts,z_counts,delta_x_counts,delta_y_counts,delta_z_counts\n";
    std::array<std::optional<ArrayReadings>, RegionsPerHand> baseline;
    if (input.context())
        for (int region = 0; region < RegionsPerHand; ++region)
            if (input.context()->zero[region])
                baseline[region] = map.regions[region].map(*input.context()->zero[region]);
    quint64 previousUs = input.firstUs();
    quint32 previousSeq = 0;
    QByteArray packet;
    WireFrame frame;
    for (int i = 0; i < input.frames(); ++i) {
        if ((i % 32 == 0) && progress && !progress(i, input.frames()))
            return false;
        if (!input.read(i, packet, frame) || frame.publishedUs < previousUs ||
            (i && (frame.seq == previousSeq || frame.seq - previousSeq >= 0x80000000u))) {
            error = message("Invalid or incomplete TGLV recording.");
            return false;
        }
        previousUs = frame.publishedUs;
        previousSeq = frame.seq;
        for (int pos = 0; pos < RegionsPerHand; ++pos) {
            const int region = SdkToRegion[pos];
            const auto &layout = map.regions[region];
            const auto &data = frame.positions[region];
            if (region >= FingerRegions && data.status == CXG_RESERVED) continue; // TGLV v1
            const auto readings = layout.map(data.raw);
            for (int point = 0; point < layout.slotsByPoint.size(); ++point) {
                const int slot = layout.slotsByPoint[point];
                stream << frame.seq << ',' << frame.publishedUs << ',' << (right ? "right" : "left")
                       << ',' << pos << ",P" << point + 1 << ",S" << slot + 1 << ','
                       << int(data.status) << ',' << data.seq;
                if (slot < data.count) {
                    const auto &value = readings[point];
                    stream << ',' << value.x << ',' << value.y << ',' << value.z;
                    if (baseline[region]) {
                        const auto &zero = (*baseline[region])[point];
                        stream << ',' << value.x - zero.x << ',' << value.y - zero.y << ',' << value.z - zero.z;
                    } else {
                        stream << ",,,";
                    }
                } else {
                    stream << ",,,,,,";
                }
                stream << '\n';
            }
        }
    }
    stream.flush();
    if (progress && !progress(input.frames(), input.frames())) return false;
    if (stream.status() != QTextStream::Ok || !output.commit()) {
        error = output.errorString();
        return false;
    }
    return true;
}
} // namespace tactileGlove
