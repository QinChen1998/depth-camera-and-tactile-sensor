#include "TactileGloveWidget.h"
#include "TactileGloveSdk.h"

#include <QComboBox>
#include <QSettings>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>

using namespace tactileGlove;

TactileGloveWidget::~TactileGloveWidget()
{
    stopDiagnostics();
    m_export.cancel();
    m_export.waitForFinished();
    if (m_reader) {
        m_reader->disconnect(this);
        m_reader->requestInterruption();
        m_reader->wait();
        if (!m_stoppingCapture) drainUsb();
    }
    stopInput();
}

void TactileGloveWidget::enableLiveCapture()
{
    const int sdkIndex = m_device->findData(int(Source::Sdk));
    if (m_manageCapture || sdkIndex < 0 || m_offlineOnly || qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1")
        return;
    m_manageCapture = true;
    m_autoListen = true;
    QSettings settings;
    m_port->setValue(settings.value("tactileGlove/live/port", 45454).toInt());
    {
        const QSignalBlocker block(m_binding);
        m_binding->setCurrentIndex(settings.value("tactileGlove/live/hand", 1).toInt() == 2 ? 2 : 1);
    }
    m_device->setCurrentIndex(sdkIndex);
}

bool TactileGloveWidget::listening() const
{
    return m_usbRequested || m_socket.state() == QAbstractSocket::BoundState;
}

void TactileGloveWidget::closeLivePanel()
{
    if (!m_manageCapture || m_replay.isOpen()) return;
    m_autoListen = true;
    if (source() == Source::Sdk) stopInput();
}

void TactileGloveWidget::startCapture()
{
    if (!m_usbRequested || m_reader || m_probe || m_offlineOnly || qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1")
        return;
    m_captureStatus = tr("Connecting to USB %1 at %2 Hz…").arg(m_wiring->currentIndex() ? "A–G" : "A–E").arg(m_usbRate->value());
    attachCaptureReader(new GloveReader(m_clock, this, {}, m_strictUsb->isChecked(),
                                         m_wiring->currentData().toUInt(), m_usbRate->value()));
}

void TactileGloveWidget::attachCaptureReader(GloveReader *reader)
{
    m_stream.health.configure(m_mapping);
    m_reader = reader;
    connect(reader, &GloveReader::framesReady, this, &TactileGloveWidget::drainUsb, Qt::QueuedConnection);
    connect(reader, &QThread::finished, this, [this, reader] {
        reader->deleteLater();
        if (m_reader != reader) return;
        if (!m_stoppingCapture) drainUsb();
        if (m_tracedReader == reader) readerFinishedDiagnostics(reader);
        m_reader = nullptr;
        const bool stopped = m_stoppingCapture;
        m_stoppingCapture = false;
        if (!m_usbRequested) {
            inputControls(); // Re-enable diagnostics once the previous reader has released its ports.
            return;
        }
        if (stopped) {
            // A quick reconnect waits until all old handles have actually been released.
            startCapture();
            return;
        }
        finishCapture(tr("USB capture stopped."));
        m_stream = {};
        const auto detail = reader->detail;
        switch (reader->result) {
        case CXG_MISSING_CHANNEL:
            m_captureStatus = tr("Missing USB channels: %1. Retrying in 3 s.").arg(detail.section(':', -1).trimmed());
            break;
        case CXG_DUPLICATE_CHANNEL:
            m_captureStatus = tr("Duplicate USB channels: %1. Connect one glove.").arg(detail.section(':', -1).trimmed());
            break;
        case CXG_PORT_BUSY:
            m_captureStatus = tr("A USB port is busy. Close other readers. Retrying in 3 s.");
            break;
        case CXG_DISCONNECTED:
            m_captureStatus = tr("Glove disconnected. Retrying in 3 s.");
            break;
        default:
            m_captureStatus = tr("Glove SDK error: %1").arg(detail);
            break;
        }
        if (!m_probe) m_captureRetry.start(3000);
        publish();
    }, Qt::QueuedConnection);
    reader->start();
}

void TactileGloveWidget::drainUsb()
{
    if (!m_reader || !m_usbRequested || m_stoppingCapture) return;
    for (const auto &sample : m_reader->takePending()) {
        const auto restarts = m_stream.restarts;
        if (!m_stream.accept(sample.frame, sample.arrivalUs)) continue;
        m_captureStatus.clear();
        if (m_writer.active()) {
            if (m_stream.restarts != restarts)
                finishCapture(tr("The source restarted. Start a new recording for the new stream."));
            else
                appendCapture(encodeSdkFrame(sample.frame));
        }
    }
}
