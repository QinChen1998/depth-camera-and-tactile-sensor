#include "TactileGloveLayout.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <qt_windows.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace tactileGlove {
namespace {
float cross(QVector2D a, QVector2D b)
{
    return a.x() * b.y() - a.y() * b.x();
}

// Use the pinned SDK's physical sites and standard interpolation weights for fingers.
PatchLayout makeLayout(const QJsonObject &region)
{
    PatchLayout result;
    QVector<int> start;
    for (const auto &width : region["row_widths"].toArray()) {
        start.append(result.nativeCount);
        result.rows.append(width.toInt());
        result.nativeCount += width.toInt();
    }
    const auto &rows = result.rows;
    if (rows.size() < 2 || result.nativeCount != region["physical_count"].toInt() ||
        result.nativeCount < 1 || result.nativeCount > WireSlots) qFatal("Invalid glove SDK geometry");
    for (const auto &value : region["points"].toArray()) {
        const auto point = value.toObject();
        const auto uv = point["uv"].toArray();
        const auto taps = point["sources"].toArray();
        if (uv.size() != 2 || taps.isEmpty() || taps.size() > 4 ||
            point["point_id"].toString() != result.label(result.sites.size())) qFatal("Invalid glove SDK site");
        PointWeights weights;
        for (int j = 0; j < taps.size(); ++j) {
            const auto tap = taps[j].toObject();
            const int id = tap["physical_point"].toInt() - 1;
            if (id < 0 || id >= result.nativeCount) qFatal("Invalid glove SDK source");
            weights.nodes[j] = id;
            weights.weights[j] = float(tap["weight"].toDouble());
        }
        result.sites.append({{float(uv[0].toDouble()), float(uv[1].toDouble())}, weights});
    }
    if (result.sites.size() < result.nativeCount || result.sites.size() != region["standard_count"].toInt())
        qFatal("Incomplete glove SDK geometry");
    for (int i = 1; i < result.nativeCount; ++i)
        if ((result.sites[i].uv - QVector2D(.5f, .5f)).lengthSquared() <
            (result.sites[result.referencePoint].uv - QVector2D(.5f, .5f)).lengthSquared())
            result.referencePoint = i;
    if (rows.size() == 2) return result;
    for (int r = 0; r + 1 < rows.size(); ++r) {
        result.firstFace.append(result.faces.size());
        int a = start[r], b = start[r + 1];
        const auto triangle = [&](int x, int y, int z) { result.faces.append({{x, y, z, z}, 3}); };
        if (rows[r] == 2) {
            triangle(a, b, b + 1);
            // The distal P pair bounds the top edge of a continuous trapezoid.
            result.faces.append({{a, a + 1, b + 2, b + 1}, 4});
            triangle(a + 1, b + 2, b + 3);
        } else if (rows[r] == rows[r + 1]) {
            for (int c = 0; c + 1 < rows[r]; ++c)
                result.faces.append({{a + c, a + c + 1, b + c + 1, b + c}, 4});
        } else {
            const int endA = a + rows[r] - 1, endB = b + rows[r + 1] - 1;
            while (a < endA || b < endB) {
                if (b == endB || (a < endA && result.sites[a + 1].uv.x() <= result.sites[b + 1].uv.x())) {
                    triangle(a, a + 1, b);
                    ++a;
                } else {
                    triangle(a, b, b + 1);
                    ++b;
                }
            }
        }
    }
    result.firstFace.append(result.faces.size());
    std::map<std::pair<int,int>,int> edges;
    for (const auto &face : result.faces)
        for (int k = 0; k < face.size; ++k)
            ++edges[std::minmax(face.nodes[k], face.nodes[(k + 1) % face.size])];
    for (const auto &[ids, count] : edges) {
        if (count!=1) continue;
        const auto [a,b]=ids;
        const auto startPoint=result.sites[a].uv;
        const auto direction=result.sites[b].uv-startPoint;
        result.perimeter.append({a,b,startPoint,direction,1.f/direction.lengthSquared()});
    }
    return result;
}

PointWeights gridWeights(int width, int height, float col, float row)
{
    const int r = std::min(height - 2, int(row)), c = std::min(width - 2, int(col));
    const int i = r * width + c;
    const float x = col - c, y = row - r;
    return {{i, i + 1, i + width + 1, i + width}, {(1-x)*(1-y), x*(1-y), x*y, (1-x)*y}};
}

// Three longitudinal rows of seven. The drawing numbers across the short
// edge first (P1..P3), then advances one pitch along the pad up to P19..P21.
// Each footprint's +V axis points at its own P1 end.
PatchLayout palmLayout()
{
    PatchLayout layout;
    layout.rows.fill(PalmRows, PalmColumns);
    layout.nativeCount = PalmPoints;
    layout.referencePoint = PalmPoints / 2;
    for (int n = 0; n < PalmPoints; ++n) {
        const float u = float(n % PalmRows) / (PalmRows - 1);
        const float v = 1.f - float(n / PalmRows) / (PalmColumns - 1);
        layout.sites.append({{u, v}, {{n}, {1.f}}});
    }
    // One midpoint per interval on both axes, using the same bilinear field as the heatmap.
    for (int y = 0; y <= 2 * (PalmColumns - 1); ++y) {
        for (int x = 0; x <= 2 * (PalmRows - 1); ++x) {
            if (!(x % 2 || y % 2)) continue;
            const QVector2D uv(.5f * x / (PalmRows - 1), 1.f - .5f * y / (PalmColumns - 1));
            layout.sites.append({uv, gridWeights(PalmRows, PalmColumns, .5f * x, .5f * y)});
        }
    }
    return layout;
}
} // namespace

tactile::Force PointWeights::apply(const ArrayReadings &values) const
{
    tactile::Force out;
    for (int i = 0; i < 4; ++i) {
        const auto &v = values[nodes[i]];
        out.x += weights[i] * v.x;
        out.y += weights[i] * v.y;
        out.z += weights[i] * v.z;
    }
    return out;
}

bool PatchLayout::weightsAt(QVector2D uv, PointWeights &out, bool extend, QVector2D *offset) const
{
    constexpr float eps = .0001f;
    if (offset) *offset = {};
    const bool outside = uv.x() < -eps || uv.y() < -eps || uv.x() > 1 + eps || uv.y() > 1 + eps;
    if (outside && !extend) return false;
    // The 8-point finger and 21-point palm patches are uniform rectangular grids.
    if (faces.isEmpty()) {
        const int width = rows.front(), height = int(rows.size());
        const float top = sites.front().uv.y(), bottom = sites[nativeCount - 1].uv.y();
        if (!extend && (uv.y() < bottom - eps || uv.y() > top + eps)) return false;
        const QVector2D closest(std::clamp(uv.x(), 0.f, 1.f), std::clamp(uv.y(), bottom, top));
        if (offset) *offset = uv - closest;
        const float row = (height - 1) * (top - closest.y()) / (top - bottom);
        const float col = (width - 1) * closest.x();
        out = gridWeights(width, height, col, row);
        return true;
    }
    const int row=std::clamp(int((1.f-std::clamp(uv.y(),0.f,1.f))*(rows.size()-1)),0,int(rows.size())-2);
    for (int n=firstFace[row]; !outside && n<firstFace[row+1]; ++n) {
        const auto &f=faces[n];
        const auto a = sites[f.nodes[0]].uv, b = sites[f.nodes[1]].uv, c = sites[f.nodes[2]].uv;
        if (f.size == 4) {
            const float y = (uv.y() - a.y()) / (c.y() - a.y());
            const float left = a.x() + y * (sites[f.nodes[3]].uv.x() - a.x());
            const float right = b.x() + y * (c.x() - b.x());
            const float x = (uv.x() - left) / (right - left);
            if (x >= -eps && x <= 1 + eps && y >= -eps && y <= 1 + eps) {
                out = {f.nodes, {(1 - x) * (1 - y), x * (1 - y), x * y, (1 - x) * y}};
                return true;
            }
        } else {
            const float area = cross(b - a, c - a);
            const float x = cross(uv - a, c - a) / area, y = cross(b - a, uv - a) / area;
            if (std::min({x, y, 1 - x - y}) >= -eps) {
                out = {f.nodes, {1 - x - y, x, y, 0}};
                return true;
            }
        }
    }
    if (!extend) return false;
    // Tapered shoulders are outside the polygon even when inside the rectangular UV bounds.
    float nearest = std::numeric_limits<float>::max();
    for (const auto &edge : perimeter) {
        const auto delta = uv - edge.start;
        const float t = std::clamp(QVector2D::dotProduct(delta, edge.direction) * edge.inverseLengthSquared, 0.f, 1.f);
        const auto displacement = delta - t * edge.direction;
        const float distance = displacement.lengthSquared();
        if (distance < nearest) {
            nearest = distance;
            out = {{edge.a, edge.b}, {1-t, t}};
            if (offset) *offset = displacement;
        }
    }
    return !perimeter.isEmpty();
}

QString PatchLayout::label(int i) const
{
    return i < nativeCount ? QStringLiteral("P%1").arg(i + 1) : QStringLiteral("I%1").arg(i - nativeCount + 1);
}

const PatchLayout &patchLayout(int region)
{
    static const auto layouts = [] {
        const auto module = GetModuleHandleW(nullptr);
        const auto resource = FindResourceW(module, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10)); // RT_RCDATA
        const auto bytes = resource ? LoadResource(module, resource) : nullptr;
        if (!bytes) qFatal("Missing glove SDK layout");
        const auto data = QByteArray::fromRawData(static_cast<const char *>(LockResource(bytes)),
                                                 SizeofResource(module, resource));
        const auto patches = QJsonDocument::fromJson(data).object()["regions"].toArray();
        if (patches.size() != CXG_REGION_COUNT) qFatal("Invalid glove SDK region count");
        std::array<PatchLayout, RegionsPerHand> result;
        for (int pos = 0; pos < patches.size(); ++pos) {
            const auto patch = patches[pos].toObject();
            if (patch["position_id"].toInt(-1) != pos) qFatal("Invalid glove SDK region index");
            result[SdkToRegion[pos]] = makeLayout(patch);
        }
        result[ThumbPalm] = result[LittlePalm] = palmLayout();
        return result;
    }();
    return layouts.at(region);
}
} // namespace tactileGlove
