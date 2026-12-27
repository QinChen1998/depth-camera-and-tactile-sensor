"""Loopback sender for development. Closing the parent's stdin ends the SDK session."""
import os
from pathlib import Path
import sys
import threading

sys.path.insert(0, str(Path(__file__).resolve().parent))
from touchglove_udp import arguments, load_sdk, serve


def main():
    options = arguments(parent=True)
    closing = threading.Event()

    def watch_parent():
        try:
            sys.stdin.buffer.read(1)
        finally:
            closing.set()

    if os.environ.get("RV_TEST_OFFLINE_ONLY") == "1" and not options.recording:
        raise SystemExit("RV_TEST_OFFLINE_ONLY prohibits USB")
    sdk = load_sdk()
    threading.Thread(target=watch_parent, daemon=True).start()
    while not closing.is_set():
        try:
            serve(options, closing)
            return
        except (sdk.GloveError, OSError) as exc:
            if options.recording:
                raise
            print("SDK", str(exc), flush=True)
            closing.wait(3)


if __name__ == "__main__":
    main()
