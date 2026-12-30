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


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def data(data_bytes):
    return base64.b64encode(data_bytes).decode("ascii")


def frames(folder):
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
    for archive, files in groups.items():
        if files.keys() != NAMES.keys():
            raise ValueError("Run DCTS_DEPTHOR_COMPARE=1 for all four methods")
        first = files["host_depthor_16_3m"]
        rgb = (first / "rgb.png").read_bytes()
        pts = (first / "uvzi.bin").read_bytes()
        z_list = []
        stats = []
        orientation = read(first / "frame.json")["assist_input_rotation_degrees"]
        for key in NAMES:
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
        orig = read(Path(archive) / "frame.json")
        yield dict(tag=Path(archive).parent.name, rgb=data(rgb), z=z_list, points=points, stats=stats,
                   alignment=m["fusion_alignment"], delta=round(orig["pair_delta_ms"], 2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    payload = dict(names=["RGB", *NAMES.values()], frames=list(frames(args.folder)))
    html = Path(__file__).with_name("viewer.html").read_text(encoding="utf-8")
    serialized = json.dumps(payload, separators=(",", ":")).replace("<", "\\u003c")
    args.output.write_text(html.replace("/*REPLAY_DATA*/null", serialized), encoding="utf-8")
    print(len(payload["frames"]), "frames written to", args.output)
