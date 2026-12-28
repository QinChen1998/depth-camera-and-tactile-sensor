#include "TactileGloveWidget.h"

#include "TactileGloveSdk.h"
#include "shared/TactileViewControls.h"
#include <QComboBox>
#include <QPromise>
#include <QtConcurrentRun>
#include <QDir>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QToolButton>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressDialog>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <algorithm>

using namespace tactileGlove;

namespace {
QString droppedRecording(const QMimeData *mime)
{
    const auto urls = mime->urls();
    if (urls.size() != 1 || !urls.front().isLocalFile()) return {};
    const auto path = urls.front().toLocalFile();
    return path.endsWith(".tglv", Qt::CaseInsensitive) ? path : QString{};
}
}

void TactileGloveWidget::dragEnterEvent(QDragEnterEvent *event)
{
    if (!m_writer.active() && !droppedRecording(event->mimeData()).isEmpty()) event->acceptProposedAction();
}

void TactileGloveWidget::dropEvent(QDropEvent *event)
{
    const auto path = droppedRecording(event->mimeData());
    if (m_writer.active() || path.isEmpty()) return;
    playRecording(path);
    event->acceptProposedAction();
}

void TactileGloveWidget::createRecordingControls(QVBoxLayout *layout)
{
    setAcceptDrops(true);
    const auto button = [](const char *name, QWidget *parent) {
        auto *result = new QPushButton(parent);
        result->setObjectName(QLatin1String(name));
        return result;
    };
    auto *captureActions = new QWidget;
    auto *captureRow = new QHBoxLayout(captureActions);
    captureRow->setContentsMargins(0, 0, 0, 0);
    m_captureRecord = button("gloveRecord", captureActions);
    m_openRecording = button("gloveOpenRecording", captureActions);
    m_captureExport = button("gloveExportCsv", captureActions);
    captureRow->addWidget(m_captureRecord);
    captureRow->addWidget(m_openRecording);
    captureRow->addWidget(m_captureExport);
    layout->addWidget(captureActions);

    m_playbackActions = new QWidget;
    auto *playback = new QVBoxLayout(m_playbackActions);
    playback->setContentsMargins(0, 0, 0, 0);
    auto *playRow = new QHBoxLayout;
    m_playPause = button("gloveReplayPause", m_playbackActions);
    m_exitReplay = button("gloveExitReplay", m_playbackActions);
    m_timeLabel = new QLabel(m_playbackActions);
    m_timeLabel->setObjectName("gloveRecordingTime");
    m_timeLabel->setAlignment(Qt::AlignCenter);
    m_timeLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_timeLabel->setWordWrap(true);
    playRow->addWidget(m_playPause);
    playRow->addWidget(m_timeLabel, 1);
    playRow->addWidget(m_exitReplay);
    playback->addLayout(playRow);
    m_timeline = new QSlider(Qt::Horizontal, m_playbackActions);
    m_timeline->setObjectName("gloveReplayTimeline");
    m_timeline->setTracking(false);
    auto *steps = new QHBoxLayout;
    const auto step = [this](const char *name, int direction) {
        auto *control = new QToolButton(m_playbackActions);
        control->setObjectName(QLatin1String(name));
        control->setArrowType(direction < 0 ? Qt::LeftArrow : Qt::RightArrow);
        control->setAutoRepeat(true);
        control->setAutoRepeatInterval(80);
        connect(control, &QToolButton::clicked, this, [this, direction] {
            if (m_replay.isOpen()) seekReplay(m_replayIndex + direction);
        });
        return control;
    };
    m_previousFrame = step("glovePreviousFrame", -1);
    m_nextFrame = step("gloveNextFrame", 1);
    steps->addWidget(m_previousFrame);
    steps->addWidget(m_timeline, 1);
    steps->addWidget(m_nextFrame);
    m_replaySpeed = new TactileSettingsCombo;
    m_replaySpeed->setObjectName("gloveReplaySpeed");
    for (const int quarters : {1, 2, 4, 8, 16})
        m_replaySpeed->addItem(QString::number(quarters / 4.) + QStringLiteral("×"), quarters);
    m_replaySpeed->setCurrentIndex(m_replaySpeed->findData(m_replayRateQuarters));
    steps->addWidget(m_replaySpeed);
    connect(m_replaySpeed, &QComboBox::currentIndexChanged, this, [this] {
        const bool running = m_replay.isOpen() && !m_replayPaused && !m_replayFinished;
        if (running) {
            m_replayTimer.stop();
            m_replayAnchorUs = streamNow();
            m_replayStart = m_clock.nsecsElapsed() / 1000;
        }
        m_replayRateQuarters = m_replaySpeed->currentData().toInt();
        if (running) advanceReplay();
    });
    playback->addLayout(steps);
    layout->addWidget(m_playbackActions);
    m_recordStatus = new QLabel;
    m_recordStatus->setObjectName("gloveRecordingStatus");
    m_recordStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_recordStatus->setWordWrap(true);
    m_recordStatus->setTextFormat(Qt::PlainText);
    m_recordStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(m_recordStatus);

    connect(m_captureRecord, &QPushButton::clicked, this, [this] {
        if (m_writer.active()) {
            drainUsb();
            finishCapture();
            publish();
            return;
        }
        const auto directory = QFileDialog::getExistingDirectory(this, tr("Choose a recording folder"),
                                      QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
        if (!directory.isEmpty()) startRecording(directory);
    });
    connect(m_openRecording, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, tr("Open a glove recording"), m_recordingPath,
                                                      tr("Touch glove recordings (*.tglv)"));
        if (!path.isEmpty()) playRecording(path);
    });
    auto *openShortcut = new QShortcut(QKeySequence::Open, this);
    openShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(openShortcut, &QShortcut::activated, m_openRecording, &QPushButton::click);
    connect(m_captureExport, &QPushButton::clicked, this, [this] {
        const auto input = m_recordingPath;
        const auto target = QFileDialog::getSaveFileName(this, tr("Export all physical points"),
            QFileInfo(input).dir().filePath(QFileInfo(input).completeBaseName() + ".csv"), tr("CSV files (*.csv)"));
        if (!target.isEmpty()) exportCsv(target);
    });
    connect(&m_export, &QFutureWatcher<QString>::finished, this, [this] {
        if (m_exportProgress) {
            m_exportProgress->close();
            m_exportProgress->deleteLater();
            m_exportProgress = nullptr;
        }
        if (!m_export.isCanceled()) m_recordStatusText = m_export.result();
        updateRecordingControls();
    });
    connect(m_timeline, &QSlider::valueChanged, this, [this](int index) { seekReplay(index); });
    connect(m_exitReplay, &QPushButton::clicked, this, [this] {
        changeSource(false);
    });
    connect(m_playPause, &QPushButton::clicked, this, [this] {
        if (!m_replay.isOpen())
            return;
        if (m_replayFinished) {
            playRecording(m_recordingPath);
        } else if (m_replayPaused) {
            resumeReplay();
        } else {
            m_replayPaused = true;
            m_replayTimer.stop();
        }
        publish();
    });
    connect(m_timeline, &QSlider::sliderPressed, this, [this] {
        m_replayPaused = true;
        m_replayTimer.stop();
        updateReplayPosition();
    });
    m_replayTimer.setSingleShot(true);
    m_replayTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_replayTimer, &QTimer::timeout, this, &TactileGloveWidget::advanceReplay);
}

void TactileGloveWidget::exportCsv(const QString &target)
{
    if (m_export.isRunning() || m_recordingPath.isEmpty() || m_writer.active()) return;
    auto *progress = new QProgressDialog(tr("Exporting physical points…"), tr("Cancel"), 0, 0, this);
    m_exportProgress = progress;
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(250);
    progress->setAutoClose(false);
    connect(progress, &QProgressDialog::canceled, &m_export, &QFutureWatcher<QString>::cancel);
    connect(&m_export, &QFutureWatcher<QString>::progressRangeChanged, progress, &QProgressDialog::setRange);
    connect(&m_export, &QFutureWatcher<QString>::progressValueChanged, progress, &QProgressDialog::setValue);
    m_captureExport->setEnabled(false);
    m_export.setFuture(QtConcurrent::run([input = m_recordingPath, right = m_recordingRightHand, target](QPromise<QString> &promise) {
        QString error;
        const bool ok = exportGloveRecording(input, target, right, error, [&promise](int i, int total) {
            if (!i) promise.setProgressRange(0, total);
            promise.setProgressValue(i);
            return !promise.isCanceled();
        });
        promise.addResult(ok ? tr("CSV saved to %1").arg(QDir::toNativeSeparators(target))
                             : tr("CSV export failed: %1").arg(error));
    }));
}

bool TactileGloveWidget::startRecording(const QString &directory)
{
    if (directory.isEmpty() || m_writer.active() || !listening() || m_replay.isOpen() || !m_binding->currentIndex())
        return false;
    // A native folder dialog can suspend the Qt event loop. Drain snapshots
    // received before the click so they never become part of this recording.
    drainUsb();
    drainUdp();
    if (!m_stream.available(streamNow())) {
        m_recordStatusText = tr("No recent glove frames. Check the connection and try again.");
        updateRecordingControls();
        return false;
    }
    RecordingContext context;
    context.rightHand = m_binding->currentIndex() == 2;
    context.source = m_usbRequested ? QStringLiteral("usb") : QStringLiteral("udp");
    context.mapping = m_mapping;
    context.wholeHandZero = m_stream.handTared();
    for (int r = 0; r < RegionsPerHand; ++r) context.zero[r] = m_stream.regions[r].zero;
    QString error;
    if (m_writer.start(directory, context, error)) {
        m_recordStatusText.clear();
    } else {
        m_recordStatusText = tr("Could not start recording: %1").arg(error);
    }
    publish();
    return m_writer.active();
}

void TactileGloveWidget::updateRecordingControls()
{
    const bool live = listening();
    const bool recording = m_writer.active();
    const bool playback = m_replay.isOpen();
    auto title = tr("Connection settings");
    if (playback)
        title = tr("Recording") + QStringLiteral("  ·  ") + QFileInfo(m_recordingPath).fileName();
    else if (source() == Source::Sdk && !gloveSdkVersion().isEmpty())
        title += QStringLiteral("  ·  CXWL SDK ") + gloveSdkVersion();
    if (title != m_connectionTitle->text()) m_connectionTitle->setText(title);
    m_captureRecord->setVisible(source() == Source::Sdk && !playback && !m_offlineOnly);
    m_openRecording->setVisible(!recording);
    m_captureExport->setVisible(!recording && !m_recordingPath.isEmpty());
    const bool configurable = !recording && !m_tracedReader;
    m_device->setEnabled(configurable);
    m_transport->setEnabled(configurable);
    m_captureRecord->setText(recording ? tr("Stop recording") : tr("Record"));
    m_openRecording->setText(tr("Open recording…"));
    m_captureExport->setText(tr("Export CSV…"));
    m_captureRecord->setEnabled(recording ||
        (live && !playback && m_binding->currentIndex() && m_stream.available(streamNow()) && !m_mapping.version.isEmpty()));
    m_openRecording->setEnabled(configurable);
    m_captureExport->setEnabled(!recording && !m_export.isRunning() && !m_recordingPath.isEmpty());
    m_binding->setEnabled(configurable && (!playback || !m_replay.context()));
    if (recording) {
        m_tare->setEnabled(false);
        m_tareHand->setEnabled(false);
    }
    m_playbackActions->setVisible(playback);
    m_exitReplay->setText(tr("Close recording"));
    m_timeline->setAccessibleName(tr("Recording timeline"));
    m_replaySpeed->setAccessibleName(tr("Playback speed"));
    m_previousFrame->setAccessibleName(tr("Previous frame"));
    m_nextFrame->setAccessibleName(tr("Next frame"));
    m_recordStatus->setText(recording ? tr("Recording · %1 frames").arg(m_writer.frames()) : m_recordStatusText);
    m_recordStatus->setVisible(recording || !m_recordStatusText.isEmpty());
    updateReplayPosition();
}

void TactileGloveWidget::updateReplayPosition()
{
    if (!m_replay.isOpen()) return;
    const qint64 now = m_clock.elapsed();
    if (!m_replayFinished && !m_replayPaused && m_replayIndex > 0 && m_lastTimelineMs >= 0 &&
        now - m_lastTimelineMs < 33) return;
    m_lastTimelineMs = now;
    const QSignalBlocker block(m_timeline);
    m_timeline->setRange(0, m_replay.frames() - 1);
    if (!m_timeline->isSliderDown())
        m_timeline->setValue(std::max(0, m_replayIndex));
    m_previousFrame->setEnabled(m_replayIndex > 0);
    m_nextFrame->setEnabled(m_replayIndex + 1 < m_replay.frames());
    m_playPause->setEnabled(m_replay.frames() > 1);
    m_playPause->setText(m_replayFinished ? tr("Replay") : m_replayPaused ? tr("Play") : tr("Pause"));
    m_timeLabel->setText(tr("%1 / %2 s").arg(m_replayPositionUs / 1e6, 0, 'f', 3)
                         .arg(m_replay.durationUs() / 1e6, 0, 'f', 3)
                         + QStringLiteral("\n") + tr("Frame %1 / %2").arg(m_replayIndex + 1).arg(m_replay.frames()));
}

void TactileGloveWidget::finishCapture(const QString &reason)
{
    if (!m_writer.active()) return;
    const auto frames = m_writer.frames();
    QString error;
    const auto path = m_writer.finish(error);
    if (!path.isEmpty()) {
        m_recordingPath = path;
        m_recordingRightHand = m_binding->currentIndex() == 2;
        m_recordStatusText = tr("Saved %1 frames to %2").arg(frames).arg(QDir::toNativeSeparators(path));
    } else {
        m_recordStatusText = error.isEmpty() ? tr("Recording contained no frames.") : error;
    }
    if (!reason.isEmpty())
        m_recordStatusText += "\n" + reason;
}

void TactileGloveWidget::appendCapture(const QByteArray &packet)
{
    if (!m_writer.active()) return;
    QString error;
    if (!m_writer.append(packet, m_stream.frameSeq, m_stream.publishedUs, error))
        finishCapture(error);
}

void TactileGloveWidget::stopPlayback()
{
    if (m_replay.isOpen())
        m_mapping = InstallationMap::sequentialDefault(m_binding->currentIndex() == 2);
    m_replay.close();
    m_replayTimer.stop();
    m_replayPending = false;
    if (m_offlineOnly && m_device->count() > 1) {
        const QSignalBlocker block(m_device);
        m_device->removeItem(m_device->findData(int(Source::Sdk)));
    }
    m_lastTimelineMs = -1;
    m_replayIndex = -1;
    m_replayPositionUs = 0;
    m_replayAnchorUs = 0;
    m_lastTimelineMs = -1;
    m_replayPaused = m_replayFinished = false;
}

void TactileGloveWidget::playRecording(const QString &path)
{
    if (m_writer.active() || path.isEmpty()) return;
    QString error;
    GloveRecordingReader next;
    if (!gloveSdkError().isEmpty() || !next.open(path, error)) {
        m_recordStatusText = error.isEmpty() ? tr("Glove SDK error: %1").arg(gloveSdkError()) : error;
        updateRecordingControls();
        return;
    }
    // A bad file must not tear down a healthy USB stream or the previous replay.
    stopInput();
    m_replay = std::move(next);
    m_autoListen = false;
    const auto &context = m_replay.context();
    const int binding = context ? (context->rightHand ? 2 : 1) : std::max(1, m_binding->currentIndex());
    const QSignalBlocker blockHand(m_binding), blockSource(m_device);
    if (m_offlineOnly) m_device->addItem(tr("Recording"), int(Source::Sdk));
    m_device->setCurrentIndex(m_device->findData(int(Source::Sdk)));
    m_binding->setCurrentIndex(binding);
    m_mapping = context ? context->mapping : InstallationMap::sequentialDefault(binding == 2);
    m_stream.health.configure(m_mapping);
    if (context)
        m_stream.restoreZero(context->zero, context->wholeHandZero);
    m_recordingPath = path;
    m_recordingRightHand = binding == 2;
    m_recordStatusText = context && context->missingPublishedFrames ? tr("Recorded gaps · %1 frames").arg(context->missingPublishedFrames) : QString();
    selectSourceHand();
    m_frameTimer.setInterval(MeasuredRefreshMs);
    restoreFilterSettings();
    m_replayStart = m_clock.nsecsElapsed() / 1000;
    advanceReplay();
    applySettings();
}

void TactileGloveWidget::advanceReplay()
{
    if (!m_replay.isOpen() || m_replayPaused || m_replayFinished) return;
    const auto elapsed = quint64(streamNow());
    for (int n = 0; n < 64 && m_replayIndex + 1 < m_replay.frames(); ++n) {
        if (!m_replayPending) {
            if (!m_replay.readNative(m_replayIndex + 1, m_pendingReplayFrame)) {
                displayInputError(tr("Invalid or incomplete TGLV recording."));
                return;
            }
            m_replayPending = true;
        }
        const auto due = m_pendingReplayFrame.published_us - m_replay.firstUs();
        if (due < m_replayPositionUs) {
            displayInputError(tr("Invalid or incomplete TGLV recording."));
            return;
        }
        if (due > elapsed) {
            // Schedule from the original recording clock. Early/late timer delivery
            // never changes the timestamps used by freshness checks and curves.
            const quint64 usPerMs = 250 * m_replayRateQuarters;
            const auto delay = (due - elapsed + usPerMs - 1) / usPerMs;
            m_replayTimer.start(int(std::min<quint64>(delay, 60000)));
            updateReplayPosition();
            return;
        }
        if (!m_stream.accept(m_pendingReplayFrame, qint64(due))) {
            displayInputError(tr("Invalid or incomplete TGLV recording."));
            return;
        }
        ++m_replayIndex;
        m_replayPositionUs = due;
        m_replayPending = false;
    }
    if (m_replayIndex + 1 == m_replay.frames()) {
        m_replayFinished = true;
        publish();
    } else {
        updateReplayPosition();
        m_replayTimer.start(0);
    }
}

void TactileGloveWidget::resumeReplay()
{
    m_replayPaused = false;
    m_replayAnchorUs = qint64(m_replayPositionUs);
    m_replayStart = m_clock.nsecsElapsed() / 1000;
    m_lastTimelineMs = -1;
    advanceReplay();
}

void TactileGloveWidget::rebindReplay()
{
    const QSignalBlocker block(m_binding);
    if (!m_binding->currentIndex()) m_binding->setCurrentIndex(1);
    const bool running = !m_replayPaused && !m_replayFinished;
    m_recordingRightHand = m_binding->currentIndex() == 2;
    m_mapping = InstallationMap::sequentialDefault(m_recordingRightHand);
    selectSourceHand();
    seekReplay(m_replayIndex, true);
    if (running && m_replay.isOpen() && !m_replayFinished) resumeReplay();
    applySettings();
}

void TactileGloveWidget::seekReplay(int index, bool rebuild)
{
    if (!m_replay.isOpen() || index < 0 || index >= m_replay.frames() || (!rebuild && index == m_replayIndex)) return;
    m_replayTimer.stop();
    m_replayPending = false;
    CxgFrame frame{};
    const auto invalid = [this] { displayInputError(tr("Invalid or incomplete TGLV recording.")); };
    if (!m_replay.readNative(index, frame)) return invalid();
    const auto target = frame.published_us;
    if (!rebuild && index == m_replayIndex + 1) {
        if (!m_stream.accept(frame, qint64(target - m_replay.firstUs()))) return invalid();
        m_replayIndex = index;
        m_replayPositionUs = target - m_replay.firstUs();
        m_replayPaused = true;
        m_replayFinished = index + 1 == m_replay.frames();
        publish();
        return;
    }
    // Locate the start of the visible history with a bounded binary search, then
    // decode it once, in order. Never prime the filters with a future frame.
    int first = std::max(0, index - 4095);
    int high = index;
    while (first < high) {
        const int mid = first + (high - first) / 2;
        if (!m_replay.readNative(mid, frame) || frame.published_us > target) return invalid();
        if (target - frame.published_us > 10000000) first = mid + 1;
        else high = mid;
    }
    m_stream = {};
    m_stream.health.configure(m_mapping);
    if (const auto &context = m_replay.context())
        m_stream.restoreZero(context->zero, context->wholeHandZero);
    for (int i = first; i <= index; ++i) {
        if (!m_replay.readNative(i, frame) ||
            !m_stream.accept(frame, qint64(frame.published_us - m_replay.firstUs()))) return invalid();
    }
    m_replayIndex = index;
    m_replayPositionUs = target - m_replay.firstUs();
    m_replayPaused = true;
    m_replayFinished = index + 1 == m_replay.frames();
    publish();
}
