#include "MotionCalibration.h"
#include "MotionData.h"

#include <QJsonArray>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace Motion {
namespace {
constexpr float G=9.80665f;
constexpr quint64 HoldNs=900000000;
const QVector3D directions[]={{0,0,1},{0,0,-1},{0,-1,0},{0,1,0},{1,0,0},{-1,0,0}};

bool plausible(const RestSample &s) {
    return std::abs(s.force.length()-G)<1.05f && s.gyro.length()<.085f;
}

QJsonArray triple(QVector3D v) { return {v.x(),v.y(),v.z()}; }
bool vectorFrom(const QJsonValue &value,QVector3D &v) {
    const auto a=value.toArray();
    if (a.size()!=3) return false;
    for (int k=0;k<3;++k) {
        if (!a.at(k).isDouble()) return false;
        v[k]=float(a.at(k).toDouble());
    }
    return true;
}
}

bool ImuCorrection::valid() const {
    return (positions==6 || positions==5) && offset.length()<1.2f && gyro.length()<.085f &&
        std::abs(scale.x()-1)<.10f && std::abs(scale.y()-1)<.10f && std::abs(scale.z()-1)<.10f;
}
QJsonObject ImuCorrection::json() const {
    return {{"schema",1},{"positions",positions},{"accel_bias_m_s2",triple(offset)},{"accel_scale",triple(scale)},
            {"gyro_bias_rad_s",triple(gyro)}};
}
std::optional<ImuCorrection> ImuCorrection::read(const QJsonObject &obj) {
    ImuCorrection c;
    c.positions=obj["positions"].toInt();
    if (obj["schema"]!=1 || !vectorFrom(obj["accel_bias_m_s2"],c.offset)
        || !vectorFrom(obj["accel_scale"],c.scale) || !vectorFrom(obj["gyro_bias_rad_s"],c.gyro)
        || !c.valid()) return {};
    return c;
}

void RestWindow::clear() { *this=RestWindow{}; }
int RestWindow::progress() const {
    return m_count ? int(std::min<quint64>(100,(m_last-m_first)*100/HoldNs)) : 0;
}
std::optional<RestSample> RestWindow::sample() const {
    if (m_count<100 || m_last-m_first<HoldNs || !plausible(m_mean)) return {};
    return m_mean;
}
void RestWindow::push(const Packet &p) {
    if (p.stream!=Stream::Imu || !p.valid()) { clear(); return; }
    if (p.discontinuity || p.missing || (m_count && m_epoch!=p.imuEpoch)) clear();
    for (const auto &s:p.samples) {
        const auto *a=s.specific_force_m_s2, *w=s.gyro_rad_s;
        const QVector3D accel(a[0],a[1],a[2]), rate(w[0],w[1],w[2]);
        if (rawImuLimit(s) || !validImuTime(s) || std::abs(accel.length()-G)>1.2f
            || rate.length()>.12f) { clear(); continue; }
        if (m_count && (m_sequence+1!=s.sequence || s.timestamp_ns<=m_last || s.timestamp_ns-m_last>5000000
            || (accel-m_mean.force).length()>.30f || (rate-m_mean.gyro).length()>.05f)) clear();
        if (!m_count) m_first=s.timestamp_ns;
        m_last=s.timestamp_ns; m_sequence=s.sequence; m_epoch=p.imuEpoch;
        m_count=std::min(m_count+1,1800);
        const float weight=1.f/m_count;
        const auto add=[weight](QVector3D value,QVector3D &mean,float &variance) {
            const auto d=value-mean;
            mean+=weight*d;
            variance=(1-weight)*(variance+weight*d.lengthSquared());
        };
        add(accel,m_mean.force,m_forceVar);
        add(rate,m_mean.gyro,m_gyroVar);
        if (m_count>=32 && (m_forceVar>.09f*.09f || m_gyroVar>.015f*.015f)) clear();
    }
}

bool fitsNextFace(const QVector<RestSample> &faces,const RestSample &next) {
    const int n=int(faces.size());
    if (n>=6 || !plausible(next)) return false;
    const auto unit=next.force.normalized();
    for (int i=0;i<n;++i) {
        const auto &old=faces.at(i);
        const float dot=QVector3D::dotProduct(unit,old.force.normalized());
        if ((i/2==n/2 ? dot>-.97f : std::abs(dot)>.21f) || (old.gyro-next.gyro).length()>.013f)
            return false;
    }
    if (n>=4) {
        const auto x=QVector3D::crossProduct(faces[3].force-faces[2].force,faces[0].force-faces[1].force);
        if (QVector3D::dotProduct(unit,x.normalized())*(n==4?1.f:-1.f)<.96f) return false;
    }
    return true;
}

namespace {
bool solveStep(double (&m)[6][7]) {
    for (int i=0;i<6;++i) {
        int pivot=i;
        for (int j=i+1;j<6;++j)
            if (std::abs(m[j][i])>std::abs(m[pivot][i])) pivot=j;
        if (std::abs(m[pivot][i])<.08) return false;
        if (pivot!=i) std::swap(m[pivot],m[i]);
        const double diagonal=m[i][i];
        for (int k=i;k<=6;++k) m[i][k]/=diagonal;
        for (int j=0;j<6;++j) {
            if (i==j) continue;
            const double factor=m[j][i];
            for (int k=i;k<=6;++k) m[j][k]-=factor*m[i][k];
        }
    }
    return true;
}
}

std::optional<FaceCalibration> solveFaces(const QVector<RestSample> &faces) {
    const int n=int(faces.size());
    if (n!=5 && n!=6) return {};
    FaceCalibration fit;
    auto &c=fit.correction;
    c.positions=n;
    for (int i=0;i<n;++i) {
        if (!fitsNextFace(faces.first(i),faces[i])) return {};
        c.gyro+=faces[i].gyro/float(n);
    }
    // A cable can prevent the last placement. With only five observations
    // retain the nominal scale of the unpaired chip axis, never infer it.
    int fixed=-1;
    if (n==5) {
        const auto side=faces[4].force.normalized();
        for (int k=0;k<3;++k) if (std::abs(side[k])>.96f) fixed=k;
        if (fixed<0) return {};
    }
    // Newton steps for |scale * (raw/g - centre)|² = 1. Solving on the
    // chip axes avoids interpreting slight support tilt as cross-axis gain.
    double center[3]{}, gain[3]={1,1,1};
    for (int pass=0;pass<6;++pass) {
        double m[6][7]{};
        for (int i=0;i<n;++i) {
            m[i][6]=1.;
            for (int k=0;k<3;++k) {
                const double x=faces[i].force[k]/double(G)-center[k];
                const double v=gain[k]*x;
                m[i][k]=-2*v*gain[k];
                m[i][k+3]=2*v*x;
                m[i][6]-=v*v;
            }
        }
        if (fixed>=0) m[5][3+fixed]=1.;
        if (!solveStep(m)) return {};
        for (int k=0;k<3;++k) {
            center[k]+=m[k][6];
            gain[k]+=m[3+k][6];
        }
    }
    for (int k=0;k<3;++k) {
        c.offset[k]=float(center[k]*G);
        c.scale[k]=float(gain[k]);
    }
    if (!c.valid()) return {};
    const auto half=[&](int i) { return (c.apply(faces[i].force)-c.apply(faces[i+1].force))*.5f; };
    const auto mount=solveMount(half(2),half(0));
    if (!mount) return {};
    fit.mount=*mount;
    for (int i=0;i<n;++i) {
        const auto a=fit.mount.rotatedVector(c.apply(faces[i].force));
        const double dot=QVector3D::dotProduct(a.normalized(),directions[i]);
        fit.maxAngle=std::max(fit.maxAngle,qRadiansToDegrees(std::acos(std::clamp(dot,-1.,1.))));
        if (std::abs(a.length()-G)>.05f || fit.maxAngle>4. || (faces[i].gyro-c.gyro).length()>.009f)
            return {};
    }
    return fit;
}

bool verifyUpright(const FaceCalibration &cal,const RestSample &sample) {
    const auto &c=cal.correction;
    const auto v=cal.mount.rotatedVector(c.apply(sample.force));
    return validRotation(cal.mount) && c.valid() && plausible(sample) &&
        std::abs(v.length()-G)<.15f && -v.normalized().y()>std::cos(qDegreesToRadians(2.f))
        && (sample.gyro-c.gyro).length()<.012f;
}
} // namespace Motion
