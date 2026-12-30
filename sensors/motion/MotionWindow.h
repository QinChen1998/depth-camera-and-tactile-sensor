#pragma once
#include "MotionPlayer.h"
#include "../shared/ContactTimeline.h"
#include <QPointer>
#include <QWidget>

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;
class QSlider;
class RvSessionController;

namespace Motion {
class Instrument;
class Review;
class SlamPanel;
class SpatialView;
class CapturePreview;
class DepthCoverage;

// A null controller constructs an isolated offline window. This code path
// never creates a device manager or a second camera connection.
class Window final : public QWidget {
    Q_OBJECT
public:
    explicit Window(RvSessionController *controller=nullptr,QWidget *parent=nullptr,
                    Workbench::ContactFactory contacts=nullptr);
    Session *session() const { return m_session; }
    Player *player() const { return m_player; }
    void showPage(int page);
    void detachCamera();
    bool play(const QString &source);
    bool processing() const;
#ifndef DCTS_CUSTOMER_BUILD
    bool openSlam(const QString &manifest);
    void setCameraAction(QAction *action);
#endif
signals:
    void playbackRequested(const QString &path,int page);
protected:
    void changeEvent(QEvent *) override;
    void closeEvent(QCloseEvent *) override;
    void showEvent(QShowEvent *) override;
private:
    QWidget *createLevelPanel();
    void refreshLevel();
    void retranslate();
    void refresh();
    void toggleRecording();
    void calibrate();
    QWidget *createCapturePage();
    void refreshCapturePage();
    void translateCapturePage();
    void chooseDestination();
    bool cameraReady() const;
    void tryStartRecording();
    void recordingEnded(const QString &path,const QString &error);
    void openRecording();
    QString sensorState() const;
    RvSessionController *m_controller;
    Workbench::ContactFactory m_contacts;
    Session *m_session;
    Player *m_player=nullptr;
    Instrument *m_instrument;
    SpatialView *m_spatial;
    Review *m_review=nullptr;
    SlamPanel *m_slam=nullptr;
    QTabWidget *m_tabs=nullptr;
    QWidget *m_seekBar;
    QSlider *m_timeline;
    QPushButton *m_back, *m_next;
    QLabel *m_source,*m_state,*m_stats,*m_axes,*m_hint,*m_result=nullptr;
    QLabel *m_recordHint=nullptr,*m_storage=nullptr,*m_counts=nullptr,*m_destination=nullptr;
    QLabel *m_rgbStatus=nullptr,*m_tofStatus=nullptr,*m_imuStatus=nullptr;
    CapturePreview *m_preview=nullptr;
    DepthCoverage *m_coverage=nullptr;
    QLabel *m_coverageCount=nullptr;
    QPushButton *m_browse=nullptr,*m_replay=nullptr,*m_analyse=nullptr,*m_trajectory=nullptr;
    QString m_target,m_completed;
    QTimer m_startTimeout;
    quint64 m_waitSerial=0,m_waitRgb=0,m_waitTof=0,m_waitSamples=0;
    QCheckBox *m_request,*m_lossless;
    QComboBox *m_syncProfile=nullptr,*m_reference;
    QPushButton *m_capture,*m_pause,*m_restart,*m_demo,*m_open,*m_zero,*m_calibrate,*m_cancel,*m_record,*m_faces;
    QLineEdit *m_folder;
    std::optional<QVector3D> m_ahead;
    quint64 m_serial=0;
    bool m_closing=false,m_showSavedPath=false;
};
} // namespace Motion
