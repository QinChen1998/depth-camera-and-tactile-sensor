"""Overlapping monocular reconstructions for sequences with rapid changes of viewpoint.

Absolute scale comes from observable longer windows or independent native ToF.
Short windows can inherit that scale only through common measured geometry.
"""
import cv2 as cv
import numpy as np

from geometry import mat, rotation_angle
from slam_vio import Pose, fit_window


def local_windows(tracks, t, imu, camera, cuts):
    fitted, failed = [], []
    boundaries = np.r_[0, np.flatnonzero(cuts[1:] | (np.diff(imu.span) != 0))+1, len(tracks)]
    for a, b in zip(boundaries, boundaries[1:]):
        if not imu.span[a]:
            continue
        i = int(a)
        while i+8 < b:
            if len(tracks[i].ids) < 45:
                i += 1
                continue
            best = None
            for seconds in (3.6, 2.95, 2.05, 1.25, .7, .4):
                stop = int(min(b, np.searchsorted(t, t[i]+seconds)))
                if stop-i < 8 or t[stop-1]-t[i] < .32:
                    continue
                ids = np.intersect1d(tracks[i].ids, tracks[stop-1].ids, assume_unique=True)
                if len(ids) < 45:
                    continue
                best = fit_window(tracks, t, imu, camera.K[0, 0], i, stop, ids)
                if best is not None:
                    break
            if best is None:
                failed.append(dict(first=i, reason="short_tracks_or_weak_fit"))
                i += max(2, min(8, int(np.searchsorted(t, t[i]+.18)-i)))
                continue
            fitted.append(best)
            if best.stop >= b:
                break
            i += max(2, int(.28*(best.stop-i)))
    return fitted, failed


def relationship(a, b, imu):
    """Ratio of metres per local unit for two windows with shared frames."""
    n = min(a.stop, b.stop)-b.start
    if n < 5:
        return None
    offset = b.start-a.start
    # Changes in visual position are independent of the translation origin.
    x = a.p[offset:offset+n] @ imu.R[a.start].T
    y = b.p[:n] @ imu.R[b.start].T
    x, y = x-x.mean(0), y-y.mean(0)
    xx, yy = np.sum(x*x), np.sum(y*y)
    corr = np.sum(x*y)/max(np.sqrt(xx*yy), 1.e-9)
    motion = np.sqrt(xx/yy) if min(xx, yy) > n*1.e-5 and corr > .96 else None
    # Both arrays index the very same Observed frame. Recorded IDs are unique.
    _, ia, ib = np.intersect1d(a.observations[offset], b.observations[0],
                               assume_unique=True, return_indices=True)
    relative = None
    if len(ia) >= 15:
        z = a.landmarks(offset)[ia, 2]/b.points[ib, 2]
        z = z[np.isfinite(z) & (z > .03) & (z < 30.)]
        if len(z) >= 15:
            centre = np.median(z)
            if np.median(np.abs(z-centre))/centre < .09:
                relative = centre
    if relative is not None and motion is not None:
        if abs(relative/motion-1.) > .26:
            return None
        return float(.7*relative+.3*motion), .028
    if relative is not None:
        return float(relative), .045
    if motion is not None and .05 < motion < 20.:
        return float(motion), .065
    return None


def connections(windows, imu):
    edges = []
    parent = list(range(len(windows)))

    def head(i):
        while i != parent[i]:
            i = parent[i]
        return i

    for i, a in enumerate(windows):
        for j in range(i+1, len(windows)):
            b = windows[j]
            if b.start >= a.stop:
                break
            r = relationship(a, b, imu)
            if r is not None:
                x, y = head(i), head(j)
                if x != y:
                    parent[y] = x
                edges.append((i, j, np.log(r[0]), r[1]))
    return [head(i) for i in range(len(windows))], edges


def _solve(n, edges, anchors):
    """Robust log-scale least squares, stored as weighted graph edges.

    A virtual, fixed zero node is the reference for metric observations.
    Diagonal preconditioning avoids building a dense all-window system.
    """
    a, b, target, slack = np.asarray(edges+[(n, i, z, w) for i, z, w in anchors]).T
    a, b = a.astype(int), b.astype(int)
    x = np.zeros(n)
    for iteration in range(5):
        def delta(v):
            y = np.r_[v, 0.]
            return y[b]-y[a]

        def transpose(v):
            return np.bincount(b, v, n+1)[:n]-np.bincount(a, v, n+1)[:n]

        weight = 1./slack**2
        if iteration:
            weight *= np.minimum(1., 1.6/np.maximum(1.e-5, np.abs(delta(x)-target)/slack))
        diag = np.bincount(a, weight, n+1)[:n]+np.bincount(b, weight, n+1)[:n]+1.e-7
        r = transpose(weight*(target-delta(x)))-1.e-7*x
        d = r/diag
        rz = d @ r
        for _ in range(min(n+5, 600)):
            if rz < 1.e-13:
                break
            h = transpose(weight*delta(d))+1.e-7*d
            alpha = rz/max(d @ h, 1.e-18)
            x += alpha*d
            r -= alpha*h
            z = r/diag
            new = r @ z
            d = z+(new/rz)*d
            rz = new
    return x


def scale_graph(windows, graph, depth=None):
    comp, edges = graph
    anchors = []
    for i, w in enumerate(windows):
        absolute = w.fit if depth is None else depth[w.start]
        if "scale_m" in absolute:
            sigma = .065+.35*(1.-w.fit["correlation"]) if depth is None else .03
            anchors.append((i, np.log(absolute["scale_m"]), sigma))
    active = {comp[i] for i, _, _ in anchors}
    if not active:
        return {}
    log_scales = _solve(len(windows), edges, anchors)
    return {i: float(np.exp(v)) for i, v in enumerate(log_scales)
            if comp[i] in active and np.log(.05) < v < np.log(20.)
            and (depth is None or depth[windows[i].start]["reason"] != "scale_conflict")}


def _resection(anchor, track_ids, target, relative, camera, index):
    """Verify a partial view by PnP, then refit translation with the gyro rotation."""
    _, a, b = np.intersect1d(track_ids, target.ids, assume_unique=True, return_indices=True)
    if len(a) < 32:
        return None
    points = anchor.landmarks[1][a]
    xy = target.xy[b].astype(float)
    if np.min(np.ptp(xy, axis=0)) < .25*camera.height:
        return None
    cv.setRNGSeed(220+index)
    ok, r, t, keep = cv.solvePnPRansac(points, xy, camera.K, camera.D, iterationsCount=80,
                                      reprojectionError=2.3, confidence=.999, flags=cv.SOLVEPNP_EPNP)
    if not ok or keep is None or len(keep) < max(24, .62*len(points)):
        return None
    select = keep.ravel()
    r, _ = cv.solvePnPRefineLM(points[select], xy[select], camera.K, camera.D, r, t)
    if rotation_angle(mat(r).T @ relative) > 2.:
        return None
    rays = target.rays[b[select]]
    uv = rays[:, :2]/rays[:, 2:]
    pred = points[select] @ relative.T
    A = np.tile(np.eye(3)[:2], (len(uv), 1, 1))
    A[:, :, 2] = -uv
    A /= np.maximum(.20, pred[:, 2])[:, None, None]
    shift = np.linalg.lstsq(A.reshape(-1, 3), -np.einsum("ijk,ik->ij", A, pred).ravel(), rcond=None)[0]
    xyz = pred+shift
    if xyz[:, 2].min() < .03:
        return None
    rms = float(np.sqrt(np.mean(np.sum((camera.project(xyz)-xy[select])**2, axis=1))))
    if not rms <= 1.7:
        return None
    R = anchor.R @ relative.T
    return Pose(R, anchor.p-R @ shift, anchor.segment, anchor.method, len(select), rms)


def _extend(path, features, tracks, t, imu, cuts, camera):
    """Recover window ends only with the same still-visible landmark IDs.

    Each additional frame needs direct observations from an original window.
    No predicted landmark can itself seed a subsequent extension.
    """
    n = len(path)
    for direction in (-1, 1):
        anchors = []
        for i in (range(n) if direction > 0 else reversed(range(n))):
            k = i-direction
            if (not 0 <= k < n or cuts[max(i, k)] or not imu.span[i]
                    or imu.span[k] != imu.span[i] or not path[k]):
                anchors.clear()
            if path[i]:
                if anchors and path[anchors[-1]].segment != path[i].segment:
                    anchors.clear()
                if features[i] is not None:
                    anchors.append(i)
                    anchors = anchors[-50:]
                continue
            if len(tracks[i].ids) < 32:
                continue
            for j in anchors[::-4]:
                if abs(t[i]-t[j]) > 3.5:
                    break
                pose = _resection(path[j], features[j], tracks[i], imu.R[i].T @ imu.R[j], camera, i)
                if pose and np.linalg.norm(pose.p-path[k].p) <= max(.025, 4.*abs(t[i]-t[k])):
                    path[i] = pose
                    break


def merge(windows, tracks, t, imu, cuts, camera, scales, components, depth=False):
    """Blend overlapping measured increments in a common frame, never absolute origins."""
    n = len(tracks)
    path, features = [None]*n, [None]*n
    increments, weight, best = np.zeros((n, 3)), np.zeros(n), np.zeros(n)
    comp = np.full(n, -1, int)
    method = "tof_scale" if depth else "vio"
    for idx, scale in scales.items():
        win = windows[idx]
        threshold = max(20, .5*len(win.points))
        previous = False
        for j in range(len(win.p)):
            i = win.start+j
            xyz = win.landmarks(j)*scale
            good = (win.errors[j] < 2.5) & (xyz[:, 2] > .03) & (xyz[:, 2] < 30.)
            count = int(good.sum())
            if comp[i] not in (-1, components[idx]) or count < threshold:
                previous = False
                continue
            comp[i] = components[idx]
            rms = float(np.sqrt(np.mean(win.errors[j, good]**2)))
            confidence = (.4+.6*np.sin(np.pi*j/(len(win.p)-1)))*count**.5/(.5+rms)
            if previous:
                increments[i] += (imu.R[win.start] @ (win.p[j]-win.p[j-1]))*(confidence*scale)
                weight[i] += confidence
            previous = True
            if confidence > best[i]:
                best[i] = confidence
                selection = win.observations[j, good]
                features[i] = tracks[i].ids[selection]
                landmarks = tracks[i].xy[selection], xyz[good]
                path[i] = Pose(imu.R[i], np.zeros(3), 0, method, count, rms, landmarks)
    segment = 0
    for i, pose in enumerate(path):
        if pose is None:
            continue
        if not weight[i] or not path[i-1] or comp[i] != comp[i-1]:
            segment += 1
            base = imu.R[i].T
        else:
            pose.p = path[i-1].p+base @ increments[i]/weight[i]
        pose.R = base @ imu.R[i]
        pose.segment = segment
    if segment:
        _extend(path, features, tracks, t, imu, cuts, camera)
    return path
