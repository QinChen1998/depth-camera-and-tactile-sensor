#include "TactileGloveSdkTests.h"
#include "../sensors/TactileGloveWidget.h"
#include "../sensors/TactileGloveCanvas.h"
#include "../sensors/TactilePlot.h"
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTranslator>
#include <QtEndian>
#include <algorithm>

using namespace tactileGlove;
namespace {
void settle(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
bool writeFile(const QString &name, const QByteArray &data)
{
    QFile f(name);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.flush();
}

void checkLatestReadings(const QString &path, const QByteArray &fixture,
                         const std::function<void(const QString &, bool)> &check)
{
    quint32 frame = 0;
    const auto packet = [&](quint32 seq, quint64 reply, quint64 published, int load, char status = 2) {
        auto data = fixture;
        qToLittleEndian(++frame, data.data() + 8);
        qToLittleEndian(published, data.data() + 12);
        for (int pos = 0; pos < GloveRegions; ++pos) {
            auto *r = data.data() + 24 + 172 * pos;
            r[1] = status;
            qToLittleEndian(seq, r + 4);
            qToLittleEndian(reply, r + 8);
            for (int p = 0; p < WireSlots; ++p) {
                qToLittleEndian(qint16(load / 2), r + 16 + 6*p);
                qToLittleEndian(qint16(-load / 4), r + 18 + 6*p);
                qToLittleEndian(quint16(load), r + 20 + 6*p);
            }
        }
        return data;
    };
    const auto a = packet(10, 1000000, 1000000, 0), b = packet(12, 1015000, 1030000, 0);
    auto c = packet(14, 1030000, 1030000, 1200), reuse = packet(14, 1030000, 1040000, 1200);
    // The thumb tip updates while the thumb base keeps its previous reply.
    for (auto *snapshot : {&c, &reuse})
        std::copy_n(b.constData() + 24 + 172, 172, snapshot->data() + 24 + 172);
    GloveStream stream;
    const auto &thumb = stream.regions[SdkToRegion[0]];
    const auto &base = stream.regions[SdkToRegion[1]];
    bool ok = stream.accept(a, 0) && stream.accept(b, 30000) && stream.accept(c, 30000) && stream.accept(reuse, 40000);
    const auto map = InstallationMap::sequentialDefault().regions[SdkToRegion[0]];
    check("GLOVE_LATEST_VALUES_HOLD_INDEPENDENTLY_WITH_ORIGINAL_TIME_AND_SEQUENCE",
          ok && thumb.history.size() == 3 && thumb.history.back().bridgeFromPrevious &&
          tactile::sameForce(map.mapSample(thumb.history, 2, 0)[0], {600,-300,1200}) &&
          thumb.last.seq == 14 && thumb.skipped == 2 && thumb.reused == 1 && !stream.gaps &&
          base.history.size() == 2 && base.last.seq == 12 && base.reused == 2 && base.last.raw[0].z == 0 &&
          stream.ageUs(SdkToRegion[0], 40000) == 10000 && stream.ageUs(SdkToRegion[1], 40000) == 25000 &&
          stream.fresh(SdkToRegion[0], 330000) && !stream.fresh(SdkToRegion[0], 330001));
    ok = stream.accept(packet(14, 1030000, 1042000, 1200, 3), 42000) &&
         stream.accept(packet(15, 1045000, 1045000, 240), 45000) && thumb.history.back().startsValidRun &&
         !thumb.history.back().bridgeFromPrevious;
    ok &= stream.accept(packet(16, 1095001, 1095001, 360), 95001) && thumb.history.back().startsSegment;
    ok &= stream.accept(packet(20, 1100000, 1100000, 720), 100000) && !thumb.history.back().bridgeFromPrevious;
    ok &= stream.accept(packet(23, 1150000, 1150000, 120), 150000) && thumb.history.back().bridgeFromPrevious &&
          stream.accept(packet(24, 1150000, 1151000, 240), 151000) && !thumb.history.back().startsSegment;
    ok &= stream.tareHand(151000) && stream.accept(packet(25, 1160000, 1160000, 300), 160000);
    check("GLOVE_LATEST_CURVE_GAPS_FAULTS_AND_TARE", ok && thumb.history.size() == 1 &&
          !thumb.history.back().bridgeFromPrevious && (*thumb.zero)[0].z == 240);

    ok = writeFile(path, a+b+c+reuse);
    for (bool legacySetting : {false, true}) {
        QSettings().setValue("tactileGlove/display/optimizedReadings", legacySetting);
        TactileGloveWidget w;
        w.findChild<QComboBox *>("gloveStreamHand")->setCurrentIndex(1);
        w.playRecording(path);
        w.findChild<QComboBox *>("gloveArraySelection")->setCurrentIndex(SdkToRegion[0]);
        settle(90);
        auto *table = w.findChild<QTableWidget *>("gloveArrayValues");
        ok &= !w.findChild<QPushButton *>("gloveReadoutMode") && !w.findChild<QComboBox *>("gloveDataView") &&
              table->item(0,0)->text() == "P1" && table->item(0,1)->text() == "600" &&
              table->item(0,2)->text() == "-300" && table->item(0,3)->text() == "1200";
    }
    check("GLOVE_LATEST_REPLAY_ACCEPTS_SHARED_TICKS_AND_IGNORES_LEGACY_MODE", ok);
}

void checkReadoutMarkers(const std::function<void(const QString &, bool)> &check, const QString &report)
{
    class Curve : public QWidget {
    public:
        QVector<TactilePlotSample> samples;
        void paintEvent(QPaintEvent *) override { paintTactileCurve(*this, samples, 10000000000LL, 10000000000LL, true); }
    } curve;
    curve.resize(600, 240);
    for (qint64 t : {2000000000LL, 5000000000LL, 8000000000LL})
        curve.samples.append({t, {100, 0, -100}, true, false});
    const auto raw = curve.grab().toImage();
    curve.samples[1].bridgeFromPrevious = true;
    curve.update();
    const auto bridged = curve.grab().toImage();
    const int left = curve.fontMetrics().horizontalAdvance("-200") + 12;
    const auto xAt = [&](double fraction) { return qRound((left + fraction * (curve.width() - left - 12)) * raw.devicePixelRatio()); };
    const auto redPixels = [](const QImage &plot, int x) {
        int count = 0;
        // Stay inside the data area. Windows subpixel antialiasing also colors tick labels.
        for (int y = plot.height() / 5; y < plot.height() / 2; ++y) {
            const auto c = plot.pixelColor(x, y);
            if (c.red() > c.green() + 50 && c.red() > c.blue() + 50) ++count;
        }
        return count;
    };
    int firstGap = 0, secondGap = 0;
    for (int x = xAt(.28); x < xAt(.42); ++x) firstGap += redPixels(bridged, x);
    for (int x = xAt(.58); x < xAt(.72); ++x) secondGap += redPixels(bridged, x);
    const bool correct = firstGap > 0 && secondGap == 0 && redPixels(raw, xAt(.5)) > redPixels(bridged, xAt(.5)) &&
                         redPixels(bridged, xAt(.8)) == redPixels(raw, xAt(.8)) && redPixels(raw, xAt(.8)) >= 4;
    if (!correct) {
        raw.save(report + ".glove-markers-gaps.png");
        bridged.save(report + ".glove-markers-dashed.png");
    }
    check("GLOVE_DASH_JOINS_SHORT_GAP_AND_DOTS_MARK_ONLY_TRUE_SINGLETONS", correct);
}

void checkShearWindow(const std::function<void(const QString &, bool)> &check)
{
    bool motion = true, noise = true, opposed = true, distributed = true;
    for (const auto hand : {Hand::Left, Hand::Right}) {
        for (const auto &region : model(hand).regions) {
            const auto &layout = patchLayout(region.index);
            const int p = layout.referencePoint;
            const auto confirm = [&](std::initializer_list<tactile::Force> newestFirst) {
                ShearWindow window;
                for (const auto &v : newestFirst) {
                    ArrayReadings raw{};
                    raw[p] = v;
                    window.add(region, raw, {}, 0);
                }
                return window.confirmed(layout.nativeCount, ShearWindow::DefaultThreshold);
            };
            const tactile::Force push{1200, 0, 0}, turn{-1200, 0, 0}, normal{0, 0, 6500};
            motion &= confirm({push, push}).resultant.x == 0 &&
                      confirm({push, push, push}).resultant.x > 1199 &&
                      confirm({turn, push, push, push, push}).resultant.x > 1199 &&
                      confirm({turn, turn, turn, push, push}).resultant.x < -1199 &&
                      confirm({normal, normal, push, push, push}).resultant.x == 0;
            const auto scatter = confirm({push, {0,1200,0}, turn, {0,-1200,0}, push});
            noise &= tactile::sameForce(scatter.resultant, {}) && tactile::sameForce(scatter.points[p], {}) &&
                     tactile::sameForce(confirm({normal, normal, normal}).resultant, {});
            ArrayReadings counter{};
            counter[p] = push;
            counter[(p + 1) % layout.nativeCount] = {-1100, 0, 0};
            ShearWindow balanced;
            for (int i = 0; i < 3; ++i) balanced.add(region, counter, {}, 0);
            const auto arrows = balanced.confirmed(layout.nativeCount, 1);
            opposed &= tactile::sameForce(arrows.resultant, {}) && tactile::sameForce(arrows.points[p], push);
            ArrayReadings light{};
            light.fill({60, 0, 0});
            ShearWindow shared;
            for (int i = 0; i < 3; ++i) shared.add(region, light, {}, 0);
            const auto together = shared.confirmed(layout.nativeCount, ShearWindow::DefaultThreshold);
            distributed &= together.resultant.x > 0 && tactile::sameForce(together.points[p], {});
        }
    }
    check("GLOVE_STABLE_SHEAR_LOCAL_PUSH_SINGLE_OUTLIER_REVERSAL_AND_RELEASE", motion);
    check("GLOVE_STABLE_SHEAR_SCATTERED_XY_AND_NORMAL_ONLY_ARE_QUIET", noise);
    check("GLOVE_STABLE_SHEAR_OPPOSING_POINTS_CANCEL_ONLY_THE_OVERVIEW_ARROW", opposed);
    check("GLOVE_STABLE_SHEAR_WEAK_BUT_COHERENT_PATCH_FORCE_IS_VISIBLE", distributed);
}

void checkShearReplay(TactileGloveWidget &widget, const QString &path, const QByteArray &fixture,
                      const std::function<void(const QString &, bool)> &check)
{
    auto *hand = widget.findChild<QComboBox *>("gloveStreamHand");
    auto *mode = widget.findChild<QComboBox *>("gloveDisplayMode");
    auto *shear = widget.findChild<QPushButton *>("gloveShearResultant");
    auto *direction = widget.findChild<QComboBox *>("gloveShearDirection");
    auto *threshold = widget.findChild<QSpinBox *>("gloveShearThreshold");
    auto *canvas = widget.findChild<TactileGloveCanvas *>();
    auto *curves = widget.findChild<QWidget *>("gloveForceCurves");
    auto *table = widget.findChild<QTableWidget *>("gloveArrayValues");
    hand->setCurrentIndex(1);
    mode->setCurrentIndex(int(DisplayMode::NormalHeatmapShear));
    shear->setChecked(true);
    direction->setCurrentIndex(1);
    threshold->setValue(ShearWindow::DefaultThreshold);
    widget.findChild<QComboBox *>("gloveArraySelection")->setCurrentIndex(1); // Left thumb tip.
    widget.findChild<QDoubleSpinBox *>("gloveArrowGain")->setValue(50);
    canvas->frontView();
    const auto scene = [&] { return canvas->grab().toImage(); };
    const auto replay = [&](int distinct, bool fault, quint64 lateUs = 0) {
        QByteArray recording;
        for (int i = 0; i < 5; ++i) {
            auto packet = fixture;
            const quint64 published = 1000000 + 1000 * i + (i == 4 ? lateUs : 0);
            qToLittleEndian(quint32(i), packet.data() + 8);
            qToLittleEndian(published, packet.data() + 12);
            for (int pos = 0; pos < GloveRegions; ++pos) {
                auto *r = packet.data() + 24 + 172 * pos;
                r[1] = (fault && pos == 0 && i == 2) ? 3 : 2;
                // Genuine replies may share one SDK clock tick. Reused replies also keep their sequence.
                qToLittleEndian(quint32(std::min(i + 1, distinct)), r + 4);
                qToLittleEndian(quint64(1000000), r + 8);
                for (int p = 0; p < WireSlots; ++p) {
                    qToLittleEndian(qint16(pos == 0 && p == 25 ? 1600 : 0), r + 16 + 6*p);
                    qToLittleEndian(qint16(0), r + 18 + 6*p);
                    qToLittleEndian(quint16(500), r + 20 + 6*p);
                }
            }
            recording += packet;
        }
        if (!writeFile(path, recording)) return false;
        widget.playRecording(path);
        settle(int(lateUs / 1000) + 40);
        return true;
    };
    bool ok = replay(1, false);
    const auto quiet = scene(), curve = curves->grab().toImage();
    direction->setCurrentIndex(0);
    const bool thresholdHidden = threshold->parentWidget()->isHidden();
    const auto instant = scene();
    const bool independent = table->item(25,1)->text() == "1600" && curves->grab().toImage() == curve;
    direction->setCurrentIndex(1);
    check("GLOVE_STABLE_SHEAR_REUSED_REPLY_AND_REPAINT_KEEP_QUIET_AT_50X",
          ok && instant != quiet && scene() == quiet && independent);
    ok = replay(5, false) && scene() == instant;
    auto *editor = threshold->findChild<QLineEdit *>();
    bool typed = editor && thresholdHidden && !threshold->parentWidget()->isHidden();
    if (editor) {
        editor->selectAll();
        for (const QChar digit : QStringLiteral("2000")) {
            QKeyEvent key(QEvent::KeyPress, Qt::Key_0 + digit.digitValue(), Qt::NoModifier, QString(digit));
            QCoreApplication::sendEvent(editor, &key);
        }
        typed &= threshold->value() == ShearWindow::DefaultThreshold && scene() == instant;
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(threshold, &enter);
    }
    check("GLOVE_STABLE_SHEAR_ACCEPTS_TYPED_THRESHOLD_ON_CONFIRMATION", typed && threshold->value() == 2000);
    ok &= scene() == quiet && table->item(25,1)->text() == "1600";
    TactileGloveWidget reopened;
    check("GLOVE_STABLE_SHEAR_SAME_TICK_REPLIES_AND_REMEMBERED_THRESHOLD",
          ok && reopened.findChild<QSpinBox *>("gloveShearThreshold")->value() == 2000 &&
          reopened.findChild<QComboBox *>("gloveShearDirection")->currentIndex() == 1);
    threshold->setValue(ShearWindow::DefaultThreshold);
    ok = replay(5, true) && scene() == quiet && replay(5, false, 130000) && scene() == quiet;
    ok &= replay(5, false) && scene() == instant;
    widget.findChild<QPushButton *>("gloveTareHand")->click();
    const auto tared = scene();
    shear->setChecked(false);
    check("GLOVE_STABLE_SHEAR_FAULT_AGE_AND_TARE_CLEAR_CONFIRMATION",
          ok && scene() == tared && table->item(25,1)->text() == "0");
}
} // namespace
void checkTactileGloveSdk(const std::function<void(const QString &, bool)> &check, const QString &report)
{
    QFile file(":/tactile-glove-data/measured-snapshot.tglv");
    QFile oracle(":/tactile-glove-data/one-real-frame.json");
    const bool opened = file.open(QIODevice::ReadOnly) && oracle.open(QIODevice::ReadOnly);
    const QByteArray bytes = file.readAll();
    const auto records = QJsonDocument::fromJson(oracle.readAll()).object()["positions"].toArray();
    WireFrame decoded;
    check("GLOVE_SDK_REAL_FIXTURE_AVAILABLE", opened && records.size() == 16 && decodeGloveFrame(bytes, decoded));
    if (!opened || records.size() != 16 || !decodeGloveFrame(bytes, decoded))
        return;
    checkShearWindow(check);
    const std::array<int, 13> byAnatomy{1, 0, 4, 3, 2, 7, 6, 5, 10, 9, 8, 12, 11};
    bool same = decoded.seq == 1998 && decoded.publishedUs == 283283894316ULL;
    for (int i = 0; i < 13; ++i) {
        const auto p = records[i].toObject();
        const auto &actual = decoded.positions[byAnatomy[i]];
        const auto xyz = p["points"].toArray();
        same &= actual.status == p["status"].toInt() && actual.seq == p["sample_seq"].toInteger() &&
                actual.receivedUs == p["received_us"].toInteger() && actual.count == 26 && xyz.size() == 26;
        for (int j = 0; j < xyz.size(); ++j) {
            const auto a = xyz[j].toArray();
            same &= tactile::sameForce(actual.raw[j], {a[0].toDouble(), a[1].toDouble(), a[2].toDouble()});
        }
    }
    check("GLOVE_SDK_REAL_FRAME_ALL_338_XYZ_AND_TIMESTAMPS",
          same && tactile::sameForce(decoded.positions[1].raw[25], {4, 28, 0}));
    const auto package = [&](quint32 seq, quint64 extra) {
        auto b = bytes;
        qToLittleEndian(seq, b.data() + 8);
        qToLittleEndian(decoded.publishedUs + extra, b.data() + 12);
        return b;
    };
    auto bad = bytes;
    bad[24 + 172 * 13 + 171] = 1;
    auto future = bytes;
    qToLittleEndian(decoded.publishedUs + 1, future.data() + 32);
    auto header = bytes;
    header[20] = 25;
    auto count = bytes;
    count[26] = 18;
    check("GLOVE_SDK_REJECT_LENGTH_HEADER_RESERVED_COUNT_TIME",
          !decodeGloveFrame(bytes.chopped(1), decoded) && !decodeGloveFrame(header, decoded) &&
              !decodeGloveFrame(bad, decoded) && !decodeGloveFrame(count, decoded) &&
              !decodeGloveFrame(future, decoded));
    auto extremes = bytes;
    qToLittleEndian(qint16(-32768), extremes.data() + 40);
    qToLittleEndian(qint16(32767), extremes.data() + 42);
    qToLittleEndian(quint16(65535), extremes.data() + 44);
    WireFrame edgeFrame;
    check("GLOVE_SDK_SIGNED_XY_UNSIGNED_Z",
          decodeGloveFrame(extremes, edgeFrame) &&
              tactile::sameForce(edgeFrame.positions[1].raw[0], {-32768, 32767, 65535}));
    check("GLOVE_SDK_CROSS_REGION_WINDOW_BOUNDARIES",replyTimesCompatible(10500,500,10000)
        && !replyTimesCompatible(10501,500,10000) && !replyTimesCompatible(0,500,10000));
    const auto simulationName = QCoreApplication::translate("TactileGloveWidget", "Simulation");
    TactileGloveWidget isolated(nullptr, true);
    isolated.enableLiveCapture();
    auto *offlineSources = isolated.findChild<QComboBox *>("gloveDevice");
    check("GLOVE_OFFLINE_WINDOW_ONLY_OFFERS_SIMULATION",
          offlineSources->count() == 1 && offlineSources->currentText() == simulationName);
    GloveStream live;
    bool ok = live.accept(bytes, 100) && live.spanUs(100) == 11784 && live.tare(1, 100);
    const auto repeated = package(1999, 10000);
    ok &= live.accept(repeated, 10100) && live.regions[1].reused == 1 && live.regions[1].history.empty() &&
          !live.accept(repeated, 10200) && live.duplicates == 1 && !live.accept(bytes, 10300) && live.unordered == 1;
    check("GLOVE_SDK_REGION_CLOCK_REUSE_DUPLICATE_REORDER", ok);

    auto sameTick = package(decoded.seq + 1, 0);
    qToLittleEndian(decoded.positions[1].seq + 1, sameTick.data() + 28);
    qToLittleEndian(qint16(42), sameTick.data() + 40);
    GloveStream coarseClock;
    const auto &coarsePosition = coarseClock.regions[1];
    bool coarse = coarseClock.accept(bytes, 0) && coarseClock.accept(sameTick, 10000)
        && coarseClock.frameSeq == decoded.seq + 1 && coarseClock.gaps == 0 && coarseClock.unordered == 0
        && coarseClock.fresh(1, 10000) && coarsePosition.last.raw[0].x == 42
        && coarsePosition.history.size() == 2 && coarsePosition.intervalsUs.empty();
    auto laterTick = package(decoded.seq + 2, 16000);
    qToLittleEndian(decoded.positions[1].seq + 2, laterTick.data() + 28);
    qToLittleEndian(decoded.positions[1].receivedUs + 16000, laterTick.data() + 32);
    coarse &= coarseClock.accept(laterTick, 20000) && coarsePosition.intervalPercentile(.99) == 16000;
    coarse &= !coarseClock.accept(package(decoded.seq + 3, 15000), 30000) && coarseClock.unordered == 1;
    auto earlierReply = package(decoded.seq + 3, 20000);
    qToLittleEndian(decoded.positions[1].seq + 3, earlierReply.data() + 28);
    qToLittleEndian(decoded.positions[1].receivedUs + 15000, earlierReply.data() + 32);
    check("GLOVE_SDK_SAME_TICK_ADVANCES_AND_BACKWARD_TIMES_ARE_REJECTED",
          coarse && coarseClock.accept(earlierReply, 40000) && coarseClock.gaps == 0
              && coarsePosition.history.size() == 3 && coarsePosition.orderingError);

    auto advanced = package(2001, 20000);
    qToLittleEndian(decoded.positions[1].seq + 3, advanced.data() + 28);
    qToLittleEndian(decoded.positions[1].receivedUs + 18000, advanced.data() + 32);
    auto &thumb = live.regions[1];
    ok = live.accept(advanced, 20100) && live.gaps == 1 && thumb.skipped == 2 && thumb.history.size() == 1 &&
         thumb.history.back().startsSegment;
    auto fault = advanced;
    fault[25] = 3;
    qToLittleEndian(quint32(2002), fault.data() + 8);
    qToLittleEndian(decoded.publishedUs + 30000, fault.data() + 12);
    ok &= live.tare(0, 20100) && live.accept(fault, 30100) && !thumb.zero && !live.tare(1, 30100) &&
          live.regions[0].zero.has_value() && !live.spanUs(30100) && !live.fresh(1, 30100) &&
          tactile::sameForce(thumb.last.raw[25], {4, 28, 0});
    check("GLOVE_SDK_GAP_AND_ONE_REGION_FAULT_RETAIN_RAW_INVALIDATE_ITS_ZERO", ok);
    live.expire(1300101);
    check("GLOVE_SDK_SILENCE_USES_LOCAL_CLOCK",
          !live.available(1300101) && !live.tare(0, 1300101) && !live.regions[0].zero);
    auto reset = package(0, 1400000);
    for (int i = 0; i < 13; ++i) {
        char *r = reset.data() + 24 + 172 * i;
        std::fill(r + 1, r + 172, char(0));
        r[1] = 3;
    }
    check("GLOVE_SDK_RESTART_WITH_UNPOWERED_GLOVE", live.accept(reset, 1400100) && live.restarts == 1 &&
                                                        live.available(1400100) && !live.regions[1].last.count &&
                                                        live.regions[1].history.empty() && !live.spanUs(1400100));
    {
        GloveStream handStream;
        bool all = handStream.accept(fault, 0) && !handStream.tareHand(0) && !handStream.handTared();
        for (const auto &p : handStream.regions) all &= !p.zero.has_value();
        handStream = {};
        all &= handStream.accept(bytes, 0) && handStream.tareHand(0) && !handStream.canTareHand(0);
        for (int r = 0; r < GloveRegions; ++r) {
            const auto &p = handStream.regions[r];
            all &= p.zero && p.history.empty();
            if (p.zero) for (int i = 0; i < WireSlots; ++i)
                all &= tactile::sameForce((*p.zero)[i], decoded.positions[r].raw[i]);
        }
        all &= handStream.accept(sameTick, 10000) && handStream.canTareHand(10000);
        const auto &p = handStream.regions[1];
        all &= p.zero && tactile::sameForce(displayForce(p.last.raw[0], (*p.zero)[0], 0), {34, 0, 0});
        all &= handStream.accept(fault, 30000) && !handStream.tareHand(30000);
        handStream.expire(1300000);
        all &= handStream.handTared() && p.zero && tactile::sameForce((*p.zero)[0], {8, 33, 0});
        check("GLOVE_SDK_WHOLE_HAND_ZERO_ATOMIC_PER_POINT_PERSISTS_UNTIL_SESSION_RESET",
              all && handStream.accept(reset, 1400000) && !handStream.handTared() && !p.zero);
    }
    {
        GloveStream stream;
        bool aligned = stream.accept(bytes, 0);
        const auto first = stream.pairedSamples(0, 1, 0, 10000);
        aligned &= first && (*first)[0] == stream.regions[0].history.size() && (*first)[1] == stream.regions[1].history.size();
        aligned &= stream.accept(advanced, 20000);
        const auto pair = stream.pairedSamples(0, 1, 20000, 10000);
        aligned &= pair && (*pair)[0] == stream.regions[0].history.size() && (*pair)[1] == 0 &&
                   !stream.pairedSamples(0, 1, PositionTimeoutUs + 20000, 10000);
        aligned &= stream.accept(fault, 30000) && !stream.pairedSamples(0, 1, 30000, 10000);
        auto recovered = package(2003, 40000);
        qToLittleEndian(decoded.positions[1].seq + 4, recovered.data() + 28);
        qToLittleEndian(decoded.positions[1].receivedUs + 40000, recovered.data() + 32);
        check("GLOVE_SDK_COVERAGE_PAIRS_FRESH_REPLIES_WITHOUT_CROSSING_FAULTS",
              aligned && stream.accept(recovered, 40000) && stream.fresh(1, 40000) &&
                  !stream.pairedSamples(0, 1, 40000, 10000));
    }
    GloveStream faultStates;
    bool statuses=faultStates.accept(bytes,0);
    for (quint8 status : {4,5}) {
        auto packet=package(2000+status,10000*status);
        packet[25]=status;
        statuses &= faultStates.accept(packet,10000*status) && faultStates.regions[1].last.status==status
            && !faultStates.fresh(1,10000*status) && faultStates.fresh(0,10000*status)
            && faultStates.regions[1].history.size()==1;
    }
    auto inconsistent=package(2010,70000);
    inconsistent[40]^=1;
    statuses &= faultStates.accept(inconsistent,70000) && faultStates.regions[1].orderingError
        && faultStates.regions[1].last.raw[0].x==8 && !faultStates.canTare(1,70000);
    check("GLOVE_SDK_FAULT4_FAULT5_IMMUTABLE_SAMPLE_AND_LOCAL_RECOVERY",statuses
        && faultStates.accept(package(2011,80000),80000) && !faultStates.canTare(1,80000));
    auto waiting=reset;
    for (int i=0;i<13;++i) waiting[25+172*i]=1;
    GloveStream empty;
    check("GLOVE_SDK_WAITING_FIRST_HAS_NO_BASELINE_OR_HISTORY",empty.accept(waiting,0) && !empty.canTare(4,0)
        && empty.regions[4].history.empty() && empty.regions[4].last.status==1);
    GloveStream wrapped;
    for (int i = 0; i < 3; ++i) {
        auto b = package(quint32(0xfffffffeu + i), 10000 * i);
        qToLittleEndian(quint32(0xfffffffeu + i), b.data() + 28);
        qToLittleEndian(decoded.positions[1].receivedUs + 10000 * i, b.data() + 32);
        ok = wrapped.accept(b, 10000 * i) && (i == 0 || ok);
    }
    check("GLOVE_SDK_COUNTER_WRAP_CONSECUTIVE_INTERVALS", ok && !wrapped.gaps && !wrapped.restarts &&
                                                              wrapped.regions[1].history.size() == 3 &&
                                                              wrapped.regions[1].intervalPercentile(.99) == 10000);

    // This deliberately reversed mapping and rotation exist only inside the offline test.
    QJsonArray slotsByP;
    for (int i = 0; i < 26; ++i)
        slotsByP.append(26 - i);
    QJsonObject region{{"position_id", 0},
                       {"p_to_slot", slotsByP},
                       {"axes", QJsonArray{QJsonArray{0, 1, 0}, QJsonArray{-1, 0, 0}, QJsonArray{0, 0, 1}}}};
    QJsonObject profile{
        {"schema", 1}, {"geometry", "touchglove-patches-v1"}, {"hand", "left"}, {"regions", QJsonArray{region}}};
    const auto profileBytes = QJsonDocument(profile).toJson();
    InstallationMap mapping;
    auto duplicate = slotsByP;
    duplicate[0] = duplicate[1].toInt();
    auto badRegion = region;
    badRegion["p_to_slot"] = duplicate;
    auto badProfile = profile;
    badProfile["regions"] = QJsonArray{badRegion};
    ok = !mapping.load(profileBytes, true) && !mapping.load(QJsonDocument(badProfile).toJson(), false);
    badRegion = region;
    badRegion["axes"] = QJsonArray{QJsonArray{0, 1, 0}, QJsonArray{0, 1, 0}, QJsonArray{0, 0, 1}};
    badProfile["regions"] = QJsonArray{badRegion};
    check("GLOVE_SDK_MAP_BINDS_HAND_REJECTS_REPEATED_SLOTS_AND_BAD_AXES",
          ok && !mapping.load(QJsonDocument(badProfile).toJson(), false) && mapping.load(profileBytes, false) &&
              mapping.mapped(1) && !mapping.mapped(0) &&
              tactile::sameForce(mapping.regions[1].map(decoded.positions[1].raw)[0], {28, -4, 0}));

    const auto defaultMapping = InstallationMap::sequentialDefault();
    const auto &thumbMapping = defaultMapping.regions[byAnatomy[0]];
    const auto resting = decoded.positions[byAnatomy[0]].raw;
    auto pressing = resting;
    pressing[25] = {900, -300, 2500};
    std::deque<GloveSample> samples{{1, resting, true}, {2, resting, false}, {3, pressing, false}, {4, resting, false}};
    bool filtersSpike = tactile::sameForce(thumbMapping.mapSample(samples, 2, 100)[25], resting[25])
        && tactile::sameForce(thumbMapping.mapSample(samples, 3, 100)[25], resting[25]);
    samples[3].readings = pressing;
    filtersSpike &= tactile::sameForce(thumbMapping.mapSample(samples, 3, 100)[25], pressing[25]);
    samples[2].startsSegment = true;
    check("GLOVE_SDK_DISPLAY_JUMP_FILTER_HANDLES_SPIKES_STEPS_AND_GAPS",
          filtersSpike && tactile::sameForce(thumbMapping.mapSample(samples, 2, 100)[25], pressing[25]));

    QSettings displayPreferences;
    displayPreferences.beginGroup("tactileGlove/display");
    QVariantMap savedDisplayPreferences;
    for (const auto &key : displayPreferences.allKeys())
        savedDisplayPreferences.insert(key, displayPreferences.value(key));

    TactileGloveWidget w;
    auto *sources = w.findChild<QComboBox *>("gloveDevice"), *hand = w.findChild<QComboBox *>("gloveStreamHand");
    auto *arrays = w.findChild<QComboBox *>("gloveArraySelection");
    auto *button = w.findChild<QPushButton *>("gloveConnect"), *tare = w.findChild<QPushButton *>("gloveTare");
    auto *tareHand = w.findChild<QPushButton *>("gloveTareHand");
    auto *table = w.findChild<QTableWidget *>("gloveArrayValues");
    auto *canvas = w.findChild<TactileGloveCanvas *>();
    auto *port = w.findChild<QSpinBox *>("gloveUdpPort");
    auto *disconnect = w.findChild<QPushButton *>("gloveDisconnect");
    auto *state = w.findChild<QLabel *>("gloveSimulationStatus");
    w.findChild<QPushButton *>("gloveShowStatus")->setChecked(true);
    auto *density = w.findChild<QComboBox *>("gloveDensity");
    auto *jump = w.findChild<QSpinBox *>("gloveJumpThreshold");
    auto *noise = w.findChild<QPushButton *>("gloveNoiseEnabled");
    auto *noiseThreshold = w.findChild<QSpinBox *>("gloveNoiseThreshold");
    const auto *replyWindow = w.findChild<QSpinBox *>("gloveReplyWindowMs");
    check("GLOVE_UI_REPLY_WINDOW_MINIMUM_AND_DEFAULT_ARE_10_MS",
          replyWindow && replyWindow->minimum() == 10 && replyWindow->value() == 10);
    const int sdkIndex = sources->findText(QStringLiteral("SDK"));
    const int simulationIndex = sources->findText(simulationName);
    check("GLOVE_UI_SOURCES_ARE_SDK_AND_SIMULATION",
          sources->count() == 2 && sdkIndex == 0 && simulationIndex == 1);
    ok = sources->currentIndex() == simulationIndex && !button->isEnabled() &&
         canvas->options().spatialReadings && !tareHand->isEnabled();
    hand->setCurrentIndex(1);
    w.playRecording(file.fileName());
    check("GLOVE_UI_SNAPSHOT_OPENS_PHYSICAL_VIEW_AND_OFFERS_WHOLE_HAND_ZERO",
          sources->currentIndex() == sdkIndex && port->isEnabled() && !w.findChild<QComboBox *>("gloveDataView") &&
          table->item(0,0)->text() == "P1" && tareHand->isEnabled());
    density->setCurrentIndex(1);
    check("GLOVE_UI_SDK_DISPLAY_CONTROLS_AND_DENSITY_ON_PHYSICAL_LAYOUT",
          density->isEnabled() && canvas->options().interpolated &&
              table->rowCount() == patchLayout(arrays->currentData().toInt() % RegionsPerHand).sites.size() &&
              jump->isEnabled() && jump->value() == 0 && noise->isEnabled() && !noise->isChecked() &&
              !noiseThreshold->isEnabled());
    density->setCurrentIndex(0);
    arrays->setCurrentIndex(arrays->findData(14));
    ok &= table->item(25, 1)->text() == QStringLiteral("—") && !tare->isEnabled();
    check("GLOVE_UI_MEASURED_SNAPSHOT_ONLY_SHOWS_BOUND_HAND", ok);
    arrays->setCurrentIndex(arrays->findData(1));
    w.resize(1160,820);
    table->selectRow(25);
    check("GLOVE_UI_REAL_SNAPSHOT_SCREENSHOT",w.grab().save(report+".glove-sdk-snapshot.png"));
    const auto chart=w.findChild<QWidget *>("gloveForceCurves")->grab().toImage();
    bool hasMeasuredPoint=false;
    for (int y=chart.height()/3;y<chart.height()*2/3 && !hasMeasuredPoint;++y) {
        for (int x=chart.width()*4/5;x<chart.width();++x) {
            const auto color=chart.pixelColor(x,y);
            if (color.green()>color.red()+25 && color.green()>color.blue()+16) {
                hasMeasuredPoint=true;
                break;
            }
        }
    }
    check("GLOVE_UI_SINGLE_SNAPSHOT_HAS_ISOLATED_CURVE_POINT",hasMeasuredPoint);
    constexpr std::array<int, 13> slotCounts{26, 8, 18, 8, 8, 18, 8, 8, 18, 8, 8, 18, 8};
    bool sequential = canvas->options().spatialReadings;
    for (int pos = 0; pos < int(slotCounts.size()); ++pos) {
        const int r = byAnatomy[pos];
        arrays->setCurrentIndex(arrays->findData(r));
        sequential &= table->rowCount() == slotCounts[pos];
        for (int j = 0; j < slotCounts[pos] && j < table->rowCount(); ++j) {
            const auto &f = decoded.positions[r].raw[j];
            sequential &= table->item(j, 0)->text() == QStringLiteral("P%1").arg(j + 1) &&
                          table->item(j, 1)->text().toInt() == f.x && table->item(j, 2)->text().toInt() == f.y &&
                          table->item(j, 3)->text().toInt() == f.z;
        }
    }
    arrays->setCurrentIndex(arrays->findData(arrayIndex(Hand::Right, byAnatomy[0])));
    sequential &= table->item(25, 1)->text() == QStringLiteral("—");
    check("GLOVE_UI_DEFAULT_MAPS_ALL_162_POINTS_ON_BOUND_HAND", sequential);
    tareHand->click();
    bool zeroed = !tareHand->isEnabled() && state->text().contains(QCoreApplication::translate("TactileGloveWidget", "Whole-hand zero set"));
    int zeroPoints = 0;
    for (int r = 0; r < GloveRegions; ++r) {
        arrays->setCurrentIndex(arrays->findData(r));
        for (int p = 0; p < table->rowCount(); ++p) {
            for (int axis = 1; axis <= 3; ++axis) zeroed &= table->item(p,axis)->text() == "0";
            ++zeroPoints;
        }
    }
    check("GLOVE_UI_WHOLE_HAND_TARE_ZEROS_XYZ_ON_ALL_162_BOUND_POINTS", zeroed && zeroPoints == 162);
    w.playRecording(file.fileName());
    arrays->setCurrentIndex(arrays->findData(byAnatomy[0]));

    QTemporaryDir temp;
    const auto path = temp.filePath("offline-test-map.json");
    ok = writeFile(path, profileBytes) && w.loadInstallationMap(path) && canvas->options().spatialReadings &&
         table->item(0, 1)->text() == "28" && table->item(0, 2)->text() == "-4";
    canvas->pointSelected(1,25);
    check("GLOVE_UI_MAPPED_PICK_SELECTS_SAME_PHYSICAL_P26",table->currentRow()==25
        && table->item(25,1)->text()=="33");
    tare->click();
    check("GLOVE_UI_VERIFIED_MAP_AND_PER_REGION_TARE",
          ok && table->item(0, 1)->text() == "0" && table->item(0, 2)->text() == "0");
    arrays->setCurrentIndex(arrays->findData(byAnatomy[1]));
    check("GLOVE_UI_VERIFIED_MAP_LIMITS_SPATIAL_OUTPUT_TO_MAPPED_REGIONS",
          table->item(0, 1)->text() == QStringLiteral("—"));
    arrays->setCurrentIndex(arrays->findData(byAnatomy[0]));
    sources->setCurrentIndex(simulationIndex);
    const auto rec = temp.filePath("replay.tglv");
    ok = writeFile(rec, bytes + repeated) && canvas->options().spatialReadings;
    w.playRecording(rec);
    settle(45);
    check("GLOVE_UI_FILE_REPLAY_RECORDED_TIMING_AND_EOF",
          ok && table->item(25,0)->text() == "P26" && state->text().contains("1999") && table->item(25, 1)->text() == "4");

    hand->setCurrentIndex(2);
    const int rightThumb = arrayIndex(Hand::Right, byAnatomy[0]);
    arrays->setCurrentIndex(arrays->findData(rightThumb));
    auto *mode = w.findChild<QComboBox *>("gloveDisplayMode");
    const int originalMode = mode->currentIndex();
    {
        const QSignalBlocker block(mode);
        mode->setCurrentIndex(int(DisplayMode::NormalHeatmapShear));
    }
    canvas->frontView();
    auto contact = bytes;
    // The last thumb slot is P26 in the default map. All other normal readings stay at zero.
    qToLittleEndian(quint16(2500), contact.data() + 24 + 16 + 6 * 25 + 4);
    const auto contactRecording = temp.filePath("synthetic-thumb-contact.tglv");
    ok = writeFile(contactRecording, contact);
    w.playRecording(contactRecording);
    const auto heatmap = canvas->grab().toImage();
    bool contactVisible = false;
    for (int y = 0; y < heatmap.height() && !contactVisible; ++y) {
        for (int x = heatmap.width() / 2; x < heatmap.width(); ++x) {
            const auto color = heatmap.pixelColor(x, y);
            if (color.red() > color.green() + 45 && color.red() > color.blue() + 45) {
                contactVisible = true;
                break;
            }
        }
    }
    check("GLOVE_UI_DEFAULT_REPLAY_CONTACT_DRAWS_ON_RIGHT_HAND",
          ok && table->item(25, 3)->text() == "2500" && contactVisible &&
              w.grab().save(report + ".glove-sdk-contact.png"));

    noise->click();
    bool smallReadings = noiseThreshold->isEnabled() && table->item(25, 1)->text() == "0" &&
                         table->item(25, 2)->text() == "0" && table->item(25, 3)->text() == "2500";
    noise->click();
    check("GLOVE_UI_SDK_SMALL_READING_FILTER_PRESERVES_Z_AND_RESTORES_XY",
          smallReadings && table->item(25, 1)->text() == "4" && table->item(25, 2)->text() == "28" &&
              table->item(25, 3)->text() == "2500");

    tareHand->click();
    check("GLOVE_UI_WHOLE_HAND_ZERO_CLEARS_LOADED_HEATMAP_IMMEDIATELY",
          table->item(25, 3)->text() == "0" && heatmap != canvas->grab().toImage());

    auto *sensitivity = w.findChild<QDoubleSpinBox *>("gloveHeatmapSensitivity");
    auto *gainEditor = sensitivity ? sensitivity->findChild<QLineEdit *>() : nullptr;
    auto *legend = w.findChild<QWidget *>("gloveForceScale");
    auto light = contact;
    qToLittleEndian(quint16(125), light.data() + 24 + 16 + 6 * 25 + 4);
    const auto lightFile = temp.filePath("light-contact.tglv");
    bool typed = gainEditor && legend && writeFile(lightFile, light);
    bool restoredGain = false, isolatedMode = false, rangeValid = false;
    if (typed) {
        w.playRecording(lightFile);
        mode->setCurrentIndex(int(DisplayMode::NormalShear));
        const auto normalScene = canvas->grab().toImage(), normalLegend = legend->grab().toImage();
        mode->setCurrentIndex(int(DisplayMode::NormalHeatmapShear));
        const auto standard = canvas->grab().toImage(), standardLegend = legend->grab().toImage();
        auto *curves = w.findChild<QWidget *>("gloveForceCurves");
        const auto standardCurve = curves->grab().toImage();
        typed &= !sensitivity->parentWidget()->isHidden() && sensitivity->value() == 1.0;
        constexpr double gain = 2.35;
        gainEditor->selectAll();
        for (QChar ch : sensitivity->locale().toString(gain, 'f', 2)) {
            QKeyEvent key(QEvent::KeyPress, ch.isDigit() ? Qt::Key_0 + ch.digitValue() : Qt::Key_Period, Qt::NoModifier, QString(ch));
            QCoreApplication::sendEvent(gainEditor, &key);
        }
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(sensitivity, &enter);
        typed &= qFuzzyCompare(sensitivity->value(), gain) && qAbs(canvas->pressureScaleMaximum() - 2500. / gain) < .001 &&
            canvas->grab().toImage() != standard && legend->grab().toImage() != standardLegend &&
            table->item(25, 3)->text() == "125" && curves->grab().toImage() == standardCurve;
        TactileGloveWidget reopened;
        const auto *saved = reopened.findChild<QDoubleSpinBox *>("gloveHeatmapSensitivity");
        restoredGain = saved && qFuzzyCompare(saved->value(), gain);
        mode->setCurrentIndex(int(DisplayMode::NormalShear));
        isolatedMode = sensitivity->parentWidget()->isHidden() && canvas->pressureScaleMaximum() == 2500.f &&
            normalScene == canvas->grab().toImage() && normalLegend == legend->grab().toImage();
        mode->setCurrentIndex(int(DisplayMode::NormalHeatmapShear));
        restoredGain &= qAbs(canvas->pressureScaleMaximum() - 2500. / gain) < .001;
        sensitivity->stepUp();
        rangeValid = qFuzzyCompare(sensitivity->value(), 2.45);
        sensitivity->setValue(sensitivity->maximum());
        rangeValid &= canvas->pressureScaleMaximum() == 25.f;
        sensitivity->setValue(sensitivity->minimum());
        rangeValid &= canvas->pressureScaleMaximum() == 25000.f;
        sensitivity->setValue(1.);
        rangeValid &= canvas->grab().toImage() == standard && legend->grab().toImage() == standardLegend;
    }
    check("GLOVE_UI_TYPED_HEATMAP_SENSITIVITY_SYNCS_LEGEND_WITH_SAME_SDK_COUNTS_AND_CURVE", typed);
    check("GLOVE_UI_HEATMAP_SENSITIVITY_STEP_RANGE_AND_RETURN_TO_DEFAULT", rangeValid);
    check("GLOVE_UI_HEATMAP_SENSITIVITY_PERSISTS_ACROSS_REOPEN_AND_MODE_SWITCH", restoredGain && isolatedMode);

    auto spike = package(decoded.seq + 1, 20000);
    auto *thumbRecord = spike.data() + 24;
    qToLittleEndian(decoded.positions[byAnatomy[0]].seq + 1, thumbRecord + 4);
    qToLittleEndian(decoded.positions[byAnatomy[0]].receivedUs + 20000, thumbRecord + 8);
    qToLittleEndian(qint16(900), thumbRecord + 16 + 6 * 25);
    qToLittleEndian(quint16(2500), thumbRecord + 16 + 6 * 25 + 4);
    const auto spikeRecording = temp.filePath("synthetic-thumb-spike.tglv");
    ok = writeFile(spikeRecording, bytes + spike);
    jump->setValue(100);
    w.playRecording(spikeRecording);
    settle(55);
    const auto heldScene = canvas->grab().toImage();
    ok &= table->item(25, 1)->text() == "4" && table->item(25, 3)->text() == "0";
    jump->setValue(0);
    check("GLOVE_UI_SDK_JUMP_FILTER_APPLIES_TO_MODEL_AND_PHYSICAL_LAYOUT",
          ok && table->item(25, 1)->text() == "900" && table->item(25, 3)->text() == "2500" &&
              heldScene != canvas->grab().toImage());
    {
        auto together = bytes;
        for (int pos = 0; pos < GloveRegions; ++pos) {
            char *patch = together.data() + 24 + 172 * pos;
            qToLittleEndian(decoded.publishedUs, patch + 8);
            for (int p = 0; p < WireSlots; ++p)
                qToLittleEndian(quint16(1200 + 60*pos + p), patch + 16 + 6*p + 4);
        }
        auto staggered = together;
        qToLittleEndian(decoded.seq + 1, staggered.data() + 8);
        qToLittleEndian(decoded.publishedUs + 20000, staggered.data() + 12);
        for (int pos = 0; pos < GloveRegions; ++pos) {
            const int region = byAnatomy[pos];
            if (region % 2 == 0) continue;
            char *patch = staggered.data() + 24 + 172 * pos;
            qToLittleEndian(decoded.positions[region].seq + 1, patch + 4);
            qToLittleEndian(decoded.publishedUs + 20000, patch + 8);
        }
        const auto alignedFile = temp.filePath("aligned.tglv"), skewFile = temp.filePath("staggered.tglv");
        const auto historyFile = temp.filePath("aligned-then-staggered.tglv");
        const bool saved = writeFile(alignedFile, together) && writeFile(skewFile, staggered) &&
            writeFile(historyFile, together + staggered);
        auto *coverage = w.findChild<QPushButton *>("gloveFullFingerCoverage");
        const bool previous = coverage->isChecked();
        for (auto display : {DisplayMode::Xyz, DisplayMode::DotMatrix, DisplayMode::NormalHeatmapShear}) {
            mode->setCurrentIndex(int(display));
            coverage->setChecked(false);
            w.playRecording(alignedFile);
            const auto patches = canvas->grab().toImage();
            coverage->setChecked(true);
            const auto aligned = canvas->grab().toImage();
            w.playRecording(historyFile);
            settle(40);
            const auto paired = canvas->grab().toImage();
            w.playRecording(skewFile);
            const auto singleSided = canvas->grab().toImage();
            const auto label = display == DisplayMode::Xyz ? "XYZ" : display == DisplayMode::DotMatrix ? "DOT" : "HEAT";
            check(QStringLiteral("GLOVE_UI_%1_COVERAGE_STABLE_ACROSS_20MS_SKEW").arg(label),
                  saved && patches != aligned && paired == aligned && singleSided != patches && singleSided != aligned);
        }
        coverage->setChecked(previous);
    }
    {
        const QSignalBlocker block(mode);
        mode->setCurrentIndex(originalMode);
    }
    hand->setCurrentIndex(1);
    arrays->setCurrentIndex(arrays->findData(byAnatomy[0]));
    sources->setCurrentIndex(simulationIndex);
    QUdpSocket holder, sender;
    ok = holder.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress);
    const auto testPort = holder.localPort();
    port->setValue(testPort);
    sources->setCurrentIndex(sdkIndex);
    ok &= button->toolTip().contains(QString::number(testPort)) && port->isEnabled() &&
          button->isEnabled() && !disconnect->isEnabled();
    holder.close();
    button->click();
    ok &= !button->isEnabled() && disconnect->isEnabled() && button->toolTip().isEmpty();
    disconnect->click();
    w.setRenderingActive(false);
    w.setRenderingActive(true);
    ok &= port->isEnabled() && !disconnect->isEnabled();
    sources->setCurrentIndex(simulationIndex);
    hand->setCurrentIndex(0);
    sources->setCurrentIndex(sdkIndex);
    auto *panel = w.findChild<QWidget *>("gloveConnectionPanel");
    check("GLOVE_UI_UDP_SELECTION_AUTOLISTENS_WITHOUT_MODE_MAP_OR_STATUS_ROW",
          ok && hand->currentIndex() > 0 && !port->isEnabled() && !button->isEnabled() &&
          !disconnect->isHidden() && disconnect->isEnabled() && !w.findChild<QWidget *>("gloveLoadMap") &&
          !w.findChild<QWidget *>("gloveInputStatus") && !w.findChild<QWidget *>("gloveReadoutMode") &&
          !w.findChild<QWidget *>("gloveDataView") &&
          button->text() == QCoreApplication::translate("TactileGloveWidget", "Connect sensor") &&
          disconnect->text() == QCoreApplication::translate("TactileGloveWidget", "Disconnect sensor") &&
          panel->isAncestorOf(button) && panel->isAncestorOf(disconnect));
    QTranslator chinese;
    const bool translated = chinese.load(QStringLiteral(":/i18n/hand_zh_CN.qm")) &&
                            QCoreApplication::installTranslator(&chinese);
    w.show();
    settle(60);
    check("GLOVE_UI_CONNECTED_SDK_AND_BUTTONS_IN_CHINESE",
          translated && sources->count() == 2 && sources->currentText() == "SDK" &&
          sources->itemText(simulationIndex) == QStringLiteral("模拟") &&
          button->text() == QStringLiteral("连接传感器") && disconnect->text() == QStringLiteral("断开传感器") &&
          panel->rect().contains(button->geometry()) && panel->rect().contains(disconnect->geometry()) &&
          panel->grab().save(report + ".glove-udp-connection.png"));
    w.hide();
    QCoreApplication::removeTranslator(&chinese);
    auto loaded = sameTick;
    qToLittleEndian(quint16(20), loaded.data() + 44);
    check("GLOVE_UI_UDP_CONNECT_USES_PHYSICAL_LAYOUT", !port->isEnabled() && table->item(0,0)->text() == "P1");
    ok &= sender.writeDatagram(bytes, QHostAddress::LocalHost, testPort) == PacketBytes
        && sender.writeDatagram(loaded, QHostAddress::LocalHost, testPort) == PacketBytes;
    w.setRenderingActive(false);
    settle(40);
    w.setRenderingActive(true);
    ok &= table->item(0,0)->text() == "P1" &&
          table->item(25, 1)->text() == "4" && table->item(0, 1)->text() == "42";
    bool delta = tareHand->isEnabled();
    tareHand->click();
    auto released = laterTick;
    qToLittleEndian(qint16(39), released.data() + 40);
    qToLittleEndian(qint16(35), released.data() + 42);
    qToLittleEndian(quint16(12), released.data() + 44);
    delta &= sender.writeDatagram(released, QHostAddress::LocalHost, testPort) == PacketBytes;
    settle(55);
    check("GLOVE_UI_LIVE_WHOLE_HAND_TARE_SHOWS_SIGNED_PHYSICAL_XYZ_DELTAS",
          delta && table->item(0, 1)->text() == "-3" && table->item(0, 2)->text() == "2" &&
              table->item(0, 3)->text() == "-8" && table->item(25, 1)->text() == "0" && tareHand->isEnabled());
    sender.writeDatagram(bad, QHostAddress::LocalHost, testPort);
    settle(1050);
    check("GLOVE_UI_LOOPBACK_BIND_CONFLICT_RETRY_HIDDEN_RECEIVE_TIMEOUT",
          ok && !tare->isEnabled() && !tareHand->isEnabled() && table->item(25, 1)->text() == "0");
    disconnect->click();
    check("GLOVE_UI_LISTENER_RELEASES_PORT_AND_CLEARS_DATA",
          port->isEnabled() && table->item(25, 1)->text() == QStringLiteral("—") &&
              holder.bind(QHostAddress::LocalHost, testPort, QUdpSocket::DontShareAddress));

    checkShearReplay(w, temp.filePath("shear-direction.tglv"), bytes, check);
    checkLatestReadings(temp.filePath("latest-readings.tglv"), bytes, check);
    checkReadoutMarkers(check, report);
    for (const auto &key : displayPreferences.allKeys()) {
        if (!savedDisplayPreferences.contains(key))
            displayPreferences.remove(key);
    }
    for (auto it = savedDisplayPreferences.cbegin(); it != savedDisplayPreferences.cend(); ++it) {
        if (displayPreferences.value(it.key()) != it.value())
            displayPreferences.setValue(it.key(), it.value());
    }
}
