#include "TactileGloveModel.h"

#include <QVector2D>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace tactileGlove {
namespace {

struct ArrayFootprint {
    int region;
    QVector2D center, along, across;
    float length, width;

    bool contains(const QVector2D &xy) const {
        const auto delta = xy - center;
        constexpr float margin = .7f; // Leave room for the perimeter dots of the physical array.
        return std::abs(QVector2D::dotProduct(delta, along)) <= length * .5f + margin
            && std::abs(QVector2D::dotProduct(delta, across)) <= width * .5f + margin;
    }
};

struct SliceEdge {
    SensorPoint a, b;
    float acrossA, acrossB;
};

// Intersect the labelled finger surface with one plane perpendicular to its length.
QVector<SliceEdge> slice(const Model &mesh, const QVector<qsizetype> &faces, const QVector<float> &axial,
                         float level, const QVector2D &across)
{
    QVector<SliceEdge> edges;
    for (auto face : faces) {
        const auto *ids = mesh.indices.constData() + face * 3;
        SensorPoint ends[2];
        int count = 0;
        for (int i = 0; i < 3; ++i) {
            const auto a = ids[i], b = ids[(i + 1) % 3];
            if ((axial[a] < level) == (axial[b] < level)) continue;
            const float t = (level - axial[a]) / (axial[b] - axial[a]);
            ends[count++] = {mesh.vertices[a] + t * (mesh.vertices[b] - mesh.vertices[a]),
                             mesh.normals[a] + t * (mesh.normals[b] - mesh.normals[a])};
        }
        if (count != 2) continue;
        edges.append({ends[0], ends[1], QVector2D::dotProduct(ends[0].position.toVector2D(), across),
                      QVector2D::dotProduct(ends[1].position.toVector2D(), across)});
    }
    return edges;
}

QVector<SensorPoint> palmarRow(const QVector<SliceEdge> &edges, float pitch, bool staggered,
                              const QVector<ArrayFootprint> &patches)
{
    if (edges.isEmpty()) return {};
    float low = edges.front().acrossA, high = low;
    for (const auto &edge : edges) {
        low = std::min({low, edge.acrossA, edge.acrossB});
        high = std::max({high, edge.acrossA, edge.acrossB});
    }
    // Offset the intermediate rows by half a column while giving both row types the same density.
    const float span = high - low;
    const int columns = std::max(1, int(std::floor(span / pitch)));
    const float spacing = span / (columns + .5f);
    const float phase = staggered ? 1.f : .5f;
    QVector<SensorPoint> points;
    for (int column = 0; column < columns; ++column) {
        const float x = low + (column + phase) * spacing;
        float frontZ = -std::numeric_limits<float>::infinity();
        SensorPoint point;
        // The original arrays and the virtual grid both face the palm (+Z) in model space.
        for (const auto &edge : edges) {
            const float width = edge.acrossB - edge.acrossA;
            if (std::abs(width) < 1e-6f) continue;
            const float t = (x - edge.acrossA) / width;
            if (t < 0 || t > 1) continue;
            const float z = edge.a.position.z() + t * (edge.b.position.z() - edge.a.position.z());
            if (z <= frontZ) continue;
            frontZ = z;
            point = {edge.a.position + t * (edge.b.position - edge.a.position),
                     edge.a.normal + t * (edge.b.normal - edge.a.normal)};
        }
        if (!std::isfinite(frontZ)) continue;
        point.normal.normalize();
        // Omit steep side walls and the folds between fingers, beyond 60 degrees from the palm normal.
        if (point.normal.z() < .5f) continue;
        const auto xy = point.position.toVector2D();
        if (std::none_of(patches.begin(), patches.end(), [&](const auto &patch) { return patch.contains(xy); }))
            points.append(point);
    }
    return points;
}

FingerCoverage buildCoverage(Hand hand)
{
    FingerCoverage coverage;
    const auto &mesh = model(hand);
    if (!mesh.valid) return coverage;
    for (int finger = 0; finger < FingersPerHand; ++finger) {
        QVector<ArrayFootprint> patches;
        float totalLength = 0, totalWidth = 0;
        for (int i = 0; i < RegionsPerHand; ++i) {
            const auto &region = mesh.regions[i];
            if (int(region.finger) != finger) continue;
            const auto &p = region.points;
            const auto along = (p[PointsPerRegion - GridSide].position - p[0].position).toVector2D();
            const auto across = (p[GridSide - 1].position - p[0].position).toVector2D();
            patches.append({i, p[PointsPerRegion / 2].position.toVector2D(), along.normalized(), across.normalized(),
                            along.length(), across.length()});
            totalLength += along.length();
            totalWidth += across.length();
        }
        const auto axis = (patches.back().center - patches.front().center).normalized();
        const float mirror = hand == Hand::Left ? -1.f : 1.f;
        const QVector2D across(mirror * axis.y(), -mirror * axis.x());
        QVector<float> axial;
        axial.reserve(mesh.vertices.size());
        for (const auto &p : mesh.vertices) axial.append(QVector2D::dotProduct(p.toVector2D(), axis));
        QVector<qsizetype> faces;
        float low = std::numeric_limits<float>::max(), high = std::numeric_limits<float>::lowest();
        for (qsizetype face = 0; face < mesh.faceFingers.size(); ++face) {
            if (mesh.faceFingers[face] != fingerId(hand, Finger(finger))) continue;
            faces.append(face);
            for (int corner = 0; corner < 3; ++corner) {
                const float t = axial[mesh.indices[3 * face + corner]];
                low = std::min(low, t);
                high = std::max(high, t);
            }
        }
        if (faces.isEmpty()) continue;
        const float cells = float(patches.size() * (GridSide - 1));
        const int rows = std::max(1, qRound((high - low) / (totalLength / cells)));
        for (int row = 0; row < 2 * rows - 1; ++row) {
            const float t = low + (high - low) * (row + 1) / (2 * rows);
            const bool denseOnly = row % 2 != 0;
            auto points = palmarRow(slice(mesh, faces, axial, t, across), totalWidth / cells, denseOnly, patches);
            if (points.isEmpty()) continue;
            const auto centerAt = [&](int i) { return QVector2D::dotProduct(patches[i].center, axis); };
            int upper = 0;
            while (upper + 1 < patches.size() && t > centerAt(upper)) ++upper;
            const int lower = std::max(0, upper - 1);
            const float weight = upper == lower ? 0.f : std::clamp((t - centerAt(lower)) / (centerAt(upper) - centerAt(lower)), 0.f, 1.f);
            coverage[finger].append({std::move(points), patches[lower].region, patches[upper].region, weight, denseOnly});
        }
    }
    return coverage;
}

}

const FingerCoverage &fingerCoverage(Hand hand)
{
    if (hand == Hand::Left) {
        static const auto left = buildCoverage(Hand::Left);
        return left;
    }
    static const auto right = buildCoverage(Hand::Right);
    return right;
}

tactile::Force CoverageRow::pointForce(const tactile::Force &lowerSum, const tactile::Force &upperSum) const
{
    // Convert the interpolated array resultant to the same per-point scale as the 25 source readings.
    const auto component = [&](double a, double b) { return (a + upperWeight * (b - a)) / PointsPerRegion; };
    return {component(lowerSum.x, upperSum.x), component(lowerSum.y, upperSum.y), component(lowerSum.z, upperSum.z)};
}

}
