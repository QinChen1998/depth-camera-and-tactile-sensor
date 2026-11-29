#include "TactileGloveModel.h"
#include "TactileMesh.h"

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
}};

bool placeRegion(const Model &model, const Patch &patch, Hand hand, Region &region)
{
    region.finger = patch.finger;
    region.segment = patch.segment;
    const auto along = patch.along.normalized();
    const QVector2D across(along.y(), -along.x());
    const float mirror = hand == Hand::Left ? -1.f : 1.f;
    const float centerX = mirror * patch.center.x();
    const float centerY = patch.center.y();
    const float radius = .5f * std::hypot(patch.width, patch.length);
    for (int row = 0; row < GridSide; ++row) {
        for (int column = 0; column < GridSide; ++column) {
            const auto p = patch.center + along * (patch.length * (float(row) / (GridSide - 1) - .5f))
                + across * (patch.width * (float(column) / (GridSide - 1) - .5f));
            region.points[row * GridSide + column].position = {mirror * p.x(), p.y(), -std::numeric_limits<float>::infinity()};
        }
    }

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
        for (auto &point : region.points) {
            const float dx = point.position.x() - a.x();
            const float dy = point.position.y() - a.y();
            const float u = (dx * ac.y() - dy * ac.x()) / area;
            const float v = (ab.x() * dy - ab.y() * dx) / area;
            if (std::min({u, v, 1 - u - v}) < -1e-5f) continue;
            const float z = a.z() + u * ab.z() + v * ac.z();
            if (z <= point.position.z()) continue;
            point.position.setZ(z);
            point.normal = (area > 0 ? normal : -normal).normalized();
        }
    }
    return std::all_of(region.points.begin(), region.points.end(), [](const SensorPoint &point) {
        return std::isfinite(point.position.z());
    });
}

Model load(Hand hand)
{
    Model model;
    QFile file(hand == Hand::Left ? QStringLiteral(":/tactile-glove/left_glove_hollow.ply")
                                 : QStringLiteral(":/tactile-glove/right_glove_hollow.ply"));
    QVector<quint8> ambient;
    if (!file.open(QIODevice::ReadOnly) || !readTactilePly(file.readAll(), model.vertices, model.indices, &ambient)) return {};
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
        if (!placeRegion(model, Patches[i], hand, model.regions[i])) return {};
    }
    const auto center = (low + high) * .5f;
    model.boundsSize = high - low;
    for (auto &region : model.regions)
        for (auto &point : region.points) point.position -= center;
    for (auto &vertex : model.vertices) vertex -= center;

    QVector<QVector3D> normals(model.vertices.size());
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
        const auto angle = QVector3D::dotProduct(normals[i].normalized(), light);
        const auto shade = .50f + .48f * std::max(0.f, angle) + .16f * std::max(0.f, -angle);
        const float visibility = ambient.isEmpty() ? 1.f : ambient[i] / 255.f;
        model.shades.append(shade * visibility);
    }
    model.valid = true;
    return model;
}

}

const Model &model(Hand hand)
{
    static const std::array<Model, 2> hands{load(Hand::Left), load(Hand::Right)};
    return hands[static_cast<int>(hand)];
}

float samplePressure(Preset preset, const Region &region, int point)
{
    const auto tip = region.segment == Segment::Tip;
    const auto fingertip = region.finger == Finger::Thumb || region.finger == Finger::Index;
    float strength = 0;
    switch (preset) {
    case Preset::Rest: break;
    case Preset::FingertipContact:
        strength = tip ? .92f - .10f * static_cast<int>(region.finger) : 0;
        break;
    case Preset::Pinch:
        strength = fingertip ? (tip ? 1.f : .20f) : 0;
        break;
    case Preset::Grip:
        strength = (tip ? .88f : region.segment == Segment::Middle ? .79f : .68f)
            - .07f * static_cast<int>(region.finger);
        break;
    }
    const float column = float(point % GridSide - GridSide / 2);
    const float row = float(point / GridSide - GridSide / 2);
    return strength * std::exp(-.16f * column * column - .11f * row * row);
}

}
