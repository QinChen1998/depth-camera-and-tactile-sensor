"""Monocular + IMU offline benchmark. Accept one EuRoC ASL ZIP or unpacked sequence.

No SDK, device or network calls. Only cam0 and imu0 are opened by the solver.
Ground truth is loaded by the scorer after all estimated poses have been saved.
"""
import argparse
import csv
from functools import partial
import io
import json
from pathlib import Path
import re
import sys
import time
from types import SimpleNamespace
import zipfile

import slam
import cv2 as cv
import numpy as np

from inertial import blend_rotation
from slam_metrics import score, coverage, turn_metrics
from streams import Event, Pinhole, quaternion, rotation, require


class Sequence:
    """Read selected entries in place. Never extract archive-supplied paths."""
    def __init__(self, path):
        self.root = Path(path)
        self.zip = None
        if self.root.is_file():
            self.zip = zipfile.ZipFile(self.root)
            names = self.zip.namelist()
            indexes = [n for n in names if n.endswith("mav0/cam0/data.csv") and not n.startswith("__MACOSX/")]
            if len(indexes) != 1 or len(set(names)) != len(names):
                self.zip.close()
                raise ValueError("Expected one unambiguous EuRoC ASL sequence")
            self.prefix = indexes[0][:-len("cam0/data.csv")]
        elif (self.root/"mav0").is_dir():
            self.root = self.root/"mav0"

    def __enter__(self):
        return self

    def __exit__(self, *args):
        if self.zip:
            self.zip.close()

    def read(self, name, limit):
        if self.zip:
            info = self.zip.getinfo(self.prefix+name)
            require(0 < info.file_size <= limit, "Bad archive member size")
            return self.zip.read(info)
        path = self.root/name
        require(0 < path.stat().st_size <= limit, "Bad input size")
        return path.read_bytes()

    def sensor(self, folder):
        return self.read(folder+"/sensor.yaml", 32768).decode("utf-8-sig")

    def rows(self, folder, fields):
        data = self.read(folder+"/data.csv", 64*1024*1024).decode("utf-8-sig")
        last = 0
        for row in csv.reader(io.StringIO(data)):
            if not row or row[0].lstrip().startswith("#"):
                continue
            stamp = int(row[0])
            require(last < stamp < 2**63 and len(row) >= fields+1, "Bad "+folder+" timestamps or fields")
            yield stamp, row[1:fields+1]
            last = stamp


def field(doc, key, array=False):
    """Read only the scalar and finite numeric flow-list subset used in ASL files."""
    doc = re.sub(r"#[^\n]*", "", doc)
    pat = r"(\[[^][]+\])" if array else r"([^\s#]+)"
    values = re.findall(r"(?m)^[ \t]*"+re.escape(key)+r"[ \t]*:\s*"+pat, doc)
    require(len(values) == 1, "Missing or duplicate "+key)
    if not array:
        return values[0]
    values = np.array([float(s) for s in values[0][1:-1].strip().rstrip(",").split(",")])
    require(np.all(np.isfinite(values)), "Invalid sensor parameters")
    return values


def extrinsic(doc):
    item = re.search(r"(?m)^T_BS:\s*(?:#[^\n]*)?\n((?:[ \t]+[^\n]*\n?)+)", doc)
    require(item is not None, "Cannot find sensor to body transform")
    T = field(item.group(1), "data", True).reshape(4, 4)
    R = T[:3, :3]
    require(np.allclose(T[3], [0., 0., 0., 1.]) and abs(np.linalg.det(R)-1.) < 1.e-5
            and np.allclose(R.T @ R, np.eye(3), atol=1.e-5), "Improper sensor transform")
    return T


def optical(doc):
    require(field(doc, "camera_model") == "pinhole" and field(doc, "distortion_model") == "radial-tangential",
            "Expected a radial-tangential pinhole camera")
    width, height = field(doc, "resolution", True)
    fx, fy, cx, cy = field(doc, "intrinsics", True)
    D = field(doc, "distortion_coefficients", True)
    require(width.is_integer() and height.is_integer() and 0 < width*height <= 4194304
            and 0 < cx < width and 0 < cy < height and min(fx, fy) > 1 and len(D) in (4, 5),
            "Invalid ASL camera intrinsics")
    return Pinhole(int(width), int(height), [[fx, 0., cx], [0., fy, cy], [0., 0., 1.]], D)


class MonoInput:
    def __init__(self, source, seconds=None, start=0.):
        self.source = source
        cam, imu = source.sensor("cam0"), source.sensor("imu0")
        self.camera = optical(cam)
        self.to_body = extrinsic(cam)
        chip = np.linalg.inv(self.to_body) @ extrinsic(imu)
        self.mount = chip[:3, :3]
        self.meta = {"initial_pose": {}}
        config = dict(camera_from_imu_wxyz=quaternion(self.mount), imu_in_camera_m=chip[:3, 3].tolist())
        video_hz, imu_hz = int(field(cam, "rate_hz")), int(field(imu, "rate_hz"))
        require(5 <= video_hz <= 120 and 50 <= imu_hz <= 4000, "Unexpected stream rates")
        self.video = []
        first = None
        for seq, (t, row) in enumerate(source.rows("cam0", 1)):
            if first is None:
                first = t
            if (t-first)*1.e-9 < start:
                continue
            if seconds and (t-first)*1.e-9 > start+seconds:
                break
            require(row[0].strip() == str(t)+".png", "Unexpected image name")
            self.video.append(Event(seq, t, t-first, 0, 0, 0, 0, 0))
        require(3 <= len(self.video) <= slam.MAX_FRAMES, "Need 3 to 5400 frames. Select a shorter interval.")
        origin = self.video[0].source_ns
        self.times = self.query = np.array([v.source_ns-origin for v in self.video])*1.e-9
        self.cuts = np.r_[True, np.diff(self.times) > 1.5/video_hz]
        self.pairs = [None]*len(self.video)
        stamps, values = zip(*source.rows("imu0", 6))
        self.imu_t = (np.array(stamps, np.int64)-origin)*1.e-9
        self.imu_values = np.array(values, float)
        require(len(stamps) >= 50 and np.all(np.isfinite(self.imu_values)), "Invalid IMU data")
        if start or seconds:
            # Each restart is independent. Keep only the selected interval
            # and one IMU sample on each side to bracket the end images.
            lo = max(0, int(np.searchsorted(self.imu_t, 0.))-1)
            hi = int(np.searchsorted(self.imu_t, self.times[-1], side="right"))+1
            self.imu_t, self.imu_values = self.imu_t[lo:hi], self.imu_values[lo:hi]
            require(len(self.imu_t) >= 2, "No IMU samples in selected time range")
        self.labels = np.cumsum(np.r_[True, np.diff(self.imu_t) > 1.5/imu_hz])
        self.origin = origin
        raw = SimpleNamespace(imu=self.samples, meta=self.meta, mount=self.mount)
        self.reintegrate = partial(slam.integrate, raw, self.times, origin, config, gray_at=self.gray)
        self.imu = self.reintegrate()
        self.info = dict(imu=self.imu.info, video_hz=video_hz, imu_hz=imu_hz, rgb_breaks=int(self.cuts.sum()-1),
                         alignment=dict(model="shared_sensor_timestamps", readout_ms=0., offset_ms=0.))

    def samples(self, seconds=None, *, origin_ns=None):
        require(origin_ns == self.origin, "Bad IMU clock origin")
        return self.imu_t, self.imu_values[:, :3], self.imu_values[:, 3:], self.labels

    def gray(self, i):
        data = self.source.read("cam0/data/"+str(self.video[i].source_ns)+".png", 8*1024*1024)
        gray = cv.imdecode(np.frombuffer(data, np.uint8), cv.IMREAD_GRAYSCALE | cv.IMREAD_IGNORE_ORIENTATION)
        require(gray is not None and gray.shape == (self.camera.height, self.camera.width), "Bad camera image")
        return gray

    def bgr(self, i):
        return cv.cvtColor(self.gray(i), cv.COLOR_GRAY2BGR)


def ground_truth(source, video, camera_to_body):
    """Interpolate state ground truth to exposure times and move it to the camera centre."""
    folder = "state_groundtruth_estimate0"
    body_from_state = extrinsic(source.sensor(folder))
    state_from_camera = np.linalg.inv(body_from_state) @ camera_to_body
    stamps, values = zip(*source.rows(folder, 7))
    stamps, values = np.asarray(stamps, np.int64), np.asarray(values, float)
    require(len(stamps) >= 2 and np.isfinite(values).all(), "Missing or invalid reference poses")
    result = []
    for v in video:
        t = v.source_ns
        j = int(np.searchsorted(stamps, t))
        if j < len(stamps) and stamps[j] == t:
            R, p = rotation(values[j, 3:]), values[j, :3]
        elif 0 < j < len(stamps) and stamps[j]-stamps[j-1] <= 25000000:
            a = (t-stamps[j-1])/(stamps[j]-stamps[j-1])
            R = blend_rotation(rotation(values[j-1, 3:]), rotation(values[j, 3:]), a)
            p = (1.-a)*values[j-1, :3]+a*values[j, :3]
        else:
            result.append(None)
            continue
        result.append((R @ state_from_camera[:3, :3], p+R @ state_from_camera[:3, 3]))
    return result


def write_trajectory(output, video, poses):
    path = output/"trajectory.csv"
    with path.open("w", newline="", encoding="utf8") as table:
        writer = csv.writer(table)
        writer.writerow(["timestamp_ns", "segment", "component", "inliers", "x", "y", "z", "qw", "qx", "qy", "qz"])
        for frame, p in zip(video, poses):
            writer.writerow([frame.source_ns, p.segment, p.component, p.inliers, *p.p, *quaternion(p.R)]
                            if p else [frame.source_ns, 0, 0, 0]+[None]*7)
    return slam.digest(path)


def review_series(report, times, reference, captured, original, links):
    samples = [[round(float(t), 6), truth[1].round(5).tolist() if truth else None,
                captured.get(i), original.get(i)] for i, (t, truth) in enumerate(zip(times, reference))]
    return dict(after=report["score"], before=report["before_graph"], samples=samples,
                links=links, vertices=report.get("mapping", {}).get("vertices"))


def write_review(output, view):
    """Self-contained file for offline inspection. No images, SDK or web services."""
    template = Path(__file__).with_name("trajectory_review.html").read_text(encoding="utf-8")
    data = json.dumps(view, allow_nan=False, separators=(",", ":")).replace("<", "\\u003c")
    (output/"review.html").write_text(template.replace("__TRAJECTORY_DATA__", data), encoding="utf-8")


def benchmark(sequence, output, start=0., seconds=None, close=True, evaluate=True, strategy="auto",
              static_only=False):
    require(0 <= start < 1.e6 and (seconds is None or 0 < seconds < 1.e6), "Bad interval")
    cv.setNumThreads(4)
    cv.setRNGSeed(807)
    output = Path(output)
    with Sequence(sequence) as data:
        tic = time.perf_counter()
        source = MonoInput(data, seconds, start)
        output.mkdir(parents=True, exist_ok=False)
        paths, diagnostics, _ = slam.frontends(source, ("vio",), strategy, static_only)
        raw = paths["vio"]
        archive = slam.Archive(source.gray, source.camera, source.imu, source.cuts)
        poses, keys, links, tests = slam.solve_graph(raw, source.times, archive, close)
        elapsed = time.perf_counter()-tic
        track = coverage(poses, source.times)
        report = dict(format="cxwl-monocular-benchmark-v1", camera="cam0", inertial="imu0",
                      coverage=track, timing=source.info, processing_s=elapsed,
                      fps=len(poses)/elapsed, keyframes=len(keys), tested_links=tests,
                      loops=sum(l["kind"] == "loop" for l in links),
                      recoveries=sum(l["kind"] == "relocalization" for l in links))
        slam.write_json(output/"diagnostics.json", diagnostics)
        slam.write_json(output/"links.json", links)
        # Serialize the complete estimate before permitting any reference reads.
        report["trajectory_sha256"] = write_trajectory(output, source.video, poses)
        if track["located"]:
            report["mapping"] = slam.map_points(source, poses, keys, track["main_component"], set(), output, "vio")
        slam.write_json(output/"estimated.json", report)
        if evaluate:
            ref = ground_truth(data, source.video, source.to_body)
            report["reference_frames"] = sum(r is not None for r in ref)
            after, before = {}, {}
            report["score"] = score(poses, source.times, ref, trace=after)
            report["turns"] = turn_metrics(poses, source.times, ref, after)
            local = slam.solve_graph(raw, source.times, archive, False)[0]
            report["before_graph"] = score(local, source.times, ref, trace=before)
            write_review(output, review_series(report, source.times, ref, after, before, links))
        slam.write_json(output/"benchmark.json", report)
        print("located", track["located"], "of", track["frames"], "longest", track["longest_track_frames"],
              "maps", track["components"], "loops", report["loops"], "recoveries", report["recoveries"])
        return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sequence", type=Path)
    parser.add_argument("--output", required=True, type=Path, help="New benchmark directory")
    parser.add_argument("--seconds", type=float)
    parser.add_argument("--strategy", choices=slam.STRATEGIES, default="auto")
    parser.add_argument("--static-only", action="store_true", help="Disable motion-based gyro initialization")
    parser.add_argument("--start", type=float, default=0.)
    parser.add_argument("--no-loops", dest="close", action="store_false")
    parser.add_argument("--no-reference", dest="evaluate", action="store_false")
    try:
        benchmark(**vars(parser.parse_args()))
    except (ValueError, OSError, KeyError, IndexError, cv.error, np.linalg.LinAlgError, zipfile.BadZipFile) as err:
        print("Benchmark failed:", err, file=sys.stderr)
        sys.exit(1)
