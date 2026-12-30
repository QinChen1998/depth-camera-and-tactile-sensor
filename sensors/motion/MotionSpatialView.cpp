#include "MotionSpatialView.h"
#include "MotionSession.h"
#include "../RvPointCloudCanvas.h"
#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Motion {
namespace {
QString mm(float metres) { return QString::number(metres*1000.,'f',0); }
bool inImage(const Point &p) {
    return p.uv.x()>=0 && p.uv.x()<1 && p.uv.y()>=0 && p.uv.y()<1;
}
}

// Nearest native cell only. No depth interpolation at occlusion boundaries.
// The first pick latches the RGB frame, XYZ and tilt together until cleared.
class Overlay final : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(Motion::Overlay)
public:
    explicit Overlay(SpatialView *owner):QWidget(owner),m_owner(owner) {
        setMinimumSize(245,175); setCursor(Qt::CrossCursor);
        setObjectName("motionRgbOverlay");
    }
protected:
    void paintEvent(QPaintEvent *) override {
        const auto &v=*m_owner;
        QPainter p(this);
        p.fillRect(rect(),QColor("#161b22"));
        if (v.m_video.rgb.isNull()) {
            p.setPen(QColor("#c4d5e5"));
            p.drawText(rect().adjusted(20,10,-20,-10),Qt::AlignCenter|Qt::TextWordWrap,
                       tr("Waiting for paired RGB and 48 × 32 ToF."));
            return;
        }
        p.setRenderHints(QPainter::SmoothPixmapTransform|QPainter::Antialiasing);
        p.drawImage(frame(),v.m_video.rgb);
        p.setClipRect(frame());
        if (v.m_showPoints->isChecked()) {
            p.setPen(Qt::NoPen);
            for (const auto &point:v.m_points) if (inImage(point) && point.snr>=6) {
                p.setBrush(v.m_plane.valid() && v.m_plane.height(point.optical)>.026f?
                    QColor(255,249,216,185):QColor(105,224,255,122));
                p.drawEllipse(toScreen(point.uv),1.35,1.35);
            }
        }
        QPainterPath occupied;
        occupied.setFillRule(Qt::WindingFill);
        for (int index:v.m_selected) {
            const auto point=toScreen(v.m_points[index].uv);
            occupied.addRect(QRectF(point-QPointF(12,12),QSizeF(24,24)));
        }
        QVector<QRectF> boxes;
        for (const auto &box:v.m_targets) {
            const auto bounds=QRectF(toScreen(box.bounds.topLeft()),toScreen(box.bounds.bottomRight())).adjusted(-4,-4,4,4);
            boxes.append(bounds);
            occupied.addRect(bounds);
            p.setBrush(Qt::NoBrush); p.setPen(QPen(QColor("#f9fcf5"),1.4));
            p.drawRoundedRect(bounds,4,4);
        }
        const auto visible=QRectF(rect()).adjusted(2,2,-2,-2);
        for (int i=0;i<boxes.size();++i) {
            const auto bounds=boxes[i].intersected(visible);
            if (bounds.isEmpty()) continue;
            const auto label=QString("#%1  %2 mm").arg(i+1).arg(mm(v.m_targets[i].thickness));
            const double w=p.fontMetrics().horizontalAdvance(label)+14.;
            const double h=p.fontMetrics().height()+5.;
            // An A/B marker may occupy the usual top edge. Try adjoining
            // positions first, reserving each label for subsequent targets.
            for (const auto &origin : {QPointF(bounds.left(),bounds.top()-h-3),
                    QPointF(bounds.right()-w,bounds.top()-h-3), QPointF(bounds.left(),bounds.bottom()+3),
                    QPointF(bounds.left()-w-3,bounds.top()), QPointF(bounds.right()+3,bounds.top()),
                    QPointF(bounds.left(),bounds.top()-2*h-6), QPointF(bounds.left(),bounds.bottom()+h+6)}) {
                QRectF badge(origin,QSizeF(w,h));
                if (!visible.contains(badge) || occupied.intersects(badge)) continue;
                occupied.addRect(badge.adjusted(-2,-2,2,2));
                p.fillRect(badge,QColor(7,22,33,225));
                p.drawText(badge,Qt::AlignCenter,label);
                break;
            }
        }
        p.setPen(QPen(QColor("#ffdd60"),2)); p.setBrush(QColor("#111c2a"));
        QPointF first;
        for (int i=0;i<v.m_selected.size();++i) {
            const auto pos=toScreen(v.m_points[v.m_selected[i]].uv);
            if (i) p.drawLine(first,pos);
            first=pos;
            p.drawEllipse(pos,10,10);
            p.drawText(QRectF(pos-QPointF(10,10),QSizeF(20,20)),Qt::AlignCenter,i?"B":"A");
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button()!=Qt::LeftButton || !frame().contains(e->position())) return;
        int nearest=-1;
        double distance=std::max(9.,frame().width()*.021);
        for (int i=0;i<m_owner->m_points.size();++i) {
            const auto &p=m_owner->m_points[i];
            if (!inImage(p) || p.snr<6) continue;
            const auto d=QLineF(e->position(),toScreen(p.uv)).length();
            if (d<distance) { nearest=i; distance=d; }
        }
        m_owner->select(nearest);
    }
private:
    QRectF frame() const {
        // Crop only the preview. Keep original coordinates for hit testing.
        const auto size=QSizeF(2304,1296).scaled(QWidget::size(),Qt::KeepAspectRatioByExpanding);
        return QRectF(QPointF((width()-size.width())/2.,(height()-size.height())/2.),size);
    }
    QPointF toScreen(QPointF uv) const {
        const auto r=frame();
        return r.topLeft()+QPointF(uv.x()*r.width(),uv.y()*r.height());
    }
    SpatialView *m_owner;
};

SpatialView::SpatialView(Session *session,QWidget *parent):QWidget(parent),m_session(session) {
    setObjectName("motionSpatialView");
    auto *layout=new QVBoxLayout(this);
    auto *controls=new QHBoxLayout;
    m_level=new QCheckBox(this); m_level->setObjectName("motionLevelCloud");
    m_level->setChecked(true);
    m_showPoints=new QCheckBox(this); m_showPoints->setChecked(true);
    m_reset=new QPushButton(this); m_clear=new QPushButton(this); m_clear->setObjectName("motionResume");
    controls->addWidget(m_level); controls->addWidget(m_showPoints);
    controls->addStretch(); controls->addWidget(m_reset); controls->addWidget(m_clear);
    layout->addLayout(controls);
    auto *views=new QHBoxLayout;
    m_overlay=new Overlay(this);
    m_buffer=new SceneInstanceBuffer(this);
    m_canvas=new RvPointCloudCanvas(m_buffer,new SceneInstanceBuffer(this),this);
    m_canvas->setObjectName("motionCloud");
    views->addWidget(m_overlay,6); views->addWidget(m_canvas,5);
    layout->addLayout(views,1);
    m_quality=new QLabel(this); m_measurement=new QLabel(this); m_target=new QLabel(this);
    m_quality->setObjectName("motionQuality");
    m_measurement->setObjectName("motionReadout");
    for (auto *label:{m_quality,m_measurement,m_target}) {
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        layout->addWidget(label);
    }
    connect(m_level,&QCheckBox::toggled,this,&SpatialView::applyLevel);
    connect(m_showPoints,&QCheckBox::toggled,m_overlay,qOverload<>(&QWidget::update));
    connect(m_reset,&QPushButton::clicked,m_canvas,&RvPointCloudCanvas::resetView);
    connect(m_clear,&QPushButton::clicked,this,[this]{reset();refresh();});
    retranslate();
}
void SpatialView::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type()==QEvent::LanguageChange) retranslate();
}
void SpatialView::showEvent(QShowEvent *event) { QWidget::showEvent(event); refresh(); }
void SpatialView::retranslate() {
    m_reset->setText(tr("Reset view")); m_clear->setText(tr("Clear picks and resume"));
    m_level->setText(tr("Auto-level cloud")); m_showPoints->setText(tr("Show ToF cells"));
    m_canvas->setToolTip(tr("Drag to rotate. Scroll to zoom."));
    describe();
}
void SpatialView::reset() {
    m_video={}; m_depth={}; m_selected.clear();
    m_targets.clear(); m_points.clear(); m_plane={}; m_matchedPose.reset();
    m_buffer->setEntries({});
    m_canvas->setLevelRotation({});
    m_overlay->update();
    describe();
}
void SpatialView::refresh() {
    if (!isVisible()) return;
    if (m_serial!=m_session->captureSerial()) { m_serial=m_session->captureSerial(); reset(); }
    if (!m_selected.isEmpty()) return;
    const auto &tof=m_session->depth(), &rgb=m_session->pairedVideo();
    if (!m_session->info().referenceProjectionAllowed()
        || !m_session->imagesFresh() || !rgb.sequence || tof.grid!=QSize(48,32)
        || rgb.rgb.width()*9!=rgb.rgb.height()*16 || !CameraModel::reference().valid) {
        if (m_depth.sequence) reset();
        return;
    }
    const auto pose=m_session->poseAt(tof.generation,tof.sourceNs);
    if (m_depth.sequence==tof.sequence && m_video.sequence==rgb.sequence) {
        if (pose.has_value()!=m_matchedPose.has_value() || (pose && pose->orientation!=m_matchedPose->orientation)) {
            m_matchedPose=pose;
            applyLevel();
        }
        return;
    }
    m_depth=tof; m_video=rgb;
    m_points=cloud(m_depth);
    m_plane=fitPlane(m_points);
    m_targets=findTargets(m_points,m_plane,m_depth.grid.width());
    m_matchedPose=pose;
    fillCloud(); applyLevel();
    m_overlay->update();
}
void SpatialView::fillCloud() {
    QVector<SceneInstanceBuffer::InstanceTableEntry> entries;
    entries.reserve(m_points.size());
    const auto &image=m_video.rgb;
    for (const auto &p:m_points) {
        if (!inImage(p) || p.snr<6) continue;
        auto rgb=image.pixelColor(int(p.uv.x()*image.width()),int(p.uv.y()*image.height()));
        if (rgb.lightness()<82) rgb=rgb.lighter(170);
        entries.append({-1000.f*p.optical,std::clamp(p.optical.z()*18.f,4.f,28.f),
                        QVector4D(rgb.redF(),rgb.greenF(),rgb.blueF(),1)});
    }
    m_buffer->setEntries(entries);
    m_canvas->update();
}
void SpatialView::setLevelReference(LevelReference reference) {
    if (m_reference==reference) return;
    m_reference=reference;
    // A frozen frame keeps its own time-matched pose, even if the camera
    // moves, the user changes tabs, or the live attitude history expires.
    applyLevel();
}
void SpatialView::applyLevel() {
    m_canvas->setLevelRotation(m_level->isChecked() && m_matchedPose
        ? m_matchedPose->cloudLevelRotation(m_reference) : QQuaternion());
    describe();
}
void SpatialView::select(int idx) {
    if (idx<0) { m_measurement->setText(tr("No reliable ToF cell here. Pick a visible dot.")); return; }
    if (m_selected.size()>=2) m_selected.clear();
    m_selected.append(idx);
    m_overlay->update(); describe();
}
void SpatialView::describe() {
    m_clear->setEnabled(!m_selected.isEmpty());
    const auto level=!m_level->isChecked()?tr("Original axes"):m_matchedPose?tr("Levelled"):tr("No matched attitude");
    if (!m_depth.sequence) {
        m_quality->setText(m_session->info().tofMount==CXWL_TOF_MOUNT_0
            ?tr("This 0° ToF mount needs a matching RGB calibration. The reference is for 90°.")
            :!m_session->info().referenceProjectionAllowed()
            ?tr("Unknown ToF mount. Confirm the hardware orientation before projecting onto RGB.")
            :m_session->info().syncRgbHz?tr("Waiting for a matched 48 × 32 ToF and RGB group.")
            :tr("Requires 48 × 32 ToF and RGB within 120 ms of host arrival."));
        m_measurement->setText(tr("The reference projection requires verification on each camera."));
        m_target->clear();
        return;
    }
    const auto plane=m_plane.valid()?tr("Plane %1 cells · RMS %2 mm").arg(m_plane.inliers).arg(1000.*m_plane.rms,0,'f',1)
                                      :tr("No support plane");
    if (m_depth.syncRgbHz)
        m_quality->setText(tr("%1 / 1536 cells · %2 · SYN1 span %3 ms · %4")
            .arg(m_buffer->count()).arg(plane).arg(m_depth.sync["span_ns"].toDouble()/1.e6,0,'f',2).arg(level));
    else m_quality->setText(tr("%1 / 1536 cells · %2 · arrival difference %3 ms · %4")
        .arg(m_buffer->count()).arg(plane).arg(std::abs(m_depth.arrivalNs-m_video.arrivalNs)/1.e6,0,'f',1).arg(level));
    if (m_selected.isEmpty())
        m_measurement->setText(m_depth.syncRgbHz
            ?tr("Pick two dots to freeze and measure. RGB uses the SDK reference projection and SYN1 group.")
            :tr("Pick two dots to freeze and measure. RGB uses the SDK reference projection and host arrival times."));
    else {
        const auto &p=m_points[m_selected.back()];
        float range=0;
        std::memcpy(&range,m_depth.radial.constData()+4*p.cell,4);
        auto text=tr("Frozen · range %1 mm · camera Z %2 mm · SNR %3").arg(mm(range)).arg(mm(p.optical.z())).arg(p.snr);
        if (m_plane.valid()) text+=tr(" · height %1 mm").arg(mm(m_plane.height(p.optical)));
        if (m_selected.size()==2)
            text+=tr(" · A–B %1 mm").arg(mm((m_points[m_selected.front()].optical-p.optical).length()));
        m_measurement->setText(text);
    }
    int i=m_selected.isEmpty() && !m_targets.isEmpty()?0:-1;
    if (!m_selected.isEmpty())
        for (int j=0;j<m_targets.size();++j)
            if (m_targets[j].cells.contains(m_points[m_selected.back()].cell)) { i=j; break; }
    if (i<0) {
        m_target->setText(tr("No measured target selected. Heights are relative to the dominant plane."));
        return;
    }
    const auto &target=m_targets[i];
    auto text=tr("#%1 · centre (%2, %3, %4) mm · measured span %5 × %6 mm · height %7 mm")
        .arg(i+1).arg(mm(target.center.x()),mm(target.center.y()),mm(target.center.z()),
                      mm(target.width),mm(target.height),mm(target.thickness));
    if (!target.normal.isNull()) {
        const auto &n=target.normal;
        text+=tr(" · normal (%1, %2, %3)").arg(n.x(),0,'f',2).arg(n.y(),0,'f',2).arg(n.z(),0,'f',2);
    }
    m_target->setText(text);
}
} // namespace Motion
