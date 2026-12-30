#pragma once
#ifndef DCTS_CUSTOMER_BUILD
#include "RvTofFrame.h"
#include <QtGui/QImage>
#include <memory>

// Normal edition only. The calibrated RGB, native ToF and Z output all
// belong to one completed inference. No second camera subscription.
class DepthorClip {
public:
    static constexpr int DurationMs=10000;
    DepthorClip();
    ~DepthorClip();
    bool start(const QString &parent,const QJsonObject &first,QString *error);
    void append(const QByteArray &depth,const QJsonObject &metadata,const QImage &input,const RvTofFrame &native);
    void event(QJsonObject e);
    void stop(const QString &reason=QStringLiteral("manual"));
    QJsonObject status() const;
private:
    struct State;
    std::unique_ptr<State> state;
};
#endif
