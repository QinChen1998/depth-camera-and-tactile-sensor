#include "TactileGloveCanvas.h"
#include "TactileGlyphs.h"
#include "TactileProjection.h"
#include "../RenderingSettings.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>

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

// Draw thousands of small solid circles into one reusable layer in low-cost mode.
// Sorting by camera depth also handles overlapping lifted dots and transparent housing.
void drawRasterDots(QPainter &painter, QVector<tactileGlyphs::Dot> &dots, QImage &image, QSize size, qreal ratio)
{
    const QSize pixels = size * ratio;
    if (image.size() != pixels) image = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::transparent);
    std::sort(dots.begin(), dots.end(), [](const auto &a, const auto &b) { return a.screen.z() > b.screen.z(); });
    const int width = image.width(), height = image.height();
    auto *buffer = reinterpret_cast<QRgb *>(image.bits());
    if (!buffer) return;
    for (const auto &dot : dots) {
        const double x = dot.screen.x() * ratio - .5, y = dot.screen.y() * ratio - .5, r = dot.radius * ratio;
        const int top = std::max(0, int(std::ceil(y - r))), bottom = std::min(height - 1, int(std::floor(y + r)));
        const QRgb color = dot.color.rgb();
        for (int row = top; row <= bottom; ++row) {
            const double dy = row - y, halfWidth = std::sqrt(std::max(0., r * r - dy * dy));
            const int left = std::max(0, int(std::ceil(x - halfWidth)));
            const int right = std::min(width - 1, int(std::floor(x + halfWidth)));
            if (left <= right) std::fill_n(buffer + qsizetype(row) * width + left, right - left + 1, color);
        }
    }
    painter.drawImage(QPointF(0, 0), image);
}

}

void TactileGloveCanvas::HousingLayer::prepare(QSize size, double ratio, bool heatmap)
{
    if (image.size() != size) image = QImage(size, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::transparent);
    inverseDepth.fill(0, qsizetype(size.width()) * size.height());
    owners.fill(0, inverseDepth.size());
    for (auto &pixels : heatPixels) pixels.clear();
    if (heatmap) {
        palmarShade.fill(0, inverseDepth.size());
        if (heatImage.size() != size) heatImage = QImage(size, QImage::Format_ARGB32_Premultiplied);
        heatImage.setDevicePixelRatio(ratio);
        heatImage.fill(Qt::transparent);
    } else {
        palmarShade.clear();
        heatImage = {};
    }
}

void TactileGloveCanvas::rasterize(const tactileGlove::Model &glove, const QVector<QVector3D> &screen)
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
    const auto emphasis = [&](quint32 index) {
        const auto vertex = glove.vertexFingers[index];
        return vertex.id == m_focusId ? int(vertex.emphasis) : 0;
    };
    for (qsizetype i = 0; i < glove.indices.size(); i += 3) {
        const auto ia = glove.indices[i], ib = glove.indices[i + 1], ic = glove.indices[i + 2];
        const auto &a = screen[ia], &b = screen[ib], &c = screen[ic];
        if (std::min({a.z(), b.z(), c.z()}) <= 0) continue;
        const double ux = b.y() - c.y(), uy = c.x() - b.x();
        const double vx = c.y() - a.y(), vy = a.x() - c.x();
        const double area = ux * (a.x() - c.x()) + uy * (a.y() - c.y());
        // Both closed meshes have outward winding, including the inside of the cuff.
        if (area >= -1e-8) continue;
        const double minX = std::min({a.x(), b.x(), c.x()}), maxX = std::max({a.x(), b.x(), c.x()});
        const double minY = std::min({a.y(), b.y(), c.y()}), maxY = std::max({a.y(), b.y(), c.y()});
        if (maxX < 0 || maxY < 0 || minX >= width || minY >= height) continue;
        const int left = int(std::max(0., std::ceil(minX - .5))), right = int(std::min(width - 1., std::floor(maxX - .5)));
        const int top = int(std::max(0., std::ceil(minY - .5))), bottom = int(std::min(height - 1., std::floor(maxY - .5)));
        const double du = ux / area, dv = vx / area, dx = left + .5 - c.x();
        const double shadeC = glove.shades[ic], shadeAC = glove.shades[ia] - shadeC, shadeBC = glove.shades[ib] - shadeC;
        const auto owner = glove.faceFingers[i / 3];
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
            const double dy = y + .5 - c.y();
            double u = du * dx + uy / area * dy, v = dv * dx + vy / area * dy;
            const qsizetype row = qsizetype(y) * width;
            for (int x = left; x <= right; ++x, u += du, v += dv) {
                if (u < -1e-7 || v < -1e-7 || u + v > 1.0000001) continue;
                const float invZ = float(c.z() + u * (a.z() - c.z()) + v * (b.z() - c.z()));
                const auto at = row + x;
                if (invZ <= target.depth[at]) continue;
                target.depth[at] = invZ;
                const double shade = shadeC + u * shadeAC + v * shadeBC;
                const auto color = housingColor(shade);
                if (softenBase) {
                    const double weight = (wa * u * a.z() + wb * v * b.z() + wc * (1 - u - v) * c.z()) / invZ;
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
    m_receivedUs.fill(1);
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
                                    double noiseThreshold, const std::array<quint64,tactileGlove::ArrayCount> *receivedUs,
                                    const tactileGlove::AlignedGapReadings *alignedGaps, const tactileGlove::ShearOverlay *confirmedShear)
{
    if (confirmedShear) m_confirmedShear = *confirmedShear;
    else m_confirmedShear.reset();
    if (receivedUs) m_receivedUs=*receivedUs; else m_receivedUs.fill(1);
    for (int array = 0; array < tactileGlove::ArrayCount; ++array) {
        m_alignedGaps[array].reset();
        tactile::Force sum;
        if (!m_receivedUs[array]) { m_values[array]={}; m_resultants[array]={}; continue; }
        for (int point = 0; point < tactileGlove::patchLayout(array % tactileGlove::RegionsPerHand).nativeCount; ++point) {
            m_values[array][point] = tactileGlove::displayForce(raw[array][point], baseline[array][point], noiseThreshold);
            sum += m_values[array][point];
        }
        m_resultants[array] = m_options.measuredCounts
            ? tactileGlove::surfaceResultant(model(Hand(array/tactileGlove::RegionsPerHand)).regions[array%tactileGlove::RegionsPerHand],m_values[array])
            : sum;
        if (alignedGaps && (*alignedGaps)[array] && array % tactileGlove::RegionsPerHand + 1 < tactileGlove::RegionsPerHand) {
            auto &pair = m_alignedGaps[array].emplace();
            const auto &samples = (*alignedGaps)[array].value();
            for (int side = 0; side < 2; ++side) {
                const int patch = array + side;
                const int count = tactileGlove::patchLayout(patch % tactileGlove::RegionsPerHand).nativeCount;
                for (int p = 0; p < count; ++p)
                    pair[side][p] = tactileGlove::displayForce(samples[side][p], baseline[patch][p], noiseThreshold);
            }
        }
    }
    update();
}

TactileGloveCanvas::CoverageReadings TactileGloveCanvas::coverageReadings(Hand hand, const tactileGlove::PressureSample &s, bool heat) const
{
    const int a = tactileGlove::arrayIndex(hand, s.nearRegion), b = tactileGlove::arrayIndex(hand, s.farRegion);
    if (!m_receivedUs[a]) return {};
    if (a == b || (heat ? s.heatFarWeight : s.between) == 0 ||
        tactileGlove::replyTimesCompatible(m_receivedUs[a], m_receivedUs[b], m_options.crossRegionWindowUs))
        return {&m_values[a], &m_values[b]};
    const auto &pair = m_alignedGaps[std::min(a,b)];
    if (m_receivedUs[b] && pair)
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
        const auto hand = Hand((finger - 1) / tactileGlove::FingersPerHand);
        const auto &bounds = model(hand).fingerBounds[(finger - 1) % tactileGlove::FingersPerHand];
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
    if (!finger && m_hands == tactileGlove::DisplayHands::Both) distance *= 1.10;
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
    m_context.prepare(pixels, ratio, heatmap);
    if (m_focusId) m_digit.prepare(pixels, ratio, heatmap);
    if (m_context.image.isNull() || (m_focusId && m_digit.image.isNull())) return;
    const TactileProjection projection(size(), m_camera.target, m_camera.distance, m_camera.pitch, m_camera.yaw);
    for (const auto hand : Hands) {
        if (!includes(hand) || !model(hand).valid) continue;
        const auto &glove = model(hand);
        const auto offset = handOffset(hand);
        m_projectedMesh.resize(glove.vertices.size());
        auto *out = m_projectedMesh.data();
        for (const auto &point : glove.vertices) {
            const auto p = projection.project(point + offset);
            *out++ = {float(p.x() * ratio), float(p.y() * ratio), p.z() > 0 ? 1.f / p.z() : 0.f};
        }
        rasterize(glove, m_projectedMesh);
    }
    if (heatmap) {
        mapPressureSurface(m_context, projection, false);
        if (m_focusId) mapPressureSurface(m_digit, projection, true);
    }
    m_viewDirty = false;
}

void TactileGloveCanvas::paintEvent(QPaintEvent *)
{
    ensureHousing();
    QPainter painter(this);
    painter.fillRect(rect(), tactileGlyphs::Background);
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
    painter.drawImage(rect(), m_context.image);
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
    const float *focusDepth = !focusedLayer && m_focusId ? m_digit.inverseDepth.constData() : nullptr;
    const auto visible = [&](const QVector3D &p) {
        if (p.z() <= 0 || p.x() < 0 || p.y() < 0 || p.x() * ratio >= width || p.y() * ratio >= height) return false;
        const auto at = qsizetype(p.y() * ratio) * width + int(p.x() * ratio);
        if (focusDepth && focusDepth[at] > 0 && m_digit.owners.constData()[at] == m_focusId) return false;
        return m_options.opacity == 0 || (p.z() - .35f) * layer.inverseDepth[at] <= 1.f;
    };

    using namespace tactileGlyphs;
    const Painter glyphs(painter, projection, resultantColor(palette()), m_options.arrowWidth);
    QVector<Dot> dots;
    bool visibleVirtualDots = false;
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
    const double gain = m_options.gain;
    // A depth change also moves an off-centre point on screen. Bound that displacement over this viewport.
    const double perspectiveBound = 1 + std::hypot(this->width(), this->height()) * HalfFovTangent / this->height();
    for (const auto hand : Hands) {
        if (!includes(hand)) continue;
        const auto offset = handOffset(hand);
        const auto &glove = model(hand);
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
            } else {
                visibleVirtualDots = true;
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
            if (!m_receivedUs[array]) continue;
            const auto &layout = tactileGlove::patchLayout(regionIndex);
            const int pointCount = m_options.interpolated ? int(layout.sites.size()) : layout.nativeCount;
            for (int i = 0; i < pointCount; ++i) {
                const auto value = tactileGlove::samplePoint(regionIndex, m_values[array], i);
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
    if (visibleVirtualDots && RenderingSettings::instance()->lowCostRendering())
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

    const auto hand = Hand((id - 1) / FingersPerHand);
    const auto finger = Finger((id - 1) % FingersPerHand);
    const TactileProjection projection(size(), m_camera.target, m_camera.distance, m_camera.pitch, m_camera.yaw);
    const QPointF pixelCenter((x + .5) / ratio, (y + .5) / ratio);
    const auto surface = projection.unproject(pixelCenter, 1.f / layer.inverseDepth[at]) - handOffset(hand);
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
