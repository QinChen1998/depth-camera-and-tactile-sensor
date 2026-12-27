"""Compare independent cold starts within one local EuRoC ASL sequence."""
import argparse
from pathlib import Path

from euroc import benchmark
from slam import write_json
from streams import require


def restart(sequence, output, count=6, seconds=19., evaluate=True):
    require(1 <= count <= 100 and 1. <= seconds <= 180., "Invalid slice count or duration")
    output.mkdir(parents=True, exist_ok=False)
    report = dict(duration_s=seconds, count=count, summaries={})
    for name in ("static_only", "auto"):
        results = []
        for i in range(count):
            target = output/name/f"part-{i+1:02d}"
            # Native image times remain unchanged. End just before the next
            # start to ensure that no image occurs in two successive slices.
            b = benchmark(sequence, target, start=i*seconds, seconds=seconds-1.e-7,
                          static_only=name == "static_only", evaluate=evaluate)
            c, imu = b["coverage"], b["timing"]["imu"]
            result = dict(start_s=i*seconds, frames=c["frames"], located=c["located"],
                          longest=c["longest_track_frames"], segments=c["segments"],
                          imu_samples=imu["valid_samples"], bias_source=imu.get("bias_source"),
                          reason=imu.get("reason"), strategy=b["timing"]["strategy"],
                          trajectory_sha256=b["trajectory_sha256"])
            if evaluate:
                score = b["score"]
                result.update(scored=score["scored_frames"], ate_rmse_m=(score.get("ate_m") or {}).get("rmse"),
                              rpe_rmse_m=(score.get("rpe_m") or {}).get("rmse"))
            results.append(result)
            print(name, i+1, result["bias_source"], result["located"], flush=True)
        report["summaries"][name] = dict(
            starts=sum(r["located"] > 0 for r in results),
            fully_continuous=sum(r["longest"] == r["frames"] for r in results),
            frames=sum(r["frames"] for r in results), located=sum(r["located"] for r in results),
            slices=results)
    write_json(output/"starts.json", report)
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sequence", type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--count", type=int, default=6)
    parser.add_argument("--seconds", type=float, default=19.)
    parser.add_argument("--no-reference", dest="evaluate", action="store_false")
    restart(**vars(parser.parse_args()))
