#include "TactileGloveCanvas.h"
#include "TactileProjection.h"
#include "TactileSceneAdapter.h"
#include "../RenderingSettings.h"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>

namespace {

using tactileGlove::Hand;
using tactileGlove::model;
constexpr Hand Hands[]{Hand::Left, Hand::Right};
constexpr float HandGap = 24;
constexpr double HalfFovTangent = TactileProjection::HalfFovTangent;
const QColor Background("#171d27");

void drawHousing(QImage &image, QVector<float> &depth, const tactileGlove::Model &glove,
                 const QVector<QVector3D> &screen)
{
    const int width = image.width(), height = image.height();
    for (qsizetype i = 0; i < glove.indices.size(); i += 3) {
        const auto ia = glove.indices[i], ib = glove.indices[i + 1], ic = glove.indices[i + 2];
        const auto &a = screen[ia], &b = screen[ib], &c = screen[ic];
        if (std::min({a.z(), b.z(), c.z()}) <= 0) continue;
        const double minX = std::min({a.x(), b.x(), c.x()}), maxX = std::max({a.x(), b.x(), c.x()});
        const double minY = std::min({a.y(), b.y(), c.y()}), maxY = std::max({a.y(), b.y(), c.y()});
        if (maxX < 0 || maxY < 0 || minX >= width || minY >= height) continue;
        const int left = int(std::max(0., std::floor(minX))), right = int(std::min(width - 1., std::ceil(maxX)));
        const int top = int(std::max(0., std::floor(minY))), bottom = int(std::min(height - 1., std::ceil(maxY)));

        const double ux = b.y() - c.y(), uy = c.x() - b.x();
        const double vx = c.y() - a.y(), vy = a.x() - c.x();
        const double area = ux * (a.x() - c.x()) + uy * (a.y() - c.y());
        if (std::abs(area) < 1e-8) continue;
        const double invArea = 1 / area;
        const double invA = 1. / a.z(), invB = 1. / b.z(), invC = 1. / c.z();
        const auto shadeA = glove.shades[ia], shadeB = glove.shades[ib], shadeC = glove.shades[ic];
        for (int y = top; y <= bottom; ++y) {
            auto *pixels = reinterpret_cast<QRgb *>(image.scanLine(y));
            auto *rowDepth = depth.data() + qsizetype(y) * width;
            for (int x = left; x <= right; ++x) {
                const double dx = x + .5 - c.x(), dy = y + .5 - c.y();
                const double u = (ux * dx + uy * dy) * invArea;
                const double v = (vx * dx + vy * dy) * invArea;
                const double w = 1 - u - v;
                if (std::min({u, v, w}) < -1e-7) continue;
                const auto z = float(1 / (u * invA + v * invB + w * invC));
                if (z >= rowDepth[x]) continue;
                rowDepth[x] = z;
                const double shade = u * shadeA + v * shadeB + w * shadeC;
                pixels[x] = qRgb(qRound(176 * shade), qRound(193 * shade), qRound(212 * shade));
            }
        }
    }
}

void drawPressureArrow(QPainter &painter, QPointF start, QPointF end, QColor color)
{
    const auto delta = end - start;
    const double length = std::hypot(delta.x(), delta.y());
    if (length < 2.5) return;
    const auto along = delta / length;
    const auto back = end - along * std::min(4., length * .45);
    const auto side = QPointF(-along.y(), along.x()) * 1.9;
    painter.setPen(QPen(color, 1.05));
    painter.drawLine(start, back);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawPolygon(QPolygonF{end, back + side, back - side});
}

}

TactileGloveCanvas::TactileGloveCanvas(QWidget *parent) : QWidget(parent)
{
    setObjectName("tactileGloveScene");
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumSize(260, 200);
    connect(RenderingSettings::instance(), &RenderingSettings::lowCostRenderingChanged, this, qOverload<>(&QWidget::update));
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
    resetView();
}

void TactileGloveCanvas::setPreset(tactileGlove::Preset preset)
{
    m_preset = preset;
    update();
}

void TactileGloveCanvas::setPressureArrows(bool visible)
{
    m_arrows = visible;
    update();
}

void TactileGloveCanvas::resetView()
{
    m_yaw = 0;
    m_pitch = -9;
    m_fit = true;
    fitView();
    invalidateView();
}

void TactileGloveCanvas::frontView()
{
    m_yaw = m_pitch = 0;
    m_fit = true;
    fitView();
    invalidateView();
}

void TactileGloveCanvas::fitView()
{
    const auto half = sceneSize() * .5f;
    const auto orbit = QQuaternion::fromEulerAngles(float(m_pitch), float(m_yaw), 0).conjugated();
    const double aspect = double(width()) / std::max(1, height());
    const double fitTangent = HalfFovTangent * .83;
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
    m_distance = distance * (m_hands == tactileGlove::DisplayHands::Both ? 1.10 : 1.0);
    m_target = {};
}

void TactileGloveCanvas::invalidateView()
{
    m_housing = {};
    update();
}

void TactileGloveCanvas::renderHousing(const QSize &pixelSize, double pixelRatio)
{
    m_housing = QImage(pixelSize, QImage::Format_RGB32);
    if (m_housing.isNull()) return;
    m_housing.setDevicePixelRatio(pixelRatio);
    m_housing.fill(Background);
    m_depth.fill(std::numeric_limits<float>::infinity(), qsizetype(pixelSize.width()) * pixelSize.height());
    const TactileProjection projection(size(), m_target, m_distance, m_pitch, m_yaw);
    for (const auto hand : Hands) {
        if (!includes(hand) || !model(hand).valid) continue;
        const auto &glove = model(hand);
        const auto offset = handOffset(hand);
        QVector<QVector3D> vertices;
        vertices.reserve(glove.vertices.size());
        for (const auto &point : glove.vertices) {
            const auto p = projection.project(point + offset);
            vertices.append({float(p.x() * pixelRatio), float(p.y() * pixelRatio), p.z()});
        }
        drawHousing(m_housing, m_depth, glove, vertices);
    }
}

void TactileGloveCanvas::paintEvent(QPaintEvent *)
{
    const double ratio = devicePixelRatioF();
    const QSize pixelSize = size() * ratio;
    if (m_housing.size() != pixelSize || m_housing.devicePixelRatio() != ratio) renderHousing(pixelSize, ratio);
    QPainter painter(this);
    if (m_housing.isNull() || pixelSize.isEmpty()) {
        painter.fillRect(rect(), Background);
        return;
    }
    painter.drawImage(QPoint(), m_housing);
    painter.setRenderHint(QPainter::Antialiasing, !RenderingSettings::instance()->lowCostRendering());
    const TactileProjection projection(size(), m_target, m_distance, m_pitch, m_yaw);

    struct Dot { QPointF position; double radius; QColor color; };
    QVector<Dot> dots;
    dots.reserve(2 * tactileGlove::RegionsPerHand * tactileGlove::PointsPerRegion);
    for (const auto hand : Hands) {
        if (!includes(hand)) continue;
        if (!model(hand).valid) {
            painter.setPen(QColor("#e8ecf2"));
            painter.drawText(rect(), Qt::AlignCenter, tr("Glove surface unavailable."));
            return;
        }
        const auto offset = handOffset(hand);
        for (const auto &region : model(hand).regions) {
            for (int i = 0; i < tactileGlove::PointsPerRegion; ++i) {
                const auto &point = region.points[i];
                const auto position = point.position + offset + point.normal * .45f;
                const auto p = projection.project(position);
                if (p.z() <= 0 || p.x() < 0 || p.y() < 0 || p.x() * ratio >= pixelSize.width()
                    || p.y() * ratio >= pixelSize.height()) continue;
                const auto at = qsizetype(p.y() * ratio) * pixelSize.width() + int(p.x() * ratio);
                if (p.z() > m_depth[at] + .35f) continue;
                const float pressure = tactileGlove::samplePressure(m_preset, region, i);
                const auto color = TactileSceneAdapter::forceColor(pressure * TactileSceneAdapter::PressureColorMaximum);
                const double radius = std::clamp(projection.pixels(.9, p.z()), 1., 3.4);
                dots.append({p.toPointF(), radius, color});
                if (!m_arrows || pressure < .12f) continue;
                const auto end = projection.project(position + point.normal * (pressure * 13));
                if (end.z() > 0) drawPressureArrow(painter, p.toPointF(), end.toPointF(), color.lighter(135));
            }
        }
    }
    painter.setPen(Qt::NoPen);
    for (const auto &dot : dots) {
        painter.setBrush(dot.color);
        painter.drawEllipse(dot.position, dot.radius, dot.radius);
    }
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
    m_previous = event->position();
    event->accept();
}

void TactileGloveCanvas::mouseMoveEvent(QMouseEvent *event)
{
    if (!(event->buttons() & (Qt::LeftButton | Qt::MiddleButton))) return;
    const auto delta = event->position() - m_previous;
    m_previous = event->position();
    m_fit = false;
    if (event->buttons() & Qt::MiddleButton) {
        const float scale = float(2 * m_distance * HalfFovTangent / std::max(1, height()));
        const auto orbit = QQuaternion::fromEulerAngles(float(m_pitch), float(m_yaw), 0);
        m_target += orbit.rotatedVector(QVector3D(float(-delta.x()), float(delta.y()), 0) * scale);
    } else {
        m_yaw = std::remainder(m_yaw - delta.x() * .45, 360.);
        m_pitch = std::clamp(m_pitch - delta.y() * .45, -85., 85.);
    }
    event->accept();
    invalidateView();
}

void TactileGloveCanvas::wheelEvent(QWheelEvent *event)
{
    const double steps = event->angleDelta().y() ? event->angleDelta().y() / 120. : event->pixelDelta().y() / 40.;
    if (!steps) return;
    m_fit = false;
    const double minimum = sceneSize().length() * .5 + 12;
    m_distance = std::clamp(m_distance * std::pow(.88, steps), minimum, std::max(3500., minimum));
    event->accept();
    invalidateView();
}
