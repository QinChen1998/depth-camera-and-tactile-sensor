#pragma once

#include "sensors/modules/WorkspaceModule.h"
#include <QMainWindow>
#include <memory>
#include <vector>

class LanguageManager;
class TactileDockWidget;
class DepthMapWidget;
class RvSessionController;
namespace Workbench {
class DepthCameraModule;
class MagneticTactileModule;
} // namespace Workbench

class SensorMainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit SensorMainWindow(LanguageManager *language, QWidget *parent = nullptr);
    ~SensorMainWindow() override;
    // Internal composition entry point. Production always uses the full edition.
    static std::unique_ptr<SensorMainWindow> createForModules(LanguageManager *language,
                                                              Workbench::Devices devices);
    void startDevices();
    RvSessionController *session() const;
    DepthMapWidget *depth() const;
    TactileDockWidget *tactile() const;
    void resetLayout();
    void offerUsbSetup(const QJsonObject &status);

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    SensorMainWindow(LanguageManager *language, Workbench::Devices devices, QWidget *parent);
    void createModules(Workbench::Devices devices);
    void layoutRestored();
    void stopDevices();
    void retranslate();
    void showAbout();
    void saveLayout();
    void refreshPresets();
    void savePreset();

    LanguageManager *m_language;
    std::vector<std::unique_ptr<Workbench::WorkspaceModule>> m_modules;
    // Non-owning access for native port messages and existing validation clients.
    Workbench::DepthCameraModule *m_camera = nullptr;
    Workbench::MagneticTactileModule *m_magnetic = nullptr;
    QList<Workbench::Panel> m_panels;
    QString m_workspace = QStringLiteral("workspace/");
    QMenu *m_file, *m_view, *m_settings, *m_languages, *m_rendering, *m_presets;
    QAction *m_exit, *m_reset, *m_savePreset, *m_deletePreset;
    QAction *m_english, *m_chinese, *m_standard, *m_smooth, *m_about;
    bool m_started = false, m_closing = false, m_stopped = false;
};
