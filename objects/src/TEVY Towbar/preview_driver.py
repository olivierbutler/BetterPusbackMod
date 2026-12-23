"""Render the actual generated OBJ8, including visibility and UV alpha."""
from pathlib import Path
import sys

import bpy
from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
from validate_driver import Scene
from integrate_driver import CAM_POS

ROOT = Path(sys.argv[sys.argv.index("--") + 1])
MODEL = Scene(ROOT / "tevy-towbar-animated.obj")


def xyz(v):
    return (v[0], -v[2], v[1])


def aim(obj, point):
    obj.rotation_euler = (Vector(point) - obj.location).to_track_quat("-Z", "Y").to_euler()


def render(name, refs, location, target, inside=False, night=False):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    mat = bpy.data.materials.new("Exported OBJ8 atlas")
    mat.use_nodes = True
    nodes, links = mat.node_tree.nodes, mat.node_tree.links
    tex = nodes.new("ShaderNodeTexImage")
    tex.image = bpy.data.images.load(str(ROOT / "tevy-towbar-day.png"))
    bsdf = nodes.get("Principled BSDF")
    links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    links.new(tex.outputs["Alpha"], bsdf.inputs["Alpha"])
    bsdf.inputs["Roughness"].default_value = .6
    if night:
        lit = nodes.new("ShaderNodeTexImage")
        lit.image = bpy.data.images.load(str(ROOT / "tevy-towbar-lit.png"))
        opacity = nodes.new("ShaderNodeMath")
        opacity.operation = "ADD"
        opacity.use_clamp = True
        links.new(tex.outputs["Alpha"], opacity.inputs[0])
        links.new(lit.outputs["Alpha"], opacity.inputs[1])
        links.new(opacity.outputs[0], bsdf.inputs["Alpha"])
        links.new(lit.outputs["Color"], bsdf.inputs["Emission Color"])
        bsdf.inputs["Emission Strength"].default_value = 2
    draws, _ = MODEL.draws(refs)
    for draw in draws:
        if draw[3]:
            continue
        v = MODEL.world(draw)
        mesh = bpy.data.meshes.new(f"TRIS {draw[0]}")
        mesh.from_pydata([xyz(a) for a in v], [], [(i, i+2, i+1) for i in range(0, len(v), 3)])
        mesh.update()
        uv = mesh.uv_layers.new(name="OBJ8 UV")
        for loop in mesh.loops:
            uv.data[loop.index].uv = v[loop.vertex_index][6:8]
        for poly in mesh.polygons:
            poly.use_smooth = True
        mesh.normals_split_custom_set_from_vertices([xyz(a[3:6]) for a in v])
        mesh.materials.append(mat)
        obj = bpy.data.objects.new(mesh.name, mesh)
        bpy.context.collection.objects.link(obj)

    scene = bpy.context.scene
    scene.world = bpy.data.worlds.new("Apron sky")
    scene.world.use_nodes = True
    bg = scene.world.node_tree.nodes["Background"]
    bg.inputs[0].default_value = (.40, .49, .62, 1)
    bg.inputs[1].default_value = .06 if night else .85
    bpy.ops.mesh.primitive_plane_add(size=200, location=(0, 0, 0))
    apron = bpy.data.materials.new("Apron")
    apron.diffuse_color = (.18, .2, .22, 1)
    bpy.context.object.data.materials.append(apron)
    for pos, power, size in (((2, -3, 9), 2200, 7), ((-5, 3, 7), 1700, 8), ((7, 3, 5), 1000, 6)):
        bpy.ops.object.light_add(type="AREA", location=pos)
        light = bpy.context.object
        light.data.energy = power * (.035 if night else 1)
        light.data.size = size
        aim(light, target)
    bpy.ops.object.camera_add(location=location)
    cam = bpy.context.object
    aim(cam, target)
    cam.data.lens = 37 if inside else 55
    cam.data.clip_start = .02
    scene.camera = cam
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 20
    scene.cycles.use_denoising = True
    scene.render.resolution_x = 900
    scene.render.resolution_y = 600
    scene.render.resolution_percentage = 100
    scene.render.filepath = str(ROOT / name)
    bpy.ops.render.render(write_still=True)


if "--steering-detail" in sys.argv:
    render("steering-forward.png", {"bp/anim/driver_orientation": 0},
           (2.6, 1.48, 2.45), (0, 1.12, 2.12))
    render("steering-reverse.png", {"bp/anim/driver_orientation": 1},
           (2.6, .22, 2.45), (0, .58, 2.12))
    sys.exit(0)
if "--camera-study" in sys.argv:
    for i, camera in enumerate(((.43, 1.17, 2.53), (.50, 1.34, 2.61),
                                (.47, 1.10, 2.64), (.42, 1.44, 2.55))):
        render(f"camera-study-{i}.png", {}, camera,
               (camera[0], camera[1] + 5, camera[2] - .2), inside=True)
    sys.exit(0)
if "--camera-only" not in sys.argv:
    render("driver-forward.png", {"bp/anim/driver_orientation": 0},
           (4.4, 3.3, 3.1), (0, .75, 2.17))
    render("driver-forward-night.png", {"bp/anim/driver_orientation": 0},
           (4.4, 3.3, 3.1), (0, .75, 2.17), night=True)
    render("driver-reverse.png", {"bp/anim/driver_orientation": 1},
           (-4.2, -2.5, 3.1), (0, .75, 2.17))
    render("pin-left.png", {"bp/anim/clear_signal": -1},
           (-6.7, -7.0, 3.8), (-1.6, -1.4, 1.4))
    render("pin-right-night.png", {"bp/anim/clear_signal": 1,
                                   "sim/graphics/scenery/sun_pitch_degrees": -10},
           (6.7, -7.0, 3.8), (1.6, -1.4, 1.4), night=True)
camera = (CAM_POS[0], CAM_POS[2], CAM_POS[1])
render("cab-camera.png", {}, camera, (camera[0], camera[1] + 5, camera[2] - .2), inside=True)
