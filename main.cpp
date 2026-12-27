#include "SensorMainWindow.h"
#include "AppEdition.h"
#include "AppSettings.h"
#include "sensors/modules/DepthCameraModule.h"
#ifndef DCTS_CUSTOMER_BUILD
#include "sensors/modules/TactileGloveModule.h"
#endif
#include "LanguageManager.h"
#include "RuntimeDiscovery.h"
#include "UiStyle.h"

#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSettings>
#include <QTemporaryDir>
#include <cstring>
#include <memory>
#include <optional>

int runPortSmokeTests(SensorMainWindow &, LanguageManager &, const QString &);
int runTactile3DTests(const QString &);
int runTactileRenderSmoke(const QString &);
int runTactileSerialTests(const QString &);
int runTactileVisualizationTests(const QString &);
std::optional<int> runCameraValidation(const QStringList &arguments, const QString &directory);

using AppSettings::configurationDirectory;
using AppSettings::configureSettings;

namespace {
int writeEditionInfo(const QString &path)
{
    QJsonObject info { { "edition", QLatin1String(AppEdition::Name) }, { "version", AppEdition::version() } };
    if (!Workbench::DepthCameraModule::appendEditionInfo(info)) return 3;
    const auto bytes = QJsonDocument(info).toJson();
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit() ? 0 : 3;
}
} // namespace

int main(int argc, char **argv)
{
    if (const auto result = Workbench::DepthCameraModule::preflight(argc, argv)) return *result;
    if (argc > 1 && std::strcmp(argv[1], "--edition-info") == 0) {
        QCoreApplication app(argc, argv);
        const auto args = app.arguments();
        return args.size() == 3 ? writeEditionInfo(args[2]) : 3;
    }
    if (argc > 1 && std::strcmp(argv[1], "--import-settings") == 0) {
        QCoreApplication app(argc, argv);
        configureSettings(configurationDirectory(), true, true);
        return 0;
    }
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    UiStyle::install(app);
    app.setApplicationDisplayName(QStringLiteral("触想工作台"));
    app.setApplicationVersion(AppEdition::version());
    app.setWindowIcon(QIcon(QStringLiteral(":/branding/cx.ico")));
    const auto arguments = app.arguments();
    const QString flag = arguments.value(1), report = arguments.value(2);
    if (AppEdition::Customer && flag == "--motion-offline") return 3;
#ifndef DCTS_CUSTOMER_BUILD
    if (flag == "--motion-offline") {
        if (arguments.size() > 4) return 3;
        qputenv("RV_TEST_OFFLINE_ONLY", "1");
        configureSettings(configurationDirectory(), true);
        LanguageManager language;
        return Workbench::DepthCameraModule::runOffline(app, arguments, Workbench::contactFactoryFor());
    }
    if (flag == "--glove-offline" || flag == "--glove-only") {
        const bool offline = flag == "--glove-offline";
        if (arguments.size() > (offline ? 3 : 2)) return 3;
        if (offline) qputenv("RV_TEST_OFFLINE_ONLY", "1");
        configureSettings(configurationDirectory(), true);
        LanguageManager language;
        return Workbench::TactileGloveModule::runStandalone(app, offline, arguments);
    }
#endif
    const bool testing = !flag.isEmpty();
    std::unique_ptr<QTemporaryDir> temporary;
    if (testing) {
#ifdef DCTS_INSTALLER_BUILD
        const auto parent = QDir::tempPath() + "/DepthCameraAndTactileSensor";
#else
        const auto parent = RuntimeDiscovery::applicationRoot() + "/x64/validation";
#endif
        QDir().mkpath(parent);
        temporary = std::make_unique<QTemporaryDir>(parent + "/settings-XXXXXX");
        if (!temporary->isValid()) {
            qWarning() << "Cannot create isolated test settings:" << temporary->errorString();
            return 3;
        }
        if (const auto result = runCameraValidation(arguments, temporary->path())) return *result;
    }
    configureSettings(testing ? temporary->path() : configurationDirectory(),
                      !testing || flag == "--port-ui-smoke-test");
    LanguageManager language;
#ifndef DCTS_INSTALLER_BUILD
    if (flag == "--workspace-modules-test") {
        if (arguments.size() != 3 || report.isEmpty() || qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") != "1")
            return 3;
        extern int runWorkspaceModuleTests(LanguageManager &, const QString &);
        return runWorkspaceModuleTests(language, report);
    }
#endif
    if (flag == "--tactile-3d-test") return runTactile3DTests(report);
    if (flag == "--tactile-render-test") return runTactileRenderSmoke(report);
    if (flag == "--tactile-serial-test") return runTactileSerialTests(report);
    if (flag == "--tactile-visualization-test" || flag == "--tactile-ui-smoke-test")
        return runTactileVisualizationTests(report);
    if (testing && flag != "--port-ui-smoke-test") return 3;
    SensorMainWindow window(&language);
    window.show();
    if (flag == "--port-ui-smoke-test") {
        const int result = runPortSmokeTests(window, language, report);
        QSettings user;
        user.setValue("tactile/display/arrowGain", 7);
        user.setValue("imageDisplay/rotationDegrees", 90);
        user.sync();
        configureSettings(temporary->path(), true);
        QSettings reopened;
        const bool preserved = reopened.value("tactile/display/arrowGain").toInt() == 7
            && reopened.value("imageDisplay/rotationDegrees").toInt() == 90;
        QFile output(report);
        if (output.open(QIODevice::Append | QIODevice::Text))
            output.write(preserved ? "FIRST_RUN_DEFAULTS_DO_NOT_OVERWRITE_USER PASS\n"
                                   : "FIRST_RUN_DEFAULTS_DO_NOT_OVERWRITE_USER FAIL\n");
        return result ? result : (preserved ? 0 : 1);
    }
    window.startDevices();
    app.setQuitOnLastWindowClosed(true);
    return app.exec();
}
