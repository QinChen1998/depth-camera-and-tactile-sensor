#pragma once

#include "TactileSerialSource.h"
#include <CxwlTactile.h>

namespace tactile {
// No transport or wire protocol implementation lives in the workbench.
// The callback is populated only by offline fixtures.
CxtResult CXT_CALL fixtureExchange(void *user, const uint8_t *tx, uint32_t txBytes,
    uint8_t *rx, uint32_t capacity, uint32_t *rxBytes, uint32_t timeout) noexcept;
CxtOptions sdkOptions(const SerialSettings &settings, bool autoZero);
QString sdkError(CxtResult status);
Frame sdkFrame(const CxtFrame &frame, const QUuid &session, quint64 generation, bool baseline = false);
DeviceConfigResult sdkConfigure(CxtSession *session, const CxtInfo &info, int target, SaveCandidate save, int baud);
bool validConfigRequest(int current, int currentBaud, int target, SaveCandidate save, int baud);
} // namespace tactile
