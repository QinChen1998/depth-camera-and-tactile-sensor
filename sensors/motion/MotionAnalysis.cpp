#include "MotionAnalysis.h"
#include <QCryptographicHash>
#include <QDir>
#include <QImageReader>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Motion {
namespace {
constexpr qint64 MaximumRow=262144;
QJsonObject object(QFile &file) { return QJsonDocument::fromJson(file.readLine(MaximumRow)).object(); }
QImage image(const QString &path,const char *format,QSize size) {
    if (QFileInfo(path).size()>12*1024*1024) return {};
    QImageReader reader(path,format); reader.setAutoDetectImageFormat(false);
    if (reader.size()!=size) return {};
    const auto result=reader.read();
    return result.size()==size?result:QImage();
}
}
bool Analysis::open(const QString &source,const QString &manifest,const QByteArray &loadedSessionHash) {
    const auto path=QFileInfo(manifest);
    QFile file(manifest),session(source);
    if (path.fileName()!="analysis.json" || !file.open(QIODevice::ReadOnly) || file.size()>65536
        || !session.open(QIODevice::ReadOnly) || session.size()>65536) return false;
    const auto header=session.readAll();
    const auto hash=QCryptographicHash::hash(header,QCryptographicHash::Sha256).toHex();
    if (!loadedSessionHash.isEmpty() && hash!=loadedSessionHash) return false;
    const auto recording=QJsonDocument::fromJson(header).object();
    const auto meta=QJsonDocument::fromJson(file.readAll()).object();
    const int count=meta["frames"].toInt();
    if (count<=0 || count>2000000 || meta["schema"]!=1 || meta["format"]!="cxwl-motion-lab"
        || meta["status"]!="complete" || meta["session_sha256"]!=QString::fromLatin1(hash)
        || recording["format"]!="cxwl-rgb-tof-imu" || recording["schema"]!=1
        || (recording["status"]!="complete" && recording["status"]!="gaps")
        || !recording["simulated"].isBool() || meta["source_simulated"]!=recording["simulated"]
        || meta["source_gaps"]!=(recording["status"]=="gaps")
        || recording["hardware_synchronized"]!=false || meta["hardware_synchronized"]!=false) return false;
    const auto dir=path.absoluteDir();
    auto frames=std::make_unique<QFile>(dir.filePath("frames.jsonl"));
    if (!frames->open(QIODevice::ReadOnly)) return false;
    QVector<Location> index;
    QCryptographicHash digest(QCryptographicHash::Sha256);
    const bool bound=meta.contains("index_sha256");
    while (!frames->atEnd()) {
        const auto pos=frames->pos();
        const auto line=frames->readLine(MaximumRow);
        if (line.isEmpty() || line.size()>=MaximumRow-1) return false;
        if (bound) digest.addData(line);
        const auto row=QJsonDocument::fromJson(line).object();
        const auto ts=row["elapsed_ns"].toInteger(-1);
        if (ts<0 || ts>recording["elapsed_ns"].toInteger(-1)
            || (!index.isEmpty() && ts<index.last().elapsed) || index.size()>=count
            || row["index"].toInt(-1)!=index.size() || !row["regions"].isArray() || !row["detections"].isArray()
            || row["depth_keyframe"].toInt(-1)<0 || row["depth_keyframe"].toInt()>index.size()) return false;
        index.push_back({ts,pos});
    }
    if (index.size()!=count || (bound && meta["index_sha256"]!=QString::fromLatin1(digest.result().toHex()))) return false;
    m_directory=dir.path(); m_meta=meta;
    m_frames=std::move(frames); m_index=std::move(index);
    return true;
}

int Analysis::nearest(qint64 ns) const {
    if (m_index.isEmpty() || ns<0) return -1;
    auto found=std::lower_bound(m_index.cbegin(),m_index.cend(),ns,
        [](Location l,qint64 n){return l.elapsed<n;});
    if (found==m_index.cend() || (found!=m_index.cbegin() && ns-(found-1)->elapsed<=found->elapsed-ns)) --found;
    return std::abs(found->elapsed-ns)<=120000000 ? int(found-m_index.cbegin()) : -1;
}
QJsonObject Analysis::row(int index) {
    if (!m_frames || index<0 || index>=m_index.size() || !m_frames->seek(m_index[index].offset)) return {};
    const auto data=object(*m_frames);
    return data["index"].toInt(-1)==index?data:QJsonObject{};
}
QImage Analysis::comparison(int index) const {
    if (index<0 || index>=m_index.size()) return {};
    return image(m_directory+QString("/preview/%1.jpg").arg(index,6,10,QChar('0')),"JPEG",{1536,432});
}
QImage Analysis::depth(int index) const {
    if (index<0 || index>=m_index.size()) return {};
    const auto path=m_directory+QString("/depth/%1").arg(index,6,10,QChar('0'));
    const auto z=image(path+".png","PNG",{512,288});
    const auto mask=image(path+"-mask.png","PNG",{512,288});
    if (z.format()!=QImage::Format_Grayscale16 || mask.format()!=QImage::Format_Grayscale8) return {};
    QImage out(z.size(),QImage::Format_RGB32);
    int nearest=65535,farthest=0;
    for (int y=0;y<z.height();++y) {
        const auto *row=reinterpret_cast<const quint16 *>(z.constScanLine(y));
        for (int x=0;x<z.width();++x) if (row[x]) {
            nearest=std::min(nearest,int(row[x])); farthest=std::max(farthest,int(row[x]));
        }
    }
    for (int y=0;y<z.height();++y) {
        const auto *row=reinterpret_cast<const quint16 *>(z.constScanLine(y));
        const auto *support=mask.constScanLine(y);
        auto *pixels=reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x=0;x<z.width();++x) {
            if (support[x]>2 || bool(row[x])!=bool(support[x])) return {};
            const auto fraction=double(row[x]-nearest)/std::max(1,farthest-nearest);
            pixels[x]=!support[x] ? qRgb(20,29,43) : support[x]==2 ? qRgb(245,250,255)
                : QColor::fromHsvF(.62f*float(fraction),.77f,.95f).rgb();
        }
    }
    return out;
}

QVector<SceneInstanceBuffer::InstanceTableEntry> Analysis::map() const {
    const auto meta=m_meta["mapping"].toObject();
    const int n=meta["vertices"].toInt();
    if (meta["measured_cells_only"]!=true) return {};
    return readPly(m_directory+"/map.ply",n,{});
}

QVector<SceneInstanceBuffer::InstanceTableEntry> Analysis::readPly(
    const QString &path,int n,const QByteArray &expectedHash) {
    QFile ply(path);
    if (n<1 || n>500000 || !ply.open(QIODevice::ReadOnly)) return {};
    const auto header=QByteArray("ply\nformat binary_little_endian 1.0\ncomment RGB optical coordinates in metres\n"
        "element vertex ")+QByteArray::number(n)+"\nproperty float x\nproperty float y\nproperty float z\n"
        "property uchar red\nproperty uchar green\nproperty uchar blue\nend_header\n";
    if (ply.size()!=header.size()+n*15 || ply.read(header.size())!=header) return {};
    const auto bytes=ply.readAll();
    if (bytes.size()!=n*15) return {};
    if (!expectedHash.isEmpty()) {
        QCryptographicHash digest(QCryptographicHash::Sha256);
        digest.addData(header); digest.addData(bytes);
        if (digest.result().toHex()!=expectedHash) return {};
    }
    QVector<SceneInstanceBuffer::InstanceTableEntry> points;
    points.reserve(n);
    for (int i=0;i<n;++i) {
        const auto *data=reinterpret_cast<const uchar *>(bytes.constData()+i*15);
        float v[3]; std::memcpy(v,data,12);
        const QVector3D xyz(v[0],-v[1],-v[2]);
        if (!(xyz.lengthSquared()<1000000.f)) return {};
        points.push_back({xyz*1000.f,8.f,QVector4D(data[12]/255.f,data[13]/255.f,data[14]/255.f,1.f)});
    }
    return points;
}
} // namespace Motion
