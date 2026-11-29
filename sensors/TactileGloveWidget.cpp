#include "TactileGloveWidget.h"
#include "TactileGloveCanvas.h"
#include "TactileSceneAdapter.h"
#include "../UiStyle.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFormLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace {

class PressureScale final : public QWidget {
public:
    explicit PressureScale(QWidget *parent) : QWidget(parent) { setFixedHeight(29); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        const QRectF bar(4, 2, width() - 8, 6);
        QLinearGradient gradient(bar.topLeft(), bar.topRight());
        for (int i = 0; i <= 20; ++i) {
            const double fraction = i / 20.;
            gradient.setColorAt(fraction, TactileSceneAdapter::forceColor(fraction * TactileSceneAdapter::PressureColorMaximum));
        }
        painter.fillRect(bar, gradient);
        painter.setPen(palette().color(QPalette::Text));
        const auto labels = QRectF(4, 10, width() - 8, 18);
        painter.drawText(labels, Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("0%"));
        painter.drawText(labels, Qt::AlignHCenter | Qt::AlignVCenter, TactileGloveWidget::tr("Simulated pressure"));
        painter.drawText(labels, Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("100%"));
    }
};

}

TactileGloveWidget::TactileGloveWidget(QWidget *parent) : QWidget(parent)
{
    using tactileGlove::DisplayHands;
    using tactileGlove::Preset;
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 6);
    root->setSpacing(6);
    auto *buttons = UiStyle::wrappingRow(nullptr, 6);
    root->addLayout(buttons);
    m_connectionButton = new QPushButton;
    m_connectionButton->setObjectName("gloveConnectionSettings");
    m_connectionButton->setCheckable(true);
    m_connectionButton->setChecked(true);
    m_displayButton = new QPushButton;
    m_displayButton->setObjectName("gloveDisplaySettings");
    m_displayButton->setCheckable(true);
    m_reset = new QPushButton;
    m_front = new QPushButton;
    for (auto *button : {m_connectionButton, m_displayButton, m_reset, m_front}) buttons->addWidget(button);

    auto *connectionPanel = new QWidget;
    connectionPanel->setObjectName("gloveConnectionPanel");
    UiStyle::card(connectionPanel);
    auto *connectionForm = new QFormLayout(connectionPanel);
    m_device = new QComboBox;
    m_device->addItem(QString());
    m_device->setEnabled(false);
    m_connect = new QPushButton;
    m_connect->setObjectName("gloveConnect");
    m_connect->setEnabled(false);
    auto *connectionRow = new QHBoxLayout;
    connectionRow->addWidget(m_device, 1);
    connectionRow->addWidget(m_connect);
    m_deviceLabel = new QLabel;
    m_deviceLabel->setBuddy(m_device);
    connectionForm->addRow(m_deviceLabel, connectionRow);
    root->addWidget(connectionPanel);
    connect(m_connectionButton, &QPushButton::toggled, connectionPanel, &QWidget::setVisible);

    auto *displayPanel = new QWidget;
    displayPanel->setObjectName("gloveDisplayPanel");
    UiStyle::card(displayPanel);
    auto *displayForm = new QFormLayout(displayPanel);
    m_hands = new QComboBox;
    m_hands->setObjectName("gloveHandSelection");
    for (const auto mode : {DisplayHands::Left, DisplayHands::Right, DisplayHands::Both})
        m_hands->addItem(QString(), static_cast<int>(mode));
    m_hands->setCurrentIndex(m_hands->findData(static_cast<int>(DisplayHands::Both)));
    m_preset = new QComboBox;
    m_preset->setObjectName("gloveSimulationPreset");
    for (const auto mode : {Preset::Rest, Preset::FingertipContact, Preset::Pinch, Preset::Grip})
        m_preset->addItem(QString(), static_cast<int>(mode));
    m_preset->setCurrentIndex(m_preset->findData(static_cast<int>(Preset::FingertipContact)));
    m_arrows = new QCheckBox;
    m_arrows->setObjectName("glovePressureArrows");
    m_handsLabel = new QLabel;
    m_handsLabel->setBuddy(m_hands);
    m_presetLabel = new QLabel;
    m_presetLabel->setBuddy(m_preset);
    displayForm->addRow(m_handsLabel, m_hands);
    displayForm->addRow(m_presetLabel, m_preset);
    displayForm->addRow(m_arrows);
    root->addWidget(displayPanel);
    displayPanel->hide();
    connect(m_displayButton, &QPushButton::toggled, displayPanel, &QWidget::setVisible);

    auto *canvas = new TactileGloveCanvas;
    root->addWidget(canvas, 1);
    m_scale = new PressureScale(this);
    root->addWidget(m_scale);
    m_controlsHint = new QLabel;
    m_controlsHint->setWordWrap(true);
    root->addWidget(m_controlsHint);
    connect(m_hands, &QComboBox::currentIndexChanged, canvas, [canvas, this] {
        canvas->setHands(static_cast<DisplayHands>(m_hands->currentData().toInt()));
    });
    connect(m_preset, &QComboBox::currentIndexChanged, canvas, [canvas, this] {
        canvas->setPreset(static_cast<Preset>(m_preset->currentData().toInt()));
    });
    connect(m_arrows, &QCheckBox::toggled, canvas, &TactileGloveCanvas::setPressureArrows);
    connect(m_reset, &QPushButton::clicked, canvas, &TactileGloveCanvas::resetView);
    connect(m_front, &QPushButton::clicked, canvas, &TactileGloveCanvas::frontView);
    retranslate();
}

void TactileGloveWidget::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) retranslate();
}

void TactileGloveWidget::retranslate()
{
    m_connectionButton->setText(tr("Connection settings"));
    m_displayButton->setText(tr("Display settings"));
    m_reset->setText(tr("Reset view"));
    m_front->setText(tr("Front view"));
    m_deviceLabel->setText(tr("Device"));
    m_device->setItemText(0, tr("Awaiting glove SDK"));
    m_connect->setText(tr("Connect"));
    m_handsLabel->setText(tr("Hands"));
    m_presetLabel->setText(tr("Simulation preset"));
    m_hands->setItemText(0, tr("Left hand"));
    m_hands->setItemText(1, tr("Right hand"));
    m_hands->setItemText(2, tr("Both hands"));
    m_preset->setItemText(0, tr("At rest"));
    m_preset->setItemText(1, tr("Fingertip contact"));
    m_preset->setItemText(2, tr("Thumb-index pinch"));
    m_preset->setItemText(3, tr("Full-hand grip"));
    m_arrows->setText(tr("Show pressure arrows"));
    m_controlsHint->setText(tr("Left drag to rotate · Middle drag to pan · Scroll to zoom"));
    m_scale->update();
}
