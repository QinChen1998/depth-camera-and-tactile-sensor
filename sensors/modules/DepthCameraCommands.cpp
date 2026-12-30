#include "DepthCameraModule.h"
#include "../RvDepthDiagnostic.h"
#include <DepthSdk.h>
#include <QJsonArray>
#include <QJsonObject>
#include <cstring>

int runRvAssistDepthTests(const QString &reportPath);
#ifndef DCTS_CUSTOMER_BUILD
int runRvUniDepthWorker(const QString &root, const QString &token);
#ifndef DCTS_INSTALLER_BUILD
int runDepthorOfflineTest(const QString &report,const QStringList &folders);
#endif
#endif

namespace Workbench {
// The worker must be dispatched before the UI or any settings are initialized.
std::optional<int> DepthCameraModule::preflight(int &argc, char **argv)
{
#ifndef DCTS_CUSTOMER_BUILD
#ifndef DCTS_INSTALLER_BUILD
    // File-only path. Return before constructing a window, session or SDK manager.
    if (argc > 1 && std::strcmp(argv[1], "--depthor-offline-test") == 0) {
        QCoreApplication app(argc, argv);
        const auto args=app.arguments();
        if (args.size()<3 || args[2].isEmpty() || qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")!="1") return 3;
        return ::runDepthorOfflineTest(args[2],args.mid(3));
    }
#endif
    if (argc > 1 && std::strcmp(argv[1], "--rv-unidepth-worker") == 0) {
        QCoreApplication app(argc, argv);
        const auto args = app.arguments();
        return args.size() == 4 ? runRvUniDepthWorker(args[2], args[3]) : 3;
    }
#endif
    if (AppEdition::imagingSchemes().isEmpty()) {
        qWarning("The application edition has no imaging schemes.");
        return 3;
    }
    if (argc > 1 && std::strcmp(argv[1], "--rv-assist-path-test") == 0) {
        QCoreApplication app(argc, argv);
        const auto args = app.arguments();
        if (AppEdition::Customer || args.size() != 3 || qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") != "1")
            return 3;
        return runRvAssistDepthTests(args[2]);
    }
    if (argc > 1 && std::strcmp(argv[1], "--rv-depth-diagnostic-replay") == 0) {
        QCoreApplication app(argc, argv);
        const auto args = app.arguments();
        if (AppEdition::Customer || args.size() < 4) return 3;
        return RvDepthDiagnostic::replay(args[2], args[3], args.value(4));
    }
    return std::nullopt;
}

bool DepthCameraModule::appendEditionInfo(QJsonObject &info)
{
    const auto &schemes = AppEdition::imagingSchemes();
    CxwlDepthVersionInfo sdk {};
    sdk.size = sizeof(sdk);
    if (schemes.isEmpty() || CxwlDepth_AbiVersion() != CXWL_DEPTH_ABI_VERSION
        || CxwlDepth_GetVersionInfo(&sdk) != CXWL_DEPTH_OK)
        return false;
    info["sdk_version"] = QString::fromUtf8(sdk.version_utf8);
    info["sdk_abi"] = int(sdk.abi_version);
    info["imaging_schemes"] = QJsonArray::fromStringList(schemes);
    info["default_imaging_scheme"] = schemes.constFirst();
    info["measurement_capture"] = AppEdition::measurementCaptureEnabled();
    return true;
}
} // namespace Workbench
