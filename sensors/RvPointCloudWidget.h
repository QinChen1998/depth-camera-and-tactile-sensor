#pragma once

#include "PointCloudColorScale.h"
#include "RvTofFrame.h"
#include "motion/MotionData.h"
#include "RvPointCloudCanvas.h"
#include <QFutureWatcher>
#include <QPromise>
#include <QTimer>
#include <QVector3D>
#include <QWidget>

class QComboBox;
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QVBoxLayout;
class RvSessionController;
namespace RvCameraView { struct Profile; }

class RvPointCloudWidget final : public QWidget {
    Q_OBJECT

public:
    explicit RvPointCloudWidget(RvSessionController *session, QWidget *parent = nullptr);
    void setRenderingActive(bool active);

protected:
    void changeEvent(QEvent *event) override;

private:
    struct NativeFrame {
        QVector<SceneInstanceBuffer::InstanceTableEntry> points;
        QVector<quint32> indices;
    };
    using MeshVertex = RvPointCloudCanvas::Vertex;
    struct MeshData {
        QByteArray vertices, indices;
    };
    struct DepthProjection {
        QByteArray points;
        MeshData mesh;
    };

    void acceptSynchronizedDepth(const QByteArray &depth, const QJsonObject &metadata);
    void acceptTofFrame(const RvTofFrame &frame);
    void acceptAssistedDepth(const QByteArray &depth, const QJsonObject &metadata, const QImage &camera,
                             const RvTofFrame &tof, const QByteArray &diagnostic);
    void setPaused(bool paused);
    void clearFrames();
    void clearTofFrame();
    void clearAssistedDepth();
    void presentLatest();
    void changeDisplayMode();
    NativeFrame projectTofFrame(bool mesh) const;
    void presentNativeFrame();
    void publishMesh(const MeshData &mesh);
    const QByteArray &displayedDepth() const;
    static MeshData makeMeshData(const QVector<MeshVertex> &vertices, const QVector<quint32> &indices);
    void startDepthConversion();
    void finishDepthConversion();
    static void projectDepth(QPromise<DepthProjection> &work, const QByteArray &depth,
                             const RvCameraView::Profile &camera, double colorMinimum, double colorMaximum,
                             bool dynamic, bool mesh, int sampleStep);
    void colorNativeFrame(NativeFrame &frame) const;
    void setupDisplayControls(QVBoxLayout &layout);
    void applyDepthColorRange();
    void refreshColors();
    void updateColorLegend();
    void updateStatus();
    void applyLevel();
    void retranslate();

    RvSessionController *const m_session;
    SceneInstanceBuffer *const m_instances;
    SceneInstanceBuffer *const m_depthInstances;
    RvPointCloudCanvas *const m_view;
    QLabel *const m_status;
    QComboBox *const m_displayMode;
    QComboBox *const m_resolution;
    QComboBox *const m_colorMode;
    QPushButton *const m_pause;
    QPushButton *const m_reset;
    QCheckBox *m_autoLevel = nullptr;
    struct FrameTime { QString generation; quint64 ns=0; };
    FrameTime m_latestDepthTime, m_conversionTime, m_displayTime;
    bool m_levelMatched=false;
    QWidget *const m_diameterControls;
    QWidget *const m_rangeControls;
    QLabel *const m_colorLegend;
    QLabel *const m_legendMinimum;
    QLabel *const m_legendMaximum;
    QLabel *const m_diameterLabel;
    QLabel *const m_rangeLabel;
    QLabel *const m_rangeSeparator;
    QDoubleSpinBox *const m_diameter;
    QDoubleSpinBox *const m_colorMinimum;
    QDoubleSpinBox *const m_colorMaximum;
    QPushButton *const m_applyRange;
    QTimer m_expiry;
    RvTofFrame m_latestTof;
    Motion::Packet m_syncDepth;
    bool m_syncOptical=false;
    QByteArray m_latestDepth, m_latestMonocularDepth;
    QPoint m_latestDepthWindow;
    QFutureWatcher<DepthProjection> m_depthConversion;
    int m_conversionStep = 1, m_displayedStep = 1;
    quint64 m_depthEpoch = 0;
    quint64 m_conversionEpoch = 0;
    double m_depthColorMinimum = PointCloudColorScale::DefaultMinimumM;
    double m_depthColorMaximum = PointCloudColorScale::DefaultMaximumM;
    bool m_hasDepthFrame = false;
    bool m_depthDirty = false;
    bool m_depthConverting = false;
    bool m_renderingActive = false;
};
