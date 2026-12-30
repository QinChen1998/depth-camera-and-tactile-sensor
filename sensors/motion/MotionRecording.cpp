#include "MotionRecording.h"
#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStorageInfo>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <QUuid>
#include <algorithm>
#include <cstring>
#include <limits>

namespace Motion {
namespace {
constexpr qsizetype MaxQueueBytes = 192 * 1024 * 1024;
constexpr qsizetype MaxEvents = 2000000;
constexpr qint64 MaxPayload = 16 * 1024 * 1024;
constexpr auto Format = "cxwl-rgb-tof-imu";
constexpr auto TofPlanes = "radial_m_f32le,snr_u8,valid_u8,xyz_m_3xf32le";
constexpr const char *Names[] = {"rgb", "tof", "imu"};
constexpr const char *Payloads[] = {"rgb.bin", "tof.bin", "imu.bin"};
static_assert(Q_BYTE_ORDER == Q_LITTLE_ENDIAN && sizeof(CxwlDepthImuSample) == 80
              && offsetof(CxwlDepthImuSample, specific_force_m_s2) == 64);
QSize gridFor(quint32 mode) { return mode <= 2 ? QSize(48,32) : mode <= 4 ? QSize(8,8) : QSize(16,16); }

QJsonObject clockDomains(int syncRgbHz) {
    return {{"rgb",syncRgbHz?"board_monotonic_ns":"host_decode_monotonic_ns"}, {"tof","board_monotonic_ns"},
            {"imu","board_fifo_done_ns"}, {"imu_sample","board_estimate_ns_if_TIME_VALID"},
            {"elapsed_ns","host_callback_relative_ns"}};
}

QJsonObject infoJson(const RecordingInfo &info) {
    const auto q = info.mount;
    const auto &initial=info.initial;
    QJsonObject seed;
    if (initial.valid()) {
        const auto &r=initial.orientation;
        const auto &b=initial.bias;
        seed={{"orientation_wxyz",QJsonArray{r.scalar(),r.x(),r.y(),r.z()}},
              {"gyro_bias_rad_s",QJsonArray{b.x(),b.y(),b.z()}}, {"imu_epoch",qint64(initial.imuEpoch)},
              {"seq",qint64(initial.sequence)}, {"board_ns",qint64(initial.boardNs)}};
    }
    QJsonObject meta{{"initial_pose",seed}, {"format", Format}, {"schema", 1}, {"status","recording"}, {"sdk",CXWL_DEPTH_VERSION},
        {"capture_generation",info.generation}, {"session_epoch",qint64(info.epoch)}, {"sdk_mode",int(info.mode)},
        {"simulated",info.simulated}, {"mount_calibrated",info.calibrated},
        {"tof_mount_degrees",info.tofMount},
        {"chip_to_camera_wxyz",QJsonArray{q.scalar(),q.x(),q.y(),q.z()}},
        {"started_utc",QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {"rgb_encoding",info.lossless ? "rgb8" : "jpeg95"}, {"tof_width",gridFor(info.mode).width()},
        {"tof_height",gridFor(info.mode).height()}, {"tof_planes",TofPlanes},
        {"imu_record","CxwlDepthImuSample_LE80"}, {"imu_axes","chip"}, {"hardware_synchronized",false},
        {"clocks",clockDomains(info.syncRgbHz)}};
    if (info.correction) meta["imu_correction"]=info.correction->json();
    if (info.syncRgbHz) {
        meta["synchronization"]="SYN1";
        meta["sync_rgb_hz"]=info.syncRgbHz;
    }
    return meta;
}
bool putManifest(const QString &dir, const QJsonObject &meta) {
    QSaveFile f(QDir(dir).filePath("session.json"));
    const auto bytes = QJsonDocument(meta).toJson();
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit();
}
bool enoughSpace(const QString &path) {
    const QStorageInfo volume(path);
    return !volume.isValid() || volume.bytesAvailable() < 0 || volume.bytesAvailable() > 256LL*1024*1024;
}
QByteArray serialize(const Packet &p, bool lossless) {
    if (p.stream == Stream::Imu)
        return QByteArray(reinterpret_cast<const char *>(p.samples.constData()), p.samples.size()*sizeof(CxwlDepthImuSample));
    if (p.stream == Stream::Tof) return p.radial + p.snr + p.mask + p.xyz;
    QByteArray encoded;
    if (lossless) {
        const auto row = p.rgb.width()*3;
        encoded.resize(row*p.rgb.height());
        for (int y=0; y<p.rgb.height(); ++y)
            std::memcpy(encoded.data()+y*row,p.rgb.constScanLine(y),row);
    } else {
        QBuffer buffer(&encoded);
        if (!buffer.open(QIODevice::WriteOnly) || !p.rgb.save(&buffer, "JPEG", 95)) return {};
    }
    return encoded;
}
}

Recorder::~Recorder() { stop(); join(); }
void Recorder::join() {
    if (open()) m_thread.join();
}

QString Recorder::error() const {
    std::lock_guard<std::mutex> guard(m_mutex);
    return m_error;
}
bool Recorder::start(const QString &parent, const RecordingInfo &info, QString &error) {
    error.clear();
    if (open() || parent.isEmpty() || !QDir(parent).exists() || info.mode < 1 || info.mode > 6
        || info.generation.isEmpty() || info.generation.size()>128 || info.epoch>INT64_MAX
        || (info.syncRgbHz!=0 && info.syncRgbHz!=15 && info.syncRgbHz!=30)
        || (info.correction && (!info.calibrated || !info.correction->valid()))
        || !validRotation(info.mount) || !enoughSpace(parent)) {
        error = tr("Check the destination and available disk space."); return false;
    }
    const auto name = "RGB-ToF-IMU_" + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz_")
        + QUuid::createUuid().toString(QUuid::Id128).left(8);
    m_directory = QDir(parent).filePath(name);
    m_info = info;
    if (!QDir(parent).mkdir(name) || !putManifest(m_directory,infoJson(info))) {
        error = tr("Cannot create the recording directory."); return false;
    }
    m_queue.clear(); m_bytes=0; m_error.clear();
    for (auto &count : m_counts) count=0;
    m_elapsedNs=0; m_finished=false; m_stop=false;
    try { m_thread=std::thread(&Recorder::run,this); }
    catch (const std::exception &) { error=tr("Cannot start recording."); return false; }
    return true;
}

bool Recorder::submit(const Packet &p) {
    if (!writing()) return false;
    if (!p.valid() || !m_info.accepts(p)) {
        stop(tr("Stream identity or format changed.")); return false;
    }
    const auto cost = p.memoryCost();
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        if (m_stop) return false;
        if (m_bytes+cost > MaxQueueBytes || m_queue.size() >= 1024) {
            m_error = tr("Recording stopped because the disk queue filled.");
            m_stop=true;
        } else {
            m_bytes+=cost;
            m_queue.push_back(p);
        }
    }
    m_ready.notify_one();
    return !m_stop;
}
void Recorder::stop(const QString &fault) {
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        if (!fault.isEmpty() && m_error.isEmpty() && !m_finished) m_error=fault;
        m_stop=true;
    }
    m_ready.notify_one();
}
void Recorder::run() {
    try { write(); }
    catch (...) { stop(tr("Failed to write recording.")); }
    {
        std::lock_guard<std::mutex> guard(m_mutex);
        m_queue.clear(); m_bytes=0;
    }
    m_stop=true;
    m_finished=true;
}
void Recorder::write() {
    QDir dir(m_directory);
    auto meta = infoJson(m_info);
    QFile index(dir.filePath("frames.jsonl"));
    std::array<QFile,3> files;
    const auto fail = [&] { stop(tr("Failed to write recording.")); };
    if (!index.open(QIODevice::WriteOnly | QIODevice::NewOnly)) fail();
    for (int i=0; i<3; ++i) {
        files[i].setFileName(dir.filePath(Payloads[i]));
        if (!files[i].open(QIODevice::WriteOnly | QIODevice::NewOnly)) fail();
    }
    qint64 start=0, last=0;
    QCryptographicHash indexHash(QCryptographicHash::Sha256);
    std::array<quint64,3> endSequence{}, gaps{}, clocks{};
    quint64 flagged=0, invalidTime=0;
    qsizetype events=0;
    QSize rgbSize;
    const bool initialized = index.isOpen() && files[0].isOpen() && files[1].isOpen() && files[2].isOpen();
    // One writer owns all three files and their index. When encoding falls
    // behind, look ahead at most three JPEGs. Their original packets still
    // count against the byte/packet limits until dequeued in arrival order.
    constexpr int JpegWindow = 3;
    QThreadPool encoders;
    encoders.setMaxThreadCount(JpegWindow);
    std::deque<QFuture<QByteArray>> jpeg;
    while (initialized) {
        Packet p;
        QVector<Packet> toEncode;
        {
            std::unique_lock<std::mutex> guard(m_mutex);
            m_ready.wait(guard,[this]{ return m_stop || !m_queue.empty(); });
            if (m_queue.empty()) break;
            if (!m_info.lossless && m_queue.front().stream == Stream::Rgb) {
                // This thread is the sole consumer. The first jpeg.size()
                // queued RGBs already have futures, independent of IMU traffic.
                int n = 0;
                for (const auto &pending : m_queue) {
                    if (pending.stream != Stream::Rgb) continue;
                    if (n >= int(jpeg.size())) toEncode.append(pending);
                    if (++n == JpegWindow) break;
                }
            }
            p = std::move(m_queue.front()); m_queue.pop_front();
            m_bytes -= p.memoryCost();
        }
        if (events >= MaxEvents || (events%100==0 && !enoughSpace(m_directory))) {
            stop(tr("Recording size or available space limit reached.")); break;
        }
        if (!start) start=p.arrivalNs;
        const auto kind = int(p.stream);
        auto &out = files[kind];
        if (p.arrivalNs < last || p.sequence <= endSequence[kind] || p.sourceNs < clocks[kind]
            || (p.stream==Stream::Imu && p.sourceNs==clocks[kind])) {
            stop(tr("Time or sequence moved backwards.")); break;
        }
        if (p.stream == Stream::Rgb) {
            if (rgbSize.isEmpty()) rgbSize = p.rgb.size();
            if (rgbSize != p.rgb.size()) { stop(tr("Stream identity or format changed.")); break; }
        }
        QByteArray data;
        if (p.stream == Stream::Rgb && !m_info.lossless) {
            for (const auto &frame : toEncode)
                jpeg.push_back(QtConcurrent::run(&encoders, [frame]{ return serialize(frame, false); }));
            data = jpeg.front().result();
            jpeg.pop_front();
        } else {
            data = serialize(p,m_info.lossless);
        }
        const auto count = p.stream == Stream::Imu ? p.samples.size() : 1;
        QJsonObject entry{{"stream",Names[kind]},{"seq",qint64(p.sequence)},{"source_ns",qint64(p.sourceNs)},
                          {"elapsed_ns",p.arrivalNs-start},{"offset",out.pos()},{"bytes",data.size()}};
        if (!events) {
            // A single capture owns the entire index. Older readers ignore these fields.
            entry["session_epoch"]=qint64(p.sessionEpoch);
            entry["capture_generation"]=p.generation;
            entry["sdk_mode"]=int(p.mode);
            entry["simulated"]=m_info.simulated;
            entry["tof_mount_degrees"]=m_info.tofMount;
            if (m_info.correction) entry["imu_correction"]=m_info.correction->json();
            entry["host_start_ns"]=start;
            if (m_info.syncRgbHz) entry["sync_rgb_hz"]=m_info.syncRgbHz;
        }
        if (p.syncRgbHz && p.stream!=Stream::Imu) {
            entry["sync_role"]=p.sync.isEmpty()?"intermediate":"paired";
            if (!p.sync.isEmpty()) entry["sync"]=p.sync;
        }
        if (p.stream == Stream::Imu) {
            entry["imu_epoch"]=qint64(p.imuEpoch); entry["discontinuity"]=qint64(p.discontinuity);
            entry["missing_before"]=qint64(p.missing);
            if (p.discontinuity || p.missing) ++flagged;
            for (const auto &s:p.samples) if (!(s.flags & CXWL_IMU_TIME_VALID)) ++invalidTime;
        }
        const auto line = QJsonDocument(entry).toJson(QJsonDocument::Compact)+'\n';
        if (data.isEmpty() || data.size()>MaxPayload || out.write(data)!=data.size()
            || index.write(line)!=line.size()) { fail(); break; }
        indexHash.addData(line);
        clocks[kind]=p.sourceNs;
        if (endSequence[kind]) gaps[kind] += p.sequence - endSequence[kind] - 1;
        endSequence[kind]=p.sequence+count-1;
        m_counts[kind]+=count;
        ++events;
        last=p.arrivalNs;
        m_elapsedNs=last-start;
    }
    for (auto &file:files) {
        if (!file.flush()) fail();
        file.close();
    }
    if (!index.flush()) fail();
    index.close();
    bool gap=flagged>0;
    for (int i=0;i<3;++i) {
        meta[QString(Names[i])+"_count"]=qint64(m_counts[i].load());
        meta[QString(Names[i])+"_sequence_gaps"]=qint64(gaps[i]);
        if (gaps[i]) gap=true;
        if (!m_counts[i]) stop(tr("Recording is missing one or more streams."));
    }
    meta["imu_discontinuities"]=qint64(flagged); meta["imu_invalid_times"]=qint64(invalidTime);
    meta["events"]=events; meta["host_start_ns"]=start;
    meta["index_sha256"]=QString::fromLatin1(indexHash.result().toHex());
    meta["elapsed_ns"]=last-start; meta["rgb_width"]=rgbSize.width(); meta["rgb_height"]=rgbSize.height();
    meta["status"]=error().isEmpty() ? (gap ? "gaps" : "complete") : "incomplete";
    meta["error"]=error();
    if (!putManifest(m_directory,meta)) fail();
}

void Reader::close() {
    m_rgbFrames=m_invalidImuTimes=0;
    m_index.clear();
    m_sessionHash.clear();
    m_info = {}; m_start=0; m_rgbSize={};
    for (auto &f:m_files) f.close();
}

bool Reader::open(const QString &source, QString &error) {
    close();
    error.clear();
    const auto reject = [&] { error=tr("Invalid, incomplete or unsupported recording."); close(); return false; };
    const QFileInfo path(source);
    if (!path.isDir() && path.fileName() != "session.json") return reject();
    QDir dir(path.isDir()?path.absoluteFilePath():path.absolutePath());
    QFile manifest(dir.filePath("session.json"));
    if (!manifest.open(QIODevice::ReadOnly) || manifest.size()>65536) return reject();
    const auto header=manifest.readAll();
    const auto meta = QJsonDocument::fromJson(header).object();
    const int mode = meta["sdk_mode"].toInt();
    m_info.syncRgbHz=meta["sync_rgb_hz"].toInt();
    if (meta.contains("sync_rgb_hz") || meta.contains("synchronization")) {
        if ((m_info.syncRgbHz!=15 && m_info.syncRgbHz!=30) || meta["synchronization"]!="SYN1"
            || !meta.contains("index_sha256")) return reject();
    }
    const auto tofMount = meta.value("tof_mount_degrees");
    m_info.tofMount = tofMount.isUndefined() ? CXWL_TOF_MOUNT_UNKNOWN : tofMount.toInt(-2);
    if (m_info.tofMount!=CXWL_TOF_MOUNT_UNKNOWN && m_info.tofMount!=CXWL_TOF_MOUNT_0
        && m_info.tofMount!=CXWL_TOF_MOUNT_90) return reject();
    const auto epoch = meta["session_epoch"].toInteger(-1);
    const auto encoding = meta["rgb_encoding"].toString();
    const auto mount = meta["chip_to_camera_wxyz"].toArray();
    m_start = meta["host_start_ns"].toInteger();
    m_rgbSize = {meta["rgb_width"].toInt(),meta["rgb_height"].toInt()};
    if (meta["format"]!=Format || meta["schema"]!=1 || mode<1 || mode>6 || epoch<0 || m_start<=0
        || (meta["status"]!="complete" && meta["status"]!="gaps")
        || meta["error"]!="" || meta["hardware_synchronized"]!=false || meta["clocks"]!=clockDomains(m_info.syncRgbHz)
        || meta["tof_planes"]!=TofPlanes || meta["imu_axes"]!="chip" || !meta["initial_pose"].isObject()
        || (encoding!="rgb8" && encoding!="jpeg95") || meta["imu_record"]!="CxwlDepthImuSample_LE80"
        || m_rgbSize.isEmpty() || m_rgbSize.width()>2304 || m_rgbSize.height()>1296
        || meta["tof_width"]!=gridFor(mode).width() || meta["tof_height"]!=gridFor(mode).height()
        || mount.size()!=4 || !meta["simulated"].isBool() || !meta["mount_calibrated"].isBool()) return reject();
    m_info.gaps=meta["status"]=="gaps";
    const auto seed=meta["initial_pose"].toObject();
    if (!seed.isEmpty()) {
        const auto r=seed["orientation_wxyz"].toArray(), b=seed["gyro_bias_rad_s"].toArray();
        const auto stamp=seed["board_ns"].toInteger(), seq=seed["seq"].toInteger(), ie=seed["imu_epoch"].toInteger(-1);
        if (stamp<=0 || seq<=0 || ie<0 || ie>UINT32_MAX || r.size()!=4 || b.size()!=3) return reject();
        for (const auto v:r) if (!v.isDouble()) return reject();
        for (const auto v:b) if (!v.isDouble()) return reject();
        m_info.initial={QQuaternion(float(r[0].toDouble()),float(r[1].toDouble()),float(r[2].toDouble()),float(r[3].toDouble())),
            QVector3D(float(b[0].toDouble()),float(b[1].toDouble()),float(b[2].toDouble())),quint64(stamp),quint64(seq),quint32(ie)};
        if (!m_info.initial.valid()) return reject();
    }
    for (const auto v:mount) if (!v.isDouble()) return reject();
    m_info.generation=meta["capture_generation"].toString();
    m_info.mode=quint32(mode); m_info.epoch=epoch;
    m_info.simulated=meta["simulated"].toBool(); m_info.calibrated=meta["mount_calibrated"].toBool();
    m_info.lossless=encoding=="rgb8";
    m_info.mount = QQuaternion(float(mount[0].toDouble()),float(mount[1].toDouble()),
                               float(mount[2].toDouble()),float(mount[3].toDouble()));
    if (!validRotation(m_info.mount) || m_info.generation.isEmpty() || m_info.generation.size()>128) return reject();
    QFile index(dir.filePath("frames.jsonl"));
    if (!index.open(QIODevice::ReadOnly)) return reject();
    for (int i=0;i<3;++i) {
        m_files[i].setFileName(dir.filePath(Payloads[i]));
        if (!m_files[i].open(QIODevice::ReadOnly)) return reject();
    }
    const bool bound=meta.contains("index_sha256");
    if (meta.contains("imu_correction")) {
        m_info.correction=ImuCorrection::read(meta["imu_correction"].toObject());
        if (!bound || !m_info.calibrated || !m_info.correction) return reject();
    }
    QCryptographicHash indexHash(QCryptographicHash::Sha256);
    std::array<qint64,3> offsets{}, counts{}, sequences{}, clocks{}, gaps{};
    if (!bound && !tofMount.isUndefined()) return reject();
    qint64 flagged=0;
    QJsonObject pendingColor;
    while (!index.atEnd()) {
        const auto bytes=index.readLine(4096);
        if (bytes.isEmpty() || bytes.size()>=4095 || m_index.size()>=MaxEvents) return reject();
        if (bound) indexHash.addData(bytes);
        const auto e=QJsonDocument::fromJson(bytes).object();
        // Accept unbound legacy schema 1 only if it has no partial identity.
        for (const auto key:{"session_epoch","capture_generation","sdk_mode","simulated","host_start_ns","tof_mount_degrees","sync_rgb_hz","imu_correction"}) {
            if (bound && m_index.isEmpty()) {
                if (e[key]!=meta[key]) return reject();
            } else if (e.contains(key)) return reject();
        }
        Entry row;
        row.elapsedNs=e["elapsed_ns"].toInteger(-1);
        row.offset=e["offset"].toInteger(-1); row.length=e["bytes"].toInt();
        const int kind = e["stream"]=="rgb"?0:e["stream"]=="tof"?1:e["stream"]=="imu"?2:-1;
        const auto seq=e["seq"].toInteger(), stamp=e["source_ns"].toInteger();
        if (kind<0 || row.elapsedNs<0 || row.elapsedNs>std::numeric_limits<qint64>::max()-m_start
            || (m_index.isEmpty()?row.elapsedNs!=0:row.elapsedNs<m_index.back().elapsedNs)
            || row.offset!=offsets[kind] || row.length<=0 || row.length>MaxPayload
            || row.length>m_files[kind].size()-row.offset || seq<=sequences[kind] || stamp<=0
            || seq>std::numeric_limits<qint64>::max()-24 || stamp<clocks[kind]
            || (kind==2 && stamp==clocks[kind])) return reject();
        row.sequence=seq; row.sourceNs=stamp; row.stream=Stream(kind);
        if (m_info.syncRgbHz && kind!=2) {
            row.sync=e["sync"].toObject();
            if (!Packet::validSync(row.stream,row.sequence,row.sourceNs,m_info.syncRgbHz,row.sync)
                || (row.sync.isEmpty() ? e["sync_role"]!="intermediate" || e.contains("sync") : e["sync_role"]!="paired"))
                return reject();
            if (kind==0) pendingColor=row.sync;
            else {
                if (pendingColor!=row.sync) return reject();
                row.sync=pendingColor;
                pendingColor={};
            }
        } else if (e.contains("sync") || e.contains("sync_role")) return reject();
        if (kind==2) {
            const auto imuEpoch=e["imu_epoch"].toInteger(-1), flags=e["discontinuity"].toInteger(-1);
            const auto missing=e["missing_before"].toInteger(-1);
            if (imuEpoch<0 || imuEpoch>UINT32_MAX || flags<0 || flags>UINT32_MAX || missing<0
                || row.length%80 || row.length>24*80) return reject();
            row.imuEpoch=quint32(imuEpoch); row.discontinuity=quint32(flags); row.missing=missing;
            if (flags || missing) ++flagged;
        }
        if (kind==1 && row.length!=gridFor(mode).width()*gridFor(mode).height()*18) return reject();
        if (kind==0 && m_info.lossless && row.length!=m_rgbSize.width()*m_rgbSize.height()*3) return reject();
        offsets[kind]+=row.length;
        const auto n=kind==2?row.length/80:1;
        if (sequences[kind]) gaps[kind]+=seq-sequences[kind]-1;
        clocks[kind]=stamp;
        counts[kind]+=n; sequences[kind]=seq+n-1;
        m_index.push_back(row);
    }
    bool hasGaps=flagged>0;
    for (int i=0;i<3;++i) {
        if (!counts[i] || m_files[i].size()!=offsets[i] || counts[i]!=meta[QString(Names[i])+"_count"].toInteger()
            || gaps[i]!=meta[QString(Names[i])+"_sequence_gaps"].toInteger(-1)) return reject();
        hasGaps |= gaps[i]!=0;
    }
    const auto invalidTimes=meta["imu_invalid_times"].toInteger(-1);
    if (m_index.size()!=meta["events"].toInteger() || duration()!=meta["elapsed_ns"].toInteger(-1)
        || flagged!=meta["imu_discontinuities"].toInteger(-1) || hasGaps!=m_info.gaps
        || invalidTimes<0 || invalidTimes>counts[2]
        || (bound && meta["index_sha256"]!=QString::fromLatin1(indexHash.result().toHex()))) return reject();
    m_rgbFrames=counts[0];
    m_invalidImuTimes=invalidTimes;
    m_sessionHash=QCryptographicHash::hash(header,QCryptographicHash::Sha256).toHex();
    return true;
}

bool Reader::read(qsizetype index, Packet &p, QString &error) {
    error.clear();
    const auto invalid=[&] { error=tr("Cannot read the recorded frame."); return false; };
    if (index<0 || index>=m_index.size()) return invalid();
    const auto &e=m_index[index];
    auto &f=m_files[int(e.stream)];
    if (!f.seek(e.offset)) return invalid();
    auto bytes=f.read(e.length);
    if (bytes.size()!=e.length) return invalid();
    p={};
    p.stream=e.stream; p.generation=m_info.generation; p.sessionEpoch=m_info.epoch; p.mode=m_info.mode;
    p.syncRgbHz=m_info.syncRgbHz; p.sync=e.sync;
    p.sourceNs=e.sourceNs; p.arrivalNs=m_start+e.elapsedNs; p.sequence=e.sequence;
    if (e.stream==Stream::Imu) {
        p.imuEpoch=e.imuEpoch; p.discontinuity=e.discontinuity; p.missing=e.missing;
        p.samples.resize(e.length/80);
        std::memcpy(p.samples.data(),bytes.constData(),e.length);
    } else if (e.stream==Stream::Tof) {
        p.grid=gridFor(p.mode);
        const auto n=p.grid.width()*p.grid.height();
        p.radial=bytes.left(n*4); p.snr=bytes.mid(n*4,n); p.mask=bytes.mid(n*5,n); p.xyz=bytes.mid(n*6);
    } else if (m_info.lossless) {
        p.rgb=QImage(reinterpret_cast<const uchar *>(bytes.constData()),m_rgbSize.width(),m_rgbSize.height(),
                     m_rgbSize.width()*3,QImage::Format_RGB888).copy();
    } else {
        QBuffer data(&bytes);
        data.open(QIODevice::ReadOnly);
        QImageReader reader(&data,"JPEG");
        if (reader.size()!=m_rgbSize) return invalid();
        p.rgb=reader.read().convertToFormat(QImage::Format_RGB888);
    }
    return p.valid() || invalid();
}
} // namespace Motion
