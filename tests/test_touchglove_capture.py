"""Offline integration test for the optional SDK loopback sender."""
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/touchglove"))
from touchglove_udp import inspect_recording, load_sdk


def check(script):
    env = dict(os.environ, RV_TEST_OFFLINE_ONLY="1")
    sdk = load_sdk()
    base = Path(os.environ.get("CXWL_GLOVE_TEST_DIR") or os.environ["DCTS_GLOVE_SDK_DIR"])
    command = [sys.executable, "-I", "-B", "-u", str(script)]
    blocked = subprocess.run(command + ["45454"], env=env, capture_output=True, timeout=10)
    assert blocked.returncode != 0 and b"RV_TEST_OFFLINE_ONLY" in blocked.stderr
    for name, version in [("live", 1), ("five-demo", 2), ("five-recovery", 2)]:
        recording = base / "Example/Data" / (name + ".tglv")
        with tempfile.TemporaryDirectory() as temp, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as receiver:
            receiver.bind(("127.0.0.1", 0))
            receiver.settimeout(7)
            port = str(receiver.getsockname()[1])
            with subprocess.Popen(command + [port, "--recording", str(recording)], env=env,
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as proc:
                try:
                    packets = [receiver.recv(65535) for _ in range(15)]
                    started = time.monotonic()
                    output, errors = proc.communicate(b"x", timeout=5)
                    assert proc.returncode == 0 and b"READY" in output, errors
                    assert time.monotonic() - started < 4
                finally:
                    if proc.poll() is None:
                        proc.kill()
                        proc.wait()
            path = Path(temp) / "received.tglv"
            path.write_bytes(b"".join(packets))
            actual = list(sdk.read_frames(path))
            assert len(actual) == len(packets)
            for received, reference in zip(actual, sdk.read_frames(recording)):
                assert received.version == reference.version == version
                assert received.frame_seq == reference.frame_seq
                assert received.published_us == reference.published_us
                assert received.regions == reference.regions
            if name == "five-demo":
                inspect_recording(path, sdk)
            print("PASS", name, len(packets), "SDK frames, loopback and stop")


if __name__ == "__main__":
    check(Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "tools/touchglove/capture.py")
