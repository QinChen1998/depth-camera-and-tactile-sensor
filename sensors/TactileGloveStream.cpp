#include "TactileGloveStream.h"
#include "TactileGloveModel.h"
#include "TactileGloveSdk.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace tactileGlove {
namespace {
WireFrame mapFrame(const CxgFrame &snapshot)
{
    WireFrame frame;
    frame.seq = snapshot.frame_seq;
    frame.publishedUs = snapshot.published_us;
    for (int pos = 0; pos < GloveRegions; ++pos) {
        const auto &r = snapshot.regions[pos];
        auto &dst = frame.positions[SdkToRegion[pos]];
        dst.status = r.status;
        dst.seq = r.sample_seq;
        dst.count = r.point_count;
        if (dst.count != WireSlots) continue;
        for (int j = 0; j < WireSlots; ++j) {
            const auto &p = r.points[j];
            dst.raw[j] = {double(p.x), double(p.y), double(p.z)};
        }
    }
    return frame;
}
} // namespace

bool decodeGloveFrame(const QByteArray &packet, WireFrame &out)
{
    CxgFrame snapshot{};
    if (!decodeSdkFrame(packet, snapshot)) return false;
    out = mapFrame(snapshot);
    return true;
}

bool GloveStream::available(qint64 now) const
{
    return arrivalUs >= 0 && now - arrivalUs <= StreamTimeoutUs;
}

quint64 GloveStream::ageUs(int region, qint64 now) const
{
    const auto &last = regions[region].last;
    if (!last.count)
        return std::numeric_limits<quint64>::max();
    const auto elapsed = quint64(std::max<qint64>(0, now - arrivalUs));
    return std::min(publishedUs - regions[region].lastUpdateUs,
                    std::numeric_limits<quint64>::max() - elapsed) + elapsed;
}

bool GloveStream::fresh(int region, qint64 now) const
{
    return available(now) && regions[region].currentValid && regions[region].last.status == CXG_VALID && ageUs(region, now) <= quint64(PositionTimeoutUs);
}

void GloveStream::expire(qint64 now)
{
    for (int i = 0; i < GloveRegions; ++i) {
        if (!fresh(i, now)) {
            regions[i].currentValid=false;
            if (!m_handTared && !regions[i].recordedZero) regions[i].zero.reset();
            regions[i].breakNext = true;
        }
    }
}

bool GloveStream::accept(const QByteArray &packet, qint64 now)
{
    CxgFrame frame{};
    if (!decodeSdkFrame(packet, frame)) {
        ++malformed;
        return false;
    }
    return accept(frame, now);
}

bool GloveStream::accept(const CxgFrame &snapshot, qint64 now)
{
    if (snapshot.size != sizeof(CxgFrame)) {
        ++malformed;
        return false;
    }
    const auto frame = mapFrame(snapshot);
    if (arrivalUs >= 0) {
        const quint32 step = frame.seq - frameSeq; // Unsigned arithmetic includes natural wrap.
        const bool changedWiring = (palms[0].status == CXG_RESERVED) !=
                                   (snapshot.regions[CXG_PALM_THUMB].status == CXG_RESERVED);
        const bool restart = (changedWiring && (frame.publishedUs > publishedUs || !available(now))) ||
                             (frame.publishedUs > publishedUs && frame.seq <= frameSeq &&
                              (step >= 0x80000000u || (!step && !frame.seq)) && (frame.seq < 1024 || !available(now)));
        if (changedWiring && !restart) { ++unordered; return false; }
        if (restart) {
            regions = {};
            palms = {};
            palmUpdateUs = {};
            m_handTared = false;
            health.reset();
            m_samples.reset();
            ++restarts;
        } else {
            if (step == 0 && frame.publishedUs == publishedUs) {
                ++duplicates;
                return false;
            }
            // Advancing sequences can share a tick on a coarse host clock.
            if (step == 0 || step >= 0x80000000u || frame.publishedUs < publishedUs) {
                ++unordered;
                return false;
            }
            gaps += step - 1;
        }
        expire(now);
    }
    health.observe(snapshot);
    for (size_t i = 0; i < palms.size(); ++i) {
        const auto &next = snapshot.regions[i ? CXG_PALM_LITTLE : CXG_PALM_THUMB];
        if (!packets || next.sample_seq != palms[i].sample_seq || palms[i].status != CXG_VALID)
            palmUpdateUs[i] = frame.publishedUs;
        palms[i] = next;
    }
    ++packets;
    frameSeq = frame.seq;
    publishedUs = frame.publishedUs;
    arrivalUs = now;
    for (int pos = 0; pos < GloveRegions; ++pos) {
        const int i = SdkToRegion[pos];
        auto &state = regions[i];
        const auto &v = frame.positions[i];
        const auto &last = state.last;
        const quint32 step = v.seq - last.seq;
        // The SDK tracks valid observations. Discard the proposed cursor on a
        // reordered or inconsistent UDP packet (outside SampleTracker's scope).
        using cxwl::glove::SampleUpdate;
        auto proposed = m_samples;
        const auto update = proposed.observe(snapshot.regions[pos]);
        const bool valid = update != SampleUpdate::unavailable;
        const bool changedWithoutAdvance = valid && last.count && !step &&
            !std::equal(v.raw.begin(), v.raw.end(), last.raw.begin(), [](const auto &a, const auto &b) {
                return a.x == b.x && a.y == b.y && a.z == b.z;
            });
        state.orderingError = valid && last.count && (step >= 0x80000000u || changedWithoutAdvance);
        if (!state.orderingError) m_samples = proposed;
        if (!valid || state.orderingError) {
            if (state.orderingError) ++state.rejected;
            state.last.status = v.status;
            state.currentValid = false;
            state.breakNext = true;
            if (!m_handTared && !state.recordedZero) state.zero.reset();
        } else if (update == SampleUpdate::held) {
            ++state.reused;
            state.last.status = v.status;
        } else {
            const auto interval = publishedUs - state.lastUpdateUs;
            if (update == SampleUpdate::first) {
                state.firstUs = publishedUs;
            } else {
                state.advances += step;
                state.skipped += step - 1;
                if (update == SampleUpdate::next && interval && state.currentValid) {
                    state.intervalsUs.push_back(interval);
                    if (state.intervalsUs.size() > 1024) state.intervalsUs.pop_front();
                }
            }
            const bool shortInterval = !state.breakNext && interval <= 50000;
            state.history.push_back({publishedUs, v.raw, !shortInterval || step > 1,
                                     !state.currentValid, shortInterval && step > 1 && step <= 3});
            ++state.observations;
            state.currentValid = true;
            state.breakNext = false;
            state.lastUpdateUs = publishedUs;
            state.last = v;
        }
        while (!state.history.empty() &&
               (publishedUs - state.history.front().timeUs > 10000000 || state.history.size() > 4096))
            state.history.pop_front();
    }
    expire(now);
    return true;
}

quint64 PositionState::intervalPercentile(double q) const
{
    if (intervalsUs.empty())
        return 0;
    QVector<quint64> sorted(intervalsUs.begin(), intervalsUs.end());
    const auto n = std::clamp(int(std::ceil(q * sorted.size()))-1,0,int(sorted.size())-1);
    std::nth_element(sorted.begin(), sorted.begin() + n, sorted.end());
    return sorted[n];
}

void GloveStream::restoreZero(const std::array<std::optional<ArrayReadings>, GloveRegions> &zero, bool wholeHand)
{
    for (int i = 0; i < GloveRegions; ++i) {
        regions[i].zero = zero[i];
        regions[i].recordedZero = bool(zero[i]);
    }
    m_handTared = wholeHand;
}

bool GloveStream::canTare(int i,qint64 now) const
{
    const auto &p=regions[i];
    return fresh(i,now) && (!p.zero || p.recordedZero || p.zeroSeq!=p.last.seq);
}

bool GloveStream::tare(int i, qint64 now)
{
    if (!canTare(i, now))
        return false;
    regions[i].setZero();
    return true;
}

void PositionState::setZero()
{
    recordedZero = false;
    zero = last.raw;
    zeroSeq = last.seq;
    history.clear();
    breakNext = true;
}

bool GloveStream::canTareHand(qint64 now) const
{
    return spanUs(now).has_value() && (!m_handTared || std::any_of(regions.cbegin(), regions.cend(), [](const auto &p) {
        return !p.zero || p.recordedZero || p.zeroSeq != p.last.seq;
    }));
}

bool GloveStream::tareHand(qint64 now)
{
    if (!canTareHand(now))
        return false;
    for (auto &position : regions)
        position.setZero();
    m_handTared = true;
    return true;
}

std::optional<std::array<size_t, 2>> GloveStream::pairedSamples(int first, int second, qint64 now,
                                                               quint64 windowUs) const
{
    if (!fresh(first, now) || !fresh(second, now))
        return std::nullopt;
    const auto &a = regions[first], &b = regions[second];
    const std::deque<GloveSample> *histories[]{&a.history, &b.history};
    std::array<size_t, 2> indices{a.history.size(), b.history.size()};
    quint64 times[]{a.lastUpdateUs, b.lastUpdateUs};
    const auto elapsed = std::max<qint64>(0, now - arrivalUs);
    if (elapsed > PositionTimeoutUs)
        return std::nullopt;
    const quint64 ageBudget = PositionTimeoutUs - elapsed;
    while (!replyTimesCompatible(times[0], times[1], windowUs)) {
        // Walk back from the newer reply to find the freshest pair within the reply window.
        const int newer = times[0] > times[1] ? 0 : 1;
        auto &index = indices[newer];
        const auto &history = *histories[newer];
        if (index == 0 || (index < history.size() && history[index].startsValidRun))
            return std::nullopt;
        times[newer] = history[--index].timeUs;
        if (publishedUs - times[newer] > ageBudget)
            return std::nullopt;
    }
    return indices;
}

std::optional<quint64> GloveStream::spanUs(qint64 now) const
{
    quint64 oldest = publishedUs, newest = 0;
    for (int i = 0; i < GloveRegions; ++i) {
        if (!fresh(i, now))
            return {};
        oldest = std::min(oldest, regions[i].lastUpdateUs);
        newest = std::max(newest, regions[i].lastUpdateUs);
    }
    return newest - oldest;
}
} // namespace tactileGlove
