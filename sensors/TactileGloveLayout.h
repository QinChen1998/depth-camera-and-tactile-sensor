#pragma once

#include "shared/TactileForce.h"
#include <CxwlGlove.h>
#include <QString>
#include <QVector>
#include <QVector2D>
#include <array>

namespace tactileGlove {
inline constexpr int WireSlots = CXG_SLOT_COUNT;
inline constexpr int FingerRegions = CXG_REGION_COUNT;
inline constexpr int PalmRows = 3, PalmColumns = 7, PalmPoints = PalmRows * PalmColumns;
inline constexpr int ThumbPalm = CXG_PALM_THUMB, LittlePalm = CXG_PALM_LITTLE;
inline constexpr int RegionsPerHand = LittlePalm + 1;
static_assert(ThumbPalm == FingerRegions && LittlePalm == ThumbPalm + 1);
inline constexpr std::array<int, RegionsPerHand> SdkToRegion{1, 0, 4, 3, 2, 7, 6, 5, 10, 9, 8, 12, 11, ThumbPalm, LittlePalm};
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
    QVector<int> rows; // Width of each cross-section, starting at the P1 end.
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
