"""Offline gyro initialization and refinement using multi-view epipolar constraints."""
import cv2 as cv
import numpy as np

from geometry import mat, vec


def _pairs(tracks, t, imu, cuts):
    # First-order orientation response to a constant rate error in camera axes.
    rotations = imu.R[:len(t)]
    G = np.zeros_like(rotations)
    G[1:] = np.cumsum(.5*(rotations[:-1]+rotations[1:])*np.diff(t)[:, None, None], axis=0)
    boundaries = np.cumsum(cuts)
    for i in range(0, len(t), 6):
        if not imu.span[i]:
            continue
        for dt in (.40, .85, 1.45):
            j = np.searchsorted(t, t[i]+dt-.0001)
            if j >= len(t) or boundaries[j] != boundaries[i] or imu.span[j] != imu.span[i]:
                break
            _, a, b = np.intersect1d(tracks[i].ids, tracks[j].ids, assume_unique=True, return_indices=True)
            if len(a) < 45:
                break
            left, right = tracks[i].rays[a], tracks[j].rays[b]
            left = left/np.linalg.norm(left, axis=1, keepdims=True)
            right = right/np.linalg.norm(right, axis=1, keepdims=True)
            right = right @ (imu.R[i].T @ imu.R[j]).T
            if np.median(np.linalg.norm(left-right, axis=1)) < .003:
                continue
            yield i, int(j), left, right, imu.R[i].T @ (G[j]-G[i])


def _normal(left, right, response, correction):
    """Eliminate the unknown translation direction for each image pair."""
    right = right @ mat(-response @ correction).T
    normals = np.cross(left, right)
    weight = np.ones(len(left))
    for _ in range(4):
        _, s, vh = np.linalg.svd(normals*weight[:, None], full_matrices=False)
        direction = vh[-1]
        denom = np.sqrt(np.maximum(.04, 1.-(left @ direction)**2))
        errors = (normals @ direction)/denom
        weight = 1./(np.sqrt(1.+np.square(errors/.0018))*denom)
    median = float(np.median(np.abs(errors)))
    if s[1] < .004 or s[1] < 1.8*s[2] or median > .0035:
        return None
    # The last singular vector is the translation direction. Its tangent
    # plane has two free coordinates. Project those columns out by QR.
    tangent = (normals @ vh[:2].T)*weight[:, None]
    Q = np.linalg.qr(tangent)[0]
    J = ((right @ direction)[:, None]*left-np.sum(left*right, axis=1)[:, None]*direction) @ response
    J *= weight[:, None]
    J -= Q @ (Q.T @ J)
    residual = (normals @ direction)*weight
    return J.T @ J, -J.T @ residual, median


def _split(tracks, t, imu, cuts):
    """Hold out complete time blocks. No endpoint of a test pair can train."""
    train, test = [], []
    for i, j, *pair in _pairs(tracks, t, imu, cuts):
        a, b = (int((t[k]-t[0])//3.) % 5 == 2 for k in (i, j))
        if a != b:
            continue
        (test if a else train).append((i, j, pair))
    return train, test


def _essential_seed(i, j, pair, imu):
    """Estimate camera-frame rate error from a calibrated two-view rotation."""
    left, compensated, response = pair
    prior = imu.R[i].T @ imu.R[j]
    right = compensated @ prior
    if (np.min(np.r_[left[:, 2], right[:, 2]]) <= .1 or np.linalg.cond(response) > 5.
            or np.min(np.ptp(left[:, :2], axis=0)) < .15):
        return None
    x, y = (np.ascontiguousarray(r[:, :2]/r[:, 2:]) for r in (left, right))
    cv.setRNGSeed(330)
    E, mask = cv.findEssentialMat(x, y, np.eye(3), method=cv.RANSAC, threshold=.0018, prob=.999)
    support = max(35, .55*len(left))
    if E is None or E.shape != (3, 3) or mask is None or np.count_nonzero(mask) < support:
        return None
    n, R, _, _ = cv.recoverPose(E, x, y, np.eye(3), mask=mask)
    if n < support:
        return None
    # R rotates the earlier bearings into the later optical frame. The IMU
    # prior maps in the opposite direction. Their product should be identity.
    proposal = np.linalg.solve(response, vec(prior @ R))
    if np.linalg.norm(proposal) < .20:
        return proposal
    return None


def bootstrap(tracks, t, imu, cuts):
    """Estimate missing gyro bias from motion. Never accept a zero placeholder."""
    if t[-1]-t[0] < 10. or not imu.span.any():
        return None, dict(reason="short_or_invalid_motion")
    train, test = _split(tracks, t, imu, cuts)
    info = dict(training_pairs=len(train), validation_pairs=len(test))
    if len(train) < 30 or len(test) < 8:
        return None, dict(info, reason="insufficient_motion")
    seeds, stamps = [], []
    stride = max(1, (len(train)+179)//180)
    for i, j, pair in train[::stride]:
        seed = _essential_seed(i, j, pair, imu)
        if seed is not None:
            seeds.append(seed)
            stamps.append(t[i])
    info["essential_pairs"] = len(seeds)
    if len(seeds) < max(15, .20*len(train[::stride])) or np.ptp(stamps) < 4.:
        return None, dict(info, reason="insufficient_two_view_support")
    delta = np.median(seeds, axis=0)
    spread = float(np.median(np.linalg.norm(seeds-delta, axis=1)))
    info["median_spread_rad_s"] = spread
    if spread > .025:
        return None, dict(info, reason="inconsistent_visual_rotation")
    for _ in range(6):
        H, g = np.eye(3)*.01, -delta*.01
        used = 0
        for _, _, pair in train:
            eq = _normal(*pair, delta)
            if eq is not None:
                H += eq[0]
                g += eq[1]
                used += 1
        eigen = np.linalg.eigvalsh(H)
        if used < .5*len(train) or eigen[0] < max(4., .025*eigen[-1]):
            return None, dict(info, reason="degenerate_motion")
        delta += np.linalg.solve(H, g)
        if not np.linalg.norm(delta) < .15:
            return None, dict(info, reason="large_bias")
    # Keep invalid pairs in the denominator to avoid survivor bias.
    def residual(bias):
        values = [_normal(*pair, bias) for _, _, pair in test]
        return (sum(v is not None for v in values),
                float(np.mean([v[2] if v is not None else .005 for v in values])))
    _, before = residual(np.zeros(3))
    supported, after = residual(delta)
    info.update(supported_pairs=supported, before=before, after=after)
    if supported < .75*len(test) or after > .002 or after >= .80*before:
        return None, dict(info, reason="failed_motion_validation")
    return delta, dict(info, reason="accepted", camera_bias_rad_s=delta.tolist())


def refine(tracks, t, imu, cuts):
    """Require excitation and lower residuals on temporally held-out image pairs.

    The validation split is independent of trajectory ground truth. The output
    is local to this recording and never changes saved hardware calibration.
    """
    if t[-1]-t[0] < 8. or not imu.span.any():
        return None, dict(reason="insufficient_duration_or_imu")
    train, test = _split(tracks, t, imu, cuts)
    info = dict(training_pairs=len(train), validation_pairs=len(test))
    if len(train) < 30 or len(test) < 6:
        return None, dict(info, reason="insufficient_motion")
    delta = np.zeros(3)
    for _ in range(4):
        H, g = np.eye(3)*.01, -delta*.01
        for _, _, pair in train:
            eq = _normal(*pair, delta)
            if eq is not None:
                H += eq[0]
                g += eq[1]
        eig = np.linalg.eigvalsh(H)
        if eig[0] < 4. or eig[0] < .025*eig[-1]:
            return None, dict(info, reason="ambiguous_bias")
        delta += np.linalg.solve(H, g)
        if np.linalg.norm(delta) > .02:
            return None, dict(info, reason="bias_change_too_large")
    residual = []
    for _, _, pair in test:
        before = _normal(*pair, np.zeros(3))
        if before is not None:
            after = _normal(*pair, delta)
            residual.append([before[2], after[2] if after else .005])
    if len(residual) < max(6, len(test)*.5):
        return None, dict(info, reason="insufficient_validation")
    a, b = np.mean(residual, axis=0)
    info.update(before=float(a), after=float(b), evaluated_pairs=len(residual),
                camera_correction_rad_s=delta.tolist())
    if b >= .98*a or np.linalg.norm(delta) < 1.e-4:
        return None, dict(info, reason="no_clear_improvement")
    return delta, dict(info, reason="accepted")
