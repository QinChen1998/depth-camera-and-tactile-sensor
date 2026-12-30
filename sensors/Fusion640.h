#pragma once
#include "HostTofWarnings.h"
#include <QtCore/QJsonObject>
#include <QtCore/QJsonArray>
#include <QtCore/QString>
#include <QtCore/QPoint>

// All sizes in this contract are width x height, except NCHW tensor shapes.
namespace Fusion640 {
inline constexpr int Width = 480, Height = 640, Pixels = Width * Height;
inline constexpr double Focal = 260. * 480. / 324. * 480. / 360.;
inline constexpr double Cx = (Width - 1) * .5, Cy = (Height - 1) * .5;
inline constexpr char Grid[] = "fusion640_sdk_xyz_portrait_v1";
inline constexpr char Calibration[] = "4ebfc478880c7ee1430d48ec191912850f543f2f2a3eac2c2b8c8aec6a1ac9dc";
inline constexpr char Map[] = "a943250624059120f85fe8520b7f2eacc62418850b8252af958f96f12115bab4";
// A second validated crop keeps both sensor modes on the same high-overlap
// viewport, without changing any raw RGB or registered SDK parameters.
inline constexpr QPoint OverlapWindow{-88,24};
inline constexpr char OverlapMap[] = "847e2bec82e2cdfa2b05a65eb976479e6600e4d9dd9f6b5b5897adbccd305b57";
inline constexpr char Manual[] = "assist_tof_projection_offset_px";
inline QJsonArray xy(QPoint p) { return {p.x(),p.y()}; }
inline QPoint point(QJsonValue value) {
    const auto v=value.toArray();
    return {v.at(0).toInt(),v.at(1).toInt()};
}
inline bool validPoint(QJsonValue value,int w,int h) {
    auto p=point(value);
    return value==xy(p) && p.x()>=-w && p.x()<=w && p.y()>=-h && p.y()<=h;
}
inline QPoint window(const QJsonObject &m) {return point(m["fusion_window_xy_px"]);}
inline const char *mapFor(QPoint w) {return w==OverlapWindow?OverlapMap:Map;}
inline QJsonArray intrinsics(QPoint w) {return {Focal,Focal,Cx-w.x(),Cy-w.y()};}
struct UnitView {
    QString key, digest;
    QPoint nearPx, reachPx;
    bool available() const { return !digest.isEmpty(); }
};
inline bool validView(const QJsonObject &m) {
    const auto w=window(m);
    const auto base=m["fusion_unit_offset_px"];
    if (m["rectify_map_sha256"]!=mapFor(w) || m["fusion_window_xy_px"]!=xy(w)
        || !validPoint(m[Manual],Width-1,Height-1) || !validPoint(base,160,128)) return false;
    if (m["fusion_alignment"]=="sdk_reference")
        return w.isNull() && point(base).isNull() && !m.contains("fusion_unit_sha256");
    return w==OverlapWindow && m["fusion_alignment"]=="local_edge_fit"
        && m["fusion_unit_sha256"].toString().size()==64 && m["sensor_fov_correction"]==14;
}
inline constexpr char SyncPolicy[] = "sdk_syn1_same_group";
inline constexpr char SyncClock[] = "sdk_board_monotonic_syn1";
inline bool synchronizedPair(const QJsonObject &m) {
    if (m["source_protocol"]!="SYN1" || m["pairing_policy"]!=SyncPolicy
        || m["pair_clock_source"]!=SyncClock || m["tof_reused"]!=false || m.contains("boot_id")
        || (m["rgb_hz"]!=15 && m["rgb_hz"]!=30) || m["sync_role"]!="paired") return false;
    const auto s=m["sync"].toObject();
    const auto bound=s["bound_ns"].toInteger(-1), span=s["span_ns"].toInteger(-1);
    const auto rgb=s["rgb_ns"].toInteger(), tof=s["tof_ns"].toInteger();
    return bound>=0 && bound<5000000 && span>=0 && span<=bound && rgb>0 && tof>0
        && rgb-tof<=span && tof-rgb<=span && HostTofWarnings::accepted(s["warning"]) && s["warning"]==m["tof_warning_flags"]
        && m["frame_id"]==s["rgb_sequence"] && m["tof_sequence"]==s["tof_sequence"]
        && m["rgb_timestamp_ns"]==rgb && m["tof_timestamp_ns"]==tof
        && m["pair_delta_ms"]==double(tof-rgb)/1e6 && m["pair_clock_uncertainty_ms"]==double(bound)/1e6;
}
inline constexpr char Worker[] = "DctsFusion640Worker.exe";
inline constexpr char Backend[] = "native-tensorrt-fp32";
inline constexpr char Gpu[] = "NVIDIA GeForce RTX 3080 Ti";
struct Engine {
    const char *name, *file, *plan, *graph, *checkpoint;
    // DEPTHOR has two weights. Its PyTorch reference has no graph or engine.
    const char *backbone=nullptr;
    const char *adapter=nullptr;
    const char *parameterUpdate=nullptr; // Fine-tuned subset, recorded in addition to the base.
    double kernelMinMass=0.;
};
// Additional planar RGB follows the portrait input for the two UniDepth heads only.
inline constexpr int PriorWidth=672, PriorHeight=504, PriorPixels=PriorWidth*PriorHeight;
inline const char *priorMapFor(QPoint w) {
    return w==OverlapWindow ? "ce458d053050cc7bbe543f436fee9dae8cbbee228dfb0fd723bf7ec757d18baf"
                            : "c3b06dc6f0c3287de386764717cd0ec266f6c5b5a68cd01d6dd56078b8a002b3";
}
struct Profile {
    const char *id;
    const Engine *engine;
    int limit;
    const Engine *prior=nullptr;
    const Engine *large=nullptr;
    bool edge=false;
    constexpr bool depthor() const {return engine->backbone!=nullptr;}
    constexpr bool nearTuned() const {return engine->parameterUpdate!=nullptr;}
    constexpr bool python() const {return depthor() && !engine->plan;}
    constexpr const char *backend() const {return python()?"pytorch-cuda-fp32":Backend;}
    constexpr int inputBytes() const {return 3*(Pixels+(prior?PriorPixels:0));}
    constexpr const char *method() const {
        if (depthor()) return engine->adapter;
        return large ? "uni16_hybrid" : prior ? "uni16_local_plus" : "fusion640_signed_residual";
    }
    constexpr int columns() const { return limit == 1 ? 48 : 16; }
    constexpr int rows() const { return limit == 1 ? 32 : 16; }
    constexpr int radius() const { return limit == 1 ? 34 : 76; }
    constexpr int mode() const { return limit == 1 ? 24 : 32; }
    constexpr int sensorMode() const { return limit == 1 ? 11 : 5; }
    constexpr int sdkMode() const { return limit == 1 ? 1 : 5; }
    QJsonObject identity() const {
        QJsonObject result{{"host_model",id},{"weights_sha256",engine->checkpoint},
                           {"precision","fp32"},{"conversion",Grid}};
        if (!python()) {
            result["engine_sha256"]=engine->plan;
            result["graph_sha256"]=engine->graph;
        }
        if (depthor()) {
            result["backbone_sha256"]=engine->backbone;
            result["adapter"]=method();
            if (nearTuned()) result["update_sha256"]=engine->parameterUpdate;
            if (engine->kernelMinMass>0.) result["kernel_min_mass"]=engine->kernelMinMass;
        }
        if (prior) {
            result["prior_engine_sha256"]=prior->plan;
            result["prior_graph_sha256"]=prior->graph;
            result["prior_weights_sha256"]=prior->checkpoint;
        }
        if (large) result["large_engine_sha256"]=large->plan;
        return result;
    }
    bool matchesSource(const QJsonObject &m) const {
        return m["source_transport"]=="cxwl_depth_sdk" && m["assist_experiment"]=="Fusion640"
            && m["imaging_scheme"]==id && m["assist_host_model"]==id
            && m["dtof_present"]==true && m["source_candidate_mode"]==mode()
            && m["dtof_width"]==columns() && m["dtof_height"]==rows()
            && m["tof_mount_degrees"]==90 && m["sdk_mode"]==sdkMode()
            && m["sensor_mode"]==sensorMode() && m["dtof_fov_correction"]==6
            && HostTofWarnings::accepted(m["tof_warning_flags"])
            && (m["source_protocol"]!="SYN1" || m["sync"].toObject()["warning"]==m["tof_warning_flags"])
            && m["native_range_source"]=="sdk_radial_f32_and_quality"
            && m["fusion_calibration_sha256"]==Calibration && validView(m)
            && (!prior || m["prior_map_sha256"]==priorMapFor(window(m)))
            && m["rgb_width"]==Width && m["rgb_height"]==Height
            && m["source_rgb_width"]==2304 && m["source_rgb_height"]==1296;
    }
    bool matchesResult(const QJsonObject &m) const {
        const auto details=m["assist_fusion"].toObject();
        if (nearTuned()) {
            const int guarded=details["protected_pixels"].toInt(-1);
            if (engine->kernelMinMass>0. ? m["assist_kernel_min_mass"]!=engine->kernelMinMass
                                         : m.contains("assist_kernel_min_mass")) return false;
            if (!edge || m["assist_update_sha256"]!=engine->parameterUpdate
                || details["near_protection"]!="depthor_near_v1"
                || guarded<0 || guarded>Pixels || (guarded && !details["relative_applied"].toBool()))
                return false;
        } else if (m.contains("assist_update_sha256") || m.contains("assist_kernel_min_mass") || details.contains("near_protection")
                   || details.contains("protected_pixels")) return false;
        return matchesSource(m) && m["assist_output_grid"]==Grid && m["width"]==Width && m["height"]==Height
            && m["depth_stride"]==Width*4 && m["depth_unit"]=="camera-Z_m_float32"
            && m["depth_K"].toArray()==intrinsics(window(m))
            && m["valid_z_m"].toArray()==QJsonArray{.05,limit}
            && m["assist_backend"]==backend() && m["assist_precision"]=="fp32"
            && m["assist_weights_sha256"]==engine->checkpoint
            && (!depthor() || (m["assist_backbone_sha256"]==engine->backbone && m["assist_adapter"]==method()
                && m["depth_source"]=="depthor" && m["depth_method"]==method()
                && m["assist_output_policy"]=="dense_with_frame_anchors"))
            && (python() ? (!m["fusion_gpu"].toString().isEmpty() && !m.contains("assist_engine_sha256")
                && !m.contains("assist_graph_sha256"))
                : (m["fusion_gpu"]==Gpu && m["assist_graph_sha256"]==engine->graph && m["assist_engine_sha256"]==engine->plan))
            && m["assist_output_restored_to_calibrated_grid"]==true && m["assist_input_orientation_checked"]==true
            && (!prior || (m["assist_prior_engine_sha256"]==prior->plan && m["assist_prior_graph_sha256"]==prior->graph
                && m["assist_prior_weights_sha256"]==prior->checkpoint && m["depth_source"]=="uni16"))
            && (large ? m["assist_large_engine_sha256"]==large->plan : !m.contains("assist_large_engine_sha256"))
            && (!edge || (details["relative_guidance"]=="depthor_edge_v1"
                && details["relative_applied"].isBool()))
            && details["fusion_mode"]==method();
    }
};

#ifndef DCTS_CUSTOMER_BUILD
inline constexpr Engine Engines[] = {
    {"Small", "S.engine", "825c5fce61e12d03e0282392f2fe03e8aa056fea92691d405889e7170da865f4",
     "2cd6a0e294e964204ff0d03e5a246b0212e96e0a89c20a388b194e9f6cbf2a48",
     "20f2321b5a8f965e6547974a3eafdba5a821d6fa89dbeba88dcfb2a21707a877"},
    {"Medium", "M.engine", "07aea2238d67699234f24fe23dcedc7e2d0c875fe715bb944901567fb0d6a96d",
     "269ba29355794c89942b419209df87eefdc05df76ab226b44241077d85534c64",
     "f5abad997bb0a98921579832d601831dde966019bd15ba44f4ff5fbc338e172d"},
    {"Large", "L.engine", "5c2460a97fb5330b8a70f8680391f93edb7946a3e190bcbb1d57a092739a1791",
     "5e620d0dca29de793231456f0a46db7f2cc8a7e2cdcb08836820401cd463222a",
     "86fc60aa34a573b28ba3fb22a7f86face17eb7f34bb926f03a19322d5ab61437"}
};
inline constexpr Engine UniPrior={"UniDepthV2-Small", "Prior.engine", "5dfab18e592b9ded211252dec850fac871a31d463ad0e05c1b813a1d47f9fabd",
     "50d22cd33e126832793d905788a1efadeb4c9298de72cbfa634d49fdcdbc2dc1",
     "93705cb3295dd7476b44911b8a55f5215bf74e8d5eccd27cecdb1b338270a648"};
inline constexpr Engine UniPlus={"U+", "Uplus.engine", "bed2d07af8e8f0a1bd9a1cc8a8989035b7bf791ccdc5c1d049bf55438e07fbc2",
     "2c38f82f92c20407a0a29ba4cedc03f9eff1d8401f88d43becced134a6615b04",
     "c5b49ee0103bfcf14dfe9861b00f906d1c33e132b2b52e3a50a5452a7e7867d1"};
inline constexpr Engine UniHybrid={"H", "H.engine", "c7f835451ffc3c994a581cd9c285ab5555e0fb4a21cb6b847bf7994c61d01f35",
     "7c89e984a4d7f31f68a6dbda4f451e36dbdffcd38370a1b24aab34d0b7a9c37f",
     "2e5cdbd253b7167af384e3585a598d2ac084b41c1ff058104209e34f3c5e3533"};
inline constexpr Engine Depthor={"DEPTHOR", nullptr, nullptr, nullptr,
    "6ff0479808cdf021355935f6bd3961bb5cbdf9e3c23d744eea8b94c522c4d0a9",
    "715fade13be8f229f8a70cc02066f656f2423a59effd0579197bbf57860e1378","depthor_zju_l_portrait"};
inline constexpr Engine DepthorLarge={"DEPTHOR Large", "DepthorL.engine",
    "7eab66e86f0c74c5d5e905b93ee0ea87d463ee1724c7d7ba22aa78023cfd5fbe",
    "964b2c0a0f93eb18f4737d9daabfdf1b4e8a71c8bcd743a415a51755b19c0aa1",
    Depthor.checkpoint,Depthor.backbone,Depthor.adapter};
inline constexpr Engine DepthorSmall={"DEPTHOR Small", "DepthorS.engine",
    "747ab0df75c2973d10cff78148dfc3fe84ce765595c1d3747151548eb0eea052",
    "fe78631be53d72da3e74b1bbdde5a95020bb5d29323f8833712af61b607455a2",
    "bcec67c8c1a41a41f76990ea72a670d173cf6a8fbec7a79156ea3eea726cd2f7",
    Depthor.backbone,"depthor_zju_s_portrait"};
inline constexpr Engine DepthorLargeEdge={"DEPTHOR Large", "DepthorLInv.engine",
    "0ade83907cb14376a6411b3fd6be94ed887fcb342d7a0330e8a50930981a4b7d",
    "1aa2fef8a6897a2f1d7474ed13dbefdee46a517d8fb50484d4209a52a7ab2306",
    Depthor.checkpoint,Depthor.backbone,"depthor_zju_l_portrait_edge_v1"};
inline constexpr Engine DepthorSmallEdge={"DEPTHOR Small", "DepthorSInv.engine",
    "aa5b9b37a0b6923f9f8fe3a29f204e3c8da61b5e31423fcc25723d0e7306f62a",
    "130a462dc53c25b850d403305c8ff456c8fdb915ec08d490a98b9fd6459a5682",
    DepthorSmall.checkpoint,Depthor.backbone,"depthor_zju_s_portrait_edge_v1"};
inline constexpr Engine DepthorLargeNear={"DEPTHOR Large", "DepthorLNearInv.engine",
    "062f4db899be783bf33b30e82f0ad0ede83838245c1506868ac0120c4a916d1b",
    "1c32200867094074c94247624ee2d0680e6dbb20879db86563c44307b08b073c",
    Depthor.checkpoint,Depthor.backbone,"depthor_zju_l_portrait_near_v1",
    "341d9f0952914b34082137d86fe40487eefeace52290604c1a825da612e4bd62"};
inline constexpr Engine DepthorSmallNear={"DEPTHOR Small", "DepthorSNearInv.engine",
    "0301054357b94a97e7b383f9e4dd1269902984113cb9d49c00198504e77d46e6",
    "4a885e9372e03707fbac1bd44cec9277218aed49188b9281a5e4357dfb016fe9",
    DepthorSmall.checkpoint,Depthor.backbone,"depthor_zju_s_portrait_near_stable_v1",
    "99f4a2d71a98e4f1ac7f179d3a4e9755e7d410b8bffc6c88e2fe9fa61d82728e",3e-5};
inline constexpr char DepthorLargeNearId[]="host_depthor_l_near_16_3m";
inline constexpr char DepthorSmallNearId[]="host_depthor_s_near_16_3m";
inline constexpr char DepthorLargeId[]="host_depthor_l_trt_16_3m";
inline constexpr char DepthorSmallId[]="host_depthor_s_trt_16_3m";
inline constexpr char DepthorId[]="host_depthor_16_3m";
inline constexpr Profile Profiles[] = {
    {"host_fusion640_s_1m", &Engines[0], 1},
    {"host_fusion640_s_3m", &Engines[0], 3},
    {"host_fusion640_m_1m", &Engines[1], 1},
    {"host_fusion640_m_3m", &Engines[1], 3},
    {"host_fusion640_l_1m", &Engines[2], 1},
    {"host_fusion640_l_3m", &Engines[2], 3},
    {"host_uni16_uplus_3m", &UniPlus, 3, &UniPrior},
    {"host_uni16_h_3m", &UniHybrid, 3, &UniPrior, &Engines[2]},
    {DepthorId, &Depthor, 3},
    {DepthorLargeId, &DepthorLarge, 3},
    {DepthorSmallId, &DepthorSmall, 3},
    {"host_depthor_l_edge_16_3m", &DepthorLargeEdge, 3, nullptr, nullptr, true},
    {"host_depthor_s_edge_16_3m", &DepthorSmallEdge, 3, nullptr, nullptr, true},
    {DepthorLargeNearId, &DepthorLargeNear, 3, nullptr, nullptr, true},
    {DepthorSmallNearId, &DepthorSmallNear, 3, nullptr, nullptr, true}
};
#endif

inline const Profile *find(const QString &id) {
#ifndef DCTS_CUSTOMER_BUILD
    for (const auto &p : Profiles)
        if (id == QLatin1String(p.id)) return &p;
#else
    Q_UNUSED(id);
#endif
    return nullptr;
}

// Packet data after the planar RGB bytes. Indices refer to untouched SDK sample order.
struct Anchor { float u, v, z; quint32 index; };
static_assert(sizeof(Anchor)==16);
}
