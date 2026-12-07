#include "TactileGloveCanvas.h"
#include "TactileGlyphs.h"
#include "TactileProjection.h"

#include <QPainter>
#include <algorithm>
#include <cmath>

namespace {

constexpr int ColorSteps = 512, ShadeLevels = 16;
constexpr float IdleNormalMaximum = tactileGlove::SimulatedNormalBias + tactileGlove::SimulatedNormalRipple;
constexpr float StandardMaximum = float(tactileGlyphs::PressureColorMaximum);

struct HeatmapRange {
    float idle, fullyColored, maximum;

    float contactOpacity(float pressure) const
    {
        const float t = std::clamp((pressure - idle) / (fullyColored - idle), 0.f, 1.f);
        return t * t * (3.f - 2.f * t);
    }
};

HeatmapRange heatmapRange(const TactileGloveCanvas::Options &options)
{
    const float gain = std::isfinite(options.heatmapGain) ? std::clamp(options.heatmapGain,
        float(tactileGlyphs::MinimumGain), float(tactileGlyphs::MaximumDisplayGain)) : 1.f;
    const float idle = options.modelColorAtRest && !options.measuredCounts ? IdleNormalMaximum : 0.f;
    // Scale the active range above the simulated resting signal, even at the highest sensitivity.
    return {idle, idle + (.12f * StandardMaximum - idle) / gain, idle + (StandardMaximum - idle) / gain};
}

QColor blendColor(const QColor &base, const QColor &overlay, double opacity)
{
    const auto channel = [&](int a, int b) { return qRound(a + opacity * (b - a)); };
    return QColor(channel(base.red(), overlay.red()), channel(base.green(), overlay.green()), channel(base.blue(), overlay.blue()));
}

const auto &pressurePalette()
{
    static const auto palette = [] {
        std::array<std::array<QRgb, ColorSteps>, ShadeLevels> colors;
        for (int i = 0; i < ColorSteps; ++i) {
            const auto rgb = tactileGlyphs::forceColor(i * tactileGlyphs::PressureColorMaximum / (ColorSteps - 1)).toRgb();
            for (int s = 0; s < ShadeLevels; ++s) {
                const double light = .78 + .22 * s / (ShadeLevels - 1);
                colors[s][i] = qRgb(qRound(rgb.red() * light), qRound(rgb.green() * light), qRound(rgb.blue() * light));
            }
        }
        return colors;
    }();
    return palette;
}

}

float TactileGloveCanvas::pressureScaleMaximum() const
{
    return m_options.mode == tactileGlove::DisplayMode::NormalHeatmapShear ? heatmapRange(m_options).maximum : StandardMaximum;
}

QGradientStops TactileGloveCanvas::heatmapScaleStops() const
{
    if (m_options.mode != tactileGlove::DisplayMode::NormalHeatmapShear || !m_options.modelColorAtRest) return {};
    // The legend uses a representative housing shade. The surface itself retains the actual light at each pixel.
    const QColor rest = blendColor(tactileGlyphs::Background, QColor::fromRgb(housingColor(.65)), m_options.opacity);
    const auto range = heatmapRange(m_options);
    QGradientStops stops{{0, rest}};
    for (int i = 0; i <= 4; ++i) {
        const float pressure = range.idle + (range.fullyColored - range.idle) * (i / 4.f);
        const float level = pressure / range.maximum;
        stops.append({level, blendColor(rest, tactileGlyphs::forceColor(level * tactileGlyphs::PressureColorMaximum),
                                        range.contactOpacity(pressure))});
    }
    return stops;
}

void TactileGloveCanvas::mapPressureSurface(HousingLayer &layer, const TactileProjection &projection, bool focusedLayer)
{
    using namespace tactileGlove;
    const int width = layer.image.width(), height = layer.image.height();
    const double ratio = layer.image.devicePixelRatio();
    const QVector3D offsets[]{handOffset(Hand::Left), handOffset(Hand::Right)};
    const auto *owners = layer.owners.constData();
    // Once the shade is cached per site, reuse this byte buffer for the inner edge distance.
    auto *distance = layer.palmarShade.data();
    const float feather = float(4 * ratio); // Four logical pixels, also at a foreshortened silhouette.
    const float rim = float(3 * ratio); // Leave the outermost logical pixel clear at a grazing edge.
    const int interior = std::min(255, int(std::ceil(3 * feather + rim)));
    const auto *depth = layer.inverseDepth.constData();
    const auto *foreground = m_focusId && !focusedLayer ? m_digit.owners.constData() : nullptr;
    // Unproject the foremost housing surface, so color follows the curved mesh even at grazing angles.
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int at = y * width + x;
            const auto shade = distance[at];
            if (!shade) continue;
            distance[at] = 0;
            if (foreground && foreground[at] == m_focusId) continue;
            const int id = owners[at];
            if (focusedLayer && id != m_focusId) continue;
            const int hand = (id - 1) / FingersPerHand;
            const auto finger = Finger((id - 1) % FingersPerHand);
            const QPointF screen((x + .5) / ratio, (y + .5) / ratio);
            const auto surface = projection.unproject(screen, 1.f / depth[at]) - offsets[hand];
            PressureSample sample;
            if (locatePressureSample(Hand(hand), finger, surface, m_options.fullFingerCoverage, sample) && sample.opacity) {
                layer.heatPixels[hand].append({sample, at, quint8(shade - 1)});
                distance[at] = quint8(interior);
            }
        }
    }
    // Two chamfer passes approximate Euclidean distance inside each visible finger.
    // Ignore neighbours outside the viewport so zooming past the window does not create a false rim.
    const auto relax = [&](int at, int direction) {
        int d = distance[at], x = at % width;
        const auto neighbour = [&](int p, int cost) {
            d = std::min(d, cost + (owners[p] == owners[at] ? distance[p] : 0));
        };
        if (x - direction >= 0 && x - direction < width) neighbour(at - direction, 3);
        const int previous = at - direction * width;
        if (previous >= 0 && previous < width * height) {
            neighbour(previous, 3);
            if (x > 0) neighbour(previous - 1, 4);
            if (x + 1 < width) neighbour(previous + 1, 4);
        }
        distance[at] = quint8(d);
    };
    for (auto &sites : layer.heatPixels) {
        for (const auto &site : sites) relax(site.offset, 1);
        for (auto it = sites.rbegin(); it != sites.rend(); ++it) {
            relax(it->offset, -1);
            const float t = std::clamp((distance[it->offset] - rim) / (3 * feather), 0.f, 1.f);
            it->sample.opacity = quint8(qRound(it->sample.opacity * t * t * (3.f - 2.f * t)));
        }
    }
}

void TactileGloveCanvas::drawPressureSurface(QPainter &painter, HousingLayer &layer)
{
    if (layer.heatImage.isNull() || (layer.heatPixels[0].isEmpty() && layer.heatPixels[1].isEmpty())) return;
    const auto range = heatmapRange(m_options);
    if (m_options.modelColorAtRest && std::none_of(m_values.cbegin(), m_values.cend(), [&range](const auto &array) {
        return std::any_of(array.cbegin(), array.cend(), [&range](const auto &v) { return v.z > range.idle; });
    })) return;
    auto *pixels = reinterpret_cast<QRgb *>(layer.heatImage.bits());
    const auto &colors = pressurePalette();
    for (const auto hand : {tactileGlove::Hand::Left, tactileGlove::Hand::Right}) {
        const auto &sites = layer.heatPixels[int(hand)];
        if (sites.isEmpty()) continue;
        for (const auto &site : sites) {
            const auto &s = site.sample;
            const auto values = coverageReadings(hand, s, true);
            if (!values.nearValues) {
                pixels[site.offset]=0;
                continue;
            }
            const float value = s.heatValue(*values.nearValues, values.farValues);
            const float pressure = std::isfinite(value) ? std::max(0.f, value) : 0.f;
            int alpha = s.opacity;
            if (m_options.modelColorAtRest && pressure < range.fullyColored) {
                if (pressure <= range.idle) {
                    pixels[site.offset] = 0;
                    continue;
                }
                alpha = qRound(alpha * range.contactOpacity(pressure));
            }
            const float level = std::min(1.f, pressure / range.maximum);
            const QRgb color = colors[site.shade][qRound(level * (ColorSteps - 1))];
            pixels[site.offset] = alpha == 255 ? color : qPremultiply(qRgba(qRed(color), qGreen(color), qBlue(color), alpha));
        }
    }
    painter.drawImage(rect(), layer.heatImage);
}
