#include "TactileGloveSdkTests.h"
#include "../sensors/TactileGloveWidget.h"
#include "../sensors/TactileGloveCanvas.h"
#include "../RuntimeDiscovery.h"
#include <QComboBox>
#include <QDir>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtEndian>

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
} // namespace
void checkTactileGloveSdk(const std::function<void(const QString &, bool)> &check, const QString &report)
{
    QFile file(":/tactile-glove-data/measured-snapshot.tglv");
    QFile oracle(QDir(RuntimeDiscovery::applicationRoot()).filePath("tests/fixtures/touchglove/one-real-frame.json"));
    const bool opened = file.open(QIODevice::ReadOnly) && oracle.open(QIODevice::ReadOnly);
    const QByteArray bytes = file.readAll();
    const auto records = QJsonDocument::fromJson(oracle.readAll()).object()["positions"].toArray();
    WireFrame decoded;
    check("GLOVE_SDK_REAL_FIXTURE_AVAILABLE", opened && records.size() == 16 && decodeGloveFrame(bytes, decoded));
    if (!opened || records.size() != 16 || !decodeGloveFrame(bytes, decoded))
        return;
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
    TactileGloveWidget isolated(nullptr,true);
    auto *offlineSources=isolated.findChild<QComboBox*>("gloveDevice");
    check("GLOVE_OFFLINE_WINDOW_HAS_FILE_INPUTS_ONLY",offlineSources->count()==3 && offlineSources->currentIndex()==1);
    GloveStream live;
    bool ok = live.accept(bytes, 100) && live.spanUs(100) == 11784 && live.tare(1, 100);
    const auto repeated = package(1999, 10000);
    ok &= live.accept(repeated, 10100) && live.regions[1].reused == 1 && live.regions[1].history.empty() &&
          !live.accept(repeated, 10200) && live.duplicates == 1 && !live.accept(bytes, 10300) && live.unordered == 1;
    check("GLOVE_SDK_REGION_CLOCK_REUSE_DUPLICATE_REORDER", ok);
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

    TactileGloveWidget w;
    auto *sources = w.findChild<QComboBox *>("gloveDevice"), *hand = w.findChild<QComboBox *>("gloveStreamHand");
    auto *arrays = w.findChild<QComboBox *>("gloveArraySelection"), *view = w.findChild<QComboBox *>("gloveDataView");
    auto *button = w.findChild<QPushButton *>("gloveConnect"), *tare = w.findChild<QPushButton *>("gloveTare");
    auto *table = w.findChild<QTableWidget *>("gloveArrayValues");
    auto *canvas = w.findChild<TactileGloveCanvas *>();
    auto *port = w.findChild<QSpinBox *>("gloveUdpPort");
    auto *state = w.findChild<QLabel *>("gloveInputStatus");
    sources->setCurrentIndex(1);
    ok = !button->isEnabled();
    hand->setCurrentIndex(1);
    button->click();
    for (int r = 0; r < 13; ++r) {
        arrays->setCurrentIndex(arrays->findData(r));
        ok &= table->rowCount() == 26;
        for (int j = 0; j < 26; ++j) {
            const auto &f = decoded.positions[r].raw[j];
            ok &= table->item(j, 1)->text().toInt() == f.x && table->item(j, 2)->text().toInt() == f.y &&
                  table->item(j, 3)->text().toInt() == f.z &&
                  table->item(j, 0)->text() == QStringLiteral("S%1").arg(j + 1);
        }
    }
    arrays->setCurrentIndex(arrays->findData(14));
    ok &= table->item(25, 1)->text() == QStringLiteral("—") && !tare->isEnabled();
    check("GLOVE_UI_MEASURED_SNAPSHOT_338_SLOTS_SINGLE_BOUND_HAND", ok);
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
    view->setCurrentIndex(1);
    check("GLOVE_UI_UNVERIFIED_PHYSICAL_P26_IS_UNAVAILABLE",
          table->rowCount() == 26 && table->item(25, 0)->text() == "P26" &&
              table->item(25, 1)->text() == QStringLiteral("—") && !canvas->options().spatialReadings);
    QTemporaryDir temp;
    const auto path = temp.filePath("offline-test-map.json");
    ok = writeFile(path, profileBytes) && w.loadInstallationMap(path) && canvas->options().spatialReadings &&
         table->item(0, 1)->text() == "28" && table->item(0, 2)->text() == "-4";
    view->setCurrentIndex(0);
    canvas->pointSelected(1,25);
    check("GLOVE_UI_MAPPED_PICK_SELECTS_SAME_PHYSICAL_P26",view->currentIndex()==1 && table->currentRow()==25
        && table->item(25,1)->text()=="33");
    tare->click();
    check("GLOVE_UI_VERIFIED_MAP_AND_PER_REGION_TARE",
          ok && table->item(0, 1)->text() == "0" && table->item(0, 2)->text() == "0");
    view->setCurrentIndex(0);
    sources->setCurrentIndex(2);
    const auto rec = temp.filePath("replay.tglv");
    ok = writeFile(rec, bytes + repeated) && !canvas->options().spatialReadings;
    w.playRecording(rec);
    settle(45);
    check("GLOVE_UI_FILE_REPLAY_RECORDED_TIMING_AND_EOF",
          ok && state->text().contains("1999") && table->item(25, 1)->text() == "4");
    sources->setCurrentIndex(3);
    QUdpSocket holder, sender;
    ok = holder.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress);
    const auto testPort = holder.localPort();
    port->setValue(testPort);
    button->click();
    ok &= state->text().contains(QString::number(testPort)) && port->isEnabled();
    holder.close();
    button->click();
    ok &= !port->isEnabled() && sender.writeDatagram(bytes, QHostAddress::LocalHost, testPort) == PacketBytes;
    w.setRenderingActive(false);
    settle(40);
    w.setRenderingActive(true);
    ok &= table->item(25, 1)->text() == "4";
    sender.writeDatagram(bad, QHostAddress::LocalHost, testPort);
    settle(1050);
    check("GLOVE_UI_LOOPBACK_BIND_CONFLICT_RETRY_HIDDEN_RECEIVE_TIMEOUT",
          ok && !tare->isEnabled() && table->item(25, 1)->text() == "4");
    button->click();
    check("GLOVE_UI_LISTENER_RELEASES_PORT_AND_CLEARS_DATA",
          port->isEnabled() && table->item(25, 1)->text() == QStringLiteral("—") &&
              holder.bind(QHostAddress::LocalHost, testPort, QUdpSocket::DontShareAddress));
}
