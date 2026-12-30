#pragma once
#include <QtCore/QJsonValue>

// The SDK supplies warning bits separately from the frame's validity status.
// Preserve these bits in the measurement, inference result and recording.
namespace HostTofWarnings {
inline bool accepted(const QJsonValue &value) {
#ifdef DCTS_CUSTOMER_BUILD
    return value==0;
#else
    constexpr qint64 allowed=0x08 | 0x10 | 0x20;
    const auto bits=value.toInteger(-1);
    return bits>=0 && (bits & ~allowed)==0;
#endif
}
}
