"""Offline stress fixtures with a textureless view and a moving foreground.

Only accepts the 16-second generated workbench demo. Computes distances to the
simulator after SLAM, never exposing poses or event labels to the estimator.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil

import cv2 as cv
import numpy as np

from check_slam import errors, read_result
from slam import run, write_json
from streams import Recording, require


GAPS = ((5., 5.5), (10., 10.6))
SWEEP = (5.5, 8.5)


def palm(width, height, seconds):
    """A moving silhouette in optical pixels, including the wrist and fingers."""
    u = (seconds-SWEEP[0])/(SWEEP[1]-SWEEP[0])
    cx = int(round(width*(-.28+1.56*u)))
    cy = int(round(height*(.63+.07*np.cos(3*np.pi*u))))
    mask = np.zeros((height, width), np.uint8)
    cv.ellipse(mask, (cx, cy), (round(.18*width), round(.34*height)), 0., 0., 360., 1, -1)
    for x, y in ((-.134, -.35), (-.047, -.52), (.042, -.55), (.128, -.47)):
        dx = round(x*width)
        cv.line(mask, (cx+dx, cy), (cx+dx, cy+round(y*height)), 1, round(.071*width))
    cv.line(mask, (cx, cy), (cx+round(.23*width), cy-round(.19*height)), 1, round(.086*width))
    cv.line(mask, (cx, cy), (cx-round(.055*width), height), 1, round(.25*width))
    return mask


def foreground(raw, camera, mask):
    """Intersect each eligible ToF ray with a nearer plane before projection.

    A valid foreground return is deliberately retained. Suppressing measurements
    in advance would give the method an unrealistic advantage.
    """
    data = bytearray(raw)
    n = 48*32
    valid = np.frombuffer(data, "u1", n, n*5)
    radial = np.frombuffer(data, "<f4", n)
    grid = np.frombuffer(data, "<f4", 3*n, n*6).reshape(-1, 3)
    cells = np.flatnonzero((valid == 1) & (grid[:, 2] > .35))
    z = (grid[cells] @ camera.R.T)[:, 2]
    near = grid[cells]*((.23-camera.t[2])/z)[:, None]
    uv = camera.project(near @ camera.R.T+camera.t)
    x, y = np.rint(uv).astype(int).T
    inside = (x >= 0) & (x < camera.width) & (y >= 0) & (y < camera.height)
    covered = np.flatnonzero(inside)
    idx = covered[mask[y[covered], x[covered]] > 0]
    grid[cells[idx]] = near[idx]
    radial[cells[idx]] = np.linalg.norm(near[idx], axis=1)
    return data, len(idx)


def create(source, folder, case):
    require(case in ("blank", "hand"), "Unknown perturbation")
    with Recording(source) as rec:
        header = rec.meta
        require(header["simulated"] and header["rgb_encoding"] == "jpeg95"
                and header["rgb_count"] == 480 and header["tof_count"] == 240,
                "Expected the 480-frame simulated recording")
        folder.mkdir(parents=True, exist_ok=False)
        rows = [json.loads(row) for row in (rec.path/"frames.jsonl").read_bytes().splitlines()]
        shutil.copyfile(rec.path/"imu.bin", folder/"imu.bin")
        white = cv.imencode(".jpg", np.full((rec.height, rec.width), 246, np.uint8))[1].tobytes()
        peak, cells, modified = 0., 0, 0
        with (folder/"rgb.bin").open("wb") as images, (folder/"tof.bin").open("wb") as depths:
            for row in rows:
                kind = row["stream"]
                if kind == "imu":
                    continue
                data = rec.files[kind].read(row["bytes"])
                t = row["elapsed_ns"]*1.e-9
                if case == "blank" and kind == "rgb" and any(lo <= t < hi for lo, hi in GAPS):
                    data = white
                    modified += 1
                if case == "hand" and SWEEP[0] <= t < SWEEP[1]:
                    mask = palm(rec.width, rec.height, t)
                    if kind == "tof":
                        data, count = foreground(data, rec.camera, mask)
                        cells += count
                    elif mask.any():
                        peak = max(peak, float(mask.mean()))
                        bgr = cv.imdecode(np.frombuffer(data, np.uint8), cv.IMREAD_COLOR)
                        bgr[cv.flip(mask, 1) > 0] = (103, 147, 192)
                        data = cv.imencode(".jpg", bgr, [cv.IMWRITE_JPEG_QUALITY, 95])[1].tobytes()
                        modified += 1
                output = images if kind == "rgb" else depths
                row.update(offset=output.tell(), bytes=len(data))
                output.write(data)
        index = b"".join((json.dumps(row, separators=(",", ":"))+"\n").encode() for row in rows)
        (folder/"frames.jsonl").write_bytes(index)
        write_json(folder/"session.json", dict(header, index_sha256=hashlib.sha256(index).hexdigest()))
        return dict(modified_rgb=modified, peak_occluded_fraction=peak, foreground_returns=cells)


def recovery(frames, links, interval, limit):
    """Separate offline assignment of a pose and the later matching observation."""
    start, stop = interval
    seconds = np.array([f["elapsed_ns"] for f in frames])*1.e-9
    lost = np.array([f["state"] == "lost" for f in frames])
    region = (seconds >= start) & (seconds < stop)
    before = np.flatnonzero((seconds < start) & ~lost)
    after = np.flatnonzero((seconds >= stop) & (seconds < limit) & ~lost)
    result = dict(blank_frames=int(region.sum()), stale=int(np.sum(region & ~lost)),
                  first_pose_after_s=None, confirmed_after_s=None, same_map=False)
    if not len(before) or not len(after):
        return result
    a, b = frames[before[-1]], frames[after[0]]
    result.update(first_pose_after_s=float(seconds[after[0]]-stop),
                  same_map=a["component"] == b["component"] and a["segment"] != b["segment"])
    for link in links:
        i, j = link["first"], link["last"]
        if (link["kind"] == "relocalization" and seconds[i] < start and stop <= seconds[j] < limit
                and frames[j]["segment"] == b["segment"]):
            confirmed = max(j, link["confirmed_by"][1])
            result["confirmed_after_s"] = float(seconds[confirmed]-stop)
            break
    return result


def near_vertices(path):
    """Only for this fixture. The nearest static surface is beyond 0.45 m."""
    raw = path.read_bytes().split(b"end_header\n", 1)[1]
    points = np.frombuffer(raw, dtype=[("xyz", "<f4", 3), ("rgb", "u1", 3)])
    return int(np.sum(points["xyz"][:, 2] < .45))


def analyze(folder, variant, case):
    with Recording(folder) as rec:
        rgb = rec.events["rgb"]
    outcomes, checks = {}, {}
    for name, (meta, frames) in read_result(variant, folder).items():
        values = outcomes[name] = {key: meta[key] for key in
                                   ("located", "components", "segments", "relocalizations", "longest_loss_frames")}
        values.update(errors(frames, rgb))
        values["uninterrupted"] = meta["segments"] == 1 and meta["located"] == len(frames)
        links = json.loads((variant/name/"links.json").read_bytes())["constraints"]
        checks[name+"_single_map"] = meta["components"] == 1
        if case == "blank":
            returns = [recovery(frames, links, gap, limit) for gap, limit in zip(GAPS, [GAPS[1][0], 16.])]
            values["returns"] = returns
            checks[name+"_no_stale"] = sum(r["blank_frames"] for r in returns) == 33 and not any(
                r["stale"] for r in returns)
            checks[name+"_returns"] = all(r["same_map"] and r["confirmed_after_s"] is not None for r in returns)
            checks[name+"_metric"] = values.get("p95_mm", 999.) < 20.
        else:
            values["recovery_times_s"] = [frames[link["last"]]["elapsed_ns"]*1.e-9
                                           for link in links if link["kind"] == "relocalization"]
            if name in ("vio", "hybrid"):
                checks[name+"_coverage"] = meta["located"] >= 475 and meta["longest_loss_frames"] <= 5
            else:
                # Withhold the depth-only methods if the foreground dominates
                # the ToF field. Demand complete recovery outside that sweep.
                checks[name+"_bounded_loss"] = (meta["longest_loss_frames"] <= 30
                    and all(f["segment"] or SWEEP[0] <= f["elapsed_ns"]*1.e-9 < SWEEP[1] for f in frames))
            checks[name+"_peak_error"] = values.get("max_mm", 999.) < 20.
            if name != "vio":
                values["near_vertices"] = near_vertices(variant/name/"map.ply")
                checks[name+"_no_foreground_map"] = values["near_vertices"] == 0
    return outcomes, checks


def validate(source, output):
    output.mkdir(parents=True, exist_ok=False)
    report = {}
    for case in ("blank", "hand"):
        folder = output/case
        fixture = create(source, folder, case)
        variant = run(folder, output/(case+"-results"))
        values, checks = analyze(folder, variant, case)
        report[case] = dict(fixture=fixture, results=values, checks=checks)
        if case == "hand":
            raw = run(folder, output/"hand-raw", raw_depth=True)
            reference, _ = analyze(folder, raw, case)
            report[case]["without_suppression"] = reference
            timing = json.loads((variant/"slam.json").read_bytes())["timing"]
            report[case]["filter"] = timing["foreground"]
            checks["raw_foreground_visible"] = reference["hybrid"]["near_vertices"] > 100
            checks["vio_unchanged"] = (raw/"vio/poses.jsonl").read_bytes() == (variant/"vio/poses.jsonl").read_bytes()
        write_json(output/"checks.json", report)
        for name, ok in checks.items():
            print(case, name, "PASS" if ok else "FAIL", flush=True)
    return all(all(c["checks"].values()) for c in report.values())


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("source", type=Path)
    cli.add_argument("--output", required=True, type=Path)
    args = cli.parse_args()
    raise SystemExit(0 if validate(args.source, args.output) else 1)
