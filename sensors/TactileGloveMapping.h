#pragma once
#include "TactileGloveStream.h"

namespace tactileGlove {
// Slot order and local axes for display. Empty entries deliberately have no physical output.
struct InstallationMap {
    struct RegionMap {
        QVector<int> slotsByPoint;
        std::array<std::array<double, 3>, 3> axes{};
        ArrayReadings map(const ArrayReadings &wire) const;
        ArrayReadings mapSample(const std::deque<GloveSample> &history, size_t index, int jumpLimit,
                                bool optimized = false) const;
    private:
        ArrayReadings jumpFilteredSample(const std::deque<GloveSample> &history, size_t index, int jumpLimit) const;
    };
    std::array<RegionMap, GloveRegions> regions;
    static InstallationMap sequentialDefault();
    bool load(const QByteArray &json, bool rightHand);
    bool mapped(int region) const { return !regions[region].slotsByPoint.isEmpty(); }
};
} // namespace tactileGlove
