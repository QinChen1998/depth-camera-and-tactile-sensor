"""Local-only analysis of a completed workbench recording. No network or hardware calls."""
import argparse
import csv
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import sys
import uuid

os.environ.setdefault("OPENCV_IO_MAX_IMAGE_PIXELS", "4194304")
import cv2 as cv
import numpy as np

from streams import Recording, Calibration, rotation, quaternion, require
from geometry import features, estimate_edge, surfaces, complete_depth, held_out
from inertial import blend_rotation, stationary_bias, calibration, integrated_at, trajectory, closing_constraint, stabilised
from vision import Objects, Hands, Tags, Tracker, BONES, add_measurement
from models import DEFAULT


def progress(stage, index, total):
    print(stage, index, total, flush=True)


def save_json(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, allow_nan=False, indent=2), encoding="utf-8")


def save_image(path, image):
    ok, encoded = cv.imencode(path.suffix, image, [cv.IMWRITE_JPEG_QUALITY, 92] if path.suffix == ".jpg" else [])
    if not ok:
        raise OSError("Cannot encode "+str(path))
    path.write_bytes(encoded.tobytes())


def visual_tracks(recording, pairs, camera, times, progress=None):
    """Measure short RGB-D increments and separate longer calibration baselines."""
    rows, history, intervals = [], [], []
    first = None
    for i, (pair, time) in enumerate(zip(pairs, times)):
        bgr = recording.rgb(pair.video)
        gray = cv.cvtColor(bgr, cv.COLOR_BGR2GRAY)
        if gray.shape[1] != camera.width:
            gray = cv.resize(gray, (camera.width, camera.height), interpolation=cv.INTER_AREA)
        cells, xyz, _ = recording.points(pair.depth)
        uv = camera.project(xyz)
        ref = features(gray, camera, uv, xyz, pair.video.seq, time)
        if first is None:
            first = ref
        edge, base = None, -1
        if history and 0 < time-history[-1].time < .20:
            edge = estimate_edge(history[-1], gray, camera)
            if edge is not None:
                base = i-1
        if len(history)>=3 and .085 < time-history[-3].time < .32:
            longer = estimate_edge(history[-3], gray, camera)
            if longer is not None:
                intervals.append((history[-3].time, time, longer.rotation))
        rows.append(dict(edge=edge, base=base, time=time, features=len(ref.pixels)))
        history = history[-2:]+[ref]
        if progress and (i+1)%15 == 0:
            progress("tracking", i+1, len(pairs))
    last = estimate_edge(first, history[-1].image, camera) if len(rows)>30 else None
    return rows, intervals, last


def observe(recording, pairs):
    camera = Calibration(min(recording.width, 1152), min(recording.height, 648))
    # An affine clock with unit slope and a robust origin, followed by
    # visual-gyro delay estimation. No exposure timestamp is available.
    raw_t = np.array([(p.video.source_ns-pairs[0].video.source_ns)*1.e-9 for p in pairs])
    pseudo = np.array([p.time_s+.001*p.delta_ms for p in pairs])
    times = raw_t+np.median(pseudo-raw_t)
    jitter = float(1000*np.percentile(np.abs(times-pseudo), 95))
    rows, intervals, last = visual_tracks(recording, pairs, camera, times, progress)
    t, gyro, acc, spans = recording.imu(times[-1]+.5)
    fit = calibration(t, gyro, spans, intervals, recording.mount)
    fit["arrival_p95_ms"] = jitter
    fit["offset_definition"] = "IMU board time minus RGB decode time mapped by host arrivals"
    fit["hardware_synchronized"] = False
    prior = recording.mount
    mount = prior
    initial = recording.meta.get("initial_pose")
    if initial:
        bias = np.array(initial["gyro_bias_rad_s"], float)
        require(bias.shape == (3,) and np.linalg.norm(bias)<.20, "Invalid gyro bias")
        if prior is not None:
            bias = prior.T @ bias
    else:
        bias = stationary_bias(t, gyro, acc, spans)
    shift = 0
    if fit["accepted"]:
        shift = fit["offset_ms"]*.001
        if mount is None:
            mount = rotation(fit["chip_to_camera_wxyz"])
    if not fit["accepted"] or jitter>30:
        # Keep useful visual odometry, but never call it a synchronized result.
        mount = None
    imu = integrated_at(t, gyro, spans, times+shift, mount, bias)
    poses, fused = trajectory(rows, imu)
    adjusted, loop = closing_constraint(poses, rows, last)
    smooth = stabilised(adjusted, times)
    fit["used_for_fusion"] = bool(fused)
    fit["gyro_bias_chip_rad_s"] = None if bias is None else bias.tolist()
    quality = [row["edge"].rms for row in rows if row["edge"] is not None]
    return rows, poses, adjusted, smooth, dict(
        calibration=fit, inertial_edges=fused, tracked_edges=len(quality),
        segments=int(adjusted[-1][0]), closure=loop,
        reprojection_median_px=float(np.median(quality)) if quality else None)


def paint_overlay(image, items, camera):
    canvas = image.copy()
    colors = dict(hand=(90, 245, 148), object=(20, 195, 255), region=(248, 210, 81), tag=(128, 140, 252))
    for d in items:
        color = colors[d["kind"]]
        a, b, c, e = np.round(d["box"]).astype(int)
        cv.rectangle(canvas, (a, b), (c, e), color, 1, cv.LINE_AA)
        text = "%s %s" % (d["track_id"], d["label"])
        if d.get("tof_xyz_m"):
            text += "  %dmm" % round(1000*d["tof_xyz_m"][2])
        elif d["kind"] != "tag":
            text += "  2D"
        if d["kind"] == "region" and d["grasp"]:
            g = d["grasp"]
            p = np.array(g["surface_m"])
            start, contact = np.rint(camera.project(np.array([p-.06*np.array(g["approach"]), p]))).astype(int)
            cv.arrowedLine(canvas, tuple(start), tuple(contact), color, 2, cv.LINE_AA, tipLength=.25)
            cv.drawMarker(canvas, tuple(contact), color, cv.MARKER_CROSS, 18, 2, cv.LINE_AA)
        if d["kind"] == "hand":
            marks = np.round(d["landmarks_xy"]).astype(int)
            for i, j in BONES:
                cv.line(canvas, tuple(marks[i]), tuple(marks[j]), color, 2, cv.LINE_AA)
            for xy in marks:
                cv.circle(canvas, tuple(xy), 3, (240, 220, 255), -1, cv.LINE_AA)
        if d["kind"] == "tag":
            cv.drawFrameAxes(canvas, camera.K, camera.D, np.array(d["rvec"]), np.array(d["tag_xyz_m"]), .03)
        x, y = max(3, min(a, image.shape[1]-200)), max(20, b-5)
        for stroke, width in [((19, 25, 32), 4), (color, 1)]:
            cv.putText(canvas, text, (x, y), cv.FONT_HERSHEY_SIMPLEX, .55, stroke, width, cv.LINE_AA)
    return canvas


class Map:
    """A bounded, metric, single-segment map. Only native points enter the scan."""
    def __init__(self, cell_size=.008):
        self.cell_size = cell_size
        self.cells = {}
        self.full = False

    def add(self, xyz, colors, pose):
        _, rotation, translation = pose
        world = xyz @ rotation.T + translation
        keys = np.floor(world/self.cell_size).astype(np.int64)
        data = np.column_stack([world, colors, np.ones(len(xyz))])
        for key, vector in zip(keys, data):
            k = tuple(key)
            if k in self.cells:
                self.cells[k] += vector
            elif len(self.cells)<500000:
                self.cells[k] = vector.copy()
            else:
                self.full = True

    def save(self, path):
        samples = np.asarray([v for v in self.cells.values() if v[6]>=2])
        if not len(samples):
            return 0
        values = samples[:, :6]/samples[:, 6:7]
        points = np.empty(len(samples), dtype=[("xyz", "<f4", 3), ("rgb", "u1", 3)])
        points["xyz"] = values[:, :3]
        points["rgb"] = np.clip(np.rint(values[:, 3:]), 0, 255)
        header = ("ply\nformat binary_little_endian 1.0\ncomment RGB optical coordinates in metres\n"
                  "element vertex %d\nproperty float x\nproperty float y\nproperty float z\n"
                  "property uchar red\nproperty uchar green\nproperty uchar blue\nend_header\n" % len(samples))
        with path.open("wb") as out:
            out.write(header.encode("ascii"))
            out.write(points.tobytes())
        return len(points)


def submap(poses):
    counts = np.bincount([p[0] for p in poses])
    return int(np.argmax(counts))


def summary_stats(errors, total):
    return dict(held_out=total, estimated=len(errors),
                coverage=float(len(errors)/total) if total else 0.,
                median_abs_error_mm=float(np.median(errors)) if len(errors) else None,
                p95_abs_error_mm=float(np.percentile(errors, 95)) if len(errors) else None)


def detections(image, detector, hands, tags, camera, uv, xyz):
    items = []
    if detector:
        items += detector.detect(image)
    if hands:
        items += hands.detect(image)
    if tags:
        items += tags.detect(image, camera.K, camera.D)
    for d in items:
        add_measurement(d, uv, xyz)
    return items


def crop_profile(poses, smooth, camera, maps, source_size):
    """Find a common crop for all rotational warps. Limit strong corrections first."""
    w, h = camera.width, camera.height
    K = camera.K
    Ki = np.linalg.inv(K)
    corners = np.array([[0., 0.], [w-1., 0.], [0., h-1.], [w-1., h-1.]])
    centre = np.array([(w-1.)*.5, (h-1.)*.5])
    # Check the entire warped footprint, including undistortion at the edges.
    mask = ((maps[0]>0) & (maps[1]>0) & (maps[0]<source_size[0]-1) & (maps[1]<source_size[1]-1)).astype(np.uint8)
    mask = cv.erode(mask, np.ones((3, 3), np.uint8))
    zoom = 1.01
    reduced = 0
    for i, (_, source, _) in enumerate(poses):
        factor = 1.
        while True:
            target = blend_rotation(source, smooth[i], factor)
            reverse = K @ source.T @ target @ Ki
            required = zoom
            while required<=1.32:
                dst = (corners-centre)/required+centre
                src = cv.perspectiveTransform(dst[None], reverse)[0]
                if np.all(src>1) and np.all(src<[w-2, h-2]) and mask[src[:, 1].astype(int), src[:, 0].astype(int)].all():
                    break
                required += .01
            if required<=1.32 or factor<.001:
                smooth[i] = target
                zoom = max(zoom, required)
                reduced += int(factor<1.)
                break
            factor *= .75
    matrix = np.diag([zoom, zoom, 1.])
    matrix[:2, 2] = centre*(1.-zoom)
    return matrix, reduced


def run(args):
    cv.setNumThreads(4)
    cv.setRNGSeed(803)
    detector = Objects(args.models) if args.objects else None
    hands = Hands(args.models) if args.hands else None
    tags = Tags(args.tag_mm) if args.tag_mm is not None else None
    with Recording(args.source) as rec:
        # Keep at most one depth observation per RGB frame.
        by_seq = {}
        for p in rec.pairs(args.seconds):
            old = by_seq.get(p.video.seq)
            if not old or abs(p.delta_ms)<abs(old.delta_ms):
                by_seq[p.video.seq] = p
        pairs = list(by_seq.values())
        require(len(pairs)>=3, "Too few valid RGB and ToF pairs for motion analysis")
        name = "MotionLab_"+datetime.now().strftime("%Y%m%d_%H%M%S_")+uuid.uuid4().hex[:8]
        folder = (args.output or rec.path.parent)/name
        folder.mkdir(parents=True, exist_ok=False)
        for child in ("preview", "depth"):
            (folder/child).mkdir()
        print("folder", folder.resolve(), flush=True)
        rows, raw, poses, smooth, quality = observe(rec, pairs)
        map_segment = submap(poses)
        camera = rec.camera
        errors, n_truth = [], 0
        volume = Map()
        tracks, semantic = Tracker(), Tracker(max(.35, args.interval*1.6+.1))
        tested = labels = hands_seen = tag_seen = candidates = pending_count = 0
        schedule = -1
        render_width, render_height = 768, 432
        scaled = Calibration(render_width, render_height)
        maps = cv.initUndistortRectifyMap(camera.K, camera.D, np.eye(3), scaled.K,
                                          (render_width, render_height), cv.CV_32FC1)
        crop, reduced = crop_profile(poses, smooth, scaled, maps, (camera.width, camera.height))
        quality["stabilization"] = dict(zoom=float(crop[0, 0]), reduced_corrections=reduced)
        k_inv = np.linalg.inv(scaled.K)
        dense_frame = -1
        with (folder/"frames.jsonl").open("w", encoding="utf-8") as frame_file, \
             (folder/"trajectory.csv").open("w", encoding="utf-8", newline="") as trajectory_file:
            table = csv.writer(trajectory_file)
            table.writerow(["index", "elapsed_ns", "rgb_seq", "tof_seq", "arrival_delta_ms",
                            "segment", "tracked", "inliers", "rms_px", "x_m", "y_m", "z_m",
                            "qw", "qx", "qy", "qz", "uncorrected_x_m", "uncorrected_y_m", "uncorrected_z_m"])
            for i, (pair, row, pose) in enumerate(zip(pairs, rows, poses)):
                bgr = rec.rgb(pair.video)
                cells, xyz, uv = rec.points(pair.depth)
                segment, R, trans = pose
                edge = row["edge"]
                tracked = i>0 and segment == poses[i-1][0]
                when = pair.depth.elapsed_ns*1.e-9
                if not tracked:
                    tracks, semantic = Tracker(), Tracker(max(.35, args.interval*1.6+.1))
                plane, regions = surfaces(cells, xyz, uv)
                tracks.update(regions, when)
                candidates += sum(item["grasp"] is not None for item in regions)
                detected, pending = [], []
                infer = when >= schedule and bool(detector or hands or tags)
                if infer:
                    tested += 1
                    schedule = when+args.interval-.00001
                    detected = detections(bgr, detector, hands, tags, camera, uv, xyz)
                    semantic.update(detected, when)
                    pending = [d for d in detected if d["kind"]=="object" and d["consecutive"]<2]
                    pending_count += len(pending)
                    detected = [d for d in detected if d["kind"]!="object" or d["consecutive"]>=2]
                    labels += sum(d["kind"]=="object" for d in detected)
                    hands_seen += sum(d["kind"]=="hand" for d in detected)
                    tag_seen += sum(d["kind"]=="tag" for d in detected)
                if segment == map_segment:
                    px, py = uv.astype(int).T
                    volume.add(xyz, bgr[py, px, ::-1], pose)
                if i==0 or segment!=poses[i-1][0] or when-pairs[dense_frame].depth.elapsed_ns*1.e-9>=.99:
                    dense_frame = i
                    dense, mask = complete_depth(uv, xyz, camera)
                    save_image(folder/"depth"/("%06d.png" % i), dense)
                    save_image(folder/"depth"/("%06d-mask.png" % i), mask)
                    err, n = held_out(uv, xyz, camera.width)
                    errors.extend(err)
                    n_truth += n
                # Both panels use optical axes. Only the right one is rectified and stabilised.
                marked = paint_overlay(bgr, regions+detected, camera)
                marked = cv.resize(marked, (render_width, render_height), interpolation=cv.INTER_AREA)
                rectified = cv.remap(bgr, *maps, cv.INTER_LINEAR)
                H = crop @ scaled.K @ smooth[i].T @ R @ k_inv
                stable = cv.warpPerspective(rectified, H, (render_width, render_height))
                save_image(folder/"preview"/("%06d.jpg" % i), np.hstack([marked, stable]))
                orientation = quaternion(R)
                rms = edge.rms if tracked else None
                count = edge.count if tracked else 0
                table.writerow([i, pair.depth.elapsed_ns, pair.video.seq, pair.depth.seq, pair.delta_ms,
                                segment, int(tracked), count, rms, *trans, *orientation, *raw[i][2]])
                entry = dict(index=i, elapsed_ns=pair.depth.elapsed_ns, rgb_seq=pair.video.seq,
                             tof_seq=pair.depth.seq, arrival_delta_ms=pair.delta_ms,
                             xyz_m=trans.tolist(), orientation_wxyz=orientation,
                             stabilised_wxyz=quaternion(smooth[i]), segment=segment,
                             tracked=tracked, features=row["features"], inliers=count, rms_px=rms,
                             depth_keyframe=dense_frame, plane=plane, regions=regions,
                             evaluated=infer, detections=detected, unconfirmed=pending)
                frame_file.write(json.dumps(entry, allow_nan=False, separators=(",", ":"))+"\n")
                if (i+1)%10==0:
                    progress("render", i+1, len(rows))
        vertices = volume.save(folder/"map.ply")
        summary = dict(format="cxwl-motion-lab", schema=1, status="complete",
                       session_sha256=hashlib.sha256((rec.path/"session.json").read_bytes()).hexdigest(),
                       source_simulated=rec.meta["simulated"], source_gaps=rec.meta["status"]=="gaps",
                       frames=len(rows), frame_convention="unmirrored right-down-forward RGB optical, metres",
                       reference_geometry="SDK RgbdOverlay 48x32", hardware_synchronized=False,
                       mapping=dict(segment=map_segment, vertices=vertices, voxel_mm=volume.cell_size*1000,
                                    clipped=volume.full, measured_cells_only=True),
                       detection=dict(objects=args.objects, hands=args.hands, tag_edge_mm=args.tag_mm,
                                      tested_frames=tested, objects_seen=labels, hands_seen=hands_seen, unconfirmed=pending_count,
                                      tags_seen=tag_seen, grasp_candidates=candidates),
                       completion=summary_stats(errors, n_truth), **quality)
        save_json(folder/"analysis.json", summary)
        print("complete", len(rows), vertices, flush=True)
        return folder


def arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Recording directory or session.json")
    parser.add_argument("--output", type=Path, help="Parent of a new analysis folder")
    parser.add_argument("--seconds", type=float, help="Limit the analysis to the first N seconds")
    parser.add_argument("--hands", action="store_true", help="Run the two OpenCV MediaPipe hand models")
    parser.add_argument("--objects", action="store_true", help="Run OpenCV Zoo YOLOX-s")
    parser.add_argument("--models", type=Path, default=DEFAULT)
    parser.add_argument("--tag-mm", type=float, help="Black edge of an AprilTag 36h11 square, in mm")
    parser.add_argument("--interval", type=float, default=.18, help="Detection interval in seconds, zero for every pair")
    args = parser.parse_args()
    if not 0 <= args.interval <= 10 or (args.seconds is not None and not 0 < args.seconds < 1.e6):
        parser.error("Bad interval or duration")
    return args


if __name__ == "__main__":
    try:
        run(arguments())
    except (OSError, ValueError, cv.error, KeyError, IndexError, TypeError, np.linalg.LinAlgError) as err:
        print("Analysis failed:", err, file=sys.stderr)
        sys.exit(1)
