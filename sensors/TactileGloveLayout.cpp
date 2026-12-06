#include "TactileGloveLayout.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace tactileGlove {
namespace {
PointWeights single(int id)
{
    return {{id}, {1}};
}
float cross(QVector2D a, QVector2D b)
{
    return a.x() * b.y() - a.y() * b.x();
}

PatchLayout makeLayout(QVector<int> rows, float rowSpan = 1.f)
{
    PatchLayout result;
    result.rows = rows;
    const int width = *std::max_element(rows.begin(), rows.end());
    QVector<int> start;
    for (int r = 0; r < rows.size(); ++r) {
        start.append(result.sites.size());
        const float y = (1.f - rowSpan) * .5f + rowSpan * (1.f - float(r) / (rows.size() - 1));
        for (int c = 0; c < rows[r]; ++c) {
            const float x = rows[r] == 2 ? .25f + .5f * c : (c + .5f * (width - rows[r])) / (width - 1);
            result.sites.append({{x, y}, single(result.sites.size())});
        }
    }
    result.nativeCount = result.sites.size();
    for (int i = 1; i < result.nativeCount; ++i)
        if ((result.sites[i].uv - QVector2D(.5f, .5f)).lengthSquared() <
            (result.sites[result.referencePoint].uv - QVector2D(.5f, .5f)).lengthSquared())
            result.referencePoint = i;
    if (rows.size() == 2) {
        const float top = result.sites.front().uv.y(), bottom = result.sites[rows.front()].uv.y();
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 7; ++col) {
                if ((row == 0 || row == 3) && col % 2 == 0) continue; // Existing physical point.
                const QVector2D uv(col / 6.f, top + (bottom - top) * (row / 3.f));
                PointWeights weights;
                result.weightsAt(uv, weights);
                result.sites.append({uv, weights});
            }
        }
        return result;
    }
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
    const bool thumbTip = width == 5;
    std::map<std::pair<int,int>,int> edges;
    for (const auto &face : result.faces) {
        for (int k = 0; k < face.size; ++k) {
            const int a = face.nodes[k], b = face.nodes[(k + 1) % face.size];
            if (++edges[std::minmax(a,b)] != 1 || thumbTip) continue;
            const int intervals = std::min(a,b) == 0 && std::max(a,b) == 1 ? 3 : 2;
            for (int step = 1; step < intervals; ++step) {
                const float t = float(step) / intervals;
                result.sites.append({(1-t)*result.sites[a].uv + t*result.sites[b].uv, {{a, b}, {1-t, t}}});
            }
        }
        if (!thumbTip && face.size == 4) {
            QVector2D center;
            for (int id : face.nodes)
                center += result.sites[id].uv * .25f;
            result.sites.append({center, {face.nodes, {.25f, .25f, .25f, .25f}}});
        }
    }
    for (const auto &[ids, count] : edges) {
        if (count!=1) continue;
        const auto [a,b]=ids;
        const auto startPoint=result.sites[a].uv;
        const auto direction=result.sites[b].uv-startPoint;
        result.perimeter.append({a,b,startPoint,direction,1.f/direction.lengthSquared()});
    }
    if (thumbTip) {
        result.sites.append({.5f * (result.sites[0].uv + result.sites[1].uv), {{0,1}, {.5f,.5f}}});
        // The thumb already has five close physical columns across a narrower pad.
        // Stagger one row in each gap without doubling the columns on each physical row.
        for (int r = 0; r + 1 < rows.size(); ++r) {
            const auto left = .5f * (result.sites[start[r]].uv + result.sites[start[r+1]].uv);
            const auto right = .5f * (result.sites[start[r] + rows[r] - 1].uv +
                                      result.sites[start[r+1] + rows[r+1] - 1].uv);
            const int count = std::max(rows[r], rows[r+1]) - 1;
            for (int col = 0; col < count; ++col) {
                const auto uv = left + (right-left) * ((col+.5f)/count);
                PointWeights w;
                if (result.weightsAt(uv, w)) result.sites.append({uv, w});
            }
        }
    }
    return result;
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
    if (rows.size()==2) {
        const float top = sites.front().uv.y(), bottom = sites[rows.front()].uv.y();
        if (!extend && (uv.y() < bottom - eps || uv.y() > top + eps)) return false;
        const QVector2D closest(std::clamp(uv.x(), 0.f, 1.f), std::clamp(uv.y(), bottom, top));
        if (offset) *offset = uv - closest;
        const float y = (top - closest.y()) / (top - bottom);
        const float col = 3.f * closest.x();
        const int i=std::min(2,int(col));
        const float x=col-i;
        out={{i,i+1,i+5,i+4},{(1-x)*(1-y),x*(1-y),x*y,(1-x)*y}};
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
    static const auto small = makeLayout({4, 4}, .6f), thumb = makeLayout({2, 4, 5, 5, 5, 5}),
                      tip = makeLayout({2, 4, 4, 4, 4});
    switch (region) {
    case 1:
        return thumb;
    case 4:
    case 7:
    case 10:
    case 12:
        return tip;
    default:
        return small;
    }
}
} // namespace tactileGlove
