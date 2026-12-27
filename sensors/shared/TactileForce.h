#pragma once

#include <QtGlobal>
#include <algorithm>
#include <cmath>

namespace tactile {
// Shared display values in sensor counts. Frame validation, channel mapping
// and acquisition history remain separate for each device.
struct Force {
    double x = 0, y = 0, z = 0;
    Force &operator+=(const Force &v) { x += v.x; y += v.y; z += v.z; return *this; }
};

inline constexpr qint64 PlotWindowNs = 10'000'000'000LL;

inline bool finiteForce(const Force &v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline bool sameForce(const Force &a, const Force &b)
{
    const auto close = [](double x, double y) {
        return std::abs(x-y) <= 1e-9 * (1 + std::max(std::abs(x), std::abs(y)));
    };
    return finiteForce(a) && finiteForce(b) && close(a.x,b.x) && close(a.y,b.y) && close(a.z,b.z);
}

inline Force relativeForce(const Force &raw, const Force &baseline)
{
    return {raw.x-baseline.x, raw.y-baseline.y, raw.z-baseline.z};
}

// Only the displayed X/Y components use the deadband, after tare.
inline Force zeroSmallComponents(const Force &value, double threshold)
{
    if (!std::isfinite(threshold) || threshold <= 0) return value;
    return {std::abs(value.x) <= threshold ? 0 : value.x,
            std::abs(value.y) <= threshold ? 0 : value.y, value.z};
}
} // namespace tactile
