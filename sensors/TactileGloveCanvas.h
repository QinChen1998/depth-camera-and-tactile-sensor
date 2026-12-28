#pragma once

#include "TactileGloveShear.h"

#include <QGradient>
#include <QImage>
#include <QVariantAnimation>
#include <QWidget>
#include <optional>

class TactileProjection;
class TactileGloveCanvas final : public QWidget {
    Q_OBJECT
public:
    struct Options {
        tactileGlove::DisplayMode mode = tactileGlove::DisplayMode::Xyz;
        bool measuredCounts = false, spatialReadings = true;
        bool reverseZ = false, interpolated = false, fullFingerCoverage = false;
        bool modelColorAtRest = true;
        float heatmapGain = 1.f;
        bool pointArrows = false, componentArrows = true, resultantArrows = true, shearArrows = false;
        double opacity = .45, gain = 1, arrowWidth = 1, resultantSize = 1;
        quint64 crossRegionWindowUs = 10000;
    };

    explicit TactileGloveCanvas(QWidget *parent = nullptr);
    void setHands(tactileGlove::DisplayHands hands);
    void setOptions(const Options &options);
    void setReadings(const tactileGlove::Readings &raw, const tactileGlove::Readings &baseline, double noiseThreshold,
                     const std::array<quint64,tactileGlove::ArrayCount> *updateUs = nullptr,
                     const tactileGlove::AlignedGapReadings *alignedGaps = nullptr,
                     const tactileGlove::ShearOverlay *confirmedShear = nullptr);
    void setSelection(int array, int point, const QString &regionLabel);
    void focusSelection();
    const tactileGlove::ArrayReadings *visibleValues(int array) const;
    void resetView();
    void frontView();
    double cameraDistance() const { return m_camera.distance; }
    const Options &options() const { return m_options; }
    float pressureScaleMaximum() const;
    QGradientStops heatmapScaleStops() const;

signals:
    void pointSelected(int array, int point);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;

private:
    static QRgb housingColor(double shade) { return qRgb(qRound(176 * shade), qRound(193 * shade), qRound(212 * shade)); }
    struct Camera {
        QVector3D target;
        double distance = 500, pitch = -9, yaw = 0;
    };
    struct HousingLayer {
        QImage image;
        QVector<float> inverseDepth;
        QVector<quint8> owners;
        // The curved-surface search only runs when the projection changes. Keep
        // four local taps per pixel and allocate opposite taps only in a gap.
        using NormalValues = std::array<float, tactileGlove::WireSlots>;
        struct HeatTaps {
            std::array<float, 4> weights;
            std::array<quint8, 4> nodes;
            float scale;
            float apply(const NormalValues &z) const {
                float sum = 0;
                for (int i = 0; i < 4; ++i) sum += weights[i] * z[nodes[i]];
                return scale * sum;
            }
        };
        struct HeatPixel { HeatTaps local; int offset; quint8 shade, opacity; };
        struct HeatBlend { HeatTaps opposite; float fallback; };
        struct HeatBatch {
            QVector<HeatPixel> sites;
            QVector<HeatBlend> blend;
            NormalValues local{}, opposite{};
            bool valid = false, paired = false, visible = false;
        };
        QImage heatImage;
        QVector<quint8> palmarShade;
        QVector<HeatBatch> heatBatches;
        float lastGain = -1;
        bool lastRestColor = true;
        void prepare(QSize size, double ratio, bool heatmap);
    };
    struct Hit { QVector3D screen; double radius; int array, point; };
    struct FingerSelection { int fingerId = 0, array = -1, point = -1; };
    bool includes(tactileGlove::Hand hand) const;
    bool forceLayerVisible() const;
    struct CoverageReadings { const tactileGlove::ArrayReadings *nearValues, *farValues; };
    CoverageReadings coverageReadings(tactileGlove::Hand hand, const tactileGlove::PressureSample &sample, bool heat) const;
    QVector3D sceneSize() const;
    QVector3D handOffset(tactileGlove::Hand hand) const;
    void fitView();
    Camera framedCamera(int finger, double pitch, double yaw) const;
    void focusFinger(int id);
    void restoreOverview();
    void animateTo(const Camera &camera, double contextOpacity);
    void stopFocus();
    void beginManualNavigation();
    void invalidateView();
    void ensureHousing();
    void rasterize(const tactileGlove::Model &glove, tactileGlove::Hand hand);
    void mapPressureSurface(HousingLayer &layer, const TactileProjection &projection, bool focusedLayer);
    void drawPressureSurface(QPainter &painter, HousingLayer &layer);
    void drawForces(QPainter &painter, const TactileProjection &projection, bool focusedLayer,
                    std::optional<tactile::Force> &inspected);
    const Hit *pointAt(const QPointF &position, double tolerance) const;
    FingerSelection fingerSelectionAt(const QPointF &position);

    HousingLayer m_context, m_digit;
    QImage m_dotImage, m_background;
    double m_backgroundOpacity = -1;
    struct ProjectedVertex { float x, y, inverseZ; };
    QVector<ProjectedVertex> m_projectedMesh;
    QVector<Hit> m_hits;
    QPointF m_previous, m_press;
    tactileGlove::DisplayHands m_hands = tactileGlove::DisplayHands::Both;
    tactileGlove::Readings m_values{};
    tactileGlove::AlignedGapReadings m_alignedGaps{};
    std::optional<tactileGlove::ShearOverlay> m_confirmedShear;
    std::array<quint64,tactileGlove::ArrayCount> m_updateUs;
    std::array<tactile::Force, tactileGlove::ArrayCount> m_resultants{};
    Options m_options;
    int m_selectedArray = -1, m_selectedPoint = -1;
    QString m_selectedRegionLabel;
    Camera m_camera, m_from, m_to;
    std::optional<Camera> m_overview;
    QVariantAnimation m_animation;
    double m_contextOpacity = 1, m_fromOpacity = 1, m_toOpacity = 1;
    int m_focusId = 0;
    std::optional<FingerSelection> m_firstClickSelection;
    Qt::MouseButton m_pressed = Qt::NoButton;
    bool m_fit = true, m_dragged = false, m_inspecting = false;
    bool m_overviewFit = false, m_returning = false, m_viewDirty = true;
};
