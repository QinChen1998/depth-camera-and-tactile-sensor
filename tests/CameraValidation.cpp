#include "../AppEdition.h"
#include "../AppSettings.h"
#include "../LanguageManager.h"
#include "../SensorMainWindow.h"
#include "../sensors/DepthSdkClient.h"
#include "../sensors/RvDeviceStore.h"
#include "../sensors/RvDtofCandidates.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QSet>
#include <optional>

int runRvAssistRecoveryTests(const QString &);
int runRvTunerTests(const QString &);
int runLiveValidation(SensorMainWindow &, const QString &, int);
int runImagingSwitchValidation(SensorMainWindow &, const QString &);
int runPointCloudLiveValidation(SensorMainWindow &, const QString &);
int runMeasurementLiveValidation(SensorMainWindow &, const QString &);
int runBenefitPreviewValidation(SensorMainWindow &, const QString &);
int runHostAssistLiveValidation(SensorMainWindow &, const QString &);
int runHostThermalLiveValidation(SensorMainWindow &, const QString &);
int runUsbEnrollmentLiveValidation(SensorMainWindow &, const QString &);

// A recognized command always returns a result, including refusal. An
// unrecognized command belongs to the workbench or another device.
std::optional<int> runCameraValidation(const QStringList &arguments, const QString &directory)
{
    const QString flag = arguments.value(1), report = arguments.value(2);
    const bool fusionLive = flag == "--fusion640-live-validation";
    const bool fusionPath = flag == "--fusion640-path-test";
    const bool motionLive = flag == "--motion-live-validation";
    const bool motionReplay = flag == "--motion-replay-test";
#if defined(DCTS_CUSTOMER_BUILD) || defined(DCTS_INSTALLER_BUILD)
    if (motionLive || motionReplay || fusionLive || fusionPath) return 3;
#else
    if ((motionLive || motionReplay || fusionLive || fusionPath) && (arguments.size() != 3 || report.isEmpty())) return 3;
    if ((motionReplay || fusionPath) && qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") != "1") return 3;
#endif
    const bool benefitLive = flag == "--benefit-live-validation";
    if (benefitLive && AppEdition::Customer) return 3;
    const bool hostAssistLive = flag == "--host-assist-live-validation";
    const bool hostThermalLive = flag == "--host-thermal-live-validation";
    const bool usbEnrollmentLive = flag == "--usb-enrollment-live-validation";
    const bool imagingSwitchLive = flag == "--imaging-switch-validation";
    const bool pointCloudLive = flag == "--point-cloud-live-validation";
    const bool measurementLive = flag == "--measurement-live-validation";
    if ((AppEdition::Customer && (hostAssistLive || hostThermalLive))
        || (measurementLive && !AppEdition::measurementCaptureEnabled()))
        return 3;
    const bool live = fusionLive || motionLive || benefitLive || usbEnrollmentLive || hostAssistLive || hostThermalLive
        || imagingSwitchLive || pointCloudLive || measurementLive || flag == "--live-validation";
    if (live
        && (qEnvironmentVariable("DCTS_LIVE_ENABLE") != "1" || qEnvironmentVariable("DCTS_LIVE_SERIAL").isEmpty()
            || (!benefitLive && !usbEnrollmentLive && !hostAssistLive && !hostThermalLive
                && qEnvironmentVariable("DCTS_ALLOW_SAVED_TOF_SWITCH") != "1")
            || qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1")) {
        qWarning("Live validation requires explicit enablement, a device identity, and the applicable mode-switch "
                 "authorization.");
        return 3;
    }

    if (!live && !motionReplay && !fusionPath && flag != "--rv-assist-recovery-test" && flag != "--rv-tuner-test"
        && flag != "--rv-usb-enrollment-test")
        return std::nullopt;

    if (live && (!benefitLive || qEnvironmentVariable("DCTS_ALLOW_SAVED_TOF_SWITCH") == "1")) {
        qputenv("CXWL_DEPTH_USB_SERIAL", qgetenv("DCTS_LIVE_SERIAL"));
        // Explicitly gated live tests may read an existing development profile
        // while keeping installed user settings and credentials untouched.
        const auto source = qEnvironmentVariable("DCTS_LIVE_CONFIG_SOURCE", AppSettings::configurationDirectory());
        const auto preferences = "/preferences/DepthCameraAndTactileSensor/DepthCameraAndTactileSensor.ini";
        QDir().mkpath(directory + "/preferences/DepthCameraAndTactileSensor");
        const bool freshUsb = usbEnrollmentLive && qEnvironmentVariable("DCTS_USB_TEST_NEW") == "1";
        const auto registry = motionLive
            ? qEnvironmentVariable("DCTS_MOTION_LIVE_REGISTRY", source + "/devices.json")
            : source + "/devices.json";
        if ((!freshUsb && !QFile::copy(registry, directory + "/devices.json"))
            || (QFile::exists(source + preferences)
                && !QFile::copy(source + preferences, directory + preferences))) {
            qWarning("Cannot copy the existing configuration into isolated live-test settings.");
            return 3;
        }
        if (!usbEnrollmentLive) {
            RvDeviceStore store(directory + "/devices.json");
            QString selected;
            for (const auto &device : store.profiles()) {
                if (device.serial != qEnvironmentVariable("DCTS_LIVE_SERIAL")) continue;
                if ((motionLive || fusionLive) && !selected.isEmpty()) return 3;
                selected = device.id;
                if ((motionLive || fusionLive) && !device.serviceInstance.isEmpty()) {
                    // Mirror only this camera's optional SDK mount record. The
                    // SDK validates the binding and prefers device declarations.
                    const auto binding = QCryptographicHash::hash(device.serial.toUtf8() + '\0'
                                                                      + "usb-v2:" + device.serviceInstance.toUtf8(),
                                                                  QCryptographicHash::Sha256)
                                             .toHex();
                    const auto suffix = ".mounts/" + QString::fromLatin1(binding) + ".json";
                    const QFileInfo mount(registry + suffix);
                    if (mount.exists()
                        && (mount.isSymLink() || !mount.isFile() || mount.size() > 4096
                            || !QDir().mkpath(directory + "/devices.json.mounts")
                            || !QFile::copy(mount.filePath(), directory + "/devices.json" + suffix)))
                        return 3;
                }
            }
            if (selected.isEmpty()) {
                qWarning("The requested device was not found in the registered live-test profiles.");
                return 3;
            }
            store.save(store.profiles(), selected);
        }
    }
    AppSettings::configureSettings(directory, false);
    // Native-frame checks observe the independent tofFrameReady path.
    // The separate motion validation owns SYN1. Only change the isolated test INI.
    if (measurementLive || imagingSwitchLive || pointCloudLive || usbEnrollmentLive || flag == "--live-validation")
        QSettings().setValue("motion/syncRgbHz", 0);
    if (usbEnrollmentLive) QSettings().setValue("depth/imagingScheme", AppEdition::imagingSchemes().constFirst());
    if (imagingSwitchLive && !AppEdition::Customer && qEnvironmentVariable("DCTS_LIVE_NATIVE_SENSOR") == "1")
        QSettings().setValue("depth/imagingScheme", QLatin1String(RvDtofCandidates::SensorDepthPresets[0].id));
    LanguageManager language;
#if !defined(DCTS_CUSTOMER_BUILD) && !defined(DCTS_INSTALLER_BUILD)
    if (fusionLive || fusionPath) {
        extern int runFusion640Validation(const QString &, bool);
        return runFusion640Validation(report, fusionLive);
    }
    // The motion checks use an isolated session, without starting other peripherals.
    if (motionLive || motionReplay) {
        extern int runMotionValidation(const QString &, bool);
        return runMotionValidation(report, motionLive);
    }
#endif
    if (flag == "--rv-assist-recovery-test") return runRvAssistRecoveryTests(report);
    if (flag == "--rv-tuner-test") return runRvTunerTests(report);
    if (flag == "--rv-usb-enrollment-test") {
        if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") != "1") return 3;
        CxwlDepthVersionInfo version {};
        version.size = sizeof(version);
        CxwlDepthCapabilities caps {};
        caps.size = sizeof(caps);
        const bool currentAbi = CxwlDepth_AbiVersion() == 3 && CxwlDepth_GetVersionInfo(&version) == CXWL_DEPTH_OK
            && QByteArray(version.version_utf8) == "3.4.0" && version.abi_version == 3
            && version.major == 3 && version.minor == 4 && version.patch == 0;
        const bool quality = currentAbi && CxwlDepth_GetCapabilities(&caps) == CXWL_DEPTH_OK && caps.mode_count == 6
            && caps.depth_width == 48 && caps.depth_height == 32 && caps.video_width == 2304
            && caps.video_height == 1296 && caps.has_snr && caps.has_valid_mask && caps.max_sessions == 1
            && caps.depth_pixel_format == CXWL_DEPTH_PIXEL_F32_LE && caps.video_pixel_format == CXWL_DEPTH_PIXEL_RGB8
            && !caps.synchronized_rgb_depth;
        QSet<int> modes;
        if (quality) for (const auto mode : caps.modes) {
            const auto candidate = RvDtofCandidates::modeForSdkMode(mode);
            if (candidate >= 0 && RvDtofCandidates::sdkMode(candidate) == mode) modes.insert(candidate);
        }
        RvDeviceProfile fixture;
        fixture.id = QStringLiteral("direct-test");
        fixture.name = QStringLiteral("USB direct test");
        fixture.serial = QStringLiteral("0123456789abcdef");
        fixture.host = QStringLiteral("172.32.0.93");
        fixture.serviceInstance = QString(32, QLatin1Char('a'));
        const auto fixtureData = fixture.json();
        const auto loaded = RvDeviceProfile::fromJson(fixtureData);
        bool rejected = false;
        try {
            auto invalid = fixtureData;
            invalid["service_instance"] = "wrong";
            RvDeviceProfile::fromJson(invalid);
        } catch (const std::exception &) {
            rejected = true;
        }
        DepthSdkClient sdk(RvDeviceStore::defaultPath());
        bool enumerated = false;
        const bool empty = sdk.savedDevices(&enumerated).isEmpty() && enumerated;
        QJsonObject row{{"public_sn","EXAMPLE"},{"device_id","example-id"},{"model","test model"},
                        {"verified",true},{"selectable",true},{"active",false},{"status","ready"}};
        const auto options=[](const QJsonArray &devices) {
            return DepthSdkClient::selectableProducts({{"scan_id","example-scan"},{"devices",devices}});
        };
        const auto products=options({row});
        bool rejectedProduct=options({row,row}).isEmpty()
            && DepthSdkClient::selectableProducts({{"devices",QJsonArray{row}}}).isEmpty();
        for (const auto &status:{"in_use","conflict","unverified","legacy_cx2"}) {
            auto invalid=row; invalid["status"]=status;
            rejectedProduct &= options({invalid}).isEmpty();
        }
        for (const auto &field:{"verified","selectable","active","device_id","model","public_sn"}) {
            auto invalid=row; invalid.remove(field);
            rejectedProduct &= options({invalid}).isEmpty();
        }
        for (const auto &field : {"device_id","model","public_sn"}) {
            auto invalid = row;
            invalid[field] = row[field].toString() + QChar::Null + QStringLiteral("suffix");
            rejectedProduct &= options({invalid}).isEmpty();
        }
        QList<DepthSdkClient::Product> offline;
        const QJsonObject checks { { "SDK_3_4_0_ABI_3", currentAbi },
                                   { "SDK_SIX_MODES_AND_QUALITY", quality && modes.size() == 6 },
                                   { "SDK_USB_ABI_1", CXWL_USB_ABI_VERSION == 1 && sizeof(CxwlDepthUsbDevice) == 128 },
                                   { "SDK_DIRECT_PROFILE_ROUND_TRIP",
                                     loaded.json() == fixtureData && loaded.fingerprint().startsWith("SHA256:") },
                                   { "SDK_MALFORMED_DIRECT_PROFILE_REJECTED", rejected },
                                   { "SDK_EMPTY_DEVICE_STORE", sdk.available() && empty },
                                   { "SDK_VERIFIED_PRODUCT", products.size()==1
                                     && products[0].serial=="EXAMPLE" && products[0].scan=="example-scan"
                                     && products[0].id=="example-id" && products[0].model=="test model" },
                                   { "SDK_REJECT_AMBIGUOUS_OR_UNAVAILABLE_PRODUCT", rejectedProduct },
                                   { "SDK_OFFLINE_PRODUCT_SCAN_AND_SELECTION_DENIED",
                                     sdk.listProducts(offline)==CXWL_DEPTH_UNAVAILABLE && offline.isEmpty()
                                     && !products.isEmpty() && !sdk.selectProduct(products[0])
                                     && sdk.selectedProduct().id.isEmpty() && sdk.userStopped() },
                                   { "SDK_OFFLINE_USB_CONNECTION_DENIED",
                                     sdk.connectViaUsb() == CXWL_DEPTH_UNAVAILABLE && sdk.userStopped() } };
        QFile output(report);
        if (!output.open(QIODevice::WriteOnly | QIODevice::Text)) return 3;
        bool passed = true;
        for (auto it = checks.constBegin(); it != checks.constEnd(); ++it) {
            const bool ok = it.value().toBool();
            output.write(QByteArray(ok ? "PASS " : "FAIL ") + it.key().toUtf8() + "\n");
            passed &= ok;
        }
        return passed ? 0 : 1;
    }

    if (!live) return 3;
    SensorMainWindow window(&language);
    window.show();
    if (benefitLive) return runBenefitPreviewValidation(window, report);
    if (usbEnrollmentLive) return runUsbEnrollmentLiveValidation(window, report);
    if (hostAssistLive) return runHostAssistLiveValidation(window, report);
    if (hostThermalLive) return runHostThermalLiveValidation(window, report);
    if (imagingSwitchLive) return runImagingSwitchValidation(window, report);
    if (pointCloudLive) return runPointCloudLiveValidation(window, report);
    if (measurementLive) return runMeasurementLiveValidation(window, report);
    return runLiveValidation(window, report, 300);
}
