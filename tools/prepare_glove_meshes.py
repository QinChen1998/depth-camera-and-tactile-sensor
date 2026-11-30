"""Build the workbench PLY assets from the approved left and right hollowed STLs."""

import argparse
import math
from pathlib import Path
import struct


ROOT = Path(__file__).resolve().parents[1]
SOURCE_DIR = ROOT / "archives" / "cad" / "tactile_glove" / "hollowed"
ASSET_DIR = ROOT / "assets" / "tactile_glove"
MESHES = ("left_glove_hollow", "right_glove_hollow")
POCKET_SECTION_DEPTHS_MM = (1.5, 5., 18., 33., 43., 48., 50.5, 52.)


def read_stl(stl_path: Path):
    data = stl_path.read_bytes()
    if len(data) < 84:
        raise ValueError(f"Incomplete STL header in {stl_path}")
    (triangle_count,) = struct.unpack_from("<I", data, 80)
    if not 0 < triangle_count <= 100_000 or len(data) != 84 + 50 * triangle_count:
        raise ValueError(f"Invalid binary STL size in {stl_path}")

    vertex_indices = {}
    faces = bytearray()
    for triangle in struct.iter_unpack("<12fH", memoryview(data)[84:]):
        indices = []
        for i in (3, 6, 9):
            position = triangle[i:i + 3]
            if any(not math.isfinite(value) or abs(value) > 1000 for value in position):
                raise ValueError(f"Invalid position in {stl_path}")
            indices.append(vertex_indices.setdefault(position, len(vertex_indices)))
        faces.extend(struct.pack("<B3I", 3, *indices))
    if len(vertex_indices) > 100_000:
        raise ValueError(f"Too many vertices in {stl_path}")
    return vertex_indices, faces, triangle_count


def convert(stl_path: Path) -> bytes:
    vertices, faces, triangle_count = read_stl(stl_path)
    cuff_y = min(p[1] for p in vertices)
    levels = {
        depth: round(255 * (.26 + .74 * math.exp(-depth / 11)))
        for depth in POCKET_SECTION_DEPTHS_MM
    }
    # The final wrist pocket has 48 vertices in each recessed section and one closing vertex.
    # The rim and the exterior stay at full brightness.
    vertex_light = [levels.get(p[1] - cuff_y, 255) for p in vertices]
    if sum(light != 255 for light in vertex_light) != 48 * len(levels) + 1:
        raise ValueError(f"Expected the approved hollow cuff geometry in {stl_path}")

    header = (
        "ply\nformat binary_little_endian 1.0\n"
        f"element vertex {len(vertices)}\n"
        "property float x\nproperty float y\nproperty float z\nproperty uchar ambient\n"
        f"element face {triangle_count}\n"
        "property list uchar uint vertex_indices\nend_header\n"
    )
    # STL coordinates are interpreted in millimetres. Runtime PLY coordinates are in metres.
    positions = b"".join(
        struct.pack("<3fB", p[0] / 1000, p[1] / 1000, p[2] / 1000, light)
        for p, light in zip(vertices, vertex_light)
    )
    return header.encode("ascii") + positions + faces


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=ASSET_DIR)
    args = parser.parse_args()
    meshes = [(name, convert(SOURCE_DIR / f"{name}.stl")) for name in MESHES]
    args.output.mkdir(parents=True, exist_ok=True)
    for name, mesh in meshes:
        (args.output / f"{name}.ply").write_bytes(mesh)


if __name__ == "__main__":
    main()
