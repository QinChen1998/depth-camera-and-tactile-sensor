"""Independent RGB-D odometry and optional native ToF scale constraints."""
import numpy as np

from geometry import features, estimate_edge, nearest_depth, rotation_angle
from inertial import blend_rotation
from slam_imu import clock
from slam_vio import Pose, trajectory


def associate(rec, video):
    """Use the same RGB-D pairs for both depth paths, without reading IMU.

    Each depth frame supports at most one RGB frame. The arrival model is
    separate from the RGB/IMU clock. Neither one establishes exposure sync.
    """
    t, origin, info = clock(rec, video, {}, reference="tof")
    nearest, errors = [None]*len(video), np.full(len(video), np.inf)
    if getattr(rec, "sync_hz", 0):
        by_color = {rec.sync_colors[e.seq].seq: e for e in rec.events["tof"]}
        matched = [by_color.get(v.seq) for v in video]
        used = [abs(e.source_ns-v.source_ns)/1.e6 for v, e in zip(video, matched) if e is not None]
        info.update(pairs=len(used), association_limit_ms=5.,
                    pair_p95_ms=float(np.percentile(used, 95)) if used else None)
        return matched, info
    if "reason" in info:
        info.update(pairs=0, association_limit_ms=25., pair_p95_ms=None)
        return nearest, info
    for e in rec.events["tof"]:
        if e.elapsed_ns > video[-1].elapsed_ns+120000000:
            break
        u = (e.source_ns-origin)*1.e-9
        j = np.searchsorted(t, u)
        i = min(range(max(0, j-1), min(len(t), j+1)), key=lambda k: abs(t[k]-u))
        delta = abs(t[i]-u)
        if (delta <= .025 and delta < errors[i]
                and abs(e.elapsed_ns-video[i].elapsed_ns) <= 120000000):
            nearest[i], errors[i] = e, delta
    used = errors[np.isfinite(errors)]
    info.update(pairs=len(used), association_limit_ms=25.,
                pair_p95_ms=float(np.percentile(used, 95)*1000) if len(used) else None)
    return nearest, info


def transient_masks(times, depths, cuts):
    """Identify temporary foreground returns, independently of camera pose.

    Use the same native ray in two separated time ranges. This is a conservative
    offline occlusion heuristic, not semantic segmentation. Do not borrow
    background from across a sequence gap or replace the current measurement.
    """
    masks = {}
    groups = np.cumsum(cuts)
    for i, stamp in enumerate(times):
        lo, left, right, hi = np.searchsorted(times, stamp+np.array([-1.60, -.85, .85, 1.60]))
        if left-lo < 5 or hi-right < 5 or groups[lo] != groups[hi-1]:
            continue
        a, b = (np.median(block, axis=0) for block in (depths[lo:left], depths[right:hi]))
        z = depths[i]
        behind = np.minimum(a, b)
        transient = ((z > 0) & (z < .70*behind) & (behind-z > .10)
                     & (np.abs(a-b) < .24*np.maximum(a, b)))
        count = np.count_nonzero(transient)
        if count >= 6:
            masks[i] = transient
    return masks


def foreground_filter(rec, pairs, times, cuts):
    """Mark unreliable cells or withhold a severely occluded frame entirely."""
    indices = np.array([i for i, p in enumerate(pairs) if p is not None], int)
    n = len(indices)
    if n < 11:
        return {}, dict(affected_frames=0, withheld_frames=0, transient_cells=0)
    z = np.zeros((n, 48*32), np.float32)
    for k, i in enumerate(indices):
        cells, xyz, _ = rec.points(pairs[i])
        z[k, cells] = xyz[:, 2]
    gaps = np.r_[True, (np.diff(np.cumsum(cuts)[indices]) != 0)
                 | (np.diff([pairs[i].seq for i in indices]) != 1)
                 | (np.diff(times[indices]) > .20)]
    masks = transient_masks(times[indices], z, gaps)
    result, dropped, total = {}, 0, 0
    for k, mask in masks.items():
        count = int(np.count_nonzero(mask))
        total += count
        if count >= .40*np.count_nonzero(z[k]):
            dropped += 1
            mask = None
        result[int(indices[k])] = mask
    return result, dict(affected_frames=len(masks), withheld_frames=dropped, transient_cells=total)


def _add_step(base, R, p, kind, edge, landmarks):
    return Pose(base.R @ R, base.p+base.R @ p, base.segment, kind, edge.count, edge.rms, landmarks)


class DepthOdometry:
    """Track a recent depth-bearing frame to every RGB frame, including those
    between ToF captures. Do not synthesize a depth frame when one is absent.
    """
    def __init__(self, camera, imu):
        self.camera = camera
        self.imu = imu
        self.anchor = self.gyro_anchor = self.reference = None
        self.last_gyro = -1
        self.rgbd, self.aided = [], []
        self.depths = []
        self.segments = self.gyro_segments = 0
        self.rejected = self.seeded = self.rescued = 0

    def _local_edge(self, gray, stamp, raw, current):
        """Verify a depth keyframe directly on small image motion.

        Only refine an already tracked step. A keyframe cannot recover lost
        tracking, cross a cut or extend the lifetime of the most recent ToF.
        """
        reference = self.reference
        if raw is None or raw.flow_p80 > .8:
            self.reference = None
        elif reference is None:
            self.reference = self.anchor
        elif reference is not self.anchor and 0 < stamp-reference[1].time < 15.:
            ref = reference[1]
            measured = estimate_edge(ref, gray, self.camera, robust=True)
            if (measured is not None and measured.count >= max(24, .35*len(ref.pixels))
                    and measured.flow_p80 < 2. and measured.rms < .4
                    and rotation_angle(measured.rotation) < 1.5
                    and np.linalg.norm(measured.translation) < .025):
                return reference, measured
            if current is not None:
                self.reference = self.anchor
        elif reference is not self.anchor:
            self.reference = self.anchor
        return self.anchor, raw

    def _gyro_edge(self, i, gray, anchor, raw):
        """Predict feature positions on quick turns before attempting PnP.

        Keep the independent RGB-D solution as a fallback. The rotation
        prediction cannot supply a pose without actual matching scene points.
        """
        k, previous = anchor
        if self.imu is None or not self.imu.span[k] or self.imu.span[k] != self.imu.span[i]:
            return raw, None
        gyro = self.imu.R[k].T @ self.imu.R[i]
        if rotation_angle(gyro) >= 2. or (raw is None and rotation_angle(gyro) >= .5):
            rotated = previous.metric @ gyro
            if np.all(rotated[:, 2] > .03):
                prediction = self.camera.project(rotated).reshape(-1, 1, 2).astype(np.float32)
                edge = estimate_edge(previous, gray, self.camera, initial=prediction)
                if (edge is not None and rotation_angle(gyro.T @ edge.rotation) < 2.
                        and (raw is None or edge.count >= .85*raw.count
                             or rotation_angle(gyro.T @ raw.rotation) >= 2.)):
                    self.seeded += 1
                    self.rescued += int(raw is None)
                    return edge, gyro
        return raw, gyro

    def observe(self, i, gray, stamp, seq, cut, tracks, depth):
        cur = landmarks = z = None
        if depth is not None:
            xyz, uv = depth
            cur = features(gray, self.camera, uv, xyz, seq, stamp)
            if len(cur.pixels) >= 24 and np.min(np.ptp(cur.pixels, axis=0)) >= min(gray.shape)*.16:
                landmarks = (cur.pixels, cur.metric)
                if tracks is not None:
                    z = nearest_depth(uv, xyz, tracks.xy, self.camera.width, smooth=True)
            else:
                cur = None
        self.depths.append(z)
        raw = edge = gyro = pose = aided = None
        if self.anchor and not cut and 0 < stamp-self.anchor[1].time < .2:
            raw = estimate_edge(self.anchor[1], gray, self.camera, robust=True)
        if self.gyro_anchor and not cut and 0 < stamp-self.gyro_anchor[1].time < .2:
            reference = raw if self.anchor is self.gyro_anchor else None
            edge, gyro = self._gyro_edge(i, gray, self.gyro_anchor, reference)
        if gyro is not None:
            self.last_gyro = i
        origin, visual = self._local_edge(gray, stamp, raw, cur)
        aided_origin = self.gyro_anchor
        if visual is not None:
            pose = _add_step(self.rgbd[origin[0]], visual.rotation, visual.translation, "rgbd", visual, landmarks)
            # A pure visual fallback can share the refinement. Never skip
            # an intervening gyro update or bridge a broken aided track.
            if (origin is not self.anchor and edge is raw and origin[0] >= self.last_gyro
                    and self.aided[origin[0]] is not None
                    and self.aided[origin[0]].segment == self.gyro_segments):
                aided_origin, edge = origin, visual
        elif cur is not None:
            self.segments += 1
            pose = Pose(np.eye(3), np.zeros(3), self.segments, "depth_seed", len(cur.pixels), 0., landmarks)
        if edge is not None:
            r, p, method = edge.rotation, edge.translation, "rgbd"
            if gyro is not None and edge.ray_fit is not None:
                if rotation_angle(gyro.T @ r) < 4.:
                    candidate = blend_rotation(gyro, r, .12)
                    trans = candidate @ (edge.ray_fit @ candidate.T.ravel())
                    if np.linalg.norm(trans-p) < .05:
                        r, p, method = candidate, trans, "gyro_depth"
                if method == "rgbd":
                    self.rejected += 1
            aided = _add_step(self.aided[aided_origin[0]], r, p, method, edge, landmarks)
        elif cur is not None:
            self.gyro_segments += 1
            aided = Pose(np.eye(3), np.zeros(3), self.gyro_segments, "depth_seed", len(cur.pixels), 0., landmarks)
        self.rgbd.append(pose)
        self.aided.append(aided)
        if cur is not None:
            self.anchor = self.gyro_anchor = (i, cur)
        else:
            if pose is None:
                self.anchor = None
            if aided is None:
                self.gyro_anchor = None


def depth_scale(win, depths):
    """First estimate a scale per image. Thousands of cells in one frame do
    not count as many independent confirmations. Reject mixed-depth patches.
    """
    scale, indices, cells = [], [], 0
    for j in range(win.stop-win.start):
        v = depths[win.start+j]
        if v is None:
            continue
        measured = v[win.observations[j]]
        estimated = win.landmarks(j)[:, 2]
        good = np.isfinite(measured) & (measured > .04) & (estimated > .02) & (win.errors[j] < 1.75)
        if good.sum() < 10:
            continue
        ratios = measured[good]/estimated[good]
        center = np.median(ratios)
        keep = np.abs(ratios-center) < .08*center
        if keep.sum() >= max(8, .55*len(ratios)):
            scale.append(np.median(ratios[keep]))
            indices.append(win.start+j)
            cells += int(keep.sum())
    result = dict(supports=cells, frames=len(scale))
    if len(scale) < 4:
        return dict(result, reason="too_few_depth_anchors")
    m = float(np.median(scale))
    spread = float(np.percentile(np.abs(np.asarray(scale)-m), 80)/m)
    # In short windows the independent visual/IMU scale may have been
    # propagated through common landmarks instead of being measured locally.
    independent = win.fit.get("connected_scale_m", win.fit.get("scale_m"))
    reference = independent if independent is not None else m
    outliers = [i for i, z in zip(indices, scale) if abs(z/reference-1.) > .15]
    result.update(depth_scale_m=m, relative_spread=spread, excluded=outliers)
    if independent is not None and abs(m/independent-1.) > .15:
        return dict(result, reason="scale_conflict")
    if not .05 < m < 20 or spread > .08:
        return dict(result, reason="inconsistent_depth")
    # Depth is an absolute observation. Use the independent inertial scale
    # only when the two agree, with a bounded influence on this window.
    value = m if independent is None else .8*m+.2*independent
    return dict(result, reason="accepted", scale_m=value, uses_accelerometer=independent is not None)


def scale_agreement(windows, constraints):
    """Check for persistent disagreement across separate acceleration fits.

    A connected scale graph can propagate the same scale to many windows.
    Count only non-overlapping windows with their own acceleration evidence.
    The two scales can disagree without revealing which sensor is at fault.
    """
    ratios = []
    stop = 0
    for w in windows:
        observation = constraints[w.start]
        direct = w.fit.get("scale_m")
        if (w.start < stop or direct is None or w.fit.get("correlation", 0.) < .90
                or observation.get("relative_spread", 1.) > .08):
            continue
        depth = observation["depth_scale_m"]
        connected = w.fit.get("connected_scale_m", direct)
        ratios.append((depth/direct, depth/connected))
        stop = w.stop
    report = dict(disjoint_windows=len(ratios))
    if len(ratios) < 8:
        return dict(report, reason="insufficient_independent_scales")
    direct, connected = np.log(ratios).T
    centre = np.median(direct)
    direction = np.sign(centre)
    halves = [float(np.median(x)) for x in np.array_split(connected, 2)]
    same = float(np.mean(direction*direct > 0))
    report.update(median_depth_over_inertial=float(np.exp(centre)), same_direction_fraction=same,
                  depth_over_graph_halves=np.exp(halves).tolist())
    conflict = (abs(centre) > np.log(1.05) and same >= .75
                and min(direction*np.asarray(halves)) > np.log(1.04))
    return dict(report, reason="persistent_scale_conflict" if conflict else "no_persistent_conflict")


def hybrid(tracks, windows, vio, depth, local_solver=None, diagnostics=None):
    """Prefer verified ToF-anchored windows. At a handoff, both ends of the
    increment must belong to a single valid source segment. Never join origins.
    """
    constraints = {w.start: depth_scale(w, depth.depths) for w in windows}
    consistency = scale_agreement(windows, constraints)
    if diagnostics is not None:
        diagnostics["scale_agreement"] = consistency
    if consistency["reason"] == "persistent_scale_conflict":
        for row in constraints.values():
            if "scale_m" in row:
                row.pop("scale_m")
                row.pop("uses_accelerometer", None)
                row["reason"] = "scale_conflict"
        return vio, constraints, set(range(len(vio)))
    scales = {i: row["scale_m"] for i, row in constraints.items() if "scale_m" in row}
    anchored = (local_solver(constraints) if local_solver is not None
                else trajectory(len(vio), tracks, windows, scales))
    suppressed = set()
    for win in windows:
        decision = constraints[win.start]
        suppressed.update(decision.get("excluded", []))
        if decision["reason"] == "scale_conflict":
            suppressed.update(range(win.start, win.stop))
    if (any(v["reason"] == "scale_conflict" for v in constraints.values())
            and not any(v.get("uses_accelerometer") for v in constraints.values())):
        # No depth window agreed with inertial scale. Unobservable start/end
        # windows cannot rehabilitate a globally inconsistent depth source.
        return vio, constraints, set(range(len(vio)))
    if not any(anchored) and not any(vio):
        # Keep the fallback path bit-identical, without re-composing the
        # existing rotations or introducing another round of floating error.
        return depth.aided, constraints, suppressed
    output, segment = [], 0
    last_rejected = -1
    for i in range(len(vio)):
        if i in suppressed:
            last_rejected = i
        # A depth-based edge may still have an excluded source anchor for up
        # to 200 ms. Require a fresh anchor before allowing that fallback.
        if i in suppressed:
            candidates = (vio, anchored)
        elif last_rejected >= 0:
            candidates = (anchored, vio)
            if depth.aided[i] and depth.aided[i].landmarks is not None:
                last_rejected = -1
        else:
            candidates = (anchored, vio, depth.aided)
        options = [path for path in candidates if path[i] is not None]
        if not options:
            output.append(None)
            continue
        chosen = None
        if output and output[-1]:
            chosen = next((p for p in options if p[i-1] and p[i-1].segment == p[i].segment), None)
        if chosen is None:
            segment += 1
            item = options[0][i]
            R, pos = np.eye(3), np.zeros(3)
        else:
            last, item = chosen[i-1], chosen[i]
            base = output[-1].R @ last.R.T
            R = base @ item.R
            pos = output[-1].p+base @ (item.p-last.p)
        output.append(Pose(R, pos, segment, item.method, item.inliers, item.rms, item.landmarks))
    return output, constraints, suppressed
