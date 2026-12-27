"""Resample one complete rendered loop for faster rotations at fixed sensor rates.

This is a generated test only. Reuse native views at the new trajectory phase,
regenerate the gyroscope and accelerometer in SI units, preserve timestamps
and quantization. Do not run on user footage.
"""
import argparse
import hashlib
import json
from pathlib import Path

import cv2 as cv
import numpy as np

from check_demo import truth
from check_slam import read_result
from geometry import vec
from slam import run, write_json
from slam_metrics import score, turn_metrics
from slam_vio import Pose
from streams import IMU, Recording, require, rotation


def scaled_imu(samples, factor, origin):
    t = samples["seq"].astype(float)/1720.
    phase = origin+(t-origin)*factor
    h = .5*factor/1720.
    gyro = np.array([vec(truth(x-h)[0].T @ truth(x+h)[0])*1720. for x in phase])
    gyro += [.002, -.003, .0015]
    # Analytic second derivative of the rendered trajectory. Scale the
    # translational acceleration by factor^2, leaving gravity unchanged.
    speed = 2.*np.pi*factor/14.5
    a = np.maximum(0., phase % 16.-1.5)*(2.*np.pi/14.5)
    acc = np.column_stack((.034*(-np.sin(a)+2*np.sin(2*a)),
                           .012*(-4*np.sin(2*a)+4.5*np.sin(3*a)+.5*np.sin(a)), .014*np.cos(a)))*speed**2
    acc[a == 0.] = 0.
    orientation = np.stack([truth(x)[0] for x in phase])
    force = np.einsum("nji,nj->ni", orientation, acc+[0., -9.80665, 0.])
    for name, measured, unit in (("gyro", gyro, np.deg2rad(.00875)), ("acc", force, .000061*9.80665)):
        values = np.rint(measured/unit)
        require(np.abs(values).max() < 32760, "Resampling would clip the IMU")
        samples["raw_"+name] = values
        samples[name] = values*unit
    return float(np.rad2deg(np.linalg.norm(gyro-[.002, -.003, .0015], axis=1).max()))


def synthesize(source, output, factor, blur):
    require(2 <= factor <= 8, "Choose an integer playback factor from 2 to 8")
    with Recording(source) as rec:
        rgb, tof = rec.events["rgb"], rec.events["tof"]
        require(rec.meta["simulated"] and rec.meta["rgb_encoding"] == "jpeg95" and len(rgb) == 480
                and len(tof) == 240 and rec.meta["imu_count"] > 27000 and rec.meta["status"] == "complete"
                and rgb[0].source_ns-80000000000 == tof[0].source_ns-1000000000,
                "Expected one synchronized 16-second generated demo")
        origin = (tof[0].source_ns-1000000000)*1.e-9
        require(.1 < origin < 1.4, "Expected a stationary starting pose")
        output.mkdir(parents=True, exist_ok=False)
        samples = np.fromfile(rec.path/"imu.bin", IMU)
        peak = scaled_imu(samples, factor, origin)
        samples.tofile(output/"imu.bin")
        rows = [json.loads(line) for line in (rec.path/"frames.jsonl").read_bytes().splitlines()]
        for kind in ("rgb", "tof"):
            events = rec.events[kind]
            with (output/(kind+".bin")).open("wb") as stream:
                for i, row in enumerate(r for r in rows if r["stream"] == kind):
                    k = (i*factor) % len(events)
                    data = rec._bytes(kind, events[k])
                    if blur and kind == "rgb":
                        # Approximate a symmetric exposure by three independently
                        # rendered viewpoint samples in the original pixel order.
                        views = [cv.imdecode(np.frombuffer(rec._bytes(kind, events[(k+j)%len(events)]),
                                                          np.uint8), cv.IMREAD_COLOR) for j in (-1, 0, 1)]
                        blurred = cv.addWeighted(cv.addWeighted(views[0], .5, views[2], .5, 0.),
                                                 .5, views[1], .5, 0.)
                        data = cv.imencode(".jpg", blurred, [cv.IMWRITE_JPEG_QUALITY, 95])[1].tobytes()
                    row.update(bytes=len(data), offset=stream.tell())
                    stream.write(data)
        index = b"".join((json.dumps(r, separators=(",", ":"))+"\n").encode() for r in rows)
        (output/"frames.jsonl").write_bytes(index)
        write_json(output/"session.json", dict(rec.meta, index_sha256=hashlib.sha256(index).hexdigest()))
        return dict(peak_gyro_deg_s=peak, factor=factor, origin_s=origin,
                    exposure_sample_span_ms=2000./(factor*30.) if blur else 0.)


def validate(source, output, factor, blur):
    output.mkdir(parents=True, exist_ok=False)
    folder = output/"turns"
    fixture = synthesize(source, folder, factor, blur)
    variant = run(folder, output/"turns-results")
    with Recording(folder) as rec:
        events = rec.events["rgb"]
        times = np.array([e.source_ns-events[0].source_ns for e in events])*1.e-9
    ref = [truth(fixture["origin_s"]+factor*t) for t in times]
    report = dict(fixture=fixture, results={})
    for name, (meta, frames) in read_result(variant, folder).items():
        path = [Pose(rotation(f["orientation_wxyz"]), np.asarray(f["xyz_m"]), f["segment"], f["method"],
                     f["inliers"], f["rms_px"], component=f["component"]) if f["segment"] else None for f in frames]
        trace = {}
        result = score(path, times, ref, trace=trace)
        result.update(loops=meta["loops"], recoveries=meta["relocalizations"],
                      turns=turn_metrics(path, times, ref, trace))
        report["results"][name] = result
        print(name, result["located"], "frames", result["segments"], "segments",
              (result.get("ate_m") or {}).get("rmse"), "m", flush=True)
    write_json(output/"turns.json", report)
    return report


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("source", type=Path)
    cli.add_argument("--output", required=True, type=Path)
    cli.add_argument("--factor", type=int, default=6)
    cli.add_argument("--blur", action="store_true")
    validate(**vars(cli.parse_args()))
