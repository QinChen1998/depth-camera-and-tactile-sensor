#pragma once
#include "MotionData.h"
#ifndef DCTS_CUSTOMER_BUILD
#include "MotionCameraBody.h"
#endif
#include <QWidget>

namespace Motion {
LevelReference savedLevelReference();
void saveLevelReference(LevelReference reference);
struct LevelReading {
    double roll, pitch, tilt;
    bool level;
    static LevelReading fromPose(const Pose &pose,LevelReference reference);
};

class Instrument final : public QWidget {
    Q_OBJECT
public:
    explicit Instrument(QWidget *parent=nullptr);
    void present(const Pose &pose,bool calibrated,LevelReference reference);
protected:
    void paintEvent(QPaintEvent *) override;
private:
#ifndef DCTS_CUSTOMER_BUILD
    CameraBody m_body;
#endif
    Pose m_pose;
    LevelReference m_reference=LevelReference::UsbUp;
    bool m_calibrated=false;
};
} // namespace Motion
