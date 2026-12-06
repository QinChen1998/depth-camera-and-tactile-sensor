#include "TactileGloveStream.h"
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace tactileGlove {
bool decodeGloveFrame(const QByteArray &packet, WireFrame &out)
{
    const auto *p = reinterpret_cast<const uchar *>(packet.constData());
    if (packet.size() != PacketBytes || memcmp(p, "TGLV", 4) || p[4] != 1 || p[5] != 16 ||
        qFromLittleEndian<quint16>(p + 6) != PacketBytes || qFromLittleEndian<quint16>(p + 20) != 24 ||
        qFromLittleEndian<quint16>(p + 22) != 172)
        return false;
    WireFrame frame;
    frame.seq = qFromLittleEndian<quint32>(p + 8);
    frame.publishedUs = qFromLittleEndian<quint64>(p + 12);
    for (int i = 0; i < 16; ++i) {
        const auto *r = p + 24 + 172 * i;
        if (r[0] != i || r[3])
            return false;
        if (i >= GloveRegions) {
            if (std::any_of(r + 1, r + 172, [](uchar byte) { return byte != 0; }))
                return false;
            continue;
        }
        auto &pos = frame.positions[SdkToRegion[i]];
        pos.status = r[1];
        pos.count = r[2];
        pos.seq = qFromLittleEndian<quint32>(r + 4);
        pos.receivedUs = qFromLittleEndian<quint64>(r + 8);
        if (pos.status < 1 || pos.status > 5 || (pos.count != 0 && pos.count != WireSlots) ||
            (pos.status == 2 && !pos.count) || bool(pos.count) != bool(pos.receivedUs) ||
            pos.receivedUs > frame.publishedUs)
            return false;
        for (int j = 0; j < pos.count; ++j) {
            const auto *xyz = r + 16 + 6 * j;
            pos.raw[j] = {double(qFromLittleEndian<qint16>(xyz)), double(qFromLittleEndian<qint16>(xyz + 2)),
                          double(qFromLittleEndian<quint16>(xyz + 4))};
        }
    }
    out = std::move(frame);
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
    return publishedUs - last.receivedUs + quint64(std::max<qint64>(0, now - arrivalUs));
}

bool GloveStream::fresh(int region, qint64 now) const
{
    return available(now) && regions[region].currentValid && regions[region].last.status == 2 && ageUs(region, now) <= quint64(PositionTimeoutUs);
}

void GloveStream::expire(qint64 now)
{
    for (int i = 0; i < GloveRegions; ++i) {
        if (!fresh(i, now)) {
            regions[i].currentValid=false;
            regions[i].zero.reset();
            regions[i].breakNext = true;
        }
    }
}

bool GloveStream::accept(const QByteArray &packet, qint64 now)
{
    WireFrame frame;
    if (!decodeGloveFrame(packet, frame)) {
        ++malformed;
        return false;
    }
    if (arrivalUs >= 0) {
        const quint32 step = frame.seq - frameSeq; // Unsigned arithmetic includes natural wrap.
        const bool restart = frame.publishedUs > publishedUs && frame.seq <= frameSeq &&
                             (step >= 0x80000000u || (!step && !frame.seq)) && (frame.seq < 1024 || !available(now));
        if (restart) {
            regions = {};
            ++restarts;
        } else {
            if (step == 0 && frame.publishedUs == publishedUs) {
                ++duplicates;
                return false;
            }
            if (step == 0 || step >= 0x80000000u || frame.publishedUs <= publishedUs) {
                ++unordered;
                return false;
            }
            gaps += step - 1;
        }
        expire(now);
    }
    ++packets;
    frameSeq = frame.seq;
    publishedUs = frame.publishedUs;
    arrivalUs = now;
    for (int i = 0; i < GloveRegions; ++i) {
        auto &state = regions[i];
        const auto &v = frame.positions[i];
        const auto &last = state.last;
        const quint32 step = v.seq - last.seq;
        if (last.count && (!v.count || (step && (step >= 0x80000000u || v.receivedUs <= last.receivedUs)) ||
                           (!step && (v.receivedUs != last.receivedUs || !std::equal(v.raw.begin(),v.raw.end(),last.raw.begin(),
                               [](const auto &a,const auto &b) {return a.x==b.x && a.y==b.y && a.z==b.z;}))))) {
            ++state.rejected;
            state.breakNext = true;
            state.zero.reset();
            state.currentValid=false;
            state.orderingError=true;
            continue;
        }
        state.orderingError=false;
        if (v.count && (!last.count || step)) {
            if (!last.count) {
                state.firstUs = v.receivedUs;
            } else {
                state.advances += step;
                state.skipped += step-1;
                if (step==1) {
                    state.intervalsUs.push_back(v.receivedUs-last.receivedUs);
                    if (state.intervalsUs.size()>1024) state.intervalsUs.pop_front();
                }
            }
        }
        if (v.status==2 && (!last.count || step)) {
            state.currentValid=true;
            state.history.push_back({v.receivedUs, v.raw, state.breakNext || step > 1});
            state.breakNext = false;
        } else if (v.status == 2)
            ++state.reused;
        if (v.status != 2) {
            state.currentValid=false;
            state.breakNext = true;
            state.zero.reset();
        }
        state.last = v;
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

bool GloveStream::canTare(int i,qint64 now) const
{
    const auto &p=regions[i];
    return fresh(i,now) && (!p.zero || p.zeroSeq!=p.last.seq);
}

bool GloveStream::tare(int i, qint64 now)
{
    if (!canTare(i, now))
        return false;
    auto &p = regions[i];
    p.zero = p.last.raw;
    p.zeroSeq=p.last.seq;
    p.history.clear();
    p.breakNext = true;
    return true;
}

std::optional<quint64> GloveStream::spanUs(qint64 now) const
{
    quint64 oldest = publishedUs, newest = 0;
    for (int i = 0; i < GloveRegions; ++i) {
        if (!fresh(i, now))
            return {};
        oldest = std::min(oldest, regions[i].last.receivedUs);
        newest = std::max(newest, regions[i].last.receivedUs);
    }
    return newest - oldest;
}
} // namespace tactileGlove
