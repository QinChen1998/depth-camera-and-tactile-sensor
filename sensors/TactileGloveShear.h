#pragma once

#include "TactileGloveModel.h"

namespace tactileGlove {

struct ShearArrows {
    ArrayReadings points{};
    tactile::Force resultant;
};
using ShearOverlay = std::array<ShearArrows, ArrayCount>;

// A short window of distinct replies for one patch, newest first.
class ShearWindow {
public:
    static constexpr int Capacity = 5;
    static constexpr quint64 DurationUs = 120000;
    static constexpr int DefaultThreshold = 100;

    void add(const Region &region, const ArrayReadings &raw, const ArrayReadings &zero, double noiseThreshold);
    ShearArrows confirmed(int nativeCount, double pointThreshold) const;
    bool full() const { return m_size == Capacity; }

private:
    std::array<ShearArrows, Capacity> m_samples{};
    int m_size = 0;
};

}
