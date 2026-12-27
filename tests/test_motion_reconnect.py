"""Short visual losses with independently generated texture, metric paths and IMU."""
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import cv2 as cv
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"/"motion_lab"))
try:
    from check_stereo import masked_intervals, StereoInput
    from geometry import mat
    from slam_graph import Archive, Link, solve_graph, _return_after_recovery
    from slam_reconnect import checked_pair, inertial_check, registration
    from slam_resection import locate
    from slam_vio import Observed, Pose
    from streams import Pinhole
finally:
    sys.path.pop(0)


class ReconnectTests(unittest.TestCase):
    def setUp(self):
        self.times = np.arange(56)/20.
        self.camera = Pinhole(480, 320, [[400., 0., 240.], [0., 400., 160.], [0., 0., 1.]], np.zeros(4))
        self.imu = SimpleNamespace(span=np.ones(56, int), integral=np.zeros((56, 3)),
                                   R=np.tile(np.eye(3), (56, 1, 1)))
        self.poses = []
        for i, t in enumerate(self.times):
            if 21 <= i < 31:
                self.poses.append(None)
                continue
            segment = 1 if i < 21 else 2
            x = .4*(t if segment == 1 else t-self.times[31])
            # The original 3D points are intentionally uninformative. The
            # secondary check must independently triangulate its landmarks.
            self.poses.append(Pose(np.eye(3), np.array([x, 0., 0.]), segment, "vio", 50, .1,
                                   (np.zeros((40, 2)), np.ones((40, 3))), segment))
        rng = np.random.default_rng(250)
        texture = rng.integers(0, 256, (320, 1100), dtype=np.uint8)
        self.texture = cv.GaussianBlur(texture, (3, 3), .8)
        self.archive = Archive(self.image, self.camera, self.imu, np.zeros(56, bool))
        self.archive.signature = lambda i: np.zeros(1)

    def image(self, i):
        self.assertIsNotNone(self.poses[i], "Should never reconstruct from hidden frames")
        # Three fronto-parallel strips. Pixel displacement is exactly
        # f * speed * dt / Z for Z = 1, 2, 4 metres.
        return np.vstack([strip[:, i*step:i*step+480] for strip, step in
                          zip(np.array_split(self.texture, 3), (8, 4, 2))])

    def solve(self, close=True):
        return solve_graph(self.poses, self.times, self.archive, close)

    @unittest.skipUnless(hasattr(cv, "SIFT_create"), "Optional OpenCV SIFT unavailable")
    def test_actual_two_way_pnp_restores_only_the_visible_segments(self):
        fixed, keys, links, _ = self.solve()
        self.assertEqual(len(links), 1)
        self.assertEqual(links[0]["verification"], "multiview_imu_checked")
        self.assertEqual(links[0]["confirmed_by"], (20, 31))
        self.assertEqual((links[0]["first"], links[0]["last"]), (18, 33))
        self.assertTrue({18, 33}.issubset(keys))
        self.assertEqual(fixed[-1].component, 1)
        self.assertEqual(fixed[-1].segment, 2)
        self.assertTrue(all(p is None for p in fixed[21:31]))
        np.testing.assert_allclose(fixed[-1].p, [.4*self.times[-1], 0., 0.], atol=.025)

    def test_repeated_pattern_and_unrelated_texture_cannot_join(self):
        other = np.random.default_rng(260).integers(0, 256, size=(320, 480), dtype=np.uint8)
        tiled = (np.indices((320, 480)).sum(0)//12 % 2 * 255).astype(np.uint8)
        for image in (lambda i: other if i >= 31 else self.image(i), lambda i: tiled):
            archive = Archive(image, self.camera, self.imu, self.archive.cuts)
            self.assertIsNone(registration(archive, self.poses, self.times, 20, 31))

    def test_veto_integrated_rotation_translation_or_imu_break(self):
        R, t = inertial_check(self.imu, self.poses, self.times, 20, 31)
        np.testing.assert_allclose(t, [.22, 0., 0.], atol=1.e-8)
        with patch("slam_reconnect.registration", return_value=(R, t, 85, .5)):
            self.assertIsNotNone(checked_pair(self.archive, self.poses, self.times, 20, 31))
            self.imu.R[31:] = mat([.07, 0., 0.])
            self.assertIsNone(checked_pair(self.archive, self.poses, self.times, 20, 31))
            self.imu.R[31:] = np.eye(3)
            self.imu.integral[31:, 0] = -.24
            self.assertIsNone(checked_pair(self.archive, self.poses, self.times, 20, 31))
        self.imu.span[26:] = 2
        self.assertIsNone(inertial_check(self.imu, self.poses, self.times, 20, 31))

    def test_no_confirmation_on_one_view_clock_cut_or_missing_inertial_sample(self):
        with patch("slam_graph.checked_pair") as match:
            self.solve(False)
            self.archive.cuts[26] = True
            self.solve()
            self.archive.cuts[26] = False
            self.imu.span[25] = 0
            self.solve()
            match.assert_not_called()
            self.imu.span[25] = 1
            hit = np.eye(3), np.array([.22, 0., 0.]), 60, .5
            wrong = np.eye(3), np.array([.5, 0., 0.]), 70, .5
            match.side_effect = [hit, None, None, None, hit, wrong, wrong, wrong]
            self.assertFalse(self.solve()[2])
            self.assertFalse(self.solve()[2])
            self.assertEqual(match.call_count, 8)

    def test_late_match_needs_two_views_and_correct_boundary_motion(self):
        self.archive.signature = lambda i: np.ones(1)
        self.archive.verify = lambda *args: None

        def measure(archive, poses, times, i, j, interior):
            self.assertTrue(interior)
            return np.eye(3), np.array([.4*(times[j]-times[i]), 0., 0.]), 105, .4

        with patch("slam_graph.checked_pair", return_value=None), patch("slam_graph.registration", side_effect=measure):
            fixed, _, links, _ = self.solve()
            self.assertEqual(fixed[-1].component, 1)
            self.assertEqual(len(links), 1)
            self.assertEqual(links[0]["verification"], "multiview_delayed")
            self.assertGreaterEqual(links[0]["last"], 39)
            self.assertTrue(all(p is None for p in fixed[21:31]))
            self.imu.integral[31:, 1] = .35
            self.assertFalse(self.solve()[2])

    def test_resection_consensus_requires_original_majority(self):
        rng = np.random.default_rng(771)
        ids = np.arange(100)
        rays = rng.uniform([-.45, -.32, 1.], [.45, .32, 1.], (100, 3))
        for count in (60, 50):
            # Foreground tracks are close enough to dominate an initial
            # depth-weighted fit but cannot lower the minimum support.
            xyz = rays*np.where(ids[:, None] < count, 1.8, .55)
            target = xyz.copy()
            target[:count, 0] -= .021
            target[count:, 1] -= .031
            xy = self.camera.project(target)
            view = Observed(ids, xy, self.camera.rays(xy))
            args = ((ids, xyz), view, self.poses[0], np.eye(3), .05, self.camera)
            self.assertIsNone(locate(*args, retry=False))
            result = locate(*args)
            if count == 60:
                self.assertEqual(result.inliers, count)
                np.testing.assert_allclose(result.p, [.021, 0., 0.], atol=1.e-7)
            else:
                self.assertIsNone(result)

    def test_second_pass_never_links_separate_maps_or_uses_corrected_landmarks(self):
        # A second approach to x=0 occurs only after >8 m of travel.
        t = np.arange(8)*.4
        t[5:] += 3.
        route = [Pose(np.eye(3), np.array([x, 0., 0.]), 1 if i < 4 else 2, "vio", 50, .1)
                 for i, x in enumerate([0., .15, 4., 8., 8., 4., .15, 0.])]
        fixed = [Pose(p.R, p.p.copy(), p.segment, p.method, 50, .1, component=1) for p in route]
        self.archive.signature = lambda i: np.ones(1)
        existing = Link(3, 4, np.eye(3), np.zeros(3), "relocalization", 50, .7)
        keys = list(range(len(route)))

        def measured(archive, poses, times, i, j, interior):
            self.assertIs(poses, route)
            self.assertTrue(interior)
            if (i, j) in ((0, 7), (1, 6)):
                return np.eye(3), np.zeros(3), 60, .8
            return None

        def scan(links):
            return _return_after_recovery(route, fixed, t, self.archive, keys, links)

        with patch("slam_graph.registration", side_effect=measured) as match:
            self.assertEqual(scan([]), ([], 0))
            match.assert_not_called()
            hits, _ = scan([existing])
            self.assertEqual(len(hits), 1)
            self.assertEqual(hits[0].verification, "multiview_return")
            self.assertEqual(hits[0].confirmed_by, (1, 6))
            self.assertEqual((hits[0].a, hits[0].b), (0, 7))
        with patch("slam_graph.registration", return_value=(np.eye(3), np.zeros(3), 39, .8)):
            self.assertFalse(scan([existing])[0])

    def test_camera_blanking_happens_before_feature_or_disparity_read(self):
        src = object.__new__(StereoInput)
        src.times, src.camera, src.mask = self.times, self.camera, [(1.05, 1.55)]
        with patch("euroc.MonoInput.gray", return_value=None) as load:
            self.assertTrue((src.gray(21) == 128).all())
            self.assertTrue((src.gray(30) == 128).all())
            load.assert_not_called()
            self.assertIsNone(src.gray(31))
            load.assert_called_once_with(31)
        for intervals in [[(-.2, .5)], [(5., 5.)], [(1., 2.), (1.5, 3.)]]:
            with self.assertRaises(ValueError):
                StereoInput(None, None, 0., intervals)

    def test_separate_local_and_map_return_times_and_no_invented_continuity(self):
        gaps = [(1.05, 1.55)]
        expected = masked_intervals(self.poses, self.times, [], gaps)[0]
        self.assertEqual((expected["frames"], expected["stale"]), (10, 0))
        self.assertAlmostEqual(expected["first_pose_after_s"], 0.)
        self.assertFalse(expected["same_map"])
        self.assertIsNone(expected["confirmed_after_s"])
        for p in self.poses:
            if p:
                p.component = 1
        actual = masked_intervals(self.poses, self.times, [{"first": 17, "last": 35}], gaps)[0]
        self.assertTrue(actual["same_map"])
        self.assertAlmostEqual(actual["confirmed_after_s"], .2)
        self.poses[25] = self.poses[20]
        self.assertEqual(masked_intervals(self.poses, self.times, [], gaps)[0]["stale"], 1)
