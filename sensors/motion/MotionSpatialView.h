#pragma once
#include "MotionGeometry.h"
#include <QWidget>

class QLabel;
class QCheckBox;
class QPushButton;
class RvPointCloudCanvas;
class SceneInstanceBuffer;

namespace Motion {
class Session;
class Overlay;
class SpatialView final : public QWidget {
    Q_OBJECT
public:
    explicit SpatialView(Session *session,QWidget *parent=nullptr);
    void setLevelReference(LevelReference reference);
    void refresh();
protected:
    void changeEvent(QEvent *) override;
    void showEvent(QShowEvent *) override;
private:
    friend class Overlay;
    void retranslate();
    void select(int index);
    void describe();
    void reset();
    void fillCloud();
    void applyLevel();
    Session *m_session;
    Overlay *m_overlay;
    RvPointCloudCanvas *m_canvas;
    SceneInstanceBuffer *m_buffer;
    QCheckBox *m_level, *m_showPoints;
    QPushButton *m_reset,*m_clear;
    QLabel *m_quality,*m_measurement,*m_target;
    QVector<Point> m_points;
    QVector<Target> m_targets;
    QVector<int> m_selected;
    Packet m_depth,m_video;
    Plane m_plane;
    quint64 m_serial=0;
    LevelReference m_reference=LevelReference::UsbUp;
    std::optional<Pose> m_matchedPose;
};
} // namespace Motion
