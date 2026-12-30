"""Local, file-only DEPTHOR worker benchmark. No SDK/session or image window is created."""
import argparse
import json
import os
from pathlib import Path
import secrets
import struct
import subprocess
import sys
import time
import numpy as np
from PIL import Image

WB = Path(__file__).resolve().parents[2]
RUNTIME = WB / "DepthorRuntime"
MODELS = {"torch": "host_depthor_16_3m", "L": "host_depthor_l_trt_16_3m", "S": "host_depthor_s_trt_16_3m",
          "LE": "host_depthor_l_edge_16_3m", "SE": "host_depthor_s_edge_16_3m",
          "LN": "host_depthor_l_near_16_3m", "SN": "host_depthor_s_near_16_3m"}
PREFIX = struct.Struct("<III")
N = 480 * 640


def require(ok, msg):
    if not ok:
        raise ValueError(msg)


def inputs(directory):
    report = json.loads((directory / "report.json").read_text(encoding="utf-8"))
    require(report["ok"] and not report["live"] and not report["synthetic"], "Use an offline archive replay")
    for item in report["tests"]:
        folder = (directory / item["folder"]).resolve()
        require(folder.parent == directory.resolve(), "Unexpected sample path")
        m = json.loads((folder / "frame.json").read_text(encoding="utf-8"))
        m = {k: v for k, v in m.items() if k == "assist_tof_projection_offset_px"
             or not k.startswith(("assist_", "depth_", "valid_", "fusion_size", "fusion_gpu"))}
        m.update(source_transport="cxwl_depth_sdk", assist_experiment="Fusion640", dtof_present=True,
                 rgb_width=480, rgb_height=640, assist_input_rotation_degrees=item["orientation"])
        rgb = np.array(Image.open(folder / "rgb.png").convert("RGB")).transpose(2, 0, 1)
        pts = (folder / "uvzi.bin").read_bytes()
        require(rgb.shape == (3, 640, 480) and len(pts) == 16 * m["fusion_points"], "Invalid fixture")
        yield m, rgb.tobytes(), pts


def response(proc, token, kind):
    size, n, unused = PREFIX.unpack(proc.stdout.read(12))
    require(0 < size <= 65536 and n in (0, 4*N) and unused == 0, "Invalid reply length")
    head = json.loads(proc.stdout.read(size))
    require(head.get("type") == kind and head["token"] == token and head["protocol"] == 1,
            str(head.get("error", "Unexpected reply")))
    body = proc.stdout.read(n)
    require(len(body) == (4*N if kind == "result" else 0), "Truncated depth image")
    return head, body


def runtime_for(label):
    if label == "torch":
        return RUNTIME
    return RUNTIME / ("trt-near" if label in ("LN", "SN") else "trt")


def benchmark(label, data, repeats, dest):
    token = secrets.token_hex(12)
    model = MODELS[label]
    path = runtime_for(label)
    args = ([sys.executable, "-I", "-B", str(WB / "tools/depthor/worker.py")] if label == "torch"
            else [str(path / "DctsFusion640Worker.exe")])
    args.extend(["--rv-assist-worker", str(path), token, model])
    values = []
    start = time.perf_counter()
    with (dest / (label + ".log")).open("xb") as log, subprocess.Popen(
            args, cwd=WB, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)) as proc:
        try:
            ready, _ = response(proc, token, "ready")
            init = time.perf_counter() - start
            require(ready["host_model"] == model and ready["precision"] == "fp32", "Unexpected identity")
            ready.pop("token")
            for i, (m, rgb, pts) in enumerate(data * (repeats + 1)):
                idx = i % len(data)
                meta = dict(m, imaging_scheme=model, assist_host_model=model, frame_id=i+1, tof_sequence=i+1)
                head = json.dumps(dict(protocol=1, type="infer", token=token, host_model=model, metadata=meta,
                                       request=i+1, epoch=meta["generation"]), separators=(",", ":")).encode()
                packet = PREFIX.pack(len(head), len(rgb), len(pts)) + head + rgb + pts
                tick = time.perf_counter()
                proc.stdin.write(packet)
                proc.stdin.flush()
                r, body = response(proc, token, "result")
                ms = (time.perf_counter() - tick) * 1000
                rm = r["metadata"]
                require(r["request"] == i+1 and rm["assist_host_model"] == model and
                        rm["depth_source"] == "depthor" and rm["assist_precision"] == "fp32", "Wrong result")
                result = dest / f"{label}_{idx+1}.f32"
                if i < len(data):
                    result.write_bytes(body)
                else:
                    require(result.read_bytes() == body, "Non-repeatable depth")
                    values.append([float(rm["assist_inference_ms"]), ms])
            proc.stdin.close()
            require(proc.wait(timeout=25) == 0, "Worker exit")
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
    stats = np.percentile(values, [50, 95], axis=0).T
    return dict(ready=ready, launch_to_ready_s=init, frames=len(data), warm_frames=len(values),
                worker_p50_p95_ms=stats[0].tolist(), ipc_p50_p95_ms=stats[1].tolist(), samples=values)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--replay", type=Path, required=True, help="--depthor-offline-test archive report directory")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--repeats", type=int, default=8)
    ap.add_argument("--models", nargs="+", choices=MODELS, default=["torch", "L", "S", "LE", "SE"])
    args = ap.parse_args()
    require(os.environ.get("RV_TEST_OFFLINE_ONLY") == "1", "Set RV_TEST_OFFLINE_ONLY=1")
    data = list(inputs(args.replay))
    require(len(data) >= 2 and 1 <= args.repeats <= 100, "Need multiple samples and 1-100 repeats")
    dest = args.out.resolve()
    dest.mkdir(parents=True)
    summary = {}
    for label in args.models:
        summary[label] = benchmark(label, data, args.repeats, dest)
        print(label, summary[label]["worker_p50_p95_ms"], summary[label]["ipc_p50_p95_ms"], flush=True)
        (dest / "benchmark.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
