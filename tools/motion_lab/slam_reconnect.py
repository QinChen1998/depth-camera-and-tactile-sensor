"""Short-gap registration. Only measured poses on either side constrain a link.

A continuous IMU is an independent veto. Never use integrated motion to
populate a missing image or to join tracks in the absence of visual evidence.
"""
import cv2 as cv
import numpy as np

from geometry import mat, rotation_angle
from inertial import blend_rotation


def _correspondences(left, right):
    # Larger displacements can change apparent scale across an occlusion.
    # Keep a single reciprocal match per cell, including repeated orientations.
    if not hasattr(cv, "SIFT_create"):
        return None
    detector = cv.SIFT_create(nfeatures=2200, contrastThreshold=.02)
    views = []
    for gray in (left, right):
        keys, d = detector.detectAndCompute(gray, None)
        if d is None or len(keys) < 80:
            return None
        xy = np.array([key.pt for key in keys], np.float32)
        views.append((xy, np.sqrt(d/(d.sum(1, keepdims=True)+1.e-5))))
    (x, dx), (y, dy) = views
    matcher = cv.BFMatcher(cv.NORM_L2)

    def forward(a, b):
        return {u.queryIdx: u.trainIdx for u, v in matcher.knnMatch(a, b, k=2) if u.distance < .8*v.distance}

    first, back = forward(dx, dy), forward(dy, dx)
    taken, pairs = set(), []
    for i, j in first.items():
        cell = tuple((x[i]/5).astype(int))
        if back.get(j) == i and cell not in taken:
            pairs.append((i, j))
            taken.add(cell)
    if len(pairs) < 40:
        return None
    a, b = np.array(pairs).T
    return x[a], y[b]


def _triangulate(archive, poses, times, anchor, direction, pixels):
    """Track from the boundary away from the gap. Solve depth per anchor ray."""
    camera = archive.camera
    base = poses[anchor]
    rays = camera.rays(pixels)
    image, points = archive.image(anchor), pixels[:, None].copy()
    keep = np.ones(len(points), bool)
    views, A, b = [], [], []
    params = dict(winSize=(21, 21), maxLevel=3)
    for step in range(1, 25):
        k = anchor+step*direction
        if (not 0 <= k < len(poses) or not poses[k] or poses[k].segment != base.segment
                or abs(times[k]-times[anchor]) > .85):
            break
        target = archive.image(k)
        out, ok1, err = cv.calcOpticalFlowPyrLK(image, target, points, None, **params)
        back, ok2, _ = cv.calcOpticalFlowPyrLK(target, image, out, None, **params)
        keep &= ((ok1[:, 0] > 0) & (ok2[:, 0] > 0) & (err[:, 0] < 25.)
                 & (np.linalg.norm(points[:, 0]-back[:, 0], axis=1) < .85))
        if keep.sum() < 40:
            break
        image, points = target, out
        R = base.R.T @ poses[k].R
        t = base.R.T @ (poses[k].p-base.p)
        v = camera.rays(points[:, 0]) @ R.T
        # Collinearity in anchor coordinates: v cross (depth * ray - t) = 0.
        A.append(np.where(keep[:, None], np.cross(v, rays), 0.))
        b.append(np.where(keep[:, None], np.cross(v, t), 0.))
        views.append((R, t, points[:, 0], keep.copy()))
    if len(views) < 4:
        return None
    A = np.asarray(A)
    z = (A*b).sum((0, 2))/np.maximum(1.e-12, (A*A).sum((0, 2)))
    xyz = z[:, None]*rays
    count, error = np.zeros(len(pixels)), np.zeros(len(pixels))
    for R, t, xy, valid in views:
        p = (xyz[valid]-t) @ R
        err = np.sum((camera.project(p)-xy[valid])**2, axis=1)
        error[valid] += np.where(p[:, 2] > .05, err, np.inf)
        count += valid
    good = ((count >= 4) & (z > .1) & (z < 12.) & (error < count*1.8**2)
            & (np.linalg.norm(A, axis=2).max(0) > .018))
    return xyz, good


def _reproject(camera, model, pixels, threshold):
    if model is None:
        return None
    xyz, good = model
    if good.sum() < 40:
        return None
    x, y = xyz[good], pixels[good].astype(float)
    cv.setRNGSeed(1231)
    ok, r, t, ids = cv.solvePnPRansac(x, y, camera.K, camera.D, iterationsCount=200, reprojectionError=threshold,
                                      confidence=.999, flags=cv.SOLVEPNP_EPNP)
    if not ok or ids is None or len(ids) < max(40, .55*len(x)):
        return None
    pick = ids.ravel()
    area = cv.contourArea(cv.convexHull(y[pick].astype(np.float32)))
    if area < .05*camera.width*camera.height:
        return None
    r, t = cv.solvePnPRefineLM(x[pick], y[pick], camera.K, camera.D, r, t)
    R = mat(r).T
    projected = x[pick] @ R+t.ravel()
    rms = np.sqrt(np.mean(np.sum((camera.project(projected)-y[pick])**2, axis=1)))
    if not (rms <= 1.35 and projected[:, 2].min() > .05):
        return None
    return R, -R @ t.ravel(), len(pick), float(rms)


def registration(archive, poses, times, i, j, *, interior=False):
    """Independently reconstruct each side, then require reciprocal metric fits."""
    xy = _correspondences(archive.image(i), archive.image(j))
    if xy is None:
        return None
    x, y = xy

    def measurements(anchor, direction, pixels):
        # At an interior keyframe either local baseline may have more
        # parallax. A gap boundary has only one valid tracking direction.
        return [_triangulate(archive, poses, times, anchor, sign, pixels)
                for sign in ((direction, -direction) if interior else (direction,))]

    left = measurements(i, -1, x)
    if all(model is None for model in left):
        return None
    right = measurements(j, 1, y)
    # For wide-baseline gaps only, a tighter inlier set may suppress
    # uncertain landmark depths. Require more support on this second pass.
    for threshold in ((3.,) if interior else (3., 2.5)):
        forward = [_reproject(archive.camera, model, y, threshold) for model in left]
        reverse = [_reproject(archive.camera, model, x, threshold) for model in right]
        pairs = [(np.linalg.norm(a[1]+a[0] @ b[1]), a, b) for a in forward for b in reverse
                 if a and b and rotation_angle(a[0] @ b[0]) <= 1.
                 and (not interior or max(a[3], b[3]) <= 1.2)
                 and (threshold == 3. or min(a[2], b[2]) >= 60)]
        if pairs:
            delta, a, b = min(pairs, key=lambda item: item[0])
            if delta <= .035:
                R = blend_rotation(a[0], b[0].T, .5)
                t = .5*(a[1]-b[0].T @ b[1])
                return R, t, min(a[2], b[2]), max(a[3], b[3])
    return None


def inertial_check(imu, poses, times, i, j):
    """Fit displacement while eliminating velocity and constant gravity error.

    Measured camera centres on each side have independent origins. In the
    IMU frame their difference from the integrated displacement is quadratic
    in time, with a step equal to the unknown shift of the second origin.
    """
    if imu is None or not imu.span[i] or imu.span[i] != imu.span[j]:
        return None
    ids, positions = [], []
    for base, direction in ((i, -1), (j, 1)):
        R = imu.R[base] @ poses[base].R.T
        start = len(ids)
        for k in range(base, -1 if direction < 0 else len(poses), direction):
            if (not poses[k] or poses[k].segment != poses[base].segment or imu.span[k] != imu.span[base]
                    or poses[k].method not in ("vio", "tof_scale") or abs(times[k]-times[base]) > .6):
                break
            ids.append(k)
            positions.append(R @ (poses[k].p-poses[base].p))
        if len(ids)-start < 6 or abs(times[ids[-1]]-times[base]) < .35:
            return None
    t = times[ids]-times[i]
    A = np.column_stack((np.ones(len(t)), t, .5*t*t, -(t > 0).astype(float)))
    b = positions-imu.integral[ids]
    solution, _, rank, _ = np.linalg.lstsq(A, b, rcond=None)
    if rank != 4 or np.mean(np.sum((A @ solution-b)**2, axis=1)) > .01**2:
        return None
    return imu.R[i].T @ imu.R[j], imu.R[i].T @ solution[-1]


def checked_pair(archive, poses, times, i, j):
    prediction = inertial_check(archive.imu, poses, times, i, j)
    if prediction is None:
        return None
    visual = registration(archive, poses, times, i, j)
    if (visual is None or np.linalg.norm(visual[1]) > 1.5
            or rotation_angle(visual[0].T @ prediction[0]) > 1.5
            or np.linalg.norm(visual[1]-prediction[1]) > .05+.035*(times[j]-times[i])):
        return None
    return visual
