#pragma once
#include "MotionData.h"
#include <QMatrix3x3>
#include <QPointF>
#include <QRectF>

namespace Motion {

struct CameraModel {
    QMatrix3x3 rotation;
    QVector3D offset;
    double fx=0, fy=0, cx=0, cy=0;
    double k1=0,k2=0,p1=0,p2=0,k3=0;
    bool valid=false;

    static const CameraModel &reference();
    QVector3D toCamera(QVector3D xyz) const;
    QPointF pixel(QVector3D optical) const; // original 2304 x 1296 RGB pixels
    QPointF normalized(QVector3D optical) const;
};

struct Point {
    int cell=0;
    QVector3D optical;
    QPointF uv;
    quint8 snr=0;
};
QVector<Point> cloud(const Packet &depth);

struct Plane {
    QVector3D normal;
    float intercept=0, rms=0;
    int inliers=0;
    bool valid() const { return inliers>=12; }
    float height(QVector3D point) const { return QVector3D::dotProduct(normal,point)+intercept; }
};
Plane fitPlane(const QVector<Point> &points, float tolerance=.012f);
struct Target {
    QVector3D center;
    QVector3D normal;
    QRectF bounds;
    float width=0,height=0,thickness=0;
    int count=0;
    QVector<int> cells;
};
QVector<Target> findTargets(const QVector<Point> &points, const Plane &plane, int columns);

} // namespace Motion
