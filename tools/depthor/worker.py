"""Normal workbench only. File-backed DEPTHOR FP32 worker for the calibrated portrait grid."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import sys
import time
import types

W, H = 480, 640
MODEL = "host_depthor_16_3m"
BACKEND = "pytorch-cuda-fp32"
GRID = "fusion640_sdk_xyz_portrait_v1"
WEIGHTS = "train_depthor_08-Mar_02-nodebs16-tep50-c2f1675d-2133-4f35-9a64-ce960b42ab73_best.pt.pt"
BACKBONE = "depth_anything_v2_vits.pth"
IDENTITY = dict(host_model=MODEL, precision="fp32", conversion=GRID, adapter="depthor_zju_l_portrait",
                weights_sha256="6ff0479808cdf021355935f6bd3961bb5cbdf9e3c23d744eea8b94c522c4d0a9",
                backbone_sha256="715fade13be8f229f8a70cc02066f656f2423a59effd0579197bbf57860e1378")
SOURCES = {
    "src/models/depthor.py": "c26490a888761a920851cc45bab19d88a7e106176ad5cd0ff40560b898148fc1",
    "src/models/refine.py": "5085bad437278475bc0dd2ccea155f6ab658f7d7022c9cf08b131a11be6959e6",
    "src/models/encoder.py": "0aefe79a24d0d7ee02688dd332e8ec4fabf79b40ff7b164a630f16646c08d751",
    "src/models/decoder.py": "3c1b9027046a96d7ee3c1d06c33dcbf8ee90a73b54595df3a453793d94c679b2",
    "src/utils/set_mde.py": "f0206168c27dd540488ff6dec8a10b2c8021c18d15b8c4ad96405a67a67997e8",
}
CALIBRATION = "4ebfc478880c7ee1430d48ec191912850f543f2f2a3eac2c2b8c8aec6a1ac9dc"
MAPS = {
    (0, 0): "a943250624059120f85fe8520b7f2eacc62418850b8252af958f96f12115bab4",
    (-88, 24): "847e2bec82e2cdfa2b05a65eb976479e6600e4d9dd9f6b5b5897adbccd305b57",
}
PREFIX = struct.Struct("<III")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sha(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def local_conv(x, kernel):
    """Inference-only BpOps operator, one depth channel, zero padding, per-pixel weights."""
    from torch.nn.functional import unfold
    size = math.isqrt(kernel.size(1))
    require(x.size(1) == 1 and size in (3, 5, 7) and size ** 2 == kernel.size(1)
            and x.shape[2:] == kernel.shape[2:], "Invalid CSPN kernel")
    values = unfold(x, size, padding=size // 2).view_as(kernel)
    return (values * kernel).sum(dim=1, keepdim=True).contiguous()


def check_runtime(cfg):
    src = Path(cfg["source"])
    require(cfg["schema"] == 1 and cfg["identity"] == IDENTITY and cfg["backend"] == BACKEND
            and cfg["worker_sha256"] == sha(__file__) and Path(cfg["python"]).samefile(sys.executable),
            "Runtime changed. Prepare the DEPTHOR runtime again.")
    for name, digest in SOURCES.items():
        require(sha(src / name) == digest, "Unexpected external source: " + name)
    for key, filename in (("weights", WEIGHTS), ("backbone", BACKBONE)):
        path = src / "checkpoints" / filename
        require(path.samefile(cfg[key]) and sha(path) == IDENTITY[key + "_sha256"], "Invalid " + key)
    os.environ.update(DEPTHOR_CHECKPOINT_DIR=str(src / "checkpoints"),
                      HF_HUB_OFFLINE="1", TORCH_FORCE_WEIGHTS_ONLY_LOAD="1")
    if cfg["dependencies"]:
        require(Path(cfg["dependencies"]).is_dir(), "Local dependency folder missing")
        sys.path.insert(0, cfg["dependencies"])
    sys.path.insert(0, str(src))


def load(cfg):
    check_runtime(cfg)
    import torch
    from torchvision.transforms import Resize
    require(torch.cuda.is_available(), "DEPTHOR needs CUDA PyTorch")
    torch.backends.cuda.matmul.allow_tf32 = False
    torch.backends.cudnn.allow_tf32 = False
    bp = types.ModuleType("BpOps")
    bp.Conv2dLocal_F = local_conv
    sys.modules["BpOps"] = bp
    from src.models.depthor import Depthor, transforms_cfg
    # Adapt the three transforms to upright H x W in this process only.
    transforms = transforms_cfg["zju_l"]
    for key, size in (("trans", (630, 490)), ("feat_trans", (320, 240)), ("inv_trans", (640, 480))):
        require(tuple(transforms[key].transforms[0].size) == size[::-1], "Unknown DEPTHOR transform")
        transforms[key] = Resize(size)
    net = Depthor(n_bins=256, min_val=.001, max_val=10, norm="linear")
    net.load_state_dict(torch.load(cfg["weights"], map_location="cpu", weights_only=True), strict=True)
    net.to("cuda").eval().requires_grad_(False)
    net.set_extra_param(device="cuda")
    # Compile/allocate before announcing readiness so the first pair has its full time budget.
    import numpy as np
    sparse = np.zeros((H, W), dtype=np.float32)
    sparse[20::40, 15::30] = 1.
    infer(net, np.zeros((3, H, W), dtype=np.uint8), sparse, 0)
    return net


def infer(net, rgb, sparse, rotation):
    import numpy as np
    import torch
    require(rotation in (0, 180), "Unexpected input rotation")
    if rotation == 180:
        rgb, sparse = rgb[:, ::-1, ::-1], sparse[::-1, ::-1]
    with torch.inference_mode():
        image = torch.tensor(np.ascontiguousarray(rgb), device="cuda")[None].float() / 255.
        depth = torch.tensor(np.ascontiguousarray(sparse), device="cuda")[None, None]
        _, result = net({"image": image, "sparse_depth": depth})
        require(result.shape == (1, 1, H, W) and result.dtype == torch.float32, "Wrong output shape or precision")
        z = result[0, 0].cpu().numpy()
    require(np.isfinite(z).all(), "Non-finite DEPTHOR output")
    if rotation == 180:
        z = z[::-1, ::-1]
    return np.ascontiguousarray(np.where((z >= .05) & (z <= 3.), z, 0.), dtype="<f4")


def sparse_image(data):
    """C++ project() already performed the 90 degree extrinsic and the nearest-Z test."""
    import numpy as np
    pts = np.frombuffer(data, dtype=[("uvz", "<f4", 3), ("index", "<u4")])
    u, v, z = pts["uvz"].T
    require(len(pts) <= 256 and np.isfinite(pts["uvz"]).all() and (pts["index"] < 256).all()
            and np.unique(pts["index"]).size == len(pts)
            and ((u >= 0) & (u < W - .5) & (v >= 0) & (v < H - .5) & (z > .015) & (z <= 4)).all(),
            "Invalid projected ToF points")
    col, row = (np.floor(a + .5).astype(np.int32) for a in (u, v))
    require(np.unique(row * W + col).size == len(pts), "Multiple Z values in a projected pixel")
    sparse = np.zeros((H, W), dtype=np.float32)
    sparse[row, col] = z
    return sparse


def valid_warnings(m):
    flags = m.get("tof_warning_flags")
    if type(flags) is not int or flags & ~(0x08 | 0x10 | 0x20):
        return False
    if m.get("source_protocol") != "SYN1":
        return True
    sync = m.get("sync")
    return isinstance(sync, dict) and type(sync.get("warning")) is int and sync["warning"] == flags


def read_request(stream, token):
    prefix = stream.read(PREFIX.size)
    if not prefix:
        return None
    n, pixels, count = PREFIX.unpack(prefix)
    require(0 < n <= 65536 and pixels == 3 * W * H and count <= 256 * 16 and count % 16 == 0,
            "Invalid packet size")
    request = json.loads(stream.read(n))
    m = request["metadata"]
    require(request["protocol"] == 1 and request["type"] == "infer" and request["token"] == token
            and request["host_model"] == m["imaging_scheme"] == m["assist_host_model"] == MODEL
            and request["request"] > 0 and request["epoch"] == m["generation"] > 0
            and m["frame_id"] > 0 and m["tof_sequence"] > 0 and m["fusion_points"] == count // 16,
            "DEPTHOR request identity mismatch")
    window = tuple(m["fusion_window_xy_px"])
    require(m["source_transport"] == "cxwl_depth_sdk" and m["source_protocol"] in ("HDA1", "SYN1")
            and m["assist_experiment"] == "Fusion640" and m["dtof_present"] is True
            and m["dtof_width"] == m["dtof_height"] == 16 and m["tof_mount_degrees"] == 90
            and m["sensor_mode"] == m["sdk_mode"] == 5 and m["source_candidate_mode"] == 32
            and m["dtof_fov_correction"] == 6 and valid_warnings(m)
            and m["fusion_calibration_sha256"] == CALIBRATION and window in MAPS
            and m["rectify_map_sha256"] == MAPS[window] and m["assist_input_rotation_degrees"] in (0, 180)
            and (m["source_rgb_width"], m["source_rgb_height"]) == (2304, 1296)
            and (m["rgb_width"], m["rgb_height"]) == (W, H), "Invalid calibrated portrait input")
    rgb, anchors = stream.read(pixels), stream.read(count)
    require(len(rgb) == pixels and len(anchors) == count, "Incomplete DEPTHOR input")
    return request, rgb, anchors


def predict(net, request, pixels, anchors):
    import numpy as np
    import torch
    start = time.perf_counter()
    m = request["metadata"].copy()
    rgb = np.frombuffer(pixels, dtype=np.uint8).reshape(3, H, W)
    sparse = sparse_image(anchors)
    # No current anchors means no metric output, even when the network could hallucinate one.
    z = infer(net, rgb, sparse, m["assist_input_rotation_degrees"]) if anchors else sparse
    elapsed = (time.perf_counter() - start) * 1000
    x, y = m["fusion_window_xy_px"]
    f = 260. * 480. / 324. * 480. / 360.
    m.update({"assist_" + k: v for k, v in IDENTITY.items()})
    m.update(assist_backend=BACKEND, assist_execution_device=BACKEND, assist_output_grid=GRID,
             assist_output_restored_to_calibrated_grid=True, assist_input_orientation_checked=True,
             depth_K=[f, f, 239.5 - x, 319.5 - y], width=W, height=H, depth_stride=W * 4,
             depth_unit="camera-Z_m_float32", depth_location="host", depth_source="depthor",
             depth_method=IDENTITY["adapter"], valid_z_m=[.05, 3], fusion_gpu=torch.cuda.get_device_name(),
             fusion_size="DEPTHOR", assist_inference_ms=elapsed, assist_torch_version=str(torch.__version__),
             assist_output_policy="dense_with_frame_anchors",
             assist_fusion=dict(fusion_mode=IDENTITY["adapter"], native_points=m["fusion_points"],
                                dtof_corrected=bool(anchors), valid_pixels=int(np.count_nonzero(z)), invalid_value_m=0))
    return m, z.tobytes()


def serve(root, token, model):
    out = sys.stdout.buffer
    sys.stdout = sys.stderr  # Imported research code can print diagnostics.

    def send(kind, data, body=b""):
        head = json.dumps(dict(protocol=1, type=kind, token=token, **data),
                          separators=(",", ":"), allow_nan=False).encode("utf-8")
        require(0 < len(head) <= 65536, "Oversized DEPTHOR response")
        out.write(PREFIX.pack(len(head), len(body), 0))
        out.write(head)
        out.write(body)
        out.flush()

    try:
        require(model == MODEL and token, "Invalid DEPTHOR launch")
        cfg = json.loads((Path(root) / "runtime.json").read_text(encoding="utf-8"))
        net = load(cfg)
        import torch
        send("ready", dict(**IDENTITY, model_loading=dict(provider="PyTorch", device=BACKEND,
                                                         torch_version=str(torch.__version__))))
        while True:
            packet = read_request(sys.stdin.buffer, token)
            if packet is None:
                return 0
            req, pixels, anchors = packet
            meta, depth = predict(net, req, pixels, anchors)
            send("result", dict(request=req["request"], epoch=req["epoch"], metadata=meta), depth)
    except Exception as exc:
        send("fatal", {"error": f"DEPTHOR: {type(exc).__name__}: {str(exc)[:700]}"})
        return 2


def prepare():
    parser = argparse.ArgumentParser(description="Verify a local model and configure a normal workbench checkout")
    parser.add_argument("--prepare", type=Path, required=True, metavar="DEPTHOR_SOURCE")
    parser.add_argument("--dependencies", type=Path, help="Optional local packages, e.g. timm")
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2] / "DepthorRuntime")
    args = parser.parse_args()
    src = args.prepare.resolve(strict=True)
    cfg = dict(schema=1, backend=BACKEND, identity=IDENTITY, python=sys.executable,
               worker_sha256=sha(__file__), source=str(src), weights=str(src / "checkpoints" / WEIGHTS),
               backbone=str(src / "checkpoints" / BACKBONE),
               dependencies=str(args.dependencies.resolve(strict=True)) if args.dependencies else "")
    load(cfg)
    import torch
    cfg.update(torch_version=str(torch.__version__), gpu=torch.cuda.get_device_name())
    root = args.root.resolve()
    root.mkdir(exist_ok=True, parents=True)
    pending = root / "runtime.json.tmp"
    with pending.open("x", encoding="utf-8") as f:
        json.dump(cfg, f, ensure_ascii=False, indent=2)
    pending.replace(root / "runtime.json")
    print(f"DEPTHOR loaded on {cfg['gpu']} / {cfg['torch_version']} / FP32. Manifest written in {root}")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--rv-assist-worker"]:
        sys.exit(serve(*sys.argv[2:]))
    prepare()
