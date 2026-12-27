"""Optional CPU detectors in unmirrored RGB optical pixels. No camera APIs."""
import math
import cv2 as cv
import numpy as np
from models import DEFAULT, verified_model


COCO = ("person|bicycle|car|motorcycle|airplane|bus|train|truck|boat|traffic light|fire hydrant|"
        "stop sign|parking meter|bench|bird|cat|dog|horse|sheep|cow|elephant|bear|zebra|giraffe|backpack|"
        "umbrella|handbag|tie|suitcase|frisbee|skis|snowboard|sports ball|kite|baseball bat|baseball glove|"
        "skateboard|surfboard|tennis racket|bottle|wine glass|cup|fork|knife|spoon|bowl|banana|apple|sandwich|"
        "orange|broccoli|carrot|hot dog|pizza|donut|cake|chair|couch|potted plant|bed|dining table|toilet|"
        "tv|laptop|mouse|remote|keyboard|cell phone|microwave|oven|toaster|sink|refrigerator|book|clock|vase|"
        "scissors|teddy bear|hair drier|toothbrush").split("|")
BONES = [(start + i, start + i + 1) for start in (1, 5, 9, 13, 17) for i in range(3)]
BONES += [(0, 1), (0, 5), (5, 9), (9, 13), (13, 17), (17, 0)]


def _net(kind, root):
    net = cv.dnn.readNetFromONNX(str(verified_model(kind, root)))
    net.setPreferableBackend(cv.dnn.DNN_BACKEND_OPENCV)
    return net


def _nms(boxes, scores, threshold, overlap):
    choices = np.flatnonzero(scores >= threshold)
    if not len(choices):
        return []
    indices = cv.dnn.NMSBoxes(boxes[choices].tolist(), scores[choices].tolist(), threshold, overlap)
    return choices[np.asarray(indices, dtype=int).ravel()]


def _grid(n):
    y, x = np.indices((n, n), dtype=np.float32)
    return np.stack([x, y], axis=-1).reshape(-1, 2)


def _clip_box(box, shape):
    x, y, w, h = box
    return np.clip([x, y, x + w, y + h], 0, [shape[1], shape[0], shape[1], shape[0]]).tolist()


class Objects:
    def __init__(self, root=DEFAULT):
        self.net = _net("object", root)
        self.grid = np.vstack([_grid(n) for n in (80, 40, 20)])
        self.strides = np.vstack([np.full((n*n, 1), 640/n, np.float32) for n in (80, 40, 20)])

    def detect(self, bgr):
        h, w = bgr.shape[:2]
        scale = 640/max(w, h)
        resized = cv.resize(bgr, (round(w*scale), round(h*scale)))
        tensor = np.full((640, 640, 3), 114, np.uint8)
        tensor[:resized.shape[0], :resized.shape[1]] = resized
        self.net.setInput(cv.dnn.blobFromImage(tensor))
        pred = self.net.forward().reshape(-1, 85)
        label = np.argmax(pred[:, 5:], axis=1)
        score = pred[:, 4]*pred[np.arange(len(pred)), 5+label]
        center = (pred[:, :2]+self.grid)*self.strides/scale
        size = np.exp(np.clip(pred[:, 2:4], -12, 12))*self.strides/scale
        boxes = np.hstack((center-size*.5, size))
        result = []
        for category in np.unique(label[score >= .45]):
            for i in _nms(boxes, score*(label == category), .45, .48):
                x1, y1, x2, y2 = _clip_box(boxes[i], bgr.shape)
                if x2-x1 >= 6 and y2-y1 >= 6:
                    result.append(dict(kind="object", label=COCO[category], score=float(score[i]),
                                       box=[x1, y1, x2, y2]))
        return sorted(result, key=lambda d: -d["score"])[:32]


class Hands:
    def __init__(self, root=DEFAULT):
        self.palm = _net("palm", root)
        self.hand = _net("hand", root)
        self.anchors = np.vstack([np.repeat((_grid(n)+.5)*(192/n), count, axis=0)
                                  for n, count in ((24, 2), (12, 6))])

    def palms(self, rgb):
        h, w = rgb.shape[:2]
        scale = 192/max(w, h)
        dst = cv.resize(rgb, (round(w*scale), round(h*scale)))
        y, x = (192-dst.shape[0])//2, (192-dst.shape[1])//2
        image = np.zeros((192, 192, 3), np.float32)
        image[y:y+dst.shape[0], x:x+dst.shape[1]] = dst/255.
        self.palm.setInput(image[None])
        reg, logits = self.palm.forward(["Identity", "Identity_1"])
        score = 1/(1+np.exp(-np.clip(logits.ravel(), -80, 80)))
        center = (self.anchors + reg[0, :, :2] - [x, y])/scale
        wh = reg[0, :, 2:4]/scale
        boxes = np.column_stack((center-wh/2, wh))
        for i in _nms(boxes, score, .64, .32)[:4]:
            marks = (reg[0, i, 4:].reshape(-1, 2)+self.anchors[i]-[x, y])/scale
            yield marks, float(score[i])

    def landmarks(self, rgb, palm):
        up = palm[2]-palm[0]
        if np.linalg.norm(up)<5:
            return None
        up /= np.linalg.norm(up)
        # Camera pixel directions for right and down in the upright hand crop.
        basis = np.array([[-up[1], up[0]], -up])
        rotated = palm @ basis.T
        span = np.ptp(rotated, axis=0)
        side = 3.0*max(span)
        if side < 32:
            return None
        center = (rotated.min(0)+rotated.max(0))*.5
        center[1] -= .4*span[1]
        affine = np.column_stack((basis, -center))*(224/side)
        affine[:, 2] += 112
        crop = cv.warpAffine(rgb, affine, (224, 224), flags=cv.INTER_LINEAR)
        self.hand.setInput(crop[None].astype(np.float32)/255.)
        landmarks, confidence, _, _ = self.hand.forward(["Identity","Identity_1","Identity_2","Identity_3"])
        if confidence.item()<.70:
            return None
        xy = landmarks.reshape(21, 3)[:, :2]
        pts = cv.transform(xy[None], cv.invertAffineTransform(affine))[0]
        if not np.all(np.isfinite(pts)) or np.min(np.ptp(pts, axis=0))<10:
            return None
        return pts, float(confidence.item())

    def detect(self, bgr):
        rgb = cv.cvtColor(bgr, cv.COLOR_BGR2RGB)
        out = []
        for palm, pscore in self.palms(rgb):
            result = self.landmarks(rgb, palm)
            if result is None:
                continue
            pts, score = result
            w = float(np.linalg.norm(pts[5]-pts[17]))
            if w<8:
                continue
            out.append(dict(kind="hand", label="hand", score=score, palm_score=pscore,
                            box=_clip_box(np.r_[pts.min(0), np.ptp(pts, axis=0)], bgr.shape),
                            landmarks_xy=pts.tolist(), pinch_ratio=float(np.linalg.norm(pts[4]-pts[8])/w)))
        return out


class Tags:
    def __init__(self, edge_mm):
        if not 1 <= edge_mm <= 2000:
            raise ValueError("Set the measured black square edge length in mm.")
        dictionary = cv.aruco.getPredefinedDictionary(cv.aruco.DICT_APRILTAG_36h11)
        params = cv.aruco.DetectorParameters()
        params.cornerRefinementMethod = cv.aruco.CORNER_REFINE_SUBPIX
        self.detector = cv.aruco.ArucoDetector(dictionary, params)
        self.square = np.array([[-1, 1, 0], [1, 1, 0], [1, -1, 0], [-1, -1, 0]], np.float64)*edge_mm*.0005

    def detect(self, image, k, distortion):
        corners, ids, _ = self.detector.detectMarkers(image)
        out = []
        if ids is None:
            return out
        for quad, tag in zip(corners, ids.ravel()):
            xy = quad.reshape(4, 2).astype(np.float64)
            if abs(cv.contourArea(xy.astype(np.float32))) < 32*32:
                continue
            ok, rot, trans = cv.solvePnP(self.square, xy, k, distortion, flags=cv.SOLVEPNP_IPPE_SQUARE)
            if not ok or not np.all(np.isfinite(trans)) or trans[2, 0]<=0:
                continue
            rot, trans = cv.solvePnPRefineLM(self.square, xy, k, distortion, rot, trans)
            predicted = cv.projectPoints(self.square, rot, trans, k, distortion)[0].reshape(4, 2)
            residual = math.sqrt(np.square(predicted-xy).sum()/4)
            if residual<=2 and trans[2, 0]>0:
                out.append(dict(kind="tag", label="36h11-"+str(tag), corners=xy.tolist(),
                                box=np.r_[xy.min(0), xy.max(0)].tolist(), tag_xyz_m=trans.ravel().tolist(),
                                rvec=rot.ravel().tolist(), rms_px=residual))
        return out


def add_measurement(item, uv, xyz):
    """Use only reliable native cells in the central region of a detection."""
    item["tof_xyz_m"] = None
    item["support"] = 0
    if len(xyz)<4:
        return
    if item["kind"] == "hand":
        palm = np.asarray(item["landmarks_xy"], np.float32)[[0, 1, 5, 9, 13, 17]]
        poly = cv.convexHull(palm*.85 + .15*palm.mean(0))
        selected = np.array([cv.pointPolygonTest(poly, tuple(map(float, p)), False)>=0 for p in uv])
    else:
        x0, y0, x1, y1 = item["box"]
        x, y = uv.T
        selected = (abs(x-(x0+x1)*.5) < .23*(x1-x0)) & (abs(y-(y0+y1)*.5) < .23*(y1-y0))
    points = xyz[selected]
    if len(points)<4:
        return
    z = points[:, 2]
    close = np.abs(z-np.median(z)) <= .035
    if close.sum()>=4 and close.mean()>=.7:
        item["tof_xyz_m"] = np.median(points[close], axis=0).tolist()
        item["support"] = int(close.sum())


class Tracker:
    """One-to-one association. Never publish predictions during occlusion."""
    def __init__(self, max_age=.35):
        self.max_age = max_age
        self.last = []
        self.next_id = 1

    def update(self, items, time_s):
        pairs = []
        for i, item in enumerate(items):
            a = np.asarray(item["box"]).reshape(2, 2)
            for j, previous in enumerate(self.last):
                if (item["label"] != previous["label"] or item["kind"] != previous["kind"] or
                        not 0 < time_s-previous["time_s"] < self.max_age):
                    continue
                b = np.asarray(previous["box"]).reshape(2, 2)
                extent = np.maximum(0, np.minimum(a[1], b[1])-np.maximum(a[0], b[0]))
                intersection = extent.prod()
                union = (a[1]-a[0]).prod()+(b[1]-b[0]).prod()-intersection
                iou = intersection/max(1., union)
                if iou>=.23:
                    pairs.append((-iou, i, j))
        assigned = set()
        for _, i, j in sorted(pairs):
            if j not in assigned and "track_id" not in items[i]:
                items[i]["track_id"] = self.last[j]["track_id"]
                items[i]["consecutive"] = self.last[j]["consecutive"]+1
                assigned.add(j)
        for item in items:
            item["time_s"] = time_s
            if "track_id" not in item:
                item["consecutive"] = 1
                item["track_id"] = self.next_id
                self.next_id += 1
        self.last = items
        return items
