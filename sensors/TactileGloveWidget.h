#pragma once

#include "TactileGloveModel.h"
#include "TactileGloveRecording.h"
#include <QFutureWatcher>
#include <QUdpSocket>
#include <QElapsedTimer>
#include <QList>
#include <QPointer>
#include <QTimer>
#include <QWidget>

namespace tactileGlove { class GloveReader; }
class GloveCurveCanvas;
class GloveOverview;
class QVBoxLayout;
class QProgressDialog;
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
    explicit TactileGloveWidget(QWidget *parent = nullptr, bool offlineOnly = false);
    ~TactileGloveWidget() override;
    void enableLiveCapture();
    void closeLivePanel();
    void setRenderingActive(bool active);
    bool loadInstallationMap(const QString &path);
    void playRecording(const QString &path);
    bool startRecording(const QString &directory);
    bool startDiagnostics(const QString &file);
    void finishCapture(const QString &reason = {});

protected:
    void changeEvent(QEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    enum class Source { Sdk, Simulation };
    Source source() const;
    bool boundArray() const;
    tactileGlove::ArrayReadings mappedCurrentReadings(int region) const;
    void publishHardwareScene();
    void publishSimulationScene();
    qint64 streamNow() const;
    void stopInput();
    void changeSource(bool listen);
    void activateInput();
    friend struct GloveDiagnosticTestAccess;
    void startCapture();
    void attachCaptureReader(tactileGlove::GloveReader *reader);
    void createDiagnosticControls(QVBoxLayout *layout);
    void translateDiagnostics();
    void chooseDiagnostics();
    void startDiagnosticProbe(const std::shared_ptr<tactileGlove::GloveDiagnostic> &trace);
    void readerFinishedDiagnostics(tactileGlove::GloveReader *reader);
    void finishDiagnostics();
    void saveDiagnostics(std::shared_ptr<tactileGlove::GloveDiagnostic> trace);
    void stopDiagnostics();
    void drainUsb();
    bool listening() const;
    void createRecordingControls(QVBoxLayout *layout);
    void updateRecordingControls();
    void updateReplayPosition();
    void seekReplay(int index, bool rebuild = false);
    void rebindReplay();
    void resumeReplay();
    void stopPlayback();
    void appendCapture(const QByteArray &packet);
    void exportCsv(const QString &target);
    QWidget *createOverview();
    void updateOverview();
    void inspectPoint(int array, int point);
    void drainUdp();
    void advanceReplay();
    void inputControls();
    void updateHardwarePlots(bool appendFrame);
    QString inputStatus() const;
    void displayInputError(const QString &text);
    QWidget *createConnectionPanel(bool offlineOnly);
    QWidget *createDisplayPanel();
    QWidget *createReadings();
    void retranslate();
    void updateHandButtons();
    void rebuildArrays();
    void selectSourceHand();
    void updatePanelLayout();
    void applySettings();
    void restoreSettings();
    void restoreFilterSettings();
    void restoreShearResultant();
    bool stableShearEnabled() const;
    void saveSettings() const;
    void selectPoint(int point);
    void updatePointRows();
    void refreshFrame();
    void updatePlots(bool appendFrame = false);
    void updateStatus();
    void publish();
    double noiseThreshold() const;
    tactile::Force plotForce(const tactileGlove::ArrayReadings &raw, int point, double noise) const;

    TactileGloveCanvas *m_canvas;
    QButtonGroup *m_handButtons;
    QToolButton *m_foldHands, *m_minimizeConnection, *m_minimizeDisplay;
    QWidget *m_body = nullptr, *m_right, *m_handRail, *m_readings;
    TactileForceScale *m_scale;
    QSplitter *m_splitter;
    QScrollArea *m_scroll;
    std::array<QList<int>, 2> m_splitSizes{QList<int>{440, 440}, QList<int>{440, 440}};

    QPushButton *m_connectionButton, *m_displayButton, *m_connect, *m_disconnect, *m_tare, *m_tareHand, *m_reset, *m_front;
    GloveOverview *m_overview;
    QComboBox *m_binding, *m_transport;
    QWidget *m_connectionActions;
    QLabel *m_connectionMessage;
    QSpinBox *m_port, *m_alignmentWindow;
    QComboBox *m_wiring;
    QSpinBox *m_usbRate;
    QComboBox *m_device, *m_preset, *m_mode, *m_density;
    QComboBox *m_shearDirection;
    QSpinBox *m_jumpLimit, *m_noiseThreshold, *m_shearThreshold;
    QDoubleSpinBox *m_gain, *m_arrowWidth, *m_resultantSize, *m_heatmapSensitivity;
    QPushButton *m_reverseZ, *m_noise, *m_points, *m_resultant, *m_components, *m_showStatus, *m_hideReadings;
    QPushButton *m_strictUsb;
    QPushButton *m_fullFingerCoverage, *m_modelColorAtRest, *m_shearResultant;
    QSlider *m_opacity;
    QLabel *m_opacityLabel, *m_opacityValue, *m_status;

    QComboBox *m_arrayChoice;
    GloveCurveCanvas *m_curve;
    QLabel *m_chartLabel, *m_tableLabel;
    std::array<QLabel *, 3> m_values;
    QPushButton *m_chartResultant;
    QComboBox *m_chartWindow;
    QTableWidget *m_table;

    tactileGlove::Simulation m_simulation;
    tactileGlove::DisplayHands m_hands = tactileGlove::DisplayHands::Both;
    std::array<int, tactileGlove::ArrayCount> m_selectedPoints{};
    int m_selectedArray = 0;
    QElapsedTimer m_clock;
    QTimer m_frameTimer, m_replayTimer;
    QUdpSocket m_socket;
    tactileGlove::GloveReader *m_reader = nullptr;
    QTimer m_captureRetry;
    QPushButton *m_diagnose, *m_diagnosticFolder;
    QLabel *m_diagnosticMessage;
    QTimer m_diagnosticTimer;
    QFutureWatcher<QPair<bool, QString>> m_diagnosticExport;
    tactileGlove::GloveReader *m_tracedReader = nullptr, *m_probe = nullptr;
    QString m_diagnosticFile;
    qint64 m_diagnosticStart = 0;
    bool m_finishingDiagnostic = false, m_diagnosticSaved = false;
    QString m_captureStatus;
    bool m_manageCapture = false, m_autoListen = false, m_stoppingCapture = false;
    bool m_usbRequested = false, m_offlineOnly = false;
    tactileGlove::GloveRecordingWriter m_writer;
    tactileGlove::GloveRecordingReader m_replay;
    QPushButton *m_captureRecord, *m_openRecording, *m_captureExport, *m_playPause, *m_exitReplay;
    QWidget *m_playbackActions;
    QSlider *m_timeline;
    QComboBox *m_replaySpeed;
    QLabel *m_connectionTitle, *m_displayTitle;
    QToolButton *m_previousFrame, *m_nextFrame;
    QLabel *m_timeLabel, *m_recordStatus;
    QString m_recordingPath, m_recordStatusText;
    bool m_recordingRightHand = false, m_replayPaused = false;
    QFutureWatcher<QString> m_export;
    QPointer<QProgressDialog> m_exportProgress;
    CxgFrame m_pendingReplayFrame{};
    bool m_replayPending = false;
    int m_replayIndex = -1;
    quint64 m_replayPositionUs = 0;
    static constexpr int MeasuredRefreshMs = 16;
    qint64 m_lastTableMs = -1, m_lastStatusMs = -1, m_lastTimelineMs = -1;
    bool m_hadLiveScene = false;
    tactileGlove::GloveStream m_stream;
    tactileGlove::InstallationMap m_mapping;
    // Wall and recording time at the last resume or rate change.
    qint64 m_replayStart = 0, m_replayAnchorUs = 0;
    int m_replayRateQuarters = 4;
    quint16 m_peerPort = 0;
    QString m_inputError;
    bool m_replayFinished = false;

    int m_settingsSidebarWidth = 0;
    bool m_ready = false, m_manualHandView = false;
};
