#include "TactileGloveModel.h"
#include "shared/TactileGlyphs.h"
#include "shared/TactileForce.h"
#include "shared/PlyMesh.h"

#include <QFile>
#include <QVector2D>
#include <algorithm>
#include <cmath>
#include <limits>

namespace tactileGlove {
namespace {

struct Patch {
    Finger finger;
    Segment segment;
    QVector2D center;
    QVector2D along;
    float width;
    float length;
};

// Planar footprints measured in the right STL's XY coordinates, with the palm at +Z.
// The two supplied contours are X mirrors. Each point is projected onto its own hand mesh.
const std::array<Patch, RegionsPerHand> Patches{{
    {Finger::Thumb,  Segment::Proximal, {-43, 146},   {-.74f, .67f}, 12, 9},
    {Finger::Thumb,  Segment::Tip,      {-62, 163.8f}, {-.82f, .57f}, 9, 12},
    {Finger::Index,  Segment::Proximal, {-2, 182},    {.10f, .99f},  13, 10},
    {Finger::Index,  Segment::Middle,   {-.5f, 205},  {.10f, .99f},  12, 10},
    {Finger::Index,  Segment::Tip,      {3, 226},     {.20f, .98f},  11, 15},
    {Finger::Middle, Segment::Proximal, {21.5f, 183}, {.18f, .98f},  12, 10},
    {Finger::Middle, Segment::Middle,   {26.5f, 208}, {.23f, .97f},  12, 10},
    {Finger::Middle, Segment::Tip,      {33, 237},    {.24f, .97f},  11, 15},
    {Finger::Ring,   Segment::Proximal, {41, 178},    {.22f, .98f},  10, 10},
    {Finger::Ring,   Segment::Middle,   {47, 202},    {.24f, .97f},  11, 10},
    {Finger::Ring,   Segment::Tip,      {55, 230},    {.26f, .97f},  10, 14},
    {Finger::Little, Segment::Proximal, {64, 175},    {.52f, .85f},  10, 10},
    {Finger::Little, Segment::Tip,      {79, 203},    {.44f, .90f},   9, 13},
    // Photo-based centres and axes towards P1..P3. A3 starts near the
    // wrist, E3 near the little finger. Mirroring preserves P identities.
    {Finger::Palm,   Segment::Palm,     {-3, 128},    { .58f,-.815f}, 12, 36},
    {Finger::Palm,   Segment::Palm,     {33, 137},    { .54f, .84f},  12, 36},
}};

bool placeRegion(const Model &model, int index, Hand hand, Region &region)
{
    const auto &patch = Patches[index];
    region.index = index;
    const auto &layout = patchLayout(index);
    region.finger = patch.finger;
    region.segment = patch.segment;
    const auto along = patch.along.normalized();
    const QVector2D across(along.y(), -along.x());
    // Move both thumb pads towards the palm-facing surface in the right mesh's XY frame (mm).
    // The anatomical axes used for mesh ownership and finger focus stay in the original frame.
    const auto center = patch.finger == Finger::Thumb ? patch.center + QVector2D(3.5f, .4f) : patch.center;
    const float mirror = hand == Hand::Left ? -1.f : 1.f;
    const float centerX = mirror * center.x();
    const float centerY = center.y();
    const float radius = .5f * std::hypot(patch.width, patch.length);
    const auto site = [&](QVector2D uv) {
        const auto p = center + along * (patch.length * (uv.y() - .5f))
            + across * (patch.width * (uv.x() - .5f));
        return SensorPoint{{mirror*p.x(),p.y(),-std::numeric_limits<float>::infinity()},{}};
    };
    for (const auto &s : layout.sites) region.points.append(site(s.uv));
    for (int i=0; i<FootprintNodes; ++i)
        region.footprint[i] = site({float(i%FootprintSide)/(FootprintSide-1),float(i/FootprintSide)/(FootprintSide-1)});

    for (qsizetype i = 0; i < model.indices.size(); i += 3) {
        const auto &a = model.vertices[model.indices[i]];
        const auto &b = model.vertices[model.indices[i + 1]];
        const auto &c = model.vertices[model.indices[i + 2]];
        if (std::max({a.x(), b.x(), c.x()}) < centerX - radius || std::min({a.x(), b.x(), c.x()}) > centerX + radius
            || std::max({a.y(), b.y(), c.y()}) < centerY - radius || std::min({a.y(), b.y(), c.y()}) > centerY + radius) continue;
        const auto ab = b - a;
        const auto ac = c - a;
        const auto normal = QVector3D::crossProduct(ab, ac);
        const float area = normal.z();
        if (std::abs(area) < 1e-6f) continue;
        const auto project = [&](SensorPoint &point) {
            const float dx = point.position.x() - a.x();
            const float dy = point.position.y() - a.y();
            const float u = (dx * ac.y() - dy * ac.x()) / area;
            const float v = (ab.x() * dy - ab.y() * dx) / area;
            if (std::min({u, v, 1 - u - v}) < -1e-5f) return;
            const float z = a.z() + u * ab.z() + v * ac.z();
            if (z <= point.position.z()) return;
            point.position.setZ(z);
            point.normal = (area > 0 ? normal : -normal).normalized();
        };
        for (auto &point : region.points) project(point);
        for (auto &point : region.footprint) project(point);
    }
    if (std::any_of(region.points.begin(), region.points.end(), [](const SensorPoint &p) {
            return !std::isfinite(p.position.z());
        })) return false;

    const QVector2D columnDirection(mirror * across.x(), across.y());
    region.tangents.resize(region.points.size());
    for (int i = 0; i < region.points.size(); ++i)
        region.tangents[i] = surfaceTangents(hand, columnDirection, region.points[i].normal);
    return true;
}

// Use the proximal and tip array centres to label the full thickness of each
// digit. The proximal cutoff leaves the palm and the space between digits free.
void labelFingers(Model &model, Hand hand, const QVector3D &center)
{
    struct Digit { QVector2D root, tip, axis; float width = 0; };
    std::array<Digit, FingersPerHand> digits;
    for (const auto &patch : Patches) {
        if (patch.finger == Finger::Palm) continue;
        auto &digit = digits[int(patch.finger)];
        if (patch.segment == Segment::Proximal) {
            digit.root = patch.center - patch.along.normalized() * 12.f;
            digit.width = patch.width + 3.f;
        } else if (patch.segment == Segment::Tip) {
            digit.tip = patch.center + patch.along.normalized() * 14.f;
        }
    }
    const float inf = std::numeric_limits<float>::infinity();
    for (int f = 0; f < FingersPerHand; ++f) {
        digits[f].axis = (digits[f].tip - digits[f].root).normalized();
    }
    for (auto &bounds : model.fingerBounds) bounds = {{inf, inf, inf}, {-inf, -inf, -inf}};
    const auto classify = [&](QVector3D p, const QVector3D &normal) -> FingerVertex {
        // At the web two opposing side walls can be closer to the other digit's
        // centreline. Probe just inside the wall to keep its heat and focus on its own finger.
        p -= normal * (2.f * std::max(0.f, 1.f - 2.f * std::abs(normal.z())));
        auto xy = (p + center).toVector2D();
        if (hand == Hand::Left) xy.setX(-xy.x());
        float closest = inf;
        int finger = -1;
        float depthAlongFinger = 0;
        for (int f = 0; f < FingersPerHand; ++f) {
            const auto &digit = digits[f];
            const auto delta = xy - digit.root;
            const float along = QVector2D::dotProduct(delta, digit.axis);
            if (along < 0 || QVector2D::dotProduct(xy - digit.tip, digit.axis) > 0) continue;
            const float across = std::abs(delta.x() * digit.axis.y() - delta.y() * digit.axis.x());
            if (across < digit.width && across < closest) {
                closest = across;
                finger = f;
                depthAlongFinger = along;
            }
        }
        if (finger < 0) {
            // The flat palm has large triangles spanning both pads. Keep one
            // front-facing owner and resolve each pad in its own UV frame.
            if (p.z() < 5.f || normal.z() <= 0) return {};
            return {quint8(fingerId(hand, Finger::Palm))};
        }
        // Distance inside a rounded finger base, in millimetres. Widen the
        // transition at the palm and keep the free sides of the digit crisp.
        const float radius = digits[finger].width;
        const float inset = radius - std::hypot(closest, std::max(0.f, radius - depthAlongFinger));
        const float feather = std::clamp(12.f - .45f * depthAlongFinger, 2.f, 12.f);
        const float t = std::clamp(inset / feather, 0.f, 1.f);
        return {quint8(fingerId(hand, Finger(finger))), quint8(qRound(255 * t * t * (3 - 2 * t)))};
    };
    model.vertexFingers.reserve(model.vertices.size());
    for (qsizetype i = 0; i < model.vertices.size(); ++i) {
        auto vertex = classify(model.vertices[i], model.normals[i]);
        // Shade across the web and cuff independently of per-triangle heatmap
        // ownership so the edge stays smooth when the palm fills the viewport.
        const auto p = model.vertices[i] + center;
        const float x = hand == Hand::Left ? -p.x() : p.x();
        const float margin = std::min({p.y() - 84.f, 174.f - p.y(), x + 40.f, 64.f - x});
        const float t = std::clamp(margin / 20.f, 0.f, 1.f);
        vertex.palmEmphasis = quint8(qRound(255 * t * t * (3 - 2 * t)));
        model.vertexFingers.append(vertex);
    }
    model.faceFingers.reserve(model.indices.size() / 3);
    for (qsizetype i = 0; i < model.indices.size(); i += 3) {
        const auto &a = model.vertices[model.indices[i]], &b = model.vertices[model.indices[i + 1]],
                   &c = model.vertices[model.indices[i + 2]];
        const auto id = classify((a + b + c) / 3.f, QVector3D::normal(b - a, c - a)).id;
        model.faceFingers.append(id);
        if (!id) continue;
        const int finger = (id - 1) % FocusAreasPerHand;
        if (finger == int(Finger::Palm)) continue;
        auto &bounds = model.fingerBounds[finger];
        for (int axis = 0; axis < 3; ++axis) {
            bounds.minimum[axis] = std::min({bounds.minimum[axis], a[axis], b[axis], c[axis]});
            bounds.maximum[axis] = std::max({bounds.maximum[axis], a[axis], b[axis], c[axis]});
        }
    }
    auto &palm = model.fingerBounds[int(Finger::Palm)];
    for (int index : {ThumbPalm, LittlePalm}) {
        for (const auto &point : model.regions[index].footprint) {
            for (int axis = 0; axis < 3; ++axis) {
                palm.minimum[axis] = std::min(palm.minimum[axis], point.position[axis]);
                palm.maximum[axis] = std::max(palm.maximum[axis], point.position[axis]);
            }
        }
    }
}

Model load(Hand hand)
{
    Model model;
    QFile file(hand == Hand::Left ? QStringLiteral(":/tactile-glove/left_glove_hollow.ply")
                                 : QStringLiteral(":/tactile-glove/right_glove_hollow.ply"));
    QVector<quint8> ambient;
    if (!file.open(QIODevice::ReadOnly) || !readPlyMesh(file.readAll(), model.vertices, model.indices, &ambient)) return {};
    auto low = model.vertices.front() * 1000;
    auto high = low;
    for (auto &vertex : model.vertices) {
        vertex *= 1000;
        for (int axis = 0; axis < 3; ++axis) {
            low[axis] = std::min(low[axis], vertex[axis]);
            high[axis] = std::max(high[axis], vertex[axis]);
        }
    }
    for (int i = 0; i < RegionsPerHand; ++i) {
        if (!placeRegion(model, i, hand, model.regions[i])) return {};
    }
    const auto center = (low + high) * .5f;
    model.boundsSize = high - low;
    for (auto &region : model.regions) {
        for (auto &point : region.points) point.position -= center;
        for (auto &point : region.footprint) point.position -= center;
    }
    for (auto &vertex : model.vertices) vertex -= center;
    auto &normals = model.normals;
    normals.resize(model.vertices.size());
    for (qsizetype i = 0; i < model.indices.size(); i += 3) {
        const auto a = model.indices[i], b = model.indices[i + 1], c = model.indices[i + 2];
        const auto cross = QVector3D::crossProduct(model.vertices[b] - model.vertices[a], model.vertices[c] - model.vertices[a]);
        normals[a] += cross;
        normals[b] += cross;
        normals[c] += cross;
    }
    const auto light = QVector3D(-.42f, .46f, .78f).normalized();
    model.shades.reserve(normals.size());
    for (qsizetype i = 0; i < normals.size(); ++i) {
        normals[i].normalize();
        const auto angle = QVector3D::dotProduct(normals[i], light);
        const auto shade = .50f + .48f * std::max(0.f, angle) + .16f * std::max(0.f, -angle);
        const float visibility = ambient.isEmpty() ? 1.f : ambient[i] / 255.f;
        model.shades.append(shade * visibility);
    }
    labelFingers(model, hand, center);
    model.valid = true;
    return model;
}

}

TangentBasis surfaceTangents(Hand hand, const QVector2D &columnDirection, const QVector3D &normal)
{
    // X follows increasing columns on each hand. Y points towards the P1 end in the tangent plane.
    const float mirror = hand == Hand::Left ? -1.f : 1.f;
    const auto y = mirror * QVector3D::crossProduct(normal, QVector3D(columnDirection, 0)).normalized();
    return {mirror * QVector3D::crossProduct(y, normal), y};
}

const Model &model(Hand hand)
{
    static const std::array<Model, 2> hands{load(Hand::Left), load(Hand::Right)};
    return hands[static_cast<int>(hand)];
}

namespace {
ArrayReadings simulateArray(Preset preset, Hand hand, const Region &region, double seconds)
{
    const auto tip = region.segment == Segment::Tip;
    const auto pinchingFinger = region.finger == Finger::Thumb || region.finger == Finger::Index;
    const int finger = static_cast<int>(region.finger);
    const double side = hand == Hand::Left ? -1 : 1;
    const double phase = 2.2 * seconds + (side < 0 ? .48 : 0);
    double strength = 0;
    switch (preset) {
    case Preset::Rest: break;
    case Preset::FingertipContact:
        strength = tip ? (.91 - .055 * finger) * (.53 + .45 * std::sin(phase - .85 * finger)) : 0;
        break;
    case Preset::Pinch:
        strength = pinchingFinger ? (tip ? 1. : .20) * (.51 + .46 * std::sin(phase)) : 0;
        break;
    case Preset::Grip:
        if (region.segment == Segment::Palm)
            strength = (region.index == ThumbPalm ? .85 : .72) * (.57 + .39 * std::sin(phase - (region.index == ThumbPalm ? .6 : 1.2)));
        else
            strength = ((tip ? .91 : region.segment == Segment::Middle ? .82 : .72) - .06 * finger)
                * (.57 + .39 * std::sin(phase - .22 * finger - .19 * static_cast<int>(region.segment)));
        break;
    }
    const double slide = std::sin(.68 * phase + .75 * finger);
    const double sweep = std::cos(.51 * phase - .22 * finger);
    ArrayReadings result{};
    const auto &layout = patchLayout(region.index);
    for (int point = 0; point < layout.nativeCount; ++point) {
        const double column = (layout.sites[point].uv.x() - .5) * 4 - .80 * slide;
        const double row = (layout.sites[point].uv.y() - .5) * 4 - .61 * sweep;
        const double load = tactileGlyphs::PressureColorMaximum * strength
            * std::exp(-.19 * column * column - .14 * row * row);
        const double ripple = std::sin(phase * 1.9 + point * .44 + finger * .6);
        result[point] = {std::round(side * (load * (.36 * slide + .095 * column) + 16 * ripple)),
                         std::round(load * (.33 * sweep - .085 * row) + 13 * ripple),
                         std::round(load + SimulatedNormalBias + SimulatedNormalRipple * ripple)};
    }
    return result;
}

bool jumped(const Readings &latest, const Readings &previous, double limit)
{
    for (int array = 0; array < ArrayCount; ++array) {
        for (int point = 0; point < patchLayout(array % RegionsPerHand).nativeCount; ++point) {
            const auto delta = tactile::relativeForce(latest[array][point], previous[array][point]);
            if (std::max({std::abs(delta.x), std::abs(delta.y), std::abs(delta.z)}) > limit) return true;
        }
    }
    return false;
}

}

void Simulation::setPreset(Preset preset, qint64 timeNs)
{
    m_preset = preset;
    m_startNs = timeNs;
    m_frames = m_rejected = 0;
    m_buffers->baseline = {};
    m_tared = false;
    m_history.clear();
    restartSegment();
}

void Simulation::restartSegment()
{
    m_fresh = m_break = true;
    m_holding = false;
}

void Simulation::tick(qint64 timeNs, double jumpLimit)
{
    const double seconds = (timeNs - m_startNs) * 1e-9;
    for (const auto hand : {Hand::Left, Hand::Right}) {
        const auto &regions = model(hand).regions;
        for (int region = 0; region < RegionsPerHand; ++region)
            m_buffers->latest[arrayIndex(hand, region)] = simulateArray(m_preset, hand, regions[region], seconds);
    }
    ++m_frames;
    m_holding = !m_fresh && jumped(m_buffers->latest, m_buffers->displayed, jumpLimit);
    if (m_holding) {
        ++m_rejected;
        m_break = true;
    } else {
        m_buffers->displayed = m_buffers->latest;
        m_history.push_back({timeNs, m_buffers->latest, m_break});
        m_fresh = m_break = false;
    }
    constexpr size_t historyCapacity = 1 + tactile::PlotWindowNs * MaximumSimulationHz / 1'000'000'000;
    while (!m_history.empty() && (m_history.size() > historyCapacity
           || timeNs - m_history.front().timeNs > tactile::PlotWindowNs))
        m_history.pop_front();
}

void Simulation::tare()
{
    m_buffers->baseline = m_buffers->displayed = m_buffers->latest;
    m_tared = true;
    m_history.clear();
    restartSegment();
}

tactile::Force displayForce(const tactile::Force &raw, const tactile::Force &baseline, double noiseThreshold)
{
    return tactile::zeroSmallComponents(tactile::relativeForce(raw, baseline), noiseThreshold);
}

tactile::Force samplePoint(int region, const ArrayReadings &values, int point)
{
    const auto &layout = patchLayout(region);
    if (point < 0 || point >= layout.sites.size()) return {};
    return point < layout.nativeCount ? values[point] : layout.sites[point].source.apply(values);
}

tactile::Force surfaceResultant(const Region &region, const ArrayReadings &values)
{
    QVector3D shear;
    double normal = 0;
    const auto &layout = patchLayout(region.index);
    for (int i = 0; i < layout.nativeCount; ++i) {
        shear += region.tangents[i].vector(values[i]);
        normal += values[i].z;
    }
    const auto &center = region.tangents[layout.referencePoint];
    return {QVector3D::dotProduct(shear, center.x), QVector3D::dotProduct(shear, center.y), normal};
}

tactile::Force displayPointForce(int region, const ArrayReadings &raw, const ArrayReadings &baseline, int point, double noiseThreshold)
{
    const auto &layout = patchLayout(region);
    if (point < 0 || point >= layout.sites.size()) return {};
    if (point < layout.nativeCount) return displayForce(raw[point],baseline[point],noiseThreshold);
    const auto &source = layout.sites[point].source;
    tactile::Force sum;
    for (int i=0; i<4; ++i) {
        if (!source.weights[i]) continue;
        const int n = source.nodes[i];
        const auto v = displayForce(raw[n], baseline[n], noiseThreshold);
        sum += {v.x*source.weights[i],v.y*source.weights[i],v.z*source.weights[i]};
    }
    return sum;
}

}
