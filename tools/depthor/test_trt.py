"""Normal-edition DEPTHOR regression. Run on a qualified GPU with RV_TEST_OFFLINE_ONLY=1."""
import io
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import numpy as np
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import worker
import export_trt
from benchmark import WB, MODELS, PREFIX, response, runtime_for


class Contracts(unittest.TestCase):
    def test_editions_and_weights(self):
        app = json.loads((WB / "DCTS_APP.json").read_text(encoding="utf-8"))
        self.assertEqual([x for x in app["imaging_schemes"] if x.startswith("host_depthor")],
                         list(MODELS.values()))
        self.assertFalse(set(MODELS.values()).intersection(app["customer"]["imaging_schemes"]))
        self.assertNotEqual(worker.IDENTITY["weights_sha256"], export_trt.SMALL_WEIGHT)

    def test_near_update_only_replaces_the_pinned_subset(self):
        net = torch.nn.Module()
        for name in (*export_trt.NEAR_LAYERS, "depth_anything"):
            net.add_module(name, torch.nn.Linear(1, 1, bias=False))
        frozen = net.depth_anything.weight.detach().clone()
        changes = {k: torch.full_like(v, .25) for k, v in net.named_parameters()
                   if k.split(".")[0] in export_trt.NEAR_LAYERS}
        payload = dict(reference=worker.IDENTITY["weights_sha256"], layers=export_trt.NEAR_LAYERS, updated=changes)
        with tempfile.TemporaryDirectory() as tmp:
            f = Path(tmp) / "L_near.pt"
            torch.save(payload, f)
            with self.assertRaisesRegex(ValueError, "Unknown near update"):
                export_trt.apply_near_update(net, "L", f)
            with patch.dict(export_trt.NEAR_UPDATES, L=worker.sha(f)):
                self.assertEqual(export_trt.apply_near_update(net, "L", f), 4)
                self.assertTrue(torch.equal(frozen, net.depth_anything.weight))
                self.assertTrue(all(torch.equal(net.state_dict()[k], v) for k, v in changes.items()))
                with self.assertRaisesRegex(ValueError, "Unknown near update"):
                    export_trt.apply_near_update(net, "S", f)
            key = next(iter(changes))
            for bad in (dict(payload, reference=export_trt.SMALL_WEIGHT), dict(payload, updated={}),
                        dict(payload, updated={**changes, key: torch.full((1, 1), float("nan"))}),
                        dict(payload, updated={**changes, key: torch.ones(2, 1)}),
                        dict(payload, updated={**changes, key: torch.ones(1, 1, dtype=torch.float16)})):
                torch.save(bad, f)
                with patch.dict(export_trt.NEAR_UPDATES, L=worker.sha(f)), self.assertRaises(ValueError):
                    export_trt.apply_near_update(net, "L", f)

    def test_small_near_kernel_floor(self):
        # For a zero or weak neighbour, the remaining weight stays at centre.
        class Kernel:
            eps = 1e-6
            min_mass = export_trt.SMALL_MIN_MASS
            conv = staticmethod(lambda x: x)
        for width in (3, 5, 7):
            x = torch.zeros(1, width**2-1, 1, 3)
            x[0, 0, 0] = torch.tensor([0., 3e-7, .2])
            out = export_trt.guarded_kernel(Kernel, x)
            self.assertEqual(out.shape, (1, width**2, 1, 3))
            self.assertEqual(out[0, width**2//2, 0, 0], 1.)
            self.assertAlmostEqual(float(out[0, 0, 0, 1]), .01, places=6)
            self.assertEqual(out[0, 0, 0, 2], x[0, 0, 0, 2] / (x[0, 0, 0, 2]+1e-6))
            torch.testing.assert_close(out.sum(1), torch.ones(1, 1, 3))

    def test_unfold_equivalent(self):
        x = torch.arange(2 * 13 * 9, dtype=torch.float32).reshape(2, 1, 13, 9)
        for n in (3, 5, 7):
            k = torch.arange(x.numel()*n*n, dtype=x.dtype).reshape(2, n*n, 13, 9) % 13
            self.assertTrue(torch.equal(export_trt.as_conv(x, k), worker.local_conv(x, k)))

    def test_cuda_reference_rgb(self):
        u8 = np.arange(256, dtype=np.float32)
        ref = (torch.tensor(u8, device="cuda") / 255.).cpu().numpy()
        np.testing.assert_array_equal(ref, u8 * np.float32(1./255.))

    def test_export_uses_distinct_oriented_inputs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            folder = root / "example"
            folder.mkdir()
            meta = dict(assist_input_rotation_degrees=180, assist_host_model=worker.MODEL,
                        depth_source="depthor", tof_mount_degrees=90, fusion_calibration_sha256=worker.CALIBRATION,
                        fusion_window_xy_px=[0, 0], rectify_map_sha256=worker.MAPS[(0, 0)],
                        dtof_width=16, dtof_height=16, fusion_points=1)
            (folder / "frame.json").write_text(json.dumps(meta), encoding="utf-8")
            rgb = np.zeros((640, 480, 3), dtype=np.uint8)
            rgb[22, 11] = (255, 0, 0)
            export_trt.Image.fromarray(rgb).save(folder / "rgb.png")
            (folder / "uvzi.bin").write_bytes(struct.pack("<fffI", 11., 22., .75, 7))
            item = dict(id=worker.MODEL, ok=True, folder=folder.name, orientation=180)
            report = dict(ok=True, live=False, saved_fixtures=True, tests=[item, item])
            (root / "report.json").write_text(json.dumps(report), encoding="utf-8")
            (x, z), = list(export_trt.samples(root))
            self.assertEqual(x[0, :, 617, 468].tolist(), [1., 0., 0.])
            self.assertEqual(z[0, 0, 617, 468].item(), .75)
            self.assertEqual(z[0, 0, 22, 11].item(), 0)
            item["orientation"] = 0
            (root / "report.json").write_text(json.dumps(report), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "orientation mismatch"):
                list(export_trt.samples(root))

    def test_internal_channel_order(self):
        class Probe(torch.nn.Module):
            def __init__(self):
                super().__init__()
                self.SpEncoder = torch.nn.Identity()
        net, outputs = Probe(), []
        hook = export_trt.tap_relative(net, outputs)
        x = torch.arange(45).reshape(1, 3, 3, 5)
        self.assertTrue(torch.equal(net.SpEncoder(x), x))
        hook.remove()
        self.assertTrue(torch.equal(outputs[0], x[:, :1]))


def request(model, idx, pts, angle=0):
    m = dict(test_fixture=True, source_transport="cxwl_depth_sdk", assist_experiment="Fusion640",
             imaging_scheme=model, assist_host_model=model, dtof_present=True, source_candidate_mode=32,
             dtof_width=16, dtof_height=16, tof_mount_degrees=90, sdk_mode=5, sensor_mode=5,
             dtof_fov_correction=6, tof_warning_flags=0, native_range_source="sdk_radial_f32_and_quality",
             fusion_calibration_sha256=worker.CALIBRATION, fusion_alignment="sdk_reference",
             fusion_window_xy_px=[0, 0], fusion_unit_offset_px=[0, 0], assist_tof_projection_offset_px=[0, 0],
             rectify_map_sha256=worker.MAPS[(0, 0)], rgb_width=480, rgb_height=640, source_rgb_width=2304,
             source_rgb_height=1296, assist_input_rotation_degrees=angle, fusion_points=len(pts)//16,
             frame_id=idx, tof_sequence=idx, generation=1)
    msg = dict(protocol=1, type="infer", token="fixture", host_model=model, metadata=m, request=idx, epoch=1)
    head = json.dumps(msg).encode()
    rgb = bytes(range(256)) * (3*480*640//256)
    return PREFIX.pack(len(head), len(rgb), len(pts)) + head + rgb + pts


class Native(unittest.TestCase):
    def test_profiles_and_rejection(self):
        self.assertEqual(os.environ.get("RV_TEST_OFFLINE_ONLY"), "1")
        good = struct.pack("<fffI", 12.5, 25., .45, 2)
        for k, bad, angle in (("L", good+good, 0), ("S", good, 90),
                              ("LE", good+struct.pack("<fffI", 13., 25., .65, 5), 0),
                              ("SE", struct.pack("<fffI", float("nan"), 0, .5, 1), 0),
                              ("LN", good+good, 0), ("SN", good, 90)):
            with self.subTest(model=k):
                model = MODELS[k]
                path = runtime_for(k)
                data = json.loads((path / "runtime.json").read_text(encoding="utf-8"))
                cmd = [str(path/"DctsFusion640Worker.exe"), "--rv-assist-worker", str(path), "fixture", model]
                payload = request(model, 1, b"") + request(model, 2, good, 180) + request(model, 3, bad, angle)
                proc = subprocess.run(cmd, input=payload, capture_output=True, timeout=60,
                                      creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
                self.assertEqual(proc.returncode, 2, proc.stderr[:300])
                proc.stdout = io.BytesIO(proc.stdout)
                m, _ = response(proc, "fixture", "ready")
                key = k[0] + {"E": "Inv", "N": "NearInv", "": ""}[k[1:]]
                if k.endswith("N"):
                    self.assertEqual(m["update_sha256"], export_trt.NEAR_UPDATES[k[0]])
                    self.assertEqual(m["update_sha256"], data["profiles"][key]["update_sha256"])
                    if k == "SN":
                        self.assertEqual(m["kernel_min_mass"], export_trt.SMALL_MIN_MASS)
                        self.assertEqual(m["kernel_min_mass"], data["profiles"][key]["kernel_min_mass"])
                    else:
                        self.assertNotIn("kernel_min_mass", m)
                else:
                    self.assertNotIn("update_sha256", m)
                self.assertEqual(m["engine_sha256"], data["files"]["Depthor" + key + ".engine"])
                self.assertEqual(m["host_model"], model)
                self.assertEqual(m["weights_sha256"], worker.IDENTITY["weights_sha256"]
                                 if k.startswith("L") else export_trt.SMALL_WEIGHT)
                a, z = response(proc, "fixture", "result")
                self.assertEqual(z, bytes(480*640*4))
                self.assertEqual(a["metadata"]["assist_fusion"]["valid_pixels"], 0)
                b, z = response(proc, "fixture", "result")
                d = np.frombuffer(z, "<f4")
                self.assertTrue(np.all((d == 0) | ((d >= .05) & (d <= 3.))))
                self.assertEqual(b["metadata"]["assist_input_rotation_degrees"], 180)
                if k.endswith("N"):
                    for result in (a, b):
                        meta = result["metadata"]
                        self.assertEqual(meta["assist_update_sha256"], m["update_sha256"])
                        self.assertEqual(meta["assist_fusion"]["near_protection"], "depthor_near_v1")
                        self.assertEqual(meta["assist_fusion"]["protected_pixels"], 0)
                if k.endswith(("E", "N")):
                    self.assertFalse(b["metadata"]["assist_fusion"]["relative_applied"])
                fatal, _ = response(proc, "fixture", "fatal")
                self.assertTrue(fatal["error"])


if __name__ == "__main__":
    unittest.main()
