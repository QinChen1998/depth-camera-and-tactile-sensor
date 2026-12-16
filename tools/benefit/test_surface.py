"""CPU regression checks for the Normal edition's single-frame reconstruction."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import torch
import surface as s


class SurfaceTests(unittest.TestCase):
    def setUp(self):
        torch.set_num_threads(1)
        self.raw = torch.zeros(1, 2, 32, 48, 3)
        self.z = torch.ones(1, 40, 64)
        self.rgb = torch.zeros(1, 40, 64, 3, dtype=torch.uint8)
        self.scale = torch.zeros(1, 2)

    def run_frame(self, idx, y, cz, multi=False, confidence=.98, other=0.):
        ds = torch.stack([cz, torch.full_like(cz, other)], -1)
        return s.reconstruct(self.rgb, self.z, self.raw, y, idx, cz, self.scale,
                             torch.full_like(y, confidence), torch.full_like(y, multi, dtype=torch.bool), ds)

    def test_distinct_native_zones(self):
        # Duplicating the observation in both slots must not double support.
        self.raw[:, :, 4:7, 6:9] = torch.tensor([.32, 32., 1.])
        self.raw[:, :, 4, 6, 1] = 5.
        self.raw[:, :, 4, 7, 2] = 0.
        self.raw[:, :, 4, 8, 0] = float('nan')
        self.raw[:, :, 5, 8, 0] = 1.7
        self.assertEqual(s.neighbourhood_support(self.raw)[0, :, 5, 7].tolist(), [4, 4])
        self.raw[:, 0, 5, 6] = 0.
        self.assertEqual(s.neighbourhood_support(self.raw)[0, 1, 5, 7].item(), 4)

    def test_empty_reverts_bitwise(self):
        idx = torch.full_like(self.z, -1, dtype=torch.int32)
        y, sel = self.run_frame(idx, self.z, torch.zeros_like(self.z))
        self.assertTrue(torch.equal(y, self.z) and torch.equal(sel, idx))

    def test_isolated_return(self):
        self.raw[0, 0, 0, 0] = torch.tensor([1.2, 90., 1.])
        y, sel = self.run_frame(torch.zeros_like(self.z, dtype=torch.int32), self.z*1.15, self.z*1.2)
        self.assertTrue(torch.equal(y, self.z) and (sel == s.MONOCULAR).all())

    def test_gross_occlusion_even_with_many_supporters(self):
        self.raw[:, 0] = torch.tensor([.334, 99., 1.])
        self.z.fill_(2.555)
        idx = torch.full_like(self.z, 882, dtype=torch.int32)
        for mixed in [False, True]:
            y, sel = self.run_frame(idx, torch.full_like(self.z, 1.574),
                                    torch.full_like(self.z, .326), mixed, other=2.55)
            self.assertTrue(torch.equal(y, self.z) and (sel == s.MONOCULAR).all())

    def test_recover_interior_but_veto_near_contour(self):
        self.raw[:, 0] = torch.tensor([.32, 42., 1.])
        idx = torch.full_like(self.z, 100, dtype=torch.int32)
        measured = torch.full_like(self.z, .32)
        recovered, sel = self.run_frame(idx, self.z*.57, measured)
        torch.testing.assert_close(recovered, measured)
        self.assertTrue((sel == 100).all())
        self.z[:, :, 0] = .32
        idx[:, :, 0] = -1
        held, sel = self.run_frame(idx, self.z*.57, measured)
        self.assertTrue(torch.equal(held, self.z) and (sel == s.MONOCULAR).all())

    def test_displaced_pair_is_not_an_isolated_anchor(self):
        self.z.fill_(2.5)
        self.raw[:, 0, 0, 0] = torch.tensor([.32, 23., 1.])
        self.raw[:, 1, 0, 0] = torch.tensor([1.55, 10., 1.])
        idx = torch.full_like(self.z, 1536, dtype=torch.int32)
        y, sel = self.run_frame(idx, self.z*.64, self.z*.62, True, other=.32)
        self.assertTrue(torch.equal(y, self.z) and (sel == s.MONOCULAR).all())

    def test_weak_peak_can_belong_to_an_adjacent_surface(self):
        self.z.fill_(2.6)
        self.z[:, :, :5] = 1.7
        idx = torch.full_like(self.z, 100, dtype=torch.int32)
        idx[:, :, :5] = -1
        self.raw[:, 0] = torch.tensor([1.7, 16., 1.])
        y, sel = self.run_frame(idx, self.z*.65, torch.full_like(self.z, 1.7))
        self.assertTrue(torch.equal(y, self.z) and (sel == s.MONOCULAR).all())

    def test_surface_boundary_and_image_seam(self):
        self.z[:, :, 32:] = 2.5
        self.raw[:, 1] = torch.tensor([1.2, 30., 1.])
        idx = torch.full_like(self.z, 1536 + 100, dtype=torch.int32)
        idx[:, :, 16:] = -1
        y, sel = self.run_frame(idx, self.z*1.2, self.z*1.2)
        self.assertTrue((sel[:, :, :16] == 1636).all())
        self.assertTrue((sel[:, :, 16:28] == s.DERIVED).any())
        self.assertTrue((sel[:, :, 32:] == s.MONOCULAR).all())
        self.assertTrue(torch.equal(y[:, :, 32:], self.z[:, :, 32:]))
        self.assertTrue((y[:, :, :16] > self.z[:, :, :16]).all())

    def test_blocked_middle_link(self):
        self.z[:, :, 11] = 3.
        links = s.surface_links(self.rgb, self.z)
        self.assertFalse(links[-1, 16][0, 8, 3].item())
        self.assertFalse(links[-1, 16][0, 8, 49].item())
        self.assertTrue(links[-1, 16][0, 8, 13].item())

    def test_mixed_mask_is_slot_symmetric(self):
        self.raw[0, 0, 0, 0] = torch.tensor([.4, 10., 1.])
        self.raw[0, 1, 0, 0] = torch.tensor([2., 20., 1.])
        ids = torch.tensor([[[[0, -1], [1536, -1], [-1, -1]]]])
        both = s.mixed_region(self.raw, ids)
        self.assertEqual(both.tolist(), [[[True, True, False]]])
        self.assertTrue(torch.equal(both, s.mixed_region(self.raw.flip(1), ids)))
        self.raw[0, 1, 0, 0, 1] = 5.
        self.assertFalse(s.mixed_region(self.raw, ids).any())

    def test_protect_matching_prior(self):
        idx = torch.zeros_like(self.z, dtype=torch.int32)
        y, sel = self.run_frame(idx, self.z*.70, self.z*.7, True, confidence=.62, other=1.)
        self.assertTrue(torch.equal(y, self.z) and (sel == s.MONOCULAR).all())


if __name__ == '__main__':
    unittest.main()
