#pragma once

#include "../../AppEdition.h"
#include "../shared/ContactTimeline.h"
#include <QCoreApplication>
#include <QFlags>
#include <QList>

class QDockWidget;
class QMainWindow;
class QMenu;

namespace Workbench {
enum class Device { DepthCamera = 1, MagneticTactile = 2, TactileGlove = 4 };
Q_DECLARE_FLAGS(Devices, Device)
Q_DECLARE_OPERATORS_FOR_FLAGS(Devices)

constexpr Devices availableDevices()
{
    constexpr auto standard = Device::DepthCamera | Device::MagneticTactile;
    return AppEdition::Customer ? standard : standard | Device::TactileGlove;
}

constexpr bool supports(Devices devices)
{
    return devices != Devices{} && (devices & availableDevices()) == devices;
}

// The workbench supplies the optional link to the same set of entry points:
// embedded analysis, standalone replay and developer validation.
ContactFactory contactFactoryFor(Devices devices = availableDevices());

// A module describes its own panels. Only the workbench decides how to
// arrange panels from different modules in the same column.
struct Panel {
    enum Position { Left, RightTop, RightBottom };
    QDockWidget *dock;
    Position position;
    bool hideWhenTabbed = false;
};

// Owned by the window, not by the QObject tree. The module is the context
// for its queued signals and outlives all the widgets it creates.
class WorkspaceModule : public QObject {
    Q_DECLARE_TR_FUNCTIONS(SensorMainWindow)
public:
    explicit WorkspaceModule(QMainWindow &window) : m_window(window) {}
    virtual QList<Panel> panels() const = 0;
    virtual void addActions(QMenu &, QMenu &, QMenu &) {}
    virtual void retranslate() = 0;
    virtual void layoutRestored() {}
    virtual void start() {}
    // A busy module asks the window to retry close once its operation finishes.
    virtual bool prepareClose() { return true; }
    virtual void stop() {}

protected:
    QMainWindow &m_window;
};
} // namespace Workbench
