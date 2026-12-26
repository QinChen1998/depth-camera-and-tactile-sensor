"""Optional OpenCV Zoo assets. Only the explicit prepare command uses the network."""
import argparse
import hashlib
from pathlib import Path
import tempfile
from urllib.request import ProxyHandler, Request, build_opener

DEFAULT = Path(__file__).resolve().parents[2] / "x64/sdk-dependencies/motion-lab"
MODELS = {
    "palm": ("palm_detection_mediapipe", "palm_detection_mediapipe_2023feb.onnx", 3905734,
             "78ff51c38496b7fc8b8ebdb6cc8c1abb02fa6c38427c6848254cdaba57fcce7c"),
    "hand": ("handpose_estimation_mediapipe", "handpose_estimation_mediapipe_2023feb.onnx", 4099621,
             "db0898ae717b76b075d9bf563af315b29562e11f8df5027a1ef07b02bef6d81c"),
    "object": ("object_detection_yolox", "object_detection_yolox_2022nov.onnx", 35858002,
               "c5c2d13e59ae883e6af3b45daea64af4833a4951c92d116ec270d9ddbe998063"),
}


def verified_model(name, folder=DEFAULT):
    _, file, length, sha = MODELS[name]
    path = Path(folder) / file
    if not path.is_file() or path.stat().st_size != length or hashlib.sha256(path.read_bytes()).hexdigest() != sha:
        raise ValueError("Missing or unverified OpenCV model: " + file)
    return path


def prepare(folder, proxy=None):
    folder.mkdir(parents=True, exist_ok=True)
    opener = build_opener(ProxyHandler({"https": proxy})) if proxy else build_opener()
    for key, (repo, file, size, sha) in MODELS.items():
        base = "https://huggingface.co/opencv/" + repo + "/resolve/main/"
        for asset, destination in ((file, file), ("LICENSE", repo + "-LICENSE.txt")):
            path = folder / destination
            if not path.exists():
                request = Request(base + asset, headers={"User-Agent": "Cxwl-Workbench-MotionLab/1"})
                with opener.open(request, timeout=90) as stream:
                    data = stream.read((size if asset == file else 65536) + 1)
                if asset == file:
                    if len(data) != size or hashlib.sha256(data).hexdigest() != sha:
                        raise ValueError("Model integrity check failed: " + file)
                elif not 200 < len(data) <= 65536 or b"License" not in data:
                    raise ValueError("Invalid license: " + repo)
                with tempfile.TemporaryDirectory(dir=folder) as temp:
                    staging = Path(temp) / destination
                    staging.write_bytes(data)
                    staging.rename(path)
            if asset == file:
                print(verified_model(key, folder), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("operation", choices=["prepare", "verify"])
    parser.add_argument("--folder", type=Path, default=DEFAULT)
    parser.add_argument("--proxy")
    args = parser.parse_args()
    if args.operation == "prepare":
        prepare(args.folder, args.proxy)
    else:
        for model in MODELS:
            print(verified_model(model, args.folder))
