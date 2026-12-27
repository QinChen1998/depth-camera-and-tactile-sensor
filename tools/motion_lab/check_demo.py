"""Independent numerical checks for a full workbench demo recording and its analysis."""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import math
import cv2 as cv
import numpy as np

from geometry import mat, vec, rotation_angle, surfaces, estimate_edge, features
from inertial import calibration, integrated_at
from streams import Recording, Calibration, rotation
from vision import Hands, Objects, Tags, Tracker, add_measurement

def truth(t):
    a=max(0.,t%16-1.5)*2*np.pi/14.5
    d=np.sin(a/2)**2
    p=np.deg2rad(10*d*np.sin(3*a)); y=np.deg2rad(9*d*np.sin(a)); r=np.deg2rad(23*d*np.sin(2*a))
    rotation=mat([0,y,0]) @ mat([p,0,0]) @ mat([0,0,r])
    position=(1.-np.cos(a))*np.array([.034*np.sin(a),.012*np.sin(2*a),.014])
    return rotation,position


def check_demo(source, results, fixtures=None):
    checks, values = {}, {}

    def check(name, ok):
        checks[name] = bool(ok)
        print(name, "PASS" if ok else "FAIL")

    with Recording(source) as rec:
        report = json.loads((results/"analysis.json").read_text(encoding="utf-8"))
        check("LAB_MATCHED_SIMULATED_SOURCE", rec.meta["simulated"] and report["source_simulated"] and
              report["session_sha256"] == hashlib.sha256((rec.path/"session.json").read_bytes()).hexdigest())
        rows = [json.loads(line) for line in (results/"frames.jsonl").read_text(encoding="utf-8").splitlines()]
        pairs = list(rec.pairs())
        check("LAB_ALL_240_NATIVE_PAIRS", len(rows)==len(pairs)==240 and all(
            row["tof_seq"]==pair.depth.seq and row["rgb_seq"]==pair.video.seq and
            row["elapsed_ns"]==pair.depth.elapsed_ns and row["arrival_delta_ms"]==0.
            for row, pair in zip(rows, pairs)))
        check("LAB_SINGLE_CONTINUOUS_TRAJECTORY", report["tracked_edges"]==239 and report["inertial_edges"]==239
              and report["segments"]==1 and report["closure"] is not None)
        expected = [truth(pair.depth.source_ns*1.e-9-1) for pair in pairs]
        origin, position = expected[0]
        poses = [rotation(row["orientation_wxyz"]) for row in rows]
        filtered = [rotation(row["stabilised_wxyz"]) for row in rows]
        errors = np.array([rotation_angle(r.T @ origin.T @ gt[0]) for r, gt in zip(poses, expected)])
        distances = 1000*np.asarray([np.linalg.norm(origin.T @ (gt[1]-position)-f["xyz_m"]) for f, gt in zip(rows, expected)])
        values["position_error_mm_p50_p95_max"] = np.percentile(distances,[50,95,100]).tolist()
        values["rotation_error_deg_p50_p95_max"] = np.percentile(errors,[50,95,100]).tolist()
        check("LAB_KNOWN_PATH_POSITION", distances.max()<8 and np.percentile(distances, 95)<5)
        check("LAB_KNOWN_PATH_ROTATION", errors.max()<.5)
        check("LAB_VISUAL_GYRO_CALIBRATION", report["calibration"]["used_for_fusion"] and
              abs(report["calibration"]["offset_ms"])<=6 and report["calibration"]["difference_from_saved_deg"]<1.)
        t, w, a, spans = rec.imu()
        values["imu_samples"] = len(w)
        check("LAB_SI_RAW_AND_TIME", len(t)>27000 and np.unique(spans).size==1 and
              abs(np.median(np.linalg.norm(a,axis=1))-9.80665)<.1 and np.all(np.diff(t)>0))
        times = [p.time_s for p in pairs]
        chip = mat([.35,-.15,.12])
        segments = [(times[j-3], times[j], expected[j-3][0].T @ expected[j][0]) for j in range(3,len(times))]
        recovered = calibration(t+.067, w @ chip, spans, segments)
        values["injected_offset_recovered_ms"] = recovered.get("offset_ms")
        check("LAB_INJECTED_67_MS_AND_ROTATED_CHIP", recovered["accepted"] and abs(recovered["offset_ms"]-67)<3
              and rotation_angle(rotation(recovered["chip_to_camera_wxyz"]).T@chip)<.5)
        static = [(a0,b0,np.eye(3)) for a0,b0,_ in segments]
        check("LAB_DECLINE_UNOBSERVABLE_OFFSET", not calibration(t,w,spans,static)["accepted"])
        split = (t>.5).astype(int)
        short = integrated_at(t[:2000], w[:2000], split[:2000], [.48,.52], np.eye(3), np.zeros(3))
        check("LAB_INERTIAL_SEGMENT_GAP", short[0][0]!=short[1][0])
        def acceleration(rotations):
            rates=np.stack([vec(a.T@b) for a,b in zip(rotations,rotations[1:])])
            return math.degrees(np.sqrt(np.square(np.diff(rates,axis=0)).sum(axis=1).mean()))*225
        values["angular_accel_rms_deg_s2"] = [acceleration(poses),acceleration(filtered)]
        check("LAB_STABILISATION_REDUCES_ROTATION_ACCELERATION", acceleration(filtered)<.95*acceleration(poses))
        valid, dark = 0, 0
        for i, row in enumerate(rows):
            img=cv.imdecode(np.frombuffer((results/"preview"/("%06d.jpg"%i)).read_bytes(),np.uint8),cv.IMREAD_COLOR)
            valid += int(img.shape==(432,1536,3))
            dark += int((img[:,768:].max(2)<8).sum())
        check("LAB_PREVIEW_NO_BLACK_WARP_BORDERS_ON_DEMO",valid==len(rows) and not dark)
        values["peak_height_error_mm"] = float(max(abs(h-g)*1000 for r in rows for h,g in zip(
            sorted(d["height_m"] for d in r["regions"]), [.055,.082,.125])))
        check("LAB_3_RAISED_SURFACES_ON_EVERY_FRAME", all(len(r["regions"])==3 for r in rows)
              and values["peak_height_error_mm"]<4)
        candidates = [d["grasp"] for row in rows for d in row["regions"] if d["grasp"]]
        check("LAB_GRASP_CANDIDATES_MEASURED_CELLS", len(candidates)>480 and
              all(0<=d["cell"]<1536 and abs(np.linalg.norm(d["approach"])-1)<.001 and d["rms_mm"]<6 for d in candidates))
        check("LAB_REJECT_EMPTY_GEOMETRY", surfaces(np.empty(0), np.empty((0,3)), np.empty((0,2)))==(None,[]))
        stats = report["completion"]
        check("LAB_WITHHELD_DEPTH",stats["held_out"]>1000 and stats["coverage"]>.70 and stats["p95_abs_error_mm"]<5.)
        dense = cv.imdecode(np.frombuffer((results/"depth/000000.png").read_bytes(),np.uint8),cv.IMREAD_UNCHANGED)
        mask = cv.imdecode(np.frombuffer((results/"depth/000000-mask.png").read_bytes(),np.uint8),cv.IMREAD_UNCHANGED)
        check("LAB_NO_ESTIMATES_OUTSIDE_SUPPORT",dense.dtype==np.uint16 and set(np.unique(mask))=={0,1,2}
              and np.all((dense==0)==(mask==0)) and np.sum(mask==2)<=1536 and not np.any(mask[:,:35]))
        ply = (results/"map.ply").read_bytes()
        fields = ply.split(b"end_header\n",1)
        vertices = np.frombuffer(fields[1],dtype=[("xyz","<f4",3),("rgb","u1",3)])
        check("LAB_SCAN_PLY_NATIVE_ONLY",report["mapping"]["measured_cells_only"] and
              len(vertices)==report["mapping"]["vertices"] and len(vertices)>3000 and np.isfinite(vertices["xyz"]).all())
        test = np.abs(vertices["xyz"][:,2,None]-np.array([.86,.735,.778,.805])).min(1)*1000
        values["map_nearest_surface_z_p95_mm"] = float(np.percentile(test,95))
        check("LAB_MAP_PLANES_REMAPPED_TO_WORLD", values["map_nearest_surface_z_p95_mm"]<6)
        track=Tracker()
        item=dict(kind="object",label="box",box=[1,2,31,40])
        initial=track.update([item.copy()],0)[0]["track_id"]
        stable=track.update([item.copy()],.05)[0]
        check("LAB_TRACK_OCCLUSION_NO_STALE_OUTPUT", initial==stable["track_id"] and stable["consecutive"]==2
              and not track.update([],.10) and track.update([item.copy()],.15)[0]["track_id"]!=initial)
        invalid=np.zeros((12,2),float)
        add_measurement(item,invalid,np.ones((12,3)))
        check("LAB_NO_DEPTH_OUTSIDE_DETECTIONS",item["tof_xyz_m"] is None)
        blank=np.zeros((rec.height,rec.width),np.uint8)
        observation=features(blank,rec.camera,invalid,np.ones((12,3)),1,0)
        check("LAB_TEXTURELESS_TRACKING_REJECTED",estimate_edge(observation,blank,rec.camera) is None)
        # Tag pose uses a known physical size and pixel geometry, not inferred network depth.
        cam=Calibration(1152,648)
        tag=Tags(60)
        r=mat([.14,-.20,-.4])@np.diag([1.,-1.,-1.])
        xyz=np.array([.03,.01,.34])
        pts=cam.project(tag.square @ r.T + xyz)
        code=cv.aruco.generateImageMarker(cv.aruco.getPredefinedDictionary(cv.aruco.DICT_APRILTAG_36h11),9,200)
        homography=cv.getPerspectiveTransform(np.array([[0,0],[199,0],[199,199],[0,199]],np.float32),pts.astype(np.float32))
        pic=cv.warpPerspective(code,homography,(1152,648),borderValue=255)
        detections=tag.detect(pic,cam.K,cam.D)
        check("LAB_APRILTAG_POSE",len(detections)==1 and detections[0]["label"]=="36h11-9"
              and np.linalg.norm(np.asarray(detections[0]["tag_xyz_m"])-xyz)<.004)
        check("LAB_TAG_LOST_ON_OCCLUSION",not tag.detect(blank,cam.K,cam.D))
    if fixtures:
        # Public MediaPipe test images are used exclusively for these offline checks.
        def sample(name):
            data=(fixtures/(name+".jpg")).read_bytes()
            return cv.imdecode(np.frombuffer(data,np.uint8), cv.IMREAD_COLOR)
        h=Hands()
        two, single, animals=sample("right_hands"), sample("thumb_up"), sample("cats_and_dogs")
        hands=h.detect(two)
        check("LAB_TWO_HANDS_21_KEYPOINTS",len(hands)==2 and all(len(d["landmarks_xy"])==21 for d in hands))
        check("LAB_ONE_HAND",len(h.detect(single))==1)
        check("LAB_NO_HAND_FALSE_POSITIVE_ON_ANIMALS",not h.detect(animals))
        labels=Objects().detect(animals)
        check("LAB_COCO_DETECTS_BOTH_ANIMAL_CLASSES",{"cat","dog"}<={d["label"] for d in labels})
        # A synthetic range patch on the palm tests association only.
        item=hands[0]
        mid=np.asarray(item["landmarks_xy"])[[0,5,9,13,17]].mean(0)
        region=np.array([mid+(u,v) for u in (-7,0,7) for v in (-5,0,5)])
        xyz=np.repeat([[.07,.03,.52]],9,axis=0)
        add_measurement(item,region,xyz)
        check("LAB_HAND_SYNTHETIC_RANGE_SUPPORT",item["support"]==9 and item["tof_xyz_m"] is not None)
        xyz[:4,2]+=.3
        add_measurement(item,region,xyz)
        check("LAB_HAND_REJECTS_AMBIGUOUS_SURFACE",item["tof_xyz_m"] is None)
        add_measurement(item,region[:2],xyz[:2])
        check("LAB_HAND_INSUFFICIENT_CELLS",item["tof_xyz_m"] is None)
    return dict(passed=all(checks.values()), checks=checks, simulated=True, metrics=values)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source",type=Path)
    parser.add_argument("results",type=Path)
    parser.add_argument("--fixtures",type=Path)
    parser.add_argument("--output",type=Path,required=True)
    args=parser.parse_args()
    cv.setNumThreads(4)
    summary=check_demo(args.source,args.results,args.fixtures)
    with args.output.open("x",encoding="utf-8") as out:
        json.dump(summary,out,indent=2,allow_nan=False)
    print("RESULT", "PASS" if summary["passed"] else "FAIL")
    sys.exit(0 if summary["passed"] else 1)
