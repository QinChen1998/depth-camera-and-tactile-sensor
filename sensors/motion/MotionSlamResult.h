#pragma once
#include "MotionRecording.h"
#include "../SceneInstanceBuffer.h"

namespace Motion {

struct SlamPose {
    qint64 elapsedNs=0;
    int segment=0, component=0, inliers=0;
    QString state, method;
    QVector3D centreMm;
    QQuaternion rotation;
    bool valid() const { return component>0; }
};

struct SlamPath {
    QString mode, mapKind;
    int located=0, loops=0, recovered=0, component=0, components=0, vertices=0;
    double distanceM=0;
    QVector<SlamPose> poses;
    QVector<SceneInstanceBuffer::InstanceTableEntry> points;
};

class SlamResult {
public:
    bool open(const Reader *recording,const QString &manifest);
    int nearest(qint64 ns) const;
    QVector<SlamPath> paths;
    QJsonObject timing;
};
} // namespace Motion
