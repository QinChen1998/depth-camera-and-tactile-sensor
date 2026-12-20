#pragma once
#include "TactileGloveLayout.h"
#include "TactileGloveSdk.h"
#include <QByteArray>
#include <deque>
#include <optional>

namespace tactileGlove {
inline constexpr int GloveRegions = CXG_REGION_COUNT, PacketBytes = CXG_PACKET_BYTES;
static_assert(GloveRegions == 13 && WireSlots == CXG_SLOT_COUNT);
inline constexpr qint64 StreamTimeoutUs = 1000000, PositionTimeoutUs = 300000;
inline constexpr std::array<int, GloveRegions> SdkToRegion{1, 0, 4, 3, 2, 7, 6, 5, 10, 9, 8, 12, 11};

struct WirePosition {
    quint8 status = 1, count = 0;
    quint32 seq = 0;
    ArrayReadings raw{};
};
struct WireFrame {
    quint32 seq = 0;
    quint64 publishedUs = 0;
    std::array<WirePosition, GloveRegions> positions; // Indexed by anatomical model region.
};
bool decodeGloveFrame(const QByteArray &packet, WireFrame &frame);
struct GloveSample {
    quint64 timeUs;
    ArrayReadings readings;
    bool startsSegment;
    bool startsValidRun = false;
    bool bridgeFromPrevious = false;
};
struct PositionState {
    WirePosition last;
    std::optional<ArrayReadings> zero;
    std::deque<GloveSample> history;
    // ABI 2 has one frame clock. Held samples keep the time of their first valid observation.
    quint64 lastUpdateUs = 0, observations = 0;
    std::deque<quint64> intervalsUs;
    quint64 reused = 0, skipped = 0, rejected = 0, advances = 0, firstUs = 0;
    quint32 zeroSeq = 0;
    bool recordedZero = false;
    bool breakNext = true, currentValid = false, orderingError = false;
    quint64 intervalPercentile(double quantile) const;
    void setZero();
};
class GloveStream {
  public:
    bool accept(const QByteArray &packet, qint64 localUs);
    bool accept(const CxgFrame &frame, qint64 localUs);
    void restoreZero(const std::array<std::optional<ArrayReadings>, GloveRegions> &zero, bool wholeHand);
    void expire(qint64 localUs);
    bool available(qint64 localUs) const;
    quint64 ageUs(int region, qint64 localUs) const;
    bool fresh(int region, qint64 localUs) const;
    bool canTare(int region, qint64 localUs) const;
    bool tare(int region, qint64 localUs);
    bool canTareHand(qint64 localUs) const;
    bool tareHand(qint64 localUs);
    bool handTared() const { return m_handTared; }
    // An index equal to that region's history size refers to its current reply.
    std::optional<std::array<size_t, 2>> pairedSamples(int first, int second, qint64 localUs,
                                                       quint64 windowUs) const;
    std::optional<quint64> spanUs(qint64 localUs) const;
    GloveHealth health;
    std::array<PositionState, GloveRegions> regions;
    // Optional raw sensors do not take part in finger mapping, tare, or availability.
    std::array<CxgRegion, 2> palms{};
    std::array<quint64, 2> palmUpdateUs{};
    quint32 frameSeq = 0;
    quint64 publishedUs = 0, packets = 0, gaps = 0, duplicates = 0, unordered = 0, malformed = 0, restarts = 0;
    qint64 arrivalUs = -1;
  private:
    bool m_handTared = false;
};
} // namespace tactileGlove
