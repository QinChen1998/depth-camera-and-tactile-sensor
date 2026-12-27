#pragma once
#include "../SceneInstanceBuffer.h"
#include <QFile>
#include <QImage>
#include <QJsonObject>
#include <memory>

namespace Motion {
class Analysis {
public:
    bool open(const QString &source, const QString &manifest, const QByteArray &loadedSessionHash={});
    bool loaded() const { return bool(m_frames); }
    const QJsonObject &summary() const { return m_meta; }
    int nearest(qint64 ns) const;
    QJsonObject row(int index);
    QImage comparison(int index) const;
    QImage depth(int index) const;
    QVector<SceneInstanceBuffer::InstanceTableEntry> map() const;
    static QVector<SceneInstanceBuffer::InstanceTableEntry> readPly(
        const QString &path, int count, const QByteArray &expectedHash);
private:
    struct Location { qint64 elapsed,offset; };
    QString m_directory;
    QJsonObject m_meta;
    QVector<Location> m_index;
    std::unique_ptr<QFile> m_frames;
};
} // namespace Motion
