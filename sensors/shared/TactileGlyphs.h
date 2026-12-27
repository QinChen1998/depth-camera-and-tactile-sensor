#pragma once

#include <QColor>
#include <QVector>
#include <QVector3D>

class QPainter;
class QPalette;
class QRect;
class QString;
class TactileProjection;
namespace tactile { struct Force; }

namespace tactileGlyphs {

inline constexpr float MillimetresPerUnit = .1f;
inline constexpr double MeasuredRadius = 1.75;
inline constexpr double InterpolatedRadius = 1.25;
inline constexpr double DotMatrixRadius = 3.5;
inline constexpr double PressureColorMaximum = 2500;
inline constexpr double MinimumForce = 1e-6;
inline constexpr double MinimumGain = .1;
inline constexpr double MaximumDisplayGain = 100;
inline constexpr double MaximumSizeGain = 10;

struct ArrowScale { double unitsPerCount, maximum; };
inline constexpr ArrowScale PointScale{40.0 / 32767.0, 60};
inline constexpr ArrowScale ComponentScale{45.0 / 32767.0, 45};
inline constexpr ArrowScale ResultantScale{12.0 / 32767.0, 90};

inline const QColor Background("#161b22");
inline const QColor TextColor("#d2dce8");
inline const QColor Border("#455365");
inline const QColor AxisColors[]{QColor("#ff525d"), QColor("#48e58b"), QColor("#40baff")};

struct Arrow { QVector3D direction; double length = 0; };
struct Dot { QVector3D screen; double radius; QColor color; };

QColor forceColor(double pressureCounts);
QColor resultantColor(const QPalette &palette);
double dotLiftMillimetres(double pressureCounts, double gain);
double arrowLength(double magnitude, double unitsPerCount, double maximum);
Arrow forceArrow(const tactile::Force &force, ArrowScale scale, double gain);
double screenDotRadius(const TactileProjection &projection, double radius, float depth);

class Painter {
public:
    Painter(QPainter &painter, const TactileProjection &projection, const QColor &accent, double widthGain);
    void drawDots(QVector<Dot> &dots) const;
    void drawPointArrow(const QVector3D &anchor, const Arrow &arrow, double radius = MeasuredRadius, const Dot *cover = nullptr) const;
    void drawComponentArrow(const QVector3D &anchor, const Arrow &arrow, int axis, const Dot *cover = nullptr) const;
    void drawResultantArrow(const QVector3D &anchor, const Arrow &arrow, double sizeGain) const;

private:
    void drawArrow(const QVector3D &anchor, const Arrow &arrow, const QColor &color, double width, double size,
                   const Dot *cover) const;

    QPainter &m_painter;
    const TactileProjection &m_projection;
    QColor m_accent;
    double m_widthGain;
};

void drawAxes(QPainter &painter, const TactileProjection &projection, const QVector3D &origin, float length);
void drawInspection(QPainter &painter, const QRect &viewport, const QString &id, const QString &units,
                    const tactile::Force &force);

}
