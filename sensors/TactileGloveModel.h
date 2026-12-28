#pragma once

#include "TactileGloveLayout.h"
#include <QVector>
#include <QVector2D>
#include <QVector3D>
#include <array>
#include <deque>
#include <memory>
#include <optional>

namespace tactileGlove {

// Support mesh for camera/coverage geometry only. Physical P/I identities use PatchLayout.
inline constexpr int FootprintSide = 5;
inline constexpr int FootprintNodes = FootprintSide * FootprintSide;
inline constexpr int ArrayCount = 2 * RegionsPerHand;
inline constexpr int FingersPerHand = 5;
inline constexpr int MaximumSimulationHz = 50;
inline constexpr int SimulatedNormalBias = 17, SimulatedNormalRipple = 16;

enum class Hand { Left, Right };
enum class DisplayHands { Left, Right, Both };
enum class DisplayMode { Xyz, DotMatrix, NormalShear, NormalHeatmapShear };
constexpr bool isNormalForceMode(DisplayMode mode) { return mode == DisplayMode::NormalShear || mode == DisplayMode::NormalHeatmapShear; }
// The two independent palm patches share one camera target, separate from the five digits.
enum class Finger { Thumb, Index, Middle, Ring, Little, Palm };
inline constexpr int FocusAreasPerHand = FingersPerHand + 1;
enum class Segment { Proximal, Middle, Tip, Palm };
enum class Preset { Rest, FingertipContact, Pinch, Grip };

struct SensorPoint {
    QVector3D position;
    QVector3D normal;
};

struct TangentBasis {
    QVector3D x, y;
    QVector3D vector(const tactile::Force &value) const { return x * float(value.x) + y * float(value.y); }
};
TangentBasis surfaceTangents(Hand hand, const QVector2D &columnDirection, const QVector3D &normal);

struct Region {
    Finger finger = Finger::Thumb;
    Segment segment = Segment::Proximal;
    int index = 0;
    QVector<SensorPoint> points;
    std::array<SensorPoint, FootprintNodes> footprint;
    QVector<TangentBasis> tangents;
};

struct Bounds { QVector3D minimum, maximum; };
struct FingerVertex { quint8 id = 0, emphasis = 0, palmEmphasis = 0; };

struct Model {
    bool valid = false;
    QVector<QVector3D> vertices;
    QVector<QVector3D> normals;
    QVector<quint32> indices;
    QVector<float> shades;
    QVector<quint8> faceFingers; // Surface picking. Zero is unassigned housing.
    QVector<FingerVertex> vertexFingers; // Shared weights for shading across mesh edges.
    std::array<Bounds, FocusAreasPerHand> fingerBounds;
    QVector3D boundsSize;
    std::array<Region, RegionsPerHand> regions;
};

// Display units are millimetres. Geometry and normalized pressure are provisional.
const Model &model(Hand hand);

constexpr int arrayIndex(Hand hand, int region) { return static_cast<int>(hand) * RegionsPerHand + region; }
constexpr int fingerId(Hand hand, Finger finger) { return 1 + int(hand) * FocusAreasPerHand + int(finger); }
using Readings = std::array<ArrayReadings, ArrayCount>;
// Each entry holds the lower and upper patch of one same-finger gap, in model order.
using AlignedGapReadings = std::array<std::optional<std::array<ArrayReadings, 2>>, ArrayCount>;
using HandNormalReadings = std::array<float, RegionsPerHand * WireSlots>;

constexpr bool replyTimesCompatible(quint64 a, quint64 b, quint64 windowUs)
{
    return a && b && (a>b ? a-b : b-a)<=windowUs;
}

struct PressureSample {
    int nearRegion = 0, farRegion = 0;
    PointWeights nearPoints, farPoints;
    float between = 0, distanceLoss = 0;
    float heatNearWeight = 1, heatFarWeight = 0;
    quint8 opacity = 255;
    float heatValue(const HandNormalReadings &z) const;
    float heatValue(const ArrayReadings &nearValues, const ArrayReadings *farValues) const;
    tactile::Force force(Hand hand, const Readings &readings) const;
    tactile::Force force(const ArrayReadings &nearValues, const ArrayReadings *farValues) const;
};
bool locatePressureSample(Hand hand, Finger finger, const QVector3D &surface, bool fullCoverage, PressureSample &sample);

struct CoveragePoint {
    SensorPoint surface;
    PressureSample sample;
    TangentBasis tangents;
    float farWeight = 0; // Spatial contribution of the opposite measured edge when its reply is time-aligned.
    tactile::Force measuredForce(const ArrayReadings &nearValues, const ArrayReadings *farValues) const;
};
using FingerCoverage = std::array<QVector<CoveragePoint>, FingersPerHand>;
const FingerCoverage &fingerCoverage(Hand hand, bool interpolated = false);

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
    const Readings &latest() const { return m_buffers->latest; }
    const Readings &displayed() const { return m_buffers->displayed; }
    const Readings &baseline() const { return m_buffers->baseline; }
    const std::deque<SimulationSample> &history() const { return m_history; }

private:
    struct Buffers { Readings latest{}, displayed{}, baseline{}; };
    std::unique_ptr<Buffers> m_buffers=std::make_unique<Buffers>();
    std::deque<SimulationSample> m_history;
    Preset m_preset = Preset::FingertipContact;
    qint64 m_startNs = 0;
    quint64 m_frames = 0, m_rejected = 0;
    bool m_fresh = true, m_break = true, m_tared = false, m_holding = false;
};

tactile::Force displayForce(const tactile::Force &raw, const tactile::Force &baseline, double noiseThreshold);
tactile::Force samplePoint(int region, const ArrayReadings &values, int point);
tactile::Force displayPointForce(int region, const ArrayReadings &raw, const ArrayReadings &baseline, int point, double noiseThreshold);

}
