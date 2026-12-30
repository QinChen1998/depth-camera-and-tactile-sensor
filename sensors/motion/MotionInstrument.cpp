#include "MotionInstrument.h"
#include <QPainter>
#include <QRadialGradient>
#include <QSettings>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace Motion {
LevelReference savedLevelReference() {
    return QSettings().value("motion/levelReference").toString()=="landscape"
        ? LevelReference::Landscape : LevelReference::UsbUp;
}
void saveLevelReference(LevelReference reference) {
    QSettings().setValue("motion/levelReference",reference==LevelReference::Landscape?"landscape":"usb-up");
}
LevelReading LevelReading::fromPose(const Pose &pose,LevelReference reference) {
    const auto up=pose.levelUp(reference);
    const double top=-up.y(), side=up.x();
    const double tilt=qRadiansToDegrees(std::atan2(std::hypot(side,up.z()),top));
    return {qRadiansToDegrees(std::atan2(-side,top)),pose.pitch(),tilt,
            pose.valid && pose.stationary && tilt<=1.00001};
}
namespace {
const QColor Text("#edf5ff"), Muted("#a3b7ca"), Green("#54e5bf"), Gold("#ffc773");
const QColor Axis[]={QColor("#ff8e8e"),QColor("#61e4ac"),QColor("#86baff")};

void caption(QPainter &p,QRectF rect,const QString &text,int px,QColor color,
             int flags=Qt::AlignCenter,bool bold=false) {
    auto font=p.font();
    font.setPixelSize(px);
    font.setWeight(bold?QFont::DemiBold:QFont::Normal);
    p.setFont(font); p.setPen(color);
    p.drawText(rect,flags,text);
}
QString angle(double degrees) {
    if (std::abs(degrees)<.05) degrees=0;
    return QString::number(degrees,'f',1)+QChar(0xb0);
}

#ifndef DCTS_CUSTOMER_BUILD
void device(QPainter &p,QRectF panel,CameraBody &body,QQuaternion q,bool available) {
    p.save();
    p.setClipRect(panel);
    const auto center=panel.center();
    const double scale=std::min(panel.width()/55.,panel.height()/39.);
    const QVector3D eye(43.2f,-38.4f,75.6f);
    QMatrix4x4 view;
    view.lookAt(eye,{0,0,0},{0,-1,0});
    const auto project=[&](QVector3D local) {
        const auto a=view.map(local);
        return center+QPointF(a.x(),-a.y())*(scale*eye.length()/-a.z());
    };
    // The grid is stationary. Only the assembly and its axis triad rotate.
    for (int i=-7;i<=7;++i) {
        p.setPen(QPen(i?QColor("#29394b"):QColor("#46657f"),i?1.:1.4));
        const auto t=i*6.6f;
        p.drawLine(project({t,19,-48}),project({t,19,48}));
        p.drawLine(project({-48,19,t}),project({48,19,t}));
    }
    p.save();
    p.translate(project({0,19,0}));
    p.scale(18*scale,5*scale);
    QRadialGradient shadow(0,0,1);
    shadow.setColorAt(0,QColor(1,7,16,155));
    shadow.setColorAt(1,QColor(1,7,16,0));
    p.setPen(Qt::NoPen);
    p.setBrush(shadow);
    p.drawEllipse(QPointF(),1.,1.);
    p.restore();
    view.rotate(q);
    if (!available) p.setOpacity(.38);
    body.paint(p,center,scale,view);
    p.setOpacity(1.);
    const QPointF pivot(panel.left()+49,panel.bottom()-46);
    for (int i=0;i<3;++i) {
        QVector3D v; v[i]=1;
        const auto delta=(project(v)-center)/scale;
        p.setPen(QPen(Axis[i],2.4,Qt::SolidLine,Qt::RoundCap));
        p.drawLine(pivot,pivot+delta*27.);
        caption(p,QRectF(pivot+delta*38.-QPointF(9,9),QSizeF(18,18)),
                QString(QChar('X'+i)),12,Axis[i],Qt::AlignCenter,true);
    }
    p.restore();
}
#endif

void level(QPainter &p,QRectF panel,const LevelReading &reading,bool valid) {
    const double r=std::min(panel.width()*.41,panel.height()*.42);
    const auto center=panel.center();
    p.save(); p.translate(center);
    QRadialGradient fill(QPointF(0,0),r);
    fill.setColorAt(0,"#183647"); fill.setColorAt(1,"#122131");
    p.setPen(QPen(QColor("#57748c"),1.2)); p.setBrush(fill); p.drawEllipse(QPointF(),r,r);
    p.setBrush(Qt::NoBrush);
    for (int i=0;i<72;++i) {
        p.setPen(QPen(i%9?QColor("#43596f"):Muted,i%9?1.:2.));
        p.drawLine(QPointF(0,-r+1),QPointF(0,-r+(i%9?6:13)));
        p.rotate(5.);
    }
    p.setPen(QPen(QColor("#3d596f"),1));
    for (int j:{1,2}) p.drawEllipse(QPointF(),r*j/3.,r*j/3.);
    p.drawLine(QPointF(-r,0),QPointF(r,0)); p.drawLine(QPointF(0,-r),QPointF(0,r));
    p.setPen(QPen(Green,1.5)); p.drawEllipse(QPointF(),r*.114,r*.114);
    for (int j=1;j<=3;++j)
        caption(p,QRectF(r*j/3.-29,2,32,19),angle(j*10).replace(".0",""),11,Muted);
    if (valid) {
        const auto color=reading.level?Green:Gold;
        const double roll=std::abs(reading.pitch)<88.?reading.roll:0.;
        const double norm=std::hypot(roll,reading.pitch);
        const double radius=r*std::min(.92,reading.tilt/30.);
        const QPointF bubble=norm>0.?QPointF(-roll,-reading.pitch)*(radius/norm):QPointF();
        p.setPen(QPen(color,1.5,Qt::DashLine)); p.drawLine(QPointF(),bubble);
        const double size=std::clamp(r*.073,7.,13.);
        p.setPen(QPen(color,1.5)); p.setBrush(color.darker(155)); p.drawEllipse(bubble,size,size);
        p.setBrush(color); p.drawEllipse(bubble,size*.4,size*.4);
    }
    p.restore();
}
}

Instrument::Instrument(QWidget *parent) : QWidget(parent) {
    setObjectName("motionInstrument");
#ifdef DCTS_CUSTOMER_BUILD
    setMinimumSize(360,340);
#else
    setMinimumSize(540,270);
#endif
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
}
void Instrument::present(const Pose &pose,bool calibrated,LevelReference reference) {
    m_pose=pose; m_calibrated=calibrated; m_reference=reference;
    update();
}
void Instrument::paintEvent(QPaintEvent *) {
    QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(),QColor("#111c2a"));
#ifdef DCTS_CUSTOMER_BUILD
    const int split=0;
#else
    const int split=width()*55/100;
#endif
    const double h=height(),w=width();
    const int margin=16, row=std::clamp(height()/5,64,92);
    p.setPen(QColor("#2e4054"));
    p.drawLine(0,height()-row,width(),height()-row);
    const bool valid=m_pose.valid && m_calibrated;
    const auto reading=LevelReading::fromPose(m_pose,m_reference);
#ifndef DCTS_CUSTOMER_BUILD
    p.drawLine(split,0,split,height()-row);
    const auto rest=m_reference==LevelReference::UsbUp?QQuaternion::fromAxisAndAngle(0,0,1,-90):QQuaternion();
    device(p,QRectF(0,34,split,h-row-39),m_body,valid?m_pose.orientation:rest,valid);
    caption(p,QRectF(margin,6,split-2*margin,28),tr("3D orientation"),15,Text,Qt::AlignLeft|Qt::AlignVCenter,true);
#endif
    level(p,QRectF(split,34,w-split,h-row-58),reading,valid);
    caption(p,QRectF(split+margin,6,w-split-2*margin,28),tr("Electronic level"),15,Text,Qt::AlignLeft|Qt::AlignVCenter,true);
    const bool good=valid && reading.level;
    const QString hint=!m_calibrated?tr("Calibrate the camera axes first"):
        !valid?tr("Waiting for a stable pose"):good?tr("Level within 1°"):
        !m_pose.stationary?tr("Moving · tilt is estimated"):tr("Tilted · centre the bubble");
    caption(p,QRectF(split,h-row-30,w-split,25),hint,13,good?Green:valid?Gold:Muted);
    const QString titles[]={tr("Roll"),tr("Pitch"),tr("Relative yaw")};
    const double values[]={reading.roll,reading.pitch,m_pose.heading()};
    for (int i=0;i<3;++i) {
        const double x=i*w/3.;
        caption(p,QRectF(x,h-row+5,w/3.,22),titles[i],13,Muted);
        caption(p,QRectF(x,h-row+23,w/3.,row-26),
                valid && (i==1 || std::abs(values[1])<88.) ? angle(values[i]) : QString("—"),
                std::min(row-33,33),Text,Qt::AlignCenter,true);
    }
}
} // namespace Motion
