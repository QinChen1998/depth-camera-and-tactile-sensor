"""Check local Fusion640 live captures or synthetic path fixtures without using a camera.

Use a 480 x 640 export built by build_engines.py. Everything is local.
This checks coordinates, pairing and numeric implementation, not physical accuracy.
"""
import argparse
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np
import onnxruntime as ort

W, H = 480, 640
F = 260. * 480 / 324 * 480 / 360
CX, CY = (W - 1) * .5, (H - 1) * .5
ROOT = Path(__file__).resolve().parents[2]
POINT = np.dtype([('uvz', '<f4', (3,)), ('id', '<u4')])


def read_json(p):
    return json.loads(p.read_text(encoding="utf-8-sig"))


def check(condition, what):
    if not condition:
        raise ValueError(what)


def summarize(a):
    a = np.asarray(a, dtype=np.float64)
    return dict(zip(("mean", "p50", "p95", "max"),
                    map(float, (a.mean(), np.median(a), np.percentile(a, 95), a.max())))) if a.size else {}


def rgb_rectification(cal, window=(0, 0)):
    model = cal["rgb_optical_model"]
    y, x = np.indices((H, W), np.float64)
    optical = np.stack(((CX-x-window[0]) / F, (y-CY+window[1]) / F, np.ones_like(x)), axis=-1)
    uv = cv2.projectPoints(optical.reshape(-1, 3), np.zeros(3), np.zeros(3),
                           np.array(model["K"]), np.array(model["D"]))[0]
    sdk = cv2.perspectiveTransform(uv, np.array(model["model_pixels_to_sdk_pixels"], np.float64))
    # Match the OpenCV 5-bit linear interpolation table. Check every pixel.
    return np.rint(sdk.reshape(H, W, 2) * 32.).astype("<i4")


def check_projection(folder, m, cal, map32):
    cloud = np.fromfile(folder/"xyz.f32", "<f4").reshape(-1, 3).astype(np.float64)
    samples = np.fromfile(folder/"native.bin", dtype=[("range", "<u2"), ("snr", "u1"), ("valid", "u1")])
    anchors = np.fromfile(folder/"uvzi.bin", dtype=POINT)
    check(len(cloud) == len(samples) == m["dtof_width"] * m["dtof_height"], "native grid")
    observed = samples["range"].astype(np.float64) / 4000
    error = abs(np.linalg.norm(cloud, axis=1) - observed)
    valid = (samples["valid"] == 1) & (observed > 0) & (samples["snr"] >= 6)
    keep = valid & (cloud[:, 2] > 0) & (error < .002)
    xyz = cloud @ np.asarray(cal["R"]).T + cal["t_m"]
    k = np.array([[-F, 0., CX], [0., F, CY], [0., 0., 1.]])
    uvz = xyz @ k.T
    z = uvz[:, 2]
    keep &= (z > .015) & (z <= 4.)
    uvz[:, :2] /= np.where(keep, z, 1.)[:, None]
    uvz[:, :2] += (np.asarray(m.get("fusion_unit_offset_px", [0, 0]))
                   + m.get("assist_tof_projection_offset_px", [0, 0]) - m.get("fusion_window_xy_px", [0, 0]))
    uvz = uvz.astype(np.float32)
    u, v = uvz[:, 0], uvz[:, 1]
    keep &= (u >= 0) & (u < W-.5) & (v >= 0) & (v < H-.5)
    front = {}
    for i in np.flatnonzero(keep):
        cell = tuple(np.floor(uvz[i, :2]+np.float32(.5)))
        if cell not in front or uvz[front[cell], 2] > uvz[i, 2]:
            front[cell] = i
    ids = np.asarray(list(front.values()), dtype=np.int32)
    check(np.array_equal(ids, anchors["id"]) and len(ids) == m["fusion_points"], "z buffer or native index")
    diff = abs(uvz[ids] - anchors["uvz"])
    check((diff <= [4.e-5, 7.e-5, 3.e-7]).all(), "projected positions or camera Z")
    raw = cv2.imread(str(folder/"sdk.png"))
    rgb = cv2.imread(str(folder/"rgb.png"))
    check(raw.shape == (1296, 2304, 3) and rgb.shape == (H, W, 3), "image dimensions")
    ref = cv2.remap(raw, map32.astype(np.float32)/32, None, cv2.INTER_LINEAR)
    diff_rgb = cv2.absdiff(rgb, ref)
    check(not diff_rgb.any(), "distortion, reflection, colour or pair mismatch")
    check(hashlib.sha256(map32.tobytes()).hexdigest() == m["rectify_map_sha256"], "pixel lookup table")
    # Positive native row -> positive displayed X, positive native column -> positive Y.
    # Check the direction with rays (before translation, independent of scene depth).
    rays = cloud[keep] @ np.asarray(cal["R"]).T
    native_y, native_x = np.divmod(np.flatnonzero(keep), m["dtof_width"])
    axis = np.corrcoef([native_y, native_x, -rays[:, 0]/rays[:, 2], rays[:, 1]/rays[:, 2]])
    check(axis[0, 2] > .97 and axis[1, 3] > .97, "axis direction ambiguous")
    return cv2.cvtColor(rgb, cv2.COLOR_BGR2RGB), uvz[ids], {
        "lookup_pixels": H*W, "rgb_max_level_error": int(diff_rgb.max()),
        "native_usable": int(valid.sum()), "projected": len(ids),
        "range_norm_error_mm": summarize(error[valid]*1000),
        "native_row_to_u": float(axis[0, 2]), "native_col_to_v": float(axis[1, 3]),
        "uvz_abs_max": diff.max(axis=0).tolist() if len(ids) else [],
    }


def geometry(uvz, radius):
    # Gather all neighbours on a coarse grid. The application instead scatters
    # each projected point. Preserve native order for float32 sums and ties.
    y, x = np.mgrid[1.5:H:4, 1.5:W:4].astype("f4")
    features = np.zeros((16, x.size), "f4")
    base = np.zeros(x.size, "f4")
    scale = base.copy()
    r = np.float32(radius)
    for start in range(0, x.size, 256):
        dx = uvz[None, :, 0] - x.ravel()[start:start+256, None]
        dy = uvz[None, :, 1] - y.ravel()[start:start+256, None]
        d2 = dx*dx + dy*dy
        rows, cols = np.where(d2 <= r*r)
        if not len(rows):
            continue
        n = len(d2)
        z = uvz[cols, 2]
        w = 1 / (np.float32(.021) + d2[rows, cols] / (r*r))
        def accumulate(src, op=np.add, fill=0.):
            dest = np.full(n, fill, "f4")
            op.at(dest, rows, src)
            return dest
        sw = accumulate(w)
        ok = np.flatnonzero(sw > 0)
        lo = accumulate(z, np.minimum, 1.e8)[ok]
        hi = accumulate(z, np.maximum)[ok]
        avg = accumulate(w*z)[ok] / sw[ok]
        spread = hi - lo
        amplitude = np.maximum(.025 + .018*avg, spread)
        scale[start+ok] = amplitude
        base[start+ok] = avg
        nearest = d2[ok].argmin(axis=1)
        zz = uvz[nearest, 2]
        sharp = accumulate(w*w*z)[ok]/accumulate(w*w)[ok]
        features[:, start+ok] = np.stack([
            avg/4, zz/4, lo/4, hi/4, (avg-lo)/amplitude, (zz-lo)/amplitude, spread/amplitude,
            1-.95*np.sqrt(d2[ok, nearest])/r, .5+.5*dx[ok, nearest]/r, .5+.5*dy[ok, nearest]/r,
            .5+.5*accumulate(w*dx[rows, cols])[ok]/(sw[ok]*r),
            .5+.5*accumulate(w*dy[rows, cols])[ok]/(sw[ok]*r),
            (sharp-lo)/amplitude, spread/(.06+spread), accumulate(np.ones_like(w))[ok]/16,
            np.full_like(zz, r/96)])
    geom = np.clip(features*255+.5, 0., 255.).astype("u1").astype("f4") / 255.
    return geom.reshape(1, 16, H//4, W//4), *(a.reshape(H//4, W//4).repeat(4, 0).repeat(4, 1)
                                                   for a in (base, scale))


def compare_graph(ort_session, rgb, points, depth, m):
    limit = m["valid_z_m"][-1]
    rotated = m["assist_input_rotation_degrees"] == 180
    if rotated:
        points = points.copy()
        points[:, :2] = np.array([W-1, H-1], "f4") - points[:, :2]
        rgb = rgb[::-1, ::-1]
    geom, base, scale = geometry(points, 34 if limit == 1 else 76)
    image = rgb.transpose(2, 0, 1)[None].astype("f4") / 255.
    residual, = ort_session.run(None, {"rgb": image, "geo": geom})
    check(residual.shape == (1, 4, H//2, W//2), "wrong phase layout")
    signed = residual.reshape(2, 2, H//2, W//2).transpose(2, 0, 3, 1).reshape(H, W)
    z = base + signed*scale
    ref = np.where((scale > 0) & (z >= .05) & (z <= limit), z, 0)
    if rotated:
        ref = ref[::-1, ::-1]
    check(np.count_nonzero(scale) == m["assist_fusion"]["supported_pixels"], "support mismatch")
    common = (depth > 0) & (ref > 0)
    flips = int(np.count_nonzero((depth > 0) != (ref > 0)))
    count = int(common.sum())
    delta = summarize(np.abs(depth[common] - ref[common])*1000)
    # Numeric implementation guard, not a physical error allowance.
    check(count and delta["mean"] < 1 and flips <= .002 * H * W, "TensorRT/FP32 drift")
    return {"common": count, "validity_flips": flips, "difference_mm": delta}


def compare_frames(run):
    frames = run["frames"]
    def values(key):
        return np.asarray([f[key] for f in frames])
    t = values("received_ms")
    check(len(t) > 1 and (np.diff(t)>0).all() and (np.diff(values("frame"))>0).all()
          and (np.diff(values("tof"))>=0).all(), "timestamp or frame order")
    if run["active_sync_hz"]:
        check(not values("reuse").any() and (np.diff(values("tof"))>0).all()
              and np.max(np.abs(values("delta_ms"))) < 5, "synchronized frame reused")
    else:
        check(np.max(np.abs(values("delta_ms")) + values("uncertainty_ms")) <= 200
              and np.max(values("uncertainty_ms")) <= 35, "software pair outside time window")
    return {
        "frames": len(t), "unique_tof": len(np.unique(values("tof"))),
        "reused": int(values("reuse").sum()), "first_output_ms": float(t[0]),
        "steady_output_hz": (len(t)-1)*1000/(t[-1]-t[0]),
        "sync_hz": run["active_sync_hz"], "coverage_pct": summarize(values("valid")*100/(W*H)),
        "worker_ms": summarize(values("worker_ms")), "host_age_ms": summarize(values("age_ms")),
        "delta_abs_ms": summarize(abs(values("delta_ms"))),
        "measurement_age_ms": summarize(values("tof_age_ms")),
    }


def verify(args):
    root = args.live
    receipt = read_json(root/"report.json")
    synthetic = receipt.get("synthetic", False)
    check(receipt["ok"], "failed validation")
    if synthetic:
        check(not receipt["live"] and receipt["saved_fixtures"] and receipt["restored_selections"] == 6,
              "run offline path test with DCTS_FUSION_SAVE_FIXTURES=1")
        records, saved = receipt["tests"], True
    else:
        check(receipt["stopped"] and receipt["returned_to_native"], "failed live validation")
        records, saved = receipt["runs"], receipt["save_frames"]
    raw = args.calibration.read_bytes().replace(b"\r\n", b"\n")
    cal = json.loads(raw)
    maps = {}
    cv2.setNumThreads(1)
    options = ort.SessionOptions()
    options.intra_op_num_threads = 4
    graphs, output = {}, []
    for run in records:
        check(run["ok"], "reported stage failed")
        folder = root/run["folder"]
        metrics = {"id": run["id"]}
        if synthetic:
            metrics["orientation"] = run["orientation"]
            check(run["empty_valid"] == 0, "empty ToF must be invalid")
        else:
            metrics.update(compare_frames(run))
            if "cloud_backprojection" in run:
                check(run["cloud_backprojection"] and run["cloud_points"] > 0, "point cloud")
                metrics["cloud_points"] = run["cloud_points"]
                check(not saved or run["saved_frame_roundtrip"], "saved snapshot did not roundtrip")
        if saved:
            m = read_json(folder/"frame.json")
            check(m.get("test_fixture", False) == synthetic, "fixture/live mixup")
            key = m["fusion_size"][0]
            if synthetic:
                check(m["assist_input_rotation_degrees"] == run["orientation"]
                      and m["fusion_alignment"] == run["alignment"], "fixture identity")
            window = tuple(m.get("fusion_window_xy_px", [0, 0]))
            check(window in ((0, 0), (-88, 24)), "unknown viewport")
            if window == (0, 0):
                check(m.get("fusion_alignment", "sdk_reference") == "sdk_reference"
                      and m.get("fusion_unit_offset_px", [0, 0]) == [0, 0], "unexpected unit offset")
            else:
                check(m["fusion_alignment"] == "local_edge_fit" and m["sensor_fov_correction"] == 14
                      and len(m["fusion_unit_sha256"]) == 64, "unit calibration not traceable")
            if window not in maps:
                maps[window] = rgb_rectification(cal, window)
            map32 = maps[window]
            metrics["alignment"] = m.get("fusion_alignment", "sdk_reference")
            metrics["unit_offset"] = m.get("fusion_unit_offset_px", [0, 0])
            check(hashlib.sha256(raw).hexdigest() == m["fusion_calibration_sha256"], "calibration")
            check(run["id"] == m["imaging_scheme"] and m["tof_mount_degrees"] == 90 and (synthetic or m["native_order"])
                  and m["dtof_fov_correction"] == 6 and m["depth_K"] == [F, F, CX-window[0], CY-window[1]]
                  and m["width"] == W and m["height"] == H, "frame identity")
            limit = 1 if run["id"].endswith("1m") else 3
            check([m["sdk_mode"], m["sensor_mode"], m["dtof_width"], m["dtof_height"]] ==
                  ([1, 11, 48, 32] if limit == 1 else [5, 5, 16, 16]), "sensor mode mismatch")
            rgb, points, projection = check_projection(folder, m, cal, map32)
            metrics["projection"] = projection
            depth = np.fromfile(folder/"depth.f32", "<f4").reshape(H, W)
            check((np.isfinite(depth) & ((depth == 0) | ((depth >= .05) & (depth <= limit)))).all()
                  and np.count_nonzero(depth) == m["assist_fusion"]["valid_pixels"], "invalid metric depth")
            path = args.engines/(key+".onnx")
            check(hashlib.sha256(path.read_bytes()).hexdigest() == m["assist_graph_sha256"], "graph SHA")
            if key not in graphs:
                graphs[key] = ort.InferenceSession(str(path), options, providers=["CPUExecutionProvider"])
            metrics["trt_vs_ort"] = compare_graph(graphs[key], rgb, points, depth, m)
        output.append(metrics)
        description = (f'{metrics["alignment"]} {metrics["orientation"]} deg' if synthetic
                       else f'{metrics["steady_output_hz"]:.2f} Hz')
        print(run["id"], description,
              "TensorRT vs ORT FP32", metrics.get("trt_vs_ort", {}), flush=True)
    check(len(set(row["id"] for row in output)) == 6, "not all profiles")
    if synthetic:
        check(len(output) == len(set((i["id"], i["orientation"], i["alignment"]) for i in output)) == 24,
              "missing or duplicate size/range/crop/rotation fixture")
    return {"ok": True, "synthetic": synthetic, "physical_accuracy_measured": False, "results": output}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--capture", "--live", dest="live", type=Path, required=True)
    parser.add_argument("--engines", type=Path, required=True)
    parser.add_argument("--calibration", type=Path, default=ROOT/"assets/camera/tof_to_rgb_sdk330.json")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    out = verify(args)
    with args.output.open("x", encoding="utf-8") as file:
        json.dump(out, file, indent=2)
