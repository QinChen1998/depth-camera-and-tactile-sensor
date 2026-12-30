"""Exercise the Python reader against small, device-free schema 1 recordings."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

import numpy as np
from tools.motion_lab.streams import IMU, Recording


class MotionRecordingTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.identity = dict(session_epoch=3, capture_generation="test", sdk_mode=1,
                             simulated=True, host_start_ns=2**53+101)
        self.meta = dict(self.identity, format="cxwl-rgb-tof-imu", schema=1, status="complete",
                         tof_width=48, tof_height=32, rgb_width=16, rgb_height=9, rgb_encoding="rgb8",
                         imu_record="CxwlDepthImuSample_LE80", imu_axes="chip",
                         tof_planes="radial_m_f32le,snr_u8,valid_u8,xyz_m_3xf32le",
                         hardware_synchronized=False, error="", mount_calibrated=True,
                         chip_to_camera_wxyz=[1, 0, 0, 0], initial_pose={},
                         clocks=dict(rgb="host_decode_monotonic_ns", tof="board_monotonic_ns",
                                     imu="board_fifo_done_ns", imu_sample="board_estimate_ns_if_TIME_VALID",
                                     elapsed_ns="host_callback_relative_ns"),
                         events=6, elapsed_ns=100, imu_discontinuities=0, imu_invalid_times=0)
        self.rows = []
        for i in range(2):
            for kind, size in (("rgb", 16*9*3), ("tof", 48*32*18), ("imu", 80)):
                self.meta[kind+"_count"] = 2
                self.meta[kind+"_sequence_gaps"] = 0
                (self.root/(kind+".bin")).write_bytes(bytes(size*2))
                row = dict(stream=kind, seq=i+1, source_ns=1000+i*100, elapsed_ns=i*100,
                           offset=i*size, bytes=size)
                if kind == "imu":
                    row.update(imu_epoch=1, discontinuity=0, missing_before=0)
                self.rows.append(row)

    def write(self, *, legacy=False):
        if not legacy:
            self.rows[0].update(self.identity)
            if "tof_mount_degrees" in self.meta:
                self.rows[0]["tof_mount_degrees"] = self.meta["tof_mount_degrees"]
        index = b"".join(json.dumps(row).encode()+b"\n" for row in self.rows)
        if not legacy:
            self.meta["index_sha256"] = hashlib.sha256(index).hexdigest()
        (self.root/"frames.jsonl").write_bytes(index)
        (self.root/"session.json").write_text(json.dumps(self.meta), encoding="utf-8")

    def synchronized(self):
        self.meta.update(synchronization="SYN1", sync_rgb_hz=30)
        self.meta["clocks"]["rgb"] = "board_monotonic_ns"
        self.rows[0]["sync_rgb_hz"] = 30
        for i in (0, 3):
            ns = self.rows[i]["source_ns"]
            seq = self.rows[i]["seq"]
            group = dict(rgb_sequence=seq, tof_sequence=seq, imu_sequence=seq, imu_epoch=1,
                         tick24=10, rgb_ns=ns, imu_ns=ns, tof_ns=ns, span_ns=0, bound_ns=80,
                         gyro_rad_s=[1, 2, 3], specific_force_m_s2=[0, 0, 9.8])
            for row in self.rows[i:i+2]:
                row.update(sync_role="paired", sync=group.copy())

    def test_syn1_matches_only_grouped_color_and_keeps_intermediate(self):
        self.synchronized()
        # A later unpaired image can arrive closer to the depth callback.
        self.rows[1]["elapsed_ns"] = self.rows[2]["elapsed_ns"] = 40
        size = 16*9*3
        self.rows[3].update(seq=3, offset=2*size)
        for row in self.rows[3:5]:
            row["sync"]["rgb_sequence"] = 3
        self.rows.insert(3, dict(stream="rgb", seq=2, source_ns=1050, elapsed_ns=41,
                                 offset=size, bytes=size, sync_role="intermediate"))
        self.meta.update(events=7, rgb_count=3)
        (self.root/"rgb.bin").write_bytes(bytes(size*3))
        self.write()
        with Recording(self.root) as rec:
            self.assertEqual(rec.sync_hz, 30)
            self.assertEqual([pair.video.seq for pair in rec.pairs()], [1, 3])
            self.assertEqual(len(rec.events["rgb"]), 3)
        self.meta["sync_rgb_hz"] = self.rows[0]["sync_rgb_hz"] = 15
        self.write()
        with self.assertRaisesRegex(ValueError, "intermediate"):
            Recording(self.root)

    def test_syn1_rejects_mismatched_pair_or_clock(self):
        self.synchronized()
        self.rows[1]["sync"]["imu_sequence"] += 1
        self.write()
        with self.assertRaisesRegex(ValueError, "Mismatched SYN1"):
            Recording(self.root)
        self.rows[1]["sync"]["imu_sequence"] -= 1
        self.rows[0]["sync"]["bound_ns"] = 5000000
        self.write()
        with self.assertRaisesRegex(ValueError, "SYN1 timing"):
            Recording(self.root)
        self.meta["clocks"]["rgb"] = "host_decode_monotonic_ns"
        self.write()
        with self.assertRaisesRegex(ValueError, "clock domains"):
            Recording(self.root)

    def test_bound_recording_and_stable_session_hash(self):
        self.write()
        with Recording(self.root/"session.json") as rec:
            expected = hashlib.sha256((self.root/"session.json").read_bytes()).hexdigest()
            self.assertEqual(len(list(rec.pairs())), 2)
            self.assertEqual(rec.rgb(rec.events["rgb"][0]).shape, (9, 16, 3))
            self.meta["session_epoch"] += 1
            self.write()
            self.assertEqual(rec.session_sha256, expected)

    def test_multi_position_correction_bound_to_raw_recording(self):
        c = dict(schema=1, positions=5, accel_bias_m_s2=[-.2, .1, .32],
                 accel_scale=[1, .99, 1.01], gyro_bias_rad_s=[.03, -.04, 0])
        self.meta["imu_correction"] = c
        self.rows[0]["imu_correction"] = c.copy()
        raw = np.zeros(2, dtype=IMU)
        raw["seq"] = [1, 2]
        raw["flags"] = 1
        raw["time"] = [1000, 1100]
        raw["gyro"] = [.03, -.04, 0]
        raw["acc"] = [-.2, 10., .32]
        data = self.root/"imu.bin"
        data.write_bytes(raw.tobytes())
        self.write()
        with Recording(self.root) as rec:
            _, gyro, acc, _ = rec.imu()
            np.testing.assert_allclose(acc, [[0., 9.801, 0.]]*2, atol=1e-6)
            np.testing.assert_allclose(gyro, raw["gyro"])
            np.testing.assert_allclose(rec.imu(correct_accel=False)[2], raw["acc"])
        self.assertEqual(data.read_bytes(), raw.tobytes())
        c["positions"] = 6
        self.write()
        with self.assertRaisesRegex(ValueError, "another capture"):
            Recording(self.root)
        c["accel_scale"] = [0., 1., 1.]
        self.rows[0]["imu_correction"] = c.copy()
        self.write()
        with self.assertRaisesRegex(ValueError, "Invalid IMU correction"):
            Recording(self.root)

    def test_foreign_capture_or_changed_source_label(self):
        for key, value in (("session_epoch", 4), ("capture_generation", "other"), ("sdk_mode", 2),
                           ("host_start_ns", 2**53+102), ("simulated", False)):
            with self.subTest(key=key):
                self.meta[key] = value
                self.write()
                with self.assertRaisesRegex(ValueError, "another capture"):
                    Recording(self.root)
                self.meta[key] = self.identity[key]

    def test_index_edit_and_incomplete_binding(self):
        self.write()
        index = self.root/"frames.jsonl"
        index.write_bytes(index.read_bytes().replace(b"1100", b"1101"))
        with self.assertRaisesRegex(ValueError, "Corrupt recording index"):
            Recording(self.root)
        del self.meta["index_sha256"]
        self.write(legacy=True)
        with self.assertRaisesRegex(ValueError, "capture identity"):
            Recording(self.root)

    def test_inertial_only_reader_still_binds_the_index(self):
        self.write()
        (self.root/"tof.bin").rename(self.root/"unavailable")
        with self.assertRaises(FileNotFoundError):
            Recording(self.root)
        with Recording(self.root, use_depth=False) as reader:
            self.assertEqual(set(reader.files), {"rgb", "imu"})
            self.assertEqual(reader.rgb(reader.events["rgb"][0]).shape, (9, 16, 3))
            with self.assertRaisesRegex(ValueError, "No depth"):
                list(reader.pairs())
            with self.assertRaisesRegex(ValueError, "No depth"):
                reader.points(reader.events["tof"][0])
        index = self.root/"frames.jsonl"
        index.write_bytes(index.read_bytes().replace(b'"tof"', b'"tof" ', 1))
        with self.assertRaisesRegex(ValueError, "Corrupt recording index"):
            Recording(self.root, use_depth=False)

    def test_mount_is_separate_from_imu_and_the_reference(self):
        for angle in (-1, 90):
            self.meta["tof_mount_degrees"] = angle
            self.write()
            with Recording(self.root) as reader:
                self.assertEqual(reader.meta["tof_mount_degrees"], angle)
        self.meta["tof_mount_degrees"] = 0
        self.write()
        with self.assertRaisesRegex(ValueError, "0 degree"):
            Recording(self.root)
        with Recording(self.root, use_depth=False) as mono:
            self.assertIsNotNone(mono.mount)
        for value in (False, None, 180, "90"):
            self.meta["tof_mount_degrees"] = value
            self.write()
            with self.assertRaisesRegex(ValueError, "Invalid ToF mounting"):
                Recording(self.root, use_depth=False)

    def test_real_unknown_mount_allows_mono_only(self):
        self.identity["simulated"] = self.meta["simulated"] = False
        self.meta["tof_mount_degrees"] = -1
        self.write()
        with self.assertRaisesRegex(ValueError, "Unknown ToF"):
            Recording(self.root)
        with Recording(self.root, use_depth=False) as mono:
            self.assertIsNotNone(mono.mount)
        self.meta["tof_mount_degrees"] = 90
        (self.root/"session.json").write_text(json.dumps(self.meta), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "another capture"):
            Recording(self.root)
        self.write()
        with Recording(self.root) as reader:
            self.assertEqual(len(list(reader.pairs())), 2)

    def test_gap_receipt_and_legacy_format(self):
        self.write(legacy=True)
        self.assertEqual(len(list(Recording(self.root).pairs())), 2)
        self.rows[-1]["seq"] = 7
        self.write(legacy=True)
        with self.assertRaisesRegex(ValueError, "discontinuity"):
            Recording(self.root)
        self.meta.update(imu_sequence_gaps=5, status="gaps")
        self.write(legacy=True)
        self.assertEqual(Recording(self.root).meta["status"], "gaps")

    def test_invalid_clock_and_position_rejected_without_digest(self):
        for key, value in (("source_ns", 1000), ("offset", 1), ("imu_epoch", 2**32),
                           ("discontinuity", -1), ("elapsed_ns", 2**63-1)):
            with self.subTest(key=key):
                previous = self.rows[-1][key]
                self.rows[-1][key] = value
                self.write(legacy=True)
                with self.assertRaises(ValueError):
                    Recording(self.root)
                self.rows[-1][key] = previous

    def test_invalid_pose_seed(self):
        seed = dict(seq=1, board_ns=1, imu_epoch=1, orientation_wxyz=[1, 0, 0, 0],
                    gyro_bias_rad_s=[.01, 0, 0])
        self.meta["initial_pose"] = seed
        self.write()
        self.assertEqual(Recording(self.root).meta["initial_pose"], seed)
        for key, value in (("seq", False), ("board_ns", 0), ("imu_epoch", 2**32),
                           ("orientation_wxyz", [0, 0, 0, 0]), ("gyro_bias_rad_s", [.2, 0, 0]),
                           ("gyro_bias_rad_s", [0, "0", 0])):
            with self.subTest(key=key):
                self.meta["initial_pose"] = dict(seed, **{key: value})
                self.write()
                with self.assertRaises(ValueError):
                    Recording(self.root)

    def test_numeric_types_not_coerced(self):
        for key, value in (("schema", True), ("sdk_mode", True), ("imu_discontinuities", False),
                           ("rgb_width", 16.0), ("chip_to_camera_wxyz", ["1", 0, 0, 0])):
            with self.subTest(key=key):
                previous = self.meta[key]
                self.meta[key] = value
                self.write(legacy=True)
                with self.assertRaises(ValueError):
                    Recording(self.root)
                self.meta[key] = previous

    def test_incomplete_recording_and_summary_mismatch(self):
        for key, value in (("status", "incomplete"), ("hardware_synchronized", True),
                           ("imu_invalid_times", 3), ("imu_discontinuities", 1), ("clocks", {})):
            with self.subTest(key=key):
                previous = self.meta[key]
                self.meta[key] = value
                self.write()
                with self.assertRaises(ValueError):
                    Recording(self.root)
                self.meta[key] = previous


if __name__ == "__main__":
    unittest.main()
