#include "AppSettings.h"
#include "AppEdition.h"
#include "RuntimeDiscovery.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>

namespace AppSettings {
QString configurationDirectory()
{
    if (AppEdition::Customer)
        return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
            + "/DepthCameraAndTactileSensorCustomer/config";
#ifdef DCTS_INSTALLER_BUILD
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + "/DepthCameraAndTactileSensor/config";
#else
    return RuntimeDiscovery::applicationRoot() + "/config";
#endif
}

void configureSettings(const QString &directory, bool seedDefaults, bool importOriginal)
{
    QDir().mkpath(directory);
    QCoreApplication::setOrganizationName("DepthCameraAndTactileSensor");
    QCoreApplication::setApplicationName("DepthCameraAndTactileSensor");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory + "/preferences");
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, directory + "/preferences");
    qputenv("DCTS_DEVICE_STORE_PATH", QFile::encodeName(directory + "/devices.json"));
    QSettings current;
    if (!current.value("application/imported", false).toBool()) {
        const auto allowed = [](const QString &key) {
            return key.startsWith("camera/") || key.startsWith("depth/") || key.startsWith("tactile/")
                || key.startsWith("rendering/") || key.startsWith("imageDisplay/") || key.startsWith("rvDepth/")
                || key.startsWith("dtof/") || key.startsWith("rvDevices/") || key == "ui/language";
        };
        if (importOriginal) {
            QSettings native(QSettings::NativeFormat, QSettings::UserScope, "DexterousHandDemo",
                             "DexterousHandVisualization");
            for (const auto &key : native.allKeys())
                if (allowed(key)) current.setValue(key, native.value(key));
            QSettings previous(directory + "/original-display-settings.ini", QSettings::IniFormat);
            for (const auto &key : previous.allKeys())
                if (allowed(key)) current.setValue(key, previous.value(key));
        }
        if (seedDefaults) {
            const QSettings defaults(":/config/first-run-settings.ini", QSettings::IniFormat);
            if (!current.contains("depth/imagingScheme"))
                current.setValue("depth/imagingScheme", AppEdition::imagingSchemes().constFirst());
            for (const auto &key : defaults.allKeys())
                if (!current.contains(key)) current.setValue(key, defaults.value(key));
        }
#ifdef DCTS_INSTALLER_BUILD
        current.setValue("ui/language", "zh_CN");
#endif
        current.setValue("application/imported", true);
        current.sync();
    }
}
} // namespace AppSettings
