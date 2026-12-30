#pragma once
#include "RvAssistFusion.h"
#include <QtCore/QObject>
#include <QtCore/QProcess>
#include <QtCore/QTimer>
#include <QtCore/QPoint>
#include <QtGui/QImage>
#include <memory>
class QElapsedTimer;
class QTemporaryDir;

// Optional native computation process. Receives paired snapshots from the one
// RV session; it never opens a camera, connects to the board or controls motion.
class RvAssistDepth final : public QObject {
    Q_OBJECT
public:
    explicit RvAssistDepth(QObject *parent=nullptr);
    ~RvAssistDepth() override;
    void setEnabled(bool enabled);
    void setHostModel(const QString &model);
    void cancel(const QString &reason);
    void submitHd(const QImage &rectifiedPreview,const QJsonObject &source,quint64 epoch,const QByteArray &nativeSamples={},const QByteArray &planarInput={},
                  const QVector<RvTofFrame::SensorPoint> &xyz={});
    // Pure conversion; safe on the bounded RGB preparation worker.
    static QByteArray preparePlanarInput(const QImage &image);
    void setInputRotationDegrees(int degrees);
    QPoint projectionOffset() const { return m_projectionOffset; }
    bool setProjectionOffset(QPoint offset);
    static bool hostModelAvailable(const QString &model);
    static QString preflightError(const QString &model);
    int inputRotationDegrees() const {return m_inputRotation;}
    bool enabled() const {return m_enabled;}
    bool failed() const {return m_failed;}
    qint64 lastPairedTofSequence() const {return qint64(m_lastHdTofSequence);}
signals:
    void inferenceUnavailable(const QString &explanation,const QString &detail,bool initializationFailed);
    void loadingStateChanged(int state); // 0 stopped/failed, 1 loading, 2 ready
    void resultReady(const QByteArray &depth,const QJsonObject &metadata,const QImage &camera,quint64 epoch,
                     const RvTofFrame &tof,const QByteArray &diagnostic,const QImage &inferenceInput);
    void cleared(const QString &reason);
    void statusChanged(const QString &status);
    void frameRejected(const QJsonObject &metadata,const QString &reason);
private:
    friend int runRvAssistDepthTests(const QString &reportPath);
    struct Input {QImage camera;RvTofFrame tof;quint64 epoch=0,request=0;qint64 receivedMs=0;QByteArray planarInput;QByteArray projected;};
    void startWorker();
    bool takePending();
    void sendLatest();
    void readOutput();
    bool acceptResponse(const QJsonObject &response,const QByteArray &depth,QElapsedTimer &responseClock);
    RvAssistFusion::Result correctDepth(const QByteArray &depth,Input &current,QJsonObject &metadata,QByteArray &diagnostic);
    void handleTimeout();
    void fail(const QString &reason);
    QString m_hostModel,m_token;
    std::unique_ptr<QTemporaryDir> m_uniDepthWorkerDirectory;
    QProcess m_process;
    QTimer m_timeout;
    QByteArray m_buffer,m_stderr;
    Input m_pending,m_current;
    quint64 m_request=0,m_dropped=0;
    quint64 m_lastHdTofSequence=0;
    qint64 m_lastHdTofTimestampNs=0;
    QByteArray m_lastHdTofSamples;
    QVector<RvTofFrame::SensorPoint> m_lastHdXyz;
    QJsonObject m_lastHdTofContext;
    RvAssistFusion::ScaleContinuity m_scale;
    QPoint m_projectionOffset;
    QJsonObject m_dropReasons;
    double m_lastGuiPublishMs=0;
    bool m_enabled=false,m_ready=false,m_busy=false,m_stopping=false,m_failed=false,m_destroying=false,m_cancelling=false;
    int m_inputRotation=180; // Current RV camera mounting; independent of display rotation.
};
