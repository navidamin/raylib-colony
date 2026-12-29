# Dev Workflow — Testing Instruments & The Loop

The tooling in `tools/` exists so UI and gameplay changes can be seen and
verified without a display, and playtested on a phone. **Read this before
starting UI or prospecting work** — the instruments below turn "I think this
looks right" into evidence.

## The loop

This is the working habit, in order. Each step has a tool.

```
1. change code
2. build + render preview          → tools/preview/preview.sh
3. LOOK at the PNG, iterate        → Read the image; fix; re-render
4. show the images                 → deliver the PNGs, don't just describe them
5. verify nothing else broke       → preview.sh --all, build every target
6. commit + push                   → deploy auto-triggers
7. playtest on device              → /playtest/?v=N
```

Two rules that keep this honest:

- **Never claim a visual result without rendering it.** The preview tool costs
  ~5 seconds; a wrong claim costs a round trip.
- **When a value looks wrong, dump the data before theorising.** See
  `colony_inspect`. Reading generation code failed to find the composition
  bug; printing the numbers found it in one step.

## The instruments

### 1. `tools/preview/` — headless UI screenshots

Renders any module panel to a PNG with no display, using the real
`RenderManager` against a real `Unit`, so previews cannot drift from the game.

```bash
tools/preview/preview.sh --module prospecting --tab lab --tier 3
tools/preview/preview.sh --unit Energy --module battery --tier 2
tools/preview/preview.sh --all            # all 40 modules + states, ~2min
tools/preview/preview.sh --module sprites # crystal sprite contact sheet
tools/preview/preview.sh --module strata  # the four generated rock textures
```

Key flags: `--module`, `--tab`, `--state` (`empty`/`swept`/`sampled`/`analyzed`),
`--tier 0-3`, `--energy N` (test cost gating), `--size`, `--out`, and
`--bench N` — time N frames of the panel and print ms/frame. The panel math
runs on the CPU, so this is the number that predicts web-build lag (the
16x16 O(N^4) estimate-field regression read 55 ms/frame here; the wasm
build was unplayable). Bench any panel after touching per-cell logic.
Key flags: `--unit` (any of the eight unit types — `Extraction`, `Farming`,
`Energy`, `Manufacture`, `Research`, `Construction`, `Transport`,
`Core`), `--module`, `--tab`, `--state`
(`empty`/`swept`/`sampled`/`analyzed`), `--tier 0-3`, `--energy N` (test cost
gating), `--size`, `--out`. Run `--help` for the module names per unit.

Module names are unique across unit types, so `--unit` only selects which unit
is constructed. `--tier 0` on a module that starts unbuilt previews the NOT
BUILT state; any higher tier builds it first.

The world uses a **fixed seed** (`PREVIEW_MAP_SEED`), so the *ground* is
reproducible and comparable between runs. Full docs: `tools/preview/README.md`.

**The pixels are not.** Anything eased or pulsed on `GetFrameTime()` /
`GetTime()` — the plate-light focus, the bit's spin phase, the rig shake, the
active-plate rim — lands on a different phase every run, so two runs of the
*same binary* give different PNGs. Measured, both panels. Judge previews by
looking at them; **a hash or pixel diff between builds proves nothing.** To
verify a change that should not have altered the drawing (a rename, a
refactor), check the *diff* is identifier-only rather than the output.

Making it bit-exact needs a fixed frame time driven through the preview
harness, which nothing needs yet.

### 2. `tools/sectwalk/` — walk every unit and module

Boots straight into the Sect view. Click a socket or the Core dome to open a
unit, click through its module list, `BACK` to return.

```bash
cmake --build build --target colony_sectwalk && ./build/src/colony_sectwalk
```

`preview.sh` renders one panel at a time, which is right for iterating on a
single layout and useless for judging the set. This is the only harness that
walks all **40 modules across 8 unit types** in sequence. Use it before merging
UI work that touches more than one unit.

`BUILD ALL` (or `B`) builds every module, since units start with 3 of 5 built.
Full docs: `tools/sectwalk/README.md`.

### 3. `tools/playtest/` — interactive sandbox + phone build

Boots straight into the prospecting module with a live game loop. Builds
natively and for Web.

```bash
cmake --build build --target colony_playtest && ./build/src/colony_playtest
```

Deployed with the game to GitHub Pages at **`/playtest/`**. Full docs:
`tools/playtest/README.md`.

**Driving it with a real pointer — `tools/playtest/drive.py`.** Preview and
`--shot` render frames with no pointer at all, so hover, click sequences and
the cursor's own shape could never be looked at before they shipped. This
runs the playtest on its own virtual X display, moves and clicks a real X
pointer with `xdotool`, and captures the screen *with the OS cursor
composited in* (from XFixes), so a hidden, arrow or hand cursor is visible in
the PNG:

```bash
tools/playtest/drive.py build/drive "move 640 175" "shot aim" "click" \
    "move 660 280" "shot stretch" "click" "move 1000 330" "shot bar"
# game output lands in build/drive/game.log
```

`--scale 2` runs the supersampled path -- what the web build does on a
1920-wide screen -- on a doubled virtual screen; step coordinates stay in the
1280x720 layout. `--bin colony_game` (or `colony_viewtest`,
`colony_extraction`) drives another build. Keys (`key Return`) are held
across frames like clicks, and `mdown`/`mup` work the middle button (the
map's pan).

Needs `Xvfb`, `xdotool`, `python-xlib` and Pillow. Two things it learned the
hard way: software GL draws the console at ~0.6 s a frame, so a click is held
across frames (a 1 ms click lands between polls and is lost); and the first
motion event after the game changes the cursor's shape can be dropped, so a
move arrives as two events.

### 4. `tools/inspect/` — terminal dump of generated data

Prints what the generators actually produced: raw `ResourceManager` quantities
per depth layer, then the `ProspectingGrid` sub-cell view (composition
fractions + absolute quantity).

```bash
cmake --build build --target colony_inspect
./build/src/colony_inspect            # parent cell (5,5), tier 3
./build/src/colony_inspect 12 7 2     # specific cell and tier
```

Uses the same fixed seed as the preview tool, so its numbers describe the
world the screenshots show. Reach for this the moment a displayed value looks
implausible.

**`colony_pit_timing`** answers "how long does a pit take?" through a real
unit's `Update()`, never through the constants alone:

```bash
cmake --build build --target colony_pit_timing
./build/src/colony_pit_timing               # a typical pit per tier, every factor
./build/src/colony_pit_timing trace 2 30    # tier 2's pit, day by day
./build/src/colony_pit_timing between 3 5   # no pit: the automation, at 60 fps
```

Its factor line multiplies out to what the unit moved. When the two disagree
something is missing from the stack, as unrepaired wear was when it cost a
tier-3 fleet seven of its eight machines.

**`colony_measure_clusters`** answers distribution questions the same way —
statistics over the whole planet rather than a dump of one cell:

```bash
cmake --build build --target colony_measure_clusters
./build/src/colony_measure_clusters       # all 400 cells x 4 depths x every resource
```

Best-placed N×N capture, rich-ground bounding boxes, and which of
`SUBCELL_VARIATION_MIN` / `MAX` actually binds. It was written to size the
excavation shaft's footprint and it ends with a raw 8×8 dump, so the summary
can be checked rather than trusted. Run it before changing any generator
constant.

### 4. `tools/shell-test/` — web shell canvas regression test
### 5. `tools/shell-test/` — web shell canvas regression test

Verifies `src/minshell.html` keeps the framebuffer pinned and the canvas
fitted, at phone and tablet viewports, against a stand-in runtime that fights
it the way Emscripten/raylib did.

```bash
NODE_PATH=/opt/node22/lib/node_modules node tools/shell-test/shell_test.js
NODE_PATH=/opt/node22/lib/node_modules node tools/shell-test/shell_test.js --shots
```

**Run this after any `minshell.html` change.** Background:
`docs/web-deploy-mobile.md`.

## Environment notes

- The dev container **cannot reach the deployed site** (github.io, Azure
  artifact storage, and unauthenticated api.github.com are egress-blocked).
  Verify deploys through the GitHub Actions API, and diagnose device issues
  via the shell's on-page debug badge plus a user screenshot.
- The GitHub App **cannot dispatch or re-run workflows** (403). Retrigger a
  deploy by pushing a commit touching the workflow's `paths` filter.
- Headless rendering needs X11 + software GL; `preview.sh` sets this up
  (`xvfb-run`, `LIBGL_ALWAYS_SOFTWARE=1`). System packages are listed in
  `tools/preview/README.md`.
- **`Illegal instruction` from every headless tool** (preview, drive.py,
  visdiff, c2dtest) with the fault in an `llvmpipe-N` thread is llvmpipe's
  JIT using CPU features the container does not actually have. It is not the
  game. `export GALLIUM_OVERRIDE_CPU_CAPS=avx` and run the tool unchanged:
  the gates read the same figures (visdiff 1.12%, toolrack 1.80%).
- Chromium and Playwright are preinstalled at `/opt/pw-browsers/` and
  `/opt/node22/lib/node_modules`. Never run `playwright install`.

## Before committing

```bash
cmake --build build --target colony_game colony_playtest colony_preview colony_sectwalk -j4
tools/preview/preview.sh --all
```

Both must be clean. If `minshell.html` changed, run the shell test too.
