#pragma once

#include "TactileFrame.h"
#include <QVector>
#include <QVector3D>
#include <array>
#include <deque>

namespace tactileGlove {

inline constexpr int GridSide = 5;
inline constexpr int PointsPerRegion = GridSide * GridSide;
inline constexpr int InterpolatedPoints = (GridSide - 1) * (GridSide - 1) + 8;
inline constexpr int DensePointsPerRegion = PointsPerRegion + InterpolatedPoints;
inline constexpr int RegionsPerHand = 13;
inline constexpr int ArrayCount = 2 * RegionsPerHand;
inline constexpr int FingersPerHand = 5;
inline constexpr int MaximumSimulationHz = 100;

enum class Hand { Left, Right };
enum class DisplayHands { Left, Right, Both };
enum class Finger { Thumb, Index, Middle, Ring, Little };
enum class Segment { Proximal, Middle, Tip };
enum class Preset { Rest, FingertipContact, Pinch, Grip };

struct SensorPoint {
    QVector3D position;
    QVector3D normal;
};

struct CoverageRow {
    QVector<SensorPoint> points;
    int lowerRegion, upperRegion;
    float upperWeight;
    bool denseOnly;
    tactile::Force pointForce(const tactile::Force &lowerSum, const tactile::Force &upperSum) const;
};
using FingerCoverage = std::array<QVector<CoverageRow>, FingersPerHand>;

struct Region {
    Finger finger = Finger::Thumb;
    Segment segment = Segment::Proximal;
    std::array<SensorPoint, DensePointsPerRegion> points;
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
const FingerCoverage &fingerCoverage(Hand hand);

constexpr int arrayIndex(Hand hand, int region) { return static_cast<int>(hand) * RegionsPerHand + region; }
constexpr int fingerId(Hand hand, Finger finger) { return 1 + int(hand) * FingersPerHand + int(finger); }
using ArrayReadings = std::array<tactile::Force, PointsPerRegion>;
using Readings = std::array<ArrayReadings, ArrayCount>;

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
