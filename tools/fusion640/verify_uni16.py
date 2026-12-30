"""Local-only, independent RGB/XYZ reprojection and ONNX Runtime CPU parity on a saved three-scheme suite."""
import argparse
import hashlib
import importlib.util
from pathlib import Path

from verify_capture import (F, H, W, CX, CY, ROOT, check, check_projection, compare_frames, geometry,
                            read_json, rgb_rectification, summarize)
import cv2
import json
import numpy as np
import onnxruntime as ort

SCHEMES = {"host_fusion640_l_3m": "L", "host_uni16_uplus_3m": "Uplus", "host_uni16_h_3m": "H"}


def prior_map(cal, window):
    model = cal["rgb_optical_model"]
    y, x = np.indices((504, 672), np.float64)
    u, v = (x+.5-156)/.75-.5, (y+.5-12)/.75-.5
    rays = np.stack(((CX-u-window[0])/F, (v-CY+window[1])/F, np.ones_like(x)), axis=-1)
    uv = cv2.projectPoints(rays.reshape(-1, 3), np.zeros(3), np.zeros(3), np.array(model["K"]), np.array(model["D"]))[0]
    grid = cv2.perspectiveTransform(uv, np.array(model["model_pixels_to_sdk_pixels"], np.float64))
    return np.rint(grid.reshape(504, 672, 2).astype("f4")*32).clip(0, [2303*32, 1295*32]).astype("<i4")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def verify(args):
    receipt = read_json(args.capture/"report.json")
    synthetic = receipt["synthetic"]
    check(receipt["ok"] and receipt["uni16"] and receipt["live"] != synthetic, "missing Uni16 receipt")
    if synthetic:
        check(receipt["saved_fixtures"] and receipt["restored_selections"] == 3, "need saved fixtures")
        records = receipt["tests"]
        check(len(records) == 12 and len({(i["id"], i["orientation"], i["alignment"]) for i in records}) == 12,
              "incomplete fixture coverage")
    else:
        check(receipt["save_frames"] and receipt["stopped"] and receipt["returned_to_native"], "incomplete session")
        records = receipt["runs"]
        check([SCHEMES[i["id"]] for i in records] == ["L", "Uplus", "H", "L"], "order")
    check(set(SCHEMES) == {i["id"] for i in records}, "wrong profiles")
    cal_bytes = (ROOT/"assets/camera/tof_to_rgb_sdk330.json").read_bytes().replace(b"\r\n", b"\n")
    cal = json.loads(cal_bytes)
    ref = args.research/"experiments/uni_local16_20261228/sparse16.py"
    spec = importlib.util.spec_from_file_location("sparse16", ref)
    sparse = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(sparse)
    options = ort.SessionOptions()
    options.intra_op_num_threads = 5
    options.log_severity_level = 3
    paths = {"Prior": ROOT/"UniDepthRuntimeRgb672VgaFP16RTX/unidepthv2-small-rgb672-vga.onnx",
             "L": args.engines/"L.onnx", "Uplus": args.uni16/"Uplus.onnx", "H": args.uni16/"H.onnx"}
    graphs = {k: ort.InferenceSession(str(path), options, providers=["CPUExecutionProvider"]) for k, path in paths.items()}
    digests = {k: sha(path.read_bytes()) for k, path in paths.items()}
    cv2.setNumThreads(1)
    results = []
    for run in records:
        check(run["ok"], "failed stage")
        key = SCHEMES[run["id"]]
        folder = args.capture/run["folder"]
        m = read_json(folder/"frame.json")
        row = {"id": run["id"], "orientation": m["assist_input_rotation_degrees"], "alignment": m["fusion_alignment"]}
        if synthetic:
            check(run["empty_valid"] == 0 and row["orientation"] == run["orientation"]
                  and row["alignment"] == run["alignment"], "fixture mismatch")
        else:
            check(run["saved_frame_roundtrip"] and run["cloud_backprojection"] and run["same_rgb"]
                  and run["cleared_before_next_frame"] and run["widget_snapshot"], "UI, reset, save or point cloud")
            row.update(compare_frames(run))
        window = tuple(m["fusion_window_xy_px"])
        check((window, row["alignment"]) in {((0, 0), "sdk_reference"), ((-88, 24), "local_edge_fit")}, "window")
        check(m.get("test_fixture", False) == synthetic and m["imaging_scheme"] == m["assist_host_model"] == run["id"]
              and m["assist_graph_sha256"] == digests[key] and m["fusion_calibration_sha256"] == sha(cal_bytes)
              and m["depth_K"] == [F, F, CX-window[0], CY-window[1]] and m["valid_z_m"] == [.05, 3]
              and (m["width"], m["height"]) == (W, H) and m["tof_mount_degrees"] == 90
              and m["sdk_mode"] == m["sensor_mode"] == 5 and m["dtof_width"] == m["dtof_height"] == 16
              and m["dtof_fov_correction"] == 6 and row["orientation"] in (0, 180), "identity, grid or calibration")
        rgb, _, row["projection"] = check_projection(folder, m, cal, rgb_rectification(cal, window))
        points = np.fromfile(folder/"uvzi.bin", dtype=[("uvz", "<f4", (3,)), ("id", "<u4")])["uvz"].copy()
        rot = row["orientation"] == 180
        if rot:
            points[:, :2] = np.array([W-1, H-1], "f4")-points[:, :2]
            rgb = rgb[::-1, ::-1]
        g, base, amp = geometry(points, 76)
        check(np.count_nonzero(amp) == m["assist_fusion"]["supported_pixels"], "support")
        x = np.ascontiguousarray(rgb.transpose(2, 0, 1)[None], dtype="f4")/255
        r, = graphs["L"].run(None, {"rgb": x, "geo": g})
        z = base + amp*r.reshape(2, 2, H//2, W//2).transpose(2, 0, 3, 1).reshape(H, W)
        z = np.where((amp > 0) & (z >= .05) & (z <= 3), z, 0)
        if key != "L":
            grid = prior_map(cal, window)
            check(sha(grid.tobytes()) == m["prior_map_sha256"] and m["assist_prior_graph_sha256"] == digests["Prior"]
                  and (key == "H") == ("assist_large_engine_sha256" in m), "wrong graph or prior map")
            wide = cv2.remap(cv2.imread(str(folder/"sdk.png")), grid.astype("f4")/32, None,
                             cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)[:, :, ::-1]
            if rot:
                wide = wide[::-1, ::-1]
            vga, = graphs["Prior"].run(None, {"rgb": np.ascontiguousarray(wide.transpose(2, 0, 1)[None])})
            mono = cv2.resize(vga[0, 0, :, 140:500], (W, H), interpolation=cv2.INTER_LINEAR)
            v, scale = sparse.local_features(mono, points, np.stack([base[::4, ::4], amp[::4, ::4]], -1))
            row.update(scale=scale, scale_runtime=m["assist_fusion"]["scale"])
            inputs = dict(rgb=x, mono=(mono*scale)[None, None], geo=g, local=v.transpose(2, 0, 1)[None])
            if key == "H":
                inputs["large"] = z[None, None]
            raw, = graphs[key].run(None, inputs)
            z = np.where((raw >= .05) & (raw <= 3), raw, 0)[0, 0]
        if rot:
            z = z[::-1, ::-1]
        depth = np.fromfile(folder/"depth.f32", "<f4").reshape(H, W)
        check(np.count_nonzero(depth) == m["assist_fusion"]["valid_pixels"] and
              ((depth == 0) | ((depth >= .05) & (depth <= 3))).all(), "invalid metric depth")
        common = (z > 0) & (depth > 0)
        row["difference_mm"] = summarize(abs(depth[common]-z[common])*1000)
        row["validity_flips"] = int(np.count_nonzero((depth > 0) != (z > 0)))
        print(run["folder"], row["difference_mm"], row["validity_flips"], flush=True)
        check(common.any() and row["difference_mm"]["mean"] < 1 and row["validity_flips"] <= .002*W*H, "FP32 drift")
        results.append(row)
    return dict(ok=True, synthetic=synthetic, physical_accuracy_measured=False, graphs=digests,
                sparse16_sha256=sha(ref.read_bytes()), results=results)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("capture", "research", "engines", "uni16", "output"):
        parser.add_argument("--"+name, type=Path, required=True)
    args = parser.parse_args()
    out = verify(args)
    with args.output.open("x", encoding="utf8") as f:
        json.dump(out, f, indent=2, allow_nan=False)
