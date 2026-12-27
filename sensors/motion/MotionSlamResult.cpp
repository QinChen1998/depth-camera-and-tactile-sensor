#include "MotionSlamResult.h"
#include "MotionAnalysis.h"
#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace Motion {
namespace {
bool finiteVector(const QJsonArray &a,int n) {
    if (a.size()!=n) return false;
    for (const auto &v:a) if (!v.isDouble() || !std::isfinite(v.toDouble())) return false;
    return true;
}

bool parsePose(const QJsonObject &row,SlamPose &p,const QString &mode) {
    p.elapsedNs=row["elapsed_ns"].toInteger(-1);
    p.segment=row["segment"].toInt(-1);
    p.component=row["component"].toInt(-1);
    p.inliers=row["inliers"].toInt(-1);
    p.state=row["state"].toString();
    p.method=row["method"].toString();
    if (p.state=="lost") return !p.segment && !p.component && !p.inliers && p.method=="none"
        && row["xyz_m"].isNull() && row["orientation_wxyz"].isNull() && row["rms_px"].isNull();
    if (p.state!="start" && p.state!="tracked" && p.state!="loop" && p.state!="relocalization") return false;
    const bool depth=p.method=="depth_seed" || p.method=="rgbd";
    const bool gyro=depth || p.method=="gyro_depth";
    if (mode=="vio" && (p.method!="vio" || !row["tof_seq"].isNull())) return false;
    if ((mode=="rgbd" && !depth) || (mode=="gyro_depth" && !gyro)
        || (!gyro && p.method!="vio" && p.method!="tof_scale")) return false;
    const auto xyz=row["xyz_m"].toArray(),q=row["orientation_wxyz"].toArray();
    if (!finiteVector(xyz,3) || !finiteVector(q,4) || p.segment<=0 || p.component<=0
        || p.component>p.segment || p.inliers<1 || p.inliers>4096 || row["rms_px"].toDouble(-1)<0) return false;
    p.centreMm=QVector3D(float(xyz[0].toDouble()),float(xyz[1].toDouble()),float(xyz[2].toDouble()))*1000.f;
    p.rotation=QQuaternion(float(q[0].toDouble()),float(q[1].toDouble()),float(q[2].toDouble()),float(q[3].toDouble()));
    return p.centreMm.lengthSquared()<1.e12f && std::abs(p.rotation.lengthSquared()-1.f)<.002f;
}

bool readPath(const QDir &folder,const QJsonObject &info,const Reader &rec,
              const QVector<qsizetype> &rgb,SlamPath &out) {
    QFile stream(folder.filePath("poses.jsonl"));
    if (!stream.open(QIODevice::ReadOnly)) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QSet<int> components;
    int segment=0,loss=0,longest=0;
    qsizetype nextDepth=0;
    QJsonObject methods;
    for (qsizetype i=0;i<rgb.size();++i) {
        const auto line=stream.readLine(4096);
        if (line.isEmpty() || line.size()>=4095) return false;
        hash.addData(line);
        const auto row=QJsonDocument::fromJson(line).object();
        SlamPose pose;
        if (row["index"].toInt(-1)!=i || row["rgb_seq"].toInteger(-1)!=qint64(rec.sequence(rgb[i]))
            || !parsePose(row,pose,out.mode) || pose.elapsedNs!=rec.elapsed(rgb[i])) return false;
        if (!row["tof_seq"].isNull()) {
            const auto seq=row["tof_seq"].toInteger(-1);
            if (seq<=0 || out.mode=="vio") return false;
            // Associations must be unique, time-local and actually present
            // in this recording, including on a frame whose pose was lost.
            while (nextDepth<rec.size() && (rec.stream(nextDepth)!=Stream::Tof
                   || rec.sequence(nextDepth)<quint64(seq))) ++nextDepth;
            if (nextDepth>=rec.size() || rec.sequence(nextDepth)!=quint64(seq)
                || std::abs(rec.elapsed(nextDepth)-pose.elapsedNs)>120000000) return false;
            ++nextDepth;
        } else if (pose.method=="depth_seed") return false;
        if (pose.valid()) {
            loss=0;
            methods[pose.method]=methods.value(pose.method).toInt()+1;
            const bool start=pose.state=="start";
            if (start) ++segment;
            if (pose.segment!=segment || (!start && (i==0 || !out.poses.last().valid()
                || pose.component!=out.poses.last().component))) return false;
            if (!start && pose.component==info["main_component"].toInt(-1))
                out.distanceM+=double((pose.centreMm-out.poses.last().centreMm).length())*.001;
            ++out.located;
            components.insert(pose.component);
            out.loops+=pose.state=="loop";
            out.recovered+=pose.state=="relocalization";
        } else longest=std::max(longest,++loss);
        out.poses.push_back(pose);
    }
    out.component=info["main_component"].toInt(-1);
    out.components=int(components.size());
    if (!stream.atEnd() || info["poses_sha256"]!=QString::fromLatin1(hash.result().toHex())
        || info["located"].toInt(-1)!=out.located || info["segments"].toInt(-1)!=segment
        || info["longest_loss_frames"].toInt(-1)!=longest || info["methods"]!=methods
        || std::abs(info["coverage"].toDouble(-1.)-double(out.located)/rgb.size())>1.e-8
        || info["loops"].toInt(-1)!=out.loops || info["relocalizations"].toInt(-1)!=out.recovered
        || info["components"].toInt(-1)!=out.components
        || (out.located?!components.contains(out.component):out.component!=0)) return false;
    const auto mapping=info["mapping"].toObject();
    out.vertices=mapping["vertices"].toInt(-1);
    out.mapKind=mapping["kind"].toString();
    if (mapping["component"].toInt(-1)!=out.component) return false;
    if (!out.vertices) return out.mapKind=="none";
    if (!out.located || (out.mapKind!="native" && out.mapKind!="visual")
        || (out.mode=="vio" && out.mapKind!="visual")
        || (out.mode!="vio" && out.mode!="hybrid" && out.mapKind!="native")) return false;
    const auto expected=mapping["sha256"].toString().toLatin1();
    if (expected.size()!=64) return false;
    const auto full=Analysis::readPly(folder.filePath("map.ply"),out.vertices,expected);
    if (full.isEmpty() || full.size()!=out.vertices) return false;
    // A bounded display sample. The exported PLY retains every accepted cell.
    const int step=(out.vertices+23999)/24000;
    for (int i=0;i<out.vertices;i+=step) {
        auto point=full[i];
        point.position*=QVector3D(1.f,-1.f,-1.f); // renderer -> RGB optical millimetres
        out.points.push_back(point);
    }
    return true;
}
}

bool SlamResult::open(const Reader *recording,const QString &manifest) {
    QFile file(manifest);
    if (!recording || QFileInfo(file).fileName()!="slam.json" || !file.open(QIODevice::ReadOnly)
        || file.size()>65536) return false;
    const auto meta=QJsonDocument::fromJson(file.readAll()).object();
    const int count=meta["frames"].toInt();
    const auto methods=meta["variants"].toArray();
    if (meta["format"]!="cxwl-motion-slam" || meta["schema"]!=1 || meta["status"]!="complete"
        || meta["session_sha256"]!=QString::fromLatin1(recording->sessionHash())
        || meta["hardware_synchronized"]!=false || meta["source_simulated"]!=recording->info().simulated
        || meta["source_gaps"]!=recording->info().gaps || !meta["timing"].isObject()
        || count<3 || count>5400 || methods.isEmpty() || methods.size()>4) return false;
    QVector<qsizetype> rgb;
    for (qsizetype i=0;i<recording->size() && rgb.size()<count;++i)
        if (recording->stream(i)==Stream::Rgb) rgb.push_back(i);
    if (rgb.size()!=count) return false;
    QSet<QString> allowed={"hybrid","vio","gyro_depth","rgbd"};
    QVector<SlamPath> parsed;
    for (const auto &m:methods) {
        SlamPath path;
        path.mode=m.toObject()["mode"].toString();
        if (!allowed.remove(path.mode) || (path.mode!="vio" && !recording->info().referenceProjectionAllowed())) return false;
        const QDir dir(QFileInfo(file).absoluteDir().filePath(path.mode));
        if (!readPath(dir,m.toObject(),*recording,rgb,path)) return false;
        parsed.push_back(std::move(path));
    }
    paths=std::move(parsed);
    timing=meta["timing"].toObject();
    return true;
}

int SlamResult::nearest(qint64 ns) const {
    if (paths.isEmpty() || ns<0) return -1;
    const auto &poses=paths.first().poses;
    auto it=std::lower_bound(poses.cbegin(),poses.cend(),ns,
        [](const SlamPose &p,qint64 t){return p.elapsedNs<t;});
    if (it==poses.cend() || (it!=poses.cbegin() && ns-(it-1)->elapsedNs<=it->elapsedNs-ns)) --it;
    return std::abs(ns-it->elapsedNs)<=75000000 ? int(it-poses.cbegin()) : -1;
}
} // namespace Motion
