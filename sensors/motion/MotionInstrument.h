#pragma once
#include "MotionData.h"
#include <QWidget>

namespace Motion {
class Instrument final : public QWidget {
    Q_OBJECT
public:
    explicit Instrument(QWidget *parent=nullptr);
    void present(const Pose &pose,bool calibrated);
protected:
    void paintEvent(QPaintEvent *) override;
private:
    Pose m_pose;
    bool m_calibrated=false;
};
} // namespace Motion
