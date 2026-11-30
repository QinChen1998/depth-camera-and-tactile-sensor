#pragma once

#include <QByteArray>
#include <QVector>
#include <QVector3D>

// The optional ambient channel is 255 at full light. Its output is empty on position-only meshes.
bool readTactilePly(const QByteArray &bytes, QVector<QVector3D> &positions, QVector<quint32> &indices,
                    QVector<quint8> *ambient = nullptr);
