#pragma once

#include "MotionCalibration.h"
#include <QDialog>

class QLabel;
class QProgressBar;
class QPushButton;

namespace Motion {
class Session;
class PlacementView;
enum class LevelReference;

class CalibrationDialog final : public QDialog {
    Q_OBJECT
public:
    explicit CalibrationDialog(Session *session,QWidget *parent);
    static void showFor(Session *session,QWidget *parent);
private:
    void refresh();
    void capture();
    void restart();
    bool current() const;

    Session *m_session;
    quint64 m_serial;
    const LevelReference m_reference;
    RestWindow m_rest;
    QVector<RestSample> m_faces;
    std::optional<FaceCalibration> m_fit;
    PlacementView *m_placement;
    QLabel *m_title,*m_instruction,*m_status,*m_reading;
    QProgressBar *m_progress;
    QPushButton *m_capture,*m_back,*m_restart,*m_close,*m_five;
    bool m_saved=false, m_failed=false;
};
} // namespace Motion
