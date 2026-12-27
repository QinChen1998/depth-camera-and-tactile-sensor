#pragma once
#include "MotionData.h"
#ifndef DCTS_CUSTOMER_BUILD
#include "MotionCameraBody.h"
#endif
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
#ifndef DCTS_CUSTOMER_BUILD
    CameraBody m_body;
#endif
    Pose m_pose;
    bool m_calibrated=false;
};
} // namespace Motion
