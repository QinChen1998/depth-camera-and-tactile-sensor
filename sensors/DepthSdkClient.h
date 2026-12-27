#pragma once

#include <DepthSdk.h>
#include <DepthUsb.h>
#include <QFutureWatcher>
#include "RvTofFrame.h"
#include "motion/MotionSession.h"
#include "motion/MotionStartup.h"
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include <optional>

namespace DepthSdkFrames {
QByteArray radialDepth(const CxwlDepthFrameEx &frame, bool synchronized = false);
QVector<RvTofFrame::SensorPoint> sensorPoints(const CxwlDepthFrame &depth, const CxwlDepthFrame &cloud);
bool synchronizedDepth(QJsonObject &metadata, const Motion::Packet &depth, const Motion::Packet &color);
QByteArray synchronizedSamples(QJsonObject metadata, const Motion::Packet &depth, const Motion::Packet &color);
RvTofFrame nativeMeasurement(const CxwlDepthFrameEx &frame, const QByteArray &depth, QJsonObject metadata);
}

// Qt presentation adapter. The DLL owns device discovery, configuration and capture.
class DepthSdkClient final : public QObject
{
    Q_OBJECT
public:
    enum class CaptureStatus { Idle, Starting, Running, Stopping, Stopped, Failed, StopFailed };
    struct Product {
        QString id, model, serial, scan;
        QString label() const { return model + " · S/N " + serial; }
    };

    explicit DepthSdkClient(const QString &deviceStore, QObject *parent = nullptr);
    ~DepthSdkClient() override;

    bool available() const { return m_manager; }
    bool userStopped() const { return !m_session && !m_request && !m_stopping && m_capture.isEmpty(); }
    bool stopping() const { return m_stopping; }
    bool recovering() const { return m_capture["connection_state"] == "reconnecting"; }
    bool busy() const;
    CaptureStatus captureStatus() const { return m_status; }
    bool captureTransitionPending() const { return m_status == CaptureStatus::Starting || m_status == CaptureStatus::Stopping; }
    QString captureStatusText() const;
    bool automaticConnecting() const { return connectionStage() != CXWL_DEPTH_STAGE_IDLE; }
    int connectionStage() const;
    bool retainingRecoveryDisplay() const { return !m_stopping && m_capture["retaining_display"].toBool(); }
    double videoFps() const { return m_capture["video_fps"].toDouble(); }
    QString currentImagingScheme() const;
    bool setMode(uint32_t mode, bool hostAssisted=false);
    quint64 stopRevision() const { return m_stopRevision; }
    bool shutdown();
    Motion::Session *motion() { return &m_motion; }
    const CxwlDepthMotionCapabilities &motionCapabilities() const { return m_motionStart.capabilities(); }
    bool motionToolsAvailable() const;
    // A change while streaming only affects the next connection.
    bool motionRequested() const { return m_motionRequested; }
    bool setMotionRequested(bool enable);
    int requestedSyncHz() const { return m_requestedSyncHz; }
    bool setRequestedSyncHz(int hz);
    int activeSyncHz() const { return m_motionStart.phase()==Motion::Startup::Phase::Active ? m_motionStart.syncRgbHz() : 0; }
    bool syncUnavailable() const { return m_motionStart.syncUnavailable(); }

    QJsonArray savedDevices(bool *ok = nullptr) const;
    QString activeDeviceId() const;
    std::optional<CxwlDepthDeviceInfo> sessionDeviceInfo() const;
    static QList<Product> selectableProducts(const QJsonObject &snapshot);
    CxwlDepthResult listProducts(QList<Product> &products) const;
    bool selectProduct(const Product &product);
    const Product &selectedProduct() const { return m_product; }
    QJsonObject captureDiagnostics() const;
    void setExternalCapture(bool reserved) { m_externalCapture = reserved; refreshMotionAvailability(); }
    bool canManageDevices() const { return !m_externalCapture && m_managerState["can_manage"].toBool() && !m_request && !m_stopping && !m_shuttingDown; }
    CxwlDepthResult selectDevice(const QString &id);
    CxwlDepthResult removeDevice(const QString &id);
    CxwlDepthResult maintainBoardFiles(const QString &id, uint32_t operation);
    CxwlDepthResult recoverDevice(const QString &id);
    CxwlDepthResult connectViaUsb(quint64 checkId = 0);
    void scanUsb();
    void confirmUsbNetwork(const QByteArray &serial, quint64 revision, bool approved);

public slots:
    void start();
    void stop();
    void reconnectNow();

signals:
    void stateChanged();
    void motionAvailabilityChanged(bool available);
    void deviceChanged();
    void cameraFrameReady(const QImage &image, quint64 sequence, qint64 decodedNs,
                          quint64 epoch, const QString &generation);
    void streamCleared();
    void depthFrameReady(const QByteArray &depth, const QJsonObject &metadata, const RvTofFrame &native);
    void depthStreamCleared(const QString &reason);
    void recoveryDisplayExpired();
    void imagingSwitchStarted(const QString &scheme, int estimateMs);
    void imagingSwitchFinished();
    void imagingSwitchAborted();
    void usbStatusChanged(const QJsonObject &status);
    void usbDiscovered(const QJsonObject &status);
    void usbNetworkRequired(const QByteArray &serial, quint64 revision);
    void usbNetworkFailed(const QString &message);
    void maintenanceChanged(const QJsonObject &status);
    void deviceRecoveryChanged(const QJsonObject &status);
    void boardFilesRequired(const QString &id);
    void captureError(const QString &reason, const QJsonObject &usb);
    void closeReady();

private:
    friend int runPortSmokeTests(class SensorMainWindow &, class LanguageManager &, const QString &);
    friend int runLiveValidation(class SensorMainWindow &, const QString &);
    friend int runImagingSwitchValidation(class SensorMainWindow &, const QString &);
    friend int runUsbEnrollmentLiveValidation(class SensorMainWindow &, const QString &);

    struct ConnectionRequest {
        uint32_t target;
        quint64 checkId;
        QString deviceId;
        QString scan;
        QByteArray usbSerial;
    };
    struct UsbNetworkResult {
        CxwlDepthUsbResult code = CXWL_USB_SYSTEM_ERROR;
        CxwlDepthUsbDevice device{};
        std::optional<CxwlDepthUsbResult> readback;
        bool applying = false;
    };
    void checkUsbNetwork(bool apply);
    void usbNetworkFinished();
    void rejectUsbNetwork(CxwlDepthUsbResult code, uint32_t systemError = 0,
                          std::optional<CxwlDepthUsbResult> readback = std::nullopt);
    void restoreUsbSelection();
    static void CXWL_DEPTH_CALL receiveFrameEx(void *user, const CxwlDepthFrameEx *frame) noexcept;
    void receive(const CxwlDepthFrameEx &extended);
    static void CXWL_DEPTH_CALL receiveImu(void *user, const CxwlDepthImuBatch *batch);
    void refreshMotionAvailability();
    bool negotiateMotion(const CxwlDepthSessionStatus &status);
    static void CXWL_DEPTH_CALL captureEvent(void *user, uint32_t event);
    static void CXWL_DEPTH_CALL managerEvent(void *user, uint32_t event);
    CxwlDepthResult requestSelectedCamera();
    CxwlDepthResult requestConnection(ConnectionRequest request);
    CxwlDepthResult connectRequested();
    void beginDisconnect();
    void dispatch();
    bool drain();
    void resetPresentation();
    void refreshManager();
    void rememberCaptureFailure(const char *operation, CxwlDepthResult result, bool fromSdk = true);

    CxwlDepthDeviceManager *m_manager = nullptr;
    CxwlDepthSession *m_session = nullptr;
    Motion::Session m_motion{Motion::Session::Source::Camera};
    Motion::Startup m_motionStart;
    bool m_motionRequested = false;
    bool m_motionAvailable = false;
    bool m_hostAssisted = false, m_syncFailed = false;
    int m_requestedSyncHz = 0;
    quint64 m_capabilityEpoch = 0;
    QTimer m_dispatch;
    QTimer m_drain;
    std::optional<ConnectionRequest> m_request;
    QFutureWatcher<UsbNetworkResult> m_usbWorker;
    bool m_usbChecking = false, m_usbConfirming = false;
    std::optional<QByteArray> m_previousUsbSerial;
    Product m_product;
    QJsonObject m_capture, m_managerState;
    QJsonObject m_lastCaptureFailure;
    QByteArray m_depth;
    QJsonObject m_depthMetadata;
    RvTofFrame m_native;
    QImage m_video;
    quint64 m_videoSequence = 0, m_videoEpoch = 0;
    qint64 m_videoTime = 0;
    QString m_videoGeneration, m_videoDevice, m_depthDevice;
    QString m_seenAttachment;
    QString m_pendingBoardRepair;
    CaptureStatus m_status = CaptureStatus::Idle;
    uint32_t m_mode = CXWL_DEPTH_BOARD;
    quint64 m_stopRevision = 0;
    bool m_stopping = false, m_shuttingDown = false;
    bool m_clearDepth = false, m_clearVideo = false, m_devicesDirty = false;
    bool m_maintenanceDirty = false;
    bool m_recoveryDirty = false;
    bool m_externalCapture = false;
    bool m_scanning = false, m_suppressNextAttachment = false;
};
