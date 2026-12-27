#include "DepthCameraModule.h"
#include "../DepthMapWidget.h"
#include "../DepthSdkClient.h"
#include "../MeasurementCaptureDialog.h"
#include "../RtspCameraPage.h"
#include "../RvDeviceManagerDialog.h"
#include "../RvImportDiagnostics.h"
#include "../RvPointCloudWidget.h"
#include "../RvSessionController.h"
#include "../RvTunerController.h"
#include "../motion/MotionWindow.h"

#include <QApplication>
#include <QDockWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QScrollArea>
#include <QStatusBar>
#include <QTimer>

namespace Workbench {
DepthCameraModule::DepthCameraModule(QMainWindow &window, ContactFactory contacts)
    : WorkspaceModule(window)
    , m_contacts(contacts)
{
    setupSession();
    createPanels();
}

void DepthCameraModule::setupSession()
{
    m_session = new RvSessionController(&m_window);
    connect(
        m_session, &RvSessionController::hostInferenceUnavailable, this,
        [this](const QString &reason, const QString &detail) {
            if (m_closing || m_inferenceWarning) return;
            auto *dialog = new QMessageBox(QMessageBox::Warning, tr("Host-assisted inference unavailable"), reason,
                                           QMessageBox::Ok, &m_window);
            m_inferenceWarning = dialog;
            dialog->setObjectName("hostInferenceUnavailable");
            dialog->setTextFormat(Qt::PlainText);
            if (!detail.isEmpty()) dialog->setDetailedText(detail);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->open();
        },
        Qt::QueuedConnection);
    m_session->initializeDepthSdk();
    auto *sdk = m_session->depthSdk();
    connect(sdk, &DepthSdkClient::boardFilesRequired, this, [this, sdk](const QString &id) {
        const auto revision = sdk->stopRevision();
        QTimer::singleShot(0, this, [this, id, revision] { offerBoardImport(id, revision); });
    });
    connect(sdk, &DepthSdkClient::usbNetworkRequired, this, [this, sdk](const QByteArray &serial, quint64 revision) {
        if (m_closing || revision != sdk->stopRevision()) return;
        QMessageBox prompt(QMessageBox::Question, tr("USB camera network"),
            tr("Allow the SDK to set a fixed IPv4 address on the USB adapter for camera %1?")
                .arg(QString::fromLatin1(serial)),
            QMessageBox::Yes | QMessageBox::Cancel, &m_window);
        prompt.setObjectName("rvUsbNetworkPrompt");
        prompt.setTextFormat(Qt::PlainText);
        prompt.setInformativeText(tr("Windows may request administrator permission and disable DHCP on this adapter. "
                                     "The address persists after restart. Gateway and DNS settings stay unchanged."));
        prompt.setDefaultButton(QMessageBox::Cancel);
        const bool approved = prompt.exec() == QMessageBox::Yes;
        sdk->confirmUsbNetwork(serial, revision, approved && !m_closing && !m_session->tuner()->shutdownPending());
    }, Qt::QueuedConnection);
    connect(sdk, &DepthSdkClient::usbNetworkFailed, this, [this](const QString &reason) {
        if (!m_closing) m_window.statusBar()->showMessage(reason, 7000);
    });
    connect(sdk, &DepthSdkClient::usbDiscovered, this, [this, sdk](const QJsonObject &status) {
        const auto revision = sdk->stopRevision();
        QTimer::singleShot(0, this, [this, sdk, status, revision] {
            if (sdk->stopRevision() == revision) offerUsbSetup(status);
        });
    });
    connect(
        sdk, &DepthSdkClient::captureError, this,
        [this, sdk](const QString &reason, const QJsonObject &usb) {
            if (m_closing) return;
            if (reason == "usb_setup_failed")
                RvImportDiagnostics::showFailure(&m_window, "usb_enrollment",
                                                 tr("Could not connect the depth camera over USB."), usb);
            else
                m_window.statusBar()->showMessage(sdk->captureStatusText(), 7000);
        },
        Qt::QueuedConnection);
    connect(
        m_session, &RvSessionController::benefitStopped, this,
        [this] {
            if (m_closing) m_window.close();
        },
        Qt::QueuedConnection);
    connect(sdk, &DepthSdkClient::closeReady, this, [this] {
        if (m_closing) m_window.close();
    });
    auto *usbTimer = new QTimer(this);
    usbTimer->setInterval(2500);
    connect(usbTimer, &QTimer::timeout, this, [this, sdk] {
        if (m_window.isVisible() && !m_closing && !m_session->tuner()->shutdownPending()
            && !QApplication::activeModalWidget() && !(m_devices && m_devices->isVisible()))
            sdk->scanUsb();
    });
    usbTimer->start();
    connect(m_session->tuner(), &RvTunerController::shutdownFinished, this, [this] {
        if (m_closing) {
            m_tunerCloseReady = true;
            QTimer::singleShot(0, &m_window, &QWidget::close);
        }
    });
}

void DepthCameraModule::createPanels()
{
    m_depthDock = new QDockWidget(&m_window);
    m_depthDock->setObjectName("depthMapDock");
    m_depthDock->setMinimumSize(380, 220);
    m_depth = new DepthMapWidget(m_depthDock);
    m_depth->setSessionController(m_session);
    auto *scroll = new QScrollArea(m_depthDock);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(m_depth);
    m_depthDock->setWidget(scroll);
    m_cameraDock = new QDockWidget(&m_window);
    m_cameraDock->setObjectName("rtspCameraDock");
    auto *video = new RtspCameraPage(m_cameraDock);
    video->setSessionController(m_session);
    m_cameraDock->setWidget(video);
    m_pointCloudDock = new QDockWidget(&m_window);
    m_pointCloudDock->setObjectName("pointCloudDock");
    auto *pointCloud = new RvPointCloudWidget(m_session, m_pointCloudDock);
    m_pointCloudDock->setWidget(pointCloud);
    connect(m_pointCloudDock, &QDockWidget::visibilityChanged, pointCloud, &RvPointCloudWidget::setRenderingActive);
    connect(m_session, &RvSessionController::dtofCandidateSelectionChanged, this,
            &DepthCameraModule::layoutRestored);
}

QList<Panel> DepthCameraModule::panels() const
{
    return { { m_depthDock, Panel::RightTop },
             { m_pointCloudDock, Panel::RightTop },
             { m_cameraDock, Panel::RightBottom } };
}

void DepthCameraModule::addActions(QMenu &file, QMenu &view, QMenu &settings)
{
    if (AppEdition::measurementCaptureEnabled()) {
        m_measurementAction = file.addAction(QString());
        m_measurementAction->setObjectName("measurementCaptureAction");
        connect(m_measurementAction, &QAction::triggered, this, [this] {
            if (!m_measurement) {
                m_measurement = new MeasurementCaptureDialog(m_session, &m_window);
                connect(m_measurement, &MeasurementCaptureDialog::recordingFinished, this, [this] {
                    if (m_closing) QTimer::singleShot(0, &m_window, &QWidget::close);
                });
            }
            m_measurement->show();
            m_measurement->raise();
            m_measurement->activateWindow();
        });
        file.addSeparator();
    }
    if (!AppEdition::Customer) {
        m_recordAction = file.addAction(QString());
        m_recordAction->setObjectName("motionRecordingAction");
        connect(m_recordAction, &QAction::triggered, this, [this] { showMotion(2); });
        auto *separator = file.addSeparator();
        m_motionAction = view.addAction(QString());
        m_motionAction->setObjectName("motionDisplayAction");
        connect(m_motionAction, &QAction::triggered, this, [this] { showMotion(0); });
        auto *sdk = m_session->depthSdk();
        auto update = [this, separator](bool available) {
            for (auto *action : {m_motionAction, m_recordAction, separator}) {
                action->setVisible(available);
                action->setEnabled(available);
            }
            if (!available && m_motionWindow) m_motionWindow->detachCamera();
        };
        connect(sdk, &DepthSdkClient::motionAvailabilityChanged, this, update);
        update(sdk->motionToolsAvailable());
    }
    m_deviceAction = settings.addAction(QString());
    m_deviceAction->setObjectName("rvDeviceManagerAction");
    connect(m_deviceAction, &QAction::triggered, this, [this] { showDeviceManager(); });
}

RvDeviceManagerDialog *DepthCameraModule::showDeviceManager(bool modal)
{
    if (!m_devices) {
        m_devices = new RvDeviceManagerDialog(m_session, &m_window);
        m_devices->setAttribute(Qt::WA_DeleteOnClose);
    }
    if (modal && !m_devices->isModal()) {
        m_devices->hide();
        m_devices->setWindowModality(Qt::WindowModal);
    }
    m_devices->show();
    m_devices->raise();
    m_devices->activateWindow();
    return m_devices;
}

void DepthCameraModule::offerBoardImport(const QString &id, quint64 revision)
{
    const auto stillSelected = [this, &id, revision] {
        auto *sdk = m_session->depthSdk();
        return !m_closing && m_session->userStopped() && !m_session->busy() && sdk->canManageDevices()
            && sdk->stopRevision() == revision && sdk->activeDeviceId() == id;
    };
    if (!stillSelected()) return;
    if (QMessageBox::question(
            &m_window, tr("Install required board files"),
            tr("The device needs board files before capture can start. Check and repair them now?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            != QMessageBox::Yes
        || !stillSelected())
        return;
    showDeviceManager(true)->importBoardFilesForStart(id);
}

void DepthCameraModule::offerUsbSetup(const QJsonObject &status)
{
    auto *sdk = m_session->depthSdk();
    const auto state = status["state"];
    const auto checkId = status["check_id"].toInteger();
    if (m_closing || m_session->benefitSelected() || m_session->tuner()->shutdownPending() || !sdk->userStopped()
        || checkId <= 0)
        return;
    if (state == "ready") {
        sdk->connectViaUsb(quint64(checkId));
        return;
    }
    if (state != "registration_required" && state != "network_required" && state != "update_required") return;
    const auto text = state == "registration_required"
        ? tr("A new RV1103 was detected. Go to Settings to add it automatically?")
        : state == "network_required"
        ? tr("The RV1103 connection needs setup. Go to Settings to complete it automatically?")
        : tr("RV1103 board files need updating. Go to Settings to update them automatically?");
    const auto stopRevision = sdk->stopRevision();
    QMessageBox prompt(QMessageBox::Question, tr("RV1103 connection"), text, QMessageBox::Yes | QMessageBox::No,
                       &m_window);
    prompt.setObjectName("rvUsbSetupPrompt");
    prompt.setDefaultButton(QMessageBox::No);
    if (prompt.exec() == QMessageBox::Yes && !m_closing && !m_session->tuner()->shutdownPending()
        && sdk->userStopped() && sdk->stopRevision() == stopRevision)
        showDeviceManager()->connectViaUsb(quint64(checkId));
}

void DepthCameraModule::showMotion(int page)
{
    if (m_closing || !m_session->depthSdk()->motionToolsAvailable()) return;
    if (!m_motionWindow) m_motionWindow = new Motion::Window(m_session, &m_window, m_contacts);
    m_motionWindow->showPage(page);
}

void DepthCameraModule::layoutRestored()
{
    m_cameraDock->toggleViewAction()->setEnabled(true);
    m_cameraDock->show();
}

void DepthCameraModule::retranslate()
{
    m_depthDock->setWindowTitle(tr("Depth Map"));
    m_pointCloudDock->setWindowTitle(tr("Point Cloud"));
    m_cameraDock->setWindowTitle(tr("Camera raw video"));
    m_deviceAction->setText(tr("Device Manager..."));
    if (m_measurementAction) m_measurementAction->setText(tr("Measurement Capture..."));
    if (m_motionAction) m_motionAction->setText(tr("IMU orientation and level..."));
    if (m_recordAction) m_recordAction->setText(tr("RGB, ToF and IMU recording..."));
    m_session->retranslateState();
}

bool DepthCameraModule::prepareClose()
{
    m_closing = true;
    if (m_measurement && m_measurement->recording()) {
        m_measurement->stopRecording();
        return false;
    }
    if (m_session->tuner()->shutdownPending() && !m_tunerCloseReady) {
        m_session->tuner()->stop();
        return false;
    }
    if (m_session->benefitActive()) {
        m_session->stop();
        if (!m_session->benefitActive()) QTimer::singleShot(0, &m_window, &QWidget::close);
        return false;
    }
    return m_session->depthSdk()->shutdown();
}

void DepthCameraModule::stop()
{
    m_closing = true;
    m_session->stop();
}

DepthCameraModule::~DepthCameraModule()
{
    // The controller must outlive all subscribers, including modeless dialogs.
    delete m_motionWindow.data();
    delete m_measurement.data();
    delete m_depthDock;
    delete m_pointCloudDock;
    delete m_cameraDock;
    delete m_devices.data();
    delete m_session;
}

#ifndef DCTS_CUSTOMER_BUILD
int DepthCameraModule::runOffline(QApplication &app, const QStringList &arguments, ContactFactory contacts)
{
    Motion::Window window(nullptr, nullptr, contacts);
    app.setQuitOnLastWindowClosed(true);
    window.show();
    if (arguments.size() >= 3 && window.play(arguments.at(2)) && arguments.size() == 4)
        window.openSlam(arguments.at(3));
    return app.exec();
}
#endif
} // namespace Workbench
