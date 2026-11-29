#pragma once

#include <QVector>
#include <QVector3D>
#include <array>

namespace tactileGlove {

inline constexpr int GridSide = 5;
inline constexpr int PointsPerRegion = GridSide * GridSide;
inline constexpr int RegionsPerHand = 13;

enum class Hand { Left, Right };
enum class DisplayHands { Left, Right, Both };
enum class Finger { Thumb, Index, Middle, Ring, Little };
enum class Segment { Proximal, Middle, Tip };
enum class Preset { Rest, FingertipContact, Pinch, Grip };

struct SensorPoint {
    QVector3D position;
    QVector3D normal;
};

struct Region {
    Finger finger = Finger::Thumb;
    Segment segment = Segment::Proximal;
    std::array<SensorPoint, PointsPerRegion> points;
};

struct Model {
    bool valid = false;
    QVector<QVector3D> vertices;
    QVector<quint32> indices;
    QVector<float> shades;
    QVector3D boundsSize;
    std::array<Region, RegionsPerHand> regions;
};

// Display units are millimetres. Geometry and normalized pressure are provisional.
const Model &model(Hand hand);
float samplePressure(Preset preset, const Region &region, int point);

}
