#include "TactileGloveWidget.h"
#include "TactileGloveCanvas.h"
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QNetworkDatagram>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QtEndian>
#include <algorithm>
#include <limits>

using namespace tactileGlove;

TactileGloveWidget::Source TactileGloveWidget::source() const
{
    return Source(m_device->currentIndex());
}
bool TactileGloveWidget::wireView() const
{
    return source() != Source::Simulation && m_dataView->currentIndex() == 0;
}
bool TactileGloveWidget::optimizedReadings() const
{
    return m_readoutMode->isChecked() && !wireView();
}
bool TactileGloveWidget::boundArray() const
{
    return m_binding->currentIndex() - 1 == m_selectedArray / RegionsPerHand;
}

qint64 TactileGloveWidget::streamNow() const
{
    if (source() == Source::Udp)
        return m_clock.nsecsElapsed() / 1000;
    if (source() == Source::Recording && !m_replayFinished && m_recording.isOpen())
        return m_clock.nsecsElapsed() / 1000 - m_replayStart;
    return std::max<qint64>(0, m_stream.arrivalUs); // Inspect the final snapshot at its recorded time.
}

void TactileGloveWidget::stopInput()
{
    m_replayTimer.stop();
    m_recording.close();
    m_nextPacket.clear();
    m_socket.close();
    m_captureRetry.stop();
    if (m_capture.state() != QProcess::NotRunning && !m_stoppingCapture) {
        m_stoppingCapture = true;
        m_capture.closeWriteChannel();
    }
    m_captureStatus.clear();
    m_peerPort = 0;
    m_replayFinished = false;
    m_inputError.clear();
    m_stream = {};
}

void TactileGloveWidget::changeSource()
{
    stopInput();
    const bool bound = source() != Source::Simulation && m_binding->currentIndex() > 0;
    m_mapping = bound ? InstallationMap::sequentialDefault() : InstallationMap{};
    m_mappingName.clear();
    m_simulation.setPreset(Preset(m_preset->currentIndex()), m_clock.nsecsElapsed());
    m_frameTimer.setInterval(source() == Source::Simulation ? 1000 / MaximumSimulationHz : 33);
    if (bound && m_hands == DisplayHands::Both) {
        m_selectedArray = arrayIndex(Hand(m_binding->currentIndex() - 1), m_selectedArray % RegionsPerHand);
        rebuildArrays();
    }
    restoreFilterSettings();
    applySettings();
    if (m_frameTimer.isActive())
        refreshFrame();
}

void TactileGloveWidget::displayInputError(const QString &message)
{
    m_inputError = message;
    m_recording.close();
    m_replayTimer.stop();
    m_nextPacket.clear();
    publish();
}

void TactileGloveWidget::activateInput()
{
    const auto mode = source();
    if (mode == Source::Simulation || m_binding->currentIndex() == 0)
        return;
    if (m_socket.state() == QAbstractSocket::BoundState || m_recording.isOpen()) {
        stopInput();
        publish();
        return;
    }
    QString path;
    if (mode == Source::Recording) {
        path = QFileDialog::getOpenFileName(this, tr("Open glove recording"), {}, tr("TouchGlove packets (*.tglv)"));
        if (path.isEmpty())
            return;
    }
    stopInput();
    if (mode == Source::Udp) {
        if (m_socket.bind(QHostAddress::LocalHost, quint16(m_port->value()), QUdpSocket::DontShareAddress)) {
            m_dataView->setCurrentIndex(1);
            if (m_manageCapture) {
                QSettings settings;
                settings.setValue("tactileGlove/live/hand", m_binding->currentIndex());
                settings.setValue("tactileGlove/live/port", m_socket.localPort());
                startCapture();
            }
        } else
            m_inputError = tr("Cannot listen on 127.0.0.1:%1 · %2").arg(m_port->value()).arg(m_socket.errorString());
    } else {
        playRecording(mode == Source::Snapshot ? QStringLiteral(":/tactile-glove-data/measured-snapshot.tglv") : path);
    }
    publish();
}

void TactileGloveWidget::playRecording(const QString &path)
{
    if ((source() != Source::Recording && source() != Source::Snapshot) || !m_binding->currentIndex())
        return;
    stopInput();
    m_recording.setFileName(path);
    if (!m_recording.open(QIODevice::ReadOnly) || !m_recording.size() || m_recording.size() % PacketBytes) {
        displayInputError(tr("Recording is unreadable or contains an incomplete packet."));
        return;
    }
    m_nextPacket = m_recording.read(PacketBytes);
    WireFrame first;
    if (!decodeGloveFrame(m_nextPacket, first)) {
        displayInputError(tr("Invalid TGLV recording."));
        return;
    }
    m_dataView->setCurrentIndex(1);
    m_firstPublished = m_nextPublished = first.publishedUs;
    m_replayStart = m_clock.nsecsElapsed() / 1000;
    advanceReplay();
    publish();
}

void TactileGloveWidget::advanceReplay()
{
    const auto elapsed = quint64(std::max<qint64>(0, m_clock.nsecsElapsed() / 1000 - m_replayStart));
    for (int n = 0; n < 64 && !m_nextPacket.isEmpty(); ++n) {
        const auto due = m_nextPublished - m_firstPublished;
        if (due > elapsed) {
            m_replayTimer.start(int(std::min<quint64>((due - elapsed) / 1000 + 1, 60000)));
            return;
        }
        if (!m_stream.accept(m_nextPacket, qint64(due))) {
            displayInputError(tr("Invalid TGLV recording."));
            return;
        }
        if (m_recording.atEnd()) {
            m_nextPacket.clear();
            m_recording.close();
            m_replayFinished = true;
            publish();
            return;
        }
        m_nextPacket = m_recording.read(PacketBytes);
        WireFrame next;
        if (!decodeGloveFrame(m_nextPacket, next) || next.publishedUs <= m_nextPublished ||
            next.publishedUs - m_firstPublished > quint64(std::numeric_limits<qint64>::max())) {
            displayInputError(tr("Invalid TGLV recording."));
            return;
        }
        m_nextPublished = next.publishedUs;
    }
    if (!m_nextPacket.isEmpty())
        m_replayTimer.start(0);
}

void TactileGloveWidget::drainUdp()
{
    if (m_socket.state() != QAbstractSocket::BoundState)
        return;
    for (int i = 0; i < 64 && m_socket.hasPendingDatagrams(); ++i) {
        const auto datagram = m_socket.receiveDatagram(PacketBytes + 1);
        if (datagram.senderAddress() != QHostAddress::LocalHost)
            continue;
        const auto now = streamNow();
        const auto port = quint16(datagram.senderPort());
        if (m_peerPort && port != m_peerPort) {
            if (m_stream.available(now))
                continue;
            WireFrame first;
            if (!decodeGloveFrame(datagram.data(), first)) {
                ++m_stream.malformed;
                continue;
            }
            m_stream = {};
        }
        if (m_stream.accept(datagram.data(), now))
            m_peerPort = port;
    }
    if (m_socket.hasPendingDatagrams())
        QTimer::singleShot(0, this, &TactileGloveWidget::drainUdp);
}

QString TactileGloveWidget::inputStatus() const
{
    if (!m_inputError.isEmpty())
        return m_inputError;
    if (m_binding->currentIndex() == 0)
        return tr("Bind this stream to one hand.");
    if (!m_captureStatus.isEmpty() && !m_stream.available(streamNow()))
        return m_captureStatus;
    if (!m_stream.packets)
        return m_socket.state() == QAbstractSocket::BoundState
                   ? tr("Listening on 127.0.0.1:%1 · waiting for UDP · invalid %2")
                         .arg(m_port->value())
                         .arg(m_stream.malformed)
                   : tr("Ready");
    const auto now = streamNow();
    const bool connected = m_stream.available(now);
    const int region = m_selectedArray % RegionsPerHand;
    const auto &p = m_stream.regions[region];
    const QString states[]{QString(),           tr("Waiting for first sample"), tr("Valid"), tr("No response"),
                           tr("Invalid reply"), tr("Serial disconnected")};
    const auto span = m_stream.spanUs(now);
    const auto ms = [](quint64 us) { return QString::number(us * .001, 'f', 2); };
    const auto summary = tr("frame %1 · gaps %2 · invalid %3 · skew %4 ms")
                             .arg(m_stream.frameSeq)
                             .arg(m_stream.gaps)
                             .arg(m_stream.malformed)
                             .arg(span ? ms(*span) : QStringLiteral("—"));
    const auto regionText =
        !boundArray()
            ? tr("Unbound hand · offline")
            : tr("%1 · seq %2 · age %3 ms · reused %4 · skipped %5")
                  .arg(p.orderingError ? tr("Invalid region sequence or time") : p.last.status == 2 && !m_stream.fresh(region, now) ? tr("Stale") : states[p.last.status])
                  .arg(p.last.seq)
                  .arg(p.last.count ? ms(m_stream.ageUs(region, now)) : QStringLiteral("—"))
                  .arg(p.reused)
                  .arg(p.skipped);
    const auto state = !connected         ? tr("UDP stream interrupted")
                       : m_replayFinished ? tr("Recorded time · paused")
                                          : tr("Receiving");
    auto timeStatus=summary;
    if (span && *span > quint64(m_alignmentWindow->value())*1000) timeStatus+=tr(" (outside reply window)");
    return state + QStringLiteral(" · ") + timeStatus + QStringLiteral("\n") + regionText;
}

void TactileGloveWidget::inputControls()
{
    const bool sim = source() == Source::Simulation;
    const bool bound = m_socket.state() == QAbstractSocket::BoundState, playing = m_recording.isOpen();
    const bool udp = source() == Source::Udp;
    m_binding->parentWidget()->setVisible(!sim);
    m_dataView->parentWidget()->setVisible(!sim);
    m_readoutMode->parentWidget()->setVisible(!wireView());
    const auto readoutText = m_readoutMode->isChecked() ? tr("Optimized readings") : tr("Normal readings");
    if (m_readoutMode->text() != readoutText) {
        m_readoutMode->setText(readoutText);
        m_readoutMode->setAccessibleName(tr("Readout mode") + QStringLiteral(" · ") + readoutText);
    }
    m_port->parentWidget()->setVisible(udp);
    m_alignmentWindow->parentWidget()->setVisible(!sim);
    m_port->setEnabled(!bound);
    m_inputStatus->setVisible(!sim);
    m_preset->setEnabled(sim);
    m_chartResultant->setEnabled(sim ||
                                 (!wireView() && boundArray() && m_mapping.mapped(m_selectedArray % RegionsPerHand)));
    m_loadMap->setVisible(!sim);
    m_loadMap->setEnabled(m_binding->currentIndex() > 0);
    m_tareHand->setVisible(!sim);
    m_tareHand->setEnabled(!sim && m_binding->currentIndex() && m_stream.canTareHand(streamNow()));
    m_tare->setEnabled(sim || (boundArray() && (wireView() || m_mapping.mapped(m_selectedArray % RegionsPerHand)) &&
                               m_stream.canTare(m_selectedArray % RegionsPerHand, streamNow())));
    const auto zeroText = sim ? tr("Set delta zero point") : tr("Hardware delta zero (selected region)");
    if (m_tare->text() != zeroText) {
        m_tare->setText(zeroText);
        m_tare->setFixedWidth(m_tare->fontMetrics().horizontalAdvance(zeroText) + 20);
    }
    m_connect->setEnabled(!sim && m_binding->currentIndex() > 0);
    const auto caption = sim                            ? tr("Connect")
                         : bound || playing             ? tr("Stop")
                         : udp                          ? tr("Listen")
                         : source() == Source::Snapshot ? tr("Load snapshot")
                                                        : tr("Open recording");
    if (m_connect->text() != caption) {
        m_connect->setText(caption);
        m_connect->setFixedWidth(m_connect->fontMetrics().horizontalAdvance(caption) + 24);
    }
    if (!sim) {
        auto text = inputStatus();
        if (m_binding->currentIndex())
            text += QStringLiteral("\n") +
                    (m_mappingName.isEmpty() ? tr("Default point mapping") : tr("Map: %1").arg(m_mappingName));
        if (m_stream.handTared()) text += QStringLiteral("\n") + tr("Whole-hand zero set");
        if (m_showStatus->isChecked() && boundArray() && m_stream.packets) {
            const auto &p = m_stream.regions[m_selectedArray % RegionsPerHand];
            text += QStringLiteral("\n")+tr("Published %1 µs · last reply %2 µs").arg(m_stream.publishedUs)
                .arg(p.last.count ? QString::number(p.last.receivedUs) : QStringLiteral("—"));
            const QString absent = QStringLiteral("—");
            const auto interval = [&](double q) {
                return p.intervalsUs.empty() ? absent : QString::number(p.intervalPercentile(q) * .001, 'f', 2);
            };
            const auto rate = p.firstUs && p.last.receivedUs > p.firstUs
                                  ? QString::number(p.advances * 1e6 / (p.last.receivedUs - p.firstUs), 'f', 1)
                                  : absent;
            text +=
                QStringLiteral("\n") + tr("Reply rate %1 Hz · consecutive intervals P95 / P99 / max %2 / %3 / %4 ms")
                                           .arg(rate, interval(.95), interval(.99), interval(1));
            text += QStringLiteral("\n") + tr("Duplicate %1 · out of order %2 · restarts %3")
                                               .arg(m_stream.duplicates)
                                               .arg(m_stream.unordered)
                                               .arg(m_stream.restarts);
        }
        if (m_inputStatus->text() != text)
            m_inputStatus->setText(text);
    }
}

bool TactileGloveWidget::loadInstallationMap(const QString &path)
{
    if (source() == Source::Simulation || !m_binding->currentIndex())
        return false;
    QFile file(path);
    InstallationMap next;
    const bool ok = file.open(QIODevice::ReadOnly) && file.size() <= 65536 &&
                    next.load(file.readAll(), m_binding->currentIndex() == 2);
    if (ok) {
        m_mapping = std::move(next);
        m_mappingName = QFileInfo(path).fileName();
    }
    m_inputError = ok ? QString() : tr("Invalid map or wrong hand. Check the layout, slot IDs and axes.");
    applySettings();
    return ok;
}

ArrayReadings TactileGloveWidget::mappedCurrentReadings(int region) const
{
    const auto &p = m_stream.regions[region];
    const auto &mapping = m_mapping.regions[region];
    const int jumpLimit = m_jumpLimit->value();
    const bool optimized = optimizedReadings();
    if (!p.history.empty() && (optimized || (jumpLimit && p.last.status == 2 && p.history.back().timeUs == p.last.receivedUs)))
        return mapping.mapSample(p.history, p.history.size() - 1, jumpLimit, optimized);
    return mapping.map(p.last.raw);
}

void TactileGloveWidget::publishHardwareScene()
{
    if (!m_binding->currentIndex())
        return;
    Readings raw{}, zero{};
    std::optional<ShearOverlay> confirmed;
    if (stableShearEnabled()) confirmed.emplace();
    std::array<quint64, ArrayCount> times{};
    const auto now = streamNow();
    const auto hand = Hand(m_binding->currentIndex() - 1);
    const bool optimized = optimizedReadings();
    for (int r = 0; r < RegionsPerHand; ++r) {
        if (!m_mapping.mapped(r) || !m_stream.fresh(r, now))
            continue;
        const int a = arrayIndex(hand, r);
        times[a] = m_stream.regions[r].last.receivedUs;
        const auto &p = m_stream.regions[r];
        raw[a] = mappedCurrentReadings(r);
        if (p.zero)
            zero[a] = m_mapping.regions[r].map(*p.zero);
        if (confirmed) {
            ShearWindow window;
            const auto &region = model(hand).regions[r];
            const auto age = m_stream.ageUs(r, now);
            for (size_t i = p.history.size(); i > 0 && !window.full(); --i) {
                const auto &sample = p.history[i - 1];
                if (age > ShearWindow::DurationUs || p.last.receivedUs - sample.timeUs > ShearWindow::DurationUs - age)
                    break;
                // Direction confirmation needs independent replies; a smoothed spike spans several displayed samples.
                const auto values = !optimized && i == p.history.size() ? raw[a] :
                    m_mapping.regions[r].mapSample(p.history, i - 1, m_jumpLimit->value());
                window.add(region, values, zero[a], noiseThreshold());
                if (sample.startsValidRun || (optimized && sample.smoothCount == 1)) break;
            }
            (*confirmed)[a] = window.confirmed(patchLayout(r).nativeCount, m_shearThreshold->value());
        }
    }
    AlignedGapReadings alignedGaps{};
    if (m_fullFingerCoverage->isChecked()) {
        const auto &regions = model(hand).regions;
        const quint64 windowUs = quint64(m_alignmentWindow->value()) * 1000;
        for (int r = 0; r + 1 < RegionsPerHand; ++r) {
            const int a = arrayIndex(hand, r);
            if (regions[r].finger != regions[r+1].finger || !times[a] || !times[a+1] ||
                replyTimesCompatible(times[a], times[a+1], windowUs))
                continue;
            const auto indices = m_stream.pairedSamples(r, r+1, now, windowUs);
            if (!indices) continue;
            auto &pair = alignedGaps[a].emplace();
            for (int side = 0; side < 2; ++side) {
                const auto &history = m_stream.regions[r+side].history;
                const auto index = (*indices)[side];
                pair[side] = index == history.size() ? raw[a+side] :
                    m_mapping.regions[r+side].mapSample(history, index, m_jumpLimit->value(), optimized);
            }
        }
    }
    m_canvas->setReadings(raw, zero, noiseThreshold(), &times, &alignedGaps, confirmed ? &*confirmed : nullptr);
}
