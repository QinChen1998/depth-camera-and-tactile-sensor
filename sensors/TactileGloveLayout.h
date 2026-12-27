#pragma once

#include "shared/TactileForce.h"
#include <CxwlGlove.h>
#include <QString>
#include <QVector>
#include <QVector2D>
#include <array>

namespace tactileGlove {
inline constexpr int WireSlots = CXG_SLOT_COUNT;
inline constexpr std::array<int, CXG_REGION_COUNT> SdkToRegion{1, 0, 4, 3, 2, 7, 6, 5, 10, 9, 8, 12, 11};
using ArrayReadings = std::array<tactile::Force, WireSlots>;

struct PointWeights {
    std::array<int, 4> nodes{};
    std::array<float, 4> weights{};
    tactile::Force apply(const ArrayReadings &values) const;
};
struct LayoutSite {
    QVector2D uv; // Unit footprint: x across the patch, y from root to fingertip.
    PointWeights source;
};
struct PatchLayout {
    QVector<int> rows; // P identities follow the drawing from fingertip toward root.
    int nativeCount = 0;
    int referencePoint = 0;
    QVector<LayoutSite> sites; // All P sites first; I sites are display-only.
    struct Face {
        std::array<int, 4> nodes;
        int size;
    };
    QVector<Face> faces;
    QVector<int> firstFace; // Contiguous faces per adjacent pair of rows.
    struct Edge { int a,b; QVector2D start, direction; float inverseLengthSquared; };
    QVector<Edge> perimeter;
    // Outside the supported surface, display estimates use the nearest edge.
    // offset is the displacement from that edge in normalized patch coordinates.
    bool weightsAt(QVector2D uv, PointWeights &weights, bool extend = false, QVector2D *offset = nullptr) const;
    QString label(int index) const;
};
const PatchLayout &patchLayout(int modelRegion);
} // namespace tactileGlove
