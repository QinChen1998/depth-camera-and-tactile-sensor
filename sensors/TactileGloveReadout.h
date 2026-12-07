#pragma once
#include "TactileGloveLayout.h"
#include <algorithm>

namespace tactileGlove {
inline constexpr quint64 ReadoutWindowUs = 50000;

// Count only distinct, accepted observations from the same uninterrupted run.
template<class History, class Timestamp>
int readoutSampleCount(const History &history, quint64 nowUs, bool canContinue, Timestamp timeUs)
{
    if (!canContinue || history.empty() || nowUs - timeUs(history.back()) > ReadoutWindowUs)
        return 1;
    if (history.size() >= 2 && history.back().smoothCount >= 2 &&
        nowUs - timeUs(history[history.size() - 2]) <= ReadoutWindowUs)
        return 3;
    return 2;
}

template<class Read>
ArrayReadings averageReadings(size_t index, int count, Read read)
{
    auto values = read(index);
    const auto length = std::min(index + 1, size_t(count)); // History may have rolled past the first neighbour.
    if (length <= 1)
        return values;
    for (size_t offset = 1; offset < length; ++offset) {
        const auto &older = read(index - offset);
        for (size_t p = 0; p < values.size(); ++p)
            values[p] += older[p];
    }
    for (auto &v : values) {
        v.x /= double(length);
        v.y /= double(length);
        v.z /= double(length);
    }
    return values;
}
} // namespace tactileGlove
