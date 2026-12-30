#pragma once
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#ifndef DCTS_CUSTOMER_BUILD
#include "Fusion640Geometry.h"
#include <QtCore/QCryptographicHash>
#endif

// Immutable copy of one displayed packet, before opening any modal file dialog.
struct DepthSnapshot {
    QByteArray metresFloat32LE;
    QImage depthImage, cameraImage;
    QJsonObject metadata;
    QDateTime capturedUtc;
#ifndef DCTS_CUSTOMER_BUILD
    // Implicitly shared Qt containers retain precisely the frame used for inference.
    RvTofFrame depthorInput;

    static QString digest(const QByteArray &data) {
        return QString::fromLatin1(QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex());
    }
    static QString rgbDigest(const QImage &camera) {
        const auto rgb=camera.convertToFormat(QImage::Format_RGB888);
        if (rgb.size()!=QSize(Fusion640::Width,Fusion640::Height) || rgb.bytesPerLine()!=3*Fusion640::Width)
            return {};
        return digest(QByteArray::fromRawData(reinterpret_cast<const char *>(rgb.constBits()),rgb.sizeInBytes()));
    }
#endif

    bool save(const QString &parent, bool withCamera, QString *result) const {
        auto fail=[&](const QString &message){if(result)*result=message;return false;};
        if(depthImage.isNull() || metresFloat32LE.size()!=depthImage.width()*depthImage.height()*4)
            return fail(QStringLiteral("No current depth frame"));
        if(withCamera && cameraImage.isNull())return fail(QStringLiteral("No camera image paired with this depth frame"));
        QTemporaryDir staging(QDir(parent).filePath(".depth-save-XXXXXX"));
        if(!staging.isValid())return fail(QStringLiteral("Cannot create capture directory"));
        const QString stamp=capturedUtc.toString("yyyyMMdd_HHmmss_zzz'Z'");
        auto write=[&](const QString &name,const QByteArray &data){QSaveFile f(staging.filePath(name));return f.open(QIODevice::WriteOnly)&&f.write(data)==data.size()&&f.commit();};
        auto png=[&](const QString &name,const QImage &image){QSaveFile f(staging.filePath(name));return f.open(QIODevice::WriteOnly)&&image.save(&f,"PNG")&&f.commit();};
        QJsonObject info=metadata;
        info["saved_utc"]=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
        info["snapshot_utc"]=capturedUtc.toString(Qt::ISODateWithMs);
        info["depth_file"]="depth_"+stamp+".f32";
        info["depth_encoding"]="row-major float32 little-endian, metres";
        info["width"]=depthImage.width();info["height"]=depthImage.height();
        info["camera_saved"]=withCamera;
        if(withCamera){info["camera_file"]="camera_"+stamp+".png";info["camera_width"]=cameraImage.width();info["camera_height"]=cameraImage.height();}
#ifndef DCTS_CUSTOMER_BUILD
        if (withCamera && metadata["depth_source"]=="depthor") {
            static_assert(sizeof(RvTofFrame::SensorPoint)==12);
            const auto *profile=Fusion640::find(metadata["assist_host_model"].toString());
            if (!profile || !profile->depthor() || !Fusion640::paired(metadata,depthorInput))
                return fail(QStringLiteral("Missing paired DEPTHOR samples"));
            const auto points=Fusion640::project(depthorInput);
            const auto xyz=QByteArray::fromRawData(reinterpret_cast<const char *>(depthorInput.sensorXyz.constData()),
                                                  depthorInput.sensorXyz.size()*sizeof(RvTofFrame::SensorPoint));
            const auto uvz=QByteArray::fromRawData(reinterpret_cast<const char *>(points.constData()),
                                                  points.size()*sizeof(Fusion640::Anchor));
            const auto rgb=rgbDigest(cameraImage);
            if (rgb.isEmpty() || points.size()!=metadata["fusion_points"].toInt(-1)
                || !write("native.bin",depthorInput.samples) || !write("xyz.f32",xyz) || !write("uvzi.bin",uvz))
                return fail(QStringLiteral("Failed to save DEPTHOR replay inputs"));
            info["depthor_replay"]=QJsonObject{{"schema",1},{"rgb","rectified_RGB888_before_model_rotation"},
                {"native.bin",digest(depthorInput.samples)},{"xyz.f32",digest(xyz)},{"uvzi.bin",digest(uvz)},
                {"camera_rgb_sha256",rgb},{"depth_sha256",digest(metresFloat32LE)}};
        }
#endif
        if(!write("depth_"+stamp+".f32",metresFloat32LE)||!png("depth_"+stamp+".png",depthImage)
           ||(withCamera&&!png("camera_"+stamp+".png",cameraImage))
           ||!write("metadata_"+stamp+".json",QJsonDocument(info).toJson()))return fail(QStringLiteral("Failed to write capture files"));
        // Publish the complete set together. Repeated clicks never overwrite a capture.
        QString destination=QDir(parent).filePath("capture_"+stamp);
        for(int i=1;QFileInfo::exists(destination);++i)destination=QDir(parent).filePath("capture_"+stamp+QString("_%1").arg(i));
        if(!QDir().rename(staging.path(),destination))return fail(QStringLiteral("Cannot publish capture directory"));
        staging.setAutoRemove(false);if(result)*result=destination;return true;
    }
};
