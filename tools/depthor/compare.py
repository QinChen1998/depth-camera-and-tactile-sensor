"""Generate a local, self-contained depth inspector from saved workbench replays."""
from pathlib import Path
import argparse
import base64
import io
import json
import numpy as np
from PIL import Image


NAMES = {"host_depthor_16_3m": "DEPTHOR", "host_fusion640_l_3m": "Fusion640 Large",
         "host_uni16_uplus_3m": "UniDepth U+", "host_uni16_h_3m": "UniDepth H"}

TRT = {"host_depthor_l_trt_16_3m": "Large", "host_depthor_l_edge_16_3m": "Large · 边界约束",
       "host_depthor_s_trt_16_3m": "Small", "host_depthor_s_edge_16_3m": "Small · 边界约束"}


NEAR = {"host_depthor_l_edge_16_3m": "Large · 边界约束", "host_depthor_l_near_16_3m": "Large · 近物增强",
        "host_depthor_s_edge_16_3m": "Small · 边界约束", "host_depthor_s_near_16_3m": "Small · 近物增强",
        "host_depthor_l_trt_16_3m": "Large · 原版", "host_depthor_s_trt_16_3m": "Small · 原版"}


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def data(data_bytes):
    return base64.b64encode(data_bytes).decode("ascii")


def frames(folder, names=NAMES):
    report = read(folder / "report.json")
    if not report["ok"] or report["live"] or report["synthetic"] or not report["saved_fixtures"]:
        raise ValueError("Needs saved file-only archive replay")
    groups = {}
    for run in report["tests"]:
        files = groups.setdefault(run["archive"], {})
        model = run["id"]
        if model in files or not run["ok"] or run["orientation"] not in (0, 180):
            raise ValueError("Unexpected replay")
        files[model] = folder / run["folder"]
    if not groups:
        raise ValueError("Empty replay")
    for archive, files in groups.items():
        if files.keys() != names.keys():
            raise ValueError("Expected every method for the selected comparison")
        first = files[next(iter(names))]
        rgb = (first / "rgb.png").read_bytes()
        pts = (first / "uvzi.bin").read_bytes()
        z_list = []
        stats = []
        orientation = read(first / "frame.json")["assist_input_rotation_degrees"]
        for key in names:
            sub = files[key]
            m = read(sub / "frame.json")
            if (m["assist_host_model"] != key or m["valid_z_m"] != [.05, 3]
                    or m["assist_input_rotation_degrees"] != orientation
                    or m["depth_unit"] != "camera-Z_m_float32" or (m["width"], m["height"]) != (480, 640)
                    or (sub / "rgb.png").read_bytes() != rgb or (sub / "uvzi.bin").read_bytes() != pts):
                raise ValueError("Inputs or geometry differ")
            z = np.fromfile(sub / "depth.f32", "<f4").reshape(640, 480)
            if not np.all((z == 0) | ((z >= .05) & (z <= 3))):
                raise ValueError("Invalid metric depth")
            stats.append([round(m["assist_inference_ms"], 1), round(100 * np.count_nonzero(z) / z.size, 2)])
            # Lossless millimetre readout in red and green. Original float32 remains in depth.f32.
            mm = np.rint(z * 1000).astype(np.uint16)
            raw = np.stack((mm >> 8, mm & 255, np.zeros_like(mm)), axis=2).astype("u1")
            stream = io.BytesIO()
            Image.fromarray(raw).save(stream, format="PNG")
            z_list.append(data(stream.getvalue()))
        anchors = np.frombuffer(pts, dtype=[("uvz", "<f4", 3), ("index", "<u4")])["uvz"]
        points = [[round(float(x), 2), round(float(y), 2), round(float(d) * 1000)] for x, y, d in anchors]
        original = Path(archive) / "frame.json"
        tag = Path(archive).parent.name
        if not original.is_file():
            captures = list(Path(archive).glob("metadata_*.json"))
            if len(captures) != 1:
                raise ValueError("Missing original capture metadata")
            original, tag = captures[0], Path(archive).name
        orig = read(original)
        delta = None if orig.get("test_fixture") else round(orig["pair_delta_ms"], 2)
        yield dict(tag=tag, rgb=data(rgb), z=z_list, points=points, stats=stats,
                   alignment=m["fusion_alignment"], delta=delta)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    methods = {item["id"] for item in read(args.folder / "report.json")["tests"]}
    names = NEAR if methods == NEAR.keys() else TRT if methods == TRT.keys() else NAMES
    payload = dict(names=["RGB", *names.values()], frames=list(frames(args.folder, names)), trt=names is TRT, near=names is NEAR)
    html = Path(__file__).with_name("viewer.html").read_text(encoding="utf-8")
    serialized = json.dumps(payload, separators=(",", ":")).replace("<", "\\u003c")
    with args.output.open("x", encoding="utf-8") as stream:
        stream.write(html.replace("/*REPLAY_DATA*/null", serialized))
    print(len(payload["frames"]), "frames written to", args.output)
