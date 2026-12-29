import bpy
import bmesh
import math
import os
import sys
from mathutils import Matrix, Vector

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from airport_uniform import (create_airport_atlas, dress_worker,
                             hearing_protection, swatch_uv, assign_swatch,
                             bare_head, bare_arms, grip_hand)

SCALE = .94
BASIS = Matrix(((-1, 0, 0), (0, 0, 1), (0, 1, 0)))
REF = {name: "bp/anim/wing_walker_" + name
       for name in ("signal", "gesture", "turn", "stride", "gaze")}
AXES = tuple(Vector(row) for row in Matrix.Identity(3))
SIDES = (("L", 1), ("R", -1))
CYCLE = 1.20


def reset_pose(armature, clear_animation=True):
    if clear_animation:
        armature.animation_data_clear()
    for pose_bone in armature.pose.bones:
        pose_bone.matrix_basis.identity()
    bpy.context.view_layer.update()


def aim_bone(pose_bone, target):
    target = Vector(target)
    current = pose_bone.tail - pose_bone.head
    desired = target - pose_bone.head
    if desired.length < 1e-6:
        return
    rotation = current.rotation_difference(desired)
    pose_bone.matrix = (
        Matrix.Translation(pose_bone.head)
        @ rotation.to_matrix().to_4x4()
        @ Matrix.Translation(-pose_bone.head)
        @ pose_bone.matrix
    )
    bpy.context.view_layer.update()


def solve_arm(armature, side, hand_target, depth_offset=0.0):
    upper = armature.pose.bones[f"CC_Base_{side}_Upperarm"]
    forearm = armature.pose.bones[f"CC_Base_{side}_Forearm"]
    hand = armature.pose.bones[f"CC_Base_{side}_Hand"]
    shoulder = upper.head.copy()
    target = Vector(hand_target)
    target.y = shoulder.y + depth_offset

    delta = target - shoulder
    distance = min(delta.length, upper.length + forearm.length - 0.001)
    direction = delta.normalized()
    upper_len = upper.length
    forearm_len = forearm.length
    along = ((upper_len * upper_len - forearm_len * forearm_len +
              distance * distance) / (2.0 * distance))
    height = math.sqrt(max(upper_len * upper_len - along * along, 0.0))
    midpoint = shoulder + direction * along
    perpendicular = Vector((-direction.z, 0, direction.x)).normalized()
    candidates = (midpoint + perpendicular * height,
                  midpoint - perpendicular * height)
    if side == "L":
        elbow = max(candidates, key=lambda point: point.x)
    else:
        elbow = min(candidates, key=lambda point: point.x)

    aim_bone(upper, elbow)
    aim_bone(forearm, target)
    hand_direction = (forearm.tail - forearm.head).normalized()
    aim_bone(hand, hand.head + hand_direction * hand.length)


def pose_worker(armature, pose_name, clear_animation=True):
    reset_pose(armature, clear_animation)
    if pose_name == "stop":
        solve_arm(armature, "L", (-5.0, 6.0, 205.0),depth_offset=5.5)
        solve_arm(armature, "R", (5.0, 6.0, 205.0),depth_offset=-5.5)
    elif pose_name == "standby":
        solve_arm(armature, "L", (60.4, 6.0, 122.2))
        solve_arm(armature, "R", (-60.4, 6.0, 122.2))
    elif pose_name == "clear":
        solve_arm(armature, "L", (60.4, 6.0, 122.2))
        solve_arm(armature, "R", (-30.0, 6.0, 205.0))
    else:
        raise ValueError(pose_name)
    bpy.context.view_layer.update()


def make_material(name, color):
    material = bpy.data.materials.get(name)
    if material is None:
        material = bpy.data.materials.new(name)
        material.diffuse_color = (*color, 1.0)
    return material


def cylinder_between(name, start, end, radius, color):
    start = Vector(start)
    end = Vector(end)
    direction = end - start
    midpoint = (start + end) * 0.5
    bpy.ops.mesh.primitive_cylinder_add(
        vertices=10, radius=radius, depth=direction.length,
        location=midpoint)
    obj = bpy.context.object
    obj.name = name
    obj.rotation_euler = direction.to_track_quat("Z", "Y").to_euler()
    obj.data.materials.append(make_material(f"{name}_material", color))
    bpy.context.view_layer.update()
    return obj


def world_bone_point(armature, point):
    return armature.matrix_world @ point


def evaluated_min_z(obj, depsgraph):
    evaluated = obj.evaluated_get(depsgraph)
    mesh = evaluated.to_mesh(preserve_all_data_layers=True,
                             depsgraph=depsgraph)
    try:
        matrix = evaluated.matrix_world
        return min((matrix @ vertex.co).z for vertex in mesh.vertices)
    finally:
        evaluated.to_mesh_clear()


def append_mesh(vertices, indices, obj, depsgraph, uv_mode, ground_offset):
    evaluated = obj.evaluated_get(depsgraph)
    mesh = evaluated.to_mesh(preserve_all_data_layers=True,
                             depsgraph=depsgraph)
    try:
        mesh.calc_loop_triangles()
        matrix = evaluated.matrix_world
        normal_matrix = matrix.to_3x3().inverted().transposed()
        uv_layer = mesh.uv_layers.active
        corner_normals = mesh.corner_normals
        for triangle in mesh.loop_triangles:
            if triangle.area < 1e-10:
                continue
            # Blender uses counterclockwise faces; OBJ8 uses clockwise.
            for loop_index in reversed(triangle.loops):
                loop = mesh.loops[loop_index]
                coordinate = matrix @ mesh.vertices[loop.vertex_index].co
                coordinate.z += ground_offset
                normal = (normal_matrix @
                          corner_normals[loop_index].vector).normalized()
                if normal.length < .99:
                    normal = (normal_matrix @ triangle.normal).normalized()
                if uv_mode == "worker" and uv_layer is not None:
                    uv = uv_layer.data[loop_index].uv
                    texture_u = max(0.0, min(1.0, float(uv.x)))
                    texture_v = max(0.0, min(1.0, float(uv.y)))
                else:
                    texture_u, texture_v = swatch_uv(uv_mode)
                # Rotate the source character 180 degrees around Blender Z,
                # then convert Blender XYZ to X-Plane X/Y/-Z. The FBX rest
                # pose faces Blender -Y; this makes the OBJ face X-Plane -Z.
                xplane_coordinate = SCALE * (BASIS @ coordinate)
                xplane_normal = BASIS @ normal
                vertices.append((*xplane_coordinate, *xplane_normal,
                                 texture_u, texture_v))
                indices.append(len(indices))
    finally:
        evaluated.to_mesh_clear()


def point_camera(camera, target):
    direction = Vector(target) - camera.location
    camera.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()


def render_pose(scene, output_path):
    scene.render.filepath = output_path
    bpy.ops.render.render(write_still=True)


arguments = sys.argv[sys.argv.index("--") + 1:]
fbx_path = os.path.abspath(arguments[0])
output_dir = os.path.abspath(arguments[1])
preview_dir = os.path.abspath(arguments[2]) if len(arguments) >= 3 else None
os.makedirs(output_dir, exist_ok=True)
if preview_dir is not None:
    os.makedirs(preview_dir, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=fbx_path, use_anim=False)
armature = bpy.data.objects["Armature"]
worker = bpy.data.objects["CC3_Base_Plus"]
hammer = bpy.data.objects.get("Hammer")
if hammer is not None:
    bpy.data.objects.remove(hammer, do_unlink=True)
reset_pose(armature)
source_image = bpy.data.images["remesh_11_combined_Bake_Diffuse"]
atlas = create_airport_atlas(source_image,
    os.path.join(output_dir, "wing_walker.png"),
    os.path.join(output_dir, "wing_walker_lit.png"))
uniform_material = dress_worker(worker, atlas)
earplugs = [*hearing_protection(uniform_material),bare_head(uniform_material)]
arms = bare_arms(worker, armature, uniform_material)

scene = bpy.context.scene
scene.render.engine = "BLENDER_WORKBENCH"
scene.display.shading.light = "STUDIO"
scene.display.shading.studio_light = "paint.sl"
scene.display.shading.color_type = "TEXTURE"
scene.display.shading.show_shadows = True
scene.display.shading.show_cavity = True
scene.display.shading.cavity_type = "BOTH"
scene.display.shading.show_specular_highlight = False
scene.render.resolution_x = 720
scene.render.resolution_y = 900
scene.render.resolution_percentage = 100
scene.render.image_settings.file_format = "PNG"
scene.render.film_transparent = False
scene.world = bpy.data.worlds.new("Wing Walker Preview World")
scene.world.color = (0.06, 0.07, 0.08)
bpy.ops.object.camera_add(location=(0.0, -5.1, 1.35))
camera = bpy.context.object
camera.data.lens = 55
point_camera(camera, (0.0, 0.0, 1.22))
scene.camera = camera

# RIG

depsgraph = bpy.context.evaluated_depsgraph_get()
ground = -evaluated_min_z(worker, depsgraph)
origin = Vector((0, 0, ground))


def bone(name):
    return world_bone_point(armature, armature.pose.bones["CC_Base_" + name].head)


def fmt(v):
    return "\t".join(f"{n:.8f}" for n in v)


def point(p):
    return SCALE * (BASIS @ (p + origin))


def rotation(axis, angle):
    return Matrix.Rotation(angle, 3, axis)


class Joint:
    """All pivots and geometry are in the same Blender rest frame."""
    def __init__(self, name, pivot=None, visibility=None):
        self.name = name
        self.pivot = pivot
        self.visibility = visibility
        self.tracks = []
        self.meshes = []
        self.children = []

    def child(self, *args, **kwargs):
        joint = Joint(*args, **kwargs)
        self.children.append(joint)
        return joint

    def rotate(self, ref, axis, keys):
        self.tracks.append((ref, axis, keys))

    def translate(self, ref, keys):
        self.tracks.append((ref, None, keys))


root = Joint("Wing Walker", visibility="hidden")
torso = root.child("Torso", bone("Waist"))
pelvis = root.child("Pelvis", bone("Pelvis"))
# A small counterbalance as the arms rise or drop. Keep the held poses
# unchanged and the gesture independent of both feet.
torso.rotate("gesture", AXES[0], [(0, 0), (.5, -.012), (1, 0),
                                  (1.5, -.012), (2, 0), (2.5, .012), (3, 0),
                                  (3.5, 0), (4, 0)])
head = torso.child("Head", bone("Head"))
head.rotate("gaze", -AXES[2], [(d, math.radians(d)) for d in (-35, 0, 35)])
head.meshes.extend(earplugs)
legs, hands = {}, {}
for side, sign in SIDES:
    thigh = pelvis.child(side + " Thigh", bone(side + "_Thigh"))
    calf = thigh.child(side + " Calf", bone(side + "_Calf"))
    foot = calf.child(side + " Foot", bone(side + "_Foot"))
    toe = foot.child(side + " Toe", bone(side + "_ToeBase"))
    legs[side] = thigh, calf, foot, toe
    upper = torso.child(side + " Upperarm", bone(side + "_Upperarm"))
    lower = upper.child(side + " Forearm", bone(side + "_Forearm"))
    hand = lower.child(side + " Grip", bone(side + "_Hand"))
    hands[side] = upper, lower, hand


def segment(source, joint, planes, color="navy"):
    """Clip the original surface, preserving loop UVs. Close cut loops
    independently, with a rounded overlap on the articulation side."""
    bm = source.copy()
    uv = bm.loops.layers.uv.active
    for axis, pos, direction, overlap in planes:
        normal = AXES[axis] * direction
        cut = bmesh.ops.bisect_plane(
            bm, geom=list(bm.verts) + list(bm.edges) + list(bm.faces),
            plane_co=AXES[axis] * pos, plane_no=normal, clear_outer=True,
            dist=1e-6)
        edges = [e for e in cut["geom_cut"]
                 if isinstance(e, bmesh.types.BMEdge) and e.is_boundary]
        if not edges:
            continue
        caps = bmesh.ops.holes_fill(bm, edges=edges, sides=0)["faces"]
        for face in caps:
            if overlap and len(face.verts) > 5:
                center = face.calc_center_median()
                center[axis] += direction * overlap
                fan = bmesh.ops.poke(bm, faces=[face])
                fan["verts"][0].co = center
                faces = fan["faces"]
            else:
                faces = [face]
            for f in faces:
                f.smooth = True
                for loop in f.loops:
                    loop[uv].uv = swatch_uv(color)
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    mesh = bpy.data.meshes.new(joint.name)
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(uniform_material)
    obj = bpy.data.objects.new(joint.name, mesh)
    bpy.context.collection.objects.link(obj)
    joint.meshes.append(obj)


def rest_mesh(obj):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    bm.transform(obj.matrix_world)
    bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=1e-6)
    return bm


def split_worker():
    # Keep the face and shoes intact; simplify the dense folds in the cloth.
    worker.modifiers.clear()
    worker.shape_key_clear()
    cloth = worker.vertex_groups.new(name="Cloth")
    cloth.add([v.index for v in worker.data.vertices
               if 11 < v.co.z < 165], 1, "REPLACE")
    simplify = worker.modifiers.new("Cloth", "DECIMATE")
    simplify.vertex_group = cloth.name
    simplify.vertex_group_factor = 100
    simplify.ratio = .78
    bpy.context.view_layer.objects.active = worker
    bpy.ops.object.modifier_apply(modifier=simplify.name)
    body = rest_mesh(worker)
    hip = .91
    neck = 1.70
    sleeve = .215
    segment(body, head, [(2, neck, -1, .015)], "skin")
    segment(body, torso, [(2, 1.065, -1, 0), (2, neck, 1, .015),
                          (0, sleeve, 1, .025), (0, -sleeve, -1, .025)])
    segment(body, pelvis, [(2, 1.065, 1, 0), (2, hip, -1, .04)])
    for (side, sign), arm in zip(SIDES, arms):
        thigh, calf, foot, toe = legs[side]
        knee, ankle, ball = calf.pivot.z, foot.pivot.z, toe.pivot.y
        half = (0, 0, -sign, 0)
        segment(body, thigh, [(2, hip, 1, .085), half, (2, knee, -1, .065)])
        segment(body, calf, [(2, knee, 1, .065), (2, ankle, -1, .035), half])
        segment(body, foot, [(2, ankle, 1, .035), (1, ball, -1, .012), half])
        segment(body, toe, [(2, ankle, 1, .035), (1, ball, 1, .012), half])
        upper, lower, _ = hands[side]
        # A rounded sleeve root covers the shoulder in the raised pose,
        # without rotating any vest fabric into the armpit.
        bpy.ops.mesh.primitive_uv_sphere_add(segments=16, ring_count=10,
                                             location=upper.pivot)
        shoulder = bpy.context.object
        shoulder.scale = (.088, .098, .093)
        assign_swatch(shoulder, "navy", uniform_material)
        upper.meshes.append(shoulder)
        cuff = cylinder_between(side + " Sleeve", upper.pivot,
                                upper.pivot + sign * AXES[0] * .209,
                                .085, (.1, .1, .1))
        assign_swatch(cuff, "navy", uniform_material)
        upper.meshes.append(cuff)
        bare = rest_mesh(arm)
        elbow = lower.pivot.x
        segment(bare, upper, [(0, elbow, sign, .047)], "skin")
        segment(bare, lower, [(0, elbow, -sign, .047)], "skin")
        bare.free()
    body.free()
    for obj in [worker, armature, *arms]:
        bpy.data.objects.remove(obj, do_unlink=True)

def arm_keys(side, sign):
    upper, lower, hand = hands[side]
    axis = -sign * AXES[1]
    forward = sign * AXES[2]
    targets = []
    for name in ("stop", "standby", "clear"):
        pose_worker(armature, name)
        elbow = bone(side + "_Forearm")
        wrist = bone(side + "_Hand")
        a = (elbow - upper.pivot).normalized()
        b = (wrist - elbow).normalized()
        pitch = math.atan2(a.z, sign * a.x)
        yaw = math.asin(a.y)
        parent = rotation(axis, pitch) @ rotation(forward, yaw)
        local = parent.transposed() @ b
        bend = math.atan2(local.z, sign * local.x)
        twist = math.asin(local.y)
        forearm = parent @ rotation(axis, bend) @ rotation(forward, twist)
        if name == "stop":
            wand = b
        elif name == "clear" and side == "R":
            wand = AXES[2]
        else:
            wand = Vector((sign, 0, -1)).normalized()
        local_wand = forearm.transposed() @ wand
        wrist_pitch = math.atan2(local_wand.z, sign * local_wand.x)
        wrist_yaw = math.asin(local_wand.y)
        targets.append((pitch, yaw, bend, twist, wrist_pitch, wrist_yaw))
    # Keep the arm outside the face on the way down. The elbow leads the
    # wrist, and the rod turns down before the upper arm reaches the side.
    walk = tuple(map(math.radians, (-77, 0, 0, 0, -9, 0)))
    gestures = [(0, targets[0]), (1, targets[1]), (2, targets[2]), (3, walk),
                (3.5, targets[1]), (4, targets[0])]
    if side == "R":
        gestures.insert(3, (2.35, tuple(map(math.radians, (5, 0, 59, 0, -15, 0)))))
        gestures.insert(4, (2.7, tuple(map(math.radians, (-48, 0, 23, 0, -15, 0)))))
    for joint, index, vector in ((upper, 0, axis), (upper, 1, forward),
                                 (lower, 2, axis), (lower, 3, forward),
                                 (hand, 4, axis), (hand, 5, forward)):
        joint.rotate("gesture", vector, [(t, values[index]) for t, values in gestures])
    # Walking motion is local to the already lowered arm.
    for ref, phases in samples():
        extra = []
        for t in phases:
            phase = abs(t)
            amount = (math.sin(2 * math.pi * phase) if ref == "stride" else
                      math.sin(2 * math.pi * phase) * math.sin(math.pi * phase) * .45)
            extra.append((t, sign * math.radians(19) * amount))
        upper.rotate(ref, rotation(axis, -walk[0]) @ AXES[0], extra)

    rest = sign * AXES[0]
    grip, center = grip_hand(side, hand.pivot, rest, rest, uniform_material)
    hand.meshes.extend(grip)
    handle = cylinder_between(side + " Handle", center - rest * .060,
                              center + rest * .068, .0165, (.04, .04, .04))
    assign_swatch(handle, "black", uniform_material)
    hand.meshes.append(handle)
    start, tip = center + rest * .068, center + rest * .378
    for color in (("orange", "green") if side == "R" else ("orange",)):
        tube = cylinder_between(side + " " + color, start, tip, .016,
                                (1, .18, .015) if color == "orange" else (.04, 1, .08))
        assign_swatch(tube, color, uniform_material)
        group = hand.child(color, visibility=color) if side == "R" else hand
        group.meshes.append(tube)
    if side == "R":
        light = hand.child("Clear halo", visibility="green")
        light.tip = tip


def samples():
    yield "turn", [i / 80 for i in range(-80, 81)]
    yield "stride", [i / 100 for i in range(101)]


def smooth(t):
    return t * t * (3 - 2 * t)


def gait(t, sign, turning):
    """Desired contact in the moving frame. L stance is .25..75;
    R stance wraps the cycle seam. The swing travels 0.60 m in world space."""
    phase = abs(t)
    u = (phase + (.25 if sign == 1 else -.25)) % 1
    swing = u < .5
    k = 2 * u if swing else 2 * u - 1
    if turning:
        lead = sign * (-1 if t > 0 else 1)
        k = phase * 2 - (0 if lead == 1 else 1)
        swing = 0 < k < 1
        height = .064 * math.sin(math.pi * k) ** 2 if swing else 0
        yaw = lead * math.radians(12) * math.sin(math.pi * k) ** 2 if swing else 0
        return Vector((sign * height * .38, 0, height)), 0, yaw
    if swing and sign == 1:
        # This swing straddles the seam. Split it at double support so
        # starting or stopping there cannot snap a raised foot to ground.
        u = 2 * min(k, 1 - k)
        direction = 1 if k < .5 else -1
        travel = direction * CYCLE * .25 * (1 + u) * (1 - u) ** 2
        lift = .067 * math.sin(math.pi * u) ** 2
        pitch = direction * math.radians(8) * math.sin(math.pi * u) ** 2
    elif swing:
        # The world-space swing starts and ends with zero velocity.
        travel = CYCLE * (.25 + .5 * k - smooth(k))
        lift = .095 * math.sin(math.pi * k) ** 2
        pitch = math.radians(10) * math.sin(2 * math.pi * k) * math.sin(math.pi * k)
    else:
        travel = CYCLE * (.5 * k - .25)
        lift = 0
        pitch = -math.radians(3) * math.sin(2 * math.pi * k) ** 3
    return Vector((0, travel / SCALE, lift)), pitch, 0


def leg_angles(side, sign, shift, contact, pitch, yaw):
    thigh, calf, foot, toe = legs[side]
    # Roll about the ground, not the ankle. A positive pitch lifts the
    # heel; the toe remains flat by undoing that pitch at ToeBase.
    roll = rotation("X", pitch)
    sole = Vector((foot.pivot.x, toe.pivot.y if pitch >= 0 else .105, -ground))
    ankle = sole + roll @ (foot.pivot - sole) + contact
    upper, lower = calf.pivot - thigh.pivot, foot.pivot - calf.pivot
    target = ankle - thigh.pivot - shift
    length = target.length
    direction = target.normalized()
    rest = (upper + lower).normalized()
    rest_bend = (upper - rest * rest.dot(upper)).normalized()
    blend = min(1, (contact.length + shift.length) / .04)
    pole = rest_bend.lerp(Vector((0, -1, 0)), blend)
    pole = (pole - direction * direction.dot(pole)).normalized()
    along = (upper.length_squared - lower.length_squared + length**2) / (2 * length)
    bend = math.sqrt(max(0, upper.length_squared - along**2))
    knee = direction * along + pole * bend
    top = upper.rotation_difference(knee).to_matrix()
    bottom = lower.rotation_difference(target - knee).to_matrix()
    return top, top.transposed() @ bottom, bottom.transposed() @ (
        rotation("Z", yaw) @ roll), rotation("X", -max(0, pitch))


def leg_keys():
    for ref, phases in samples():
        turning = ref == "turn"
        shifts = []
        for t in phases:
            a = abs(t) * 2 * math.pi
            sway = math.sin(a) * (.039 if turning else .032)
            if turning:
                sway *= 1 if t > 0 else -1
            drop = (.014 if turning else .055) * math.sin(a) ** 2
            shifts.append((t, Vector((sway, 0, -drop))))
        # Both halves share the same displacement. The waist rotation
        # must not propagate into the leg IK.
        torso.translate(ref, shifts)
        pelvis.translate(ref, shifts)
        for side, sign in SIDES:
            curves = [[] for _ in legs[side]]
            for t, shift in shifts:
                if t in (-1, 0, 1) or (turning and abs(t) == .5):
                    matrices = [Matrix.Identity(3)] * 4
                else:
                    matrices = leg_angles(side, sign, shift, *gait(t, sign, turning))
                for curve, matrix in zip(curves, matrices):
                    euler = (matrix.to_euler("XYZ", curve[-1][1]) if curve
                             else matrix.to_euler("XYZ"))
                    curve.append((t, euler))
            for joint, curve in zip(legs[side], curves):
                for i in reversed(range(3)):
                    keys = [(t, euler[i]) for t, euler in curve]
                    if any(abs(v) > 1e-6 for _, v in keys):
                        joint.rotate(ref, AXES[i], keys)


for side, sign in SIDES:
    arm_keys(side, sign)
reset_pose(armature)
split_worker()
leg_keys()

def write_obj8(path):
    vertices, indices, commands = {}, [], ["ATTR_shiny_rat\t0.08"]

    def emit(joint):
        commands.append("ANIM_begin")
        if joint.visibility:
            lo, hi = {"hidden": (0, 0), "orange": (3, 3),
                      "green": (0, 2)}[joint.visibility]
            commands.append(f"ANIM_hide\t{lo}\t{hi}\t{REF['signal']}")
        if joint.pivot is not None:
            pivot = point(joint.pivot)
            commands.append(f"ANIM_trans\t{fmt(pivot)}\t{fmt(pivot)}\t0\t0\tnone")
        for ref, axis, keys in joint.tracks:
            if axis is None:
                commands.append(f"ANIM_trans_begin\t{REF[ref]}")
                for t, value in keys:
                    commands.append(f"ANIM_trans_key\t{t:.8f}\t{fmt(SCALE * (BASIS @ value))}")
                commands.append("ANIM_trans_end")
            else:
                commands.append(f"ANIM_rotate_begin\t{fmt(BASIS @ axis)}\t{REF[ref]}")
                for t, value in keys:
                    commands.append(f"ANIM_rotate_key\t{t:.8f}\t{math.degrees(value):.8f}")
                commands.append("ANIM_rotate_end")
        if joint.pivot is not None:
            commands.append(f"ANIM_trans\t{fmt(-pivot)}\t{fmt(-pivot)}\t0\t0\tnone")
        if joint.meshes:
            start = len(indices)
            for obj in joint.meshes:
                records, order = [], []
                append_mesh(records, order, obj, depsgraph, "worker", ground)
                # Blender may reorder faces and accumulate smooth normals
                # differently between processes. Canonicalize without
                # reversing the winding or merging UV seams.
                triangles = []
                for i in range(0, len(records), 3):
                    corners = []
                    for record in records[i:i + 3]:
                        normal = tuple(round(n, 5) or 0.0 for n in record[3:6])
                        corners.append(fmt((*record[:3], *normal, *record[6:])))
                    first = corners.index(min(corners))
                    triangles.append(corners[first:] + corners[:first])
                for triangle in sorted(triangles):
                    for corner in triangle:
                        indices.append(vertices.setdefault(corner, len(vertices)))
            commands.append(f"TRIS\t{start}\t{len(indices)-start}")
        if hasattr(joint, "tip"):
            commands.append(f"LIGHT_PARAM\tfull_custom_halo\t{fmt(point(joint.tip))}"
                            "\t0.04\t1\t0.08\t1\t14\t0\t0\t-1\t0.70")
        for child in joint.children:
            emit(child)
        commands.append("ANIM_end")

    bpy.context.view_layer.update()
    emit(root)
    with open(path, "w", encoding="ascii", newline="\n") as stream:
        print("I\n800\nOBJ\n", file=stream)
        print(f"POINT_COUNTS\t{len(vertices)}\t0\t0\t{len(indices)}", file=stream)
        print("TEXTURE\twing_walker.png\nTEXTURE_LIT\twing_walker_lit.png\n", file=stream)
        for record in vertices:
            print("VT\t" + record, file=stream)
        for offset in range(0, len(indices), 10):
            group = indices[offset:offset + 10]
            if len(group) == 10:
                print("IDX10\t" + "\t".join(map(str, group)), file=stream)
            else:
                for index in group:
                    print(f"IDX\t{index}", file=stream)
        print(*commands, sep="\n", file=stream)
    print("Wing Walker:", len(vertices), "vertices,", len(indices) // 3,
          "triangles including both tube colors")
    assert len(indices) // 3 <= 10000


write_obj8(os.path.join(output_dir, "wing_walker.obj"))

def preview():
    """Use the same local track order for Blender, with root travel only
    in the preview. The runtime supplies this travel via instance position."""
    scene.frame_start, scene.frame_end = 1, 200
    scene.render.fps = 40
    timeline = [(1, 0, 0, 0), (40, 1, 0, 0), (80, 2, 0, 0),
                (98, 2, 0, 0), (116, 3, 0, 0), (142, 3, 1, 0),
                (160, 3, 0, 0), (200, 3, 0, 1)]

    def empty(name, parent, position):
        obj = bpy.data.objects.new(name, None)
        bpy.context.collection.objects.link(obj)
        obj.parent = parent
        obj.location = position
        obj.empty_display_size = .02
        return obj

    travel = empty("Preview travel only", None, origin)
    for frame, _, _, stride in timeline:
        travel.location = origin - AXES[1] * (stride * CYCLE / SCALE)
        travel.keyframe_insert(data_path="location", frame=frame)

    def visit(joint, parent):
        pivot = joint.pivot or Vector()
        node = empty(joint.name, parent, pivot)
        for ref, axis, keys in joint.tracks:
            node = empty(joint.name + " " + ref, node, Vector())
            if axis is not None:
                node.rotation_mode = "AXIS_ANGLE"
            for t, value in keys:
                if ref == "gaze":
                    frame = {-35: 20, 0: 40, 35: 60}[t]
                elif ref == "gesture":
                    if t > 3:
                        continue
                    if t <= 1:
                        frame = 1 + t * 39
                    elif t <= 2:
                        frame = 40 + (t - 1) * 40
                    else:
                        frame = 98 + (t - 2) * 18
                        if t == 3:
                            node.keyframe_insert(data_path="rotation_axis_angle", frame=98)
                elif ref == "turn":
                    if t < 0:
                        continue
                    frame = 116 + 26 * t
                else:
                    frame = 160 + 40 * t
                if axis is None:
                    node.location = value
                    node.keyframe_insert(data_path="location", frame=frame)
                else:
                    node.rotation_axis_angle = (value, *axis)
                    node.keyframe_insert(data_path="rotation_axis_angle", frame=frame)
        node = empty(joint.name + " rest", node, -pivot)
        for obj in joint.meshes:
            obj.parent = node
            if joint.visibility in ("orange", "green"):
                for frame, green in ((1, False), (80, True), (99, False)):
                    obj.hide_render = obj.hide_viewport = green != (joint.visibility == "green")
                    obj.keyframe_insert(data_path="hide_render", frame=frame)
                    obj.keyframe_insert(data_path="hide_viewport", frame=frame)
        for child in joint.children:
            visit(child, node)

    visit(root, travel)
    for action in bpy.data.actions:
        for layer in action.layers:
            for strip in layer.strips:
                for bag in strip.channelbags:
                    for curve in bag.fcurves:
                        for key in curve.keyframe_points:
                            key.interpolation = "LINEAR"
    scene.render.resolution_x = 480
    scene.render.resolution_y = 600
    camera.data.type = "ORTHO"
    camera.data.ortho_scale = 2.75
    scene.display.shading.show_cavity = False
    for name, frame, location in (
            ("stop", 1, (0, -5, 1.2)), ("standby", 40, (0, -5, 1.2)),
            ("clear", 80, (0, -5, 1.2)), ("lower", 105, (0, -5, 1.2)),
            ("turn", 123, (0, 5, 1.2)), ("stride", 170, (5, -.32, 1.2)),
            ("swing", 180, (5, -.64, 1.2)), ("back", 190, (0, 5, 1.2)),
            ("night", 80, (0, -5, 1.2))):
        scene.frame_set(frame)
        camera.location = location
        point_camera(camera, (0, location[1] if location[0] else 0, 1.2))
        if name == "night":
            scene.display.shading.light = "FLAT"
            scene.display.shading.show_shadows = False
            nodes = uniform_material.node_tree.nodes
            nodes.active = nodes["Night vest and wand illumination"]
        render_pose(scene, os.path.join(preview_dir, name + ".png"))
    scene.frame_set(40)
    scene.display.shading.light = "STUDIO"
    scene.display.shading.show_shadows = True
    nodes.active = next(n for n in nodes if n.type == "TEX_IMAGE" and n.image == atlas)
    bpy.ops.file.pack_all()
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(preview_dir, "airport-wing-walker.blend"))


if preview_dir:
    preview()
print("BP_WING_WALKER_BUILD_COMPLETE")
