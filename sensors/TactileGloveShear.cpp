#include "TactileGloveShear.h"
#include <algorithm>
#include <cmath>

namespace tactileGlove {
namespace {

constexpr int RequiredReplies = 3;

template <class VectorAt>
tactile::Force confirmedDirection(int count, double threshold, VectorAt vectorAt)
{
    std::array<double, ShearWindow::Capacity> xs{}, ys{};
    for (int i = 0; i < count; ++i) {
        xs[i] = vectorAt(i).x;
        ys[i] = vectorAt(i).y;
    }
    const auto median = [count](auto &components) {
        std::sort(components.begin(), components.begin() + count);
        return .5 * (components[(count - 1) / 2] + components[count / 2]);
    };
    const tactile::Force candidate{median(xs), median(ys), 0};
    const double length = std::hypot(candidate.x, candidate.y);
    if (length < threshold) return {};

    constexpr double minCosine = .819152; // Within 35 degrees of the median direction.
    int agreeing = 0;
    bool recentlySeen = false;
    for (int i = 0; i < count; ++i) {
        const auto &v = vectorAt(i);
        const double magnitude = std::hypot(v.x, v.y);
        if (magnitude >= threshold && candidate.x * v.x + candidate.y * v.y >= minCosine * length * magnitude) {
            ++agreeing;
            recentlySeen |= i < 2;
        }
    }
    return agreeing >= RequiredReplies && recentlySeen ? candidate : tactile::Force{};
}

}

void ShearWindow::add(const Region &region, const ArrayReadings &raw, const ArrayReadings &zero, double noiseThreshold)
{
    if (full()) return;
    auto &sample = m_samples[m_size++];
    double totalMagnitude = 0;
    for (int i = 0; i < patchLayout(region.index).nativeCount; ++i) {
        auto &v = sample.points[i];
        v = displayForce(raw[i], zero[i], noiseThreshold);
        totalMagnitude += std::hypot(v.x, v.y);
    }
    sample.resultant = surfaceResultant(region, sample.points);
    // Strong, opposing taxels can leave a small residual with an arbitrary direction.
    if (std::hypot(sample.resultant.x, sample.resultant.y) < .30 * totalMagnitude)
        sample.resultant = {};
}

ShearArrows ShearWindow::confirmed(int nativeCount, double pointThreshold) const
{
    ShearArrows arrows;
    if (m_size < RequiredReplies) return arrows;
    // Independent point noise adds in quadrature when forming an unaveraged resultant.
    arrows.resultant = confirmedDirection(m_size, pointThreshold * std::sqrt(double(nativeCount)),
        [this](int i) -> const auto & { return m_samples[i].resultant; });
    for (int p = 0; p < nativeCount; ++p)
        arrows.points[p] = confirmedDirection(m_size, pointThreshold,
            [this, p](int i) -> const auto & { return m_samples[i].points[p]; });
    return arrows;
}

}
