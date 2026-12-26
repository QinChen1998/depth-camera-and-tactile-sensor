#pragma once
#include <DepthSdk.h>

// State machine for the manager-owned ConnectWithOptions handle. The SDK
// starts USB enrollment asynchronously. Never stop that operation midway.
namespace Motion {
class Startup {
public:
    struct Api {
        decltype(&CxwlDepth_Stop) stop=&CxwlDepth_Stop;
        decltype(&CxwlDepth_Start) start=&CxwlDepth_Start;
        decltype(&CxwlDepth_GetMotionCapabilities) caps=&CxwlDepth_GetMotionCapabilities;
        decltype(&CxwlDepth_SetMotionOptions) options=&CxwlDepth_SetMotionOptions;
        decltype(&CxwlDepth_SubscribeImu) subscribe=&CxwlDepth_SubscribeImu;
    };
    enum class Phase { Idle, WaitUsb, WaitStopped, Active, Unsupported, Unavailable, Failed };
    Phase phase() const { return m_phase; }
    bool pending() const { return m_phase==Phase::WaitUsb || m_phase==Phase::WaitStopped; }
    bool supports(uint32_t mode) const { return mode>=1 && mode<=6 && (m_modes & (1u<<(mode-1))); }
    void cancel() { m_phase=Phase::Idle; m_modes=0; }
    CxwlDepthResult begin(CxwlDepthSession *handle, bool saved, const Api &api) {
        cancel();
        if (!saved) {
            m_phase=Phase::WaitUsb;
            return CXWL_DEPTH_OK;
        }
        // Cancel the queued Start before it executes for an already saved camera.
        const auto rc=api.stop(handle);
        m_phase=rc==CXWL_DEPTH_OK?Phase::WaitStopped:Phase::Failed;
        return rc;
    }
    CxwlDepthResult advance(CxwlDepthSession *handle, const CxwlDepthSessionStatus &status,
                            uint32_t mode, CxwlDepthImuCallback cb, void *user, const Api &api) {
        if (!pending() || status.busy) return CXWL_DEPTH_OK;
        const bool usb=m_phase==Phase::WaitUsb;
        if (status.state!=(usb?CXWL_DEPTH_STATE_STREAMING:CXWL_DEPTH_STATE_STOPPED)) return CXWL_DEPTH_OK;
        CxwlDepthMotionCapabilities caps{};
        caps.size=sizeof(caps);
        const auto result=api.caps(handle,&caps);
        m_modes=result==CXWL_DEPTH_OK && caps.protocol_version==1 && caps.axes==6
            && caps.batch_capacity==24?caps.imu_modes:0;
        if (!supports(mode)) {
            m_phase=result==CXWL_DEPTH_OK?Phase::Unsupported:Phase::Unavailable;
            // Old USB service is already running and must not be restarted.
            return usb?CXWL_DEPTH_OK:api.start(handle);
        }
        if (usb) {
            const auto stopped=api.stop(handle);
            m_phase=stopped==CXWL_DEPTH_OK?Phase::WaitStopped:Phase::Failed;
            return stopped;
        }
        CxwlDepthMotionOptions opts{};
        opts.size=sizeof(opts); opts.profile=CXWL_MOTION_IMU;
        opts.queue_batches=128;
        auto rc=api.options(handle,&opts);
        if (rc==CXWL_DEPTH_OK) rc=api.subscribe(handle,cb,user);
        if (rc==CXWL_DEPTH_OK) rc=api.start(handle);
        m_phase=rc==CXWL_DEPTH_OK?Phase::Active:Phase::Failed;
        return rc;
    }
private:
    Phase m_phase=Phase::Idle;
    uint32_t m_modes=0;
};
} // namespace Motion
