"""Legacy seven-port UDP sender (50 Hz); checker accepts TGLV v1 and five-port v2."""
import argparse
import re
import socket
import struct
import threading
import time
from contextlib import ExitStack

HEADER = struct.Struct("<4sBBHIQHH")
META = struct.Struct("<BBBBIQ")
XYZ = struct.Struct("<hhH")
WORDS = struct.Struct(">hhH")
SIZE = 2776
PERIOD_NS = 20_000_000
# Each channel lists its position IDs in Modbus slave order (1, then 2).
CHANNELS = {"A": (0, 1), "B": (2, 3), "C": (5, 6), "D": (7, 4),
            "E": (8, 9), "F": (10,), "G": (11, 12)}
NAMES = "拇指尖 拇指根 食指尖 食指中 食指根 中指尖 中指中 中指根 无名指尖 无名指中 无名指根 小指尖 小指根 拇指侧掌部 小指侧掌部 预留".split()

# Older Windows Python versions use a coarse monotonic clock and a process-local
# performance counter. Keep the SDK time origin and resolve individual 20 ms frames.
_CLOCK_OFFSET_NS = time.monotonic_ns() - time.perf_counter_ns()


def micros():
    return (_CLOCK_OFFSET_NS + time.perf_counter_ns()) // 1000


def crc_byte(value):
    for _ in range(8):
        value = (value >> 1) ^ (0xA001 if value & 1 else 0)
    return value


CRC_TABLE = tuple(crc_byte(i) for i in range(256))


def crc(data):
    value = 0xFFFF
    for byte in data:
        value = (value >> 8) ^ CRC_TABLE[(value ^ byte) & 255]
    return value.to_bytes(2, "little")


def request(slave):
    body = bytes((slave, 3, 0x48, 0x44, 0, 84))
    return body + crc(body)


def poll(port, positions, records, lock, stop):
    seq = {pos: 0 for pos in positions}
    earliest = seq.copy()
    try:
        while not stop.is_set():
            for slave, pos in enumerate(positions, 1):
                if stop.is_set():
                    return
                while (remaining := earliest[pos] - time.perf_counter_ns()) > 0:
                    if stop.wait(remaining / 1_000_000_000):
                        return
                port.reset_input_buffer()
                earliest[pos] = time.perf_counter_ns() + PERIOD_NS
                port.write(request(slave))
                reply = port.read(173)
                received = micros()
                valid = (len(reply) == 173 and reply[:3] == bytes((slave, 3, 168))
                         and crc(reply[:-2]) == reply[-2:])
                if valid:
                    data = b"".join(XYZ.pack(*point) for point in
                                    WORDS.iter_unpack(reply[3:159]))
                    seq[pos] = (seq[pos] + 1) & 0xFFFFFFFF
                    record = META.pack(pos, 2, 26, 0, seq[pos], received) + data
                else:
                    status = 4 if reply else 3
                    record = bytes((pos, status)) + records[pos][2:]
                with lock:
                    records[pos] = record
                time.sleep(0.00075)
    except OSError as exc:
        print(f"{port.port}: {exc}", flush=True)
        with lock:
            for pos in positions:
                records[pos] = bytes((pos, 5)) + records[pos][2:]


def serve(args):
    import serial
    from serial.tools.list_ports import comports
    ports = {}
    for entry in comports():
        match = re.search(r"WCH USB-SERIAL Ch ([A-G])\b", entry.description, re.I)
        if match:
            ch = match[1].upper()
            if ch in ports:
                raise ValueError(f"Multiple ports for channel {ch}")
            ports[ch] = entry.device
    missing = CHANNELS.keys() - ports.keys()
    if missing:
        raise ValueError(f"Missing channels: {sorted(missing)}")
    records = [bytes((i, int(i < 13))) + bytes(170) for i in range(16)]
    lock = threading.Lock()
    stop = threading.Event()
    with ExitStack() as stack:
        sock = stack.enter_context(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
        opened = {ch: stack.enter_context(serial.Serial(ports[ch], 921600, timeout=.3,
                                                        write_timeout=.5)) for ch in CHANNELS}
        threads = [threading.Thread(target=poll, args=(p, CHANNELS[ch], records, lock, stop))
                   for ch, p in opened.items()]
        print(ports, flush=True)
        for th in threads:
            th.start()
        try:
            start = time.monotonic()
            seq = 0
            while not args.seconds or time.monotonic() - start < args.seconds:
                with lock:
                    packet = HEADER.pack(b"TGLV", 1, 16, SIZE, seq, micros(), 24, 172) + b"".join(records)
                sock.sendto(packet, ("127.0.0.1", args.port))
                seq = (seq + 1) & 0xFFFFFFFF
                stop.wait(PERIOD_NS / 1_000_000_000)
        finally:
            stop.set()
            for th in threads:
                th.join()


def check(args):
    seconds = args.seconds or 5
    last = [None] * 15
    advances = [0] * 15
    faults = [0] * 15
    samples = [None] * 15
    version = None
    prev = None
    count = lost = 0
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(("127.0.0.1", args.port))
        sock.settimeout(10)
        print("Listening on", sock.getsockname(), flush=True)
        end = None
        while end is None or time.monotonic() < end:
            b, _ = sock.recvfrom(65535)
            if end is None:
                end = time.monotonic() + seconds
                sock.settimeout(1)
            if len(b) != SIZE:
                raise ValueError(f"Bad frame size {len(b)}")
            magic, ver, n, size, seq, stamp, hdr, stride = HEADER.unpack_from(b)
            if version is None:
                version = ver
            if version not in (1, 2) or (magic, ver, n, size, hdr, stride) != (b"TGLV", version, 16, SIZE, 24, 172):
                raise ValueError("Bad header")
            if prev is not None:
                lost += (seq - prev - 1) & 0xFFFFFFFF
            prev = seq
            count += 1
            for i in range(16):
                off = hdr + stride*i
                pid, status, points, reserved, sample, received = META.unpack_from(b, off)
                if pid != i or reserved:
                    raise ValueError(f"Bad position header {i}")
                if i >= (15 if ver == 2 else 13):
                    if any(b[off+1:off+stride]):
                        raise ValueError(f"Reserved position {i} is populated")
                    continue
                if status not in (1, 2, 3, 4, 5):
                    raise ValueError(f"Bad status {i}")
                faults[i] += status >= 3
                if points == 0 and status != 2 and not received and not sample:
                    continue
                if points != 26 or not 0 < received <= stamp:
                    raise ValueError(f"Bad sample metadata {i}")
                xyz = list(XYZ.iter_unpack(b[off+16:off+stride]))
                if status != 2:
                    continue  # Fault records may retain a previous valid payload.
                if last[i] is not None:
                    advances[i] += (sample-last[i]) & 0xFFFFFFFF
                last[i] = sample
                samples[i] = xyz[0]
    print(f"packets={count} bytes={SIZE} sequence_gaps={lost} TGLV=v{version}")
    for i in range(15 if version == 2 else 13):
        print(i, NAMES[i], "sample increments", advances[i], "fault snapshots", faults[i], "first XYZ", samples[i])
    if not all(advances[:13]) or any(faults[:13]) or lost:
        raise SystemExit("Check failed: inspect position and sequence counters")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("serve", "check"))
    parser.add_argument("--port", type=int, default=45454)
    parser.add_argument("--seconds", type=float, default=0)
    args = parser.parse_args()
    if not 1 <= args.port <= 65535 or not 0 <= args.seconds < float("inf"):
        parser.error("invalid port or duration")
    try:
        (serve if args.mode == "serve" else check)(args)
    except KeyboardInterrupt:
        pass
