"""Visual cross-check for residual IMU query time. No ToF or pose reference."""
import numpy as np

from geometry import mat, vec
from slam_vio import Tracks


def _pairs(tracks, t, imu, cuts):
    # Use the same image pairs and the same scene features at every trial
    # offset. Neither a frame break nor an IMU gap may enter the search.
    groups = np.cumsum(cuts | np.r_[True, np.diff(imu.span[:len(t)]) != 0] |
                       np.r_[True, (np.diff(t) <= 0.) | (np.diff(t) > .08)])
    block = np.floor((t-t[0])/2.).astype(int)
    stride = max(1, int(round(.12/np.median(np.diff(t)))), (len(t)+255)//256)
    for i in range(0, len(t), stride):
        lo = np.searchsorted(t, t[i]-.15, side="right")-1
        if lo < 0 or not imu.span[i]:
            continue
        for dt in (.15, .35):
            j = np.searchsorted(t, t[i]+dt)
            if j >= len(t) or block[i] != block[j]:
                continue
            hi = np.searchsorted(t, t[j]+.15, side="right")
            if hi >= len(t) or groups[lo] != groups[hi]:
                continue
            _, a, b = np.intersect1d(tracks[i].ids, tracks[j].ids, assume_unique=True, return_indices=True)
            if len(a) < 64:
                continue
            sample = np.linspace(0, len(a)-1, 64, dtype=int)
            left = tracks[i].rays[a[sample]]
            right = tracks[j].rays[b[sample]]
            if min(np.min(np.ptp(x[:, :2], axis=0)) for x in (left, right)) < .20:
                continue
            if np.median(np.linalg.norm(left-right, axis=1)) < .005:
                continue
            yield i, j, left, right, block[i]


def _rotations(t, imu, arcs, ix, offsets):
    # Hermite interpolation on the local rotation vector, using measured
    # angular velocities at both ends. All queries are bracketed above.
    stamps = t[ix, None]+offsets*.001
    k = np.searchsorted(t, stamps, side="right")-1
    h = t[k+1]-t[k]
    x = ((stamps-t[k])/h)[:, :, None]
    v = arcs[k]*x*x*(3.-2.*x)+h[:, :, None]*x*(1.-x)*((1.-x)*imu.rate[k]-x*imu.rate[k+1])
    return imu.R[k] @ np.stack([mat(u) for u in v.reshape(-1, 3)]).reshape(k.shape+(3, 3))


def _residual(left, right, rotations):
    # Each pair has its own unknown translation. Estimate its direction
    # robustly as the common null direction of the epipolar planes.
    corrected = right[:, None] @ rotations.transpose(0, 1, 3, 2)
    normals = np.cross(left[:, None], corrected)
    weight = 1.
    for _ in range(3):
        H = normals.transpose(0, 1, 3, 2) @ (weight*normals)
        direction = np.linalg.eigh(H)[1][..., :1]
        scale = np.maximum(.04, 1.-(left[:, None] @ direction)**2)
        error = (normals @ direction)**2
        weight = 1./(scale+error/.0018**2)
    return np.sqrt(np.median((error/scale)[..., 0], axis=2))


def estimate(tracks, t, imu, cuts):
    """Fit in alternating two-second blocks and validate on the others.

    Positive values move the IMU queries later. Every comparison uses only
    measurements from the same local span. The 1 ms grid is not a guarantee
    of timestamp accuracy or exposure synchronization.
    """
    if (len(t) < 80 or t[-1]-t[0] < 7.99 or not imu.span.any() or np.any(np.diff(t) <= 0)):
        return dict(reason="short_or_invalid_clock")
    pairs = list(_pairs(tracks, t, imu, cuts))
    if len(pairs) < 48:
        return dict(reason="too_few_visual_pairs", pairs=len(pairs))
    ix, jx, left, right, blocks = (np.stack(x) for x in zip(*pairs))
    left = left/np.linalg.norm(left, axis=2, keepdims=True)
    right = right/np.linalg.norm(right, axis=2, keepdims=True)
    test = (blocks % 2) == 1
    info = dict(training_pairs=int((~test).sum()), validation_pairs=int(test.sum()))
    for side in (~test, test):
        if side.sum() < 20 or len(np.unique(blocks[side])) < 2:
            return dict(info, reason="insufficient_temporal_support")
        if np.median(np.linalg.norm(imu.rate[ix[side]]-imu.rate[jx[side]], axis=1)) < .015:
            return dict(info, reason="insufficient_rotation_change")
    mid = (t[ix] < np.median(t[ix]))
    rotations = imu.R[:len(t)]
    arcs = np.stack([vec(R) for R in rotations[:-1].transpose(0, 2, 1) @ rotations[1:]])

    def curve(offsets):
        a, b = (_rotations(t, imu, arcs, ids, offsets) for ids in (ix, jx))
        errors = _residual(left, right, a.transpose(0, 1, 3, 2) @ b)
        return np.array([np.median(errors[side], axis=0) for side in (~test, test, mid, ~mid)])
    grid = np.arange(-150, 151, 5)
    coarse = curve(grid)
    costs = coarse[:2]
    initial = grid[np.argmin(costs, axis=1)]
    halves = grid[np.argmin(coarse[2:], axis=1)]
    info["half_offsets_ms"] = halves.tolist()
    if np.max(abs(initial)) >= 145:
        return dict(info, reason="edge_of_search")
    if abs(initial[0]-initial[1]) > 10:
        return dict(info, reason="disjoint_minima", interval_ms=initial.tolist())
    if np.max(abs(halves-initial[0])) > 10:
        return dict(info, reason="offset_changes_over_time")
    fine = np.arange(initial[0]-10, initial[0]+11)
    errors = curve(fine)[:2]
    k, m = np.argmin(errors, axis=1)
    best = fine[k]
    old = costs[:, len(grid)//2]
    after = errors[:, k]
    apart = costs[:, abs(grid-best) >= 25].min(1)
    info.update(proposal_ms=int(best), validation_ms=int(fine[m]), before=old.tolist(), after=after.tolist(),
                alternative=apart.tolist())
    if max(abs(best), abs(fine[m])) >= 145:
        return dict(info, reason="edge_of_search")
    if abs(best-fine[m]) > 3:
        return dict(info, reason="inconsistent_offset")
    if max(after) > .0018 or np.any(apart < after*1.2+.00003):
        return dict(info, reason="weak_minimum")
    if abs(best) < 3 or np.any(after >= old*.8-.00002):
        return dict(info, reason="no_clear_improvement")
    return dict(info, reason="accepted")


def check(source, progress):
    """Preview only. Do not seed optical flow with the timing being tested."""
    if source.imu is None:
        return dict(reason="no_valid_imu")
    if not source.imu.span.any():
        # Valid chip samples still need an IMU-to-camera rotation.
        return dict(reason=getattr(source.imu, "info", {}).get("reason") or "no_valid_imu")
    if np.any(np.diff(source.times) <= 0):
        return dict(reason="non_monotonic_time")
    n = min(1200, int(np.searchsorted(source.times, 30., side="right")))
    if n < 80 or source.times[n-1] < 7.99:
        return dict(reason="short_or_invalid_clock")
    tracker = Tracks(source.camera, source.info["alignment"]["readout_ms"])
    tracks = []
    for i in range(n):
        tracks.append(tracker.observe(source.gray(i), source.imu.rate[i], source.cuts[i]))
        if i % 24 == 0:
            progress("timing", i+1, n)
    return estimate(tracks, source.times[:n], source.imu, source.cuts[:n])
