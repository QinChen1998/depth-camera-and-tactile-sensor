#pragma once
#ifndef DCTS_CUSTOMER_BUILD
#include "../TactileGloveRecording.h"
#include <memory>
#include <optional>

namespace Motion {
struct Contact {
    int index=0;
    qint64 differenceUs=0;
    bool right=false;
    int patches=0;
    std::optional<double> thumb, finger;
    bool pinch(double threshold) const {
        return threshold>0 && thumb && finger && *thumb>=threshold && *finger>=threshold;
    }
};

// Explicit relative-time pairing only. No claim of common device clocks.
// The first glove frame corresponds to offsetUs on the camera timeline.
class ContactReader {
public:
    bool open(const QString &path,QString &error);
    void close() { m_reader.reset(); }
    bool isOpen() const { return bool(m_reader); }
    std::optional<Contact> at(qint64 cameraUs,qint64 offsetUs);
private:
    std::unique_ptr<tactileGlove::GloveRecordingReader> m_reader;
};
} // namespace Motion
#endif
