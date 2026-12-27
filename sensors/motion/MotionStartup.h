#pragma once
#include <DepthSdk.h>

namespace Motion {
// A saved device opens stopped. USB preparation owns the initial dual stream
// until enrollment completes. Both paths configure all streams while idle.
class Startup {
public:
    struct Api {
        decltype(&CxwlDepth_Stop) stop=&CxwlDepth_Stop;
        decltype(&CxwlDepth_Start) start=&CxwlDepth_Start;
        decltype(&CxwlDepth_GetMotionCapabilities) caps=&CxwlDepth_GetMotionCapabilities;
        decltype(&CxwlDepth_ConfigureStreams) configure=&CxwlDepth_ConfigureStreams;
        decltype(&CxwlDepth_SubscribeImu) subscribe=&CxwlDepth_SubscribeImu;
    };
    enum class Phase { Idle, WaitUsb, WaitStopped, Active, Unsupported, Failed };
    Phase phase() const { return m_phase; }
    bool pending() const { return m_phase==Phase::WaitUsb || m_phase==Phase::WaitStopped; }
    const CxwlDepthMotionCapabilities &capabilities() const { return m_caps; }
    bool supports(uint32_t mode) const {
        return mode>=1 && mode<=6 && m_caps.protocol_version==1 && m_caps.axes==6
            && m_caps.tick_bits==24 && m_caps.batch_capacity==24 && (m_caps.imu_modes & (1u<<(mode-1)));
    }
    int syncRgbHz() const { return m_syncRgbHz; }
    bool syncUnavailable() const { return m_syncUnavailable; }
    void cancel() { m_phase=Phase::Idle; m_caps={}; m_syncRgbHz=0; m_syncUnavailable=false; }
    void begin(bool selected, int syncRgbHz=0) {
        cancel();
        if (syncRgbHz==15 || syncRgbHz==30) m_syncRgbHz=syncRgbHz;
        m_phase=selected?Phase::WaitStopped:Phase::WaitUsb;
    }
    CxwlDepthResult advance(CxwlDepthSession *handle, const CxwlDepthSessionStatus &status,
                            uint32_t mode, CxwlDepthImuCallback cb, void *user, const Api &api) {
        if (!pending() || status.busy) return CXWL_DEPTH_OK;
        const bool usb=m_phase==Phase::WaitUsb;
        if (status.state!=(usb?CXWL_DEPTH_STATE_STREAMING:CXWL_DEPTH_STATE_STOPPED)) return CXWL_DEPTH_OK;
        m_caps={}; m_caps.size=sizeof(m_caps);
        auto rc=api.caps(handle,&m_caps);
        if (rc!=CXWL_DEPTH_OK) {
            m_caps={};
            m_phase=Phase::Failed;
            return rc;
        }
        const bool imu=supports(mode);
        if (!imu) m_syncRgbHz=0;
        if (usb) {
            if (!imu) {
                m_phase=Phase::Unsupported;
                return CXWL_DEPTH_OK;
            }
            rc=api.stop(handle);
            m_phase=rc==CXWL_DEPTH_OK?Phase::WaitStopped:Phase::Failed;
            return rc;
        }
        CxwlDepthStreamOptions opts{};
        opts.size=sizeof(opts); opts.mode=mode;
        opts.motion_profile=imu?CXWL_MOTION_IMU:CXWL_MOTION_OFF;
        opts.queue_batches=imu?256:0;
        if (m_syncRgbHz) {
            // Keep the independent FIFO in full. Rate filtering breaks the
            // contiguous sample sequences required by attitude integration.
            CxwlDepthSyncOptions sync{opts,0};
            sync.streams.size=sizeof(sync);
            sync.streams.motion_profile=m_syncRgbHz==30?CXWL_MOTION_SYNC_RGB30:CXWL_MOTION_SYNC;
            rc=api.configure(handle,&sync.streams);
            if (rc==CXWL_DEPTH_UNAVAILABLE) {
                // An older service may have an IMU but no SYN1. Explicitly
                // retry the original independent streams, never another Hz.
                m_syncRgbHz=0;
                m_syncUnavailable=true;
                rc=api.configure(handle,&opts);
            }
        } else rc=api.configure(handle,&opts);
        if (rc==CXWL_DEPTH_OK && imu) rc=api.subscribe(handle,cb,user);
        if (rc==CXWL_DEPTH_OK) rc=api.start(handle);
        m_phase=rc==CXWL_DEPTH_OK?(imu?Phase::Active:Phase::Unsupported):Phase::Failed;
        return rc;
    }
private:
    Phase m_phase=Phase::Idle;
    int m_syncRgbHz=0;
    bool m_syncUnavailable=false;
    CxwlDepthMotionCapabilities m_caps{};
};
} // namespace Motion
