#include "MagneticTactileModule.h"
#include "../../TactileDockWidget.h"

#include <QMainWindow>
#include <QTimer>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dbt.h>
#include <algorithm>
#include <cstddef>
#endif

#include <CxwlTactile.h>
#include <QJsonObject>

namespace Workbench {
bool MagneticTactileModule::appendEditionInfo(QJsonObject &info)
{
    if (!tactile::sdkCompatible()) return false;
    info["tactile_sdk_version"] = QString::fromLatin1(Cxt_Version());
    info["tactile_sdk_abi"] = int(Cxt_AbiVersion());
    return true;
}

MagneticTactileModule::MagneticTactileModule(QMainWindow &window)
    : WorkspaceModule(window)
    , m_dock(new TactileDockWidget(&window))
{
}

MagneticTactileModule::~MagneticTactileModule()
{
    delete m_dock;
}

QList<Panel> MagneticTactileModule::panels() const
{
    return { { m_dock, Panel::Left } };
}

void MagneticTactileModule::retranslate()
{
    m_dock->setWindowTitle(tr("Magnetic tactile sensors"));
}

void MagneticTactileModule::start()
{
    m_dock->display()->connectDefaultSerial();
}

void MagneticTactileModule::stop()
{
    m_dock->display()->stop();
}

void MagneticTactileModule::handlePortEvent(const QByteArray &eventType, void *message)
{
#ifdef Q_OS_WIN
    if (eventType == "windows_generic_MSG") {
        const auto *event = static_cast<const MSG *>(message);
        if (event->message == WM_DEVICECHANGE && event->lParam
            && (event->wParam == DBT_DEVICEARRIVAL || event->wParam == DBT_DEVICEREMOVECOMPLETE)) {
            const auto *header = reinterpret_cast<const DEV_BROADCAST_HDR *>(event->lParam);
            constexpr auto nameOffset = offsetof(DEV_BROADCAST_PORT_W, dbcp_name);
            if (header->dbch_devicetype == DBT_DEVTYP_PORT && header->dbch_size >= nameOffset + sizeof(wchar_t)) {
                const auto *data = reinterpret_cast<const DEV_BROADCAST_PORT_W *>(header);
                const auto *first = data->dbcp_name;
                const auto *end = first + (header->dbch_size - nameOffset) / sizeof(wchar_t);
                const auto port = QString::fromWCharArray(first, std::find(first, end, L'\0') - first);
                const bool arrived = event->wParam == DBT_DEVICEARRIVAL;
                // Keep serial enumeration and session changes out of the Windows callback.
                auto *display = m_dock->display();
                QTimer::singleShot(0, display,
                                   [display, port, arrived] { display->serialPortChanged(port, arrived); });
            }
        }
    }
#endif
}
} // namespace Workbench
