"""Validate the placed MicroRGBD assembly without Qt, a CAD installation or a device."""
from collections import Counter
from pathlib import Path
import math
import re
import struct
import unittest


ASSETS = Path(__file__).resolve().parents[1] / "assets/camera/microrgbd"
PARTS = ("body", "cover", "round_window", "rect_window")


def read_part(name):
    header, data = (ASSETS / (name + ".ply")).read_bytes().split(b"end_header\n", 1)
    count = int(re.search(rb"element vertex (\d+)", header)[1])
    points = list(struct.iter_unpack("<fff", data[:12*count]))
    triangles = list(struct.iter_unpack("<BIII", data[12*count:]))
    if len(triangles) != int(re.search(rb"element face (\d+)", header)[1]):
        raise ValueError("Incomplete MicroRGBD component " + name)
    return points, triangles


class MotionCameraMeshTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.parts = {name: read_part(name) for name in PARTS}

    def test_solids_are_closed_and_consistently_wound(self):
        for name, (points, triangles) in self.parts.items():
            with self.subTest(part=name):
                self.assertTrue(all(math.isfinite(v) for p in points for v in p))
                edges = Counter()
                volume6 = 0.
                for n, a, b, c in triangles:
                    self.assertEqual(n, 3)
                    self.assertEqual(len({a, b, c}), 3)
                    edges.update(((a, b), (b, c), (c, a)))
                    x, y, z = points[a]
                    u, v, w = points[b]
                    i, j, k = points[c]
                    volume6 += x*(v*k-w*j) + y*(w*i-u*k) + z*(u*j-v*i)
                self.assertGreater(volume6, 0)
                self.assertTrue(all(count == edges[b, a] == 1 for (a, b), count in edges.items()))
                # The housing has one through passage, the cover has two.
                holes = {"body": 1, "cover": 2}.get(name, 0)
                self.assertEqual(len(points) - len(edges)//2 + len(triangles), 2 - 2*holes)

    def test_assembly_centred_in_metres(self):
        points = [p for vertices, _ in self.parts.values() for p in vertices]
        for values, size in zip(zip(*points), (28.558607, 20., 15.)):
            self.assertAlmostEqual(1000*(max(values)-min(values)), size, places=3)
            self.assertAlmostEqual(max(values)+min(values), 0., places=7)

    def test_window_boundaries_coincide_with_front_cover(self):
        cover = set(self.parts["cover"][0])
        for name, width, height, sign in (("round_window", 8., 8., 1), ("rect_window", 6.1, 3.2, -1)):
            with self.subTest(part=name):
                points = self.parts[name][0]
                self.assertTrue(set(points).issubset(cover))
                x, y, z = zip(*points)
                self.assertTrue(all(sign*value > 0 for value in x))
                self.assertAlmostEqual(1000*(max(x)-min(x)), width, places=3)
                self.assertAlmostEqual(1000*(max(y)-min(y)), height, places=3)
                self.assertAlmostEqual(1000*min(z), 6.5, places=3)
                self.assertAlmostEqual(1000*max(z), 7.5, places=3)


if __name__ == "__main__":
    unittest.main()
