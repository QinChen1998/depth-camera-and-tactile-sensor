"""Synthetic joint calibration without reading any hardware, SDK or private files."""
import contextlib
import io
import sys
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest

import cv2 as cv
import numpy as np

LAB = Path(__file__).resolve().parents[1]/"tools"/"motion_lab"
sys.path.insert(0, str(LAB))
try:
    from geometry import mat, rotation_angle
    from calibrate_slam import fit_board, print_target
    from rig_fit import align, lever_fit, readout_fit, stationary
    from streams import Calibration, Event, Pinhole, rotation
finally:
    sys.path.pop(0)


def motion(t, close=False):
    a = np.column_stack((.23*np.sin(2.5*t), .28*np.cos(1.79*t+.1), .32*np.sin(1.27*t+.6)))
    R = np.stack([mat(v) for v in a])
    p = np.column_stack((.075+.05*np.sin(1.2*t), .06+.045*np.sin(1.57*t), -.6+.08*np.cos(1.74*t)))
    if close:
        p[:, 2] = -.425+.04*np.cos(1.74*t)
    return R, p


def signals(close=False):
    t = np.arange(0., 12., .002)
    R, p = motion(t, close)
    lever = np.array([.025, -.012, .035])
    mount = mat([.14, -.33, .22])
    bias = np.array([.004, -.015, .017])
    pos = p+R @ lever
    acc = np.gradient(np.gradient(pos, .002, axis=0), .002, axis=0)-np.array([0., 9.80665, 0.])
    a = np.einsum("nji,nj->ni", R @ mount, acc)+[.03, -.01, .05]
    vel = R.transpose(0, 2, 1) @ np.gradient(R, .002, axis=0)
    w = np.column_stack((vel[:, 2, 1], vel[:, 0, 2], vel[:, 1, 0])) @ mount+bias
    idx = np.arange(200, len(t)-200, 20)
    return t, R[idx], p[idx], t[idx], w, a, np.ones(len(t)), mount, bias, lever


class RigTests(unittest.TestCase):
    def test_printable_target_dimensions_and_no_overwrite(self):
        with tempfile.TemporaryDirectory() as folder:
            file = Path(folder)/"board.svg"
            print_target(file)
            xml = file.read_text(encoding="utf-8")
            self.assertIn('width="297mm" height="210mm"', xml)
            self.assertEqual(xml.count('width="20.0" height="20.0"'), 35)
            with self.assertRaises(FileExistsError):
                print_target(file)
            with self.assertRaises(ValueError):
                print_target(file, square_mm=35.)

    def test_rendered_board_recovers_signed_timing_and_mount(self):
        # Render the 3-D corners independently at their row times, pass the
        # detected JPEG images through the complete calibration pipeline.
        previous = cv.getNumThreads()
        self.addCleanup(cv.setNumThreads, previous)
        cv.setNumThreads(4)
        t, _, _, _, w, a, spans, mount, _, lever = signals(close=True)
        camera = Calibration(1152, 648)
        xyz = np.array([[.02*x, .02*y, 0.] for y in range(-1, 7) for x in range(-1, 10)])

        def rgb(event):
            centre = event.elapsed_ns*1.e-9+.067
            row_time = np.full(len(xyz), centre)
            for _ in range(3):
                R, p = motion(row_time, close=True)
                xy = camera.project(np.einsum("ni,nij->nj", xyz-p, R))
                row_time = centre+.012*((xy[:, 1]+.5)/camera.height-.5)
            points = np.rint(4.*(xy+.5)-.5).astype(np.int32).reshape(8, 11, 2)
            frame = np.full((4*camera.height, 4*camera.width), 240, np.uint8)
            for y in range(7):
                for x in range(y%2, 10, 2):
                    tile = points[[y, y+1, y+1, y], [x, x, x+1, x+1]]
                    cv.fillConvexPoly(frame, tile, 15)
            frame = cv.resize(frame, (camera.width, camera.height), interpolation=cv.INTER_AREA)
            frame = cv.GaussianBlur(frame, (5, 5), .9)
            encoded = cv.imencode(".jpg", cv.flip(frame, 1), [cv.IMWRITE_JPEG_QUALITY, 98])[1]
            return cv.flip(cv.imdecode(encoded, cv.IMREAD_COLOR), 1)

        def events(period_ns, count):
            return [Event(i+1, 1000000000+i*period_ns, i*period_ns, 0, 0, 0, 0, 0) for i in range(count)]
        rec = SimpleNamespace(width=camera.width, height=camera.height, rgb=rgb, mount=None,
                              events={"rgb": events(40000000, 297), "imu": events(20000000, 600)},
                              imu=lambda *args, **kwargs: (t, w, a, spans))
        with contextlib.redirect_stdout(io.StringIO()):
            info, rig = fit_board(rec, 12., 9, 6, 20.)
        self.assertTrue(info["accepted"], info)
        self.assertLess(abs(rig["offset_ms"]-67), 2.)
        self.assertLess(abs(rig["readout_ms"]-12.), 1.)
        self.assertLess(rotation_angle(rotation(rig["camera_from_imu_wxyz"]).T @ mount), .3)
        self.assertLess(np.linalg.norm(rig["imu_in_camera_m"]-lever), .015)

    def test_timing_rotation_and_lever(self):
        t, R, p, stamps, w, a, spans, mount, bias, lever = signals()
        shift = .067
        found = align(stamps-shift, R, t, w, spans)
        self.assertTrue(found["accepted"], found)
        fitted = rotation(found["chip_to_camera_wxyz"])
        self.assertLess(rotation_angle(fitted.T @ mount), .3)
        self.assertLess(abs(found["offset_ms"]-67), 2)
        np.testing.assert_allclose(found["gyro_bias_rad_s"], bias, atol=.001)
        out = lever_fit(stamps-shift+found["offset_ms"]*.001, R, p, t, a, spans, fitted)
        self.assertTrue(out["accepted"], out)
        np.testing.assert_allclose(out["imu_in_camera_m"], lever, atol=.002)
        np.testing.assert_allclose(out["accel_bias_m_s2"], [.03, -.01, .05], atol=.01)

    def test_stationary_and_single_axis_rejected(self):
        t, R, p, stamps, w, a, spans, mount, bias, _ = signals()
        one = np.stack([mat([0., 0., np.sin(x)]) for x in stamps])
        self.assertFalse(align(stamps, one, t, w, spans)["accepted"])
        self.assertFalse(lever_fit(stamps, one, p, t, a, spans, mount)["accepted"])
        self.assertFalse(stationary(t, w, a, spans)["accepted"])
        rng = np.random.default_rng(135)
        w = bias+rng.normal(0, .001, w.shape)
        a = [0., -9.80665, 0.]+rng.normal(0, .02, a.shape)
        report = stationary(t, w, a, spans)
        self.assertTrue(report["accepted"])
        self.assertGreater(len(report["allan_deviation"]), 5)
        np.testing.assert_allclose(report["gyro_mean_rad_s"], bias, atol=.0001)
        noise = report["chip_noise_candidates"]
        self.assertIsNone(noise["gyro_bias_random_walk"]["x"]["value"])
        self.assertIsNotNone(noise["accel_noise_density"]["z"]["value"])
        spans[len(t)//2:] = 2
        self.assertFalse(stationary(t, w, a, spans)["accepted"])

    def test_allan_recovers_per_axis_white_and_walk_densities(self):
        rng = np.random.default_rng(8817)
        dt = .01
        t = np.arange(0., 8192., dt)
        white = np.array([3., 4., 5., 50., 60., 70.])*1.e-5
        walk = np.array([2., 3., 4., 40., 50., 60.])*1.e-5
        signal = rng.normal(size=(len(t), 6))*(white/np.sqrt(dt))
        signal += rng.normal(size=signal.shape).cumsum(0)*(walk*np.sqrt(dt))
        signal[:, 4] -= 9.80665
        result = stationary(t, signal[:, :3], signal[:, 3:], np.ones(len(t)))
        self.assertTrue(result["accepted"])
        for name, values in (("noise_density", white), ("bias_random_walk", walk)):
            for i, value in enumerate(values):
                channel = "gyro" if i < 3 else "accel"
                fit = result["chip_noise_candidates"][channel+"_"+name]["xyz"[i%3]]
                self.assertIsNotNone(fit["value"], fit)
                self.assertGreaterEqual(fit["levels"], 5)
                self.assertAlmostEqual(fit["value"]/value, 1., delta=.2, msg=fit)

    def test_quiet_constant_is_not_a_noise_measurement(self):
        t = np.arange(0., 640., .01)
        w = np.zeros((len(t), 3))
        a = w+[0., -9.80665, 0.]
        result = stationary(t, w, a, np.ones(len(t)))
        for channel in result["chip_noise_candidates"].values():
            for name in "xyz":
                self.assertIsNone(channel[name]["value"])
        w[100, 0] = np.nan
        self.assertFalse(stationary(t, w, a, np.ones(len(t)))["accepted"])

    def test_readout_direction_and_magnitude(self):
        t, R, p, stamps, w, a, spans, mount, bias, _ = signals()
        camera = Pinhole(768, 432, [[450., 0., 383.5], [0., 451., 215.5], [0., 0., 1.]], np.zeros(4))
        target = np.array([[.02*x, .02*y, 0.] for x in range(9) for y in range(6)])
        for readout in (-.015, .012):
            pixels = []
            for rot, position, stamp in zip(R, p, stamps):
                xy = camera.project((target-position) @ rot)
                q, x = motion(stamp+readout*((xy[:, 1]+.5)/camera.height-.5))
                pixels.append(camera.project(np.einsum("ni,nij->nj", target-x, q)))
            fit = readout_fit(stamps, R, p, pixels, target, camera, t, w, spans, mount, bias)
            self.assertTrue(fit["accepted"], fit)
            self.assertLess(abs(fit["readout_ms"]*.001-readout), .001)


if __name__ == "__main__":
    unittest.main()
