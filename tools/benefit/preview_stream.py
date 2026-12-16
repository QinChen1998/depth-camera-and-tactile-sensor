"""Normal edition only. Keep benchmark acquisition and its strict scoring frozen."""
import struct

import device


BRIDGE = 'rgb15tick-live-v1'
BRIDGE_SHA256 = 'a25919c63330b2324404025fc08004b50af8a190b4f67cc52ff1994ca8f6a08b'


class Recent(list):
    """Keep the last entries even when a session runs for hours."""
    def append(self, value):
        if len(self) == 2048:
            del self[:1024]
        super().append(value)


class PreviewStream(device.Stream):
    """Use the original lease, stop, restore and RGB/ToF pairing implementation."""

    def __init__(self, folder):
        super().__init__(folder, 1000, 60, triggered=True)
        self.r_log, self.t_log = Recent(), Recent()
        self.seen = 0
        self.observed = {0x08: 0, 0x10: 0, 0x18: 0}

    def tof(self):
        # The benchmark demands zero warnings. For preview, AN001096 table 16
        # permits valid data with bit 3 (SPAD CP) and/or bit 4 (VCSEL).
        # unpack verifies BOTH subframe valid bits, status == 1 | warnings,
        # warning mask, session identity, packet length, mode and settings.
        with self.tof_sock.makefile('rb', buffering=0) as stream:
            while not self.stop.is_set():
                frame = device.unpack(device.readexact(stream, 72), self.cfg, self.token)
                if frame.layout != 0x42 or frame.fov != 1 or frame.dropped:
                    raise ValueError(f'Invalid ToF frame {frame.seq}: layout={frame.layout:#04x}, '
                                     f'fov={frame.fov}, dropped={frame.dropped}')
                if self.t_log:
                    prev = self.t_log[-1]
                    if frame.seq != prev[0] + 1 or frame.ns <= prev[1] or frame.tick == prev[3]:
                        raise ValueError(f'ToF gap, repeat or time reversal at frame {frame.seq}')
                body = device.readexact(stream, frame.nbytes - 72)
                now = device.NS()
                self.seen += 1
                if frame.warnings:
                    self.observed[frame.warnings] += 1
                self.t_log.append((frame.seq, frame.ns, now, frame.tick, frame.fov, frame.status, frame.layout))
                if not self.ready or self.stop.is_set():
                    continue
                self.rgb_sock.sendall(struct.pack('<Q', frame.ns - 30_000_000))
                self.queue.put((frame, now, body), timeout=1.)


def error_detail(exc):
    """Prefer the actual reader failure to the start of its Python traceback."""
    if isinstance(exc, AssertionError) and exc.args and isinstance(exc.args[0], list):
        lines = [s.rstrip().splitlines()[-1] for s in exc.args[0] if isinstance(s, str) and s.strip()]
        if lines:
            return 'Benefit stream: ' + ' / '.join(lines)
    return f'{type(exc).__name__}: {exc}' if str(exc) else type(exc).__name__
