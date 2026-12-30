#pragma once

#include "WorkspaceModule.h"
#include "../shared/ContactTimeline.h"
#include <QPointer>
#include <optional>

class QAction;
class QApplication;
class DepthMapWidget;
class MeasurementCaptureDialog;
class QMessageBox;
class RvDeviceManagerDialog;
class RvSessionController;
namespace Motion { class Window; }

namespace Workbench {
class DepthCameraModule final : public WorkspaceModule {
public:
    DepthCameraModule(QMainWindow &window, ContactFactory contacts);
    ~DepthCameraModule() override;
    QList<Panel> panels() const override;
    void addActions(QMenu &file, QMenu &view, QMenu &settings) override;
    void retranslate() override;
    void layoutRestored() override;
    bool prepareClose() override;
    void stop() override;

    RvSessionController *session() const { return m_session; }
    DepthMapWidget *depth() const { return m_depth; }
    void offerUsbSetup(const QJsonObject &status);
    static std::optional<int> preflight(int &argc, char **argv);
    static bool appendEditionInfo(QJsonObject &info);
#ifndef DCTS_CUSTOMER_BUILD
    static int runOffline(QApplication &app, const QStringList &arguments, ContactFactory contacts);
#endif

private:
    void setupSession();
    void createPanels();
    void showMotion(int page);
#ifndef DCTS_CUSTOMER_BUILD
    void showPlayback(const QString &path,int page);
#endif
    RvDeviceManagerDialog *showDeviceManager(bool modal = false);
    void offerBoardImport(const QString &id, quint64 revision);

    ContactFactory m_contacts;
    RvSessionController *m_session;
    DepthMapWidget *m_depth;
    QDockWidget *m_depthDock, *m_cameraDock, *m_pointCloudDock;
    QPointer<RvDeviceManagerDialog> m_devices;
    QPointer<MeasurementCaptureDialog> m_measurement;
    QPointer<Motion::Window> m_motionWindow;
    QPointer<Motion::Window> m_playbackWindow;
    QPointer<QMessageBox> m_inferenceWarning;
    QAction *m_deviceAction = nullptr, *m_measurementAction = nullptr;
    QAction *m_motionAction = nullptr, *m_recordAction = nullptr, *m_facesAction = nullptr;
    QAction *m_playbackAction = nullptr;
    bool m_closing = false, m_tunerCloseReady = false;
};
} // namespace Workbench
