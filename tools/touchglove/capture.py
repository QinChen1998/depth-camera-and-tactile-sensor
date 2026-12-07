"""Workbench-owned TouchGlove 1.0.0 acquisition. The parent keeps stdin open."""
import re
import socket
import sys
import threading
import time
from contextlib import ExitStack
from pathlib import Path

# The desktop uses isolated mode. Load the adjacent protocol and Windows serial modules.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import serial
from serial.tools.list_ports import comports
import touchglove_udp as sdk


def channels():
    ports = {}
    for entry in comports():
        match = re.search(r"WCH USB-SERIAL Ch ([A-G])\b", entry.description, re.I)
        if match:
            key = match[1].upper()
            if key in ports:
                return {}, "DUPLICATE " + key
            ports[key] = entry.device
    missing = [ch for ch in sdk.CHANNELS if ch not in ports]
    return ports, ("MISSING " + ", ".join(missing)) if missing else ""


def send(port_number, ports, closing):
    # Keep the vendor's serial polling, region order, timestamps and packet layout.
    record_size = sdk.META.size + 26 * sdk.XYZ.size
    records = [bytes((i, int(i < 13))) + bytes(record_size - 2) for i in range(16)]
    lock = threading.Lock()
    disconnected = threading.Event()

    def poll(port, positions):
        try:
            sdk.poll(port, positions, records, lock, disconnected)
        finally:
            disconnected.set()

    with ExitStack() as resources:
        udp = resources.enter_context(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
        opened = {ch: resources.enter_context(serial.Serial(ports[ch], 921600, timeout=.3,
                                                             write_timeout=.5)) for ch in sdk.CHANNELS}
        # Join the readers before ExitStack closes their serial handles.
        readers = []
        try:
            for ch, port in opened.items():
                reader = threading.Thread(target=poll, args=(port, sdk.CHANNELS[ch]))
                reader.start()
                readers.append(reader)
            print("READY", flush=True)
            seq = 0
            deadline = time.monotonic()
            while not closing.is_set() and not disconnected.is_set():
                with lock:
                    header = sdk.HEADER.pack(b"TGLV", 1, len(records), sdk.SIZE, seq, sdk.micros(),
                                             sdk.HEADER.size, record_size)
                    packet = header + b"".join(records)
                udp.sendto(packet, ("127.0.0.1", port_number))
                seq = (seq + 1) & 0xffffffff
                deadline += .01
                now = time.monotonic()
                if deadline <= now:
                    deadline += (int((now - deadline) / .01) + 1) * .01
                closing.wait(deadline - now)
        finally:
            disconnected.set()
            for reader in readers:
                reader.join()


def collect(port_number, closing):
    previous = None
    while not closing.is_set():
        try:
            ports, status = channels()
            if not status:
                send(port_number, ports, closing)
                previous = None
                status = "DISCONNECTED"
        except OSError as error:
            status = "SERIAL " + str(error)
        if closing.is_set():
            break
        if status != previous:
            print(status, flush=True)
            previous = status
        closing.wait(3)


def main():
    port = int(sys.argv[1])
    if not 1 <= port <= 65535:
        raise ValueError("Invalid UDP port")
    sys.stdout.reconfigure(encoding="utf-8")
    closing = threading.Event()

    def watch_parent():
        try:
            sys.stdin.buffer.read(1)
        finally:
            closing.set()

    threading.Thread(target=watch_parent, daemon=True).start()
    collect(port, closing)


if __name__ == "__main__":
    main()
