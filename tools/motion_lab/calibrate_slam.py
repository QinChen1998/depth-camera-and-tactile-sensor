"""File-only checkerboard calibration and stationary IMU analysis for SLAM.

No contact with the device. Never apply the results to an SDK or a recording.
"""
import argparse
from pathlib import Path
import sys

from slam import write_json
import cv2 as cv
import numpy as np

from geometry import mat, rotation_angle
from rig_fit import align, compensate, lever_fit, readout_fit, smooth, stationary
from slam_imu import clock
from streams import Calibration, Recording, require, rotation


def board(columns, rows, square_mm):
    require(4 <= columns <= 20 and 4 <= rows <= 20 and columns != rows
            and 2 <= square_mm <= 200, "Specify rectangular inner-corner counts and physical square size")
    return np.array([[x, y, 0.] for y in range(rows) for x in range(columns)])*(square_mm*.001)


def print_target(path, columns=9, rows=6, square_mm=20.):
    """Exact physical units. Check the ruler after printing at actual size."""
    board(columns, rows, square_mm)
    w, h = (columns+1)*square_mm, (rows+1)*square_mm
    require(w <= 260. and h <= 164., "Target does not fit on landscape A4")
    x0, y0 = .5*(297.-w), .5*(185.-h)
    cells = [f'<rect x="{x0+x*square_mm}" y="{y0+y*square_mm}" width="{square_mm}" height="{square_mm}"/>'
             for y in range(rows+1) for x in range(columns+1) if (x+y) % 2 == 0]
    svg = ['<svg xmlns="http://www.w3.org/2000/svg" width="297mm" height="210mm" viewBox="0 0 297 210">',
           '<rect width="297" height="210" fill="white"/>', '<g fill="black" shape-rendering="crispEdges">',
           *cells, '</g>', '<path d="M49 190H149 M49 187V193 M149 187V193" stroke="black" stroke-width=".25"/>',
           '<g font-family="Arial, sans-serif" font-size="3.7" fill="#222">',
           '<text x="49" y="198">100 mm at actual size</text>',
           f'<text x="248" y="198" text-anchor="end">{columns} × {rows} inner corners  /  {square_mm:g} mm</text>',
           '</g></svg>']
    with Path(path).open("x", encoding="utf-8") as f:
        f.write("\n".join(svg))


def detect(gray, camera, target, shape, previous=None):
    flags = cv.CALIB_CB_ADAPTIVE_THRESH | cv.CALIB_CB_NORMALIZE_IMAGE | cv.CALIB_CB_FAST_CHECK
    ok, corners = cv.findChessboardCorners(gray, shape, flags)
    if not ok:
        return None
    corners = cv.cornerSubPix(gray, corners, (5, 5), (-1, -1),
                              (cv.TERM_CRITERIA_COUNT | cv.TERM_CRITERIA_EPS, 25, .001))
    if cv.contourArea(cv.convexHull(corners)) < .015*gray.size:
        return None
    xy = corners.reshape(-1, 2).astype(float)
    # Resolve the 180-degree ambiguity by continuity in the fixed target frame.
    choices = []
    for view in (xy, np.ascontiguousarray(xy[::-1])):
        success, r, t = cv.solvePnP(target, view, camera.K, camera.D, flags=cv.SOLVEPNP_ITERATIVE)
        if not success:
            continue
        R = mat(r).T
        p = -R @ t.ravel()
        X = (target-p) @ R
        if np.min(X[:, 2]) < .05:
            continue
        rms = float(np.sqrt(np.mean(np.sum((camera.project(X)-view)**2, axis=1))))
        if rms < 1.8:
            angle = 0. if previous is None else rotation_angle(previous.T @ R)
            choices.append((angle, R, p, view, rms))
    if not choices:
        return None
    best = min(choices, key=lambda item: item[0])
    return best[1:] if best[0] < 35 else None


def camera_check(camera, target, pixels):
    """Report intrinsics from a subset and evaluate reprojection on other images."""
    if len(pixels) < 25:
        return dict(accepted=False, reason="too_few_views")
    test = pixels[::5]
    train = [p for i, p in enumerate(pixels) if i % 5]
    keep = np.linspace(0, len(train)-1, min(48, len(train)), dtype=int)
    points = [train[i].astype(np.float32) for i in keep]
    rms, K, D, _, _ = cv.calibrateCamera([target.astype(np.float32)]*len(keep), points,
                                         (camera.width, camera.height), camera.K.copy(), camera.D.copy(),
                                         flags=cv.CALIB_USE_INTRINSIC_GUESS)
    if not np.all(np.isfinite(K)) or not np.all(np.isfinite(D)):
        return dict(accepted=False, reason="invalid_fit")
    errors = []
    for xy in test:
        ok, r, t = cv.solvePnP(target, xy, K, D, flags=cv.SOLVEPNP_ITERATIVE)
        if ok:
            proj = cv.projectPoints(target, r, t, K, D)[0].reshape(-1, 2)
            errors.append(np.sqrt(np.mean(np.sum((proj-xy)**2, axis=1))))
    if len(errors) < 5:
        return dict(accepted=False, reason="insufficient_validation")
    p90 = float(np.percentile(errors, 90))
    deviation = float(np.max(np.abs(K.diagonal()[:2]/camera.K.diagonal()[:2]-1.)))
    supported = p90 < 1.0 and deviation < .05 and np.linalg.norm(K[:2, 2]-camera.K[:2, 2]) < .05*camera.width
    return dict(accepted=bool(supported), applied=False, resolution=[camera.width, camera.height],
                K=K.tolist(), distortion=D.ravel().tolist(), training_rms_px=rms, held_out_views=len(errors),
                held_out_p90_px=p90, focal_change_fraction=deviation)


def fit_board(rec, seconds, columns, rows, square_mm):
    target = board(columns, rows, square_mm)
    camera = Calibration(min(rec.width, 1152), min(rec.height, 648))
    video = [e for e in rec.events["rgb"] if e.elapsed_ns <= seconds*1.e9]
    require(3 <= len(video) <= 5400, "Choose a recording segment with 3 to 5400 frames")
    query, origin, info = clock(rec, video, {})
    if "reason" in info:
        return dict(accepted=False, reason=info["reason"], alignment=info, total_frames=len(video)), None
    # The exported rig bias is defined on the raw accelerometer axes.
    t, w, a, spans = rec.imu(seconds, origin_ns=origin, correct_accel=False)
    views = []
    for i, event in enumerate(video):
        gray = cv.cvtColor(rec.rgb(event), cv.COLOR_BGR2GRAY)
        if gray.shape[1] != camera.width:
            gray = cv.resize(gray, (camera.width, camera.height), interpolation=cv.INTER_AREA)
        prev = views[-1][1] if views and query[i]-views[-1][0] < .4 else None
        view = detect(gray, camera, target, (columns, rows), prev)
        if view is not None:
            views.append((query[i], *view))
        if i % 60 == 0:
            print("target", i+1, len(video), "detections", len(views), flush=True)
    results = dict(corners=[columns, rows], square_mm=square_mm, total_frames=len(video),
                   views=len(views), alignment=info, accepted=False)
    if len(views) < 45 or len(t) < 500:
        return dict(results, reason="too_few_target_views_or_samples"), None
    times, R, p, xy, errors = (np.stack(col) for col in zip(*views))
    results.update(target_rms_px=float(np.median(errors)), initial_rgb=camera_check(camera, target, xy))
    angular = results["initial_angular"] = align(times, R, t, w, spans, rec.mount)
    # The first angular residual may itself be caused by rolling shutter. Use
    # that provisional fit only to deskew corners, then recheck every gate.
    for _ in range(2):
        if not angular["accepted"] and angular["reason"] != "high_residual":
            return dict(results, reason=angular["reason"]), None
        aligned = times+angular["offset_ms"]*.001
        mount = rotation(angular["chip_to_camera_wxyz"])
        bias = np.asarray(angular.get("gyro_bias_rad_s", [0.]*3))
        readout = results["readout"] = readout_fit(aligned, R, p, xy, target, camera, t, w, spans, mount, bias)
        if not readout["accepted"]:
            return dict(results, reason=readout["reason"]), None
        R, p, adjusted = compensate(aligned, R, p, xy, target, camera, t, w, spans, mount, bias, readout["readout_ms"])
        R, p = smooth(times, R, p)
        angular = results["angular"] = align(times, R, t, w, spans, rec.mount)
    if not angular["accepted"]:
        return dict(results, reason=angular["reason"]), None
    results["rgb"] = camera_check(camera, target, adjusted)
    mount = rotation(angular["chip_to_camera_wxyz"])
    aligned = times+angular["offset_ms"]*.001
    lever = results["lever"] = lever_fit(aligned, R, p, t, a, spans, mount)
    if not (results["rgb"]["accepted"] and lever["accepted"] and readout["accepted"]):
        return dict(results, reason="uncertain_intrinsics_lever_or_readout"), None
    rig = dict(format="cxwl-slam-rig-v1", camera_from_imu_wxyz=angular["chip_to_camera_wxyz"],
               offset_ms=angular["offset_ms"], imu_in_camera_m=lever["imu_in_camera_m"],
               gyro_bias_rad_s=angular["gyro_bias_rad_s"], accel_bias_m_s2=lever["accel_bias_m_s2"],
               readout_ms=readout["readout_ms"])
    return dict(results, accepted=True, reason="candidate_only"), rig


def analyze(recording, output, seconds=30., columns=9, rows=6, square_mm=20., still=False):
    require(0 < seconds < 1.e6, "Invalid duration")
    cv.setNumThreads(4)
    output = Path(output)
    with Recording(recording, use_depth=False) as rec:
        if still:
            result, candidate = stationary(*rec.imu(seconds, padding_s=0., include_ticks=True)), None
        else:
            result, candidate = fit_board(rec, seconds, columns, rows, square_mm)
        output.mkdir(parents=True, exist_ok=False)
        report = dict(format="cxwl-rig-check-v1", session_sha256=rec.session_sha256, applied=False,
                      simulated=rec.meta["simulated"], mode="stationary" if still else "checkerboard",
                      candidate_produced=bool(candidate), result=result)
        write_json(output/"report.json", report)
        if candidate:
            write_json(output/"candidate.json", candidate)
        print(result["reason"], "views" if not still else "samples", result.get("views", result.get("samples", 0)))
        return report


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("recording", nargs="?", type=Path)
    cli.add_argument("--output", type=Path, required=True, help="New results directory or new target SVG file")
    cli.add_argument("--seconds", type=float, default=30.)
    cli.add_argument("--columns", type=int, default=9, help="Inner corners horizontally")
    cli.add_argument("--rows", type=int, default=6, help="Inner corners vertically")
    cli.add_argument("--square-mm", type=float, default=20., help="Measured length of a printed square")
    action = cli.add_mutually_exclusive_group()
    action.add_argument("--still", action="store_true", help="Stationary IMU statistics instead of a board fit")
    action.add_argument("--print-target", action="store_true", help="Only create an A4 SVG, no recording required")
    args = vars(cli.parse_args())
    try:
        if args.pop("print_target"):
            require(args["recording"] is None and args["output"].suffix.lower() == ".svg", "Specify a new SVG")
            print_target(args["output"], args["columns"], args["rows"], args["square_mm"])
        else:
            require(args["recording"] is not None, "Specify a recording")
            report = analyze(**args)
            if not report["result"]["accepted"]:
                sys.exit(2)
    except (OSError, ValueError, TypeError, KeyError, IndexError, cv.error, np.linalg.LinAlgError) as error:
        print("Rig analysis failed:", error, file=sys.stderr)
        sys.exit(1)
