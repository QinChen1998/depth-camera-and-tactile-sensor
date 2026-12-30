#include "TactileGloveCanvas.h"
#include "shared/TactileGlyphs.h"
#include "shared/TactileProjection.h"
#include "../RenderingSettings.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace {

using tactileGlove::Hand;
using tactileGlove::DisplayMode;
using tactileGlove::model;
constexpr Hand Hands[]{Hand::Left, Hand::Right};
constexpr float HandGap = 24;
constexpr double HalfFovTangent = TactileProjection::HalfFovTangent;
constexpr double FadedOpacity = .24;

std::array<QVector3D, 3> forceAxes(const QVector3D &normal, bool reverseZ, const tactileGlove::TangentBasis *basis)
{
    const auto z = reverseZ ? normal : -normal;
    if (basis) return {basis->x, basis->y, z};
    const auto reference = std::abs(normal.y()) < .9999f ? QVector3D(0, 1, 0) : QVector3D(0, 0, 1);
    const auto x = QVector3D::crossProduct(reference, normal).normalized();
    const auto y = QVector3D::crossProduct(normal, x);
    return {x, y, z};
}

tactileGlyphs::Arrow surfaceArrow(const tactile::Force &force, const std::array<QVector3D, 3> &axes,
                                  tactileGlyphs::ArrowScale scale, double gain)
{
    auto arrow = tactileGlyphs::forceArrow(force, scale, gain);
    const auto direction = arrow.direction;
    arrow.direction = axes[0] * direction.x() + axes[1] * direction.y() + axes[2] * direction.z();
    return arrow;
}

struct ShearGlyph {
    QVector3D anchor, counts;
    QPointF tail;
    double dotRadius;
};

void drawShearArrows(QPainter &painter, const TactileProjection &projection, const QVector<ShearGlyph> &arrows,
                     const TactileGloveCanvas::Options &options, bool perPoint)
{
    if (arrows.isEmpty()) return;
    // The length extending from the dot's edge is measured in mm, on a fixed scale for each view.
    const double mmPerCount = (perPoint ? .0035 : .0008 * options.resultantSize) * options.gain;
    const double maxMm = perPoint ? 3.5 : 11.;
    const double penWidth = (perPoint ? 1.3 : 1.7) * options.arrowWidth;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(237, 244, 248));
    for (const auto &arrow : arrows) {
        const double magnitude = arrow.counts.length();
        const double length = tactileGlyphs::arrowLength(magnitude, mmPerCount, maxMm);
        if (length <= 0) continue;
        const auto tip = projection.project(arrow.anchor + arrow.counts * float(length / magnitude));
        if (tip.z() <= 0) continue;
        const auto delta = tip.toPointF() - arrow.tail;
        const double pixels = std::hypot(delta.x(), delta.y());
        if (pixels < 1) continue;
        const auto direction = delta / pixels;
        const auto side = QPointF(-direction.y(), direction.x());
        const auto start = arrow.tail + direction * (arrow.dotRadius + .3);
        const auto end = start + delta;
        const double width = std::min(std::max(.75, penWidth), pixels / 3);
        const double headLength = std::min(std::max(4.5, 3 * width), pixels * .65);
        const auto headBase = end - direction * headLength;
        const auto wing = side * (.55 * headLength);
        const auto shaft = side * (.5 * width);
        const QPointF outline[]{start + shaft, headBase + shaft, headBase + wing, end,
                                headBase - wing, headBase - shaft, start - shaft};
        painter.drawPolygon(outline, 7);
    }
    painter.restore();
}

// Draw a single premultiplied layer in smooth mode. Keep the opaque centres
// at their exact force colour, and antialias the one-pixel rim in device space.
void drawRasterDots(QPainter &painter, QVector<tactileGlyphs::Dot> &dots, QImage &image, QSize size, qreal ratio)
{
    if (dots.isEmpty()) return;
    const auto pixels = size * ratio;
    if (image.size() != pixels) image = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
    auto *buffer = reinterpret_cast<QRgb *>(image.bits());
    if (!buffer) return;
    const int width = image.width(), height = image.height();
    int x0 = width, x1 = 0, y0 = height, y1 = 0;
    for (const auto &dot : std::as_const(dots)) {
        const auto r = dot.radius * ratio + 1;
        x0 = std::min(x0, int(dot.screen.x() * ratio - r));
        x1 = std::max(x1, int(dot.screen.x() * ratio + r) + 1);
        y0 = std::min(y0, int(dot.screen.y() * ratio - r));
        y1 = std::max(y1, int(dot.screen.y() * ratio + r) + 1);
    }
    const auto bounds = QRect(x0, y0, x1 - x0, y1 - y0).intersected(image.rect());
    if (bounds.isEmpty()) return;
    for (int y = bounds.top(); y <= bounds.bottom(); ++y)
        std::fill_n(buffer + qsizetype(y) * width + bounds.left(), bounds.width(), QRgb(0));
    std::sort(dots.begin(), dots.end(), [](const auto &a, const auto &b) { return a.screen.z() > b.screen.z(); });
    for (const auto &dot : std::as_const(dots)) {
        const float x = float(dot.screen.x() * ratio - .5), y = float(dot.screen.y() * ratio - .5);
        const float r = float(dot.radius * ratio);
        const int top = std::max(0, int(std::ceil(y - r - .5f)));
        const int bottom = std::min(height - 1, int(y + r + .5f));
        const auto color = dot.color.rgb();
        const float outside = (r + .5f) * (r + .5f), inside = (r - .5f) * (r - .5f);
        for (int row = top; row <= bottom; ++row) {
            const float dy = row - y;
            const float half = std::sqrt(std::max(0.f, outside - dy * dy));
            const int left = std::max(0, int(std::ceil(x - half))), right = std::min(width - 1, int(x + half));
            auto *scan = buffer + qsizetype(row) * width;
            for (int col = left; col <= right; ++col) {
                const float dx = col - x, d2 = dx * dx + dy * dy;
                if (d2 <= inside) {
                    scan[col] = color;
                } else if (d2 < outside) {
                    const int a = qRound(255 * (r + .5f - std::sqrt(d2)));
                    const auto dst = scan[col];
                    const auto over = [a](int src, int old) { return (src * a + old * (255 - a) + 127) / 255; };
                    scan[col] = qRgba(over(qRed(color), qRed(dst)), over(qGreen(color), qGreen(dst)),
                                      over(qBlue(color), qBlue(dst)), over(255, qAlpha(dst)));
                }
            }
        }
    }
    painter.drawImage(QRectF(bounds.x() / ratio, bounds.y() / ratio, bounds.width() / ratio, bounds.height() / ratio),
                      image, bounds);
}

}

void TactileGloveCanvas::HousingLayer::prepare(QSize size, double ratio, bool heatmap)
{
    if (image.size() != size) image = QImage(size, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::transparent);
    // Every pixel is reset on a camera change. Reuse the storage and avoid
    // per-element initialization followed by another full write.
    static_assert(std::numeric_limits<float>::is_iec559);
    const auto count = qsizetype(size.width()) * size.height();
    const auto clearPixels = [count](auto &buffer) {
        buffer.resizeForOverwrite(count);
        if (count) std::memset(buffer.data(), 0, size_t(count) * sizeof(*buffer.data()));
    };
    clearPixels(inverseDepth);
    clearPixels(owners);
    if (heatmap) {
        heatBatches.resize(3 * tactileGlove::ArrayCount);
        for (auto &batch : heatBatches) {
            batch.sites.clear();
            batch.blend.clear();
            batch.valid = batch.paired = batch.visible = false;
        }
        lastGain = -1;
        clearPixels(palmarShade);
        if (heatImage.size() != size) heatImage = QImage(size, QImage::Format_ARGB32_Premultiplied);
        heatImage.setDevicePixelRatio(ratio);
        heatImage.fill(Qt::transparent);
    } else {
        palmarShade.clear();
        heatBatches = {};
        heatImage = {};
    }
}

void TactileGloveCanvas::rasterize(const tactileGlove::Model &glove, tactileGlove::Hand hand)
{
    const int width = m_context.image.width(), height = m_context.image.height();
    struct Target { QRgb *pixels; float *depth; quint8 *owners, *palmarShade; };
    // ARGB32 scanlines are exactly width * sizeof(QRgb). Detach each buffer once.
    const auto targetFor = [](HousingLayer &layer) {
        return Target{reinterpret_cast<QRgb *>(layer.image.bits()), layer.inverseDepth.data(), layer.owners.data(),
                      layer.palmarShade.isEmpty() ? nullptr : layer.palmarShade.data()};
    };
    const Target context = targetFor(m_context);
    Target digit{};
    if (m_focusId) digit = targetFor(m_digit);
    // The validated mesh is immutable for the entire pass. Keep its streams
    // and the projected vertices contiguous, including in unoptimized builds.
    const auto *screen = m_projectedMesh.constData();
    const auto *indices = glove.indices.constData();
    const auto *shades = glove.shades.constData();
    const auto *owners = glove.faceFingers.constData();
    const auto *fingers = glove.vertexFingers.constData();
    const bool palmFocus = m_focusId == tactileGlove::fingerId(hand, tactileGlove::Finger::Palm);
    const auto emphasis = [&](quint32 index) {
        const auto vertex = fingers[index];
        if (palmFocus) return int(vertex.palmEmphasis);
        return vertex.id == m_focusId ? int(vertex.emphasis) : 0;
    };
    for (qsizetype i = 0, count = glove.indices.size(); i < count; i += 3) {
        const auto ia = indices[i], ib = indices[i + 1], ic = indices[i + 2];
        const auto &a = screen[ia], &b = screen[ib], &c = screen[ic];
        if (a.inverseZ <= 0 || b.inverseZ <= 0 || c.inverseZ <= 0) continue;
        const double ux = b.y - c.y, uy = c.x - b.x;
        const double vx = c.y - a.y, vy = a.x - c.x;
        const double area = ux * (a.x - c.x) + uy * (a.y - c.y);
        // Both closed meshes have outward winding, including the inside of the cuff.
        if (area >= -1e-8) continue;
        const double minX = std::min(a.x, std::min(b.x, c.x)), maxX = std::max(a.x, std::max(b.x, c.x));
        const double minY = std::min(a.y, std::min(b.y, c.y)), maxY = std::max(a.y, std::max(b.y, c.y));
        if (maxX < 0 || maxY < 0 || minX >= width || minY >= height) continue;
        const int left = int(std::max(0., std::ceil(minX - .5))), right = int(std::min(width - 1., std::floor(maxX - .5)));
        const int top = int(std::max(0., std::ceil(minY - .5))), bottom = int(std::min(height - 1., std::floor(maxY - .5)));
        if (left > right || top > bottom) continue;
        const double du = ux / area, dv = vx / area, dx = left + .5 - c.x;
        const double rowU = uy / area, rowV = vy / area;
        const float dzA = a.inverseZ - c.inverseZ, dzB = b.inverseZ - c.inverseZ;
        const double shadeC = shades[ic], shadeAC = shades[ia] - shadeC, shadeBC = shades[ib] - shadeC;
        const auto owner = owners[i / 3];
        int wa = 0, wb = 0, wc = 0;
        if (m_focusId) {
            wa = emphasis(ia);
            wb = emphasis(ib);
            wc = emphasis(ic);
        }
        const bool selected = m_focusId && (m_focusId == owner || wa || wb || wc);
        const bool softenBase = selected && (wa != 255 || wb != 255 || wc != 255);
        const auto &target = selected ? digit : context;
        for (int y = top; y <= bottom; ++y) {
            const double dy = y + .5 - c.y;
            double u = du * dx + rowU * dy, v = dv * dx + rowV * dy;
            const qsizetype row = qsizetype(y) * width;
            for (int x = left; x <= right; ++x, u += du, v += dv) {
                if (u < -1e-7 || v < -1e-7 || u + v > 1.0000001) continue;
                const float invZ = float(c.inverseZ + u * dzA + v * dzB);
                const auto at = row + x;
                if (invZ <= target.depth[at]) continue;
                target.depth[at] = invZ;
                const double shade = shadeC + u * shadeAC + v * shadeBC;
                const auto color = housingColor(shade);
                if (softenBase) {
                    const double weight = (wa * u * a.inverseZ + wb * v * b.inverseZ + wc * (1 - u - v) * c.inverseZ) / invZ;
                    const int alpha = qRound(255 * m_contextOpacity + (1 - m_contextOpacity) * weight);
                    target.pixels[at] = qPremultiply(qRgba(qRed(color), qGreen(color), qBlue(color), alpha));
                } else {
                    target.pixels[at] = color;
                }
                target.owners[at] = owner;
                if (target.palmarShade)
                    target.palmarShade[at] = owner ? 1 + std::clamp(qRound(15 * shade), 0, 15) : 0;
            }
        }
    }
}

TactileGloveCanvas::TactileGloveCanvas(QWidget *parent) : QWidget(parent)
{
    m_updateUs.fill(1);
    setObjectName("tactileGloveScene");
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumSize(260, 260);
    connect(RenderingSettings::instance(), &RenderingSettings::lowCostRenderingChanged, this, qOverload<>(&QWidget::update));
    m_animation.setDuration(500);
    m_animation.setStartValue(0.);
    m_animation.setEndValue(1.);
    m_animation.setEasingCurve(QEasingCurve::InOutCubic);
    connect(&m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const double t = value.toDouble();
        m_camera.target = m_from.target + (m_to.target - m_from.target) * float(t);
        m_camera.distance = m_from.distance + (m_to.distance - m_from.distance) * t;
        m_camera.pitch = m_from.pitch + (m_to.pitch - m_from.pitch) * t;
        m_camera.yaw = m_from.yaw + std::remainder(m_to.yaw - m_from.yaw, 360.) * t;
        m_contextOpacity = m_fromOpacity + (m_toOpacity - m_fromOpacity) * t;
        invalidateView();
    });
    connect(&m_animation, &QVariantAnimation::finished, this, [this] {
        m_camera = m_to;
        m_contextOpacity = m_toOpacity;
        if (m_returning) {
            m_fit = m_overviewFit;
            stopFocus();
        }
        invalidateView();
    });
}

bool TactileGloveCanvas::includes(Hand hand) const
{
    using tactileGlove::DisplayHands;
    return m_hands == DisplayHands::Both || (hand == Hand::Left ? m_hands == DisplayHands::Left : m_hands == DisplayHands::Right);
}

QVector3D TactileGloveCanvas::sceneSize() const
{
    const auto left = model(Hand::Left).boundsSize, right = model(Hand::Right).boundsSize;
    if (!includes(Hand::Right)) return left;
    if (!includes(Hand::Left)) return right;
    return {left.x() + right.x() + HandGap, std::max(left.y(), right.y()), std::max(left.z(), right.z())};
}

QVector3D TactileGloveCanvas::handOffset(Hand hand) const
{
    if (m_hands != tactileGlove::DisplayHands::Both) return {};
    const auto other = hand == Hand::Left ? Hand::Right : Hand::Left;
    return {(model(other).boundsSize.x() + HandGap) * (hand == Hand::Left ? -.5f : .5f), 0, 0};
}

void TactileGloveCanvas::setHands(tactileGlove::DisplayHands hands)
{
    if (m_hands == hands) return;
    m_hands = hands;
    m_inspecting = false;
    resetView();
}

void TactileGloveCanvas::setOptions(const Options &options)
{
    if ((options.mode == DisplayMode::NormalHeatmapShear) != (m_options.mode == DisplayMode::NormalHeatmapShear)
        || (options.mode == DisplayMode::NormalHeatmapShear && (options.fullFingerCoverage != m_options.fullFingerCoverage
            || options.measuredCounts != m_options.measuredCounts)))
        m_viewDirty = true;
    const bool dotMatrix = options.mode == DisplayMode::DotMatrix;
    const bool refit = (m_options.mode == DisplayMode::DotMatrix) != dotMatrix || (dotMatrix && m_options.gain != options.gain);
    m_hits.clear();
    m_options = options;
    if (refit && m_fit) {
        fitView();
        invalidateView();
    }
    update();
}

void TactileGloveCanvas::setReadings(const tactileGlove::Readings &raw, const tactileGlove::Readings &baseline,
                                    double noiseThreshold, const std::array<quint64,tactileGlove::ArrayCount> *updateUs,
                                    const tactileGlove::AlignedGapReadings *alignedGaps, const tactileGlove::ShearOverlay *confirmedShear)
{
    // An SDK publication may contain only held samples. Do not invalidate
    // the view unless data, freshness, a gap pair or the shear window changed.
    const auto changed = [](const tactile::Force &a, const tactile::Force &b) {
        return a.x != b.x || a.y != b.y || a.z != b.z;
    };
    bool redraw = !updateUs || *updateUs != m_updateUs || bool(m_confirmedShear) != bool(confirmedShear);
    if (!redraw && confirmedShear) {
        for (int a = 0; a < tactileGlove::ArrayCount && !redraw; ++a) {
            const auto &next = (*confirmedShear)[a], &previous = (*m_confirmedShear)[a];
            redraw = changed(next.resultant, previous.resultant);
            for (int p = 0; p < tactileGlove::WireSlots && !redraw; ++p)
                redraw = changed(next.points[p], previous.points[p]);
        }
    }
    if (confirmedShear) m_confirmedShear = *confirmedShear;
    else m_confirmedShear.reset();
    if (updateUs) m_updateUs=*updateUs; else m_updateUs.fill(1);
    for (int array = 0; array < tactileGlove::ArrayCount; ++array) {
        auto &gap = m_alignedGaps[array];
        const bool paired = m_updateUs[array] && alignedGaps && (*alignedGaps)[array] &&
                            array % tactileGlove::RegionsPerHand + 1 < tactileGlove::FingerRegions;
        if (paired != gap.has_value()) redraw = true;
        if (!paired) gap.reset();
        tactile::Force sum;
        if (!m_updateUs[array]) { m_values[array]={}; m_resultants[array]={}; continue; }
        for (int point = 0; point < tactileGlove::patchLayout(array % tactileGlove::RegionsPerHand).nativeCount; ++point) {
            const auto value = tactileGlove::displayForce(raw[array][point], baseline[array][point], noiseThreshold);
            if (!redraw) redraw = changed(value, m_values[array][point]);
            m_values[array][point] = value;
            sum += value;
        }
        m_resultants[array] = m_options.measuredCounts
            ? tactileGlove::surfaceResultant(model(Hand(array/tactileGlove::RegionsPerHand)).regions[array%tactileGlove::RegionsPerHand],m_values[array])
            : sum;
        if (paired) {
            if (!gap) gap.emplace();
            auto &pair = *gap;
            const auto &samples = (*alignedGaps)[array].value();
            for (int side = 0; side < 2; ++side) {
                const int patch = array + side;
                const int count = tactileGlove::patchLayout(patch % tactileGlove::RegionsPerHand).nativeCount;
                for (int p = 0; p < count; ++p) {
                    const auto value = tactileGlove::displayForce(samples[side][p], baseline[patch][p], noiseThreshold);
                    if (!redraw) redraw = changed(value, pair[side][p]);
                    pair[side][p] = value;
                }
            }
        }
    }
    if (redraw) update();
}

TactileGloveCanvas::CoverageReadings TactileGloveCanvas::coverageReadings(Hand hand, const tactileGlove::PressureSample &s, bool heat) const
{
    const int a = tactileGlove::arrayIndex(hand, s.nearRegion), b = tactileGlove::arrayIndex(hand, s.farRegion);
    if (!m_updateUs[a]) return {};
    if (a == b || (heat ? s.heatFarWeight : s.between) == 0 ||
        tactileGlove::replyTimesCompatible(m_updateUs[a], m_updateUs[b], m_options.crossRegionWindowUs))
        return {&m_values[a], &m_values[b]};
    const auto &pair = m_alignedGaps[std::min(a,b)];
    if (m_updateUs[b] && pair)
        return {&(*pair)[a > b], &(*pair)[b > a]};
    return {&m_values[a], nullptr};
}

void TactileGloveCanvas::setSelection(int array, int point, const QString &regionLabel)
{
    if (array != m_selectedArray || point != m_selectedPoint) m_inspecting = false;
    m_selectedArray = array;
    m_selectedPoint = point;
    m_selectedRegionLabel = regionLabel;
    update();
}

void TactileGloveCanvas::stopFocus()
{
    m_animation.stop();
    m_overview.reset();
    m_focusId = 0;
    m_contextOpacity = 1;
    m_returning = false;
    m_digit = {};
}

void TactileGloveCanvas::resetView()
{
    stopFocus();
    m_firstClickSelection.reset();
    m_camera.yaw = 0;
    m_camera.pitch = -9;
    m_fit = true;
    fitView();
    invalidateView();
}

void TactileGloveCanvas::frontView()
{
    stopFocus();
    m_firstClickSelection.reset();
    m_camera.yaw = m_camera.pitch = 0;
    m_fit = true;
    fitView();
    invalidateView();
}

TactileGloveCanvas::Camera TactileGloveCanvas::framedCamera(int finger, double pitch, double yaw) const
{
    QVector3D target;
    auto half = sceneSize() * .5f;
    if (finger) {
        const auto hand = Hand((finger - 1) / tactileGlove::FocusAreasPerHand);
        const auto &bounds = model(hand).fingerBounds[(finger - 1) % tactileGlove::FocusAreasPerHand];
        target = (bounds.minimum + bounds.maximum) * .5f + handOffset(hand);
        half = (bounds.maximum - bounds.minimum) * .5f;
    }
    if (m_options.mode == DisplayMode::DotMatrix && m_options.gain > 1) {
        const float room = float(tactileGlyphs::dotLiftMillimetres(tactileGlyphs::PressureColorMaximum, m_options.gain - 1));
        half += QVector3D(room, room, room);
    }
    const auto orbit = QQuaternion::fromEulerAngles(float(pitch), float(yaw), 0).conjugated();
    const double aspect = double(width()) / std::max(1, height());
    const double fitTangent = HalfFovTangent * (finger ? .68 : .83);
    double distance = 30;
    for (const float x : {-half.x(), half.x()}) {
        for (const float y : {-half.y(), half.y()}) {
            for (const float z : {-half.z(), half.z()}) {
                const auto corner = orbit.rotatedVector({x, y, z});
                const double extent = std::max(std::abs(corner.x()) / (fitTangent * std::max(.1, aspect)),
                                               std::abs(corner.y()) / fitTangent);
                distance = std::max(distance, corner.z() + extent);
            }
        }
    }
    if (!finger && m_hands == tactileGlove::DisplayHands::Both) distance *= 1.01;
    return {target, distance, pitch, yaw};
}

void TactileGloveCanvas::fitView()
{
    if (m_animation.state() == QAbstractAnimation::Running) {
        if (m_returning && !m_overviewFit) return;
        m_to = framedCamera(m_returning ? 0 : m_focusId, m_to.pitch, m_to.yaw);
    } else {
        m_camera = framedCamera(m_focusId, m_camera.pitch, m_camera.yaw);
    }
}

void TactileGloveCanvas::animateTo(const Camera &camera, double opacity)
{
    m_animation.stop();
    m_from = m_camera;
    m_to = camera;
    m_fromOpacity = m_contextOpacity;
    m_toOpacity = opacity;
    m_inspecting = false;
    m_animation.start();
    invalidateView();
}

const tactileGlove::ArrayReadings *TactileGloveCanvas::visibleValues(int array) const
{
    using namespace tactileGlove;
    if (array < 0 || array >= ArrayCount || !includes(Hand(array / RegionsPerHand)) || !m_updateUs[array])
        return nullptr;
    return &m_values[array];
}

void TactileGloveCanvas::focusSelection()
{
    using namespace tactileGlove;
    if (!visibleValues(m_selectedArray)) return;
    const auto hand = Hand(m_selectedArray / RegionsPerHand);
    const int id = fingerId(hand, model(hand).regions[m_selectedArray % RegionsPerHand].finger);
    if (m_focusId != id || m_returning || !m_fit) focusFinger(id);
    m_inspecting = true;
    update();
}

void TactileGloveCanvas::focusFinger(int id)
{
    if (!m_overview) {
        m_overview = m_camera;
        m_overviewFit = m_fit;
    }
    m_focusId = id;
    m_returning = false;
    m_fit = true;
    animateTo(framedCamera(id, 0, 0), FadedOpacity);
}

void TactileGloveCanvas::restoreOverview()
{
    if (!m_overview || m_returning) return;
    m_returning = true;
    animateTo(m_overviewFit ? framedCamera(0, m_overview->pitch, m_overview->yaw) : *m_overview, 1);
}

void TactileGloveCanvas::beginManualNavigation()
{
    m_animation.stop();
    m_firstClickSelection.reset();
    m_returning = false;
    m_contextOpacity = m_focusId ? FadedOpacity : 1;
    m_fit = false;
}

void TactileGloveCanvas::invalidateView()
{
    m_viewDirty = true;
    m_hits.clear();
    update();
}

bool TactileGloveCanvas::forceLayerVisible() const
{
    return m_animation.state() != QAbstractAnimation::Running || (m_options.measuredCounts && m_options.fullFingerCoverage);
}

void TactileGloveCanvas::ensureHousing()
{
    const bool moving = m_animation.state() == QAbstractAnimation::Running || (m_pressed != Qt::NoButton && m_dragged);
    const double nativeRatio = devicePixelRatioF();
    const double ratio = moving && RenderingSettings::instance()->lowCostRendering() ? std::min(nativeRatio, 1.) * .8 : nativeRatio;
    const QSize pixels = size() * ratio;
    if (!m_viewDirty && m_context.image.size() == pixels && m_context.image.devicePixelRatio() == ratio) return;
    const bool heatmap = m_options.mode == DisplayMode::NormalHeatmapShear && forceLayerVisible();
    m_backgroundOpacity = -1;
    m_context.prepare(pixels, ratio, heatmap);
    if (m_focusId) m_digit.prepare(pixels, ratio, heatmap);
    if (m_context.image.isNull() || (m_focusId && m_digit.image.isNull())) return;
    const TactileProjection projection(size(), m_camera.target, m_camera.distance, m_camera.pitch, m_camera.yaw);
    for (const auto hand : Hands) {
        if (!includes(hand) || !model(hand).valid) continue;
        const auto &glove = model(hand);
        const auto offset = handOffset(hand);
        m_projectedMesh.resizeForOverwrite(glove.vertices.size());
        auto *out = m_projectedMesh.data();
        for (const auto &point : glove.vertices) {
            const auto p = projection.project(point + offset);
            *out++ = {float(p.x() * ratio), float(p.y() * ratio), p.z() > 0 ? 1.f / p.z() : 0.f};
        }
        rasterize(glove, hand);
    }
    if (heatmap) {
        mapPressureSurface(m_context, projection, false);
        if (m_focusId) mapPressureSurface(m_digit, projection, true);
    }
    m_viewDirty = false;
}

void TactileGloveCanvas::paintEvent(QPaintEvent *)
{
    const bool fixed = !m_viewDirty;
    ensureHousing();
    QPainter painter(this);
    // Reuse opaque pixels only while the camera is still. Building this on
    // the first moving frame would add work to every drag/zoom event.
    const bool cache = fixed && !m_focusId && !m_viewDirty && !m_context.image.isNull() &&
        m_context.image.devicePixelRatio() == devicePixelRatioF() && m_context.image.sizeInBytes() <= 16 * 1024 * 1024;
    if (cache && m_backgroundOpacity != m_options.opacity) {
        if (m_background.size() != m_context.image.size())
            m_background = QImage(m_context.image.size(), QImage::Format_RGB32);
        if (!m_background.isNull()) {
            m_background.setDevicePixelRatio(m_context.image.devicePixelRatio());
            m_background.fill(tactileGlyphs::Background);
            QPainter base(&m_background);
            base.setOpacity(m_options.opacity);
            base.drawImage(rect(), m_context.image);
            m_backgroundOpacity = m_options.opacity;
        }
    }
    const bool useBackground = cache && m_backgroundOpacity == m_options.opacity;
    if (useBackground) painter.drawImage(QPointF{}, m_background);
    else painter.fillRect(rect(), tactileGlyphs::Background);
    m_hits.clear();
    if (m_viewDirty || m_context.image.isNull()) return;
    for (const auto hand : Hands) {
        if (includes(hand) && !model(hand).valid) {
            painter.setPen(QColor("#e8ecf2"));
            painter.drawText(rect(), Qt::AlignCenter, tr("Glove surface unavailable."));
            return;
        }
    }
    painter.setRenderHint(QPainter::SmoothPixmapTransform, m_context.image.devicePixelRatio() < devicePixelRatioF());
    painter.setRenderHint(QPainter::Antialiasing, !RenderingSettings::instance()->lowCostRendering());
    const TactileProjection projection(size(), m_camera.target, m_camera.distance, m_camera.pitch, m_camera.yaw);
    std::optional<tactile::Force> inspected;
    painter.setOpacity(m_options.opacity * m_contextOpacity);
    // The reduced-resolution motion preview still covers the full logical viewport.
    if (!useBackground) painter.drawImage(rect(), m_context.image);
    painter.setOpacity(m_contextOpacity);
    const auto extent = sceneSize();
    if (extent.y() > 0)
        tactileGlyphs::drawAxes(painter, projection, {-.57f * extent.x(), -.52f * extent.y(), 0}, .12f * extent.y());
    drawForces(painter, projection, false, inspected);
    if (m_focusId) {
        painter.setOpacity(m_options.opacity);
        painter.drawImage(rect(), m_digit.image);
        painter.setOpacity(1);
        drawForces(painter, projection, true, inspected);
    }
    if (inspected) {
        // Heatmaps have no point glyphs. Mark an inspected site without
        // obscuring its colour or changing the shared magnetic dot style.
        const auto selected = std::find_if(m_hits.cbegin(), m_hits.cend(), [this](const Hit &hit) {
            return hit.array == m_selectedArray && hit.point == m_selectedPoint;
        });
        if (m_options.mode == DisplayMode::NormalHeatmapShear && selected != m_hits.cend()) {
            const auto centre = selected->screen.toPointF();
            const double r = std::max(6., selected->radius + 2.);
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(QColor(12, 20, 34, 210), 3.5));
            painter.drawEllipse(centre, r, r);
            painter.setPen(QPen(Qt::white, 1.5));
            painter.drawEllipse(centre, r, r);
            painter.restore();
        }
        const auto id = m_selectedRegionLabel + QStringLiteral(" / ") + tactileGlove::patchLayout(m_selectedArray % tactileGlove::RegionsPerHand).label(m_selectedPoint);
        tactileGlyphs::drawInspection(painter, rect(), id, m_selectedPoint < tactileGlove::patchLayout(m_selectedArray % tactileGlove::RegionsPerHand).nativeCount
                                      ? (m_options.measuredCounts ? tr("SDK counts") : tr("Simulated counts")) : tr("Interpolated counts"), *inspected);
    }
}

void TactileGloveCanvas::drawForces(QPainter &painter, const TactileProjection &projection, bool focusedLayer,
                                   std::optional<tactile::Force> &inspected)
{
    if (!m_options.spatialReadings || !forceLayerVisible()) return;
    auto &layer = focusedLayer ? m_digit : m_context;
    const double ratio = layer.image.devicePixelRatio();
    const int width = layer.image.width(), height = layer.image.height();
    const auto *surfaceDepth = layer.inverseDepth.constData();
    const float *focusDepth = !focusedLayer && m_focusId ? m_digit.inverseDepth.constData() : nullptr;
    const auto visible = [&](const QVector3D &p) {
        if (p.z() <= 0 || p.x() < 0 || p.y() < 0 || p.x() * ratio >= width || p.y() * ratio >= height) return false;
        const auto at = qsizetype(p.y() * ratio) * width + int(p.x() * ratio);
        if (focusDepth && focusDepth[at] > 0 && m_digit.owners.constData()[at] == m_focusId) return false;
        return m_options.opacity == 0 || (p.z() - .35f) * surfaceDepth[at] <= 1.f;
    };

    using namespace tactileGlyphs;
    const Painter glyphs(painter, projection, resultantColor(palette()), m_options.arrowWidth);
    QVector<Dot> dots;
    const bool smooth = RenderingSettings::instance()->lowCostRendering();
    int capacity = 0;
    for (int r = 0; r < tactileGlove::RegionsPerHand; ++r) {
        const auto &layout = tactileGlove::patchLayout(r);
        capacity += m_options.interpolated ? int(layout.sites.size()) : layout.nativeCount;
    }
    if (m_hands == tactileGlove::DisplayHands::Both) capacity *= 2;
    if (m_options.mode != DisplayMode::NormalHeatmapShear) dots.reserve(capacity);
    m_hits.reserve(capacity);
    struct Resultant { QVector3D anchor; Arrow arrow; };
    QVector<Resultant> resultants;
    QVector<ShearGlyph> shears;
    const bool normalForceMode = tactileGlove::isNormalForceMode(m_options.mode);
    const bool showShear = m_options.shearArrows && (!m_focusId || focusedLayer);
    const bool heatmap = m_options.mode == DisplayMode::NormalHeatmapShear;
    if (heatmap) drawPressureSurface(painter, layer);
    const bool dotMatrix = m_options.mode == DisplayMode::DotMatrix;
    const bool pointVectors = m_options.mode == DisplayMode::Xyz && (m_options.pointArrows || m_options.componentArrows);
    const bool arrayVectors = m_options.mode == DisplayMode::Xyz && m_options.resultantArrows;
    if (arrayVectors) resultants.reserve(tactileGlove::ArrayCount);
    if (showShear) shears.reserve(focusedLayer ? 42 : tactileGlove::ArrayCount);
    const double gain = m_options.gain;
    // A depth change also moves an off-centre point on screen. Bound that displacement over this viewport.
    const double perspectiveBound = 1 + std::hypot(this->width(), this->height()) * HalfFovTangent / this->height();
    for (const auto hand : Hands) {
        if (!includes(hand)) continue;
        const auto offset = handOffset(hand);
        const auto &glove = model(hand);
        const auto first = m_updateUs.begin() + tactileGlove::arrayIndex(hand, 0);
        if (std::none_of(first, first + tactileGlove::RegionsPerHand, [](auto time) { return time != 0; })) continue;
        const auto drawPoint = [&](const tactileGlove::SensorPoint &point, const tactileGlove::TangentBasis &basis, const tactile::Force &value,
                                   const QColor &color, int array, int index, double maxReachMm = 0.) {
            const auto surface = point.position + offset;
            if ((array < 0 || normalForceMode) && !projection.facesCamera(surface, point.normal)) return;
            const float lift = dotMatrix ? float(dotLiftMillimetres(value.z, gain)) : 0;
            const auto position = surface + point.normal * (.45f + lift);
            const auto screen = projection.project(position);
            if (!visible(screen)) return;
            const auto &layout = tactileGlove::patchLayout(array >= 0 ? array % tactileGlove::RegionsPerHand : 0);
            const double units = array >= 0 && index < layout.nativeCount ? MeasuredRadius : InterpolatedRadius;
            double radius = screenDotRadius(projection, dotMatrix ? DotMatrixRadius : units, screen.z());
            // Keep adjacent virtual dots distinguishable when the overview fits both hands.
            if (array < 0) radius = std::min(radius, std::max(.75, projection.pixels(.7, screen.z())));
            if (!heatmap) dots.append({screen, radius, color});
            if (array >= 0) {
                m_hits.append({screen, radius, array, index});
                if (m_inspecting && array == m_selectedArray && index == m_selectedPoint) inspected = value;
                if (showShear && index < layout.nativeCount && (focusedLayer || index == layout.referencePoint)
                    && (normalForceMode || projection.facesCamera(surface, point.normal))) {
                    const auto &region = glove.regions[array % tactileGlove::RegionsPerHand];
                    const auto force = m_confirmedShear
                        ? (focusedLayer ? (*m_confirmedShear)[array].points[index] : (*m_confirmedShear)[array].resultant)
                        : (focusedLayer ? value : tactileGlove::surfaceResultant(region, m_values[array]));
                    shears.append({position, region.tangents[index].vector(force), screen.toPointF(), radius});
                }
            }
            if (!pointVectors) return;
            if (array < 0 && m_options.arrowWidth <= 1 && maxReachMm < screen.z() - 1
                && projection.pixels(maxReachMm, screen.z() - float(maxReachMm)) * perspectiveBound <= radius + .5)
                return; // The virtual arrow cannot project a discernible direction beyond its dot.
            const auto axes = forceAxes(point.normal, m_options.reverseZ, m_options.measuredCounts ? &basis : nullptr);
            const Dot *cover = focusedLayer || m_contextOpacity == 1 ? &dots.back() : nullptr;
            if (m_options.pointArrows)
                glyphs.drawPointArrow(position, surfaceArrow(value, axes, PointScale, gain), units, cover);
            if (m_options.componentArrows) {
                const double counts[]{value.x, value.y, value.z};
                for (int axis = 0; axis < 3; ++axis) {
                    const double length = arrowLength(std::abs(counts[axis]), ComponentScale.unitsPerCount * gain,
                                                      ComponentScale.maximum);
                    glyphs.drawComponentArrow(position, {counts[axis] < 0 ? -axes[axis] : axes[axis], length}, axis, cover);
                }
            }
        };
        if (m_options.fullFingerCoverage && !heatmap) {
            const auto &coverage = tactileGlove::fingerCoverage(hand, m_options.interpolated);
            for (int finger = 0; finger < tactileGlove::FingersPerHand; ++finger) {
                if ((m_focusId == tactileGlove::fingerId(hand, tactileGlove::Finger(finger))) != focusedLayer) continue;
                for (const auto &point : coverage[finger]) {
                    const auto values = coverageReadings(hand, point.sample, false);
                    if (!values.nearValues) continue;
                    const auto value = m_options.measuredCounts ? point.measuredForce(*values.nearValues, values.farValues)
                                                                : point.sample.force(*values.nearValues, values.farValues);
                    const auto color = forceColor(value.z).toRgb();
                    double reach = 0;
                    if (pointVectors && m_options.arrowWidth <= 1) {
                        if (m_options.pointArrows) reach = forceArrow(value, PointScale, gain).length;
                        if (m_options.componentArrows) {
                            const double largest = std::max({std::abs(value.x), std::abs(value.y), std::abs(value.z)});
                            reach = std::max(reach, arrowLength(largest, ComponentScale.unitsPerCount * gain, ComponentScale.maximum));
                        }
                        if (reach > 0) reach = (reach + 3) * MillimetresPerUnit; // Include the arrowhead.
                    }
                    drawPoint(point.surface, point.tangents, value, color, -1, -1, reach);
                }
            }
        }
        for (int regionIndex = 0; regionIndex < tactileGlove::RegionsPerHand; ++regionIndex) {
            const auto &region = glove.regions[regionIndex];
            if ((m_focusId == tactileGlove::fingerId(hand, region.finger)) != focusedLayer) continue;
            const int array = tactileGlove::arrayIndex(hand, regionIndex);
            if (!m_updateUs[array]) continue;
            const auto &layout = tactileGlove::patchLayout(regionIndex);
            const int pointCount = m_options.interpolated ? int(layout.sites.size()) : layout.nativeCount;
            for (int i = 0; i < pointCount; ++i) {
                // Invisible heatmap hit targets need screen geometry only.
                const auto value = i < layout.nativeCount ? m_values[array][i] :
                    !heatmap || (m_inspecting && array == m_selectedArray && i == m_selectedPoint) ?
                        layout.sites[i].source.apply(m_values[array]) : tactile::Force{};
                drawPoint(region.points[i], region.tangents[i], value, heatmap ? QColor() : forceColor(value.z), array, i);
            }
            if (arrayVectors) {
                const auto &center = region.footprint[tactileGlove::FootprintNodes / 2];
                const auto anchor = center.position + offset + center.normal * .45f;
                const auto screen = projection.project(anchor);
                if (!visible(screen)) continue;
                // XYZ components use the reference taxel's axes even when the glyph is drawn between taxels.
                const auto axes = forceAxes(region.points[layout.referencePoint].normal, m_options.reverseZ,
                                            m_options.measuredCounts ? &region.tangents[layout.referencePoint] : nullptr);
                resultants.append({anchor, surfaceArrow(m_resultants[array], axes, ResultantScale, gain)});
            }
        }
    }
    if (smooth && dots.size() >= 96)
        drawRasterDots(painter, dots, m_dotImage, size(), devicePixelRatioF());
    else
        glyphs.drawDots(dots);
    for (const auto &resultant : resultants)
        glyphs.drawResultantArrow(resultant.anchor, resultant.arrow, m_options.resultantSize);
    drawShearArrows(painter, projection, shears, m_options, focusedLayer);
}

void TactileGloveCanvas::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (m_fit) fitView();
    invalidateView();
}

void TactileGloveCanvas::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton && event->button() != Qt::MiddleButton) return;
    m_pressed = event->button();
    m_dragged = false;
    m_press = m_previous = event->position();
    event->accept();
}

void TactileGloveCanvas::mouseMoveEvent(QMouseEvent *event)
{
    if (m_pressed == Qt::NoButton || !event->buttons().testFlag(m_pressed)) return;
    if (!m_dragged && (event->position() - m_press).manhattanLength() < QApplication::startDragDistance()) return;
    if (!m_dragged) beginManualNavigation();
    m_dragged = true;
    m_inspecting = false;
    const auto delta = event->position() - m_previous;
    m_previous = event->position();
    if (m_pressed == Qt::MiddleButton) {
        const float scale = float(2 * m_camera.distance * HalfFovTangent / std::max(1, height()));
        const auto orbit = QQuaternion::fromEulerAngles(float(m_camera.pitch), float(m_camera.yaw), 0);
        m_camera.target += orbit.rotatedVector(QVector3D(float(-delta.x()), float(delta.y()), 0) * scale);
    } else {
        m_camera.yaw = std::remainder(m_camera.yaw - delta.x() * .45, 360.);
        m_camera.pitch = std::clamp(m_camera.pitch - delta.y() * .45, -85., 85.);
    }
    event->accept();
    invalidateView();
}

const TactileGloveCanvas::Hit *TactileGloveCanvas::pointAt(const QPointF &position, double tolerance) const
{
    const Hit *closest = nullptr, *front = nullptr;
    double distance2 = tolerance * tolerance;
    for (const auto &hit : m_hits) {
        const auto delta = hit.screen.toPointF() - position;
        const auto next = QPointF::dotProduct(delta, delta);
        if (next <= hit.radius * hit.radius && (!front || hit.screen.z() < front->screen.z())) front = &hit;
        if (next < distance2) {
            distance2 = next;
            closest = &hit;
        }
    }
    return front ? front : closest;
}

TactileGloveCanvas::FingerSelection TactileGloveCanvas::fingerSelectionAt(const QPointF &position)
{
    using namespace tactileGlove;
    ensureHousing();
    if (m_viewDirty || !QRectF(rect()).contains(position)) return {};
    const double ratio = m_context.image.devicePixelRatio();
    const int x = int(position.x() * ratio), y = int(position.y() * ratio);
    if (!m_context.image.rect().contains(x, y)) return {};
    const auto at = qsizetype(y) * m_context.image.width() + x;
    const bool onFocusedFinger = m_focusId && m_digit.inverseDepth[at] > 0 && m_digit.owners[at] == m_focusId;
    if (const auto *hit = pointAt(position, 0)) {
        const auto hand = Hand(hit->array / RegionsPerHand);
        const int id = fingerId(hand, model(hand).regions[hit->array % RegionsPerHand].finger);
        if (!onFocusedFinger || id == m_focusId) return {id, hit->array, hit->point};
    }

    const bool useFocusedLayer = m_focusId && (onFocusedFinger || m_digit.inverseDepth[at] > m_context.inverseDepth[at]);
    const auto &layer = useFocusedLayer ? m_digit : m_context;
    const int id = layer.owners[at];
    if (!id) return {};

    const auto hand = Hand((id - 1) / FocusAreasPerHand);
    const auto finger = Finger((id - 1) % FocusAreasPerHand);
    const TactileProjection projection(size(), m_camera.target, m_camera.distance, m_camera.pitch, m_camera.yaw);
    const QPointF pixelCenter((x + .5) / ratio, (y + .5) / ratio);
    const auto surface = projection.unproject(pixelCenter, 1.f / layer.inverseDepth[at]) - handOffset(hand);
    if (finger == Finger::Palm) {
        PressureSample sample;
        if (!locatePressureSample(hand, finger, surface, false, sample) ||
            !visibleValues(arrayIndex(hand, sample.nearRegion))) return {};
    }
    FingerSelection selection{id};
    float closestDistance = std::numeric_limits<float>::infinity();
    for (const auto &region : model(hand).regions) {
        if (region.finger != finger) continue;
        const int count = patchLayout(region.index).nativeCount;
        for (int point = 0; point < count; ++point) {
            const float distance = (region.points[point].position - surface).lengthSquared();
            if (distance < closestDistance) {
                closestDistance = distance;
                selection = {id, arrayIndex(hand, region.index), point};
            }
        }
    }
    return selection;
}

void TactileGloveCanvas::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) return;
    m_pressed = Qt::NoButton; // Consume the matching release as part of the double-click.
    const auto selection = m_firstClickSelection ? *m_firstClickSelection : fingerSelectionAt(event->position());
    m_firstClickSelection.reset();
    if (selection.fingerId) {
        if (selection.array >= 0) emit pointSelected(selection.array, selection.point);
        focusFinger(selection.fingerId);
    } else {
        restoreOverview();
    }
    event->accept();
}

void TactileGloveCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != m_pressed) return;
    m_pressed = Qt::NoButton;
    if (m_dragged) {
        update(); // Restore native resolution after the interaction preview.
    } else if (event->button() == Qt::LeftButton) {
        m_firstClickSelection.reset();
        const auto selection = m_focusId ? fingerSelectionAt(event->position()) : FingerSelection{};
        if (m_focusId && selection.fingerId != m_focusId) {
            // Start returning on the first release. If Qt recognizes a double-click,
            // keep the original selection while the camera is already moving.
            m_firstClickSelection = selection;
            restoreOverview();
        } else {
            const auto *picked = pointAt(event->position(), 8);
            if (picked) emit pointSelected(picked->array, picked->point);
            m_inspecting = picked != nullptr;
            update();
        }
    }
    event->accept();
}

void TactileGloveCanvas::wheelEvent(QWheelEvent *event)
{
    const double steps = event->angleDelta().y() ? event->angleDelta().y() / 120. : event->pixelDelta().y() / 40.;
    if (!steps) return;
    beginManualNavigation();
    const double minimum = m_focusId ? 20. : sceneSize().length() * .5 + 12;
    m_camera.distance = std::clamp(m_camera.distance * std::pow(.88, steps), minimum, std::max(3500., minimum));
    event->accept();
    invalidateView();
}
