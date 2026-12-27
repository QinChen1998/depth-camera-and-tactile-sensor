"""Synthetic stationary IMU checks. No camera, service or private files."""
import json
import math
from pathlib import Path
import sys
import tempfile
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"/"motion_lab"))
try:
    from check_stationary import analyze, check_samples, check_poses, IMU
    from inertial import stationary_bias
    from rig_fit import stationary
finally:
    sys.path.pop(0)


CAPS = dict(axes=6, tick_bits=24, gyro_range_dps=250, accel_range_g=2,
            accel_si_per_lsb=9.80665*.000061, gyro_si_per_lsb=math.radians(.00875))


def still():
    raw = np.zeros(6900, dtype=IMU)
    i = np.arange(len(raw), dtype=np.int64)
    raw["seq"] = i+1
    raw["time"] = 4_000_000_000+i*580000
    raw["earliest"] = raw["time"]-500
    raw["latest"] = raw["time"]+500
    raw["tick"] = (2**24-100+i*23) % 2**24
    raw["flags"] = 3
    raw["raw_acc"][:, 2] = 16393
    raw["raw_gyro"][:, 0] = i % 3 - 1
    raw["acc"] = raw["raw_acc"]*CAPS["accel_si_per_lsb"]
    raw["gyro"] = raw["raw_gyro"]*CAPS["gyro_si_per_lsb"]
    return raw


def poses():
    return [dict(pose_valid=True, stationary=True, saturated=False, epoch=2, imu_epoch=1,
                 resets=1, board_ns=4_000_000_000+i*10**9, mount_calibrated=False,
                 orientation=[(-1)**i, 0, 0, 0], pitch_deg=0, relative_yaw_deg=0) for i in range(4)]


class StationaryTest(unittest.TestCase):
    def test_counter_wrap(self):
        result = check_samples(still(), CAPS)
        self.assertTrue(result["contiguous"])
        self.assertTrue(result["stationary"]["accepted"])
        self.assertEqual(result["tick_wraps"], 1)
        self.assertAlmostEqual(result["effective_hz"], 1.e6/580)
        self.assertAlmostEqual(result["interval_width_ms"]["median"], .001)

    def test_allan_time_axis_uses_elapsed_clock_with_quantized_intervals(self):
        raw = still()
        i = np.arange(len(raw), dtype=np.int64)
        tick = (40000*i+860)//1720
        raw["tick"] = tick
        raw["time"] = 4_000_000_000+tick*25000
        raw["earliest"] = raw["time"]-500
        raw["latest"] = raw["time"]+500
        stats = check_samples(raw, CAPS)["stationary"]
        self.assertTrue(stats["accepted"])
        self.assertAlmostEqual(stats["effective_hz"], 1720., delta=.01)
        self.assertAlmostEqual(stats["median_hz"], 1.e6/575)
        self.assertAlmostEqual(stats["allan_deviation"][4]["seconds"], 16./stats["effective_hz"])

    def test_noisy_bias_and_motion(self):
        n = 1720
        t, spans = np.arange(n)/1720., np.ones(n)
        bias = np.array([.028, -.045, -.004])
        w = bias+np.outer(1-2*(np.arange(n) % 2), [0., .008, 0.])
        a = np.tile([-9.97, .11, .24], (n, 1))
        np.testing.assert_allclose(stationary_bias(t, w, a, spans), bias, atol=2.e-5)
        warm = w+[.003, -.002, .005]
        np.testing.assert_allclose(stationary_bias(t, warm, a, spans), warm.mean(0), atol=2.e-5)
        self.assertIsNone(stationary_bias(t, w-bias+[.056, 0, 0], a, spans))
        self.assertIsNone(stationary_bias(t, w-bias+[.05, .05, .05], a, spans))
        self.assertIsNone(stationary_bias(t, w+[.045, 0, 0], a, spans))
        self.assertIsNone(stationary_bias(t, bias+4*(w-bias), a, spans))
        spans[::20] = 2
        self.assertIsNone(stationary_bias(t, w, a, np.cumsum(spans == 2)))

    def test_clock_fit_jitter_needs_tick_evidence_and_bounded_windows(self):
        raw = still()
        i = np.arange(len(raw), dtype=np.int64)
        tick = (i*73)//3
        raw["tick"] = (2**24-100+tick) % 2**24
        raw["time"] = 4_000_000_000+tick*24000
        # A 25-tick sample plus a 7 us fit adjustment exceeds 5% of the
        # 24-tick median but stays consistent with its hardware tick.
        raw["time"][300] += 7000
        raw["earliest"] = raw["time"]-500
        raw["latest"] = raw["time"]+500
        result = check_samples(raw, CAPS)["stationary"]
        self.assertTrue(result["accepted"])
        self.assertEqual(result["timing_check"], "verified_chip_ticks")
        self.assertEqual(result["steps_outside_5pct"], 1)
        t = raw["time"].astype(float)*1.e-9
        args = raw["gyro"], raw["acc"], np.ones(len(raw))
        self.assertFalse(stationary(t, *args)["accepted"])
        bad = raw["tick"].copy()
        bad[300] -= 2
        self.assertFalse(stationary(t, *args, ticks=bad)["accepted"])
        for err in [0., .02]:
            t = raw["time"].astype(float)*1.e-9
            if err:
                t[500:] += np.minimum(i[500:]-500, 30)*err*np.mean(np.diff(t))
            else:
                t[500:] += .00058
            self.assertFalse(stationary(t, *args, ticks=raw["tick"])["accepted"])

    def test_broken_timing_or_gap(self):
        for key, value in [("seq", 100), ("flags", 8), ("time", 1), ("earliest", 10**10), ("tick", 15)]:
            raw = still()
            raw[key][10] = value
            result = check_samples(raw, CAPS)
            self.assertFalse(result["contiguous"], key)
            self.assertFalse(result["stationary"]["accepted"])

    def test_rejected_counter_is_not_a_wrap_or_a_repaired_timestamp(self):
        raw = still()
        raw["flags"][1000] = 4
        raw["time"][1000] = 0
        raw["tick"][1000] -= 256
        report = check_samples(raw, CAPS)
        self.assertFalse(report["contiguous"])
        self.assertFalse(report["stationary"]["accepted"])
        self.assertEqual(report["usable_spans"], 2)
        self.assertEqual(report["tick_wraps"], 1)  # only the true wrap near the start
        self.assertEqual(report["time_flags"]["tick_rejected"], 1)
        self.assertEqual(report["missing"], 0)
        self.assertEqual(report["longest_usable_span"]["samples"], len(raw)-1001)
        self.assertTrue(report["longest_usable_span"]["stationary"]["accepted"])
        self.assertAlmostEqual(report["sample_step_us"]["max"], 580.)
        raw["flags"] = 8
        report = check_samples(raw, CAPS)
        self.assertEqual(report["usable_spans"], 0)
        self.assertIsNone(report["longest_usable_span"])
        self.assertIsNone(report["sample_step_us"])

    def test_clip_and_corruption(self):
        raw = still()
        raw["raw_acc"][100, 2] = 32767
        raw["acc"][100, 2] = 32767*CAPS["accel_si_per_lsb"]
        result = check_samples(raw, CAPS)
        self.assertEqual(result["saturated"], 1)
        self.assertFalse(result["stationary"]["accepted"])
        raw["gyro"][100] = .1
        with self.assertRaisesRegex(ValueError, "conversion mismatch"):
            check_samples(raw, CAPS)
        with self.assertRaisesRegex(ValueError, "Unexpected SI"):
            check_samples(still(), dict(CAPS, gyro_si_per_lsb=.00875))

    def test_pose_sign_and_epochs(self):
        rows = poses()
        self.assertEqual(check_poses(rows)["final_change_deg"], 0.)
        rows[-1]["pitch_deg"] = 90
        self.assertNotIn("heading_change_deg", check_poses(rows))
        rows[-1]["imu_epoch"] += 1
        self.assertFalse(check_poses(rows)["continuous"])

    def test_report_uses_correct_length_and_live_result(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/"report.json"
            raw = still()
            raw.tofile(path.parent/"still-imu.bin")
            data = dict(task="stability", sdk="3.3.0", live_requested=True, finished=True, passed=True,
                        checks=dict(live_sample=True, verified_streams=True), capabilities=CAPS,
                        observations=poses(), still_samples=len(raw))
            path.write_text(json.dumps(data))
            self.assertTrue(analyze(path)["accepted"])
            path.write_text(json.dumps(dict(data, passed=False)))
            self.assertFalse(analyze(path)["accepted"])
            path.write_text(json.dumps(dict(data, still_samples=len(raw)+1)))
            with self.assertRaisesRegex(ValueError, "length"):
                analyze(path)


if __name__ == "__main__":
    unittest.main()
