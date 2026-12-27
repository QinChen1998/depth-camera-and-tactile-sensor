"""Offline-only visual-inertial SLAM comparison for workbench recordings."""
import argparse
from collections import Counter
import csv
from datetime import datetime
from functools import partial
import hashlib
import json
import os
from pathlib import Path
import sys
import uuid

os.environ.setdefault("OPENCV_IO_MAX_IMAGE_PIXELS", "4194304")
import cv2 as cv
import numpy as np

from streams import Calibration, Recording, quaternion, require
from mapping import Map
from slam_depth import DepthOdometry, associate, foreground_filter, hybrid
from slam_graph import Archive, solve_graph
from slam_imu import clock, integrate, profile
from slam_vio import Tracks, trajectory, windows
from slam_bias import bootstrap, refine
from slam_clock import check as check_clock
from slam_local import connections, local_windows, merge, scale_graph
from slam_resection import continue_tracks


MODES = ("hybrid", "vio", "gyro_depth", "rgbd")
STRATEGIES = ("auto", "long", "local")
MAX_FRAMES = 5400  # offline feature history and graph memory bound


def progress(name, i, n):
    print(name, i, n, flush=True)


def write_json(path, data):
    path.write_text(json.dumps(data, allow_nan=False, indent=2, ensure_ascii=False), encoding="utf-8")


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


class Input:
    def __init__(self, rec, seconds, modes, cfg, raw_depth=False):
        self.rec = rec
        self.video = [e for e in rec.events["rgb"] if not seconds or e.elapsed_ns <= seconds*1.e9]
        n = len(self.video)
        require(3 <= n <= MAX_FRAMES, "Need 3 to 5400 RGB frames. Use --seconds to limit a long recording.")
        self.camera = Calibration(min(rec.width, 1152), min(rec.height, 648))
        self.times = np.array([e.source_ns-self.video[0].source_ns for e in self.video])*1.e-9
        gaps = np.diff([e.seq for e in self.video]) != 1
        self.cuts = np.r_[True, gaps | (np.diff(self.times) <= 0) | (np.diff(self.times) > .15)]
        self.info = dict(rgb_breaks=int(self.cuts.sum())-1)
        self.imu = None
        self.pairs = [None]*n
        self.foreground = {}
        if any(m != "rgbd" for m in modes):
            self.query, base, info = clock(rec, self.video, cfg)
            self.reintegrate = partial(integrate, rec, frames=self.query, origin=base, cfg=cfg,
                                       seconds=seconds, gray_at=self.gray,
                                       clock_rejection=info.get("reason"))
            self.imu = self.reintegrate()
            self.info.update(imu=self.imu.info, alignment=info)
        if any(m != "vio" for m in modes):
            self.pairs, self.info["depth"] = associate(rec, self.video)
            if not raw_depth:
                self.foreground, self.info["foreground"] = foreground_filter(rec, self.pairs, self.times, self.cuts)

    def query_at(self, offset_ms):
        # Rebuild from integer timestamps so equal effective offsets produce
        # identical integrations, regardless of the supplied initial offset.
        return clock(self.rec, self.video, {"offset_ms": offset_ms})[0]

    def bgr(self, i):
        image = self.rec.rgb(self.video[i])
        if image.shape[1] != self.camera.width:
            image = cv.resize(image, (self.camera.width, self.camera.height), interpolation=cv.INTER_AREA)
        return image

    def gray(self, i):
        return cv.cvtColor(self.bgr(i), cv.COLOR_BGR2GRAY)

    def depth(self, i):
        if self.pairs[i] is None or (i in self.foreground and self.foreground[i] is None):
            return None
        cells, xyz, _ = self.rec.points(self.pairs[i])
        if i in self.foreground:
            xyz = xyz[~self.foreground[i][cells]]
        uv = self.camera.project(xyz)
        valid = ((uv >= 0).all(1) & (uv[:, 0] < self.camera.width) & (uv[:, 1] < self.camera.height))
        return xyz[valid], uv[valid]


def visual_solution(source, tracks, strategy, diagnostics):
    """Choose the visual solver independently of ToF, including in all-mode runs."""
    require(strategy in STRATEGIES, "Unknown inertial strategy")
    t, imu, camera, cuts = source.query, source.imu, source.camera, source.cuts
    n = len(t)
    initial, rejected, path = [], [], [None]*n
    if strategy != "local":
        initial, rejected = windows(tracks, t, imu, camera, cuts)
        path = trajectory(n, tracks, initial)
    # A visual fit with no observable scale cannot count as a located frame.
    old_count = sum(p is not None for p in path)
    valid = int(np.count_nonzero(imu.span))
    source.info["strategy"] = "long"
    if strategy == "long" or not valid or (strategy == "auto" and old_count >= .85*valid):
        return path, initial, rejected, None
    # Use the held-out epipolar fit solely for the local visual reconstruction.
    # The separate gyro-assisted depth baseline retains the original bias.
    delta, check = refine(tracks, t, imu, cuts)
    diagnostics["bias_refinement"] = check
    if delta is not None and hasattr(source, "reintegrate"):
        imu = source.reintegrate(bias_correction=delta)
    fitted, failed = local_windows(tracks, t, imu, camera, cuts)
    graph = connections(fitted, imu)
    scales = scale_graph(fitted, graph)
    local = merge(fitted, tracks, t, imu, cuts, camera, scales, graph[0])
    extended = continue_tracks(local, tracks, t, imu, cuts, camera)
    new_count = sum(p is not None for p in local)
    diagnostics["local"] = dict(direct_windows=len(fitted), scale_links=len(graph[1]),
                                scaled_windows=len(scales), located=new_count,
                                long_located=old_count if strategy == "auto" else None,
                                calibrated_imu=imu.info, resection_frames=extended)
    if strategy == "auto" and (new_count < old_count or (new_count == old_count and initial)):
        return path, initial, rejected, None
    source.info["strategy"] = "local"
    source.info["resection_frames"] = len(extended)
    for i, value in scales.items():
        fitted[i].fit["connected_scale_m"] = value

    def anchored(constraints):
        connected = scale_graph(fitted, graph, constraints)
        path = merge(fitted, tracks, t, imu, cuts, camera, connected, graph[0], depth=True)
        diagnostics["local"]["depth_resection_frames"] = continue_tracks(path, tracks, t, imu, cuts, camera)
        return path

    return local, fitted, failed, anchored


def _observe(source, tracker, i, gray, imu):
    same = i and imu.span[i] and imu.span[i] == imu.span[i-1]
    relative = imu.R[i-1].T @ imu.R[i] if same else None
    return tracker.observe(gray, imu.rate[i], source.cuts[i], relative)


def _motion_start(source, diagnostics):
    """Use a separate provisional pass. Never reuse zero-bias poses or tracks."""
    if (source.imu is None or source.imu.info.get("reason") != "no_gyro_bias"
            or source.query[-1]-source.query[0] < 10. or not hasattr(source, "reintegrate")):
        return
    initial = source.reintegrate(initial_camera_bias=np.zeros(3))
    if not initial.span.any():
        return
    n = int(np.searchsorted(source.query, source.query[0]+30., side="right"))
    tracker = Tracks(source.camera, source.info["alignment"]["readout_ms"])
    tracks = []
    for i in range(n):
        tracks.append(_observe(source, tracker, i, source.gray(i), initial))
        if i % 24 == 0:
            progress("initializing", i+1, n)
    value, diagnostics["motion_initialization"] = bootstrap(tracks, source.query[:n], initial, source.cuts[:n])
    if value is not None:
        source.reintegrate = partial(source.reintegrate, initial_camera_bias=value)
        source.imu = source.reintegrate()
        source.info["imu"] = source.imu.info


def _refine_clock(source):
    """Keep the measured rig unchanged. A new IMU integration is local to this run."""
    report = check_clock(source, progress)
    report["applied_ms"] = 0
    if report["reason"] != "accepted":
        return report
    delta = report["proposal_ms"]
    timing = source.info["alignment"]
    if abs(timing["offset_ms"]+delta) > 500.:
        return dict(report, reason="effective_offset_out_of_range")
    query = source.query_at(timing["offset_ms"]+delta)
    shifted = partial(source.reintegrate, frames=query)
    imu = shifted()
    if np.count_nonzero(imu.span) < .95*np.count_nonzero(source.imu.span):
        return dict(report, reason="lost_imu_coverage")
    source.query, source.reintegrate, source.imu = query, shifted, imu
    source.info["imu"] = imu.info
    timing.update(original_offset_ms=timing["offset_ms"], offset_ms=timing["offset_ms"]+delta)
    return dict(report, applied_ms=delta)


def frontends(source, modes, strategy="auto", static_only=False, refine_clock=False):
    n = len(source.video)
    paths, diagnostics, suppressed = {}, {}, set()
    if not static_only:
        _motion_start(source, diagnostics)
    if refine_clock and source.imu is not None:
        report = _refine_clock(source)
        diagnostics["clock_refinement"] = report
        source.info["clock_refinement"] = dict(reason=report["reason"], applied_ms=report["applied_ms"])
    camera, imu = source.camera, source.imu
    depth = DepthOdometry(camera, imu) if any(m != "vio" for m in modes) else None
    tracker = None
    if "hybrid" in modes or "vio" in modes:
        tracker = Tracks(camera, source.info["alignment"]["readout_ms"])
    tracks = []
    for i, event in enumerate(source.video):
        gray = source.gray(i)
        if tracker:
            tracks.append(_observe(source, tracker, i, gray, imu))
        if depth:
            # Keep stochastic correspondences repeatable for comparisons.
            cv.setRNGSeed(800+i)
            depth.observe(i, gray, source.times[i], event.seq, source.cuts[i],
                          tracks[-1] if tracker else None, source.depth(i))
        if i % 12 == 0 or i+1 == n:
            progress("tracking", i+1, n)
    if depth:
        paths.update(rgbd=depth.rgbd, gyro_depth=depth.aided)
        diagnostics["gyro_rejections"] = depth.rejected
        diagnostics["gyro_seeded_edges"] = depth.seeded
        diagnostics["gyro_rescued_edges"] = depth.rescued
    if tracker:
        paths["vio"], fitted, rejected, local_solver = visual_solution(source, tracks, strategy, diagnostics)
        anchors = {}
        if "hybrid" in modes:
            paths["hybrid"], anchors, suppressed = hybrid(tracks, fitted, paths["vio"], depth, local_solver, diagnostics)
            source.info["scale_agreement"] = diagnostics["scale_agreement"]
        diagnostics["windows"] = [dict(first=w.start, last=w.stop-1, landmarks=len(w.points),
                                       inertial=w.fit, depth=anchors.get(w.start)) for w in fitted]
        diagnostics["rejected"] = rejected
        source.info.update(windows=len(fitted), metric_windows=sum("scale_m" in w.fit for w in fitted),
                           depth_anchors=sum("scale_m" in v for v in anchors.values()),
                           excluded_frames=len(suppressed),
                           conflicts=sum(v["reason"] == "scale_conflict" for v in anchors.values()))
    return {m: paths[m] for m in modes}, diagnostics, suppressed


def map_points(source, path, keys, component, skip, folder, mode):
    """Only one connected map per export. Never mix triangulated landmarks
    with measured ToF or fill an invalid frame with a previously seen cloud.
    """
    for measured in ([False] if mode == "vio" else [True, False] if mode == "hybrid" else [True]):
        volume = Map()
        contributing = 0
        for i in (range(len(path)) if measured else keys):
            pose = path[i]
            if not pose or pose.component != component or (measured and i in skip):
                continue
            if measured:
                depth = source.depth(i)
                if depth is None:
                    continue
                xyz, uv = depth
            elif pose.landmarks is not None and pose.method in ("vio", "tof_scale"):
                uv, xyz = pose.landmarks
            else:
                continue
            if not len(uv):
                continue
            x, y = uv.astype(int).T
            volume.add(xyz, source.bgr(i)[y, x, ::-1], (component, pose.R, pose.p))
            contributing += 1
        ply = folder/"map.ply"
        vertices = volume.save(ply)
        if vertices:
            return dict(kind="native" if measured else "visual", vertices=vertices, component=component,
                        contributing_frames=contributing, voxel_mm=volume.cell_size*1000,
                        clipped=volume.full, sha256=digest(ply))
    return dict(kind="none", vertices=0, component=component)


def save_path(folder, mode, source, original, path, keys, links, tested, skip):
    folder.mkdir()
    labels = {link["last"]: link["kind"] for link in links}
    counts = Counter(x.component for x in path if x is not None)
    main = counts.most_common(1)[0][0] if counts else 0
    mapping = map_points(source, path, keys, main, skip, folder, mode)
    length, lost, longest = 0., 0, 0
    h = hashlib.sha256()
    with (folder/"poses.jsonl").open("wb") as poses, \
         (folder/"trajectory.csv").open("w", newline="", encoding="utf-8") as table:
        writer = csv.writer(table)
        writer.writerow(["index", "elapsed_ns", "rgb_seq", "tof_seq", "state", "method", "segment",
                         "component", "inliers", "rms_px", "x_m", "y_m", "z_m", "qw", "qx", "qy", "qz",
                         "local_x_m", "local_y_m", "local_z_m"])
        for i, (frame, pose) in enumerate(zip(source.video, path)):
            pair = source.pairs[i] if mode != "vio" else None
            ts = frame.elapsed_ns
            row = dict(index=i, elapsed_ns=ts, rgb_seq=frame.seq, tof_seq=pair.seq if pair else None,
                       state="lost", method="none", segment=0, component=0, inliers=0, rms_px=None,
                       xyz_m=None, orientation_wxyz=None)
            if pose is not None:
                prev = path[i-1] if i else None
                tracked = prev is not None and pose.segment == prev.segment
                if tracked and pose.component == main:
                    length += np.linalg.norm(pose.p-prev.p)
                row.update(state=labels.get(i, "tracked" if tracked else "start"), method=pose.method,
                           segment=pose.segment, component=pose.component, inliers=pose.inliers,
                           rms_px=pose.rms, xyz_m=pose.p.tolist(), orientation_wxyz=quaternion(pose.R))
                lost = 0
            else:
                lost += 1
                longest = max(longest, lost)
            line = (json.dumps(row, allow_nan=False, separators=(",", ":"))+"\n").encode()
            h.update(line)
            poses.write(line)
            writer.writerow([i, ts, frame.seq, row["tof_seq"], row["state"], row["method"], row["segment"],
                             row["component"], row["inliers"], row["rms_px"], *(row["xyz_m"] or [None]*3),
                             *(row["orientation_wxyz"] or [None]*4),
                             *(original[i].p if pose else [None]*3)])
    used = sum(counts.values())
    write_json(folder/"links.json", dict(keyframes=keys, constraints=links))
    return dict(mode=mode, poses_sha256=h.hexdigest(), coverage=used/len(path), located=used,
                segments=len({p.segment for p in path if p}), components=len(counts), longest_loss_frames=longest,
                main_component=main, main_path_m=float(length), keyframes=len(keys), tested_links=tested,
                loops=sum(e["kind"] == "loop" for e in links),
                relocalizations=sum(e["kind"] == "relocalization" for e in links),
                methods=dict(Counter(p.method for p in path if p)), mapping=mapping)


def run(recording, output=None, mode="all", seconds=None, calibration=None, close=True, strategy="auto",
        static_only=False, raw_depth=False, refine_clock=False):
    require(mode == "all" or mode in MODES, "Unknown SLAM mode")
    require(seconds is None or 0 < seconds < 1.e6, "Bad duration")
    cv.setNumThreads(4)
    cv.setRNGSeed(807)
    modes = MODES if mode == "all" else (mode,)
    rig = profile(calibration)
    with Recording(recording, use_depth=mode != "vio") as rec:
        source = Input(rec, seconds, modes, rig, raw_depth=raw_depth)
        name = "Slam_"+datetime.now().strftime("%Y%m%d_%H%M%S_")+uuid.uuid4().hex[:8]
        folder = (Path(output) if output else rec.path.parent)/name
        folder.mkdir(parents=True, exist_ok=False)
        print("folder", folder.resolve(), flush=True)
        paths, diagnostics, suppressed = frontends(source, modes, strategy, static_only, refine_clock)
        write_json(folder/"diagnostics.json", diagnostics)
        archive = Archive(source.gray, source.camera, source.imu, source.cuts)
        results = []
        for i, method in enumerate(modes):
            progress("mapping", i+1, len(modes))
            poses = paths[method]
            final, keys, links, tested = solve_graph(poses, source.times, archive, close)
            results.append(save_path(folder/method, method, source, poses, final, keys, links, tested,
                                     suppressed if method == "hybrid" else set()))
        summary = dict(format="cxwl-motion-slam", schema=1, status="complete", session_sha256=rec.session_sha256,
                       source_simulated=rec.meta["simulated"], source_gaps=rec.meta["status"] == "gaps",
                       hardware_synchronized=False, loop_detection=close, frames=len(source.video),
                       coordinates="RGB optical right/down/forward to component, metres",
                       timing=source.info, rig=rig or None, variants=results)
        # A stopped worker never publishes a loadable partial manifest.
        write_json(folder/"slam.tmp", summary)
        (folder/"slam.tmp").replace(folder/"slam.json")
        print("complete", len(source.video), len(results), flush=True)
        return folder


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--mode", choices=("all",)+MODES, default="all")
    parser.add_argument("--strategy", choices=STRATEGIES, default="auto")
    parser.add_argument("--static-only", action="store_true", help="Disable motion-based gyro initialization")
    parser.add_argument("--refine-clock", action="store_true", help="Check and refine the IMU offset for this run only")
    parser.add_argument("--raw-depth", action="store_true", help="Disable temporary foreground suppression")
    parser.add_argument("--calibration", type=Path, help="Optional measured cxwl-slam-rig-v1 JSON")
    parser.add_argument("--seconds", type=float, help="Only process the first N seconds")
    parser.add_argument("--no-loops", action="store_false", dest="close", help="Diagnostic odometry without graph corrections")
    try:
        run(**vars(parser.parse_args()))
    except (OSError, ValueError, cv.error, KeyError, IndexError, TypeError, OverflowError, np.linalg.LinAlgError) as err:
        print("SLAM failed:", err, file=sys.stderr)
        sys.exit(1)
