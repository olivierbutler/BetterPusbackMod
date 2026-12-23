#!/usr/bin/env python3
"""Transfer the original BPB AST-3F driver poses into the TEVY OBJ8 asset.

Run against the pre-driver TEVY OBJ8/atlas and the shipped AST-3F OBJ8/textures.
Only visual geometry, texture coordinates and draw commands are changed.
The original AST-3F artwork remains attributed to Saso Kiselkov (CDDL 1.0).
"""
import argparse
from pathlib import Path

import numpy as np


BODY_COUNT = 42132
GLASS_UV = (0.5078125, 0.8984375)
# The original TEVY cabin faces the towbar. Turn its existing seat around
# and move the swivel to the middle of the cabin for the BPB forward axis.
SEAT_ORIGINAL = np.array((0.0, 1.64, -1.034))
SEAT_PIVOT = np.array((0.0, 1.64, -0.85))
DRIVER_SCALE = 0.94
DRIVER_OFFSET = np.array((0.0, 0.025, -0.065))
DONOR_SEAT_PIVOT = np.array((0.16333422, 0.16405144, -2.45108938))
# Inboard of the right-hand front window, with a clear view past the
# external HVAC unit. BPB uses forward-positive Z, unlike OBJ8.
CAM_POS = (0.42, 2.55, 1.44)
# Welded triangle islands in the original exported body mesh, identified by
# their first triangle and size: pedestal, armrests/controls, cushion/back.
SEAT_ISLANDS = {
    2500: 108, 2608: 108, 2716: 108,
    10298: 28, 10324: 12, 10336: 12, 10342: 28,
    10448: 28, 10470: 12, 10502: 12, 10532: 28,
    13532: 108, 13640: 44, 13684: 108, 13792: 108, 13900: 108,
}
STEERING_COLUMN = (2050, 36)
STEERING_WHEEL = (10520, 384)
STEERING_FLOOR_MOUNT = np.array((0.0, -0.11, -0.70))
DONOR_CROP = (0, 3000, 448, 3600)
DONOR_DEST = (2208, 704)
PAD = 8


class Obj:
    def __init__(self, path):
        self.lines = path.read_text().splitlines()
        self.vertex_lines = [s for s in self.lines if s.split()[:1] == ["VT"]]
        self.vertices = np.array([list(map(float, s.split()[1:9]))
                                  for s in self.vertex_lines])
        self.indices = np.array([int(n) for s in self.lines
                                 if s.split()[:1] in (["IDX"], ["IDX10"])
                                 for n in s.split()[1:]])
        counts = next(s.split()[1:] for s in self.lines
                      if s.split()[:1] == ["POINT_COUNTS"])
        assert tuple(map(int, counts)) == (len(self.vertices), 0, 0, len(self.indices))
        assert np.isfinite(self.vertices).all()
        assert self.indices.min() >= 0 and self.indices.max() < len(self.vertices)

    def block(self, begin, end):
        a = self.lines.index("# 1 Object: " + begin)
        b = self.lines.index("# 1 Object: " + end, a + 1)
        return self.lines[a:b]

    def primitives(self, lines):
        """Use exporter labels, not guessed geometry from unrelated TRIS."""
        name = None
        result = {}
        for line in lines:
            s = line.strip()
            if s.startswith("# PRIMITIVE: "):
                name = s[len("# PRIMITIVE: "):].split("\t")[0]
            elif s.startswith("TRIS\t"):
                assert name is not None and name not in result, name
                start, count = map(int, s.split()[1:])
                result[name] = self.vertices[self.indices[start:start + count]].copy()
        return result


def ranges(mask):
    """Consecutive triangle ranges, retaining original index offsets."""
    starts = np.flatnonzero(mask & ~np.r_[False, mask[:-1]])
    ends = np.flatnonzero(mask & ~np.r_[mask[1:], False]) + 1
    return [(int(a * 3), int((b - a) * 3)) for a, b in zip(starts, ends)]


def welded_islands(triangles):
    parents = {}

    def find(p):
        parents.setdefault(p, p)
        while parents[p] != p:
            parents[p] = parents[parents[p]]
            p = parents[p]
        return p

    keys = [[tuple(p) for p in t] for t in triangles.round(5)]
    for tri in keys:
        for p in tri[1:]:
            parents[find(p)] = find(tri[0])
    groups = {}
    for i, tri in enumerate(keys):
        groups.setdefault(find(tri[0]), []).append(i)
    return {g[0]: g for g in groups.values()}


def fmt_vertex(v):
    return "VT\t" + "\t".join(f"{x:.9g}" for x in v)


def seat_frame(v):
    v = v.copy()
    v[:, :3] -= SEAT_ORIGINAL
    v[:, [0, 2, 3, 5]] *= -1
    return v


def bounds_center(points):
    return (points.min(0) + points.max(0)) / 2


def principal_axis(points, index):
    axis = np.linalg.eigh(np.cov(np.unique(points.round(6), axis=0).T))[1][:, index]
    return axis * np.sign(axis[1])


def rotation_x(angle):
    c, s = np.cos(angle), np.sin(angle)
    return np.array(((1, 0, 0), (0, c, -s), (0, s, c)))


def yz_angle(vector):
    return np.arctan2(vector[2], vector[1])


def transform_geometry(vertices, origin, destination, linear):
    v = vertices.copy()
    v[:, :3] = (v[:, :3] - origin) @ linear.T + destination
    v[:, 3:6] = v[:, 3:6] @ np.linalg.inv(linear)
    v[:, 3:6] /= np.linalg.norm(v[:, 3:6], axis=1)[:, None]
    return v


def fit_steering(wheel, column, donor):
    """Keep the original TEVY wheel but match the donor's grip geometry."""
    wheel = seat_frame(wheel)
    column = seat_frame(column)
    reference = donor.primitives(donor.block("Steering wheel (front", "Rear wiper"))
    target = (reference["Steering wheel (front"][:, :3] - DONOR_SEAT_PIVOT)
    target = target * DRIVER_SCALE + DRIVER_OFFSET
    center = bounds_center(target)
    normal = principal_axis(wheel[:, :3], 0)
    target_normal = principal_axis(target, 0)
    scale = np.ptp(target[:, 0]) / np.ptp(wheel[:, 0])
    wheel = transform_geometry(wheel, bounds_center(wheel[:, :3]), center,
                               rotation_x(yz_angle(target_normal) - yz_angle(normal)) * scale)

    # Extend the original column from the cabin floor to the relocated hub.
    # Its lower mount and wheel share the driver's swivel transform.
    axis = principal_axis(column[:, :3], 2)
    projected = column[:, :3] @ axis
    bottom = column[projected < projected.min() + .001, :3].mean(0)
    top = column[projected > projected.max() - .001, :3].mean(0)
    source_axis = (top - bottom) / np.linalg.norm(top - bottom)
    target_axis = center - STEERING_FLOOR_MOUNT
    axial_scale = np.linalg.norm(target_axis) / np.linalg.norm(top - bottom)
    target_axis /= np.linalg.norm(target_axis)
    radial_scale = .8
    stretch = radial_scale * np.eye(3) + (axial_scale - radial_scale) * np.outer(source_axis, source_axis)
    column = transform_geometry(column, bottom, STEERING_FLOOR_MOUNT,
                                rotation_x(yz_angle(target_axis) - yz_angle(source_axis)) @ stretch)
    return wheel, column


def add_texture(base, donor, lit, dest):
    from PIL import Image

    atlas = np.array(Image.open(base).convert("RGBA"))
    assert atlas.shape == (2048, 4096, 4)
    x0, y0, x1, y1 = DONOR_CROP
    x, y = DONOR_DEST
    region = (slice(y - PAD, y + y1 - y0 + PAD),
              slice(x - PAD, x + x1 - x0 + PAD))
    # This unused area must not overwrite an existing TEVY texture island.
    assert np.all(atlas[region] == atlas[region][0, 0])
    tex = np.array(Image.open(donor).convert("RGBA"))
    assert tex.shape == (4096, 4096, 4)
    atlas[region] = np.pad(tex[y0:y1, x0:x1], ((PAD, PAD), (PAD, PAD), (0, 0)),
                           mode="edge")
    # Existing glass uses a flat colour tile, isolated from other materials.
    gx, gy = int(GLASS_UV[0] * 4096), int((1 - GLASS_UV[1]) * 2048)
    glass = atlas[gy - 16:gy + 16, gx - 16:gx + 16]
    assert np.all(glass == glass[0, 0])
    glass[:, :, 3] = 45
    Image.fromarray(atlas).save(dest / "tevy-towbar-day.png")
    # Preserve the donor's emissive night-stick texture; existing TEVY
    # lighting continues to be driven by its original LIGHT commands.
    # X-Plane adds LIT alpha to albedo alpha. Non-emissive areas (including
    # the translucent windows) must contribute zero alpha as well as RGB.
    glow = np.zeros_like(atlas)
    tex_lit = np.array(Image.open(lit).convert("RGBA"))
    assert tex_lit.shape == (4096, 4096, 4)
    glow[region] = np.pad(tex_lit[y0:y1, x0:x1], ((PAD, PAD), (PAD, PAD), (0, 0)),
                          mode="edge")
    Image.fromarray(glow).save(dest / "tevy-towbar-lit.png")


def integrate(base_obj, donor_obj, dest):
    base, donor = Obj(base_obj), Obj(donor_obj)
    assert len(base.vertices) == 103278 and np.array_equal(base.indices, np.arange(103278))
    assert not any("bp/anim/clear_signal" in line for line in base.lines)
    tri = base.vertices[base.indices[:BODY_COUNT], :3].reshape(-1, 3, 3)
    islands = welded_islands(tri)
    seat = np.zeros(len(base.indices) // 3, dtype=bool)
    for first, count in SEAT_ISLANDS.items():
        assert len(islands[first]) == count, (first, count)
        seat[islands[first]] = True
    seat_indices = base.indices[np.repeat(seat, 3)]
    assert len(seat_indices) == 3 * sum(SEAT_ISLANDS.values())
    seat_xyz = base.vertices[seat_indices, :3]
    assert np.all(seat_xyz.min(0) >= (-.44, 1.52, -1.45))
    assert np.all(seat_xyz.max(0) <= (.44, 2.75, -.60))
    # The donor's neutral driver faces -Z. Rotate the seat from its original
    # +Z orientation into the same local frame; preserve its UVs/material.
    for index, v in zip(seat_indices, seat_frame(base.vertices[seat_indices])):
        base.vertex_lines[index] = fmt_vertex(v)

    def island_indices(island):
        first, count = island
        assert len(islands[first]) == count
        return base.indices[(np.array(islands[first])[:, None] * 3 +
                             np.arange(3)).ravel()]

    wheel_indices = island_indices(STEERING_WHEEL)
    column_indices = island_indices(STEERING_COLUMN)
    wheel, column = fit_steering(base.vertices[wheel_indices],
                                 base.vertices[column_indices], donor)
    for indices, geometry in ((wheel_indices, wheel), (column_indices, column)):
        assert not seat[indices // 3].any()
        seat[indices // 3] = True
        for index, v in zip(indices, geometry):
            base.vertex_lines[index] = fmt_vertex(v)

    glass_vertices = np.all(np.isclose(base.vertices[:, 6:], GLASS_UV,
                                       atol=1e-8, rtol=0), axis=1)
    glass = glass_vertices[base.indices].reshape(-1, 3)
    assert np.all(glass.any(1) == glass.all(1)) and glass.sum() == 30
    glass = glass.all(1)
    assert not (glass & seat).any()

    commands = []
    first_idx = next(i for i, s in enumerate(base.lines) if s.split()[:1] == ["IDX10"])
    first_cmd = next(i for i, s in enumerate(base.lines[first_idx:], first_idx)
                     if s.split()[:1] == ["TRIS"])
    for line in base.lines[first_cmd:]:
        a = line.split()
        if a[:1] == ["TRIS"]:
            start, count = map(int, a[1:])
            local = (seat | glass)[start // 3:(start + count) // 3]
            if local.any():
                for s, n in ranges(~local):
                    commands.append(f"TRIS\t{start + s} {n}")
                continue
        commands.append(line)

    vertices = base.vertex_lines[:]
    extra_indices = []

    def add(part, offset):
        v = part.copy()
        v[:, :3] = v[:, :3] * DRIVER_SCALE + offset
        v[:, 3:6] /= np.linalg.norm(v[:, 3:6], axis=1)[:, None]
        u, y = v[:, 6] * 4096, (1 - v[:, 7]) * 4096
        x0, y0, x1, y1 = DONOR_CROP
        assert np.all((u >= x0) & (u <= x1) & (y >= y0) & (y <= y1))
        v[:, 6] = (u - x0 + DONOR_DEST[0]) / 4096
        v[:, 7] = 1 - (y - y0 + DONOR_DEST[1]) / 2048
        start = len(base.indices) + len(extra_indices)
        extra_indices.extend(range(len(vertices), len(vertices) + len(v)))
        vertices.extend(fmt_vertex(a) for a in v)
        return f"TRIS\t{start} {len(v)}"

    seated = donor.primitives(donor.block("Cab chair", "Radio"))
    assert set(seated) == {"Cab chair", "Driver torso", "Driver arms", "Driver head", "Driver legs"}
    commands += ["", "# AST-3F driver, seated in the TEVY swivel seat",
                 "ANIM_begin",
                 "ANIM_trans\t" + " ".join(f"{a:g}" for a in list(SEAT_PIVOT) * 2),
                 "ANIM_rotate_begin\t0 1 0 bp/anim/driver_orientation",
                 "ANIM_rotate_key\t0 0", "ANIM_rotate_key\t0.5 -90",
                 "ANIM_rotate_key\t1 -180", "ANIM_rotate_end"]
    commands += [f"TRIS\t{s} {n}" for s, n in ranges(seat)]
    commands += ["ANIM_begin", "ANIM_hide\t-1 -1 bp/anim/clear_signal",
                 "ANIM_hide\t1 1 bp/anim/clear_signal"]
    for name in ("Driver torso", "Driver arms", "Driver head", "Driver legs"):
        commands.append("# " + name)
        commands.append(add(seated[name], DRIVER_OFFSET))
    commands += ["ANIM_end", "ANIM_end"]

    for side, sign, end in (("left", -1, "Driver torso (clear right)"),
                            ("right", 1, "Rear wheel")):
        poses = donor.primitives(donor.block(f"Driver torso (clear {side})", end))
        torso = f"Driver torso (clear {side})"
        legs = f"Driver legs (clear {side})"
        # Locate both standing poses on the apron beside the rear half of
        # the TEVY, clear of the wheels/body and visible from the aircraft.
        center = (poses[torso][:, :3].min(0) + poses[torso][:, :3].max(0)) / 2
        offset = np.array((sign * 2.25 - center[0] * DRIVER_SCALE,
                           -poses[legs][:, 1].min() * DRIVER_SCALE,
                           1.7 - center[2] * DRIVER_SCALE))
        commands += ["", f"# AST-3F pin presentation ({side})", "ANIM_begin",
                     "ANIM_hide\t-1 1 bp/anim/clear_signal",
                     f"ANIM_show\t{sign} {sign} bp/anim/clear_signal"]
        for name in (torso, f"Gear pin ({side})", f"Night stick ({side})",
                     f"RBF flag (clear {side})", f"Driver arms (clear {side})",
                     f"Driver head (clear {side})", legs):
            commands.append("# " + name)
            if name.startswith("Night stick"):
                commands += ["ANIM_begin", "ANIM_hide\t5 90 sim/graphics/scenery/sun_pitch_degrees"]
            commands.append(add(poses[name], offset))
            if name.startswith("Night stick"):
                commands.append("ANIM_end")
        commands.append("ANIM_end")

    # OBJ8 draws in command order: render the transparent windows after the
    # driver, seat and all opaque geometry (including original light rig).
    commands += ["", "# Translucent TEVY cabin glazing (draw last)"]
    commands += [f"TRIS\t{s} {n}" for s, n in ranges(glass)]
    indices = list(base.indices) + extra_indices
    header = base.lines[:next(i for i, s in enumerate(base.lines) if s.startswith("VT\t"))]
    for i, line in enumerate(header):
        if line.startswith("POINT_COUNTS\t"):
            header[i] = f"POINT_COUNTS\t{len(vertices)}\t0\t0\t{len(indices)}"
    texture_idx = next(i for i, s in enumerate(header) if s.startswith("TEXTURE\t"))
    header.insert(texture_idx + 1, "TEXTURE_LIT\ttevy-towbar-lit.png")
    idx_lines = ["IDX10\t" + "\t".join(map(str, indices[i:i+10]))
                 for i in range(0, len(indices) // 10 * 10, 10)]
    idx_lines += [f"IDX\t{n}" for n in indices[len(indices) // 10 * 10:]]
    path = dest / "tevy-towbar-animated.obj"
    path.write_text("\n".join(header + vertices + [""] + idx_lines + [""] + commands) + "\n")
    print(f"{seat.sum()} seat and steering, {glass.sum()} glass, "
          f"{len(extra_indices) // 3} added driver triangles; cam_pos {' '.join(map(str, CAM_POS))}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", type=Path, required=True, help="directory with original TEVY OBJ/atlas")
    parser.add_argument("--donor", type=Path, required=True, help="AST-3F.tug directory")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    texture = args.donor / "liveries/generic.livery"
    integrate(args.base / "tevy-towbar-animated.obj", args.donor / "AST-3F.obj", args.out)
    add_texture(args.base / "tevy-towbar-day.png", texture / "AST-3F_tex.png",
                texture / "AST-3F_lit.png", args.out)


if __name__ == "__main__":
    main()
