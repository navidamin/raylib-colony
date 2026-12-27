# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

---

## Session Catchup Procedure

**IMPORTANT: At the beginning of each session with this project, follow this procedure:**

### 1. Recent Changes Recap
Review recent development activity using git:
```bash
# Get last 5 commits
git log --oneline -5

# Get summary of recent changes
git diff --stat HEAD~5..HEAD

# Identify modified files
git status
```

Present to the user:
- Summary of recent commits (1-2 sentences each)
- Key files modified
- New features/fixes added
- Any notable changes to architecture

### 2. Roadmap Overview
Read and summarize current progress:
```
1. Read ROADMAP_IMMINENT.md for current sprint details
2. Read ROADMAP_OVERALL.md for phase context
3. Present:
   - Current phase and completion percentage
   - Active checkpoints and their status
   - Next 3-5 immediate tasks
   - Any blockers or risks
```

### 3. Work Session
Proceed with implementing tasks or addressing user requests.

### 4. Session Conclusion
When user says "update roadmaps" or at end of session:
```
1. Update ROADMAP_IMMINENT.md:
   - Mark completed tasks as done
   - Update checkpoint progress
   - Add any new issues discovered
   - Update testing checklist

2. Update ROADMAP_OVERALL.md (if phase changed):
   - Update phase completion percentages
   - Move completed items to "Completed" section
   - Adjust timelines if needed

3. Commit roadmap changes:
   git add ROADMAP_*.md
   git commit -m "Update roadmaps: [brief description of progress]"
```

**Example Session Start:**
```
"Hi! Let me catch you up on recent work:

Recent Changes (last 5 commits):
- Engine refactored into manager subsystems (Input, View, Game, Render)
- Terrain rendering enhanced with tile-based system
- BuildNewColony/Sect functionality added
- UI improvements for navigation and selection

Current Phase: PHASE 0 (Foundation & Architecture) - 60% complete

Active Checkpoints:
1. Data-Driven Type System (game_types.toml) - Not started
2. Multiple Simultaneous Active Modules - Not started
3. Storage Capacity System - Not started

Next Immediate Tasks:
- Choose and integrate TOML parser
- Implement GameTypesLoader class
- Create initial game_types.toml
- Refactor Unit::activeModule to support multiple modules

No current blockers.

Ready to work! What would you like to tackle today?"
```

---

## Build System

This project uses CMake with CPM for dependency management. The build is configured for C99 (for raylib) and C++17 (for the game code).

**Build commands:**
```bash
# Configure and build from repository root
cmake -B build
cmake --build build

# Run the game (from repository root)
./build/src/colony_game
```

The executable is generated at `build/src/colony_game`.

**Key dependencies:**
- raylib (3D game library) - automatically fetched via CPM from master branch
- raymath (math utilities)

## Architecture Overview

This is a planet colonization game built with raylib. The architecture follows a manager-based pattern with hierarchical game entities.

### Core Engine Structure

The `Engine` class (src/Engine/) is the main entry point that coordinates four manager subsystems:

1. **InputManager** - Handles user input, double-clicks, dragging, and keyboard shortcuts
2. **ViewManager** - Manages camera control and view transitions between different zoom levels
3. **GameManager** - Owns game state, entity selection, and building placement logic
4. **RenderManager** - Responsible for drawing all views and UI elements

The engine runs a standard game loop: `HandleInput()` → `Update()` → `Draw()`

### Hierarchical Entity System

The game world has a nested hierarchy representing different scales of management:

```
Planet (20x20 grid, resource generation)
  └─ Colony (collection of sects, resource pooling)
      └─ Sect (settlement with units, local storage)
          └─ Unit (production/extraction buildings, modules)
```

Each level can be viewed and interacted with by zooming in (double-click) or out (Escape key).

### View System

The game operates in different views defined in `game_enums.h`:
- **Menu** - Initial menu (not yet implemented)
- **Planet** - Strategic view showing all colonies on the planet surface
- **Site_Selection** - Orbital survey view for informed colony placement (instrument panels: GRS, Neutron, Thermal, Site Assessment)
- **Colony** - Shows all sects within a colony and their connections
- **Sect** - Shows individual units within a settlement
- **Unit** - Detailed view of a specific production unit and its modules

View transitions are handled by `ViewManager::SwitchTo*View()` methods which adjust camera zoom and target.

### Site Selection System

Colony placement uses an informed site selection flow (src/Engine/gamemanager.cpp):
- Ctrl+click in Planet view enters `View::SITE_SELECTION` instead of placing immediately
- `DrawSiteSelectionView()` renders orbital instrument panels (GRS bar charts, neutron spectrometer, thermal mapper)
- Each grid cell is classified with a `SiteArchetype` (MARE_INDUSTRIAL, HIGHLAND_CONSTRUCTION, POLAR_VOLATILE, KREEP_SCIENTIFIC, LAVA_TUBE, MIXED)
- Confirming a site creates a Colony with archetype-specific bonus multipliers
- Sect placement within a Colony shows a resource preview tooltip (Ctrl+hover)

### Resource System

Resources are managed at multiple levels:

**ResourceManager** (src/ResourceManager/):
- Generates procedural resource distribution across the planet grid using cluster-based generation
- Each grid cell has resource abundances (0.0-1.0) for different ResourceTypes
- Tracks resource depletion as units extract materials
- ResourceTypes defined in `resource_types.h` include: ENERGY, H2, O2, C, Fe, Si, Ti, Al, Ca, WATER, FOOD, BIOFUEL, SCIENCE, MANPOWER, MACHINERY, ELECTRONICS, ALLOYS, CONSTRUCTION_MATERIALS
- Generates `OrbitalSurveyData` per grid cell (elemental composition, hydrogen signal, solar illumination, terrain slope, earth visibility)
- Classifies grid cells into `SiteArchetype` based on composition thresholds

**ResourceDescriptor table** (`resource_types.h`):
- `ResourceDescriptor` struct is the single source of truth for each resource's name, color, category (`SINGULAR` or `TYPED`), and subtypes
- `GetResourceDescriptors()` returns the full table; `GetResourceDescriptor(type)` looks up one entry
- `ResourceTypeToString`, `GetResourceCategory`, and `ResourceUtils::*` are thin wrappers around the descriptor lookup

**Resource flow:**
- Planet grid stores natural resources (H2, O2, C, Fe, Si, Ti, Al, Ca)
- Sects have local storage for processed/extracted resources
- Units consume resources from sect storage during production cycles
- Production costs defined in `game_constants.h` (e.g., EXTRACTION_PRODUCTION_COSTS, FARMING_PRODUCTION_COSTS)
- Sects push/pull typed resources to/from colony reserves via `Colony::ReceiveTypedSurplus()` / `Colony::ProvideTypedResource()`
- Colony auto-balance and deficit transport iterate descriptors via `GetResourceDescriptors()` (not raw `static_cast<int>` loops)

### Time Management

**TimeManager** (src/TimeManager/):
- Manages game time progression with configurable time scale
- Tick-based system where 20 ticks = 1 game day (TICKS_PER_DAY)
- Each tick is 1 second (TICK_DURATION)
- Handles pause/resume functionality
- Units track their production cycles and construction timers relative to game time

### Unit Module System

Units have a modular upgrade system where each unit type has specialized named modules. Each `UnitModule` defines:
- `moduleType` (e.g., "PROSPECTING", "EXCAVATION", "BENEFICIATION")
- `tier` (0-3) with tier-specific stats, dependencies, and energy requirements
- `tierDependencies` (tech strings checked against `UnlockRegistry`)
- Production/consumption rates, efficiency, upgrade costs per tier

**Extraction unit modules** (5 specialized):
1. **Prospecting** - LIBS scanning, site marking, scan history (`ScanResult` struct), survey progress (0-100%)
2. **Excavation** - Pits on prospecting's 32×32 lattice (`PROSPECTING_GRID_SIZE`) (`src/Excavation/`, console in `src/ui/exc_dash.c`): draw a footprint on the survey block, pull down for a floor, read ore against waste and how much of it is only inferred, then cut it bench by bench with a machine, a target and a pace. What comes up is a composition, so a blunt or hurried machine brings more waste. Between pits the automation level works the unit (MANUAL waits). See `docs/design/excavation/pit-console.md`
3. **Beneficiation** - Separation chain (`SeparationNode` structs: SIZE_SORT, MAGNETIC, ELECTROSTATIC, THERMAL, MRE, DIRECT_OUTPUT)
4. **Operations** - Efficiency modifier (tier 0=0.85 penalty, tier 3=1.2 bonus)
5. **Directives** - Autonomous control (PRIORITIZE, MAXIMIZE, CONSERVE, EXPLORATION_MODE, EMERGENCY_HARVEST, THERMAL_SYNC)

**Other unit types** have 5 stub-named modules each, using generic production logic. There are **eight** unit types in total — `Sect::CreateInitialUnits` (`src/Sect/sect.cpp`) is the authoritative list, not the `UnitType` enum, since units are constructed from strings: Extraction, Farming, Energy, Manufacture, Research, Construction, Transport, Communication. All 40 modules are reachable through the module menu; only Extraction's five have bespoke panels.

**Extraction pipeline** (`ProcessExtraction()`):
1. Survey-gated efficiency: `scanMultiplier = 0.35 + 0.65 × surveyProgress` (+ 0.15 if marked, × objective bonus). Each scan adds progress via diminishing returns formula.
2. Excavation stage: base rate × scanMultiplier × operations modifier × directive modifier × excavator count
3. Beneficiation stage: raw regolith processed through separation chain nodes
4. Storage stage: processed resources added to sect storage

**Tier upgrades** (`UpgradeModuleTier()`): Check `UnlockRegistry` for required techs, deduct resource costs, increment tier.

### Terrain Generation (src/TerrainGen/)

The planet's surface is **generated from real lunar imagery**, not from
tile art. `terrain_synthesis.{h,cpp}` amplifies the shipped LROC WAC
mosaic (`src/assets/planet/wac_global.jpg`): the real imagery supplies
every landform, and below its ~1.3 km/px resolution floor the synthesizer
re-sharpens, relights and adds regolith grain. Deterministic per
location — the same coordinates always regenerate the same ground, so
nothing is stored.

**Scale system** (anchored on the sect being 5 km across):

| | |
|---|---|
| 1 world unit | 50 m |
| grid cell (sect + units) | 5 km = 100 world units |
| PLANET view | 20x20 cells = 100 km |
| COLONY view | 5x5 cells = 25 km |
| SECT view | 1 cell = 5 km |

**One chain feeds three views.** `GenerateTerrainChain` walks
100 → 25 → 5 km, each level the centre crop of the one above, and emits
all three: level 0 is the Planet backdrop, 1 the Colony, 2 the Sect.
Because they are registered to each other by construction, zooming
approaches the same ground instead of cutting to a different scene.
`RenderManager` caches one chain per grid cell.

**Real coordinates.** The 20x20 grid is anchored on a real lat/lon
(`SetTerrainAnchor`, settable — clicking the orbital disc re-anchors the
playfield there via `OrbitalPickToLatLon`). `TerrainGridCellToLatLon`
gives any cell its true coordinates. Elevation/slope ground truth from
NASA's LOLA model lives in `prototypes/planet_visuals/elevation.py`.

**Occupied sites** get `TerrainSiteDisturbance`: the natural ground is
levelled off (relief and imagery contrast damped toward local means,
partially — not a platform) and then worked with undulations plus
alterations around each dome. A graded construction platform was tried
and rejected; see SITE_SYNTHESIS.md before re-proposing one.

Design record: `prototypes/planet_visuals/SITE_SYNTHESIS.md`.

### Unlock Registry

`UnlockRegistry` (src/UnlockRegistry/unlock_registry.h) is a header-only singleton that stubs the tech dependency system until Research units are fully implemented. Contains 14 available techs (Spectroscopy, Geophysics, SwarmAI, etc.). Debug key F5 cycles through unlocks.

### Extraction UI Font Scaling

The extraction unit view uses `Exo 2` (Regular + Bold) loaded at 48pt texture size with bilinear filtering. All `DrawTextEx`/`MeasureTextEx` size parameters in extraction view methods are wrapped with `FS()` — a simple multiplier returning `baseSize * 1.30f` (XL preset). This keeps text comfortably readable at the dark-themed panel layout. `FS()` is defined in `RenderManager` and only applies to extraction view methods, not site selection or other views.

## Visual Testing Instruments

Never claim a visual result without rendering it. Two headless tools
drive the real `RenderManager`, so what they export is what the game
draws:

| Tool | Use |
|------|-----|
| `tools/preview/preview.sh` | one view in isolation (`--view orbital\|planet\|sect`, `--cell X,Y`) |
| `tools/viewtest/viewtest.sh` | the whole Orbital → Planet → Colony → Sect descent, with per-view issue notes; `--pick LAT,LON` lands it anywhere on the moon |

Both need software GL: `LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe
xvfb-run -a ...` (the scripts apply it). `colony_viewtest` also deploys
to `/viewtest/` on GitHub Pages for phone/tablet playtesting — see
`tools/viewtest/README.md`.

## UI porting

UI modules are ported from procedural Canvas 2D JS in `js/`. This is a
1:1 API translation, never a redesign.

**When you are handed JS graphics** (a `.js`/`.html` that draws with Canvas
2D) to bring into the game, follow the protocol in
[`docs/guides/js-graphics-port.md`](docs/guides/js-graphics-port.md):
intake → `tools/jsport/gapscan.py` → inventory (show the user) → close
shim gaps with tests → diff harness → port → under 2% → wire in → record.
The `port-js-graphics` project skill (`.claude/skills/`) loads it. The rules
below are the standing ones.

- Read [`docs/CANVAS2D_PORT_SPEC.md`](docs/CANVAS2D_PORT_SPEC.md) before
  touching anything in `src/ui/`.
- All drawing goes through [`src/ui/c2d.h`](src/ui/c2d.h). Do not call raylib
  draw functions directly from a UI module.
- Design space is **1536x1024** for every survey-console module
  (`docs/PORT_PROMPTS.md`, and `ToolRack.SCENE` in `js/dashboard.html`).
  Never re-derive layout from window size. Never hit-test in screen space.
- A console module therefore takes the **whole 1280x720 window**, not the
  unit view's panel region: 1536x1024 fit-contain into the full window gives
  1080x720 with 100px side bars, where fitting it into the panel region
  would give 906x604 with 187px bars. `c2d_present` does the letterboxing
  and `c2d_to_design` inverts it -- that pair is the only place window size
  is allowed to appear.
- Before porting, produce the gap inventory table required by the spec.
- A port is not done until the visual diff is under 2%. Run it with
  `SS=2 tools/visdiff/visdiff.sh` (or `visdiff_toolrack.sh`) --
  `c2d_set_supersample(2)` is what the console ships with, and the gate is
  measured in the same configuration.
- Two ways to draw a `shadowBlur`, and the choice matters:
  `c2d_glow_stroke` / `c2d_glow_fill` dilate one shape and stack passes,
  which is cheap and right for an isolated shape; `c2d_shadow_begin` /
  `c2d_shadow_end` blur a whole layer once, which is what Canvas actually
  does and the only correct choice where several shapes share one `glowOn`
  or the path is dashed. Stacking put the rack's dashed ellipse at 0.81 in
  the gaps where the reference reads 0.16.

The spec's §3.5 count table carries three corrections (ellipse split,
code sites vs occurrences, 15 not 16 `glowOn` calls). They're written into
§3.5 itself, and `gapscan.py` reproduces the corrected figures.

The shim's own acceptance tests are `tools/c2dtest/c2dtest.sh` — run them
after any change to `c2d.c`. What each of the twelve gaps costs when it is
skipped is written up, with the evidence, in
[`docs/design/prospecting/port-audit.md`](docs/design/prospecting/port-audit.md):
the first pass at the survey console skipped nine of them and the result
read as flat line art, exactly as the spec predicts.

---

## Coding Conventions

**Critical: Follow CONVENTIONS.md strictly.** This project uses C-style naming conventions:

- **Functions**: TitleCase (e.g., `InitWindow()`, `CalculateProduction()`)
- **Variables/members**: lowerCase (e.g., `screenWidth`, `resourceManager`)
- **Structs/Classes**: TitleCase (e.g., `Colony`, `ResourceManager`)
- **Enums**: TitleCase with ALL_CAPS members (e.g., `enum class View`, `View::Planet`)
- **Constants/Defines**: ALL_CAPS (e.g., `PLANET_SIZE`, `SECT_CORE_RADIUS`)
- **float literals**: Always use `.0f` suffix (e.g., `1.0f`, `0.5f`)
- **Braces**: Always aligned opening/closing on separate lines
- **Spacing**: 4 spaces (no tabs), spaces around `+/-` but not `*//`
- **Control flow**: Space after keyword (e.g., `if (condition)`, `while (!done)`)
- **File/directory names**: snake_case

## Common Patterns

**Adding a new unit type:**
1. Add enum value to `UnitType` in `game_enums.h`
2. Implement production logic in `Unit::Process*()` methods
3. Define production costs in `game_constants.h`
4. Create module definitions in `Unit::InitializeModules()`

**Adding a new module panel:** (see [`docs/guides/ui-panels.md`](docs/guides/ui-panels.md))
1. Add `DrawFooPanel(Unit*, int x, int y, int w, int h)` to `RenderManager`
2. Dispatch to it by `moduleType` in `DrawExtractionModuleCenter`
3. Add the module's icon to the `ExtIcon` enum and `ExtModuleIcon()`
4. Build the layout from the existing widget helpers and design tokens
5. Keep persistent UI state on the module's facade, not the renderer
6. Render every state (`--tier`, `--state`, `--energy`) and **look at the PNGs**
7. Check against [`docs/guides/feature-completeness.md`](docs/guides/feature-completeness.md)

*Every unit type now draws through the shared modular chrome
(`DrawModularUnitView`). Modules without a bespoke centre panel fall back to
`DrawGenericModulePanel`, which renders the module's real data (tier arc,
throughput, energy, tech deps) and marks itself PRELIMINARY. Replacing that
fallback with a real panel is step 2 above — the legacy `unit->DrawInUnitView()`
path in `unit_ui.cpp` is no longer reached.*

**Building a new gameplay module:** (see [`docs/guides/module-architecture.md`](docs/guides/module-architecture.md))
1. `src/<Module>/` with constants / types / pure-logic engines / facade
2. Name units at data boundaries (quantity vs fraction vs rate)
3. Tier capability in constant tables, queried via `Can*()` methods
4. Keep the contract with the rest of the game narrow
5. Add sources to `COLONY_CORE_SOURCES` in `src/CMakeLists.txt`

**Adding a new view:**
1. Add enum to `View` in `game_enums.h`
2. Create `RenderManager::Draw*View()` method
3. Add `ViewManager::SwitchTo*View()` method
4. Handle camera setup and input in respective managers

**Adding a new resource type:**
1. Add enum value to `ResourceType` in `resource_types.h`
2. Add a `ResourceDescriptor` entry in the `GetResourceDescriptors()` table (name, color, category, subtypes)
3. If `TYPED`: populate the `subtypes` vector with valid subtype strings
4. Initialize storage in `Sect` constructor and `Colony` constructor
5. All wrapper functions (`ResourceTypeToString`, `GetResourceCategory`, `ResourceUtils::*`) automatically work via descriptor lookup

**Working with the grid system:**
- Planet uses a 20x20 grid (PLANET_SIZE)
- Each cell is SECT_CORE_RADIUS * 2 units wide (100 units)
- Conversion functions: `WorldToGrid()` / `GridToWorld()` in relevant classes
- World coordinates are used for rendering, grid coordinates for resource lookup

## File Organization

- `src/` - Main source directory
- `src/Engine/` - Core engine managers (Input, View, Game, Render)
- `src/Colony/`, `src/Sect/`, `src/Unit/`, `src/Planet/` - Game entities
- `src/ResourceManager/` - Resource generation, tracking, and orbital survey data
- `src/TimeManager/` - Game time and production scheduling
- `src/TerrainGen/` - Real-imagery terrain synthesis (see Terrain Generation above)
- `src/UnlockRegistry/` - Stub tech dependency system (header-only singleton)
- `src/Unit/separation_node.h` - Beneficiation separation node types and processing
- `src/InquiryManager/` - (Purpose unclear from headers, investigate if modifying)
- `assets/` - Game assets (textures, etc.)
- `game_*.h` - Shared definitions (enums, structs, constants)

**Note:** CMakeLists.txt in src/ may be incomplete - not all .cpp files are listed in target_sources. Verify compilation if adding new files.

## Development Guides

General instructions distilled from building the prospecting module and the
extraction UI. Read the relevant one **before** starting, not after.

| Guide | Read when |
|-------|-----------|
| [`docs/guides/ui-panels.md`](docs/guides/ui-panels.md) | Building or restyling any module panel — design tokens, semantic colours, widget helpers, control semantics, touch feedback, IMGUI discipline |
| [`docs/guides/module-architecture.md`](docs/guides/module-architecture.md) | Starting a new module or unit — **a 13-aspect design brief to work through before writing code** (loop, contract, multi-scale control, tier arc, economy, friction, decision texture, scale, AI hook), then the implementation shape: engine/facade structure, **declaring units at data boundaries**, tier tables, hero visuals |
| [`docs/guides/js-graphics-port.md`](docs/guides/js-graphics-port.md) | **You are given JS graphics to put in the game** — the nine-step port protocol, the diff harness recipe, heatmap failure signatures, 16 traps with their commits, and the port registry |
| [`docs/guides/feature-completeness.md`](docs/guides/feature-completeness.md) | You think a feature is done — the six questions that catch "engine-implemented but not player-reachable" |
| [`docs/dev-workflow.md`](docs/dev-workflow.md) | Any UI or gameplay work — the testing instruments and the working loop |
| [`docs/web-deploy-mobile.md`](docs/web-deploy-mobile.md) | Touching `minshell.html`, the Pages deploy, or the phone build |

Three rules worth stating up front, each learned expensively:

1. **Never claim a visual result without rendering it.** `preview.sh` takes
   ~5 seconds.
2. **When a value looks wrong, dump the data before theorising.**
   `colony_inspect` found in one step what reading the generator twice missed.
3. **Engine-implemented is not player-reachable.** Correct code that no input
   path reaches is not a finished feature.

## Dev Workflow & Testing Instruments

**Read `docs/dev-workflow.md` before starting UI or gameplay work.** The
repo has purpose-built instruments so changes can be seen and verified
without a display:

| Tool | Use it for |
|------|-----------|
| `tools/preview/preview.sh` | Render any module panel to a PNG headlessly (~5s). Real RenderManager, fixed world seed, so the ground is reproducible. The **pixels are not** — animation eases on frame time, so two runs differ; judge by looking, not by diffing (see `docs/dev-workflow.md`). |
| `tools/playtest/` | Interactive prospecting sandbox; also builds for Web and deploys to `/playtest/` for phone testing. `drive.py` plays it headlessly with a **real pointer** and captures the OS cursor too — use it for anything hover-, click-sequence- or cursor-driven. |
| `tools/sectwalk/` | Walk the Sect view by hand — open every unit and all 40 modules in sequence. The only harness that covers the whole tree. |
| `tools/jsport/` | `gapscan.py`: enumerate every Canvas 2D feature in a JS source and flag what the c2d shim lacks — step 1 of porting JS graphics |
| `tools/inspect/` | Dump real generated data (`colony_inspect`). Use when a value looks wrong — **before** theorising about the cause. |
| `tools/shell-test/` | Canvas-fit regression test for `minshell.html`. Run after any shell change. |

The working loop: **change → render preview → look at the PNG and iterate
→ show the images → `--all` + build all targets → commit/push (deploy is
automatic) → playtest on device.** Never claim a visual result without
rendering it first.

## Web Builds & Mobile

**Every frame is drawn at a display scale** (1x-3x, `src/display_scale.h`):
the layout is 1280x720 logical, the buffer is bigger. In game code never call
`BeginMode2D`/`EndMode2D`, `Begin/EndTextureMode`, `BeginScissorMode`,
`GetMouseDelta` or `GetScreenWidth/Height` directly — use the `DisplayScale_*`
counterparts, or the view breaks on any screen larger than 1280x720. Test with
`--scale 2` on the playtest, view test, extraction sandbox or game.

Before touching `src/minshell.html`, the Pages deploy workflow, or
anything about the web/phone builds, read `docs/web-deploy-mobile.md` —
it documents the three-layer canvas sizing problem (CSS size vs
framebuffer attributes vs game render size), the SHELL v4 enforcer that
fixes it, the on-page diagnostic badge, and the deploy/caching gotchas.

## Design Documents

Module-specific design planning lives in `docs/design/<module-name>/`. Each module has a README.md that serves as the entry point and table of contents.

**Auto-context rule:** When working on a module's code, read its design README first:

| Module | Design Directory | Context Trigger |
|--------|-----------------|-----------------|
| **Subsurface** | `docs/design/subsurface/README.md` | **Read first** when touching resource generation, or anything both extraction modules read |
| Prospecting | `docs/design/prospecting/README.md` | Working on prospecting methods in `unit.cpp`, `DrawProspectingPanel` in `rendermanager.cpp`, or prospecting input handling |
| Excavation | `docs/design/excavation/README.md` | Working on excavator handling or `ProcessExtraction()` Stage 1 in `unit.cpp`, `src/Excavation/`, the excavation console (`src/ui/exc_dash.c`, `exc_column.c`, `FeedExcavationConsole`), or excavation input handling |
| Graphics (Dark Plating) | `docs/design/graphics/README.md` | Drawing or restyling **any code-drawn graphic** — hero visuals, canvas prototypes, animated rigs, icons, particles. The style guide is a living document: adding a new graphical component includes extending it (see its Rule) |
| **Graveyard** | `docs/design/graveyard/README.md` | **Removing** anything that was once reachable in the game. Read its Rule before deleting |
| Sect View | `docs/design/sect-view/README.md` | Working on `Sect::DrawInSectView` and its visual helpers in `sect.cpp`, `DrawSectView` in `rendermanager.cpp`, or sect view input handling |
| Core (habitat/command) | `docs/design/core/README.md` | Working on `Sect::core`, crew or life-support logic, the centre dome in `Sect::DrawInSectView`, or Core module panels |

See `docs/design/README.md` for the full planning method explanation.

### Removing code: the graveyard rule

Deleting a part of this game is a **two-file change — the deletion and its
record in `docs/design/graveyard/`, in the same commit.** Git keeps the bytes;
the graveyard keeps the reasoning, which is the only thing that stops a future
session rebuilding a thing that was removed on purpose. A record answers five
questions: what it was, when it died, why it went, what idea survived into the
replacement, and what would justify bringing it back. Full template and the
scope of what owes a record are in
[`docs/design/graveyard/README.md`](docs/design/graveyard/README.md).

Renames, typo fixes, and code that never worked owe nothing.
