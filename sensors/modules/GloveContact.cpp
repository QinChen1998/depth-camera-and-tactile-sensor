#include "TactileGloveModule.h"
#include "../TactileGloveRecording.h"
#include <QCoreApplication>
#include <algorithm>
#include <cmath>

namespace Workbench {
namespace {
using namespace tactileGlove;

class GloveContactReader final : public ContactTimeline {
public:
    bool open(const QString &path, QString &error) override;
    void close() override { m_reader.reset(); }
    bool isOpen() const override { return bool(m_reader); }
    std::optional<Contact> at(qint64 cameraUs, qint64 offsetUs) override;
private:
    std::unique_ptr<GloveRecordingReader> m_reader;
};

bool GloveContactReader::open(const QString &path,QString &error) {
    auto reader=std::make_unique<GloveRecordingReader>();
    if (!reader->open(path,error)) return false;
    if (!reader->context() || !reader->context()->zero[1] || !reader->context()->zero[4]) {
        error=QCoreApplication::translate("Motion::ContactReader","Use a glove recording with thumb and index zero references.");
        return false;
    }
    m_reader=std::move(reader);
    return true;
}
std::optional<Contact> GloveContactReader::at(qint64 cameraUs,qint64 offsetUs) {
    if (!m_reader || cameraUs<0 || std::abs(double(offsetUs))>86400000000.) return {};
    const auto elapsed=cameraUs-offsetUs;
    if (elapsed<0 || quint64(elapsed)>m_reader->durationUs()) return {};
    QByteArray bytes;
    WireFrame frame;
    auto read=[&](int i) {
        return m_reader->read(i,bytes,frame) && frame.publishedUs>=m_reader->firstUs()
            && frame.publishedUs-m_reader->firstUs()<=m_reader->durationUs();
    };
    auto timestamp=[&]{return qint64(frame.publishedUs-m_reader->firstUs());};
    // Find the latest published frame that does not post-date the query.
    auto locate=[&](qint64 us)->int {
        int lo=0,hi=m_reader->frames();
        while (lo<hi) {
            const int mid=lo+(hi-lo)/2;
            if (!read(mid)) return -1;
            if (timestamp()<=us) lo=mid+1;
            else hi=mid;
        }
        return lo && read(lo-1)?lo-1:-1;
    };
    const int index=locate(elapsed);
    if (index<0 || timestamp()>elapsed || elapsed-timestamp()>50000) return {};
    const auto current=frame;
    const auto &context=*m_reader->context();
    Contact out;
    out.index=index; out.differenceUs=elapsed-timestamp(); out.right=context.rightHand;
    if (elapsed>=PositionTimeoutUs && locate(elapsed-PositionTimeoutUs)<0) return {};
    for (int i=0;i<FingerRegions;++i) {
        const auto &data=current.positions[i];
        if (data.status!=CXG_VALID || data.count!=WireSlots || !context.zero[i] || !context.mapping.mapped(i)) continue;
        if (elapsed>=PositionTimeoutUs && data.seq==frame.positions[i].seq) continue;
        const auto &region=context.mapping.regions[i];
        const auto measured=region.map(data.raw), zero=region.map(*context.zero[i]);
        double peak=0;
        bool saturated=false;
        for (int k=0;k<region.slotsByPoint.size();++k) {
            const auto &raw=data.raw[region.slotsByPoint[k]];
            if (raw.z>=65535) { saturated=true; break; }
            peak=std::max(peak,std::abs(measured[k].z-zero[k].z));
        }
        if (saturated) continue;
        ++out.patches;
        if (i==1) out.thumb=peak;
        if (i==4) out.finger=peak;
    }
    if (!out.patches) return {};
    return out;
}
} // namespace

std::unique_ptr<ContactTimeline> TactileGloveModule::createContactReader()
{
    return std::make_unique<GloveContactReader>();
}
} // namespace Workbench
