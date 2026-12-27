"""Offline calibration diagnostics from a fixed metric target and an IMU."""
import cv2 as cv
import numpy as np

from geometry import mat, vec
from inertial import calibration, _intervals
from streams import rotation


def _allan_fit(rows, key, axis, walk, duration):
    """Fit an Allan power law only where a contiguous sequence supports it.

    The white density is sigma(tau)*sqrt(tau). For a Wiener bias process
    the driving density is sigma(tau)*sqrt(3/tau). Check the unconstrained
    slope before reporting an amplitude using the physical fixed slope.
    """
    if walk and duration < 600.:
        return dict(value=None, reason="short_for_bias_walk")
    points = [(r["seconds"], r[key][axis]) for r in rows if r["groups"] >= 64
              and (r["seconds"] >= .25 if walk else r["seconds"] <= 1.)]
    if len(points) < 5:
        return dict(value=None, reason="too_few_supported_scales")
    exponent, anchor = (.5, 3.) if walk else (-.5, 1.)
    best, quality = None, None
    for count in range(len(points), 4, -1):
        for i in range(len(points)-count+1):
            tau, deviations = np.array(points[i:i+count]).T
            if (walk and tau[-1] < 3.) or np.min(deviations) <= 0.:
                continue
            x, y = np.log(tau/anchor), np.log(deviations)
            u = x-x.mean()
            slope = float(u @ (y-y.mean())/(u @ u))
            log_density = y-exponent*x
            residual = float(log_density.std())
            if abs(slope-exponent) > .10 or residual > .09:
                continue
            # Prefer longer support, breaking ties in favour of the closest fit.
            if quality is None or residual < quality:
                quality = residual
                best = dict(value=float(np.exp(log_density.mean())), reason="candidate_only",
                            tau_s=[float(tau[0]), float(tau[-1])], levels=count,
                            slope=slope, log_rmse=residual)
        if best is not None:
            return best
    return dict(value=None, reason="no_matching_power_law")


def _noise_candidates(rows, duration):
    result = {}
    for key, channel, unit in (("gyro_rad_s", "gyro", "rad/s"), ("accel_m_s2", "accel", "m/s^2")):
        for walk in (False, True):
            label = channel+("_bias_random_walk" if walk else "_noise_density")
            axes = {name: _allan_fit(rows, key, i, walk, duration) for i, name in enumerate("xyz")}
            result[label] = dict(unit=unit+("/s" if walk else "")+"/sqrt(Hz)", **axes)
    return result


def _regular_ticks(t, ticks, dt, step):
    """Check bounded SDK clock quantisation independently of the fitted time.

    Only a 24-bit hardware counter can corroborate this path. Test every
    contiguous 24-sample interval, including those crossing packet boundaries.
    No missing samples are filled and no measurements are resampled.
    """
    if ticks is None or len(ticks) != len(t) or np.any((ticks < 0) | (ticks >= 2**24)):
        return False
    increments = np.diff(ticks.astype(np.int64)) % 2**24
    average = float(np.mean(increments))
    if average <= 0 or np.any(increments <= 0) or np.max(np.abs(increments-average)) > 2:
        return False
    period = step/average
    return (20.e-6 <= period <= 30.e-6 and np.max(np.abs(dt/step-1)) <= .09
            and np.max(np.abs(dt/(period*increments)-1)) <= .03
            and np.max(np.abs((t[24:]-t[:-24])/(24*step)-1)) <= .01)


def stationary(t, w, a, spans, ticks=None):
    """Non-overlapping Allan deviations in SI units, reported only on a quiet span."""
    if len(t) < 100 or t[-1]-t[0] < 3.:
        return dict(accepted=False, reason="short_static_recording")
    dt = np.diff(t)
    median_step = float(np.median(dt))
    if np.ptp(spans) or not np.isfinite(dt).all() or np.any(dt <= 0.):
        return dict(accepted=False, reason="discontinuous_sampling")
    # A quantized clock alternates between integer ticks. The median interval
    # can be one tick below the long-term period. Use elapsed time for Allan tau.
    duration = float(t[-1]-t[0])
    step = duration/(len(t)-1)
    outliers = int(np.count_nonzero(np.abs(dt-median_step) > .05*median_step))
    if outliers and (outliers > .01*len(dt) or not _regular_ticks(t, ticks, dt, step)):
        return dict(accepted=False, reason="discontinuous_sampling", steps_outside_5pct=outliers)
    signals = np.column_stack((w, a))
    if not np.isfinite(signals).all():
        return dict(accepted=False, reason="invalid_measurements")
    k = max(5, round(.20/step))
    means = signals[:len(t)//k*k].reshape(-1, k, 6).mean(1)
    if (np.linalg.norm(means[:, :3].mean(0)) >= .15 or np.linalg.norm(means[:, :3].std(0)) > .01
            or np.linalg.norm(means[:, 3:].std(0)) > .10
            or abs(np.linalg.norm(means[:, 3:].mean(0))-9.80665) > .5):
        return dict(accepted=False, reason="motion_or_invalid_gravity")
    rows = []
    size = 1
    while len(t)//size >= 20:
        n = len(t)//size
        mean = signals[:n*size].reshape(n, size, 6).mean(1)
        dev = np.sqrt(.5*np.mean(np.diff(mean, axis=0)**2, axis=0))
        rows.append(dict(seconds=step*size, groups=n, gyro_rad_s=dev[:3].tolist(), accel_m_s2=dev[3:].tolist()))
        size *= 2
    return dict(accepted=True, reason="stationary_candidate", samples=len(t), duration_s=duration,
                median_hz=1./median_step, effective_hz=1./step, steps_outside_5pct=outliers,
                timing_check="verified_chip_ticks" if outliers else "uniform_intervals",
                gyro_mean_rad_s=w.mean(0).tolist(), accel_mean_m_s2=a.mean(0).tolist(),
                allan_deviation=rows, chip_noise_candidates=_noise_candidates(rows, duration))


def align(times, rotations, t, w, spans, prior=None):
    """Fit camera-from-chip rotation and residual delay. Avoid long visual gaps."""
    edges = []
    for i, stamp in enumerate(times):
        j = np.searchsorted(times, stamp+.12)
        if j < len(times) and times[j]-stamp < .21 and np.max(np.diff(times[i:j+1])) <= .12:
            R = rotations[i].T @ rotations[j]
            if np.linalg.norm(vec(R)) < .5:
                edges.append((stamp, times[j], R))
    fit = calibration(t, w, spans, edges, prior)
    if not fit["accepted"]:
        return fit
    starts, ends = np.array([(a, b) for a, b, _ in edges]).T
    rate = np.stack([vec(R)/(b-a) for a, b, R in edges])
    mean, valid = _intervals(t, w, spans, starts, ends)(fit["offset_ms"]*.001)
    bias = np.median(mean[valid]-rate[valid] @ rotation(fit["chip_to_camera_wxyz"]), axis=0)
    if np.linalg.norm(bias) >= .2:
        fit.update(accepted=False, reason="large_gyro_bias")
    fit["gyro_bias_rad_s"] = bias.tolist()
    return fit


def _double_integral(t, values, query):
    """Uniformly evaluate a trapezoidal double integral on irregular image times."""
    acc = values.reshape(len(t), -1)
    def integral(v):
        return np.vstack((np.zeros((1, v.shape[1])), np.cumsum(.5*(v[1:]+v[:-1])*np.diff(t)[:, None], axis=0)))
    both = integral(integral(acc))
    return np.column_stack([np.interp(query, t, v) for v in both.T]).reshape((len(query),)+values.shape[1:])


def _equations(stamps, R, p, times, acc, mount):
    # The accelerometer origin is p_camera + R_world_camera @ lever.
    # Second differences remove the arbitrary initial position and velocity.
    inside = (times > stamps[0]) & (times < stamps[-1])
    t = np.r_[stamps[0], times[inside], stamps[-1]]
    a = np.column_stack([np.interp(t, times, x) for x in acc.T])
    k = np.searchsorted(stamps, t, side="right").clip(1, len(stamps)-1)-1
    u = (t-stamps[k])/(stamps[k+1]-stamps[k])
    arcs = np.stack([vec(r0.T @ r1) for r0, r1 in zip(R, R[1:])])
    orientation = R[k] @ np.stack([mat(x) for x in arcs[k]*u[:, None]]) @ mount
    force = np.einsum("nij,nj->ni", orientation, a)
    W = _double_integral(t, orientation, stamps)
    residual = _double_integral(t, force, stamps)-p
    for interval in (.18, .32, .52):
        for i, x in enumerate(stamps):
            lo = np.searchsorted(stamps, x-interval, side="right")-1
            hi = np.searchsorted(stamps, x+interval)
            if lo < 0 or hi >= len(stamps):
                continue
            h, g = x-stamps[lo], stamps[hi]-x
            def diff(values):
                return 2.*((values[hi]-values[i])/g-(values[i]-values[lo])/h)/(h+g)
            yield np.column_stack((diff(R), diff(W), np.eye(3))), diff(residual), x


def lever_fit(stamps, R, p, t, a, spans, mount):
    """Robustly solve the optical lever arm, constant accelerometer bias and gravity.

    Each image and its two surrounding IMU samples must lie inside one valid
    IMU interval. Independent sub-sequences share only physical parameters.
    """
    left = np.searchsorted(t, stamps, side="right")-1
    loc = np.clip(left, 0, len(t)-2)
    valid = (left >= 0) & (left < len(t)-1) & (spans[loc] == spans[loc+1])
    groups = np.cumsum(np.r_[True, (np.diff(stamps) > .12) | (np.diff(spans[loc]) != 0)
                             | ~valid[1:] | ~valid[:-1]])
    rows = []
    for group in np.unique(groups[valid]):
        k = np.flatnonzero(valid & (groups == group))
        if len(k) < 15 or stamps[k[-1]]-stamps[k[0]] < .65:
            continue
        s = slice(loc[k[0]], loc[k[-1]]+2)
        rows.extend(_equations(stamps[k], R[k], p[k], t[s], a[s], mount))
    if len(rows) < 60:
        return dict(accepted=False, reason="too_few_continuous_views")
    H, y, ts = (np.stack(col) for col in zip(*rows))
    singular = np.linalg.svd(H.reshape(-1, 9), compute_uv=False)/np.sqrt(len(H))
    info = dict(equations=len(H), weakest_direction=float(singular[-1]))
    if singular[-1] < .025 or np.ptp(ts) < 4.:
        return dict(info, accepted=False, reason="insufficient_multi_axis_motion")

    def solve(keep):
        A, rhs = H[keep], y[keep]
        weight = np.ones(len(rhs))
        for _ in range(6):
            v = np.linalg.lstsq((A*weight[:, None, None]).reshape(-1, 9),
                                (rhs*weight[:, None]).ravel(), rcond=None)[0]
            err = np.linalg.norm(np.einsum("nij,j->ni", A, v)-rhs, axis=1)
            weight = np.sqrt(np.minimum(1., .08/np.maximum(1.e-6, err)))
        return v

    mid = np.median(ts)
    halves = [ts < mid-.65, ts > mid+.65]
    if min(m.sum() for m in halves) < 24:
        return dict(info, accepted=False, reason="insufficient_disjoint_intervals")
    v0, v1 = (solve(m) for m in halves)
    v = solve(np.ones(len(ts), bool))
    error = np.linalg.norm(np.einsum("nij,j->ni", H, v)-y, axis=1)
    drift = np.linalg.norm(v0[:3]-v1[:3])
    p80 = float(np.percentile(error, 80))
    info.update(imu_in_camera_m=v[:3].tolist(), accel_bias_m_s2=v[3:6].tolist(),
                gravity_world_m_s2=(-v[6:]).tolist(), residual_p80_m_s2=p80, half_difference_m=float(drift))
    accepted = (p80 < .22 and drift < .025 and np.linalg.norm(v[:3]) < .5
                and np.linalg.norm(v[3:6]) < 2. and abs(np.linalg.norm(v[6:])-9.80665) < .35)
    return dict(info, accepted=bool(accepted), reason="candidate_only" if accepted else "unstable_lever_or_bias")


def readout_fit(stamps, rotations, positions, pixels, target, camera, t, gyro, spans, mount, bias):
    """Signed first-to-last-row time from the residual after fitting a rigid target pose.

    Project out the pose Jacobian independently for every view, since a rigid
    pose fit absorbs some rolling-shutter motion. This linearized estimate is
    an initializer, for use only after an independent recording verifies it.
    """
    rows = []
    for i in range(1, len(stamps)-1):
        k = np.searchsorted(t, stamps[i])
        if (not 0 < k < len(t) or spans[k-1] != spans[k]
                or not 0. < stamps[i+1]-stamps[i-1] < .23):
            continue
        R = rotations[i]
        speed = R.T @ (positions[i+1]-positions[i-1])/(stamps[i+1]-stamps[i-1])
        alpha = (stamps[i]-t[k-1])/(t[k]-t[k-1])
        rate = mount @ ((1.-alpha)*gyro[k-1]+alpha*gyro[k]-bias)
        optical = (target-positions[i]) @ R
        velocity = -np.cross(rate, optical)-speed
        ref, jac = cv.projectPoints(target, vec(R.T), -R.T @ positions[i], camera.K, camera.D)
        residual = (pixels[i]-ref.reshape(-1, 2)).ravel()
        flow = (camera.project(optical+velocity*.0005)-camera.project(optical-velocity*.0005))*1000.
        row = (pixels[i][:, 1:]+.5)/camera.height-.5
        column = (flow*row).ravel()
        Q = np.linalg.qr(jac[:, :6])[0]
        column -= Q @ (Q.T @ column)
        residual -= Q @ (Q.T @ residual)
        if np.linalg.norm(column) > 6.:
            rows.append((column, residual))
    if len(rows) < 24:
        return dict(accepted=False, reason="insufficient_readout_excitation")

    def solve(subset):
        u, v = (np.concatenate(x) for x in zip(*subset))
        weight = np.ones(len(u))
        for _ in range(5):
            seconds = np.sum(weight*u*v)/np.sum(weight*u*u)
            weight = np.minimum(1., .4/np.maximum(1.e-6, abs(v-u*seconds)))
        return float(1000.*seconds)

    result = solve(rows)
    difference = abs(solve(rows[:len(rows)//2])-solve(rows[len(rows)//2:]))
    limit_ms = min(100., float(np.median(np.diff(stamps)))*1200.)
    accepted = abs(result) < limit_ms and difference < 4.
    return dict(accepted=accepted, reason="candidate_only" if accepted else "readout_unstable",
                readout_ms=result, half_difference_ms=difference, views=len(rows))


def compensate(stamps, rotations, positions, pixels, target, camera, t, gyro, spans, mount, bias, readout_ms):
    """Refit target poses at central-row time using the previously estimated readout."""
    corrected = []
    next_R, next_p = [], []
    for i, R in enumerate(rotations):
        k = np.searchsorted(t, stamps[i])
        start, end = max(0, i-1), min(len(stamps)-1, i+1)
        if (not 0 < k < len(t) or spans[k-1] != spans[k]
                or not 0. < stamps[end]-stamps[start] < .23):
            corrected.append(pixels[i])
            next_R.append(R)
            next_p.append(positions[i])
            continue
        speed = R.T @ (positions[end]-positions[start])/(stamps[end]-stamps[start])
        alpha = (stamps[i]-t[k-1])/(t[k]-t[k-1])
        rate = mount @ ((1.-alpha)*gyro[k-1]+alpha*gyro[k]-bias)
        optical = (target-positions[i]) @ R
        velocity = -np.cross(rate, optical)-speed
        dt = ((pixels[i][:, 1:]+.5)/camera.height-.5)*(.001*readout_ms)
        xy = pixels[i]+camera.project(optical)-camera.project(optical+velocity*dt)
        ok, r, tr = cv.solvePnP(target, xy, camera.K, camera.D, flags=cv.SOLVEPNP_ITERATIVE)
        if not ok:
            raise ValueError("Invalid deskewed target pose")
        rot = mat(r).T
        next_R.append(rot)
        next_p.append(-rot @ tr.ravel())
        corrected.append(xy)
    return np.asarray(next_R), np.asarray(next_p), np.asarray(corrected)


def smooth(stamps, rotations, positions, radius=.24):
    """Local cubic regression in each view's tangent space, split at gaps."""
    groups = np.cumsum(np.r_[True, np.diff(stamps) > .12])
    rr, pp = [], []
    for i, stamp in enumerate(stamps):
        subset = (abs(stamps-stamp) <= radius) & (groups == groups[i])
        u = (stamps[subset]-stamp)[:, None]/radius
        if len(u) < 6 or np.ptp(u) < .6:
            rr.append(rotations[i])
            pp.append(positions[i])
            continue
        diff = np.stack([vec(rotations[i].T @ r) for r in rotations[subset]])
        design = np.column_stack((np.ones(len(u)), u, u*u, u**3))
        b = np.linalg.lstsq(design, np.column_stack((diff, positions[subset])), rcond=None)[0][0]
        rr.append(rotations[i] @ mat(b[:3]))
        pp.append(b[3:])
    return np.stack(rr), np.stack(pp)
