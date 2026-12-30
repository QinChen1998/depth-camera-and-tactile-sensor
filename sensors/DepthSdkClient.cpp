#include "DepthSdkClient.h"
#include "RvDtofCandidates.h"
#include "RvCalibration.h"
#include "../AppEdition.h"
#include <QSettings>
#include <QCoreApplication>
#include <QtConcurrent/QtConcurrentRun>
#include <QEventLoop>
#include <QJsonDocument>
#include <QSet>
#include <QDir>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <QString>
#include <climits>
#include <cstring>
#include <memory>
#include <utility>

namespace {
constexpr auto Offline = "RV_TEST_OFFLINE_ONLY";
constexpr auto UsbSerial = "CXWL_DEPTH_USB_SERIAL";

template <typename Read>
QJsonDocument readJson(Read read)
{
    uint32_t size = 0;
    char *bytes = nullptr;
    if (read(&bytes, &size) != CXWL_DEPTH_OK || !bytes || !size) return {};
    const std::unique_ptr<char, decltype(&CxwlDepth_FreeJson)> json(bytes, &CxwlDepth_FreeJson);
    return QJsonDocument::fromJson(QByteArray::fromRawData(json.get(), size - 1));
}

bool validImage(const CxwlDepthImage &image, uint32_t pixelBytes)
{
    return image.data && image.width && image.height && uint64_t(image.width) * pixelBytes <= image.row_stride_bytes
        && image.byte_count >= uint64_t(image.height - 1) * image.row_stride_bytes + uint64_t(image.width) * pixelBytes;
}

// The SDK exposes both independent and SYN1 ranges as metres plus two
// quality planes. Keep the measurement file's original quarter-mm encoding.
QByteArray packRanges(const QByteArray &depth, uint32_t width, uint32_t height,
                      const char *snr, uint64_t snrStride, const char *mask, uint64_t maskStride, bool synchronized)
{
    QByteArray samples(depth.size(), Qt::Uninitialized);
    for (uint32_t y = 0; y < height; ++y) {
        const auto *snrRow = snr + quint64(y) * snrStride;
        const auto *maskRow = mask + quint64(y) * maskStride;
        for (uint32_t x = 0; x < width; ++x) {
            const auto offset = (y * width + x) * 4;
            const auto bits = qFromLittleEndian<quint32>(depth.constData() + offset);
            float metres;
            std::memcpy(&metres, &bits, sizeof(metres));
            const double rangeCode = double(metres) * 4000;
            // A malformed synchronized pair cannot be recorded as a good group.
            if (synchronized && (quint8(maskRow[x]) > 1 || !std::isfinite(rangeCode)
                || rangeCode < 0 || rangeCode >= 65535.5 || (!maskRow[x] && metres > 0))) return {};
            const bool valid = maskRow[x] == 1 && std::isfinite(rangeCode) && rangeCode > 0 && rangeCode < 65535.5;
            const auto code = valid ? quint16(std::lround(rangeCode)) : quint16(0);
            qToLittleEndian<quint16>(code, samples.data() + offset);
            samples[offset + 2] = snrRow[x];
            samples[offset + 3] = char(valid && code > 0);
        }
    }
    return samples;
}
}

bool DepthSdkFrames::synchronizedDepth(QJsonObject &metadata, const Motion::Packet &depth, const Motion::Packet &color)
{
    const int mode=RvDtofCandidates::modeForSdkMode(depth.mode);
    const auto grid=RvDtofCandidates::nativeDepthGrid(mode);
    if (grid.isEmpty() || grid!=depth.grid || !depth.pairedWith(color) || !depth.valid() || !color.valid()
        || metadata["protocol"]!="SYN1" || metadata["sync"]!=depth.sync
        || metadata["source_generation"]!=depth.generation || metadata["rgb_hz"]!=depth.syncRgbHz
        || metadata["sync_role"]!="paired" || metadata["tof_reused"]!=false
        || metadata["tof_sequence"].toInteger()!=qint64(depth.sequence)
        || metadata["tof_timestamp_ns"].toInteger()!=qint64(depth.sourceNs)
        || metadata["width"]!=grid.width() || metadata["height"]!=grid.height()
        || metadata["sensor_mode"]!=RvDtofCandidates::nativeSensorMode(mode)
        || metadata["processing_fov_correction"]!=RvCalibration::Fov || metadata["native_order"]!=true
        || metadata["depth_unit"]!="sensor_radial_m_float32") return false;
    // SYN1 exposes SDK native XYZ and a board-clock group. Do not fabricate
    // the boot, transport age or calibration receipt required by host fusion.
    metadata["candidate_mode"]=mode;
    metadata["generation"]=qint64(depth.sessionEpoch);
    metadata["sdk_session_epoch"] = qint64(depth.sessionEpoch);
    metadata["sdk_version"] = CXWL_DEPTH_VERSION;
    metadata["sdk_mode"] = int(depth.mode);
    metadata["frame_id"]=qint64(depth.sequence);
    metadata["dtof_fov_correction"]=metadata.value("processing_fov_correction");
    return true;
}

QByteArray DepthSdkFrames::synchronizedSamples(QJsonObject metadata, const Motion::Packet &depth, const Motion::Packet &color)
{
    const bool allowed=depth.grid==QSize(48,32)
#ifndef DCTS_CUSTOMER_BUILD
        || depth.grid==QSize(16,16)
#endif
        ;
    if (!allowed || !synchronizedDepth(metadata,depth,color)) return {};
    const auto width=uint32_t(depth.grid.width()), height=uint32_t(depth.grid.height());
    return packRanges(depth.radial,width,height,depth.snr.constData(),width,depth.mask.constData(),width,true);
}

QByteArray DepthSdkFrames::radialDepth(const CxwlDepthFrameEx &extended, bool synchronized)
{
    const auto &frame = extended.frame;
    const auto &image = frame.image;
    const auto grid = RvDtofCandidates::nativeDepthGrid(RvDtofCandidates::modeForSdkMode(frame.mode));
    if (extended.size < sizeof(extended) || frame.size < sizeof(frame) || grid.isEmpty()
        || frame.stream != CXWL_DEPTH_STREAM_DEPTH || frame.coordinate != CXWL_DEPTH_COORDINATE_SENSOR_RADIAL
        || frame.clock_domain != CXWL_DEPTH_CLOCK_BOARD_MONOTONIC || image.pixel_format != CXWL_DEPTH_PIXEL_F32_LE
        || image.width != uint32_t(grid.width()) || image.height != uint32_t(grid.height())
        || !validImage(image, sizeof(float))) return {};

    const auto &mask = extended.valid_mask;
    const bool hasMask = mask.data || mask.width || mask.height || mask.byte_count || mask.row_stride_bytes;
    if (synchronized && !hasMask) return {};
    if (hasMask && (mask.pixel_format != CXWL_DEPTH_PIXEL_U8 || mask.width != image.width
        || mask.height != image.height || !validImage(mask, 1))) return {};

    // A STREAMING session can produce a completely empty measurement. In
    // particular a raw valid bit of 1 does not guarantee a positive range.
    const auto rowBytes = image.width * sizeof(float);
    QByteArray result(rowBytes * image.height, Qt::Uninitialized);
    for (uint32_t y = 0; y < image.height; ++y) {
        const auto *src = static_cast<const char *>(image.data) + uint64_t(y) * image.row_stride_bytes;
        const auto *bits = hasMask ? static_cast<const uint8_t *>(mask.data) + uint64_t(y) * mask.row_stride_bytes : nullptr;
        auto *dst = result.data() + y * rowBytes;
        for (uint32_t x = 0; x < image.width; ++x) {
            float metres;
            std::memcpy(&metres, src + x * sizeof(float), sizeof(float));
            // Do not hide a corrupted SYN1 group by zeroing the offending
            // pixels before Motion::Packet can check the original measurement.
            if (synchronized && (bits[x] > 1 || !std::isfinite(metres) || metres < 0
                                 || (!bits[x] && metres > 0))) return {};
            if (!std::isfinite(metres) || metres <= 0 || (bits && bits[x] != 1)) metres = 0;
            std::memcpy(dst + x * sizeof(float), &metres, sizeof(float));
        }
    }
    return result;
}

QVector<RvTofFrame::SensorPoint> DepthSdkFrames::sensorPoints(const CxwlDepthFrame &depth, const CxwlDepthFrame &cloud)
{
    const auto &image = cloud.image;
    const auto grid = RvDtofCandidates::nativeDepthGrid(RvDtofCandidates::modeForSdkMode(depth.mode));
    const auto sameId = [](const char *a, const char *b) { return a && *a && b && std::strcmp(a, b) == 0; };
    if (depth.size < sizeof(depth) || cloud.size < sizeof(cloud) || grid.isEmpty()
        || depth.stream != CXWL_DEPTH_STREAM_DEPTH || cloud.stream != CXWL_DEPTH_STREAM_POINT_CLOUD
        || cloud.coordinate != CXWL_DEPTH_COORDINATE_SENSOR_XYZ || cloud.mode != depth.mode
        || depth.clock_domain != CXWL_DEPTH_CLOCK_BOARD_MONOTONIC || cloud.clock_domain != depth.clock_domain
        || cloud.session_epoch != depth.session_epoch || cloud.sequence != depth.sequence
        || cloud.timestamp_ns != depth.timestamp_ns || !sameId(cloud.device_id_utf8, depth.device_id_utf8)
        || !sameId(cloud.capture_generation_utf8, depth.capture_generation_utf8)
        || image.width != uint32_t(grid.width()) || image.height != uint32_t(grid.height())
        || image.width != depth.image.width || image.height != depth.image.height
        || image.pixel_format != CXWL_DEPTH_PIXEL_XYZ_F32_LE || !validImage(image, sizeof(CxwlDepthPoint))) return {};
    static_assert(sizeof(RvTofFrame::SensorPoint) == sizeof(CxwlDepthPoint));
    QVector<RvTofFrame::SensorPoint> result(image.width * image.height);
    for (uint32_t y = 0; y < image.height; ++y) {
        const auto *src = static_cast<const char *>(image.data) + uint64_t(y) * image.row_stride_bytes;
        auto *row = result.data() + y * image.width;
        std::memcpy(row, src, image.width * sizeof(CxwlDepthPoint));
        for (uint32_t x = 0; x < image.width; ++x) {
            auto &p = row[x];
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]) || p[2] <= 0) p = {};
        }
    }
    return result;
}

RvTofFrame DepthSdkFrames::nativeMeasurement(const CxwlDepthFrameEx &frame, const QByteArray &depth, QJsonObject metadata)
{
    const auto grid = RvDtofCandidates::nativeDepthGrid(RvDtofCandidates::modeForSdkMode(frame.frame.mode));
    if (grid.isEmpty()) return {};
    const auto width = uint32_t(grid.width()), height = uint32_t(grid.height());
    if (frame.frame.image.width != width || frame.frame.image.height != height
        || depth.size() != qsizetype(width) * height * 4
        || metadata["dtof_width"] != grid.width() || metadata["dtof_height"] != grid.height()) return {};
    const auto &snr = frame.snr;
    const auto &mask = frame.valid_mask;
    for (const auto *plane : {&snr, &mask}) {
        if (plane->pixel_format != CXWL_DEPTH_PIXEL_U8 || plane->width != width
            || plane->height != height || !validImage(*plane, 1)) return {};
    }
    if (frame.size < sizeof(frame) || frame.frame.size < sizeof(frame.frame)
        || frame.frame.stream != CXWL_DEPTH_STREAM_DEPTH || frame.frame.clock_domain != CXWL_DEPTH_CLOCK_BOARD_MONOTONIC
        || frame.frame.coordinate != CXWL_DEPTH_COORDINATE_SENSOR_RADIAL
        || !frame.frame.device_id_utf8 || !*frame.frame.device_id_utf8
        || !frame.frame.capture_generation_utf8 || !*frame.frame.capture_generation_utf8
        || metadata["candidate_mode"] != RvDtofCandidates::modeForSdkMode(frame.frame.mode)
        || metadata["source_generation"] != QString::fromUtf8(frame.frame.capture_generation_utf8)
        || metadata["generation"].toInteger(-1) != qint64(frame.frame.session_epoch)
        || metadata["tof_sequence"].toInteger() != qint64(frame.frame.sequence)
        || metadata["tof_timestamp_ns"].toInteger() != qint64(frame.frame.timestamp_ns)) return {};
    metadata["sdk_session_epoch"] = metadata["generation"];
    metadata["sdk_version"] = CXWL_DEPTH_VERSION;
    metadata["sdk_mode"] = int(frame.frame.mode);
    metadata["generation"] = metadata["source_generation"];
    metadata["native_range_source"] = "sdk_radial_f32_and_quality";
    auto samples=packRanges(depth,width,height,static_cast<const char *>(snr.data),snr.row_stride_bytes,
                            static_cast<const char *>(mask.data),mask.row_stride_bytes,false);
    RvTofFrame native{std::move(samples), std::move(metadata)};
    return native.isValid() ? native : RvTofFrame{};
}

DepthSdkClient::DepthSdkClient(const QString &deviceStore, QObject *parent)
    : QObject(parent)
{
    connect(&m_usbWorker, &QFutureWatcher<UsbNetworkResult>::finished, this, &DepthSdkClient::usbNetworkFinished);
    m_dispatch.setSingleShot(true);
    m_drain.setSingleShot(true);
    m_drain.setInterval(30);
    // Customer calibration uses the independent IMU stream on capable cameras.
    m_motionRequested = AppEdition::Customer || QSettings().value("motion/enable",true).toBool();
    const int hz=QSettings().value("motion/syncRgbHz",0).toInt();
    if (!AppEdition::Customer && (hz==15 || hz==30)) m_requestedSyncHz=hz;
    if (!m_motionRequested) m_motion.setLink(Motion::Session::Link::Disabled);
    connect(&m_motion, &Motion::Session::updated, this, &DepthSdkClient::refreshMotionAvailability);
    connect(&m_dispatch, &QTimer::timeout, this, &DepthSdkClient::dispatch);
    connect(&m_drain, &QTimer::timeout, this, [this] {
        if (drain() && m_shuttingDown) emit closeReady();
    });
    CxwlDepthVersionInfo version{};
    version.size = sizeof(version);
    if (CxwlDepth_AbiVersion() != CXWL_DEPTH_ABI_VERSION || CxwlDepth_GetVersionInfo(&version) != CXWL_DEPTH_OK
        || version.abi_version != CXWL_DEPTH_ABI_VERSION || QByteArray(version.version_utf8) != CXWL_DEPTH_VERSION) {
        rememberCaptureFailure("CxwlDepth_GetVersionInfo", CXWL_DEPTH_UNAVAILABLE, false);
        return;
    }
    const auto runtime = QDir(QCoreApplication::applicationDirPath()).filePath("cxwl-depth-sdk").toUtf8();
    const auto registry = deviceStore.toUtf8();
    const CxwlDepthOptions options{sizeof(CxwlDepthOptions), CXWL_DEPTH_ABI_VERSION,
                                   runtime.constData(), registry.constData()};
    const auto result = CxwlDepth_OpenDeviceManager(registry.isEmpty() ? nullptr : &options, managerEvent, this, &m_manager);
    if (result != CXWL_DEPTH_OK) rememberCaptureFailure("CxwlDepth_OpenDeviceManager", result);
    refreshManager();
}

DepthSdkClient::~DepthSdkClient()
{
    // Normal window close drains asynchronously before destroying the adapter.
    // Also handle destruction by an embedding application which skips closeEvent.
    while (!shutdown()) QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents | QEventLoop::WaitForMoreEvents);
}

QString DepthSdkClient::currentImagingScheme() const
{
    return RvDtofCandidates::name(RvDtofCandidates::modeForSdkMode(m_mode));
}

bool DepthSdkClient::setMode(uint32_t mode, bool hostAssisted)
{
    if (RvDtofCandidates::modeForSdkMode(mode) < 0) return false;
    if (hostAssisted && m_motionStart.syncRgbHz()) return false;
    if (mode == m_mode) { m_hostAssisted=hostAssisted; return true; }
    if (m_motionStart.pending() || (m_motionStart.phase()==Motion::Startup::Phase::Active
                                    && !m_motionStart.supports(mode))) return false;
    if (m_session) {
        const auto result = CxwlDepth_SetMode(m_session, mode);
        if (result != CXWL_DEPTH_OK) {
            rememberCaptureFailure("CxwlDepth_SetMode", result);
            emit stateChanged();
            return false;
        }
        m_motion.clearCapture();
    }
    // A queued callback from the previous mode must not survive the switch.
    m_depth.clear();
    m_depthMetadata = {};
    m_native = {};
    m_video = {};
    m_mode = mode;
    m_hostAssisted=hostAssisted;
    if (m_motion.link()==Motion::Session::Link::Unsupported && m_motionStart.supports(mode))
        m_motion.setLink(Motion::Session::Link::Disabled);
    refreshMotionAvailability();
    return true;
}

bool DepthSdkClient::motionToolsAvailable() const
{
    return !m_stopping && !m_shuttingDown && !m_externalCapture
        && m_motion.link()!=Motion::Session::Link::Unsupported && m_motion.hasImu(m_mode);
}

void DepthSdkClient::refreshMotionAvailability()
{
    const bool available=motionToolsAvailable();
    if (std::exchange(m_motionAvailable,available)==available) return;
    emit motionAvailabilityChanged(available);
}

bool DepthSdkClient::setMotionRequested(bool enable)
{
    if (AppEdition::Customer || busy() || (!userStopped() && !motionToolsAvailable()) || m_externalCapture) return false;
    m_motionRequested=enable;
    if (userStopped()) m_motion.setLink(enable ? Motion::Session::Link::Idle : Motion::Session::Link::Disabled);
    QSettings().setValue("motion/enable",enable);
    return true;
}

bool DepthSdkClient::setRequestedSyncHz(int hz)
{
    if (AppEdition::Customer || !motionToolsAvailable() || busy() || (hz!=0 && hz!=15 && hz!=30)) return false;
    m_requestedSyncHz=hz;
    QSettings().setValue("motion/syncRgbHz",hz);
    return true;
}

bool DepthSdkClient::busy() const
{
    return m_shuttingDown || m_stopping || m_request.has_value() || m_motionStart.pending()
        || m_capture.value("busy").toBool() || (!m_scanning && m_managerState.value("busy").toBool());
}

QString DepthSdkClient::captureStatusText() const
{
    switch (m_status) {
    case CaptureStatus::Starting: return tr("Starting capture...");
    case CaptureStatus::Stopping: return tr("Stopping capture...");
    case CaptureStatus::Stopped: return tr("Capture stopped");
    case CaptureStatus::Failed:
        if (m_syncFailed) return tr("Synchronized capture failed. Check the 66 ms period. The next start will use independent streams.");
        return tr("Could not start or resume capture. Check the device and try again.");
    case CaptureStatus::StopFailed: return tr("Could not confirm that capture stopped. Try again.");
    case CaptureStatus::Idle:
    case CaptureStatus::Running: return {};
    }
    return {};
}

int DepthSdkClient::connectionStage() const
{
    if (m_stopping || m_shuttingDown) return CXWL_DEPTH_STAGE_IDLE;
    if (m_request && !m_session) return CXWL_DEPTH_STAGE_CHECKING;
    return m_capture.value("connection_stage").toInt();
}

QJsonArray DepthSdkClient::savedDevices(bool *ok) const
{
    const auto devices = readJson([this](char **buffer, uint32_t *size) {
        return CxwlDepth_ListSavedDevicesAlloc(m_manager, buffer, size);
    });
    if (ok) *ok = devices.isArray();
    return devices.array();
}

QString DepthSdkClient::activeDeviceId() const
{
    if (!m_product.id.isEmpty()) return {};
    // A first USB enrollment can change the manager list before it publishes
    // the selected flag. The connected SDK session already owns the device.
    if (m_session && m_capture.value("connection_state") == "connected") {
        const auto id = m_capture.value("device_id").toString();
        if (!id.isEmpty()) return id;
    }
    for (const auto &device : savedDevices())
        if (device.toObject()["selected"].toBool()) return device.toObject()["id"].toString();
    return {};
}

std::optional<CxwlDepthDeviceInfo> DepthSdkClient::sessionDeviceInfo() const
{
    CxwlDepthDeviceInfo info{};
    info.size = sizeof(info);
    if (!m_session || CxwlDepth_GetDeviceInfo(m_session, &info) != CXWL_DEPTH_OK) return std::nullopt;
    return info;
}

QList<DepthSdkClient::Product> DepthSdkClient::selectableProducts(const QJsonObject &snapshot)
{
    const auto scan=snapshot["scan_id"].toString();
    const auto devices=snapshot["devices"].toArray();
    if (scan.isEmpty() || scan.contains(QChar::Null)) return {};
    QSet<QString> seen, conflicts;
    QList<Product> result;
    for (const auto &value : devices) {
        const auto row=value.toObject();
        const auto sn=row["public_sn"].toString();
        if (sn.isEmpty() || sn.contains(QChar::Null)) continue;
        if (seen.contains(sn)) conflicts.insert(sn);
        seen.insert(sn);
        if (row["verified"]!=true || row["selectable"]!=true || row["active"]!=false
            || row["status"]!="ready") continue;
        const auto id=row["device_id"].toString(), model=row["model"].toString();
        if (!id.isEmpty() && !model.isEmpty() && !id.contains(QChar::Null) && !model.contains(QChar::Null))
            result.append({id,model,sn,scan});
    }
    result.removeIf([&](const Product &p){return conflicts.contains(p.serial);});
    return result;
}

CxwlDepthResult DepthSdkClient::listProducts(QList<Product> &products) const
{
    products.clear();
    if (!m_manager || qEnvironmentVariable(Offline)=="1") return CXWL_DEPTH_UNAVAILABLE;
    if (!userStopped() || busy() || m_externalCapture || m_scanning) return CXWL_DEPTH_BUSY;
    CxwlDepthResult rc=CXWL_DEPTH_UNAVAILABLE;
    const auto scan=readJson([&](char **buffer,uint32_t *size) {
        rc=CxwlDepth_ListAttachedDevicesAlloc(m_manager,buffer,size);
        return rc;
    });
    if (rc!=CXWL_DEPTH_OK) return rc;
    if (!scan.isObject() || !scan["devices"].isArray()) return CXWL_DEPTH_UNAVAILABLE;
    products=selectableProducts(scan.object());
    return CXWL_DEPTH_OK;
}

bool DepthSdkClient::selectProduct(const Product &product)
{
    if (!m_manager || qEnvironmentVariable(Offline)=="1" || !userStopped() || busy()
        || m_externalCapture || m_scanning || product.id.isEmpty() || product.serial.isEmpty()
        || product.scan.isEmpty()) return false;
    // Store only the current choice. The SDK verifies the scan and physical
    // identity again when opening. Nothing is added to the saved registry.
    m_product=product;
    emit deviceChanged();
    return true;
}

CxwlDepthResult DepthSdkClient::selectDevice(const QString &id)
{
    if (!canManageDevices()) return CXWL_DEPTH_BUSY;
    const auto rc=CxwlDepth_SetActiveDevice(m_manager, id.toUtf8().constData());
    if (rc==CXWL_DEPTH_OK && !m_product.id.isEmpty()) {
        m_product={};
        emit deviceChanged();
    }
    return rc;
}

CxwlDepthResult DepthSdkClient::removeDevice(const QString &id)
{
    if (!canManageDevices()) return CXWL_DEPTH_BUSY;
    return CxwlDepth_RemoveSavedDevice(m_manager, id.toUtf8().constData());
}

CxwlDepthResult DepthSdkClient::maintainBoardFiles(const QString &id, uint32_t operation)
{
    if (!canManageDevices()) return CXWL_DEPTH_BUSY;
    return CxwlDepth_MaintainBoardFiles(m_manager, id.toUtf8().constData(), operation);
}

void DepthSdkClient::scanUsb()
{
    if (m_externalCapture || !m_product.id.isEmpty()) return;
    if (!m_manager || m_shuttingDown || m_stopping || m_session || m_request || m_scanning
        || qEnvironmentVariable(Offline) == "1") return;
    m_scanning = CxwlDepth_ScanUsb(m_manager) == CXWL_DEPTH_OK;
    if (m_scanning) m_dispatch.start();
}

CxwlDepthResult DepthSdkClient::requestSelectedCamera()
{
    if (m_product.id.isEmpty()) {
        const auto selected = activeDeviceId();
        return selected.isEmpty() ? connectViaUsb() : requestConnection({CXWL_DEPTH_TARGET_SAVED, 0, selected, {}, {}});
    }

    // Scan tokens are single-use. Only reopen the same product on restart,
    // even when a different camera is the only one currently attached.
    if (m_product.scan.isEmpty()) {
        QList<Product> products;
        const auto rc = listProducts(products);
        if (rc != CXWL_DEPTH_OK) return rc;
        for (const auto &p : std::as_const(products)) {
            if (p.id == m_product.id && p.serial == m_product.serial && p.model == m_product.model) {
                m_product.scan = p.scan;
                break;
            }
        }
        if (m_product.scan.isEmpty()) return CXWL_DEPTH_DEVICE_NOT_FOUND;
    }
    return requestConnection({CXWL_DEPTH_TARGET_SAVED, 0, m_product.serial, std::exchange(m_product.scan, {}), {}});
}

void DepthSdkClient::start()
{
    const auto result = requestSelectedCamera();
    if (result != CXWL_DEPTH_OK && result != CXWL_DEPTH_BUSY) {
        m_status = CaptureStatus::Failed;
        emit stateChanged();
        emit captureError(result == CXWL_DEPTH_UNAVAILABLE ? "unavailable" : "capture_failed", {});
    }
}

CxwlDepthResult DepthSdkClient::connectViaUsb(quint64 checkId)
{
    if (checkId && !m_product.id.isEmpty()) return CXWL_DEPTH_BUSY;
    const auto rc=requestConnection({CXWL_DEPTH_TARGET_USB, checkId, {}, {}, {}});
    if (rc==CXWL_DEPTH_OK && !m_product.id.isEmpty()) {
        m_product={};
        emit deviceChanged();
    }
    return rc;
}

CxwlDepthResult DepthSdkClient::requestConnection(ConnectionRequest request)
{
    if (m_externalCapture) return CXWL_DEPTH_BUSY;
    if (!m_manager || qEnvironmentVariable(Offline) == "1") {
        if (m_manager || m_lastCaptureFailure.isEmpty())
            rememberCaptureFailure("requestConnection", CXWL_DEPTH_UNAVAILABLE, false);
        return CXWL_DEPTH_UNAVAILABLE;
    }
    if (m_shuttingDown || m_stopping || m_request || m_session || (busy() && !m_scanning)) return CXWL_DEPTH_BUSY;
    m_request = request;
    m_status = CaptureStatus::Starting;
    const auto result = m_scanning ? CXWL_DEPTH_OK : connectRequested();
    if (result != CXWL_DEPTH_OK) m_status = CaptureStatus::Failed;
    emit stateChanged();
    return result;
}

void DepthSdkClient::checkUsbNetwork(bool apply)
{
    // The USB extension has no capture handle. Keep its synchronous adapter
    // query and optional UAC wait outside the SDK/Qt owner thread.
    const auto serial = m_request->usbSerial.isEmpty() ? qgetenv(UsbSerial) : m_request->usbSerial;
    m_usbChecking = true;
    m_usbWorker.setFuture(QtConcurrent::run([serial, apply] {
        UsbNetworkResult result;
        result.applying = apply;
        result.device.size = sizeof(result.device);
        const auto flags = apply ? CXWL_USB_APPLY | CXWL_USB_ALLOW_UAC : CXWL_USB_CHECK_ONLY;
        result.code = CxwlDepth_ConfigureUsbNetwork(serial.isEmpty() ? nullptr : serial.constData(), flags, &result.device);
        if (result.code == CXWL_USB_OK || result.code == CXWL_USB_IP_REQUIRED) {
            const auto *id = result.device.serial_utf8;
            const auto *end = id + CXWL_USB_SERIAL_BYTES - 1;
            const auto hex = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); };
            if (*end || !std::all_of(id, end, hex)
                || (!serial.isEmpty() && serial.compare(id, Qt::CaseInsensitive) != 0))
                result.code = CXWL_USB_DEVICE_CHANGED;
        }
        if (apply && result.code != CXWL_USB_OK) {
            // A failed write can still leave an address pending. Re-query
            // without writing again and report the original receipt.
            CxwlDepthUsbDevice current{};
            current.size = sizeof(current);
            result.readback = CxwlDepth_ConfigureUsbNetwork(serial.constData(), CXWL_USB_CHECK_ONLY, &current);
        }
        return result;
    }));
}

void DepthSdkClient::usbNetworkFinished()
{
    m_usbChecking = false;
    if (!m_request || m_stopping || m_shuttingDown) return;
    const auto result = m_usbWorker.result();
    if (m_externalCapture || qEnvironmentVariable(Offline) == "1") {
        rejectUsbNetwork(CXWL_USB_CANCELLED);
        return;
    }
    if (result.code == CXWL_USB_IP_REQUIRED && !result.applying) {
        m_request->usbSerial = result.device.serial_utf8;
        m_usbConfirming = true;
        emit usbNetworkRequired(m_request->usbSerial, m_stopRevision);
        return;
    }
    if (result.code != CXWL_USB_OK) {
        rejectUsbNetwork(result.code, result.device.system_error, result.readback);
        return;
    }
    m_request->usbSerial = result.device.serial_utf8;
    // A new address invalidates the old scan. Bind this process to the
    // verified physical serial and let ConnectWithOptions check it afresh.
    if (result.applying) m_request->checkId = 0;
    m_dispatch.start();
}

void DepthSdkClient::confirmUsbNetwork(const QByteArray &serial, quint64 revision, bool approved)
{
    if (!m_request || !m_usbConfirming || revision != m_stopRevision || m_request->usbSerial != serial) return;
    m_usbConfirming = false;
    if (!approved || serial.isEmpty() || m_externalCapture || m_shuttingDown || m_stopping
        || qEnvironmentVariable(Offline) == "1") {
        rejectUsbNetwork(CXWL_USB_CANCELLED);
        return;
    }
    checkUsbNetwork(true);
}

void DepthSdkClient::rejectUsbNetwork(CxwlDepthUsbResult code, uint32_t systemError,
                                      std::optional<CxwlDepthUsbResult> readback)
{
    m_request.reset();
    m_status = code == CXWL_USB_CANCELLED ? CaptureStatus::Stopped : CaptureStatus::Failed;
    rememberCaptureFailure("CxwlDepth_ConfigureUsbNetwork", code, false);
    m_lastCaptureFailure["system_error"] = qint64(systemError);
    if (readback) m_lastCaptureFailure["usb_network_readback"] = *readback;
    QString message;
    switch (code) {
    case CXWL_USB_NOT_FOUND: message = tr("No USB camera found. Check the cable and power."); break;
    case CXWL_USB_AMBIGUOUS: message = tr("Connect only the camera you want to register."); break;
    case CXWL_USB_LINK_DOWN:
    case CXWL_USB_DRIVER_REQUIRED: message = tr("Check the camera's USB RNDIS driver and link."); break;
    case CXWL_USB_NO_FREE_ADDRESS:
    case CXWL_USB_CONFIG_CONFLICT: message = tr("Check the camera adapter for an IPv4 address conflict."); break;
    case CXWL_USB_DEVICE_CHANGED: message = tr("The USB camera changed. Try connecting again."); break;
    case CXWL_USB_ADMIN_REQUIRED:
    case CXWL_USB_CANCELLED: message = tr("USB network setup was not authorized."); break;
    default: message = tr("USB network is not ready (SDK error %1). Check the adapter and retry.").arg(code);
    }
    emit stateChanged();
    emit usbNetworkFailed(message);
}

void DepthSdkClient::restoreUsbSelection()
{
    if (!m_previousUsbSerial) return;
    if (m_previousUsbSerial->isNull()) qunsetenv(UsbSerial);
    else qputenv(UsbSerial, *m_previousUsbSerial);
    m_previousUsbSerial.reset();
}

CxwlDepthResult DepthSdkClient::connectRequested()
{
    // A scan or network check may have completed after the request was queued.
    if (m_externalCapture || qEnvironmentVariable(Offline) == "1") {
        m_request.reset();
        return m_externalCapture ? CXWL_DEPTH_BUSY : CXWL_DEPTH_UNAVAILABLE;
    }
    if (m_request->checkId) {
        CxwlDepthManagerStatus status{};
        status.size = sizeof(status);
        if (CxwlDepth_GetManagerStatus(m_manager, &status) != CXWL_DEPTH_OK
            || status.usb_check_id != m_request->checkId) {
            m_request.reset();
            rememberCaptureFailure("USB check expired", CXWL_DEPTH_DEVICE_NOT_FOUND, false);
            return CXWL_DEPTH_DEVICE_NOT_FOUND;
        }
    }
    if (m_request->target == CXWL_DEPTH_TARGET_USB && m_request->usbSerial.isEmpty()
        && (!m_request->checkId || m_managerState["usb"].toObject()["state"] == "network_required")) {
        checkUsbNetwork(false);
        return CXWL_DEPTH_OK;
    }
    const auto request = *std::exchange(m_request, std::nullopt);
    if (!request.usbSerial.isEmpty()) {
        const auto previous = qgetenv(UsbSerial);
        if (!qputenv(UsbSerial, request.usbSerial)) return CXWL_DEPTH_UNAVAILABLE;
        m_previousUsbSerial = previous;
    }
    m_syncFailed=false;
    // The selected-device API keeps the saved camera idle until all requested
    // streams are subscribed. USB enrollment still uses the managed connection.
    CxwlDepthConnectOptions options{};
    options.size = sizeof(options); options.abi_version = CXWL_DEPTH_ABI_VERSION;
    options.mode = m_mode; options.target = request.target; options.usb_check_id = request.checkId;
    options.policy = request.target == CXWL_DEPTH_TARGET_SAVED ? CXWL_DEPTH_CONNECT_SAVED_ONLY
                                                               : CXWL_DEPTH_CONNECT_PREPARE;
    const auto id = request.deviceId.toUtf8();
    options.device_id_utf8 = id.isEmpty() ? nullptr : id.constData();
    const auto scan=request.scan.toUtf8();
    const bool selected = m_motionRequested && request.target == CXWL_DEPTH_TARGET_SAVED;
    const char *operation;
    CxwlDepthResult result;
    if (selected) {
        operation="CxwlDepth_OpenSelectedDevice";
        result=CxwlDepth_OpenSelectedDevice(m_manager,options.device_id_utf8,
                                            scan.isEmpty()?nullptr:scan.constData(),&m_session);
    } else if (!scan.isEmpty()) {
        operation="CxwlDepth_ConnectByProductSn";
        result=CxwlDepth_ConnectByProductSn(m_manager,id.constData(),scan.constData(),m_mode,
                                             nullptr,captureEvent,this,&m_session);
    } else {
        operation="CxwlDepth_ConnectWithOptions";
        result=CxwlDepth_ConnectWithOptions(&options, nullptr, captureEvent, this, &m_session);
    }
    if (result == CXWL_DEPTH_OK) {
        const auto subscription = CxwlDepth_SubscribeEx(m_session, receiveFrameEx, captureEvent, this);
        if (subscription != CXWL_DEPTH_OK) {
            rememberCaptureFailure("CxwlDepth_SubscribeEx", subscription);
            beginDisconnect();
            return subscription;
        }
        if (m_motionRequested) {
            m_motion.setLink(Motion::Session::Link::Checking);
            m_motionStart.begin(selected, m_hostAssisted ? 0 : m_requestedSyncHz);
        } else m_motion.setLink(Motion::Session::Link::Disabled);
        m_capture = {{"connection_stage", CXWL_DEPTH_STAGE_CHECKING}, {"busy", true}};
        m_dispatch.start();
    } else {
        rememberCaptureFailure(operation, result);
        restoreUsbSelection();
    }
    return result;
}

void DepthSdkClient::resetPresentation()
{
    m_capture = {};
    m_video = {};
    m_depth.clear();
    m_depthMetadata = {};
    m_native = {};
    m_clearDepth = m_clearVideo = false;
    emit depthStreamCleared(tr("Camera is not started"));
    emit streamCleared();
    emit stateChanged();
}

void DepthSdkClient::beginDisconnect()
{
    m_stopping = true;
    // An invalid saved board period can prevent an entire session from
    // starting. Restore a reachable profile without changing the camera.
    if (m_status==CaptureStatus::Failed && m_motionStart.syncRgbHz()) {
        m_syncFailed=true;
        m_requestedSyncHz=0;
        QSettings().setValue("motion/syncRgbHz",0);
    }
    m_motionStart.cancel();
    m_motion.clearCapture();
    refreshMotionAvailability();
    if (m_motion.link()!=Motion::Session::Link::Failed)
        m_motion.setLink(m_motionRequested ? Motion::Session::Link::Idle : Motion::Session::Link::Disabled);
    resetPresentation();
    m_drain.start();
}

void DepthSdkClient::stop()
{
    ++m_stopRevision;
    m_suppressNextAttachment = m_seenAttachment.isEmpty();
    m_pendingBoardRepair.clear();
    if (m_stopping || m_shuttingDown) return;
    const bool wasActive = !userStopped();
    m_usbConfirming = false;
    m_request.reset();
    if (wasActive) {
        m_status = CaptureStatus::Stopping;
        m_motion.stopRecording();
        beginDisconnect();
    } else {
        resetPresentation();
    }
}

void DepthSdkClient::reconnectNow()
{
    if (m_shuttingDown || m_stopping || m_request || m_motionStart.pending() || qEnvironmentVariable(Offline) == "1") return;
    if (!m_session) {
        start();
        return;
    }
    const auto result = CxwlDepth_Reconnect(m_session);
    if (result == CXWL_DEPTH_OK) {
        m_motion.clearCapture();
        refreshMotionAvailability();
    }
    if (result != CXWL_DEPTH_OK && result != CXWL_DEPTH_BUSY) {
        rememberCaptureFailure("CxwlDepth_Reconnect", result);
        emit captureError("capture_failed", {});
    }
}

bool DepthSdkClient::shutdown()
{
    if (!m_shuttingDown) {
        m_shuttingDown = true;
        m_usbConfirming = false;
        m_motionStart.cancel();
        m_motion.stopRecording();
        m_request.reset();
        m_pendingBoardRepair.clear();
        if (m_session) m_stopping = true;
    }
    return drain();
}

bool DepthSdkClient::drain()
{
    if (m_usbChecking) {
        m_drain.start();
        return false;
    }
    if (m_stopping) {
        const auto result = m_session ? CxwlDepth_Disconnect(m_session) : CXWL_DEPTH_OK;
        if (result == CXWL_DEPTH_BUSY) {
            m_drain.start();
            return false;
        }
        if (result == CXWL_DEPTH_OK) {
            m_session = nullptr;
            restoreUsbSelection();
        }
        m_stopping = false;
        if (result != CXWL_DEPTH_OK) {
            rememberCaptureFailure("CxwlDepth_Disconnect", result);
            m_status = CaptureStatus::StopFailed;
            m_pendingBoardRepair.clear();
        } else if (m_status == CaptureStatus::Stopping) {
            m_status = CaptureStatus::Stopped;
        }
        m_capture = {};
        refreshManager();
        if (!m_shuttingDown) emit stateChanged();
        if (result == CXWL_DEPTH_OK && !m_pendingBoardRepair.isEmpty())
            emit boardFilesRequired(std::exchange(m_pendingBoardRepair, {}));
        if (m_shuttingDown && m_session) {
            m_stopping = true;
            m_drain.start();
            return false;
        }
        m_dispatch.start();
    }
    if (m_shuttingDown && m_manager) {
        const auto result = CxwlDepth_CloseDeviceManager(m_manager);
        if (result == CXWL_DEPTH_BUSY) {
            m_drain.start();
            return false;
        }
        m_manager = nullptr;
    }
    if (m_shuttingDown && m_motion.draining()) {
        m_drain.start();
        return false;
    }
    return true;
}

void CXWL_DEPTH_CALL DepthSdkClient::receiveImu(void *user, const CxwlDepthImuBatch *batch)
{
    auto &client=*static_cast<DepthSdkClient *>(user);
    if (!batch || client.m_stopping || client.m_shuttingDown
        || client.m_motionStart.phase()!=Motion::Startup::Phase::Active) return;
    auto packet=Motion::Packet::fromImu(*batch,client.m_mode);
    packet.syncRgbHz=client.activeSyncHz();
    client.m_motion.push(std::move(packet));
}

bool DepthSdkClient::negotiateMotion(const CxwlDepthSessionStatus &status)
{
    using Phase=Motion::Startup::Phase;
    using Link=Motion::Session::Link;
    if (m_stopping || m_shuttingDown) return false;
    if (status.device_id_utf8[0]) m_motion.selectDevice(QString::fromUtf8(status.device_id_utf8));
    const bool stable=status.state==CXWL_DEPTH_STATE_STREAMING && !status.busy && !status.switch_active;
    if (!stable || status.session_epoch!=m_capabilityEpoch) {
        m_motion.clearDeviceCapabilities();
        m_capabilityEpoch=status.session_epoch;
        refreshMotionAvailability();
    }
    if (m_motionStart.phase()!=Phase::Idle && status.state==CXWL_DEPTH_STATE_ERROR) {
        m_motion.setLink(Link::Failed);
        return false;
    }
    if (!m_motionStart.pending()) {
        // During stable capture this reads the active generation, without
        // opening another connection. Never infer ToF orientation from IMU.
        if (stable && !m_motion.deviceCapabilities().size) {
            CxwlDepthDeviceCapabilities caps{}; caps.size=sizeof(caps);
            if (CxwlDepth_GetDeviceCapabilities(m_session,&caps)==CXWL_DEPTH_OK)
                m_motion.setDeviceCapabilities(caps);
        }
        refreshMotionAvailability();
        if (m_motionStart.phase()==Phase::Active) {
            CxwlDepthMotionStatus stats{}; stats.size=sizeof(stats);
            if (CxwlDepth_GetMotionStatus(m_session,&stats)==CXWL_DEPTH_OK) m_motion.setStatus(stats);
        }
        return false;
    }
    const bool stopped=status.state==CXWL_DEPTH_STATE_STOPPED;
    const auto rc=m_motionStart.advance(m_session,status,m_mode,receiveImu,this,{});
    if (rc!=CXWL_DEPTH_OK) {
        rememberCaptureFailure("IMU startup",rc);
        m_motion.setLink(Link::Failed);
        m_status=CaptureStatus::Failed;
        beginDisconnect();
        emit captureError("capture_failed",{});
        return true;
    }
    switch (m_motionStart.phase()) {
    case Phase::Active: m_motion.setLink(Link::Starting); break;
    case Phase::Unsupported: m_motion.setLink(Link::Unsupported); break;
    default: break;
    }
    // The state snapshot predates Stop/Start. Never release the initial USB
    // frames into the next generation. Poll even when a backend sends no event.
    if (m_motionStart.pending() || stopped) {
        m_depth.clear(); m_video={}; m_depthMetadata={}; m_native={};
        m_capture["connection_state"]="connecting";
        m_capture["connection_stage"]=CXWL_DEPTH_STAGE_STARTING;
        m_capture["busy"]=true;
        m_dispatch.start(25);
        return true;
    }
    return false;
}

void CXWL_DEPTH_CALL DepthSdkClient::receiveFrameEx(void *user, const CxwlDepthFrameEx *extended) noexcept
{
    if (!extended || extended->size < sizeof(*extended)) return;
    try {
        static_cast<DepthSdkClient *>(user)->receive(*extended);
    } catch (...) {
        // Never propagate a C++ allocation/decoding failure through a C callback.
        qWarning("Unable to copy an SDK frame");
    }
}

void DepthSdkClient::receive(const CxwlDepthFrameEx &extended)
{
    const auto *frame = &extended.frame;
    if (m_stopping || m_shuttingDown || m_status == CaptureStatus::StopFailed
        || frame->size < sizeof(*frame) || frame->mode != m_mode || frame->sequence == 0
        || frame->session_epoch > INT64_MAX || frame->sequence > INT64_MAX
        || !frame->timestamp_ns || frame->timestamp_ns > INT64_MAX || !frame->device_id_utf8 || !*frame->device_id_utf8
        || !frame->capture_generation_utf8 || !*frame->capture_generation_utf8) return;
    const int syncHz=activeSyncHz();
    auto packet=Motion::Packet::fromImage(*frame);
    const auto device = QString::fromUtf8(frame->device_id_utf8);
    if (m_motionStart.phase() == Motion::Startup::Phase::Active
        && !m_capture["device_id"].toString().isEmpty() && device != m_capture["device_id"].toString()) return;
    const auto &image = frame->image;
    QJsonObject metadata;
    if (syncHz || frame->stream == CXWL_DEPTH_STREAM_DEPTH) {
        if (!frame->metadata_json_utf8) return;
        metadata = QJsonDocument::fromJson(QByteArray(frame->metadata_json_utf8)).object();
        if (syncHz) {
            if (m_hostAssisted || !packet.readSync(extended, metadata, syncHz)) return;
        } else if (metadata["protocol"] == "SYN1") return;
    }
    if (frame->stream == CXWL_DEPTH_STREAM_DEPTH) {
        auto depth = DepthSdkFrames::radialDepth(extended, syncHz != 0);
        if (depth.isEmpty() || metadata["width"] != int(image.width) || metadata["height"] != int(image.height)
            || metadata["source_generation"] != packet.generation
            || metadata["tof_sequence"].toInteger(-1) != qint64(frame->sequence)
            || metadata["tof_timestamp_ns"].toInteger(-1) != qint64(frame->timestamp_ns)
            || metadata["depth_unit"] != "sensor_radial_m_float32") return;
        RvTofFrame native;
        if (!syncHz) {
            if (metadata["generation"].toInteger(-1) != qint64(frame->session_epoch)
                || metadata["candidate_mode"] != RvDtofCandidates::modeForSdkMode(frame->mode)) return;
            native = DepthSdkFrames::nativeMeasurement(extended, depth, metadata);
            metadata["sdk_version"] = CXWL_DEPTH_VERSION;
            metadata["sdk_mode"] = int(frame->mode);
        }
        if (syncHz || !native.samples.isEmpty()) {
            // Borrow once, with the original callback address. Both consumers
            // own their data before returning control to the SDK.
            CxwlDepthFrame cloud{};
            cloud.size = sizeof(cloud);
            const bool hasCloud = CxwlDepth_GetFramePointCloud(frame, &cloud) == CXWL_DEPTH_OK;
            if (hasCloud && !syncHz) native.sensorXyz = DepthSdkFrames::sensorPoints(*frame, cloud);
            if (m_motionStart.phase() == Motion::Startup::Phase::Active) {
                const bool copied = hasCloud && packet.setTof(extended, depth, cloud);
                if (syncHz && (!copied || !DepthSdkFrames::synchronizedDepth(metadata, packet, m_motion.video()))) return;
                if (copied && !m_motion.push(std::move(packet)) && syncHz) return;
            }
        }
        m_depthDevice = device;
        m_native = std::move(native);
        m_depth = std::move(depth);
        m_depthMetadata = std::move(metadata);
    } else if (frame->stream == CXWL_DEPTH_STREAM_VIDEO && image.pixel_format == CXWL_DEPTH_PIXEL_RGB8
               && (syncHz || frame->clock_domain == CXWL_DEPTH_CLOCK_HOST_MONOTONIC) && frame->timestamp_ns <= INT64_MAX
               && validImage(image, 3) && image.width == 2304 && image.height == 1296) {
        // QImage::copy expects every scanline, including its padding, to be accessible.
        QImage copy(int(image.width), int(image.height), QImage::Format_RGB888);
        if (copy.isNull()) return;
        const auto *pixels = static_cast<const char *>(image.data);
        for (uint32_t y = 0; y < image.height; ++y)
            std::memcpy(copy.scanLine(int(y)), pixels + uint64_t(y) * image.row_stride_bytes, image.width * 3);
        m_videoDevice = device;
        m_video = std::move(copy);
        m_videoSequence = frame->sequence;
        m_videoEpoch = frame->session_epoch;
        m_videoTime = syncHz ? 0 : qint64(frame->timestamp_ns); // Only host decode time can feed host fusion.
        m_videoGeneration = QString::fromUtf8(frame->capture_generation_utf8);
        if (m_motionStart.phase()==Motion::Startup::Phase::Active) {
            packet.rgb=m_video;
            m_motion.push(std::move(packet));
        }
    } else {
        return;
    }
    if (!m_dispatch.isActive()) m_dispatch.start();
}

void CXWL_DEPTH_CALL DepthSdkClient::captureEvent(void *user, uint32_t event)
{
    auto &client = *static_cast<DepthSdkClient *>(user);
    if (event==CXWL_DEPTH_EVENT_VIDEO_CLEARED || event==CXWL_DEPTH_EVENT_DEPTH_CLEARED)
        client.m_motion.clearCapture();
    if (event == CXWL_DEPTH_EVENT_DEPTH_CLEARED) {
        client.m_depth.clear();
        client.m_depthMetadata = {};
        client.m_native = {};
        client.m_clearDepth = true;
    }
    if (event == CXWL_DEPTH_EVENT_VIDEO_CLEARED) {
        client.m_video = {};
        client.m_clearVideo = true;
    }
    if (!client.m_dispatch.isActive()) client.m_dispatch.start();
}

void CXWL_DEPTH_CALL DepthSdkClient::managerEvent(void *user, uint32_t event)
{
    auto &client = *static_cast<DepthSdkClient *>(user);
    if (event == CXWL_DEPTH_EVENT_DEVICES_CHANGED) client.m_devicesDirty = true;
    if (event == CXWL_DEPTH_EVENT_MAINTENANCE_CHANGED) client.m_maintenanceDirty = true;
    if (event == CXWL_DEPTH_EVENT_RECOVERY_CHANGED) client.m_recoveryDirty = true;
    if (!client.m_dispatch.isActive()) client.m_dispatch.start();
}

CxwlDepthResult DepthSdkClient::recoverDevice(const QString &id)
{
    if (!canManageDevices()) return CXWL_DEPTH_BUSY;
    return CxwlDepth_RecoverDevice(m_manager, id.toUtf8().constData());
}

void DepthSdkClient::refreshManager()
{
    m_managerState = readJson([this](char **buffer, uint32_t *size) {
        return CxwlDepth_GetDeviceManagerStateAlloc(m_manager, buffer, size);
    }).object();
    CxwlDepthManagerStatus status{}; status.size = sizeof(status);
    if (CxwlDepth_GetManagerStatus(m_manager, &status) == CXWL_DEPTH_OK) {
        m_managerState["busy"] = bool(status.busy); m_managerState["can_manage"] = bool(status.can_manage);
    }
}

void DepthSdkClient::rememberCaptureFailure(const char *operation, CxwlDepthResult result, bool fromSdk)
{
    m_lastCaptureFailure = {
        {"operation", QString::fromLatin1(operation)},
        {"result", result == CXWL_DEPTH_OK ? QJsonValue(QJsonValue::Null) : QJsonValue(result)},
        {"connection_state", m_capture.value("connection_state").toString("stopped")},
        {"error_category", m_capture.value("error_category").toInt()},
        {"connection_stage", connectionStage()},
        {"device_id", m_capture.value("device_id").toString()}
    };
    if (fromSdk && result != CXWL_DEPTH_OK) {
        CxwlDepthErrorInfo error{};
        error.size = sizeof(error);
        if (CxwlDepth_GetLastError(&error) == CXWL_DEPTH_OK && error.code == result) {
            m_lastCaptureFailure["function"] = QString::fromUtf8(error.function_utf8);
            m_lastCaptureFailure["message"] = QString::fromUtf8(error.message_utf8);
        }
    }
}

QJsonObject DepthSdkClient::captureDiagnostics() const
{
    CxwlDepthVersionInfo version{};
    version.size = sizeof(version);
    CxwlDepth_GetVersionInfo(&version);
    auto device = m_capture.value("device_id").toString();
    if (device.isEmpty()) device = m_product.id.isEmpty() ? activeDeviceId() : m_product.id;
    QJsonObject diagnostics{
        {"sdk_version", QString::fromUtf8(version.version_utf8)},
        {"abi_version", int(version.abi_version)},
        {"device_id", device},
        {"connection_state", m_capture.value("connection_state").toString(
            m_status == CaptureStatus::Starting ? "connecting" : m_stopping ? "stopping" : "stopped")},
        {"connection_stage", connectionStage()},
        {"last_capture_failure", m_lastCaptureFailure.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                               : QJsonValue(m_lastCaptureFailure)}
    };
    if (const auto info = sessionDeviceInfo()) {
        diagnostics["profile_ready"] = bool(info->profile_ready);
        diagnostics["profile_matches_session"] = !device.isEmpty() && device == QString::fromUtf8(info->device_id_utf8);
        diagnostics["calibration_release"] = QString::fromUtf8(info->calibration_release_utf8);
    }
    return diagnostics;
}

void DepthSdkClient::dispatch()
{
    if (m_shuttingDown) return;
    m_dispatch.setInterval(0);
    const auto currentMode = m_mode;
    std::optional<quint64> currentEpoch;
    const auto previous = m_capture;
    const auto previousStatus = m_status;
    if (m_session) {
        m_capture = readJson([this](char **buffer, uint32_t *size) {
            return CxwlDepth_GetStateAlloc(m_session, buffer, size);
        }).object(); // Retain extended diagnostics (clear reason, USB details).
        CxwlDepthSessionStatus status{}; status.size = sizeof(status);
        if (CxwlDepth_GetSessionStatus(m_session, &status) == CXWL_DEPTH_OK) {
            if (status.mode == m_mode) currentEpoch = status.session_epoch;
            static const char *states[] = {"stopped", "connecting", "connected", "reconnecting", "stopping", "error"};
            static const char *errors[] = {"", "usb_setup_failed", "board_files_required", "capture_failed"};
            if (status.state < std::size(states)) m_capture["connection_state"] = states[status.state];
            if (status.error_category < std::size(errors)) m_capture["error"] = errors[status.error_category];
            m_capture["error_category"] = int(status.error_category);
            m_capture["device_id"] = QString::fromUtf8(status.device_id_utf8);
            m_capture["busy"] = bool(status.busy); m_capture["connection_stage"] = int(status.connection_stage);
            m_capture["video_available"] = bool(status.video_available); m_capture["depth_available"] = bool(status.depth_available);
            m_capture["retaining_display"] = bool(status.retaining_display); m_capture["video_fps"] = status.video_fps;
            m_capture["switch_active"] = bool(status.switch_active); m_capture["switch_estimated_ms"] = int(status.switch_estimated_ms);
            m_capture["board_files_device_id"] = QString::fromUtf8(status.board_files_device_id_utf8);
            if (negotiateMotion(status)) return;
        } else {
            m_motion.clearDeviceCapabilities();
            refreshMotionAvailability();
        }
    }
    if (m_status == CaptureStatus::Starting && m_capture.value("connection_state") == "connected")
        m_status = CaptureStatus::Running;
    const auto oldManager = m_managerState;
    refreshManager();
    const auto usb = m_managerState.value("usb").toObject();
    const auto maintenance = m_managerState.value("maintenance").toObject();
    if (usb["state"] == "enrolled") m_seenAttachment = usb["attachment_id"].toString();
    const bool connectedDeviceChanged = m_capture.value("connection_state") == "connected"
        && (previous.value("connection_state") != "connected"
            || m_capture.value("device_id") != previous.value("device_id"));
    if (std::exchange(m_devicesDirty, false) || connectedDeviceChanged) emit deviceChanged();
    if (usb != oldManager["usb"].toObject()) emit usbStatusChanged(usb);
    if (std::exchange(m_maintenanceDirty, false)) emit maintenanceChanged(maintenance);
    const auto recovery = m_managerState.value("recovery").toObject();
    if (std::exchange(m_recoveryDirty, false) || recovery != oldManager.value("recovery").toObject()) emit deviceRecoveryChanged(recovery);
    if (m_capture.value("switch_active").toBool() && !previous["switch_active"].toBool())
        emit imagingSwitchStarted(currentImagingScheme(), m_capture.value("switch_estimated_ms").toInt());
    if (!m_capture.value("switch_active").toBool() && previous["switch_active"].toBool()) {
        if (m_capture.value("depth_available").toBool()) emit imagingSwitchFinished();
        else emit imagingSwitchAborted();
    }
    if (previous["retaining_display"].toBool() && !retainingRecoveryDisplay()) emit recoveryDisplayExpired();
    if (std::exchange(m_clearDepth, false)) emit depthStreamCleared(m_capture.value("depth_clear_reason").toString());
    if (std::exchange(m_clearVideo, false)) emit streamCleared();
    if (!m_stopping) {
        const auto depth = std::exchange(m_depth, {});
        const auto metadata = std::exchange(m_depthMetadata, {});
        const auto native = std::exchange(m_native, {});
        const auto video = std::exchange(m_video, {});
        const auto sequence = m_videoSequence, epoch = m_videoEpoch;
        const auto time = m_videoTime;
        const auto generation = m_videoGeneration;
        const auto device = m_capture.value("device_id").toString();
        const auto videoDevice = m_videoDevice;
        if (currentMode == m_mode && currentEpoch && !depth.isEmpty() && device == m_depthDevice
            && metadata["generation"].toInteger(-1) == qint64(*currentEpoch))
            emit depthFrameReady(depth, metadata, native);
        if (!m_stopping && !m_shuttingDown && currentMode == m_mode && currentEpoch
            && epoch == *currentEpoch && device == videoDevice && !video.isNull())
            emit cameraFrameReady(video, sequence, time, epoch, generation);
    }
    if (m_capture != previous || m_managerState != oldManager || m_status != previousStatus) emit stateChanged();

    if (m_session && !m_stopping && m_status != CaptureStatus::StopFailed
        && m_capture.value("connection_state") == "error") {
        const auto reason = m_capture.value("error").toString();
        const auto repair = m_capture.value("board_files_device_id").toString();
        rememberCaptureFailure("capture", CXWL_DEPTH_OK);
        m_status = CaptureStatus::Failed;
        if (reason == "board_files_required") m_pendingBoardRepair = repair;
        beginDisconnect();
        if (m_pendingBoardRepair.isEmpty()) emit captureError(reason, usb);
        return;
    }

    if (m_scanning && !m_managerState.value("busy").toBool()) {
        m_scanning = false;
        const auto attachment = usb["attachment_id"].toString();
        if (usb["absent"].toBool()) {
            m_seenAttachment.clear();
            m_suppressNextAttachment = false;
        }
        if (usb["check_id"].toInteger() > 0 && !attachment.isEmpty() && attachment != m_seenAttachment) {
            m_seenAttachment = attachment;
            if (!std::exchange(m_suppressNextAttachment, false) && !m_request && !m_stopping)
                emit usbDiscovered(usb);
        }
    }
    if (m_request && !m_session && !m_scanning && !m_stopping && !m_usbChecking && !m_usbConfirming) {
        const auto request = *m_request;
        if (connectRequested() != CXWL_DEPTH_OK) {
            m_status = CaptureStatus::Failed;
            emit captureError(request.target == CXWL_DEPTH_TARGET_USB ? "usb_setup_failed" : "capture_failed", {});
        }
        emit stateChanged();
    }
}
