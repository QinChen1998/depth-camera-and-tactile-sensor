"""Verified revisits and a bounded SE(3) keyframe pose graph, offline only."""
from collections import defaultdict
from dataclasses import dataclass, replace
from functools import lru_cache
from heapq import heappush, heappushpop

import cv2 as cv
import numpy as np

from geometry import Observations, estimate_edge, mat, rotation_angle, vec
from inertial import blend_rotation
from slam_reconnect import checked_pair, inertial_check, registration


@dataclass
class Link:
    a: int
    b: int
    R: np.ndarray
    t: np.ndarray
    kind: str = "odometry"
    support: int = 0
    rms: float = 0.
    confirmed_by: tuple = None
    verification: str = ""


def relative(i, j, poses):
    a, b = poses[i], poses[j]
    return Link(i, j, a.R.T @ b.R, a.R.T @ (b.p-a.p))


def correction(link, poses):
    a, b = poses[link.a], poses[link.b]
    R = a.R @ link.R @ b.R.T
    return R, a.p+a.R @ link.t-R @ b.p


class Archive:
    """Share bounded RGB image and descriptor caches across the four solvers."""
    def __init__(self, gray_at, camera, imu=None, cuts=None):
        self.camera = camera
        self.imu, self.cuts = imu, cuts
        self.orb = cv.ORB_create(nfeatures=900, fastThreshold=10, edgeThreshold=18)
        self.image = lru_cache(maxsize=18)(gray_at)
        self.descriptors = lru_cache(maxsize=128)(self._describe)
        self.signatures = {}

    def signature(self, i):
        if i not in self.signatures:
            thumb = cv.resize(self.image(i), (48, 27), interpolation=cv.INTER_AREA).astype(float)
            v = thumb.ravel()-thumb.mean()
            self.signatures[i] = v/max(1.e-6, np.linalg.norm(v))
        return self.signatures[i]

    def _describe(self, i):
        gray = self.image(i)
        features, desc = self.orb.detectAndCompute(gray, None)
        return np.array([kp.pt for kp in features], np.float32), desc

    def homography(self, i, j):
        x, da = self.descriptors(i)
        y, db = self.descriptors(j)
        if min(len(x), len(y)) < 40:
            return None
        matcher = cv.BFMatcher(cv.NORM_HAMMING)
        forward = matcher.knnMatch(da, db, k=2)
        good = [a for a, b in forward if a.distance < .76*b.distance and a.distance < 60]
        if len(good) < 22:
            return None
        reverse = {m.queryIdx: m.trainIdx for m in matcher.match(db, da)}
        pairs = [(m.queryIdx, m.trainIdx) for m in good if reverse.get(m.trainIdx) == m.queryIdx]
        if len(pairs) < 20:
            return None
        u, v = np.asarray(pairs).T
        cv.setRNGSeed(1717)
        H, valid = cv.findHomography(x[u], y[v], cv.RANSAC, 3.)
        if H is None or not np.isfinite(H).all() or np.linalg.cond(H) > 1.e6:
            return None
        keep = valid.ravel().astype(bool)
        if keep.sum() < max(18, len(u)*.45):
            return None
        for p in (x[u[keep]], y[v[keep]]):
            if cv.contourArea(cv.convexHull(p)) < .025*self.camera.width*self.camera.height:
                return None
        return H

    def verify(self, i, j, poses):
        H = self.homography(i, j)
        if H is None:
            return None

        def solve(a, b, warp):
            xy, xyz = poses[a].landmarks
            obs = Observations(self.image(a), xy, xyz, a, 0.)
            seed = cv.perspectiveTransform(np.ascontiguousarray(xy[:, None], np.float32), warp)
            cv.setRNGSeed(312)
            return estimate_edge(obs, self.image(b), self.camera, initial=seed)

        a = solve(i, j, H)
        if a is None or a.count < 25 or a.rms > 1.35:
            return None
        b = solve(j, i, np.linalg.inv(H))
        if (b is None or b.count < 25 or b.rms > 1.35
                or rotation_angle(a.rotation @ b.rotation) > 1.7
                or np.linalg.norm(a.translation+a.rotation @ b.translation) > .035):
            return None
        same = poses[i].segment == poses[j].segment
        link = Link(i, j, a.rotation, a.translation, "loop" if same else "relocalization",
                    min(a.count, b.count), max(a.rms, b.rms))
        return link


def keyframes(poses, times):
    keys = []
    by_segment = defaultdict(list)
    for i, p in enumerate(poses):
        if p is not None and p.landmarks is not None and len(p.landmarks[0]) >= 25:
            by_segment[p.segment].append(i)
    for support in by_segment.values():
        selected = [support[0]]
        for i in support[1:]:
            gap = times[i]-times[selected[-1]]
            if gap >= .38 or (gap >= .19 and rotation_angle(poses[i].R.T @ poses[selected[-1]].R) > 12.):
                selected.append(i)
        if support[-1] != selected[-1] and times[support[-1]]-times[selected[-1]] >= .095:
            selected.append(support[-1])
        keys.extend(selected)
    return keys


def _supported(hit, poses, travel):
    """A longer trajectory can accumulate larger drift. Allow that only
    with high support in *both* directions and two distinct pairs of views.
    """
    if poses[hit.a].segment != poses[hit.b].segment:
        return True, False
    pred = relative(hit.a, hit.b, poses)
    angle = rotation_angle(pred.R.T @ hit.R)
    discrepancy = np.linalg.norm(pred.t-hit.t)
    if discrepancy <= .22:
        return angle <= 12., False
    length = travel[hit.b]-travel[hit.a]
    return (length >= 8. and discrepancy <= min(.8, .22+.015*length)
            and angle <= 6. and hit.support >= 40 and hit.rms <= 1.2), True


def _consistent(first, second, poses, large):
    Ra, pa = correction(first, poses)
    Rb, pb = correction(second, poses)
    if large:
        for i, j in ((first.a, second.a), (first.b, second.b)):
            if np.linalg.norm(poses[i].p-poses[j].p) < .04:
                return False
        if min(first.support, second.support) < 40 or max(first.rms, second.rms) > 1.2:
            return False
    return (rotation_angle(Ra.T @ Rb) < (1. if large else 2.5)
            and np.linalg.norm((Ra-Rb) @ poses[second.b].p+pa-pb) < (.035 if large else .04))


def revisits(keys, poses, times, archive):
    """An appearance match proposes a return. Confirm with a second distinct
    frame and a compatible 3-D transform before connecting two local maps.
    """
    links, pending, last = [], {}, {}
    tests = 0
    travel = np.cumsum([0.]+[np.linalg.norm(b.p-a.p) if a and b and a.segment == b.segment else 0.
                             for a, b in zip(poses, poses[1:])])
    for k, j in enumerate(keys):
        sig = archive.signature(j)
        candidates = []
        for i in keys[:k]:
            same = poses[i].segment == poses[j].segment
            if same and times[j]-times[i] < 4.:
                continue
            length = travel[j]-travel[i] if same else 0.
            if same and np.linalg.norm(poses[i].p-poses[j].p) > min(1.25, .65+.015*length):
                continue
            pair = poses[i].segment, poses[j].segment
            if times[j]-last.get(pair, -1.e5) < 2.:
                continue
            score = float(archive.signature(i) @ sig)
            prior, large = pending.get(pair, (None, False))
            # After a geometrically strong but large correction, inspect
            # neighbouring keyframes as independent confirmation. A small
            # camera turn can change global thumbnail correlation sharply.
            if (large and .08 < times[j]-times[prior.b] < 1.3
                    and 0 < abs(times[i]-times[prior.a]) < .65):
                candidates.append((2.+score, i))
            elif score > .48 or (length >= 8. and score > .30 and np.trace(poses[i].R.T @ poses[j].R) > 2.4):
                candidates.append((score, i))
        candidates.sort(reverse=True)
        for _, i in candidates[:5]:
            if poses[i].segment == poses[j].segment:
                # Repeated static frames cannot establish a return.
                interval = [p for p in keys[:k] if i < p < j]
                if not any(np.linalg.norm(poses[p].p-poses[i].p) > .025 or
                           rotation_angle(poses[i].R.T @ poses[p].R) > 8. for p in interval):
                    continue
            tests += 1
            hit = archive.verify(i, j, poses)
            if hit is None:
                continue
            ok, large = _supported(hit, poses, travel)
            if not ok:
                continue
            pair = poses[i].segment, poses[j].segment
            prior, earlier_large = pending.get(pair, (None, False))
            if prior and .08 < times[j]-times[prior.b] < 1.3:
                if _consistent(prior, hit, poses, large or earlier_large):
                    links.append(replace(hit, confirmed_by=(prior.a, prior.b)))
                    last[pair] = times[j]
                    del pending[pair]
                    break
                if earlier_large:
                    continue
            pending[pair] = hit, large
            break
    return links, tests


def _skew(v):
    x, y, z = v
    return np.array([[0., -z, y], [z, 0., -x], [-y, x, 0.]])


def _step(R, p, edges, first):
    """Linearize relative poses in local right-increments. Block-Jacobi PCG
    keeps memory linear in the number of keyframes and observed links.
    """
    count = len(edges)
    a, b = np.array([(e.a, e.b) for e in edges], dtype=int).T
    A, B = np.zeros((2, count, 6, 6))
    residual = np.empty((count, 6))
    for k, e in enumerate(edges):
        rel = R[e.a].T @ R[e.b]
        d = R[e.a].T @ (p[e.b]-p[e.a])
        residual[k] = np.r_[vec(e.R.T @ rel), d-e.t]
        A[k, :3, :3] = -e.R.T
        A[k, 3:, :3] = _skew(d)
        A[k, 3:, 3:] = -np.eye(3)
        B[k, :3, :3] = np.eye(3)
        B[k, 3:, 3:] = rel
        length = max(.5, e.rms)
        # Conservative uncertainty floors (radians and metres), not a
        # calibrated sensor covariance. Limit any one return's influence.
        if e.kind == "inertial_odometry":
            # A gyro-constrained increment has stronger short-term angular
            # support than translation reconstructed from visual scale.
            sr, st = .001, .004
        elif e.kind == "depth_inertial_odometry":
            # Depth constrains scale without replacing the inertial attitude.
            sr, st = .001, .002
        else:
            sr, st = (.003, .002) if e.kind == "odometry" else (.006*length, .005*length)
        weight = np.array([1./sr]*3+[1./st]*3)
        if e.kind in ("loop", "relocalization"):
            weight *= np.sqrt(min(1., 4./max(1., np.linalg.norm(residual[k]*weight))))
        residual[k] *= weight
        A[k] *= weight[:, None]
        B[k] *= weight[:, None]
    A[a == first] = 0
    B[b == first] = 0
    At, Bt = A.transpose(0, 2, 1), B.transpose(0, 2, 1)

    def mul(m, v):
        return np.einsum("ijk,ik->ij", m, v)

    def trans(v):
        out = np.zeros((len(R), 6))
        np.add.at(out, a, mul(At, v))
        np.add.at(out, b, mul(Bt, v))
        return out

    diag = np.tile(np.eye(6)*1.e-6, (len(R), 1, 1))
    np.add.at(diag, a, At @ A)
    np.add.at(diag, b, Bt @ B)
    inv = np.linalg.inv(diag)
    r = -trans(residual)
    x = np.zeros_like(r)
    d = mul(inv, r)
    rz = np.sum(d*r)
    for _ in range(min(220, len(R)*6)):
        if rz < 1.e-12:
            break
        Hd = trans(mul(A, d[a])+mul(B, d[b]))+1.e-6*d
        alpha = rz/max(1.e-15, np.sum(d*Hd))
        x += alpha*d
        r -= alpha*Hd
        z = mul(inv, r)
        new = np.sum(z*r)
        d = z+(new/rz)*d
        rz = new
    return x


def optimize(poses, times, keys, links):
    """Anchor one pose per connected component. Interpolate rigid corrections
    only inside continuous odometry segments, keeping all lost frames empty.
    """
    by_segment = defaultdict(list)
    nodes = defaultdict(list)
    for i, p in enumerate(poses):
        if p is not None:
            by_segment[p.segment].append(i)
    for k in keys:
        nodes[poses[k].segment].append(k)
    fixed = [None if x is None else replace(x, component=x.segment) for x in poses]
    todo = set(by_segment)
    while todo:
        root = min(todo)
        align = {root: (np.eye(3), np.zeros(3))}
        changed = True
        while changed:
            changed = False
            for e in links:
                sa, sb = poses[e.a].segment, poses[e.b].segment
                if (sa in align) == (sb in align):
                    continue
                rot, pos = correction(e, poses)
                if sb in align:
                    sa, sb = sb, sa
                    rot, pos = rot.T, -rot.T @ pos
                base, start = align[sa]
                align[sb] = base @ rot, start+base @ pos
                changed = True
        todo.difference_update(align)
        constraints = [e for e in links if poses[e.a].segment in align]
        if not constraints:
            continue
        order = [i for s in sorted(align) for i in nodes[s]]
        index = {i: k for k, i in enumerate(order)}
        for s in align:
            for i, j in zip(nodes[s], nodes[s][1:]):
                edge = relative(i, j, poses)
                methods = {p.method for p in poses[i:j+1] if p is not None}
                if methods == {"tof_scale"}:
                    edge.kind = "depth_inertial_odometry"
                elif methods <= {"vio", "tof_scale"}:
                    edge.kind = "inertial_odometry"
                constraints.append(edge)
        edges = [replace(e, a=index[e.a], b=index[e.b]) for e in constraints]
        R = np.array([align[poses[i].segment][0] @ poses[i].R for i in order])
        p = np.array([align[poses[i].segment][0] @ poses[i].p+align[poses[i].segment][1] for i in order])
        for _ in range(6):
            dx = _step(R, p, edges, 0)
            p += np.einsum("nij,nj->ni", R, dx[:, 3:])
            R = R @ np.stack([mat(v) for v in dx[:, :3]])
            if np.max(np.abs(dx)) < 1.e-7:
                break
        transforms = {i: (R[k] @ poses[i].R.T, p[k]-R[k] @ poses[i].R.T @ poses[i].p)
                      for k, i in enumerate(order)}
        for s in align:
            kk = np.asarray(nodes[s])
            for i in by_segment[s]:
                j = np.searchsorted(kk, i)
                left, right = kk[max(0, j-1)], kk[min(j, len(kk)-1)]
                alpha = 0. if left == right else (times[i]-times[left])/(times[right]-times[left])
                r0, t0 = transforms[left]
                r1, t1 = transforms[right]
                rot = blend_rotation(r0, r1, alpha)
                pos = rot @ poses[i].p+t0*(1.-alpha)+t1*alpha
                fixed[i] = replace(poses[i], R=rot @ poses[i].R, p=pos, component=root)
    return fixed


def _delayed_match(archive, poses, times, keys, old, new, occupied):
    """Search nearby keyframes when the boundary images share too little texture.

    The candidate must also reproduce the measured boundary motion, using
    local odometry on both sides. The IMU fit never becomes a graph edge.
    """
    prediction = inertial_check(archive.imu, poses, times, old, new)
    if prediction is None:
        return None, 0
    imu = archive.imu
    left, right = [], []
    for k in keys:
        if imu.span[k] != imu.span[old] or poses[k].method not in ("vio", "tof_scale"):
            continue
        if poses[k].segment == poses[old].segment and 0 <= times[old]-times[k] <= 12.:
            left.append(k)
        if poses[k].segment == poses[new].segment and .4 <= times[k]-times[new] <= 12. and k not in occupied:
            right.append(k)
    proposals = []
    for i in left:
        for j in right:
            if np.trace(imu.R[i].T @ imu.R[j]) < 2.73:
                continue
            similarity = float(archive.signature(i) @ archive.signature(j))
            if similarity > .60:
                proposals.append((similarity, i, j))
    tested = 0

    @lru_cache(maxsize=16)
    def measure(i, j):
        nonlocal tested
        if tested >= 12:
            return None
        tested += 1
        result = registration(archive, poses, times, i, j, interior=True)
        if result is None or result[2] < 60 or result[3] > 1.2:
            return None
        R, t, count, rms = result
        hit = Link(i, j, R, t, "relocalization", count, rms, verification="multiview_delayed")
        base, origin = correction(hit, poses)
        inferred = poses[old].R.T @ (base @ poses[new].p+origin-poses[old].p)
        rotation = poses[old].R.T @ base @ poses[new].R
        if (rotation_angle(rotation.T @ prediction[0]) > 1.5
                or np.linalg.norm(inferred-prediction[1]) > .05+.035*(times[new]-times[old])):
            return None
        return hit

    for _, i, j in sorted(proposals, reverse=True)[:12]:
        hit = measure(i, j)
        if hit is None:
            continue
        other = _confirm_nearby(hit, poses, times, left, right, measure)
        if other:
            return other, tested
    return None, tested


def _confirm_nearby(hit, poses, times, left, right, measure):
    # A strong first match predicts which nearby views may overlap.
    # The next pair is remeasured without using this transform as a seed.
    R, p = correction(hit, poses)
    around = [(np.linalg.norm(R @ poses[b].p+p-poses[a].p), a, b)
              for a in left if poses[a].segment == poses[hit.a].segment and .08 < abs(times[a]-times[hit.a]) < .65
              for b in right if poses[b].segment == poses[hit.b].segment and .08 < abs(times[b]-times[hit.b]) < .65]
    for _, a, b in sorted(around)[:4]:
        other = measure(a, b)
        if other is None:
            continue
        first, last = sorted((other, hit), key=lambda e: e.b)
        if _consistent(first, last, poses, True):
            return replace(last, confirmed_by=(first.a, first.b))
    return None


def reconnect(poses, times, archive, keys, links):
    """Try only unlinked adjacent segments separated by a short visual loss."""
    if getattr(archive, "imu", None) is None:
        return 0
    pairs = {(poses[e.a].segment, poses[e.b].segment) for e in links}
    occupied = {e.b for e in links}
    support = {poses[k].segment for k in keys}
    previous = None
    tested = 0
    for j, current in enumerate(poses):
        if current is None:
            continue
        i, previous = previous, j
        if i is None or j == i+1 or not 0. < times[j]-times[i] <= 2.5:
            continue
        pair = poses[i].segment, current.segment
        if (pair[0] == pair[1] or pair in pairs or not support.issuperset(pair)
                or poses[i].method not in ("vio", "tof_scale") or current.method not in ("vio", "tof_scale")
                or (archive.cuts is not None and np.any(archive.cuts[i+1:j+1]))
                or not archive.imu.span[i] or np.any(archive.imu.span[i:j+1] != archive.imu.span[i])):
            continue
        tested += 1
        first = checked_pair(archive, poses, times, i, j)
        if first is not None:
            prior = Link(i, j, *first[:2], "relocalization", *first[2:])
            # Verify the shift in a distinct pair. Stop after three nearby
            # baselines, even if the image contains many repeated features.
            a, b = i-1, j+1
            for delay in (.095, .145, .195):
                while a >= 0 and poses[a] and poses[a].segment == pair[0] and times[i]-times[a] < delay:
                    a -= 1
                while b < len(poses) and poses[b] and poses[b].segment == pair[1] and times[b]-times[j] < delay:
                    b += 1
                if (a < 0 or b >= len(poses) or poses[a] is None or poses[b] is None
                        or (poses[a].segment, poses[b].segment) != pair or times[b]-times[a] > 2.5):
                    break
                if (b not in occupied and min(np.linalg.norm(poses[a].p-poses[i].p),
                                              np.linalg.norm(poses[b].p-current.p)) >= .015):
                    tested += 1
                    other = checked_pair(archive, poses, times, a, b)
                    if other is not None:
                        hit = Link(a, b, *other[:2], "relocalization", *other[2:], confirmed_by=(i, j),
                                   verification="multiview_imu_checked")
                        if _consistent(prior, hit, poses, False):
                            keys.extend([a, b])
                            links.append(hit)
                            occupied.add(b)
                            pairs.add(pair)
                            break
                a, b = a-1, b+1
        if pair not in pairs:
            delayed, extra = _delayed_match(archive, poses, times, keys, i, j, occupied)
            tested += extra
            if delayed:
                links.append(delayed)
                occupied.add(delayed.b)
                pairs.add(pair)
    return tested


def _return_after_recovery(poses, fixed, times, archive, keys, links):
    """Use proximity only after the maps were joined by independent evidence.

    Rank distant returns in the first solution. Measure each constraint
    from the original local poses so graph corrections cannot verify themselves.
    """
    if not any(e.kind == "relocalization" for e in links):
        return [], 0
    travel, lengths = np.zeros(len(poses)), defaultdict(float)
    for i, p in enumerate(fixed):
        if p is None:
            continue
        if i and fixed[i-1] and fixed[i-1].segment == p.segment:
            lengths[p.component] += np.linalg.norm(p.p-fixed[i-1].p)
        travel[i] = lengths[p.component]
    candidates = []
    eligible = [i for i in keys if poses[i].method in ("vio", "tof_scale")]
    parent = {fixed[i].segment: fixed[i].segment for i in keys}

    def root(s):
        while parent[s] != s:
            s = parent[s]
        return s

    seen = 0
    for k, j in enumerate(eligible):
        while seen < len(links) and links[seen].b < j:
            e = links[seen]
            parent[root(poses[e.b].segment)] = root(poses[e.a].segment)
            seen += 1
        if travel[j] < 8. or any(abs(times[j]-times[e.b]) < 2. for e in links):
            continue
        for i in eligible[:k]:
            a, b = fixed[i], fixed[j]
            length = travel[j]-travel[i]
            if (length < 8. or a.segment == b.segment or root(a.segment) != root(b.segment)
                    or np.linalg.norm(b.p-a.p) > min(1.25, .65+.015*length)
                    or np.trace(a.R.T @ b.R) < 2.75):
                continue
            similarity = float(archive.signature(i) @ archive.signature(j))
            if similarity > .45:
                push = heappush if len(candidates) < 16 else heappushpop
                push(candidates, (similarity, i, j))
    tests, found = 0, []

    @lru_cache(maxsize=32)
    def measure(i, j):
        nonlocal tests
        if tests >= 16 or travel[j]-travel[i] < 8. or any(abs(times[j]-times[e.b]) < 2. for e in links):
            return None
        tests += 1
        measured = registration(archive, poses, times, i, j, interior=True)
        if measured is None:
            return None
        R, t, count, rms = measured
        predicted = relative(i, j, fixed)
        if (rms > 1.2 or count < 40 or rotation_angle(predicted.R.T @ R) > 6.
                or np.linalg.norm(predicted.t-t) > min(.8, .22+.015*(travel[j]-travel[i]))):
            return None
        return Link(i, j, R, t, "loop", count, rms, verification="multiview_return")

    for _, i, j in sorted(candidates, reverse=True):
        if tests >= 16:
            break
        if any(fixed[j].component == fixed[e.b].component for e in found):
            continue
        hit = measure(i, j)
        if hit is not None:
            confirmed = _confirm_nearby(hit, poses, times, eligible, eligible, measure)
            if confirmed:
                found.append(confirmed)
    return found, tests


def solve_graph(poses, times, archive, close=True):
    keys = keyframes(poses, times)
    links, tested = revisits(keys, poses, times, archive) if close else ([], 0)
    if close:
        extra = reconnect(poses, times, archive, keys, links)
        if extra:
            tested += extra
            keys = sorted(set(keys))
            links.sort(key=lambda link: link.b)
    initial = fixed = optimize(poses, times, keys, links)
    if links:
        returns, count = _return_after_recovery(poses, fixed, times, archive, keys, links)
        tested += count
        if returns:
            links = sorted(links+returns, key=lambda link: link.b)
            fixed = optimize(poses, times, keys, links)
    evidence = []
    parent = {p.segment: p.segment for p in poses if p}
    def root(s):
        while parent[s] != s:
            s = parent[s]
        return s

    for link in links:
        def residual(path):
            edge = relative(link.a, link.b, path)
            return float(np.linalg.norm(edge.t-link.t)*1000)
        # Only the first confirmed link merging two disconnected submaps
        # constitutes recovery. Subsequent matches are additional loop edges.
        a, b = root(poses[link.a].segment), root(poses[link.b].segment)
        kind = "loop" if a == b else "relocalization"
        parent[b] = a
        evidence.append(dict(first=link.a, last=link.b, kind=kind, support=link.support, confirmed_by=link.confirmed_by,
                             rms_px=link.rms, before_mm=residual(poses) if link.kind == "loop" else None,
                             after_mm=residual(fixed)))
        if link.verification:
            evidence[-1]["verification"] = link.verification
        if link.verification == "multiview_return":
            evidence[-1]["before_mm"] = residual(initial)
    return fixed, keys, evidence, tested
