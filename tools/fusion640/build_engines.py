"""Re-export trained fully convolutional Fusion640 weights on a portrait grid, then build local TRT plans."""
from __future__ import annotations
import argparse
from pathlib import Path
import hashlib
import json
import os
import sys
import time

import numpy as np
import onnx
import onnxruntime as ort
import torch

EXPECTED = {
    "S": ("ft48", "20f2321b5a8f965e6547974a3eafdba5a821d6fa89dbeba88dcfb2a21707a877"),
    "M": ("ft96", "f5abad997bb0a98921579832d601831dde966019bd15ba44f4ff5fbc338e172d"),
    "L": ("ft144", "86fc60aa34a573b28ba3fb22a7f86face17eb7f34bb926f03a19322d5ab61437"),
}
GPU = "NVIDIA GeForce RTX 3080 Ti"
SHAPES = {"rgb": (1, 3, 640, 480), "geo": (1, 16, 160, 120), "residual": (1, 4, 320, 240)}


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify_original_projection(root):
    # Only verify the September example math. No September coefficients in the SDK deployment.
    text = (root / "docs/RGB_dToF标定参数与投影接入说明_20260920.md").read_text(encoding="utf-8")
    source = text.split("PARAMS = ", 1)[1].split("def project_tof", 1)[0]
    import ast
    params = ast.literal_eval(source.strip())
    import cv2
    out = []
    for w, h, expected in [(16, 16, (1103.469765, 644.794915, .597733804)),
                           (48, 32, (1118.322872, 670.992420, .599082619))]:
        ray = np.array([.5 / (.75*w) + .5/40, .5/h + 1.5/40, 1.])
        pos = np.asarray(params["R"]) @ np.asarray(params["M"]) @ (.6 * ray / np.linalg.norm(ray)) + params["t_m"]
        uv = cv2.projectPoints(pos, np.zeros(3), np.zeros(3), np.asarray(params["K"]), np.asarray(params["D"]))[0].ravel()
        got = [*uv, pos[-1]]
        np.testing.assert_allclose(got, expected, rtol=0, atol=1e-6)
        out.append(got)
    return out


def run(root, dest):
    root = root.resolve()
    src = root / "experiments/fusion640_20261227"
    runs = root / "output/fusion640_20261227"
    pkg = runs / "fusion640_kit"
    catalog = json.loads((pkg / "catalog.json").read_text(encoding="utf-8"))["onnx"]
    sys.path.insert(0, str(src))
    deps = Path(os.environ.get("TENSORRT_DEPS", root / "output/depthpro2_s_trt_20261123/deps"))
    sys.path.insert(0, str(deps))
    lib = deps / "tensorrt_libs"
    handles = [os.add_dll_directory(str(lib))]
    os.environ["PATH"] = str(lib) + os.pathsep + os.environ["PATH"]
    import tensorrt_bindings as trt
    import robotnets
    if torch.cuda.get_device_name() != GPU or trt.__version__ != "10.16.1.11":
        raise RuntimeError("The workbench profile only targets the verified 3080 Ti and TensorRT 10.16.1.11")
    torch.set_num_threads(5)
    torch.set_grad_enabled(False)
    torch.manual_seed(281226)
    checks = verify_original_projection(root)
    print("September numeric checks", checks, flush=True)
    dest.mkdir(parents=True, exist_ok=False)
    logger = trt.Logger(trt.Logger.WARNING)
    result = {}
    for name, (origin, expected) in EXPECTED.items():
        start = time.perf_counter()
        print("Building", name, flush=True)
        ck = runs / "runs" / origin / "best.pt"
        old = catalog[name]
        manifest = json.loads((runs / "models" / origin / "manifest.json").read_text(encoding="utf8"))
        assert old["origin"] == origin
        assert expected == old["sha256_checkpoint"] == digest(ck) == manifest["checkpoint"]["sha"]
        assert digest(pkg / old["file"]) == old["sha256"]
        run_code = json.loads((runs / "runs" / origin / "config.json").read_text(encoding="utf8"))["code"]
        for filename in ("nets.py", "robotnets.py"):
            assert run_code[filename] == digest(src / filename)
        net, state = robotnets.load(ck)
        assert state["arch"] == manifest["profile"]["arch"]
        inputs = {k: torch.rand(s) for k, s in SHAPES.items() if k != "residual"}
        target = dest / (name + ".onnx")
        torch.onnx.export(net, tuple(inputs.values()), target, opset_version=17, do_constant_folding=True,
                          input_names=list(inputs), output_names=["residual"], dynamo=False)
        onnx.checker.check_model(str(target), full_check=True)
        opts = ort.SessionOptions()
        opts.intra_op_num_threads = 5
        ortnet = ort.InferenceSession(str(target), sess_options=opts, providers=["CPUExecutionProvider"])
        truth = net(**inputs).numpy()
        oth = ortnet.run(None, {k: v.numpy() for k, v in inputs.items()})[0]
        assert oth.shape == truth.shape == SHAPES["residual"]
        np.testing.assert_allclose(oth, truth, atol=1e-4, rtol=0)
        err_ort = float(np.max(np.abs(oth - truth)))
        # Compare a common interior with the original landscape graph. Both crops are aligned to stride 16.
        wide = ort.InferenceSession(str(pkg / old["file"]), sess_options=opts, providers=["CPUExecutionProvider"])
        wide_input = {k: torch.nn.functional.pad(v[:, :, 160//s:480//s, :], (80//s, 80//s)).numpy()
                      for (k, v), s in zip(inputs.items(), (1, 4))}
        wide_result = wide.run(None, wide_input)[0]
        delta = np.abs(wide_result[:, :, 72:88, 112:208] - oth[:, :, 152:168, 72:168])
        # The receptive field can reach the differently padded boundary. Check each full grid against
        # its own PyTorch result and compare every frozen parameter. Report center drift separately.
        other = net(**{k: torch.from_numpy(v) for k,v in wide_input.items()}).numpy()
        np.testing.assert_allclose(wide_result, other, atol=1e-4, rtol=0)
        assert max(np.abs(wide_result-other).mean(), np.abs(oth-truth).mean()) < 5e-6
        def parameters(model):
            return {v.name: hashlib.sha256(onnx.numpy_helper.to_array(v).tobytes()).hexdigest()
                    for v in onnx.load(str(model)).graph.initializer}
        assert parameters(target) == parameters(pkg / old["file"]) and np.isfinite(delta).all()
        b = trt.Builder(logger)
        graph = b.create_network(0)
        parser = trt.OnnxParser(graph, logger)
        if not parser.parse_from_file(str(target)):
            raise RuntimeError([str(parser.get_error(i)) for i in range(parser.num_errors)])
        config = b.create_builder_config()
        config.set_memory_pool_limit(trt.MemoryPoolType.WORKSPACE, 1024*1024**2)
        config.profiling_verbosity = trt.ProfilingVerbosity.DETAILED
        config.clear_flag(trt.BuilderFlag.TF32)
        # Use strict FP32. A few mixed-depth edges shift substantially in FP16.
        config.builder_optimization_level = 3
        blob = b.build_serialized_network(graph, config)
        if blob is None:
            raise ValueError("TensorRT build")
        output = dest / (name + ".engine")
        output.write_bytes(bytes(blob))
        runtime = trt.Runtime(logger)
        engine = runtime.deserialize_cuda_engine(output.read_bytes())
        assert engine.num_io_tensors == 3
        ctx = engine.create_execution_context()
        stream = torch.cuda.Stream()
        device = {k: v.cuda() for k, v in inputs.items()}
        device["residual"] = torch.empty_like(torch.from_numpy(truth), device="cuda")
        torch.cuda.synchronize()
        for k, shape in SHAPES.items():
            assert tuple(engine.get_tensor_shape(k)) == shape and engine.get_tensor_dtype(k) == trt.float32
            assert ctx.set_tensor_address(k, device[k].data_ptr())
        times = []
        for i in range(65):
            t = time.perf_counter()
            assert ctx.execute_async_v3(stream.cuda_stream)
            stream.synchronize()
            times.append((time.perf_counter()-t)*1000)
        diff = np.abs(device["residual"].cpu().numpy() - truth)
        assert np.isfinite(diff).all() and np.mean(diff) < 1.e-5 and np.max(diff) < 1.e-3
        result[name] = dict(origin=origin, checkpoint=expected, graph=digest(target), engine=digest(output),
                            source_graph=old["sha256"], inputs=SHAPES, gpu=GPU, trt=trt.__version__,
                            ort_max=err_ort, original_ort_max=float(np.max(np.abs(wide_result - other))), original_shared_max=float(np.max(delta)),
                            fp32_abs_mean=float(np.mean(diff)), fp32_abs_max=float(np.max(diff)),
                            elapsed=time.perf_counter()-start, p50_ms=float(np.median(times[15:])),
                            p95_ms=float(np.percentile(times[15:], 95)))
        print(json.dumps(result[name]), flush=True)
        (dest / (name + ".json")).write_text(json.dumps(result[name], indent=2), encoding="utf8")
        del ctx, engine, runtime, blob, graph, parser, config, b
    (dest / "engines.json").write_text(json.dumps(result, indent=2), encoding="utf8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    run(args.source, args.output.resolve())
