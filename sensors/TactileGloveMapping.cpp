#include "TactileGloveMapping.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <cmath>

namespace tactileGlove {
ArrayReadings InstallationMap::RegionMap::map(const ArrayReadings &wire) const
{
    ArrayReadings physical{};
    for (int i = 0; i < slotsByPoint.size(); ++i) {
        const auto &v = wire[slotsByPoint[i]];
        const auto component = [&](int a) { return axes[a][0] * v.x + axes[a][1] * v.y + axes[a][2] * v.z; };
        physical[i] = {component(0), component(1), component(2)};
    }
    return physical;
}

ArrayReadings InstallationMap::RegionMap::mapSample(const std::deque<GloveSample> &history, size_t index, int jumpLimit) const
{
    const auto &sample = history[index];
    auto current = map(sample.readings);
    if (!jumpLimit || index == 0 || sample.startsSegment)
        return current;

    const auto &previous = history[index - 1];
    const auto before = map(previous.readings);
    const auto older = index > 1 && !previous.startsSegment ? map(history[index - 2].readings) : before;
    // For a large jump, use the median of three consecutive readings to suppress a single spike.
    const auto filter = [jumpLimit](double now, double last, double earlier) {
        if (std::abs(now - last) <= jumpLimit)
            return now;
        return std::clamp(now, std::min(last, earlier), std::max(last, earlier));
    };
    for (int i = 0; i < slotsByPoint.size(); ++i) {
        auto &v = current[i];
        v = {filter(v.x, before[i].x, older[i].x), filter(v.y, before[i].y, older[i].y),
             filter(v.z, before[i].z, older[i].z)};
    }
    return current;
}

InstallationMap InstallationMap::sequentialDefault(bool rightHand)
{
    InstallationMap result;
    QFile file(rightHand ? QStringLiteral(":/tactile-glove-data/mapping/right.json")
                         : QStringLiteral(":/tactile-glove-data/mapping/left.json"));
    if (!file.open(QIODevice::ReadOnly) || !result.load(file.readAll(), rightHand) ||
        std::any_of(result.regions.begin(), result.regions.begin() + FingerRegions,
                    [](const auto &r) { return r.slotsByPoint.isEmpty(); }))
        return {};
    // Only extend the SDK's embedded 13-patch profile. A user-supplied
    // mapping must never enable a region that was deliberately omitted.
    for (const int region : {ThumbPalm, LittlePalm}) {
        auto &entry = result.regions[region];
        for (int slot = 0; slot < PalmPoints; ++slot) entry.slotsByPoint.append(slot);
        for (int axis = 0; axis < 3; ++axis) entry.axes[axis][axis] = 1.;
    }
    return result;
}

bool InstallationMap::load(const QByteArray &json, bool rightHand)
{
    return load(QJsonDocument::fromJson(json).object(), rightHand);
}

bool InstallationMap::load(const QJsonObject &root, bool rightHand)
{
    if (root["schema"].toInt(-1) != 1 || root["geometry"].toString() != "touchglove-patches-v1" ||
        root["hand"].toString() != (rightHand ? "right" : "left") ||
        (root.contains("units") && root["units"].toString() != "counts"))
        return false;
    const auto entries = root["regions"].toArray();
    if (entries.isEmpty() || entries.size() > RegionsPerHand)
        return false;
    InstallationMap result;
    result.version = root["version"].toString(QStringLiteral("custom"));
    if (result.version.isEmpty())
        return false;
    for (const auto &value : entries) {
        const auto record = value.toObject();
        const int pos = record["position_id"].toInt(-1);
        if (pos < 0 || pos >= RegionsPerHand)
            return false;
        const int region = SdkToRegion[pos];
        if (record.contains("row_widths")) {
            const auto widths = record["row_widths"].toArray();
            const auto &rows = patchLayout(region).rows;
            if (widths.size() != rows.size()) return false;
            for (int i = 0; i < rows.size(); ++i)
                if (widths[i].toInt(-1) != rows[i]) return false;
        }
        auto &entry = result.regions[region];
        const auto ids = record["p_to_slot"].toArray();
        if (!entry.slotsByPoint.isEmpty() || ids.size() != patchLayout(region).nativeCount)
            return false;
        for (const auto &id : ids) {
            const int n = id.toInt(0) - 1; // Files use S1..S26; position_id is the SDK's zero-based ID.
            if (n < 0 || n >= WireSlots || entry.slotsByPoint.contains(n))
                return false;
            entry.slotsByPoint.append(n);
        }
        const auto axes = record["axes"].toArray();
        if (axes.size() != 3)
            return false;
        for (int i = 0; i < 3; ++i) {
            const auto row = axes[i].toArray();
            if (row.size() != 3)
                return false;
            for (int j = 0; j < 3; ++j) {
                if (!row[j].isDouble())
                    return false;
                entry.axes[i][j] = row[j].toDouble();
            }
            for (int k = 0; k <= i; ++k) {
                double dot = 0;
                for (int j = 0; j < 3; ++j)
                    dot += entry.axes[i][j] * entry.axes[k][j];
                if (!std::isfinite(dot) || std::abs(dot - (k == i ? 1. : 0.)) > .001)
                    return false;
            }
        }
    }
    *this = std::move(result);
    return true;
}

QJsonObject InstallationMap::profile(bool rightHand) const
{
    QJsonArray entries;
    for (int pos = 0; pos < RegionsPerHand; ++pos) {
        const auto &entry = regions[SdkToRegion[pos]];
        if (entry.slotsByPoint.isEmpty())
            continue;
        QJsonArray slotIds, axes;
        for (const int slot : entry.slotsByPoint)
            slotIds.append(slot + 1);
        for (const auto &row : entry.axes)
            axes.append(QJsonArray{row[0], row[1], row[2]});
        entries.append(QJsonObject{{"position_id", pos}, {"p_to_slot", slotIds}, {"axes", axes}});
    }
    return {{"schema", 1}, {"geometry", "touchglove-patches-v1"}, {"version", version},
            {"hand", rightHand ? "right" : "left"}, {"units", "counts"}, {"regions", entries}};
}
} // namespace tactileGlove
