#include "TactileGloveWidget.h"
#include "TactileGloveDiagnostics.h"
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QDesktopServices>
#include <QUrl>
#include "../UiStyle.h"
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardPaths>
#include <QtConcurrentRun>
#include <QVBoxLayout>

using namespace tactileGlove;

void TactileGloveWidget::createDiagnosticControls(QVBoxLayout *layout)
{
    m_diagnose = new QPushButton;
    m_diagnose->setObjectName("gloveDiagnostics");
    m_diagnose->setMinimumHeight(30);
    m_diagnose->setProperty("tactileCompactControl",true);
    auto *diagnosticRow = UiStyle::wrappingRow(nullptr,6);
    layout->addLayout(diagnosticRow);
    diagnosticRow->addWidget(m_diagnose);
    m_diagnosticFolder = new QPushButton;
    m_diagnosticFolder->setObjectName("gloveDiagnosticFolder");
    m_diagnosticFolder->setProperty("tactileCompactControl",true);
    m_diagnosticFolder->setMinimumHeight(30);
    diagnosticRow->addWidget(m_diagnosticFolder);
    connect(m_diagnosticFolder,&QPushButton::clicked,this,[this] {
        if (m_diagnosticSaved)
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_diagnosticFile).absolutePath()));
    });
    m_diagnosticMessage = new QLabel;
    m_diagnosticMessage->setObjectName("gloveDiagnosticMessage");
    m_diagnosticMessage->setTextFormat(Qt::PlainText);
    m_diagnosticMessage->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    m_diagnosticMessage->setWordWrap(true);
    m_diagnosticMessage->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    layout->addWidget(m_diagnosticMessage);
    connect(m_diagnose, &QPushButton::clicked, this, &TactileGloveWidget::chooseDiagnostics);
    m_diagnosticTimer.setInterval(200);
    connect(&m_diagnosticTimer,&QTimer::timeout,this,[this] {
        if (m_clock.elapsed()-m_diagnosticStart >= GloveDiagnostic::DurationMs) finishDiagnostics();
        else translateDiagnostics();
    });
    connect(&m_diagnosticExport,&QFutureWatcher<QPair<bool,QString>>::finished,this,[this] {
        const auto result = m_diagnosticExport.result();
        m_diagnosticSaved = result.first;
        m_diagnosticMessage->setText(result.second);
        m_finishingDiagnostic = false;
        translateDiagnostics();
        inputControls();
    });
}

void TactileGloveWidget::translateDiagnostics()
{
    m_diagnosticFolder->setText(tr("Open folder"));
    m_diagnose->setAccessibleDescription(tr("Save an 8 s USB report with port details and raw sensor data locally. No upload."));
    const qint64 seconds = (GloveDiagnostic::DurationMs - (m_clock.elapsed()-m_diagnosticStart)+999)/1000;
    m_diagnose->setText(m_finishingDiagnostic ? tr("Saving diagnostics…") :
        m_tracedReader ? tr("Save now (%1 s left)").arg(qMax<qint64>(0,seconds)) : tr("Diagnose USB connection…"));
}

void TactileGloveWidget::chooseDiagnostics()
{
    if (m_tracedReader) { finishDiagnostics(); return; }
    const auto folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const auto name = "Glove-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + ".zip";
    QFileDialog dialog(this,tr("Save local USB diagnostics including raw sensor readings"), QDir(folder).filePath(name),
                       tr("Diagnostic archive (*.zip)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix("zip");
    if (dialog.exec() == QDialog::Accepted && !dialog.selectedFiles().isEmpty())
        startDiagnostics(dialog.selectedFiles().first());
}

bool TactileGloveWidget::startDiagnostics(const QString &file)
{
    if (!file.endsWith(".zip",Qt::CaseInsensitive) || source() != Source::Sdk || m_replay.isOpen() ||
        m_transport->currentIndex() != 0 || m_tracedReader || m_finishingDiagnostic || m_stoppingCapture)
        return false;
    m_diagnosticSaved = false;
    m_diagnosticFile = file;
    auto trace = std::make_shared<GloveDiagnostic>();
    trace->offline = m_offlineOnly || !m_manageCapture || qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1";
    trace->mapping = m_mapping;
    trace->wholeHandZero = m_stream.handTared();
    for (int i=0; i<RegionsPerHand; ++i) trace->zero[i] = m_stream.regions[i].zero;
    trace->hand = m_binding->currentIndex();
    trace->strict = m_strictUsb->isChecked();
    trace->legacy = m_wiring->currentData().toUInt() == CXG_USB_LEGACY_7;
    trace->hz = m_usbRate->value();
    trace->previousError = !m_inputError.isEmpty() ? m_inputError : m_captureStatus;
    trace->streamBefore = {{"packets",qint64(m_stream.packets)},{"gaps",qint64(m_stream.gaps)},
        {"malformed",qint64(m_stream.malformed)},{"duplicates",qint64(m_stream.duplicates)},
        {"out_of_order",qint64(m_stream.unordered)},{"restarts",qint64(m_stream.restarts)},
        {"lost_channel_mask",qint64(m_stream.health.lostChannels)},{"whole_hand_tare",m_stream.handTared()},
        {"recording",m_writer.active()},{"update_window_ms",m_alignmentWindow->value()}};
    m_diagnosticStart = m_clock.elapsed();
    trace->startUs = m_clock.nsecsElapsed()/1000;
    m_diagnosticTimer.start();
    if (m_reader) {
        m_tracedReader = m_reader;
        m_tracedReader->beginTrace(trace);
        m_diagnosticMessage->setText(tr("Checking the current USB session. Recording continues."));
    } else if (trace->offline) {
        trace->probe = true;
        trace->result = CXG_INVALID_STATE;
        trace->sessionError = QStringLiteral("Offline mode. No USB access.");
        saveDiagnostics(trace);
    } else {
        startDiagnosticProbe(trace);
    }
    translateDiagnostics();
    inputControls();
    return true;
}

void TactileGloveWidget::startDiagnosticProbe(const std::shared_ptr<GloveDiagnostic> &trace)
{
    m_captureRetry.stop();
    trace->probe = true;
    auto *worker = new GloveReader(m_clock,this,{},false,trace->legacy ? CXG_USB_LEGACY_7 : 0u,trace->hz,true);
    m_tracedReader = m_probe = worker;
    worker->beginTrace(trace);
    connect(worker,&QThread::finished,this,[this,worker] {
        worker->deleteLater();
        if (m_probe != worker) return;
        m_probe = nullptr;
        readerFinishedDiagnostics(worker);
        if (m_usbRequested && !m_reader) m_captureRetry.start(1);
    },Qt::QueuedConnection);
    worker->start();
    m_diagnosticMessage->setText(tr("Checking each USB channel. Temporary ports close automatically."));
}

void TactileGloveWidget::readerFinishedDiagnostics(GloveReader *reader)
{
    if (m_tracedReader != reader) return;
    auto trace = reader->endTrace();
    m_tracedReader = nullptr;
    trace->sessionError = reader->detail;
    trace->result = reader->result;
    if (!trace->probe && !trace->offline && !m_finishingDiagnostic && trace->frames.empty() &&
        reader->result != CXG_OK && gloveSdkError().isEmpty()) {
        // The normal connection failed before a frame. Its handles have closed.
        // Probe in tolerant mode to capture every missing, busy or duplicate port.
        trace->previousError += " " + reader->detail;
        trace->snapshots.clear();
        startDiagnosticProbe(trace);
        return;
    }
    saveDiagnostics(trace);
}

void TactileGloveWidget::finishDiagnostics()
{
    if (!m_tracedReader || m_finishingDiagnostic) return;
    m_diagnosticTimer.stop();
    if (m_probe) {
        m_finishingDiagnostic = true;
        m_probe->requestInterruption();
        translateDiagnostics();
        inputControls();
        return;
    }
    auto trace = m_tracedReader->endTrace();
    m_tracedReader = nullptr;
    saveDiagnostics(trace);
}

void TactileGloveWidget::saveDiagnostics(std::shared_ptr<GloveDiagnostic> trace)
{
    m_diagnosticTimer.stop();
    trace->elapsedMs = m_clock.elapsed()-m_diagnosticStart;
    m_finishingDiagnostic = true;
    m_diagnosticMessage->clear();
    translateDiagnostics();
    inputControls();
    m_diagnosticExport.setFuture(QtConcurrent::run([trace=std::move(trace),path=m_diagnosticFile] {
        QString summary;
        const auto error = trace->write(path,summary);
        if (!error.isEmpty()) return qMakePair(false,tr("Cannot save USB report. %1").arg(error));
        return qMakePair(true,tr("Diagnostics saved locally. %1\n%2").arg(summary,QDir::toNativeSeparators(path)));
    }));
}

void TactileGloveWidget::stopDiagnostics()
{
    m_diagnosticTimer.stop();
    if (m_probe) {
        m_probe->disconnect(this);
        m_probe->requestInterruption();
        m_probe->wait();
        readerFinishedDiagnostics(m_probe);
        m_probe = nullptr;
    } else if (m_tracedReader) {
        finishDiagnostics();
    }
    m_diagnosticExport.waitForFinished();
}
