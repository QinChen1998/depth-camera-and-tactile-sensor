"""Native-cell geometry and metric camera motion from tracked RGB features."""
from collections import namedtuple
import math
import cv2 as cv
import numpy as np


MotionEdge = namedtuple("MotionEdge", "rotation translation count rms ray_fit flow_p80", defaults=[None, np.inf])
Observations = namedtuple("Observations", "image pixels metric seq time")


def vec(matrix):
    return cv.Rodrigues(matrix)[0].ravel()


def mat(vector):
    return cv.Rodrigues(np.asarray(vector, dtype=float).reshape(3))[0]


def rotation_angle(matrix):
    return np.linalg.norm(vec(matrix))*180/np.pi


def dominant_plane(xyz, tol=.012):
    """Normal faces the camera. Use the native cells, never completed depth."""
    if len(xyz)<24:
        return None
    rng = np.random.default_rng(319)
    a, b, c = xyz[rng.integers(len(xyz), size=(3, 72))]
    normals = np.cross(b-a, c-a)
    keep = np.linalg.norm(normals, axis=1) > 1e-4
    if not keep.any():
        return None
    normals = normals[keep] / np.linalg.norm(normals[keep], axis=1, keepdims=True)
    distances = np.einsum("ij,ij->i", a[keep], normals)
    residuals = np.abs(np.einsum("ij,kj->ik", xyz, normals)-distances)
    mask = residuals[:, np.argmax((residuals<tol).sum(axis=0))]<tol
    for _ in range(2):
        if mask.sum()<max(20, .25*len(xyz)):
            return None
        pts = xyz[mask]
        centre = pts.mean(0)
        _, values, vt = np.linalg.svd(pts-centre, full_matrices=False)
        if values[1]<.025:
            return None
        normal = vt[-1]
        if centre @ normal > 0:
            normal = -normal
        distance = float(-centre @ normal)
        errors = xyz @ normal+distance
        mask = np.abs(errors)<tol
    if mask.sum()<max(20, .25*len(xyz)):
        return None
    return normal, distance, float(np.sqrt(np.mean(errors[mask]**2))), int(mask.sum())


def surfaces(cells, xyz, uv):
    plane = dominant_plane(xyz)
    if plane is None:
        return None, []
    n, offset, rms, support = plane
    height = xyz @ n+offset
    valid = (height > max(4*rms, .026)) & (height < offset)
    index = {int(cell): k for k, cell in enumerate(cells) if valid[k]}
    objects = []
    while index:
        _, first = index.popitem()
        group = [first]
        for i in group:
            cell = int(cells[i])
            for j in (cell-48, cell+48, cell-1, cell+1):
                if j not in index or abs(j%48-cell%48)>1:
                    continue
                if np.linalg.norm(xyz[i]-xyz[index[j]]) <= max(.045, xyz[i, 2]*.07):
                    group.append(index.pop(j))
        if len(group)<6:
            continue
        pts = xyz[group]
        center = np.median(pts, axis=0)
        xy = uv[group]
        b1 = np.eye(3)[np.argmin(abs(n))]
        b1 = np.cross(n, b1)
        b1 /= np.linalg.norm(b1)
        basis = np.array([b1, np.cross(n, b1)])
        xy_plane = (pts-center) @ basis.T
        dims = sorted(cv.minAreaRect(xy_plane.astype(np.float32))[1], reverse=True)
        if dims[1]<.005:
            continue
        obj = dict(kind="region", label="surface", box=np.r_[xy.min(0), xy.max(0)].tolist(),
                   height_m=float(np.median(height[group])), span_m=dims,
                   support=len(group), tof_xyz_m=center.tolist(), grasp=None)
        # Geometry for review, never robot control. Reject clipped, irregular,
        # sparse or discontinuous patches. Target an actual cell near the centre.
        edge = np.isin(cells[group] % 48, [0, 47]) | np.isin(cells[group] // 48, [0, 31])
        if not edge.any() and len(pts)>=12:
            _, singular, vt = np.linalg.svd(pts-pts.mean(0), full_matrices=False)
            normal = vt[-1] if vt[-1] @ center < 0 else -vt[-1]
            std = np.std(pts @ normal)
            nearest = int(np.argmin(np.linalg.norm(pts-center, axis=1)))
            if (singular[1]>.03 and std<.006 and normal @ n>.85 and
                    np.linalg.norm(pts[nearest]-center) < max(.022, .045*center[2])):
                obj["grasp"] = dict(surface_m=pts[nearest].tolist(), approach=(-normal).tolist(),
                                    cell=int(cells[group[nearest]]), rms_mm=1000*float(std))
        objects.append(obj)
    desc = dict(normal=n.tolist(), offset_m=offset, rms_m=rms, support=support)
    return desc, sorted(objects, key=lambda x: -x["support"])


def nearest_depth(uv, xyz, pixels, width, smooth=False):
    """Bounded interpolation inside a locally consistent measured patch."""
    result = np.full(len(pixels), np.nan)
    if len(xyz)<4 or not len(pixels):
        return result
    cells = np.ascontiguousarray(uv, np.float32)
    query = np.ascontiguousarray(pixels, np.float32)
    # Exact neighbours make the sparse association independent of FLANN's
    # randomized trees and keep the backing buffers alive on OpenCV 4.x.
    if len(query) <= 2048:
        d2, ids = cv.batchDistance(query, cells, cv.CV_32F, normType=cv.NORM_L2SQR, K=4)
    else:
        tree = cv.flann_Index(cells, dict(algorithm=1, trees=3))
        ids, d2 = tree.knnSearch(query, 4, params={"checks": 24})
    depth = xyz[ids, 2]
    gap = depth.max(1)-depth.min(1)
    radius = width/2304.*31.
    ok = (d2[:, 0]<radius**2) & (d2[:, 3]<(radius*2.0)**2) & (gap<np.maximum(.026, depth[:, 0]*.045))
    if smooth:
        # Suppress extrapolation along the outside of the sensor footprint.
        relative = uv[ids]-pixels[:, None, :]
        ok &= ((relative.min(1)<=0) & (relative.max(1)>=0)).all(1)
    weights = 1./np.maximum(d2, .01)
    result[ok] = (weights[ok]*depth[ok]).sum(1)/weights[ok].sum(1)
    return result


def complete_depth(uv, xyz, camera, width=512):
    """Return millimetres and a separate mask, 0 unknown, 1 interpolated, 2 sampled."""
    height = int(width*9/16)
    image, mask = np.zeros((height, width), np.uint16), np.zeros((height, width), np.uint8)
    if len(uv)<4:
        return image, mask
    scale = width/camera.width
    x0, y0 = np.maximum(0, np.floor(uv.min(0)*scale).astype(int))
    x1, y1 = np.minimum([width, height], np.ceil(uv.max(0)*scale).astype(int))
    ys, xs = np.mgrid[y0:y1, x0:x1]
    xy = np.column_stack((xs.ravel(), ys.ravel()))
    values = nearest_depth(uv, xyz, (xy+.5)/scale-.5, camera.width, smooth=True)
    good = np.isfinite(values)
    a, b = xy[good].T
    image[b, a] = np.rint(values[good]*1000).astype(np.uint16)
    mask[b, a] = 1
    sampled = np.clip(((uv+.5)*scale).astype(int), 0, [width-1, height-1])
    order = np.argsort(-xyz[:, 2])
    a, b = sampled[order].T
    image[b, a] = np.rint(xyz[order, 2]*1000).astype(np.uint16)
    mask[b, a] = 2
    return image, mask


def held_out(uv, xyz, width):
    test = np.arange(len(uv)) % 10 == 4
    z = nearest_depth(uv[~test], xyz[~test], uv[test], width, smooth=True)
    valid = np.isfinite(z)
    return np.abs(z[valid]-xyz[test][valid, 2])*1000., len(z)


def features(gray, camera, uv, xyz, seq, time):
    # Limit corner detection to the part that has actual native depth.
    good = np.zeros(gray.shape, np.uint8)
    if len(uv)>=12:
        cv.fillConvexPoly(good, cv.convexHull(uv.astype(np.int32)), 255)
    pts = cv.goodFeaturesToTrack(gray, 540, .007, minDistance=5, mask=good, blockSize=5)
    pixels = np.empty((0, 2), np.float32) if pts is None else pts.reshape(-1, 2)
    z = nearest_depth(uv, xyz, pixels, camera.width)
    valid = np.isfinite(z)
    return Observations(gray, pixels[valid], camera.rays(pixels[valid])*z[valid, None], seq, time)


def _local_fit(pts, xy, camera, pick, r, t, delta, flow):
    """Robustly refine small optical flow without assuming a stationary camera.

    Scale rotation and translation by their typical image displacement.
    On noisy, weakly conditioned scenes this bounds the effect of a few
    incorrect tracks. Well-resolved motion needs little or no damping.
    """
    reference = pts[pick]
    measured = xy[pick]
    v = np.zeros(6)
    focal = float(np.sqrt(camera.K[0, 0]*camera.K[1, 1]))
    scale = np.median(reference[:, 2])
    if scale <= .03:
        return r, t, pick, delta
    prior = np.diag(focal*np.r_[np.ones(3), np.full(3, 1./scale)])
    # Both noise and inlier flow are in pixels. Keep the regularizer
    # bounded if an otherwise static scene contains an outlying feature.
    noise = float(np.median(np.linalg.norm(delta, axis=1)))
    damping = min(.25, 2.*noise)/max(.1, flow)
    for _ in range(5):
        pixels, jac = cv.projectPoints(reference, v[:3], v[3:], camera.K, camera.D)
        residual = pixels[:, 0]-measured
        length = np.linalg.norm(residual, axis=1)
        limit = np.clip(2.*np.median(length), .10, .50)
        weights = np.repeat(1./np.sqrt(1.+(length/limit)**2), 2)
        matrix = np.vstack((weights[:, None]*jac[:, :6], prior*damping))
        target = np.r_[weights*residual.ravel(), (prior @ v)*damping]
        step, _, rank, _ = np.linalg.lstsq(matrix, target, rcond=1.e-7)
        if rank < 6 or not np.isfinite(step).all():
            return r, t, pick, delta
        v -= step
        if np.linalg.norm(step) < 1.e-7:
            break
    if (np.linalg.norm(v[:3]) >= np.pi/4 or np.linalg.norm(v[3:]) >= .50
            or np.any(reference @ mat(v[:3])[2]+v[5] <= 0)):
        return r, t, pick, delta
    predicted = cv.projectPoints(reference, v[:3], v[3:], camera.K, camera.D)[0][:, 0]
    revised = predicted-measured
    cutoff = 2.5*limit
    good = np.linalg.norm(revised, axis=1) <= cutoff
    if good.sum() < max(14, .55*len(pts), .75*len(pick)) or np.linalg.det(np.cov(measured[good].T)) < 1.e5:
        return r, t, pick, delta

    def objective(errors, transform):
        reprojection = limit**2*np.sum(np.log1p(np.sum(errors**2, axis=1)/limit**2))
        return reprojection+damping**2*np.sum((prior @ transform)**2)

    if objective(revised, v) < objective(delta, np.r_[r.ravel(), t.ravel()]):
        return v[:3].copy(), v[3:].copy(), pick[good], revised[good]
    return r, t, pick, delta


def estimate_edge(previous, current, camera, initial=None, *, robust=False):
    """Estimate current camera -> previous camera, in metres and radians.

    Only local depth odometry opts into the small-flow refinement. Keep
    independent loop checks and inertial search predictions unregularized.
    """
    if len(previous.pixels)<18:
        return None
    params = dict(winSize=(21, 21), maxLevel=3,
                  criteria=(cv.TERM_CRITERIA_COUNT | cv.TERM_CRITERIA_EPS, 25, .01))
    orig = np.ascontiguousarray(previous.pixels, dtype=np.float32).reshape(-1, 1, 2)
    flags = 0 if initial is None else cv.OPTFLOW_USE_INITIAL_FLOW
    tracked, ok1, err = cv.calcOpticalFlowPyrLK(previous.image, current, orig, initial, flags=flags, **params)
    back = orig.copy() if initial is not None else None
    reverse, ok2, _ = cv.calcOpticalFlowPyrLK(current, previous.image, tracked, back, flags=flags, **params)
    ok = (ok1.ravel().astype(bool) & ok2.ravel().astype(bool) & (err.ravel()<22)
          & (np.linalg.norm((orig-reverse).reshape(-1, 2), axis=1)<.9))
    xy = tracked.reshape(-1, 2)[ok].astype(float)
    pts = previous.metric[ok]
    if len(pts)<16 or np.min(np.ptp(xy, axis=0)) < min(current.shape)*.15:
        return None
    solved, r, t, inliers = cv.solvePnPRansac(pts, xy, camera.K, camera.D, iterationsCount=100,
                                             reprojectionError=2.5, confidence=.999, flags=cv.SOLVEPNP_EPNP)
    if not solved or inliers is None or len(inliers)<max(14, len(pts)*.55):
        return None
    pick = inliers.ravel()
    if np.linalg.det(np.cov(xy[pick].T)) < 1.e5:
        return None
    r, t = cv.solvePnPRefineLM(pts[pick], xy[pick], camera.K, camera.D, r, t)
    projected = cv.projectPoints(pts[pick], r, t, camera.K, camera.D)[0][:, 0]
    delta = projected-xy[pick]
    rms = float(np.sqrt(np.sum(delta*delta)/len(pick)))
    # A refinement must never rescue a rejected PnP step.
    if not (rms < 1.7 and np.linalg.norm(t) < .50 and rotation_angle(mat(r)) < 45):
        return None
    flow = np.inf
    if robust:
        motion = np.linalg.norm(xy[pick]-previous.pixels[ok][pick], axis=1)
        flow = float(np.percentile(motion, 80))
        if flow < 2.:
            r, t, pick, delta = _local_fit(pts, xy, camera, pick, r, t, delta, flow)
            rms = float(np.sqrt(np.sum(delta*delta)/len(pick)))
    rot = mat(r).T
    trans = -rot @ t.ravel()
    # When gyro fusion revises the rotation, translation must be solved again.
    # Store this small linear operator instead of the full feature tracks.
    rays = camera.rays(xy[pick])
    horizontal = np.array([1., 0., 0.])-np.outer(rays[:, 0], [0., 0., 1.])
    vertical = np.array([0., 1., 0.])-np.outer(rays[:, 1], [0., 0., 1.])
    design = np.stack([horizontal, vertical], axis=1)
    weights = 1./np.maximum(pts[pick, 2], .1)**2
    terms = np.einsum("nki,nkj,n->nij", design, design, weights)
    normal = terms.sum(axis=0)
    weighted_points = np.einsum("nij,nk->ijk", terms, pts[pick])
    fit = np.linalg.solve(normal, weighted_points.reshape(3, 9)) if np.linalg.cond(normal)<1.e4 else None
    return MotionEdge(rot, trans, len(pick), rms, fit, flow)
