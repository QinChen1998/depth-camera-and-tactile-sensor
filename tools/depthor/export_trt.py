"""Build one fixed-size DEPTHOR profile per process. No sensor or network access."""
import argparse
import copy
import hashlib
import json
import math
import os
from pathlib import Path
import sys
import time
import types

import numpy as np
import onnx
from PIL import Image
import torch
from torch.nn import functional as F

sys.path.insert(0, str(Path(__file__).resolve().parent))
import worker as reference

W, H = reference.W, reference.H
SMALL_WEIGHT = "bcec67c8c1a41a41f76990ea72a670d173cf6a8fbec7a79156ea3eea726cd2f7"
SMALL_SOURCE = "1e61acac3ca43c71ab7984b6bf0f1359a0d2981626468cf3f25351c67d809c9c"
GPU = "NVIDIA GeForce RTX 3080 Ti"
TRT = "10.16.1.11"
SHAPES = dict(rgb=(1, 3, H, W), sparse=(1, 1, H, W), z=(1, 1, H, W))
require, sha = reference.require, reference.sha


# Local, fixed candidates. These files contain absolute values for the updated
# layers only. Neither the ZJU checkpoint nor the frozen RGB backbone is replaced.
NEAR_UPDATES = {
    "L": "341d9f0952914b34082137d86fe40487eefeace52290604c1a825da612e4bd62",
    "S": "99f4a2d71a98e4f1ac7f179d3a4e9755e7d410b8bffc6c88e2fe9fa61d82728e",
}
NEAR_LAYERS = ("SpEncoder", "decoder", "depth_head", "conv_out")


def apply_near_update(net, size, path):
    require(size in NEAR_UPDATES and sha(path) == NEAR_UPDATES[size], "Unknown near update or size")
    state = torch.load(path, map_location="cpu", weights_only=True)
    base = SMALL_WEIGHT if size == "S" else reference.IDENTITY["weights_sha256"]
    require(set(state) == {"reference", "layers", "updated"} and state["reference"] == base
            and state["layers"] == NEAR_LAYERS, "Near update does not match the base model")
    changed = state["updated"]
    expected = {k: p for k, p in net.named_parameters() if k.split(".", 1)[0] in NEAR_LAYERS}
    require(expected and changed.keys() == expected.keys(), "Near update parameter names differ")
    for name, param in expected.items():
        value = changed[name]
        require(value.shape == param.shape and value.dtype == param.dtype and torch.isfinite(value).all(),
                "Invalid updated parameter: " + name)
    net.load_state_dict({**net.state_dict(), **changed}, strict=True)
    return sum(p.numel() for p in expected.values())


# Small only: ReLU can leave a single nonzero tap comparable to float32
# round-off. The original rule is unchanged above this total. Below it the
# unassigned mass remains on the centre, avoiding an arbitrary neighbour jump.
SMALL_MIN_MASS = 3e-5


def guarded_kernel(self, fout):
    w = self.conv(fout)
    denom = (w.abs().sum(dim=1, keepdim=True) + self.eps).clamp_min(self.min_mass)
    w = w / denom
    center = 1. - w.sum(dim=1, keepdim=True)
    a, b = w.chunk(2, dim=1)
    return torch.cat((a, center, b), dim=1).contiguous()


def stabilize_small(net):
    for width in (3, 5, 7):
        layer = getattr(net.refine, f"weight{width}x{width}")
        require(layer.eps == 1e-6, "Unexpected CSPN normalization")
        layer.min_mass = SMALL_MIN_MASS
        layer.forward = types.MethodType(guarded_kernel, layer)


def load_reference(config, size):
    if size == "L":
        return reference.load(config)
    require(size == "S", "Unknown model")
    reference.check_runtime(config)
    src = Path(config["source"])
    weights = src / "checkpoints" / reference.WEIGHTS.removesuffix(".pt")
    require(sha(src / "src/models/depthor_s.py") == SMALL_SOURCE and sha(weights) == SMALL_WEIGHT,
            "Small model or checkpoint mismatch")
    from torchvision.transforms import Resize
    bp = types.ModuleType("BpOps")
    bp.Conv2dLocal_F = reference.local_conv
    sys.modules["BpOps"] = bp
    from src.models.depthor_s import Depthor, transforms_cfg
    settings = transforms_cfg["zju_s"]
    for key, hw in (("trans", (322, 252)), ("feat_trans", (320, 240)), ("inv_trans", (640, 480))):
        require(tuple(settings[key].transforms[0].size) == hw[::-1], "Unexpected Small transform")
        settings[key] = Resize(hw)
    net = Depthor(n_bins=256, min_val=.001, max_val=10, norm="linear")
    net.load_state_dict(torch.load(weights, map_location="cpu", weights_only=True), strict=True)
    net.to("cuda").eval().requires_grad_(False)
    net.set_extra_param(device="cuda")
    return net


class SeparableResize(torch.nn.Module):
    """Freeze torchvision's antialiased bilinear filters on the two spatial axes."""
    def __init__(self, h, w, oh, ow, cuda_filters=False):
        super().__init__()

        def axis(a, b):
            # Use the same filter generator as the reference CUDA resize when requested.
            eye = torch.eye(a, device="cuda" if cuda_filters else "cpu")[None, None]
            return F.interpolate(eye, size=(a, b), mode="bilinear", align_corners=False, antialias=True)[0, 0]

        self.register_buffer("rw", axis(w, ow).contiguous().cuda())
        self.register_buffer("rh", axis(h, oh).T.contiguous().cuda())

    def forward(self, x):
        return self.rh @ (x @ self.rw)


def as_conv(x, weight):
    n = math.isqrt(int(weight.size(1)))
    require(n in (3, 5, 7), "Unexpected CSPN kernel")
    # NCHW row-major one-hot convolutions give the same ordered neighbourhood as unfold.
    kernel = torch.eye(n*n, device=x.device, dtype=x.dtype).view(n*n, 1, n, n)
    return (F.conv2d(x, kernel, padding=n//2) * weight).sum(1, keepdim=True)


def tap_relative(net, outputs):
    # The sparse encoder receives [relative inverse depth, relative depth, sparse Z].
    # Keep this exact intermediate rather than running another RGB model.
    def capture(module, args):
        outputs.append(args[0][:, :1])
    return net.SpEncoder.register_forward_pre_hook(capture)


class Graph(torch.nn.Module):
    def __init__(self, net, size, relative=False, cuda_filters=False):
        super().__init__()
        from src.models.depthor import transforms_cfg
        import src.models.refine as ops
        self.net = net
        self.tapped = []
        if relative:
            tap_relative(self.net, self.tapped)
        config = transforms_cfg["zju_" + size.lower()]
        th, tw = config["trans"].size
        fh, fw = (184, 144) if size == "S" else (360, 280)
        for key, args in (("trans", (H, W, th, tw)), ("inv_trans", (th, tw, H, W)),
                          ("feat_trans", (fh, fw, H//2, W//2))):
            layer = SeparableResize(*args, cuda_filters=cuda_filters)
            self.add_module(key, layer)
            config[key] = layer
        vit = net.depth_anything.pretrained
        tokens = torch.zeros(1, (th//14) * (tw//14) + 1, vit.embed_dim, device="cuda")
        self.register_buffer("position_encoding", vit.interpolate_pos_encoding(tokens, th, tw))
        vit.interpolate_pos_encoding = lambda x, w, h: self.position_encoding
        ops.bpconvlocal = as_conv

    def forward(self, rgb, z):
        self.tapped.clear()
        depth = self.net({"image": rgb, "sparse_depth": z})[1]
        return (depth, self.tapped[0]) if self.tapped else depth


def samples(path):
    data = json.loads((path / "report.json").read_text(encoding="utf-8"))
    require(data["ok"] and not data["live"] and data["saved_fixtures"], "Need a saved offline suite")
    seen = set()
    for item in data["tests"]:
        if item["id"] != reference.MODEL:
            continue
        folder = (path / item["folder"]).resolve()
        require(item["ok"] and folder.parent == path.resolve(), "Invalid reference frame")
        m = json.loads((folder / "frame.json").read_text(encoding="utf-8"))
        rotation = m["assist_input_rotation_degrees"]
        require(rotation in (0, 180) and rotation == item["orientation"]
                and m["assist_host_model"] == reference.MODEL and m["depth_source"] == "depthor",
                "Reference model or orientation mismatch")
        require(m["tof_mount_degrees"] == 90 and m["fusion_calibration_sha256"] == reference.CALIBRATION
                and m["rectify_map_sha256"] == reference.MAPS[tuple(m["fusion_window_xy_px"])]
                and m["dtof_width"] == m["dtof_height"] == 16, "Unknown camera grid")
        rgb = np.array(Image.open(folder / "rgb.png").convert("RGB")).transpose(2, 0, 1)
        points = reference.sparse_image((folder / "uvzi.bin").read_bytes())
        require(rgb.shape == (3, H, W) and np.count_nonzero(points) == m["fusion_points"] > 0,
                "Invalid reference RGB or ToF")
        # Replay files are in camera coordinates. Both tensors enter the network
        # in model orientation, exactly as in worker.infer and inferDepthor.
        if rotation == 180:
            rgb, points = rgb[:, ::-1, ::-1], points[::-1, ::-1]
        rgb, points = np.ascontiguousarray(rgb), np.ascontiguousarray(points)
        digest = hashlib.sha256(rgb)
        digest.update(points)
        identity = digest.digest()
        if identity in seen:
            continue
        seen.add(identity)
        x = torch.tensor(rgb, device="cuda")[None].float() / 255.
        z = torch.tensor(points, device="cuda")[None, None]
        yield x, z


def export_graph(net, size, example, path, relative, cuda_filters=False):
    # Patch only in this isolated converter, after collecting untouched PyTorch references.
    model = Graph(copy.deepcopy(net), size, relative, cuda_filters).eval()
    names = ["z", "relative_inv"] if relative else ["z"]
    torch.onnx.export(model, example, path, input_names=["rgb", "sparse"], output_names=names,
                      opset_version=17, do_constant_folding=True, dynamo=False)
    onnx.checker.check_model(str(path))


def build(trt, logger, onnx_path, optimization_level=3):
    builder = trt.Builder(logger)
    graph = builder.create_network(0)
    parser = trt.OnnxParser(graph, logger)
    if not parser.parse_from_file(str(onnx_path)):
        raise ValueError([str(parser.get_error(i)) for i in range(parser.num_errors)])
    cfg = builder.create_builder_config()
    cfg.set_memory_pool_limit(trt.MemoryPoolType.WORKSPACE, 2 * 1024**3)
    cfg.clear_flag(trt.BuilderFlag.TF32)
    cfg.builder_optimization_level = optimization_level
    blob = builder.build_serialized_network(graph, cfg)
    require(blob is not None, "TensorRT compilation failed")
    return bytes(blob)


def verify(trt, logger, path, inputs, outputs, relatives):
    runtime = trt.Runtime(logger)
    engine = runtime.deserialize_cuda_engine(path.read_bytes())
    shapes = dict(SHAPES)
    if relatives:
        shapes["relative_inv"] = shapes["z"]
    require(engine and engine.num_io_tensors == len(shapes), "Unexpected engine")
    ctx = engine.create_execution_context()
    queue = torch.cuda.Stream()
    buf = {}
    for name, shape in shapes.items():
        direction = trt.TensorIOMode.OUTPUT if name in ("z", "relative_inv") else trt.TensorIOMode.INPUT
        require(tuple(engine.get_tensor_shape(name)) == shape and engine.get_tensor_dtype(name) == trt.float32
                and engine.get_tensor_mode(name) == direction
                and engine.get_tensor_format(name) == trt.TensorFormat.LINEAR, "Unexpected layout for " + name)
        buf[name] = torch.empty(shape, device="cuda")
        require(ctx.set_tensor_address(name, buf[name].data_ptr()), "Binding failed")
    torch.cuda.synchronize()

    def execute():
        require(ctx.execute_async_v3(queue.cuda_stream), "TensorRT execution failed")
        queue.synchronize()

    stats = []
    for (image, sparse), truth in zip(inputs, outputs):
        with torch.cuda.stream(queue):
            buf["rgb"].copy_(image)
            buf["sparse"].copy_(sparse)
            execute()
        delta = (buf["z"] - truth).abs().cpu().numpy()
        require(np.isfinite(delta).all(), "Non-finite conversion output")
        if relatives:
            qerr = (buf["relative_inv"] - relatives[len(stats)]).abs().max().item()
            require(qerr < .001, "Unexpected relative inverse depth drift")
        def valid(a):
            return (a >= .05) & (a <= 3)
        stats.append(dict(mean_m=float(delta.mean()), max_m=float(delta.max()),
                          p999_m=float(np.percentile(delta, 99.9)),
                          mask_flips=int((valid(buf["z"]) != valid(truth)).sum())))
        if relatives:
            stats[-1]["relative_inv_max"] = qerr
    times = []
    for i in range(70):
        start = time.perf_counter()
        execute()
        if i >= 10:
            times.append((time.perf_counter()-start)*1e3)
    return dict(shapes=shapes, frames=stats, mean_m=max(r["mean_m"] for r in stats),
                max_m=max(r["max_m"] for r in stats), mask_flips=sum(r["mask_flips"] for r in stats),
                compute_ms_p50=float(np.median(times)), compute_ms_p95=float(np.percentile(times, 95)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--size", choices=["L", "S"], required=True)
    ap.add_argument("--relative", action="store_true", help="Also export the internal inverse depth used by the edge-aware variant")
    ap.add_argument("--stabilize-small", action="store_true",
                    help="Near Small only. Limit weak CSPN weights in both reference and export.")
    ap.add_argument("--cuda-filters", action="store_true", help="Freeze antialias filter coefficients on CUDA")
    ap.add_argument("--builder-level", type=int, choices=range(6), default=3,
                    help="TensorRT tactic search level. All numerical acceptance checks remain identical.")
    ap.add_argument("--near-update", type=Path, help="Pinned L_near.pt or S_near.pt, requires --relative")
    ap.add_argument("--runtime", type=Path, default=Path(__file__).resolve().parents[2] / "DepthorRuntime")
    ap.add_argument("--trt-deps", type=Path, required=True)
    ap.add_argument("--replay", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--verify-existing", type=Path, help="Previously pinned local engine and ONNX directory")
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    require(not args.near_update or args.relative, "Near profiles need the relative inverse depth")
    require(not args.stabilize_small or (args.size == "S" and args.near_update),
            "Kernel protection is available only for the Small near update")
    name = args.size + ("Near" if args.near_update else "") + ("Inv" if args.relative else "")
    onnx_path = args.out / (name + ".onnx")
    plan = (args.verify_existing or args.out) / (name + ".engine")
    report = args.out / (name + ".json")
    require(not onnx_path.exists() and not report.exists(), "Use a fresh export directory")
    torch.set_num_threads(4)
    torch.set_grad_enabled(False)
    torch.backends.cuda.matmul.allow_tf32 = False
    torch.backends.cudnn.allow_tf32 = False
    sys.path.insert(0, str(args.trt_deps.resolve()))
    dlls = str((args.trt_deps / "tensorrt_libs").resolve())
    os.environ["PATH"] = dlls + os.pathsep + os.environ["PATH"]
    with os.add_dll_directory(dlls):
        import tensorrt_bindings as trt
        require(trt.__version__ == TRT and torch.cuda.get_device_name() == GPU, "Unsupported build host")
        cfg = json.loads((args.runtime / "runtime.json").read_text(encoding="utf-8"))
        net = load_reference(cfg, args.size)
        if args.near_update:
            updated = apply_near_update(net, args.size, args.near_update)
        if args.stabilize_small:
            stabilize_small(net)
        inputs = list(samples(args.replay))
        require(len(inputs) >= 4, "Need at least four distinct reference frames")
        relatives = []
        hook = tap_relative(net, relatives) if args.relative else None
        refs = [net({"image": x, "sparse_depth": z})[1] for x, z in inputs]
        if hook:
            hook.remove()
            require(len(relatives) == len(inputs), "Missing or repeated relative output")
        export_graph(net, args.size, inputs[0], onnx_path, args.relative, args.cuda_filters)
        graph_hash = sha(onnx_path)
        log = trt.Logger(trt.Logger.WARNING)
        if args.verify_existing:
            pinned = (Path(__file__).resolve().parents[2] / "sensors/Fusion640.h").read_text(encoding="utf8")
            require(graph_hash in pinned and sha(plan) in pinned
                    and graph_hash == sha(args.verify_existing / onnx_path.name), "Re-export differs from pinned graph")
        else:
            require(not plan.exists(), "Plan already exists")
            plan.write_bytes(build(trt, log, onnx_path, args.builder_level))
        info = verify(trt, log, plan, inputs, refs, relatives)
        if args.stabilize_small:
            info["kernel_min_mass"] = SMALL_MIN_MASS
        info["cuda_filters"] = args.cuda_filters
        if not args.verify_existing:
            info["builder_level"] = args.builder_level
        weight = SMALL_WEIGHT if args.size == "S" else reference.IDENTITY["weights_sha256"]
        info.update(engine=sha(plan), graph=graph_hash, checkpoint=weight, size=args.size, trt=TRT, gpu=GPU,
                    precision="fp32", tf32=False, backbone=reference.IDENTITY["backbone_sha256"],
                    relative=args.relative, parameters=sum(p.numel() for p in net.parameters()))
        if args.near_update:
            info.update(update_sha256=NEAR_UPDATES[args.size], updated_parameters=updated,
                        variant="depthor_near_v1")
        print(info)
        require(info["mean_m"] < .00001 and info["max_m"] < .005 and info["mask_flips"] <= len(inputs),
                "FP32 conversion drift outside local qualification limits")
        report.write_text(json.dumps(info, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
