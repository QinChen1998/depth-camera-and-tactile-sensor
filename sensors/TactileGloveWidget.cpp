#include "TactileGloveWidget.h"
#include "TactileGloveCanvas.h"
#include "shared/TactileForce.h"
#include "shared/TactilePlot.h"
#include "shared/TactileViewControls.h"

#include <QButtonGroup>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QSettings>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QSplitter>
#include <QTableWidget>
#include <algorithm>
#include <iterator>
#include <limits>

using namespace tactileGlove;

namespace {

class PanelTitle final : public QLabel {
public:
    PanelTitle() {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setTextFormat(Qt::PlainText);
        auto heading = font();
        heading.setWeight(QFont::DemiBold);
        setFont(heading);
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setPen(palette().color(QPalette::WindowText));
        painter.drawText(contentsRect(), Qt::AlignVCenter | Qt::AlignLeft,
                         fontMetrics().elidedText(text(), Qt::ElideMiddle, contentsRect().width()));
    }
};

QPushButton *displaySwitch(const char *name, bool checked = false)
{
    auto *button = new TactileSwitch;
    button->setObjectName(name);
    button->setChecked(checked);
    return button;
}

QString shearResultantKey(const QComboBox *mode)
{
    return QStringLiteral("tactileGlove/display/shearResultant/") + mode->currentData().toString();
}

constexpr auto ShearDirectionKey = "tactileGlove/display/stableShear";

TactileChoiceButton::DotIcon handChoiceIcon(DisplayHands hands)
{
    // Palm facing the viewer: the left thumb is on the right, as in the glove's front view.
    static constexpr char leftPalm[][17] = {
        "      oo",
        "   oo oo",
        "   oo oo oo",
        "   oo oo oo",
        "oo oo oo oo",
        "oo oo oo oo",
        "oo oo oo oo",
        "oo oo oo oo    o",
        "oo oo oo oo   oo",
        " oooooooooo  oo",
        " oooooooooo ooo",
        " ooooooooooooo",
        "  ooooooooooo",
        "  oooooooooo",
        "   oooooooo",
        "    oooooo",
        "    oooooo",
    };
    const bool pair = hands == DisplayHands::Both;
    const qreal columnPitch = pair ? 1.75 : 3.55;
    const qreal rowPitch = pair ? 2.4 : 3.45;
    const qreal handOffset = pair ? 16.3 : 0;
    TactileChoiceButton::DotIcon icon;
    icon.radius = pair ? 1.05 : 1.5;
    for (int row = 0; row < int(std::size(leftPalm)); ++row) {
        for (int col = 0; leftPalm[row][col]; ++col) {
            if (leftPalm[row][col] != 'o') continue;
            qreal column = col;
            // At half width, represent two adjacent cells with one legible dot.
            if (pair && leftPalm[row][col + 1] == 'o') {
                column += .5;
                ++col;
            }
            const qreal spread = row < 8 && column < 11 ? 1 + .035 * (8 - row) : 1;
            const qreal x = ((column - 5) * spread - 2.5) * columnPitch;
            const qreal y = (row - 8) * rowPitch;
            if (hands != DisplayHands::Right) icon.centers.append({x - handOffset, y});
            if (hands != DisplayHands::Left) icon.centers.append({handOffset - x, y});
        }
    }
    return icon;
}

}

class GloveCurveCanvas final : public QWidget {
public:
    GloveCurveCanvas() {
        setObjectName("gloveForceCurves");
        setMinimumSize(250, 170);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void setWindowSeconds(int seconds) {
        m_window = seconds * 1'000'000'000LL;
        update();
    }
    template<class Series>
    void setMeasuredHistory(const PositionState &state, quint64 endUs, bool enabled, bool append, Series force) {
        const auto &history = state.history;
        const auto added = state.observations - m_observations;
        const auto first = std::lower_bound(history.begin(), history.end(), endUs > 10000000 ? endUs - 10000000 : 0,
            [](const GloveSample &sample, quint64 time) { return sample.timeUs < time; });
        const auto count = enabled ? size_t(history.end() - first) : 0;
        // Cursor is an observation count, never a timestamp. Several samples can share a tick.
        if (!append || added >= count || m_hadZero != state.zero.has_value() ||
            endUs < m_originUs || endUs - m_originUs > 60'000'000 ||
            size_t(m_samples.size()) < count - added) {
            m_samples.clear();
            m_originUs = count ? first->timeUs : endUs;
        } else {
            m_samples.erase(m_samples.begin(), m_samples.end() - qsizetype(count - added));
        }
        m_hadZero = state.zero.has_value();
        m_observations = state.observations;
        for (size_t i = history.size() - count + size_t(m_samples.size()); i < history.size(); ++i) {
            const auto &sample = history[i];
            m_samples.append({qint64(sample.timeUs - m_originUs) * 1000, force(i),
                              sample.startsSegment, sample.bridgeFromPrevious});
        }
        m_end = qint64(endUs - m_originUs) * 1000;
        update();
    }
    template<class Series>
    void setHistory(const std::deque<SimulationSample> &history, qint64 end, bool appendFrame, Series force) {
        if (!appendFrame || history.empty()) {
            m_samples.clear();
        } else {
            auto first = std::lower_bound(m_samples.begin(), m_samples.end(), history.front().timeNs,
                [](const TactilePlotSample &sample, qint64 time) { return sample.timeNs < time; });
            m_samples.erase(m_samples.begin(), first);
        }
        for (size_t i = size_t(m_samples.size()); i < history.size(); ++i) {
            const auto &sample = history[i];
            m_samples.append({sample.timeNs, force(i), sample.startsSegment, false});
        }
        m_end = end;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        paintTactileCurve(*this, m_samples, m_end, m_window, true);
    }

private:
    QVector<TactilePlotSample> m_samples;
    qint64 m_end = 0, m_window = tactile::PlotWindowNs;
    quint64 m_originUs = 0, m_observations = 0;
    bool m_hadZero = false;
};

TactileGloveWidget::TactileGloveWidget(QWidget *parent, bool offlineOnly) : QWidget(parent), m_frameTimer(this)
{
    m_offlineOnly = offlineOnly;
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    m_body = new QWidget;
    outer->addWidget(m_body);
    auto *root = new QVBoxLayout(m_body);
    root->setContentsMargins(8, 6, 8, 6);
    root->setSpacing(4);
    auto *buttons = UiStyle::wrappingRow(nullptr, 6);
    root->addLayout(buttons);
    m_connectionButton = new QPushButton;
    m_connectionButton->setObjectName("gloveConnectionSettings");
    m_connectionButton->setCheckable(true);
    m_connectionButton->setChecked(true);
    m_displayButton = new QPushButton;
    m_displayButton->setObjectName("gloveDisplaySettings");
    m_displayButton->setCheckable(true);
    m_tare = new QPushButton;
    m_tare->setObjectName("gloveTare");
    m_tareHand = new QPushButton;
    m_tareHand->setObjectName("gloveTareHand");
    m_reset = new QPushButton;
    m_front = new QPushButton;
    for (auto *button : {m_connectionButton, m_displayButton, m_tareHand, m_tare, m_reset, m_front}) buttons->addWidget(button);

    m_status = new QLabel;
    m_status->setObjectName("gloveSimulationStatus");
    m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_status->hide();
    root->addWidget(m_status);

    m_splitter = new QSplitter;
    m_splitter->setObjectName("gloveContentSplitter");
    m_splitter->setChildrenCollapsible(false);
    root->addWidget(m_splitter, 1);
    auto *scenePanel = new QWidget;
    auto *sceneLayout = new QVBoxLayout(scenePanel);
    sceneLayout->setContentsMargins(0, 0, 0, 0);
    sceneLayout->setSpacing(0);
    sceneLayout->addWidget(createOverview());
    m_canvas = new TactileGloveCanvas;
    sceneLayout->addWidget(m_canvas, 1);
    m_scale = new TactileForceScale(scenePanel);
    m_scale->setObjectName("gloveForceScale");
    sceneLayout->addWidget(m_scale);
    m_splitter->addWidget(scenePanel);

    m_right = new QWidget;
    m_right->setObjectName("gloveRightPanel");
    auto *right = new QHBoxLayout(m_right);
    right->setContentsMargins(4, 0, 0, 0);
    right->setSpacing(10);
    m_handRail = new QWidget;
    m_handRail->setObjectName("gloveHandChoices");
    m_handRail->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    auto *rail = new QVBoxLayout(m_handRail);
    rail->setContentsMargins(2, 0, 2, 0);
    rail->setSpacing(6);
    m_foldHands = new TactileFoldButton;
    m_foldHands->setObjectName("gloveFoldHands");
    rail->addWidget(m_foldHands, 0, Qt::AlignHCenter);
    m_handButtons = new QButtonGroup(this);
    m_handButtons->setObjectName("gloveHandSelection");
    for (auto hand : {DisplayHands::Left, DisplayHands::Right, DisplayHands::Both}) {
        auto *button = new TactileChoiceButton(handChoiceIcon(hand));
        button->setObjectName(QStringLiteral("gloveHand%1").arg(int(hand)));
        m_handButtons->addButton(button, int(hand));
        rail->addWidget(button);
    }
    m_handButtons->button(int(DisplayHands::Both))->setChecked(true);
    rail->addStretch();
    right->addWidget(m_handRail);

    m_scroll = new QScrollArea;
    m_scroll->setObjectName("gloveDetailsScroll");
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    auto *column = new QWidget;
    auto *side = new QVBoxLayout(column);
    side->setContentsMargins(0, 0, 0, 0);
    side->setSizeConstraint(QLayout::SetMinimumSize);
    side->setAlignment(Qt::AlignTop);
    side->setSpacing(7);
    auto *connection = createConnectionPanel(offlineOnly);
    auto *display = createDisplayPanel();
    side->addWidget(connection);
    side->addWidget(display);
    display->hide();
    m_readings = createReadings();
    side->addWidget(m_readings, 1);
    m_scroll->setWidget(column);
    right->addWidget(m_scroll, 1);
    m_splitter->addWidget(m_right);
    m_splitter->setStretchFactor(0, 1);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setSizes(m_splitSizes[0]);
    connect(m_splitter, &QSplitter::splitterMoved, this, [this] {
        if (!m_hideReadings->isChecked()) m_splitSizes[m_splitter->orientation() == Qt::Vertical] = m_splitter->sizes();
    });

    m_clock.start();
    m_frameTimer.setObjectName("gloveFrameTimer");
    m_frameTimer.setInterval(1000 / MaximumSimulationHz);
    m_frameTimer.setTimerType(Qt::PreciseTimer);
    for (int i=0; i<ArrayCount; ++i) m_selectedPoints[i]=patchLayout(i%RegionsPerHand).referencePoint;
    const auto &leftRegions = model(Hand::Left).regions;
    const auto tip = std::find_if(leftRegions.begin(), leftRegions.end(), [](const Region &region) {
        return region.finger == Finger::Index && region.segment == Segment::Tip;
    });
    if (tip != leftRegions.end()) m_selectedArray = arrayIndex(Hand::Left, int(tip - leftRegions.begin()));
    restoreSettings();
    retranslate();
    applyTactileSettingsStyle(m_body, palette());

    guardTactileSettingsWheel(this, m_scroll);

    connect(m_connectionButton, &QPushButton::toggled, connection, &QWidget::setVisible);
    connect(m_displayButton, &QPushButton::toggled, display, &QWidget::setVisible);
    connect(m_connectionButton, &QPushButton::toggled, this, &TactileGloveWidget::updatePanelLayout);
    connect(m_displayButton, &QPushButton::toggled, this, &TactileGloveWidget::updatePanelLayout);
    connect(m_foldHands, &QToolButton::toggled, this, &TactileGloveWidget::updateHandButtons);
    connect(m_handButtons, &QButtonGroup::idClicked, this, [this](int id) {
        m_manualHandView = true;
        m_hands = DisplayHands(id);
        m_canvas->setHands(m_hands);
        rebuildArrays();
        publish();
    });
    connect(m_arrayChoice, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        m_selectedArray = m_arrayChoice->itemData(index).toInt();
        updatePointRows();
        selectPoint(m_selectedPoints[m_selectedArray]);
    });
    connect(m_table, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row >= 0 && row < m_table->rowCount()) selectPoint(row);
    });
    connect(m_canvas, &TactileGloveCanvas::pointSelected, this, &TactileGloveWidget::inspectPoint);
    connect(m_chartResultant, &QPushButton::toggled, this, [this] { updatePlots(); });
    connect(m_preset, &QComboBox::currentIndexChanged, this, [this] {
        m_simulation.setPreset(Preset(m_preset->currentData().toInt()), m_clock.nsecsElapsed());
        refreshFrame();
    });
    connect(m_tare, &QPushButton::clicked, this, [this] {
        if (source()==Source::Simulation) m_simulation.tare();
        else if (boundArray()) m_stream.tare(m_selectedArray%RegionsPerHand,streamNow());
        publish();
    });
    connect(m_tareHand, &QPushButton::clicked, this, [this] {
        if (source() != Source::Simulation && m_binding->currentIndex() && m_stream.tareHand(streamNow()))
            publish();
    });
    connect(m_device, &QComboBox::currentIndexChanged, this, [this] {
        const bool sdk = source() == Source::Sdk;
        if (sdk && !m_binding->currentIndex()) {
            const QSignalBlocker block(m_binding);
            m_binding->setCurrentIndex(QSettings().value("tactileGlove/live/hand", 1).toInt() == 2 ? 2 : 1);
        }
        changeSource(sdk && !m_autoListen);
    });
    connect(m_binding, &QComboBox::currentIndexChanged, this, [this] {
        if (m_replay.isOpen() && !m_replay.context()) {
            rebindReplay();
            return;
        }
        changeSource(listening());
    });
    connect(m_transport, &QComboBox::currentIndexChanged, this, [this] {
        if (source() == Source::Sdk && !m_replay.isOpen()) changeSource(listening());
    });
    connect(m_connect,&QPushButton::clicked,this,&TactileGloveWidget::activateInput);
    connect(m_disconnect, &QPushButton::clicked, this, [this] {
        m_autoListen = false;
        stopInput();
        publish();
    });
    connect(m_alignmentWindow,&QSpinBox::valueChanged,this,&TactileGloveWidget::applySettings);
    connect(&m_socket,&QUdpSocket::readyRead,this,&TactileGloveWidget::drainUdp);
    m_captureRetry.setSingleShot(true);
    connect(&m_captureRetry, &QTimer::timeout, this, &TactileGloveWidget::startCapture);
    connect(m_reset, &QPushButton::clicked, m_canvas, &TactileGloveCanvas::resetView);
    connect(m_front, &QPushButton::clicked, m_canvas, &TactileGloveCanvas::frontView);
    connect(&m_frameTimer, &QTimer::timeout, this, &TactileGloveWidget::refreshFrame);

    const auto settingsChanged = [this] { applySettings(); saveSettings(); };
    for (auto *button : {m_noise, m_reverseZ, m_points, m_resultant, m_components, m_hideReadings, m_fullFingerCoverage, m_modelColorAtRest})
        connect(button, &QPushButton::toggled, this, settingsChanged);
    for (auto *spin : {m_gain, m_arrowWidth, m_resultantSize, m_heatmapSensitivity})
        connect(spin, &QDoubleSpinBox::valueChanged, this, settingsChanged);
    for (auto *spin : {m_noiseThreshold, m_jumpLimit})
        connect(spin, &QSpinBox::valueChanged, this, settingsChanged);
    connect(m_opacity, &QSlider::valueChanged, this, settingsChanged);
    connect(m_mode, &QComboBox::currentIndexChanged, this, [this, settingsChanged] {
        restoreShearResultant();
        settingsChanged();
    });
    connect(m_shearResultant, &QPushButton::toggled, this, [this](bool checked) {
        QSettings().setValue(shearResultantKey(m_mode), checked);
        applySettings();
    });
    connect(m_shearDirection, &QComboBox::currentIndexChanged, this, [this] {
        QSettings().setValue(ShearDirectionKey, m_shearDirection->currentData());
        applySettings();
    });
    connect(m_shearThreshold, &QSpinBox::valueChanged, this, settingsChanged);
    connect(m_density, &QComboBox::currentIndexChanged, this, settingsChanged);
    connect(m_showStatus, &QPushButton::toggled, this, &TactileGloveWidget::applySettings);
    m_ready = true;
}

QWidget *TactileGloveWidget::createConnectionPanel(bool offlineOnly)
{
    auto *panel = new QWidget;
    panel->setObjectName("gloveConnectionPanel");
    auto *layout = tactileSettingsPanelLayout(panel);
    m_connectionTitle = new PanelTitle;
    m_connectionTitle->setObjectName("gloveConnectionTitle");
    m_minimizeConnection = tactileMinimizeButton(layout, m_connectionButton, QStringLiteral("gloveMinimizeConnection"), m_connectionTitle);
    m_device = new TactileSettingsCombo;
    m_device->setObjectName("gloveDevice");
    if (!offlineOnly)
        m_device->addItem(QStringLiteral("SDK"), int(Source::Sdk));
    m_device->addItem(tr("Simulation"), int(Source::Simulation));
    m_device->setCurrentIndex(m_device->findData(int(Source::Simulation)));
    layout->addWidget(tactileSettingRow(m_device));
    m_preset = new TactileSettingsCombo;
    m_preset->setObjectName("gloveSimulationPreset");
    for (const auto preset : {Preset::Rest, Preset::FingertipContact, Preset::Pinch, Preset::Grip})
        m_preset->addItem(QString(), int(preset));
    m_preset->setCurrentIndex(int(Preset::FingertipContact));
    layout->addWidget(tactileSettingRow(m_preset));
    m_binding = new TactileSettingsCombo;
    m_binding->setObjectName("gloveStreamHand");
    for (int i=0; i<3; ++i) m_binding->addItem(QString());
    layout->addWidget(tactileSettingRow(m_binding));
    m_transport = new TactileSettingsCombo;
    m_transport->setObjectName("gloveTransport");
    m_transport->addItem(QStringLiteral("USB · CXWL SDK"));
    m_transport->addItem(QStringLiteral("UDP · 127.0.0.1"));
    layout->addWidget(tactileSettingRow(m_transport));
    m_wiring = new TactileSettingsCombo;
    m_wiring->setObjectName("gloveUsbWiring");
    m_wiring->addItem(QString(), 0u);
    m_wiring->addItem(QString(), CXG_USB_LEGACY_7);
    layout->addWidget(tactileSettingRow(m_wiring));
    m_usbRate = new TactileSettingsSpin<QSpinBox>;
    m_usbRate->setObjectName("gloveUsbRate");
    m_usbRate->setRange(1, CXG_USB_MAX_HZ);
    m_usbRate->setSuffix(QStringLiteral(" Hz"));
    m_usbRate->setKeyboardTracking(false);
    m_usbRate->setValue(CXG_USB_MAX_HZ);
    layout->addWidget(tactileSettingRow(m_usbRate, true));
    m_strictUsb = displaySwitch("gloveStrictUsb");
    layout->addWidget(tactileSettingRow(m_strictUsb));
    m_port = new TactileSettingsSpin<QSpinBox>;
    m_port->setObjectName("gloveUdpPort");
    m_port->setRange(1,65535);
    m_port->setValue(45454);
    layout->addWidget(tactileSettingRow(m_port,true));
    m_alignmentWindow=new TactileSettingsSpin<QSpinBox>;
    m_alignmentWindow->setObjectName("gloveReplyWindowMs");
    m_alignmentWindow->setRange(10,300);
    m_alignmentWindow->setValue(10);
    layout->addWidget(tactileSettingRow(m_alignmentWindow,true));
    m_connect = new QPushButton;
    m_connect->setObjectName("gloveConnect");
    m_disconnect = new QPushButton;
    m_disconnect->setObjectName("gloveDisconnect");
    m_connectionActions = new QWidget;
    auto *actions = new QHBoxLayout(m_connectionActions);
    actions->setContentsMargins(0, 6, 0, 6);
    actions->addWidget(m_connect);
    actions->addWidget(m_disconnect);
    actions->addStretch();
    layout->addWidget(m_connectionActions);
    createDiagnosticControls(layout);
    m_connectionMessage = new QLabel;
    m_connectionMessage->setObjectName("gloveConnectionMessage");
    m_connectionMessage->setTextFormat(Qt::PlainText);
    m_connectionMessage->setWordWrap(true);
    m_connectionMessage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(m_connectionMessage);
    createRecordingControls(layout);
    return panel;
}

QWidget *TactileGloveWidget::createDisplayPanel()
{
    auto *panel = new QWidget;
    panel->setObjectName("gloveDisplayPanel");
    auto *layout = tactileSettingsPanelLayout(panel);
    m_displayTitle = new PanelTitle;
    m_minimizeDisplay = tactileMinimizeButton(layout, m_displayButton, QStringLiteral("gloveMinimizeDisplay"), m_displayTitle);

    m_mode = new TactileSettingsCombo;
    m_mode->setObjectName("gloveDisplayMode");
    m_mode->addItem(QString(), QStringLiteral("xyz"));
    m_mode->addItem(QString(), QStringLiteral("dots"));
    m_mode->addItem(QString(), QStringLiteral("normalShear"));
    m_mode->addItem(QString(), QStringLiteral("normalHeatmapShear"));
    m_shearResultant = displaySwitch("gloveShearResultant");
    m_shearDirection = new TactileSettingsCombo;
    m_shearDirection->setObjectName("gloveShearDirection");
    m_shearDirection->addItem(QString(), false);
    m_shearDirection->addItem(QString(), true);
    m_shearThreshold = new TactileSettingsSpin<QSpinBox>;
    m_shearThreshold->setObjectName("gloveShearThreshold");
    m_shearThreshold->setRange(1, 32767);
    m_shearThreshold->setKeyboardTracking(false);
    m_shearThreshold->setValue(ShearWindow::DefaultThreshold);
    m_heatmapSensitivity = tactileGainControl("gloveHeatmapSensitivity", tactileGlyphs::MaximumDisplayGain, .1);
    m_heatmapSensitivity->setDecimals(2);
    m_modelColorAtRest = displaySwitch("gloveModelColorAtRest", true);
    m_reverseZ = displaySwitch("gloveReverseZArrows");
    m_jumpLimit = new TactileSettingsSpin<QSpinBox>;
    m_jumpLimit->setObjectName("gloveJumpThreshold");
    m_jumpLimit->setRange(1, 65535);
    m_jumpLimit->setSingleStep(500);
    m_jumpLimit->setValue(5000);
    m_noise = displaySwitch("gloveNoiseEnabled", true);
    m_noiseThreshold = new TactileSettingsSpin<QSpinBox>;
    m_noiseThreshold->setObjectName("gloveNoiseThreshold");
    m_noiseThreshold->setRange(1, 5000);
    m_noiseThreshold->setSingleStep(10);
    m_noiseThreshold->setValue(150);
    m_gain = tactileGainControl("gloveArrowGain", tactileGlyphs::MaximumDisplayGain, .5);
    m_arrowWidth = tactileGainControl("gloveArrowWidthGain", tactileGlyphs::MaximumSizeGain, .1);
    m_resultantSize = tactileGainControl("gloveResultantSizeGain", tactileGlyphs::MaximumSizeGain, .1);
    m_density = new TactileSettingsCombo;
    m_density->setObjectName("gloveDensity");
    m_density->addItem(QString(), QStringLiteral("native"));
    m_density->addItem(QString(), QStringLiteral("standard"));
    m_density->addItem(QString());
    auto *densityItems = qobject_cast<QStandardItemModel *>(m_density->model());
    densityItems->item(2)->setFlags(Qt::NoItemFlags);
    for (QWidget *field : QList<QWidget *>{m_mode, m_heatmapSensitivity, m_shearResultant, m_shearDirection, m_shearThreshold,
                                          m_modelColorAtRest, m_reverseZ, m_jumpLimit, m_noise, m_noiseThreshold,
                                          m_gain, m_arrowWidth, m_resultantSize, m_density}) {
        layout->addWidget(tactileSettingRow(field, qobject_cast<QAbstractSpinBox *>(field) != nullptr));
    }

    m_opacityLabel = new QLabel;
    m_opacity = new QSlider(Qt::Horizontal);
    m_opacity->setObjectName("gloveModelOpacity");
    m_opacity->setRange(0, 100);
    m_opacity->setValue(45);
    m_opacityValue = new QLabel;
    layout->addWidget(tactileOpacityRow(m_opacityLabel, m_opacity, m_opacityValue));
    m_resultant = displaySwitch("gloveResultantArrows", true);
    m_components = displaySwitch("gloveComponentArrows", true);
    m_points = displaySwitch("glovePointArrows");
    m_showStatus = displaySwitch("gloveShowStatus");
    m_hideReadings = displaySwitch("gloveHideReadings");
    m_fullFingerCoverage = displaySwitch("gloveFullFingerCoverage");
    addTactileSettingPair(layout, m_resultant, m_components);
    addTactileSettingPair(layout, m_points, m_showStatus);
    addTactileSettingPair(layout, m_fullFingerCoverage, m_hideReadings);
    return panel;
}

QWidget *TactileGloveWidget::createReadings()
{
    auto *panel = new QWidget;
    panel->setObjectName("gloveReadings");
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(7);
    m_arrayChoice = new TactileSettingsCombo;
    m_arrayChoice->setObjectName("gloveArraySelection");
    m_arrayChoice->setMaxVisibleItems(RegionsPerHand);
    m_arrayChoice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_arrayChoice->setMinimumContentsLength(12);
    layout->addWidget(tactileSettingRow(m_arrayChoice));
    auto *chartHeader = new QHBoxLayout;
    m_chartLabel = new QLabel;
    m_chartLabel->setWordWrap(true);
    chartHeader->addWidget(m_chartLabel, 1);
    m_chartWindow = new TactileSettingsCombo;
    m_chartWindow->setObjectName("gloveChartWindow");
    for (int seconds : {1, 2, 5, 10})
        m_chartWindow->addItem(QString::number(seconds) + QStringLiteral(" s"), seconds);
    m_chartWindow->setCurrentIndex(m_chartWindow->findData(10));
    chartHeader->addWidget(m_chartWindow);
    m_chartResultant = new QPushButton;
    m_chartResultant->setObjectName("glovePlotResultant");
    m_chartResultant->setCheckable(true);
    chartHeader->addWidget(m_chartResultant);
    layout->addLayout(chartHeader);
    m_curve = new GloveCurveCanvas;
    connect(m_chartWindow, &QComboBox::currentIndexChanged, this, [this] {
        m_curve->setWindowSeconds(m_chartWindow->currentData().toInt());
    });
    layout->addWidget(m_curve, 1);
    auto *values = new QHBoxLayout;
    values->setSpacing(6);
    for (int axis = 0; axis < 3; ++axis) {
        auto &label = m_values[axis];
        label = new QLabel;
        label->setObjectName(QStringLiteral("gloveCurrent%1").arg(QChar('X' + axis)));
        const QString colors[]{"224, 72, 87", "21, 165, 99", "30, 136, 229"};
        label->setStyleSheet(QStringLiteral("QLabel { border-left: 3px solid rgb(%1); border-radius: 3px; "
                                            "background: rgba(%1, 24); padding: 4px 7px; }").arg(colors[axis]));
        auto bold = label->font();
        bold.setBold(true);
        label->setFont(bold);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        values->addWidget(label, 1);
    }
    layout->addLayout(values);

    m_tableLabel = new QLabel;
    m_tableLabel->setWordWrap(true);
    layout->addWidget(m_tableLabel);
    m_table = new QTableWidget(0, 4);
    m_table->setObjectName("gloveArrayValues");
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(22);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_table->setMinimumHeight(145);
    updatePointRows();
    layout->addWidget(m_table, 1);
    return panel;
}

void TactileGloveWidget::updatePointRows()
{
    const auto &layout = patchLayout(m_selectedArray%RegionsPerHand);
    const int count = m_density->currentIndex() == 1 ? int(layout.sites.size()) : layout.nativeCount;
    const QSignalBlocker block(m_table);
    m_table->setRowCount(count);
    for (int row=0; row<count; ++row) {
        for (int c=0; c<4; ++c) if (!m_table->item(row,c)) {
            auto *cell = new QTableWidgetItem;
            cell->setTextAlignment(c ? Qt::AlignRight | Qt::AlignVCenter : Qt::AlignCenter);
            m_table->setItem(row,c,cell);
        }
        auto *id = m_table->item(row, 0);
        id->setText(layout.label(row));
        id->setData(Qt::BackgroundRole, {});
        id->setData(Qt::AccessibleDescriptionRole, {});
    }
    auto &selected = m_selectedPoints[m_selectedArray];
    selected = std::clamp(selected, 0, count - 1);
    m_table->setCurrentCell(selected, 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    m_table->scrollToItem(m_table->item(selected, 0));
    m_canvas->setSelection(m_selectedArray, selected, m_arrayChoice->currentText());
}

void TactileGloveWidget::setRenderingActive(bool active)
{
    if (active && m_autoListen) {
        m_autoListen = false;
        if (source() == Source::Sdk && !listening() && !m_replay.isOpen())
            activateInput();
    }
    if (!active) {
        m_frameTimer.stop();
    } else if (!m_frameTimer.isActive()) {
        if (source() == Source::Simulation) m_simulation.restartSegment();
        else if (listening()) {
            drainUsb();
            drainUdp();
        }
        m_lastTableMs = m_lastStatusMs = -1;
        refreshFrame();
        m_frameTimer.start();
    }
}

void TactileGloveWidget::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (!m_ready) return;
    if (event->type() == QEvent::LanguageChange) retranslate();
    if (event->type() == QEvent::FontChange) updateHandButtons();
    if (event->type() == QEvent::PaletteChange) applyTactileSettingsStyle(m_body, palette());
}

void TactileGloveWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (m_ready) updatePanelLayout();
}

void TactileGloveWidget::selectSourceHand()
{
    const int binding = source() == Source::Simulation ? -1 : m_binding->currentIndex() - 1;
    if (!m_manualHandView) {
        m_hands = binding < 0 ? DisplayHands::Both : DisplayHands(binding);
        m_handButtons->button(int(m_hands))->setChecked(true);
        m_canvas->setHands(m_hands);
    }
    if (binding >= 0 && m_hands == DisplayHands::Both)
        m_selectedArray = arrayIndex(Hand(binding), m_selectedArray % RegionsPerHand);
    rebuildArrays();
}

void TactileGloveWidget::rebuildArrays()
{
    const QStringList hands{tr("Left hand"), tr("Right hand")};
    const QStringList fingers{tr("Thumb"), tr("Index finger"), tr("Middle finger"), tr("Ring finger"), tr("Little finger")};
    const QStringList segments{tr("Proximal"), tr("Middle"), tr("Fingertip")};
    const QSignalBlocker block(m_arrayChoice);
    m_arrayChoice->clear();
    for (const auto hand : {Hand::Left, Hand::Right}) {
        if (m_hands != DisplayHands::Both && int(m_hands) != int(hand)) continue;
        const auto &regions = model(hand).regions;
        for (int index = 0; index < RegionsPerHand; ++index) {
            const auto &region = regions[index];
            const auto label = index == ThumbPalm ? tr("%1 · A3 · Thumb-side palm").arg(hands[int(hand)])
                             : index == LittlePalm ? tr("%1 · E3 · Little-finger-side palm").arg(hands[int(hand)])
                             : tr("%1 · %2 · %3").arg(hands[int(hand)], fingers[int(region.finger)], segments[int(region.segment)]);
            m_arrayChoice->addItem(label, arrayIndex(hand, index));
        }
    }
    const int index = m_arrayChoice->findData(m_selectedArray);
    m_arrayChoice->setCurrentIndex(index < 0 ? m_selectedArray % RegionsPerHand : index);
    m_selectedArray = m_arrayChoice->currentData().toInt();
    updatePointRows();
    const int point = m_selectedPoints[m_selectedArray];
    const QSignalBlocker tableBlock(m_table);
    m_table->setCurrentCell(point, 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    m_canvas->setSelection(m_selectedArray, point, m_arrayChoice->currentText());
}

void TactileGloveWidget::updateHandButtons()
{
    const bool folded = m_foldHands->isChecked();
    for (auto *button : m_handButtons->buttons()) {
        button->setFixedSize(button->sizeHint());
        button->setVisible(!folded);
    }
    m_foldHands->setAccessibleName(folded ? tr("Show glove view buttons") : tr("Hide glove view buttons"));
    m_handRail->layout()->activate();
    updatePanelLayout();
}

void TactileGloveWidget::updatePanelLayout()
{
    const bool hidden = m_hideReadings->isChecked();
    const bool compact = hidden && !m_connectionButton->isChecked() && !m_displayButton->isChecked();
    const bool settingsOnly = hidden && !compact;
    const bool wasCompact = m_scroll->isHidden();
    m_scroll->setVisible(!compact);
    const auto margins = m_right->layout()->contentsMargins();
    const int railWidth = m_handRail->sizeHint().width() + margins.left() + margins.right();
    m_right->setMaximumWidth(compact ? railWidth : QWIDGETSIZE_MAX);
    m_right->layout()->activate();
    // The hand rail consumes an additional column alongside the XYZ table.
    // Stack the panes early on portrait docks before the last axis is clipped.
    const auto orientation = !compact && width() < 880 && height() >= width()
        ? Qt::Vertical : tactileContentOrientation(width(), compact);
    const bool changed = m_splitter->orientation() != orientation;
    if (changed) m_splitter->setOrientation(orientation);
    int sidebarWidth = 0;
    if (settingsOnly && orientation == Qt::Horizontal) {
        const int settingsWidth = m_scroll->widget()->sizeHint().width() + m_scroll->verticalScrollBar()->sizeHint().width();
        sidebarWidth = railWidth + m_right->layout()->spacing() + settingsWidth;
    }
    // Refit when the visible settings change, leaving the splitter user-adjustable between changes.
    const bool resizePanes = changed || wasCompact || m_settingsSidebarWidth != sidebarWidth;
    m_settingsSidebarWidth = sidebarWidth;
    if (compact || !resizePanes) return;

    if (sidebarWidth > 0) {
        m_splitter->setSizes({qMax(1, m_splitter->width() - m_splitter->handleWidth() - sidebarWidth), sidebarWidth});
    } else {
        m_splitter->setSizes(m_splitSizes[orientation == Qt::Vertical]);
    }
}

void TactileGloveWidget::applySettings()
{
    TactileGloveCanvas::Options options;
    options.crossRegionWindowUs=quint64(m_alignmentWindow->value())*1000;
    options.measuredCounts = source()!=Source::Simulation;
    options.spatialReadings = !options.measuredCounts || m_binding->currentIndex() > 0;
    options.interpolated = m_density->currentIndex()==1;
    options.fullFingerCoverage = m_fullFingerCoverage->isChecked();
    options.modelColorAtRest = m_modelColorAtRest->isChecked();
    options.heatmapGain = float(m_heatmapSensitivity->value());
    options.mode = DisplayMode(m_mode->currentIndex());
    options.reverseZ = m_reverseZ->isChecked();
    options.pointArrows = m_points->isChecked();
    options.componentArrows = m_components->isChecked();
    options.resultantArrows = m_resultant->isChecked();
    options.shearArrows = m_shearResultant->isChecked();
    options.opacity = m_opacity->value() / 100.;
    options.gain = m_gain->value();
    options.arrowWidth = m_arrowWidth->value();
    options.resultantSize = m_resultantSize->value();
    m_canvas->setOptions(options);
    m_scale->setVisible(options.spatialReadings);
    m_scale->setCaption(options.measuredCounts ? tr("SDK Fz / counts") : tr("Simulated Fz / counts"));
    m_scale->setPressureScale(m_canvas->pressureScaleMaximum(), m_canvas->heatmapScaleStops());
    const bool heatmap = options.mode == DisplayMode::NormalHeatmapShear;
    m_heatmapSensitivity->parentWidget()->setVisible(heatmap);
    m_modelColorAtRest->parentWidget()->setVisible(heatmap);
    m_shearDirection->parentWidget()->setVisible(options.shearArrows);
    m_shearThreshold->parentWidget()->setVisible(stableShearEnabled());
    updatePointRows();
    const bool hasArrowControls = options.mode == DisplayMode::Xyz || options.shearArrows;
    m_arrowWidth->setEnabled(hasArrowControls);
    m_resultantSize->setEnabled(hasArrowControls);
    m_gain->setEnabled(hasArrowControls || options.mode == DisplayMode::DotMatrix);
    for (auto *toggle : {m_points, m_resultant, m_components}) toggle->setEnabled(options.mode == DisplayMode::Xyz);
    m_reverseZ->setEnabled(!isNormalForceMode(options.mode));
    m_opacityValue->setText(QString::number(m_opacity->value()) + '%');
    m_jumpLimit->setSpecialValueText(options.measuredCounts ? tr("Off") : QString());
    m_noiseThreshold->setEnabled(m_noise->isChecked());
    m_status->setVisible(m_showStatus->isChecked());
    m_readings->setVisible(!m_hideReadings->isChecked());
    updatePanelLayout();
    publish();
}

void TactileGloveWidget::restoreSettings()
{
    QSettings settings;
    settings.beginGroup("tactileGlove/display");
    for (auto *button : {m_reverseZ, m_points, m_resultant, m_components, m_hideReadings, m_fullFingerCoverage, m_modelColorAtRest})
        button->setChecked(settings.value(button->objectName(), button->isChecked()).toBool());
    for (auto *spin : {m_gain, m_arrowWidth, m_resultantSize, m_heatmapSensitivity})
        spin->setValue(settings.value(spin->objectName(), spin->value()).toDouble());
    m_shearThreshold->setValue(settings.value(m_shearThreshold->objectName(), ShearWindow::DefaultThreshold).toInt());
    m_opacity->setValue(settings.value(m_opacity->objectName(), m_opacity->value()).toInt());
    m_mode->setCurrentIndex(qMax(0, m_mode->findData(settings.value("mode", m_mode->currentData()))));
    restoreShearResultant();
    const int savedPoints = settings.value("pointsPerArray", 25).toInt();
    // Both earlier standard layouts saved their point counts as the preference.
    m_density->setCurrentIndex(settings.value("density", savedPoints==45 || savedPoints==49 || savedPoints==81 ? "standard" : "native").toString()=="standard" ? 1 : 0);
    restoreFilterSettings();
}

void TactileGloveWidget::restoreFilterSettings()
{
    const bool sim = source() == Source::Simulation;
    QSettings settings;
    const QSignalBlocker blockDirection(m_shearDirection);
    m_shearDirection->setCurrentIndex(settings.value(ShearDirectionKey, true).toBool() ? 1 : 0);
    settings.beginGroup(sim ? "tactileGlove/display" : "tactileGlove/display/sdkFilters");
    const QSignalBlocker blockJump(m_jumpLimit), blockNoise(m_noise), blockThreshold(m_noiseThreshold);
    m_jumpLimit->setMinimum(sim ? 1 : 0);
    m_jumpLimit->setValue(settings.value(m_jumpLimit->objectName(), sim ? 5000 : 0).toInt());
    m_noise->setChecked(settings.value(m_noise->objectName(), sim).toBool());
    m_noiseThreshold->setValue(settings.value(m_noiseThreshold->objectName(), 150).toInt());
}

bool TactileGloveWidget::stableShearEnabled() const
{
    return m_shearResultant->isChecked() && m_shearDirection->currentData().toBool();
}

void TactileGloveWidget::restoreShearResultant()
{
    const QSignalBlocker block(m_shearResultant);
    const bool defaultOn = m_mode->currentIndex() != int(DisplayMode::Xyz);
    m_shearResultant->setChecked(QSettings().value(shearResultantKey(m_mode), defaultOn).toBool());
}

void TactileGloveWidget::saveSettings() const
{
    QSettings settings;
    settings.beginGroup("tactileGlove/display");
    for (auto *button : {m_reverseZ, m_points, m_resultant, m_components, m_hideReadings, m_fullFingerCoverage, m_modelColorAtRest})
        settings.setValue(button->objectName(), button->isChecked());
    for (auto *spin : {m_gain, m_arrowWidth, m_resultantSize, m_heatmapSensitivity})
        settings.setValue(spin->objectName(), spin->value());
    settings.setValue(m_shearThreshold->objectName(), m_shearThreshold->value());
    settings.setValue(m_opacity->objectName(), m_opacity->value());
    settings.setValue("mode", m_mode->currentData());
    settings.setValue("density", m_density->currentData());
    if (source() != Source::Simulation)
        settings.beginGroup("sdkFilters");
    settings.setValue(m_noise->objectName(), m_noise->isChecked());
    settings.setValue(m_jumpLimit->objectName(), m_jumpLimit->value());
    settings.setValue(m_noiseThreshold->objectName(), m_noiseThreshold->value());
}

void TactileGloveWidget::inspectPoint(int array, int point)
{
    const int index = m_arrayChoice->findData(array);
    if (index < 0 || point < 0) return;
    if (source() != Source::Simulation &&
        (m_binding->currentIndex() - 1 != array / RegionsPerHand || !m_mapping.mapped(array % RegionsPerHand)))
        return;
    const QSignalBlocker block(m_arrayChoice);
    m_arrayChoice->setCurrentIndex(index);
    m_selectedArray = array;
    updatePointRows();
    if (point >= m_table->rowCount()) return;
    selectPoint(point);
    m_table->scrollToItem(m_table->item(point, 0));
}

void TactileGloveWidget::selectPoint(int point)
{
    m_selectedPoints[m_selectedArray] = point;
    const QSignalBlocker block(m_table);
    if (m_table->currentRow() != point)
        m_table->setCurrentCell(point, 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    m_canvas->setSelection(m_selectedArray, point, m_arrayChoice->currentText());
    updatePlots();
    if (m_ready) updateStatus();
}

double TactileGloveWidget::noiseThreshold() const
{
    return m_noise->isChecked() ? m_noiseThreshold->value() : 0;
}

void TactileGloveWidget::refreshFrame()
{
    if (source() != Source::Simulation) {
        if (m_replayFinished || m_replayPaused || (!m_replay.isOpen() && !listening())) return;
        if (m_stream.packets) {
            const auto now = streamNow();
            m_stream.expire(now);
            if (now - m_stream.arrivalUs <= 10'100'000) updatePlots(true);
            if (now - m_stream.arrivalUs <= StreamTimeoutUs || m_hadLiveScene) {
                publishHardwareScene();
                m_hadLiveScene = m_stream.available(now);
            }
        }
        if (m_lastStatusMs < 0 || m_clock.elapsed() - m_lastStatusMs >= 100 ||
            (!m_writer.active() && m_tareHand->isEnabled() != m_stream.canTareHand(streamNow())))
            updateStatus();
        return;
    }
    const auto now = m_clock.nsecsElapsed();
    m_simulation.tick(now, m_jumpLimit->value());
    publishSimulationScene();
    updatePlots(true);
    if (m_lastStatusMs < 0 || m_clock.elapsed() - m_lastStatusMs >= 100) updateStatus();
}

void TactileGloveWidget::publish()
{
    if (source()==Source::Simulation) publishSimulationScene();
    else {
        publishHardwareScene();
        m_hadLiveScene = m_stream.available(streamNow());
    }
    updatePlots();
    updateStatus();
}

void TactileGloveWidget::publishSimulationScene()
{
    const auto &history = m_simulation.history();
    std::optional<ShearOverlay> confirmed;
    if (stableShearEnabled()) {
        confirmed.emplace();
        const auto now = m_clock.nsecsElapsed();
        for (int a = 0; a < ArrayCount; ++a) {
            const auto &region = model(Hand(a / RegionsPerHand)).regions[a % RegionsPerHand];
            ShearWindow window;
            for (auto it = history.rbegin(); it != history.rend() && !window.full(); ++it) {
                if (now - it->timeNs > qint64(ShearWindow::DurationUs * 1000)) break;
                window.add(region, it->readings[a], m_simulation.baseline()[a], noiseThreshold());
                if (it->startsSegment) break;
            }
            (*confirmed)[a] = window.confirmed(patchLayout(region.index).nativeCount, m_shearThreshold->value());
        }
    }
    m_canvas->setReadings(m_simulation.displayed(), m_simulation.baseline(), noiseThreshold(), nullptr, nullptr,
                          confirmed ? &*confirmed : nullptr);
}

tactile::Force TactileGloveWidget::plotForce(const ArrayReadings &raw, int point, double noise) const
{
    const auto &baseline = m_simulation.baseline()[m_selectedArray];
    if (point >= 0) return displayPointForce(m_selectedArray%RegionsPerHand,raw, baseline, point, noise);
    if (isNormalForceMode(m_canvas->options().mode)) {
        ArrayReadings values;
        std::transform(raw.begin(), raw.end(), baseline.begin(), values.begin(),
                       [noise](const auto &value, const auto &zero) { return displayForce(value, zero, noise); });
        const auto &region = model(Hand(m_selectedArray / RegionsPerHand)).regions[m_selectedArray % RegionsPerHand];
        return surfaceResultant(region, values);
    }
    tactile::Force sum;
    for (int i = 0; i < patchLayout(m_selectedArray%RegionsPerHand).nativeCount; ++i) sum += displayForce(raw[i], baseline[i], noise);
    return sum;
}

void TactileGloveWidget::updatePlots(bool appendFrame)
{
    if (m_hideReadings->isChecked()) return;
    if (source()!=Source::Simulation) { updateHardwarePlots(appendFrame); return; }
    const int selected = m_selectedPoints[m_selectedArray];
    const int series = m_chartResultant->isChecked() ? -1 : selected;
    const auto name = series < 0 ? tr("Array resultant") : patchLayout(m_selectedArray%RegionsPerHand).label(series);
    const auto chartLabel = tr("%1 · %2 · time (s)").arg(name, m_simulation.tared() ? tr("simulated delta counts") : tr("simulated counts"));
    if (m_chartLabel->text() != chartLabel) m_chartLabel->setText(chartLabel);
    const auto tableLabel = m_simulation.tared() ? tr("Simulated zero-point deltas · counts") : tr("Simulated XYZ readings · counts");
    if (m_tableLabel->text() != tableLabel) m_tableLabel->setText(tableLabel);

    const double noise = noiseThreshold();
    const auto &history = m_simulation.history();
    const auto &displayed = m_simulation.displayed()[m_selectedArray];
    const auto &tableReadings = m_simulation.latest()[m_selectedArray];
    const auto value = plotForce(displayed, series, noise);
    const double values[]{value.x, value.y, value.z};
    for (int i = 0; i < 3; ++i)
        m_values[i]->setText(QStringLiteral("%1 %2").arg(QChar('X' + i)).arg(values[i], 0, 'f', 0));

    m_curve->setHistory(history, m_clock.nsecsElapsed(), appendFrame, [&](size_t i) {
        return plotForce(history[i].readings[m_selectedArray], series, noise);
    });
    if (appendFrame && m_clock.elapsed() - m_lastTableMs < 50) return;
    m_lastTableMs = m_clock.elapsed();
    // Publish one table change for the frame instead of invalidating the view once per axis.
    auto *tableModel = m_table->model();
    QSignalBlocker batch(tableModel);
    bool changed = false;
    for (int point = 0; point < m_table->rowCount(); ++point) {
        const auto current = plotForce(tableReadings, point, noise);
        const double axes[]{current.x, current.y, current.z};
        for (int axis = 0; axis < 3; ++axis) {
            const auto text = QString::number(axes[axis], 'f', 0);
            auto *cell = m_table->item(point, axis + 1);
            if (cell->text() != text) {
                cell->setText(text);
                changed = true;
            }
        }
    }
    batch.unblock();
    if (changed) tableModel->dataChanged(tableModel->index(0, 1), tableModel->index(m_table->rowCount() - 1, 3),
                                         {Qt::DisplayRole});
}

void TactileGloveWidget::updateStatus()
{
    m_lastStatusMs = m_clock.elapsed();
    inputControls();
    updateOverview();
    if (!m_showStatus->isChecked()) return;
    if (source()!=Source::Simulation) { m_status->setText(inputStatus()); return; }
    auto text = tr("Simulation · %1 frames · %2 rejected").arg(m_simulation.frames()).arg(m_simulation.rejected());
    if (m_simulation.holding()) text += tr(" · holding last accepted frame");
    m_status->setText(text);
}

void TactileGloveWidget::retranslate()
{
    m_connectionButton->setText(tr("Connection settings"));
    m_displayButton->setText(tr("Display settings"));
    m_displayTitle->setText(m_displayButton->text());
    m_tare->setText(tr("Set delta zero point"));
    m_tareHand->setText(tr("Tare whole hand"));
    m_reset->setText(tr("Reset view"));
    m_front->setText(tr("Front view"));
    m_connect->setText(tr("Connect sensor"));
    translateDiagnostics();
    m_disconnect->setText(tr("Disconnect sensor"));
    m_minimizeConnection->setAccessibleName(tr("Minimize connection settings"));
    m_minimizeDisplay->setAccessibleName(tr("Minimize display settings"));
    m_device->setItemText(m_device->findData(int(Source::Simulation)), tr("Simulation"));
    tactileSettingCaption(m_device,tr("Data source"));
    m_binding->setItemText(0,tr("Select a hand"));
    m_binding->setItemText(1,tr("Left hand"));
    m_binding->setItemText(2,tr("Right hand"));
    tactileSettingCaption(m_binding,tr("Stream hand"));
    tactileSettingCaption(m_transport, tr("Connection"));
    tactileSettingCaption(m_wiring, tr("USB wiring"));
    m_wiring->setItemText(0, tr("Five channels (A–E)"));
    m_wiring->setItemText(1, tr("Legacy seven (A–G)"));
    m_wiring->setAccessibleDescription(tr("Select the wiring before connecting. A3 and E3 are optional palm sensors on five-channel boards."));
    tactileSettingCaption(m_usbRate, tr("Sample rate"));
    const auto rateHelp = tr("Target per sensor and per frame, 1–50 Hz. Readings expire after 300 ms even at low rates.");
    m_usbRate->setAccessibleDescription(rateHelp);
    tactileSettingCaption(m_strictUsb, tr("Require all selected USB channels"));
    tactileSettingCaption(m_port,tr("UDP port"));
    tactileSettingCaption(m_alignmentWindow,tr("Region update window"),tr("ms"));
    tactileSettingCaption(m_arrayChoice, tr("Sensor array"));
    tactileSettingCaption(m_preset, tr("Simulation preset"));
    m_preset->setItemText(int(Preset::Rest), tr("At rest"));
    m_preset->setItemText(int(Preset::FingertipContact), tr("Fingertip contact"));
    m_preset->setItemText(int(Preset::Pinch), tr("Thumb-index pinch"));
    m_preset->setItemText(int(Preset::Grip), tr("Full-hand grip"));
    const QStringList hands{tr("Left hand"), tr("Right hand"), tr("Both hands")};
    for (int i = 0; i < hands.size(); ++i) m_handButtons->button(i)->setText(hands[i]);
    updateHandButtons();
    translateTactileDisplayMode(m_mode);
    m_mode->setItemText(int(DisplayMode::NormalShear), tr("Normal and shear forces"));
    m_mode->setItemText(int(DisplayMode::NormalHeatmapShear), tr("Normal force heatmap and shear"));
    tactileSettingCaption(m_heatmapSensitivity, tr("Heatmap sensitivity"), tr("x"));
    tactileSettingCaption(m_shearResultant, tr("Shear force resultant"));
    tactileSettingCaption(m_shearDirection, tr("Shear arrow direction"));
    m_shearDirection->setItemText(0, tr("Instantaneous direction"));
    m_shearDirection->setItemText(1, tr("Stable direction"));
    tactileSettingCaption(m_shearThreshold, tr("Shear arrow threshold per point"), tr("counts"));
    tactileSettingCaption(m_modelColorAtRest, tr("Use model color at zero pressure"));
    tactileSettingCaption(m_reverseZ, tr("Reverse Z arrow direction"));
    tactileSettingCaption(m_jumpLimit, tr("Display jump limit"), tr("counts/frame"));
    tactileSettingCaption(m_noise, tr("Suppress small readings"));
    tactileSettingCaption(m_noiseThreshold, tr("Noise threshold"), tr("counts"));
    translateTactileGains(m_gain, m_arrowWidth, m_resultantSize);
    tactileSettingCaption(m_density, tr("Display method"));
    m_density->setItemText(0, tr("Physical points (26 / 21 / 18 / 8)"));
    m_density->setItemText(1, tr("Standard interpolation"));
    m_density->setItemText(2, tr("Dense interpolation"));
    tactileSettingCaption(m_fullFingerCoverage, tr("Full finger coverage"));
    m_opacityLabel->setText(tr("Model visibility"));
    m_opacity->setAccessibleName(m_opacityLabel->text());
    tactileSettingCaption(m_resultant, tr("Resultant"));
    tactileSettingCaption(m_components, tr("XYZ components"));
    tactileSettingCaption(m_points, tr("Point forces"));
    tactileSettingCaption(m_showStatus, tr("Show communication status"));
    tactileSettingCaption(m_hideReadings, tr("Hide chart and values list"));
    m_chartWindow->setAccessibleName(tr("Chart time range"));
    m_chartResultant->setText(tr("Array resultant"));
    m_table->setHorizontalHeaderLabels({tr("Point"), QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")});
    m_table->setColumnWidth(0, qMax(46, m_table->fontMetrics().horizontalAdvance(tr("Point")) + 16));

    for (auto *combo : {m_device, m_binding, m_transport, m_wiring, m_preset, m_mode, m_shearDirection, m_density}) sizeTactileSettingsCombo(combo);
    m_arrayChoice->setProperty("tactileCompactControl", true);
    m_arrayChoice->setMinimumHeight(30);
    sizeTactileSettingsSpins(this);
    m_port->setFixedWidth(qMax(m_port->width(), m_port->fontMetrics().horizontalAdvance(QStringLiteral("65535")) + 76));
    for (auto *button : {m_connectionButton, m_displayButton, m_connect, m_disconnect, m_tare, m_tareHand, m_reset, m_front, m_chartResultant}) {
        button->setProperty("tactileCompactControl", true);
        button->setFixedSize(button->fontMetrics().horizontalAdvance(button->text()) + 20, 28);
    }
    rebuildArrays();
    applySettings();
}

void TactileGloveWidget::updateHardwarePlots(bool appendFrame)
{
    const int region = m_selectedArray % RegionsPerHand;
    const auto &p = m_stream.regions[region];
    const auto &mapping = m_mapping.regions[region];
    const bool bound = boundArray();
    const bool mapped = bound && m_mapping.mapped(region);
    const bool data = mapped && p.last.count;
    const bool resultant = mapped && m_chartResultant->isChecked();
    const int selected = m_selectedPoints[m_selectedArray];
    const int jumpLimit = m_jumpLimit->value();
    const double noise = noiseThreshold();
    const auto mappedZero = p.zero && mapped ? mapping.map(*p.zero) : ArrayReadings{};
    const auto chartValue = [&](const ArrayReadings &points) {
        if (!resultant) return displayPointForce(region, points, mappedZero, selected, noise);
        auto values = points;
        for (int i = 0; i < patchLayout(region).nativeCount; ++i)
            values[i] = displayForce(values[i], mappedZero[i], noise);
        return surfaceResultant(model(Hand(m_selectedArray / RegionsPerHand)).regions[region], values);
    };
    const auto current = data ? mappedCurrentReadings(region) : ArrayReadings{};
    const QString dash=QStringLiteral("—");
    const auto name = resultant ? tr("Array resultant") : patchLayout(region).label(selected);
    const auto units = p.zero ? tr("delta counts") : tr("counts");
    m_chartLabel->setText(tr("%1 · %2 · time (s)").arg(name, units));
    QString tableLabel;
    if (!bound) tableLabel=tr("Unbound hand · offline");
    else if (!mapped) tableLabel=tr("Physical layout · slot mapping unverified");
    else if (m_stream.packets && p.last.status == CXG_RESERVED) tableLabel=tr("Not detected");
    else if (!p.last.count) tableLabel=tr("Waiting for the first valid sample");
    else if (!m_stream.fresh(region,streamNow())) tableLabel=tr("Last valid reading · stale");
    else if (p.zero) tableLabel=m_stream.handTared() ? tr("Whole-hand zero set") : tr("Software zero · selected region");
    else tableLabel = tr("Mapped SDK readings · counts");
    const auto flags = region < FingerRegions && data && m_stream.fresh(region, streamNow()) ? m_stream.health.regions[region] : GloveHealth::Region{};
    const auto describe = [&](quint32 mask) {
        QStringList warnings;
        if (mask & flags.saturated) warnings << tr("Saturated");
        if (mask & flags.jump) warnings << tr("Sudden change");
        if (mask & flags.stuck) warnings << tr("Unchanged XYZ");
        return warnings.join(QStringLiteral(" · "));
    };
    if (flags.warnings()) {
        const quint32 selectedBit = selected >= 0 && selected < mapping.slotsByPoint.size() ?
            1u << mapping.slotsByPoint[selected] : 0;
        tableLabel += QStringLiteral("\n") + (flags.warnings() & selectedBit ?
            tr("P%1 · %2").arg(selected + 1).arg(describe(selectedBit)) :
            tr("Highlighted points · %1").arg(describe(flags.warnings())));
    }
    m_tableLabel->setText(tableLabel);
    const auto elapsed = quint64(std::max<qint64>(0, streamNow() - m_stream.arrivalUs));
    const auto end = m_stream.publishedUs + std::min(elapsed, std::numeric_limits<quint64>::max() - m_stream.publishedUs);
    const auto value = data ? chartValue(current) : tactile::Force{};
    const double xyz[]{value.x,value.y,value.z};
    for (int i=0;i<3;++i) m_values[i]->setText(QStringLiteral("%1 %2").arg(QChar('X'+i)).arg(data ? QString::number(xyz[i],'f',0) : dash));
    m_curve->setMeasuredHistory(p, end, data, appendFrame, [&](size_t i) {
        return chartValue(mapping.mapSample(p.history, i, jumpLimit));
    });
    if (appendFrame && m_lastTableMs >= 0 && m_clock.elapsed() - m_lastTableMs < 32) return;
    m_lastTableMs = m_clock.elapsed();
    auto *tableModel = m_table->model();
    QSignalBlocker block(tableModel);
    bool changed = false;
    for (int row=0; row<m_table->rowCount(); ++row) {
        tactile::Force f;
        if (data) f=displayPointForce(region, current, mappedZero, row, noise);
        const auto mask = row < mapping.slotsByPoint.size() ? flags.warnings() & (1u << mapping.slotsByPoint[row]) : 0u;
        auto *id = m_table->item(row, 0);
        const auto description = mask ? describe(mask) : QString();
        if (description != id->data(Qt::AccessibleDescriptionRole).toString()) {
            id->setData(Qt::AccessibleDescriptionRole, description);
            id->setData(Qt::BackgroundRole, mask ? QVariant(QColor(244, 167, 45, 125)) : QVariant{});
            changed = true;
        }
        const double xyz[]{f.x,f.y,f.z};
        for (int axis=0; axis<3; ++axis) {
            const auto text=data ? QString::number(xyz[axis],'f',0) : dash;
            auto *item=m_table->item(row,axis+1);
            if (item->text()!=text) {
                item->setText(text);
                changed = true;
            }
        }
    }
    block.unblock();
    if (changed) tableModel->dataChanged(tableModel->index(0, 0), tableModel->index(m_table->rowCount()-1, 3),
                                         {Qt::DisplayRole, Qt::BackgroundRole, Qt::AccessibleDescriptionRole});
}
