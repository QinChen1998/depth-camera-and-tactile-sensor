#pragma once
#include "MotionSlamResult.h"
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QProcess;
class QPushButton;

namespace Motion {
class Player;
class SlamCanvas;

class SlamPanel final : public QWidget {
    Q_OBJECT
public:
    explicit SlamPanel(Player *player, QWidget *parent=nullptr);
    ~SlamPanel() override;
    void refresh();
    bool load(const QString &manifest);
    bool startComparison(const QString &python, const QString &output);
    bool running() const;
    void stop();
signals:
    void processingChanged();
    void openRecordingRequested();
protected:
    void changeEvent(QEvent *e) override;
    void showEvent(QShowEvent *e) override;
private:
    void launch(bool quick=false);
    void translateUi();
    void message(const QString &text);
    void updateSelection();
    void updateEvents();
    void resetSource();
    Player *m_player;
    SlamResult m_result;
    SlamCanvas *m_canvas;
    QCheckBox *m_clock;
    QComboBox *m_method, *m_view, *m_events;
    QPushButton *m_reset, *m_open, *m_run, *m_rig, *m_quick;
    QLabel *m_message, *m_detail;
    QProcess *m_worker;
    QString m_source, m_output, m_calibration;
    QByteArray m_session, m_started;
    int m_index=-2;
    bool m_cancel=false;
};
} // namespace Motion
