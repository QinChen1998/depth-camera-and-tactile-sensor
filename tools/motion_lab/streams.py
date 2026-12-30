"""Read the native workbench recording without any SDK or device access."""
import bisect
import hashlib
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
REFERENCE = Path(__file__).resolve().parents[2] / "assets/camera/tof_to_rgb_sdk330.json"
IDENTITY = ("session_epoch", "capture_generation", "sdk_mode", "simulated", "host_start_ns")
CLOCKS = dict(rgb="host_decode_monotonic_ns", tof="board_monotonic_ns", imu="board_fifo_done_ns",
              imu_sample="board_estimate_ns_if_TIME_VALID", elapsed_ns="host_callback_relative_ns")
COUNTERS = ("events", "elapsed_ns", "imu_discontinuities", "imu_invalid_times",
            "rgb_count", "tof_count", "imu_count", "rgb_sequence_gaps", "tof_sequence_gaps", "imu_sequence_gaps")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def saturated_samples(raw):
    # Check the signed limits before the SI threshold. At 0.061 mg/LSB
    # the maximum representable accelerometer sample is under 1.999 g.
    def at_limit(values):
        return np.any((values == -32768) | (values == 32767), axis=1)

    return (at_limit(raw["raw_gyro"]) | at_limit(raw["raw_acc"])
            | (np.max(np.abs(raw["gyro"]), axis=1) >= math.radians(249.9))
            | (np.max(np.abs(raw["acc"]), axis=1) >= 1.999*9.80665))


def rotation(wxyz):
    q = np.asarray(wxyz, dtype=float)
    require(q.shape == (4,) and abs(np.linalg.norm(q)-1.) < .001, "Invalid orientation")
    s = np.linalg.norm(q[1:])
    return cv.Rodrigues(q[1:]*(2*math.atan2(s, q[0])/max(s, 1.e-12)))[0]


def norm_squared(values, size):
    # Reject booleans and numeric strings before NumPy can coerce them.
    require(isinstance(values, list) and len(values) == size
            and all(type(v) in (int, float) and abs(v) < 2 for v in values), "Invalid attitude vector")
    return sum(v*v for v in values)


def validate_attitude(m):
    require(abs(norm_squared(m.get("chip_to_camera_wxyz"), 4)-1.) < .001, "Invalid mounting orientation")
    if "imu_correction" in m:
        c = m["imu_correction"]
        require(m["mount_calibrated"] and "index_sha256" in m and isinstance(c, dict)
                and type(c.get("schema")) is int and c["schema"] == 1
                and type(c.get("positions")) is int and c["positions"] in (5, 6)
                and norm_squared(c.get("accel_bias_m_s2"), 3) < 1.2**2
                and norm_squared(c.get("gyro_bias_rad_s"), 3) < .085**2
                and norm_squared(c.get("accel_scale"), 3) > 0
                and all(.9 < x < 1.1 for x in c["accel_scale"]), "Invalid IMU correction")
    seed = m["initial_pose"]
    if seed:
        require(all(type(seed.get(k)) is int and 0 < seed[k] < 2**63 for k in ("seq", "board_ns"))
                and type(seed.get("imu_epoch")) is int and 0 <= seed["imu_epoch"] < 2**32
                and abs(norm_squared(seed.get("orientation_wxyz"), 4)-1.) < .001
                and norm_squared(seed.get("gyro_bias_rad_s"), 3) < .2**2,
                "Invalid initial pose")


def quaternion(matrix):
    r = cv.Rodrigues(matrix)[0].ravel()
    a = np.linalg.norm(r)
    return np.r_[math.cos(a*.5), r*(math.sin(a*.5)/max(a, 1.e-12))].tolist()


class Pinhole:
    """Optical camera model shared by independent monochrome and RGB-D inputs."""
    def __init__(self, width, height, matrix, distortion):
        self.width, self.height = width, height
        self.K = np.asarray(matrix, float)
        self.D = np.asarray(distortion, float)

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


class Calibration(Pinhole):
    """Rays and image coordinates are right-handed. SDK RGB is mirrored once."""
    def __init__(self, width, height):
        require(0 < width <= 2304 and 0 < height <= 1296 and width*9 == height*16, "Expected 16:9 RGB")
        data = json.loads(REFERENCE.read_text(encoding="utf-8"))
        rgb = data["rgb_optical_model"]
        require(data["tof_mount_degrees"] == 90 and data["tof_grid"] == [48, 32] and rgb["image_size"] == [2304, 1296]
                and rgb["model_pixels_to_sdk_pixels"] == [[-1, 0, 2303], [0, 1, 0], [0, 0, 1]],
                "Unexpected camera geometry")
        self.R = np.array(data["R"], dtype=float)
        self.t = np.array(data["t_m"], dtype=float)
        super().__init__(width, height, rgb["K"], rgb["D"])
        self.K[:2, :2] *= width/2304.
        self.K[:2, 2] = (self.K[:2, 2]+.5)*(width/2304.)-.5


def sync_group(row, event, hz):
    """Validate the recorded SDK group, without guessing from arrival or cadence."""
    if row.get("sync_role") == "intermediate":
        require(hz == 30 and row["stream"] == "rgb" and "sync" not in row, "Invalid SYN1 intermediate")
        return None
    group = row.get("sync")
    integer = ("rgb_sequence", "tof_sequence", "imu_sequence", "rgb_ns", "tof_ns", "imu_ns",
               "imu_epoch", "tick24", "span_ns", "bound_ns")
    require(row.get("sync_role") == "paired" and isinstance(group, dict)
            and all(type(group.get(k)) is int and 0 <= group[k] < 2**63 for k in integer)
            and all(group[k] for k in integer[:6]) and group["tick24"] < 2**24
            and group[row["stream"]+"_sequence"] == event.seq and group[row["stream"]+"_ns"] == event.source_ns,
            "Invalid SYN1 identity")
    stamps = [group[k] for k in ("rgb_ns", "tof_ns", "imu_ns")]
    require(max(stamps)-min(stamps) == group["span_ns"] <= group["bound_ns"] < 5000000
            and abs(stamps[0]-stamps[2]) < 1000000, "Invalid SYN1 timing")
    for name in ("gyro_rad_s", "specific_force_m_s2"):
        axes = group.get(name)
        require(isinstance(axes, list) and len(axes) == 3
                and all(type(v) in (int, float) and math.isfinite(v) for v in axes), "Invalid SYN1 sample")
    return group


class Recording:
    def __init__(self, source, *, use_depth=True):
        source = Path(source)
        if source.is_file():
            require(source.name == "session.json", "Choose the recording folder or session.json")
            source = source.parent
        self.path = source.resolve()
        manifest = self.path / "session.json"
        require(manifest.stat().st_size <= 65536, "Unexpected session header size")
        header = manifest.read_bytes()
        self.session_sha256 = hashlib.sha256(header).hexdigest()
        m = self.meta = json.loads(header.decode("utf-8-sig"))
        require(isinstance(m, dict) and all(type(m.get(k)) is int and 0 <= m[k] < 2**63
                for k in COUNTERS + ("schema", "sdk_mode", "rgb_width", "rgb_height", "tof_width", "tof_height")),
                "Invalid recording dimensions or counts")
        require(m["format"] == "cxwl-rgb-tof-imu" and m["schema"] == 1 and m["status"] in ("complete", "gaps")
                and m["sdk_mode"] in (1, 2) and (m["tof_width"], m["tof_height"]) == (48, 32)
                and m["imu_record"] == "CxwlDepthImuSample_LE80" and m["imu_axes"] == "chip"
                and m["rgb_encoding"] in ("jpeg95", "rgb8") and m["hardware_synchronized"] is False
                and m["tof_planes"] == "radial_m_f32le,snr_u8,valid_u8,xyz_m_3xf32le",
                "The lab requires a complete workbench recording with 48 x 32 ToF")
        self.sync_hz = m.get("sync_rgb_hz", 0)
        self.sync_colors = {}
        clocks = CLOCKS
        if "sync_rgb_hz" in m or "synchronization" in m:
            require(type(self.sync_hz) is int and self.sync_hz in (15, 30)
                    and m.get("synchronization") == "SYN1" and "index_sha256" in m, "Invalid SYN1 profile")
            clocks = dict(CLOCKS, rgb="board_monotonic_ns")
        require(isinstance(m.get("capture_generation"), str) and 0 < len(m["capture_generation"]) <= 128
                and type(m.get("session_epoch")) is int and 0 <= m["session_epoch"] < 2**63
                and type(m.get("host_start_ns")) is int and 0 < m["host_start_ns"] < 2**63
                and type(m.get("simulated")) is bool and type(m.get("mount_calibrated")) is bool
                and m.get("clocks") == clocks and m.get("error") == ""
                and isinstance(m.get("initial_pose"), dict), "Invalid recording identity or clock domains")
        validate_attitude(m)
        orientation = m.get("tof_mount_degrees", -1)
        require(type(orientation) is int and orientation in (-1, 0, 90), "Invalid ToF mounting angle")
        mount = rotation(m["chip_to_camera_wxyz"])
        self.mount = mount if m["mount_calibrated"] else None
        self.width, self.height = m["rgb_width"], m["rgb_height"]
        self.camera = Calibration(self.width, self.height)
        self.events = {k: [] for k in ("rgb", "tof", "imu")}
        # The RGB/IMU solver can work with an archived index and just these two
        # payloads. Still authenticate the whole index and check its byte ranges.
        # The default reader and every depth consumer require the physical file.
        self.payloads = tuple(self.events) if use_depth else ("rgb", "imu")
        sizes = {k: (self.path / (k+".bin")).stat().st_size for k in self.payloads}
        if not use_depth:
            sizes["tof"] = m["tof_count"]*48*32*18
        positions, counts, sequences, gaps = ({k: 0 for k in sizes} for _ in range(4))
        previous = flagged = 0
        bound = "index_sha256" in m
        require(bound or "tof_mount_degrees" not in m, "ToF mount needs a bound recording index")
        pending_group = None
        digest = hashlib.sha256()
        with (self.path / "frames.jsonl").open("rb") as stream:
            for index, line in enumerate(iter(lambda: stream.readline(4096), b"")):
                require(len(line) < 4095 and index < 2000000, "Bad index length")
                j = json.loads(line)
                if bound:
                    digest.update(line)
                if bound and not index:
                    require(all(type(j.get(k)) is type(m[k]) and j[k] == m[k] for k in IDENTITY)
                            and ("imu_correction" in j) == ("imu_correction" in m)
                            and j.get("imu_correction") == m.get("imu_correction")
                            and ("sync_rgb_hz" in j) == ("sync_rgb_hz" in m)
                            and type(j.get("sync_rgb_hz", 0)) is int and j.get("sync_rgb_hz", 0) == self.sync_hz
                            and ("tof_mount_degrees" in j) == ("tof_mount_degrees" in m)
                            and type(j.get("tof_mount_degrees", -1)) is int
                            and j.get("tof_mount_degrees", -1) == orientation,
                            "Index belongs to another capture")
                else:
                    require(not any(k in j for k in IDENTITY+("tof_mount_degrees", "sync_rgb_hz", "imu_correction")), "Unexpected or incomplete capture identity")
                kind = j["stream"]
                require(kind in self.events, "Unexpected stream")
                event = Event(j["seq"], j["source_ns"], j["elapsed_ns"], j["offset"], j["bytes"],
                              j.get("imu_epoch", 0), j.get("discontinuity", 0), j.get("missing_before", 0))
                require(all(type(x) is int and 0 <= x < 2**63 for x in event)
                        and (index > 0 or event.elapsed_ns == 0) and event.elapsed_ns >= previous
                        and event.elapsed_ns + m["host_start_ns"] < 2**63
                        and event.source_ns > 0 and sequences[kind] < event.seq < 2**63-24
                        and event.offset == positions[kind] and 0 < event.size <= 16*1024*1024
                        and event.offset+event.size <= sizes[kind], "Invalid event or truncated payload")
                if self.sync_hz and kind != "imu":
                    group = sync_group(j, event, self.sync_hz)
                    if kind == "rgb":
                        pending_group = group
                    else:
                        require(group == pending_group, "Mismatched SYN1 group")
                        self.sync_colors[event.seq] = self.events["rgb"][-1]
                        pending_group = None
                else:
                    require("sync" not in j and "sync_role" not in j, "Unexpected SYN1 group")
                if self.events[kind]:
                    last = self.events[kind][-1].source_ns
                    require(event.source_ns > last or (kind != "imu" and event.source_ns == last),
                            "Invalid stream clock")
                    gaps[kind] += event.seq-sequences[kind]-1
                if kind == "imu":
                    require(event.size%80 == 0 and event.size <= 24*80 and event.epoch < 2**32
                            and event.flags < 2**32 and all(k in j for k in ("imu_epoch","discontinuity","missing_before")),
                            "Invalid IMU batch")
                    flagged += bool(event.flags or event.missing)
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
        require(not bound or digest.hexdigest() == m["index_sha256"], "Corrupt recording index")
        require(all(gaps[k] == m.get(k+"_sequence_gaps") for k in gaps)
                and flagged == m.get("imu_discontinuities")
                and 0 <= m.get("imu_invalid_times", -1) <= counts["imu"]
                and (m["status"] == "gaps") == bool(flagged or any(gaps.values())),
                "Incorrect discontinuity summary")
        require(not use_depth or orientation != 0,
                "This device has a 0 degree ToF mount. The SDK reference projection requires 90 degrees.")
        require(not use_depth or orientation == 90 or m["simulated"],
                "Unknown ToF mount. Use RGB + IMU or confirm the physical configuration before a new recording.")
        self.origin = self.events["tof" if use_depth else "imu"][0].source_ns
        self.files = {}
        self._rgb_arrival = [e.elapsed_ns for e in self.events["rgb"]]

    def __enter__(self):
        try:
            for stream in self.payloads:
                self.files[stream] = (self.path / (stream+".bin")).open("rb")
        except OSError:
            self.__exit__()
            raise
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
        """SYN1 binds frame IDs. Independent streams use a bounded nearest arrival."""
        require("tof" in self.payloads, "No depth payload in RGB/IMU mode")
        for depth in self.events["tof"]:
            if seconds and depth.elapsed_ns > seconds*1.e9:
                break
            if self.sync_hz:
                video = self.sync_colors[depth.seq]
                yield Pair(video, depth, (depth.source_ns-self.origin)*1.e-9,
                           (video.elapsed_ns-depth.elapsed_ns)/1.e6)
                continue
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
        require("tof" in self.payloads, "No depth payload in RGB/IMU mode")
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

    def imu(self, seconds=None, *, origin_ns=None, padding_s=.5, include_ticks=False, correct_accel=True):
        blocks, spans = [], []
        previous, epoch, segment = 0, -1, 0
        for e in self.events["imu"]:
            if seconds and e.elapsed_ns > (seconds+padding_s)*1.e9:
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
                 ~saturated_samples(raw))
        dt = np.diff(time)
        cuts = np.cumsum(np.r_[True, (dt <= 0) | (dt > 5000000) | ~valid[1:] | ~valid[:-1] | (np.diff(labels)!=0)])
        times = (time[valid]-(self.origin if origin_ns is None else origin_ns))*1.e-9
        require(np.all(np.diff(times)>0), "Non-monotonic fitted IMU times")
        acc = raw["acc"][valid].astype(float)
        c = self.meta.get("imu_correction")
        if c and correct_accel:
            acc = (acc - c["accel_bias_m_s2"]) * c["accel_scale"]
        # The seed is the total gyro bias, expressed on camera axes.
        result = times, raw["gyro"][valid].astype(float), acc, cuts[valid]
        return result+(raw["tick"][valid],) if include_ticks else result
