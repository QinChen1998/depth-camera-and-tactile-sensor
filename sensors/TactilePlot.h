#pragma once

#include "TactileFrame.h"

#include <QPainter>
#include <QPainterPath>
#include <QWidget>
#include <algorithm>
#include <cmath>

struct TactilePlotSample {
    qint64 timeNs = -1;
    tactile::Force force;
    bool startsSegment = false;
    bool bridgeFromPrevious = false;
};

inline void paintTactileCurve(QWidget &widget, const QVector<TactilePlotSample> &plot, qint64 end, qint64 windowNs,
                              bool showIsolatedSamples = false)
{
    QPainter p(&widget);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(widget.rect(),widget.palette().brush(QPalette::Base));
    const qint64 start = std::max<qint64>(0, end - windowNs);
    double low=0,high=0;
    for(const auto &sample:plot) {
        if(sample.timeNs<start)continue;
        const auto &f=sample.force;
        low=std::min({low,f.x,f.y,f.z});high=std::max({high,f.x,f.y,f.z});
    }
    const double span=std::max(400.0,high-low);
    const double magnitude=std::pow(10.0,std::floor(std::log10(span/4)));
    const double tick=std::ceil(span*1.15/4/magnitude)*magnitude;
    low=std::floor((low-span*.05)/tick)*tick;
    high=std::ceil((high+span*.05)/tick)*tick;
    const auto number=[](double value){return std::abs(value)>=1000?QString::number(value/1000,'g',4)+"k":QString::number(value,'f',0);};
    const int margin=std::max(widget.fontMetrics().horizontalAdvance(number(low)),widget.fontMetrics().horizontalAdvance(number(high)))+12;
    const QRectF area(margin,32,widget.width()-margin-12,widget.height()-60);
    const QColor colors[]={QColor("#d94b56"),QColor("#229b61"),QColor("#298bd0")};
    for(int axis=0;axis<3;++axis) {
        const int x=margin+axis*(widget.width()-margin-8)/3;
        p.setPen(QPen(colors[axis],2));p.drawLine(x,14,x+16,14);
        p.setPen(widget.palette().color(QPalette::Text));p.drawText(QRectF(x+21,4,32,20),Qt::AlignLeft,QString("%1").arg(QString("XYZ").mid(axis,1)));
    }
    p.setPen(widget.palette().color(QPalette::Mid));p.drawRect(area);
    for(double value=low;value<=high+tick*.01;value+=tick) {
        const double y=area.bottom()-(value-low)/(high-low)*area.height();
        p.setPen(QPen(widget.palette().color(QPalette::Mid),value==0?1.1:.5,value==0?Qt::SolidLine:Qt::DotLine));p.drawLine(QPointF(area.left(),y),QPointF(area.right(),y));
        p.setPen(widget.palette().color(QPalette::Text));p.drawText(QRectF(0,y-9,margin-6,18),Qt::AlignRight|Qt::AlignVCenter,number(value));
    }
    for (int step = -5; step <= 0; ++step) {
        const double x = area.right() + step / 5.0 * area.width();
        const auto tickText = QString::number(step * (windowNs / 5e9), 'g', 4);
        p.setPen(QPen(widget.palette().color(QPalette::Mid),.5,Qt::DotLine));p.drawLine(QPointF(x,area.top()),QPointF(x,area.bottom()));
        p.setPen(widget.palette().color(QPalette::Text));p.drawText(QRectF(x-18,area.bottom()+3,36,18),Qt::AlignCenter,tickText);
    }
    p.save();p.setClipRect(area);
    for(int axis=0;axis<3;++axis) {
        p.setPen(QPen(colors[axis],1.8));QPainterPath path,bridges;bool first=true;QPointF previous;
        for(qsizetype i=0;i<plot.size();++i) {
            const auto &sample=plot[i];
            if(sample.timeNs<start){first=true;continue;}
            const auto &f=sample.force;
            const double value=axis==0?f.x:axis==1?f.y:f.z;
            const QPointF point(area.right()+double(sample.timeNs-end)/windowNs*area.width(),area.bottom()-(value-low)/(high-low)*area.height());
            if(!first&&sample.startsSegment&&sample.bridgeFromPrevious){bridges.moveTo(previous);bridges.lineTo(point);}
            if(first || sample.startsSegment) {
                path.moveTo(point);
                const bool joinedBefore = !first && sample.bridgeFromPrevious;
                const bool joinedAfter = i+1 < plot.size() && plot[i+1].timeNs >= 0 &&
                                         (!plot[i+1].startsSegment || plot[i+1].bridgeFromPrevious);
                if(showIsolatedSamples && !joinedBefore && !joinedAfter) {
                    p.setBrush(colors[axis]);
                    p.drawEllipse(point,2.5,2.5);
                    p.setBrush(Qt::NoBrush);
                }
            } else {
                path.lineTo(point);
            }
            first=false;previous=point;
        }
        p.drawPath(path);
        p.setPen(QPen(colors[axis],1.4,Qt::DashLine));p.drawPath(bridges);
    }
    p.restore();
}
