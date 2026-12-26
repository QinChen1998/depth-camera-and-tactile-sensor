"""Read the native workbench recording without any SDK or device access."""
import bisect
import json
import math
from collections import namedtuple
from pathlib import Path

import cv2 as cv
import numpy as np


Event = namedtuple("Event", "seq source_ns elapsed_ns offset size epoch flags missing")
Pair = namedtuple("Pair", "video depth time_s delta_ms")
IMU = np.dtype([("seq", "<u8"), ("time", "<u8"), ("earliest", "<u8"), ("latest", "<u8"),
                ("tick", "<u4"), ("flags", "<u4"), ("raw_gyro", "<i2", 3), ("raw_acc", "<i2", 3),
                ("gyro", "<f4", 3), ("acc", "<f4", 3), ("reserved", "<u4")])
assert IMU.itemsize == 80
REFERENCE = Path(__file__).resolve().parents[2] / "assets/camera/tof_to_rgb_sdk320.json"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def rotation(wxyz):
    q = np.asarray(wxyz, dtype=float)
    require(q.shape == (4,) and abs(np.linalg.norm(q)-1.) < .001, "Invalid orientation")
    s = np.linalg.norm(q[1:])
    return cv.Rodrigues(q[1:]*(2*math.atan2(s, q[0])/max(s, 1.e-12)))[0]


def quaternion(matrix):
    r = cv.Rodrigues(matrix)[0].ravel()
    a = np.linalg.norm(r)
    return np.r_[math.cos(a*.5), r*(math.sin(a*.5)/max(a, 1.e-12))].tolist()


class Calibration:
    """Rays and image coordinates are right-handed. SDK RGB is mirrored once."""
    def __init__(self, width, height):
        self.width, self.height = width, height
        require(0 < width <= 2304 and 0 < height <= 1296 and width*9 == height*16, "Expected 16:9 RGB")
        data = json.loads(REFERENCE.read_text(encoding="utf-8"))
        rgb = data["rgb_optical_model"]
        require(data["tof_grid"] == [48, 32] and rgb["image_size"] == [2304, 1296]
                and rgb["model_pixels_to_sdk_pixels"] == [[-1, 0, 2303], [0, 1, 0], [0, 0, 1]],
                "Unexpected camera geometry")
        self.R = np.array(data["R"], dtype=float)
        self.t = np.array(data["t_m"], dtype=float)
        self.K = np.array(rgb["K"], dtype=float)
        self.K[:2, :2] *= width/2304.
        self.K[:2, 2] = (self.K[:2, 2]+.5)*(width/2304.)-.5
        self.D = np.array(rgb["D"], dtype=float)

    def project(self, optical):
        if not len(optical):
            return np.empty((0, 2))
        return cv.projectPoints(optical, np.zeros(3), np.zeros(3), self.K, self.D)[0].reshape(-1, 2)

    def rays(self, pixels):
        if not len(pixels):
            return np.empty((0, 3))
        xy = cv.undistortPoints(np.ascontiguousarray(pixels, dtype=float).reshape(-1, 1, 2),
                                self.K, self.D).reshape(-1, 2)
        return np.column_stack((xy, np.ones(len(xy))))


class Recording:
    def __init__(self, source):
        source = Path(source)
        if source.is_file():
            require(source.name == "session.json", "Choose the recording folder or session.json")
            source = source.parent
        self.path = source.resolve()
        manifest = self.path / "session.json"
        require(manifest.stat().st_size <= 65536, "Unexpected session header size")
        m = self.meta = json.loads(manifest.read_text(encoding="utf-8-sig"))
        require(m["format"] == "cxwl-rgb-tof-imu" and m["schema"] == 1 and m["status"] in ("complete", "gaps")
                and m["sdk_mode"] in (1, 2) and (m["tof_width"], m["tof_height"]) == (48, 32)
                and m["imu_record"] == "CxwlDepthImuSample_LE80" and m["imu_axes"] == "chip"
                and m["rgb_encoding"] in ("jpeg95", "rgb8") and m["hardware_synchronized"] is False
                and m["tof_planes"] == "radial_m_f32le,snr_u8,valid_u8,xyz_m_3xf32le",
                "The lab requires a complete workbench recording with 48 x 32 ToF")
        self.mount = rotation(m["chip_to_camera_wxyz"]) if m["mount_calibrated"] else None
        self.width, self.height = m["rgb_width"], m["rgb_height"]
        self.camera = Calibration(self.width, self.height)
        self.events = {k: [] for k in ("rgb", "tof", "imu")}
        sizes = {k: (self.path / (k+".bin")).stat().st_size for k in self.events}
        positions, counts, sequences = ({k: 0 for k in sizes} for _ in range(3))
        previous = 0
        with (self.path / "frames.jsonl").open("rb") as stream:
            for index, line in enumerate(iter(lambda: stream.readline(4096), b"")):
                require(len(line) < 4095 and index < 2000000, "Bad index length")
                j = json.loads(line)
                kind = j["stream"]
                require(kind in self.events, "Unexpected stream")
                event = Event(j["seq"], j["source_ns"], j["elapsed_ns"], j["offset"], j["bytes"],
                              j.get("imu_epoch", 0), j.get("discontinuity", 0), j.get("missing_before", 0))
                require(all(type(x) is int and 0 <= x < 2**63 for x in event)
                        and (index > 0 or event.elapsed_ns == 0) and event.elapsed_ns >= previous
                        and event.source_ns > 0 and event.seq > sequences[kind]
                        and event.offset == positions[kind] and 0 < event.size <= 16*1024*1024
                        and event.offset+event.size <= sizes[kind], "Invalid event or truncated payload")
                if self.events[kind]:
                    require(event.source_ns >= self.events[kind][-1].source_ns, "Clock moved backwards")
                if kind == "imu":
                    require(event.size%80 == 0 and event.size <= 24*80 and "imu_epoch" in j, "Invalid IMU batch")
                elif kind == "tof":
                    require(event.size == 48*32*18, "Invalid ToF payload size")
                elif m["rgb_encoding"] == "rgb8":
                    require(event.size == 3*self.width*self.height, "Invalid RGB8 frame size")
                n = event.size//80 if kind == "imu" else 1
                sequences[kind] = event.seq+n-1
                counts[kind] += n
                positions[kind] += event.size
                self.events[kind].append(event)
                previous = event.elapsed_ns
        require(all(counts[k] and counts[k] == m[k+"_count"] for k in sizes)
                and sum(map(len, self.events.values())) == m["events"]
                and positions == sizes and previous == m["elapsed_ns"], "Recording index mismatch")
        self.origin = self.events["tof"][0].source_ns
        self.files = {}
        self._rgb_arrival = [e.elapsed_ns for e in self.events["rgb"]]

    def __enter__(self):
        for stream in self.events:
            self.files[stream] = (self.path / (stream+".bin")).open("rb")
        return self

    def __exit__(self, *args):
        for handle in self.files.values():
            handle.close()

    def _bytes(self, kind, e):
        handle = self.files[kind]
        handle.seek(e.offset)
        data = handle.read(e.size)
        require(len(data) == e.size, "Truncated "+kind)
        return data

    def pairs(self, seconds=None):
        """Host arrival is used only for association. Retain the original clock distinction."""
        for depth in self.events["tof"]:
            if seconds and depth.elapsed_ns > seconds*1.e9:
                break
            i = bisect.bisect_left(self._rgb_arrival, depth.elapsed_ns)
            video = min(self.events["rgb"][max(i-1, 0):i+1], key=lambda e: abs(e.elapsed_ns-depth.elapsed_ns))
            delta = (video.elapsed_ns-depth.elapsed_ns)/1.e6
            if abs(delta) <= 120:
                yield Pair(video, depth, (depth.source_ns-self.origin)*1.e-9, delta)

    def rgb(self, event):
        data = np.frombuffer(self._bytes("rgb", event), np.uint8)
        if self.meta["rgb_encoding"] == "jpeg95":
            bgr = cv.imdecode(data, cv.IMREAD_COLOR | cv.IMREAD_IGNORE_ORIENTATION)
            require(bgr is not None and bgr.shape == (self.height, self.width, 3), "Bad JPEG frame")
        else:
            bgr = cv.cvtColor(data.reshape(self.height, self.width, 3), cv.COLOR_RGB2BGR)
        return cv.flip(bgr, 1)

    def points(self, event):
        data = self._bytes("tof", event)
        n = 1536
        radial = np.frombuffer(data, "<f4", n)
        snr = np.frombuffer(data, "u1", n, n*4)
        mask = np.frombuffer(data, "u1", n, n*5)
        raw = np.frombuffer(data, "<f4", n*3, n*6).reshape(-1, 3)
        require((mask <= 1).all() and np.isfinite(radial).all() and np.all((radial>=0) & (radial<=16.384))
                and np.all(radial[mask == 0] == 0), "Invalid depth quality data")
        with np.errstate(over="ignore", invalid="ignore"):
            valid = ((mask == 1) & (radial > 0) & (snr >= 6) & (raw[:, 2] > 0)
                     & (np.abs(np.linalg.norm(raw, axis=1)-radial) < .002))
        cells = np.flatnonzero(valid)
        xyz = raw[valid] @ self.camera.R.T+self.camera.t
        uv = self.camera.project(xyz)
        inside = ((xyz[:, 2] > .01) & (uv[:, 0] >= 0) & (uv[:, 1] >= 0)
                  & (uv[:, 0] < self.width) & (uv[:, 1] < self.height))
        return cells[inside], xyz[inside], uv[inside]

    def imu(self, seconds=None):
        blocks, spans = [], []
        previous, epoch, segment = 0, -1, 0
        for e in self.events["imu"]:
            if seconds and e.elapsed_ns > (seconds+.5)*1.e9:
                break
            a = np.frombuffer(self._bytes("imu", e), IMU)
            require(np.array_equal(a["seq"], np.arange(e.seq, e.seq+len(a), dtype=np.uint64))
                    and np.isfinite(a["gyro"]).all() and np.isfinite(a["acc"]).all()
                    and np.all(a["tick"] < 2**24), "Corrupt IMU samples")
            if e.flags or e.missing or e.epoch != epoch or previous+1 != e.seq:
                segment += 1
            previous, epoch = e.seq+len(a)-1, e.epoch
            blocks.append(a)
            spans.append(np.full(len(a), segment, np.int32))
        require(blocks, "No IMU samples")
        raw, labels = np.concatenate(blocks), np.concatenate(spans)
        time = raw["time"].astype(np.int64)
        valid = (((raw["flags"] & 61) == 1) & (time > 0) &
                 (((raw["flags"] & 2) == 0) | ((raw["earliest"] <= raw["time"]) & (raw["latest"] >= raw["time"]))) &
                 (np.max(np.abs(raw["gyro"]), axis=1)<math.radians(249.9)) &
                 (np.max(np.abs(raw["acc"]), axis=1)<1.999*9.80665))
        dt = np.diff(time)
        cuts = np.cumsum(np.r_[True, (dt <= 0) | (dt > 5000000) | ~valid[1:] | ~valid[:-1] | (np.diff(labels)!=0)])
        times = (time[valid]-self.origin)*1.e-9
        require(np.all(np.diff(times)>0), "Non-monotonic fitted IMU times")
        return times, raw["gyro"][valid].astype(float), raw["acc"][valid].astype(float), cuts[valid]
