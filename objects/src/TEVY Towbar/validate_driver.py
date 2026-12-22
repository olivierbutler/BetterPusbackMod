#!/usr/bin/env python3
"""Read back OBJ8 draw order, animation gates, geometry and atlas integrity."""
import argparse
from pathlib import Path
import math

import numpy as np

from integrate_driver import (Obj, GLASS_UV, DONOR_CROP, DONOR_DEST, PAD,
                              CAM_POS, BODY_COUNT, STEERING_WHEEL,
                              STEERING_COLUMN, welded_islands)


def transform_translation(xyz):
    m = np.eye(4)
    m[:3, 3] = xyz
    return m


def transform_rotation(axis, degrees):
    x, y, z = np.asarray(axis) / np.linalg.norm(axis)
    a = math.radians(degrees)
    cross = np.array(((0, -z, y), (z, 0, -x), (-y, x, 0)))
    m = np.eye(4)
    m[:3, :3] = (np.eye(3) * math.cos(a) + np.outer((x, y, z), (x, y, z)) *
                  (1 - math.cos(a)) + cross * math.sin(a))
    return m


def opaque_ray_distance(triangles, origin, direction):
    a, b, c = triangles[:, 0], triangles[:, 1], triangles[:, 2]
    e1, e2 = b - a, c - a
    h = np.cross(direction, e2)
    det = (e1 * h).sum(1)
    valid = np.abs(det) > 1e-9
    f = np.divide(1, det, out=np.zeros_like(det), where=valid)
    s = origin - a
    u = f * (s * h).sum(1)
    q = np.cross(s, e1)
    v = f * (direction * q).sum(1)
    t = f * (e2 * q).sum(1)
    hit = valid & (u >= -1e-7) & (v >= -1e-7) & (u + v <= 1 + 1e-7) & (t > 1e-7)
    return t[hit].min(initial=np.inf)


class Scene(Obj):
    def __init__(self, path):
        super().__init__(path)
        self.commands = [s for s in self.lines
                         if s.strip().startswith(("ANIM_", "LIGHT_", "TRIS"))]

    def draws(self, refs=None):
        refs = {"bp/anim/front_steer": 0.5,
                "sim/graphics/scenery/sun_pitch_degrees": 45} | (refs or {})
        # Transform, inherited hide, hide in the current group.
        stack = [(np.eye(4), False, False)]
        commands = iter(self.commands)
        draws, lights = [], []
        for line in commands:
            a = line.split()
            if not a:
                continue
            m, inherited, local = stack[-1]
            k = a[0]
            if k == "ANIM_begin":
                stack.append((m.copy(), inherited or local, False))
            elif k == "ANIM_end":
                stack.pop()
            elif k in ("ANIM_hide", "ANIM_show"):
                if float(a[1]) <= refs.get(a[3], 0) <= float(a[2]):
                    stack[-1] = (m, inherited, k == "ANIM_hide")
            elif k == "ANIM_trans":
                assert a[1:4] == a[4:7]
                stack[-1] = (m @ transform_translation(list(map(float, a[1:4]))), inherited, local)
            elif k == "ANIM_rotate_begin":
                keys = []
                for key in commands:
                    b = key.split()
                    if b[0] == "ANIM_rotate_end":
                        break
                    assert b[0] == "ANIM_rotate_key"
                    keys.append(tuple(map(float, b[1:])))
                assert len(keys) >= 2 and np.all(np.diff([k[0] for k in keys]) > 0)
                angle = np.interp(refs.get(a[-1], 0), *zip(*keys))
                stack[-1] = (m @ transform_rotation(list(map(float, a[1:4])), angle), inherited, local)
            elif k == "TRIS":
                s, n = map(int, a[1:])
                assert s % 3 == n % 3 == 0 and n > 0
                draws.append((s, n, m.copy(), inherited or local))
            elif k.startswith("LIGHT_") and not (inherited or local):
                lights.append((tuple(a), m.copy()))
        assert len(stack) == 1
        assert sorted(i for s, n, _, _ in draws for i in range(s, s+n)) == list(range(len(self.indices)))
        return draws, lights

    def world(self, draw):
        start, count, m, _ = draw
        v = self.vertices[self.indices[start:start + count]].copy()
        v[:, :3] = v[:, :3] @ m[:3, :3].T + m[:3, 3]
        v[:, 3:6] = v[:, 3:6] @ m[:3, :3].T
        return v

    def world_array(self, draws):
        return np.concatenate([self.world(d) for d in draws])


def validate(base_path, out, donor_dir):
    from PIL import Image

    base = Scene(base_path / "tevy-towbar-animated.obj")
    model = Scene(out / "tevy-towbar-animated.obj")
    assert np.array_equal(model.indices, np.arange(len(model.vertices)))
    assert np.allclose(np.linalg.norm(model.vertices[:, 3:6], axis=1), 1, atol=2e-6)
    assert np.all((0 <= model.vertices[:, 6:]) & (model.vertices[:, 6:] <= 1))
    end = len(base.vertices)
    same = np.all(model.vertices[:end] == base.vertices, axis=1)
    # Only existing seat and steering-control vertices move. No UVs or other
    # geometry change.
    assert (~same).sum() == 2880 + 3 * (STEERING_WHEEL[1] + STEERING_COLUMN[1])
    assert np.array_equal(model.vertices[:end, 6:], base.vertices[:, 6:])
    assert np.all(base.vertices[~same, 1] > 1.52)
    glass = np.all(np.isclose(model.vertices[:, 6:], GLASS_UV, rtol=0, atol=1e-8), axis=1)
    original_anims = [line.split() for line in base.lines
                      if line.strip().startswith(("ANIM_", "LIGHT_"))]
    donor_start = model.lines.index("# AST-3F driver, seated in the TEVY swivel seat")
    assert original_anims == [line.split() for line in model.lines[:donor_start]
                              if line.strip().startswith(("ANIM_", "LIGHT_"))]
    islands = welded_islands(base.vertices[base.indices[:BODY_COUNT], :3].reshape(-1, 3, 3))
    def island_indices(island):
        first, count = island
        assert len(islands[first]) == count
        return (np.array(islands[first])[:, None] * 3 + np.arange(3)).ravel()

    wheel = island_indices(STEERING_WHEEL)
    column = island_indices(STEERING_COLUMN)
    arm_start, arm_count = map(int, model.lines[model.lines.index("# Driver arms", donor_start) + 1].split()[1:])
    arms = model.vertices[arm_start:arm_start + arm_count, :3]
    hands = arms[arms[:, 2] < -.46]
    for sign in (-1, 1):
        hand = hands[hands[:, 0] * sign > 0]
        distances = np.linalg.norm(hand[:, None, :] - model.vertices[wheel, :3][None, :, :], axis=2)
        assert distances.min() < .01, (sign, distances.min())
        assert np.quantile(distances.min(1), .25) < .02
    # Both daylight and darkness, both clear-signal directions, and full
    # rotation of the seated driver. Every triangle is owned exactly once.
    for angle in np.linspace(0, 1, 17):
        for clear in (-1, 0, 1):
            for sun in (-10, 45):
                draws, _ = model.draws({"bp/anim/driver_orientation": angle,
                                       "bp/anim/clear_signal": clear,
                                       "sim/graphics/scenery/sun_pitch_degrees": sun})
                steering = np.r_[wheel, column]
                arm_draw = next(d for d in draws if d[0] == arm_start)
                steering_world = []
                for draw in draws:
                    s, n, transform, hidden = draw
                    selected = steering[(steering >= s) & (steering < s + n)]
                    if len(selected):
                        assert not hidden and np.array_equal(transform, arm_draw[2])
                        steering_world.extend(model.world(draw)[selected - s, :3])
                steering_world = np.asarray(steering_world)
                assert len(steering_world) == len(steering)
                assert np.all(steering_world.min(0) >= (-.74, 1.49, -1.7))
                assert np.all(steering_world.max(0) <= (.74, 2.73, -.015))
                assert sum(n for s, n, _, hidden in draws if s >= end and not hidden) == (
                    2316 if clear == 0 else (2778 if sun < 5 else 2712))
                glass_draws = [d for d in draws if glass[model.indices[d[0]:d[0] + d[1]]].any()]
                assert all(glass[model.indices[s:s+n]].all() and not hidden
                           for s, n, _, hidden in glass_draws)
                assert draws[-len(glass_draws):] == glass_draws
                driver = model.world_array([d for d in draws if d[0] >= end and not d[3]])
                lo, hi = driver[:, :3].min(0), driver[:, :3].max(0)
                if clear == 0:
                    assert np.all(lo >= (-.74, 1.5, -1.65)), lo
                    assert np.all(hi <= (.74, 2.73, -.015)), hi
                else:
                    assert abs(lo[1]) < 1e-6 and hi[1] < 1.9, (lo, hi)
                    assert lo[0] > 1.65 if clear == 1 else hi[0] < -1.65, (lo, hi)
    # Forward cab view must not hit the driver, cab frame or external HVAC
    # housing. The centre ray is also clear when looking toward the bar.
    eye = np.array((CAM_POS[0], CAM_POS[1], -CAM_POS[2]))
    for angle in np.linspace(0, 1, 17):
        draws, _ = model.draws({"bp/anim/driver_orientation": angle})
        visible = model.world_array([d for d in draws if not d[3]])
        is_glass = np.all(np.isclose(visible[:, 6:], GLASS_UV,
                                     rtol=0, atol=1e-8), axis=1).reshape(-1, 3).all(1)
        solid = visible[:, :3].reshape(-1, 3, 3)[~is_glass]
        for x in (-.15, 0, .15):
            for y in (-.1, 0, .1):
                assert opaque_ray_distance(solid, eye, np.array((x, y, -1.))) > 3
        assert opaque_ray_distance(solid, eye, np.array((0., 0., 1.))) > 3
    for steer in (0, .5, 1):
        for yaw, pitch in ((-60, -1), (0, 0), (60, 12)):
            refs = {"bp/anim/front_steer": steer, "bp/anim/towbar_yaw_deg": yaw,
                    "bp/anim/towbar_pitch_deg": pitch, "bp/anim/front_drive": .37,
                    "bp/anim/rear_drive": .87, "bp/anim/vehicle_lights": 1,
                    "bp/anim/beacon_flash": 1, "bp/anim/hazard_lights": 1}
            old_draws, old_lights = base.draws(refs)
            new_draws, new_lights = model.draws(refs)
            assert [a for a, _ in old_lights] == [a for a, _ in new_lights]
            for s, n, m, hidden in old_draws:
                # Only the original ranges containing the modified seat or
                # deferred glass may be split; all moving parts are exact.
                if not same[s:s+n].all() or glass[s:s+n].any():
                    continue
                match = next(d for d in new_draws if d[:2] == (s, n))
                assert np.array_equal(m, match[2]) and hidden == match[3]

    original = np.array(Image.open(base_path / "tevy-towbar-day.png"))
    day = np.array(Image.open(out / "tevy-towbar-day.png"))
    lit = np.array(Image.open(out / "tevy-towbar-lit.png"))
    assert original.shape == day.shape == lit.shape == (2048, 4096, 4)
    x, y = DONOR_DEST
    x0, y0, x1, y1 = DONOR_CROP
    used = np.zeros(original.shape[:2], dtype=bool)
    used[y-PAD:y+y1-y0+PAD, x-PAD:x+x1-x0+PAD] = True
    gx, gy = int(GLASS_UV[0]*4096), int((1-GLASS_UV[1])*2048)
    used[gy-16:gy+16, gx-16:gx+16] = True
    assert day[gy, gx, 3] == 45 and np.array_equal(original[~used], day[~used])
    assert not lit[gy-16:gy+16, gx-16:gx+16].any(), "LIT must not add opacity to cabin glazing"
    assert not lit[~used].any(), "Non-emissive atlas must contribute zero RGB and alpha"
    # X-Plane object alpha is additive when the LIT texture becomes visible.
    for light in (0, .25, .5, .75, 1):
        assert min(255, int(day[gy, gx, 3]) + light * int(lit[gy, gx, 3])) == 45
    texture_dir = donor_dir / "liveries/generic.livery"
    for arr, name in ((day, "AST-3F_tex.png"), (lit, "AST-3F_lit.png")):
        donor = np.array(Image.open(texture_dir / name))
        assert np.array_equal(arr[y:y+y1-y0, x:x+x1-x0], donor[y0:y1, x0:x1])
    print("Asset parity verified: existing wheels, bar and lights unchanged; "
          "102 seated/left/right orientation/day-night cases, texture transfer and glass draw order passed.")
    print("Cab camera (BPB coordinates):", CAM_POS)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--base", type=Path, required=True)
    ap.add_argument("--donor", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()
    validate(args.base, args.out, args.donor)
