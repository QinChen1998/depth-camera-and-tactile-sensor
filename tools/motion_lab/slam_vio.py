"""Offline, overlapping-window metric reconstruction from monocular tracks and IMU.

No ToF, scene dimensions, closing priors or ground truth in the inertial scale
estimator. Degenerate windows produce an explicit reason, never a unit-size map.
"""
from dataclasses import dataclass

import cv2 as cv
import numpy as np

from slam_imu import row_correct


@dataclass
class Pose:
    R: np.ndarray          # local optical frame -> world
    p: np.ndarray          # camera centre in metres
    segment: int           # uninterrupted odometry, even after graph merging
    method: str
    inliers: int
    rms: float
    landmarks: tuple = None   # observed pixels, optical XYZ (not ToF measurements)
    component: int = 0


@dataclass
class Observed:
    ids: np.ndarray
    xy: np.ndarray
    rays: np.ndarray


class Tracks:
    """Keep unique feature IDs through adjacent frames. Replace lost points."""
    def __init__(self, camera, readout_ms):
        self.camera = camera
        self.readout_ms = readout_ms
        self.last = None
        self.counter = 0

    @staticmethod
    def _photometric_match(previous, current):
        """Temporary matching image for an exposure step. Never recolor the map."""
        if abs(cv.mean(previous)[0]-cv.mean(current)[0]) <= 6. or current.std() <= 12:
            return current
        x, y = [np.bincount(f[::3, ::3].ravel(), minlength=256) for f in (previous, current)]
        a, b = np.cumsum(x)-x*.5, np.cumsum(y)-y*.5
        lookup = np.interp(b, a, np.arange(256)).round().astype(np.uint8)
        return cv.LUT(current, lookup)

    def observe(self, gray, omega, reset, relative=None):
        h, w = gray.shape
        xy = np.empty((0, 2), np.float32)
        ids = np.empty(0, np.int32)
        if not reset and self.last is not None and len(self.xy):
            params = dict(winSize=(23, 23), maxLevel=3)
            p = self.xy[:, None, :]
            target = self._photometric_match(self.last, gray)
            guess = reverse = None
            if relative is not None:
                predicted = self.camera.rays(p) @ relative
                if np.min(predicted[:, 2]) > .15:
                    params["flags"] = cv.OPTFLOW_USE_INITIAL_FLOW
                    guess = self.camera.project(predicted).reshape(-1, 1, 2).astype(np.float32)
                    reverse = p.copy()
            q, ok, err = cv.calcOpticalFlowPyrLK(self.last, target, p, guess, **params)
            back, ok2, _ = cv.calcOpticalFlowPyrLK(target, self.last, q, reverse, **params)
            x, y = q[:, 0].T
            keep = ((ok[:, 0] == 1) & (ok2[:, 0] == 1) & (err[:, 0] < 28)
                    & (np.linalg.norm((p-back)[:, 0], axis=1) < .9)
                    & (x >= 9) & (x < w-9) & (y >= 9) & (y < h-9))
            xy, ids = q[keep, 0], self.ids[keep]
        if len(ids) < 475:
            radius = max(6, round(w/68))
            mask = np.full(gray.shape, 255, np.uint8)
            for x, y in np.rint(xy).astype(int):
                cv.circle(mask, (int(x), int(y)), radius, 0, -1)
            add = cv.goodFeaturesToTrack(gray, 500-len(ids), .005, radius, mask=mask, blockSize=5)
            if add is not None:
                xy = np.vstack((xy, add[:, 0]))
                ids = np.r_[ids, np.arange(self.counter, self.counter+len(add), dtype=np.int32)]
                self.counter += len(add)
        self.last, self.xy, self.ids = gray, xy, ids
        rays = row_correct(self.camera.rays(xy), xy, h, omega, self.readout_ms)
        return Observed(ids, xy, rays)


def scale_fit(t, visual, inertial):
    """Fit metre/unit after eliminating initial position, velocity and gravity.

    Use a uniform time grid so small camera interval changes do not turn a
    constant velocity or a constant gravity vector into scale information.
    """
    if len(t) < 32 or t[-1]-t[0] < 2.4:
        return dict(reason="short_window")
    grid = np.arange(t[0], t[-1], 1./30)
    def resample(y):
        return np.stack([np.interp(grid, t, a) for a in y.T], axis=1)
    v, u = resample(visual), resample(inertial)
    fits = []
    for h in (15, 24, 30, 45):
        if len(grid)-2*h < 30:
            continue
        def centred(x):
            d = x[2*h:]-2*x[h:-h]+x[:-2*h]
            return d-d.mean(axis=0)
        a, b = centred(v), centred(u)
        xx, yy = np.sum(a*a), np.sum(b*b)
        excitation = np.sqrt(yy/len(b))*(30./h)**2
        if xx < 1.e-8 or excitation < .002:
            continue
        xy = np.sum(a*b)
        corr, scale = xy/np.sqrt(xx*yy), xy/xx
        fits.append((float(corr), float(scale), float(excitation)))
    if not fits:
        return dict(reason="insufficient_acceleration")
    corr, scale, excitation = max(fits)
    result = dict(correlation=corr, excitation_m_s2=excitation)
    if corr < .68 or not .05 < scale < 20:
        return dict(result, reason="inconsistent_acceleration")
    good = [s for c, s, _ in fits if c >= max(.60, corr-.12) and s > 0]
    if len(good) < 2 or np.ptp(good) > .35*scale:
        return dict(result, reason="unstable_scale")
    return dict(result, scale_m=float(np.median(good)), reason="accepted")


def reconstruct(rays, rotations, focal):
    """Alternating robust fit of translation and landmark depth with a free scale.

    In the anchor camera frame, z_j*(q_0j-q_ij) = p_i,xy - q_ij*p_i,z.
    Only a single arbitrary median-depth gauge is applied over a window.
    """
    v = np.einsum("nij,nkj->nki", rotations, rays)
    valid = np.all(v[:, :, 2] > .2, axis=0)
    if np.count_nonzero(valid) < 32:
        return None
    uv = v[:, valid, :2]/v[:, valid, 2:]
    delta = uv[0]-uv
    if np.percentile(np.linalg.norm(delta, axis=2), 85)*focal < 2.:
        return None
    depth = np.ones(uv.shape[1])
    w = np.ones(uv.shape[:2])
    for iteration in range(12):
        y = delta*depth[None, :, None]
        norm = w.sum(axis=1, keepdims=True)
        mu, my = (np.einsum("ij,ijk->ik", w, x)/norm for x in (uv, y))
        du = uv-mu[:, None, :]
        var = np.einsum("ij,ijk,ijk->i", w, du, du)
        if np.any(var < .0025*norm[:, 0]):
            return None
        z = -np.einsum("ij,ijk,ijk->i", w, du, y-my[:, None, :])/var
        xy = my+mu*z[:, None]
        shift = xy[:, None, :]-uv*z[:, None, None]
        num = np.einsum("ij,ijk,ijk->j", w, delta, shift)
        den = np.einsum("ij,ijk,ijk->j", w, delta, delta)
        depth = np.clip(num/np.maximum(den, 1.e-10), .1, 10.)
        unit = np.median(depth)
        depth /= unit
        residual = focal*np.linalg.norm(delta-shift/(unit*depth[None, :, None]), axis=2)
        w = 1./(1.+(residual/(2.0 if iteration < 4 else .85))**2)
    return np.c_[xy, z]/unit, depth, residual, valid


@dataclass
class Window:
    start: int
    stop: int
    R: np.ndarray
    p: np.ndarray
    points: np.ndarray
    observations: np.ndarray
    errors: np.ndarray
    fit: dict

    def landmarks(self, j):
        return (self.points-self.p[j]) @ self.R[j]


def fit_window(tracks, t, imu, focal, i, stop, ids):
    indices = np.stack([np.searchsorted(x.ids, ids) for x in tracks[i:stop]])
    b = np.stack([x.rays[rows] for x, rows in zip(tracks[i:stop], indices)])
    R = imu.R[i].T @ imu.R[i:stop]
    solution = reconstruct(b, R, focal)
    if solution is None:
        return None
    p, depth, err, keep = solution
    good = (np.median(err, axis=0) < 1.5) & (np.percentile(err, 90, axis=0) < 3.0)
    if np.sum(good) < max(30, .4*len(ids)):
        return None
    start_rays = b[0, keep][good]
    points = start_rays*(depth[good]/start_rays[:, 2])[:, None]
    fit = scale_fit(t[i:stop], p, imu.integral[i:stop] @ imu.R[i])
    return Window(i, stop, R, p, points, indices[:, keep][:, good], err[:, good], fit)


def windows(tracks, frames, imu, camera, cuts):
    """Bound working sets and never interpolate across a clock or tracking break."""
    accepted, failed = [], []
    i, n = 0, len(frames)
    while i < n:
        if not imu.span[i] or len(tracks[i].ids) < 32:
            i += 1
            continue
        initial = tracks[i].ids
        stop = i+1
        ids = initial
        while (stop < min(n, i+540) and frames[stop]-frames[i] < 18
               and not cuts[stop] and imu.span[stop] == imu.span[i]):
            both = np.intersect1d(initial, tracks[stop].ids, assume_unique=True)
            if len(both) < 40:
                break
            ids = both
            stop += 1
        window = None
        if frames[stop-1]-frames[i] >= 2.4 and stop-i >= 32:
            window = fit_window(tracks, frames, imu, camera.K[0, 0], i, stop, ids)
        if window is None:
            reason = "short_tracks" if frames[stop-1]-frames[i] < 2.4 else "weak_parallax_or_fit"
            failed.append(dict(first=i, last=stop-1, reason=reason))
            i += min(30, stop-i)
        else:
            accepted.append(window)
            i = stop if stop == n or cuts[stop] or imu.span[stop] != imu.span[i] else stop-min(30, (stop-i)//4)
    return accepted, failed


def trajectory(n, tracks, fitted, scales=None):
    """Join only through frames seen by both windows, never by time alone."""
    poses, count, last_written = [None]*n, 0, -1
    for win in fitted:
        scale = win.fit.get("scale_m") if scales is None else scales.get(win.start)
        if scale is None:
            continue
        i, stop = win.start, win.stop
        base = None
        for j in range(stop-i):
            if poses[i+j] is not None:
                # Carry the most recent common frame through an overlap. A
                # hole splits the gauge even when both windows see some points.
                anchor = poses[i+j]
                base = anchor.R @ win.R[j].T
                origin = anchor.p-base @ (scale*win.p[j])
                continue
            if i+j < last_written:
                # A later window cannot backfill a hole between two already
                # initialized origins. Resume at its last shared observation.
                base = None
                continue
            good = win.errors[j] < 2.5
            local = win.landmarks(j)*scale
            good &= (local[:, 2] > .03) & (local[:, 2] < 30)
            if np.sum(good) < max(20, .5*len(good)):
                base = None
                continue
            if base is None:
                count += 1
                base = win.R[j].T
                origin = -base @ (scale*win.p[j])
            rms = float(np.sqrt(np.mean(win.errors[j, good]**2)))
            xy = tracks[i+j].xy[win.observations[j, good]]
            poses[i+j] = Pose(base @ win.R[j], origin+base @ (scale*win.p[j]), count,
                              "vio" if scales is None else "tof_scale", int(good.sum()), rms, (xy, local[good]))
            last_written = i+j
    return poses
