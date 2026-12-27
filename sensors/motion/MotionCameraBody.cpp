#include "MotionCameraBody.h"
#include "../TactileMesh.h"
#include <QFile>
#include <QPainter>
#include <algorithm>
#include <array>
#include <cmath>

namespace Motion {
namespace {
// The STEP assembly measures 28.559 x 20 x 15 mm. This square contains
// its projected bounding sphere for every pose, including portrait views.
constexpr float ViewMm=38.5f;
enum Material { Housing, Cover, RoundGlass, RectGlass, Recess };
struct Triangle {
    quint32 a,b,c;
    QVector3D normal;
    Material material;
};
struct Model {
    QVector<QVector3D> points;
    QVector<Triangle> triangles;
    std::array<QRectF,2> windows;
};

Model loadModel() {
    Model model;
    const char *parts[]={"body","cover","round_window","rect_window"};
    for (int part=Housing;part<=RectGlass;++part) {
        QFile file(QString(":/motion/microrgbd/%1.ply").arg(parts[part]));
        QVector<QVector3D> points;
        QVector<quint32> indices;
        if (!file.open(QIODevice::ReadOnly) || !readTactilePly(file.readAll(),points,indices)) {
            qWarning() << "Missing or invalid MicroRGBD mesh" << file.fileName();
            return {};
        }
        // All four parts share one origin. Preserve the actual cover offset.
        for (auto &v:points) v*=1000.f;
        if (part>=RoundGlass) {
            auto lo=points.front(), hi=lo;
            for (const auto &v:points) for (int i=0;i<2;++i) {
                lo[i]=std::min(lo[i],v[i]);
                hi[i]=std::max(hi[i],v[i]);
            }
            model.windows[part-RoundGlass]=QRectF(lo.toPointF(),hi.toPointF());
        }
        const auto base=quint32(model.points.size());
        for (qsizetype i=0;i<indices.size();i+=3) {
            const auto a=indices[i],b=indices[i+1],c=indices[i+2];
            const auto n=QVector3D::normal(points[a],points[b],points[c]);
            auto material=Material(part);
            // Faces inside the mounting holes, side port and shell receive
            // less light than the exterior supporting planes.
            if (part==Housing && std::any_of(points.cbegin(),points.cend(),[&](const QVector3D &v) {
                return QVector3D::dotProduct(n,v-points[a])>.01f;
            })) material=Recess;
            model.triangles.append({base+a,base+b,base+c,n,material});
        }
        model.points+=points;
    }
    return model;
}

QRgb rgb(float r,float g,float b) {
    return qRgb(std::clamp(qRound(r),0,255),std::clamp(qRound(g),0,255),std::clamp(qRound(b),0,255));
}

QRgb finish(Material m,QVector3D normal) {
    const float key=std::max(0.f,QVector3D::dotProduct(normal,{-.25f,.83f,.5f}));
    const float rim=std::max(0.f,QVector3D::dotProduct(normal,{.86f,.46f,.22f}));
    const float highlight=std::max(0.f,QVector3D::dotProduct(normal,{-.42f,.52f,.74f}));
    if (m==Recess) return rgb(7+13*key,11+14*key,16+16*key);
    const float value=24+69*key+26*rim+54*std::pow(highlight,18.f)+(m==Cover?20:0);
    return rgb(value*.93f,value+4,value*1.08f+9);
}

QRgb glass(Material m,const QRectF &bounds,QVector3D local,QVector3D normal) {
    // A view-dependent reflection on the two flat optical windows. No
    // additional lens geometry or markings are present in the STEP file.
    const float u=float(2*(local.x()-bounds.center().x())/bounds.width());
    const float v=float(2*(local.y()-bounds.center().y())/bounds.height());
    const float radius=m==RoundGlass?std::sqrt(u*u+v*v):std::max(std::abs(u),std::abs(v));
    const float band=u*.5f+v+.38f+normal.x()*.45f-normal.y()*.24f;
    const float streak=1.f/(1.f+band*band*20.f);
    const float rim=std::clamp((radius-.78f)*5.f,0.f,1.f);
    const float luminance=std::max(0.f,.36f-.32f*v+.25f*u)+.75f*streak+.65f*rim;
    if (m==RoundGlass) return rgb(5+25*luminance,14+70*luminance,25+91*luminance);
    return rgb(11+49*luminance,13+42*luminance,26+76*luminance);
}

struct Sample { float inverseDepth=0; int face=-1; };
struct Vertex { float x,y,inverseDepth; };

// Inverse depth is affine on a projected triangle. Test it per sample so
// the housing cannot show through the optical windows during a rotation.
void rasterize(Vertex a,Vertex b,Vertex c,int face,int size,Sample *buffer) {
    const double ax=a.x-c.x,ay=a.y-c.y,bx=b.x-c.x,by=b.y-c.y;
    const double det=ax*by-ay*bx;
    if (det>=-1.e-6) return; // Back-facing or subpixel-degenerate.
    const double dzdx=((a.inverseDepth-c.inverseDepth)*by-(b.inverseDepth-c.inverseDepth)*ay)/det;
    if (a.y>b.y) std::swap(a,b);
    if (b.y>c.y) std::swap(b,c);
    if (a.y>b.y) std::swap(a,b);

    // Long, thin triangles around the holes cover only a small fraction
    // of their bounding boxes. Walk the two half-open spans on each row.
    const auto span=[&](Vertex lo,Vertex hi) {
        if (lo.y==hi.y) return;
        const int top=std::max(0,int(std::ceil(lo.y)));
        const int bottom=std::min(size,int(std::ceil(hi.y)));
        for (int y=top;y<bottom;++y) {
            const double along=(y-double(a.y))/(c.y-a.y);
            const double x0=a.x+along*(c.x-a.x);
            const double x1=lo.x+(y-double(lo.y))*(hi.x-lo.x)/(hi.y-lo.y);
            const int left=std::max(0,int(std::ceil(std::min(x0,x1))));
            const int right=std::min(size,int(std::ceil(std::max(x0,x1))));
            double z=a.inverseDepth+along*(c.inverseDepth-a.inverseDepth)+(left-x0)*dzdx;
            auto *row=buffer+y*size;
            for (int x=left;x<right;++x,z+=dzdx)
                if (z>row[x].inverseDepth) row[x]={float(z),face};
        }
    };
    span(a,b);
    span(b,c);
}

QImage render(const QMatrix4x4 &view,int size) {
    static const Model model=loadModel();
    if (model.points.isEmpty()) return {};
    QImage image(size,size,QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    const float middle=(size-1)*.5f, focal=-view(2,3)*size/ViewMm;
    const auto inverse=view.inverted();
    QVector<Vertex> projected;
    projected.reserve(model.points.size());
    for (const auto &point:model.points) {
        const auto eye=view.map(point);
        projected.append({middle-focal*eye.x()/eye.z(),middle+focal*eye.y()/eye.z(),-1.f/eye.z()});
    }
    QVector<Sample> samples(size*size);
    QVector<QRgb> shades;
    shades.reserve(model.triangles.size());
    const auto *vertices=projected.constData();
    for (const auto &face:model.triangles) {
        rasterize(vertices[face.a],vertices[face.b],vertices[face.c],int(shades.size()),size,samples.data());
        shades.append(finish(face.material,view.mapVector(face.normal)));
    }
    const auto *hits=samples.constData();
    const auto *faces=model.triangles.constData();
    const auto *colors=shades.constData();
    const auto front=view.mapVector({0,0,1});
    for (int y=1;y<size-1;++y) {
        auto *line=reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x=1;x<size-1;++x) {
            const int at=y*size+x, id=hits[at].face;
            if (id<0) continue;
            const auto &tri=faces[id];
            QRgb color=colors[id];
            const bool window=tri.material==RoundGlass || tri.material==RectGlass;
            if (window) {
                const float depth=1.f/hits[at].inverseDepth;
                const auto local=inverse.map(QVector3D((x-middle)*depth/focal,(middle-y)*depth/focal,-depth));
                color=glass(tri.material,model.windows[tri.material-RoundGlass],local,front);
            }
            // Accent physical creases and part boundaries, never triangle seams.
            int brightness=window?0:qRound((24.f*(middle-y)+10.f*(x-middle))/size);
            for (int offset:{-1,1,-size,size}) {
                const auto adjacent=hits[at+offset].face;
                if (adjacent==id) continue;
                if (adjacent<0) { brightness+=103; break; }
                const auto &other=faces[adjacent];
                if (tri.material!=other.material || QVector3D::dotProduct(tri.normal,other.normal)<.6f) {
                    brightness+=window?92:tri.material==Recess?-12:tri.material==Cover?-34:49;
                    break;
                }
            }
            line[x]=rgb(qRed(color)+brightness,qGreen(color)+brightness,qBlue(color)+brightness);
        }
    }
    return image;
}
} // namespace

void CameraBody::paint(QPainter &p,QPointF centre,double pixelsPerMm,const QMatrix4x4 &view) {
    const auto extent=ViewMm*pixelsPerMm;
    const auto pixels=std::clamp(qRound(extent*p.device()->devicePixelRatioF()),32,768);
    if (m_view!=view || m_image.width()!=pixels) {
        m_view=view;
        // Supersample small views. Bound the depth buffer and shading work
        // when the window is maximised on a high-DPI display.
        const auto frame=render(view,std::min(2*pixels,896));
        m_image=frame.scaled(pixels,pixels,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    }
    p.drawImage(QRectF(centre-QPointF(extent*.5,extent*.5),QSizeF(extent,extent)),m_image);
}
} // namespace Motion
