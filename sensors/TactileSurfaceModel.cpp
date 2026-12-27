#include "TactileSurfaceModel.h"
#include "shared/PlyMesh.h"
#include "TactileHistory.h"
#include "TactileSdk.h"
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <array>
#include <cmath>

namespace {
bool loadHousing(const QByteArray &bytes, TactileSurfaceModel &model) {
    if (!readPlyMesh(bytes, model.meshVertices, model.meshIndices)) return false;
    for (auto &position : model.meshVertices)
        position = (model.meshRotation.rotatedVector(position) + model.meshPosition) * 1000;
    return true;
}

bool vector(const QJsonValue &value,QVector3D &target) {
    const auto a=value.toArray();
    if(a.size()!=3)return false;
    for(const auto &v:a)if(!v.isDouble()||!std::isfinite(v.toDouble())||std::abs(v.toDouble())>1)return false;
    target=QVector3D(float(a[0].toDouble()),float(a[1].toDouble()),float(a[2].toDouble()));return true;
}
std::array<TactileSurfaceModel,3> load() {
    std::array<TactileSurfaceModel,3> models{};
    QFile file(":/tactile/surfaces.json");
    if(!file.open(QIODevice::ReadOnly))return models;
    const auto doc=QJsonDocument::fromJson(file.readAll()).object();
    const auto sensors=doc["sensors"].toArray();
    if(doc["version"].toInt()!=1||doc["units"].toString()!="m"||sensors.size()!=3)return models;
    const QStringList ids={"fingertip","terminal","ultrathin"};
    for(int i=0;i<3;++i) {
        const auto s=sensors[i].toObject();auto &model=models[i];
        const QString path=":/tactile/"+ids[i]+".ply";
        QFile mesh(path);
        if(s["id"].toString()!=ids[i]||!mesh.open(QIODevice::ReadOnly))continue;
        const auto bytes=mesh.readAll();
        if(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()!=s["meshSha256"].toString().toLatin1())continue;
        model.mesh=QUrl("qrc"+path);
        if(!vector(s["meshPositionM"],model.meshPosition)||!vector(s["boundsCenterM"],model.boundsCenter)
            ||!vector(s["boundsSizeM"],model.boundsSize)||!vector(s["resultantPositionM"],model.resultantPosition))continue;
        if(model.boundsSize.x()<=0||model.boundsSize.y()<=0||model.boundsSize.z()<=0)continue;
        const auto q=s["meshRotation"].toArray();bool finite=q.size()==4;
        for(const auto &v:q)finite &= v.isDouble()&&std::isfinite(v.toDouble());
        if(!finite)continue;
        model.meshRotation=QQuaternion(float(q[0].toDouble()),float(q[1].toDouble()),float(q[2].toDouble()),float(q[3].toDouble()));
        if(std::abs(model.meshRotation.lengthSquared()-1)>1e-5||!loadHousing(bytes,model))continue;
        const auto points=s["points"].toArray();
        if(points.size()!=(i==2?16:20))continue;
        bool okay=true;
        for(int p=0;p<points.size();++p) {
            const auto point=points[p].toObject();QVector3D position,normal;
            if(point["id"].toString()!=QString("P%1").arg(p+1)||!vector(point["positionM"],position)
                ||!vector(point["normal"],normal)||std::abs(normal.lengthSquared()-1)>1e-4||normal.z()<.2){okay=false;break;}
            model.positions.append(position);model.normals.append(normal);
        }
        // The PLY and its normals describe the housing. Only the SDK defines
        // physical and interpolated sampling locations and source weights.
        CxtFrame empty{sizeof(CxtFrame)};
        empty.model = i + 1;
        empty.point_count = uint32_t(points.size());
        empty.flags = CXT_SYNTHETIC;
        for (int level=0; okay && level<2; ++level) {
            CxtDisplay layout{sizeof(CxtDisplay)};
            if (!tactile::sdkCompatible() || Cxt_MakeDisplay(&empty, level+1, CXT_RAW, 0, &layout) != CXT_OK ||
                layout.physical_count != empty.point_count || layout.count > CXT_MAX_DISPLAY) {
                okay = false;
                break;
            }
            for (uint32_t n=0; n<layout.count; ++n) {
                const auto &node = layout.points[n];
                const QVector3D xyz(float(node.position_m[0]),float(node.position_m[1]),float(node.position_m[2]));
                if (n < layout.physical_count) {
                    if ((model.positions[n]-xyz).length() > 1e-6f || node.source_count!=1 || node.sources[0]!=n)
                        okay = false;
                    model.positions[n] = xyz;
                    continue;
                }
                TactileInterpolatedPoint point;
                point.position = xyz;
                if (node.source_count < 3 || node.source_count > 4) { okay = false; break; }
                for (uint32_t j=0; j<node.source_count; ++j) {
                    if (node.sources[j]>=layout.physical_count) { okay = false; break; }
                    point.sources.append(int(node.sources[j]));
                    point.weights.append(node.weights[j]);
                }
                model.interpolation[level].append(point);
            }
        }
        model.valid=okay;
    }
    return models;
}
}
const TactileSurfaceModel &tactileSurfaceModel(int type) {
    static const auto models=load();
    static const TactileSurfaceModel invalid;
    return type>=0&&type<3?models[type]:invalid;
}
int tactileDisplayPointCount(int type,int gridSize) {
    if(type<0||type>=3)return 0;
    const int raw=tactile::sensorLayout(type).points.size();
    const auto &surface=tactileSurfaceModel(type);
    return raw+(surface.valid&&gridSize>=3&&gridSize<=4?surface.interpolation[gridSize-3].size():0);
}
namespace {
const tactile::Force &forceValue(const tactile::Force &value) { return value; }
const tactile::Force &forceValue(const tactile::Point &value) { return value.force; }
// A native snapshot is passed through unchanged for regular acquisition.
// Display-only transitions and old history can use a newer software baseline.
// Materialize those values in a separate synthetic frame, never in the raw log.
template<class Values>
bool makeDisplay(const Values &values, const CxtFrame *source, int type, int grid,
                 const tactile::Frame *baseline, double threshold, CxtDisplay &out)
{
    if (type<0 || type>2 || grid<2 || grid>4 || values.size()!=tactile::sensorLayout(type).points.size()
        || !std::isfinite(threshold) || threshold<0 || threshold>65535 || !tactile::sdkCompatible()) return false;
    const bool relative=baseline && baseline->valid && baseline->hardwareType==type;
    const auto *zero=relative ? &baseline->fingers[type].modules[0].points : nullptr;
    CxtFrame input{sizeof(CxtFrame)};
    if (source) input=*source;
    else {
        input.model=type+1;
        input.point_count=uint32_t(values.size());
        input.flags=CXT_SYNTHETIC;
    }
    if (input.model!=uint32_t(type+1) || input.point_count!=values.size() || input.out_of_range_mask) return false;
    bool newBaseline = relative && !(input.flags & CXT_ZERO_VALID);
    for (int i=0; i<values.size(); ++i) {
        const auto v=forceValue(values[i]);
        if (!source) {
            if (!tactile::finiteForce(v) || std::abs(v.x)>32767 || std::abs(v.y)>32767 || v.z<0 || v.z>32767)
                return false;
            input.raw[i]={int(v.x),int(v.y),int(v.z)};
            input.registers[3*i]=uint16_t(int(v.x));
            input.registers[3*i+1]=uint16_t(int(v.y));
            input.registers[3*i+2]=uint16_t(v.z);
            input.sum.x+=int(v.x); input.sum.y+=int(v.y); input.sum.z+=int(v.z);
        }
        if (relative) {
            const auto d=tactile::relativeForce(v,zero->at(i).force);
            const auto &prior=input.delta[i];
            newBaseline |= prior.x!=d.x || prior.y!=d.y || prior.z!=d.z;
        }
    }
    if (newBaseline) {
        input.flags=CXT_SYNTHETIC | CXT_ZERO_VALID | CXT_ZERO_MANUAL;
        input.zero_samples=1;
        input.delta_sum={};
        for (int i=0; i<values.size(); ++i) {
            const auto d=tactile::relativeForce(forceValue(values[i]),zero->at(i).force);
            input.delta[i]={int(d.x),int(d.y),int(d.z)};
            input.delta_sum.x+=int(d.x); input.delta_sum.y+=int(d.y); input.delta_sum.z+=int(d.z);
        }
    }
    out.size=sizeof(out);
    return Cxt_MakeDisplay(&input,grid-2,relative?CXT_DELTA:CXT_RAW,uint32_t(threshold),&out)==CXT_OK;
}

tactile::Force displayValue(const CxtDisplay &out,int point)
{
    if (point<0 || point>=int(out.count)) return {};
    const auto &v=out.points[point].value;
    return {v[0],v[1],v[2]};
}
}

TactileDisplay tactileDisplay(const tactile::Frame &frame,int grid,const tactile::Frame *baseline,double threshold)
{
    if (!frame.rangeOk || !frame.crcOk || !tactile::validateFrame(frame)) return {};
    const int type=frame.hardwareType;
    if (!baseline || !tactile::matchingBaseline(frame,*baseline) || !tactile::validateFrame(*baseline))
        baseline=nullptr;
    CxtDisplay out{};
    const auto &raw=frame.fingers[type].modules[0].points;
    if (!makeDisplay(raw,frame.sdk.get(),type,grid,baseline,threshold,out)) return {};
    TactileDisplay result;
    result.resultant={double(out.sum.x),double(out.sum.y),double(out.sum.z)};
    result.values.reserve(out.count);
    for (uint32_t i=0;i<out.count;++i) result.values.append(displayValue(out,i));
    return result;
}

tactile::Force tactileHistoryPoint(const QVector<tactile::Force> &raw,const CxtFrame *sdk,int type,int grid,
                                   int point,const tactile::Frame *baseline,double threshold)
{
    CxtDisplay out{};
    return makeDisplay(raw,sdk,type,grid,baseline,threshold,out) ? displayValue(out,point) : tactile::Force{};
}

tactile::Force sampleTactileDisplayPoint(const QVector<tactile::Force> &raw,int type,int grid,int point)
{
    return tactileHistoryPoint(raw,nullptr,type,grid,point,nullptr,0);
}

tactile::Force sampleTactileDisplayPoint(const QVector<tactile::Point> &raw,int type,int grid,int point)
{
    CxtDisplay out{};
    return makeDisplay(raw,nullptr,type,grid,nullptr,0,out) ? displayValue(out,point) : tactile::Force{};
}
