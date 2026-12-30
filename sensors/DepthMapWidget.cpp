#include "DepthMapWidget.h"
#include "DepthorClip.h"
#include "../AppEdition.h"
#include "RvCameraView.h"
#include "../UiStyle.h"
#include "RvDtofCandidates.h"
#include "RvDepthView.h"
#include "RvDepthDiagnostic.h"
#include "ImagePresentation.h"
#include "RvSessionController.h"

#include <QtCore/QSettings>
#include <QtCore/QDir>
#include <QtCore/QList>
#include <QtCore/QLocale>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QInputDialog>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QProgressBar>
#include <QtCore/QDateTime>
#include <QtCore/QEvent>
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtGui/QGuiApplication>
#include <QtGui/QStandardItemModel>
#include <QtGui/QTransform>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QTabWidget>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <cmath>
#include <exception>

namespace
{
constexpr auto ColorModeKey = "depth/colorMode";
enum ColorMode { FixedColor, DynamicColor };

constexpr struct {
    const char *name;
    Qt::ArrowType arrow;
    QPoint step;
    const char *description;
} ProjectionDirections[] = {
    {"tofOffsetLeft", Qt::LeftArrow, {-1, 0}, QT_TRANSLATE_NOOP("DepthMapWidget", "Move ToF points left")},
    {"tofOffsetRight", Qt::RightArrow, {1, 0}, QT_TRANSLATE_NOOP("DepthMapWidget", "Move ToF points right")},
    {"tofOffsetUp", Qt::UpArrow, {0, -1}, QT_TRANSLATE_NOOP("DepthMapWidget", "Move ToF points up")},
    {"tofOffsetDown", Qt::DownArrow, {0, 1}, QT_TRANSLATE_NOOP("DepthMapWidget", "Move ToF points down")}
};

class ColorRangeInput final : public QDoubleSpinBox {
public:
    using QDoubleSpinBox::QDoubleSpinBox;

    QValidator::State validate(QString &text, int &position) const override
    {
        static const QRegularExpression decimal(QStringLiteral("\\A[0-9]*\\.?[0-9]*\\z"));
        return decimal.match(text).hasMatch() ? QDoubleSpinBox::validate(text, position) : QValidator::Invalid;
    }
};

class DepthViewTabs final : public QTabWidget {
public:
    using QTabWidget::QTabWidget;
    QSize sizeHint() const override { return minimumSizeHint(); }
    QSize minimumSizeHint() const override
    {
        return {ImagePresentation::MinimumViewportWidth, ImagePresentation::MinimumViewportHeight};
    }
};

}

DepthMapWidget::DepthMapWidget(QWidget *parent)
    : QWidget(parent)

{
    setObjectName(QStringLiteral("depthMapWidget"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(ImagePresentation::Margin, ImagePresentation::Margin,
                               ImagePresentation::Margin, ImagePresentation::Margin);
    layout->setSpacing(ImagePresentation::Spacing);
    auto *settingsRow = new QWidget(this);
    settingsRow->setObjectName("imageSettingsRow");
    auto *settingsLayout = new QVBoxLayout(settingsRow);
    settingsLayout->setContentsMargins(0, 0, 0, 0);
    settingsLayout->setSpacing(ImagePresentation::Spacing);
    m_rvControls = new QWidget(settingsRow);
    auto *rvLayout = UiStyle::wrappingRow(m_rvControls, ImagePresentation::Spacing);
    m_rvModelCaption = new QLabel(m_rvControls);
    m_rvModelCaption->setObjectName("rvDepthModelLabel");
    m_rvModel = new QComboBox(m_rvControls);
    m_rvModel->setObjectName("rvDepthModel");
    for (const auto &scheme : AppEdition::imagingSchemes())
        m_rvModel->addItem(QString(), scheme);
#ifndef DCTS_CUSTOMER_BUILD
    m_rvModel->setMaxVisibleItems(m_rvModel->count());
#endif
    m_rvModel->setMinimumWidth(0);
    m_rvModel->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_rvModel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    rvLayout->addWidget(m_rvModelCaption);
    rvLayout->addWidget(m_rvModel);
    bool angleValid=false;
    const auto savedAngle=QSettings().value("depth/nativeTofRotationDegrees",90).toInt(&angleValid);
    m_nativeTofRotation=angleValid&&savedAngle>=0&&savedAngle<360?savedAngle:90;
    QSettings().setValue("depth/nativeTofRotationDegrees",m_nativeTofRotation);
    m_nativeTofAngle=new QPushButton(m_rvControls);m_nativeTofAngle->setObjectName("rvNativeTofAngle");
    connect(m_nativeTofAngle,&QPushButton::clicked,this,&DepthMapWidget::editNativeTofRotation);
    rvLayout->addWidget(m_nativeTofAngle);
    m_rvStart = new QPushButton(m_rvControls); m_rvStart->setObjectName("rvDepthStart");
    m_rvStop = new QPushButton(m_rvControls); m_rvStop->setObjectName("rvDepthStop");
    m_rvReconnect = new QPushButton(m_rvControls); m_rvReconnect->setObjectName("rvDepthReconnect");
    for (auto *button : {m_rvStart, m_rvStop, m_rvReconnect}) rvLayout->addWidget(button);
    settingsLayout->addWidget(m_rvControls, 1);
    connect(m_rvModel, &QComboBox::activated, this, [this](int) {
        m_sessionControlsKey.clear();
        if(m_session)m_session->selectImagingScheme(m_rvModel->currentData().toString(),m_session->dtofCandidateSettings());
        syncSessionControls();
    });
    layout->addWidget(settingsRow);
    // The hidden tab bar does not need space, but the scroll area must reserve
    // the viewport height alongside the wrapped controls.
    m_depthTabs=new DepthViewTabs(this);m_depthTabs->setObjectName("rvDepthTabs");
    m_depthTabs->setStyleSheet(QStringLiteral("QTabWidget::pane { border: 0; margin: 0; padding: 0; }"));
    m_rvCanvas=new RvDepthView(m_depthTabs);m_rvCanvas->setObjectName("rvNativeDepthCanvas");m_rvCanvas->setRadialMode(false);m_rvCanvas->setNativeGridSize(QSize(48,32));
    m_rvCanvas->setNativeDisplayMirrored(true);
    syncNativeTofRotation();
    m_assistCanvas=new RvDepthView(m_depthTabs);m_assistCanvas->setObjectName("rvAssistDepthCanvas");
    m_depthTabs->addTab(m_rvCanvas,QString());m_depthTabs->addTab(m_assistCanvas,QString());
    m_depthTabs->tabBar()->hide();layout->addWidget(m_depthTabs,1);
    m_switchOverlay=new QWidget(m_depthTabs);m_switchOverlay->setObjectName("rvImagingSwitchOverlay");
    m_switchOverlay->setAutoFillBackground(true);
    auto switchPalette=m_switchOverlay->palette();switchPalette.setColor(QPalette::Window,QColor("#11161d"));
    switchPalette.setColor(QPalette::WindowText,QColor("#c9d1d9"));m_switchOverlay->setPalette(switchPalette);
    auto *switchLayout=new QVBoxLayout(m_switchOverlay);switchLayout->setContentsMargins(24,24,24,24);
    switchLayout->addStretch();
    m_switchTitle=new QLabel(m_switchOverlay);m_switchTitle->setObjectName("rvImagingProgressTitle");m_switchTitle->setAlignment(Qt::AlignCenter);m_switchTitle->setWordWrap(true);
    m_switchTitle->setStyleSheet("color: #dce6f0; background: transparent; font-weight: 600;");
    switchLayout->addWidget(m_switchTitle);
    auto *progressRow=new QHBoxLayout;progressRow->addStretch(1);
    m_switchProgress=new QProgressBar(m_switchOverlay);m_switchProgress->setObjectName("rvImagingSwitchProgress");
    m_switchProgress->setRange(0,1000);m_switchProgress->setValue(0);m_switchProgress->setTextVisible(true);
    m_switchProgress->setFormat("%p%");m_switchProgress->setMaximumWidth(400);
    m_switchProgress->setFixedHeight(22);
    m_switchProgress->setStyleSheet("QProgressBar { border: 1px solid #344355; border-radius: 5px; background: #202936; color: #ffffff; text-align: center; } QProgressBar::chunk { background: #176bb8; border-radius: 4px; }");
    progressRow->addWidget(m_switchProgress,6);progressRow->addStretch(1);switchLayout->addLayout(progressRow);
    m_switchDetail=new QLabel(m_switchOverlay);m_switchDetail->setObjectName("rvImagingProgressDetail");m_switchDetail->setAlignment(Qt::AlignCenter);m_switchDetail->setWordWrap(true);
    m_switchDetail->setStyleSheet("color: #a9b8c8; background: transparent;");
    switchLayout->addWidget(m_switchDetail);switchLayout->addStretch();
    m_switchOverlay->hide();m_depthTabs->installEventFilter(this);
    m_switchUiTimer=new QTimer(this);m_switchUiTimer->setInterval(33);
    connect(m_switchUiTimer,&QTimer::timeout,this,[this]{
        if(m_switchUiActive)advanceImagingSwitchUi();
        else syncAutomaticConnectionUi();
    });
    connect(m_depthTabs,&QTabWidget::currentChanged,this,[this]{updateRvPresentation();if(m_switchUiActive)m_switchOverlay->raise();});
    m_imageSettings=ImageDisplaySettings::shared();
    connect(m_imageSettings.data(),&ImageDisplaySettings::colorRangeChanged,this,&DepthMapWidget::syncDisplayColors);
    connect(m_imageSettings.data(),&ImageDisplaySettings::blackOutsideRangeChanged,this,&DepthMapWidget::syncDisplayColors);
    auto *statusRow = new QWidget(this);
    statusRow->setObjectName("imageStatusRow");
    auto *saveControls = UiStyle::wrappingRow(statusRow, ImagePresentation::Spacing);
    m_rvCanvas->setDisplayRotationDegrees(displayRotationDegrees());
    m_assistCanvas->setDisplayRotationDegrees(displayRotationDegrees());
    connect(m_imageSettings.data(), &ImageDisplaySettings::rotationChanged, this, [this](int degrees) {
        m_rvCanvas->setDisplayRotationDegrees(degrees);
        m_assistCanvas->setDisplayRotationDegrees(degrees);
    });
    m_saveButton = new QPushButton(this);m_saveButton->setObjectName("depthMapSave");
    m_saveCamera = new QCheckBox(this);m_saveCamera->setObjectName("depthMapSaveCamera");
    m_saveCamera->setChecked(QSettings().value("depth/saveCameraImage",false).toBool());
    connect(m_saveCamera,&QCheckBox::toggled,this,[](bool checked){QSettings().setValue("depth/saveCameraImage",checked);});
    m_saveButton->setEnabled(false);
    auto *fpsLabel=new QLabel(QStringLiteral("FPS: 0.0"),statusRow);
    fpsLabel->setObjectName("depthFpsLabel");fpsLabel->setMinimumWidth(75);
    saveControls->addWidget(fpsLabel);
    saveControls->addWidget(m_saveCamera);
    saveControls->addWidget(m_saveButton);
    if (!AppEdition::Customer) {
        m_monocularButton=new QPushButton(this);
        m_monocularButton->setObjectName("depthMonocularOnly");
        m_monocularButton->setCheckable(true);
        m_monocularButton->hide();
        saveControls->addWidget(m_monocularButton);
        connect(m_monocularButton,&QPushButton::toggled,this,[this](bool enabled){
            if(m_session)m_session->setMonocularDisplay(enabled);
        });
    }
    m_colorMode = new QComboBox(statusRow);
    m_colorMode->setObjectName("rvDepthColorMode");
    m_colorMode->addItems({QString(), QString()});
    m_colorMode->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    saveControls->addWidget(m_colorMode);

    m_blackOutsideRange = new QCheckBox(statusRow);
    m_blackOutsideRange->setObjectName("depthBlackOutsideRange");
    m_blackOutsideRange->setChecked(m_imageSettings->blackOutsideRange());
    saveControls->addWidget(m_blackOutsideRange);
    connect(m_blackOutsideRange, &QCheckBox::toggled, this, [this](bool enabled){m_imageSettings->setBlackOutsideRange(enabled);});
    connect(m_imageSettings.data(), &ImageDisplaySettings::blackOutsideRangeChanged, this, [this](bool enabled){const QSignalBlocker block(m_blackOutsideRange);m_blackOutsideRange->setChecked(enabled);});

    auto *minimum = new ColorRangeInput(statusRow);
    auto *maximum = new ColorRangeInput(statusRow);
    minimum->setObjectName("rvColorMinimum");
    maximum->setObjectName("rvColorMaximum");
    auto locale = QLocale::c();
    locale.setNumberOptions(QLocale::RejectGroupSeparator | QLocale::OmitGroupSeparator);
    for (auto *field : {minimum, maximum}) {
        field->setLocale(locale);
        field->setDecimals(3);
        field->setRange(ImageDisplaySettings::MinimumColorRangeM, ImageDisplaySettings::MaximumColorRangeM);
        field->setSingleStep(.1);
        field->setButtonSymbols(QAbstractSpinBox::NoButtons);
        field->setMinimumWidth(67);
    }
    minimum->setValue(m_imageSettings->colorMinimum());
    maximum->setValue(m_imageSettings->colorMaximum());
    m_colorMinimumLabel = new QLabel(statusRow);
    m_colorMaximumLabel = new QLabel(statusRow);
    m_colorMinimumLabel->setBuddy(minimum);
    m_colorMaximumLabel->setBuddy(maximum);
    m_applyColorRange = new QPushButton(statusRow);
    m_applyColorRange->setObjectName("rvColorRangeApply");
    QList<QWidget *> fixedColorControls{m_blackOutsideRange, m_applyColorRange};
    for (const auto &[label, field] : {qMakePair(m_colorMinimumLabel, minimum), qMakePair(m_colorMaximumLabel, maximum)}) {
        auto *range = new QWidget(statusRow);
        auto *pair = new QHBoxLayout(range);
        pair->setContentsMargins(0, 0, 0, 0);
        pair->setSpacing(ImagePresentation::Spacing);
        pair->addWidget(label);
        pair->addWidget(field);
        saveControls->addWidget(range);
        fixedColorControls.append(range);
    }
    saveControls->addWidget(m_applyColorRange);
    const auto validRange = [minimum, maximum] {
        return minimum->hasAcceptableInput() && maximum->hasAcceptableInput()
            && minimum->value() < maximum->value();
    };
    const auto updateApply = [this, validRange] { m_applyColorRange->setEnabled(validRange()); };
    for (auto *field : {minimum, maximum}) {
        connect(field, &QDoubleSpinBox::valueChanged, this, updateApply);
        connect(field->findChild<QLineEdit *>(), &QLineEdit::textChanged, this, updateApply);
    }
    connect(m_applyColorRange, &QPushButton::clicked, this, [this, minimum, maximum, validRange] {
        if(validRange()){
            m_imageSettings->setColorRange(minimum->value(),maximum->value());
        }
    });
    updateApply();

    const auto applyColorMode = [this, fixedColorControls](int index) {
        const bool dynamic = index == DynamicColor;
        for (auto *control : fixedColorControls)
            control->setVisible(!dynamic);
        m_rvCanvas->setDynamicColoring(dynamic);
        m_assistCanvas->setDynamicColoring(dynamic);
    };
    m_colorMode->setCurrentIndex(QSettings().value(ColorModeKey).toString() == "dynamic" ? DynamicColor : FixedColor);
    applyColorMode(m_colorMode->currentIndex());
    connect(m_colorMode, &QComboBox::currentIndexChanged, this, [applyColorMode](int index) {
        QSettings().setValue(ColorModeKey, index == DynamicColor ? QStringLiteral("dynamic") : QStringLiteral("fixed"));
        applyColorMode(index);
    });

    auto *fpsRefresh=new QTimer(this);fpsRefresh->setInterval(250);
    connect(fpsRefresh,&QTimer::timeout,this,[this,fpsLabel]{
        double fps=0;
        for(auto *view:{m_rvCanvas,m_assistCanvas})
            if(view->isVisible())fps=view->displayedFps();
        fpsLabel->setText(QStringLiteral("FPS: %1").arg(fps,0,'f',1));
    });
    fpsRefresh->start();
    connect(m_rvStart, &QPushButton::clicked, this, [this]{if (m_session) m_session->start();});
    connect(m_rvStop, &QPushButton::clicked, this, [this]{if (m_session) m_session->stop();});
    connect(m_rvReconnect, &QPushButton::clicked, this, [this]{if (m_session) m_session->reconnectNow();});
    layout->addWidget(statusRow);
    if (!AppEdition::Customer) {
        m_benefitStatus = new QLabel(this);
        m_benefitStatus->setObjectName("benefitStatus");
        m_benefitStatus->setWordWrap(true);
        m_benefitStatus->setTextFormat(Qt::PlainText);
        m_benefitStatus->hide();
        layout->addWidget(m_benefitStatus);
        m_diagnosticsRow = new QWidget(this);
        auto *diagnostics = UiStyle::wrappingRow(m_diagnosticsRow,ImagePresentation::Spacing);
        m_tofPointsButton = new QPushButton(m_diagnosticsRow);
        m_tofPointsButton->setObjectName("depthPairedTofPoints");
        m_tofPointsButton->setCheckable(true);
        diagnostics->addWidget(m_tofPointsButton);
        connect(m_tofPointsButton,&QPushButton::toggled,this,[this](bool visible) {
            m_assistCanvas->setTofPointsVisible(visible);
            m_tofPointsButton->setText(visible?tr("Hide ToF points"):tr("Show ToF points"));
        });
        m_pairedRgbButton = new QPushButton(m_diagnosticsRow);
        m_pairedRgbButton->setObjectName("depthPairedRgb");
        m_pairedRgbButton->setCheckable(true);
        diagnostics->addWidget(m_pairedRgbButton);
        connect(m_pairedRgbButton,&QPushButton::toggled,this,[this](bool visible) {
            m_assistCanvas->setPairedRgbVisible(visible);
            m_pairedRgbButton->setText(visible?tr("Return to depth"):tr("ToF / RGB alignment"));
            updateRvPresentation();
        });
        m_projectionControls = createProjectionControls();
        diagnostics->addWidget(m_projectionControls);
        m_recordButton = new QPushButton(m_diagnosticsRow);
        m_recordButton->setObjectName("depthDiagnosticRecord");
        diagnostics->addWidget(m_recordButton);
        connect(m_recordButton,&QPushButton::clicked,this,&DepthMapWidget::chooseDiagnosticRecordingFolder);
        m_openRecording = new QPushButton(m_diagnosticsRow);
        m_openRecording->setObjectName("depthOpenRecordingFolder");
        m_openRecording->setEnabled(false);
        diagnostics->addWidget(m_openRecording);
        connect(m_openRecording,&QPushButton::clicked,this,[this] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_recordingFolder));
        });
        m_diagnosticsRow->hide();
        layout->addWidget(m_diagnosticsRow);
        m_recordStatus = new QLabel(this);
        m_recordStatus->setObjectName("depthDiagnosticStatus");
        m_recordStatus->setWordWrap(true);
        m_recordStatus->hide();
        layout->addWidget(m_recordStatus);
        m_recordTimer = new QTimer(this);
        m_recordTimer->setInterval(100);
        connect(m_recordTimer,&QTimer::timeout,this,&DepthMapWidget::updateDiagnosticRecording);
    }
    connect(m_saveButton,&QPushButton::clicked,this,&DepthMapWidget::saveCurrentFrame);

    syncDisplayColors();
    retranslateUi();
    syncSessionControls();
}

QWidget *DepthMapWidget::createProjectionControls()
{
    auto *group = new QWidget(m_diagnosticsRow);
    group->setObjectName("tofProjectionControls");
    auto *row = new QHBoxLayout(group);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(ImagePresentation::Spacing);
    m_fusionUnit = new QCheckBox(group);
    m_fusionUnit->setObjectName("fusion640UnitAlignment");
    row->addWidget(m_fusionUnit);
    connect(m_fusionUnit,&QCheckBox::toggled,this,[this](bool enabled) {
        if (m_session) m_session->setFusionUnitEnabled(enabled);
        syncProjectionOffset();
    });
    m_projectionOffsetLabel = new QLabel(group);
    m_projectionOffsetLabel->setObjectName("tofProjectionOffset");
    row->addWidget(m_projectionOffsetLabel);
    for (const auto &direction : ProjectionDirections) {
        auto *button = new QToolButton(group);
        button->setObjectName(QLatin1String(direction.name));
        button->setArrowType(direction.arrow);
        button->setAutoRepeat(true);
        row->addWidget(button);
        connect(button, &QToolButton::clicked, this, [this, step = direction.step] {
            if (!m_session) return;
            const int pixels = QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier) ? 5 : 1;
            const QPoint delta = QTransform().rotate(-displayRotationDegrees()).map(step * pixels);
            m_session->setTofProjectionOffset(m_session->tofProjectionOffset() + delta);
        });
    }
    m_resetProjectionOffset = new QPushButton(group);
    m_resetProjectionOffset->setObjectName("tofOffsetReset");
    row->addWidget(m_resetProjectionOffset);
    connect(m_resetProjectionOffset, &QPushButton::clicked, this, [this] {
        if (m_session) m_session->setTofProjectionOffset({});
    });
    return group;
}

void DepthMapWidget::syncProjectionOffset()
{
    if (!m_projectionControls) return;
    const auto offset = m_session ? m_session->tofProjectionOffset() : QPoint{};
    const QSignalBlocker block(m_fusionUnit);
    const bool available=m_session && m_session->fusion640Selected() && m_session->fusionUnitAvailable();
    m_fusionUnit->setVisible(available);
    m_fusionUnit->setChecked(available && m_session->fusionUnitEnabled());
    if (m_session && m_session->benefitSelected()) {
        m_projectionOffsetLabel->setText(tr("Fixed calibration"));
        return;
    }
    m_projectionOffsetLabel->setText(tr("ToF Δx %1, Δy %2 px").arg(offset.x()).arg(offset.y()));
    m_resetProjectionOffset->setEnabled(!offset.isNull());
}

int DepthMapWidget::selectedWidth() const
{
    if(m_depthTabs->currentIndex()==1&&m_session)return RvCameraView::outputProfile(m_session->assistHostModel()).outputWidth;
    if(m_session&&RvDtofCandidates::isNativeDepth(m_session->dtofCandidateMode()))
        return RvDtofCandidates::nativeDepthGrid(m_session->dtofCandidateMode()).width();
    return m_session ? m_session->depthWidth() : m_snapshot.metadata["width"].toInt(144);
}

int DepthMapWidget::selectedHeight() const
{
    if(m_depthTabs->currentIndex()==1&&m_session)return RvCameraView::outputProfile(m_session->assistHostModel()).outputHeight;
    if(m_session&&RvDtofCandidates::isNativeDepth(m_session->dtofCandidateMode()))
        return RvDtofCandidates::nativeDepthGrid(m_session->dtofCandidateMode()).height();
    if (!m_session) return m_snapshot.metadata["height"].toInt(81);
    switch (m_session->depthWidth()) {
    case 288: return 162;
    case 384: return 256;
    case 576: return 324;
    default: return 81;
    }
}

int DepthMapWidget::displayRotationDegrees() const
{
    return m_imageSettings->rotationDegrees();
}

void DepthMapWidget::setDisplayRotationDegrees(int degrees)
{
    m_imageSettings->setRotationDegrees(degrees);
}

void DepthMapWidget::syncNativeTofRotation()
{
    m_nativeTofAngle->setText(tr("Input angle (%1°)").arg(m_nativeTofRotation));
    m_nativeTofAngle->setToolTip(tr("Rotate both native ToF displays clockwise. UniDepth, raw measurements and saved images keep their orientation."));
    m_rvCanvas->setNativeDisplayRotationDegrees(m_nativeTofRotation);
}

void DepthMapWidget::editNativeTofRotation()
{
    QInputDialog dialog(this);dialog.setObjectName("rvNativeTofAngleDialog");
    dialog.setWindowTitle(tr("Native ToF angle"));dialog.setInputMode(QInputDialog::IntInput);
    dialog.setLabelText(tr("Clockwise angle (0–359°):"));dialog.setIntRange(0,359);dialog.setIntValue(m_nativeTofRotation);
    dialog.setOkButtonText(tr("Apply"));dialog.setCancelButtonText(tr("Cancel"));
    if(dialog.exec()!=QDialog::Accepted)return;
    m_nativeTofRotation=dialog.intValue();QSettings().setValue("depth/nativeTofRotationDegrees",m_nativeTofRotation);
    syncNativeTofRotation();
}

void DepthMapWidget::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event && event->type() == QEvent::LanguageChange)
        retranslateUi();
}

void DepthMapWidget::retranslateUi()
{
    syncNativeTofRotation();
    m_sessionControlsKey.clear();
    m_colorMode->setItemText(FixedColor, tr("Fixed color range"));
    m_colorMode->setItemText(DynamicColor, tr("Dynamic + histogram equalization"));
    m_colorMode->setAccessibleName(tr("Depth map color mode"));
    m_colorMode->setItemData(DynamicColor, tr("Equalize depths from 0.10 to 10.00 m in each frame. Colors can vary across frames."), Qt::ToolTipRole);
    m_blackOutsideRange->setText(tr("Black outside range"));
    m_colorMinimumLabel->setText(tr("Minimum (m)"));
    m_colorMaximumLabel->setText(tr("Maximum (m)"));
    m_applyColorRange->setText(tr("Apply"));
    m_saveButton->setText(tr("Save depth map"));
    if (m_recordButton) {
        m_fusionUnit->setText(tr("Unit alignment"));
        m_fusionUnit->setToolTip(tr("Apply this camera’s measured offset and shared RGB crop. Disable for the SDK reference. Reset the manual offset separately."));
        m_projectionControls->setToolTip(tr("Move by one grid pixel, or five with Shift. Δx and Δy use the unrotated 480×640 grid. The depth map and point cloud use this alignment."));
        for (const auto &direction : ProjectionDirections)
            m_projectionControls->findChild<QToolButton *>(QLatin1String(direction.name))->setAccessibleName(tr(direction.description));
        m_resetProjectionOffset->setText(tr("Reset offset"));
        syncProjectionOffset();
        m_monocularButton->setToolTip(tr("Show the same frame before ToF correction in the depth map and point cloud."));
        m_monocularButton->setText(m_monocularButton->isChecked()?tr("Restore corrected depth"):tr("Show monocular depth only"));
        m_tofPointsButton->setText(m_tofPointsButton->isChecked()?tr("Hide ToF points"):tr("Show ToF points"));
        m_tofPointsButton->setToolTip(tr("Point centers use the measured depth color. White outlines mark points used to correct this frame."));
        m_pairedRgbButton->setText(m_pairedRgbButton->isChecked()?tr("Return to depth"):tr("ToF / RGB alignment"));
        m_pairedRgbButton->setToolTip(tr("Show projected ToF points on the RGB image paired with this depth frame."));
        if(!m_recorder && !clipActive())m_recordButton->setText(tr("Record diagnostic (10 s)"));
        m_recordButton->setToolTip(tr("Record paired RGB, native ToF, monocular and corrected depth for 10 seconds (about 1 GB)."));
        m_openRecording->setText(tr("Open recording folder"));
    }
    m_saveCamera->setText(tr("Save camera image too"));
#ifndef DCTS_CUSTOMER_BUILD
    m_saveCamera->setToolTip(tr("For DEPTHOR, also save the paired ToF samples and projected points for offline replay."));
#endif
    m_rvModelCaption->setText(tr("Imaging scheme:"));
    m_rvStart->setText(tr("Start"));
    m_rvStop->setText(tr("Stop"));
    m_rvReconnect->setText(tr("Reconnect now"));
    for (auto *button : {m_rvStart, m_rvStop, m_rvReconnect})
        button->setToolTip(tr("Start, Stop and Reconnect apply to the shared camera + depth stream."));
    auto label=[this](const char* id,const QString& text){
        const int index = m_rvModel->findData(QLatin1String(id));
        if (index >= 0) m_rvModel->setItemText(index,text);
    };
    label(RvSessionController::HostAssistImagingScheme,tr("Host-assisted inference"));
    label(RvSessionController::GlobalRgbImagingScheme,tr("Host-assisted inference G"));
    label(RvSessionController::ReuseLatestTofImagingScheme,tr("Host-assisted inference B"));
    label(RvSessionController::BenefitScheme,tr("Dual ToF Benefit (preview)"));
#ifndef DCTS_CUSTOMER_BUILD
    for (const auto &p:Fusion640::Profiles)
        label(p.id,p.python()?QStringLiteral("DEPTHOR Large · PyTorch · 0.05–3 m")
            :p.nearTuned()?tr("%1 · TensorRT · Near (trial) · 0.05–3 m").arg(QLatin1String(p.engine->name))
            :p.edge?tr("%1 · TensorRT · Edge (trial) · 0.05–3 m").arg(QLatin1String(p.engine->name))
            :p.depthor()?QStringLiteral("%1 · TensorRT · 0.05–3 m").arg(QLatin1String(p.engine->name))
            :QStringLiteral("%1 %2 · 0.05–%3 m").arg(p.prior?QStringLiteral("UniDepth"):QStringLiteral("Fusion640"),
                QLatin1String(p.engine->name)).arg(p.limit));
#endif
    label(RvSessionController::Native48ExtendedIntegrationScheme,tr("Board inference"));
    label(RvSessionController::Native48HighAccuracy1200KScheme,tr("Board inference high accuracy"));
    for (const auto &preset : RvDtofCandidates::SensorDepthPresets)
        label(preset.id, (preset.highAccuracy ? tr("%1×%1 ToF high accuracy") : tr("%1×%1 ToF standard")).arg(preset.grid));
    m_depthTabs->setTabText(0,tr("Board depth"));m_depthTabs->setTabText(1,tr("Host assisted depth"));
    m_rvModel->setAccessibleName(tr("Imaging scheme:"));
    m_rvModel->setToolTip(tr("Select the imaging scheme for the shared depth and camera session."));
    if (m_session) m_session->retranslateState();
    m_sessionControlsKey.clear();syncSessionControls();
}

bool DepthMapWidget::eventFilter(QObject *watched,QEvent *event)
{
    if(watched==m_depthTabs&&m_switchOverlay&&(event->type()==QEvent::Resize||event->type()==QEvent::Show)){
        m_switchOverlay->setGeometry(m_depthTabs->rect());if(m_switchUiActive)m_switchOverlay->raise();
    }
    return QWidget::eventFilter(watched,event);
}

void DepthMapWidget::beginImagingSwitchUi(const QString &scheme,int estimatedMs)
{
    m_switchUiActive=true;m_switchUiFinishing=false;m_switchUiScheme=scheme;
    m_switchEstimatedMs=std::max(1,estimatedMs);m_switchUiClock.restart();m_switchFinishClock.invalidate();
    m_switchProgress->setRange(0,1000);m_switchProgress->setTextVisible(true);
    m_switchProgress->setAccessibleDescription(QString());
    m_switchProgress->setValue(0);
    m_snapshot={};m_assistSnapshot={};
    for(auto *view:{m_rvCanvas,m_assistCanvas}){
        view->setLoadingState(0);view->clear(tr("Switching imaging scheme..."));
    }
    m_switchOverlay->setGeometry(m_depthTabs->rect());m_switchOverlay->show();m_switchOverlay->raise();
    m_switchUiTimer->start();advanceImagingSwitchUi();m_sessionControlsKey.clear();syncSessionControls();
}

void DepthMapWidget::finishImagingSwitchUi()
{
    if(!m_switchUiActive)return;
    // Completion is signalled only by an admitted depth result. Coloring stays
    // asynchronous under the overlay; do not expose an empty or old viewport.
    m_switchUiFinishing=true;m_switchFinishFrom=m_switchProgress->value();m_switchFinishClock.invalidate();
    advanceImagingSwitchUi();
}

void DepthMapWidget::cancelImagingSwitchUi()
{
    if(!m_switchUiActive)return;
    m_switchUiActive=false;m_switchUiFinishing=false;m_switchUiTimer->stop();
    m_switchProgress->setValue(0);m_switchOverlay->hide();
    setProperty("imagingSwitchVisible",false);setProperty("imagingSwitchProgress",0);
    m_sessionControlsKey.clear();syncSessionControls();updateRvPresentation();
}

void DepthMapWidget::advanceImagingSwitchUi()
{
    if(!m_switchUiActive)return;
    if(!m_session||m_session->userStopped()){cancelImagingSwitchUi();return;}
    const auto *view=static_cast<RvDepthView*>(m_depthTabs->currentWidget());
    const bool rendered=view&&view->hasRenderableFrame();
    const int waiting=std::min(950,int(960.*(1.-std::exp(-2.*m_switchUiClock.elapsed()/m_switchEstimatedMs))));
    if(m_switchUiFinishing&&rendered&&!m_switchFinishClock.isValid()){
        m_switchFinishFrom=m_switchProgress->value();m_switchFinishClock.start();
    }
    int value=std::max(m_switchProgress->value(),waiting);
    if(m_switchUiFinishing&&m_switchFinishClock.isValid())
        value=m_switchFinishFrom+int((1000-m_switchFinishFrom)*std::min(1.,m_switchFinishClock.elapsed()/180.));
    m_switchProgress->setValue(value);m_switchProgress->setAccessibleName(tr("Imaging scheme switch progress"));
    m_switchProgress->setToolTip(tr("Estimated progress. Completion waits for a valid new depth image."));
    m_switchTitle->setText(m_switchUiFinishing?(m_switchFinishClock.isValid()?tr("Switch complete"):tr("Waiting for the new depth image...")):tr("Switching imaging scheme..."));
    m_switchDetail->setText(m_rvModel->itemText(m_rvModel->findData(m_switchUiScheme)));
    setProperty("imagingSwitchVisible",true);setProperty("imagingSwitchProgress",value);
    m_switchOverlay->raise();
    if(m_switchUiFinishing&&m_switchFinishClock.isValid()&&m_switchFinishClock.elapsed()>=260&&rendered){
        m_switchProgress->setValue(1000);setProperty("imagingSwitchProgress",1000);
        m_switchUiActive=false;m_switchUiFinishing=false;m_switchUiTimer->stop();m_switchOverlay->hide();
        setProperty("imagingSwitchVisible",false);m_sessionControlsKey.clear();syncSessionControls();updateRvPresentation();
    }
}

void DepthMapWidget::syncAutomaticConnectionUi()
{
    if (m_switchUiActive) return;
    using Stage = RvSessionController::AutomaticConnectionStage;
    const auto stage = m_session ? m_session->automaticConnectionStage() : Stage::Idle;
    if (stage == Stage::Idle) {
        if (m_switchOverlay->isHidden()) return;
        // Keep the overlay during asynchronous coloring of an admitted frame.
        const auto *view = static_cast<RvDepthView *>(m_depthTabs->currentWidget());
        if (m_session && !m_session->userStopped() && view->isVisible() && view->hasFrame()
            && !view->frameHeld() && !view->hasRenderableFrame()) {
            if (!m_switchUiTimer->isActive()) m_switchUiTimer->start();
            return;
        }
        m_switchUiTimer->stop();
        m_switchOverlay->hide();
        return;
    }

    QString detail;
    switch (stage) {
    case Stage::Idle: break;
    case Stage::CheckingDevice: detail = tr("Checking the USB connection and board files..."); break;
    case Stage::PreparingInference: detail = tr("RV1103 detected. Checking available inference devices..."); break;
    case Stage::StartingCapture: detail = tr("Starting camera and depth capture..."); break;
    case Stage::WaitingForDepth:
        detail = m_session->assistLoadingState()==1 ? tr("Loading the inference model...")
            : tr("Waiting for the first depth image...");
        break;
    }
    m_switchTitle->setText(stage == Stage::WaitingForDepth ? tr("RV1103 connected")
        : tr("Connecting to RV1103 automatically..."));
    m_switchDetail->setText(detail);
    m_switchProgress->setRange(0, 0);
    m_switchProgress->setTextVisible(false);
    m_switchProgress->setAccessibleName(tr("RV1103 connection progress"));
    m_switchProgress->setAccessibleDescription(detail);
    m_switchProgress->setToolTip(QString());
    if (m_switchOverlay->isHidden()) {
        m_switchOverlay->setGeometry(m_depthTabs->rect());
        m_switchOverlay->show();
        m_switchOverlay->raise();
    }
}

void DepthMapWidget::setSessionController(RvSessionController *controller)
{
    m_sessionControlsKey.clear();
    if (m_session == controller) return;
    cancelImagingSwitchUi();
    if(m_session){
        disconnect(m_session,nullptr,this,nullptr);
    }
    // A recovery window belongs to one source. Rebinding never carries the
    // previous source's displayed pixels into the new session.
    m_rvCanvas->clear();m_assistCanvas->clear();
#ifndef DCTS_CUSTOMER_BUILD
    if (m_clip) m_clip->stop("camera_changed");
#endif
    m_session = controller;
    clearRvDepth(tr("RV session changed"));
    clearAssistDepth(tr("RV session changed"));
    syncProjectionOffset();
    if (m_session) {
        connect(m_session, &RvSessionController::configurationChanged,
                this, [this] { m_sessionControlsKey.clear(); syncSessionControls(); });
        connect(m_session, &RvSessionController::stateChanged,
                this, &DepthMapWidget::syncSessionControls);
        connect(m_session, &RvSessionController::depthSnapshotReady,
                this, &DepthMapWidget::acceptRvSnapshot);
        connect(m_session, &RvSessionController::depthStreamCleared,
                this, &DepthMapWidget::clearRvDepth);
        connect(m_session,&RvSessionController::dtofCandidateSelectionChanged,this,&DepthMapWidget::syncSessionControls);
        connect(m_session,&RvSessionController::assistStateChanged,this,&DepthMapWidget::syncSessionControls);
        connect(m_session, &RvSessionController::tofProjectionOffsetChanged, this, [this] {
#ifndef DCTS_CUSTOMER_BUILD
            if (m_clip) m_clip->stop("alignment_changed");
#endif
            m_assistSnapshot = {};
            if (m_session->monocularDisplay() || m_session->userStopped() || m_session->fusion640Selected())
                m_assistCanvas->clear(tr("Waiting for the next aligned frame..."));
            syncProjectionOffset();
            updateRvPresentation();
        });
        if (m_monocularButton) connect(m_session,&RvSessionController::monocularDisplayChanged,this,[this](bool enabled){
            const QSignalBlocker block(m_monocularButton);
            m_monocularButton->setChecked(enabled);
            m_monocularButton->setText(enabled?tr("Restore corrected depth"):tr("Show monocular depth only"));
            if(!m_assistCanvas->setMonocularVisible(enabled))m_assistSnapshot={};
            updateRvPresentation();
        });
        connect(m_session,&RvSessionController::imagingSwitchStarted,this,&DepthMapWidget::beginImagingSwitchUi);
        connect(m_session,&RvSessionController::imagingSwitchFinished,this,[this]{finishImagingSwitchUi();});
        connect(m_session,&RvSessionController::imagingSwitchAborted,this,[this]{cancelImagingSwitchUi();});
        connect(m_session,&RvSessionController::assistDepthSnapshotReady,this,&DepthMapWidget::acceptAssistSnapshot);
        connect(m_session,&RvSessionController::assistDepthStreamCleared,this,&DepthMapWidget::clearAssistDepth);
#ifndef DCTS_CUSTOMER_BUILD
        connect(m_session,&RvSessionController::depthorDiagnosticEvent,this,[this](const QJsonObject &e){
            if (m_clip && m_session && m_clipEpoch==m_session->presentationEpoch()) m_clip->event(e);
        });
#endif
        connect(m_session,&RvSessionController::recoveryDisplayExpired,this,[this] {
            if(m_rvCanvas->frameHeld())clearRvDepth(tr("No fresh dToF data"));
            if(m_assistCanvas->frameHeld())clearAssistDepth(tr("No fresh dToF data"));
        });
        connect(m_session, &QObject::destroyed, this, [this] {
            m_session = nullptr;
            cancelImagingSwitchUi();
            clearRvDepth(tr("RV session unavailable"));
            clearAssistDepth(tr("RV session unavailable"));
            syncSessionControls();
        });
    }
    m_assistCanvas->setMonocularVisible(m_session&&m_session->monocularDisplay());
    syncSessionControls();
}

RvSessionController *DepthMapWidget::sessionController() const
{
    return m_session.data();
}

void DepthMapWidget::syncSessionControls()
{
    m_nativeTofAngle->setVisible(m_session && !m_session->hostHdAssist()
        && RvDtofCandidates::isNativeDepth(m_session->dtofCandidateMode()));
    const bool available = !m_session.isNull();
    const bool connecting = available && m_session->automaticConnecting();
    const bool busy = available && (m_session->busy() || connecting);
    const bool stopped = !available || m_session->userStopped();
    m_rvStart->setEnabled(available && !busy && stopped);
    m_rvStop->setEnabled(available && (!stopped || connecting));
    m_rvReconnect->setEnabled(available && !busy);
    if(m_switchUiActive&&(!m_session||m_session->userStopped()))cancelImagingSwitchUi();
    const bool assisting=m_session&&m_session->hostHdAssist()&&m_session->assistDepthEnabled();
    if (m_benefitStatus) {
        const bool preview = m_session && m_session->benefitSelected();
        const bool status=preview || (assisting && m_session->fusion640Selected());
        m_benefitStatus->setVisible(status);
        if (status) m_benefitStatus->setText(m_session->assistDepthInfoText());
        if (preview && m_pairedRgbButton->isChecked()) m_pairedRgbButton->setChecked(false);
        if (preview && m_tofPointsButton->isChecked()) m_tofPointsButton->setChecked(false);
    }
    const bool monocular=m_session&&m_session->monocularDisplay();
    if (m_monocularButton) {
        m_monocularButton->setVisible(assisting && !m_session->fusion640Selected());
        if(monocular!=m_monocularButton->isChecked()){
            const QSignalBlocker block(m_monocularButton);
            m_monocularButton->setChecked(monocular);
            m_monocularButton->setText(monocular?tr("Restore corrected depth"):tr("Show monocular depth only"));
        }
    }
    const QStringList key{QString::number(available), QString::number(assisting),
        QString::number(m_session?m_session->dtofCandidateMode():-1), QString::number(busy), QString::number(stopped),
        QString::number(m_switchUiActive), QString::number(connecting),
        QString::number(m_session&&m_session->controlledSource()),
        QString::number(m_session?m_session->assistLoadingState():0),
        m_session?m_session->assistHostModel():QString(),
        m_session?m_session->currentImagingScheme():QString()};
    // Frame statistics change much more often than configuration. Keep status
    // current without rebuilding combo-box permissions/tooltips on every frame.
    if(key!=m_sessionControlsKey){
    syncProjectionOffset();
    m_sessionControlsKey=key;
    const QSignalBlocker modelBlocker(m_rvModel);
    const bool offerAssist=m_session&&m_session->controlledSource();
    const auto nativeGrid = m_session ? RvDtofCandidates::nativeDepthGrid(m_session->dtofCandidateMode()) : QSize();
    m_rvCanvas->setNativeGridSize(nativeGrid.isValid() ? nativeGrid : QSize(48, 32));
    m_depthTabs->setCurrentIndex(assisting?1:0);
    setProperty("dtofComputeLocation",assisting?"host":"native_sensor");
    const int loading=assisting&&!m_switchUiActive&&!connecting?m_session->assistLoadingState():0;
    m_assistCanvas->setLoadingState(loading==2&&m_assistCanvas->hasFrame()?0:loading);
    const bool configurable = m_session && !busy&&!m_switchUiActive
        && m_session->controlledSource();
    m_rvModel->setCurrentIndex(m_session?m_rvModel->findData(m_session->currentImagingScheme()):-1);
    if(auto* items=qobject_cast<QStandardItemModel*>(m_rvModel->model())){
        for(int i=0;i<m_rvModel->count();++i){
            const auto id=m_rvModel->itemData(i).toString();
            if(const auto *preset=RvDtofCandidates::sensorDepthPreset(id)){
                items->item(i)->setEnabled(true);
                items->item(i)->setToolTip(tr("Native %1×%1 ToF radial depth and RGB video.").arg(preset->grid));
            }
            else if(id.startsWith("board_native_")){
                items->item(i)->setEnabled(true);
                QString tooltip=tr("Native 48×32 ToF radial depth; no neural inference.");
                if(id==QLatin1String(RvSessionController::Native48ExtendedIntegrationScheme))
                    tooltip=tr("Ordinary 48×32 ToF with 1200K main integration.");
                else if(id==QLatin1String(RvSessionController::Native48HighAccuracy1200KScheme))
                    tooltip=tr("High-accuracy 48×32 ToF with 1200K main integration.");
                items->item(i)->setToolTip(tooltip);
            }
            else{
                const auto error=m_session?m_session->hostInferencePreflightError(id):QString();
                items->item(i)->setEnabled(offerAssist&&error.isEmpty());
                QString description = tr("Depth Pro 2-S uses 480×640 RGB and the latest eligible ToF measurement.");
                if (const auto *p=Fusion640::find(id)) {
                    if (p->nearTuned()) {
                        description=tr("Fine-tuned for close objects. Uses 16×16 ToF, edge correction and near-surface protection. Depth in gaps remains an estimate.");
                        if (p->engine->kernelMinMass>0.)
                            description+=QStringLiteral(" ")+tr("Small can overestimate depth in narrow gaps or leave them empty. Prefer Large for distant backgrounds.");
                    } else if (p->edge)
                        description=tr("Experimental. Same DEPTHOR pass with relative depth and robust ToF corrections. Small gaps may remain unreliable.");
                    else if (p->depthor())
                        description=tr("DEPTHOR · %1 FP32 · RGB + 16×16 ToF → 480×640 camera Z. Depth between samples is predicted.")
                            .arg(p->python()?QStringLiteral("PyTorch"):QStringLiteral("TensorRT"));
                    else if (p->prior)
                        description=tr("RTX 3080 Ti · %1 + 16×16 ToF → 480×640 camera Z. May predict beyond local ToF support.")
                            .arg(p->large ? QStringLiteral("UniDepthV2 + Fusion640 Large") : QStringLiteral("UniDepthV2"));
                    else description=tr("RTX 3080 Ti · FP32 · %1×%2 ToF + RGB → 480×640 camera Z. Missing depth remains invalid.")
                        .arg(p->columns()).arg(p->rows());
                }
                else if (id == QLatin1String(RvSessionController::GlobalRgbImagingScheme))
                    description = tr("UniDepth V2 uses each eligible ToF measurement once.");
                else if (id == QLatin1String(RvSessionController::ReuseLatestTofImagingScheme))
                    description = tr("UniDepth V2 reuses the latest eligible ToF measurement.");
                else if (id == QLatin1String(RvSessionController::BenefitScheme))
                    description = tr("UniDepth V2 with two ToF returns and SNR. Uses the local GPU and fixed camera calibration.");
                items->item(i)->setToolTip(error.isEmpty() ? description : error);
            }
        }
    }
    m_rvModel->setEnabled(configurable);
    }
    syncAutomaticConnectionUi();
    updateRvPresentation();
}
void DepthMapWidget::syncDisplayColors()
{
    for(auto *view:{m_rvCanvas,m_assistCanvas}){
        view->setDisplayRange(m_imageSettings->colorMinimum(),m_imageSettings->colorMaximum());
        view->setBlackOutsideRange(m_imageSettings->blackOutsideRange());
    }
    if(auto *field=findChild<QDoubleSpinBox*>("rvColorMinimum"))field->setValue(m_imageSettings->colorMinimum());
    if(auto *field=findChild<QDoubleSpinBox*>("rvColorMaximum"))field->setValue(m_imageSettings->colorMaximum());
    if(m_blackOutsideRange){const QSignalBlocker block(m_blackOutsideRange);m_blackOutsideRange->setChecked(m_imageSettings->blackOutsideRange());}
    if(m_colorMinimumLabel)m_colorMinimumLabel->setText(tr("Minimum (m)"));
    if(m_colorMaximumLabel)m_colorMaximumLabel->setText(tr("Maximum (m)"));
    // Expired pixels cannot be recolored after their metric samples are revoked.
}
void DepthMapWidget::acceptRvDepth(const QByteArray& depth,const QJsonObject& m)
{
    if(!m_rvCanvas->setDepth(depth,m)){clearRvDepth(tr("Invalid depth packet"));return;}
    m_snapshot={depth,{},{},m,QDateTime::currentDateTimeUtc()};
    updateRvPresentation();
}
void DepthMapWidget::clearRvDepth(const QString& reason)
{
    m_snapshot={};
    const bool holding=m_session&&m_session->retainingRecoveryDisplay();
    if(holding)m_rvCanvas->holdFrame();else m_rvCanvas->clear(UiStyle::depthErrorText(reason));
    updateRvPresentation();
}

void DepthMapWidget::acceptAssistSnapshot(const QByteArray &depth,const QJsonObject &metadata,const QImage &camera,
                                         const RvTofFrame &tof,const QByteArray &diagnostic,const QImage &inferenceInput)
{
    if(!m_session||!m_session->assistDepthEnabled())return;
    if(!m_assistCanvas->setDepth(depth,metadata,diagnostic,camera,tof)){clearAssistDepth(tr("Invalid host assisted depth result"));return;}
    m_assistSnapshot={depth,{},camera,metadata,QDateTime::currentDateTimeUtc()};
#ifndef DCTS_CUSTOMER_BUILD
    if (metadata["depth_source"]=="depthor") m_assistSnapshot.depthorInput=tof;
#endif
    if(m_recorder)m_recorder->append(depth,metadata,inferenceInput,tof,diagnostic);
#ifndef DCTS_CUSTOMER_BUILD
    if (m_clip) m_clip->append(depth,metadata,inferenceInput,tof);
#endif
    updateRvPresentation();
}
void DepthMapWidget::clearAssistDepth(const QString &reason)
{
    if(m_recorder)m_recorder->stop();
#ifndef DCTS_CUSTOMER_BUILD
    // A transient expiry is precisely the interval the clip should diagnose.
    // A stop, device switch or epoch change must never splice two sessions.
    if (m_clip) {
        m_clip->event({{"type","depth_cleared"},{"reason",reason.left(256)}});
        if (!m_session || m_session->userStopped() || m_session->presentationEpoch()!=m_clipEpoch
            || m_session->assistHostModel()!=m_clipModel) m_clip->stop("session_ended");
    }
#endif
    m_assistSnapshot={};
    if(m_session&&m_session->retainingRecoveryDisplay())m_assistCanvas->holdFrame();else m_assistCanvas->clear(UiStyle::depthErrorText(reason));
    updateRvPresentation();
}

bool DepthMapWidget::clipActive() const
{
#ifndef DCTS_CUSTOMER_BUILD
    return bool(m_clip);
#else
    return false;
#endif
}

bool DepthMapWidget::depthorSelected() const
{
    const auto *p=m_session?Fusion640::find(m_session->assistHostModel()):nullptr;
    return p && p->depthor();
}

void DepthMapWidget::updateRvPresentation()
{
    if (!m_saveButton) return;
    if (m_recordButton) {
        const bool assisting=m_session&&m_session->hostHdAssist()&&m_session->assistDepthEnabled();
        const bool diagnosticsReady=assisting&&!m_session->benefitSelected()&&m_depthTabs->currentIndex()==1&&!m_switchUiActive;
        const bool hasFreshRgb=diagnosticsReady&&!m_assistSnapshot.metresFloat32LE.isEmpty()&&m_assistCanvas->hasPairedRgb();
        const bool viewingRgb=m_pairedRgbButton->isChecked();
        m_diagnosticsRow->setVisible(assisting);
        const bool fusion=assisting && m_session->fusion640Selected();
        m_projectionControls->setEnabled(diagnosticsReady && !m_session->retainingRecoveryDisplay());
        const bool depthor=fusion && depthorSelected();
        const bool recording=clipActive();
        const bool recordable=!fusion || depthor;
        m_recordButton->setVisible(recordable || recording);
        m_openRecording->setVisible(recordable || !m_recordingFolder.isEmpty());
        if (!recording && !m_recorder) {
            m_recordButton->setText(depthor?tr("Record RGB + depth (10 s)"):tr("Record diagnostic (10 s)"));
            m_recordButton->setToolTip(depthor
                ?tr("Save an MP4 preview, calibrated RGB, native ToF, XYZ, depth and timestamps. Allow 1 GiB. Click again to stop.")
                :tr("Record paired RGB, native ToF, monocular and corrected depth for 10 seconds (about 1 GB)."));
        }
        m_recordStatus->setVisible(assisting&&!m_recordStatus->text().isEmpty());
        m_pairedRgbButton->setEnabled(hasFreshRgb||(assisting&&viewingRgb));
        m_tofPointsButton->setEnabled(hasFreshRgb&&!viewingRgb);
        m_recordButton->setEnabled(recording || (recordable && hasFreshRgb && !m_recorder
            && !m_session->retainingRecoveryDisplay() && (!depthor || !m_assistSnapshot.cameraImage.isNull())));
        m_monocularButton->setEnabled(!fusion&&m_depthTabs->currentIndex()==1&&!m_switchUiActive&&!viewingRgb
            &&(m_monocularButton->isChecked()||!m_assistSnapshot.metresFloat32LE.isEmpty()));
    }
    m_saveCamera->setEnabled(!m_session||m_session->hostHdAssist()
        ||!RvDtofCandidates::isNativeDepth(m_session->dtofCandidateMode()));
    const auto &snapshot = m_depthTabs->currentIndex()==1 ? m_assistSnapshot : m_snapshot;
    m_saveButton->setEnabled(!m_switchUiActive
        && !(m_session && m_session->retainingRecoveryDisplay()) && !snapshot.metresFloat32LE.isEmpty());
}

void DepthMapWidget::chooseDiagnosticRecordingFolder()
{
#ifndef DCTS_CUSTOMER_BUILD
    if (m_clip) {m_clip->stop();updateDiagnosticRecording();return;}
#endif
    QSettings settings;
    const auto target=QFileDialog::getExistingDirectory(this,tr("Select diagnostic recording folder"),
        settings.value("depthMap/diagnosticDirectory",QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)).toString());
    if(target.isEmpty())
        return;
    QString error;
    if(startDiagnosticRecording(target,&error).isEmpty()){
        m_recordStatus->setText(tr("Recording failed: %1").arg(error));
        updateRvPresentation();
        return;
    }
    settings.setValue("depthMap/diagnosticDirectory",target);
}

QString DepthMapWidget::startDiagnosticRecording(const QString &folder,QString *error)
{
    if(!m_recordButton||folder.isEmpty()||m_recorder||clipActive()||!m_recordButton->isEnabled()){
        if(error)*error=tr("Wait for a fresh host-assisted depth frame.");
        return {};
    }
#ifndef DCTS_CUSTOMER_BUILD
    if (depthorSelected()) {
        auto clip=std::make_unique<DepthorClip>();
        if (m_assistSnapshot.metadata["assist_host_model"]!=m_session->assistHostModel()
            || !clip->start(folder,m_assistSnapshot.metadata,error)) return {};
        m_recordingFolder=clip->status()["folder"].toString();
        m_clipEpoch=m_session->presentationEpoch();
        m_clipModel=m_session->assistHostModel();
        m_clip=std::move(clip);
    } else
#endif
    {
        auto recorder=std::make_unique<RvDepthDiagnostic::SequenceRecorder>();
        if(!recorder->start(folder,error)) return {};
        m_recordingFolder=recorder->status()["folder"].toString();
        m_recorder=std::move(recorder);
    }
    m_openRecording->setEnabled(false);
    m_recordTimer->start();
    updateDiagnosticRecording();
    return m_recordingFolder;
}

void DepthMapWidget::updateDiagnosticRecording()
{
    QJsonObject status;
#ifndef DCTS_CUSTOMER_BUILD
    if (m_clip) status=m_clip->status();
#endif
    if (m_recorder) status=m_recorder->status();
    if (status.isEmpty()) return;
    const int frames=status["frames"].toInt(),dropped=status["dropped_frames"].toInt();
    const double remaining=std::max(0.,RvDepthDiagnostic::SequenceRecorder::DurationMs-status["elapsed_ms"].toDouble());
    if(status["complete"]==true){
        m_recordTimer->stop();
        const auto error=status["error"].toString();
        m_recordStatus->setText(error.isEmpty()
            ?tr("Saved %1 frames (%2 dropped) to %3").arg(frames).arg(dropped).arg(QDir::toNativeSeparators(m_recordingFolder))
            :tr("Recording failed: %1").arg(error));
        m_openRecording->setEnabled(true);
        m_recorder.reset();
#ifndef DCTS_CUSTOMER_BUILD
        m_clip.reset();
#endif
        m_recordButton->setText(tr("Record diagnostic (10 s)"));
    }else{
        const bool finishing=clipActive() && !status["stop_reason"].toString().isEmpty();
        m_recordButton->setText(finishing ? tr("Saving clip…") :
            (clipActive()?tr("Stop recording · %1 s"):tr("Recording %1 s")).arg(remaining/1000.,0,'f',1));
        m_recordStatus->setText(tr("Recording: %1 frames, %2 dropped").arg(frames).arg(dropped));
        if(remaining<=0 && m_recorder)m_recorder->stop();
    }
    updateRvPresentation();
}

void DepthMapWidget::acceptRvSnapshot(const QByteArray &depth,const QJsonObject &metadata,const QImage &camera)
{
    acceptRvDepth(depth,metadata);
    if(m_rvCanvas->hasFrame())m_snapshot.cameraImage=camera;
}

DepthSnapshot DepthMapWidget::snapshot() const
{
    auto result=m_depthTabs->currentIndex()==1?m_assistSnapshot:m_snapshot;
    if(result.metresFloat32LE.isEmpty())return {};
    result.depthImage=m_depthTabs->currentIndex()==1?m_assistCanvas->snapshotImage():m_rvCanvas->snapshotImage();
    result.metadata["display_minimum_m"]=m_rvCanvas->displayMinimum();
    result.metadata["display_maximum_m"]=m_rvCanvas->displayMaximum();
    result.metadata["display_out_of_range_black"]=m_rvCanvas->blackOutsideRange();
    if(m_depthTabs->currentIndex()==0){
        result.metadata["native_tof_display_rotation_degrees"]=m_nativeTofRotation;
        result.metadata["native_tof_display_mirror_horizontal"]=true;
        result.metadata["display_rotation_degrees"]=(displayRotationDegrees()+m_nativeTofRotation)%360;
    }
    return result;
}

void DepthMapWidget::saveCurrentFrame()
{
    const auto frozen=snapshot(); // Freeze before the dialog can process another packet.
    const bool withCamera=m_saveCamera->isEnabled()&&m_saveCamera->isChecked();
    if(frozen.depthImage.isNull() || (withCamera && frozen.cameraImage.isNull())){
        QMessageBox::warning(this,tr("Save depth map"),tr("No current depth or paired camera image. Start a camera + depth mode and wait for a frame."));return;
    }
    QSettings settings;
    const auto directory=QFileDialog::getExistingDirectory(this,tr("Select capture folder"),settings.value("depthMap/saveDirectory",QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString());
    if(directory.isEmpty())return;
    QString result;
    if(!frozen.save(directory,withCamera,&result)){QMessageBox::warning(this,tr("Save depth map"),tr("Save failed: %1").arg(result));return;}
    settings.setValue("depthMap/saveDirectory",directory);
    QMessageBox::information(this,tr("Save depth map"),tr("Saved to %1").arg(QDir::toNativeSeparators(result)));
}

DepthMapWidget::~DepthMapWidget(){
    if(m_session){
        disconnect(m_session,nullptr,this,nullptr);
    }
}
