#pragma once

#include <QString>
#include <memory>
#include <optional>

namespace Workbench {
struct Contact {
    int index = 0;
    qint64 differenceUs = 0;
    bool right = false;
    int patches = 0;
    std::optional<double> thumb, finger;
    bool pinch(double threshold) const {
        return threshold > 0 && thumb && finger && *thumb >= threshold && *finger >= threshold;
    }
};

// Read-only recording link. The first sample corresponds to offsetUs on
// the caller's timeline. No live device, shared clock or capture ownership.
class ContactTimeline {
public:
    virtual ~ContactTimeline() = default;
    virtual bool open(const QString &path, QString &error) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
    virtual std::optional<Contact> at(qint64 cameraUs, qint64 offsetUs) = 0;
};

using ContactFactory = std::unique_ptr<ContactTimeline> (*)();
} // namespace Workbench
