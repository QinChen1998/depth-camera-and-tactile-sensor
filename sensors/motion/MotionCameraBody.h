#pragma once
#include <QImage>
#include <QMatrix4x4>

class QPainter;

namespace Motion {

// Display geometry only. The optical-frame pose and the world grid share
// the same view, with the centre of the assembly at the origin.
class CameraBody final {
public:
    void paint(QPainter &p, QPointF centre, double pixelsPerMm, const QMatrix4x4 &view);
private:
    QMatrix4x4 m_view;
    QImage m_image;
};

} // namespace Motion
