"""Run with system Python and the path to the deployed capture.py; uses simulated ports."""
from pathlib import Path
import queue
import runpy
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
from types import SimpleNamespace


def fixture(script, phase, port):
    import serial
    from serial.tools import list_ports
    import touchglove_udp as sdk

    ports = set()

    class SerialPort:
        def __init__(self, name, *args, **kwargs):
            if phase.read_text() == "busy" and name == "B":
                raise serial.SerialException("B is busy")
            assert name not in ports
            self.port = name
            self.z = 456 if phase.read_text() == "reconnected" else 123
            ports.add(name)

        def __enter__(self):
            return self

        def __exit__(self, *args):
            ports.remove(self.port)

        def reset_input_buffer(self):
            pass

        def write(self, request):
            if self.port == "A" and phase.read_text() == "unplug":
                raise OSError("unplugged")
            self.slave = request[0]
            assert request == sdk.request(self.slave)

        def read(self, size):
            while self.port == "A" and phase.read_text() == "hold A":
                time.sleep(.002)
            region = sdk.CHANNELS[self.port][self.slave - 1]
            payload = bytes((self.slave, 3, 168)) + struct.pack(">hhH", -region, region, self.z) * 26 + bytes(12)
            return payload + sdk.crc(payload)

    serial.Serial = SerialPort
    list_ports.comports = lambda: [] if phase.read_text() == "missing" else [
        SimpleNamespace(device=ch, description="WCH USB-SERIAL Ch " + ch) for ch in sdk.CHANNELS]
    sys.argv = [str(script), port]
    runpy.run_path(str(script), run_name="__main__")
    assert not ports, "The worker left a serial port open"


def check(script):
    import touchglove_udp as sdk

    with tempfile.TemporaryDirectory() as temp, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as receiver:
        receiver.bind(("127.0.0.1", 0))
        receiver.settimeout(3)
        phase = Path(temp) / "phase"
        phase.write_text("missing")
        command = [sys.executable, "-I", "-B", "-u", __file__, "--fixture", str(script), str(phase),
                   str(receiver.getsockname()[1])]
        with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, encoding="utf-8") as proc:
            output = queue.Queue()
            def read_output():
                for line in proc.stdout:
                    output.put(line.strip())

            threading.Thread(target=read_output, daemon=True).start()

            def expect(prefix):
                end = time.monotonic() + 7
                while time.monotonic() < end:
                    line = output.get(timeout=max(.1, end - time.monotonic()))
                    if line.startswith(prefix):
                        return
                raise AssertionError(prefix)

            def complete_frame(z):
                end = time.monotonic() + 3
                while time.monotonic() < end:
                    packet = receiver.recv(4000)
                    assert len(packet) == sdk.SIZE and sdk.HEADER.unpack_from(packet)[:4] == (b"TGLV", 1, 16, 2776)
                    if all(packet[25 + 172*i] == 2 for i in range(13)) and sdk.XYZ.unpack_from(packet, 40)[2] == z:
                        for i in range(13):
                            offset = 40 + 172*i
                            assert list(sdk.XYZ.iter_unpack(packet[offset:offset+156])) == [(-i, i, z)] * 26
                        return
                raise AssertionError("Missing valid glove regions")

            try:
                expect("MISSING A, B, C, D, E, F, G")
                phase.write_text("busy")
                expect("SERIAL B is busy")
                phase.write_text("connected")
                expect("READY")
                complete_frame(123)
                phase.write_text("hold A")
                previous = None
                held = 0
                other_advanced = False
                deadline = time.perf_counter() + 2
                while time.perf_counter() < deadline:
                    packet = receiver.recv(4000)
                    _, _, _, _, frame, stamp, hdr, stride = sdk.HEADER.unpack_from(packet)
                    # Compare both A records including their original sequence, reply time and XYZ.
                    a = packet[hdr:hdr+2*stride]
                    b_seq = sdk.META.unpack_from(packet, hdr+2*stride)[4]
                    if previous and a == previous[2]:
                        assert frame == (previous[0] + 1) & 0xffffffff and stamp - previous[1] >= 19_990
                        held += 1
                        other_advanced |= b_seq != previous[3]
                        if held >= 6 and other_advanced:
                            break
                    else:
                        held = 0
                        other_advanced = False
                    previous = (frame, stamp, a, b_seq)
                else:
                    raise AssertionError("A slow channel prevented new whole-hand snapshots or B updates")
                phase.write_text("unplug")
                expect("DISCONNECTED")
                phase.write_text("reconnected")
                expect("READY")
                complete_frame(456)
                proc.stdin.close()
                assert proc.wait(2) == 0
                print("PASS late USB, partial port acquisition, independent latest/held regions, reconnect, 13 regions, parent pipe closed")
            finally:
                if proc.poll() is None:
                    proc.kill()


if __name__ == "__main__":
    script = Path(sys.argv[2] if sys.argv[1] == "--fixture" else sys.argv[1]).resolve()
    sys.path.insert(0, str(script.parent))
    if sys.argv[1] == "--fixture":
        fixture(script, Path(sys.argv[3]), sys.argv[4])
    else:
        check(script)
