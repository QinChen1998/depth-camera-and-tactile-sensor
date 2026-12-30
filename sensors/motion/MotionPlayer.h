#pragma once
#include "MotionSession.h"
#include <QElapsedTimer>
#include <memory>

namespace Motion {

// Three independent virtual clocks. next() produces exactly one arrival, so
// tests and the interactive preview share the same trajectory and samples.
class Demo {
public:
    qint64 nextNs() const;
    Packet next();
    static QQuaternion orientation(double seconds);
    static QVector3D position(double seconds);
private:
    quint64 m_rgb=0, m_depth=0, m_imu=0;
};

class Player final : public QObject {
    Q_OBJECT
public:
    explicit Player(Session *offline, QObject *parent=nullptr);
    bool open(const QString &file, QString &error);
    void demo();
    void restart();
    void seek(qint64 targetNs);
    void stepDepth(int direction);
    bool seeking() const { return m_seekTimer.isActive(); }
    QString sourceFile() const { return m_file; }
    const Reader *recording() const { return m_reader.get(); }
    QImage previewFrame() const {
        return m_reader && !seeking() && m_session->rgbFresh()?m_session->video().rgb:QImage();
    }
    QByteArray sessionHash() const { return m_reader ? m_reader->sessionHash() : QByteArray{}; }
    void pause(bool paused);
    bool paused() const { return !m_timer.isActive(); }
    bool ended() const { return m_reader && m_cursor>=m_reader->size(); }
    qint64 positionNs() const { return m_position; }
    qint64 durationNs() const { return m_reader ? m_reader->duration() : 0; }
    // Consume one event, including while paused. Returns false at end of file.
    bool step();
signals:
    void failed(const QString &error);
    void changed();
private:
    void tick();
    void seekChunk();
    void rewind();
    Session *m_session;
    Demo m_demo;
    std::unique_ptr<Reader> m_reader;
    QTimer m_timer,m_seekTimer;
    QString m_file;
    bool m_resume=false;
    qsizetype m_stopAt=0;
    QVector<qsizetype> m_keep;
    QElapsedTimer m_clock;
    qsizetype m_cursor=0;
    qint64 m_position=0, m_start=0, m_seekTarget=0;
};
} // namespace Motion
