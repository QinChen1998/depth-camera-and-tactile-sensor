#pragma once

#include "TactileGloveModel.h"
#include <QElapsedTimer>
#include <QList>
#include <QTimer>
#include <QWidget>

class GloveCurveCanvas;
class QButtonGroup;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QScrollArea;
class QSlider;
class QSpinBox;
class QSplitter;
class QTableWidget;
class QToolButton;
class TactileForceScale;
class TactileGloveCanvas;

class TactileGloveWidget final : public QWidget {
    Q_OBJECT
public:
    explicit TactileGloveWidget(QWidget *parent = nullptr);
    void setRenderingActive(bool active);

protected:
    void changeEvent(QEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    QWidget *createConnectionPanel();
    QWidget *createDisplayPanel();
    QWidget *createReadings();
    void retranslate();
    void updateHandButtons();
    void rebuildArrays();
    void updatePanelLayout();
    void applySettings();
    void restoreSettings();
    void restoreShearResultant();
    void saveSettings() const;
    void selectPoint(int point);
    void updatePointRows();
    void refreshFrame();
    void updatePlots(bool appendFrame = false);
    void updateStatus();
    void publish();
    double noiseThreshold() const;
    tactile::Force plotForce(const tactileGlove::Readings &readings, int point, double noise) const;

    TactileGloveCanvas *m_canvas;
    QButtonGroup *m_handButtons;
    QToolButton *m_foldHands, *m_minimizeConnection, *m_minimizeDisplay;
    QWidget *m_body = nullptr, *m_right, *m_handRail, *m_readings;
    TactileForceScale *m_scale;
    QSplitter *m_splitter;
    QScrollArea *m_scroll;
    std::array<QList<int>, 2> m_splitSizes{QList<int>{440, 440}, QList<int>{440, 440}};

    QPushButton *m_connectionButton, *m_displayButton, *m_connect, *m_tare, *m_reset, *m_front;
    QComboBox *m_device, *m_preset, *m_mode, *m_density;
    QSpinBox *m_jumpLimit, *m_noiseThreshold;
    QDoubleSpinBox *m_gain, *m_arrowWidth, *m_resultantSize;
    QPushButton *m_reverseZ, *m_noise, *m_points, *m_resultant, *m_components, *m_showStatus, *m_hideReadings;
    QPushButton *m_fullFingerCoverage, *m_modelColorAtRest, *m_shearResultant;
    QSlider *m_opacity;
    QLabel *m_opacityLabel, *m_opacityValue, *m_status;

    QComboBox *m_arrayChoice;
    GloveCurveCanvas *m_curve;
    QLabel *m_chartLabel, *m_tableLabel;
    std::array<QLabel *, 3> m_values;
    QPushButton *m_chartResultant;
    QTableWidget *m_table;

    tactileGlove::Simulation m_simulation;
    tactileGlove::DisplayHands m_hands = tactileGlove::DisplayHands::Both;
    std::array<int, tactileGlove::ArrayCount> m_selectedPoints{};
    int m_selectedArray = 0;
    QElapsedTimer m_clock;
    QTimer m_frameTimer;
    int m_settingsSidebarWidth = 0;
    bool m_ready = false;
};
