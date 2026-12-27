"""Continue a short, still-visible section beyond a scaled visual-inertial window.

Only recent metric camera centres and *measured* feature tracks can create
landmarks. No extrapolation over black frames, lost tracks or IMU gaps.
"""
import numpy as np

from slam_vio import Pose


def landmarks(k, path, tracks, t, camera):
    """Triangulate the tracked rays at frame k in the last metric segment."""
    base, view = path[k], tracks[k]
    history = []
    for j in range(k-1, max(-1, k-17), -1):
        if path[j] is None or path[j].segment != base.segment or t[k]-t[j] > 1.:
            break
        history.append(j)
    if len(history) < 3 or len(view.ids) < 20:
        return None
    # In anchor coordinates, (z * ray - centre) x past_ray = 0.
    size = len(history), len(view.ids)
    seen = np.zeros(size, bool)
    bearings = np.zeros(size+(3,))
    centres = np.zeros((len(history), 1, 3))
    for m, j in enumerate(history):
        _, a, b = np.intersect1d(view.ids, tracks[j].ids, assume_unique=True, return_indices=True)
        seen[m, a] = True
        centres[m] = base.R.T @ (path[j].p-base.p)
        bearings[m, a] = tracks[j].rays[b] @ path[j].R.T @ base.R
    A = np.cross(view.rays, bearings)
    d = np.cross(centres, bearings)
    depth = np.sum(A*d, axis=(0, 2))/np.maximum(1.e-12, np.sum(A*A, axis=(0, 2)))
    xyz = depth[:, None]*view.rays
    error = np.zeros(size)
    for m, j in enumerate(history):
        u = (xyz-centres[m]) @ base.R.T @ path[j].R
        v = bearings[m] @ base.R.T @ path[j].R
        visible = seen[m] & (u[:, 2] > .03)
        delta = camera.project(u[visible])-camera.project(v[visible])
        error[m, visible] = np.sum(delta**2, axis=1)
        error[m, ~visible] = 1.e6
    count = seen.sum(0)
    parallax = np.max(np.linalg.norm(A, axis=2), axis=0)
    ok = ((count >= 3) & (parallax > .01) & (depth > .05) & (depth < 12.)
          & (np.sum(error*seen, axis=0) < 1.65**2*count))
    if ok.sum() < 20:
        return None
    return view.ids[ok], xyz[ok] @ base.R.T+base.p


def _consensus(A, rhs, xyz, uv, f):
    """Try small translation hypotheses with the gyro rotation held fixed."""
    groups = np.random.default_rng(521).integers(0, len(xyz), size=(96, 3))
    unique = np.all(np.diff(np.sort(groups, axis=1), axis=1) > 0, axis=1)
    groups = groups[unique]
    if not len(groups):
        return np.zeros(len(xyz), bool)
    M = A[groups].reshape(-1, 6, 3)
    shifts = -(np.linalg.pinv(M) @ rhs[groups].reshape(-1, 6, 1))[:, :, 0]
    points = xyz[None, :, :]+shifts[:, None, :]
    error = np.linalg.norm(f*(points[:, :, :2]/np.maximum(.01, points[:, :, 2:])-uv), axis=2)
    valid = (points[:, :, 2] > .03) & (error < 2.5)
    return valid[np.argmax(valid.sum(1))]


def locate(reference, view, previous, rotation, dt, camera, *, retry=True):
    """Estimate translation with the gyro orientation and robust image residuals."""
    ids, world = reference
    _, a, b = np.intersect1d(ids, view.ids, assume_unique=True, return_indices=True)
    if len(a) < 20:
        return None
    uv = view.rays[b, :2]/view.rays[b, 2:]
    xyz = (world[a]-previous.p) @ rotation
    A = np.tile(np.eye(3)[:2], (len(a), 1, 1))
    A[:, :, 2] = -uv
    rhs = np.einsum("ijk,ik->ij", A, xyz)
    f = np.diag(camera.K)[:2]
    weight = 1./np.maximum(.10, xyz[:, 2])
    for _ in range(6):
        M = (A*weight[:, None, None]).reshape(-1, 3)
        shift, _, rank, s = np.linalg.lstsq(M, -(rhs*weight[:, None]).ravel(), rcond=None)
        if rank < 3 or s[-1] < .035*s[0]:
            return None
        predicted = xyz+shift
        err = np.linalg.norm(f*(predicted[:, :2]/np.maximum(.01, predicted[:, 2:])-uv), axis=1)
        weight = np.minimum(1., 2./np.maximum(.01, err))/np.maximum(.10, predicted[:, 2])
    ok = (err < 2.5) & (predicted[:, 2] > .03)
    count = int(ok.sum())
    minimum = max(20, .55*len(a))
    if retry and count < minimum:
        # Fit once more on the consensus, then require the ORIGINAL number
        # of matches to pass all the same geometric and speed checks.
        chosen = _consensus(A, rhs, xyz, uv, f)
        if chosen.sum() < minimum:
            return None
        subset = ids[a[chosen]], world[a[chosen]]
        refined = locate(subset, view, previous, rotation, dt, camera, retry=False)
        return refined if refined and refined.inliers >= minimum else None
    if (count < minimum or np.linalg.norm(shift) > max(.025, 4.*dt)
            or min(np.ptp(view.xy[b[ok]], axis=0)) < .25*camera.height):
        return None
    rms = float(np.sqrt(np.mean(err[ok]**2)))
    if rms > 1.65:
        return None
    return Pose(rotation, previous.p-rotation @ shift, previous.segment, previous.method, count, rms,
                (view.xy[b[ok]], predicted[ok]))


def continue_tracks(path, tracks, t, imu, cuts, camera):
    """Limit chained triangulation to six seconds from an existing metric solution."""
    references = []
    start = None
    extended = []
    for i in range(1, len(path)):
        previous = path[i-1]
        if (path[i] or previous is None or cuts[i] or not imu.span[i] or imu.span[i] != imu.span[i-1]
                or len(tracks[i].ids) < 20):
            start = None
            references.clear()
            continue
        if start is None:
            start = i-1
        if t[i]-t[start] > 6.:
            continue
        reference = landmarks(i-1, path, tracks, t, camera)
        if reference is not None:
            references.insert(0, reference)
            references = references[:5]
        rotation = previous.R @ imu.R[i-1].T @ imu.R[i]
        for ref in references:
            pose = locate(ref, tracks[i], previous, rotation, t[i]-t[i-1], camera)
            if pose is not None:
                path[i] = pose
                extended.append(i)
                break
    return extended
