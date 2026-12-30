#include "DepthorClip.h"
#ifndef DCTS_CUSTOMER_BUILD
#include "Fusion640Geometry.h"
#include "DepthColorScale.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QPainter>
#include <QSaveFile>
#include <QStorageInfo>
#include <QUuid>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#pragma comment(lib,"mfuuid.lib")
#pragma comment(lib,"ole32.lib")

namespace {
using Microsoft::WRL::ComPtr;
using namespace Fusion640;
constexpr int VideoWidth=Width*2, VideoHeight=Height+48;
constexpr int MaxQueue=12;
constexpr int MaxFrames=400;
constexpr qint64 LimitUs=qint64(DepthorClip::DurationMs)*1000;

QJsonObject sessionKey(const QJsonObject &m)
{
    QJsonObject key;
    for (auto k:{"source_protocol","generation","source_generation","sdk_session_epoch","boot_id",
            "assist_host_model","assist_input_rotation_degrees","assist_engine_sha256","assist_weights_sha256",
            "assist_update_sha256","fusion_window_xy_px","fusion_alignment","fusion_unit_sha256",
            "fusion_unit_offset_px",Manual,"rectify_map_sha256","rgb_hz"})
        if (m.contains(k)) key.insert(k,m[k]);
    return key;
}
bool saveJson(const QString &path,const QJsonObject &object)
{
    QSaveFile f(path);
    const auto bytes=QJsonDocument(object).toJson();
    return f.open(QIODevice::WriteOnly) && f.write(bytes)==bytes.size() && f.commit();
}

// Load the optional Windows encoder only when recording. Machines without
// Media Foundation still get a lossless recording and an explicit error.
struct SystemModule {
    HMODULE dll;
    explicit SystemModule(const wchar_t *name):dll(LoadLibraryExW(name,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)) {}
    ~SystemModule(){if(dll) FreeLibrary(dll);}
    template<class T> T symbol(const char *name) {
        const auto proc=dll?GetProcAddress(dll,name):nullptr;
        T result=nullptr;
        static_assert(sizeof(result)==sizeof(proc));
        std::memcpy(&result,&proc,sizeof(proc));
        return result;
    }
};

class Preview {
    SystemModule platform{L"mfplat.dll"},readwrite{L"mfreadwrite.dll"};
    decltype(&MFStartup) startup=platform.symbol<decltype(startup)>("MFStartup");
    decltype(&MFShutdown) shutdown=platform.symbol<decltype(shutdown)>("MFShutdown");
    decltype(&MFCreateMediaType) makeType=platform.symbol<decltype(makeType)>("MFCreateMediaType");
    decltype(&MFCreateMemoryBuffer) makeBuffer=platform.symbol<decltype(makeBuffer)>("MFCreateMemoryBuffer");
    decltype(&MFCreateSample) makeSample=platform.symbol<decltype(makeSample)>("MFCreateSample");
    decltype(&MFCreateSinkWriterFromURL) makeWriter=readwrite.symbol<decltype(makeWriter)>("MFCreateSinkWriterFromURL");
    bool com=false,started=false;
    DWORD stream=0;
    ComPtr<IMFSinkWriter> writer;
    QImage previous;
    qint64 previousUs=0;
    int rate=15;

    bool encode(const QImage &frame,qint64 ptsUs,qint64 durationUs) {
        if (frame.isNull() || frame.size()!=QSize(VideoWidth,VideoHeight)) return false;
        constexpr DWORD size=VideoWidth*VideoHeight*4;
        ComPtr<IMFMediaBuffer> b;
        ComPtr<IMFSample> sample;
        BYTE *dst=nullptr;
        if (FAILED(makeBuffer(size,&b)) || FAILED(b->Lock(&dst,nullptr,nullptr))) return false;
        std::memcpy(dst,frame.constBits(),size);
        return SUCCEEDED(b->Unlock()) && SUCCEEDED(b->SetCurrentLength(size)) && SUCCEEDED(makeSample(&sample))
            && SUCCEEDED(sample->AddBuffer(b.Get())) && SUCCEEDED(sample->SetSampleTime(ptsUs*10))
            && SUCCEEDED(sample->SetSampleDuration(std::max<qint64>(durationUs,1)*10))
            && SUCCEEDED(writer->WriteSample(stream,sample.Get()));
    }
    bool flushUntil(qint64 endUs) {
        // Never stretch a previous prediction across a missing interval.
        const auto stop=std::min<qint64>(endUs,previousUs+150000);
        if (!previous.isNull() && !encode(previous,previousUs,stop-previousUs)) return false;
        const auto gap=previous.isNull()?0:stop;
        if (endUs>gap && (!previous.isNull() || endUs>150000)) {
            QImage blank(VideoWidth,VideoHeight,QImage::Format_RGB32);
            blank.fill(QColor("#101923"));
            QPainter painter(&blank);
            painter.setPen(Qt::white);
            painter.setFont(QFont("Segoe UI",18));
            painter.drawText(blank.rect(),Qt::AlignCenter,QStringLiteral("No new paired depth"));
            painter.end();
            return encode(blank,gap,endUs-gap);
        }
        return true;
    }
public:
    ~Preview(){
        writer.Reset();
        if (started) shutdown();
        if (com) CoUninitialize();
    }
    bool open(const QString &file,bool sync) {
        if (!startup || !shutdown || !makeType || !makeBuffer || !makeSample || !makeWriter) return false;
        com=SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED));
        if (!com) return false;
        started=SUCCEEDED(startup(MF_VERSION,MFSTARTUP_FULL));
        if (!started || FAILED(makeWriter(reinterpret_cast<LPCWSTR>(file.utf16()),nullptr,nullptr,&writer))) return false;
        rate=sync?15:30;
        const auto type=[&](IMFMediaType *mt,GUID format) {
            return SUCCEEDED(mt->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video))
                && SUCCEEDED(mt->SetGUID(MF_MT_SUBTYPE,format))
                && SUCCEEDED(mt->SetUINT32(MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive))
                && SUCCEEDED(MFSetAttributeSize(mt,MF_MT_FRAME_SIZE,VideoWidth,VideoHeight))
                && SUCCEEDED(MFSetAttributeRatio(mt,MF_MT_FRAME_RATE,rate,1))
                && SUCCEEDED(MFSetAttributeRatio(mt,MF_MT_PIXEL_ASPECT_RATIO,1,1));
        };
        ComPtr<IMFMediaType> in,out;
        return SUCCEEDED(makeType(&out)) && type(out.Get(),MFVideoFormat_H264)
            && SUCCEEDED(out->SetUINT32(MF_MT_AVG_BITRATE,6000000))
            && SUCCEEDED(writer->AddStream(out.Get(),&stream))
            && SUCCEEDED(makeType(&in)) && type(in.Get(),MFVideoFormat_RGB32)
            && SUCCEEDED(in->SetUINT32(MF_MT_DEFAULT_STRIDE,VideoWidth*4))
            && SUCCEEDED(writer->SetInputMediaType(stream,in.Get(),nullptr))
            && SUCCEEDED(writer->BeginWriting());
    }
    bool push(const QImage &rgb,const QByteArray &depth,const QJsonObject &m,qint64 us) {
        us=std::max(us,previousUs+1);
        if (!flushUntil(us)) return false;
        previousUs=us;
        previous=QImage(VideoWidth,VideoHeight,QImage::Format_RGB32);
        if (previous.isNull()) return false;
        previous.fill(QColor("#101923"));
        for (int y=0;y<Height;++y) {
            auto *dst=reinterpret_cast<QRgb *>(previous.scanLine(y))+Width;
            const auto *src=depth.constData()+y*Width*4;
            for (int x=0;x<Width;++x) {
                float z;
                std::memcpy(&z,src+x*4,4);
                dst[x]=DepthColorScale::color(z,.05,3.);
            }
        }
        QPainter paint(&previous);
        paint.drawImage(0,0,rgb);
        paint.setPen(Qt::white);
        paint.setFont(QFont("Segoe UI",11));
        const auto pair=m["source_protocol"]=="SYN1" ? QStringLiteral("SYN1") :
            m["tof_reused"]==true ? QStringLiteral("Software / reused") : QStringLiteral("Software");
        const auto label=QStringLiteral("RGB #%1    ToF #%2    %3    %4 s")
            .arg(m["frame_id"].toInteger()).arg(m["tof_sequence"].toInteger()).arg(pair).arg(us/1.e6,0,'f',3);
        paint.drawText(12,Height+30,label);
        paint.drawText(Width+12,Height+30,QStringLiteral("Z  0.05 - 3 m    ToF - RGB  %1 ms    %2 pts")
            .arg(m["pair_delta_ms"].toDouble(),0,'f',2).arg(m["fusion_points"].toInt()));
        return true;
    }
    bool finish(qint64 us) {
        return flushUntil(std::max(us,previousUs+1000)) && SUCCEEDED(writer->Finalize());
    }
};
} // namespace

struct DepthorClip::State {
    struct Frame { QByteArray z; QJsonObject meta; QImage rgb; RvTofFrame native; qint64 us; };
    std::thread thread;
    mutable std::mutex mutex;
    std::condition_variable changed;
    std::deque<Frame> queue;
    QElapsedTimer clock;
    QString folder,error,reason;
    QJsonObject key;
    QJsonArray events;
    qint64 endUs=0,bytes=0,lastId=-1;
    bool done=false,preview=false;
    int frames=0,dropped=0,eventsLost=0;

    qint64 elapsed() const {return std::min(clock.nsecsElapsed()/1000,LimitUs);}
    QJsonObject info() const {
        return {{"kind","depthor_sequence"},{"schema",1},{"folder",folder},{"session",key},
            {"frames",frames},{"dropped_frames",dropped},{"bytes",bytes},{"complete",done},
            {"elapsed_ms",(endUs?endUs:elapsed())/1000.},{"stop_reason",reason},{"error",error},
            {"preview",preview?QStringLiteral("preview.mp4"):QString()},{"events_lost",eventsLost},
            {"data","frames.bin"},{"index","frames.jsonl"},{"rgb","rectified_RGB888_before_model_rotation"},
            {"layout","RGB888 480x640, 16x16 UQ2LE/SNR/valid, sensor XYZ f32le, projected U/V/Z f32le + index u32le, 480x640 camera Z f32le (m, 0 invalid)"},
            {"timeline","elapsed_us since start on host at publication. Paired source clocks and reuse are in each metadata object."}};
    }
    void close(const QString &why) {
        if (!endUs) { endUs=std::max<qint64>(1,elapsed()); reason=why; }
        changed.notify_one();
    }
    void log(QJsonObject e) {
        if (events.size()>=1024) {++eventsLost;return;}
        e["elapsed_us"]=elapsed();
        events.append(e);
    }
    void run() {
        const QDir dir(folder);
        QFile data(dir.filePath("frames.bin")),index(dir.filePath("frames.jsonl"));
        const auto mp4=dir.filePath("preview.mp4");
        Preview video;
        bool videoOk=false;
        QString problem;
        if (!data.open(QIODevice::NewOnly|QIODevice::WriteOnly) || !index.open(QIODevice::NewOnly|QIODevice::WriteOnly))
            problem="Cannot create raw recording files";
        while (problem.isEmpty()) {
            Frame f;
            {
                std::unique_lock<std::mutex> lock(mutex);
                const auto remaining=LimitUs-elapsed();
                if (queue.empty() && !endUs && remaining>0)
                    changed.wait_for(lock,std::chrono::microseconds(remaining),[this]{return endUs || !queue.empty();});
                if (elapsed()>=LimitUs) close("duration");
                if (queue.empty()) {
                    if (endUs) break;
                    continue;
                }
                f=std::move(queue.front());
                queue.pop_front();
            }
            const auto points=project(f.native);
            if (points.size()!=f.meta["fusion_points"].toInt(-1)) {problem="Projection count mismatch";break;}
            static_assert(sizeof(RvTofFrame::SensorPoint)==12 && sizeof(Anchor)==16);
            const auto rgb=f.rgb.convertToFormat(QImage::Format_RGB888);
            if (rgb.isNull() || rgb.bytesPerLine()!=Width*3) {problem="Invalid calibrated RGB";break;}
            const auto start=data.pos();
            QCryptographicHash hash(QCryptographicHash::Sha256);
            auto block=[&](const void *ptr,qsizetype n) {
                if (!n) return true;
                const auto *s=static_cast<const char *>(ptr);
                hash.addData(QByteArrayView(s,n));
                return data.write(s,n)==n;
            };
            if (!block(rgb.constBits(),rgb.sizeInBytes()) || !block(f.native.samples.constData(),f.native.samples.size())
                || !block(f.native.sensorXyz.constData(),f.native.sensorXyz.size()*12)
                || !block(points.constData(),points.size()*16) || !block(f.z.constData(),f.z.size())) {
                problem="Cannot write raw frames: "+data.errorString();break;
            }
            const QJsonObject row{{"elapsed_us",f.us},{"offset",start},{"bytes",data.pos()-start},
                {"sha256",QString::fromLatin1(hash.result().toHex())},{"metadata",f.meta}};
            const auto line=QJsonDocument(row).toJson(QJsonDocument::Compact)+'\n';
            if (index.write(line)!=line.size()) {problem="Cannot write frame index";break;}
            if (!start) videoOk=video.open(mp4,f.meta["source_protocol"]=="SYN1");
            if (videoOk) videoOk=video.push(rgb,f.z,f.meta,f.us);
            std::lock_guard<std::mutex> lock(mutex);
            ++frames;
            bytes=data.pos();
        }
        if (problem.isEmpty() && (!data.flush() || !index.flush())) problem="Cannot flush recording";
        data.close();
        index.close();
        {
            std::lock_guard<std::mutex> lock(mutex);
            close("write_error");
            dropped+=int(queue.size());
            queue.clear();
        }
        if (videoOk) videoOk=video.finish(endUs);
        std::lock_guard<std::mutex> lock(mutex);
        preview=videoOk;
        if (!problem.isEmpty()) error=problem;
        else if (!frames) error="No paired frames received";
        else if (!videoOk) error="MP4 unavailable. Raw paired frames saved";
    }
    void writeAll() {
        try { run(); }
        catch (...) {
            std::lock_guard<std::mutex> lock(mutex);
            close("exception");
            error="Recording writer failed";
        }
        QJsonObject manifest;
        {
            std::lock_guard<std::mutex> lock(mutex);
            manifest=info();
            manifest["events"]=events;
            manifest["complete"]=true;
        }
        const bool saved=saveJson(QDir(folder).filePath("recording.json"),manifest);
        std::lock_guard<std::mutex> lock(mutex);
        if (!saved) error="Cannot write recording manifest";
        done=true;
    }
};

DepthorClip::DepthorClip()=default;
DepthorClip::~DepthorClip() {
    stop("closed");
    if (state && state->thread.joinable()) state->thread.join();
}

bool DepthorClip::start(const QString &parent,const QJsonObject &first,QString *error) {
    const auto fail=[&](const QString &why){if (error) *error=why;return false;};
    const auto *p=Fusion640::find(first["assist_host_model"].toString());
    if (state || !p || !p->depthor() || !p->matchesResult(first) || parent.isEmpty() || !QDir(parent).exists())
        return fail("No current DEPTHOR frame or folder");
    const QStorageInfo disk(parent);
    if (disk.isValid() && disk.isReady() && disk.bytesAvailable()<1024LL*1024*1024)
        return fail("At least 1 GiB free space required");
    auto s=std::make_unique<State>();
    const auto name="DEPTHOR_"+QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz")+"_"
        +QUuid::createUuid().toString(QUuid::Id128).left(8);
    if (!QDir(parent).mkdir(name)) return fail("Cannot create recording folder");
    s->folder=QDir(parent).absoluteFilePath(name);
    s->key=sessionKey(first);
    s->clock.start();
    if (!saveJson(QDir(s->folder).filePath("recording.json"),s->info())) return fail("Cannot create recording manifest");
    try {
        s->thread=std::thread([ptr=s.get()]{ptr->writeAll();});
    } catch (const std::system_error &) {return fail("Cannot start recording writer");}
    state=std::move(s);
    return true;
}

void DepthorClip::append(const QByteArray &depth,const QJsonObject &m,const QImage &input,const RvTofFrame &native) {
    if (!state) return;
    auto &s=*state;
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.endUs) return;
    const auto us=s.elapsed();
    if (us>=LimitUs) {s.close("duration");return;}
    if (sessionKey(m)!=s.key) {s.close("session_changed");return;}
    const auto id=m["frame_id"].toInteger(-1);
    if (id<=s.lastId || id<0 || !paired(m,native) || depth.size()!=Pixels*4 || input.size()!=QSize(Width,Height)) {
        s.log({{"type","invalid_pair"},{"frame",id}});++s.dropped;return;
    }
    s.lastId=id;
    if (s.queue.size()>=MaxQueue || s.frames+int(s.queue.size())>=MaxFrames) {
        s.log({{"type","writer_drop"},{"frame",id}});++s.dropped;return;
    }
    s.queue.push_back({depth,m,input,native,us});
    s.changed.notify_one();
}

void DepthorClip::event(QJsonObject e) {
    if (!state) return;
    std::lock_guard<std::mutex> lock(state->mutex);
    if (!state->endUs) state->log(std::move(e));
}

void DepthorClip::stop(const QString &reason) {
    if (!state) return;
    std::lock_guard<std::mutex> lock(state->mutex);
    state->close(reason);
}

QJsonObject DepthorClip::status() const {
    if (!state) return {};
    std::lock_guard<std::mutex> lock(state->mutex);
    return state->info();
}
#endif
