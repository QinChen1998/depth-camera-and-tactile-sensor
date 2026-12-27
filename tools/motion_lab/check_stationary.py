"""Recheck stationary motion logs from the workbench without opening a device."""
import argparse
import json
import math
from pathlib import Path

import numpy as np
from rig_fit import stationary
from streams import IMU, Recording, require, saturated_samples


def distribution(values):
    values = np.asarray(values, dtype=float)
    if not values.size:
        return None
    return dict(zip(("min", "median", "p95", "max"), np.percentile(values, [0, 50, 95, 100]).tolist()))


def check_samples(raw, caps):
    """Raw chip axes only. Keep gap and timing failures visible, without interpolation."""
    require(raw.ndim == 1 and len(raw) >= 2 and raw.dtype == IMU, "Insufficient IMU data")
    require(caps["axes"] == 6 and caps["tick_bits"] == 24, "Unsupported sensor")
    require(caps["gyro_range_dps"] == 250 and caps["accel_range_g"] == 2, "Unexpected full scale")
    g, a = float(caps["gyro_si_per_lsb"]), float(caps["accel_si_per_lsb"])
    # LSM6DS3TR-C, DocID030071 Rev 3, Table 3. Nominal scale, not a calibration.
    require(math.isclose(g, math.radians(.00875), rel_tol=1.e-5)
            and math.isclose(a, 9.80665*.000061, rel_tol=1.e-5), "Unexpected SI conversion")
    rates, force = raw["gyro"], raw["acc"]
    require(np.isfinite(force).all() and np.isfinite(rates).all(), "Invalid SI data")
    errors = {}
    for label, values, scale in [("gyro", rates, g), ("acc", force, a)]:
        expected = raw["raw_"+label].astype(float)*scale
        errors[label] = float(np.max(np.abs(values-expected)))
        require(np.allclose(values, expected, atol=1.e-7, rtol=2.e-6), "Raw/SI conversion mismatch for "+label)
    seq = raw["seq"].astype(np.int64)
    stamp = raw["time"].astype(np.int64)
    flags = raw["flags"]
    timed = ((flags & 61) == 1) & (stamp > 0)
    intervals = (flags & 2) != 0
    bounds_ok = (raw["earliest"] <= raw["time"]) & (raw["latest"] >= raw["time"])
    good = timed & (~intervals | bounds_ok)
    widths = (raw["latest"][intervals & good]-raw["earliest"][intervals & good])*1.e-6
    jumps = np.diff(seq)
    dt = np.diff(stamp)
    ticks = raw["tick"].astype(np.int64)
    dtick = np.diff(ticks) % 2**24
    timed_pair = good[1:] & good[:-1] & (jumps == 1)
    forward = (dtick > 0) & (dtick < 2**23)
    linked = timed_pair & (dt > 0) & (dt <= 5000000) & forward
    good_id = (seq > 0) & (ticks < 2**24)
    clean = bool(np.all(good_id) and np.all(linked))
    saturated = saturated_samples(raw)
    usable = good & good_id & ~saturated
    linked &= usable[1:] & usable[:-1]
    starts = np.flatnonzero(usable & np.r_[True, ~linked])
    ends = np.flatnonzero(usable & np.r_[~linked, True])+1
    longest = None
    if starts.size:
        k = int(np.argmax(ends-starts))
        begin, end = int(starts[k]), int(ends[k])
        longest = dict(first_index=begin, samples=end-begin,
                       duration_s=float(stamp[end-1]-stamp[begin])*1.e-9)
    reasons = {key: int(np.count_nonzero(flags & flag)) for key, flag in
               (("tick_rejected", 4), ("warmup", 8), ("no_fit", 16), ("clock_reset", 32))}
    elapsed = float(stamp[-1]-stamp[0])/1.e9 if good[0] and good[-1] else None
    hz = (len(raw)-1)/elapsed if elapsed and elapsed > 0 and clean else None
    if clean and not np.any(saturated):
        stats = stationary((stamp-stamp[0])*1.e-9, rates.astype(float), force.astype(float),
                           np.zeros(len(raw), dtype=np.int32), ticks=ticks)
    else:
        stats = dict(accepted=False, reason="invalid_time_gap_or_saturation")
        # A quiet subspan can help diagnose a failure but never qualifies the
        # whole recording. Never integrate or estimate Allan tau across a cut.
        if longest and longest["duration_s"] >= 3.:
            longest["stationary"] = stationary((stamp[begin:end]-stamp[begin])*1.e-9,
                                               rates[begin:end].astype(float), force[begin:end].astype(float),
                                               np.zeros(end-begin, dtype=np.int32), ticks=ticks[begin:end])
    return dict(samples=len(raw), contiguous=clean, repeats_or_reordered=int(np.sum(jumps <= 0)),
                missing=int(np.maximum(jumps-1, 0).sum()), saturated=int(saturated.sum()),
                duration_s=elapsed, effective_hz=hz, invalid_time=int((~good).sum()),
                intervals=int(intervals.sum()), invalid_intervals=int((intervals & ~bounds_ok).sum()),
                time_flags=reasons, usable_spans=int(starts.size), longest_usable_span=longest,
                interval_width_ms=distribution(widths), sample_step_us=distribution(dt[timed_pair]*.001),
                tick_wraps=int(np.count_nonzero((np.diff(ticks) < 0) & linked)),
                tick_step=distribution(dtick[timed_pair]),
                maximum_si_conversion_error=errors,
                mean_gyro_rad_s=rates.mean(0, dtype=float).tolist(), std_gyro_rad_s=rates.std(0, dtype=float).tolist(),
                mean_accel_m_s2=force.mean(0, dtype=float).tolist(), std_accel_m_s2=force.std(0, dtype=float).tolist(),
                force_norm_m_s2=distribution(np.linalg.norm(force, axis=1)), stationary=stats)


def check_poses(rows):
    require(len(rows) > 1, "No stationary observations")
    valid = all(row["pose_valid"] and not row["saturated"] for row in rows)
    fixed = len({(row["epoch"], row["imu_epoch"], row["resets"]) for row in rows}) == 1
    ts = np.array([row["board_ns"] for row in rows], dtype=np.int64)
    t = (ts-ts[0])*1.e-9
    summary = dict(observations=len(rows), stationary=sum(row["stationary"] for row in rows),
                   continuous=bool(valid and fixed and np.all(np.diff(ts) > 0)),
                   calibrated=all(row["mount_calibrated"] for row in rows))
    if summary["continuous"]:
        q = np.array([row["orientation"] for row in rows])
        norms = np.linalg.norm(q, axis=1)
        require(np.max(abs(norms-1)) < 1.e-4, "Quaternion not normalized")
        q = q/norms[:, None]
        angle = np.degrees(2*np.arccos(np.clip(np.abs(q @ q[0]), 0., 1.)))
        summary.update(duration_s=float(t[-1]), change_deg=distribution(angle), final_change_deg=float(angle[-1]))
        # Relative heading from Euler angles is ill-conditioned near a vertical optical axis.
        if all(abs(row["pitch_deg"]) < 88 for row in rows):
            h = np.degrees(np.unwrap(np.radians([row["relative_yaw_deg"] for row in rows])))
            summary.update(heading_change_deg=float(h[-1]-h[0]), heading_span_deg=float(np.ptp(h)),
                           trend_deg_per_min=float(np.polyfit(t/60, h, 1)[0]))
    return summary



def analyze(report):
    require(report.stat().st_size <= 32*1024*1024, "Report too large")
    data = json.loads(report.read_bytes())
    require(data["live_requested"] is True and data["finished"] is True
            and data["checks"]["live_sample"] is True and data["checks"]["verified_streams"] is True,
            "Expected a completed live capture")
    task = data["task"]
    accepted = data["passed"] is True
    summary = dict(task=task, sdk=data["sdk"], live_tests_passed=accepted)
    if task == "stability":
        path = report.parent/"still-imu.bin"
        count = data["still_samples"]
        summary["pose"] = pose = check_poses(data["observations"])
        accepted &= pose["continuous"] and pose["stationary"] == pose["observations"]
    elif task in ("record", "rgb8"):
        folder = data["recording"]
        require(folder.startswith("RGB-ToF-IMU_") and Path(folder).name == folder, "Unexpected recording name")
        with Recording(report.parent/folder, use_depth=False) as rec:
            m = rec.meta
            require(m["simulated"] is False and m["rgb_encoding"] == ("rgb8" if task == "rgb8" else "jpeg95")
                    and all(m[k] == data[k] for k in ("rgb_count", "tof_count", "imu_count", "status", "elapsed_ns",
                                                       "rgb_encoding", "imu_discontinuities", "imu_invalid_times")),
                    "Capture and report differ")
            path = rec.path/"imu.bin"
            count = m["imu_count"]
            require(count <= 1_000_000, "Unexpected recording duration")
            t, _, _, spans = rec.imu()
            accepted &= m["status"] == "complete" and len(t) == count and len(np.unique(spans)) == 1
            summary["recording"] = dict(status=m["status"], encoding=m["rgb_encoding"], rgb=m["rgb_count"],
                                        tof=m["tof_count"], imu=count, session_sha256=rec.session_sha256,
                                        imu_spans=len(np.unique(spans)), usable_imu=len(t))
    else:
        raise ValueError("Expected stability, record or rgb8")
    require(type(count) is int and 2 <= count <= 8_000_000 and path.stat().st_size == count*IMU.itemsize,
            "Unexpected IMU file length")
    raw = np.memmap(path, dtype=IMU, mode="r")
    summary["imu"] = imu = check_samples(raw, data["capabilities"])
    accepted &= imu["contiguous"] and imu["saturated"] == 0
    if imu["duration_s"] is None or imu["duration_s"] >= 3. or task == "stability":
        accepted &= imu["stationary"]["accepted"]
    summary["accepted"] = bool(accepted)
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path, help="report.json from --motion-live-validation")
    parser.add_argument("--output", type=Path, help="New JSON file. Default is standard output.")
    args = parser.parse_args()
    result = analyze(args.report)
    content = json.dumps(result, indent=2, allow_nan=False)
    if args.output:
        with args.output.open("x", encoding="utf-8") as handle:
            handle.write(content+"\n")
    else:
        print(content)
    return 0 if result["accepted"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
