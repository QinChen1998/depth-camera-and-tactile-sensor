#include "TactileGloveSdkTests.h"
#include "../sensors/modules/TactileGloveModule.h"
#include "../sensors/TactileGloveRecording.h"
#include "../sensors/TactileGloveSdk.h"
#include "../sensors/TactileGloveWidget.h"
#include <CxwlGlove.hpp>
#include <QComboBox>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPushButton>
#include <QSlider>
#include <QTableWidget>
#include <QtEndian>
#include <cmath>

using namespace tactileGlove;
namespace {
QByteArray readAll(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

bool writeAll(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

// Compare each tap, including display-only I sites, with the SDK's independent JSON export.
bool standardMap(const QDir &root, const QString &hand)
{
    const auto json = QJsonDocument::fromJson(readAll(root.filePath("SDK/Mapping/" + hand + "-standard.json"))).object();
    const auto regions = json["regions"].toArray();
    if (regions.size() != FingerRegions || json["hand"].toString() != hand) return false;
    int total = 0, physical = 0;
    for (int pos = 0; pos < FingerRegions; ++pos) {
        const auto region = regions[pos].toObject();
        const auto &patch = patchLayout(SdkToRegion[pos]);
        const auto points = region["points"].toArray();
        if (region["position_id"].toInt(-1) != pos || region["physical_count"].toInt() != patch.nativeCount ||
            points.size() != patch.sites.size()) return false;
        physical += patch.nativeCount;
        total += int(points.size());
        for (int i = 0; i < points.size(); ++i) {
            const auto item = points[i].toObject();
            const auto uv = item["uv"].toArray();
            const auto &site = patch.sites[i];
            if (item["point_id"].toString() != patch.label(i) || uv.size() != 2 ||
                std::abs(site.uv.x() - uv[0].toDouble()) > 1e-5 || std::abs(site.uv.y() - uv[1].toDouble()) > 1e-5) return false;
            std::array<double, WireSlots> weights{};
            for (const auto &source : item["sources"].toArray()) {
                const auto entry = source.toObject();
                const int point = entry["physical_point"].toInt() - 1;
                if (point < 0 || point >= patch.nativeCount) return false;
                weights[point] += entry["weight"].toDouble();
            }
            for (int j = 0; j < 4; ++j) weights[site.source.nodes[j]] -= site.source.weights[j];
            for (double difference : weights) if (std::abs(difference) > 1e-5) return false;
        }
    }
    return total == 502 && physical == 162;
}

bool compareRecording(const QDir &root, const QString &name, int expected)
{
    QString error;
    GloveRecordingReader replay;
    if (!replay.open(root.filePath("Example/Data/" + name + ".tglv"), error) || replay.frames() != expected) return false;
    GloveStream stream;
    cxwl::glove::SampleTracker tracker;
    WireFrame frame;
    QByteArray packet;
    for (int i = 0; i < replay.frames(); ++i) {
        CxgFrame native{};
        if (!replay.read(i, packet, frame) || !decodeSdkFrame(packet, native) ||
            !stream.accept(native, qint64(frame.publishedUs - replay.firstUs()))) return false;
        if (name.startsWith("five-")) {
            for (int k = 0; k < 2; ++k) {
                const auto &palm = native.regions[k ? CXG_PALM_LITTLE : CXG_PALM_THUMB];
                const auto &stored = frame.positions[ThumbPalm + k];
                if (palm.status == CXG_RESERVED || stored.status != palm.status ||
                    stored.seq != palm.sample_seq || stored.count != palm.point_count) return false;
                for (int n = 0; n < palm.point_count; ++n) {
                    const auto &a = stored.raw[n];
                    const auto &b = palm.points[n];
                    if (a.x != b.x || a.y != b.y || a.z != b.z) return false;
                }
            }
        }
        if (i < 3 && name == "live") {
            const int xs[]{-11, 13, 23}, ys[]{12, 22, 28};
            const quint32 seq[]{799884, 799885, 799887};
            const auto &p = frame.positions[SdkToRegion[4]];
            if (p.seq != seq[i] || p.raw[0].x != xs[i] || p.raw[0].y != ys[i] || p.raw[0].z != 0) return false;
        }
        for (int pos = 0; pos < RegionsPerHand; ++pos) {
            const auto &region = native.regions[pos];
            const auto update = tracker.observe(region);
            const bool unavailable = update == cxwl::glove::SampleUpdate::unavailable;
            const bool held = update == cxwl::glove::SampleUpdate::held;
            const auto &p = stream.regions[SdkToRegion[pos]];
            if (p.orderingError) return false;
            if (unavailable) {
                if (p.currentValid) return false;
                continue;
            }
            if (p.last.seq != region.sample_seq || p.last.status != CXG_VALID ||
                (!held && p.lastUpdateUs != frame.publishedUs)) return false;
            for (int j = 0; j < WireSlots; ++j) {
                const auto &xyz = p.last.raw[j];
                const auto &raw = region.points[j];
                if (xyz.x != raw.x || xyz.y != raw.y || xyz.z != raw.z) return false;
            }
        }
    }
    return stream.packets == quint64(expected) && !stream.unordered && !stream.duplicates && !stream.malformed;
}
} // namespace

void checkGloveRecordings(const std::function<void(const QString &, bool)> &check, const QByteArray &fixture)
{
    const auto sdk = qEnvironmentVariable("CXWL_GLOVE_TEST_DIR");
    if (!sdk.isEmpty()) {
        const QDir root(sdk);
        check("GLOVE_SDK_EXAMPLE_LIVE_1116_FRAMES_X_338_SLOTS", compareRecording(root, "live", 1116));
        check("GLOVE_SDK_EXAMPLE_HOLDOUT_741_FRAMES_X_338_SLOTS", compareRecording(root, "holdout", 741));
        check("GLOVE_SDK_FIVE_DEMO_250_FRAMES_INCLUDING_PALMS", compareRecording(root, "five-demo", 250));
        check("GLOVE_SDK_FIVE_RECOVERY_100_FRAMES_INCLUDING_PALMS", compareRecording(root, "five-recovery", 100));
        check("GLOVE_SDK_EXAMPLE_BOTH_502_POINT_LAYOUTS_AND_WEIGHTS", standardMap(root, "left") && standardMap(root, "right"));
    }
    QElapsedTimer clock;
    clock.start();
    if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1") {
        GloveReader disabled(clock);
        disabled.start();
        check("GLOVE_READER_OFFLINE_PROHIBITS_USB", disabled.wait(3000) && disabled.result == CXG_INVALID_STATE &&
              disabled.detail == "RV_TEST_OFFLINE_ONLY" && disabled.takePending().empty());
    }

    QTemporaryDir temp;
    WireFrame first;
    if (!temp.isValid() || !decodeGloveFrame(fixture, first)) {
        check("GLOVE_RECORDING_TEST_INPUT", false);
        return;
    }
    check("GLOVE_SDK_VERSION_MATCHES_DIAGNOSTIC_CAPABILITY",
          gloveSdkVersion() == "2.4.0" && gloveSdkSupportsHealth() && CXG_USB_MAX_HZ == 50);
    if (gloveSdkSupportsHealth()) {
        CxgFrame native{};
        auto mapping = InstallationMap::sequentialDefault();
        GloveStream healthStream;
        healthStream.health.configure(mapping);
        bool valid = decodeSdkFrame(fixture, native) && healthStream.accept(native, 0);
        const auto advance = [&] {
            ++native.frame_seq;
            native.published_us += 10000;
            return healthStream.accept(native, qint64(native.published_us - first.publishedUs));
        };
        auto &thumb = native.regions[0];
        ++thumb.sample_seq;
        thumb.points[25].z = 65535;
        auto &indexBase = native.regions[4];
        ++indexBase.sample_seq;
        indexBase.points[25].x = 32767; // Not a physical slot of this 8-point patch.
        valid &= advance();
        const auto &health = healthStream.health;
        const auto &tip = health.regions[SdkToRegion[0]];
        check("GLOVE_SDK_21_HEALTH_PHYSICAL_MASK_SATURATION_AND_JUMP_KEEP_RAW",
              valid && health.valid && tip.saturated == (1u << 25) && tip.jump == (1u << 25) &&
              !health.regions[SdkToRegion[4]].warnings() && healthStream.regions[1].last.raw[25].z == 65535);
        thumb.status = CXG_PORT_LOST;
        valid &= advance();
        check("GLOVE_SDK_21_CHANNEL_LOSS_CLEARS_WARNING_AND_KEEPS_OTHER_REGIONS",
              valid && health.lostChannels == 1 && !tip.warnings() && !healthStream.fresh(1, 20000) &&
              healthStream.fresh(0, 20000) && !healthStream.canTareHand(20000));
        thumb.status = CXG_VALID;
        thumb.points[25].z = 0;
        ++thumb.sample_seq;
        valid &= advance();
        for (int n = 0; n < 98; ++n) {
            ++thumb.sample_seq;
            valid &= advance();
        }
        valid &= !tip.stuck && !health.lostChannels && advance() && !tip.stuck;
        ++thumb.sample_seq;
        valid &= advance();
        check("GLOVE_SDK_21_STUCK_COUNTS_ONLY_NEW_SAMPLES_AND_RESETS_ON_GAP",
              valid && tip.stuck == ((1u << WireSlots) - 1) && !tip.saturated && !tip.jump);
        // A different installation can wire P1 to the 26th slot on this patch.
        mapping.regions[SdkToRegion[4]].slotsByPoint[0] = 25;
        healthStream.health.configure(mapping);
        ++indexBase.sample_seq;
        check("GLOVE_SDK_21_DIAGNOSTICS_FOLLOW_CUSTOM_INSTALLATION",
              !health.valid && advance() && health.valid &&
              health.regions[SdkToRegion[4]].saturated == (1u << 25) && !tip.stuck);
    }
    RecordingContext context;
    context.rightHand = true;
    context.mapping = InstallationMap::sequentialDefault(true);
    context.source = "usb";
    context.wholeHandZero = true;
    for (int r = 0; r < FingerRegions; ++r) context.zero[r] = first.positions[r].raw;
    (*context.zero[1])[0] = {-11, 12, 20};
    auto second = fixture;
    qToLittleEndian(first.seq + 2, second.data() + 8);
    qToLittleEndian(first.publishedUs + 7000, second.data() + 12);
    qToLittleEndian(first.positions[1].seq + 1, second.data() + 28);
    qToLittleEndian(qint16(17), second.data() + 40);
    qToLittleEndian(qint16(14), second.data() + 42);
    qToLittleEndian(quint16(12), second.data() + 44);
    QString error;
    GloveRecordingWriter writer;
    const bool written = writer.start(temp.path(), context, error) &&
        writer.append(fixture, first.seq, first.publishedUs, error) &&
        writer.append(second, first.seq + 2, first.publishedUs + 7000, error) && writer.frames() == 2 &&
        !writer.append(fixture, first.seq, first.publishedUs, error);
    error.clear();
    const auto path = writer.finish(error);
    check("GLOVE_RECORDING_PRESERVES_PACKETS_AND_REJECTS_RESTART",
          written && !writer.active() && !path.isEmpty() && error.isEmpty() && readAll(path) == fixture + second);
    if (path.isEmpty()) return;
    GloveReader worker(clock, nullptr, path);
    worker.start();
    const bool finished = worker.wait(3000);
    const auto frames = worker.takePending();
    check("GLOVE_READER_NATIVE_SESSION_READ_STOP_AND_EOF",
          finished && worker.result == CXG_END_OF_FILE && frames.size() == 2 && worker.takePending().empty() &&
          frames[0].frame.frame_seq == first.seq && frames[1].frame.regions[0].points[0].x == 17 &&
          frames[1].arrivalUs >= frames[0].arrivalUs);
    GloveRecordingReader reader;
    WireFrame decoded;
    QByteArray packet;
    check("GLOVE_RECORDING_SEEK_RESTORES_HAND_MAPPING_ZERO_AND_GAPS",
          reader.open(path, error) && reader.context() && reader.context()->wholeHandZero && reader.context()->rightHand &&
          reader.context()->missingPublishedFrames == 1 && reader.context()->mapping.version == context.mapping.version &&
          reader.durationUs() == 7000 && reader.frames() == 2 && reader.context()->zero[1] &&
          (*reader.context()->zero[1])[0].z == 20 && reader.read(1, packet, decoded) && packet == second &&
          reader.read(0, packet, decoded) && packet == fixture && !reader.read(2, packet, decoded));
    reader.close();

    auto timeline = Workbench::TactileGloveModule::createContactReader();
    auto &contact = *timeline;
    const bool linked=contact.open(path,error);
    const auto start=contact.at(250000,250000), next=contact.at(257000,250000);
    check("MOTION_GLOVE_ACCEPTS_RECORDED_TARE_AND_MANUAL_OFFSET",linked && start && start->index==0
          && next && next->index==1 && next->right && next->differenceUs==0 && next->thumb
          && std::abs(*next->thumb-8.)<.01 && !next->pinch(50));
    check("MOTION_GLOVE_NO_EXTRAPOLATION",!contact.at(249999,250000) && !contact.at(257001,250000));
    contact.close();
    check("MOTION_GLOVE_UNLINK_CLEARS_SAMPLE",!contact.at(257000,250000));
    const auto csv = temp.filePath("physical.csv");
    bool ok = exportGloveRecording(path, csv, false, error);
    const auto lines = readAll(csv).trimmed().split('\n');
    check("GLOVE_EXPORT_162_PHYSICAL_POINTS_PER_FRAME_RAW_AND_SIGNED_DELTAS",
          ok && lines.size() == 325 && lines[163].contains(",right,0,P1,S1,2,") && lines[163].endsWith(",17,14,12,28,2,-8"));
    check("GLOVE_EXPORT_CANCEL_LEAVES_EXISTING_FILE_INTACT",
          writeAll(csv, "keep") && !exportGloveRecording(path, csv, false, error, [](int i, int n) { return i < n; }) &&
          readAll(csv) == "keep" && !exportGloveRecording(path, path, false, error) && readAll(path) == fixture + second);
    {
        TactileGloveWidget offline(nullptr, true);
        offline.playRecording(path);
        auto *timeline = offline.findChild<QSlider *>("gloveReplayTimeline");
        auto *exit = offline.findChild<QPushButton *>("gloveExitReplay");
        auto *binding = offline.findChild<QComboBox *>("gloveStreamHand");
        auto *arrays = offline.findChild<QComboBox *>("gloveArraySelection");
        auto *table = offline.findChild<QTableWidget *>("gloveArrayValues");
        auto *sources = offline.findChild<QComboBox *>("gloveDevice");
        ok = timeline && exit && binding && arrays && table && sources && timeline->maximum() == 1 &&
            binding->currentIndex() == 2 && !binding->isEnabled();
        if (ok) {
            arrays->setCurrentIndex(arrays->findData(RegionsPerHand + 1));
            timeline->setValue(1);
            ok = table->item(0, 3)->text() == "-8";
            timeline->setValue(0);
            ok &= table->item(0, 3)->text() == "-20";
            auto *previous = offline.findChild<QAbstractButton *>("glovePreviousFrame");
            auto *next = offline.findChild<QAbstractButton *>("gloveNextFrame");
            bool steps = previous && next && !previous->isEnabled() && next->isEnabled();
            if (steps) {
                next->click();
                steps &= timeline->value() == 1 && table->item(0, 3)->text() == "-8" &&
                    !next->isEnabled() && previous->isEnabled();
                offline.playRecording(temp.filePath("absent.tglv"));
                steps &= timeline->value() == 1 && table->item(0, 3)->text() == "-8";
                previous->click();
                steps &= timeline->value() == 0 && table->item(0, 3)->text() == "-20";
            }
            check("GLOVE_REPLAY_STEP_BUTTONS_AND_FAILED_OPEN_KEEP_CONTEXT", steps);
            exit->click();
            ok &= sources->count() == 1 && !timeline->isVisibleTo(&offline);
        }
        check("GLOVE_RECORDING_OFFLINE_SEEK_BACKWARD_AND_EXIT_TO_SIMULATION", ok);
    }

    const auto metadata = QFileInfo(path).dir().filePath("session.json");
    auto json = QJsonDocument::fromJson(readAll(metadata)).object();
    json["frames"] = 42;
    check("GLOVE_RECORDING_CORRUPT_METADATA_FAILS_WITHOUT_DEFAULTING_HAND",
          writeAll(metadata, QJsonDocument(json).toJson()) && !reader.open(path, error) && !reader.isOpen() && !reader.context());
    const auto broken = temp.filePath("truncated.tglv");
    check("GLOVE_RECORDING_REJECTS_TRUNCATED_LAST_PACKET",
          writeAll(broken, fixture + second.chopped(1)) && !reader.open(broken, error) && !reader.isOpen());
}
