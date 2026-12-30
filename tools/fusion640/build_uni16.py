"""Rebuild local UniDepthV2-Small and U+/H plans. Never write to an installed runtime."""
import argparse
import json
import os
from pathlib import Path
import sys
import time

import numpy as np
import onnx
import torch

GPU = "NVIDIA GeForce RTX 3080 Ti"
PRIOR_GRAPH = "50d22cd33e126832793d905788a1efadeb4c9298de72cbfa634d49fdcdbc2dc1"
PRIOR_WEIGHTS = "93705cb3295dd7476b44911b8a55f5215bf74e8d5eccd27cecdb1b338270a648"
HEADS = {
    "Uplus": ("extra01", "c5b49ee0103bfcf14dfe9861b00f906d1c33e132b2b52e3a50a5452a7e7867d1"),
    "H": ("h01", "2e5cdbd253b7167af384e3585a598d2ac084b41c1ff058104209e34f3c5e3533"),
}


class Head(torch.nn.Module):
    def __init__(self, net):
        super().__init__()
        self.net = net

    def forward(self, rgb, mono, geo, local, large=None):
        # Logits, candidate depths and the auxiliary edge classifier are training outputs.
        return self.net(rgb, mono, geo, local, large)[0]


def export_head(name, source, directory):
    from metric16 import model
    from infer16 import inputs

    tag, weights = HEADS[name]
    ck = source/"weights"/tag
    if json.loads((ck/"best.json").read_bytes())["sha"] != weights:
        raise ValueError("Unexpected checkpoint for " + name)
    net = Head(model(ck, "cpu")).eval()
    if net.net.hybrid != (name == "H"):
        raise ValueError("Head branch mismatch")
    with np.load(source/"check_triplet.npz", allow_pickle=False) as d:
        data = inputs(d["rgb"], d["mono_z"], d["uvz"], "cpu", d["fusion_z"])
    batch = data[:4+int(net.net.hybrid)]
    truth = net(*batch)
    graph = directory/(name+".onnx")
    keys = ["rgb", "mono", "geo", "local", "large"][:len(batch)]
    torch.onnx.export(net, batch, graph, dynamo=False, opset_version=17, input_names=keys, output_names=["z"])
    onnx.checker.check_model(str(graph), full_check=True)
    return graph, weights, (dict(zip(keys, batch)), truth)


def compare(engine, inputs, truth):
    ctx = engine.create_execution_context()
    stream = torch.cuda.Stream()
    tensors = {k: v.contiguous().cuda() for k, v in inputs.items()}
    tensors["z"] = torch.empty_like(truth, device="cuda").contiguous()
    if len(tensors) != engine.num_io_tensors:
        raise ValueError("Tensor count")
    for key, tensor in tensors.items():
        if tuple(engine.get_tensor_shape(key)) != tuple(tensor.shape) or not ctx.set_tensor_address(key, tensor.data_ptr()):
            raise ValueError("Binding " + key)
    torch.cuda.synchronize()
    if not ctx.execute_async_v3(stream.cuda_stream):
        raise RuntimeError("Head inference failed")
    stream.synchronize()
    diff = (tensors["z"].cpu()-truth).abs()
    metrics = dict(fp32_abs_mean=diff.mean().item(), fp32_abs_max=diff.max().item())
    if not (metrics["fp32_abs_mean"] < .00001 and metrics["fp32_abs_max"] < .001):
        raise ValueError(metrics)
    return metrics


def build(name, research, directory, trt, logger):
    from metric16 import file_sha

    start = time.perf_counter()
    if name == "Prior":
        graph = Path(__file__).resolve().parents[2]/"UniDepthRuntimeRgb672VgaFP16RTX/unidepthv2-small-rgb672-vga.onnx"
        if file_sha(graph) != PRIOR_GRAPH:
            raise ValueError("Prior graph mismatch")
        weights, reference = PRIOR_WEIGHTS, None
    else:
        graph, weights, reference = export_head(name, research/"output/uni_local16_20261228", directory)
    builder = trt.Builder(logger)
    network = builder.create_network(0)
    parser = trt.OnnxParser(network, logger)
    if not parser.parse_from_file(str(graph)):
        raise RuntimeError([str(parser.get_error(i)) for i in range(parser.num_errors)])
    config = builder.create_builder_config()
    config.set_memory_pool_limit(trt.MemoryPoolType.WORKSPACE, 1536*1024**2)
    config.clear_flag(trt.BuilderFlag.TF32)
    config.builder_optimization_level = 3
    blob = builder.build_serialized_network(network, config)
    if blob is None:
        raise RuntimeError("TensorRT build failed")
    plan = directory/(name+".engine")
    plan.write_bytes(bytes(blob))
    runtime = trt.Runtime(logger)
    engine = runtime.deserialize_cuda_engine(plan.read_bytes())
    io = {}
    for j in range(engine.num_io_tensors):
        k = engine.get_tensor_name(j)
        io[k] = [list(engine.get_tensor_shape(k)), str(engine.get_tensor_dtype(k))]
    meta = dict(checkpoint=weights, graph=file_sha(graph), engine=file_sha(plan), gpu=GPU, trt=trt.__version__,
                io=io, seconds=time.perf_counter()-start)
    if reference:
        meta.update(compare(engine, *reference))
    elif io != {"rgb": [[1, 3, 504, 672], "DataType.UINT8"], "depth": [[1, 1, 480, 640], "DataType.FLOAT"]}:
        raise ValueError("Unexpected prior I/O")
    print(name, meta, flush=True)
    (directory/(name+".json")).write_text(json.dumps(meta, indent=2), encoding="utf8")


def run(source, output):
    if not __debug__:
        raise RuntimeError("Research model integrity checks require Python assertions")
    deps = Path(os.environ.get("TENSORRT_DEPS", source/"output/depthpro2_s_trt_20261123/deps"))
    sys.path[:0] = [str(deps), str(source/"experiments/uni_local16_20261228")]
    libs = deps/"tensorrt_libs"
    os.environ["PATH"] = str(libs)+os.pathsep+os.environ["PATH"]
    with os.add_dll_directory(str(libs)):
        import tensorrt_bindings as trt
        if torch.cuda.get_device_name() != GPU or trt.__version__ != "10.16.1.11":
            raise RuntimeError("This experiment requires an RTX 3080 Ti and TensorRT 10.16.1.11")
        output.mkdir(parents=True, exist_ok=False)
        torch.backends.cudnn.allow_tf32 = False
        torch.set_num_threads(4)
        torch.set_grad_enabled(False)
        logger = trt.Logger(trt.Logger.WARNING)
        for name in ("Prior", "Uplus", "H"):
            build(name, source, output, trt, logger)


if __name__ == "__main__":
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("source", type=Path, help="dToF checkout with the selected checkpoints and parity fixture")
    args.add_argument("output", type=Path, help="New directory for plans, graphs and checksums")
    opts = args.parse_args()
    run(opts.source.resolve(), opts.output.resolve())
