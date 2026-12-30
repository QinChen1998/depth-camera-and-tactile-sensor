#include "MotionPlayer.h"
#include "MotionGeometry.h"
#include <QPainter>
#include <QDir>
#include <QFileInfo>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Motion {
namespace {
constexpr qint64 Second=1000000000;
constexpr int SamplesPerSecond=1720;
constexpr int Batch=24;
constexpr float Wall=.86f;

struct Panel {
    float x,y,w,h,z;
    QColor colour;
    bool contains(QVector3D v) const {
        return std::abs(v.x()-x)<w*.5f && std::abs(v.y()-y)<h*.5f;
    }
};
const Panel panels[]={
    { .112f,-.045f,.183f,.146f,Wall-.125f,QColor("#20b6a4")},
    {-.122f, .038f,.126f,.179f,Wall-.082f,QColor("#ffaf49")},
    { .012f, .198f,.144f,.080f,Wall-.055f,QColor("#7295ff")}
};

double phase(double t) {
    return std::max(0.,std::fmod(t,16.)-1.5)*(2.*M_PI/14.5);
}
QImage renderImage(double t) {
    QImage result(1152,648,QImage::Format_RGB32);
    result.fill(QColor("#182638"));
    QPainter painter(&result);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto &camera=CameraModel::reference();
    const auto inverse=Demo::orientation(t).conjugated();
    const auto eye=Demo::position(t);
    auto at=[&](float x,float y,float z) { return camera.pixel(inverse.rotatedVector(QVector3D(x,y,z)-eye))*.5; };
    auto quad=[&](float x,float y,float w,float h,float z) {
        return QPolygonF{at(x,y,z),at(x+w,y,z),at(x+w,y+h,z),at(x,y+h,z)};
    };
    // Fixed non-repeating marks provide corners for offline RGB tracking.
    painter.setPen(QPen(QColor("#32465a"),1));
    for (int i=-13;i<=13;++i) {
        const float a=i*.08f;
        for (int j=-13;j<13;++j) {
            const float b=j*.08f;
            painter.drawLine(at(a,b,Wall),at(a,b+.08f,Wall));
            painter.drawLine(at(b,a,Wall),at(b+.08f,a,Wall));
        }
    }
    painter.setPen(Qt::NoPen);
    for (int i=-10;i<10;++i) for (int j=-9;j<9;++j) {
        const unsigned code=(unsigned(i+123)*1171u+unsigned(j+444)*7993u)*2654435761u;
        const float x=(i+.22f+.07f*(code%8))*.08f, y=(j+.3f+.1f*((code>>8)%4))*.08f;
        painter.setBrush(code%5 ? QColor("#4d687c") : QColor("#91acb8"));
        if (code%3) painter.drawPolygon(quad(x,y,.005f,.005f,Wall));
        else painter.drawPolygon(quad(x,y,.011f,.004f,Wall));
    }
    int number=0;
    for (const auto &box:panels) {
        const float x=box.x-box.w/2, y=box.y-box.h/2;
        painter.setBrush(QColor(4,14,25,140));
        painter.drawPolygon(quad(x+.009f,y+.012f,box.w,box.h,Wall));
        painter.setBrush(box.colour);
        painter.drawPolygon(quad(x,y,box.w,box.h,box.z));
        painter.setBrush(box.colour.darker(127));
        painter.drawPolygon(quad(x,y+box.h-.013f,box.w,.013f,box.z));
        painter.setBrush(QColor(255,255,255,200));
        for (int i=0;i<=number;++i)
            painter.drawPolygon(quad(x+.013f+i*.017f,y+.014f,.010f,.022f,box.z));
        ++number;
    }
    painter.end();
    return result.convertToFormat(QImage::Format_RGB888);
}

void renderDepth(double t,Packet &p) {
    const auto &model=CameraModel::reference();
    const auto camera=Demo::orientation(t);
    const auto origin=Demo::position(t)+camera.rotatedVector(model.offset);
    p.grid={48,32};
    for (int i=0;i<48*32;++i) {
        auto ray=QVector3D((i%48-23.5f)/36.f,(i/48-15.5f)/32.f,1.f).normalized();
        const auto direction=camera.rotatedVector(model.toCamera(ray)-model.offset);
        auto along=[&](float z){return (z-origin.z())/direction.z();};
        float distance=along(Wall);
        for (const auto &obj:panels) {
            const float d=along(obj.z);
            if (obj.contains(origin+direction*d)) distance=std::min(distance,d);
        }
        const bool valid=i%103!=27 && distance>0 && distance<3;
        distance=valid ? distance+.001f*std::sin(float(i)*7.f+float(t)*5.f) : 0;
        const float xyz[]={ray.x()*distance,ray.y()*distance,ray.z()*distance};
        p.mask.append(char(valid)); p.snr.append(char(valid?35+i%35:0));
        p.radial.append(reinterpret_cast<const char *>(&distance),4);
        p.xyz.append(reinterpret_cast<const char *>(xyz),12);
    }
}

CxwlDepthImuSample sample(quint64 sequence) {
    const double t=double(sequence)/SamplesPerSecond;
    const auto q=Demo::orientation(t);
    auto delta=Demo::orientation(t-1./SamplesPerSecond).conjugated()*q;
    const auto w=delta.vector()*(delta.scalar()<0?-2.f:2.f)*SamplesPerSecond+QVector3D(.002f,-.003f,.0015f);
    constexpr double h=.01;
    const auto acc=(Demo::position(t+h)+Demo::position(t-h)-2.f*Demo::position(t))/float(h*h);
    const auto a=q.conjugated().rotatedVector(acc+QVector3D(0,-9.80665f,0));
    CxwlDepthImuSample s{};
    s.sequence=sequence;
    s.timestamp_ns=Second+sequence*Second/SamplesPerSecond;
    s.earliest_ns=s.timestamp_ns-120000; s.latest_ns=s.timestamp_ns+120000;
    s.tick24=uint32_t(sequence*40000/SamplesPerSecond)&0xffffff;
    s.flags=CXWL_IMU_TIME_VALID|CXWL_IMU_INTERVAL_VALID;
    for (int i=0;i<3;++i) {
        constexpr float g=.00875f*.01745329252f, f=.000061f*9.80665f;
        s.gyro_raw[i]=int16_t(std::round(w[i]/g));
        s.accel_raw[i]=int16_t(std::round(a[i]/f));
        s.gyro_rad_s[i]=s.gyro_raw[i]*g;
        s.specific_force_m_s2[i]=s.accel_raw[i]*f;
    }
    return s;
}
}

QQuaternion Demo::orientation(double t) {
    const auto a=phase(t);
    const double smooth=std::sin(a/2)*std::sin(a/2);
    return QQuaternion::fromEulerAngles(float(10*smooth*std::sin(3*a)),float(9*smooth*std::sin(a)),
                                        float(23*smooth*std::sin(2*a)));
}
QVector3D Demo::position(double t) {
    const double a=phase(t), envelope=1.-std::cos(a);
    return {float(.034*envelope*std::sin(a)),float(.012*envelope*std::sin(2*a)),float(.014*envelope)};
}

qint64 Demo::nextNs() const {
    return qint64(std::min({m_rgb*Second/30,m_depth*Second/15,(m_imu+Batch)*Second/SamplesPerSecond}));
}
Packet Demo::next() {
    const quint64 ns=nextNs();
    Packet p;
    p.sessionEpoch=1; p.mode=CXWL_DEPTH_BOARD;
    p.generation="0123456789abcdef0123456789abcdef";
    p.sourceNs=Second+ns;
    p.arrivalNs=90*Second+ns;
    if (ns==m_rgb*Second/30) {
        p.stream=Stream::Rgb; p.sequence=++m_rgb;
        p.sourceNs=80*Second+ns; // simulated host decode clock
        p.rgb=renderImage(ns*1e-9);
    } else if (ns==m_depth*Second/15) {
        p.stream=Stream::Tof; p.sequence=++m_depth;
        renderDepth(ns*1e-9,p);
    } else {
        p.stream=Stream::Imu; p.sequence=m_imu+1; p.imuEpoch=1;
        p.samples.reserve(Batch);
        for (int i=0;i<Batch;++i) p.samples.append(sample(++m_imu));
    }
    return p;
}

Player::Player(Session *offline,QObject *parent) : QObject(parent),m_session(offline) {
    Q_ASSERT(offline && offline->source()!=Session::Source::Camera);
    m_seekTimer.setInterval(1);
    connect(&m_seekTimer,&QTimer::timeout,this,&Player::seekChunk);
    m_timer.setInterval(8);
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer,&QTimer::timeout,this,&Player::tick);
}
void Player::demo() {
    if (m_session->recorder().open()) return;
    m_reader.reset(); m_file.clear();
    restart();
}
bool Player::open(const QString &source,QString &error) {
    if (m_session->recorder().open()) { error=tr("Finish the recording first."); return false; }
    auto reader=std::make_unique<Reader>();
    if (!reader->open(source,error)) return false;
    m_file=QFileInfo(source).isDir()?QDir(source).absoluteFilePath("session.json"):QFileInfo(source).absoluteFilePath();
    m_reader=std::move(reader);
    restart();
    return true;
}
void Player::restart() {
    if (m_session->recorder().open()) return;
    rewind();
    pause(false);
}
void Player::rewind() {
    m_timer.stop(); m_seekTimer.stop();
    m_cursor=0; m_start=m_position=0;
    m_demo={};
    m_session->resetStreams();
    m_session->m_source=m_reader ? Session::Source::Playback : Session::Source::Simulation;
    auto &info=m_session->m_info;
    info=m_reader ? m_reader->info() : RecordingInfo{};
    if (!m_reader) info.calibrated=info.simulated=true;
    m_session->applyMount(info.mount,info.calibrated,info.correction);
    m_session->m_attitude.restore(info.initial);
    m_session->setLink(Session::Link::Starting);
}
void Player::pause(bool pauseRequested) {
    if (seeking() || pauseRequested==paused()) return;
    if (pauseRequested) m_timer.stop();
    else if (ended()) { restart(); return; }
    else { m_start=m_position; m_clock.start(); m_timer.start(); }
    emit changed();
}
bool Player::step() {
    if (ended()) return false;
    Packet p;
    QString error;
    if (m_reader) {
        m_position=m_reader->elapsed(m_cursor);
        m_reader->read(m_cursor++,p,error);
    } else {
        m_position=m_demo.nextNs();
        p=m_demo.next();
    }
    if (!error.isEmpty() || !m_session->push(std::move(p))) {
        m_timer.stop();
        m_session->clearCapture();
        if (m_reader) m_cursor=m_reader->size();
        emit failed(error.isEmpty()?tr("Recording sequence or clock is invalid."):error);
        emit changed();
        return false;
    }
    if (ended()) pause(true);
    return true;
}
void Player::stepDepth(int direction) {
    if (!m_reader || seeking() || !direction) return;
    pause(true);
    if (direction<0) {
        for (qsizetype i=m_cursor-1;i>=0;--i) {
            if (m_reader->stream(i)==Stream::Tof && m_reader->elapsed(i)<m_position) {
                if (m_reader->sequence(i)>=m_session->depth().sequence) continue;
                seek(m_reader->elapsed(i)); return;
            }
        }
        seek(0);
    } else {
        for (qsizetype i=m_cursor;i<m_reader->size();++i) {
            if (m_reader->stream(i)==Stream::Tof) { seek(m_reader->elapsed(i)); return; }
        }
        seek(durationNs());
    }
}
void Player::seek(qint64 ns) {
    if (!m_reader || seeking()) return;
    ns=std::clamp(ns,qint64(0),durationNs());
    m_resume=!paused();
    rewind();
    m_seekTarget=ns;
    qsizetype lo=0,hi=m_reader->size();
    while (lo<hi) {
        const auto mid=lo+(hi-lo)/2;
        if (m_reader->elapsed(mid)<=ns) lo=mid+1; else hi=mid;
    }
    m_stopAt=lo;
    m_keep.clear();
    qsizetype depth=-1,lastRgb=-1;
    for (qsizetype i=lo-1;i>=0;--i) {
        if (m_reader->stream(i)==Stream::Tof && depth<0) {
            m_keep.push_back(i); depth=i;
            if (lastRgb>=0) m_keep.push_back(lastRgb);
        } else if (m_reader->stream(i)==Stream::Rgb) {
            if (lastRgb<0) m_keep.push_back(i);
            lastRgb=i;
            if (depth>=0) { m_keep.push_back(i); break; }
        }
    }
    m_seekTimer.start();
    emit changed();
}
void Player::seekChunk() {
    // Rebuild the filter from every IMU sample. Decode only the final images
    // and the preceding paired SYN1 color or independent RGB neighbours.
    QElapsedTimer budget; budget.start();
    while (m_cursor<m_stopAt && budget.elapsed()<7) {
        if (m_reader->stream(m_cursor)!=Stream::Imu && !m_keep.contains(m_cursor)) {
            ++m_cursor;
        } else if (!step()) {
            m_seekTimer.stop(); emit changed(); return;
        }
    }
    if (m_cursor<m_stopAt) return;
    m_position=m_seekTarget;
    m_session->advanceTime(m_reader->startNs()+m_position);
    m_seekTimer.stop();
    m_session->refresh();
    if (m_resume && !ended()) pause(false);
    else emit changed();
}
void Player::tick() {
    const auto start=m_clock.nsecsElapsed();
    const auto until=m_start+(m_reader?std::min(start,durationNs()-m_start):start);
    for (int events=0;events<20 && !ended() && m_clock.nsecsElapsed()-start<8000000;++events) {
        if ((m_reader?m_reader->elapsed(m_cursor):m_demo.nextNs())>until || !step()) break;
    }
    // Advance through empty intervals, but never past an event still queued
    // by the per-tick decoding budget.
    if (m_reader && !ended() && m_reader->elapsed(m_cursor)>until) {
        m_position=until;
        m_session->advanceTime(m_reader->startNs()+until);
    }
}
} // namespace Motion
