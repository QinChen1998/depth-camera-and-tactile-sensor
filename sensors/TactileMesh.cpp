#include "TactileMesh.h"

#include <QtEndian>
#include <cmath>
#include <cstring>
#include <utility>

bool readTactilePly(const QByteArray &bytes, QVector<QVector3D> &positions, QVector<quint32> &indices,
                    QVector<quint8> *ambient)
{
    const auto headerEnd = bytes.indexOf("end_header\n");
    if (headerEnd < 0 || headerEnd > 512) return false;
    const auto lines = bytes.left(headerEnd).split('\n');
    const bool hasAmbient = lines.size() == 10 && lines[6] == "property uchar ambient";
    const int facesLine = hasAmbient ? 7 : 6;
    const int vertexStride = hasAmbient ? 13 : 12;
    if (lines.size() != facesLine + 3 || lines[0] != "ply" || lines[1] != "format binary_little_endian 1.0"
        || !lines[2].startsWith("element vertex ") || lines[3] != "property float x" || lines[4] != "property float y"
        || lines[5] != "property float z" || !lines[facesLine].startsWith("element face ")
        || lines[facesLine + 1] != "property list uchar uint vertex_indices") return false;
    bool vertexCountOk = false, faceCountOk = false;
    const int vertices = lines[2].mid(15).toInt(&vertexCountOk);
    const int faces = lines[facesLine].mid(13).toInt(&faceCountOk);
    const auto start = headerEnd + qsizetype(sizeof("end_header\n") - 1);
    if (!vertexCountOk || !faceCountOk || vertices <= 0 || vertices > 100000 || faces <= 0 || faces > 100000
        || bytes.size() != start + vertices * vertexStride + faces * 13) return false;

    auto *data = bytes.constData() + start;
    QVector<QVector3D> meshPositions;
    QVector<quint8> meshAmbient;
    const bool readAmbient = hasAmbient && ambient;
    meshPositions.reserve(vertices);
    if (readAmbient) meshAmbient.reserve(vertices);
    for (int i = 0; i < vertices; ++i, data += vertexStride) {
        QVector3D position;
        for (int axis = 0; axis < 3; ++axis) {
            const auto bits = qFromLittleEndian<quint32>(data + axis * 4);
            float value;
            std::memcpy(&value, &bits, sizeof(value));
            if (!std::isfinite(value) || std::abs(value) > 1) return false;
            position[axis] = value;
        }
        meshPositions.append(position);
        if (readAmbient) meshAmbient.append(static_cast<quint8>(data[12]));
    }
    QVector<quint32> meshIndices;
    meshIndices.reserve(faces * 3);
    for (int i = 0; i < faces; ++i, data += 13) {
        if (data[0] != 3) return false;
        for (int j = 0; j < 3; ++j) {
            const auto vertex = qFromLittleEndian<quint32>(data + 1 + j * 4);
            if (vertex >= quint32(vertices)) return false;
            meshIndices.append(vertex);
        }
    }
    positions = std::move(meshPositions);
    indices = std::move(meshIndices);
    if (ambient) *ambient = std::move(meshAmbient);
    return true;
}
