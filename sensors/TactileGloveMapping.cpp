#include "TactileGloveMapping.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>
#include <limits>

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

bool InstallationMap::load(const QByteArray &json, bool rightHand)
{
    const auto root = QJsonDocument::fromJson(json).object();
    if (root["schema"].toInt(-1) != 1 || root["geometry"].toString() != "touchglove-patches-v1" ||
        root["hand"].toString() != (rightHand ? "right" : "left"))
        return false;
    const auto entries = root["regions"].toArray();
    if (entries.isEmpty() || entries.size() > GloveRegions)
        return false;
    InstallationMap result;
    for (const auto &value : entries) {
        const auto record = value.toObject();
        const int pos = record["position_id"].toInt(-1);
        if (pos < 0 || pos >= GloveRegions)
            return false;
        const int region = SdkToRegion[pos];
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
} // namespace tactileGlove
