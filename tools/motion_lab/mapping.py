"""Shared bounded voxel accumulation and binary PLY writer for offline sessions."""
import numpy as np


class Map:
    """A bounded metric map. Callers keep estimated and measured points separate."""
    def __init__(self, cell_size=.008):
        self.cell_size = cell_size
        self.cells = {}
        self.full = False

    def add(self, xyz, colors, pose):
        _, rotation, translation = pose
        world = xyz @ rotation.T + translation
        keys = np.floor(world/self.cell_size).astype(np.int64)
        data = np.column_stack([world, colors, np.ones(len(xyz))])
        for key, vector in zip(keys, data):
            k = tuple(key)
            if k in self.cells:
                self.cells[k] += vector
            elif len(self.cells)<500000:
                self.cells[k] = vector.copy()
            else:
                self.full = True

    def save(self, path):
        samples = np.asarray([v for v in self.cells.values() if v[6]>=2])
        if not len(samples):
            return 0
        values = samples[:, :6]/samples[:, 6:7]
        points = np.empty(len(samples), dtype=[("xyz", "<f4", 3), ("rgb", "u1", 3)])
        points["xyz"] = values[:, :3]
        points["rgb"] = np.clip(np.rint(values[:, 3:]), 0, 255)
        header = ("ply\nformat binary_little_endian 1.0\ncomment RGB optical coordinates in metres\n"
                  "element vertex %d\nproperty float x\nproperty float y\nproperty float z\n"
                  "property uchar red\nproperty uchar green\nproperty uchar blue\nend_header\n" % len(samples))
        with path.open("wb") as out:
            out.write(header.encode("ascii"))
            out.write(points.tobytes())
        return len(points)
