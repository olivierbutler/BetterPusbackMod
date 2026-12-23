# TEVY driver and cab adaptation

The original AST-3F driver artwork (Saso Kiselkov, existing BPB CDDL 1.0
assets) supplements the CC0 TEVY tractor. The transfer preserves the seated
driver, two clearance poses with gear pins and flags, and the original
day/night signal-stick animation. It uses the existing BPB instance
datarefs, without changing the state machine or animation producers.

The TEVY seat is repositioned and swivels together with the seated driver.
The original TEVY steering wheel is resized, tilted and positioned to match
the AST-3F driver's grip. Its column is attached at floor level, and the
wheel and column swivel with the seat so neither hand loses contact as the
driver changes orientation.
The standing poses are placed on either side of the tractor. A previously
unused atlas region contains the donor's day and night textures. The
original cabin glazing is made translucent and drawn after the opaque
geometry (see [OBJ8 translucency guidance](https://developer.x-plane.com/article/managing-translucency/)).
The emissive atlas has zero alpha outside the donor artwork, including the
glass tile, because X-Plane [adds emissive alpha to object opacity](https://developer.x-plane.com/article/additive-lighting/).
The validation and night preview explicitly account for that behavior.
The existing tractor, road-wheel steering, towbar and light geometry is retained.
`info.cfg` places the cab camera at `0.42 2.55 1.44` in BPB coordinates,
offset from the centreline to look past the exterior HVAC unit.

## Reproduce the exported asset

Use the pre-driver TEVY OBJ8 and day texture from the parent revision of
this asset change (`543cecd8fc60ba2babdafe6af788e2a20078c535`).
The original editable TEVY Blender model is not modified; this adaptation
is an explicit, reproducible post-export transfer. The generator asserts
the expected base mesh and donor layout rather than silently modifying an
incompatible revision.

From the repository root, with Python, NumPy and Pillow installed:

```sh
base=/path/to/pristine-tevy-assets
out=/path/to/generated-assets
donor=objects/tugs/AST-3F.tug
scripts='objects/src/TEVY Towbar'
python3 "$scripts/integrate_driver.py" --base "$base" --donor "$donor" --out "$out"
python3 "$scripts/validate_driver.py" --base "$base" --donor "$donor" --out "$out"
```

`base` contains `tevy-towbar-animated.obj` and `tevy-towbar-day.png` (the
latter from the generic livery). Install the generated OBJ into the tug
directory and the two PNG files into its `liveries/generic.livery` directory.
The optional Blender preview runner reads the actual exported OBJ and
evaluates the animation channels without X-Plane:

```sh
blender -b --factory-startup --python-exit-code 1 \
  --python "$scripts/preview_driver.py" -- "$out"
```

Pass `--steering-detail` after the output directory to render close views
of the seated driver in both directions.

Verification covers all 102 sampled driver orientation, clearance and
day/night combinations, unchanged wheel/towbar animation transforms,
steering-wheel grip alignment, texture transfer, glass draw order and unobstructed central view rays at
17 sampled driver orientations. The preview renders and tests do not
replace a simulator check of day/night appearance and the cab camera.
