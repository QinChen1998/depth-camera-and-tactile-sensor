#include "TactileGloveModule.h"
#include "../TactileGloveWidget.h"

#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QMainWindow>

#include "../TactileGloveSdk.h"
#include <QJsonObject>

namespace Workbench {
bool TactileGloveModule::appendEditionInfo(QJsonObject &info)
{
    const auto version = tactileGlove::gloveSdkVersion();
    if (version.isEmpty()) return false;
    info["glove_sdk_version"] = version;
    info["glove_sdk_abi"] = int(CXG_ABI_VERSION);
    return true;
}

TactileGloveModule::TactileGloveModule(QMainWindow &window)
    : WorkspaceModule(window), m_dock(new QDockWidget(&window))
{
    m_dock->setObjectName("tactileGloveDock");
    m_dock->toggleViewAction()->setObjectName("tactileGloveAction");
    auto *glove = new TactileGloveWidget(m_dock);
    if (QApplication::arguments().size() == 1) glove->enableLiveCapture();
    m_dock->setWidget(glove);
    connect(m_dock, &QDockWidget::visibilityChanged, glove, [dock = m_dock, glove](bool visible) {
        glove->setRenderingActive(visible);
        if (!visible && dock->isHidden()) glove->closeLivePanel();
    });
    connect(m_dock->toggleViewAction(), &QAction::triggered, m_dock, [dock = m_dock](bool visible) {
        if (visible) dock->raise();
    });
}

TactileGloveModule::~TactileGloveModule()
{
    // The widget finalizes its reader, recording and pending export.
    delete m_dock;
}

QList<Panel> TactileGloveModule::panels() const
{
    return {{m_dock, Panel::Left, true}};
}

void TactileGloveModule::retranslate()
{
    m_dock->setWindowTitle(tr("Tactile Glove"));
}

int TactileGloveModule::runStandalone(QApplication &app, bool offline, const QStringList &arguments)
{
    TactileGloveWidget glove(nullptr, offline);
    if (!offline) glove.enableLiveCapture();
    glove.setWindowTitle(tr("Tactile Glove"));
    glove.resize(1160,820);
    app.setQuitOnLastWindowClosed(true);
    glove.show();
    if (offline && arguments.size() == 3) glove.playRecording(arguments.at(2));
    glove.setRenderingActive(true);
    return app.exec();
}
} // namespace Workbench
