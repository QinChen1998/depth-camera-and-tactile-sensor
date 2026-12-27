"""Compare four modes on an existing EuRoC stereo pair and IMU.

The 48 x 32 grid is derived from camera disparity and shares the left
image with the tracker. It is not a ToF observation or target hardware.
Use euroc.py separately to enforce the single-camera input boundary.
"""
import argparse
from collections import Counter
from pathlib import Path
import sys
import zipfile

import euroc
import slam
from slam_depth import transient_masks
from slam_metrics import coverage, score, turn_metrics
from streams import require

import numpy as np
import cv2 as cv


class StereoGrid:
    """Rectify at half resolution. Keep a single depth per small image patch."""
    def __init__(self, left, right, right_from_left):
        w, h = left.width, left.height
        require((w, h) == (right.width, right.height) and 512 <= w <= 1920 and 384 <= h <= 1080,
                "Expected a matched rectilinear stereo pair")
        size = w//2, h//2
        R, T, P, Q, *_ = cv.stereoRectify(
            left.K, left.D.reshape(-1, 1), right.K, right.D.reshape(-1, 1), (w, h),
            right_from_left[:3, :3].copy(), right_from_left[:3, 3:4].copy(),
            flags=cv.CALIB_ZERO_DISPARITY, alpha=0., newImageSize=size)
        self.fb = float(-Q[0, 3])
        require(1 < self.fb < 300. and abs(Q[1, 3]) < .001, "Expected horizontal stereo with positive baseline")
        self.maps = [cv.initUndistortRectifyMap(cam.K, cam.D, rot, proj, size, cv.CV_32FC1)
                     for cam, rot, proj in ((left, R, P), (right, T, Q))]
        self.shape = h, w
        self.matcher = cv.StereoSGBM_create(
            minDisparity=0, numDisparities=64, blockSize=5, P1=8*25, P2=32*25, disp12MaxDiff=1,
            preFilterCap=31, uniquenessRatio=10, speckleWindowSize=40, speckleRange=2,
            mode=cv.STEREO_SGBM_MODE_SGBM_3WAY)
        # Central 70% x 80% of the rectified pair. This is a virtual field
        # of view, not a model of the camera module's optics or noise.
        col = np.linspace(.15*size[0], .85*size[0]-1, 48).round()
        row = np.linspace(.10*size[1], .90*size[1]-1, 32).round()
        x, y = (v.ravel() for v in np.meshgrid(col, row))
        self.rays = np.column_stack((x, y, np.ones(len(x)))) @ np.linalg.inv(P[:, :3]).T @ R
        self.uv = left.project(self.rays)
        self.inside = ((self.uv >= 0.).all(1) & (self.uv < [w, h]).all(1) & (self.rays[:, 2] > .1))
        dy, dx = np.mgrid[-2:3, -2:3]
        self.window = y[:, None].astype(int)+dy.ravel(), x[:, None].astype(int)+dx.ravel()

    def sample(self, left, right):
        require(left.shape == right.shape == self.shape and left.dtype == right.dtype == np.uint8,
                "Invalid stereo grayscale images")
        a, b = (cv.remap(im, *maps, cv.INTER_LINEAR) for im, maps in zip((left, right), self.maps))
        d = self.matcher.compute(a, b).astype(np.float32)/16.
        reverse = cv.flip(self.matcher.compute(cv.flip(b, 1), cv.flip(a, 1)), 1)/16.
        y, x = self.window
        values = d[y, x]
        u = np.rint(x-values).astype(int)
        ok = ((values > 0.) & (u >= 0) & (u < a.shape[1])
              & (np.abs(values-reverse[y, u.clip(0, a.shape[1]-1)]) <= 1.))
        count = ok.sum(1)
        ordered = np.sort(np.where(ok, values, np.inf), axis=1)
        med = ordered[np.arange(len(count)), count//2]
        keep = (self.inside & (count >= 14) & (a[y, x].std(1) >= 3.)
                & ((ok & (abs(values-med[:, None]) < 1.)).sum(1) >= .75*count))
        z = self.fb/med
        return np.where(keep & (z >= .25) & (z <= 5.), z, 0.).astype(np.float32)

    def points(self, z):
        valid = z > 0.
        return self.rays[valid]*z[valid, None], self.uv[valid]


def collect(source, stride):
    """Time association is exact and cannot reuse a previous right image."""
    file = source.source
    right = file.sensor("cam1")
    pair = StereoGrid(source.camera, euroc.optical(right), np.linalg.solve(euroc.extrinsic(right), source.to_body))
    available = {stamp for stamp, row in file.rows("cam1", 1) if row[0].strip() == str(stamp)+".png"}
    grids = np.zeros((len(source.video), 48*32), np.float32)
    hits = []
    for i in range(0, len(grids), stride):
        stamp = source.video[i].source_ns
        if stamp not in available:
            continue
        png = file.read("cam1/data/"+str(stamp)+".png", 8*1024*1024)
        right = cv.imdecode(np.frombuffer(png, np.uint8), cv.IMREAD_GRAYSCALE | cv.IMREAD_IGNORE_ORIENTATION)
        require(right is not None, "Invalid right image")
        grids[i] = pair.sample(source.gray(i), right)
        hits.append(i)
        if len(hits) % 100 == 0:
            print("stereo", len(hits), "pairs", flush=True)
    require(hits, "No matching stereo timestamps")
    return pair, grids, np.array(hits, int)


class StereoInput(euroc.MonoInput):
    def __init__(self, source, seconds, start, mask=None):
        self.mask = sorted(mask or [])
        last = -1.
        for a, b in self.mask:
            require(0 <= a < b <= 1.e6 and a > last, "Expected separate, positive-duration intervals")
            last = b
        super().__init__(source, seconds, start)
        for a, b in self.mask:
            require(b <= self.times[-1]+1./self.info["video_hz"]+1.e-6
                    and np.any((self.times >= a) & (self.times < b)), "No complete interval in selection")

    def gray(self, i):
        # The same blank image reaches initialization, both frontends,
        # stereo disparity and loop verification. Never rewrite the input.
        if any(a <= self.times[i] < b for a, b in self.mask):
            return np.full((self.camera.height, self.camera.width), 128, np.uint8)
        return super().gray(i)

    def prepare(self, stride, delay_frames, depth_scale):
        pair, grids, hits = collect(self, stride)
        destination = hits+delay_frames
        valid = (destination >= 0) & (destination < len(grids))
        segments = np.cumsum(self.cuts)
        valid[valid] = segments[hits[valid]] == segments[destination[valid]]
        hits, destination = hits[valid], destination[valid]
        require(len(hits), "No delayed frame in range")
        cuts = np.r_[True, (np.diff(hits) != stride) | (np.diff(self.times[hits]) > .20)
                     | (np.diff(segments[hits]) != 0)]
        # Fault injection AFTER stereo matching. Neither a change in sensor
        # scale nor an assumed delay can influence the right-image selection.
        values = grids[hits]*depth_scale
        masks = transient_masks(self.times[hits], values, cuts)
        self.points = {}
        for k, index in enumerate(destination):
            z = values[k]
            if k in masks:
                if np.count_nonzero(masks[k]) >= .4*np.count_nonzero(z):
                    continue
                z[masks[k]] = 0.
            if z.any():
                self.points[index] = pair.points(z)
        counts = [len(x) for x, _ in self.points.values()]
        return dict(kind="stereo_proxy", cameras=["cam0", "cam1"], actual_tof=False,
                    resolution=[48, 32], frame_stride=stride, nominal_hz=self.info["video_hz"]/stride,
                    range_m=[.25, 5.], delay_frames=delay_frames, depth_scale=depth_scale,
                    paired_frames=len(hits), usable_frames=len(counts), transient_frames=len(masks),
                    median_cells=float(np.median(counts)) if counts else 0.)

    def depth(self, i):
        return self.points.get(i)


def masked_intervals(poses, times, links, mask):
    """Measure local recovery and the observation that reconnected the two maps."""
    good = np.array([p is not None for p in poses])
    events = []
    for k, (a, b) in enumerate(mask):
        interval = (times >= a) & (times < b)
        left = mask[k-1][1] if k else 0.
        right = mask[k+1][0] if k+1 < len(mask) else np.inf
        before = np.flatnonzero((left <= times) & (times < a) & good)
        after = np.flatnonzero((b <= times) & (times < right) & good)
        event = dict(start_s=a, end_s=b, first=int(np.flatnonzero(interval)[0]), frames=int(interval.sum()),
                     stale=int((interval & good).sum()), first_pose_after_s=None, confirmed_after_s=None,
                     same_map=False)
        events.append(event)
        if len(after):
            event["first_pose_after_s"] = float(times[after[0]]-b)
        if not len(before) or not len(after):
            continue
        old, new = poses[before[-1]], poses[after[0]]
        if old.segment == new.segment or old.component != new.component:
            continue
        event["same_map"] = True
        parent = {p.segment: p.segment for p in poses if p}

        def root(s):
            while parent[s] != s:
                s = parent[s]
            return s

        for link in links:
            i, j = link["first"], link["last"]
            parent[root(poses[j].segment)] = root(poses[i].segment)
            if root(old.segment) == root(new.segment):
                event["confirmed_after_s"] = float(times[j]-b)
                break
    return events


def compare(sequence, output, start=0., seconds=None, stride=2, delay_frames=0, depth_scale=1.,
            evaluate=True, close=True, mask=None):
    require(0 <= start < 1.e6 and (seconds is None or 0 < seconds < 1.e6), "Bad interval")
    require(stride in (1, 2) and delay_frames in range(-2, 3) and .5 <= depth_scale <= 1.5, "Bad proxy settings")
    cv.setNumThreads(4)
    cv.setRNGSeed(807)
    output = Path(output)
    with euroc.Sequence(sequence) as data:
        src = StereoInput(data, seconds, start, mask)
        output.mkdir(parents=True, exist_ok=False)
        grid = src.prepare(stride, delay_frames, depth_scale)
        if src.mask:
            grid["left_blank_s"] = src.mask
        paths, diagnostics, _ = slam.frontends(src, slam.MODES)
        slam.write_json(output/"diagnostics.json", diagnostics)
        archive = slam.Archive(src.gray, src.camera, src.imu, src.cuts)
        result = dict(format="cxwl-stereo-proxy-experiment-v1", depth=grid, timing=src.info,
                      loop_detection=close, variants={})
        estimates = {}
        for name, raw in paths.items():
            poses, keys, links, tested = slam.solve_graph(raw, src.times, archive, close)
            estimates[name] = poses, links
            directory = output/name
            directory.mkdir()
            slam.write_json(directory/"links.json", links)
            methods = Counter("stereo_scale" if p.method == "tof_scale" else p.method for p in poses if p)
            result["variants"][name] = dict(
                coverage=coverage(poses, src.times), methods=dict(methods), keyframes=len(keys), tested_links=tested,
                loops=sum(x["kind"] == "loop" for x in links), recoveries=sum(x["kind"] == "relocalization" for x in links),
                trajectory_sha256=euroc.write_trajectory(directory, src.video, poses))
            if src.mask:
                result["variants"][name]["masked_intervals"] = masked_intervals(poses, src.times, links, src.mask)
            print(name, sum(methods.values()), "of", len(poses), "frames", flush=True)
        slam.write_json(output/"estimated.json", result)
        if evaluate:
            # Reference is not available to any method until all four have been written.
            reference = euroc.ground_truth(data, src.video, src.to_body)
            result["reference_frames"] = sum(v is not None for v in reference)
            views = {}
            for name, (poses, links) in estimates.items():
                row = result["variants"][name]
                before, after = {}, {}
                row["score"] = score(poses, src.times, reference, trace=after)
                row["turns"] = turn_metrics(poses, src.times, reference, after)
                odometry = slam.solve_graph(paths[name], src.times, archive, False)[0]
                row["before_graph"] = score(odometry, src.times, reference, trace=before)
                views[name] = euroc.review_series(row, src.times, reference, after, before, links)
                if src.mask:
                    views[name]["gaps"] = row["masked_intervals"]
            euroc.write_review(output, dict(variants=views, grid=grid, agreement=src.info["scale_agreement"]))
        slam.write_json(output/"benchmark.json", result)
        return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sequence", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--start", type=float, default=0.)
    parser.add_argument("--seconds", type=float)
    parser.add_argument("--stride", choices=(1, 2), type=int, default=2)
    parser.add_argument("--delay-frames", choices=range(-2, 3), type=int, default=0)
    parser.add_argument("--depth-scale", type=float, default=1.)
    parser.add_argument("--mask", type=float, nargs=2, action="append", metavar=("FROM", "TO"),
                        help="Blank cam0 over [FROM, TO) seconds from the selected start. Repeatable.")
    parser.add_argument("--no-reference", dest="evaluate", action="store_false")
    parser.add_argument("--no-loops", dest="close", action="store_false")
    try:
        compare(**vars(parser.parse_args()))
    except (ValueError, OSError, KeyError, IndexError, cv.error, np.linalg.LinAlgError, zipfile.BadZipFile) as err:
        print("Stereo comparison failed:", err, file=sys.stderr)
        sys.exit(1)
