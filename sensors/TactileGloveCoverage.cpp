#include "TactileGloveModel.h"
#include "shared/TactileGlyphs.h"

#include <QVector2D>
#include <algorithm>
#include <cmath>
#include <optional>

namespace tactileGlove {
namespace {

constexpr int HalfGrid = FootprintSide / 2;
constexpr int HeatReach = 3; // Native pitches beyond the measured perimeter.
constexpr float RadiansPerDegree = .01745329252f;
constexpr float HeatHalfAngle = 87.f * RadiansPerDegree;
constexpr float HeatRim = 12.f * RadiansPerDegree;
constexpr float HeatEndFade = .65f; // Original row pitches.
// The simulated contact profile loses this many counts per native pitch.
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

// The heat field may extend across the outer thumb rim, independently of the visible point layout.
int lastBodyColumn(Finger finger) { return HalfGrid + (finger == Finger::Thumb ? 1 : 0); }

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
    float physicalStart, physicalEnd;
    int lastRow() const { return firstRow + FootprintSide - 1; }
};

// Map a surface coordinate to physical measurements for the heat field and the inter-patch dots.
// Cache addresses and geometric weights so each frame uses current, tared readings.
PressureSample pressureSample(const QVector<ArrayBand> &bands, float row, float column, bool fullHeatCoverage)
{
    const auto upper = std::lower_bound(bands.cbegin(), bands.cend(), row,
        [](const ArrayBand &band, float r) { return band.physicalEnd < r; });
    const ArrayBand *nearest = upper == bands.cend() ? &bands.back() : &*upper;
    const ArrayBand *opposite = nearest;
    float blend = 0, farFraction = 0, gapMidpointMargin = float(HeatReach);
    if (upper != bands.cbegin() && upper != bands.cend() && row < upper->physicalStart) {
        const auto &lower = *(upper - 1);
        const float fromLower = row - lower.physicalEnd, fromUpper = upper->physicalStart - row;
        nearest = fromLower <= fromUpper ? &lower : &*upper;
        opposite = fromLower <= fromUpper ? &*upper : &lower;
        // At the middle both sides meet at the weaker edge value, then distance attenuates it.
        farFraction = std::min(fromLower, fromUpper) / (fromLower + fromUpper);
        blend = smoothStep(2.f * farFraction);
        gapMidpointMargin = .5f * std::abs(fromLower - fromUpper);
    }
    const float localColumn = column + HalfGrid;
    PressureSample sample;
    sample.nearRegion = nearest->region;
    sample.farRegion = opposite->region;
    QVector2D nearOffset, farOffset;
    const auto weights = [&](const ArrayBand &band, PointWeights &out, QVector2D &offset) {
        return patchLayout(band.region).weightsAt({localColumn/(FootprintSide-1),
            (row-band.firstRow)/(FootprintSide-1)},out,true,&offset);
    };
    if (!weights(*nearest,sample.nearPoints,nearOffset)) {
        sample.opacity = 0;
        return sample;
    }
    if (nearest == opposite || !weights(*opposite,sample.farPoints,farOffset)) {
        sample.farRegion = sample.nearRegion;
        sample.farPoints = sample.nearPoints;
    }
    sample.between = blend;
    // Both dots and heat fade from the physical edge, including inset rows and tapered shoulders.
    nearOffset *= FootprintSide - 1;
    const float distance = nearOffset.length();
    sample.distanceLoss = LossPerPitch * distance;
    if (distance == 0 && nearest == opposite) return sample;
    sample.heatNearWeight = heatFalloff(distance);
    if (!fullHeatCoverage) {
        sample.heatNearWeight *= 1.f - blend;
        const float margin = std::min(HeatReach - std::abs(nearOffset.y()), gapMidpointMargin);
        sample.opacity = quint8(qRound(255 * smoothStep(margin / HeatEndFade)));
    } else if (nearest != opposite) {
        // Blend the two independent tails without adding a peak or borrowing the nearer edge's distance.
        const float mix = smoothStep(farFraction);
        sample.heatNearWeight *= 1.f - mix;
        sample.heatFarWeight = mix * heatFalloff(farOffset.length() * (FootprintSide - 1));
    }
    return sample;
}

struct FingerPad {
    QVector<PressureRow> rows;
    QVector<ArrayBand> bands;
};
struct PalmPad {
    QVector2D origin, u, v;
    float width, length;
};
struct HandLayout {
    std::array<PalmPad, 2> palms{};
    FingerCoverage nativeCoverage, standardCoverage;
    std::array<FingerPad, FingersPerHand> pads;
};

bool samplePadSurface(const FingerPad &pad, const Model &mesh, Finger finger, const QVector3D &surface,
                      bool fullCoverage, PressureSample &sample)
{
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
    if (depth <= 0 || endMargin <= 0) return false;
    float opacity = std::min(1.f, endMargin / HeatEndFade);
    // The straight interior is fully opaque. Only the curved cap and outer
    // angular rim need an inverse trigonometric evaluation.
    static const float innerSlope = std::tan(HeatHalfAngle - HeatRim);
    const float across = std::abs(lateral) * pitch;
    if (row > pad.bands.back().lastRow() || across > innerSlope * depth) {
        const float cap = std::clamp((row - pad.bands.back().lastRow()) / HeatReach, 0.f, 1.f);
        const float margin = HeatHalfAngle * std::sqrt(1.f - cap * cap) - std::atan2(across, depth);
        if (margin <= 0) return false;
        opacity = std::min(opacity, margin / HeatRim);
    }

    // Beyond the outer grid lane, include the drop down the curved finger wall.
    // Two pixels at the same XY but different heights must not inherit the same pressure.
    const int side = lateral > 0 ? 1 : 0;
    const float sign = side ? 1.f : -1.f;
    const auto rim = a.section.outerLanes[side] + t * (b.section.outerLanes[side] - a.section.outerLanes[side]);
    if (std::abs(lateral) * (rim.y() - axis.y()) > sign * (rim.x() - axis.x()) * depth)
        col = rim.x() + sign * std::hypot(col - rim.x(), (surface.z() - rim.y()) / pitch);

    sample = pressureSample(pad.bands, row, col, fullCoverage);
    // The curved rim correction can shift an exact edge taxel by a fraction of a column.
    // Preserve its native reading at the measured 3-D site, including the thumb's outermost row.
    const auto &region = mesh.regions[sample.nearRegion];
    for (int k=0; k<4; ++k) {
        const int i=sample.nearPoints.nodes[k];
        if (sample.nearPoints.weights[k]>.99f && (surface-region.points[i].position).lengthSquared()<1e-6f) {
            sample.nearPoints={{i},{1}};
            sample.heatNearWeight=1;
            sample.heatFarWeight=sample.between=sample.distanceLoss=0;
            break;
        }
    }
    sample.opacity = quint8(qRound(sample.opacity * smoothStep(opacity)));
    return sample.opacity > 0;
}

struct PatchEdgeRow {
    QVector2D first, last;
    int columns;
    float rowPitch;
    QVector2D center() const { return .5f * (first + last); }
    float columnPitch() const { return (last - first).length() / (columns - 1); }
};

PatchEdgeRow patchEdgeRow(const Region &region, bool distal, bool interpolated)
{
    const auto &layout = patchLayout(region.index);
    const int row = distal ? 0 : int(layout.rows.size()) - 1;
    const int columns = layout.rows[row];
    const int first = distal ? 0 : layout.nativeCount - columns;
    const int adjacentColumns = layout.rows[distal ? 1 : row - 1];
    const int adjacent = distal ? columns : first - adjacentColumns;
    const auto xy = [&](int i) { return region.points[i].position.toVector2D(); };
    PatchEdgeRow edge{xy(first), xy(first + columns - 1), columns, 0};
    const auto adjacentCenter = .5f * (xy(adjacent) + xy(adjacent + adjacentColumns - 1));
    edge.rowPitch = (edge.center() - adjacentCenter).length();
    if (interpolated) {
        // Match the edge row and its nearest display row, including the thumb's staggered rows.
        const float edgeY = layout.sites[first].uv.y();
        const float nativeStep = std::abs(layout.sites[adjacent].uv.y() - edgeY);
        float standardStep = nativeStep;
        for (qsizetype i = layout.nativeCount; i < layout.sites.size(); ++i) {
            const float distance = std::abs(layout.sites[i].uv.y() - edgeY);
            if (distance < 1e-5f)
                ++edge.columns;
            else
                standardStep = std::min(standardStep, distance);
        }
        edge.rowPitch *= standardStep / nativeStep;
    }
    return edge;
}

void appendGapDots(QVector<CoveragePoint> &dots, const FingerPad &pad, Hand hand, const Model &mesh,
                   const QVector<qsizetype> &faces, const Region &lower, const Region &upper, bool interpolated)
{
    const auto a = patchEdgeRow(lower, true, interpolated), b = patchEdgeRow(upper, false, interpolated);
    const float gap = (b.center() - a.center()).length();
    const float meanPitch = .5f * (a.rowPitch + b.rowPitch);
    const int intervals = std::max(1, qRound(gap / meanPitch));
    for (int row = 1; row < intervals; ++row) {
        const float f = float(row) / intervals;
        // Grade the row spacing between the two display pitches, keeping both endpoints on the patches.
        const float t = f * (a.rowPitch + .5f * f * (b.rowPitch - a.rowPitch)) / meanPitch;
        const float upperWeight = smoothStep(t);
        const auto first = (1-t)*a.first + t*b.first;
        const auto last = (1-t)*a.last + t*b.last;
        const float pitch = (1-t)*a.columnPitch() + t*b.columnPitch();
        const int columns = std::clamp(1 + qRound((last-first).length() / pitch),
                                       std::min(a.columns,b.columns), std::max(a.columns,b.columns));
        const GridRow section{.5f*(first+last), (last-first)/(FootprintSide-1)};
        const auto edges = slice(mesh, faces, section);
        for (int col = 0; col < columns; ++col) {
            const float u = float(col) / (columns-1);
            auto point = frontAtColumn(edges, (u-.5f) * (FootprintSide-1));
            if (!point) continue;
            point->normal.normalize();
            PressureSample sample;
            if (point->normal.z() >= .5f && samplePadSurface(pad, mesh, lower.finger, point->position, true, sample)
                && std::min(sample.nearRegion, sample.farRegion) == lower.index
                && std::max(sample.nearRegion, sample.farRegion) == upper.index) {
                const auto basis = surfaceTangents(hand, section.columnStep, point->normal);
                dots.append({*point, sample, basis, sample.farRegion == upper.index ? upperWeight : 1.f - upperWeight});
            }
        }
    }
}

HandLayout buildLayout(Hand hand)
{
    HandLayout layout;
    const auto &mesh = model(hand);
    if (!mesh.valid) return layout;
    for (int r : {ThumbPalm, LittlePalm}) {
        const auto &p = mesh.regions[r].footprint;
        const auto base = p.front().position;
        const auto across = (p[FootprintSide - 1].position - base).toVector2D();
        const auto along = (p[FootprintNodes - FootprintSide].position - base).toVector2D();
        layout.palms[r - ThumbPalm] = {base.toVector2D(), across / across.lengthSquared(),
                                      along / along.lengthSquared(), across.length(), along.length()};
    }
    for (int finger = 0; finger < FingersPerHand; ++finger) {
        QVector<ArrayGrid> patches;
        for (int i = 0; i < FingerRegions; ++i) {
            const auto &region = mesh.regions[i];
            if (int(region.finger) != finger) continue;
            const auto &p = region.footprint;
            const auto along = (p[FootprintNodes - FootprintSide].position - p[0].position).toVector2D();
            const auto across = (p[FootprintSide - 1].position - p[0].position).toVector2D();
            patches.append({i, p[FootprintNodes / 2].position.toVector2D(), along / (FootprintSide - 1), across / (FootprintSide - 1)});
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
            if (row.region >= 0 && row.nativeRow == 0) {
                const auto &patch = patchLayout(row.region);
                const float start = r + (FootprintSide - 1) * patch.sites[patch.nativeCount - 1].uv.y();
                const float end = r + (FootprintSide - 1) * patch.sites.front().uv.y();
                pad.bands.append({row.region, int(r), start, end});
            }
        }
        const auto appendSection = [&](const GridRow &row, const QVector<SliceEdge> &edges) {
            const auto section = palmSection(edges, digit, pad.rows.isEmpty() ? PalmSection{} : pad.rows.back().section);
            QVector2D normal(-row.columnStep.y(), row.columnStep.x());
            if (QVector2D::dotProduct(normal, axis) < 0) normal = -normal;
            pad.rows.append({row.center, normal.normalized(), row.columnStep / row.columnStep.lengthSquared(),
                             row.columnStep.length(), section});
        };
        for (qsizetype r = 0; r < rows.size(); ++r) {
            const auto &row = rows[r];
            if (r > 0) {
                const auto &previous = rows[r - 1];
                const GridRow mid{.5f * (previous.center + row.center), .5f * (previous.columnStep + row.columnStep)};
                appendSection(mid, slice(mesh, faces, mid));
            }
            appendSection(row, slice(mesh, faces, row));
        }
        for (qsizetype i = 1; i < patches.size(); ++i) {
            const auto &lower = mesh.regions[patches[i - 1].region];
            const auto &upper = mesh.regions[patches[i].region];
            appendGapDots(layout.nativeCoverage[finger], pad, hand, mesh, faces, lower, upper, false);
            appendGapDots(layout.standardCoverage[finger], pad, hand, mesh, faces, lower, upper, true);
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

template<typename ReadZ>
float weightedNormal(const PointWeights &points, ReadZ readZ)
{
    float sum = 0;
    for (int i = 0; i < 4; ++i)
        sum += points.weights[i] * readZ(points.nodes[i]);
    return sum;
}

}

const FingerCoverage &fingerCoverage(Hand hand, bool interpolated)
{
    const auto &layout = handLayout(hand);
    return interpolated ? layout.standardCoverage : layout.nativeCoverage;
}

tactile::Force CoveragePoint::measuredForce(const ArrayReadings &nearValues, const ArrayReadings *farValues) const
{
    const auto a = sample.nearPoints.apply(nearValues);
    const auto b = farValues ? sample.farPoints.apply(*farValues) : tactile::Force{};
    // Without a matched reply, fade from the available edge to zero at the middle of the gap.
    const double weight = farValues ? farWeight : sample.between;
    return {a.x + weight * (b.x - a.x), a.y + weight * (b.y - a.y), a.z + weight * (b.z - a.z)};
}

bool locatePressureSample(Hand hand, Finger finger, const QVector3D &surface, bool fullCoverage, PressureSample &sample)
{
    const auto &layout = handLayout(hand);
    if (finger != Finger::Palm)
        return samplePadSurface(layout.pads[int(finger)], model(hand), finger, surface, fullCoverage, sample);

    // The pads are independent even with full-finger coverage enabled. Project
    // the visible palm surface into each rotated footprint, with a short soft rim.
    if (surface.z() <= 0) return false;
    constexpr float rimMm = 4.5f;
    for (int r : {ThumbPalm, LittlePalm}) {
        const auto &pad = layout.palms[r - ThumbPalm];
        const auto delta = surface.toVector2D() - pad.origin;
        const QVector2D uv(QVector2D::dotProduct(delta, pad.u), QVector2D::dotProduct(delta, pad.v));
        const float dx = (std::abs(uv.x() - .5f) - .5f) * pad.width;
        const float dy = (std::abs(uv.y() - .5f) - .5f) * pad.length;
        if (dx >= rimMm || dy >= rimMm) continue;
        // Fade in millimetres outside the outermost taxels, rounding the pad corners.
        constexpr float radius = 1.5f;
        const float distance = std::hypot(std::max(0.f, dx + radius), std::max(0.f, dy + radius)) - radius;
        if (distance >= rimMm) continue;
        sample = {};
        if (!patchLayout(r).weightsAt(uv, sample.nearPoints, true)) continue;
        sample.nearRegion = sample.farRegion = r;
        sample.opacity = quint8(qRound(255 * smoothStep(1 - distance / rimMm)));
        return true;
    }
    return false;
}

float PressureSample::heatValue(const HandNormalReadings &z) const
{
    return heatNearWeight * weightedNormal(nearPoints, [&](int i) { return z[nearRegion * WireSlots + i]; })
         + heatFarWeight * weightedNormal(farPoints, [&](int i) { return z[farRegion * WireSlots + i]; });
}

float PressureSample::heatValue(const ArrayReadings &nearValues, const ArrayReadings *farValues) const
{
    const float local = heatNearWeight * weightedNormal(nearPoints, [&](int i) { return float(nearValues[i].z); });
    if (!farValues) return local * (1.f - between);
    if (heatFarWeight == 0) return local;
    return local + heatFarWeight * weightedNormal(farPoints, [&](int i) { return float((*farValues)[i].z); });
}

tactile::Force PressureSample::force(Hand hand, const Readings &readings) const
{
    return force(readings[arrayIndex(hand,nearRegion)], &readings[arrayIndex(hand,farRegion)]);
}

tactile::Force PressureSample::force(const ArrayReadings &nearValues, const ArrayReadings *farValues) const
{
    const auto a = nearPoints.apply(nearValues);
    if (distanceLoss < .001f) return a;
    const auto b = farValues ? farPoints.apply(*farValues) : tactile::Force{};
    const auto extend = [&](double nearValue, double farValue) {
        const double shared = std::clamp(farValue,std::min(0.,nearValue),std::max(0.,nearValue));
        const double value = nearValue + between*(shared-nearValue);
        return std::copysign(std::max(0.,std::min(std::abs(value),double(tactileGlyphs::PressureColorMaximum))-distanceLoss),value);
    };
    return {extend(a.x,b.x),extend(a.y,b.y),extend(a.z,b.z)};
}
}
