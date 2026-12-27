"""Numerical and failure-mode tests using only generated in-memory sensor signals."""
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import numpy as np

LAB = Path(__file__).resolve().parents[1]/"tools"/"motion_lab"
sys.path.insert(0, str(LAB))
try:
    from euroc import extrinsic, optical, ground_truth
    from check_stereo import StereoGrid, StereoInput
    from slam import _refine_clock
    from slam_bias import bootstrap, refine
    from slam_clock import estimate as estimate_offset
    from slam_local import connections, scale_graph
    from geometry import estimate_edge, mat, nearest_depth, MotionEdge, Observations, vec
    from slam_depth import DepthOdometry, associate, depth_scale, foreground_filter, transient_masks, hybrid, scale_agreement
    from slam_graph import Link, optimize, revisits, solve_graph
    from slam_imu import clock, integrate, profile, row_correct
    from slam_metrics import score, turn_metrics
    from slam_resection import continue_tracks
    from slam_vio import Pose, Window, Observed, reconstruct, scale_fit, trajectory
    from streams import Event, Pinhole, quaternion
finally:
    sys.path.pop(0)


def event(i, ns, elapsed):
    return Event(i+1, ns, elapsed, 0, 0, 0, 0, 0)


def pose(x, segment=1, component=1, turn=0.):
    return Pose(mat([0., turn, 0.]), np.array([x, 0., 0.]), segment, "vio", 50, .1,
                (np.zeros((40, 2)), np.ones((40, 3))), component)


class TimingTests(unittest.TestCase):
    def test_alignment_reports_missing_mount_even_with_valid_samples(self):
        imu = SimpleNamespace(span=np.zeros(120, int), info=dict(valid_samples=7000, reason="missing_mount"))
        self.assertEqual(_refine_clock(SimpleNamespace(imu=imu)), dict(reason="missing_mount", applied_ms=0))
        self.assertEqual(_refine_clock(SimpleNamespace(imu=None)), dict(reason="no_valid_imu", applied_ms=0))

    def test_syn1_uses_board_clock_and_only_marked_colors(self):
        origin = 2**57+107
        rgb = [event(i, origin+33000000*i, 33000000*i+120000000) for i in range(3)]
        tof = [event(i, origin+66000000*i+500000, 66000000*i+2000000) for i in range(2)]
        rec = SimpleNamespace(sync_hz=30, events={"tof": tof, "imu": [event(0, origin-1000000, 0)]},
                              sync_colors={1: rgb[0], 2: rgb[2]})
        times, _, info = clock(rec, rgb, {})
        self.assertEqual(info["model"], "SYN1_board_monotonic")
        np.testing.assert_allclose(times, [.001, .034, .067])
        pairs, stats = associate(rec, rgb)
        self.assertEqual(pairs, [tof[0], None, tof[1]])
        self.assertAlmostEqual(stats["pair_p95_ms"], .5)

    def test_separate_monotonic_clocks_and_outlier(self):
        origin = 2**57+107
        rgb = [event(i, origin+30000000*i, 30000000*i+5000000) for i in range(9)]
        imu = [event(i, origin//2+20000000*i, 20000000*i+1000000+int(i == 6)*7000000) for i in range(14)]
        query, ref, info = clock(SimpleNamespace(events={"imu": imu}), rgb, {"offset_ms": -6})
        np.testing.assert_allclose(query, np.arange(9)*.03-.002, atol=1.e-11)
        self.assertEqual(ref, origin//2)
        self.assertFalse(info["hardware_synchronized"])
        self.assertGreater(info["board_lag_p95_ms"], .01)

    def test_unstable_clock_or_no_events_excludes_only_that_sensor(self):
        rgb = [event(i, 100+40000000*i, 40000000*i) for i in range(12)]
        for reason, board in (
                ("unstable_clock", [event(i, 500+40000000*i, 50000000*i) for i in range(12)]),
                ("no_clock_overlap", [event(0, 1200, 1500000000)])):
            rec = SimpleNamespace(events={"imu": board, "tof": board})
            query, origin, info = clock(rec, rgb, {})
            self.assertEqual(info["reason"], reason)
            inertial = integrate(rec, query, origin, {}, clock_rejection=info["reason"])
            self.assertFalse(inertial.span.any())
            pairs, info = associate(rec, rgb)
            self.assertEqual(info["reason"], reason)
            self.assertFalse(any(pairs))

    def test_one_to_one_depth_and_distance_limit(self):
        t = [0, 25, 50, 200]
        w = [0, 20, 26, 50, 100, 160]
        rgb = [event(i, x*1000000+20, x*1000000) for i, x in enumerate(t)]
        depth = [event(i, x*1000000+30, x*1000000) for i, x in enumerate(w)]
        pairs, info = associate(SimpleNamespace(events={"tof": depth}), rgb)
        self.assertEqual(pairs, [depth[0], depth[2], depth[3], None])
        self.assertEqual(info["pairs"], 3)

    def test_profile_is_strict_and_bound(self):
        base = dict(format="cxwl-slam-rig-v1", camera_from_imu_wxyz=[1, 0, 0, 0],
                    imu_in_camera_m=[.02, .01, 0], offset_ms=-8, readout_ms=12)
        with tempfile.TemporaryDirectory() as d:
            file = Path(d)/"calibration.json"
            file.write_text(json.dumps(base))
            self.assertEqual(profile(file), base)
            for k, v in [("offset_ms", True), ("offset_ms", float("nan")), ("readout_ms", "9"),
                         ("imu_in_camera_m", [1, 0, 0]), ("camera_from_imu_wxyz", [0, 0, 0, 0]),
                         ("gyro_bias_rad_s", [0, .3, 0]), ("typo", 0)]:
                with self.subTest(key=k, value=v):
                    file.write_text(json.dumps(dict(base, **{k: v})))
                    with self.assertRaises(ValueError):
                        profile(file)

    def test_rotate_chip_and_lever_arm_then_break(self):
        t = np.arange(101)*.01
        R = mat([0., 0., .7])
        cfg = dict(camera_from_imu_wxyz=quaternion(R), imu_in_camera_m=[0., .02, 0.],
                   gyro_bias_rad_s=[0., 0., 0.], readout_ms=-10.)
        spans = 1+(t >= .5).astype(int)
        w = np.tile([1., 0., 0.], (len(t), 1)) @ R
        rec = SimpleNamespace(meta={"initial_pose": {}}, imu=lambda *a, **k: (t, w, np.zeros_like(w), spans))
        out = integrate(rec, np.array([0., .02, .25, .5, .51, 1.]), 0, cfg)
        self.assertEqual(out.span.tolist(), [0, 1, 1, 0, 2, 0])
        np.testing.assert_allclose(out.R[2], mat([.25, 0., 0.]), atol=1.e-10)
        np.testing.assert_allclose(out.integral[2], -out.R[2] @ cfg["imu_in_camera_m"], atol=1.e-10)
        np.testing.assert_allclose(out.R[4], mat([.01, 0., 0.]), atol=1.e-10)

    def test_rolling_readout_sign_and_zero(self):
        rate = np.array([0., .8, 0.])
        rays = np.tile([0., 0., 1.], (3, 1))
        uv = np.array([[0., 0.], [0., 49.5], [0., 99.]])
        shifted = row_correct(rays, uv, 100, rate, 20.)
        self.assertLess(shifted[0, 0], 0.)
        np.testing.assert_allclose(shifted[1], rays[1])
        np.testing.assert_allclose(row_correct(shifted, uv, 100, rate, -20.), rays, atol=1.e-10)
        np.testing.assert_allclose(row_correct(rays, uv, 100, rate, 0.), rays)

    def test_dynamic_bias_is_in_camera_axes_and_does_not_supersede_a_prior(self):
        t = np.arange(101)*.01
        mount = mat([.1, .34, -.48])
        bias = np.array([.03, -.06, .04])
        w = np.tile(mount.T @ bias, (len(t), 1))
        rec = SimpleNamespace(meta={"initial_pose": {}}, mount=mount,
                              imu=lambda *a, **k: (t, w, np.zeros_like(w), np.ones(len(t))))
        sample = np.array([.1, .3, .6])
        out = integrate(rec, sample, 0, {}, initial_camera_bias=bias)
        self.assertEqual(out.info["bias_source"], "visual_motion_candidate")
        np.testing.assert_allclose(out.rate, 0., atol=1.e-10)
        rec.meta["initial_pose"] = {"gyro_bias_rad_s": bias}
        out = integrate(rec, sample, 0, {}, initial_camera_bias=np.ones(3))
        self.assertEqual(out.info["bias_source"], "recorded")
        np.testing.assert_allclose(out.rate, 0., atol=1.e-10)


class ResidualClockTests(unittest.TestCase):
    @staticmethod
    def fixture(shift_ms):
        rng = np.random.default_rng(9537)
        t = np.arange(320)/25.
        points = rng.uniform([-.55, -.46, 1.3], [.55, .46, 2.8], (128, 3))

        def attitude(x):
            return mat([.085*np.sin(3.5*x), .07*np.cos(4.2*x), .10*np.sin(5.1*x)])

        tracks = []
        for stamp in t:
            pose = [.08*np.sin(1.5*stamp), .05*np.cos(2.5*stamp), .04*np.cos(stamp)]
            rays = (points-pose) @ attitude(stamp)
            rays /= rays[:, 2:]
            rays[:, :2] += rng.normal(scale=.00012, size=(len(rays), 2))
            tracks.append(Observed(np.arange(len(points)), None, rays))
        stamps = t+np.asarray(shift_ms)*.001
        rotations = np.stack([attitude(x) for x in stamps])
        rates = np.stack([vec(attitude(x-.0005).T @ attitude(x+.0005))*1000. for x in stamps])
        imu = SimpleNamespace(R=rotations, rate=rates, span=np.ones(len(t), int))
        return tracks, t, imu, t == 0.

    def test_fit_signs_on_disjoint_times_and_leave_aligned_clock_alone(self):
        for shift in (-53., 0., 24.):
            r = estimate_offset(*self.fixture(shift))
            with self.subTest(shift=shift):
                self.assertEqual(r["reason"], "accepted" if shift else "no_clear_improvement")
                self.assertLessEqual(abs(r["proposal_ms"]+shift), 1)
                self.assertLessEqual(abs(r["validation_ms"]+shift), 1)

    def test_do_not_fit_a_jump_a_gap_or_constant_rate(self):
        tracks, t, imu, cuts = self.fixture(np.repeat([-40., 45.], 160))
        self.assertNotEqual(estimate_offset(tracks, t, imu, cuts)["reason"], "accepted")
        self.assertEqual(estimate_offset(tracks, t, imu, np.ones_like(cuts))["reason"], "too_few_visual_pairs")
        imu.span = 1+np.arange(len(t))//6
        self.assertEqual(estimate_offset(tracks, t, imu, cuts)["reason"], "too_few_visual_pairs")
        imu.span[:] = 1
        imu.rate[:] = [.12, 0., 0.]
        self.assertEqual(estimate_offset(tracks, t, imu, cuts)["reason"], "insufficient_rotation_change")
        imu.span[:] = 0
        self.assertEqual(_refine_clock(SimpleNamespace(imu=imu))["applied_ms"], 0)

    def test_refuse_new_timing_if_out_of_bounds_or_it_loses_coverage(self):
        source = SimpleNamespace(imu=SimpleNamespace(span=np.ones(100)), query=np.arange(100)*.033,
                                 info={"alignment": {"offset_ms": 492.}})
        original = source.query.copy()
        source.query_at = lambda offset_ms: original+offset_ms*.001
        with patch("slam.check_clock", return_value=dict(reason="accepted", proposal_ms=25)):
            self.assertEqual(_refine_clock(source)["reason"], "effective_offset_out_of_range")
            source.info["alignment"]["offset_ms"] = 0.
            source.reintegrate = lambda frames: SimpleNamespace(span=np.arange(100) > 12)
            self.assertEqual(_refine_clock(source)["reason"], "lost_imu_coverage")
            np.testing.assert_array_equal(source.query, original)
            source.reintegrate = lambda frames: SimpleNamespace(span=np.ones(100), info={})
            self.assertEqual(_refine_clock(source)["applied_ms"], 25)
            np.testing.assert_allclose(source.query, original+.025)
            self.assertEqual(source.info["alignment"], {"offset_ms": 25., "original_offset_ms": 0.})


class GeometryTests(unittest.TestCase):
    @staticmethod
    def _scene():
        camera = Pinhole(640, 480, [[460., 0., 320.], [0., 450., 240.], [0., 0., 1.]], np.zeros(4))
        points = np.random.default_rng(319).uniform([-.4, -.3, 1.2], [.4, .3, 1.8], (80, 3))
        image = np.zeros((480, 640), np.uint8)
        return camera, Observations(image, camera.project(points), points, 1, 0.)

    @staticmethod
    def _flow(previous, tracked):
        ok = np.ones((len(tracked), 1), np.uint8)
        return [(xy.astype(np.float32)[:, None, :], ok, np.zeros_like(ok, dtype=np.float32))
                for xy in (tracked, previous.pixels)]

    def test_small_flow_resolves_real_translation_and_preserves_large_motion(self):
        camera, ref = self._scene()
        for mm in (.25, 3., 20.):
            shift = np.array([mm*.001, 0., 0.])
            tracked = camera.project(ref.metric-shift)
            with self.subTest(mm=mm), patch("geometry.cv.calcOpticalFlowPyrLK", side_effect=self._flow(ref, tracked)):
                step = estimate_edge(ref, ref.image, camera, robust=True)
                self.assertIsNotNone(step)
                np.testing.assert_allclose(step.translation, shift, atol=.000001)
                self.assertEqual(step.flow_p80 < 2., mm < 20.)

    def test_small_flow_rejects_a_high_leverage_mismatch(self):
        camera, ref = self._scene()
        tracked = ref.pixels.copy()
        tracked[0] += [1.85, -.75]
        def match(robust):
            with patch("geometry.cv.calcOpticalFlowPyrLK", side_effect=self._flow(ref, tracked)):
                return estimate_edge(ref, ref.image, camera, robust=robust)
        before, after = match(False), match(True)
        self.assertGreater(np.linalg.norm(before.translation), .0001)
        self.assertLess(np.linalg.norm(after.translation), .00005)
        self.assertEqual(after.count, len(tracked)-1)
        self.assertLess(after.rms, before.rms*.05)
        self.assertIsNotNone(after.ray_fit)

    def test_small_flow_never_rescues_a_failed_geometry_gate(self):
        camera, ref = self._scene()
        with patch("geometry.cv.calcOpticalFlowPyrLK", side_effect=self._flow(ref, ref.pixels)), \
                patch("geometry.cv.solvePnPRefineLM", return_value=(np.zeros(3), np.array([.8, 0., 0.]))), \
                patch("geometry._local_fit") as fit:
            self.assertIsNone(estimate_edge(ref, ref.image, camera, robust=True))
            fit.assert_not_called()

    def test_visual_reference_requires_a_live_depth_anchor_and_current_match(self):
        camera, ref = self._scene()
        step = MotionEdge(np.eye(3), np.array([.001, 0., 0.]), 70, .1, flow_p80=.4)
        direct = step._replace(translation=np.array([.0018, 0., 0.]))
        for cut, stamp, missing in [(True, .09, False), (False, .35, False), (False, .09, True)]:
            od = DepthOdometry(camera, None)
            with self.subTest(cut=cut, stamp=stamp, missing=missing), \
                    patch("slam_depth.features", side_effect=[ref, ref._replace(time=.03)]), \
                    patch("slam_depth.estimate_edge", side_effect=[step, step, direct, None]) as match:
                for i, t in enumerate([0., .03, .06, stamp]):
                    od.observe(i, ref.image, t, i+1, cut and i == 3, None,
                               (ref.metric, ref.pixels) if i < 2 else None)
                self.assertEqual(match.call_count, 4 if missing else 3)
                np.testing.assert_allclose(od.rgbd[2].p, direct.translation)
                np.testing.assert_allclose(od.aided[2].p, od.rgbd[2].p)
                self.assertIsNone(od.rgbd[3])
                self.assertIsNone(od.aided[3])
                self.assertIsNone(od.reference)

    def test_visual_reference_never_overwrites_gyro_history(self):
        camera, ref = self._scene()
        imu = SimpleNamespace(span=np.array([1, 1, 0]), R=np.tile(np.eye(3), (3, 1, 1)))
        od = DepthOdometry(camera, imu)
        step = MotionEdge(np.eye(3), np.array([.001, 0., 0.]), 70, .1, flow_p80=.4)
        direct = step._replace(translation=np.array([.0018, 0., 0.]))
        with patch("slam_depth.features", side_effect=[ref, ref._replace(time=.03)]), \
                patch("slam_depth.estimate_edge", side_effect=[step, step, direct]):
            for i in range(3):
                od.observe(i, ref.image, i*.03, i+1, False, None, (ref.metric, ref.pixels) if i < 2 else None)
        np.testing.assert_allclose(od.rgbd[2].p, direct.translation)
        np.testing.assert_allclose(od.aided[2].p, 2*step.translation)

    def test_gyro_seeds_real_pnp_only_in_continuous_spans(self):
        camera = Pinhole(640, 480, [[430., 0., 320.], [0., 435., 240.], [0., 0., 1.]], np.zeros(4))
        points = np.random.default_rng(135).uniform([-.6, -.4, 1.1], [.6, .4, 2.1], (100, 3))
        gyro = mat([.1, .12, .06])
        imu = SimpleNamespace(R=np.stack([np.eye(3), gyro]), span=np.ones(2, int))
        odometry = DepthOdometry(camera, imu)
        gray = np.zeros((480, 640), np.uint8)
        anchor = Observations(gray, camera.project(points), points, 1, 0.)
        # A gyro prediction by itself cannot create a position on a blank image.
        self.assertIsNone(odometry._gyro_edge(1, gray, (0, anchor), None)[0])
        edge = MotionEdge(gyro, np.zeros(3), 85, .3)
        with patch("slam_depth.estimate_edge", return_value=edge) as match:
            selected, _ = odometry._gyro_edge(1, gray, (0, anchor), None)
            self.assertIs(selected, edge)
            np.testing.assert_allclose(match.call_args.kwargs["initial"][:, 0], camera.project(points @ gyro),
                                       atol=.0001)
            imu.span[1] = 2
            self.assertIsNone(odometry._gyro_edge(1, gray, (0, anchor), None)[0])
            self.assertEqual(match.call_count, 1)
            self.assertEqual(odometry.rescued, 1)

    def test_foreground_needs_consistent_surrounding_native_cells(self):
        times = np.arange(90)/15.
        z = np.ones((90, 120))
        cuts = np.arange(len(z)) == 0
        z[38:49, :50] = .25
        z[:, 70:90] = .35
        keep = transient_masks(times, z, cuts)
        self.assertEqual(len(keep), 11)
        for k, mask in keep.items():
            np.testing.assert_array_equal(mask, np.arange(120) < 50)
        class FakeDepth:
            def points(self, e):
                return np.arange(120), np.column_stack((np.zeros((120, 2)), z[e.seq-1])), None
        pairs = [event(i, i+1, i) for i in range(len(times))]
        filt, meta = foreground_filter(FakeDepth(), pairs, times, cuts)
        self.assertTrue(all(v is None for v in filt.values()))
        self.assertEqual(json.loads(json.dumps(meta))["transient_cells"], 550)
        cuts[44] = True
        self.assertFalse(transient_masks(times, z, cuts))
        cuts[44] = False
        z[49:, :50] = .25
        self.assertFalse(transient_masks(times, z, cuts))

    def test_motion_bias_without_still_prior_and_held_out_contradiction(self):
        t = np.arange(0., 15., .05)
        bias = np.array([.026, -.035, .058])
        R = np.stack([mat(x*bias) for x in t])
        imu = SimpleNamespace(R=R, span=np.ones(len(t)))
        cuts = np.arange(len(t)) == 0
        points = np.random.default_rng(761).uniform([-.7, -.6, 1.2], [.7, .6, 3.5], (120, 3))
        tracks = []
        for x in t:
            p = [.29*np.sin(1.7*x), .25*np.cos(2.1*x), .19*np.sin(1.3*x)]
            xyz = points-p
            rays = xyz/xyz[:, 2:]
            tracks.append(Observed(np.arange(len(points)), rays[:, :2]*450., rays))
        found, info = bootstrap(tracks, t, imu, cuts)
        self.assertIsNotNone(found, info)
        np.testing.assert_allclose(found, bias, atol=.00025)
        wrong = R.copy()
        wrong[(t >= 6.) & (t < 9.)] = np.eye(3)
        found, info = bootstrap(tracks, t, SimpleNamespace(R=wrong, span=imu.span), cuts)
        self.assertIsNone(found)
        self.assertEqual(info["reason"], "failed_motion_validation")
        self.assertIsNone(bootstrap(tracks, t, imu, np.ones(len(t), bool))[0])

    def test_fit_eliminates_gravity_velocity_and_origin(self):
        t = np.arange(280)/30.
        v = np.column_stack([np.cos(t)*.25, .1*np.sin(2*t), np.sin(t*.7)*.2])
        constant = np.array([1., 2., 3.])+t[:, None]*.7+np.outer(t*t, [0., 4.9, 0.])
        out = scale_fit(t, v, v*2.7+constant)
        self.assertAlmostEqual(out["scale_m"], 2.7, places=9)
        for a, b in [(v, constant), (v, -v), (np.zeros_like(v), v)]:
            self.assertNotIn("scale_m", scale_fit(t, a, b))

    def test_no_parallax_or_pure_rotation(self):
        rng = np.random.default_rng(107)
        rays = np.column_stack((rng.uniform(-.5, .5, (110, 2)), np.ones(110)))
        rotations = np.stack([mat([a, .5*a, 0.]) for a in np.linspace(0, .15, 92)])
        bearing = rays @ rotations
        self.assertIsNone(reconstruct(bearing, rotations, 400.))

    def test_continuous_landmarks_recover_relative_depth(self):
        rng = np.random.default_rng(421)
        xyz = rng.uniform([-.6, -.4, 1.1], [.6, .4, 2.2], (130, 3))
        offsets = np.column_stack((np.linspace(0, .4, 60), np.linspace(0, -.11, 60), np.zeros(60)))
        obs = xyz[None]-offsets[:, None]
        obs /= obs[:, :, 2:]
        p, z, err, keep = reconstruct(obs, np.tile(np.eye(3), (len(obs), 1, 1)), 430.)
        np.testing.assert_allclose(p*np.median(xyz[:, 2]), offsets, atol=2.e-4)
        self.assertTrue(keep.all())
        self.assertLess(np.max(err), .05)
        np.testing.assert_allclose(z*np.median(xyz[:, 2]), xyz[:, 2], atol=.001)

    def test_surface_edges_not_interpolated(self):
        uv = np.array([[0., 0.], [10., 0.], [0., 10.], [10., 10.]])
        xyz = np.ones((4, 3))
        query = np.array([[5., 5.], [11., 5.]])
        z = nearest_depth(uv, xyz, query, 1152, smooth=True)
        self.assertTrue(z[0] == 1 and np.isnan(z[1]))
        xyz[-1, 2] = .5
        self.assertTrue(np.isnan(nearest_depth(uv, xyz, query, 1152)).all())

    def test_depth_fusion_and_conflict(self):
        w = Window(0, 8, np.tile(np.eye(3), (8, 1, 1)), np.zeros((8, 3)), np.ones((32, 3)),
                   np.tile(np.arange(32), (8, 1)), np.zeros((8, 32)), dict(scale_m=1.))
        measurements = [np.full(32, 1.05)]*8
        self.assertAlmostEqual(depth_scale(w, measurements)["scale_m"], 1.04)
        self.assertEqual(depth_scale(w, measurements[:2]+[None]*6)["reason"], "too_few_depth_anchors")
        self.assertEqual(depth_scale(w, [np.full(32, 1.31)]*8)["reason"], "scale_conflict")
        burst = measurements.copy()
        burst[3] = np.full(32, 1.4)
        self.assertEqual(depth_scale(w, burst)["excluded"], [3])
        w.fit = dict(connected_scale_m=1.)
        self.assertEqual(depth_scale(w, [np.full(32, 1.31)]*8)["reason"], "scale_conflict")

    def test_relative_scale_requires_metric_anchor_and_measured_overlap(self):
        def window(i, size):
            points = np.ones((40, 3))*size
            p = np.arange(9)[:, None]*np.array([size*.02, 0., 0.])
            return Window(i, i+9, np.tile(np.eye(3), (9, 1, 1)), p, points,
                          np.tile(np.arange(40), (9, 1)), np.zeros((9, 40)), {})
        windows = [window(0, 1.), window(3, 2.), window(16, 2.)]
        imu = SimpleNamespace(R=np.tile(np.eye(3), (30, 1, 1)))
        graph = connections(windows, imu)
        self.assertFalse(scale_graph(windows, graph))
        windows[0].fit = dict(scale_m=1.4, correlation=.98)
        scales = scale_graph(windows, graph)
        self.assertAlmostEqual(scales[1], .7, places=6)
        self.assertNotIn(2, scales)

    def test_stationary_rays_do_not_reestimate_bias(self):
        t = np.arange(240)*.05
        imu = SimpleNamespace(R=np.tile(np.eye(3), (len(t), 1, 1)), span=np.ones(len(t)))
        obs = Observed(np.arange(60), np.zeros((60, 2)), np.ones((60, 3)))
        correction, result = refine([obs]*len(t), t, imu, np.zeros(len(t), bool))
        self.assertIsNone(correction)
        self.assertEqual(result["reason"], "insufficient_motion")
        self.assertIsNone(bootstrap([obs]*len(t), t, imu, np.zeros(len(t), bool))[0])

    def test_extend_only_with_metric_geometry_and_real_tracks(self):
        camera = Pinhole(640, 480, [[430., 0., 320.], [0., 435., 240.], [0., 0., 1.]], np.zeros(4))
        points = np.random.default_rng(879).uniform([-.5, -.4, 1.1], [.5, .4, 2.1], (100, 3))
        t = np.arange(30)/20.
        imu = SimpleNamespace(span=np.ones(len(t), int), R=np.tile(np.eye(3), (len(t), 1, 1)))
        cuts = np.zeros(len(t), bool)
        tracks = []
        for i in range(len(t)):
            xyz = points-[.016*i, 0., 0.]
            tracks.append(Observed(np.arange(len(points)), camera.project(xyz), xyz/xyz[:, 2:]))
        prefix = [pose(.016*i) for i in range(10)]
        path = prefix+[None]*20
        self.assertEqual(continue_tracks(path, tracks, t, imu, cuts, camera), list(range(10, 30)))
        np.testing.assert_allclose(path[-1].p, [.464, 0., 0.], atol=1.e-7)
        self.assertEqual(path[-1].inliers, 100)
        cuts[16] = True
        path = prefix+[None]*20
        self.assertEqual(continue_tracks(path, tracks, t, imu, cuts, camera), list(range(10, 16)))
        cuts[16] = False
        imu.span[10:] = 2
        self.assertFalse(continue_tracks(prefix+[None]*20, tracks, t, imu, cuts, camera))
        imu.span[:] = 1
        # Identical pixels with fresh feature IDs cannot join the previous map.
        reset = tracks[:10]+[Observed(v.ids+100, v.xy, v.rays) for v in tracks[10:]]
        self.assertFalse(continue_tracks(prefix+[None]*20, reset, t, imu, cuts, camera))
        self.assertFalse(continue_tracks([pose(0.)]*10+[None]*20, [tracks[0]]*30, t, imu, cuts, camera))

    def test_no_phantom_initial_segment(self):
        tracks = [Observed(np.arange(45), np.ones((45, 2)), None) for _ in range(7)]
        errors = np.zeros((7, 45))
        errors[[0, 3]] = 5.
        win = Window(0, 7, np.tile(np.eye(3), (7, 1, 1)), np.arange(7)[:, None]*np.array([.1, 0., 0.]),
                     np.ones((45, 3)), np.tile(np.arange(45), (7, 1)), errors, dict(scale_m=1.))
        path = trajectory(7, tracks, [win])
        self.assertEqual([p.segment if p else 0 for p in path], [0, 1, 1, 0, 2, 2, 2])
        np.testing.assert_allclose(path[4].p, [0., 0., 0.])
        extra = Window(1, 8, win.R, win.p, win.points, win.observations, np.zeros_like(errors), win.fit)
        path = trajectory(8, tracks+[tracks[-1]], [win, extra])
        self.assertEqual([p.segment if p else 0 for p in path], [0, 1, 1, 0, 2, 2, 2, 2])
        np.testing.assert_allclose(path[7].p, [.3, 0., 0.])


class DepthAgreementTests(unittest.TestCase):
    def test_disjoint_windows_and_consistent_sign_needed_for_veto(self):
        wins = [SimpleNamespace(start=i*40, stop=i*40+40, fit=dict(scale_m=1., correlation=.98))
                for i in range(12)]

        def evaluate(values, windows=wins):
            rows = {w.start: dict(relative_spread=.01, depth_scale_m=x) for w, x in zip(windows, values)}
            return scale_agreement(windows, rows)

        for value in (1.09, .91):
            self.assertEqual(evaluate([value]*12)["reason"], "persistent_scale_conflict")
        for ratios in ([1.02]*12, [1.3]*3+[1.]*9, [.91]*6+[1.09]*6, [1.09]*6+[1.03]*6):
            self.assertEqual(evaluate(ratios)["reason"], "no_persistent_conflict")
        for w in wins:
            w.fit["connected_scale_m"] = 1.08
        self.assertEqual(evaluate([1.09]*12)["reason"], "no_persistent_conflict")
        for w in wins:
            w.stop = w.start+120
        self.assertEqual(evaluate([1.2]*12)["disjoint_windows"], 4)
        self.assertEqual(evaluate([1.2]*12)["reason"], "insufficient_independent_scales")

    def test_scale_conflict_suppresses_depth_map_and_does_not_rescale_imu(self):
        wins = [Window(i, i+8, np.tile(np.eye(3), (8, 1, 1)), np.zeros((8, 3)), np.ones((32, 3)),
                       np.tile(np.arange(32), (8, 1)), np.zeros((8, 32)), dict(scale_m=1., correlation=.95))
                for i in range(0, 80, 8)]
        diagnostic = {}
        depth = SimpleNamespace(depths=[np.full(32, 1.09)]*80)
        original = [pose(i*.005) for i in range(80)]
        path, anchors, excluded = hybrid([], wins, original, depth, diagnostics=diagnostic)
        self.assertIs(path, original)
        self.assertEqual(excluded, set(range(80)))
        self.assertTrue(all("scale_m" not in x and x["reason"] == "scale_conflict" for x in anchors.values()))
        self.assertEqual(diagnostic["scale_agreement"]["reason"], "persistent_scale_conflict")

    def test_stereo_proxy_baseline_depth_and_blank_images(self):
        camera = Pinhole(640, 480, [[400., 0., 320.], [0., 400., 240.], [0., 0., 1.]], np.zeros(4))
        transform = np.eye(4)
        transform[0, 3] = -.1
        grid = StereoGrid(camera, camera, transform)
        blank = np.zeros((480, 640), np.uint8)
        self.assertFalse(grid.sample(blank, blank).any())
        left = np.random.default_rng(821).integers(0, 256, size=blank.shape, dtype=np.uint8)
        right = blank.copy()
        right[:, :-20] = left[:, 20:]
        xyz, uv = grid.points(grid.sample(left, right))
        self.assertGreater(len(xyz), 650)
        self.assertLessEqual(len(xyz), 48*32)
        expected_m = camera.K[0, 0]*abs(transform[0, 3])/20.
        self.assertAlmostEqual(np.median(xyz[:, 2]), expected_m, delta=.03)
        np.testing.assert_allclose(camera.project(xyz), uv, atol=1.e-5)
        with self.assertRaises(ValueError):
            StereoGrid(camera, camera, np.linalg.inv(transform))

    def test_stereo_shift_cannot_cross_a_video_gap_or_wrap_around(self):
        src = object.__new__(StereoInput)
        src.times = np.arange(10)*.05
        src.cuts = np.isin(np.arange(10), [0, 5])
        src.info = {"video_hz": 20}
        grid = SimpleNamespace(points=lambda z: (z, z))
        samples = np.ones((10, 48*32), np.float32)
        with patch("check_stereo.collect", return_value=(grid, samples, np.arange(10))):
            meta = src.prepare(1, 1, .75)
            self.assertFalse(meta["actual_tof"])
            self.assertEqual(meta["usable_frames"], 8)
            self.assertIsNone(src.depth(0))
            self.assertIsNone(src.depth(5))
            np.testing.assert_array_equal(src.depth(1)[0], .75)
            src.prepare(1, -1, 1.)
            self.assertIsNone(src.depth(4))
            self.assertIsNone(src.depth(9))
        self.assertTrue((samples == 1.).all())


class GraphTests(unittest.TestCase):
    def test_rpe_does_not_reuse_a_truncated_endpoint(self):
        t = np.arange(90)/30.
        track = [pose(x*.2) for x in t]
        reference = [(p.R, p.p) for p in track]
        self.assertEqual(score(track, t, reference)["rpe_pairs"], 60)

    def test_large_closure_requires_distance_support_and_independent_views(self):
        t = np.array([0., .4, 2., 4., 6., 8., 12., 12.4])
        keys = list(range(len(t)))
        route = [pose(x) for x in (0., .10, 4., 11., 4., .80, .49, .59)]
        links = {(0, 6): Link(0, 6, np.eye(3), np.zeros(3), "loop", 70, .9),
                 (1, 7): Link(1, 7, np.eye(3), np.zeros(3), "loop", 50, .9)}
        fake = SimpleNamespace(signature=lambda i: np.ones(1), verify=lambda i, j, p: links.get((i, j)))
        found = revisits(keys, route, t, fake)[0]
        self.assertEqual(len(found), 1)
        self.assertEqual(found[0].confirmed_by, (0, 6))
        short = [pose(x) for x in (0., .10, .4, 1., .4, .80, .49, .59)]
        self.assertFalse(revisits(keys, short, t, fake)[0])
        links[1, 7].support = 39
        self.assertFalse(revisits(keys, route, t, fake)[0])
        links[1, 7].support = 60
        links[1, 7].t[0] = .08
        self.assertFalse(revisits(keys, route, t, fake)[0])
        del links[1, 7]
        links[0, 7] = Link(0, 7, np.eye(3), np.array([.1, 0., 0.]), "loop", 80, .7)
        self.assertFalse(revisits(keys, route, t, fake)[0])

    def test_two_view_confirmation_before_recovery(self):
        poses = [pose(0.), pose(.03), None, pose(0., 2), pose(.03, 2)]
        links = {(0, 3): Link(0, 3, np.eye(3), np.zeros(3), "relocalization")}
        fake = SimpleNamespace(signature=lambda i: np.ones(3), verify=lambda i, j, p: links.get((i, j)))
        t = np.array([0., .5, 1., 2., 2.5])
        fixed, _, evidence, _ = solve_graph(poses, t, fake)
        self.assertEqual(fixed[-1].component, 2)
        self.assertFalse(evidence)
        links[1, 4] = Link(1, 4, np.eye(3), np.array([.65, 0., 0.]), "relocalization")
        self.assertFalse(solve_graph(poses, t, fake)[2])
        links[1, 4].t = np.zeros(3)
        fixed, _, evidence, _ = solve_graph(poses, t, fake)
        self.assertEqual(fixed[-1].component, 1)
        self.assertEqual(fixed[-1].segment, 2)
        self.assertIsNone(fixed[2])
        self.assertEqual(evidence[0]["kind"], "relocalization")

    def test_static_frames_never_count_as_loops(self):
        fake = SimpleNamespace(signature=lambda i: np.ones(3),
                               verify=lambda i, j, p: self.fail("Static candidate should not be tested"))
        self.assertEqual(revisits(list(range(15)), [pose(.0)]*15, np.arange(15), fake), ([], 0))

    def test_graph_reduces_closure_drift_without_moving_origin(self):
        poses = [pose(x, turn=x*.1) for x in [0., .1, .15, .09, .025]]
        fixed = optimize(poses, np.arange(5), list(range(5)), [Link(0, 4, np.eye(3), np.zeros(3), "loop")])
        np.testing.assert_allclose(fixed[0].p, poses[0].p, atol=1.e-10)
        np.testing.assert_allclose(fixed[0].R, poses[0].R, atol=1.e-10)
        self.assertLess(np.linalg.norm(fixed[-1].p), .018)
        self.assertEqual(poses[-1].p[0], .025)

    def test_rigid_score_cannot_hide_scale_or_bridge_breaks(self):
        t = np.arange(9)*.5
        gt = [(np.eye(3), np.array([x, x*x*.2, 0.])) for x in t]
        R = mat([.2, .8, .1])
        path = [pose(.0, segment=1 if i < 4 else 2) for i in range(9)]
        for p, (_, v) in zip(path, gt):
            p.p = 1.5*R @ v+np.array([.8, -2., .03])
            p.R = R
        path[4] = None
        report = score(path, t, gt)
        self.assertEqual(report["rpe_pairs"], 4)
        self.assertAlmostEqual(report["scale_error_pct"], 50.)
        self.assertGreater(report["ate_m"]["rmse"], .5)
        self.assertEqual(report["longest_track_frames"], 4)
        self.assertNotIn("ate_m", score([None]*9, t, gt))


class BenchmarkTests(unittest.TestCase):
    identity = "T_BS:\n  rows: 4\n  cols: 4\n  data: [1,0,0,0,\n         0,1,0,0,\n         0,0,1,0,\n         0,0,0,1]\n"

    def test_monochrome_intrinsics_and_extrinsics(self):
        doc = self.identity + ("camera_model: pinhole\nresolution: [752,480]\nintrinsics: [460., 461., 376, 240]\n"
                               "distortion_model: radial-tangential\ndistortion_coefficients: [-.1,.03,.001,.0]\n")
        cam = optical(doc)
        np.testing.assert_allclose(extrinsic(doc), np.eye(4))
        np.testing.assert_allclose(cam.rays(np.array([[376., 240.]])), [[0., 0., 1.]])
        with self.assertRaises(ValueError):
            extrinsic(doc.replace("1,0,0,0", "-1,0,0,0"))
        with self.assertRaises(ValueError):
            optical(doc.replace("pinhole", "unknown"))

    def test_reference_uses_optical_centre_with_no_extrapolation(self):
        rows = [(int(x), [x*1.e-9, 0., 0., 1., 0., 0., 0.]) for x in [10000000, 20000000, 99000000]]
        data = SimpleNamespace(sensor=lambda name: self.identity, rows=lambda *args: rows)
        frames = [event(i, t, t) for i, t in enumerate([0, 10000000, 17000000, 50000000, 110000000])]
        T = np.eye(4)
        T[:3, 3] = [.1, -.5, .3]
        gt = ground_truth(data, frames, T)
        self.assertIsNone(gt[0])
        np.testing.assert_allclose(gt[1][1], [.11, -.5, .3])
        np.testing.assert_allclose(gt[2][1], [.117, -.5, .3])
        self.assertEqual(gt[3:], [None, None])

    def test_turn_bins_retain_lost_pairs_and_omit_missing_ground_truth(self):
        frames = [pose(x, turn=i*.08) for i, x in enumerate(np.arange(12)*.1)]
        gt = [(p.R, p.p) for p in frames]
        times = np.arange(12)*.05
        gt[0], frames[6] = None, None
        trace = {}
        score(frames, times, gt, trace=trace)
        self.assertNotIn(0, trace)
        self.assertNotIn(6, trace)
        metrics = turn_metrics(frames, times, gt, trace)["thresholds"][-1]
        self.assertEqual(metrics["reference_pairs"], 10)
        self.assertEqual(metrics["tracked_pairs"], 8)
        self.assertAlmostEqual(metrics["end_position_m"]["rmse"], 0.)
        self.assertAlmostEqual(metrics["step_rotation_deg"]["rmse"], 0.)


if __name__ == "__main__":
    unittest.main()
