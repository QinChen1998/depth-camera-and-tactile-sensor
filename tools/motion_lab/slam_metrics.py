"""Offline scoring only. Never feed a reference trajectory to tracking or mapping."""
from collections import Counter
import numpy as np

from geometry import rotation_angle
from inertial import proper_rotation


def distribution(data):
    if not len(data):
        return None
    v = np.asarray(data, float)
    return dict(median=float(np.median(v)), p95=float(np.percentile(v, 95)),
                rmse=float(np.sqrt(np.mean(v**2))), maximum=float(np.max(v)))


def coverage(poses, times):
    """Keep individual tracking runs distinct, even after verified recovery."""
    counts = Counter(p.component for p in poses if p)
    present = [i for i, p in enumerate(poses) if p is not None]
    result = dict(frames=len(poses), located=len(present), coverage=len(present)/len(poses),
                  first_located_time_s=float(times[present[0]]) if present else None,
                  components=len(counts), segments=len({p.segment for p in poses if p}),
                  main_component=counts.most_common(1)[0][0] if counts else None,
                  main_component_frames=max(counts.values(), default=0))
    last = 0
    longest = lost = 0
    for j in range(1, len(poses)+1):
        if j < len(poses):
            a, b = poses[j-1], poses[j]
            if (a is None and b is None) or (a and b and a.segment == b.segment):
                continue
        if poses[last]:
            longest = max(longest, j-last)
        else:
            lost = max(lost, j-last)
        last = j
    result.update(longest_track_frames=longest, longest_track_fraction=longest/len(poses),
                  longest_loss_frames=lost)
    return result


def turn_metrics(poses, times, reference, trace):
    """Stratify already scored positions by frame-to-frame reference rotation.

    Reuse the one global SE(3) alignment. Count missing frame pairs even if
    there is no trajectory at all in the fastest part of the recording.
    """
    speeds, position, rotation = [], [], []
    for j in range(1, len(times)):
        i = j-1
        dt = times[j]-times[i]
        if not 0. < dt <= .15 or reference[i] is None or reference[j] is None:
            continue
        change = reference[i][0].T @ reference[j][0]
        speeds.append(float(rotation_angle(change)/dt))
        if i in trace and j in trace and poses[i].segment == poses[j].segment:
            position.append(trace[j][3]*.01)
            rotation.append(float(rotation_angle(change.T @ poses[i].R.T @ poses[j].R)))
        else:
            position.append(np.nan)
            rotation.append(np.nan)
    v, p, r = map(np.asarray, (speeds, position, rotation))
    ranges = []
    for rate in (30, 45, 60, 90):
        mask = v >= rate
        tracked = mask & np.isfinite(p)
        ranges.append(dict(at_least_deg_s=rate, reference_pairs=int(mask.sum()), tracked_pairs=int(tracked.sum()),
                           end_position_m=distribution(p[tracked]), step_rotation_deg=distribution(r[tracked])))
    return dict(reference_deg_s=distribution(v), thresholds=ranges)


def score(poses, times, reference, horizon=1., *, trace=None):
    """SE(3) ATE and body-relative RPE for one connected map, with no scale fitting.

    reference[i] is (optical-to-world rotation, optical centre) at the frame
    timestamp, or None outside reference coverage. RPE never spans a break.
    If requested, trace receives only the rigidly aligned samples used for ATE.
    """
    if not poses or len(poses) != len(times) or len(poses) != len(reference) or horizon <= 0:
        raise ValueError("Expected aligned nonempty pose and reference sequences")
    times = np.asarray(times, float)
    out = coverage(poses, times)
    ids = [i for i, p in enumerate(poses)
           if p and p.component == out["main_component"] and reference[i] is not None]
    out.update(scored_frames=len(ids), relative_period_s=horizon)
    if len(ids) < 3:
        return out
    measured = np.array([poses[i].p for i in ids])
    truth = np.array([reference[i][1] for i in ids])
    p = measured-measured.mean(0)
    q = truth-truth.mean(0)
    cov = q.T @ p
    if np.linalg.matrix_rank(cov, tol=1.e-10) >= 2:
        R = proper_rotation(cov)
        out["alignment"] = "rigid_se3"
    else:
        first = ids[0]
        R = reference[first][0] @ poses[first].R.T
        out["alignment"] = "first_rotation_and_centroids"
    delta = p @ R.T-q
    if trace is not None:
        for index, point, error in zip(ids, truth+delta, np.linalg.norm(delta, axis=1)):
            trace[index] = [*point.round(5).tolist(), round(float(error)*100., 3), poses[index].segment]
    out.update(ate_m=distribution(np.linalg.norm(delta, axis=1)),
               orientation_deg=distribution([rotation_angle(reference[i][0].T @ R @ poses[i].R) for i in ids]))
    # Report the independent least-squares scale diagnostic. Never use it in
    # alignment, map export, loop selection, or any of the errors above.
    denom = np.sum(q*q)
    if denom > 1.e-10:
        ratio = float(np.sum((p @ R.T)*q)/denom)
        out.update(estimated_per_reference_scale=ratio, scale_error_pct=100.*abs(ratio-1.))
    trans, rot = [], []
    valid = set(ids)
    tolerance = min(.05, .1*horizon, .5*float(np.median(np.diff(times)))+1.e-6)
    for i in ids:
        j = np.searchsorted(times, times[i]+horizon)
        k = min((k for k in (j-1, j) if i < k < len(times)),
                key=lambda k: abs(times[k]-times[i]-horizon), default=None)
        if (k not in valid or poses[i].segment != poses[k].segment
                or abs(times[k]-times[i]-horizon) > tolerance):
            continue
        a, b = poses[i], poses[k]
        (r0, p0), (r1, p1) = reference[i], reference[k]
        trans.append(np.linalg.norm(a.R.T @ (b.p-a.p)-r0.T @ (p1-p0)))
        rot.append(rotation_angle((r0.T @ r1).T @ a.R.T @ b.R))
    out.update(rpe_pairs=len(trans), rpe_m=distribution(trans), rpe_deg=distribution(rot))
    return out
