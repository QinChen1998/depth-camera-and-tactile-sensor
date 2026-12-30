"""Inspect a DEPTHOR sequence and optionally extract one frame for replay_trt.ps1."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import statistics

W, H = 480, 640
RGB, NATIVE, XYZ, Z = 3 * W * H, 256 * 4, 256 * 12, W * H * 4


def require(value, message):
    if not value:
        raise ValueError(message)


def read_manifest(folder):
    path = folder / "recording.json"
    require(path.stat().st_size <= 2_000_000, "oversize manifest")
    manifest = json.loads(path.read_text(encoding="utf8"))
    require(manifest.get("schema") == 1 and manifest.get("kind") == "depthor_sequence", "wrong format")
    require(manifest["complete"] and 0 <= manifest["frames"] <= 401, "incomplete recording")
    return manifest


def packets(folder, manifest):
    """File paths and geometry are fixed. Never resolve paths supplied by a recording."""
    last_id = last_time = last_tof = -1
    with (folder / "frames.bin").open("rb") as frames, (folder / "frames.jsonl").open("rb") as index:
        for i in range(manifest["frames"]):
            line = index.readline(262145)
            require(line.endswith(b"\n") and len(line) <= 262144, f"bad index at {i}")
            entry = json.loads(line)
            m = entry["metadata"]
            require(m["depth_source"] == "depthor" and m["depth_unit"] == "camera-Z_m_float32"
                    and (m["width"], m["height"], m["dtof_width"], m["dtof_height"]) == (W, H, 16, 16)
                    and m["sdk_mode"] == 5 and m["sensor_mode"] == 5 and m["tof_mount_degrees"] == 90
                    and all(m.get(k) == v for k, v in manifest["session"].items()), f"changed input at {i}")
            flags = m.get("tof_warning_flags")
            require(type(flags) is int and not flags & ~(0x08 | 0x10 | 0x20), f"bad ToF warning at {i}")
            fid, seq = m["frame_id"], m["tof_sequence"]
            require(fid > last_id and seq >= last_tof and 0 <= entry["elapsed_us"] <= 10_000_000
                    and entry["elapsed_us"] >= last_time, f"bad ordering at {i}")
            if i:
                # A writer drop may omit the first use of a measurement.
                if seq == last_tof or not manifest["dropped_frames"]:
                    require(m["tof_reused"] == (seq == last_tof), f"bad reuse at {i}")
            last_id, last_tof, last_time = fid, seq, entry["elapsed_us"]
            if m["source_protocol"] == "SYN1":
                s = m["sync"]
                require(not m["tof_reused"] and s["rgb_sequence"] == fid and s["tof_sequence"] == seq
                        and m["rgb_timestamp_ns"] == s["rgb_ns"] and m["tof_timestamp_ns"] == s["tof_ns"]
                        and abs(s["tof_ns"]-s["rgb_ns"]) <= s["span_ns"] <= s["bound_ns"] < 5_000_000
                        and type(s.get("warning")) is int and s["warning"] == flags, f"bad sync group at {i}")
            else:
                require(m["source_protocol"] == "HDA1", f"unknown pairing at {i}")
            require(abs((m["tof_timestamp_ns"] - m["rgb_timestamp_ns"]) / 1e6 - m["pair_delta_ms"]) < .001,
                    f"bad clock at {i}")
            count = m["fusion_points"]
            require(isinstance(count, int) and 0 <= count <= 256, f"bad point count at {i}")
            length = RGB + NATIVE + XYZ + count * 16 + Z
            require(entry["offset"] == frames.tell() and entry["bytes"] == length, f"bad offset at {i}")
            data = frames.read(length)
            require(len(data) == length and hashlib.sha256(data).hexdigest() == entry["sha256"], f"corrupt frame {i}")
            yield entry, data
        require(frames.tell() == manifest["bytes"] and not frames.read(1) and not index.read(1), "extra or missing data")


def extract(out, record):
    from PIL import Image
    entry, data = record
    info = entry["metadata"].copy()
    require(info["fusion_points"] > 0, "select a frame with at least one usable projected point")
    out.mkdir(parents=True, exist_ok=False)
    rgb = data[:RGB]
    data = data[RGB:]
    info.update(camera_file="camera_0001.png", depth_file="depth_0001.f32", camera_saved=True,
                sequence_elapsed_us=entry["elapsed_us"])
    Image.frombytes("RGB", (W, H), rgb).save(out / info["camera_file"])
    h = lambda b: hashlib.sha256(b).hexdigest()
    hashes = {"schema": 1, "rgb": "rectified_RGB888_before_model_rotation",
              "camera_rgb_sha256": h(rgb), "depth_sha256": h(data[-Z:])}
    for name, block in (("native.bin", data[:NATIVE]), ("xyz.f32", data[NATIVE:NATIVE+XYZ]),
                        ("uvzi.bin", data[NATIVE+XYZ:-Z])):
        hashes[name] = h(block)
        (out / name).write_bytes(block)
    (out / info["depth_file"]).write_bytes(data[-Z:])
    info["depthor_replay"] = hashes
    (out / "metadata_0001.json").write_text(json.dumps(info, ensure_ascii=False, indent=2), encoding="utf8")


def inspect(folder, frame=None, out=None):
    manifest = read_manifest(folder)
    selected, ms, deltas = None, [], []
    reuse = 0
    for i, (entry, data) in enumerate(packets(folder, manifest)):
        if i == frame:
            selected = entry, data
        ms.append(entry["elapsed_us"] / 1000)
        m = entry["metadata"]
        reuse += int(m["tof_reused"])
        deltas.append(abs(m["pair_delta_ms"]))
    if out:
        require(selected is not None, "frame number outside recording")
        extract(out, selected)
    events = manifest.get("events", [])
    tof = [x for x in events if x.get("type") == "tof"]
    delta = lambda field: (tof[-1][field] - tof[0][field] if len(tof) >= 2
                           and all(isinstance(e.get(field), int) for e in (tof[0], tof[-1])) else None)
    return dict(frames=len(ms), protocol=manifest["session"]["source_protocol"],
                model=manifest["session"]["assist_host_model"], writer_dropped=manifest["dropped_frames"],
                abs_delta_median_ms=statistics.median(deltas) if deltas else None,
                max_gap_ms=max((b-a for a, b in zip(ms, ms[1:])), default=None), reused=reuse,
                tof_warnings=dict(Counter(str(e["warning"]) for e in tof if e.get("warning"))),
                rejected_increase=delta("rejected"), host_dropped_increase=delta("host_dropped"),
                gaps=[e for e in events if e["type"] in ("depth_cleared", "expiry")],
                event_overflow=manifest["events_lost"], recording_error=manifest["error"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--frame", type=int, help="zero-based frame number to extract")
    parser.add_argument("--out", type=Path, help="new destination for the replayable snapshot")
    args = parser.parse_args()
    if (args.frame is None) != (args.out is None):
        parser.error("provide --frame and --out together")
    print(json.dumps(inspect(args.folder, args.frame, args.out), ensure_ascii=False, indent=2))
