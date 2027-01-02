Wing Walker Source
==================

The original Jungle Jim FBX and textures are retained under original/.
autogate/ contains the original Marshaller.obj, Marshaller.dds and
Marshaller_LIT.dds from AutoGate's DGSs-Marshaller directory at
2ad63d432fa07012cfbb810bfab0fb30cf237433. These are build inputs only.
Attribution and license details are in ../../wing_walker/ATTRIBUTION.txt.

Build with Blender 5.1.2 from this directory:

  /Applications/Blender.app/Contents/MacOS/Blender --background \
    --factory-startup --python-exit-code 1 --python build_wing_walker.py -- \
    "original/source/Construction worker black hammer2.fbx" \
    /tmp/wing-output /tmp/wing-preview

The first output path receives wing_walker.obj and the two 2048x1024 atlases.
The optional second output path receives PNG previews and the packed editable
airport-wing-walker.blend. No external model or Python packages are needed.

The FBX rest skeleton supplies joint pivots and arm targets. airport_uniform.py
extracts whole mesh parts from the first fixed-body draw range in AutoGate.
It fits the head and hearing protection to the existing gaze joint and the
jacket to the BPB torso. The AutoGate legs, arms, signals and animations are
not used. The navy sleeves, trousers, hands and wands retain their BPB rig.
The generator fits rounded shoulder,
elbow, hip and knee profiles to the original pivots. The navy atlas region
maps seams, folds, cuffs and pockets onto the clothing. The generator
exports a single OBJ8 joint hierarchy.
The hammer, original motion and extra held-pose meshes are not exported.
The lit atlas illuminates the jacket, strips and tubes, not the skin or handles.

Instance datarefs, in order (prefix bp/anim/wing_walker_):

  signal   0 hidden, 1 STOP, 2 STANDBY or departure, 3 CLEAR
  gesture  0 STOP, 1 STANDBY, 2 CLEAR, 3 lowered walking pose,
           3.5 STANDBY and 4 STOP on the entrance path (no CLEAR)
  turn    -1..0 left, 0..1 right, neutral at -1, 0 and 1
  stride   0..1, neutral double support at both endpoints
  gaze     -35..35 degrees, positive to the worker's right, head only

Gesture interpolates the local arm and wrist rotations. STOP crosses the
forearms with depth separation; STANDBY points both tubes down at 45 degrees.
CLEAR raises the right wand vertically. Signal alone switches its tube color
and halo. Both grips move with the hands. Use gesture 3 for turn and stride,
one at a time; the other motion input stays at zero.

Forward is OBJ -Z, as confirmed by the shoe toes. The instance supplies the
heading and 1.20 m of forward travel per stride cycle. The planted foot
moves toward +Z in the moving frame. There is no horizontal root travel in
the OBJ. The preview adds travel in Blender only. Frames 1, 40 and 80 show
STOP, STANDBY and CLEAR, followed by lowering, a right turn step sequence
and one walking cycle (frames 160..200). The night preview displays the
lit atlas alone. The X-Plane halo is an OBJ light, not a Blender lamp.

The generated OBJ has 8,685 visible triangles, including one right tube
variant. Compare two independent exports before replacing the runtime file.
The preview and offline geometry checks do not replace simulator acceptance.
