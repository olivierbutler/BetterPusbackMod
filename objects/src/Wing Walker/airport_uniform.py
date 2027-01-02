"""Fitted airport uniform, articulated hands and AutoGate upper body."""
from pathlib import Path
import math
import bpy
import bmesh
import numpy as np
from mathutils import Vector

PALETTE = {
    "navy": (0.115, 0.155, 0.215),
    "skin": (0.73, 0.48, 0.35),
    "hair": (0.09, 0.061, 0.044),
    "black": (0.045, 0.050, 0.055),
    "silver": (0.73, 0.77, 0.79),
    "orange": (1.0, 0.22, 0.025),
    "green": (0.04, 1.0, 0.08),
    "plug": (0.06, 0.68, 0.93),
}


def swatch_uv(name):
    n = list(PALETTE).index(name)
    if name == "navy":
        return (0.78125, 0.485)
    return (0.78125 + (n % 4) * 0.0625,
            0.25 + (n // 4) * 0.5)


AUTOGATE = Path(__file__).with_name("autogate")


def autogate_texture(name):
    image = bpy.data.images.load(str(AUTOGATE / name))
    if tuple(image.size) != (512, 512):
        raise ValueError("Expected the original AutoGate 512 x 512 atlas")
    data = np.empty((512, 512, 4), dtype=np.float32)
    image.pixels.foreach_get(data.ravel())
    bpy.data.images.remove(image)
    # Double the rows to preserve the original V coordinates in the 2:1 atlas.
    return np.repeat(data[:, :, :3], 2, axis=0)


def create_airport_atlas(source, diffuse_path, lit_path):
    if tuple(source.size) != (1024,1024):
        raise ValueError('The source diffuse texture must be 1024 x 1024')
    # Keep the shoe UVs and BPB swatches in place. AutoGate fills the middle.
    pixels = np.zeros((1024, 2048, 4), dtype=np.float32)
    pixels[:, :, 3] = 1
    original = np.empty(1024 * 1024 * 4, dtype=np.float32)
    source.pixels.foreach_get(original)
    pixels[:, :1024] = original.reshape(1024, 1024, 4)
    pixels[:, 1024:1536, :3] = autogate_texture("Marshaller.dds")
    for i, color in enumerate(PALETTE.values()):
        row, col = i // 4, i % 4
        pixels[row*512:(row+1)*512, 1536+col*128:1536+(col+1)*128, :3] = color
    paint_navy_cloth(pixels)
    lit = np.zeros_like(pixels)
    lit[:, :, 3] = 1
    # Only the jacket uses the night map. Keep the face and headset dark.
    lit[:512, 1024:1536, :3] = autogate_texture("Marshaller_LIT.dds")[:512]
    n = list(PALETTE).index('green')
    row, col = n // 4, n % 4
    lit[row*512:(row+1)*512, 1536+col*128:1536+(col+1)*128, :3] = PALETTE['green']
    n=list(PALETTE).index('orange');row,col=n//4,n%4
    lit[row*512:(row+1)*512,1536+col*128:1536+(col+1)*128,:3]=(.90,.13,.012)
    for name, path, data in [('airport_uniform', diffuse_path, pixels),
                              ('airport_uniform_lit', lit_path, lit)]:
        image = bpy.data.images.new(name, width=2048, height=1024, alpha=True)
        image.pixels.foreach_set(data.ravel())
        image.filepath_raw = path
        image.file_format = 'PNG'
        image.save()
        if name == 'airport_uniform':
            atlas = image
    return atlas


# Leave a plain navy patch and pad each cloth region for filtering.
CLOTH = {"trousers": (4, 256), "sleeve": (268, 356), "seat": (368, 476)}


def paint_navy_cloth(pixels):
    rng = np.random.default_rng(42)
    for name, (bottom, top) in CLOTH.items():
        y, x = np.mgrid[0:top-bottom, 0:128]
        u, v = x / 128, y / (top - bottom - 1)
        shade = 1 + .04 * rng.standard_normal(x.shape)
        shade += .06 * np.sin(2 * math.pi * (3 * u + .35 * v))
        shade += .025 * np.cos(2 * math.pi * (9 * u - 1.2 * v))
        if name == "trousers":
            # Side seams, pressed front crease and a workwear pocket.
            shade -= .16 * np.exp(-((u - .25) / .025)**2)
            shade += .24 * np.exp(-((u - .50) / .025)**2)
            shade[(x == 32) | (x == 96)] *= .52
            shade[((x == 34) | (x == 94)) & (y % 5 < 3)] *= 1.42
            pocket = (x > 14) & (x < 49) & (v > .67) & (v < .81)
            shade[pocket] *= .91
            shade[pocket & (v > .785)] *= 1.21
            shade[pocket & ((x == 15) | (x == 48) | (y == 170))] *= .64
            shade *= 1 - .15 * np.exp(-((v - .49 + .012 * np.sin(8 * math.pi * u)) / .018)**2)
            shade[y < 5] *= .75
        elif name == "sleeve":
            shade[y < 6] *= .73
            shade[(y == 7) & (x % 4 < 3)] *= 1.42
        else:
            shade[v > .80] *= .73
            shade[(y == 85) & (x % 4 < 3)] *= 1.42
            shade[(x == 64) | (x == 0)] *= .64
        cloth = shade[:, :, None] * np.array(PALETTE["navy"])
        pixels[bottom:top, 1536:1664, :3] = cloth
        pixels[bottom-3:bottom, 1536:1664, :3] = cloth[0]
        pixels[top:top+3, 1536:1664, :3] = cloth[-1]


def atlas_material(atlas):
    mat = bpy.data.materials.new('Airport ramp uniform')
    mat.use_nodes = True
    nodes = mat.node_tree.nodes
    tex = nodes.new('ShaderNodeTexImage'); tex.image = atlas
    mat.node_tree.links.new(tex.outputs['Color'], nodes.get('Principled BSDF').inputs['Base Color'])
    nodes.get('Principled BSDF').inputs['Roughness'].default_value = .78
    night=nodes.new('ShaderNodeTexImage')
    night.name='Night vest and wand illumination'
    night.image=bpy.data.images['airport_uniform_lit']
    mat.node_tree.links.new(night.outputs['Color'],nodes.get('Principled BSDF').inputs['Emission Color'])
    nodes.get('Principled BSDF').inputs['Emission Strength'].default_value=1.0
    nodes.active=tex
    return mat


def assign_swatch(obj, name, material):
    obj.data.materials.clear(); obj.data.materials.append(material)
    uv = obj.data.uv_layers.active or obj.data.uv_layers.new(name='UVMap')
    for loop in uv.data:
        loop.uv = swatch_uv(name)
    for face in obj.data.polygons:
        face.use_smooth = True


def dress_worker(worker, atlas):
    mesh = worker.data
    source_pixels=np.empty(2048*1024*4,dtype=np.float32)
    atlas.pixels.foreach_get(source_pixels)
    source_pixels=source_pixels.reshape(1024,2048,4)
    # Completely remove the hard hat and the old sleeves/hands. Fresh exposed
    # arms and gripping hands are separate anatomical meshes, not wand ends.
    bm = bmesh.new(); bm.from_mesh(mesh)
    original_uv=bm.loops.layers.uv.active
    helmet=[]
    for face in bm.faces:
        if face.calc_center_median().z < 179:
            continue
        uvcentre=sum((loop[original_uv].uv for loop in face.loops),Vector((0,0)))/len(face.loops)
        r,g,b=source_pixels[min(1023,int(uvcentre.y*1024)),min(1023,int(uvcentre.x*1024)),:3]
        if b < g*.45 and g > .10 and r < g*1.6:
            helmet.append(face)
    bmesh.ops.delete(bm,geom=helmet,context='FACES')
    for cut, normal in ((42.0,(1,0,0)),(-42.0,(-1,0,0))):
        bmesh.ops.bisect_plane(bm, geom=list(bm.verts)+list(bm.edges)+list(bm.faces),
                              plane_co=(cut, 0, 0), plane_no=normal,
                              clear_outer=True, dist=.00001)
    bmesh.ops.bisect_plane(bm, geom=list(bm.verts)+list(bm.edges)+list(bm.faces),
                          plane_co=(0,0,184.0),plane_no=(0,0,1),
                          clear_outer=True,dist=.00001)
    # Clean uniform boundaries instead of assigning whole crossing triangles.
    for cut in (-25.5,25.5):
        bmesh.ops.bisect_plane(bm,geom=list(bm.verts)+list(bm.edges)+list(bm.faces),
                              plane_co=(cut,0,0),plane_no=(1,0,0),dist=.00001)
    for cut in (10.5,106.5,166.5):
        bmesh.ops.bisect_plane(bm,geom=list(bm.verts)+list(bm.edges)+list(bm.faces),
                              plane_co=(0,0,cut),plane_no=(0,0,1),dist=.00001)
    bm.to_mesh(mesh); bm.free(); mesh.update()
    rest = [v.co.copy() for v in mesh.vertices]
    uv = mesh.uv_layers.active
    for v in mesh.vertices:
        x, y, z = v.co
        ax = abs(x)
        # Tuck the construction jacket's lapels into a neat polo neckline.
        if ax < 22 and 160 < z < 174 and y < -2:
            v.co.y = max(y, -5.2 + (z-160)*.23)
    mesh.update()
    material = atlas_material(atlas)
    for face in mesh.polygons:
        center = sum((rest[i] for i in face.vertices), Vector())/len(face.vertices)
        x, y, z = center / 100
        ax = abs(x)
        sample=sum((uv.data[i].uv for i in face.loop_indices),Vector((0,0)))/len(face.loop_indices)
        r,g,b=source_pixels[min(1023,int(sample.y*1024)),min(1023,int(sample.x*1024)),:3]
        construction_orange = r > g*1.8 and r > .35
        helmet_yellow = b < g*.40 and g > .13 and r < g*1.5
        if z > 1.665 and ax < .15:
            region = 'navy' if construction_orange else 'original'
            if z < 1.74 and r > g*1.5 and r > .25:
                region = 'navy'
            if helmet_yellow:
                region = 'skin'
        elif ax > .255 and z > 1.39:
            region = 'navy'
        elif z < .105:
            region = 'navy' if construction_orange else 'original'
        else:
            region = 'navy'
        for loop_index in face.loop_indices:
            if region == 'original':
                uv.data[loop_index].uv.x *= .5
            else:
                uv.data[loop_index].uv = swatch_uv(region)
        face.material_index = 0
        face.use_smooth = True
    mesh.materials.clear(); mesh.materials.append(material)
    for side,sign in [('L',1),('R',-1)]:
        # Match the separate exposed arm exactly at the sleeve opening.
        ids=[v.index for v in mesh.vertices if 36 < v.co.x*sign < 42.01 and v.co.z>145]
        for group in worker.vertex_groups:
            group.remove(ids)
        worker.vertex_groups[f'CC_Base_{side}_Upperarm'].add(ids,1,'REPLACE')
    return material


def make_mesh(name, vertices, faces, material, swatch):
    mesh=bpy.data.meshes.new(name)
    mesh.from_pydata(vertices,[],faces);mesh.update()
    bm=bmesh.new();bm.from_mesh(mesh)
    bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces))
    bm.to_mesh(mesh);bm.free()
    obj=bpy.data.objects.new(name,mesh);bpy.context.collection.objects.link(obj)
    assign_swatch(obj,swatch,material)
    return obj


def autogate_upper_body(torso, head, material):
    """Fit the fixed AutoGate body to the BPB rig. Do not import its poses."""
    lines = (AUTOGATE / "Marshaller.obj").read_text().splitlines()
    vertices = [tuple(map(float, line.split()[1:])) for line in lines
                if line.startswith("VT")]
    indices = [int(i) for line in lines if line.startswith("IDX")
               for i in line.split()[1:]]
    # The first draw range is the fixed body. Later ranges contain the arms.
    draw = next(line.split() for line in lines if line.startswith("TRIS"))
    if draw != ["TRIS", "0", "14589"]:
        raise ValueError("Unexpected AutoGate body range")
    faces = [indices[i:i+3] for i in range(0, 14589, 3)]

    # Keep whole connected pieces, including the neck below the collar.
    # Split by index rather than welding across the atlas seams.
    parts = {}
    for face in faces:
        part = set(face).union(*(parts[i] for i in face if i in parts))
        for i in part:
            parts[i] = part
    regions = {}
    for i, part in parts.items():
        if i != min(part):
            continue
        heights = [vertices[i][1] for i in part]
        if min(heights) < 1.065:
            continue
        if max(heights) > 1.835:
            # The headband consists of two coincident, opposite surfaces.
            # Keep the outer one and give it a closed rim below.
            if vertices[max(part, key=lambda j: vertices[j][1])][4] < 0:
                continue
            name = "AutoGate headband"
        elif max(heights) > 1.68:
            name = "AutoGate head and headset"
        else:
            name = "AutoGate jacket"
        regions.update(dict.fromkeys(part, name))
    groups = {name: [] for name in sorted(set(regions.values()))}
    for face in faces:
        if face[0] in regions:
            groups[regions[face[0]]].append(face)

    for name, triangles in groups.items():
        is_head = name != "AutoGate jacket"
        joint = head if is_head else torso
        is_band = name == "AutoGate headband"
        ids = sorted({i for face in triangles for i in face})
        remap = {i: n for n, i in enumerate(ids)}
        coords, normals, uvs = [], [], []
        # Align the neck to the gaze pivot and the jacket hem to the waistband.
        scale = 1.07 if is_head else (head.pivot.z - 1.065) / (1.61 - 1.065)
        width = 1.0 if is_head else 1.06
        depth = head.pivot.y + .018 if is_head else .04
        for i in ids:
            x, h, z, nx, nh, nz, u, v = vertices[i]
            if is_band:
                x *= 1.10
                h -= .014
                z -= .009
                nx /= 1.10
            coords.append((-x * width, depth - z, head.pivot.z + (h - 1.61) * scale))
            normals.append(Vector((-nx / width, -nz, nh / scale)).normalized())
            uvs.append((.5 + .25 * u, v))

        # (-X, -Z, Y) already reverses handedness. Keep the source index order
        # here; the OBJ8 writer reverses it once on export.
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata(coords, [], [[remap[i] for i in face] for face in triangles])
        mesh.update()
        mesh.materials.append(material)
        uv = mesh.uv_layers.new(name="UVMap")
        for loop in mesh.loops:
            uv.data[loop.index].uv = uvs[loop.vertex_index]
        for face in mesh.polygons:
            face.use_smooth = True
        mesh.normals_split_custom_set_from_vertices(normals)
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.collection.objects.link(obj)
        if is_band:
            rim = obj.modifiers.new("Headband thickness", "SOLIDIFY")
            rim.thickness = .004
            rim.offset = 1
            rim.use_rim = True
        joint.meshes.append(obj)


def shaped_segment(name, origin, axis, radial, rings, material, swatch,
                   cloth=None, height=None, side=1):
    """Build a smooth garment or limb around a rest-pose joint axis.

    Each ring gives axial distance and two radii, in metres. Rounded
    ends overlap the adjacent rigid piece without a visible cut face.
    """
    sides = 16
    across = axis.cross(radial)
    vertices, faces = [], []
    for distance, width, depth in rings:
        center = origin + distance * axis
        for i in range(sides):
            angle = 2 * math.pi * i / sides
            vertices.append(center + width * math.cos(angle) * radial +
                            depth * math.sin(angle) * across)
    for row in range(len(rings) - 1):
        for i in range(sides):
            a = row * sides + i
            b = row * sides + (i + 1) % sides
            faces.append((a, b, b + sides, a + sides))
    faces.append(tuple(reversed(range(sides))))
    faces.append(tuple(range(len(vertices) - sides, len(vertices))))
    obj = make_mesh(name, vertices, faces, material, swatch)
    uv = obj.data.uv_layers.active
    for face in obj.data.polygons:
        if len(face.vertices) != 4:
            face.use_smooth = False
        elif cloth:
            bottom, top = CLOTH[cloth]
            start, end = height or (rings[0][0], rings[-1][0])
            # Pick the same half of the atlas for the outside of either leg.
            columns = [((i % sides) * side + sides // 4) % sides for i in face.vertices]
            if max(columns) == sides - 1:
                columns = [sides if col == 0 else col for col in columns]
            for loop, col in zip(face.loop_indices, columns):
                row = obj.data.loops[loop].vertex_index // sides
                v = min(1, max(0, (end - rings[row][0]) / (end - start)))
                uv.data[loop].uv = ((1538 + 123 * col / sides) / 2048,
                                    (bottom + 1 + (top - bottom - 3) * v) / 1024)
    return obj


def fit_uniform(side, sign, upper, lower, thigh, calf, material):
    arm_axis = Vector((sign, 0, 0))
    down = Vector((0, 0, -1))
    fore = Vector((0, -1, 0))
    lateral = Vector((sign, 0, 0))

    def piece(joint, name, axis, radial, rings, swatch="navy", cloth=None, height=None):
        joint.meshes.append(shaped_segment(side + " " + name, joint.pivot,
                                           axis, radial, rings, material, swatch,
                                           cloth, height, sign))

    # A single shoulder and sleeve, with a folded hem over the upper arm.
    piece(upper, "Sleeve", arm_axis, fore, [
        (-.069, .037, .043), (-.044, .074, .076), (-.012, .091, .088),
        (.032, .089, .087), (.092, .081, .080), (.156, .076, .075),
        (.183, .073, .072), (.188, .074, .073), (.196, .072, .071),
        (.197, .061, .060)], cloth="sleeve")
    piece(upper, "Upper arm", arm_axis, fore, [
        (.145, .045, .046), (.184, .062, .063), (.218, .059, .060),
        (.264, .053, .055), (.301, .050, .052), (.323, .044, .045),
        (.343, .025, .026)], "skin")
    piece(lower, "Forearm", arm_axis, fore, [
        (-.037, .028, .030), (-.021, .046, .047), (.006, .052, .053),
        (.053, .055, .056), (.099, .050, .051), (.156, .041, .043),
        (.214, .033, .035), (.256, .029, .031), (.277, .026, .027)], "skin")

    # The leg profiles follow the existing hip, knee and ankle pivots.
    piece(thigh, "Trouser thigh", down, lateral, [
        (-.053, .052, .072), (-.022, .079, .102), (.019, .094, .117),
        (.089, .103, .121), (.175, .104, .113), (.270, .096, .103),
        (.389, .086, .094), (.448, .086, .090), (.484, .085, .088),
        (.523, .074, .078), (.549, .049, .053)], cloth="trousers", height=(0, .98))
    piece(calf, "Trouser shin", down, lateral, [
        (-.058, .053, .057), (-.034, .075, .079), (.005, .084, .088),
        (.049, .086, .091), (.126, .087, .094), (.219, .080, .086),
        (.324, .071, .075), (.405, .067, .071), (.441, .069, .074),
        (.471, .069, .074), (.488, .064, .068)], cloth="trousers", height=(-.487, .493))


def grip_hand(side, wrist, forearm_direction, wand_direction, material):
    """Palm, knuckles, four curled fingers and opposing thumb around a handle.

    Returns hand pieces and the handle centre. All dimensions are in metres.
    """
    d=Vector(wand_direction).normalized()
    forward=Vector((0,-1,0))
    across=d.cross(forward).normalized()
    wrist=Vector(wrist)
    centre=wrist+Vector(forearm_direction).normalized()*.068
    objects=[]
    def ellipsoid(name, pos, scale):
        bpy.ops.mesh.primitive_uv_sphere_add(segments=10,ring_count=6,location=pos)
        o=bpy.context.object;o.name=f'{side} {name}'
        from mathutils import Matrix
        o.rotation_euler=Matrix((d,forward,across)).transposed().to_euler()
        o.scale=scale;assign_swatch(o,'skin',material);objects.append(o)
        return o
    def tube(name, points, radius):
        vs=[];fs=[];sides=6
        for i,p in enumerate(points):
            tangent=Vector(points[min(i+1,len(points)-1)])-Vector(points[max(i-1,0)])
            tangent.normalize();u=tangent.cross(d)
            if u.length<.01:u=tangent.cross(forward)
            u.normalize();v=tangent.cross(u).normalized()
            for n in range(sides):
                a=2*math.pi*n/sides
                vs.append(Vector(p)+radius*(math.cos(a)*u+math.sin(a)*v))
        for i in range(len(points)-1):
            for n in range(sides):
                a=i*sides+n;b=i*sides+(n+1)%sides;fs.append((a,b,b+sides,a+sides))
        fs.append(tuple(range(sides-1,-1,-1)))
        fs.append(tuple((len(points)-1)*sides+n for n in range(sides)))
        o=make_mesh(f'{side} {name}',vs,fs,material,'skin');objects.append(o)
    # Rounded palm sits behind the handle. A distinct wrist joins the forearm.
    ellipsoid('wrist',wrist+Vector(forearm_direction)*.013,(.031,.027,.030))
    ellipsoid('palm',centre-forward*.025,(.052,.024,.037))
    handle_centre=centre+forward*.004
    for i,along in enumerate((-.029,-.009,.011,.031)):
        r=.024 if i in (1,2) else .022
        path=[]
        for degrees in (-150,-100,-50,0,50,95):
            angle=math.radians(degrees)
            path.append(handle_centre+d*along+r*(math.cos(angle)*forward+math.sin(angle)*across))
        tube(f'curled finger {i+1}',path,.010 if i<3 else .009)
    # Thumb opposes the curled fingers and crosses the near side of the grip.
    thumb=[centre-d*.041-forward*.021-across*.020,
           centre-d*.034+forward*.004-across*.038,
           centre-d*.011+forward*.026-across*.029,
           centre+d*.006+forward*.031-across*.015]
    tube('opposing thumb',thumb,.012)
    bpy.ops.mesh.primitive_uv_sphere_add(segments=6,ring_count=4,
                                         location=thumb[-1],radius=.012)
    tip=bpy.context.object;tip.name=f'{side} thumb tip'
    assign_swatch(tip,'skin',material);objects.append(tip)
    return objects, handle_centre
