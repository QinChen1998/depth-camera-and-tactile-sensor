#pragma once

#include "TactileFrame.h"
#include <QVector>
#include <QVector2D>
#include <QVector3D>
#include <array>
#include <deque>

namespace tactileGlove {

inline constexpr int GridSide = 5;
inline constexpr int PointsPerRegion = GridSide * GridSide;
inline constexpr int StandardGridSide = 2 * GridSide - 1;
inline constexpr int StandardPointsPerRegion = StandardGridSide * StandardGridSide;
inline constexpr int RegionsPerHand = 13;
inline constexpr int ArrayCount = 2 * RegionsPerHand;
inline constexpr int FingersPerHand = 5;
inline constexpr int MaximumSimulationHz = 100;
inline constexpr int SimulatedNormalBias = 17, SimulatedNormalRipple = 16;

enum class Hand { Left, Right };
enum class DisplayHands { Left, Right, Both };
enum class DisplayMode { Xyz, DotMatrix, NormalShear, NormalHeatmapShear };
constexpr bool isNormalForceMode(DisplayMode mode) { return mode == DisplayMode::NormalShear || mode == DisplayMode::NormalHeatmapShear; }
enum class Finger { Thumb, Index, Middle, Ring, Little };
enum class Segment { Proximal, Middle, Tip };
enum class Preset { Rest, FingertipContact, Pinch, Grip };

struct SensorPoint {
    QVector3D position;
    QVector3D normal;
};

struct TangentBasis {
    QVector3D x, y;
    QVector3D vector(const tactile::Force &value) const { return x * float(value.x) + y * float(value.y); }
};

struct Region {
    Finger finger = Finger::Thumb;
    Segment segment = Segment::Proximal;
    std::array<SensorPoint, StandardPointsPerRegion> points;
    std::array<TangentBasis, PointsPerRegion> tangents;
};

struct Bounds { QVector3D minimum, maximum; };
struct FingerVertex { quint8 id = 0, emphasis = 0; };

struct Model {
    bool valid = false;
    QVector<QVector3D> vertices;
    QVector<QVector3D> normals;
    QVector<quint32> indices;
    QVector<float> shades;
    QVector<quint8> faceFingers; // Surface picking. Zero is the palm or cuff.
    QVector<FingerVertex> vertexFingers; // Shared weights for shading across mesh edges.
    std::array<Bounds, FingersPerHand> fingerBounds;
    QVector3D boundsSize;
    std::array<Region, RegionsPerHand> regions;
};

// Display units are millimetres. Geometry and normalized pressure are provisional.
const Model &model(Hand hand);

constexpr int arrayIndex(Hand hand, int region) { return static_cast<int>(hand) * RegionsPerHand + region; }
constexpr int fingerId(Hand hand, Finger finger) { return 1 + int(hand) * FingersPerHand + int(finger); }
using ArrayReadings = std::array<tactile::Force, PointsPerRegion>;
using Readings = std::array<ArrayReadings, ArrayCount>;
using HandNormalReadings = std::array<float, RegionsPerHand * PointsPerRegion>;

// Native taxel indices within one hand. Outside a measured patch the two pairs
// lie on its nearest edge and the opposing edge of the gap, in that order.
struct PressureSample {
    std::array<quint16, 4> nodes;
    float across, between, distanceLoss;
    float edgeMidpointWeight = 0;
    quint8 opacity = 255;
    float heatNearWeight = 0, heatFarWeight = 0;
    float value(float a, float b, float c, float d) const;
    float heatValue(const HandNormalReadings &z) const;
    tactile::Force force(Hand hand, const Readings &readings) const;
};
bool locatePressureSample(Hand hand, Finger finger, const QVector3D &surface, bool fullCoverage, PressureSample &sample);

struct CoveragePoint {
    SensorPoint surface;
    PressureSample sample;
    bool denseOnly;
};
using FingerCoverage = std::array<QVector<CoveragePoint>, FingersPerHand>;
const FingerCoverage &fingerCoverage(Hand hand);

// Resolve the original points' shear onto the centre taxel's tangent plane. Z keeps the normal-channel sum.
tactile::Force surfaceResultant(const Region &region, const ArrayReadings &values);

struct SimulationSample {
    qint64 timeNs;
    Readings readings;
    bool startsSegment;
};

class Simulation {
public:
    void setPreset(Preset preset, qint64 timeNs);
    void tick(qint64 timeNs, double jumpLimit);
    void restartSegment();
    void tare();
    bool tared() const { return m_tared; }
    bool holding() const { return m_holding; }
    quint64 frames() const { return m_frames; }
    quint64 rejected() const { return m_rejected; }
    const Readings &latest() const { return m_latest; }
    const Readings &displayed() const { return m_displayed; }
    const Readings &baseline() const { return m_baseline; }
    const std::deque<SimulationSample> &history() const { return m_history; }

private:
    Readings m_latest{}, m_displayed{}, m_baseline{};
    std::deque<SimulationSample> m_history;
    Preset m_preset = Preset::FingertipContact;
    qint64 m_startNs = 0;
    quint64 m_frames = 0, m_rejected = 0;
    bool m_fresh = true, m_break = true, m_tared = false, m_holding = false;
};

tactile::Force displayForce(const tactile::Force &raw, const tactile::Force &baseline, double noiseThreshold);
tactile::Force samplePoint(const ArrayReadings &values, int point);
tactile::Force displayPointForce(const ArrayReadings &raw, const ArrayReadings &baseline, int point, double noiseThreshold);
QString pointLabel(int point);

}
