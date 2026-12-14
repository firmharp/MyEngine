"""Generate the original forest meshes and textures committed with Sandbox (Pillow)."""

from math import cos, pi, sin, tau
from pathlib import Path
from random import Random

from PIL import Image


ROOT = Path(__file__).resolve().parents[1] / "assets" / "models" / "forest"
RNG = Random(73012)


class Mesh:
    def __init__(self):
        self.lines = ["# Procedurally authored for MyEngine", "mtllib forest.mtl"]
        self.count = 0

    def material(self, name):
        self.lines.append(f"usemtl {name}")

    def face(self, points, uvs):
        for x, y, z in points:
            self.lines.append(f"v {x:.5f} {y:.5f} {z:.5f}")
        for u, v in uvs:
            self.lines.append(f"vt {u:.4f} {v:.4f}")
        indices = range(self.count + 1, self.count + 1 + len(points))
        self.lines.append("f " + " ".join(f"{i}/{i}" for i in indices))
        self.count += len(points)

    def save(self, name):
        (ROOT / f"{name}.obj").write_text("\n".join(self.lines) + "\n", encoding="ascii")


def trunk(mesh, height, radius):
    mesh.material("bark")
    levels = [(0, radius * 1.38), (0.16, radius), (height * 0.57, radius * 0.62),
              (height * 0.89, radius * 0.25), (height, 0.014)]
    for (bottom, lower), (top, upper) in zip(levels, levels[1:]):
        for side in range(7):
            a, b = side * tau / 7, (side + 1) * tau / 7
            mesh.face([(lower * cos(a), bottom, lower * sin(a)),
                       (upper * cos(a), top, upper * sin(a)),
                       (upper * cos(b), top, upper * sin(b)),
                       (lower * cos(b), bottom, lower * sin(b))],
                      [(side / 7, bottom / 3), (side / 7, top / 3),
                       ((side + 1) / 7, top / 3), ((side + 1) / 7, bottom / 3)])


def conifer(name, height, radius, crown, base, tiers):
    mesh = Mesh()
    trunk(mesh, height, radius)
    branches = []
    for tier in range(tiers):
        t = tier / tiers
        y = height * (base + (0.92 - base) * t)
        width = crown * (1.0 - t) ** 0.8
        for branch in range(6):
            angle = tau * (branch / 6 + tier * 0.104) + RNG.uniform(-0.18, 0.18)
            branches.append((angle, y + RNG.uniform(-0.22, 0.22), width * RNG.uniform(0.72, 1.2)))

    def point(angle, distance, y, side=0):
        return (cos(angle) * distance - sin(angle) * side, y,
                sin(angle) * distance + cos(angle) * side)

    for angle, y, length in branches:
        width = length * 0.03
        mesh.face([point(angle, radius / 2, y, -width), point(angle, radius / 2, y, width),
                   point(angle, length * 0.87, y - length * 0.12)],
                  [(0.3, 0), (0.6, 0), (0.5, 1)])

    mesh.material("needles" if name == "pine" else "spruce")
    for angle, y, length in branches:
        # Uneven, tapering fans along each branch form the canopy silhouette.
        for start, end, flare in ((0.16, 0.77, 0.19), (0.51, 1.02, 0.14)):
            ridge = point(angle, length * (start + 0.13), y + length * 0.16)
            tip = point(angle, length * end, y - length * RNG.uniform(0.06, 0.19))
            for side in (-1, 1):
                wing = point(angle, length * (start + 0.24), y - length * 0.07, side * length * flare)
                notch = point(angle, length * (end - 0.12), y - length * 0.14, side * length * flare * 0.54)
                vertices = [ridge, wing, notch, tip]
                uv = [(0.20, 0.1), (0.62, 0.35), (0.38, 0.7), (0.86, 0.95)]
                if side < 0:
                    vertices.reverse()
                    uv.reverse()
                mesh.face(vertices, uv)
    mesh.save(name)


def fern():
    mesh = Mesh()
    mesh.material("understory")
    for i in range(9):
        angle = i * tau / 9 + RNG.uniform(-0.22, 0.22)
        length = RNG.uniform(0.47, 0.91)

        def leaf_point(s, side=0):
            distance = length * s
            return (cos(angle) * distance - sin(angle) * side,
                    length * (1.37 * s - 0.96 * s * s),
                    sin(angle) * distance + cos(angle) * side)

        for segment in range(1, 7):
            s = segment / 8
            width = sin(pi * s) * length * 0.24
            for sign in (-1, 1):
                points = [leaf_point(s - 0.09), leaf_point(s + 0.02, width * sign),
                          leaf_point(s + 0.19, width * sign * 0.7), leaf_point(s + 0.12)]
                uvs = [(0, 0), (0.75, 0.45), (1, 0.85), (0.2, 0.95)]
                if sign < 0:
                    points.reverse()
                    uvs.reverse()
                mesh.face(points, uvs)
    mesh.save("fern")


def rock():
    mesh = Mesh()
    mesh.material("stone")
    rings = []
    for height, radius in ((-0.08, 0.66), (0.23, 0.86), (0.55, 0.52), (0.69, 0.18)):
        ring = []
        for side in range(7):
            angle = tau * side / 7
            size = radius * RNG.uniform(0.82, 1.20)
            ring.append((size * cos(angle) + height * 0.24, height + RNG.uniform(-0.07, 0.07),
                         size * sin(angle) * 0.72))
        rings.append(ring)
    for row, (lower, upper) in enumerate(zip(rings, rings[1:])):
        for side in range(7):
            following = (side + 1) % 7
            mesh.face([lower[side], upper[side], upper[following], lower[following]],
                      [(side / 7, row / 3), (side / 7, (row + 1) / 3),
                       ((side + 1) / 7, (row + 1) / 3), ((side + 1) / 7, row / 3)])
    mesh.face(list(reversed(rings[-1])), [(0.5 + cos(i * tau / 7) * 0.5,
              0.5 + sin(i * tau / 7) * 0.5) for i in reversed(range(7))])
    mesh.save("rock")


def path_center(z):
    return 1.7 * sin((z - 25) * 0.065) + 0.6 * sin(z * 0.14)


def ground():
    mesh = Mesh()
    mesh.material("floor")
    mesh.face([(-128, 0, -128), (-128, 0, 128), (128, 0, 128), (128, 0, -128)],
              [(0, 0), (0, 64), (64, 64), (64, 0)])
    mesh.save("floor")
    mesh = Mesh()
    mesh.material("trail")
    for z in range(-128, 128):
        def edge(at, side):
            width = 1.45 + 0.23 * sin(at * 0.42) + 0.12 * sin(at * 1.31 + side)
            return path_center(at) + side * width, 0, at

        mesh.face([edge(z, -1), edge(z + 1, -1), edge(z + 1, 1), edge(z, 1)],
                  [(0, z / 3), (0, (z + 1) / 3), (1, (z + 1) / 3), (1, z / 3)])
    mesh.save("trail")


def texture(name, base, detail, bark=False):
    image = Image.new("RGB", (128, 128))
    blobs = [[RNG.uniform(-1, 1) for _ in range(8)] for _ in range(8)]
    for y in range(128):
        for x in range(128):
            a, b = x / 16, y / 16
            u, v = int(a), int(b)
            du, dv = a - u, b - v
            row0 = blobs[v][u] * (1 - du) + blobs[v][(u + 1) % 8] * du
            row1 = blobs[(v + 1) % 8][u] * (1 - du) + blobs[(v + 1) % 8][(u + 1) % 8] * du
            grain = 0.59 * (row0 * (1 - dv) + row1 * dv) + RNG.uniform(-0.32, 0.32)
            if bark:
                grain += cos(x * tau * 14 / 128 + 1.1 * sin(y * tau / 128)) * 0.37
            image.putpixel((x, y), tuple(max(0, min(255, int(c + d * grain))) for c, d in zip(base, detail)))
    image.save(ROOT / f"{name}.png")


ROOT.mkdir(parents=True, exist_ok=True)
materials = {
    "bark": ((91, 76, 58), (79, 67, 55)),
    "needles": ((53, 83, 49), (44, 57, 36)),
    "spruce": ((53, 76, 64), (42, 51, 42)),
    "understory": ((81, 111, 49), (60, 73, 40)),
    "floor": ((71, 77, 47), (55, 60, 42)),
    "trail": ((111, 102, 83), (49, 45, 41)),
}
(ROOT / "forest.mtl").write_text(
    "# Diffuse textures for the original MyEngine forest\n"
    + "\n".join(f"newmtl {name}\nKd 1 1 1\nmap_Kd {name}.png\n" for name in materials),
    encoding="ascii",
)
for name, (base, detail) in materials.items():
    texture(name, base, detail, name == "bark")
conifer("pine", 12.3, 0.29, 2.85, 0.39, 8)
conifer("spruce", 9.2, 0.23, 2.17, 0.24, 7)
fern()
ground()
with (ROOT / "forest.mtl").open("a", encoding="ascii") as material_file:
    material_file.write("\nnewmtl stone\nKd 1 1 1\nmap_Kd stone.png\n")
texture("stone", (84, 87, 75), (69, 64, 53))
rock()
