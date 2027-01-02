#!/usr/bin/env python3

import struct
import math
from pathlib import Path


REPO = Path(__file__).resolve().parent.parent
ASSET_DIR = REPO / "objects" / "wing_walker"
OBJ_PATH = ASSET_DIR / "wing_walker.obj"
SIGNAL_DATAREF = "bp/anim/wing_walker_signal"
EXPECTED_TEXTURES = ("wing_walker.png", "wing_walker_lit.png")


def png_dimensions(path):
    data = path.read_bytes()[:24]
    assert data[:8] == b"\x89PNG\r\n\x1a\n", path
    assert data[12:16] == b"IHDR", path
    return struct.unpack(">II", data[16:24])


def transform(m, point):
    return tuple(row[3] + sum(row[i]*point[i] for i in range(3)) for row in m)


def translate(m, shift):
    return [r[:3] + (v,) for r, v in zip(m, transform(m, shift))]


def rotate(m, axis, degrees):
    angle = math.radians(degrees)
    c, s = math.cos(angle), math.sin(angle)
    x, y, z = axis
    assert abs(math.hypot(x, y, z) - 1) < 1e-6
    cross = ((0, -z, y), (z, 0, -x), (-y, x, 0))
    rot = [[c*(i == j) + (1-c)*axis[i]*axis[j] + s*cross[i][j]
            for j in range(3)] for i in range(3)]
    return [tuple(sum(r[i]*rot[i][j] for i in range(3)) for j in range(3))
            + (r[3],) for r in m]


def sample(keys, value):
    for (a, v), (b, w) in zip(keys, keys[1:]):
        if a <= value <= b:
            return tuple(x + (y-x)*(value-a)/(b-a) for x, y in zip(v, w))
    raise AssertionError((keys[0], keys[-1], value))


def parse_obj(lines, indices):
    commands, refs = [], set()
    offset = 0
    for line in lines:
        if not line.startswith(("ANIM_", "TRIS", "LIGHT_PARAM")):
            continue
        op, *fields = line.split()
        if op == "TRIS":
            start, count = map(int, fields)
            assert start == offset and count > 0 and count % 3 == 0
            offset += count
            fields = (count // 3, set(indices[start:offset]))
        elif op.endswith("_begin") and op != "ANIM_begin":
            ref = fields.pop()
            refs.add(ref)
            keys = []
            fields = (ref, tuple(map(float, fields)), keys)
        elif op.endswith("_key"):
            t, *values = map(float, fields)
            assert not keys or keys[-1][0] < t
            assert all(map(math.isfinite, values))
            keys.append((t, values))
            continue
        elif op == "ANIM_trans":
            assert fields[:3] == fields[3:6] and fields[-1] == "none"
            fields = tuple(map(float, fields[:3]))
        elif op == "ANIM_hide":
            assert fields[2] == SIGNAL_DATAREF
            fields = tuple(map(float, fields[:2]))
        elif op == "LIGHT_PARAM":
            assert fields[0] == "full_custom_halo"
            fields = tuple(map(float, fields[1:4]))
        else:
            assert op in ("ANIM_begin", "ANIM_end", "ANIM_rotate_end", "ANIM_trans_end")
        commands.append((op, fields))
    assert offset == len(indices)
    assert refs == {"bp/anim/wing_walker_" + s for s in ("gesture", "stride", "turn", "gaze")}
    return commands


def pose(commands, vertices, signal, gesture, turn=0, stride=0, gaze=0):
    values = dict(gesture=gesture, turn=turn, stride=stride, gaze=gaze)
    matrix = [(1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0)]
    stack, points, lights, wands = [], [], [], []
    visible, triangles = True, 0
    for op, args in commands:
        if op == "ANIM_begin":
            stack.append((matrix, visible))
        elif op == "ANIM_end":
            matrix, visible = stack.pop()
        elif op == "ANIM_hide":
            visible &= not args[0] <= signal <= args[1]
        elif not visible:
            continue
        elif op == "ANIM_trans":
            matrix = translate(matrix, args)
        elif op in ("ANIM_rotate_begin", "ANIM_trans_begin"):
            ref, axis, keys = args
            v = sample(keys, values[ref.rsplit("_", 1)[-1]])
            matrix = rotate(matrix, axis, v[0]) if axis else translate(matrix, v)
        elif op == "TRIS":
            triangles += args[0]
            group = [transform(matrix, vertices[i]) + vertices[i][6:]
                     for i in sorted(args[1])]
            points.extend(group)
            wand = [p for p in group if p[3:] in ((.84375, .75), (.90625, .75))]
            if wand:
                wands.append(wand)
        elif op == "LIGHT_PARAM":
            lights.append(transform(matrix, args))
    assert not stack and triangles <= 10000
    if not signal:
        assert not points and not lights
        return []
    assert points and abs(min(p[1] for p in points)) <= .01
    assert (1.74 if stride else 1.8) < max(p[1] for p in points) < 2.6
    green = [p for p in points if p[3:] == (.90625, .75)]
    assert len(lights) == (signal == 3)
    if signal == 3:
        assert len(green) >= 20
        assert min(math.dist(p[:3], lights[0]) for p in green) < .02
    else:
        assert not green
    assert len(wands) == 2
    for wand in wands:
        assert len(wand) >= 20
        dx, dy, dz = [max(p[i] for p in wand)-min(p[i] for p in wand) for i in range(3)]
        if gesture == 1:
            assert abs(dx-dy) < .002
        if gesture == 0:
            assert dx > .25 and dy > .17 and min(p[1] for p in wand) > 1.9
        if gesture == 2 and signal == 3 and wand[0][3:] == (.90625, .75):
            assert dx < .04 and dz < .04 and dy > .28
            assert min(p[1] for p in wand) > 2
    return points


def test_animation(lines, vertices, indices):
    commands = parse_obj(lines, indices)
    pose(commands, vertices, 0, 0)
    for signal in (1, 2, 3):
        pose(commands, vertices, signal, signal-1)
    for i in range(1, 30):
        gesture = i/10
        pose(commands, vertices, 3 if 1 < gesture <= 2 else 2, gesture)
    rest = pose(commands, vertices, 2, 3)
    for i in range(1, 21):
        g = 3 + i / 20
        raised = pose(commands, vertices, 1, g)
        if i in (10, 20):
            expected = pose(commands, vertices, 1, 1 if i == 10 else 0)
            assert max(math.dist(a[:3], b[:3]) for a, b in zip(raised, expected)) < 1e-8
    groups = [args[1] for op, args in commands if op == "TRIS"]
    head = slice(len(groups[0]), len(groups[0]) + len(groups[1]))
    nose = min(range(head.start, head.stop), key=lambda i: rest[i][2])
    for angle in (-35, 35):
        look = pose(commands, vertices, 2, 3, gaze=angle)
        assert look[:head.start] == rest[:head.start] and look[head.stop:] == rest[head.stop:]
        assert (look[nose][0] - rest[nose][0]) * angle > 0
        assert abs(look[nose][1] - rest[nose][1]) < 1e-6
    for side in (-1, 1):
        for i in range(1, 21):
            p = pose(commands, vertices, 2, 3, turn=side*i/20)
            if i in (10, 20):
                assert max(math.dist(a[:3], b[:3]) for a, b in zip(rest, p)) < .001
            if i in (5, 15):
                assert max(math.dist(a[:3], b[:3]) for a, b in zip(rest, p)) > .04
    for i in range(1, 51):
        p = pose(commands, vertices, 2, 3, turn=1, stride=i/50)
        assert max(math.hypot(a[0], a[2]) for a in p) < .54
        if i == 50:
            assert max(math.dist(a[:3], b[:3]) for a, b in zip(rest, p)) < .001
        elif i == 25:
            assert max(math.dist(a[:3], b[:3]) for a, b in zip(rest, p)) > .20


def test_winding(vertices, indices):
    # Smoothed normals can disagree at isolated sharp joints.
    clockwise = 0
    for i in range(0, len(indices), 3):
        a, b, c = (vertices[j] for j in indices[i:i+3])
        u = [b[k]-a[k] for k in range(3)]
        v = [c[k]-a[k] for k in range(3)]
        cross = [u[j]*v[k]-u[k]*v[j] for j, k in ((1, 2), (2, 0), (0, 1))]
        clockwise += sum(cross[k]*(a[3+k]+b[3+k]+c[3+k]) for k in range(3)) < 0
    assert clockwise > .98 * (len(indices)//3), "OBJ8 requires clockwise faces"


def main():
    lines = OBJ_PATH.read_text(encoding="ascii").splitlines()
    assert lines[:3] == ["I", "800", "OBJ"]

    point_counts = next(line for line in lines
                        if line.startswith("POINT_COUNTS"))
    _, vertex_count, _, _, index_count = point_counts.split()
    vertex_count = int(vertex_count)
    index_count = int(index_count)

    vertex_lines = [line for line in lines if line.startswith("VT\t")]
    assert len(vertex_lines) == vertex_count
    vertices = [tuple(map(float,line.split()[1:])) for line in vertex_lines]
    for vertex in vertices:
        assert len(vertex) == 8 and all(math.isfinite(v) for v in vertex)
        assert abs(sum(v*v for v in vertex[3:6])-1) < .001
        assert all(0 <= v <= 1 for v in vertex[6:8])

    indices = []
    for line in lines:
        if line.startswith("IDX10\t") or line.startswith("IDX\t"):
            assert len(line.split()) == (11 if line.startswith("IDX10") else 2)
            indices.extend(int(value) for value in line.split()[1:])
    assert len(indices) == index_count
    assert min(indices) == 0
    assert max(indices) == vertex_count - 1

    assert vertex_count < index_count // 2, "Export should share identical vertex records"
    test_winding(vertices, indices)
    test_animation(lines, vertices, indices)

    assert "TEXTURE\twing_walker.png" in lines
    assert "TEXTURE_LIT\twing_walker_lit.png" in lines

    for texture_name in EXPECTED_TEXTURES:
        texture_path = ASSET_DIR / texture_name
        width, height = png_dimensions(texture_path)
        assert width > 0 and height > 0
        assert width & (width - 1) == 0
        assert height & (height - 1) == 0

    attribution = (ASSET_DIR / "ATTRIBUTION.txt").read_text(
        encoding="utf-8")
    assert "Jungle Jim" in attribution
    assert "creativecommons.org/licenses/by/4.0" in attribution
    assert "Jonathan Harris" in attribution and "AutoGate" in attribution
    assert "creativecommons.org/licenses/by/3.0" in attribution
    assert "Changes made for BetterPushback" in attribution

    header = (REPO / "src" / "wing_walker.h").read_text(encoding="utf-8")
    runtime = (REPO / "src" / "wing_walker.c").read_text(encoding="utf-8")
    plugin = (REPO / "src" / "xplane.c").read_text(encoding="utf-8")
    assert (f'#define WING_WALKER_SIGNAL_DATAREF "{SIGNAL_DATAREF}"'
            in header)
    assert "#define WING_WALKER_NOSE_CLEARANCE 27.432 /* 30 yards */" in runtime
    assert "WING_WALKER_SIGNAL_DATAREF," in runtime
    assert "dr_create_f(&wing_walker_signal_dr" in plugin
    assert "dr_delete(&wing_walker_signal_dr);" in plugin
    for name in ("GESTURE", "TURN", "STRIDE", "GAZE"):
        ref = f"WING_WALKER_{name}_DATAREF"
        assert f'#define {ref} "bp/anim/wing_walker_{name.lower()}"' in header
        assert f"{ref}," in runtime and f"{ref});" in plugin
        assert f"dr_delete(&wing_walker_{name.lower()}_dr);" in plugin

    print("wing walker asset tests passed")


if __name__ == "__main__":
    main()
