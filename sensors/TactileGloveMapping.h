#pragma once
#include "TactileGloveStream.h"

namespace tactileGlove {
// User-supplied, per-installation calibration. Empty entries deliberately have no physical output.
struct InstallationMap {
    struct RegionMap {
        QVector<int> slotsByPoint;
        std::array<std::array<double, 3>, 3> axes{};
        ArrayReadings map(const ArrayReadings &wire) const;
    };
    std::array<RegionMap, GloveRegions> regions;
    bool load(const QByteArray &json, bool rightHand);
    bool mapped(int region) const { return !regions[region].slotsByPoint.isEmpty(); }
};
} // namespace tactileGlove
