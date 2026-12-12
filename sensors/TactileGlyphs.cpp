#include "TactileGlyphs.h"
#include "TactileFrame.h"
#include "TactileProjection.h"

#include <QPainter>
#include <QPalette>
#include <algorithm>
#include <cmath>

namespace tactileGlyphs {

QColor forceColor(double pressureCounts)
{
    const double pressure = std::isfinite(pressureCounts) ? std::clamp(pressureCounts / PressureColorMaximum, 0., 1.) : 0;
    return QColor::fromHsvF(float((210 - 210 * pressure) / 360), .65f, .8f);
}

QColor resultantColor(const QPalette &palette)
{
    return palette.color(QPalette::Highlight).lighter(145);
}

double dotLiftMillimetres(double pressureCounts, double gain)
{
    if (!std::isfinite(pressureCounts)) return 0;
    return std::max(0., pressureCounts) * ComponentScale.unitsPerCount * gain * MillimetresPerUnit;
}

double arrowLength(double magnitude, double unitsPerCount, double maximum)
{
    if (!std::isfinite(magnitude) || magnitude <= MinimumForce
        || !std::isfinite(unitsPerCount) || unitsPerCount <= 0 || !std::isfinite(maximum) || maximum <= 0) return 0;
    return std::min(maximum, magnitude * unitsPerCount);
}

Arrow forceArrow(const tactile::Force &force, ArrowScale scale, double gain)
{
    const double magnitude = std::hypot(force.x, force.y, force.z);
    const double length = arrowLength(magnitude, scale.unitsPerCount * gain, scale.maximum);
    if (length <= 0) return {};
    return {{float(force.x / magnitude), float(force.y / magnitude), float(force.z / magnitude)}, length};
}

Painter::Painter(QPainter &painter, const TactileProjection &projection, const QColor &accent, double widthGain)
    : m_painter(painter), m_projection(projection), m_accent(accent), m_widthGain(widthGain)
{
}

double screenDotRadius(const TactileProjection &projection, double radius, float depth)
{
    return std::max(1.5, projection.pixels(radius * MillimetresPerUnit, depth));
}

void Painter::drawDots(QVector<Dot> &dots) const
{
    std::sort(dots.begin(), dots.end(), [](const Dot &a, const Dot &b) { return a.screen.z() > b.screen.z(); });
    m_painter.setPen(Qt::NoPen);
    for (const auto &dot : dots) {
        m_painter.setBrush(dot.color);
        m_painter.drawEllipse(dot.screen.toPointF(), dot.radius, dot.radius);
    }
}

void Painter::drawPointArrow(const QVector3D &anchor, const Arrow &arrow, double radius, const Dot *cover) const
{
    drawArrow(anchor, arrow, TextColor, radius * m_widthGain, 1, cover);
}

void Painter::drawComponentArrow(const QVector3D &anchor, const Arrow &arrow, int axis, const Dot *cover) const
{
    drawArrow(anchor, arrow, AxisColors[axis], MeasuredRadius * m_widthGain, 1, cover);
}

void Painter::drawResultantArrow(const QVector3D &anchor, const Arrow &arrow, double sizeGain) const
{
    drawArrow(anchor, arrow, m_accent, MeasuredRadius * m_widthGain, sizeGain, nullptr);
}

void Painter::drawArrow(const QVector3D &anchor, const Arrow &arrow, const QColor &color, double width, double size,
                        const Dot *cover) const
{
    if (arrow.length <= 0) return;
    const auto tail = cover ? cover->screen : m_projection.project(anchor);
    const auto end = m_projection.project(anchor + arrow.direction * float(arrow.length * size * MillimetresPerUnit));
    const auto tip = m_projection.project(anchor + arrow.direction * float((arrow.length + 3) * size * MillimetresPerUnit));
    if (tail.z() <= 0 || end.z() <= 0 || tip.z() <= 0) return;
    const auto start = tail.toPointF();
    const auto shaftEnd = end.toPointF();
    const auto head = tip.toPointF();
    const auto offset = head - start;
    const double extentSquared = QPointF::dotProduct(offset, offset);
    if (extentSquared < .05 * .05) return;
    const double shaft = std::max(.8, m_projection.pixels(width * size * MillimetresPerUnit, end.z()));
    const auto normal = QPointF(-offset.y(), offset.x()) * (shaft / std::sqrt(extentSquared));
    if (cover) {
        // Cull only when the opaque part of the later dot covers the round shaft
        // and all three vertices of the head, including the wider base corners.
        const double interior = cover->radius - .5;
        const double room = interior - .5 * shaft;
        const auto base = shaftEnd - start;
        const double length2 = QPointF::dotProduct(base, base);
        const double corner2 = length2 + shaft * shaft + 2 * std::abs(QPointF::dotProduct(base, normal));
        if (room >= 0 && length2 <= room * room && std::max(extentSquared, corner2) <= interior * interior)
            return;
    }
    m_painter.setPen(QPen(color, shaft, Qt::SolidLine, Qt::RoundCap));
    m_painter.drawLine(start, shaftEnd);
    m_painter.setPen(Qt::NoPen);
    m_painter.setBrush(color);
    const QPointF triangle[]{head, shaftEnd + normal, shaftEnd - normal};
    m_painter.drawPolygon(triangle, 3);
}

void drawAxes(QPainter &painter, const TactileProjection &projection, const QVector3D &origin, float length)
{
    const auto centre = projection.project(origin);
    if (centre.z() <= 0) return;
    const QVector3D axes[]{{length, 0, 0}, {0, length, 0}, {0, 0, -length}};
    for (int i = 0; i < 3; ++i) {
        const auto end = projection.project(origin + axes[i]);
        if (end.z() <= 0) continue;
        painter.setPen(AxisColors[i]);
        painter.drawLine(centre.toPointF(), end.toPointF());
        painter.drawText(end.toPointF() + QPointF(3, -3), QString(QChar('X' + i)));
    }
}

void drawInspection(QPainter &painter, const QRect &viewport, const QString &id, const QString &units,
                    const tactile::Force &force)
{
    const auto text = QStringLiteral("%1\n%2  X %3  Y %4  Z %5").arg(id, units)
        .arg(force.x, 0, 'f', 0).arg(force.y, 0, 'f', 0).arg(force.z, 0, 'f', 0);
    auto bounds = painter.fontMetrics().boundingRect(viewport.adjusted(0, 0, -24, 0), Qt::TextWordWrap, text);
    bounds.adjust(-6, -4, 6, 4);
    bounds.moveBottomLeft(QPoint(viewport.left() + 6, viewport.bottom() - 5));
    painter.setPen(Border);
    painter.setBrush(Background);
    painter.drawRect(bounds);
    painter.setPen(TextColor);
    painter.drawText(bounds.adjusted(6, 4, -6, -4), Qt::TextWordWrap, text);
}

}
