"""CPU-only DTN1 replay. No camera, ADB, model or capture files are opened."""
import io
from pathlib import Path
import struct
import sys
from types import SimpleNamespace
import unittest

sys.path.insert(0, 'E:/WORK/dToF/tools/dual_snr_round2')
import experiment  # Load exactly the same frozen transport and its dependencies as preview.py.
import device
from wire import Frame, HEADER
sys.path.insert(0, str(Path(__file__).resolve().parent))
from preview_stream import PreviewStream, Recent, error_detail


BODY = bytes(range(256)) * 96  # Synthetic bytes. Test transport only.


def packet(stream, seq=226, first=9, second=9, **overrides):
    # Header from the interrupted session, with a fresh test token.
    delta = seq - 226
    f = Frame(b'DTN1', 1, 72, 72+len(BODY), seq, 1424920981804+delta*60_000_000,
              bytes.fromhex(stream.token), 32, 48, 11, 2, 0x42, 1, 55,
              first | second, first, second, (first | second) & ~1, 0,
              1000, 100, 6, 60, 2137038+delta)
    return HEADER.pack(*f._replace(**overrides)) + BODY


def replay(stream, *packets):
    stream.ready = True
    stream.tof_sock = SimpleNamespace(makefile=lambda *a, **kw: io.BytesIO(b''.join(packets)))
    requests = []
    def send(request):
        requests.append(struct.unpack('<Q', request)[0])
        if len(requests) == len(packets):
            stream.stop.set()
    stream.rgb_sock = SimpleNamespace(sendall=send)
    stream.tof()
    return requests


class PreviewTests(unittest.TestCase):
    def test_incident_and_recovery(self):
        old = device.Stream(None, triggered=True)
        with self.assertRaisesRegex(ValueError, 'warnings=8'):
            replay(old, packet(old))
        s = PreviewStream(None)
        requests = replay(s, packet(s, 225, 1, 1), packet(s), packet(s, 227, 1, 1))
        self.assertEqual([f[5] for f in s.t_log], [1, 9, 1])
        self.assertEqual((s.seen, s.observed[8]), (3, 1))
        for i, target in enumerate(requests):
            s.rgb_frames.append((i, target, 0, b'rgb', target))
            frame, pair = s.next_pair(i-1)
            self.assertEqual((frame.seq, frame.ns-target), (225+i, 30_000_000))
            self.assertEqual((pair[0], pair[-1]), (i, BODY))
        self.assertTrue(s.queue.empty())

    def test_independent_information_bits(self):
        s = PreviewStream(None)
        replay(s, packet(s, 226, 9, 1), packet(s, 227, 1, 17), packet(s, 228, 9, 17))
        self.assertEqual(s.observed, {8: 1, 16: 1, 24: 1})
        self.assertEqual([f[5] for f in s.t_log], [9, 17, 25])

    def test_bad_status_or_format_never_triggers_rgb(self):
        for changes in [dict(first=8), dict(second=0), dict(status=1), dict(warnings=0),
                        dict(first=3), dict(first=5), dict(second=33), dict(first=65),
                        dict(second=129), dict(fov=2), dict(layout=2), dict(dropped=1),
                        dict(token=b'x'*16), dict(nbytes=72), dict(iterations=900)]:
            with self.subTest(changes=changes):
                s = PreviewStream(None)
                with self.assertRaises(ValueError):
                    replay(s, packet(s, **changes))
                self.assertTrue(s.queue.empty())
                self.assertFalse(s.stop.is_set())

    def test_partial_payload(self):
        s = PreviewStream(None)
        with self.assertRaises(EOFError):
            replay(s, packet(s)[:-1])
        self.assertEqual(s.seen, 0)
        self.assertTrue(s.queue.empty())

    def test_sequence_and_clock_checks(self):
        for changes in [dict(seq=226), dict(seq=228), dict(ns=1424920981804), dict(tick=2137038)]:
            with self.subTest(changes=changes):
                s = PreviewStream(None)
                with self.assertRaisesRegex(ValueError, 'gap'):
                    replay(s, packet(s), packet(s, **dict({'seq': 227}, **changes)))
                self.assertEqual(s.seen, 1)

    def test_old_rgb_is_not_reused(self):
        s = PreviewStream(None)
        target, = replay(s, packet(s))
        s.rgb_frames.append((10, target+33_000_001, 0, b'rgb', target))
        self.assertIsNone(s.next_pair(9)[1])

    def test_diagnostics(self):
        entries = Recent()
        for i in range(5000):
            entries.append(i)
        self.assertEqual(entries[-1], 4999)
        self.assertLessEqual(len(entries), 2048)
        e = AssertionError(['Traceback (most recent call last):\n  File "device.py"\nEOFError: RGB stream closed\n'])
        self.assertEqual(error_detail(e), 'Benefit stream: EOFError: RGB stream closed')
        self.assertEqual(error_detail(ValueError('bad packet')), 'ValueError: bad packet')


if __name__ == '__main__':
    unittest.main()
