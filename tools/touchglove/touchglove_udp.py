"""Developer-only loopback bridge using the CXWL Touch Glove SDK 2.4.0."""
import argparse
import os
from pathlib import Path
import socket
import sys
import tempfile
import threading
import time


def load_sdk():
    root = os.environ.get("DCTS_GLOVE_SDK_DIR")
    if root:
        package = Path(root).resolve() / "Python"
        if (package / "cxwl_glove").is_dir():
            sys.path.insert(0, str(package))
    import cxwl_glove
    if cxwl_glove.__version__ != "2.4.0":
        raise RuntimeError("Install the CXWL Touch Glove SDK 2.4.0 Python wheel")
    return cxwl_glove


def serve(args, closing):
    if not args.recording and os.environ.get("RV_TEST_OFFLINE_ONLY") == "1":
        raise RuntimeError("RV_TEST_OFFLINE_ONLY prohibits USB")
    sdk = load_sdk()
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
        session = (sdk.Glove.open_recording(args.recording) if args.recording else
                   sdk.Glove.open_usb(wiring=args.wiring, hz=args.hz, strict=args.strict))
        with session:
            print("READY", flush=True)
            end = time.monotonic() + args.seconds if args.seconds else None
            while not closing.is_set() and (end is None or time.monotonic() < end):
                try:
                    frame = session.read(200)
                except EOFError:
                    return
                if frame is not None:
                    sender.sendto(frame.to_tglv(), ("127.0.0.1", args.port))


def inspect_recording(file, sdk):
    previous = None
    received = lost = 0
    updates = [0] * 13
    for frame in sdk.read_frames(file):
        if previous is not None:
            lost += (frame.frame_seq - previous - 1) & 0xFFFFFFFF
        previous = frame.frame_seq
        received += 1
        for region in frame.regions[:13]:
            if region.updated:
                updates[region.position_id] += 1
    print(f"packets={received} sequence_gaps={lost} finger_updates={updates}")
    if lost or min(updates) < 2:
        raise ValueError("Check the stream sequence and finger availability")


def check(args):
    sdk = load_sdk()
    # Delegate the complete captured stream and its health/sequence handling to
    # the public SDK reader. One UDP packet must contain exactly one TGLV record.
    with tempfile.TemporaryDirectory() as temp, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as receiver:
        path = Path(temp) / "loopback.tglv"
        receiver.bind(("127.0.0.1", args.port))
        receiver.settimeout(10)
        print("Listening on", receiver.getsockname(), flush=True)
        with path.open("xb") as stream:
            end = None
            while end is None or time.monotonic() < end:
                packet = receiver.recv(65535)
                if len(packet) != 2776:
                    raise ValueError("Expected one whole SDK packet per datagram")
                stream.write(packet)
                if end is None:
                    end = time.monotonic() + (args.seconds or 5)
                    receiver.settimeout(2)
        inspect_recording(path, sdk)


def arguments(parent=False):
    parser = argparse.ArgumentParser(description=__doc__)
    if parent:
        parser.add_argument("port", type=int)
    else:
        parser.add_argument("mode", choices=("serve", "check"))
        parser.add_argument("--port", type=int, default=45454)
    parser.add_argument("--seconds", type=float, default=0)
    parser.add_argument("--wiring", choices=("five", "legacy7"), default="five")
    parser.add_argument("--hz", type=int, default=50)
    parser.add_argument("--strict", action="store_true")
    parser.add_argument("--recording", type=Path, help="Replay a .tglv file instead of opening USB")
    args = parser.parse_args()
    if not 1 <= args.port <= 65535 or not 0 <= args.seconds < float("inf") or not 1 <= args.hz <= 50:
        parser.error("Invalid port, duration or sampling rate")
    return args


if __name__ == "__main__":
    options = arguments()
    try:
        if options.mode == "serve":
            serve(options, threading.Event())
        else:
            check(options)
    except KeyboardInterrupt:
        pass
