"""Estimate the camera/IMU clock offset and mounting rotation from motion.

The estimated offset is relative to an arrival-based clock model. Neither
hardware synchronization nor the true exposure time is assumed.
"""
import math
import numpy as np

from geometry import vec, mat, rotation_angle
from streams import quaternion


def proper_rotation(cov):
    left, _, right = np.linalg.svd(cov)
    left[:, 2] *= np.sign(np.linalg.det(left @ right))
    return left @ right


def stationary_bias(t, gyro, acc, spans):
    for i in range(0, len(t), 150):
        j = np.searchsorted(t, t[i]+.4)
        if j >= len(t):
            break
        w, a = gyro[i:j], acc[i:j]
        if spans[i] != spans[j] or j-i <= 100:
            continue
        # Match the attitude initialiser: gate bias on a quiet mean, spikes
        # and vibration separately. One noisy reading is not the DC offset.
        bias = w.mean(0)
        if (np.linalg.norm(bias) < .070 and np.max(np.abs(bias)) < np.deg2rad(3.)
                and np.linalg.norm(w.std(0)) < .015
                and np.max(np.linalg.norm(w, axis=1)) < .11
                and np.max(np.abs(np.linalg.norm(a, axis=1)-9.80665)) < .30
                and abs(np.linalg.norm(a.mean(0))-9.80665) < .30
                and np.linalg.norm(a.std(0)) < .09):
            return bias
    return None


def _intervals(t, gyro, spans, start, end):
    dt = np.diff(t)
    diffs = np.where((np.diff(spans)==0)[:, None], .5*(gyro[1:]+gyro[:-1])*dt[:, None], 0)
    integral = np.vstack((np.zeros((1, 3)), np.cumsum(diffs, axis=0)))
    def extract(times):
        ids = np.searchsorted(t, times)
        inside = (ids > 0) & (ids < len(t))
        ids = np.clip(ids, 1, len(t)-1)
        v = integral[ids-1] + diffs[ids-1]*((times-t[ids-1])/dt[ids-1])[:, None]
        return v, spans[ids], inside & (spans[ids]==spans[ids-1])
    def sample(offset):
        a, sa, ok1 = extract(start+offset)
        b, sb, ok2 = extract(end+offset)
        return (b-a)/(end-start)[:, None], ok1 & ok2 & (sa == sb)
    return sample


def calibration(t, gyro, spans, segments, prior=None):
    """Wahba fit over a bounded delay search, with robust weights and slack checks."""
    if len(segments)<20 or len(t)<500:
        return dict(accepted=False, reason="insufficient_tracks")
    starts = np.array([a for a, _, _ in segments])
    ends = np.array([b for _, b, _ in segments])
    visual = np.stack([vec(rotation)/(b-a) for a, b, rotation in segments])
    if np.ptp(starts)<3:
        return dict(accepted=False, reason="capture_too_short")
    sample = _intervals(t, gyro, spans, starts, ends)
    # Give each candidate a common set of visual intervals.
    keep = (starts > t[0]+.26) & (ends < t[-1]-.26)
    if keep.sum()<18:
        return dict(accepted=False, reason="insufficient_overlap")
    energy = np.linalg.svd(visual[keep]-visual[keep].mean(0), compute_uv=False)/np.sqrt(keep.sum())
    if energy[0]<.055 or energy[1]<.025:
        return dict(accepted=False, reason="rotate_about_two_axes")
    def solve(offset):
        measured, valid = sample(offset)
        valid &= keep
        if valid.sum()<max(18, .90*keep.sum()):
            return (float("inf"), None, 0)
        x, y = measured[valid], visual[valid]
        weight = np.ones((len(x), 1))
        for _ in range(4):
            scale = weight/weight.sum()
            dx, dy = x-(x*scale).sum(0), y-(y*scale).sum(0)
            rotation = proper_rotation((dy*scale).T @ dx)
            residual = np.linalg.norm(dx @ rotation.T-dy, axis=1)
            weight = np.minimum(1., .012/np.maximum(residual, 1e-6))[:, None]
        return float(np.sqrt(np.mean(np.minimum(residual, .06)**2))), rotation, int(len(x))
    costs = {ms: solve(ms*.001)[0] for ms in range(-250, 251, 5)}
    best = min(costs, key=costs.get)
    if abs(best)>=245 or not np.isfinite(costs[best]):
        return dict(accepted=False, reason="offset_out_of_range_or_gaps")
    best = min(range(best-4, best+5), key=lambda ms: solve(ms*.001)[0])
    error, R, count = solve(best*.001)
    apart = min(c for ms, c in costs.items() if abs(ms-best)>=50)
    deviation = None if prior is None else float(rotation_angle(prior.T @ R))
    reason = "candidate_only"
    if error>.027:
        reason = "high_residual"
    elif not math.isfinite(apart) or apart<error*1.18+.0005:
        reason = "ambiguous_offset"
    elif deviation is not None and deviation>12:
        reason = "disagrees_with_mount"
    return dict(accepted=reason=="candidate_only", reason=reason, offset_ms=best, intervals=count,
                chip_to_camera_wxyz=quaternion(R), rms_deg_s=float(np.degrees(error)),
                difference_from_saved_deg=deviation, search_limit_ms=250)


def integrated_at(t, gyro, spans, times, mount, bias):
    """Accumulate on board time. A discontinuity starts a separate orientation segment."""
    out = [None]*len(times)
    if len(t)<2 or mount is None or bias is None:
        return out
    body_rate = (gyro-bias) @ mount.T
    last = 0
    R = np.eye(3)
    for j, target in enumerate(times):
        right = np.searchsorted(t, target)
        left = right-1
        if left<last or right>=len(t) or spans[left]!=spans[right]:
            continue
        for i in range(last+1, left+1):
            if spans[i]!=spans[i-1]:
                R = np.eye(3)
            else:
                R = R @ mat(.5*(body_rate[i]+body_rate[i-1])*(t[i]-t[i-1]))
        last = left
        out[j] = (int(spans[left]), R @ mat(body_rate[left]*(target-t[left])))
    return out


def blend_rotation(a, b, amount):
    return a @ mat(vec(a.T @ b)*amount)


def trajectory(rows, imu):
    """Loosely couple PnP translation and gyro rotation. Fail closed on lost tracking."""
    poses, segment, fused = [], 0, 0
    for i, row in enumerate(rows):
        edge, base = row["edge"], row["base"]
        if i==0 or edge is None or base<0 or poses[base][0]!=segment:
            segment += 1
            poses.append((segment, np.eye(3), np.zeros(3)))
            continue
        _, R, t = poses[base]
        visual = R @ edge.rotation
        tnext = t+R @ edge.translation
        if imu[i] is not None and imu[base] is not None and imu[base][0] == imu[i][0]:
            inertial = R @ imu[base][1].T @ imu[i][1]
            if rotation_angle(visual.T @ inertial)>5.:
                segment += 1
                poses.append((segment, np.eye(3), np.zeros(3)))
                continue
            visual = blend_rotation(inertial, visual, .15)
            if edge.ray_fit is not None:
                delta = R.T @ visual
                corrected = delta @ (edge.ray_fit @ delta.T.ravel())
                if np.linalg.norm(corrected-edge.translation)>.07:
                    segment += 1
                    poses.append((segment, np.eye(3), np.zeros(3)))
                    continue
                tnext = t+R @ corrected
            fused += 1
        poses.append((segment, visual, tnext))
    return poses, fused


def closing_constraint(poses, rows, last_edge):
    """Distribute one verified start/end constraint over a continuous trajectory."""
    if last_edge is None or len(poses)<30 or poses[0][0] != poses[-1][0]:
        return poses, None
    _, end_r, end_t = poses[-1]
    if (last_edge.count<40 or last_edge.rms>.85 or np.linalg.norm(last_edge.translation)>.08
            or rotation_angle(last_edge.rotation)>6 or rotation_angle(end_r.T @ last_edge.rotation)>7
            or np.linalg.norm(end_t-last_edge.translation)>.15
            or max(rotation_angle(p[1]) for p in poses)<9):
        return poses, None
    delta = last_edge.rotation @ end_r.T
    observed = last_edge.translation
    correction = observed - delta @ end_t
    duration = rows[-1]["time"]-rows[0]["time"]
    if duration<4:
        return poses, None
    output = []
    for (seg, r, t), row in zip(poses, rows):
        alpha = (row["time"]-rows[0]["time"])/duration
        d = mat(vec(delta)*alpha)
        output.append((seg, d @ r, d @ t+alpha*correction))
    return output, dict(inliers=last_edge.count, rms_px=last_edge.rms, initial_gap_mm=float(np.linalg.norm(end_t)*1000),
                        fitted_gap_mm=float(np.linalg.norm(observed)*1000), correction_deg=float(rotation_angle(delta)))


def stabilised(poses, times, sigma=.42):
    """Gaussian mean on SO(3), without smoothing across lost tracks."""
    out = []
    times = np.array(times)
    for i, (segment, r, _) in enumerate(poses):
        lo, hi = np.searchsorted(times, [times[i]-3*sigma, times[i]+3*sigma])
        total = np.zeros((3, 3))
        for k in range(lo, hi):
            if segment == poses[k][0]:
                total += math.exp(-.5*((times[k]-times[i])/sigma)**2)*poses[k][1]
        out.append(proper_rotation(total) if np.any(total) else r)
    return out
