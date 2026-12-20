#include "TactileGloveDiagnostics.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSerialPortInfo>
#include <QSysInfo>
#include <QTextStream>
#include <QStringList>
#include <algorithm>
#ifdef Q_OS_WIN
#include <windows.h>
#include <setupapi.h>
#include <initguid.h>
#include <devpkey.h>
#pragma comment(lib, "setupapi.lib")
#endif

namespace tactileGlove {
namespace {
constexpr int Positions = CXG_REGION_COUNT + 2;
const char *const five[] = {"A1","A2","B1","B2","B3","C1","C2","C3","D1","D2","D3","E1","E2","A3","E3"};
const char *const seven[] = {"A1","A2","B1","B2","D2","C1","C2","D1","E1","E2","F1","G1","G2"};
const char *const names[] = {"拇指尖","拇指根","食指尖","食指中","食指根","中指尖","中指中","中指根",
                              "无名指尖","无名指中","无名指根","小指尖","小指根","拇指侧掌部","小指侧掌部"};
const char *const statusNames[] = {"reserved","waiting","valid","no_reply","bad_reply","port_lost"};
static_assert(std::size(five) == Positions && std::size(seven) == CXG_REGION_COUNT);

QString clean(QString text)
{
    for (const auto &path : {QCoreApplication::applicationDirPath(), QDir::homePath()}) {
        if (path.size() <= 3) continue;
        text.replace(path, "<local>", Qt::CaseInsensitive);
        text.replace(QDir::toNativeSeparators(path), "<local>", Qt::CaseInsensitive);
    }
    return text.left(512);
}
QString hex(const uint8_t *data, int bytes)
{
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(data), bytes).toHex());
}
QString sha256(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

QJsonArray wchInventory()
{
    QJsonArray ports;
    for (const auto &p : QSerialPortInfo::availablePorts()) {
        if (!p.description().contains("WCH USB-SERIAL", Qt::CaseInsensitive) &&
            (!p.hasVendorIdentifier() || p.vendorIdentifier() != 0x1a86)) continue;
        QJsonObject port{{"name",p.portName()}, {"description",p.description()}, {"manufacturer",p.manufacturer()}};
        if (p.hasVendorIdentifier()) port["vid"] = QString::number(p.vendorIdentifier(), 16);
        if (p.hasProductIdentifier()) port["pid"] = QString::number(p.productIdentifier(), 16);
        ports.append(port);
    }
    return ports;
}
// A missing serial driver may leave only a USB parent without a COM name.
// Export driver details for the WCH family only. Never export instance paths,
// hardware IDs containing serial numbers, unrelated devices, or user accounts.
#ifdef Q_OS_WIN
QJsonObject wchDrivers()
{
    QJsonArray devices;
    const auto set = SetupDiGetClassDevsW(nullptr,nullptr,nullptr,DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) return {{"win32_error",int(GetLastError())}};
    struct Release { HDEVINFO handle; ~Release() { SetupDiDestroyDeviceInfoList(handle); } } release{set};
    SP_DEVINFO_DATA info{};
    info.cbSize = sizeof(info);
    for (DWORD i=0; SetupDiEnumDeviceInfo(set,i,&info); ++i) {
        const auto value = [&](const DEVPROPKEY &key) {
            wchar_t buffer[512]{};
            DEVPROPTYPE type = 0;
            if (!SetupDiGetDevicePropertyW(set,&info,&key,&type,reinterpret_cast<PBYTE>(buffer),
                                           sizeof(buffer)-sizeof(wchar_t),nullptr,0) ||
                (type!=DEVPROP_TYPE_STRING && type!=DEVPROP_TYPE_STRING_LIST)) return QString{};
            return QString::fromWCharArray(buffer);
        };
        const auto hardware=value(DEVPKEY_Device_HardwareIds);
        const auto desc=value(DEVPKEY_Device_DeviceDesc);
        if (!hardware.contains("VID_1A86",Qt::CaseInsensitive) && !desc.contains("WCH USB-SERIAL",Qt::CaseInsensitive))
            continue;
        QJsonObject row{{"description",desc},{"driver",value(DEVPKEY_Device_DriverVersion)},
            {"provider",value(DEVPKEY_Device_DriverProvider)},{"service",value(DEVPKEY_Device_Service)}};
        const auto name=value(DEVPKEY_Device_FriendlyName);
        if (name.contains("WCH USB-SERIAL",Qt::CaseInsensitive)) row["port_label"]=name;
        DEVPROPTYPE type=0;
        DWORD problem=0;
        if (SetupDiGetDevicePropertyW(set,&info,&DEVPKEY_Device_ProblemCode,&type,
                                      reinterpret_cast<PBYTE>(&problem),sizeof(problem),nullptr,0) &&
            type==DEVPROP_TYPE_UINT32) row["problem_code"]=qint64(problem);
        devices.append(row);
    }
    const auto rc=GetLastError();
    return {{"devices",devices},{"win32_error",rc==ERROR_NO_MORE_ITEMS ? 0 : int(rc)}};
}
#endif

QJsonObject deviceSnapshot(const CxgUsbDiagnostics &d, int channels, int positions, bool raw)
{
    QJsonArray ports, slaves;
    for (int i = 0; i < channels; ++i) {
        const auto &port = d.ports[i];
        ports.append(QJsonObject{{"channel",QString(QChar('A'+i))}, {"enumerated",QString::fromUtf8(d.devices.ports[i])},
            {"last_attempt",QString::fromUtf8(port.port)}, {"attempts",qint64(port.attempts)}, {"opens",qint64(port.opens)},
            {"io_losses",qint64(port.losses)}, {"last_error",port.last_error}, {"last_detail",clean(QString::fromUtf8(port.detail))}});
    }
    for (int i = 0; i < positions; ++i) {
        const auto &s = d.slaves[i];
        QJsonObject v{{"position",i}, {"valid",qint64(s.valid)}, {"no_reply",qint64(s.no_reply)},
            {"partial",qint64(s.partial)}, {"wrong_header",qint64(s.header)}, {"bad_crc",qint64(s.crc)},
            {"realigned",qint64(s.realigned)}, {"last_us",qint64(s.last_us)}, {"last_bad_us",qint64(s.last_bad_us)},
            {"last_valid_us",qint64(s.last_valid_us)}, {"last_duration_us",qint64(s.last_duration_us)},
            {"max_valid_us",qint64(s.max_valid_us)}, {"total_valid_us",qint64(s.total_valid_us)}};
        if (raw) {
            v["request_hex"] = hex(s.request, 8);
            if (s.valid) v["last_valid_hex"] = hex(s.last_valid, 173);
            if (s.bad_bytes) v["last_bad_hex"] = hex(s.last_bad, int(std::min(173u, s.bad_bytes)));
        }
        slaves.append(v);
    }
    return {{"clock_us",qint64(d.captured_us)}, {"scans",qint64(d.scans)}, {"scan_failures",qint64(d.scan_failures)},
        {"scan_error",clean(QString::fromUtf8(d.scan_error))}, {"active",qint64(d.active_mask)},
        {"present",qint64(d.devices.present_mask)}, {"duplicate",qint64(d.devices.duplicate_mask)},
        {"ports",ports}, {"slaves",slaves}};
}

// ZIP store, small fixed ASCII entry names. No shell, temporary plain files,
// Qt private API, or archive runtime required on the receiving PC.
quint32 crc32(const QByteArray &bytes)
{
    static const auto table = [] {
        std::array<quint32,256> t{};
        for (quint32 i = 0; i < t.size(); ++i) {
            quint32 v = i;
            for (int b = 0; b < 8; ++b) v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0u);
            t[i] = v;
        }
        return t;
    }();
    quint32 value = 0xffffffffu;
    for (const auto c : bytes) value = (value >> 8) ^ table[(value ^ quint8(c)) & 255u];
    return ~value;
}
QString saveBundle(const QString &path, const QMap<QString,QByteArray> &files, const QDateTime &when)
{
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) return out.errorString();
    QDataStream stream(&out);
    stream.setByteOrder(QDataStream::LittleEndian);
    const auto day = when.date();
    const auto time = when.time();
    const auto dateBits = quint16(((std::clamp(day.year(),1980,2107)-1980)<<9) | (day.month()<<5) | day.day());
    const auto timeBits = quint16((time.hour()<<11) | (time.minute()<<5) | (time.second()/2));
    struct Entry { QByteArray name; quint32 offset, crc, bytes; };
    std::vector<Entry> entries;
    const auto header = [&](const Entry &e) {
        stream << quint16(20) << quint16(0) << quint16(0) << timeBits << dateBits << e.crc
               << e.bytes << e.bytes << quint16(e.name.size()) << quint16(0);
    };
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        const auto &data = it.value();
        const Entry e{it.key().toLatin1(),quint32(out.pos()),crc32(data),quint32(data.size())};
        entries.push_back(e);
        stream << quint32(0x04034b50);
        header(e);
        stream.writeRawData(e.name.constData(), int(e.name.size()));
        stream.writeRawData(data.constData(), int(data.size()));
    }
    const quint32 central = quint32(out.pos());
    for (const auto &e : entries) {
        stream << quint32(0x02014b50) << quint16(20);
        header(e);
        stream << quint16(0) << quint16(0) << quint16(0) << quint32(0) << e.offset;
        stream.writeRawData(e.name.constData(), int(e.name.size()));
    }
    const quint32 length = quint32(out.pos()) - central;
    stream << quint32(0x06054b50) << quint16(0) << quint16(0) << quint16(entries.size())
           << quint16(entries.size()) << length << central << quint16(0);
    if (stream.status() != QDataStream::Ok || !out.commit()) return out.errorString();
    return {};
}

struct RegionSummary {
    quint64 updates = 0, missed = 0, held = 0, lastChangeUs = 0;
    quint32 seq = 0, stuck = 0, jump = 0, saturated = 0;
    int status = 0;
    bool seen = false;
    std::vector<quint64> intervals;
    std::array<int,6> counts{};
    void observe(const CxgRegion &r, quint64 us) {
        status = r.status;
        ++counts[status];
        if (status != CXG_VALID) return;
        const quint32 delta = r.sample_seq - seq;
        if (seen && !delta) { ++held; return; }
        if (seen && delta < 0x80000000u) {
            updates += delta;
            missed += delta - 1;
            intervals.push_back(us - lastChangeUs);
        }
        lastChangeUs = us;
        seen = true;
        seq = r.sample_seq;
    }
    qint64 percentile(int percent) const {
        if (intervals.empty()) return -1;
        return qint64(intervals[(intervals.size()*percent+99)/100-1]);
    }
};
} // namespace

void GloveDiagnostic::append(const CxgFrame &frame, qint64 at)
{
    if (at < startUs || at - startUs > DurationMs*1000) return;
    if (frames.size() >= 512) { ++dropped; return; }
    frames.push_back({frame, at});
}

void GloveDiagnostic::snapshot(const CxgUsbDiagnostics &stats, qint64 at)
{
    // Keep the baseline, half-second checkpoints and the very latest counters.
    // An early save must retain a fault since the last completed checkpoint.
    const auto n = snapshots.size();
    if (n >= 2 && (n >= 21 || snapshots.back().at - snapshots[n-2].at < 500000))
        snapshots.back() = {at, stats};
    else
        snapshots.push_back({at, stats});
}

QMap<QString,QByteArray> GloveDiagnostic::files(QString &summary) const
{
    const int channels = legacy ? 7 : 5, positions = legacy ? CXG_REGION_COUNT : Positions;
    const auto *wiring = legacy ? seven : five;
    const auto *last = snapshots.empty() ? nullptr : &snapshots.back().stats;
    const bool isolated = offline || qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1";
    const auto sdk = gloveSdkVersion();
    QFile dll(QCoreApplication::applicationDirPath() + "/cxwl-glove-sdk/CxwlGlove.dll");
    const auto dllHash = dll.open(QIODevice::ReadOnly) ? sha256(dll.readAll()) : QString();
    QJsonObject report{
        {"schema","cxwl-glove-diagnostics/1"}, {"started_utc",started.toString(Qt::ISODateWithMs)},
        {"duration_ms",elapsedMs}, {"application",QCoreApplication::applicationVersion()},
        {"os",QSysInfo::prettyProductName()}, {"kernel",QSysInfo::kernelVersion()},
        {"architecture",QSysInfo::currentCpuArchitecture()}, {"qt",QString::fromLatin1(qVersion())},
        {"sdk",sdk}, {"sdk_dll_sha256",dllHash}, {"sdk_load_error",clean(gloveSdkError())},
        {"sdk_result",result}, {"sdk_error",clean(sessionError)}, {"snapshot_error",clean(snapshotError)},
        {"preceding_error",clean(previousError)}, {"serial_inventory_skipped",isolated},
        {"mode",probe ? "temporary_probe" : "existing_session"}, {"hand",hand==2 ? "right" : hand==1 ? "left" : "unset"},
        {"wiring",legacy ? "legacy_7" : "five"}, {"target_hz",hz}, {"strict_selected",strict},
        {"strict_applied",strict && !probe}, {"baud",921600}, {"format","8N1"}, {"bus","Modbus RTU"},
        {"function",3}, {"register","0x4844"}, {"register_count",84}, {"mapping_version",mapping.version},
        {"stream_before",streamBefore}, {"frames",int(frames.size())}, {"dropped_by_diagnostic",qint64(dropped)}};
    if (!isolated) {
        report["wch_at_export"] = wchInventory();
#ifdef Q_OS_WIN
        report["wch_drivers"] = wchDrivers();
#endif
    }
    QJsonArray history;
    for (const auto &entry : snapshots) {
        auto snap = deviceSnapshot(entry.stats, channels, positions, &entry == &snapshots.back());
        snap["elapsed_us"] = entry.at - startUs;
        history.append(snap);
    }
    report["usb_history"] = history;
    QString text;
    QTextStream out(&text);
    out << "触想工作台 · 触觉手套 USB 连接诊断\n" << started.toLocalTime().toString(Qt::ISODate)
        << "    " << elapsedMs << " ms    软件 " << QCoreApplication::applicationVersion() << "    手套 SDK "
        << (sdk.isEmpty() ? QStringLiteral("不可用") : sdk) << "\n"
        << (legacy ? "旧七路 A–G" : "五路 A–E") << "    " << (hand==2 ? "右手" : hand==1 ? "左手" : "未选手别")
        << "    " << hz << " Hz 目标    " << (probe ? "临时容错探测" : "复用采集连接")
        << "    连接设置" << (strict ? "要求全部端口在线" : "允许缺路") << "\n"
        << "921600 8N1    Modbus RTU    0x03    0x4844    84 个寄存器\n\n";
    if (isolated) out << "离线模式，未访问串口。此报告不能证明硬件是否连接。\n";
    if (!gloveSdkError().isEmpty()) out << "SDK 加载失败    " << clean(gloveSdkError()) << '\n';
    if (!previousError.isEmpty()) out << "诊断前提示    " << clean(previousError) << '\n';
    if (result != CXG_OK) out << "采集结果    " << result << "    " << clean(sessionError) << '\n';
    if (!snapshotError.isEmpty()) out << "诊断查询    " << clean(snapshotError) << '\n';
    out << "\n一、串口检查\n";
    for (const auto &item : report.value("wch_drivers").toObject().value("devices").toArray()) {
        const auto device=item.toObject();
        if (device["problem_code"].toInt())
            out << "Windows 设备管理器异常    " << device["description"].toString()
                << "    代码 " << device["problem_code"].toInt() << '\n';
    }
    if (!last) out << "未获得串口统计，不能据此判断端口缺失。\n";
    else if (last->scan_failures) out << "枚举失败 " << last->scan_failures << " 次    " << clean(QString::fromUtf8(last->scan_error)) << '\n';
    for (int c = 0; last && c < channels; ++c) {
        const auto &p = last->ports[c];
        const unsigned bit = 1u << c;
        out << QChar('A'+c) << "    " << QString::fromUtf8(last->devices.ports[c]) << "    ";
        if (last->active_mask & bit) out << "已打开";
        else if (last->devices.duplicate_mask & bit) out << "通道重名，请检查是否连接了多副手套";
        else if (!last->devices.size) out << "未成功枚举，请检查系统或驱动";
        else if (!(last->devices.present_mask & bit)) out << "未枚举到，请检查 USB、供电和 WCH 驱动";
        else if (p.last_error == CXG_PORT_BUSY) out << "端口被占用或访问被拒绝，请关闭其他读串口的软件";
        else out << "尚未打开或已掉线，请检查端口错误";
        out << "    打开 " << p.opens << "/" << p.attempts << "    中断 " << p.losses;
        if (p.last_error) out << "    最近错误 " << p.last_error << " " << clean(QString::fromUtf8(p.detail));
        out << '\n';
    }

    GloveHealth health;
    if (!mapping.version.isEmpty()) health.configure(mapping);
    std::array<RegionSummary, Positions> totals{};
    QByteArray raw, timeline("elapsed_us,published_us,frame_seq,station,position,status,sample_seq,point_count,stuck_mask,jump_mask,saturation_mask\n");
    QByteArray xyz;
    QTextStream rawCsv(&xyz,QIODevice::WriteOnly);
    rawCsv << "published_us,frame_seq,station,position,sample_seq";
    for (int j=1; j<=WireSlots; ++j) rawCsv << ",s" << j << "_x,s" << j << "_y,s" << j << "_z";
    rawCsv << '\n';
    QTextStream csv(&timeline, QIODevice::Append);
    int encoded = 0;
    quint64 gaps = 0, longestUs = 0;
    for (size_t f = 0; f < frames.size(); ++f) {
        const auto &v = frames[f];
        const auto &frame = v.frame;
        const auto packet = encodeSdkFrame(frame);
        if (packet.size() != PacketBytes || packet[4] != (legacy ? 1 : 2)) continue;
        raw.append(packet);
        ++encoded;
        if (f) {
            const auto &prev = frames[f-1].frame;
            const auto step = frame.frame_seq - prev.frame_seq;
            if (step && step < 0x80000000u) gaps += step-1;
            if (frame.published_us >= prev.published_us)
                longestUs = std::max(longestUs, frame.published_us - prev.published_us);
        }
        health.observe(frame);
        for (int i = 0; i < positions; ++i) {
            auto &agg = totals[i];
            const auto &s = frame.regions[i];
            if (s.status == CXG_VALID && s.point_count == WireSlots && (!agg.seen || s.sample_seq != agg.seq)) {
                rawCsv << frame.published_us << ',' << frame.frame_seq << ',' << wiring[i] << ',' << i << ',' << s.sample_seq;
                for (const auto &p : s.points) rawCsv << ',' << p.x << ',' << p.y << ',' << p.z;
                rawCsv << '\n';
            }
            agg.observe(s,frame.published_us);
            csv << v.arrivalUs-startUs << ',' << frame.published_us << ',' << frame.frame_seq << ','
                << wiring[i] << ',' << i << ',' << statusNames[s.status] << ',' << s.sample_seq << ',' << int(s.point_count);
            if (health.valid && i < GloveRegions) {
                const auto &r = health.regions[SdkToRegion[i]];
                agg.stuck |= r.stuck;
                agg.jump |= r.jump;
                agg.saturated |= r.saturated;
                csv << ',' << r.stuck << ',' << r.jump << ',' << r.saturated;
            } else csv << ",,,";
            csv << '\n';
        }
    }
    csv.flush();
    rawCsv.flush();
    const auto span = frames.size()>1 ? frames.back().frame.published_us-frames.front().frame.published_us : 0;
    const auto frameHz = span ? (frames.size()-1)*1.e6/span : 0.;
    report["publication_hz"] = frameHz;
    report["frame_gaps"] = qint64(gaps);
    report["max_publication_interval_us"] = qint64(longestUs);
    report["encoded_frames"] = encoded;
    out << "\n二、诊断期间的快照与从站\n" << encoded << " 帧    接收 " << QString::number(frameHz,'f',2)
        << " Hz    跳过 " << gaps << " 帧    最大发布间隔 " << longestUs/1000. << " ms\n"
        << "发布频率包含状态帧。每路更新率由有效样本序号增量和观测时间计算。\n";
    if (dropped || encoded != int(frames.size())) out << "诊断缓存溢出或无法编码的帧    " << dropped+frames.size()-encoded << '\n';
    QJsonArray sensors;
    QStringList fingerAlerts;
    int current = 0, optional = 0;
    for (int i = 0; i < positions; ++i) {
        auto &r = totals[i];
        std::sort(r.intervals.begin(),r.intervals.end());
        const double rate = span ? r.updates * 1.e6 / span : 0.;
        const auto age = r.seen ? frames.back().frame.published_us - r.lastChangeUs : 0;
        const bool usable = r.status == CXG_VALID && r.seen && age <= PositionTimeoutUs;
        if (usable) (i < GloveRegions ? current : optional)++;
        const auto *stats = last ? &last->slaves[i] : nullptr;
        const CxgSlaveStats empty{};
        const auto &base = last && !probe ? snapshots.front().stats.slaves[i] : empty;
        const bool busError = stats && (stats->no_reply > base.no_reply || stats->partial > base.partial ||
                                        stats->header > base.header || stats->crc > base.crc);
        const bool frameError = r.counts[CXG_NO_REPLY] || r.counts[CXG_BAD_REPLY] || r.counts[CXG_PORT_LOST];
        const bool alert = frameError || busError || (r.status == CXG_VALID && !usable);
        if (i < GloveRegions && alert) fingerAlerts.append(QString::fromLatin1(wiring[i]));
        QJsonObject states;
        for (int s = 1; s <= CXG_PORT_LOST; ++s) states[statusNames[s]] = r.counts[s];
        QJsonObject row{{"id",i},{"station",wiring[i]},{"name",QString::fromUtf8(names[i])},
            {"optional",i>=GloveRegions},{"status",statusNames[r.status]},{"usable_at_last_frame",usable},
            {"observed_hz",rate},{"held",qint64(r.held)},{"unseen_samples",qint64(r.missed)},
            {"frame_counts",states},{"transaction_error_in_window",busError},{"valid_interval_p50_us",r.percentile(50)},
            {"valid_interval_p95_us",r.percentile(95)},{"valid_interval_max_us",r.percentile(100)},
            {"stuck_mask",qint64(r.stuck)},{"jump_mask",qint64(r.jump)},{"saturation_mask",qint64(r.saturated)}};
        out << wiring[i] << ' ' << QString::fromUtf8(names[i]) << (i>=GloveRegions ? "（可选）" : "") << "    ";
        if (!encoded) out << "没有状态帧";
        else if (usable) out << "有效";
        else if (r.status == CXG_NO_REPLY) out << (i>=GloveRegions ? "预留位无响应，不影响指部" : "无响应，检查地址、接线和供电");
        else if (r.status == CXG_BAD_REPLY) out << "异常回包，检查短包、地址、CRC 和总线干扰";
        else if (r.status == CXG_PORT_LOST) out << "所属串口不可用";
        else if (r.status == CXG_VALID) out << "数据超过 300 ms 未更新";
        else out << "等待响应";
        out << "    " << QString::number(rate,'f',2) << " Hz";
        if (frameError)
            out << "    状态帧（无响应/异常回包/端口中断）    " << r.counts[CXG_NO_REPLY] << '/'
                << r.counts[CXG_BAD_REPLY] << '/' << r.counts[CXG_PORT_LOST];
        if (stats && (probe || snapshots.size() > 1))
            out << "    事务（成功/无响应/短包/包头异常/CRC）    " << stats->valid-base.valid << '/' << stats->no_reply-base.no_reply
                << '/' << stats->partial-base.partial << '/' << stats->header-base.header << '/' << stats->crc-base.crc;
        if (usable && alert) out << "    期间有异常，末帧有效";
        if (r.stuck || r.jump || r.saturated) out << "    存在测点提示，见 timeline.csv";
        out << '\n';
        sensors.append(row);
    }
    report["positions"] = sensors;
    report["finger_alerts"] = QJsonArray::fromStringList(fingerAlerts);
    report["fresh_fingers_at_last_frame"] = current;
    report["fresh_palms_at_last_frame"] = optional;
    QString chineseSummary;
    if (!encoded) chineseSummary = isolated ? QStringLiteral("离线模式，未访问串口") : QStringLiteral("未收到状态帧，请查看诊断摘要");
    else chineseSummary = QStringLiteral("末帧指部有效 %1/13").arg(current);
    if (encoded && !legacy) chineseSummary += QStringLiteral("，掌部可选 %1/2").arg(optional);
    const auto tr = [](const char *source) { return QCoreApplication::translate("TactileGloveWidget",source); };
    if (!encoded) summary = isolated ? tr("Offline. No USB access.") : tr("No frames. See report.txt.");
    else if (legacy) summary = tr("Last frame: %1/13 finger sensors.").arg(current);
    else summary = tr("Last frame: %1/13 finger sensors, %2/2 optional palm sensors.").arg(current).arg(optional);
    if (!fingerAlerts.isEmpty()) {
        const auto stations = fingerAlerts.join(", ");
        chineseSummary += QStringLiteral("。期间出现通信异常的指部从站    ") + stations;
        summary += " " + tr("Finger connection issues during the check: %1.").arg(stations);
    }
    out << '\n' << chineseSummary << "\n\n三、说明\n"
        << "状态帧可以复用上次结果，一次无响应可能持续多帧。请按事务数判断实际失败次数。\n"
        << "开端口记录为本次会话累计。已有会话的事务数取首末快照差值，新探测从零累计。恢复后仍保留最近一次错误。\n"
        << "同一路多个地址均无响应时先排查共用接线与供电。仅某一地址异常时优先核对该从站。无响应本身无法证明传感器损坏。\n"
        << "report.json 含端口、从站、统计和最后回包十六进制。timeline.csv 每行对应一个位置的一次快照，掩码位 0 代表 S1。\n"
        << "异常状态可能携带历史读数，应同时看 status 和 sample_seq。提示仅供排查，静止和量程边界也会触发提示。\n";
    if (encoded) out << "raw_xyz.csv 含每个有效新样本的 26 组三轴原始值。请在解压后打开 capture.tglv 回放，保留同目录的 session.json（如有）。\n";
    out << "此包只保存在本地。向技术人员分享前请确认内容。\n";
    out.flush();

    QMap<QString,QByteArray> resultFiles;
    resultFiles["report.txt"] = QByteArray::fromHex("efbbbf") + text.toUtf8();
    resultFiles["report.json"] = QJsonDocument(report).toJson();
    resultFiles["timeline.csv"] = timeline;
    if (encoded) resultFiles["raw_xyz.csv"] = xyz;
    if (!raw.isEmpty()) resultFiles["capture.tglv"] = raw;
    if (!mapping.version.isEmpty() && hand && encoded && encoded == int(frames.size())) {
        RecordingContext context;
        context.mapping = mapping;
        context.rightHand = hand == 2;
        context.source = "usb";
        context.wholeHandZero = wholeHandZero;
        context.zero = zero;
        auto metadata = describeRecording(context);
        metadata["started_utc"] = started.toString(Qt::ISODateWithMs);
        metadata["protocol"] = legacy ? "TGLV v1" : "TGLV v2";
        metadata["first_published_us"] = QString::number(frames.front().frame.published_us);
        metadata["last_published_us"] = QString::number(frames.back().frame.published_us);
        metadata["missing_published_frames"] = QString::number(gaps);
        metadata["frames"] = encoded;
        resultFiles["session.json"] = QJsonDocument(metadata).toJson();
    } else if (!mapping.version.isEmpty()) {
        resultFiles["mapping.json"] = QJsonDocument(mapping.profile(hand==2)).toJson();
    }
    QByteArray hashes;
    for (auto it = resultFiles.cbegin(); it != resultFiles.cend(); ++it)
        hashes += sha256(it.value()).toLatin1() + "  " + it.key().toLatin1() + '\n';
    resultFiles["SHA256SUMS.txt"] = hashes;
    return resultFiles;
}

QString GloveDiagnostic::write(const QString &file, QString &summary) const
{
    return saveBundle(file, files(summary), started.toLocalTime());
}
} // namespace tactileGlove
