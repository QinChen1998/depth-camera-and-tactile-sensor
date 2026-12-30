#include "TactileGloveSdkTests.h"
#include "../sensors/TactileGloveDiagnostics.h"
#include "../sensors/TactileGloveSdk.h"
#include "../sensors/TactileGloveWidget.h"
#include "../sensors/TactileGloveCanvas.h"
#include "../sensors/shared/TactilePlot.h"
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <cmath>
#include <cstdio>
#include <QDir>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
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
template<class Predicate>
bool settleUntil(Predicate ready, int timeoutMs = 1200)
{
    QElapsedTimer timer;
    timer.start();
    while (!ready() && timer.elapsed() < timeoutMs) settle(8);
    return ready();
}

bool writeFile(const QString &name, const QByteArray &data)
{
    QFile f(name);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.flush();
}

// The SDK examples have no applied normal load. This deterministic sequence
// exercises pressure, shear, point selection and the recording drop target.
void checkPressReplay(const QByteArray &fixture, const QString &report,
                      const std::function<void(const QString &, bool)> &check)
{
    constexpr int count = 241, peakFrame = 150, peakPosition = 2, peakPoint = 8;
    constexpr int loads[FingerRegions]{1980, 420, 2400, 1360, 650, 1740, 880, 390, 930, 520, 180, 270, 110};
    QByteArray recording;
    recording.reserve(count * PacketBytes);
    for (int frame = 0; frame < count; ++frame) {
        QByteArray packet = fixture;
        const quint64 now = 1000000 + 10000 * frame;
        qToLittleEndian(quint32(frame + 1), packet.data() + 8);
        qToLittleEndian(now, packet.data() + 12);
        for (int pos = 0; pos < FingerRegions; ++pos) {
            auto *region = packet.data() + 24 + 172 * pos;
            qToLittleEndian(quint32(frame + 1), region + 4);
            qToLittleEndian(now, region + 8);
            const auto &layout = patchLayout(SdkToRegion[pos]);
            const int localPeak = pos == peakPosition ? peakPoint : layout.nativeCount / 2;
            const auto &center = layout.sites[localPeak].uv;
            const double phase = double(frame - peakFrame + (pos % 3 - 2) * 8) / 52;
            const double load = loads[pos] * std::exp(-phase * phase);
            for (int p = 0; p < WireSlots; ++p) {
                int pressure = 0;
                if (p < layout.nativeCount) {
                    const auto diff = layout.sites[p].uv - center;
                    pressure = qRound(load * std::exp(-5 * diff.lengthSquared()));
                }
                // Keep low-load sites alive without changing the known peak frame.
                const int ripple = p < layout.nativeCount ? frame % 3 : 0;
                qToLittleEndian(qint16(pressure * (pos % 2 ? -1 : 1) / 5 + ripple), region + 16 + 6 * p);
                qToLittleEndian(qint16(-pressure / 9), region + 18 + 6 * p);
                qToLittleEndian(quint16(pressure), region + 20 + 6 * p);
            }
        }
        recording.append(packet);
    }
    const auto path = report + ".glove-press.tglv";
    QTranslator chinese;
    const bool ready = writeFile(path, recording) && chinese.load(QStringLiteral(":/i18n/hand_zh_CN.qm")) &&
                       QCoreApplication::installTranslator(&chinese);
    check("GLOVE_SYNTHETIC_PRESS_RECORDING_AND_TRANSLATIONS", ready);
    if (!ready) return;
    TactileGloveWidget w(nullptr, true);
    w.resize(1160, 820);
    auto *binding = w.findChild<QComboBox *>("gloveStreamHand");
    auto *mode = w.findChild<QComboBox *>("gloveDisplayMode");
    auto *density = w.findChild<QComboBox *>("gloveDensity");
    auto *coverage = w.findChild<QPushButton *>("gloveFullFingerCoverage");
    auto *timeline = w.findChild<QSlider *>("gloveReplayTimeline");
    auto *arrays = w.findChild<QComboBox *>("gloveArraySelection");
    auto *table = w.findChild<QTableWidget *>("gloveArrayValues");
    auto *peak = w.findChild<QAbstractButton *>("glovePeak");
    auto *speed = w.findChild<QComboBox *>("gloveReplaySpeed");
    auto *pause = w.findChild<QPushButton *>("gloveReplayPause");
    auto *details = w.findChild<QScrollArea *>("gloveDetailsScroll");
    auto *timer = w.findChild<QTimer *>("gloveFrameTimer");
    auto *canvas = w.findChild<TactileGloveCanvas *>();
    if (binding && mode && density && coverage && timeline && arrays && table && peak && timer && canvas && speed && pause && details) {
        { const QSignalBlocker blocked(binding); binding->setCurrentIndex(1); }
        mode->setCurrentIndex(int(DisplayMode::NormalHeatmapShear));
        density->setCurrentIndex(1);
        coverage->setChecked(true);
        w.findChild<QPushButton *>("gloveHideReadings")->setChecked(false);
        w.findChild<QPushButton *>("gloveShearResultant")->setChecked(true);
        w.show();
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath())});
        QDragEnterEvent drag({10, 10}, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QDropEvent drop({10, 10}, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&w, &drag);
        QCoreApplication::sendEvent(&w, &drop);
        check("GLOVE_UI_DRAG_AND_DROP_RECORDING_IN_OFFLINE_MODE",
              drag.isAccepted() && drop.isAccepted() && timeline->maximum() == count - 1);
        w.setRenderingActive(true);
        timeline->setValue(peakFrame);
        arrays->setCurrentIndex(arrays->findData(SdkToRegion[peakPosition]));
        table->setCurrentCell(peakPoint, 0);
        settle(100);
        auto *chart = w.findChild<QWidget *>("gloveForceCurves");
        auto *window = w.findChild<QComboBox *>("gloveChartWindow");
        bool zoom = chart && window && window->currentData().toInt() == 10;
        if (zoom) {
            const auto full = chart->grab().toImage();
            window->setCurrentIndex(window->findData(2));
            zoom = chart->grab().toImage() != full && timeline->value() == peakFrame;
        }
        check("GLOVE_UI_CHART_WINDOW_ZOOMS_PAUSED_SAMPLE_WITHOUT_SEEK", zoom);
        check("GLOVE_UI_REPLAY_PRESS_HEATMAP_WITH_NATIVE_COUNTS",
              timer->interval() == 16 && timeline->value() == peakFrame && peak->text().contains("2400") &&
              canvas->options().measuredCounts && canvas->options().fullFingerCoverage &&
              canvas->options().mode == DisplayMode::NormalHeatmapShear &&
              table->rowCount() > peakPoint && table->item(peakPoint, 3)->text() == "2400" &&
              w.grab().save(report + ".glove-press.png"));
        arrays->setCurrentIndex(0);
        peak->click();
        settle(550);
        check("GLOVE_UI_REPLAY_PEAK_LOCATES_INDEX_TIP_PHYSICAL_P9",
              arrays->currentData().toInt() == SdkToRegion[peakPosition] && table->currentRow() == peakPoint &&
              table->item(peakPoint, 0)->text() == "P9" && w.grab().save(report + ".glove-peak.png"));
        w.resize(760, 900);
        settle(75);
        check("GLOVE_UI_REPLAY_NARROW_VIEW_PRESERVES_TIMELINE_AND_PEAK",
              w.width() == 760 && timeline->isVisible() && peak->isVisible() && canvas->width() > 160 &&
              w.rect().contains(QRect(timeline->mapTo(&w, QPoint()), timeline->size())) &&
              details->horizontalScrollBar()->maximum() == 0 && w.grab().save(report + ".glove-narrow.png"));
        bool playback = speed->currentData().toInt() == 4;
        speed->setCurrentIndex(speed->findData(1));
        playback &= timeline->value() == peakFrame;
        pause->click();
        playback &= settleUntil([&] { return timeline->value() > peakFrame; });
        const int before = timeline->value();
        speed->setCurrentIndex(speed->findData(16));
        playback &= timeline->value() >= before && settleUntil([&] { return timeline->value() == count - 1; });
        timeline->setValue(peakFrame);
        check("GLOVE_UI_RATE_CHANGES_RESUME_TO_EOF_WITH_UNCHANGED_REPLAY_VALUES",
              playback && table->item(peakPoint, 3)->text() == "2400");
        binding->setCurrentIndex(2);
        const bool otherHand = timeline->value() == peakFrame && arrays->currentData().toInt() >= RegionsPerHand;
        binding->setCurrentIndex(1);
        check("GLOVE_UI_REBIND_RAW_RECORDING_KEEPS_PAUSED_FRAME",
              otherHand && timeline->value() == peakFrame && arrays->currentData().toInt() == SdkToRegion[peakPosition] &&
              table->item(peakPoint, 3)->text() == "2400");
        w.setRenderingActive(false);
        w.hide();
    } else {
        check("GLOVE_UI_REPLAY_PRESS_CONTROLS_PRESENT", false);
    }
    QCoreApplication::removeTranslator(&chinese);
}

// Synthetic five-channel packets. Only the palm stations carry a load. The
// same file can be opened from the offline launcher for an interactive check.
void checkPalmPreview(const QByteArray &fixture, const QString &report,
                      const std::function<void(const QString &, bool)> &check)
{
    CxgFrame frame{};
    if (!decodeSdkFrame(fixture, frame)) { check("GLOVE_PALM_FIXTURE", false); return; }
    QByteArray recording;
    for (int n = 0; n <= 250; ++n) {
        ++frame.frame_seq;
        frame.published_us += 20000;
        for (int pos = 0; pos < RegionsPerHand; ++pos) {
            auto &r = frame.regions[pos];
            r.status = CXG_VALID;
            r.point_count = WireSlots;
            ++r.sample_seq;
            const auto &layout = patchLayout(SdkToRegion[pos]);
            const bool a3 = pos == ThumbPalm;
            const auto pulse = [n](int centre, double width) {
                const double d = (n - centre) / width;
                return std::max(0., 1. - d * d);
            };
            const double load = pulse(a3 ? 40 : 105, 32.) + pulse(190, 52.);
            for (int i = 0; i < WireSlots; ++i) {
                r.points[i] = {};
                if (pos < FingerRegions) {
                    // A small changing X value keeps idle fingers clear of stuck-slot warnings.
                    r.points[i].x = qint16(n % 3);
                    continue;
                }
                // Padding is deliberately larger than every real pressure.
                if (i >= PalmPoints) { r.points[i].z = 65535; continue; }
                const auto p = layout.sites[i].uv - QVector2D(.5f, a3 ? .62f : .44f);
                const auto z = qRound((a3 ? 2480 : 2150) * load * std::exp(-2 * p.lengthSquared()));
                r.points[i] = {qint16(z / (a3 ? -6 : 7)), qint16(z / 9), quint16(z)};
            }
        }
        recording.append(encodeSdkFrame(frame));
    }
    const auto path = report + ".glove-palms.tglv";
    const bool ready = recording.size() == 251 * PacketBytes && writeFile(path, recording);
    check("GLOVE_PALM_FIVE_CHANNEL_PREVIEW_RECORDING", ready);
    if (!ready) return;
    GloveStream stream;
    bool valid = stream.accept(recording.mid(190 * PacketBytes, PacketBytes), 0) && stream.tareHand(0);
    for (int r : {ThumbPalm, LittlePalm}) {
        const auto &state = stream.regions[r];
        valid &= state.zero && (*state.zero)[0].z > 0 && state.history.empty();
    }
    check("GLOVE_PALM_TARE_INCLUDES_FRESH_RAW_SLOTS", valid);
    auto held = frame;
    ++frame.frame_seq;
    frame.published_us += 20000;
    ++frame.regions[LittlePalm].sample_seq;
    frame.regions[LittlePalm].points[0].z = 777;
    GloveStream gap;
    valid = gap.accept(held, 0) && gap.accept(frame, 20000) && gap.regions[ThumbPalm].reused == 1;
    gap.expire(PositionTimeoutUs + 1);
    check("GLOVE_PALM_HELD_A3_EXPIRES_INDEPENDENTLY_OF_E3", valid && !gap.fresh(ThumbPalm, PositionTimeoutUs + 1)
          && gap.fresh(LittlePalm, PositionTimeoutUs + 1) && gap.regions[LittlePalm].last.raw[0].z == 777);

    QTranslator chinese;
    if (chinese.load(QStringLiteral(":/i18n/hand_zh_CN.qm"))) QCoreApplication::installTranslator(&chinese);
    TactileGloveWidget widget(nullptr, true);
    widget.resize(1210, 860);
    widget.findChild<QComboBox *>("gloveStreamHand")->setCurrentIndex(1);
    widget.playRecording(path);
    widget.setRenderingActive(true);
    auto *timeline = widget.findChild<QSlider *>("gloveReplayTimeline");
    auto *arrays = widget.findChild<QComboBox *>("gloveArraySelection");
    auto *density = widget.findChild<QComboBox *>("gloveDensity");
    auto *mode = widget.findChild<QComboBox *>("gloveDisplayMode");
    auto *table = widget.findChild<QTableWidget *>("gloveArrayValues");
    auto *canvas = widget.findChild<TactileGloveCanvas *>();
    widget.findChild<QPushButton *>("gloveHideReadings")->setChecked(false);
    widget.findChild<QPushButton *>("gloveNoiseEnabled")->setChecked(false);
    widget.findChild<QSpinBox *>("gloveJumpThreshold")->setValue(0);
    widget.findChild<QDoubleSpinBox *>("gloveHeatmapSensitivity")->setValue(1.);
    mode->setCurrentIndex(int(DisplayMode::NormalHeatmapShear));
    canvas->frontView();
    widget.show();
    for (int r : {ThumbPalm, LittlePalm}) {
        timeline->setValue(r == ThumbPalm ? 40 : 105);
        density->setCurrentIndex(0);
        arrays->setCurrentIndex(arrays->findData(r));
        const auto *a = canvas->visibleValues(r);
        const auto *b = canvas->visibleValues(r == ThumbPalm ? LittlePalm : ThumbPalm);
        const auto &layout = patchLayout(r);
        const auto station = r == ThumbPalm ? QStringLiteral("A3") : QStringLiteral("E3");
        valid = a && b && (*a)[0].z > 0 && (*b)[0].z == 0 && arrays->currentText().contains(station)
            && table->rowCount() == 21 && table->item(20, 0)->text() == "P21"
            && table->item(20, 3)->text().toInt() == (*a)[20].z && (*a)[21].z == 0;
        density->setCurrentIndex(1);
        valid &= table->rowCount() == layout.sites.size() && table->rowCount() == 65;
        if (valid) {
            for (int k = PalmPoints; k < table->rowCount(); ++k) {
                const auto value = layout.sites[k].source.apply(*a);
                valid &= table->item(k, 0)->text() == layout.label(k)
                    && table->item(k, 1)->text() == QString::number(value.x, 'f', 0)
                    && table->item(k, 2)->text() == QString::number(value.y, 'f', 0)
                    && table->item(k, 3)->text() == QString::number(value.z, 'f', 0);
            }
        }
        check("GLOVE_" + station + "_ISOLATED_PALM_AND_INTERPOLATED_XYZ", valid);
    }
    timeline->setValue(190);
    settle(80);
    auto *a3 = widget.findChild<QAbstractButton *>("gloveRegion13");
    auto *e3 = widget.findChild<QAbstractButton *>("gloveRegion14");
    valid = a3 && e3 && a3->isEnabled() && e3->isEnabled() && a3->accessibleName().contains("A3")
        && e3->accessibleName().contains("E3") && widget.grab().save(report + ".glove-palms.png");
    if (valid) {
        a3->click();
        settle(560);
        valid &= arrays->currentData().toInt() == ThumbPalm && canvas->grab().save(report + ".glove-palm-focus.png");
        mode->setCurrentIndex(int(DisplayMode::DotMatrix));
        density->setCurrentIndex(0);
        valid &= canvas->grab().save(report + ".glove-palms-native.png");
        density->setCurrentIndex(1);
        valid &= canvas->grab().save(report + ".glove-palms-standard.png");
        mode->setCurrentIndex(int(DisplayMode::NormalHeatmapShear));
        e3->click();
        valid &= arrays->currentData().toInt() == LittlePalm;
        widget.findChild<QPushButton *>("gloveTareHand")->click();
        valid &= table->item(0, 3)->text() == "0" && table->item(PalmPoints, 3)->text() == "0";
    }
    check("GLOVE_PALM_OVERVIEW_FOCUS_AND_TARED_INTERPOLATION", valid);
    widget.hide();
    QCoreApplication::removeTranslator(&chinese);
}

void checkHeldPaints(const std::function<void(const QString &, bool)> &check)
{
    struct PaintCounter final : QObject {
        int paints = 0;
        bool eventFilter(QObject *, QEvent *event) override {
            if (event->type() == QEvent::Paint) ++paints;
            return false;
        }
    } counter;
    TactileGloveCanvas canvas;
    canvas.resize(420, 420);
    canvas.installEventFilter(&counter);
    TactileGloveCanvas::Options options;
    options.measuredCounts = options.fullFingerCoverage = true;
    options.mode = DisplayMode::NormalHeatmapShear;
    canvas.setOptions(options);
    Readings raw{}, zero{};
    std::array<quint64, ArrayCount> times{};
    times[0] = 100000;
    times[1] = 150000;
    raw[1][3].z = 1400;
    AlignedGapReadings pairs{};
    pairs[0].emplace();
    const auto display = [&] { canvas.setReadings(raw, zero, 0, &times, &pairs); };
    display();
    canvas.show();
    settle(100);
    const auto before = counter.paints;
    for (int i = 0; i < 32; ++i) display();
    settle(45);
    const bool held = before > 0 && counter.paints == before;
    raw[1][3].z += 30;
    display();
    bool changed = settleUntil([&] { return counter.paints > before; });
    int paints = counter.paints;
    (*pairs[0])[1][2].z = 700;
    display();
    changed &= settleUntil([&] { return counter.paints > paints; });
    paints = counter.paints;
    times[1] = 0;
    display();
    check("GLOVE_UI_HELD_PACKETS_SKIP_PAINT_SAME_TICK_PAIR_AND_STALENESS_REDRAW",
          held && changed && settleUntil([&] { return counter.paints > paints; }) && !canvas.visibleValues(1));
}

void checkLatestReadings(const QString &path, const QByteArray &fixture,
                         const std::function<void(const QString &, bool)> &check)
{
    quint32 frame = 0;
    const auto packet = [&](quint32 seq, quint64 reply, quint64 published, int load, char status = 2) {
        auto data = fixture;
        qToLittleEndian(++frame, data.data() + 8);
        qToLittleEndian(published, data.data() + 12);
        for (int pos = 0; pos < FingerRegions; ++pos) {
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
    check("GLOVE_LATEST_VALUES_HOLD_INDEPENDENTLY_WITH_ORIGINAL_PUBLICATION_AND_SEQUENCE",
          ok && thumb.history.size() == 3 && thumb.history.back().bridgeFromPrevious &&
          tactile::sameForce(map.mapSample(thumb.history, 2, 0)[0], {600,-300,1200}) &&
          thumb.last.seq == 14 && thumb.skipped == 2 && thumb.reused == 1 && !stream.gaps &&
          base.history.size() == 2 && base.last.seq == 12 && base.reused == 2 && base.last.raw[0].z == 0 &&
          stream.ageUs(SdkToRegion[0], 40000) == 10000 && stream.ageUs(SdkToRegion[1], 40000) == 10000 &&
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
            for (int pos = 0; pos < FingerRegions; ++pos) {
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

void checkFiveChannelGlove(const std::function<void(const QString &, bool)> &check, const QByteArray &fixture,
                           const QString &report)
{
    CxgFrame frame{};
    if (!decodeSdkFrame(fixture,frame)) { check("GLOVE_FIVE_DECODE_FIXTURE",false); return; }
    frame.regions[CXG_PALM_THUMB].status = CXG_NO_REPLY;
    frame.regions[CXG_PALM_LITTLE].status = CXG_NO_REPLY;
    auto mapping = InstallationMap::sequentialDefault(true);
    GloveStream stream;
    stream.health.configure(mapping);
    const auto packet = encodeSdkFrame(frame);
    check("GLOVE_FIVE_13_FRESH_FINGERS_TARE_WITH_BOTH_OPTIONAL_PALMS_ABSENT",
          packet.size()==PacketBytes && packet[4]==2 && stream.accept(packet,0) && stream.health.valid &&
          !stream.health.lostChannels && stream.tareHand(0) && stream.regions[ThumbPalm].last.status==CXG_NO_REPLY &&
          stream.regions[LittlePalm].last.status==CXG_NO_REPLY && stream.regions[SdkToRegion[4]].last.seq==frame.regions[4].sample_seq);

    GloveDiagnostic trace;
    trace.offline=true;
    trace.hand=2;
    trace.mapping=mapping;
    trace.elapsedMs=40;
    trace.append(frame,0);
    CxgUsbDiagnostics d{};
    d.size=sizeof(d);
    d.devices.size=sizeof(CxgDevices);
    d.scans=1;
    d.active_mask=d.devices.present_mask=31;
    d.captured_us=frame.published_us;
    for (int i=0; i<5; ++i) {
        d.ports[i].opens=d.ports[i].attempts=1;
        std::snprintf(d.ports[i].port,32,"COM%d",30+i);
        std::snprintf(d.devices.ports[i],32,"COM%d",30+i);
    }
    trace.snapshot(d,0);
    for (int i=0;i<FingerRegions;++i) ++frame.regions[i].sample_seq;
    ++frame.frame_seq;
    frame.published_us+=20000;
    auto &a3=frame.regions[13];
    a3.status=CXG_VALID; a3.point_count=26; a3.sample_seq=1;
    a3.points[0]={-42,37,50000};
    a3.points[25]={13,14,15};
    const auto recovered=encodeSdkFrame(frame);
    trace.append(frame,20000);
    check("GLOVE_FIVE_A3_RECOVERY_E3_OPTIONAL_26_RAW_SLOTS_KEEP_ZERO",
          stream.accept(recovered,20000) && stream.handTared() && stream.regions[ThumbPalm].last.raw[0].z==50000 &&
          stream.regions[ThumbPalm].last.raw[25].x==13 && !stream.health.lostChannels);
    QTemporaryDir temp;
    GloveRecordingWriter writer;
    GloveRecordingReader reader;
    RecordingContext context;
    context.mapping=mapping; context.rightHand=true; context.source="usb";
    // Reproduce a v2 session recorded before palm visualization was supported.
    context.mapping.regions[ThumbPalm] = {};
    context.mapping.regions[LittlePalm] = {};
    InstallationMap manual;
    check("GLOVE_CUSTOM_FINGER_ONLY_MAP_NEVER_INVENTS_PALMS",
          manual.load(context.mapping.profile(true), true) && manual.mapped(0) &&
          !manual.mapped(ThumbPalm) && !manual.mapped(LittlePalm));
    QString error;
    bool ok=temp.isValid() && writer.start(temp.path(),context,error) &&
        writer.append(packet,frame.frame_seq-1,frame.published_us-20000,error) &&
        writer.append(recovered,frame.frame_seq,frame.published_us,error) &&
        !writer.append(fixture,frame.frame_seq+1,frame.published_us+20000,error);
    error.clear();
    const auto name=writer.finish(error);
    CxgFrame back{};
    check("GLOVE_RECORDING_V2_PALMS_ROUND_TRIP_AND_REJECT_MIXED_WIRING",
          ok && reader.open(name,error) && reader.context() && reader.context()->rightHand && reader.frames()==2 &&
          reader.context()->mapping.mapped(ThumbPalm) && reader.context()->mapping.mapped(LittlePalm) &&
          reader.readNative(0,back) && back.regions[13].status==CXG_NO_REPLY &&
          reader.readNative(1,back) && back.regions[13].points[0].x==-42 && back.regions[14].status==CXG_NO_REPLY);
    reader.close();
    const auto csv = temp.filePath("palms.csv");
    QFile exported(csv);
    ok = exportGloveRecording(name, csv, false, error) && exported.open(QIODevice::ReadOnly);
    const auto rows = ok ? exported.readAll() : QByteArray();
    check("GLOVE_FIVE_CSV_204_PHYSICAL_ROWS_PER_FRAME_EXCLUDES_PALM_PADDING",
          ok && rows.count('\n') == 1 + 2 * 204 && rows.count(",13,P21,S21,") == 2 && rows.count(",14,P21,S21,") == 2
          && !rows.contains(",13,P22,") && !rows.contains(",14,P22,") && !rows.contains(",I1,"));
    QElapsedTimer clock;
    clock.start();
    GloveReader worker(clock,nullptr,name);
    auto tap=std::make_shared<GloveDiagnostic>();
    tap->offline=true;
    worker.beginTrace(tap);
    worker.start();
    const bool ended=worker.wait(3000);
    auto captured=worker.endTrace();
    const auto live=worker.takePending();
    check("GLOVE_DIAGNOSTIC_PASSIVE_TAP_PRESERVES_EVERY_READER_SAMPLE",
          ended && captured && captured->frames.size()==2 && live.size()==2 &&
          live.back().frame.regions[13].points[0].x==-42 && captured->frames.back().frame.frame_seq==live.back().frame.frame_seq);
    ++frame.frame_seq; frame.published_us+=20000;
    for (int i=0;i<FingerRegions;++i) ++frame.regions[i].sample_seq;
    trace.append(frame,40000);
    d.captured_us=frame.published_us;
    for (int i=0;i<FingerRegions;++i) d.slaves[i].valid=2;
    d.slaves[13].valid=1; d.slaves[14].no_reply=1;
    d.slaves[4].crc=1; d.slaves[4].bad_bytes=3; d.slaves[4].last_bad[0]=3;
    trace.snapshot(d,40000);
    QString summary;
    const auto files=trace.files(summary);
    const auto doc=QJsonDocument::fromJson(files["report.json"]).object();
    const auto positions=doc["positions"].toArray();
    const auto stats=doc["usb_history"].toArray().last().toObject()["slaves"].toArray();
    check("GLOVE_DIAGNOSTIC_USB_FIVE_LABELS_ERROR_EVIDENCE_RAW_CLOCKS",
          positions.size()==15 && positions[4].toObject()["station"]=="B3" && positions[7].toObject()["station"]=="C3" &&
          positions[10].toObject()["station"]=="D3" && positions[13].toObject()["optional"].toBool() &&
          positions[14].toObject()["station"]=="E3" && doc["fresh_fingers_at_last_frame"].toInt()==13 &&
          doc["fresh_palms_at_last_frame"].toInt()==1 && doc["publication_hz"].toDouble()==50 &&
          stats.size()==15 && stats[4].toObject()["bad_crc"].toInt()==1 &&
          stats[4].toObject()["last_bad_hex"]=="030000" && doc["serial_inventory_skipped"].toBool() &&
          !doc.contains("wch_at_export") && !doc.contains("wch_drivers") && files["timeline.csv"].count('\n')==46 &&
          files["raw_xyz.csv"].count('\n')==41 && files["raw_xyz.csv"].contains("A3,13,1,-42,37,50000,") &&
          files["capture.tglv"]==packet+recovered+encodeSdkFrame(frame));
    check("GLOVE_DIAGNOSTIC_CRC_BETWEEN_GOOD_FRAMES_FLAGS_B3_ONLY",
          doc["finger_alerts"].toArray()==QJsonArray{QStringLiteral("B3")} &&
          positions[4].toObject()["transaction_error_in_window"].toBool() && summary.contains("B3") &&
          !summary.contains("E3") && files["report.txt"].contains("期间有异常，末帧有效"));
    GloveDiagnostic window;
    window.offline=true;
    for (int n=0;n<=28;++n) {
        if (n==28) ++d.slaves[7].no_reply;
        window.snapshot(d,n*20000);
    }
    const auto tail=QJsonDocument::fromJson(window.files(summary)["report.json"]).object();
    check("GLOVE_DIAGNOSTIC_SAVE_HAS_FINAL_COUNTERS_EXCLUDES_EARLIER_CRC_AND_MISSING_PALMS",
          window.snapshots.size()==3 && window.snapshots[1].at==500000 && window.snapshots[2].at==560000 &&
          tail["finger_alerts"].toArray()==QJsonArray{QStringLiteral("C3")});
    check("GLOVE_DIAGNOSTIC_PAIRED_RECORDING_PRESERVES_RIGHT_HAND",
          writeFile(temp.filePath("session.json"),files["session.json"]) &&
          writeFile(temp.filePath("capture.tglv"),files["capture.tglv"]) &&
          reader.open(temp.filePath("capture.tglv"),error) && reader.context() && reader.context()->rightHand &&
          reader.frames()==3 && reader.readNative(2,back) && back.regions[13].points[0].z==50000);
    reader.close();
    const auto zip=report+".glove-diagnostic-fixture.zip";
    check("GLOVE_DIAGNOSTIC_ARCHIVE_AND_WRITE_FAILURE",
          trace.write(zip,summary).isEmpty() && QFileInfo(zip).size()>3*PacketBytes &&
          !trace.write(temp.filePath("missing/invalid.zip"),summary).isEmpty());
    const auto v2file=report+".glove-five.tglv";
    check("GLOVE_V2_BARE_REPLAY_DIAGNOSTIC_PAYLOAD",
          writeFile(v2file,files["capture.tglv"]) && reader.open(v2file,error) && reader.frames()==3 && reader.readNative(2,back));
    frame.regions[4].status=CXG_PORT_LOST;
    ++frame.frame_seq; frame.published_us+=20000;
    check("GLOVE_FIVE_B3_LOST_MARKS_B_NOT_LEGACY_D",
          stream.accept(frame,60000) && stream.health.lostChannels==2 && stream.fresh(SdkToRegion[7],60000));
    GloveDiagnostic recoveredAlert;
    recoveredAlert.offline=true;
    recoveredAlert.append(frame,0);
    frame.regions[4].status=CXG_VALID;
    ++frame.frame_seq; frame.published_us+=20000;
    recoveredAlert.append(frame,20000);
    const auto brief=recoveredAlert.files(summary);
    const auto briefDoc=QJsonDocument::fromJson(brief["report.json"]).object();
    check("GLOVE_DIAGNOSTIC_PORT_LOSS_RECOVERY_REPORTED_WITHOUT_STATS",
          briefDoc["finger_alerts"].toArray()==QJsonArray{QStringLiteral("B3")} &&
          briefDoc["fresh_fingers_at_last_frame"].toInt()==13 && summary.contains("B3") &&
          brief["report.txt"].contains("0/0/1") && brief["report.txt"].contains("期间有异常，末帧有效"));
    CxgFrame v1{};
    const bool oldDecoded = decodeSdkFrame(fixture,v1);
    v1.published_us = frame.published_us + 20000;
    v1.frame_seq = frame.frame_seq + 1;
    check("GLOVE_UDP_WIRING_SWITCH_RESETS_TARE_HEALTH_AND_PALMS",
          oldDecoded && stream.accept(v1,80000) && stream.restarts==1 && !stream.handTared() &&
          stream.regions[ThumbPalm].last.status==CXG_RESERVED && !stream.health.lostChannels);
    GloveDiagnostic old;
    old.legacy=true; old.offline=true;
    if (decodeSdkFrame(fixture,back)) old.append(back,0);
    const auto legacy=QJsonDocument::fromJson(old.files(summary)["report.json"]).object()["positions"].toArray();
    check("GLOVE_DIAGNOSTIC_LEGACY_SEVEN_LABELS",
          legacy.size()==13 && legacy[4].toObject()["station"]=="D2" && legacy[7].toObject()["station"]=="D1" &&
          legacy[10].toObject()["station"]=="F1" && legacy[12].toObject()["station"]=="G2");
}
} // namespace

// Use the SDK's timed file reader on the same signal, recording and diagnostic path as USB.
// A deliberately long input leaves the owner alive after the automatic eight-second stop.
struct GloveDiagnosticTestAccess {
    static bool concurrent(const QString &report, const QByteArray &fixture) {
        if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") != "1") return false;
        CxgFrame frame{};
        QTemporaryDir temp;
        if (!temp.isValid() || !decodeSdkFrame(fixture,frame)) return false;
        const auto input=temp.filePath("five.tglv");
        QByteArray bytes;
        frame.regions[13].status=frame.regions[14].status=CXG_NO_REPLY;
        for (int n=0; n<750; ++n) {
            ++frame.frame_seq;
            frame.published_us+=20000;
            for (int i=0; i<FingerRegions; ++i) {
                auto &region=frame.regions[i];
                region.status = (i==4 && n>=75 && n<100) ? CXG_BAD_REPLY : CXG_VALID;
                if (region.status==CXG_VALID) {
                    ++region.sample_seq;
                    region.points[0].z=quint16(n+i);
                }
            }
            bytes += encodeSdkFrame(frame);
        }
        if (!writeFile(input,bytes)) return false;
        TactileGloveWidget w;
        w.m_device->setCurrentIndex(w.m_device->findData(int(TactileGloveWidget::Source::Sdk)));
        w.m_inputError.clear();
        w.m_usbRequested=true;
        auto *reader=new GloveReader(w.m_clock,&w,input);
        w.attachCaptureReader(reader);
        if (!settleUntil([&]{return w.m_stream.packets>=2;},3000) || !w.m_stream.canTareHand(w.streamNow()))
            return false;
        const auto path=report+".glove-diagnostic-stream.zip";
        if (!w.startRecording(temp.path()) || !w.startDiagnostics(path) ||
            w.m_tracedReader!=reader || w.m_probe || w.m_wiring->isEnabled() || w.m_usbRate->isEnabled())
            return false;
        if (!settleUntil([&]{return w.m_diagnosticSaved;},12500) || w.m_reader!=reader ||
            !w.m_writer.active() || w.m_writer.frames()<385 || w.m_stream.gaps || w.m_tracedReader ||
            !w.m_diagnosticFolder->isVisibleTo(w.m_diagnosticFolder->parentWidget()) ||
            !w.startDiagnostics(report+".glove-diagnostic-short.zip"))
            return false;
        const auto before=w.m_writer.frames();
        if (!settleUntil([&]{return w.m_writer.frames()>before+3;})) return false;
        w.m_diagnose->click();
        if (!settleUntil([&]{return w.m_diagnosticSaved;},3000) || !w.m_writer.active() || w.m_probe)
            return false;
        w.stopInput();
        w.publish();
        if (!settleUntil([&]{return w.m_reader==nullptr;}) || !w.m_diagnose->isEnabled() ||
            !w.m_wiring->isEnabled() || !w.m_usbRate->isEnabled()) return false;
        GloveRecordingReader recorded;
        QString error;
        return QFileInfo(path).size()>1000000 && recorded.open(w.m_recordingPath,error) &&
               recorded.context() && !recorded.context()->missingPublishedFrames &&
               recorded.frames()>before && recorded.readNative(0,frame) && frame.regions[13].status==CXG_NO_REPLY;
    }
};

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
    checkGloveRecordings(check, bytes);
    checkFiveChannelGlove(check,bytes,report);
    if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")=="1")
        check("GLOVE_DIAGNOSTIC_8S_ACTIVE_READER_AND_EARLY_STOP_KEEP_CONTIGUOUS_RECORDING",
              GloveDiagnosticTestAccess::concurrent(report,bytes));
    checkShearWindow(check);
    const std::array<int, 13> byAnatomy{1, 0, 4, 3, 2, 7, 6, 5, 10, 9, 8, 12, 11};
    bool same = decoded.seq == 1998 && decoded.publishedUs == 283283894316ULL;
    for (int i = 0; i < 13; ++i) {
        const auto p = records[i].toObject();
        const auto &actual = decoded.positions[byAnatomy[i]];
        const auto xyz = p["points"].toArray();
        same &= actual.status == p["status"].toInt() && actual.seq == p["sample_seq"].toInteger() &&
                qFromLittleEndian<quint64>(bytes.constData()+32+172*i) == quint64(p["received_us"].toInteger()) && actual.count == 26 && xyz.size() == 26;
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
    auto noTime = bytes;
    qToLittleEndian(quint64(0), noTime.data() + 12);
    check("GLOVE_SDK_REJECT_LENGTH_HEADER_RESERVED_COUNT_TIME",
          !decodeGloveFrame(bytes.chopped(1), decoded) && !decodeGloveFrame(header, decoded) &&
              !decodeGloveFrame(bad, decoded) && !decodeGloveFrame(count, decoded) &&
              !decodeGloveFrame(noTime, decoded));
    CxgFrame native{};
    const bool sdk2 = gloveSdkError().isEmpty() && decodeSdkFrame(future, native);
    const auto canonical = encodeSdkFrame(native);
    check("GLOVE_ABI_2_IGNORES_COMPATIBILITY_TIME_AND_ROUND_TRIPS_338_SLOTS",
          sdk2 && native.size == 2640 && canonical.size() == PacketBytes &&
          qFromLittleEndian<quint64>(canonical.constData()+32) == decoded.publishedUs &&
          decodeGloveFrame(canonical, decoded) && encodeSdkFrame(native) == canonical);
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
    bool ok = live.accept(bytes, 100) && live.spanUs(100) == 0 && live.tare(1, 100);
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
    qToLittleEndian(decoded.publishedUs + 16000, laterTick.data() + 32);
    coarse &= coarseClock.accept(laterTick, 20000) && coarsePosition.intervalPercentile(.99) == 16000;
    coarse &= !coarseClock.accept(package(decoded.seq + 3, 15000), 30000) && coarseClock.unordered == 1;
    auto earlierReply = package(decoded.seq + 3, 20000);
    qToLittleEndian(decoded.positions[1].seq + 3, earlierReply.data() + 28);
    qToLittleEndian(decoded.publishedUs + 15000, earlierReply.data() + 32);
    check("GLOVE_SDK_SAME_TICK_ADVANCES_REJECT_BACKWARD_PUBLICATION_IGNORE_LEGACY_TIME",
          coarse && coarseClock.accept(earlierReply, 40000) && coarseClock.gaps == 0
              && coarsePosition.history.size() == 4 && !coarsePosition.orderingError &&
              coarsePosition.lastUpdateUs == decoded.publishedUs + 20000);

    auto advanced = package(2001, 20000);
    qToLittleEndian(decoded.positions[1].seq + 3, advanced.data() + 28);
    qToLittleEndian(decoded.publishedUs + 18000, advanced.data() + 32);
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
        for (int r = 0; r < FingerRegions; ++r) {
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
        qToLittleEndian(decoded.publishedUs + 40000, recovered.data() + 32);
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
        qToLittleEndian(decoded.publishedUs + 10000 * i, b.data() + 32);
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
    auto *both = w.findChild<QAbstractButton *>("gloveHand2");
    check("GLOVE_UI_AUTO_SHOWS_BOUND_HAND_BEFORE_MANUAL_VIEW_CHOICE",
          both && arrays->count() == RegionsPerHand && arrays->currentData().toInt() < RegionsPerHand);
    if (both) both->click();
    arrays->setCurrentIndex(arrays->findData(arrayIndex(Hand::Right, 1)));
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
    for (int r = 0; r < FingerRegions; ++r) {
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
    auto *timeline = w.findChild<QSlider *>("gloveReplayTimeline");
    const auto replayComplete = [&] {
        return timeline && settleUntil([&] { return timeline->maximum() == 1 && timeline->value() == 1; });
    };
    w.playRecording(rec);
    ok &= replayComplete();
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

    auto *peak = w.findChild<QAbstractButton *>("glovePeak");
    auto *thumbRegion = w.findChild<QAbstractButton *>(QStringLiteral("gloveRegion%1").arg(rightThumb));
    auto *unboundRegion = w.findChild<QAbstractButton *>("gloveRegion1");
    const auto *overview = w.findChild<QWidget *>("gloveOverview");
    const bool overviewReady = overview && peak && thumbRegion && unboundRegion &&
        peak->isEnabled() && peak->text().contains("2500") && peak->accessibleName().contains("P26") &&
        thumbRegion->isEnabled() && !thumbRegion->isHidden() && unboundRegion->isHidden();
    arrays->setCurrentIndex(arrays->findData(byAnatomy[1]));
    if (peak) peak->click();
    const bool peakPick = arrays->currentData().toInt() == rightThumb && table->currentRow() == 25;
    arrays->setCurrentIndex(arrays->findData(byAnatomy[1]));
    if (thumbRegion) thumbRegion->click();
    check("GLOVE_UI_OVERVIEW_PEAK_AND_REGION_LOCATE_BOUND_PHYSICAL_POINT",
          overviewReady && peakPick && arrays->currentData().toInt() == rightThumb && table->currentRow() == 25);
    canvas->frontView();
    noise->click();
    bool smallReadings = noiseThreshold->isEnabled() && table->item(25, 1)->text() == "0" &&
                         table->item(25, 2)->text() == "0" && table->item(25, 3)->text() == "2500";
    noise->click();
    check("GLOVE_UI_SDK_SMALL_READING_FILTER_PRESERVES_Z_AND_RESTORES_XY",
          smallReadings && table->item(25, 1)->text() == "4" && table->item(25, 2)->text() == "28" &&
              table->item(25, 3)->text() == "2500");

    tareHand->click();
    check("GLOVE_UI_WHOLE_HAND_ZERO_CLEARS_LOADED_HEATMAP_IMMEDIATELY",
          table->item(25, 3)->text() == "0" && peak && !peak->isEnabled() && heatmap != canvas->grab().toImage());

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
    qToLittleEndian(decoded.publishedUs + 20000, thumbRecord + 8);
    qToLittleEndian(qint16(900), thumbRecord + 16 + 6 * 25);
    qToLittleEndian(quint16(2500), thumbRecord + 16 + 6 * 25 + 4);
    const auto spikeRecording = temp.filePath("synthetic-thumb-spike.tglv");
    ok = writeFile(spikeRecording, bytes + spike);
    jump->setValue(100);
    w.playRecording(spikeRecording);
    ok &= replayComplete();
    const auto heldScene = canvas->grab().toImage();
    ok &= table->item(25, 1)->text() == "4" && table->item(25, 3)->text() == "0";
    jump->setValue(0);
    check("GLOVE_UI_SDK_JUMP_FILTER_APPLIES_TO_MODEL_AND_PHYSICAL_LAYOUT",
          ok && table->item(25, 1)->text() == "900" && table->item(25, 3)->text() == "2500" &&
              heldScene != canvas->grab().toImage());
    {
        auto together = bytes;
        for (int pos = 0; pos < FingerRegions; ++pos) {
            char *patch = together.data() + 24 + 172 * pos;
            qToLittleEndian(decoded.publishedUs, patch + 8);
            for (int p = 0; p < WireSlots; ++p)
                qToLittleEndian(quint16(1200 + 60*pos + p), patch + 16 + 6*p + 4);
        }
        auto staggered = together;
        qToLittleEndian(decoded.seq + 1, staggered.data() + 8);
        qToLittleEndian(decoded.publishedUs + 20000, staggered.data() + 12);
        for (int pos = 0; pos < FingerRegions; ++pos) {
            const int region = byAnatomy[pos];
            if (region % 2 == 0) continue;
            char *patch = staggered.data() + 24 + 172 * pos;
            qToLittleEndian(decoded.positions[region].seq + 1, patch + 4);
            qToLittleEndian(decoded.publishedUs + 20000, patch + 8);
        }
        const auto alignedFile = temp.filePath("aligned.tglv"), skewFile = temp.filePath("staggered.tglv");
        const auto historyFile = temp.filePath("aligned-then-staggered.tglv");
        auto noPriorPair = together;
        for (int pos = 0; pos < FingerRegions; ++pos)
            if (byAnatomy[pos] % 2) noPriorPair[25 + 172 * pos] = CXG_NO_REPLY;
        const bool saved = writeFile(alignedFile, together) && writeFile(skewFile, noPriorPair + staggered) &&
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
            const bool historyComplete = replayComplete();
            const auto paired = canvas->grab().toImage();
            w.playRecording(skewFile);
            const bool skewComplete = replayComplete();
            const auto singleSided = canvas->grab().toImage();
            const auto label = display == DisplayMode::Xyz ? "XYZ" : display == DisplayMode::DotMatrix ? "DOT" : "HEAT";
            const bool match = saved && historyComplete && skewComplete && patches != aligned && paired == aligned &&
                singleSided != patches && singleSided != aligned;
            if (!match) {
                const QString prefix = report + ".skew-" + label;
                patches.save(prefix + "-patches.png");
                aligned.save(prefix + "-aligned.png");
                paired.save(prefix + "-paired.png");
                singleSided.save(prefix + "-unpaired.png");
            }
            check(QStringLiteral("GLOVE_UI_%1_COVERAGE_STABLE_ACROSS_20MS_SKEW").arg(label), match);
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
    auto *transport = w.findChild<QComboBox *>("gloveTransport");
    check("GLOVE_UI_USB_NATIVE_DEFAULT_WITH_EXPLICIT_UDP_COMPATIBILITY",
          transport && transport->count() == 2 && transport->currentIndex() == 0 &&
          transport->currentText().startsWith("USB"));
    auto *wiring=w.findChild<QComboBox *>("gloveUsbWiring");
    auto *hz=w.findChild<QSpinBox *>("gloveUsbRate");
    auto *diag=w.findChild<QPushButton *>("gloveDiagnostics");
    auto *msg=w.findChild<QLabel *>("gloveDiagnosticMessage");
    auto *strict=w.findChild<QPushButton *>("gloveStrictUsb");
    const auto *timer=w.findChild<QTimer *>("gloveFrameTimer");
    check("GLOVE_UI_SIMULATION_50_HZ_AND_DEFAULT_USB_FIVE_50",
          timer && timer->interval()==20 && wiring && wiring->count()==2 && wiring->currentData().toUInt()==0 &&
          hz && hz->minimum()==1 && hz->maximum()==50 && hz->value()==50 && diag && diag->isHidden() && strict);
    if (wiring && hz && diag && msg && strict) {
        sources->setCurrentIndex(sdkIndex);
        hz->setValue(100);
        const bool clamped=hz->value()==50 && !diag->isHidden() && !wiring->parentWidget()->isHidden();
        hz->setValue(25);
        wiring->setCurrentIndex(1);
        check("GLOVE_UI_LEGACY_25_HZ_AND_HARD_CAP",clamped && hz->value()==25 &&
              wiring->currentData().toUInt()==CXG_USB_LEGACY_7 && strict->isEnabled());
        wiring->setCurrentIndex(0);
        hz->setValue(50);
        if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")=="1") {
            QTranslator diagChinese;
            const bool zh=diagChinese.load(QStringLiteral(":/i18n/hand_zh_CN.qm")) &&
                          QCoreApplication::installTranslator(&diagChinese);
            // LanguageChange is posted to top-level windows. Wait before comparing
            // translated button captions or capturing the next connection error.
            settle(30);
            disconnect->click();
            button->click();
            const auto archive=report+".glove-offline.zip";
            const bool start=w.startDiagnostics(archive);
            const bool okDiag=start && !w.startDiagnostics(archive) && settleUntil([&]{return diag->isEnabled() && !msg->text().isEmpty();},5000);
            check("GLOVE_UI_OFFLINE_DIAG_GENERATES_REPORT_WITHOUT_USB",okDiag && QFileInfo(archive).size()>300 &&
                  !w.startDiagnostics(report+".fake"));
            if (auto *connection=w.findChild<QPushButton *>("gloveConnectionSettings")) connection->setChecked(true);
            settle(40);
            check("GLOVE_UI_DIAGNOSTIC_CHINESE_FIVE_RATE_AND_BUTTON",
                  zh && wiring->currentText()==QStringLiteral("五路（A–E）") &&
                  diag->text()==QStringLiteral("诊断 USB 连接…") && msg->text().contains(QStringLiteral("离线模式")) &&
                  w.grab().save(report+".glove-usb-diagnostics.png"));
            QCoreApplication::removeTranslator(&diagChinese);
            settle(30);
        }
        sources->setCurrentIndex(simulationIndex);
    }
    transport->setCurrentIndex(1);
    QUdpSocket holder, sender;
    ok = holder.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress);
    const auto testPort = holder.localPort();
    port->setValue(testPort);
    sources->setCurrentIndex(sdkIndex);
    ok &= button->toolTip().contains(QString::number(testPort)) && port->isEnabled() &&
          button->isEnabled() && !disconnect->isEnabled();
    check("GLOVE_UI_UDP_HIDES_USB_DIAGNOSTIC_AND_RATE",diag && diag->isHidden() &&
          hz && hz->parentWidget()->isHidden() && wiring && wiring->parentWidget()->isHidden());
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
    ok &= settleUntil([&] {
        return table->item(0,0)->text() == "P1" && table->item(25, 1)->text() == "4" &&
               table->item(0, 1)->text() == "42" && tareHand->isEnabled();
    });
    bool delta = tareHand->isEnabled();
    tareHand->click();
    auto *record = w.findChild<QPushButton *>("gloveRecord");
    QTemporaryDir capture;
    const bool recording = capture.isValid() && record && w.startRecording(capture.path());
    check("GLOVE_UI_RECORD_LOCKS_ZERO_MAP_AND_SOURCE",
          recording && !hand->isEnabled() && !sources->isEnabled() && !transport->isEnabled() &&
          !tareHand->isEnabled() && !tare->isEnabled() && record->isEnabled());
    auto released = laterTick;
    qToLittleEndian(qint16(39), released.data() + 40);
    qToLittleEndian(qint16(35), released.data() + 42);
    qToLittleEndian(quint16(12), released.data() + 44);
    delta &= sender.writeDatagram(released, QHostAddress::LocalHost, testPort) == PacketBytes;
    delta &= settleUntil([&] { return table->item(0, 3)->text() == "-8"; });
    if (recording) record->click();
    const auto recordings = QDir(capture.path()).entryList({"TouchGlove-*"}, QDir::Dirs | QDir::NoDotAndDotDot);
    GloveRecordingReader captured;
    QString captureError;
    QByteArray packet;
    WireFrame recordedFrame;
    check("GLOVE_UI_UDP_RECORD_PRESERVES_BYTES_AND_WHOLE_HAND_ZERO",
          recordings.size() == 1 && captured.open(capture.filePath(recordings.first()+"/capture.tglv"), captureError) &&
          captured.context() && captured.context()->wholeHandZero && captured.context()->source == "udp" &&
          captured.context()->zero[1] && (*captured.context()->zero[1])[0].z == 20 &&
          captured.frames() == 1 && captured.read(0, packet, recordedFrame) && packet == released &&
          sources->isEnabled() && hand->isEnabled() && transport->isEnabled());
    check("GLOVE_UI_LIVE_WHOLE_HAND_TARE_SHOWS_SIGNED_PHYSICAL_XYZ_DELTAS",
          delta && table->item(0, 1)->text() == "-3" && table->item(0, 2)->text() == "2" &&
              table->item(0, 3)->text() == "-8" && table->item(25, 1)->text() == "0" && tareHand->isEnabled());
    sender.writeDatagram(bad, QHostAddress::LocalHost, testPort);
    ok &= settleUntil([&] {
        return state->text().contains(QCoreApplication::translate("TactileGloveWidget", "Stream interrupted"));
    }, 2000);
    check("GLOVE_UI_LOOPBACK_BIND_CONFLICT_RETRY_HIDDEN_RECEIVE_TIMEOUT",
          ok && !tare->isEnabled() && !tareHand->isEnabled() && table->item(25, 1)->text() == "0");
    disconnect->click();
    check("GLOVE_UI_LISTENER_RELEASES_PORT_AND_CLEARS_DATA",
          port->isEnabled() && table->item(25, 1)->text() == QStringLiteral("—") &&
              holder.bind(QHostAddress::LocalHost, testPort, QUdpSocket::DontShareAddress));

    if (gloveSdkSupportsHealth()) {
        auto fault = bytes;
        fault[24 + 172 * 2 + 1] = CXG_PORT_LOST;
        qToLittleEndian(quint16(65535), fault.data() + 44);
        const auto path = temp.filePath("health-snapshot.tglv");
        bool health = writeFile(path, fault) && QCoreApplication::installTranslator(&chinese);
        w.playRecording(path);
        w.findChild<QPushButton *>("gloveShowStatus")->setChecked(false);
        arrays->setCurrentIndex(arrays->findData(byAnatomy[0]));
        auto *notice = w.findChild<QLabel *>("gloveConnectionMessage");
        auto *lost = w.findChild<QAbstractButton *>("gloveRegion4");
        w.resize(1160, 820);
        w.show();
        settle(50);
        health &= notice && notice->text().contains("B") && lost && !lost->isEnabled() && !tareHand->isEnabled() &&
            table->item(0, 3)->text() == "65535" && table->item(0, 0)->data(Qt::BackgroundRole).isValid() &&
            table->item(0, 0)->data(Qt::AccessibleDescriptionRole).toString().contains(QStringLiteral("饱和")) &&
            w.grab().save(report + ".glove-health.png");
        w.playRecording(file.fileName());
        health &= !table->item(0, 0)->data(Qt::BackgroundRole).isValid() && notice && notice->isHidden();
        w.hide();
        QCoreApplication::removeTranslator(&chinese);
        w.findChild<QPushButton *>("gloveShowStatus")->setChecked(true);
        check("GLOVE_UI_21_LOST_CHANNEL_WARNING_HIGHLIGHTS_AND_CLEARS", health);
    }
    checkShearReplay(w, temp.filePath("shear-direction.tglv"), bytes, check);
    checkLatestReadings(temp.filePath("latest-readings.tglv"), bytes, check);
    checkReadoutMarkers(check, report);
    checkPressReplay(bytes, report, check);
    checkHeldPaints(check);
    checkPalmPreview(bytes, report, check);
    for (const auto &key : displayPreferences.allKeys()) {
        if (!savedDisplayPreferences.contains(key))
            displayPreferences.remove(key);
    }
    for (auto it = savedDisplayPreferences.cbegin(); it != savedDisplayPreferences.cend(); ++it) {
        if (displayPreferences.value(it.key()) != it.value())
            displayPreferences.setValue(it.key(), it.value());
    }
}

int runGloveSdkTests(const QString &path)
{
    QFile report(path);
    if (!report.open(QIODevice::WriteOnly | QIODevice::Text)) return 3;
    bool passed = true;
    checkTactileGloveSdk([&](const QString &label, bool ok) {
        passed &= ok;
        report.write(label.toUtf8() + (ok ? " PASS\n" : " FAIL\n"));
    }, path);
    return passed ? 0 : 1;
}
