#include "MotionInstrument.h"
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QtMath>
#include <algorithm>
#include <array>
#include <cmath>

namespace Motion {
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

void device(QPainter &p,QRectF panel,QQuaternion q,bool available) {
    p.save();
    p.setClipRect(panel);
    const auto center=panel.center()+QPointF(0,4);
    const double scale=std::min(panel.width()/4.6,panel.height()/3.25);
    const QVector3D eye(3.6f,-3.2f,6.3f);
    const auto forward=-eye.normalized();
    const auto right=QVector3D::crossProduct(forward,{0,-1,0}).normalized();
    const auto down=QVector3D::crossProduct(forward,right);
    auto project=[&](QVector3D world){
        const auto v=world-eye;
        const auto d=scale*eye.length()/QVector3D::dotProduct(v,forward);
        return center+d*QPointF(QVector3D::dotProduct(v,right),QVector3D::dotProduct(v,down));
    };
    auto local=[&](QVector3D x){return project(q.rotatedVector(x));};
    // The world reference stays fixed. Camera body, optics and local axes
    // are independently projected from 3D vertices in the camera frame.
    for (int i=-7;i<=7;++i) {
        p.setPen(QPen(i?QColor("#29394b"):QColor("#46657f"),i?1.:1.4));
        const auto t=i*.55f;
        p.drawLine(project({t,1.06f,-4}),project({t,1.06f,4}));
        p.drawLine(project({-4,1.06f,t}),project({4,1.06f,t}));
    }
    auto face=[&](QVector3D m,QVector3D a,QVector3D b,QColor color,QColor edge=QColor("#95a8be")) {
        p.setPen(QPen(edge,1)); p.setBrush(color);
        p.drawPolygon(QPolygonF{local(m-a-b),local(m+a-b),local(m+a+b),local(m-a+b)});
    };
    if (!available) p.setOpacity(.38);
    const auto viewer=q.conjugated().rotatedVector(eye);
    constexpr float w=1.26f,h=.53f,d=.32f;
    if (std::abs(viewer.y())>h) {
        const float y=viewer.y()>0?h:-h;
        face({0,y,0},{w,0,0},{0,0,d},"#597087");
        for (int i=-5;i<=5;++i) face({i*.122f,y,0},{.023f,0,0},{0,0,.16f},"#29394b","#364b5f");
    }
    if (std::abs(viewer.x())>w) {
        const float x=viewer.x()>0?w:-w;
        face({x,0,0},{0,h,0},{0,0,d},"#394f66");
        face({x,.12f,0},{0,.12f,0},{0,0,.08f},"#142132","#809bb2");
    }
    if (viewer.z()<-d) {
        face({0,0,-d},{w,0,0},{0,h,0},"#43576b");
        face({0,0,-d},{.85f,0,0},{0,.32f,0},"#29394b");
    } else if (viewer.z()>d) {
        face({0,0,d},{w,0,0},{0,h,0},"#829ab2");
        face({0,0,d},{w-.065f,0,0},{0,h-.07f,0},"#142133","#c0d0e3");
        auto ring=[&](float x,float y,float radius,QColor colour,QColor edge){
            QPolygonF pts;
            for (int j=0;j<64;++j) {
                const float a=float(j*M_PI/32.);
                pts<<local({x+radius*std::cos(a),y+radius*std::sin(a),d});
            }
            p.setBrush(colour); p.setPen(QPen(edge,1.25)); p.drawPolygon(pts);
        };
        ring(.59f,0,.365f,"#344860","#89a6c1");
        ring(.59f,0,.30f,"#101b2d","#0b1121");
        ring(.59f,0,.22f,"#245779","#7ca8bd");
        ring(.59f,0,.155f,"#0c172c","#129996");
        ring(.668f,-.093f,.059f,"#8cdde9","#a5f3ff");
        face({-.546f,0,d},{.353f,0,0},{0,.27f,0},"#30445e","#728ba2");
        for (int j:{-1,1}) {
            ring(-.546f+j*.156f,0,.126f,"#080e1b","#6a7d98");
            ring(-.546f+j*.156f,0,.068f,"#473c7b","#945892");
        }
        ring(-1.026f,-.331f,.032f,Green,Green);
    }
    p.setOpacity(1.);
    const QPointF pivot(panel.left()+49,panel.bottom()-46);
    for (int i=0;i<3;++i) {
        QVector3D v; v[i]=1;
        const auto delta=local(v)-center;
        auto end=pivot+delta*(27./scale);
        p.setPen(QPen(Axis[i],2.4,Qt::SolidLine,Qt::RoundCap));
        p.drawLine(pivot,end);
        caption(p,QRectF(pivot+delta*(38./scale)-QPointF(9,9),QSizeF(18,18)),
                QString(QChar('X'+i)),12,Axis[i],Qt::AlignCenter,true);
    }
    p.restore();
}

void level(QPainter &p,QRectF panel,const Pose &pose) {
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
    if (pose.valid) {
        const double roll=pose.roll(), pitch=pose.pitch();
        const double tilt=std::hypot(roll,pitch);
        const bool good=tilt<=1. && pose.stationary;
        const auto color=good?Green:Gold;
        const QPointF bubble=QPointF(-roll,-pitch)*(r/std::max(30.,tilt/0.92));
        p.setPen(QPen(color,1.5,Qt::DashLine)); p.drawLine(QPointF(),bubble);
        const double size=std::clamp(r*.073,7.,13.);
        p.setPen(QPen(color,1.5)); p.setBrush(color.darker(155)); p.drawEllipse(bubble,size,size);
        p.setBrush(color); p.drawEllipse(bubble,size*.4,size*.4);
    }
    p.restore();
}
}

Instrument::Instrument(QWidget *parent) : QWidget(parent) {
    setObjectName("motionInstrument"); setMinimumSize(540,270);
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
}
void Instrument::present(const Pose &pose,bool calibrated) {
    m_pose=pose; m_calibrated=calibrated;
    update();
}
void Instrument::paintEvent(QPaintEvent *) {
    QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(),QColor("#111c2a"));
    const int split=width()*55/100;
    const double h=height(),w=width();
    const int margin=16, row=std::clamp(height()/5,64,92);
    p.setPen(QColor("#2e4054"));
    p.drawLine(split,0,split,height()-row); p.drawLine(0,height()-row,width(),height()-row);
    const QRectF left(0,34,split,h-row-39), right(split,34,w-split,h-row-58);
    device(p,left,m_pose.orientation,m_pose.valid && m_calibrated);
    level(p,right,m_calibrated?m_pose:Pose{});
    const auto label=[&](int x,const QString &text) {
        caption(p,QRectF(x+margin,6,split-2*margin,28),text,15,Text,Qt::AlignLeft|Qt::AlignVCenter,true);
    };
    label(0,tr("3D orientation"));
    label(split,tr("Electronic level"));
    const bool valid=m_pose.valid && m_calibrated;
    const bool good=valid && m_pose.stationary && std::hypot(m_pose.roll(),m_pose.pitch())<=1.;
    const QString hint=!m_calibrated?tr("Calibrate the camera axes first"):
        !valid?tr("Waiting for a stable pose"):good?tr("Level within 1°"):
        !m_pose.stationary?tr("Moving · tilt is estimated"):tr("Tilted · centre the bubble");
    caption(p,QRectF(split,h-row-30,w-split,25),hint,13,good?Green:valid?Gold:Muted);
    const QString titles[]={tr("Roll"),tr("Pitch"),tr("Relative yaw")};
    const double values[]={m_pose.roll(),m_pose.pitch(),m_pose.heading()};
    for (int i=0;i<3;++i) {
        const double x=i*w/3.;
        caption(p,QRectF(x,h-row+5,w/3.,22),titles[i],13,Muted);
        caption(p,QRectF(x,h-row+23,w/3.,row-26),
                valid && (i==1 || std::abs(values[1])<88.) ? angle(values[i]) : QString("—"),
                std::min(row-33,33),Text,Qt::AlignCenter,true);
    }
}
} // namespace Motion
