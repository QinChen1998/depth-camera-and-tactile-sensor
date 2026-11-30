#include "TactileGloveModel.h"
#include "TactileGlyphs.h"

#include <QVector2D>
#include <algorithm>
#include <cmath>
#include <optional>

namespace tactileGlove {
namespace {

constexpr int HalfGrid = GridSide / 2;
constexpr int TipCapRows = 2;
constexpr int HeatReach = 3; // Native pitches beyond the measured perimeter.
constexpr float EdgeMargin = .40f; // Margin for the rounded dot lattice, in native column pitches.
constexpr float RadiansPerDegree = .01745329252f;
constexpr float HeatHalfAngle = 87.f * RadiansPerDegree;
constexpr float HeatRim = 12.f * RadiansPerDegree;
constexpr float HeatEndFade = .65f; // Original row pitches.
// Virtual measurement dots retain their count-based attenuation.
constexpr float LossPerPitch = float(tactileGlyphs::PressureColorMaximum) / 4.f;

float smoothStep(float t)
{
    t = std::clamp(t, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

float heatFalloff(float distance)
{
    const float t = std::min(distance / HeatReach, 1.f);
    // Scale each edge's own pressure. The tail reaches zero with zero slope.
    return (1.f - t) * (1.f - t) * (1.f + .5f * t);
}

// In the common array frame the thumb's sixth column is on the positive side, mirrored with the hand.
int lastBodyColumn(Finger finger) { return HalfGrid + (finger == Finger::Thumb ? 1 : 0); }

float padMargin(Finger finger, float rowsFromTipEdge, float column)
{
    const float left = -HalfGrid - EdgeMargin;
    float right = lastBodyColumn(finger) + EdgeMargin;
    if (finger == Finger::Thumb) {
        // Bring the sixth lane in smoothly over the distal half of the last physical array.
        const float t = std::clamp(1.f + rowsFromTipEdge / HalfGrid, 0.f, 1.f);
        right -= t * t * (3.f - 2.f * t);
    }
    const float halfWidth = .5f * (right - left);
    const float across = column - .5f * (left + right);
    if (rowsFromTipEdge <= 0) return halfWidth - std::abs(across);
    // An elliptic cap closes the same column band beyond its last measured row.
    return halfWidth - std::hypot(across, halfWidth * rowsFromTipEdge / TipCapRows);
}

struct GridRow {
    QVector2D center, columnStep;
    int region = -1, nativeRow = -1;
};

struct ArrayGrid {
    int region;
    QVector2D center, rowStep, columnStep;

    GridRow row(int offset) const {
        return {center + offset * rowStep, columnStep, std::abs(offset) <= HalfGrid ? region : -1, offset + HalfGrid};
    }
};

QVector<GridRow> nativeRows(const QVector<ArrayGrid> &patches)
{
    QVector<GridRow> rows;
    for (int i = HeatReach; i > 0; --i) rows.append(patches.front().row(-HalfGrid - i));
    for (qsizetype i = 0; i < patches.size(); ++i) {
        const auto &grid = patches[i];
        if (i > 0) {
            const auto &previous = patches[i - 1];
            const auto a = previous.row(HalfGrid), b = grid.row(-HalfGrid);
            const float pitch = .5f * (previous.rowStep.length() + grid.rowStep.length());
            const int steps = std::max(1, qRound((b.center - a.center).length() / pitch));
            // Hermite interpolation joins corresponding columns with the row pitch and heading of each array.
            for (int j = 1; j < steps; ++j) {
                const float t = float(j) / steps;
                const float blend = t * t * (3 - 2 * t);
                const auto tangent = steps * t * (1 - t) * ((1 - t) * previous.rowStep - t * grid.rowStep);
                rows.append({a.center + blend * (b.center - a.center) + tangent,
                             a.columnStep + blend * (b.columnStep - a.columnStep)});
            }
        }
        for (int r = -HalfGrid; r <= HalfGrid; ++r) rows.append(grid.row(r));
    }
    for (int i = 1; i <= HeatReach; ++i) rows.append(patches.back().row(HalfGrid + i));
    return rows;
}

struct SliceEdge {
    SensorPoint a, b;
    float columnA, columnB;
};

// Intersect the labelled surface with a vertical plane through this grid row.
// Along that intersection, column coordinates continue the measured grid.
QVector<SliceEdge> slice(const Model &mesh, const QVector<qsizetype> &faces, const GridRow &row)
{
    const QVector2D planeNormal(-row.columnStep.y(), row.columnStep.x());
    const auto columnAxis = row.columnStep / row.columnStep.lengthSquared();
    QVector<SliceEdge> edges;
    for (auto face : faces) {
        const auto *ids = mesh.indices.constData() + face * 3;
        float distance[3];
        for (int i = 0; i < 3; ++i)
            distance[i] = QVector2D::dotProduct(mesh.vertices[ids[i]].toVector2D() - row.center, planeNormal);
        SensorPoint ends[2];
        int count = 0;
        for (int i = 0; i < 3; ++i) {
            const int next = (i + 1) % 3;
            if ((distance[i] < 0) == (distance[next] < 0)) continue;
            const auto a = ids[i], b = ids[next];
            const float t = distance[i] / (distance[i] - distance[next]);
            ends[count++] = {mesh.vertices[a] + t * (mesh.vertices[b] - mesh.vertices[a]),
                             mesh.normals[a] + t * (mesh.normals[b] - mesh.normals[a])};
        }
        if (count != 2) continue;
        edges.append({ends[0], ends[1], QVector2D::dotProduct(ends[0].position.toVector2D() - row.center, columnAxis),
                      QVector2D::dotProduct(ends[1].position.toVector2D() - row.center, columnAxis)});
    }
    return edges;
}

struct ColumnPoint {
    int lane; // Zero is the first measured column. Odd lanes are transverse midpoints.
    SensorPoint surface;
    float column() const { return .5f * lane - HalfGrid; }
};

std::optional<SensorPoint> frontAtColumn(const QVector<SliceEdge> &edges, float column)
{
    std::optional<SensorPoint> front;
    for (const auto &edge : edges) {
        const float width = edge.columnB - edge.columnA;
        if (std::abs(width) < 1e-6f) continue;
        const float t = (column - edge.columnA) / width;
        if (t < 0 || t > 1) continue;
        const auto position = edge.a.position + t * (edge.b.position - edge.a.position);
        if (!front || position.z() > front->position.z())
            front = SensorPoint{position, edge.a.normal + t * (edge.b.normal - edge.a.normal)};
    }
    return front;
}

QVector<ColumnPoint> palmarSites(const QVector<SliceEdge> &edges, Finger finger, float rowsFromTipEdge)
{
    if (edges.isEmpty()) return {};
    QVector<ColumnPoint> points;
    for (int lane = 0; lane <= 2 * (lastBodyColumn(finger) + HalfGrid); ++lane) {
        const float column = .5f * lane - HalfGrid;
        if (padMargin(finger, rowsFromTipEdge, column) <= 0) continue;
        auto point = frontAtColumn(edges, column);
        if (!point) continue;
        point->normal.normalize();
        // Dots stay on the regular palm grid. The continuous heat layer wraps farther around the sides.
        if (point->normal.z() >= .5f) points.append({lane, *point});
    }
    return points;
}

// Coordinates in the cut plane are (column in grid pitches, Z in model millimetres).
struct PalmSection {
    QVector2D axis;
    std::array<QVector2D, 2> outerLanes;
};

PalmSection palmSection(const QVector<SliceEdge> &edges, Finger finger, const PalmSection &previous)
{
    if (edges.isEmpty()) return previous; // The last cap row can lie beyond the mesh.
    float minCol = edges.front().columnA, maxCol = minCol;
    float minZ = edges.front().a.position.z(), maxZ = minZ;
    for (const auto &edge : edges) {
        minCol = std::min({minCol, edge.columnA, edge.columnB});
        maxCol = std::max({maxCol, edge.columnA, edge.columnB});
        minZ = std::min({minZ, edge.a.position.z(), edge.b.position.z()});
        maxZ = std::max({maxZ, edge.a.position.z(), edge.b.position.z()});
    }
    PalmSection section;
    section.axis = {.5f * (minCol + maxCol), .5f * (minZ + maxZ)};
    for (int side = 0; side < 2; ++side) {
        const float c = std::clamp(float(side ? lastBodyColumn(finger) : -HalfGrid), minCol, maxCol);
        const auto front = frontAtColumn(edges, c);
        section.outerLanes[side] = {c, front ? front->position.z() : section.axis.y()};
    }
    return section;
}

struct PressureRow {
    QVector2D center, normal, columnsPerMm;
    float pitch;
    PalmSection section;

    float distance(const QVector2D &xy) const { return QVector2D::dotProduct(xy - center, normal); }
    float column(const QVector2D &xy) const { return QVector2D::dotProduct(xy - center, columnsPerMm); }
};

struct ArrayBand {
    int region, firstRow;
    int lastRow() const { return firstRow + GridSide - 1; }
    quint16 node(int row, int column) const { return quint16(region * PointsPerRegion + row * GridSide + column); }
};

// Work in the same longitudinal rows and transverse columns as the dot layout.
// Cache only measured addresses and geometric weights, so each frame uses current, tared readings.
PressureSample pressureSample(const QVector<ArrayBand> &bands, float row, float column, bool fullHeatCoverage)
{
    const auto upper = std::lower_bound(bands.cbegin(), bands.cend(), row,
        [](const ArrayBand &band, float r) { return band.lastRow() < r; });
    const ArrayBand *nearest = upper == bands.cend() ? &bands.back() : &*upper;
    const ArrayBand *opposite = nearest;
    float blend = 0, farFraction = 0, gapMidpointMargin = float(HeatReach);
    if (upper != bands.cbegin() && upper != bands.cend() && row < upper->firstRow) {
        const auto &lower = *(upper - 1);
        const float fromLower = row - lower.lastRow(), fromUpper = upper->firstRow - row;
        nearest = fromLower <= fromUpper ? &lower : &*upper;
        opposite = fromLower <= fromUpper ? &*upper : &lower;
        // At the middle both sides meet at the weaker edge value, then distance attenuates it.
        farFraction = std::min(fromLower, fromUpper) / (fromLower + fromUpper);
        blend = smoothStep(2.f * farFraction);
        gapMidpointMargin = .5f * std::abs(fromLower - fromUpper);
    }
    const float localRow = row - nearest->firstRow, localColumn = column + HalfGrid;
    const float r = std::clamp(localRow, 0.f, float(GridSide - 1));
    const float c = std::clamp(localColumn, 0.f, float(GridSide - 1));
    const int r0 = std::min(int(r), GridSide - 2), c0 = std::min(int(c), GridSide - 2);
    const float dr = localRow - r, dc = localColumn - c;
    PressureSample sample;
    if (dr == 0 && dc == 0) {
        sample = {{nearest->node(r0, c0), nearest->node(r0, c0 + 1),
                   nearest->node(r0 + 1, c0), nearest->node(r0 + 1, c0 + 1)}, c - c0, r - r0, 0};
        sample.heatNearWeight = 1.f - sample.between;
        sample.heatFarWeight = sample.between;
        return sample;
    }
    const float distance = std::hypot(dr, dc);
    const float loss = LossPerPitch * distance;
    if (dr == 0) {
        // The thumb's outer lane and the side margin sample the adjacent physical column.
        const auto a = nearest->node(r0, int(c)), b = nearest->node(r0 + 1, int(c));
        const float t = r - r0;
        sample = {{a, b, a, b}, t, 0, loss, std::min(t, 1.f - t) * std::min(2.f * std::abs(dc), 1.f)};
    } else {
        const int nearRow = int(r);
        const int farRow = nearest == opposite ? nearRow : GridSide - 1 - nearRow;
        const float t = c - c0;
        sample = {{nearest->node(nearRow, c0), nearest->node(nearRow, c0 + 1),
                   opposite->node(farRow, c0), opposite->node(farRow, c0 + 1)}, t, blend, loss,
                  std::min(t, 1.f - t) * std::min(2.f * std::abs(dr), 1.f)};
    }
    sample.heatNearWeight = heatFalloff(distance);
    if (!fullHeatCoverage) {
        sample.heatNearWeight *= 1.f - blend;
        const float margin = std::min(HeatReach - std::abs(dr), gapMidpointMargin);
        sample.opacity = quint8(qRound(255 * smoothStep(margin / HeatEndFade)));
    } else if (nearest != opposite) {
        // Blend the two independent tails without adding a peak or borrowing the nearer edge's distance.
        const float farRow = nearest->firstRow < opposite->firstRow ? opposite->firstRow : opposite->lastRow();
        const float mix = smoothStep(farFraction);
        sample.heatNearWeight *= 1.f - mix;
        sample.heatFarWeight = mix * heatFalloff(std::hypot(row - farRow, dc));
    }
    return sample;
}

struct FingerPad {
    QVector<PressureRow> rows;
    QVector<ArrayBand> bands;
};
struct HandLayout {
    FingerCoverage coverage;
    std::array<FingerPad, FingersPerHand> pads;
};

HandLayout buildLayout(Hand hand)
{
    HandLayout layout;
    auto &coverage = layout.coverage;
    const auto &mesh = model(hand);
    if (!mesh.valid) return layout;
    for (int finger = 0; finger < FingersPerHand; ++finger) {
        QVector<ArrayGrid> patches;
        for (int i = 0; i < RegionsPerHand; ++i) {
            const auto &region = mesh.regions[i];
            if (int(region.finger) != finger) continue;
            const auto &p = region.points;
            const auto along = (p[PointsPerRegion - GridSide].position - p[0].position).toVector2D();
            const auto across = (p[GridSide - 1].position - p[0].position).toVector2D();
            patches.append({i, p[PointsPerRegion / 2].position.toVector2D(), along / (GridSide - 1), across / (GridSide - 1)});
        }
        if (patches.isEmpty()) continue;
        const auto axis = (patches.back().center - patches.front().center).normalized();
        QVector<qsizetype> faces;
        for (qsizetype face = 0; face < mesh.faceFingers.size(); ++face) {
            if (mesh.faceFingers[face] == fingerId(hand, Finger(finger))) faces.append(face);
        }
        if (faces.isEmpty()) continue;
        const auto digit = Finger(finger);
        const auto rows = nativeRows(patches);
        auto &pad = layout.pads[finger];
        for (qsizetype r = 0; r < rows.size(); ++r) {
            const auto &row = rows[r];
            if (row.region >= 0 && row.nativeRow == 0) pad.bands.append({row.region, int(r)});
        }
        const auto appendSite = [&](const ColumnPoint &site, float r, bool denseOnly) {
            if (r < pad.bands.front().firstRow || r > pad.bands.back().lastRow() + TipCapRows) return;
            const auto sample = pressureSample(pad.bands, r, site.column(), true);
            if (sample.distanceLoss > 0) coverage[finger].append({site.surface, sample, denseOnly});
        };
        const auto appendSection = [&](const GridRow &row, const QVector<SliceEdge> &edges) {
            const auto section = palmSection(edges, digit, pad.rows.isEmpty() ? PalmSection{} : pad.rows.back().section);
            QVector2D normal(-row.columnStep.y(), row.columnStep.x());
            if (QVector2D::dotProduct(normal, axis) < 0) normal = -normal;
            pad.rows.append({row.center, normal.normalized(), row.columnStep / row.columnStep.lengthSquared(),
                             row.columnStep.length(), section});
        };
        std::array<bool, StandardGridSide + 2> previousSites{};
        for (qsizetype r = 0; r < rows.size(); ++r) {
            const auto &row = rows[r];
            const float rowsFromTipEdge = float(r - pad.bands.back().lastRow());
            const auto edges = slice(mesh, faces, row);
            const auto sites = palmarSites(edges, digit, rowsFromTipEdge);
            std::array<bool, StandardGridSide + 2> currentSites{};
            if (row.region >= 0) std::fill_n(currentSites.begin(), StandardGridSide, true);
            for (const auto &site : sites)
                if (site.lane % 2 == 0) currentSites[site.lane] = true;
            for (const auto &site : sites) {
                const bool midpoint = site.lane % 2 != 0;
                if (midpoint && !(currentSites[site.lane - 1] && currentSites[site.lane + 1])) continue;
                currentSites[site.lane] = true;
                appendSite(site, float(r), midpoint);
            }
            if (r > 0) {
                const auto &previous = rows[r - 1];
                const GridRow mid{.5f * (previous.center + row.center), .5f * (previous.columnStep + row.columnStep)};
                const auto middleCut = slice(mesh, faces, mid);
                appendSection(mid, middleCut);
                for (const auto &site : palmarSites(middleCut, digit, rowsFromTipEdge - .5f)) {
                    if (previousSites[site.lane] && currentSites[site.lane])
                        appendSite(site, float(r) - .5f, true);
                }
            }
            appendSection(row, edges);
            previousSites = currentSites;
        }
    }
    return layout;
}

const HandLayout &handLayout(Hand hand)
{
    if (hand == Hand::Left) {
        static const auto left = buildLayout(Hand::Left);
        return left;
    }
    static const auto right = buildLayout(Hand::Right);
    return right;
}

}

const FingerCoverage &fingerCoverage(Hand hand) { return handLayout(hand).coverage; }

bool locatePressureSample(Hand hand, Finger finger, const QVector3D &surface, bool fullCoverage, PressureSample &sample)
{
    const auto &pad = handLayout(hand).pads[int(finger)];
    const auto &rows = pad.rows;
    const auto xy = surface.toVector2D();
    // Row normals point toward the tip. Within the finger the cross-sections are ordered and do not intersect.
    const auto upper = std::partition_point(rows.cbegin(), rows.cend(), [&](const PressureRow &r) { return r.distance(xy) >= 0; });
    if (upper == rows.cbegin() || upper == rows.cend()) return false;
    const auto &a = *(upper - 1), &b = *upper;
    const float fromA = a.distance(xy);
    const float t = fromA / (fromA - b.distance(xy));
    const float ca = a.column(xy);
    float col = ca + t * (b.column(xy) - ca);
    const float row = .5f * (float(upper - rows.cbegin() - 1) + t);
    const float beyondColumns = std::max({0.f, -HalfGrid - col, col - lastBodyColumn(finger)});
    const float rootInset = .55f * std::min(beyondColumns, 2.f);
    const float endMargin = std::min(row - rootInset, pad.bands.back().lastRow() + HeatReach - row);

    const auto axis = a.section.axis + t * (b.section.axis - a.section.axis);
    const float pitch = a.pitch + t * (b.pitch - a.pitch);
    const float lateral = col - axis.x(), depth = surface.z() - axis.y();
    const float angle = std::atan2(std::abs(lateral) * pitch, depth);
    const float cap = std::clamp((row - pad.bands.back().lastRow()) / HeatReach, 0.f, 1.f);
    const float margin = HeatHalfAngle * std::sqrt(1.f - cap * cap) - angle;
    const float opacity = std::clamp(std::min(margin / HeatRim, endMargin / HeatEndFade), 0.f, 1.f);
    if (opacity <= 0) return false;

    // Beyond the outer grid lane, include the drop down the curved finger wall.
    // Two pixels at the same XY but different heights must not inherit the same pressure.
    const int side = lateral > 0 ? 1 : 0;
    const float sign = side ? 1.f : -1.f;
    const auto rim = a.section.outerLanes[side] + t * (b.section.outerLanes[side] - a.section.outerLanes[side]);
    if (std::abs(lateral) * (rim.y() - axis.y()) > sign * (rim.x() - axis.x()) * depth)
        col = rim.x() + sign * std::hypot(col - rim.x(), (surface.z() - rim.y()) / pitch);

    sample = pressureSample(pad.bands, row, col, fullCoverage);
    sample.opacity = quint8(qRound(sample.opacity * smoothStep(opacity)));
    return sample.opacity > 0;
}

float PressureSample::heatValue(const HandNormalReadings &z) const
{
    const auto &[a, b, c, d] = nodes;
    return heatNearWeight * (z[a] + across * (z[b] - z[a])) + heatFarWeight * (z[c] + across * (z[d] - z[c]));
}

float PressureSample::value(float a, float b, float c, float d) const
{
    const float nearEdge = a + across * (b - a);
    const float farEdge = c + across * (d - c);
    if (distanceLoss == 0) return nearEdge + between * (farEdge - nearEdge);
    // Only the component shared in sign and magnitude can meet the other side.
    // A remote hard press therefore cannot brighten the side of a weak or unloaded taxel.
    const float shared = std::clamp(farEdge, std::min(0.f, nearEdge), std::max(0.f, nearEdge));
    const float source = nearEdge + between * (shared - nearEdge);
    constexpr float maximum = float(tactileGlyphs::PressureColorMaximum);
    float remaining = std::max(0.f, std::min(std::abs(source), maximum) - distanceLoss);
    if (remaining > 0 && edgeMidpointWeight > 0) {
        const float local = std::max(0.f, std::abs(nearEdge) - edgeMidpointWeight * std::abs(b - a));
        const float remote = std::max(0.f, std::abs(farEdge) - edgeMidpointWeight * std::abs(d - c));
        const float limit = local + between * (std::min(local, remote) - local);
        // Side-wall points extend a single measured column. Between patches, limit the
        // already attenuated profile so ordinary contact contours stay smooth across half-columns.
        const bool followsSideColumn = nodes[1] == nodes[0] + GridSide;
        const float ceiling = followsSideColumn ? limit - distanceLoss : limit * (1.f - distanceLoss / maximum);
        remaining = std::min(remaining, std::max(0.f, ceiling));
    }
    return std::copysign(remaining, source);
}

tactile::Force PressureSample::force(Hand hand, const Readings &readings) const
{
    const auto taxel = [&](int n) -> const tactile::Force & {
        return readings[arrayIndex(hand, n / PointsPerRegion)][n % PointsPerRegion];
    };
    const auto &a = taxel(nodes[0]), &b = taxel(nodes[1]), &c = taxel(nodes[2]), &d = taxel(nodes[3]);
    return {value(float(a.x), float(b.x), float(c.x), float(d.x)), value(float(a.y), float(b.y), float(c.y), float(d.y)),
            value(float(a.z), float(b.z), float(c.z), float(d.z))};
}

}
