#pragma once
#include "Fusion640.h"
#include "RvTofFrame.h"
#include <QtGui/QImage>

namespace Fusion640 {
#ifndef DCTS_CUSTOMER_BUILD
UnitView loadUnitView(const QString &root,const QString &serial,const QString &instance);
QImage rectify(const QImage &sdkRgb,QPoint window={});
QImage rectifyPrior(const QImage &sdkRgb,QPoint window);
QVector<Anchor> project(const RvTofFrame &frame);
bool paired(const QJsonObject &metadata, const RvTofFrame &frame);
#else
inline UnitView loadUnitView(const QString &,const QString &,const QString &) {return {};}
inline QImage rectify(const QImage &,QPoint={}) { return {}; }
inline QVector<Anchor> project(const RvTofFrame &) { return {}; }
inline bool paired(const QJsonObject &, const RvTofFrame &) { return false; }
#endif
}
