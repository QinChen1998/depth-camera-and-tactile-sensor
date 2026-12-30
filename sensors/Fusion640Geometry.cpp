#include "Fusion640Geometry.h"
#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QDir>
#include <QtCore/QJsonDocument>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace Fusion640 {
namespace {
struct Pixel { int x32, y32; };
static_assert(sizeof(Pixel) == 8);
struct Model {
    double r[3][3]{}, t[3]{};
    std::vector<Pixel> pixels;
    explicit Model(QPoint w,bool prior=false) {
        QFile file(":/camera/tof_to_rgb_sdk330.json");
        if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Fusion640 calibration missing");
        auto bytes = file.readAll();
        bytes.replace("\r\n","\n");
        if (QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()!=Calibration)
            throw std::runtime_error("Fusion640 SDK calibration changed");
        const auto json = QJsonDocument::fromJson(bytes).object();
        const auto rgb = json["rgb_optical_model"].toObject();
        const auto k = rgb["K"].toArray(), d = rgb["D"].toArray();
        if (json["tof_mount_degrees"]!=90 || json["rgb_readout_reflection"]!=true
            || rgb["model_pixels_to_sdk_pixels"].toArray()!=QJsonArray{QJsonArray{-1,0,2303},QJsonArray{0,1,0},QJsonArray{0,0,1}}
            || rgb["image_size"].toArray()!=QJsonArray{2304,1296})
            throw std::runtime_error("Fusion640 requires the 90 degree mount and the SDK RGB readout");
        for (int i=0;i<3;++i) {
            t[i]=json["t_m"].toArray()[i].toDouble();
            for (int j=0;j<3;++j) r[i][j]=json["R"].toArray()[i].toArray()[j].toDouble();
        }
        const double fx=k[0].toArray()[0].toDouble(), fy=k[1].toArray()[1].toDouble();
        const double cx=k[0].toArray()[2].toDouble(), cy=k[1].toArray()[2].toDouble();
        const double k1=d[0].toDouble(), k2=d[1].toDouble(), p1=d[2].toDouble(), p2=d[3].toDouble(), k3=d[4].toDouble();
        const int width=prior?PriorWidth:Width, height=prior?PriorHeight:Height;
        pixels.reserve(width*height);
        // Output follows the SDK readout. Convert to the unreflected optical ray
        // first, apply Brown distortion once, then look up the raw SDK pixel.
        for (int row=0;row<height;++row) for (int col=0;col<width;++col) {
            // The wide prior loses a 16x12 border in the graph. Its central
            // 360x480 depth ROI covers this same 480x640 camera at 3/4 scale.
            const double u=prior ? (col+.5-156)/.75-.5 : col;
            const double v=prior ? (row+.5-12)/.75-.5 : row;
            const double x=(Cx-u-w.x())/Focal, y=(v-Cy+w.y())/Focal, rr=x*x+y*y;
            const double l=1+rr*(k1+rr*(k2+rr*k3));
            const double sx=2303.-cx-fx*(x*l+2*p1*x*y+p2*(rr+2*x*x));
            const double sy=cy+fy*(y*l+p1*(rr+2*y*y)+2*p2*x*y);
            if (prior) {
                // OpenCV remap uses float maps and five fractional bits.
                // Replicate only at the outer extent of the wide context.
                pixels.push_back({std::clamp(int(std::nearbyint(float(sx)*32)),0,2303*32),
                                  std::clamp(int(std::nearbyint(float(sy)*32)),0,1295*32)});
                continue;
            }
            if (!(sx>=0 && sx<2302.9 && sy>=0 && sy<1294.9)) throw std::runtime_error("Invalid RGB projection");
            pixels.push_back({int(std::lround(32*sx)),int(std::lround(32*sy))});
        }
        const QByteArrayView lookup(reinterpret_cast<const char *>(pixels.data()),width*height*sizeof(Pixel));
        if (QCryptographicHash::hash(lookup,QCryptographicHash::Sha256).toHex()!=(prior?priorMapFor(w):mapFor(w)))
            throw std::runtime_error("Fusion640 rectification table mismatch");
    }
};
const Model &calibration(QPoint w) {
    if (w==OverlapWindow) {
        static const Model local(OverlapWindow);
        return local;
    }
    if (!w.isNull()) throw std::runtime_error("Invalid Fusion640 viewport");
    static const Model reference(QPoint{});
    return reference;
}
}

UnitView loadUnitView(const QString &root,const QString &serial,const QString &instance) {
    UnitView view;
    if (serial.isEmpty() || instance.isEmpty()) return view;
    const auto signature=serial.toLower().toUtf8()+'\0'+instance.toLower().toUtf8();
    view.key=QString::fromLatin1(QCryptographicHash::hash(signature,QCryptographicHash::Sha256).toHex());
    QFile f(QDir(root).filePath("local_calibration/"+view.key+".json"));
    if (!f.exists() || QFileInfo(f).isSymLink() || !f.open(QIODevice::ReadOnly) || f.size()>4096) return view;
    const auto bytes=f.readAll();
    const auto m=QJsonDocument::fromJson(bytes).object();
    if (m["schema"]!=1 || m["camera_sha256"]!=view.key || m["grid"]!=Grid
        || m["reference_sha256"]!=Calibration || m["tof_mount_degrees"]!=90
        || m["processing_fov"]!=6 || m["sensor_fov"]!=14 || m["window_xy_px"]!=xy(OverlapWindow)
        || !validPoint(m["48x32"],160,128) || !validPoint(m["16x16"],160,128)) return view;
    view.nearPx=point(m["48x32"]);
    view.reachPx=point(m["16x16"]);
    view.digest=QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
    return view;
}

static QImage sampleRgb(const QImage &sdkRgb,const Model &model,int width,int height) {
    if (sdkRgb.size()!=QSize(2304,1296) || sdkRgb.format()!=QImage::Format_RGB888)
        throw std::runtime_error("Invalid Fusion640 RGB input");
    const auto &pixels=model.pixels;
    const auto stride=sdkRgb.bytesPerLine();
    const auto *source=sdkRgb.constBits();
    QImage rgb(width,height,QImage::Format_RGB888);
    if (rgb.isNull()) throw std::bad_alloc();
    for (int v=0;v<height;++v) {
        auto *row=rgb.scanLine(v);
        for (int u=0;u<width;++u) {
            const auto xy=pixels[v*width+u];
            const int dx=xy.x32&31, dy=xy.y32&31;
            const auto *a=source+(xy.y32>>5)*stride+3*(xy.x32>>5);
            const auto *b=xy.y32>=1295*32 ? a : a+stride;
            const int next=xy.x32>=2303*32 ? 0 : 3;
            for (int c=0;c<3;++c) {
                const int upper=a[c]*(32-dx)+a[c+next]*dx;
                const int lower=b[c]*(32-dx)+b[c+next]*dx;
                row[3*u+c]=uchar(((32-dy)*upper+dy*lower+512)>>10);
            }
        }
    }
    return rgb;
}

QImage rectify(const QImage &sdkRgb,QPoint w) {
    return sampleRgb(sdkRgb,calibration(w),Width,Height);
}

QImage rectifyPrior(const QImage &sdkRgb,QPoint w) {
    if (w==OverlapWindow) {
        static const Model local(OverlapWindow,true);
        return sampleRgb(sdkRgb,local,PriorWidth,PriorHeight);
    }
    if (!w.isNull()) throw std::runtime_error("Invalid prior viewport");
    static const Model reference(QPoint{},true);
    return sampleRgb(sdkRgb,reference,PriorWidth,PriorHeight);
}

QVector<Anchor> project(const RvTofFrame &frame) {
    const auto *profile=find(frame.metadata["assist_host_model"].toString());
    if (!profile || !profile->matchesSource(frame.metadata)
        || frame.samples.size()!=profile->columns()*profile->rows()*4
        || frame.sensorXyz.size()!=frame.sampleCount()) return {};
    const auto w=window(frame.metadata);
    const auto &cal=calibration(w);
    const QPoint shift=point(frame.metadata["fusion_unit_offset_px"])+point(frame.metadata[Manual])-w;
    // Sparse z-buffer. Clearing just the touched entries avoids a full image clear each frame.
    static thread_local std::vector<int> at(Pixels,-1);
    QVector<Anchor> points;
    points.reserve(frame.sampleCount());
    for (int id=0;id<frame.sampleCount();++id) {
        if (!frame.valid(id) || frame.snr(id)<6 || !frame.rangeUq2(id)) continue;
        const auto &p=frame.sensorXyz[id];
        const double norm=std::sqrt(double(p[0])*p[0]+double(p[1])*p[1]+double(p[2])*p[2]);
        if (!(p[2]>0 && std::abs(norm-frame.rangeUq2(id)*.00025)<.002)) continue;
        // GetFramePointCloud supplies native sensor XYZ in metres. R already
        // contains the mounting rotation. Do not rotate the raster or apply the old M again.
        const auto axis=[&](int i) {
            return cal.r[i][0]*p[0]+cal.r[i][1]*p[1]+cal.r[i][2]*p[2]+cal.t[i];
        };
        const double z=axis(2);
        if (!(z>.015 && z<=4.)) continue;
        const float u=float(Cx-Focal*axis(0)/z+shift.x()), v=float(Cy+Focal*axis(1)/z+shift.y());
        if (!(u>=0 && u<Width-.5f && v>=0 && v<Height-.5f)) continue;
        int &slot=at[int(v+.5f)*Width+int(u+.5f)];
        const Anchor a{u,v,float(z),quint32(id)};
        if (slot<0) {
            slot=int(points.size());
            points.push_back(a);
        } else if (points[slot].z>a.z) points[slot]=a;
    }
    for (const auto &a : points) at[int(a.v+.5f)*Width+int(a.u+.5f)]=-1;
    return points;
}

bool paired(const QJsonObject &metadata, const RvTofFrame &frame) {
    const auto *p=find(metadata["assist_host_model"].toString());
    if (!p || !p->matchesResult(metadata) || !p->matchesSource(frame.metadata)
        || frame.samples.size()!=p->columns()*p->rows()*4 || frame.sensorXyz.size()!=frame.sampleCount()) return false;
    for (auto key:{"tof_warning_flags","fusion_alignment","fusion_window_xy_px","fusion_unit_offset_px","fusion_unit_sha256",
                   "assist_tof_projection_offset_px","rectify_map_sha256","pairing_policy","pair_clock_source"})
        if (metadata.value(key)!=frame.metadata.value(key)) return false;
    if (metadata["source_protocol"]=="SYN1") {
        if (!synchronizedPair(metadata) || !synchronizedPair(frame.metadata)
            || metadata["sync"]!=frame.metadata["sync"]) return false;
    } else if (metadata["source_protocol"]!="HDA1" || metadata["boot_id"].toString().isEmpty()
               || metadata["boot_id"]!=frame.metadata["boot_id"]) return false;
    for (auto key:{"source_protocol","assist_host_model","generation","source_generation","frame_id","tof_sequence",
                   "tof_timestamp_ns","rgb_timestamp_ns","tof_reused","host_decoded_monotonic_ns","pair_delta_ms","sdk_session_epoch"})
        if (!metadata.contains(key) || metadata[key]!=frame.metadata[key]) return false;
    return true;
}
}
