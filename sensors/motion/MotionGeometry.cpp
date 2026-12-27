#include "MotionGeometry.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <random>

namespace Motion {
namespace {
QVector3D multiply(const QMatrix3x3 &r, QVector3D v) {
    QVector3D out;
    for (int i=0;i<3;++i) out[i]=r(i,0)*v.x()+r(i,1)*v.y()+r(i,2)*v.z();
    return out;
}
CameraModel loadReference() {
    CameraModel c;
    QFile file(":/camera/tof_to_rgb_sdk330.json");
    if (!file.open(QIODevice::ReadOnly)) return c;
    const auto root=QJsonDocument::fromJson(file.readAll()).object();
    const auto rgb=root["rgb_optical_model"].toObject();
    const auto k=rgb["K"].toArray(), d=rgb["D"].toArray(), r=root["R"].toArray(), t=root["t_m"].toArray();
    if (root["tof_mount_degrees"]!=90 || r.size()!=3 || t.size()!=3 || k.size()!=3 || d.size()!=5
        || rgb["image_size"].toArray()!=QJsonArray{2304,1296}
        || rgb["model_pixels_to_sdk_pixels"].toArray()!=QJsonArray{QJsonArray{-1,0,2303},QJsonArray{0,1,0},QJsonArray{0,0,1}}) return c;
    for (int i=0;i<3;++i) {
        c.offset[i]=float(t[i].toDouble());
        for (int j=0;j<3;++j) c.rotation(i,j)=float(r[i].toArray()[j].toDouble());
    }
    c.fx=k[0].toArray()[0].toDouble(); c.fy=k[1].toArray()[1].toDouble();
    c.cx=k[0].toArray()[2].toDouble(); c.cy=k[1].toArray()[2].toDouble();
    c.k1=d[0].toDouble(); c.k2=d[1].toDouble(); c.p1=d[2].toDouble();
    c.p2=d[3].toDouble(); c.k3=d[4].toDouble();
    c.valid=c.fx>0 && c.fy>0;
    return c;
}
float median(QVector<float> &v) {
    if (v.isEmpty()) return 0;
    auto mid=v.begin()+v.size()/2;
    std::nth_element(v.begin(),mid,v.end());
    return *mid;
}
}
const CameraModel &CameraModel::reference() {
    static const CameraModel c=loadReference();
    return c;
}
QVector3D CameraModel::toCamera(QVector3D xyz) const { return multiply(rotation,xyz)+offset; }
QPointF CameraModel::pixel(QVector3D xyz) const {
    if (!valid || xyz.z()<=.001f) return {-1,-1};
    const double x=double(xyz.x())/xyz.z(), y=double(xyz.y())/xyz.z();
    const double r=x*x+y*y;
    const double dist=1+r*(k1+r*(k2+r*k3));
    return {2303.-cx-fx*(x*dist+2*p1*x*y+p2*(r+2*x*x)),
            cy+fy*(y*dist+p1*(r+2*y*y)+2*p2*x*y)};
}
QPointF CameraModel::normalized(QVector3D p) const {
    const auto uv=pixel(p);
    return {uv.x()/2304.,uv.y()/1296.};
}
QVector<Point> cloud(const Packet &depth) {
    QVector<Point> out;
    const auto &model=CameraModel::reference();
    if (!model.valid || depth.stream!=Stream::Tof || !depth.valid()) return out;
    out.reserve(depth.mask.size());
    for (int i=0;i<depth.mask.size();++i) {
        if (depth.mask[i]!=1) continue;
        float distance=0;
        CxwlDepthPoint p;
        std::memcpy(&distance,depth.radial.constData()+4*i,4);
        std::memcpy(&p,depth.xyz.constData()+12*i,12);
        const QVector3D raw(p.x_m,p.y_m,p.z_m);
        if (!(distance>0 && distance<=16.4f && p.z_m>0 && std::abs(raw.length()-distance)<.002f)) continue;
        const auto xyz=model.toCamera(raw);
        if (xyz.z()<=0) continue;
        out.push_back({i,xyz,model.normalized(xyz),quint8(depth.snr[i])});
    }
    return out;
}

// Dominant scene plane in metres. Normal points toward the camera. Fit cells
// equally, independent of screen size, interpolation or model-filled depth.
Plane fitPlane(const QVector<Point> &points, float tolerance) {
    if (points.size()<12 || !(tolerance>0)) return {};
    std::minstd_rand rng(1387);
    Plane best;
    for (int i=0;i<72;++i) {
        const auto sample=[&](){return points[rng()%points.size()].optical;};
        const auto a=sample(), b=sample(), c=sample();
        const auto cross=QVector3D::crossProduct(b-a,c-a);
        if (cross.lengthSquared()<1.e-8f) continue;
        Plane plane;
        plane.normal=cross.normalized();
        plane.intercept=-QVector3D::dotProduct(plane.normal,a);
        float sum=0;
        for (const auto &p:points) {
            const auto h=plane.height(p.optical);
            if (p.snr>=6 && std::abs(h)<=tolerance) { ++plane.inliers; sum+=h*h; }
        }
        if (!plane.valid()) continue;
        plane.rms=std::sqrt(sum/plane.inliers);
        if (plane.inliers>best.inliers || (plane.inliers==best.inliers && plane.rms<best.rms)) best=plane;
    }
    if (!best.valid() || best.inliers*4<points.size()) return {};
    for (int pass=0;pass<2;++pass) {
        QVector3D mean;
        int n=0;
        for (const auto &p:points) {
            if (p.snr<6 || std::abs(best.height(p.optical))>tolerance) continue;
            mean+=p.optical; ++n;
        }
        if (n<12) return {};
        mean/=float(n);
        QVector3D covariance[3];
        for (const auto &p:points) {
            if (p.snr<6 || std::abs(best.height(p.optical))>tolerance) continue;
            const auto v=p.optical-mean;
            for (int k=0;k<3;++k) covariance[k]+=v*v[k];
        }
        QVector3D normal;
        for (int k=0;k<3;++k) {
            auto v=QVector3D::crossProduct(covariance[k],covariance[(k+1)%3]);
            if (v.lengthSquared()>normal.lengthSquared()) normal=v;
        }
        if (normal.length()<1.e-7f) return {};
        normal/=normal.length();
        if (QVector3D::dotProduct(normal,mean)>0) normal=-normal;
        best={normal,-QVector3D::dotProduct(normal,mean),0,0};
        for (const auto &p:points) {
            const auto h=best.height(p.optical);
            if (p.snr>=6 && std::abs(h)<=tolerance) { ++best.inliers; best.rms+=h*h; }
        }
        if (!best.valid()) return {};
        best.rms=std::sqrt(best.rms/best.inliers);
    }
    return best;
}

QVector<Target> findTargets(const QVector<Point> &points, const Plane &plane, int columns) {
    QVector<Target> result;
    if (!plane.valid() || columns!=48) return result;
    std::array<const Point *,1536> cells{};
    const float limit=std::max(.026f,4.f*plane.rms);
    for (const auto &p:points) {
        const float h=plane.height(p.optical);
        if (p.snr>=6 && p.cell>=0 && p.cell<1536 && h>limit && h<plane.intercept) cells[p.cell]=&p;
    }
    for (int first=0;first<1536;++first) {
        if (!cells[first]) continue;
        QVector<const Point *> cluster{cells[first]};
        cells[first]=nullptr;
        for (qsizetype i=0;i<cluster.size();++i) {
            const auto &p=*cluster[i];
            for (int step:{-columns,-1,1,columns}) {
                const int j=p.cell+step;
                if (j<0 || j>=1536 || !cells[j] || std::abs(j%columns-p.cell%columns)>1) continue;
                if ((p.optical-cells[j]->optical).length()>std::max(.045f,p.optical.z()*.07f)) continue;
                cluster.append(cells[j]); cells[j]=nullptr;
            }
        }
        if (cluster.size()<6) continue;
        Target t;
        QVector<float> heights;
        QVector<Point> selected;
        double u0=1.,v0=1.,u1=0.,v1=0.;
        for (const auto *p:std::as_const(cluster)) {
            selected.append(*p);
            t.center+=p->optical;
            t.cells.append(p->cell);
            heights.append(plane.height(p->optical));
            u0=std::min(u0,p->uv.x()); u1=std::max(u1,p->uv.x());
            v0=std::min(v0,p->uv.y()); v1=std::max(v1,p->uv.y());
        }
        t.count=int(cluster.size()); t.center/=float(t.count);
        t.thickness=median(heights);
        t.bounds=QRectF(QPointF(u0,v0),QPointF(u1,v1));
        const auto top=fitPlane(selected);
        if (top.valid() && top.inliers*4>=t.count*3) t.normal=top.normal;
        // Fit a minimum-area rectangle on the support plane. Report only the
        // span between measured cell centres; no extrapolation into holes.
        QVector3D base=QVector3D::crossProduct(plane.normal,{0,1,0}).normalized();
        if (base.isNull()) base=QVector3D::crossProduct(plane.normal,{1,0,0}).normalized();
        const auto ortho=QVector3D::crossProduct(plane.normal,base);
        float area=1.e9f;
        for (int angle=0;angle<90;angle+=2) {
            const float a=angle*.01745329252f;
            const auto x=std::cos(a)*base+std::sin(a)*ortho;
            const auto y=QVector3D::crossProduct(plane.normal,x);
            float xmin=0,xmax=0,ymin=0,ymax=0;
            for (auto *p:std::as_const(cluster)) {
                const auto delta=p->optical-t.center;
                const float xx=QVector3D::dotProduct(x,delta),yy=QVector3D::dotProduct(y,delta);
                xmin=std::min(xmin,xx); xmax=std::max(xmax,xx);
                ymin=std::min(ymin,yy); ymax=std::max(ymax,yy);
            }
            if ((xmax-xmin)*(ymax-ymin)<area) {
                area=(xmax-xmin)*(ymax-ymin);
                t.width=std::max(xmax-xmin,ymax-ymin);
                t.height=std::min(xmax-xmin,ymax-ymin);
            }
        }
        if (t.height>.005f) result.append(t);
    }
    std::sort(result.begin(),result.end(),[](const Target &a,const Target &b){return a.count>b.count;});
    return result;
}
} // namespace Motion
