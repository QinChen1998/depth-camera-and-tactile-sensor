#include "TactileGloveWidget.h"
#include "TactileGloveCanvas.h"
#include "TactileHistory.h"
#include "TactilePlot.h"
#include "TactileViewControls.h"

#include <QButtonGroup>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QHeaderView>
#include <QFileDialog>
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

using namespace tactileGlove;

namespace {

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

QString shearDirectionKey(bool snapshot)
{
    return snapshot ? QStringLiteral("tactileGlove/display/snapshotStableShear") : QStringLiteral("tactileGlove/display/stableShear");
}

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
    template<class Series>
    void setWireHistory(const std::deque<GloveSample> &history, quint64 endUs, bool enabled, bool optimized, Series force) {
        m_samples.clear();
        m_end = tactile::TactileHistory::WindowNs;
        if (enabled) for (size_t i = 0; i < history.size(); ++i) {
            const auto &p = history[i];
            if (p.timeUs>endUs || endUs-p.timeUs>10000000) continue;
            const auto value=force(i);
            const bool continuous = p.smoothCount > 1;
            m_samples.append({m_end-qint64(endUs-p.timeUs)*1000, value,
                              p.startsSegment || (optimized && !continuous), optimized && continuous && p.startsSegment});
        }
        update();
    }
    template<class Series>
    void setHistory(const std::deque<SimulationSample> &history, qint64 end, bool appendFrame, bool optimized, Series force) {
        if (!appendFrame || history.empty()) {
            m_samples.clear();
        } else {
            auto first = std::lower_bound(m_samples.begin(), m_samples.end(), history.front().timeNs,
                [](const TactilePlotSample &sample, qint64 time) { return sample.timeNs < time; });
            m_samples.erase(m_samples.begin(), first);
        }
        for (size_t i = size_t(m_samples.size()); i < history.size(); ++i) {
            const auto &sample = history[i];
            m_samples.append({sample.timeNs, force(i), sample.startsSegment || (optimized && sample.smoothCount == 1), false});
        }
        m_end = end;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        paintTactileCurve(*this, m_samples, m_end, tactile::TactileHistory::WindowNs, true);
    }

private:
    QVector<TactilePlotSample> m_samples;
    qint64 m_end = 0;
};

TactileGloveWidget::TactileGloveWidget(QWidget *parent, bool offlineOnly) : QWidget(parent), m_frameTimer(this)
{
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
    sceneLayout->setSpacing(5);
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
    auto *connection = createConnectionPanel();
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
        m_hands = DisplayHands(id);
        m_canvas->setHands(m_hands);
        rebuildArrays();
        publish();
    });
    connect(m_arrayChoice, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        m_selectedArray = m_arrayChoice->itemData(index).toInt();
        updatePointRows();
        selectPoint(selectedIndex(m_selectedArray));
    });
    connect(m_table, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row >= 0 && row < m_table->rowCount()) selectPoint(row);
    });
    connect(m_canvas, &TactileGloveCanvas::pointSelected, this, [this](int array, int point) {
        const int index = m_arrayChoice->findData(array);
        if (index < 0 || point < 0) return;
        if (source()!=Source::Simulation) {
            if (m_binding->currentIndex()-1!=array/RegionsPerHand || !m_mapping.mapped(array%RegionsPerHand)) return;
            m_dataView->setCurrentIndex(1);
        }
        const QSignalBlocker block(m_arrayChoice);
        m_arrayChoice->setCurrentIndex(index);
        m_selectedArray = array;
        updatePointRows();
        if (point >= m_table->rowCount()) return;
        selectPoint(point);
        m_table->scrollToItem(m_table->item(point, 0));
    });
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
    connect(m_device,&QComboBox::currentIndexChanged,this,&TactileGloveWidget::changeSource);
    connect(m_binding,&QComboBox::currentIndexChanged,this,&TactileGloveWidget::changeSource);
    connect(m_loadMap,&QPushButton::clicked,this,[this] {
        const auto path=QFileDialog::getOpenFileName(this,tr("Load verified installation map"),{},tr("Installation maps (*.json)"));
        if (!path.isEmpty()) loadInstallationMap(path);
    });
    connect(m_connect,&QPushButton::clicked,this,&TactileGloveWidget::activateInput);
    connect(m_alignmentWindow,&QSpinBox::valueChanged,this,&TactileGloveWidget::applySettings);
    connect(m_dataView,&QComboBox::currentIndexChanged,this,[this]{ applySettings(); });
    connect(m_readoutMode, &QPushButton::toggled, this, [this](bool checked) {
        QSettings().setValue("tactileGlove/display/optimizedReadings", checked);
        publish();
    });
    connect(&m_socket,&QUdpSocket::readyRead,this,&TactileGloveWidget::drainUdp);
    m_replayTimer.setSingleShot(true);
    m_replayTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_replayTimer,&QTimer::timeout,this,&TactileGloveWidget::advanceReplay);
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
        QSettings().setValue(shearDirectionKey(source() == Source::Snapshot), m_shearDirection->currentData());
        applySettings();
    });
    connect(m_shearThreshold, &QSpinBox::valueChanged, this, settingsChanged);
    connect(m_density, &QComboBox::currentIndexChanged, this, settingsChanged);
    connect(m_showStatus, &QPushButton::toggled, this, &TactileGloveWidget::applySettings);
    m_ready = true;
    if (offlineOnly) {
        m_device->removeItem(int(Source::Udp));
        m_device->setCurrentIndex(int(Source::Snapshot));
    }
}

QWidget *TactileGloveWidget::createConnectionPanel()
{
    auto *panel = new QWidget;
    panel->setObjectName("gloveConnectionPanel");
    auto *layout = tactileSettingsPanelLayout(panel, QSizePolicy::Maximum);
    m_minimizeConnection = tactileMinimizeButton(layout, m_connectionButton, QStringLiteral("gloveMinimizeConnection"));
    m_device = new TactileSettingsCombo;
    m_device->setObjectName("gloveDevice");
    for (int i=0; i<4; ++i) m_device->addItem(QString());
    layout->addWidget(tactileSettingRow(m_device));
    m_binding = new TactileSettingsCombo;
    m_binding->setObjectName("gloveStreamHand");
    for (int i=0; i<3; ++i) m_binding->addItem(QString());
    layout->addWidget(tactileSettingRow(m_binding));
    m_port = new TactileSettingsSpin<QSpinBox>;
    m_port->setObjectName("gloveUdpPort");
    m_port->setRange(1,65535);
    m_port->setValue(45454);
    layout->addWidget(tactileSettingRow(m_port,true));
    m_alignmentWindow=new TactileSettingsSpin<QSpinBox>;
    m_alignmentWindow->setObjectName("gloveReplyWindowMs");
    m_alignmentWindow->setRange(1,300);
    m_alignmentWindow->setValue(10);
    layout->addWidget(tactileSettingRow(m_alignmentWindow,true));
    m_dataView = new TactileSettingsCombo;
    m_dataView->setObjectName("gloveDataView");
    m_dataView->addItem(QString());
    m_dataView->addItem(QString());
    m_dataView->setCurrentIndex(1);
    layout->addWidget(tactileSettingRow(m_dataView));
    m_readoutMode = new QPushButton;
    m_readoutMode->setObjectName("gloveReadoutMode");
    m_readoutMode->setCheckable(true);
    m_readoutMode->setProperty("tactileCompactControl", true);
    layout->addWidget(tactileSettingRow(m_readoutMode));
    m_loadMap=new QPushButton;
    m_loadMap->setObjectName("gloveLoadMap");
    layout->addWidget(m_loadMap,0,Qt::AlignRight);
    m_inputStatus = new QLabel;
    m_inputStatus->setObjectName("gloveInputStatus");
    m_inputStatus->setWordWrap(true);
    layout->addWidget(m_inputStatus);
    m_connect = new QPushButton;
    m_connect->setObjectName("gloveConnect");
    m_connect->setEnabled(false);
    layout->addWidget(m_connect, 0, Qt::AlignRight);
    return panel;
}

QWidget *TactileGloveWidget::createDisplayPanel()
{
    auto *panel = new QWidget;
    panel->setObjectName("gloveDisplayPanel");
    auto *layout = tactileSettingsPanelLayout(panel);
    m_minimizeDisplay = tactileMinimizeButton(layout, m_displayButton, QStringLiteral("gloveMinimizeDisplay"));

    m_preset = new TactileSettingsCombo;
    m_preset->setObjectName("gloveSimulationPreset");
    for (const auto preset : {Preset::Rest, Preset::FingertipContact, Preset::Pinch, Preset::Grip})
        m_preset->addItem(QString(), int(preset));
    m_preset->setCurrentIndex(int(Preset::FingertipContact));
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
    for (QWidget *field : QList<QWidget *>{m_preset, m_mode, m_heatmapSensitivity, m_shearResultant, m_shearDirection, m_shearThreshold,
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
    m_arrayChoice->setMaxVisibleItems(13);
    m_arrayChoice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_arrayChoice->setMinimumContentsLength(12);
    layout->addWidget(tactileSettingRow(m_arrayChoice));
    auto *chartHeader = new QHBoxLayout;
    m_chartLabel = new QLabel;
    m_chartLabel->setWordWrap(true);
    chartHeader->addWidget(m_chartLabel, 1);
    m_chartResultant = new QPushButton;
    m_chartResultant->setObjectName("glovePlotResultant");
    m_chartResultant->setCheckable(true);
    chartHeader->addWidget(m_chartResultant);
    layout->addLayout(chartHeader);
    m_curve = new GloveCurveCanvas;
    layout->addWidget(m_curve, 1);
    auto *values = new QHBoxLayout;
    for (auto &label : m_values) {
        label = new QLabel;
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

int &TactileGloveWidget::selectedIndex(int array)
{
    return wireView() ? m_selectedSlots[array] : m_selectedPoints[array];
}

void TactileGloveWidget::updatePointRows()
{
    const auto &layout = patchLayout(m_selectedArray%RegionsPerHand);
    const int count = wireView() ? WireSlots : m_density->currentIndex()==1 ? int(layout.sites.size()) : layout.nativeCount;
    const QSignalBlocker block(m_table);
    m_table->setRowCount(count);
    for (int row=0; row<count; ++row) {
        for (int c=0; c<4; ++c) if (!m_table->item(row,c)) {
            auto *cell = new QTableWidgetItem;
            cell->setTextAlignment(c ? Qt::AlignRight | Qt::AlignVCenter : Qt::AlignCenter);
            m_table->setItem(row,c,cell);
        }
        m_table->item(row,0)->setText(wireView() ? QStringLiteral("S%1").arg(row+1) : layout.label(row));
    }
    selectedIndex(m_selectedArray)=std::clamp(selectedIndex(m_selectedArray),0,count-1);
    const int selected = selectedIndex(m_selectedArray);
    m_table->setCurrentCell(selected, 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    m_canvas->setSelection(m_selectedArray, selected, m_arrayChoice->currentText());
}

void TactileGloveWidget::setRenderingActive(bool active)
{
    if (active && m_autoListen) {
        m_autoListen = false;
        if (source() == Source::Udp && m_socket.state() != QAbstractSocket::BoundState)
            activateInput();
    }
    if (!active) {
        m_frameTimer.stop();
    } else if (!m_frameTimer.isActive()) {
        if (source()==Source::Simulation) m_simulation.restartSegment();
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
            m_arrayChoice->addItem(tr("%1 · %2 · %3").arg(hands[int(hand)], fingers[int(region.finger)], segments[int(region.segment)]),
                                   arrayIndex(hand, index));
        }
    }
    const int index = m_arrayChoice->findData(m_selectedArray);
    m_arrayChoice->setCurrentIndex(index < 0 ? m_selectedArray % RegionsPerHand : index);
    m_selectedArray = m_arrayChoice->currentData().toInt();
    updatePointRows();
    const int point = selectedIndex(m_selectedArray);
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
    const auto orientation = tactileContentOrientation(width(), compact);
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
    m_readoutMode->setChecked(settings.value("optimizedReadings", false).toBool());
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
    const bool snapshot = source() == Source::Snapshot;
    const QSignalBlocker blockDirection(m_shearDirection);
    m_shearDirection->setCurrentIndex(settings.value(shearDirectionKey(snapshot), !snapshot).toBool() ? 1 : 0);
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

void TactileGloveWidget::selectPoint(int point)
{
    selectedIndex(m_selectedArray) = point;
    const QSignalBlocker block(m_table);
    if (m_table->currentRow() != point)
        m_table->setCurrentCell(point, 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    m_canvas->setSelection(m_selectedArray, point, m_arrayChoice->currentText());
    updatePlots();
    if (m_ready && source()!=Source::Simulation) updateStatus();
}

double TactileGloveWidget::noiseThreshold() const
{
    return m_noise->isChecked() ? m_noiseThreshold->value() : 0;
}

void TactileGloveWidget::refreshFrame()
{
    if (source()!=Source::Simulation) { m_stream.expire(streamNow()); publishHardwareScene(); updatePlots(true); updateStatus(); return; }
    const auto now = m_clock.nsecsElapsed();
    m_simulation.tick(now, m_jumpLimit->value());
    publishSimulationScene();
    updatePlots(true);
    updateStatus();
}

void TactileGloveWidget::publish()
{
    if (source()==Source::Simulation) publishSimulationScene();
    else publishHardwareScene();
    updatePlots();
    updateStatus();
}

void TactileGloveWidget::publishSimulationScene()
{
    const auto &history = m_simulation.history();
    const bool optimized = optimizedReadings() && !history.empty();
    Readings smoothed;
    if (optimized)
        for (int a = 0; a < ArrayCount; ++a)
            smoothed[a] = m_simulation.smoothedArray(history.size() - 1, a);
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
                if (it->startsSegment || (optimized && it->smoothCount == 1)) break;
            }
            (*confirmed)[a] = window.confirmed(patchLayout(region.index).nativeCount, m_shearThreshold->value());
        }
    }
    m_canvas->setReadings(optimized ? smoothed : m_simulation.displayed(), m_simulation.baseline(), noiseThreshold(), nullptr, nullptr,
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
    if (source()!=Source::Simulation) { updateHardwarePlots(); return; }
    const int selected = selectedIndex(m_selectedArray);
    const int series = m_chartResultant->isChecked() ? -1 : selected;
    const auto name = series < 0 ? tr("Array resultant") : patchLayout(m_selectedArray%RegionsPerHand).label(series);
    const auto chartLabel = tr("%1 · %2 · time (s)").arg(name, m_simulation.tared() ? tr("simulated delta counts") : tr("simulated counts"));
    if (m_chartLabel->text() != chartLabel) m_chartLabel->setText(chartLabel);
    const auto tableLabel = m_simulation.tared() ? tr("Simulated zero-point deltas · counts") : tr("Simulated XYZ readings · counts");
    if (m_tableLabel->text() != tableLabel) m_tableLabel->setText(tableLabel);

    const double noise = noiseThreshold();
    const auto &history = m_simulation.history();
    const bool optimized = optimizedReadings() && !history.empty();
    const auto displayed = optimized ? m_simulation.smoothedArray(history.size() - 1, m_selectedArray)
                                     : m_simulation.displayed()[m_selectedArray];
    const auto &tableReadings = optimized ? displayed : m_simulation.latest()[m_selectedArray];
    const auto value = plotForce(displayed, series, noise);
    const double values[]{value.x, value.y, value.z};
    for (int i = 0; i < 3; ++i)
        m_values[i]->setText(QStringLiteral("%1 %2").arg(QChar('X' + i)).arg(values[i], 0, 'f', 0));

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

    m_curve->setHistory(history, m_clock.nsecsElapsed(), appendFrame, optimized, [&](size_t i) {
        return plotForce(optimized ? m_simulation.smoothedArray(i, m_selectedArray) : history[i].readings[m_selectedArray], series, noise);
    });
}

void TactileGloveWidget::updateStatus()
{
    inputControls();
    if (source()!=Source::Simulation) { m_status->setText(inputStatus()); return; }
    if (!m_showStatus->isChecked()) return;
    auto text = tr("Simulation · %1 frames · %2 rejected").arg(m_simulation.frames()).arg(m_simulation.rejected());
    if (m_simulation.holding()) text += tr(" · holding last accepted frame");
    m_status->setText(text);
}

void TactileGloveWidget::retranslate()
{
    m_connectionButton->setText(tr("Connection settings"));
    m_displayButton->setText(tr("Display settings"));
    m_tare->setText(tr("Set delta zero point"));
    m_tareHand->setText(tr("Tare whole hand"));
    m_reset->setText(tr("Reset view"));
    m_front->setText(tr("Front view"));
    m_connect->setText(tr("Connect"));
    m_minimizeConnection->setAccessibleName(tr("Minimize connection settings"));
    m_minimizeDisplay->setAccessibleName(tr("Minimize display settings"));
    m_device->setItemText(0,tr("Simulation"));
    m_device->setItemText(1,tr("Measured snapshot"));
    m_device->setItemText(2,tr("Recording file"));
    m_device->setItemText(3,tr("SDK UDP (localhost)"));
    tactileSettingCaption(m_device,tr("Data source"));
    m_binding->setItemText(0,tr("Select a hand"));
    m_binding->setItemText(1,tr("Left hand"));
    m_binding->setItemText(2,tr("Right hand"));
    tactileSettingCaption(m_binding,tr("Stream hand"));
    tactileSettingCaption(m_port,tr("UDP port"));
    tactileSettingCaption(m_alignmentWindow,tr("Cross-region reply window"),tr("ms"));
    m_dataView->setItemText(0,tr("Protocol slots"));
    m_dataView->setItemText(1,tr("Physical layout"));
    tactileSettingCaption(m_dataView,tr("Readings"));
    tactileSettingCaption(m_readoutMode, tr("Readout mode"));
    m_readoutMode->setAccessibleDescription(tr("Click to switch. Optimized readings average up to three samples within 50 ms. Dashed lines mark short gaps."));
    m_readoutMode->setFixedSize(qMax(m_readoutMode->fontMetrics().horizontalAdvance(tr("Normal readings")),
                                     m_readoutMode->fontMetrics().horizontalAdvance(tr("Optimized readings"))) + 24, 28);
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
    m_density->setItemText(0, tr("Physical points (26 / 18 / 8)"));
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
    m_chartResultant->setText(tr("Array resultant"));
    m_table->setHorizontalHeaderLabels({tr("Point"), QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")});
    m_table->setColumnWidth(0, qMax(46, m_table->fontMetrics().horizontalAdvance(tr("Point")) + 16));

    for (auto *combo : {m_device, m_binding, m_dataView, m_preset, m_mode, m_shearDirection, m_density}) sizeTactileSettingsCombo(combo);
    m_arrayChoice->setProperty("tactileCompactControl", true);
    m_arrayChoice->setMinimumHeight(30);
    sizeTactileSettingsSpins(this);
    for (auto *button : {m_connectionButton, m_displayButton, m_connect, m_tare, m_tareHand, m_reset, m_front, m_chartResultant}) {
        button->setProperty("tactileCompactControl", true);
        button->setFixedSize(button->fontMetrics().horizontalAdvance(button->text()) + 20, 28);
    }
    rebuildArrays();
    m_loadMap->setText(tr("Load verified installation map"));
    applySettings();
}

void TactileGloveWidget::updateHardwarePlots()
{
    const int region = m_selectedArray % RegionsPerHand;
    const auto &p = m_stream.regions[region];
    const auto &mapping = m_mapping.regions[region];
    const bool protocolSlots = wireView();
    const bool optimized = optimizedReadings();
    const bool bound = boundArray();
    const bool mapped = bound && m_mapping.mapped(region);
    const bool data = bound && (protocolSlots || mapped) && p.last.count;
    const bool resultant = !protocolSlots && mapped && m_chartResultant->isChecked();
    const int selected = selectedIndex(m_selectedArray);
    const int jumpLimit = m_jumpLimit->value();
    const double noise = noiseThreshold();
    const auto mappedZero = p.zero && mapped ? mapping.map(*p.zero) : ArrayReadings{};
    const auto pointValue = [&](const ArrayReadings &wire, const ArrayReadings &points, int i) {
        return protocolSlots ? (p.zero ? tactile::relativeForce(wire[i], (*p.zero)[i]) : wire[i])
                             : displayPointForce(region, points, mappedZero, i, noise);
    };
    const auto chartValue = [&](const ArrayReadings &wire, const ArrayReadings &points) {
        if (!resultant) return pointValue(wire, points, selected);
        auto values = points;
        for (int i = 0; i < patchLayout(region).nativeCount; ++i)
            values[i] = displayForce(values[i], mappedZero[i], noise);
        return surfaceResultant(model(Hand(m_selectedArray / RegionsPerHand)).regions[region], values);
    };
    const auto current = data && !protocolSlots ? mappedCurrentReadings(region) : ArrayReadings{};
    const QString dash=QStringLiteral("—");
    auto name = protocolSlots ? QStringLiteral("S%1").arg(selected + 1) : patchLayout(region).label(selected);
    if (resultant) name = tr("Array resultant");
    const auto units = p.zero ? tr("delta counts") : protocolSlots ? tr("raw counts") : tr("counts");
    m_chartLabel->setText(tr("%1 · %2 · time (s)").arg(name, units));
    QString tableLabel;
    if (!bound) tableLabel=tr("Unbound hand · offline");
    else if (!protocolSlots && !mapped) tableLabel=tr("Physical layout · slot mapping unverified");
    else if (!p.last.count) tableLabel=tr("Waiting for the first valid sample");
    else if (!m_stream.fresh(region,streamNow())) tableLabel=tr("Last valid reading · stale");
    else if (p.zero) tableLabel=m_stream.handTared() ? tr("Whole-hand zero set") : tr("Software zero · selected region");
    else tableLabel = protocolSlots ? tr("Raw SDK slots · counts") : tr("Mapped SDK readings · counts");
    m_tableLabel->setText(tableLabel);
    const QSignalBlocker block(m_table);
    for (int row=0; row<m_table->rowCount(); ++row) {
        tactile::Force f;
        if (data) f=pointValue(p.last.raw,current,row);
        const double xyz[]{f.x,f.y,f.z};
        for (int axis=0; axis<3; ++axis) {
            const auto text=data ? QString::number(xyz[axis],'f',0) : dash;
            auto *item=m_table->item(row,axis+1);
            if (item->text()!=text) item->setText(text);
        }
    }
    const auto end=m_stream.publishedUs+quint64(std::max<qint64>(0,streamNow()-m_stream.arrivalUs));
    const auto value = data ? chartValue(p.last.raw, current) : tactile::Force{};
    const double xyz[]{value.x,value.y,value.z};
    for (int i=0;i<3;++i) m_values[i]->setText(QStringLiteral("%1 %2").arg(QChar('X'+i)).arg(data ? QString::number(xyz[i],'f',0) : dash));
    m_curve->setWireHistory(p.history, end, data, optimized, [&](size_t i) {
        const auto points = protocolSlots ? ArrayReadings{} : mapping.mapSample(p.history, i, jumpLimit, optimized);
        return chartValue(p.history[i].readings, points);
    });
}
