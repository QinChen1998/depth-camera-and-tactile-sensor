#pragma once

#include <QPointF>
#include <QQuaternion>
#include <QSize>
#include <QVector3D>
#include <cmath>

class TactileProjection {
public:
    static constexpr double HalfFovTangent = .414213562373095;

    TactileProjection(QSize size, QVector3D target, double distance, double pitch, double yaw)
        : m_center(size.width() * .5, size.height() * .5), m_focal(size.height() / (2 * HalfFovTangent)) {
        const auto orbit = QQuaternion::fromEulerAngles(float(pitch), float(yaw), 0);
        m_right = orbit.rotatedVector({1, 0, 0});
        m_up = orbit.rotatedVector({0, 1, 0});
        m_forward = orbit.rotatedVector({0, 0, -1});
        m_eye = target - m_forward * float(distance);
    }

    QVector3D project(const QVector3D &mm) const {
        const auto relative = mm - m_eye;
        const float depth = QVector3D::dotProduct(relative, m_forward);
        if (depth <= 1 || !std::isfinite(depth)) return {};
        const double scale = m_focal / depth;
        return {float(m_center.x() + QVector3D::dotProduct(relative, m_right) * scale),
                float(m_center.y() - QVector3D::dotProduct(relative, m_up) * scale), depth};
    }

    double pixels(double millimetres, float depth) const { return millimetres * m_focal / depth; }

    QVector3D unproject(const QPointF &screen, float depth) const {
        const auto relative = (screen - m_center) / m_focal;
        return m_eye + depth * (m_forward + float(relative.x()) * m_right - float(relative.y()) * m_up);
    }

    bool facesCamera(const QVector3D &surface, const QVector3D &normal) const {
        return QVector3D::dotProduct(m_eye - surface, normal) > 0;
    }

private:
    QPointF m_center;
    double m_focal;
    QVector3D m_eye, m_right, m_up, m_forward;
};
