# tools/onesurface — the one-surface prototype

`one_surface` is phase 1's prototype (ROADMAP_IMMINENT.md, "The Ladder
Overhaul"): the Moon drawn as **one surface**, a function of place and
scale only, instead of a separate picture per level.

- **Height:** the measured relief (LOLA + the Kaguya stereo tiles in
  `data/relief/`, 237 m), cubic between samples, plus synthetic detail
  below what was measured: fractal relief scaled by how rough the measured
  ground nearby is, and simple craters from 400 m down. Every wavelength
  fades in as it grows past a few pixels, so detail arrives with the zoom.
- **Albedo:** the WAC mosaic blurred 2.5 km, with a fine mottle.
- **Light:** one sun, the game's (north-west, 35° up): lunar-Lambert
  shading, cast shadows marched along the sun, relief drawn 1.6× steep.

It evaluates the surface per pixel per frame in one shader (the game
version would cache it in tiles) and renders:

```bash
cmake --build build --target one_surface
xvfb-run -a ./build/src/one_surface --views                # the ladder's spans: 200, 25, 2.8 km
xvfb-run -a ./build/src/one_surface --old --frames 150     # a dive 600 -> 2.8 km, and today's beside it
#   --at LAT,LON (default 3.0,8.3)  --from KM --to KM (view height)  --size WxH  --out DIR
```

Frames are PNGs (`new_NNNN.png`, `old_NNNN.png`, `view_*.png`); ffmpeg
turns them into a video.

## What it showed (2026-12-17, 3.0 N 8.3 E, 1280x720)

| | today | one surface |
|---|---|---|
| worst change between two frames of the dive | 29.9/255, at 25 km (the cut) | 2.5/255 |
| the district vs the site over the same ground, landforms | 0.71 | 0.98 |
| same, fine detail | 0.43 | 0.86 |

The district is the measured relief alone (nothing synthesized is drawn
that large); the site is that same relief plus what was not measured.

## What it is not yet

- **Its synthetic layer is a stand-in.** The craters and roughness here are
  a few dozen lines; the game's world-anchored regolith (craters, clasts,
  grit, from `terrain_synthesis.cpp`) is what phase 1 proper puts there.
- **The relief tiles' JPEG blocks show** when the site enlarges them (8 px,
  1.9 km squares). Half the spline prefilter keeps them faint; the tiles
  should be deblocked or stored losslessly.
- **Cost:** 0.6–1.4 s a frame here, on a software rasterizer, for every
  pixel's height ~30 times (normal and shadow march). A real GPU is two
  orders faster; the game version caches the surface in tiles so a frame
  only draws them.
- **Coordinates are the region's**, centred on one place: the lattices'
  origins are zero because every view is centred there. A moving view
  computes them in double (the shader's comment says how).
