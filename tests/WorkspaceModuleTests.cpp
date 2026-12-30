#include "../LanguageManager.h"
#include "../SensorMainWindow.h"
#include <QDockWidget>
#if DCTS_HAS_MAGNETIC
#include "../TactileDockWidget.h"
#endif
#if DCTS_HAS_CAMERA
#include "../sensors/DepthMapWidget.h"
#include "../sensors/DepthSdkClient.h"
#include "../sensors/RtspCameraPage.h"
#include "../sensors/RvPointCloudWidget.h"
#include "../sensors/RvSessionController.h"
#endif
#if DCTS_HAS_GLOVE
#include "../sensors/TactileGloveSdk.h"
#include "../sensors/TactileGloveWidget.h"
#endif
#if DCTS_HAS_CAMERA && !defined(DCTS_CUSTOMER_BUILD)
#include "../sensors/motion/MotionWindow.h"
#endif

#include <QApplication>
#include <QCheckBox>
#include <QEventLoop>
#include <QFile>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTextStream>
#include <QTimer>

namespace {
using namespace Workbench;
void settle()
{
    QEventLoop events;
    QTimer::singleShot(60, &events, &QEventLoop::quit);
    events.exec();
}

QStringList panelNames(Devices devices)
{
    QStringList ids;
    if (devices.testFlag(Device::MagneticTactile)) ids << "tactileDock";
    if (devices.testFlag(Device::TactileGlove)) ids << "tactileGloveDock";
    if (devices.testFlag(Device::DepthCamera)) ids << "depthMapDock" << "pointCloudDock" << "rtspCameraDock";
    return ids;
}

bool panelOrder(const SensorMainWindow &window, const QStringList &ids)
{
    const auto *view = window.findChild<QMenu *>("viewMenu");
    if (!view || view->actions().size() < ids.size()) return false;
    if (window.findChildren<QDockWidget *>(Qt::FindDirectChildrenOnly).size() != ids.size()) return false;
    for (int i = 0; i < ids.size(); ++i) {
        const auto *dock = window.findChild<QDockWidget *>(ids[i]);
        if (!dock || dock->toggleViewAction() != view->actions().at(i) ||
            dock->windowTitle().isEmpty() || dock->toggleViewAction()->text() != dock->windowTitle()) return false;
    }
    return true;
}

bool matchesSession(const SensorMainWindow &window, bool camera)
{
#if DCTS_HAS_CAMERA
    auto *session = window.session();
    auto *video = window.findChild<RtspCameraPage *>();
    auto *points = window.findChild<RvPointCloudWidget *>();
    if (window.findChildren<RvSessionController *>().size() != int(camera)) return false;
    if (!camera) return !session && !window.depth() && !video && !points && !window.findChild<DepthSdkClient *>();
    return session && session->depthSdk() && session->depthSdk()->userStopped() &&
           window.depth() && window.depth()->sessionController() == session &&
           video && video->sessionController() == session && points;
#else
    return !camera && !window.session() && !window.depth();
#endif
}
} // namespace

int runWorkspaceModuleTests(LanguageManager &language, const QString &path)
{
    if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") != "1") return 3;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) return 3;
    QTextStream out(&file);
    bool passed = true;
    int mask = 0;
    const auto check = [&](const char *name, bool ok) {
        out << "WORKSPACE_" << mask << "_" << name << (ok ? " PASS" : " FAIL") << Qt::endl;
        passed &= ok;
    };
    const auto original = language.language();
    check("EDITION", availableDevices().toInt() == DCTS_MODULE_MASK);
    check("EMPTY_REJECTED", !SensorMainWindow::createForModules(&language, {}));
    check("UNKNOWN_REJECTED", !SensorMainWindow::createForModules(&language, Devices::fromInt(9)));
    QSettings settings;
    const auto initial = settings.value("workspace/state");
    for (mask = 1; mask <= 7; ++mask) {
#ifdef DCTS_INSTALLER_BUILD
        // Installed validation exercises the actual composition. Never turn a full
        // edition's test into an alternate runtime module selector.
        if (mask != DCTS_MODULE_MASK && (mask & DCTS_MODULE_MASK) == mask) continue;
#endif
        const auto devices = Devices::fromInt(mask);
        const bool camera = mask & 1, magnetic = mask & 2, glove = mask & 4;
        check("CONTACT_POLICY", bool(contactFactoryFor(devices)) == (camera && glove && supports(devices)));
        auto window = SensorMainWindow::createForModules(&language, devices);
        if ((mask & DCTS_MODULE_MASK) != mask) {
            check("UNAVAILABLE_REJECTED", !window);
            continue;
        }
        check("CREATED", bool(window));
        if (!window) continue;
        window->setAttribute(Qt::WA_DontShowOnScreen);
        window->show();
        window->startDevices();
        window->startDevices();
        settle();
        const auto ids = panelNames(devices);
        check("VIEW_ORDER", panelOrder(*window, ids));
        check("SHARED_SESSION_OR_NONE", matchesSession(*window, camera));
#if DCTS_HAS_MAGNETIC
        check("MAGNETIC_ONLY_IF_REQUESTED", bool(window->tactile()) == magnetic &&
              bool(window->findChild<TactileVisualizationWidget *>()) == magnetic);
#else
        check("MAGNETIC_ABSENT", !window->tactile());
#endif
        check("GLOVE_PANEL", bool(window->findChild<QDockWidget *>("tactileGloveDock")) == glove);
        check("DEVICE_MENU", bool(window->findChild<QAction *>("rvDeviceManagerAction")) == camera);
        check("MEASUREMENT_MENU", bool(window->findChild<QAction *>("measurementCaptureAction")) ==
              (camera && AppEdition::measurementCaptureEnabled()));
        auto *motion = window->findChild<QAction *>("motionDisplayAction");
        check("IMU_CALIBRATION_BOTH_EDITIONS",bool(window->findChild<QAction *>("motionFacesAction"))==camera);
        check("MOTION_POLICY", bool(motion) == camera &&
              bool(window->findChild<QAction *>("motionRecordingAction")) == (camera && !AppEdition::Customer));
        window->resetLayout();
        settle();
        check("SNAPSHOT", window->grab().save(path + QStringLiteral(".%1.png").arg(mask)));
        const auto *first = window->findChild<QDockWidget *>(ids.first());
        check("PRIMARY_VISIBLE", first && first->isVisible());
        if (camera) {
            auto *depth = window->findChild<QDockWidget *>("depthMapDock");
            auto *cloud = window->findChild<QDockWidget *>("pointCloudDock");
            auto *rgb = window->findChild<QDockWidget *>("rtspCameraDock");
            check("CAMERA_LAYOUT", depth && cloud && rgb && depth->isVisible() && rgb->isVisible() &&
                  window->tabifiedDockWidgets(depth).contains(cloud) && rgb->geometry().top() > depth->geometry().top());
        }
#if DCTS_HAS_GLOVE
        auto *hand = window->findChild<TactileGloveWidget *>();
        check("GLOVE_READER_IDLE_OR_ABSENT", glove ? hand && !hand->findChild<tactileGlove::GloveReader *>() : !hand);
        if (auto *dock = window->findChild<QDockWidget *>("tactileGloveDock")) {
            check("GLOVE_HIDDEN_ONLY_WHEN_TABBED", dock->isHidden() == magnetic);
            if (dock->isHidden()) dock->toggleViewAction()->trigger();
            settle();
            check("GLOVE_ACCESSIBLE", dock->isVisible() && hand && !hand->findChild<tactileGlove::GloveReader *>());
        }
#endif
#if DCTS_HAS_CAMERA && !defined(DCTS_CUSTOMER_BUILD)
        if (motion) {
            auto *session=window->session()->depthSdk()->motion();
            auto *level=window->findChild<QCheckBox *>("rvPointCloudAutoLevel");
            auto *record=window->findChild<QAction *>("motionRecordingAction");
            const auto hidden=[&] { return !motion->isVisible() && !motion->isEnabled() &&
                record && !record->isVisible() && !record->isEnabled() && level && level->isHidden() && !level->isEnabled(); };
            check("UNKNOWN_CAMERA_NO_IMU",hidden());
            CxwlDepthDeviceCapabilities caps{};
            caps.size=sizeof(caps); caps.rgb_count=caps.tof_count=1; caps.depth_modes=63;
            session->setDeviceCapabilities(caps); session->refresh();
            motion->trigger();
            check("BASE_CAMERA_NO_IMU",hidden() && !window->findChild<Motion::Window *>("motionWindow"));
            caps.imu_count=1; caps.imu_modes=63;
            session->setDeviceCapabilities(caps); session->refresh();
            check("IMU_CAMERA_TOOLS",motion->isVisible() && motion->isEnabled() && record && record->isVisible()
                  && record->isEnabled() && level && !level->isHidden() && level->isEnabled());
            motion->trigger();
            auto *instrument = window->findChild<Motion::Window *>("motionWindow");
            auto *playback=window->findChild<QAction *>("motionPlaybackAction");
            auto *capture=window->findChild<QPushButton *>("cameraRecordMotion");
            check("CAMERA_NO_DEMO_BUTTON",instrument && !instrument->findChild<QPushButton *>("motionDemo")
                  && capture && !capture->isHidden() && playback && playback->isEnabled());
            if (capture) capture->click();
            auto *liveTabs=instrument?instrument->findChild<QTabWidget *>("motionTabs"):nullptr;
            check("CAMERA_RECORDING_SHORTCUT",liveTabs && liveTabs->currentIndex()==2 && !instrument->player());
            if (playback) playback->trigger();
            auto *offline = window->findChild<Motion::Window *>("motionOfflineWindow");
            check("OFFLINE_ANALYSIS", offline && offline->findChild<QObject *>("motionReviewMode"));
            auto *tabs = offline ? offline->findChild<QTabWidget *>("motionTabs") : nullptr;
            auto *back=offline?offline->findChild<QPushButton *>("motionReturnToCamera"):nullptr;
            if (liveTabs) liveTabs->setCurrentIndex(0);
            if (back) back->click();
            check("PLAYBACK_RETURN_TO_LIVE",back && back->isVisible() && liveTabs && liveTabs->currentIndex()==2
                  && offline->session()!=instrument->session() && offline->player()->paused());
            if (tabs) tabs->setCurrentIndex(3);
            settle();
            auto *link = offline ? offline->findChild<QPushButton *>("motionGloveLink") : nullptr;
            check("CONTACT_LINK_ONLY_WITH_BOTH", tabs && tabs->currentIndex() == 3 &&
                  (glove ? link && link->isVisible() && !link->text().isEmpty() && !link->isEnabled() : !link));
            if (offline) offline->close();
            session->clearCapture(); session->refresh();
            check("DISCONNECT_HIDES_IMU",hidden() && instrument && !instrument->isVisible());
        }
#endif
        language.setLanguage(LanguageManager::Language::English, false);
        const QString english = first ? first->windowTitle() : QString();
        language.setLanguage(LanguageManager::Language::SimplifiedChinese, false);
        check("TRANSLATION", first && first->windowTitle() != english && panelOrder(*window, ids));
        language.setLanguage(original, false);
        window->resetLayout();
        settle();
        // Use a non-default dock location so restoring a default layout cannot
        // accidentally pass. Exercise both the preset action and automatic load.
        const QString prefix = mask == DCTS_EDITION_MASK ? "workspace/" :
                               QStringLiteral("workspace/modules/%1/").arg(mask);
        const auto movedId = camera ? QStringLiteral("rtspCameraDock") : ids.first();
        QPointer<QDockWidget> panel = window->findChild<QDockWidget *>(movedId);
        if (panel) window->addDockWidget(Qt::BottomDockWidgetArea, panel);
        settle();
        const auto preset = QStringLiteral("module-%1").arg(mask);
        settings.setValue(prefix + "presets/" + preset + "/state", window->saveState(1));
        settings.sync();
        window->resetLayout();
        settle();
        check("RESET", panel && window->dockWidgetArea(panel) != Qt::BottomDockWidgetArea);
        auto *presets = window->findChild<QMenu *>("layoutPresetMenu");
        if (presets) QMetaObject::invokeMethod(presets, "aboutToShow", Qt::DirectConnection);
        const bool isolated = presets && presets->actions().size() == 1 &&
                              presets->actions().first()->text() == preset;
        if (isolated) presets->actions().first()->trigger();
        settle();
        check("PRESET", isolated && panel && window->dockWidgetArea(panel) == Qt::BottomDockWidgetArea);
#if DCTS_HAS_CAMERA
        QPointer<RvSessionController> session = window->session();
#else
        QPointer<QObject> session;
#endif
        check("CLOSE", window->close());
        window.reset();
        settle();
        check("RELEASED", panel.isNull() && session.isNull());
        const auto state = settings.value(prefix + "state").toByteArray();
        check("PERSISTED", !state.isEmpty() && settings.contains(prefix + "geometry"));
        if (mask != DCTS_EDITION_MASK)
            check("FULL_SETTINGS_UNTOUCHED", settings.value("workspace/state") == initial);
        auto restored = SensorMainWindow::createForModules(&language, devices);
        if (!restored) { check("RECREATED", false); continue; }
        restored->setAttribute(Qt::WA_DontShowOnScreen);
        restored->show();
        settle();
        auto *moved = restored->findChild<QDockWidget *>(movedId);
        check("RESTORE", moved && restored->dockWidgetArea(moved) == Qt::BottomDockWidgetArea
              && panelOrder(*restored, ids) && matchesSession(*restored, camera));
        check("RECLOSE", restored->close());
        restored.reset();
        settle();
    }
    return passed ? 0 : 1;
}
