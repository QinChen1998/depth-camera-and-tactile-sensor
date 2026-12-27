#include "TactileGloveWidget.h"
#include "TactileGloveCanvas.h"
#include "TactileGloveSdk.h"
#include <QComboBox>
#include <QLabel>
#include <QNetworkDatagram>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <algorithm>
#include <limits>
#include <type_traits>

using namespace tactileGlove;

TactileGloveWidget::Source TactileGloveWidget::source() const
{
    return Source(m_device->currentData().toInt());
}
bool TactileGloveWidget::boundArray() const
{
    return m_binding->currentIndex() - 1 == m_selectedArray / RegionsPerHand;
}

qint64 TactileGloveWidget::streamNow() const
{
    if (m_replay.isOpen()) {
        if (m_replayFinished || m_replayPaused) return qint64(m_replayPositionUs);
        const auto delta = std::max<qint64>(0, m_clock.nsecsElapsed() / 1000 - m_replayStart);
        const auto remaining = qint64(m_replay.durationUs()) - m_replayAnchorUs;
        return m_replayAnchorUs + std::min(remaining, delta * m_replayRateQuarters / 4);
    }
    return m_clock.nsecsElapsed() / 1000;
}

void TactileGloveWidget::stopInput()
{
    if (m_tracedReader) finishDiagnostics();
    if (m_writer.active()) drainUsb();
    finishCapture();
    stopPlayback();
    m_socket.close();
    m_captureRetry.stop();
    m_usbRequested = false;
    if (m_reader) {
        m_stoppingCapture = true;
        m_reader->requestInterruption();
    }
    m_captureStatus.clear();
    m_peerPort = 0;
    m_inputError.clear();
    m_stream = {};
}

void TactileGloveWidget::changeSource(bool listen)
{
    stopInput();
    const bool bound = source() != Source::Simulation && m_binding->currentIndex() > 0;
    m_mapping = bound ? InstallationMap::sequentialDefault(m_binding->currentIndex() == 2) : InstallationMap{};
    m_simulation.setPreset(Preset(m_preset->currentIndex()), m_clock.nsecsElapsed());
    m_frameTimer.setInterval(source() == Source::Simulation ? 1000 / MaximumSimulationHz : MeasuredRefreshMs);
    selectSourceHand();
    restoreFilterSettings();
    applySettings();
    if (listen && bound)
        activateInput();
    if (m_frameTimer.isActive())
        refreshFrame();
}

void TactileGloveWidget::displayInputError(const QString &message)
{
    stopInput();
    m_inputError = message;
    applySettings();
}

void TactileGloveWidget::activateInput()
{
    if (source() != Source::Sdk || !m_binding->currentIndex() || m_replay.isOpen() || listening() || m_offlineOnly)
        return;
    stopInput();
    m_autoListen = false;
    if (m_mapping.version.isEmpty()) {
        displayInputError(tr("A recording needs a bound hand and a valid point map."));
        return;
    }
    const auto error = gloveSdkError();
    if (!error.isEmpty()) {
        displayInputError(tr("Glove SDK error: %1").arg(error));
        return;
    }
    if (m_transport->currentIndex() == 0) {
        if (!m_manageCapture || qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1") {
            displayInputError(tr("USB is disabled in offline mode."));
            return;
        }
        m_usbRequested = true;
        startCapture();
    } else if (!m_socket.bind(QHostAddress::LocalHost, quint16(m_port->value()), QUdpSocket::DontShareAddress)) {
        m_inputError = tr("Cannot listen on 127.0.0.1:%1 · %2").arg(m_port->value()).arg(m_socket.errorString());
    }
    if (m_socket.state() == QAbstractSocket::BoundState) m_stream.health.configure(m_mapping);
    if (m_manageCapture && listening()) {
        QSettings settings;
        settings.setValue("tactileGlove/live/hand", m_binding->currentIndex());
        if (!m_usbRequested) settings.setValue("tactileGlove/live/port", m_socket.localPort());
    }
    publish();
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
            finishCapture(tr("The source restarted. Start a new recording for the new stream."));
            m_stream = {};
            m_stream.health.configure(m_mapping);
        }
        const auto restarts = m_stream.restarts;
        if (m_stream.accept(datagram.data(), now)) {
            m_peerPort = port;
            if (restarts != m_stream.restarts)
                finishCapture(tr("The source restarted. Start a new recording for the new stream."));
            else
                appendCapture(datagram.data());
        }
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
    const auto summary = tr("Frame %1 · gaps %2 · invalid %3 · update spread %4 ms")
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
    const auto state = !connected         ? tr("Stream interrupted")
                       : m_replayFinished || m_replayPaused ? tr("Recorded time · paused")
                                          : tr("Receiving");
    auto timeStatus=summary;
    if (span && *span > quint64(m_alignmentWindow->value())*1000) timeStatus+=tr(" (outside update window)");
    auto text = state + QStringLiteral(" · SDK ") + gloveSdkVersion() + QStringLiteral(" · ") + timeStatus + QStringLiteral("\n") + regionText;
    if (m_stream.palms[0].status != CXG_RESERVED) {
        const auto palm = [&](int i) -> QString {
            const auto &r = m_stream.palms[i];
            if (!connected || (r.status == CXG_VALID && m_stream.publishedUs - m_stream.palmUpdateUs[i] +
                               quint64(std::max<qint64>(0, now - m_stream.arrivalUs)) > quint64(PositionTimeoutUs)))
                return tr("Stale");
            if (r.status == CXG_NO_REPLY) return tr("Not detected");
            if (r.status != CXG_VALID || r.point_count != CXG_SLOT_COUNT) return states[r.status];
            const auto p = r.points[0];
            return QStringLiteral("S1 (%1, %2, %3)").arg(p.x).arg(p.y).arg(p.z);
        };
        text += QStringLiteral("\n") + tr("Optional palm · A3 %1 · E3 %2").arg(palm(0), palm(1));
    }
    if (m_stream.handTared()) text += QStringLiteral("\n") + tr("Whole-hand zero set");
    if (boundArray()) {
        const QString absent = QStringLiteral("—");
        const auto interval = [&](double q) {
            return p.intervalsUs.empty() ? absent : ms(p.intervalPercentile(q));
        };
        const auto rate = p.firstUs && p.lastUpdateUs > p.firstUs
            ? QString::number(p.advances * 1e6 / (p.lastUpdateUs - p.firstUs), 'f', 1) : absent;
        text += QStringLiteral("\n") + tr("Published %1 µs · last update %2 µs").arg(m_stream.publishedUs)
            .arg(p.last.count ? QString::number(p.lastUpdateUs) : absent);
        text += QStringLiteral("\n") + tr("Sample rate %1 Hz · update intervals P95 / P99 / max %2 / %3 / %4 ms")
            .arg(rate, interval(.95), interval(.99), interval(1));
        text += QStringLiteral("\n") + tr("Duplicate %1 · out of order %2 · restarts %3")
            .arg(m_stream.duplicates).arg(m_stream.unordered).arg(m_stream.restarts);
    }
    return text;
}

void TactileGloveWidget::inputControls()
{
    const bool sim = source() == Source::Simulation;
    const bool bound = listening();
    const bool playback = m_replay.isOpen();
    const bool live = !sim && !playback && !m_offlineOnly;
    m_device->parentWidget()->setVisible(!playback);
    m_binding->parentWidget()->setVisible(!sim);
    m_transport->parentWidget()->setVisible(live);
    const bool usb = live && m_transport->currentIndex() == 0;
    const bool testing = m_tracedReader != nullptr;
    m_wiring->parentWidget()->setVisible(usb);
    m_usbRate->parentWidget()->setVisible(usb);
    m_strictUsb->parentWidget()->setVisible(usb && gloveSdkSupportsHealth());
    m_wiring->setEnabled(!bound && !testing);
    m_usbRate->setEnabled(!bound && !testing);
    m_strictUsb->setEnabled(!bound && !testing);
    m_diagnose->setVisible(usb);
    m_diagnosticFolder->setVisible(usb && m_diagnosticSaved);
    m_diagnose->setEnabled(!m_finishingDiagnostic && !m_diagnosticExport.isRunning() && !m_stoppingCapture);
    m_diagnosticMessage->setVisible(usb && !m_diagnosticMessage->text().isEmpty());
    m_port->parentWidget()->setVisible(live && m_transport->currentIndex() == 1);
    m_alignmentWindow->parentWidget()->setVisible(!sim && m_fullFingerCoverage->isChecked());
    m_port->setEnabled(!bound);
    m_preset->parentWidget()->setVisible(sim);
    m_connectionActions->setVisible(live);
    const int region = m_selectedArray % RegionsPerHand;
    const bool mapped = boundArray() && m_mapping.mapped(region);
    m_chartResultant->setEnabled(sim || mapped);
    m_tareHand->setVisible(!sim);
    m_tareHand->setEnabled(!m_writer.active() && !sim && m_binding->currentIndex() && m_stream.canTareHand(streamNow()));
    m_tare->setEnabled(!m_writer.active() && (sim || (mapped && m_stream.canTare(region, streamNow()))));
    const auto zeroText = sim ? tr("Set delta zero point") : tr("Hardware delta zero (selected region)");
    if (m_tare->text() != zeroText) {
        m_tare->setText(zeroText);
        m_tare->setFixedWidth(m_tare->fontMetrics().horizontalAdvance(zeroText) + 20);
    }
    m_connect->setEnabled(live && m_binding->currentIndex() > 0 && !bound && !testing);
    m_connect->setToolTip(m_inputError);
    m_disconnect->setEnabled(bound);
    auto message = !m_inputError.isEmpty() ? m_inputError : m_captureStatus;
    if (message.isEmpty() && !sim && m_stream.available(streamNow()) && m_stream.health.lostChannels) {
        QStringList channels;
        constexpr int channelCount = std::extent_v<decltype(CxgDevices::ports)>;
        for (int c = 0; c < channelCount; ++c)
            if (m_stream.health.lostChannels & (1u << c)) channels.append(QString(QChar('A' + c)));
        const auto names = channels.join(QStringLiteral(", "));
        message = m_usbRequested && !m_strictUsb->isChecked() ?
            tr("USB %1 offline · reconnecting these channels").arg(names) : tr("Offline channels: %1").arg(names);
    }
    if (m_connectionMessage->text() != message) m_connectionMessage->setText(message);
    m_connectionMessage->setVisible(!message.isEmpty());
    updateRecordingControls();
}

bool TactileGloveWidget::loadInstallationMap(const QString &path)
{
    if (m_writer.active() || m_replay.context() || source() == Source::Simulation || !m_binding->currentIndex())
        return false;
    QFile file(path);
    InstallationMap next;
    const bool ok = file.open(QIODevice::ReadOnly) && file.size() <= 65536 &&
                    next.load(file.readAll(), m_binding->currentIndex() == 2);
    if (ok) {
        m_mapping = std::move(next);
        m_stream.health.configure(m_mapping);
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
    if (jumpLimit && p.currentValid && !p.history.empty() && p.history.back().timeUs == p.lastUpdateUs)
        return mapping.mapSample(p.history, p.history.size() - 1, jumpLimit);
    return mapping.map(p.last.raw);
}

void TactileGloveWidget::publishHardwareScene()
{
    if (!m_binding->currentIndex()) {
        const std::array<quint64, ArrayCount> missing{};
        m_canvas->setReadings({}, {}, 0, &missing);
        return;
    }
    Readings raw{}, zero{};
    std::optional<ShearOverlay> confirmed;
    if (stableShearEnabled()) confirmed.emplace();
    std::array<quint64, ArrayCount> times{};
    const auto now = streamNow();
    const auto hand = Hand(m_binding->currentIndex() - 1);
    for (int r = 0; r < RegionsPerHand; ++r) {
        if (!m_mapping.mapped(r) || !m_stream.fresh(r, now))
            continue;
        const int a = arrayIndex(hand, r);
        times[a] = m_stream.regions[r].lastUpdateUs;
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
                if (age > ShearWindow::DurationUs || p.lastUpdateUs - sample.timeUs > ShearWindow::DurationUs - age)
                    break;
                const auto values = i == p.history.size() ? raw[a] :
                    m_mapping.regions[r].mapSample(p.history, i - 1, m_jumpLimit->value());
                window.add(region, values, zero[a], noiseThreshold());
                if (sample.startsSegment && !sample.bridgeFromPrevious) break;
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
                    m_mapping.regions[r+side].mapSample(history, index, m_jumpLimit->value());
            }
        }
    }
    m_canvas->setReadings(raw, zero, noiseThreshold(), &times, &alignedGaps, confirmed ? &*confirmed : nullptr);
}
