#pragma once
#include "MotionPlayer.h"
#include "../shared/ContactTimeline.h"
#include <QPointer>
#include <QWidget>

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
#ifndef DCTS_CUSTOMER_BUILD
    bool openSlam(const QString &manifest);
#endif
protected:
    void changeEvent(QEvent *) override;
    void closeEvent(QCloseEvent *) override;
    void showEvent(QShowEvent *) override;
private:
    void retranslate();
    void refresh();
    void toggleRecording();
    void calibrate();
    void openOffline(const QString &path);
    QString sensorState() const;
    RvSessionController *m_controller;
    Workbench::ContactFactory m_contacts;
    Session *m_session;
    Player *m_player=nullptr;
    QPointer<Window> m_offline;
    Instrument *m_instrument;
    SpatialView *m_spatial;
    Review *m_review=nullptr;
    SlamPanel *m_slam=nullptr;
    QTabWidget *m_tabs;
    QWidget *m_seekBar;
    QSlider *m_timeline;
    QPushButton *m_back, *m_next;
    QLabel *m_source,*m_state,*m_stats,*m_axes,*m_hint,*m_recordHint,*m_counts,*m_storage,*m_result;
    QCheckBox *m_request,*m_lossless;
    QComboBox *m_syncProfile=nullptr;
    QPushButton *m_capture,*m_pause,*m_restart,*m_demo,*m_open,*m_zero,*m_calibrate,*m_cancel,*m_record;
    QLineEdit *m_folder;
    std::optional<QVector3D> m_ahead;
    quint64 m_serial=0;
    bool m_closing=false;
};
} // namespace Motion
