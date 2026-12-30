"""Run directly. No workbench session, SDK or external model required."""
import io
import json
from pathlib import Path
import struct
import sys
import unittest

import numpy as np
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import worker as w


class PortraitTests(unittest.TestCase):
    def test_local_conv(self):
        x = torch.arange(90, dtype=torch.float32).reshape(2, 1, 5, 9)
        for n in (3, 5, 7):
            k = torch.arange(90 * n * n, dtype=x.dtype).reshape(2, n * n, 5, 9) % 17
            ref = torch.zeros_like(x)
            s = n // 2
            padded = torch.nn.functional.pad(x, (s, s, s, s))
            for r in range(n):
                for c in range(n):
                    ref += padded[:, :, r:r+5, c:c+9] * k[:, r*n+c:r*n+c+1]
            self.assertTrue(torch.equal(w.local_conv(x, k), ref))

    def test_projected_z_order_and_collisions(self):
        a = struct.pack("<fffI", 16.5, 608.1, .375, 241)
        z = w.sparse_image(a)
        self.assertEqual(z.shape, (640, 480))
        self.assertEqual(z[608, 17], .375)
        self.assertEqual(np.count_nonzero(z), 1)
        for b in [(17, 608, 1, 1), (0, 0, 1, 241), (479.5, 0, 1, 1),
                  (0, 0, float("nan"), 1), (0, 0, 1, 256)]:
            with self.assertRaises(ValueError):
                w.sparse_image(a + struct.pack("<fffI", *b))

    def test_packets(self):
        m = dict(assist_experiment="Fusion640", imaging_scheme=w.MODEL, assist_host_model=w.MODEL,
                 generation=1, frame_id=1, tof_sequence=2, fusion_points=0, source_transport="cxwl_depth_sdk",
                 source_protocol="SYN1", sync={"warning": 0}, dtof_present=True, dtof_width=16, dtof_height=16, tof_mount_degrees=90,
                 sensor_mode=5, sdk_mode=5, source_candidate_mode=32, dtof_fov_correction=6, tof_warning_flags=0,
                 fusion_calibration_sha256=w.CALIBRATION, fusion_window_xy_px=[-88, 24],
                 rectify_map_sha256=w.MAPS[-88, 24], assist_input_rotation_degrees=0,
                 source_rgb_width=2304, source_rgb_height=1296, rgb_width=480, rgb_height=640)

        def packet(**changes):
            header = json.dumps(dict(protocol=1, type="infer", token="ok", host_model=w.MODEL, request=1,
                                     epoch=1, metadata={**m, **changes})).encode()
            rgb = bytes(w.W*w.H*3)
            return io.BytesIO(w.PREFIX.pack(len(header), len(rgb), 0) + header + rgb)

        self.assertEqual(w.read_request(packet(), "ok")[2], b"")
        allowed = {0, 0x08, 0x10, 0x18, 0x20, 0x28, 0x30, 0x38}
        for flags in [*range(256), -1, 256, 8.5, True, False, None, "8"]:
            for protocol in ("HDA1", "SYN1"):
                changes = dict(source_protocol=protocol, tof_warning_flags=flags, sync={"warning": flags})
                if type(flags) is int and flags in allowed:
                    request = w.read_request(packet(**changes), "ok")[0]
                    self.assertEqual(request["metadata"]["tof_warning_flags"], flags)
                else:
                    with self.assertRaises(ValueError):
                        w.read_request(packet(**changes), "ok")
        for sync in (None, {}, {"warning": False}, {"warning": 8}):
            with self.assertRaises(ValueError):
                w.read_request(packet(sync=sync), "ok")
        for changes in (dict(tof_mount_degrees=0), dict(assist_input_rotation_degrees=90),
                        dict(dtof_width=48), dict(fusion_points=1), dict(fusion_window_xy_px=[0, 0])):
            with self.assertRaises(ValueError):
                w.read_request(packet(**changes), "ok")
        with self.assertRaises(ValueError):
            w.read_request(packet(), "wrong token")

    @unittest.skipUnless(torch.cuda.is_available(), "CUDA required for worker tensors")
    def test_rgb_sparse_rotation_and_inverse(self):
        rgb = np.zeros((3, 640, 480), "u1")
        rgb[:, 83, 25] = [17, 61, 237]
        z = np.zeros((640, 480), "f4")
        z[83, 25] = .75
        z[300, 12] = 3.2
        z[0, 0] = .03
        for angle in (0, 180):
            def echo(inputs):
                y, x = (83, 25) if angle == 0 else (556, 454)
                pixel = inputs["image"][0, :, y, x].cpu()
                self.assertTrue(torch.allclose(pixel, torch.tensor([17., 61., 237.])/255))
                self.assertEqual(inputs["sparse_depth"][0, 0, y, x].item(), .75)
                return None, inputs["sparse_depth"]
            out = w.infer(echo, rgb, z, angle)
            self.assertEqual(out[83, 25], .75)
            self.assertEqual(np.count_nonzero(out), 1)


if __name__ == "__main__":
    unittest.main()
