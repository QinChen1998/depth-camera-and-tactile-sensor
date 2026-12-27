#include "SensorMainWindow.h"
#include "LanguageManager.h"
#include "RenderingSettings.h"
#if DCTS_HAS_CAMERA
#include "sensors/modules/DepthCameraModule.h"
#endif
#if DCTS_HAS_MAGNETIC
#include "sensors/modules/MagneticTactileModule.h"
#endif
#if DCTS_HAS_GLOVE
#include "sensors/modules/TactileGloveModule.h"
#endif

#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QDockWidget>
#include <QInputDialog>
#include <QLabel>
#include <QMenuBar>
#include <QSettings>
#include <QVBoxLayout>

using namespace Workbench;

bool SensorMainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#if DCTS_HAS_MAGNETIC
    if (m_magnetic && !m_closing) m_magnetic->handlePortEvent(eventType, message);
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

SensorMainWindow::SensorMainWindow(LanguageManager *language, QWidget *parent)
    : SensorMainWindow(language, availableDevices(), parent)
{
}

std::unique_ptr<SensorMainWindow> SensorMainWindow::createForModules(LanguageManager *language, Devices devices)
{
    if (!language || !supports(devices)) return {};
    return std::unique_ptr<SensorMainWindow>(new SensorMainWindow(language, devices, nullptr));
}

void SensorMainWindow::createModules(Devices devices)
{
#if DCTS_HAS_MAGNETIC
    if (devices.testFlag(Device::MagneticTactile)) {
        auto magnetic = std::make_unique<MagneticTactileModule>(*this);
        m_magnetic = magnetic.get();
        m_modules.push_back(std::move(magnetic));
    }
#endif
    // Keep keyboard focus order (magnetic, camera, glove) independent of
    // the View menu order (magnetic, glove, camera).
#if DCTS_HAS_CAMERA
    std::unique_ptr<DepthCameraModule> camera;
    if (devices.testFlag(Device::DepthCamera)) {
        camera = std::make_unique<DepthCameraModule>(*this, contactFactoryFor(devices));
        m_camera = camera.get();
    }
#endif
#if DCTS_HAS_GLOVE
    if (devices.testFlag(Device::TactileGlove)) m_modules.push_back(std::make_unique<TactileGloveModule>(*this));
#endif
#if DCTS_HAS_CAMERA
    if (camera) m_modules.push_back(std::move(camera));
#endif
    for (const auto &module : m_modules)
        m_panels.append(module->panels());
    for (const auto &panel : m_panels)
        panel.dock->setAllowedAreas(Qt::AllDockWidgetAreas);
}

SensorMainWindow::SensorMainWindow(LanguageManager *language, Devices devices, QWidget *parent)
    : QMainWindow(parent)
    , m_language(language)
{
    setObjectName("sensorMainWindow");
    setDockNestingEnabled(true);
    setDockOptions(AllowNestedDocks | AllowTabbedDocks | AnimatedDocks);
    auto *center = new QWidget(this);
    center->setMaximumSize(0, 0);
    setCentralWidget(center);
    // Existing installations keep using workspace/{geometry,state,presets}.
    if (devices.toInt() != DCTS_EDITION_MASK) m_workspace += QStringLiteral("modules/%1/").arg(devices.toInt());
    createModules(devices);

    m_file = menuBar()->addMenu(QString());
    m_file->setObjectName("fileMenu");
    m_view = menuBar()->addMenu(QString());
    m_view->setObjectName("viewMenu");
    m_settings = menuBar()->addMenu(QString());
    m_settings->setObjectName("settingsMenu");
    for (const auto &panel : m_panels)
        m_view->addAction(panel.dock->toggleViewAction());
    for (const auto &module : m_modules)
        module->addActions(*m_file, *m_view, *m_settings);
    m_exit = m_file->addAction(QString());
    connect(m_exit, &QAction::triggered, this, &QWidget::close);
    m_view->addSeparator();
    m_reset = m_view->addAction(QString());
    m_reset->setObjectName("resetLayoutAction");
    connect(m_reset, &QAction::triggered, this, &SensorMainWindow::resetLayout);
    m_presets = m_view->addMenu(QString());
    m_presets->setObjectName("layoutPresetMenu");
    connect(m_presets, &QMenu::aboutToShow, this, &SensorMainWindow::refreshPresets);
    m_savePreset = m_view->addAction(QString());
    connect(m_savePreset, &QAction::triggered, this, &SensorMainWindow::savePreset);
    m_deletePreset = m_view->addAction(QString());
    connect(m_deletePreset, &QAction::triggered, this, [this] {
        QSettings settings;
        settings.beginGroup(m_workspace + "presets");
        const auto names = settings.childGroups();
        bool ok = false;
        const auto name
            = QInputDialog::getItem(this, tr("Delete layout"), tr("Layout name:"), names, 0, false, &ok);
        if (ok && !name.isEmpty()) settings.remove(name);
    });
    m_rendering = m_settings->addMenu(QString());
    m_rendering->setObjectName("renderModeMenu");
    auto *renderGroup = new QActionGroup(this);
    renderGroup->setExclusive(true);
    m_standard = m_rendering->addAction(QString());
    m_standard->setObjectName("actionRenderStandard");
    m_smooth = m_rendering->addAction(QString());
    m_smooth->setObjectName("actionRenderSmooth");
    for (auto *action : { m_standard, m_smooth }) {
        action->setCheckable(true);
        renderGroup->addAction(action);
    }
    auto *render = RenderingSettings::instance();
    const auto syncRendering = [this, render] {
        m_standard->setChecked(!render->lowCostRendering());
        m_smooth->setChecked(render->lowCostRendering());
    };
    connect(render, &RenderingSettings::lowCostRenderingChanged, this, syncRendering);
    syncRendering();
    connect(m_standard, &QAction::triggered, render, [render] { render->setLowCostRendering(false); });
    connect(m_smooth, &QAction::triggered, render, [render] { render->setLowCostRendering(true); });
    m_languages = m_settings->addMenu(QString());
    m_languages->setObjectName("languageMenu");
    auto *languageGroup = new QActionGroup(this);
    languageGroup->setExclusive(true);
    m_english = m_languages->addAction(QString());
    m_chinese = m_languages->addAction(QString());
    for (auto *action : { m_english, m_chinese }) {
        action->setCheckable(true);
        languageGroup->addAction(action);
    }
    connect(m_english, &QAction::triggered, this,
            [this] { m_language->setLanguage(LanguageManager::Language::English); });
    connect(m_chinese, &QAction::triggered, this,
            [this] { m_language->setLanguage(LanguageManager::Language::SimplifiedChinese); });
    m_about = menuBar()->addAction(QString(), this, &SensorMainWindow::showAbout);
    m_about->setObjectName("aboutAction");
    connect(m_language, &LanguageManager::languageChanged, this, [this] { retranslate(); });
    resize(1680, 1040);
    resetLayout();
    QSettings settings;
    if (settings.contains(m_workspace + "geometry"))
        restoreGeometry(settings.value(m_workspace + "geometry").toByteArray());
    if (settings.contains(m_workspace + "state"))
        restoreState(settings.value(m_workspace + "state").toByteArray(), 1);
    layoutRestored();
    retranslate();
}

void SensorMainWindow::showAbout()
{
    auto *dialog = new QDialog(this, Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("About"));

    auto *logo = new QLabel(dialog);
    logo->setPixmap(windowIcon().pixmap(QSize(112, 112), dialog->devicePixelRatioF()));
    auto *name = new QLabel(QApplication::applicationDisplayName(), dialog);
    auto *version = new QLabel(
        QStringLiteral("v%1 · %2").arg(QApplication::applicationVersion(), AppEdition::label()), dialog);

    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(32, 24, 32, 24);
    layout->setSizeConstraint(QLayout::SetFixedSize);
    layout->addWidget(logo, 0, Qt::AlignHCenter);
    layout->addWidget(name, 0, Qt::AlignHCenter);
    layout->addWidget(version, 0, Qt::AlignHCenter);
    dialog->open();
}

RvSessionController *SensorMainWindow::session() const
{
#if DCTS_HAS_CAMERA
    return m_camera ? m_camera->session() : nullptr;
#else
    return nullptr;
#endif
}

DepthMapWidget *SensorMainWindow::depth() const
{
#if DCTS_HAS_CAMERA
    return m_camera ? m_camera->depth() : nullptr;
#else
    return nullptr;
#endif
}

TactileDockWidget *SensorMainWindow::tactile() const
{
#if DCTS_HAS_MAGNETIC
    return m_magnetic ? m_magnetic->dock() : nullptr;
#else
    return nullptr;
#endif
}

void SensorMainWindow::offerUsbSetup(const QJsonObject &status)
{
#if DCTS_HAS_CAMERA
    if (m_camera && !m_closing) m_camera->offerUsbSetup(status);
#else
    Q_UNUSED(status)
#endif
}

void SensorMainWindow::startDevices()
{
    if (m_started || m_closing || qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1") return;
    m_started = true;
    for (const auto &module : m_modules)
        module->start();
}

void SensorMainWindow::stopDevices()
{
    if (m_stopped) return;
    m_stopped = true;
    for (const auto &module : m_modules)
        module->stop();
}

SensorMainWindow::~SensorMainWindow()
{
    m_closing = true;
    stopDevices();
    // Release consumers of optional services before their providers.
    m_camera = nullptr;
    m_magnetic = nullptr;
    while (!m_modules.empty())
        m_modules.pop_back();
}

void SensorMainWindow::layoutRestored()
{
    for (const auto &module : m_modules)
        module->layoutRestored();
}

void SensorMainWindow::resetLayout()
{
    QDockWidget *left = nullptr, *top = nullptr, *bottom = nullptr;
    for (const auto &panel : m_panels) {
        removeDockWidget(panel.dock);
        panel.dock->setFloating(false);
        if (panel.position == Panel::Left && !left) left = panel.dock;
        if (panel.position == Panel::RightTop && !top) top = panel.dock;
        if (panel.position == Panel::RightBottom && !bottom) bottom = panel.dock;
    }
    // A lone panel always owns its column, even if normally a hidden tab.
    for (const auto &panel : m_panels) {
        if (panel.position != Panel::Left) continue;
        addDockWidget(Qt::LeftDockWidgetArea, panel.dock);
        if (panel.dock != left) {
            tabifyDockWidget(left, panel.dock);
            if (panel.hideWhenTabbed) panel.dock->hide();
            left->raise();
        }
    }
    if (top) addDockWidget(Qt::RightDockWidgetArea, top);
    if (bottom) {
        if (top)
            splitDockWidget(top, bottom, Qt::Vertical);
        else
            addDockWidget(Qt::RightDockWidgetArea, bottom);
    }
    for (const auto &panel : m_panels) {
        if (panel.position == Panel::RightTop && panel.dock != top) tabifyDockWidget(top, panel.dock);
        if (panel.position == Panel::RightBottom && panel.dock != bottom) tabifyDockWidget(bottom, panel.dock);
    }
    for (const auto &panel : m_panels)
        if (panel.dock == left || !panel.hideWhenTabbed) panel.dock->show();
    if (top) top->raise();
    if (left && top) resizeDocks({ left, top }, { 780, 880 }, Qt::Horizontal);
    if (top && bottom) resizeDocks({ top, bottom }, { 480, 480 }, Qt::Vertical);
    layoutRestored();
}

void SensorMainWindow::saveLayout()
{
    QSettings settings;
    settings.setValue(m_workspace + "geometry", saveGeometry());
    settings.setValue(m_workspace + "state", saveState(1));
    settings.sync();
}

void SensorMainWindow::refreshPresets()
{
    m_presets->clear();
    QSettings settings;
    settings.beginGroup(m_workspace + "presets");
    const auto names = settings.childGroups();
    m_deletePreset->setEnabled(!names.isEmpty());
    for (const auto &name : names) {
        const auto state = settings.value(name + "/state").toByteArray();
        auto *action = m_presets->addAction(name);
        connect(action, &QAction::triggered, this, [this, state] {
            restoreState(state, 1);
            layoutRestored();
        });
    }
    if (names.isEmpty()) m_presets->addAction(tr("No saved layouts"))->setEnabled(false);
}

void SensorMainWindow::savePreset()
{
    bool ok = false;
    const auto name
        = QInputDialog::getText(this, tr("Save layout"), tr("Layout name:"), QLineEdit::Normal, {}, &ok).trimmed();
    if (ok && !name.isEmpty() && !name.contains('/') && !name.contains('\\')) {
        QSettings settings;
        settings.setValue(m_workspace + "presets/" + name + "/state", saveState(1));
    }
}

void SensorMainWindow::closeEvent(QCloseEvent *event)
{
    event->ignore();
    m_closing = true;
    for (const auto &module : m_modules)
        if (!module->prepareClose()) return;
    saveLayout();
    stopDevices();
    event->accept();
}

void SensorMainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) retranslate();
}

void SensorMainWindow::retranslate()
{
    setWindowTitle(QApplication::applicationDisplayName() + QStringLiteral("（%1）").arg(AppEdition::label()));
    m_file->setTitle(tr("File"));
    m_exit->setText(tr("Exit"));
    m_view->setTitle(tr("View"));
    m_reset->setText(tr("Reset layout"));
    m_presets->setTitle(tr("Layout Presets"));
    m_savePreset->setText(tr("Save layout..."));
    m_deletePreset->setText(tr("Delete layout..."));
    m_settings->setTitle(tr("Settings"));
    m_rendering->setTitle(tr("Rendering Mode"));
    m_standard->setText(tr("Standard Mode"));
    m_smooth->setText(tr("Smooth Mode"));
    m_languages->setTitle(tr("Language"));
    m_english->setText(tr("English"));
    m_chinese->setText(tr("Simplified Chinese"));
    m_about->setText(tr("About"));
    m_english->setChecked(m_language->language() == LanguageManager::Language::English);
    m_chinese->setChecked(m_language->language() == LanguageManager::Language::SimplifiedChinese);
    for (const auto &module : m_modules)
        module->retranslate();
    for (const auto &panel : m_panels)
        panel.dock->toggleViewAction()->setText(panel.dock->windowTitle());
}
