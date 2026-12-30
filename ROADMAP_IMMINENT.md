# ROADMAP_IMMINENT.md

**Last Updated:** 2026-12-17
**Current Sprint:** Terrain Synthesis & the Site-Selection Descent
**Timeline:** Phase 0 graphics track — the planet surface and how a colony is sited on it

---

## Where We Stand in Overall Roadmap

```
PHASE 0: Foundation & Architecture ███████████████████░ 85% MOSTLY COMPLETE
├─ Engine refactor ✅ COMPLETE
├─ View system ✅ COMPLETE
├─ Entity hierarchy ✅ COMPLETE
├─ Module system ✅ COMPLETE
├─ Data-driven architecture ✅ COMPLETE (Checkpoint 1)
├─ Graphics enhancement ~95% COMPLETE (needs polish pass)
├─ Terrain synthesis & site selection ~95% (its own track below)
└─ Transport network ✅ COMPLETE (~90%)

PHASE 1.5: Extraction Unit Overhaul ████████████████████ 100% ✅ COMPLETE
├─ Phases A-H (survey data, site selection, modules, pipeline) ✅ COMPLETE
├─ Module-specific UI rendering ✅ COMPLETE (display + interactive controls)
├─ Extraction UI redesign (dark sci-fi kit) ✅ COMPLETE (2026-08)
└─ Balance pass ✅ MOSTLY COMPLETE (upgrade costs still untuned)

TERRAIN SYNTHESIS & SITE SELECTION ████████████████████ ~100% (2026-08-25 → 09-21)
├─ Real-imagery chain (WAC mosaic → 100/25/5 km) ✅ COMPLETE
├─ World-anchored regolith below the data floor ✅ COMPLETE (CPU + GPU)
├─ Measured roughness field (mare vs ejecta) ✅ COMPLETE (2026-09-18)
├─ Orbital globe + 3-level survey ladder ✅ COMPLETE
├─ GPU synthesis path w/ CPU fallback ✅ COMPLETE
├─ Web/iPad build (271 MB heap, was 783) ✅ COMPLETE
├─ The Moon is the world: no 20x20 grid, places are lat/lon ✅ COMPLETE (2026-09-21)
├─ Descent wired into the game's colony placement ✅ COMPLETE (2026-09-21)
├─ Polar windows (tangent-plane frame) ❌ NOT DONE — claims past 80° refused
└─ Height-field Hurst exponent 📋 BLOCKED — needs LOLA, see graveyard 9

PROSPECTING REWRITE ████████████████░░░░ ~75% (design Phases 1-6 of 8)
├─ Phase 1: Data model & sub-cell grid ✅ COMPLETE
├─ Phase 2: Sweep mechanics (GPR) ✅ COMPLETE
├─ Phase 3: Sampling & crystal visuals ✅ COMPLETE (sprites rendered 2026-08)
├─ Phase 4: Lab pipeline ✅ COMPLETE (tools, separations, presets)
├─ Phase 5: Survey progress aggregation ✅ COMPLETE (scale bug fixed 2026-08)
├─ Phase 6: UI rendering ✅ COMPLETE (3 tabs, all controls reachable)
├─ Phase 7: AI / default mode ❌ NOT STARTED
└─ Phase 8: Objectives system ❌ NOT STARTED

PHASE 1: Core Resource System ██████░░░░░░░░░░░░░░ ~30% NEXT (1.2/1.3 partially addressed)
PHASE 2: Transport Network █████████████████░░░ ~90% LARGELY COMPLETE
PHASE 3: Advanced Production ░░░░░░░░░░░░░░░░░░░░  0% PLANNED
...
```

---

## The Ladder Overhaul (plan of 2026-12-17)

A review of the whole ladder found five structural problems: every level
is a separate picture (so level 3 is not level 2 with more detail); zooming
stretches the old picture then cuts, and builds stall on landing frames;
the UI was the prototype's (bitmap font, no shared style, unreadable text
over the ground); the browser frame was a fixed 1280x720; and site
selection is numbers in cards rather than a map. The plan, in its own
phase numbers (not the project's):

| Phase | What | State |
|---|---|---|
| 0 | Quick fixes (below) | ✅ done 2026-12-17 |
| 1 | One surface for the whole Moon: tiles where every pixel depends only on place and scale; one height model (LOLA + Kaguya + synthetic below 237 m), one albedo, one sun | ✅ the game's default ground since 2026-12-18 |
| 2 | Motion: every change a camera flight over that surface, detail streamed coarse to fine, no stalls; eased zoom, pinch, momentum | in progress: the dive streams, Esc flies back up, the globe flights land on built ground (2026-12-27), a drag's release builds in pieces (2026-12-30); slice 5 left |
| 3 | One UI system: shared tokens with the unit screens, motion, labels by zoom, a name for every place | alongside 1-2 |
| 4 | Site selection as a map: layers on the ground, the verdict on the ground, compare sites, a founding moment | after 2 |
| 5 | Colony and Sect views on the same surface; the domeforge Sect view merged | last |

### Phase 0: Quick Fixes ✅ COMPLETE

- The game fills the browser window at the viewport's shape (no black
  bars, sharper on big screens); the desktop window is resizable. Found on
  the way: the terrain passes put the viewport back at 1280x720 after every
  build.
- The ladder, Colony and Sect headers and dashboards are in Exo 2 (the
  bitmap font is gone from the ladder), mipmapped, with plates under any
  text on the ground; values right-aligned, long names and rock lines fit
  their card; debug readouts gone.
- Ground outside a named feature is named from the nearest one ("60 km E
  of Sinus Medii") instead of "Unnamed highland" (57% of the Moon).
- The "Click to found" callout and the hover chip stay on screen and off
  the cards; clicks on a card no longer reach the ground beneath it;
  feature outlines at levels 2-3 are the true circles (off by up to 240 km
  before) and their labels keep clear of the cursor.
- Esc no longer quits the desktop game.
- Supersampled is the default district style; real relief is
  `?district=relief`.

### Phase 1 Prototype: One Surface ✅ COMPLETE (the prototype)

- `tools/onesurface/` draws the Moon as one function of place and scale:
  measured relief (LOLA + Kaguya), synthetic detail below it that fades in
  with the zoom, the mosaic's albedo, one sun. A dive from 600 km to 3 km
  renders with no cut: the worst change between two frames is 2.5/255
  against today's 29.9 at the 25 km cut, and the district and the site
  agree over the same ground at 0.98 (landforms) against 0.71.
- Found: the relief tiles' JPEG blocks show at the site's enlargement
  (deblock or store losslessly); the synthetic layer is a stand-in for the
  game's own regolith, which phase 1 proper ports.

### Phase 1: The One Surface in the Game ✅ COMPLETE (the default since 2026-12-18)

- Made the default 2026-12-18, after four playtests: `/ladder/` draws
  every window -- district, site, Colony view -- and the globe's deepest
  zoom from the one surface. `?ground=chain` (`COLONY_GROUND=chain`) is
  the old ground, and asking for a district style (`?district=relief`)
  asks for it too, so old links mean what they did. Where the surface
  cannot run (WebGL1, a software rasterizer: the CPU path) the chain
  draws exactly as before, and no relief tiles are read for it:
  `SurfaceGroundInUse()` decides once and tells the tiles
  (`SetSurfaceInUse`). The browser check walks the game on the GPU path
  (the surface), on the CPU path (the chain, no relief), and with
  `chain` and `relief`.


- `/ladder/?ground=surface` draws every window (district, site, Colony
  view) as a view of the one surface (`GenerateSurfaceWindowGPU`): the
  site is the district's ground seen closer. Browser check runs it; the CPU
  path and WebGL1 fall back to the chain.
- Measured in a browser (SwiftShader, 1656x960): district 1.1 s, site
  0.17 s, data preparation included.
- Fixed 2026-12-18, from the first playtest: the surface was drawn upside
  down (north at the bottom: a crater shown at the cursor was 60 km away,
  so the site under it had none) -- `terrain_probe --north` now checks it
  against the mosaic in CI; zooming out at the district stayed blurred (the
  wider window wanted 100 relief tiles from a cache of 96 and reloaded for
  ever) -- it now reads a half-resolution level, and the district's own
  window covers the middle while it loads; zoomed in one notch, the view
  followed the mouse (the camera leaned onto the cursor until it was the
  cursor) and ran off its ground into black -- the wheel now zooms about
  the pointer like a map, the view holds still, the cursor reaches what is
  on screen, and a dive starts from the view as it is.
- Fixed 2026-12-18, second playtest: the site's craters read as bubbles
  pasted on (the prototype's: crisp parabolas, one in sixteen black, none
  of them in the district) -- the surface now carries the chain's crater
  design (bands from just above the data's floor, age^8 so most are soft
  dimples, cosine dishes, slightly out of round, clustered, fresh ones
  bright-haloed, drawn at their own depth), fading in from three pixels,
  so the district already shows the biggest the site shows; a drag ran off
  the window's picture onto the 1.3 km globe -- a skirt of pieces of the
  same surface, in the window's projection, now lies round it (built one a
  frame: what the screen needs, then a ring beyond it).
- Fixed 2026-12-18, third playtest: the globe zoomed in was a blur in the
  browser -- the web build took a quarter of the mosaic (2048 px, 5.3 km a
  texel, stretched over eleven screen pixels at x8). On WebGL2 it now
  takes the whole 8192 (uploaded from the synthesizer's decode, no heap
  copy), mipmapped, with the level chosen in the shader (so the +-180 seam
  shows no line) and Catmull-Rom where it is magnified. No cost per frame;
  WebGL1 keeps the quarter mosaic.
- Added 2026-12-18, the globe's deepest zoom (one surface only): once the
  globe has been still 0.35 s past about x4 (a desktop screen), the one surface is built for
  what is on screen, in pieces about a third of the view across (15 on a
  landscape screen, one a frame), and fades into the globe by lat/lon
  (`LunarGlobeDetail`, `uDetail` in `lunar_globe.cpp`; `UpdateGlobeDetail`
  in `rendermanager_survey.cpp`). Turning stays free: a move drops the
  build, and the shown picture turns with the globe until the next one
  replaces it. Measured in a browser (SwiftShader): 596 ms of work over
  5 s, longest frame 49 ms, against 1.0 s for one district build (each
  piece's mosaic is sampled at 0.5 km, not a fixed 1024 px: 85 of a
  piece's 100 ms went there). The default ground style gets none: built
  with the chain, supersampled or with its regolith off, it read worse
  than the photograph (stipple, the rilles lost).
- Fixed 2026-12-18, fourth playtest: zoomed out quickly, the deep zoom
  read as a darker, browner rectangle on the globe -- the surface is its
  own exposure and a warm grey, 0.83x the photograph's light. The globe
  now draws its light at the photograph's tone, matched over 16 km cells
  (the canvas averaged by exact halvings, the mosaic over the same cells;
  `MatchGlobeDetail`, 9-13 ms in a browser, once a build), and neutral:
  0.998x the photograph over the view, and the edge a zoom-out or a drag
  uncovers changes in sharpness only. `colony_preview --globe-then`
  draws a deep zoom built at `--globe` from another view, to see it.
- Open: relief holes (a missing DTM) read as smooth rectangles -- the
  builder should record coverage so the surface synthesizes the missing
  band there; the relief tiles' JPEG blocks; the clasts, grit and mottle of
  the game's regolith are not in the surface yet. (A release rebuilding the
  window in one frame: fixed in phase 2, slice 4.)

### Phase 2: Motion (in progress)

Slices, in order: (1) the dive into the site streams its ground; (2) Esc
flies back up instead of jumping; (3) the globe-to-district flight lands
on ground already built; (4) a drag's release builds in pieces, not in
one frame; (5) eased wheel zoom, pinch, momentum.

- Done 2026-12-18, slice 1: the district-to-site dive no longer stretches
  the district 8x and swaps to the site at the end, and no longer builds
  the site whole in its first frame (the flow asked for it). A picture of
  the one surface for each octave of the zoom, a quarter wider than the
  screen where the camera will be then, and last the site's own window,
  are built a piece a frame (nine each), coarse to fine, from when the
  pointer rests 0.4 s on a cell -- with a mouse, all 27 are there before
  the click -- and drawn where they lie as each becomes sharper than the
  one under it, edges feathered; the frame eases east-west into the
  site's projection (3% at 30 degrees, 10% at 60) so the last frame is the
  site's picture exactly, which goes into the terrain cache on landing.
  In flight, a picture the zoom has passed is skipped. About four site
  windows' work in all. `PlanDive` / `StepDive` / `SurfaceCanvas`
  (`rendermanager_survey.cpp`), `SurveyDivePath`
  (`site_selection_controller.h`). Not measurable here: the sandbox's
  software renderers take seconds a piece; the log line `TERRAIN: dive`
  says how many pieces were built before the click and in flight, and the
  longest.
- Done 2026-12-18, slice 2: Esc from the site flies back up to the
  district instead of jumping. The controller ascends at once and flies
  the dive backwards over the district (flight kind 3, from where the
  site's view was, zoomed and moved as the player left it, to the
  district framed as it arrives); its first frame is the site's last
  (measured: 0.04 of 255 apart). The dive's own pictures are kept while
  the player is on that site and serve the way up, finest first -- the
  walk: 0 pieces built in flight -- and a second dive into the same cell
  builds nothing at all. After a drag at the site the district is
  re-centred, so new pictures are built in flight (18 pieces) and the
  district itself whole in the first frame (the drag hitch slice 4
  removes). On the chain's ground the site's own picture still shrinks
  into the district rather than vanishing. `lunar_map` cannot draw the
  flight and stays instant (`SetAscentFlies`). The district-to-globe Esc
  is still instant: slice 3.
- Done 2026-12-27, slice 3: the claim's flight off the globe lands on the
  district's own picture instead of swapping to it, and Esc at the
  district flies back out to the globe (flight kind 4) instead of
  jumping. The district's window is built in flight, a piece a frame,
  instead of whole in the flight's first frame, laid into the globe by
  lat/lon as it becomes sharper than the photograph, and adopted on
  landing; the way out draws the cached window the same way. The
  surface's tone differs from the photograph's (darker over Mare
  Imbrium by about 16 of 255), which drew its edge as a step of 7/255
  across the screen; now the picture goes to its own tone over the last
  two octaves while a multiply pass takes the globe round it the other
  way, and the step is gone (the strongest edge left in any frame is a
  crater). Measured in the walk: the last claim frame against the
  district, and the district against the first frame out, are 1 of 255
  apart at the median (the region borders the rung draws aside). The
  flight's camera is no longer held to `ORBITAL_ZOOM_MAX`, so a portrait
  screen lands at the district's scale too. In a browser the pieces wait
  for the relief tiles through the flight's first half, so the window is
  not built again whole after landing.
- Done 2026-12-29, the zoom's lag: playtested, the claim's flight
  stuttered. Measured: a district piece of the 3 x 3 was 70 ms of CPU
  natively (heights 22, spline and upload 26, roughness 15, albedo 5) and
  75-145 ms in a browser, a slow frame each through the flight's second
  half. Now (1) the district is built from the moment the pointer rests
  on the globe, as the dive's pictures are at the district, so with a
  mouse the flight finds most or all of it built (the walk's second
  colony: 14 of 25 pieces before the click); a touch's first tap aims,
  so the build starts there; (2) the flights' pictures are 5 x 5 pieces,
  the work the same, a frame's share a third: longest claim piece in the
  browser 55 ms (was 143), dive pieces 36 ms; (3) the skirt round a
  window rung is in pieces a quarter of the picture's side, not half
  (21-47 ms in a browser, was 85-190 ms, one every tenth of a second
  for seconds after each landing), and its ring beyond the screen waits
  while the dive the pointer rests over is building. A browser has one
  thread, so a piece is still a frame's work: moving it off the frame
  (a worker) is the remaining step if a playtest still feels it.
- Done 2026-12-30, slice 4: a drag's release no longer builds the moved
  window whole in one frame (in a browser about 770 ms; on llvmpipe 2.5 s).
  It is built a piece a frame (25, each once its own relief tiles are in,
  1.5 s at most), while the window drawn before and its skirt stay on
  screen, laid where they lie in the new window's frame -- two windows'
  projections map onto each other by a rectangle, so this is exact -- and
  whole, it goes into the terrain cache and fades in over 0.2 s. Measured:
  the frame after the swap is the frame before it to 0.5 of 255 (mean),
  no shift; in a browser the longest piece was 53 ms. The first zoom out
  at a rung (the wider window, 711 km at the district) streams the same
  way over the rung's own window and its skirt. Left as it was: at the
  release the ground still moves by the change of projection (the new
  window's cosine): up to 4 px at the screen's edge for a 25 km drag north
  at 33 degrees, more further from the equator. The walk drags at the
  district and back (`district_drag_*`, `district_dragback_*`), and zooms
  out (`district_out_00`, the first frame; `district_out`, streamed).

## Recent Completions (2026-09-24)

### The District Is the Moon's Real Relief ✅ COMPLETE

- Level 2 (200 km) was the synthesizer: noise sized for 25 km over a
  1.33 km mosaic. Studied five ways at Sinus Medii, Tycho, Hadley and
  Tsiolkovskiy; real relief lit by the game's sun was clearly best at
  all four, the mosaic alone second, ML upscaling no gain.
- Now the district is drawn from Kaguya stereo heights (237 m/px),
  stored above LOLA in 4° JPEG tiles (`data/relief/`, 85 MB for the
  whole Moon, 94 % of it measured), streamed a tile at a time; no synthesized detail at
  that scale. Lit by the chain's fixed north-west sun; coloured by the
  mosaic blurred 2.5 km, so the photographed sun does not shade it twice.
- Desktop and browser, GPU and CPU; the browser check requires "real
  relief" at the district. Design: `docs/design/site-selection/level2-relief.md`.
- **Later, if wanted:** a moving sun — the relief is real, so any sun
  lights it correctly; it belongs with a day/night clock.
- **Second style:** the synthesizer supersampled 2x (the default since
  2026-12-17; relief is now `/ladder/?district=relief`). It continues into
  level 3 (still synthesized from the photograph); the relief does not —
  over highland its landforms match level 3 at 0.73 against 0.95. Open:
  pick one, or build level 3 on the relief too.

### The Playtest Site Says Whose Build It Is ✅ COMPLETE

- A playtest of the ladder showed the old Planet view and grid picker:
  it was the excavation branch's month-old game, which that branch
  still publishes at `/` on the shared Pages site.
- `/ladder/` (the game) and `/ladder/walk/` (with notes) — no other
  branch builds them, so they are always this branch's.
- `/` is now an index of the playtests (`tools/pages/index.html`): what
  each address is and which branch builds it. `/viewtest/` retired.
- Every page names its build (branch, commit, time) in its tab title;
  the game also on its title screen.
- **Still open:** the excavation branch's deploy still builds `/` and
  `/viewtest/` from its old game; changing it needs that branch (its
  session, or a permission rule). The real end is merging the branches.

### The Site Level Is Sharp in the Browser (WebGL2) ✅ COMPLETE

- Level 3 in a browser was built at 512 px for a 44 km-wide picture and
  drawn ~3x stretched: blurred. WebGL1's shaders cannot run the
  regolith, so it was built on the CPU and kept small.
- The web build is now WebGL2 (WebGL1 fallback). The terrain passes
  compile as GLSL ES 3.00 there, so the GPU builds the regolith; window
  chains (district, site, Colony view) are built at the screen's width.
  Measured in a browser: level 3 at 1280 px on the GPU, fine detail up
  ~3.5x. The browser check now requires WebGL2 + GPU + >= 1024 px on the
  GPU path, and was seen failing on a WebGL1 build.
- Still blurred on a real laptop after that: the browser chose its path
  by the desktop's rule (GPU only if a 512 px probe takes ≤ 40 ms), and
  the probe now draws the regolith. In a browser the CPU alternative is
  one thread, ~500 ms, so the GPU is now kept unless it is the slower of
  the two. `?debug=1` puts the path and the window's size on screen.
- Confirmed on the reporter's laptop (`?debug=1`): WebGL2, GPU path
  (probe 38 ms), site level at 1024 px, sharp. Window chains are now
  sized from the probe's cost (400 ms budget) instead of a fixed 1024
  cap, so that laptop builds it at the screen's 1280.
- **Still open:** the iPad — which path it takes, speed, memory.

### Dragging Levels 2 and 3 ✅ COMPLETE

- The master design says the player may pan at any level; the retired
  `/regolith/` descent and `lunar_map`'s flat-map explorer could, the one
  ladder never had. Now a drag at levels 2 and 3 slides the view with the
  pointer (the globe drawn at the view's scale fills the uncovered edge),
  and the release moves the window there: ground rebuilt, region card
  re-labelled if a border was crossed ("REGION - UNDER THIS WINDOW"), and
  Esc comes back up to a district, or a globe, centred on where you are.
- Checked in the browser: a 300 x 150 px drag moved the district 64.4 km
  east / 32.2 km north, exactly the drag's ground; the rebuilt ground
  lines up with the old shifted by the drag; zoomed in, the view no
  longer drifts after the release (the lean holds until the next zoom).
- `lunar_map` does not feed the button yet, so it cannot drag.

### The Globe, Coming Back to It ✅ COMPLETE

- Back from the district (or out of a colony) the globe was left at the
  dive's zoom, about 19x — one district across the screen. It now comes
  back at x1.3, most of the moon in view, facing the place just left
  (`SITE_GLOBE_RETURN_ZOOM`, in the shared controller: game and
  lunar_map).
- The globe is still by default; right-click at level 1 turns the spin
  on and off (the game's right-click there used to be a Back with
  nowhere to go), and leaving the globe turns it off, so a return finds
  it still. lunar_map's SPIN button had read OFF while the globe drifted
  — the globe's own default was a 2.5 deg/s drift — so its first
  right-click seemed to do nothing.

## Recent Completions (2026-09-23)

### One Ladder, in the Game, With Its Ground on the Web ✅ COMPLETE

- **One level ladder.** Globe → District (200 km) → Site (25 km) is the
  only thing called a level; four other ladders were removed (graveyard
  entry 10), and `survey_cursor_test` runs in ctest as `level_ladder`.
- **The wiring branch merged in.** `lunarmap-wiring-site-selection`
  (the entry below) is now this branch: the game founds colonies through
  the ladder, and `lunar_map` is the same controller as an instrument.
- **The site level's ground on the web, in both places.** `lunar_map`'s
  layer came up grey in the browser (the cost model read the GPU probe
  while the CPU built it); the game's site level came up craterless on
  any device with a real GPU (WebGL1 cannot draw the regolith). One
  question now decides who builds a chain, `TerrainChainOnGpu()`, and
  the CPU build is sized to a measured 1.2 s budget. Desktop renders are
  byte-identical.
- **Guarded before every deploy:** a browser at 1656×960 walks to the
  site level in `lunar_map`, the game, and the game with `?terrain=gpu`,
  and fails if the regolith is missing. It was seen failing on the bug.
- The title screen starts on a tap as well as ENTER, so a tablet can
  play the game (now at `/ladder/`, see 2026-09-24).
- **Still open:** the iPad itself — heap on the shell badge, and how the
  CPU-built site level feels there (~0.5 s per level arrival measured in
  a software browser).

## Recent Completions (2026-09-21)

### The Moon is the World; the Descent Founds Colonies ✅ COMPLETE

Five commits on `claude/lunarmap-wiring-site-selection-b9lwaw`, following
`docs/design/site-selection/game-integration-plan.md` in its order
(B0, A1, A2, B1, B2–B4; §8 there is the as-built record). Merged into
`claude/lunar-elevation-lola-dem-1dcdtj` on 2026-09-23, on top of that
branch's one-ladder cleanup and the web site-level fix.

- **The 100 km playfield is gone** (graveyard entry 11). Every colony,
  sect and unit carries a `LunarPoint`; the resource ground truth is a
  function of the place (`ResourceManager::GroundAt`: region composition
  from `IdentifyRegion`, a hashed 20 km variation, the depth-bias table,
  one world seed); each view draws in a `LocalFrame` about what it looks
  at at the same 50 m a unit; the terrain cache is keyed by (place, span).
  Two colonies can stand on opposite sides of the Moon at once; sects are
  placed freely, 5 km apart, inside a 25 km window.
- **The descent is the founding flow.** Orbital (hover names the region,
  click claims) → District (`View::District`, 200 km, 25 km cursor, LOLA
  statistics on the level card) → the site rung (the Colony view with no
  colony under it: 1.5 km cursor, live `EvaluateSite` + `JudgeSite`
  verdict) → a green click founds; the Colony view opens on the same
  texture with the base under the cursor. Esc walks back up the rungs
  it came by. `SiteSelectionController` is shared with `lunar_map`;
  `SurveyFlow` runs it for the Engine, `colony_viewtest` and
  `colony_preview`; `rendermanager_survey.cpp` draws it.
- **D7 measured at Shackleton:** past 80° the equirectangular windows
  smear and the two frames disagree about east, so polar claims are
  refused with a strip message naming the picture. The tangent-plane
  frame is the open item.
- **Web:** the LDEM_16 model ships in `src/assets/planet/lola/` (the game
  and the harness preload it); the globe's albedo comes from the
  synthesizer's one grey decode of the mosaic (debt item 13 closed). The
  device heap is still to be read off the shell badge.
- **Instruments:** `colony_inspect LAT LON`, `colony_preview --view
  survey --rung … --hint …`, `colony_viewtest --shots --pick --aim`
  (claim → district → site → found → colony → sect, flight frames at
  25/50/80 %, a second colony on the far side); tests
  `test_ground_truth.cpp`, `test_site_founding.cpp` (ctest 181).

## Recent Completions (2026-09-18)

### Terrain Synthesis & the Site-Selection Descent ✅ COMPLETE

98 commits on `claude/lunar-elevation-lola-dem-1dcdtj`. The planet surface
is now generated from real lunar imagery at every scale the player sees, and
colony siting happens on a real-coordinates descent rather than a grid click.

**The synthesis**
- **World-anchored regolith** — below the WAC mosaic's ~1.33 km/px floor the
  chain invents ground: fractal residual, clustered crater population, clast
  bands, grit, albedo mottle. Anchored to the moon, not the window, so the
  same place regenerates the same ground from any framing (graveyard 8 is
  the per-window version that was removed).
- **Ported to the GPU** as fragment passes, and to JS in the bench; all three
  share one lattice (`detail_noise.h`) and agree to RMS 0.71/255.
- **Measured roughness field** (2026-09-18) — where the invented relief lands
  is now read off the mosaic instead of guessed from albedo. The old proxy
  was 93% clamped at the sect rung, i.e. a constant exactly where the
  regolith is the picture. Procellarum 0.90x Mare Imbrium, Tycho 4.29x.
- **One synthesis, not two** — `lola_dem`'s independent sub-floor was
  measured to be double-counting and deleted (graveyard 9).

**The descent**
- Orbital globe you can turn (replacing 12 baked frames, graveyard 3), then
  a 3-level survey ladder: ~3000 km → 200 km district → 25 km site with a
  1.5 km build footprint. `survey_cursor.*` owns the geometry; the cursor is
  always the footprint of the level below.
- Buildability assessed from real LOLA elevation, not RNG.

**Instruments**
- `tools/lunarmap/` (`lunar_map`) — the descent harness, deployed to
  `/lunarmap/`. `--site`, `--chain`, `--siteshot`, `--subfloor`.
- `tools/terrainprobe/` — CPU vs GPU, timed, per-level statistics, and a
  location's roughness as a multiple of Imbrium.
- `tools/surveycursor/` — headless geometry self-test.
- `prototypes/planet_visuals/regolith_*` — the JS bench the regolith was
  designed in, at `/regolith/`.

**Made it run on a phone**
- Web heap 783 MB → 271 MB: `LoadAlbedo` was converting the 8192x4096 mosaic
  through raylib's `ImageFormat`, which routes every pixel through a 16-byte
  float intermediate — 512 MB in one call, and emscripten never gives heap
  back. That, not the terrain work, was the iPad black screen.
- GLSL ES 1.00 cannot run the regolith (no `uint`, no bitwise ops), so
  `TerrainGpuCanSubFloor()` routes WebGL1 to the CPU rather than silently
  dropping it.

**Housekeeping (2026-09-18)**
- Windows CI had been red for 23 days over a one-line `M_PI` portability
  break; green on all six workflows now.
- ~570 lines of dead code removed (parked sub-floor, orphaned helpers).
- CLAUDE.md and `tools/lunarmap/README.md` corrected — the README documented
  23 of 38 flags and described `--detail` as on by default a fortnight after
  it was parked at 0.

---

## Recent Completions (2026-08-18)

### Sect View Visual Redesign ✅ COMPLETE

- **Orbital layout** - Sect view rebuilt as a hub-and-spoke base: central
  hex-glass dome (development readout), 8 unit dome stations, connector arms
  with status conduits and socket LEDs, outer ring road with crossbar lamp
  seams, twin entry rails with gate boxes. Fully procedural (no sprite assets).
- **Ray-shaded domes** - Per-pixel sphere lighting (Lambert + two-lobe Blinn
  specular + fresnel + bounce) baked into cached textures per tint/size/seed;
  per-unit lighting character seeded from unit type name.
- **Procedural unit glyphs** - 8 icon drawings (derrick, sprout, factory,
  truck, tower, flask, bolt, crane) replacing texture thumbnails in this view.
- **Design docs** - New `docs/design/sect-view/` module (HUD element
  inventory, surroundings brainstorm, hover tooltip design) registered in the
  design index and CLAUDE.md auto-context table.
- Follow-up work is planned in `docs/design/sect-view/sect-view-elements.md`
  (tooltip card frame, blocker detection, alert badges).

## Recent Completions (2026-08)

### Prospecting Polish, Economy & Dev Tooling ✅ COMPLETE

Built on the May 2026 prospecting rewrite (see next section).

**Gameplay / correctness**
- **Composition scale fix** — `ResourceManager` stores absolute quantities
  (hundreds–thousands); the prospecting chain assumed 0-1 fractions.
  Richness was pinned at 100% and compositions rendered as `-36104%`.
  `ProspectingGrid` now separates `GetGroundTruth()` (composition fractions)
  from `GetQuantity()` (absolute quantity); sweep signal uses quantity,
  displayed composition uses fractions. `RICHNESS_NORMALIZATION` recalibrated
  2.0 → 10000.0 against dumped real data.
- **Three unreachable features wired up** — CALIBRATE (calibration decayed
  with no restore path), DISCARD SAMPLE (a full 16/16 tray permanently
  blocked collecting), and lab PRESETS (`ApplyPreset` had no UI at all).
- **Energy costs enforced** — sweeps/drills/tools/separations/presets are now
  charged against unit storage, gated before commit (unaffordable controls
  grey out), refunded on failed actions, with stored energy shown in the
  status bar (gold <300 E, red <100 E).
- **Crystal sprites rendered** — 400 pre-rendered sample sprites were
  committed but never drawn; the tray showed letters. Now drawn via a lazy
  texture cache with runtime element tinting.

**UI**
- Full extraction-unit redesign to the dark sci-fi kit: design tokens,
  procedural line icons, floating cards, hazard-striped destructive buttons,
  segmented gauges, wireframe blueprint art.
- Theme applied to all extraction menus (sweep/samples/lab, excavation,
  beneficiation, operations, directives, overview).
- Touch-first feedback (pressed / flash / persistent applied state) and
  radio-style selection rows.

**Tooling & docs** (see `docs/dev-workflow.md`)
- `tools/preview/` — headless panel screenshots (~5s for a 12-panel set),
  fixed world seed for reproducibility
- `tools/playtest/` — interactive prospecting sandbox, also built for Web and
  deployed to GitHub Pages `/playtest/` for phone testing
- `tools/inspect/` — dumps real generated data; found the composition bug
- `tools/shell-test/` — canvas-fit regression test for `minshell.html`
- Mobile web fix (SHELL v4): framebuffer pinning + canvas fitting
- Guides: `docs/guides/ui-panels.md`, `module-architecture.md`,
  `feature-completeness.md`

### Prospecting Rewrite ✅ COMPLETE (2026-05)

The prospecting system was **rebuilt from scratch** into `src/Prospecting/`
following `docs/design/prospecting/`. A Core Samples model replaced the
previous scan-based system.

- New subsystem: `ProspectingGrid`, `SweepEngine`, `SamplingEngine`,
  `LabEngine`, `SurveyProgressEngine`, `SampleTray`, fronted by the
  `ProspectingSystem` facade
- Sweep (GPR bands) → Sample (core drilling, 4 depth layers) → Lab
  (XRF/LIBS/assay/separations) → survey progress
- Crystal sample sprite set generated (`tools/crystal_gen`, 400 sprites)
- Contract with extraction unchanged: `surveyProgress` + `markedSites`

> **⚠️ The sections below describe the pre-rewrite prospecting system.**
> `PerformLIBSScan`, scan profiles, calibration standards, adaptive infill
> campaigns, prospecting objectives, and `ProspectingAI` were **removed** in
> the rewrite. Objectives and AI are planned to return as design Phases 8
> and 7. Retained for historical context only.

---

## Recent Completions (2026-01-31)

### Phase A: Foundation - Survey Data & Unlock Registry ✅ COMPLETE

- **A1: Orbital Survey Data Model** - Added `OrbitalSurveyData` struct to ResourceManager with 11 fields (Fe%, Ti%, Si%, Al%, Ca%, Th ppm, K ppm, hydrogen signal, solar illumination, terrain slope, earth visibility). Procedural generation from resource clusters. `GetSiteArchetype()` classification.
- **A2: Unlock Registry** - Created header-only `UnlockRegistry` singleton (`src/UnlockRegistry/unlock_registry.h`) with 14 available techs. Debug key F5 cycles unlocks, F6 prints survey data.
- **A3: Missing Resource Types** - Added Ti, Al, Ca to `ResourceType` enum, resource generation, game_types.toml.

### Phase B: Site Selection UI ✅ COMPLETE

- **B1: Colony Site Selection View** - Added `View::SITE_SELECTION` enum. Ctrl+click in Planet view enters site selection mode instead of placing colony immediately.
- **B2: Instrument Panels** - Full `DrawSiteSelectionView()` with GRS bar charts, Neutron Spectrometer, Thermal Mapper, Site Assessment panel with archetype recommendation.
- **B3: Confirm Site & Archetype** - Colony receives `SiteArchetype` with bonus multipliers (Mare +20% Fe/Ti, Highland +20% Si/Al, Polar +50% H2/WATER, KREEP +30% Science, Lava Tube +15% all).
- **B4: Sect Placement Preview** - Ctrl+hover in Colony view shows resource tooltip (Fe, Ti, Si, Al, Ca, H2 with HIGH/MED/LOW ratings).

### Phase C: Module Architecture Overhaul ✅ COMPLETE

- **C1-C2: Extraction Modules** - 5 specialized modules: PROSPECTING, EXCAVATION, BENEFICIATION, OPERATIONS, DIRECTIVES. All tier 0-3 with dependencies.
- **C3: Stub Modules for Other Units** - Farming (5), Energy (5), Manufacture (5), Research (5) modules named and structured.
- **C4: game_types.toml** - Full tier data for all 5 extraction modules with energy, dependencies, consumption, upgrade costs.
- **C5: Tier Upgrade Logic** - `UpgradeModuleTier()` checks UnlockRegistry and resource costs.

### Phase D: Prospecting Module ✅ COMPLETE (Data Model)

- `ScanResult` struct with elements, minerals, hydrogen, quality
- `PerformLIBSScan()` with tier gating, cooldown, energy cost
- `MarkSiteForExcavation()` / `UnmarkSite()`
- Scan cooldown tracking in Update()

### Phase E: Excavation Module ✅ COMPLETE (Data Model)

- `Excavator` struct (id, gridPos, method, depth, rate, wear)
- `MoveExcavator()`, `SetExcavatorDepth()`, `SetExcavatorRate()`
- Tier-based max depth and excavator counts
- Wear accumulation in Update()

### Phase F: Beneficiation Module ✅ COMPLETE (Data Model)

- `SeparationNode` struct with 7 types (SIZE_SORT, MAGNETIC, ELECTROSTATIC, THERMAL, CHEMICAL, MRE, DIRECT_OUTPUT)
- Predefined factory functions in `SeparationNodes` namespace
- Chain management: `SwapSeparationNodes`, `AddSeparationNode`, `RemoveSeparationNode`
- Tier upgrade rebuilds separation chain

### Phase G: Operations & Directives ✅ COMPLETE (Data Model)

- `DirectiveType` enum: NONE, PRIORITIZE, MAXIMIZE, CONSERVE, EXPLORATION_MODE, EMERGENCY_HARVEST, THERMAL_SYNC
- `ActiveDirective` struct with type, target resource, strength
- `SetDirective()` with tier gating
- `GetOperationsEfficiencyModifier()`: tier 0=0.85, tier 1=1.0, tier 2=1.1, tier 3=1.20

### Phase H: Integration ✅ COMPLETE

- Rewrote `ProcessExtraction()` with full pipeline:
  - Stage 1: Excavation (operations modifier, directive modifier, excavator count)
  - Stage 2: Beneficiation (separation chain processing)
  - Stage 3: Add to storage
- Updated ROADMAP_OVERALL.md with Phase 1.5 section

### Extraction Unit UI Overhaul ✅ COMPLETE (Display Panels)

- Dark-themed RenderManager-based UI for extraction units (non-extraction units fall back to old white UI)
- **Left panel:** Module list with hover/selection highlighting, status borders (green=active, gray=inactive, red=locked)
- **Center panel:** 5 module-specific display panels:
  - Prospecting: scan grid visualization, scan history, marked sites
  - Excavation: excavator fleet table, depth/rate/wear display
  - Beneficiation: separation chain node visualization with efficiency/wear
  - Operations: efficiency modifier display, shift status
  - Directives: active directive display, available directives list
- **Right panel:** Build/Upgrade/Activate/Deactivate buttons with cost breakdown, tier info
- **Resource overview:** Production/consumption table and storage bars
- **Bottom bar:** Message fade system (UpdateMessage called in Unit::Update)

### Resource Model Split (2026-02-08) ✅ COMPLETE

- **ResourceDescriptor table** - Single source of truth (`resource_types.h`) for name, color, category (SINGULAR/TYPED), and subtypes per resource
- **Typed resource flow** - `Colony::ReceiveTypedSurplus()` / `Colony::ProvideTypedResource()` wired into Sect push/pull
- **Auto-balance iteration fix** - Colony deficit transport and auto-balance now iterate descriptors via `GetResourceDescriptors()` instead of raw `static_cast<int>` loops
- **New typed resources** - MACHINERY, ELECTRONICS, ALLOYS, CONSTRUCTION_MATERIALS added to enum with subtypes

### Extraction UI Font Scaling (2026-02-08) ✅ COMPLETE

- **Font texture size** - Increased from 32pt to 48pt for crisper rendering
- **FS() size multiplier** - All extraction view `DrawTextEx`/`MeasureTextEx` calls wrapped with `FS()` returning `baseSize * 1.30f` (XL preset)
- **Scan log improvements** - Prospecting scan history bars enlarged (10px → 16px), element labels now show name + percentage (e.g. "Fe 42%")
- **Font choice** - Evaluated Orbitron, Rajdhani, Chakra Petch, Titillium Web; kept Exo 2 (Regular + Bold)

### Prospecting Gameplay Overhaul (2026-02-21) ✅ COMPLETE

- **Scan-gated extraction** - `ProcessExtraction()` applies `scanMultiplier`: 0.35 (unscanned), 1.0 (scanned), 1.15 (marked). Prospecting is now mandatory for efficient extraction.
- **Tier-dependent scan noise** - `PerformLIBSScan()` rewritten:
  - Tier 0: Visual estimation — quality stars + LOW/MED/HIGH categories only, no numbers. 5s cooldown, 10 energy.
  - Tier 1: LIBS — numeric values with ±15% noise. 3s cooldown, 50 energy.
  - Tier 2: Multi-spectral — ±5% noise + minerals + hydrogen.
  - Tier 3: Deep survey — exact values, no noise.
- **Tier 0 scanning enabled** - Previously blocked at `tier >= 1`; now all tiers can scan. Tier 0 provides extraction rate unlock but no precise data.
- **Colony Ctrl overlay nerfed** - "RESOURCE PREVIEW" → "ORBITAL SURVEY". Removed exact abundance numbers. Shows only LOW/MED/HIGH categories with "(prospect for detail)" hint.
- **Geological confidence system** - `GetGeologicalConfidence()` counts scanned cells in 5x5 grid (each = 4%). Up to +10% bonus added to `GetOperationsEfficiencyModifier()` when Operations module is active.
- **UI updates** - Prospecting panel: tier-aware titles (VISUAL ESTIMATION / LIBS SCANNER / etc.), accuracy labels, confidence meter. Scan history: Tier 0 shows category tags, Tier 1+ shows composition bars. Operations panel: shows survey coverage bonus. Cooldown bar adjusts for 5s (T0) vs 3s (T1+).
- **Data model** - `ScanResult` extended with `scanTier` (int) and `categories` (map<ResourceType, string>).

### Prospecting Phase 2 Expansion (2026-02-21) ✅ COMPLETE

Six new mechanics adding depth to the prospecting system, plus AI auto-management:

- **Scan Profiles** - Three configurable presets (Quick/Standard/Deep) affecting power, pulse count, cooldown, energy cost, and survey progress multiplier (0.6×/1.0×/1.5×). T0 locked to "Visual" (0.8×); T1+ selects profiles.
- **Survey Progress Model** - Each cell tracks `surveyProgress` (0-100%). Each scan adds `baseTierProgress × profileSurveyMult × calibrationQuality × √(1 - currentSurvey)`. Diminishing returns, every scan helps. T0→~25 scans to 100%, T1→~8, T2→~6, T3→~3. Extraction efficiency = `0.35 + 0.65 × surveyProgress`. Replaces old scanCount/3 hard cap.
- **Calibration Drift & Standards** - `calibrationQuality` degrades 0.02 per scan (floor 0.5). Directly multiplies survey progress gain per scan. Manual calibration (30s, blocks scanning) restores to 1.0. T3 auto-calibration eliminates drift. Colored gauge in UI.
- **Depth Profiling** - `DepthLayer` enum (SURFACE/SHALLOW/MID/DEEP) with depth-biased resource generation. H2 concentrated on surface, Fe/Ti concentrated deep. Excavator depth determines which layer is extracted. T1 scans reveal surface, T2 adds shallow, T3 reveals all 4. Column visualization on hover.
- **Adaptive Infill Campaign** - Queue cells for automated sequential scanning (T2+, cap 10; T3 unlimited). START/PAUSE/CLEAR controls. Completed campaigns award +5% geological confidence. Middle-click to queue.
- **Prospecting Objectives** - Three objective types: THRESHOLD (find rich vein → +25% extraction for 5 days), COVERAGE (scan N cells → +5% permanent confidence), GRADIENT (find deposit edge → +15% for 3 days). Generated per tier (T1=1, T2=2, T3=3). Completed objectives replaced with new ones.
- **AI Auto-Management** - `ProspectingAI` struct with auto profile selection (Quick for first scan, Deep for marked, Standard for low quality), auto calibration (triggers when quality < threshold), and T3 auto campaign (spiral survey of unscanned cells). Toggle checkboxes in UI. AI decisions displayed as messages.

**Files modified:** `game_enums.h` (DepthLayer enum), `game_constants.h` (calibration/campaign/objective/survey constants), `resource_manager.h/.cpp` (LayeredResourceTile, depth-biased generation, GetResourcesAtGridLayer), `unit.h` (4 structs, extended ScanResult with surveyProgress, ScanProfile with surveyMultiplier, 20+ new methods), `unit.cpp` (all logic), `rendermanager.cpp` (full DrawProspectingPanel overhaul).

### Survey Progress Rework + Panel UI Fixes (2026-02-22) ✅ COMPLETE

Replaced opaque scanCount/3 extraction formula with transparent **Survey Progress** model, plus panel UI fixes:

- **Survey Progress Model** - Per-cell `surveyProgress` (0.0-1.0) replaces scanCount-based extraction gating. Formula: `progressGain = baseTierProgress × profileSurveyMult × calQuality × √(1 - currentSurvey)`. Every scan always helps (diminishing returns, no hard cap). Base progress: T0=10%, T1=20%, T2=30%, T3=45%. Extraction efficiency: `0.35 + 0.65 × surveyProgress`.
- **Profile survey multipliers** - Quick=0.6×, Standard=1.0×, Deep=1.5× directly multiply survey gain. Profile tooltip now shows "Survey: X.Xx" instead of "Noise: X.Xx".
- **Calibration affects survey gain** - `calibrationQuality` now directly multiplies survey progress per scan (not just hidden noise). Player sees: low calibration → less survey % per scan → time to recalibrate.
- **UI: Survey bars on grid cells** - Mini progress bar (3px, color-coded) at bottom of each scanned cell + percentage text, replacing old scan count badge.
- **UI: Survey + Efficiency readout** - After interaction hints: progress bar with "Survey: XX%", then "Extraction Efficiency: XX%".
- **UI: Deferred tooltip rendering** - Hover tooltip now draws AFTER depth profile (z-order fix).
- **UI: Depth profile limited to tier** - Only shows bands the current tier can scan (T1→1 band, T2→2, T3→all) + upgrade hint.
- **UI: AI management relocated** - Compact inline row near scan profile buttons instead of overflowing bottom section.
- **Backward compat** - Old scans with scanCount>0 but surveyProgress=0 are migrated using old formula.

**Files modified:** `game_constants.h` (7 SURVEY_* constants), `unit.h` (surveyProgress in ScanResult, surveyMultiplier in ScanProfile, GetSurveyProgress), `unit.cpp` (PerformLIBSScan survey calc, ProcessExtraction formula, AI logic, GetSurveyProgress), `rendermanager.cpp` (DrawProspectingPanel overhaul).

---

## Remaining Tasks

### Module-Specific Interactive Controls ✅ COMPLETE (2026-02-01)
**Priority:** HIGH
**Scope:** Add interactive controls to extraction module panels (display panels already complete)

#### Tasks
- [x] Prospecting: clickable 5x5 scan grid, left-click scans, right-click marks/unmarks sites, cooldown overlay, tier gate overlay
- [x] Excavation: [-] value [+] buttons for depth (tier-dependent step) and rate (5 kg/hr step) per excavator
- [x] Beneficiation: up/down arrow buttons to reorder chain, clickable ON/OFF toggle per node
- [x] Directives: clickable directive selection cards with tier gating, PRIORITIZE resource chip selector

### Balance Pass ✅ MOSTLY COMPLETE (2026-02-01)
**Priority:** MEDIUM
**Scope:** Tune extraction rates, energy costs, upgrade costs per tier

#### Tasks
- [x] Dynamic energy consumption scaling (Excavation by excavator count, Beneficiation by chain length, Operations by tier, Directives by active directive)
- [x] Remove `energyRequired` dead code from `UpgradeModuleTier()`
- [x] Fixed beneficiation double-multiply bug (efficiency was applied per-node, compounding N times)
- [x] Raised separation node efficiencies (SIZE_SORT 0.92, MAGNETIC 0.88, ELECTROSTATIC 0.85, THERMAL 0.82, MRE 0.90)
- [x] Added missing directive handlers (EMERGENCY_HARVEST +50%/+wear, EXPLORATION_MODE -50%, THERMAL_SYNC sinusoidal day-cycle)
- [x] Bumped Operations Tier 3 modifier from 1.15 to 1.20
- [ ] Tune upgrade costs per tier (resource amounts)
- [ ] Test full pipeline throughput at each tier (manual playtesting)

### Graphics Polish (Checkpoint 0 Remainder) 📋 DEFERRED
**Priority:** LOW
**Scope:** Texture scaling refinement, active/inactive tint, remaining visual polish

### Prospecting — Remaining Design Phases 📋 OPEN
**Priority:** MEDIUM
**Scope:** The two unbuilt phases of `docs/design/prospecting/README.md`

- [ ] **Phase 8: Objectives** — data model, generation from sweep/sample
      results, progress tracking, reward multipliers into extraction
- [ ] **Phase 7: AI / default mode** — auto-sweep/sample/lab heuristics,
      per-stage manual↔AI toggle, efficiency penalty. Design says this needs
      the full pipeline working first (it now is). See
      `docs/design/ai-automation/README.md` for the cross-cutting pattern.
- [ ] Pathfinder tips / clue chaining — `resource-distribution-model.md` is
      still a STUB and needs design before code
- [ ] Stratigraphy side panel (core column + correlation lines)
- [ ] Custom lab pipeline builder (presets exist; drag-to-order does not)
- [ ] Energy cost balance pass — a full six-tool workup on a 16-slot tray
      costs ~2,960 E against a 1,000 E starting reserve. Deliberate tension,
      but unplayed; needs a real session to judge.

---

## Previous Completions

### Checkpoint 1: Data-Driven Type System ✅ COMPLETE (2025-11-09)
- tomlplusplus v3.4.0 integrated via CPM
- GameTypesLoader singleton class
- game_types.toml with resources, unit types, modules

### Checkpoint 0: Graphics Enhancement ~95% COMPLETE
- Texture-based rendering for dome and units in Sect view
- Needs polish pass (texture scaling, active/inactive tint refinement)

### Transport Network ✅ COMPLETE (~90%)
- Road construction mode with UI feedback
- Transport rate limiting and multiple packets
- Visual feedback for selected roads

---

## Known Issues & Technical Debt

1. **InitializeFutureModules() dead code** - Old function still exists but no longer called for Extraction units. Should be removed.
2. **No save/load system** - Game state lost on exit.
3. ~~**Module interactive controls not yet implemented**~~ ✅ RESOLVED 2026-02-01 - All four panels now interactive.
4. **Debug key (F5)** - Should be removed or gated behind debug build flag before release.
5. **Message fade path split** - For extraction units, UpdateMessage is called in Unit::Update rather than DrawInUnitView. This works but is a different code path than non-extraction units.
6. **Non-extraction units use the legacy UI** - Farming/Energy/Manufacture/Research still render through `unit->DrawInUnitView()` (`unit_ui.cpp`), not `RenderManager`, so they get none of the themed chrome or preview-tool support. Route each through `RenderManager` when its real panel is built (see `docs/guides/ui-panels.md`).
7. **Four unit types are stubs** - Farming, Energy, Manufacture, and Research each have five *named* modules but only generic production logic. This is the largest content gap in the game.
8. **Prospecting design docs still marked DRAFT/STUB** - Phases 1-6 are implemented; the docs do not say so. `resource-distribution-model.md` is a genuine STUB (pathfinder tips undesigned).
9. **Roadmaps drift when a branch runs long** - This file went 2026-08-23 → 09-18 (98 commits) without an update; `ROADMAP_OVERALL.md` went from 08-13. Update them at the end of each session per the `CLAUDE.md` catchup procedure — a long branch is exactly when it stops happening.
10. **CI is only watched when someone looks** - Windows was red for 23 days and 22 commits over a one-line `M_PI` portability break, while the other five workflows stayed green. Nothing surfaces a single red platform; check `actions_list` per workflow, not just the latest run.
11. ~~**The regolith takes two different paths on the web**~~ ✅ RESOLVED 2026-09-24 - the web build is WebGL2; GLSL ES 3.00 runs the lattice hash, so a real GPU builds the regolith in the browser as on the desktop. Only a WebGL1-only browser or a software rasterizer still builds it on the CPU.
12. **Tycho's sect rung saturates the roughness mask** - 100% on the upper bound, so within-window variation is lost there. Honest (5 km inside a fresh crater floor really is uniformly extreme) but it is the one place the new mask behaves like the old one.
13. ~~**The mosaic is decoded twice**~~ ✅ RESOLVED 2026-09-21 - the globe builds its albedo from `TerrainWacGrey`, the synthesizer's one grey decode; the JPEG is decoded once. The heap gain is still to be read off the shell badge on a device.
14. **Polar windows are refused, not drawn** - Past 80° of latitude the equirectangular window crop smears the ground and the survey cursor's cos(lat) floor (0.05) disagrees with the local frame's (0.2) about where east is (measured at Shackleton, `docs/design/site-selection/figures/b1pole_*.jpg`). A claim there is refused at the globe. A tangent-plane frame for the chain crop, the survey cursor and `LocalFrame` together would lift it.
15. **The survey cards keep the instrument's default-font drawing** - `rendermanager_survey.cpp` ports `lunar_map`'s cards as they were; the restyle to the game's fonts and the dark-kit tokens (`docs/guides/ui-panels.md`) is not done. The layout is shared through `SurveyLayout`, so it is one place to restyle.

---

## Next Sprint Preview

Two loops are now playable and untested by a human: prospecting (real data,
real costs, no dead ends) and the globe → site descent (real coordinates,
real elevation, the synthesizer over it). Both deploy to Pages and run on a
phone. Candidate next moves, roughly in order of value:

0. **Playtest founding on device** — the game itself now runs the descent
   at `/` (and the annotated ladder at `/viewtest/`), with the 32 MB DEM in
   the preload. Unverified from here: the heap on an iPad with the DEM and
   the one shared decode (the shell badge says), whether the flights and
   the arrival pause read well, and whether tap-to-aim then tap-to-commit
   feels right with a thumb.
1. **Playtest prospecting on device** — the loop has never had a real session
   with working data and enforced costs. Do this before tuning anything.
2. **Prospecting Phase 8: Objectives** — gives the loop goals and reward
   multipliers; smaller than Phase 7 and unblocks it.
3. **Prospecting Phase 7: AI / default mode** — needed before the player owns
   many sects (see the ×20 scale question in
   `docs/guides/module-architecture.md`).
4. **First non-extraction unit panel** — Farming or Energy, built to
   `docs/guides/module-architecture.md` and `ui-panels.md`. This is the
   biggest content gap and the best test of whether the guides generalize.
5. **Phase 1: Core Resource System** — storage capacity (1.1), resource
   visualization (1.2), transport timing (1.3), consumption/distribution (1.4)
6. **Save/load** — increasingly painful as systems accumulate

### Terrain — open items (not scheduled)
- **A real Hurst exponent** needs a height field; the mosaic's luminance
  cannot give one (measured, graveyard 9). LOLA can, but the game's web
  build ships no DEM, so this is a bigger change than it looks.
- **A tangent-plane frame for polar windows** — the chain's macro crop,
  the survey cursor and `LocalFrame` all widen longitude by 1/cos(lat)
  with a floor; past 80° the pictures smear and the frames disagree, so
  claims there are refused (plan D7). Lifting that needs all three to
  agree on one frame.
- **WebGL2** would let the shader run the regolith everywhere and end the
  CPU/GPU split on the web.
- **Restyle the survey cards** to the game's fonts and tokens; add the
  labels toggle and the ghosted previous-region card (master design §4.5).
- **Generator tuning by play** — the per-place ground truth is tuned
  against `colony_inspect` at named regions and held by `c1_test`; whether
  a mare and a highland colony *feel* different in play is untested.

### Future Prospecting Ideas (not scheduled)
- Global AI Manager that sets policies across all extraction units colony-wide
- Resource Contour Map (heatmap interpolation)
- Spectral Interference & Peak Resolution — adds challenge once core systems are solid
- Subsurface Anomaly Detection (GPR structures: lava tubes, ice deposits)
- Core Drill Sampling — definitive depth data via excavator commitment
- Sample Collection & Assay Queue — timed lab analysis as alternative to field LIBS
