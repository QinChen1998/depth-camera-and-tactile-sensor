"""Offline RGB-clock alignment and IMU integration. No timing is inferred from ToF."""
import json
from dataclasses import dataclass
from pathlib import Path

import cv2 as cv
import numpy as np

from geometry import mat
from streams import norm_squared, require, rotation


# Conservative file-analysis threshold, comparable to one frame at 30 Hz.
# It bounds arrival jitter, not the unknown exposure-to-decode delay.
MAX_CLOCK_SPREAD_MS = 30.


@dataclass
class Inertial:
    span: np.ndarray
    R: np.ndarray       # RGB camera to arbitrary local world, per continuous IMU span
    integral: np.ndarray  # camera displacement up to initial velocity and constant gravity
    rate: np.ndarray    # bias-corrected angular velocity in RGB coordinates
    info: dict


def _number(value, bound):
    require(type(value) in (int, float) and abs(value) <= bound, "Invalid SLAM calibration value")
    return float(value)


def profile(path=None):
    """Optional, independently measured rig calibration. Times are relative to the arrival model."""
    if not path:
        return {}
    path = Path(path)
    require(path.stat().st_size < 16384, "Calibration file too large")
    doc = json.loads(path.read_text(encoding="utf-8-sig"))
    allowed = {"format", "camera_from_imu_wxyz", "imu_in_camera_m", "offset_ms", "readout_ms",
               "gyro_bias_rad_s", "accel_bias_m_s2"}
    require(isinstance(doc, dict) and doc.get("format") == "cxwl-slam-rig-v1"
            and not set(doc).difference(allowed), "Unsupported SLAM calibration")
    require(abs(norm_squared(doc.get("camera_from_imu_wxyz"), 4)-1.) < .001,
            "Expected unit quaternion from chip to optical frame")
    for key, bound in (("imu_in_camera_m", .5), ("gyro_bias_rad_s", .2), ("accel_bias_m_s2", 2.)):
        if key in doc or key == "imu_in_camera_m":
            require(norm_squared(doc.get(key), 3) < bound**2, "Bad "+key)
    _number(doc.get("offset_ms"), 500)
    _number(doc.get("readout_ms", 0.), 100)
    return doc


def clock(rec, video, cfg, reference="imu"):
    """Map decode times to the board by the median delay of each callback stream.

    The mapping is an approximation. Assess the spread separately, never label
    a good fit as exposure sync. Keep integer ns until after origin removal.
    """
    origin = rec.events[reference][0].source_ns
    if getattr(rec, "sync_hz", 0):
        offset = cfg.get("offset_ms", 0.)
        times = np.array([v.source_ns-origin for v in video], dtype=float)*1.e-9+offset*.001
        return times, origin, dict(model="SYN1_board_monotonic", offset_ms=offset,
                                   readout_ms=cfg.get("readout_ms", 0.), hardware_synchronized=False)
    board = [e for e in rec.events[reference] if e.elapsed_ns <= video[-1].elapsed_ns+500000000]
    def lag(events, first):
        delta = np.array([e.elapsed_ns-(e.source_ns-first) for e in events], np.int64)
        middle = np.median(delta)
        return middle, float(np.percentile(np.abs(delta-middle), 95)*1.e-6)
    rgb_base = video[0].source_ns
    host_lag, host_spread = lag(video, rgb_base)
    board_lag, board_spread = lag(board, origin) if board else (0., None)
    offset = cfg.get("offset_ms", 0.)
    t = np.array([(v.source_ns-rgb_base) for v in video], dtype=float)
    t = (t+host_lag-board_lag)*1.e-9+offset*.001
    info = dict(model="decode_to_"+reference+"_arrival_median", offset_ms=offset,
                rgb_lag_p95_ms=host_spread, board_lag_p95_ms=board_spread,
                readout_ms=cfg.get("readout_ms", 0.), hardware_synchronized=False,
                spread_limit_ms=MAX_CLOCK_SPREAD_MS)
    if not board:
        info["reason"] = "no_clock_overlap"
    elif host_spread+board_spread > MAX_CLOCK_SPREAD_MS:
        info["reason"] = "unstable_clock"
    return t, origin, info


def _rest_bias(t, gyro, acc, spans):
    # Require a stable interval, not just a small angular speed. Prefer the
    # recorder's prior because steady rotation alone cannot be distinguished.
    for i in range(0, len(t), 50):
        j = np.searchsorted(t, t[i]+.5)
        if j >= len(t):
            break
        w, a = gyro[i:j], acc[i:j]
        if (j-i >= 40 and spans[i] == spans[j] and np.linalg.norm(np.mean(w, 0)) < .1
                and np.linalg.norm(w.std(0)) < .015 and np.linalg.norm(a.std(0)) < .09
                and abs(np.linalg.norm(a.mean(0))-9.80665) < .4):
            return w.mean(0)
    return None


def visual_rest_bias(t, gyro, acc, spans, frames, gray):
    """Use stationary image evidence to separate bias from constant rotation.

    Short IMU averages tolerate high-frequency vibration while bounding
    changes in the mean specific force and angular velocity. Reject a blank
    wall or a moving background even when the IMU variance alone is low.
    """
    if len(t) < 80 or len(frames) < 3:
        return None
    best = None
    continuous = np.cumsum(np.r_[0, (np.diff(frames) > .15) | (np.diff(frames) <= 0)])
    i = 0
    while i < len(frames) and frames[i]-frames[0] < 18.:
        start = frames[i]
        j = int(np.searchsorted(frames, start+.20))
        left = int(np.searchsorted(t, start))
        if j >= len(frames) or left >= len(t):
            break
        image = gray(i)
        keys = cv.goodFeaturesToTrack(image, 180, .01, 10)
        if keys is None or len(keys) < 45 or np.min(np.ptp(keys[:, 0], axis=0)) < .3*min(image.shape):
            i = j
            continue
        while j < len(frames) and frames[j]-start <= 4.:
            right = int(np.searchsorted(t, frames[j]))
            if right >= len(t) or spans[right] != spans[left] or continuous[i] != continuous[j]:
                break
            moved, valid, err = cv.calcOpticalFlowPyrLK(image, gray(j), keys, None, winSize=(19, 19), maxLevel=3)
            ok = (valid[:, 0] == 1) & (err[:, 0] < 24.)
            if (np.sum(ok) < len(keys)*.7
                    or np.percentile(np.linalg.norm((moved-keys)[ok, 0], axis=1), 75) > .9):
                break
            duration = frames[j]-start
            if duration >= .79 and right-left >= 80:
                raw = np.column_stack((gyro[left:right], acc[left:right]))
                blocks = max(4, int(round(duration/.10)))
                low = np.array([b.mean(0) for b in np.array_split(raw, blocks)])
                mean = raw.mean(0)
                if (np.linalg.norm(mean[:3]) > .15 or abs(np.linalg.norm(mean[3:])-9.80665) > .45
                        or np.linalg.norm(low[:, :3].std(0)) > .012
                        or np.linalg.norm(low[:, 3:].std(0)) > .12):
                    break
                if best is None or duration > best[0]:
                    best = (float(duration), mean[:3], [i, j])
            j = int(np.searchsorted(frames, frames[j]+.20-1.e-6))
        if best is not None and best[0] >= 2.:
            break
        i = max(i+1, j)
    return best


def _integral(t, a):
    return np.vstack((np.zeros(3), np.cumsum(.5*(a[1:]+a[:-1])*np.diff(t)[:, None], axis=0)))


def _block(t, gyro, acc, query, lever):
    """Trapezoidal integration within one valid interval. Never extrapolate."""
    delta = .5*(gyro[1:]+gyro[:-1])*np.diff(t)[:, None]
    R = np.empty((len(t), 3, 3))
    R[0] = np.eye(3)
    for i, v in enumerate(delta):
        R[i+1] = R[i] @ mat(v)
    world = np.einsum("nij,nj->ni", R, acc)
    # Gravity and any constant world-frame offset cancel in the scale fit.
    p = _integral(t, _integral(t, world-world[0]))
    left = np.searchsorted(t, query, side="right").clip(1, len(t)-1)-1
    fraction = (query-t[left])/(t[left+1]-t[left])
    at = R[left] @ np.stack([mat(d) for d in delta[left]*fraction[:, None]])
    def interpolate(v):
        return v[left]+(v[left+1]-v[left])*fraction[:, None]
    # p_IMU = p_camera + R_world_camera * t_camera_imu
    return at, interpolate(p)-at @ lever, interpolate(gyro)


def integrate(rec, frames, origin, cfg, seconds=None, gray_at=None, bias_correction=None, clock_rejection=None,
              initial_camera_bias=None):
    n = len(frames)
    out = Inertial(np.zeros(n, int), np.tile(np.eye(3), (n, 1, 1)),
                   np.zeros((n, 3)), np.zeros((n, 3)), {})
    if clock_rejection:
        out.info.update(reason=clock_rejection, covered_rgb=0)
        return out
    # An explicitly supplied rig bias is expressed on the raw chip axes.
    kwargs = {"correct_accel": False} if "accel_bias_m_s2" in cfg else {}
    t, gyro, acc, spans = rec.imu(seconds, origin_ns=origin, **kwargs)
    mount = rotation(cfg["camera_from_imu_wxyz"]) if cfg else rec.mount
    lever = np.asarray(cfg.get("imu_in_camera_m", [0.]*3))
    out.info.update(valid_samples=len(t), mount="rig" if cfg else "recorded" if mount is not None else "missing",
                    lever_arm_measured=bool(cfg), imu_in_camera_m=lever.tolist() if cfg else None)
    if len(t) < 2 or mount is None:
        out.info["reason"] = "missing_mount" if mount is None else "no_valid_imu"
        return out
    seed = rec.meta["initial_pose"]
    if "gyro_bias_rad_s" in cfg:
        bias, source = np.array(cfg["gyro_bias_rad_s"]), "rig"
    elif seed and rec.mount is not None:
        bias, source = rec.mount.T @ np.array(seed["gyro_bias_rad_s"]), "recorded"
    elif rec.meta.get("imu_correction"):
        bias, source = np.array(rec.meta["imu_correction"]["gyro_bias_rad_s"]), "multi_position"
    elif initial_camera_bias is not None:
        bias, source = mount.T @ initial_camera_bias, "visual_motion_candidate"
    elif gray_at is not None:
        candidate = visual_rest_bias(t, gyro, acc, spans, frames, gray_at)
        bias, source = None, "visual_rest_candidate"
        if candidate is not None:
            out.info["rest_duration_s"], bias, out.info["rest_frames"] = candidate
    else:
        bias, source = _rest_bias(t, gyro, acc, spans), "stationary_candidate"
    if bias is None:
        out.info["reason"] = "no_gyro_bias"
        return out
    if bias_correction is not None:
        bias = bias+mount.T @ bias_correction
        source += "_visual_refinement"
    out.info.update(bias_source=source, gyro_bias_rad_s=bias.tolist())
    w = (gyro-bias) @ mount.T
    a = (acc-np.array(cfg.get("accel_bias_m_s2", [0.]*3))) @ mount.T
    cuts = np.r_[0, 1+np.flatnonzero(np.diff(spans)), len(t)]
    # The complete row exposure window must lie inside the same valid span.
    margin = abs(cfg.get("readout_ms", 0.))*.0005
    for i, j in zip(cuts, cuts[1:]):
        if j-i < 2:
            continue
        lo = np.searchsorted(frames, t[i]+margin)
        hi = np.searchsorted(frames, t[j-1]-margin, side="right")
        if hi <= lo:
            continue
        out.R[lo:hi], out.integral[lo:hi], out.rate[lo:hi] = _block(
            t[i:j], w[i:j], a[i:j], frames[lo:hi], lever)
        out.span[lo:hi] = spans[i]
    out.info.update(covered_rgb=int(np.count_nonzero(out.span)), spans=len(cuts)-1)
    if not out.span.any():
        out.info["reason"] = "no_clock_overlap"
    return out


def row_correct(rays, pixels, height, rate, readout_ms):
    """Rotate each bearing to mid-readout. Signed time specifies line order."""
    speed = np.linalg.norm(rate)
    if not readout_ms or speed < 1.e-9 or not len(rays):
        return rays
    dt = ((pixels[:, 1:2]+.5)/height-.5)*(.001*readout_ms)
    axis = rate/speed
    s, c = np.sin(speed*dt), np.cos(speed*dt)
    return rays*c+np.cross(axis, rays)*s+np.outer(rays @ axis, axis)*(1.-c)
