"""Synthetic replay validation for slam.py. Ground truth is used only for scoring."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil

import cv2 as cv
import numpy as np

from check_demo import truth
from geometry import mat, rotation_angle
from slam import digest, run, write_json
from slam_metrics import score
from slam_vio import Pose
from streams import IMU, Recording, require, rotation, quaternion


def perturb(source, dest, case):
    """Generate a new synthetic test fixture. Never modify the recorded input."""
    root = Path(source)
    meta = json.loads((root/"session.json").read_bytes())
    require(meta["simulated"] is True and meta["rgb_encoding"] == "jpeg95", "Expected synthetic JPEG session")
    rows = [json.loads(line) for line in (root/"frames.jsonl").read_bytes().splitlines()]
    dest.mkdir(parents=True, exist_ok=False)
    for name in ("rgb", "tof", "imu"):
        if case == "independent" and name == "tof":
            continue
        src = root/(name+".bin")
        dst = dest/src.name
        if case in ("blackout", "other_scene") and name == "rgb":
            h, w = meta["rgb_height"], meta["rgb_width"]
            black = cv.imencode(".jpg", np.zeros((h, w), np.uint8))[1].tobytes()
            # After the gap, replace the environment with a static tiled
            # pattern. It carries lots of corners but no shared landmarks.
            grid = (np.arange(h)[:, None]//26+np.arange(w)[None, :]//26) % 2
            other = cv.imencode(".jpg", (grid*202+27).astype(np.uint8))[1].tobytes()
            with src.open("rb") as before, dst.open("wb") as after:
                for row in rows:
                    if row["stream"] == name:
                        data = before.read(row["bytes"])
                        if 6.0 <= row["elapsed_ns"]*1.e-9 < 7.0:
                            data = black
                        elif case == "other_scene" and row["elapsed_ns"] >= 7000000000:
                            data = other
                        row.update(offset=after.tell(), bytes=len(data))
                        after.write(data)
        elif case == "calibrated" and name == "imu":
            raw = np.fromfile(src, IMU)
            R = mat([.17, -.24, .31])
            for key in ("time", "earliest", "latest"):
                raw[key][raw[key] > 0] -= 67000000
            raw["gyro"] = raw["gyro"] @ R
            raw["acc"] = raw["acc"] @ R
            raw["raw_gyro"] = np.rint(raw["gyro"]/np.deg2rad(.00875)).astype(np.int16)
            raw["raw_acc"] = np.rint(raw["acc"]/(.000061*9.80665)).astype(np.int16)
            raw.tofile(dst)
            meta["mount_calibrated"] = False
            bias = R.T @ np.asarray(meta["initial_pose"]["gyro_bias_rad_s"])
            meta["initial_pose"] = {}
            write_json(dest/"synthetic-rig.json", dict(format="cxwl-slam-rig-v1", camera_from_imu_wxyz=quaternion(R),
                       imu_in_camera_m=[0., 0., 0.], offset_ms=-67., gyro_bias_rad_s=bias.tolist()))
        elif case in ("depth_off", "depth_jump", "depth_burst") and name == "tof":
            data = bytearray(src.read_bytes())
            if case == "depth_off":
                data = bytes(len(data))
            else:
                for row in rows:
                    if row["stream"] == name:
                        if case == "depth_burst" and not 6.e9 <= row["elapsed_ns"] < 7.e9:
                            continue
                        for start, size in ((0, 1536), (1536*6, 1536*3)):
                            v = np.frombuffer(data, "<f4", size, row["offset"]+start)
                            v *= 1.35
            dst.write_bytes(data)
        elif case == "other_scene" and name == "tof":
            data = bytearray(src.read_bytes())
            frozen = None
            for row in rows:
                if row["stream"] == name and row["elapsed_ns"] >= 7000000000:
                    start, size = row["offset"], row["bytes"]
                    if frozen is None:
                        frozen = bytes(data[start:start+size])
                    data[start:start+size] = frozen
            dst.write_bytes(data)
        elif case in ("imu_gap", "no_acceleration", "other_scene") and name == "imu":
            raw = np.fromfile(src, IMU)
            if case == "imu_gap":
                keep = (raw["time"] >= raw["time"][0]+6_000_000_000) & (raw["time"] < raw["time"][0]+7_000_000_000)
                raw["flags"][keep] = 4
                raw["time"][keep] = 0
                meta["imu_invalid_times"] = int(keep.sum())
            elif case == "other_scene":
                stationary = raw["time"] >= raw["time"][0]+6_500_000_000
                raw["gyro"][stationary] = meta["initial_pose"]["gyro_bias_rad_s"]
                raw["acc"][stationary] = [0., -9.80665, 0.]
                raw["raw_gyro"][stationary] = np.rint(raw["gyro"][stationary]/np.deg2rad(.00875))
                raw["raw_acc"][stationary] = np.rint(raw["acc"][stationary]/(.000061*9.80665))
            else:
                # Keep changing gravity in body axes but remove linear acceleration.
                for record in raw:
                    R, _ = truth(float(record["time"])*1.e-9-1.)
                    record["raw_acc"] = np.rint(R.T @ [0., -1., 0.]/.000061).astype(np.int16)
                    record["acc"] = record["raw_acc"]*(.000061*9.80665)
            raw.tofile(dst)
        else:
            shutil.copyfile(src, dst)
    if case == "no_mount":
        meta["mount_calibrated"] = False
    if case in ("imu_drift", "tof_drift"):
        # One corrupt clock has a 1% rate error. Keep file and stream order
        # intact, so metadata validation alone cannot detect the bad pairing.
        for row in rows:
            if row["stream"] == case.split("_")[0]:
                row["source_ns"] += row["elapsed_ns"]//100
    index = b"".join((json.dumps(r, separators=(",", ":"))+"\n").encode() for r in rows)
    meta["index_sha256"] = hashlib.sha256(index).hexdigest()
    (dest/"frames.jsonl").write_bytes(index)
    write_json(dest/"session.json", meta)


def read_result(root, source):
    summary = json.loads((root/"slam.json").read_bytes())
    require(summary["session_sha256"] == digest(source/"session.json"), "Mismatched SLAM recording")
    output = {}
    for item in summary["variants"]:
        folder = root/item["mode"]
        path = folder/"poses.jsonl"
        require(item["poses_sha256"] == digest(path), "Changed pose file")
        frames = [json.loads(row) for row in path.read_bytes().splitlines()]
        require(len(frames) == summary["frames"], "Short trajectory")
        if item["mapping"]["vertices"]:
            require(digest(folder/"map.ply") == item["mapping"]["sha256"], "Changed map file")
        output[item["mode"]] = (item, frames)
    return output


def errors(frames, rgb):
    """Truth in the first RGB optical frame. No scale alignment, timestamp fit or loop correction."""
    R0, p0 = truth(rgb[0].source_ns*1.e-9-80.)
    values = []
    for frame, event in zip(frames, rgb):
        require(frame["elapsed_ns"] == event.elapsed_ns and frame["rgb_seq"] == event.seq, "Bad RGB association")
        if frame["state"] == "lost":
            require(frame["xyz_m"] is None and frame["orientation_wxyz"] is None, "Stale pose on loss")
            continue
        if frame["component"] != 1:
            continue
        R, p = truth(event.source_ns*1.e-9-80.)
        v = np.linalg.norm(frame["xyz_m"]-R0.T @ (p-p0))*1000
        angle = rotation_angle(rotation(frame["orientation_wxyz"]).T @ R0.T @ R)
        values.append((v, angle))
    if not values:
        return {}
    v, a = np.asarray(values).T
    return dict(frames=len(v), rmse_mm=float(np.sqrt(np.mean(v*v))),
                p95_mm=float(np.percentile(v, 95)), p95_deg=float(np.percentile(a, 95)),
                max_mm=float(v.max()), last_mm=float(v[-1]))


def rigid_metrics(frames, rgb):
    poses = [Pose(rotation(f["orientation_wxyz"]), np.asarray(f["xyz_m"]), f["segment"], f["method"],
                  f["inliers"], f["rms_px"], component=f["component"]) if f["segment"] else None for f in frames]
    times = np.array([e.source_ns-rgb[0].source_ns for e in rgb])*1.e-9
    return score(poses, times, [truth(e.source_ns*1.e-9-80.) for e in rgb])


def check_demo(source, result, out, stress):
    with Recording(source) as rec:
        rgb = rec.events["rgb"]
        require(rec.meta["simulated"] and len(rgb) == 480, "Use the complete 16-second demo")
        mount = rec.meta["chip_to_camera_wxyz"]
    baseline = read_result(result, source)
    report = dict(checks={}, baseline={}, stress={})
    out.mkdir(parents=True, exist_ok=False)

    def check(name, ok):
        report["checks"][name] = bool(ok)
        print(name, "PASS" if ok else "FAIL", flush=True)
        write_json(out/"checks.json", report)

    for mode, limit in (("vio", 3.), ("hybrid", 3.), ("gyro_depth", 5.), ("rgbd", 10.)):
        summary, frames = baseline[mode]
        vals = errors(frames, rgb)
        vals["rigid_metrics"] = rigid_metrics(frames, rgb)
        report["baseline"][mode] = vals
        check(mode+"_metric", len(frames) == len(rgb) and vals.get("frames", 0) >= 475 and vals["p95_mm"] < limit)
        check(mode+"_graph", summary["segments"] == summary["components"] == 1 and summary["loops"] >= 1)
        m = summary["mapping"]
        check(mode+"_map", m["vertices"] > 50 and m["kind"] == ("visual" if mode == "vio" else "native"))
    if stress:
        for case, selection in (("independent", "vio"), ("calibrated", "vio"), ("depth_off", "hybrid"),
                                ("blackout", "all"), ("imu_gap", "all"),
                                ("no_acceleration", "all"), ("depth_jump", "hybrid"),
                                ("depth_burst", "hybrid"), ("no_mount", "all"),
                                ("imu_drift", "all"), ("tof_drift", "all"), ("other_scene", "all")):
            dest = out/case
            perturb(source, dest, case)
            variant = run(dest, out/(case+"-results"), mode=selection, refine_clock=case == "imu_drift",
                          calibration=dest/"synthetic-rig.json" if case == "calibrated" else None)
            data = read_result(variant, dest)
            values = report["stress"][case] = {}
            for name, (meta, frames) in data.items():
                values[name] = dict(**errors(frames, rgb), located=meta["located"], segments=meta["segments"],
                                    components=meta["components"], reconnected=meta["relocalizations"],
                                    map_kind=meta["mapping"]["kind"])
            if case == "independent":
                check("no_tof_file_same_vio", data["vio"][1] == baseline["vio"][1])
                # Inject a fixed query error separately from the clock-rate
                # corruption below. This fixture has no ToF payload at all.
                rig = out/"synthetic-offset.json"
                write_json(rig, dict(format="cxwl-slam-rig-v1", camera_from_imu_wxyz=mount,
                                     imu_in_camera_m=[0., 0., 0.], offset_ms=33))
                fixed = run(dest, out/"independent-timing", mode="vio", calibration=rig, refine_clock=True)
                timing = json.loads((fixed/"slam.json").read_bytes())["timing"]
                report["clock_refinement"] = timing["clock_refinement"]
                check("offset_recovered_without_tof", abs(timing["alignment"]["offset_ms"]) <= 2
                      and timing["clock_refinement"]["reason"] == "accepted"
                      and json.loads(rig.read_bytes())["offset_ms"] == 33)
                fixed_frames = read_result(fixed, dest)["vio"][1]
                check("timing_restores_metric_track", errors(fixed_frames, rgb).get("p95_mm", 999.) < 3.
                      and (timing["alignment"]["offset_ms"] != 0 or fixed_frames == data["vio"][1]))
            elif case == "calibrated":
                check("rotated_chip_and_67_ms", values["vio"]["located"] >= 475
                      and values["vio"].get("p95_mm", 999) < 3. and values["vio"]["p95_deg"] < .3)
            elif case == "depth_off":
                check("all_depth_invalid", data["hybrid"][0]["mapping"]["kind"] == "visual"
                      and values["hybrid"].get("p95_mm", 999) < 3.)
            elif case == "blackout":
                for name, (meta, frames) in data.items():
                    blank = [f for f in frames if 6.e9 <= f["elapsed_ns"] < 7.e9]
                    check(name+"_no_stale_pose", len(blank) == 30 and all(f["state"] == "lost" for f in blank))
                    check(name+"_find_return", meta["segments"] >= 2 and meta["relocalizations"] > 0
                          and meta["components"] == 1 and values[name].get("p95_mm", 999) < 20.)
            elif case == "imu_gap":
                check("vio_respects_imu_break", all(f["state"] == "lost" for f in data["vio"][1]
                                                   if 6.1e9 < f["elapsed_ns"] < 6.9e9))
                check("depth_allows_fallback", values["hybrid"]["located"] == 480)
            elif case == "no_acceleration":
                check("no_false_metric_scale", not values["vio"]["located"])
                check("depth_restores_scale", values["hybrid"].get("p95_mm", 999) < 4.)
            elif case == "depth_jump":
                check("refuse_inconsistent_scale", data["hybrid"][0]["methods"].get("vio", 0) >= 475
                      and values["hybrid"].get("p95_mm", 999) < 3.)
                check("no_rejected_geometry", values["hybrid"]["map_kind"] == "visual")
                local = run(dest, out/(case+"-local"), mode="hybrid", strategy="local")
                local_map = read_result(local, dest)["hybrid"][0]["mapping"]
                check("local_no_rejected_geometry", local_map["kind"] == "visual")
            elif case == "depth_burst":
                mapping = data["hybrid"][0]["mapping"]
                summary = json.loads((variant/"slam.json").read_bytes())
                check("only_consistent_frames_mapped", 0 < mapping.get("contributing_frames", 0) <= 225
                      and mapping["kind"] == "native" and summary["timing"]["excluded_frames"] >= 15
                      and values["hybrid"].get("p95_mm", 999) < 3.)
            elif case == "imu_drift":
                timing = json.loads((variant/"slam.json").read_bytes())["timing"]
                check("fixed_offset_cannot_override_drift", timing["clock_refinement"]["applied_ms"] == 0)
                check("unstable_imu_excluded", timing["imu"]["reason"] == "unstable_clock"
                      and not values["vio"]["located"])
                check("unstable_imu_depth_unchanged", data["hybrid"][1] == baseline["rgbd"][1])
            elif case == "tof_drift":
                timing = json.loads((variant/"slam.json").read_bytes())["timing"]
                check("unstable_tof_excluded", timing["depth"]["reason"] == "unstable_clock"
                      and not values["rgbd"]["located"] and values["hybrid"]["map_kind"] == "visual")
                check("unstable_tof_vio_unchanged", data["vio"][1] == baseline["vio"][1])
            elif case == "other_scene":
                check("stationary_grid_no_false_scale", not any(f["segment"] for f in data["vio"][1]
                                                                if f["elapsed_ns"] >= 7.e9))
                for name in ("hybrid", "gyro_depth", "rgbd"):
                    meta, frames = data[name]
                    check(name+"_separate_maps", meta["relocalizations"] == 0 and meta["components"] == 2
                          and frames[-1]["component"] != frames[0]["component"] and frames[-1]["segment"] > 0)
            else:
                check("missing_rotation_no_vio", not values["vio"]["located"])
                check("fallback_without_mount", data["hybrid"][1] == data["rgbd"][1])
    return all(report["checks"].values())


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path)
    p.add_argument("result", type=Path)
    p.add_argument("--output", required=True, type=Path)
    p.add_argument("--stress", action="store_true")
    args = p.parse_args()
    raise SystemExit(0 if check_demo(args.source, args.result, args.output, args.stress) else 1)
