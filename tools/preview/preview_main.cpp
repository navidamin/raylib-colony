// Offscreen preview tool.
//
// Renders either a single unit module panel (--module) or a whole game view
// (--view) to a PNG without running the game loop, so UI and terrain work can
// be reviewed headlessly (CI, containers, Claude Code sessions). It drives the
// real RenderManager against real game objects, so what it exports is what the
// game draws -- there is no second implementation to drift.
//
// See tools/preview/README.md for usage.

#include "raylib.h"

#include "rendermanager.h"
#include "unit.h"
#include "planet.h"
#include "colony.h"
#include "survey_flow.h"
#include "survey_script.h"
#include "lunar_dem_shared.h"
#include "lunar_frame.h"
#include "sect.h"
#include "inputmanager.h"
#include "resource_manager.h"
#include "time_manager.h"
#include "terrain_synthesis.h"
#include "lunar_globe.h"
#include "game_constants.h"
#include "game_enums.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

// Fixed world seed: reproducible screenshots across runs and machines.
static const unsigned int PREVIEW_MAP_SEED = 20260813u;

struct PreviewOptions
{
    std::string unitType = "Extraction";
    // Panel mode (--module) is the default; passing --view switches to
    // whole-view mode and the module options are ignored.
    std::string module = "prospecting";
    std::string tab = "sweep";
    std::string state = "analyzed";
    int tier = 2;
    int width = 1280;
    int height = 720;
    int spriteSize = 4;
    int spriteGlow = 3;
    float energy = -1.0f;   // <0 = leave the unit's default
    std::string outPath = "preview.png";

    // View mode (--view): empty means panel mode
    std::string view;
    double pickLat = 32.8;    // where the colony stands (Mare Imbrium)
    double pickLon = -15.6;
    // --view survey: which rung to render, and where the cursor is aimed
    // (km east/north of the pick) below the globe.
    std::string rung = "orbital";
    double aimDxKm = 30.0, aimDyKm = -20.0;
    std::string hint;          // rest the pointer on this region-card row
    std::string tune;  // named terrain tuning preset (sect view)
    // Orbital globe: a fixed camera makes a screenshot reproducible,
    // which a drifting one never is.
    bool globeFixed = false;
    double globeLat = 0.0, globeLon = 0.0, globeZoom = 1.0;
    float globeSun = -1.0f;    // <0 keeps the renderer's own default
    double globeSunLon = -35.0, globeSunLat = 8.0;
    bool globeMarks = false;   // crosshair known craters, to check the projection
    // The deep zoom built for --globe, then drawn from this view: what a
    // quick zoom or turn shows before the next build.
    bool globeThen = false;
    double thenLat = 0.0, thenLon = 0.0, thenZoom = 1.0;
    // The world-anchored sub-floor, for the WHOLE view rather than the raw
    // ground dump: the game's own callers pass no tuning, so --tune cannot
    // reach them and this switch is the only way to see a real view both ways.
    bool subFloor = false;
};

static void PrintUsage()
{
    std::cout
        << "Usage: colony_preview [options]\n"
        << "\n"
        << "  --unit <type>     Extraction | Farming | Energy | Manufacture | Research |\n"
        << "                    Construction | Transport | Communication | Core\n"
        << "                    (default: Extraction)\n"
        << "  --module <name>   Extraction:  prospecting | excavation | beneficiation |\n"
        << "                                 operations | directives\n"
        << "                    Farming:     irrigation | greenhouse | hydroponics |\n"
        << "                                 harvest | storage\n"
        << "                    Energy:      solar | battery | nuclear | grid | emergency\n"
        << "                    Manufacture: fabrication | assembly | quality |\n"
        << "                                 logistics | automation\n"
        << "                    Research:    laboratory | analysis | simulation |\n"
        << "                                 archive | publication\n"
        << "                    Construction: siteprep | foundation | structures |\n"
        << "                                 fitout | maintenance\n"
        << "                    Transport:   fleet | routing | depot | servicing |\n"
        << "                                 dispatch\n"
        << "                    Communication: antenna | relay | telemetry |\n"
        << "                                 encryption | network\n"
        << "                    Core:        lifesupport | roster | command |\n"
        << "                                 monitoring | safety\n"
        << "                    Also: overview | sprites          (default: prospecting)\n"
        << "  --sprite-size <n> crystal sprite size variant     (sprites only, default: 4)\n"
        << "  --sprite-glow <n> crystal sprite glow variant     (sprites only, default: 3)\n"
        << "  --tab <name>      sweep | samples | lab          (prospecting only)\n"
        << "  --state <name>    empty | swept | sampled | analyzed\n"
        << "  --tier <0-3>      module tier to preview         (default: 2)\n"
        << "  --energy <n>      override stored energy (tests cost gating)\n"
        << "  --size <WxH>      output resolution              (default: 1280x720)\n"
        << "  --out <path>      output PNG path                (default: preview.png)\n"
        << "  --help            show this message\n"
        << "\n"
        << "View mode (renders a whole game view instead of a module panel):\n"
        << "\n"
        << "  --view <name>     orbital | survey | colony | sect\n"
        << "  --rung <name>     survey: orbital | district | site (default: orbital)\n"
        << "  --aim <DX,DY>     survey: cursor target, km east/north of --pick (default: 30,-20)\n"
        << "  --hint <row>      survey: rest the pointer on a card row (rock|iron|titanium|thorium|psr)\n"
        << "  --globe LAT,LON[,ZOOM]  orbital: fix the globe camera (stops the drift)\n"
        << "  --globe-sun MIX[,LON[,LAT]]  orbital: 0 flat mosaic .. 1 full terminator\n"
        << "  --globe-marks     orbital: crosshair known craters (projection check)\n"
        << "  --globe-then LAT,LON,ZOOM  survey orbital: the deep zoom built at --globe,\n"
        << "                    drawn from this view (a quick zoom before the rebuild)\n"
        << "  --pick <LAT,LON>  where the colony stands (default: 32.8,-15.6, Mare Imbrium)\n"
        << "  --tune <name>     terrain preset: baseline|silky|rough|rolling|\n"
        << "                    boulders|dramatic              (sect view)\n";
}

static bool ParseArgs(int argc, char** argv, PreviewOptions& options)
{
    for (int i = 1; i < argc; i++)
    {
        std::string arg = argv[i];
        bool hasNext = (i + 1) < argc;

        if (arg == "--help" || arg == "-h")
        {
            PrintUsage();
            return false;
        }
        else if (arg == "--unit" && hasNext)
        {
            options.unitType = argv[++i];
        }
        else if (arg == "--module" && hasNext)
        {
            options.module = argv[++i];
        }
        else if (arg == "--tab" && hasNext)
        {
            options.tab = argv[++i];
        }
        else if (arg == "--state" && hasNext)
        {
            options.state = argv[++i];
        }
        else if (arg == "--tier" && hasNext)
        {
            options.tier = TextToInteger(argv[++i]);
        }
        else if (arg == "--sprite-size" && hasNext)
        {
            options.spriteSize = TextToInteger(argv[++i]);
        }
        else if (arg == "--sprite-glow" && hasNext)
        {
            options.spriteGlow = TextToInteger(argv[++i]);
        }
        else if (arg == "--energy" && hasNext)
        {
            options.energy = static_cast<float>(TextToInteger(argv[++i]));
        }
        else if (arg == "--view" && hasNext)
        {
            options.view = argv[++i];
        }
        else if (arg == "--globe" && hasNext)
        {
            if (std::sscanf(argv[++i], "%lf,%lf,%lf", &options.globeLat,
                            &options.globeLon, &options.globeZoom) < 2)
            {
                std::cerr << "--globe wants LAT,LON[,ZOOM]\n";
                return false;
            }
            options.globeFixed = true;
        }
        else if (arg == "--globe-sun" && hasNext)
        {
            // MIX[,LON[,LAT]] -- the angle matters as much as the amount:
            // a sun behind the viewer puts the terminator on the limb,
            // where limb darkening hides it entirely.
            double mix = 0.0;
            int got = std::sscanf(argv[++i], "%lf,%lf,%lf", &mix,
                                  &options.globeSunLon, &options.globeSunLat);
            if (got < 1)
            {
                std::cerr << "--globe-sun wants MIX[,LON[,LAT]]\n";
                return false;
            }
            options.globeSun = (float)mix;
        }
        else if (arg == "--globe-then" && hasNext)
        {
            if (std::sscanf(argv[++i], "%lf,%lf,%lf", &options.thenLat,
                            &options.thenLon, &options.thenZoom) < 3)
            {
                std::cerr << "--globe-then wants LAT,LON,ZOOM\n";
                return false;
            }
            options.globeThen = true;
        }
        else if (arg == "--globe-marks")
        {
            options.globeMarks = true;
        }
        else if (arg == "--subfloor")
        {
            options.subFloor = true;
        }
        else if (arg == "--tune" && hasNext)
        {
            options.tune = argv[++i];
        }
        else if (arg == "--pick" && hasNext)
        {
            if (std::sscanf(argv[++i], "%lf,%lf", &options.pickLat, &options.pickLon) != 2)
            {
                std::cerr << "--pick wants LAT,LON\n";
                return false;
            }
        }
        else if (arg == "--rung" && hasNext)
        {
            options.rung = argv[++i];
        }
        else if (arg == "--aim" && hasNext)
        {
            if (std::sscanf(argv[++i], "%lf,%lf", &options.aimDxKm, &options.aimDyKm) != 2)
            {
                std::cerr << "--aim wants DX,DY\n";
                return false;
            }
        }
        else if (arg == "--hint" && hasNext)
        {
            options.hint = argv[++i];
        }
        else if (arg == "--out" && hasNext)
        {
            options.outPath = argv[++i];
        }
        else if (arg == "--size" && hasNext)
        {
            std::string value = argv[++i];
            size_t sep = value.find('x');
            if (sep != std::string::npos)
            {
                options.width = TextToInteger(value.substr(0, sep).c_str());
                options.height = TextToInteger(value.substr(sep + 1).c_str());
            }
        }
        else
        {
            std::cout << "Unknown or incomplete option: " << arg << "\n\n";
            PrintUsage();
            return false;
        }
    }

    return true;
}

// Maps a --module name onto the moduleType string used by the Unit module list.
// Names are unique across every unit type, so --unit only selects which unit is
// constructed; it does not disambiguate the module name.
static std::string ModuleTypeFromName(const std::string& name)
{
    // Extraction
    if (name == "prospecting") return "PROSPECTING";
    if (name == "excavation") return "EXCAVATION";
    if (name == "beneficiation") return "BENEFICIATION";
    if (name == "operations") return "OPERATIONS";
    if (name == "directives") return "DIRECTIVES";

    // Farming
    if (name == "irrigation") return "IRRIGATION";
    if (name == "greenhouse") return "GREENHOUSE";
    if (name == "hydroponics") return "HYDROPONICS";
    if (name == "harvest") return "HARVEST";
    if (name == "storage") return "STORAGE";

    // Energy
    if (name == "solar") return "SOLAR_ARRAY";
    if (name == "battery") return "BATTERY";
    if (name == "nuclear") return "NUCLEAR";
    if (name == "grid") return "GRID";
    if (name == "emergency") return "EMERGENCY";

    // Manufacture
    if (name == "fabrication") return "FABRICATION";
    if (name == "assembly") return "ASSEMBLY";
    if (name == "quality") return "QUALITY";
    if (name == "logistics") return "LOGISTICS";
    if (name == "automation") return "AUTOMATION";

    // Research
    if (name == "laboratory") return "LABORATORY";
    if (name == "analysis") return "ANALYSIS";
    if (name == "simulation") return "SIMULATION";
    if (name == "archive") return "ARCHIVE";
    if (name == "publication") return "PUBLICATION";

    // Construction
    if (name == "siteprep") return "SITE_PREP";
    if (name == "foundation") return "FOUNDATION";
    if (name == "structures") return "STRUCTURES";
    if (name == "fitout") return "FITOUT";
    if (name == "maintenance") return "MAINTENANCE";

    // Transport
    if (name == "fleet") return "FLEET";
    if (name == "routing") return "ROUTING";
    if (name == "depot") return "DEPOT";
    if (name == "servicing") return "SERVICING";
    if (name == "dispatch") return "DISPATCH";

    // Communication
    if (name == "antenna") return "ANTENNA";
    if (name == "relay") return "RELAY";
    if (name == "telemetry") return "TELEMETRY";
    if (name == "encryption") return "ENCRYPTION";
    if (name == "network") return "NETWORK";

    // Core
    if (name == "lifesupport") return "LIFE_SUPPORT";
    if (name == "roster") return "ROSTER";
    if (name == "command") return "COMMAND";
    if (name == "monitoring") return "MONITORING";
    if (name == "safety") return "SAFETY";

    return "";
}

static int FindModuleIndex(Unit& unit, const std::string& moduleType)
{
    const auto& modules = unit.GetModules();
    for (size_t i = 0; i < modules.size(); i++)
    {
        if (modules[i].moduleType == moduleType) return static_cast<int>(i);
    }
    return -1;
}

static ProspectingTab TabFromName(const std::string& name)
{
    if (name == "samples") return ProspectingTab::SAMPLES;
    if (name == "lab") return ProspectingTab::LAB;
    return ProspectingTab::SWEEP;
}

// Drives the prospecting system into a representative state so panels have
// something to draw. Each state builds on the previous one.
static void ApplyProspectingState(ProspectingSystem& system, const std::string& state)
{
    if (state == "empty") return;

    ProspectingGrid& grid = system.GetGrid();
    SampleTray& tray = system.GetTray();
    float gameTime = system.gameTime;

    // "swept" and beyond: run GPR sweeps so the heat map has signal.
    // Band 0 is left unswept so the RUN SWEEP button previews in its
    // enabled state.
    int bandCount = SWEEP_FREQUENCY_BANDS;
    for (int band = 1; band < bandCount; band++)
    {
        if (system.GetSweep().CanSweep(grid, band))
        {
            system.GetSweep().ExecuteSweep(grid, band, gameTime);
        }
    }

    if (state == "swept") return;

    // "sampled" and beyond: collect a spread of samples across cells and depths.
    const DepthLayer depths[] = {
        DepthLayer::SURFACE, DepthLayer::SHALLOW, DepthLayer::MID, DepthLayer::DEEP
    };

    int gridSize = grid.GetGridSize();
    int collected = 0;
    for (int y = 0; y < gridSize && !tray.IsFull(); y++)
    {
        for (int x = 0; x < gridSize && !tray.IsFull(); x++)
        {
            DepthLayer depth = depths[collected % 4];
            if (!system.GetSampler().CanDrill(depth)) depth = DepthLayer::SURFACE;

            if (system.GetSampler().CollectSample(grid, tray, x, y, depth))
            {
                collected++;
            }
        }
    }

    if (state == "sampled") return;

    // "analyzed": run a thorough lab workup on every tray sample -- every
    // available tool, ending with the destructive Fire Assay.
    const AnalysisTool toolOrder[] = {
        AnalysisTool::VISUAL_INSPECTION,
        AnalysisTool::OPTICAL_MICROSCOPY,
        AnalysisTool::MAGNETIC_SUSCEPTIBILITY,
        AnalysisTool::XRF,
        AnalysisTool::LIBS_PULSE,
        AnalysisTool::FIRE_ASSAY,
    };

    std::vector<Sample>& samples = tray.GetSamples();
    for (Sample& sample : samples)
    {
        for (AnalysisTool tool : toolOrder)
        {
            if (system.GetLab().CanApplyTool(sample, tool))
            {
                system.GetLab().ApplyTool(sample, tool, gameTime);
            }
        }
    }
}

// Renders a contact sheet of the pre-rendered crystal sample sprites, one row
// per shape family. These assets live in src/assets/sprites/samples/ but are
// not currently drawn by the game, so this is the only way to review them.
static int RenderSpriteSheet(const PreviewOptions& options)
{
    const char* spriteRoot = "src/assets/sprites/samples";

    if (!DirectoryExists(spriteRoot))
    {
        std::cout << "No sprite directory at " << spriteRoot << "\n";
        return 1;
    }

    // Collect family -> shape directories.
    std::vector<std::string> families;
    FilePathList familyList = LoadDirectoryFiles(spriteRoot);
    for (unsigned int i = 0; i < familyList.count; i++)
    {
        if (!IsPathFile(familyList.paths[i])) families.push_back(familyList.paths[i]);
    }
    UnloadDirectoryFiles(familyList);
    std::sort(families.begin(), families.end());

    std::vector<std::vector<std::string>> shapesByFamily;
    size_t maxShapes = 0;
    for (const std::string& family : families)
    {
        std::vector<std::string> shapes;
        FilePathList shapeList = LoadDirectoryFiles(family.c_str());
        for (unsigned int i = 0; i < shapeList.count; i++)
        {
            if (!IsPathFile(shapeList.paths[i])) shapes.push_back(shapeList.paths[i]);
        }
        UnloadDirectoryFiles(shapeList);
        std::sort(shapes.begin(), shapes.end());
        maxShapes = std::max(maxShapes, shapes.size());
        shapesByFamily.push_back(shapes);
    }

    if (families.empty() || maxShapes == 0)
    {
        std::cout << "No sprite families found under " << spriteRoot << "\n";
        return 1;
    }

    const int cellSize = 150;
    const int labelHeight = 18;
    const int margin = 20;
    const int headerHeight = 40;

    int sheetWidth = margin * 2 + static_cast<int>(maxShapes) * cellSize;
    int sheetHeight = headerHeight + margin +
                      static_cast<int>(families.size()) * (cellSize + labelHeight);

    SetTraceLogLevel(LOG_WARNING);
    InitWindow(sheetWidth, sheetHeight, "Crystal Sprite Sheet");

    int status = 0;
    {
        // Load the requested variant from every shape directory.
        std::string variant = TextFormat("size_%d_glow_%d.png",
                                          options.spriteSize, options.spriteGlow);

        // Load every sprite up front. Textures must stay alive until the render
        // batch is flushed at EndTextureMode(), so they cannot be unloaded
        // inline -- doing so draws whatever texture is still resident instead.
        struct SheetEntry
        {
            Texture2D texture;
            std::string label;
            int cellX;
            int cellY;
        };

        std::vector<SheetEntry> entries;

        for (size_t f = 0; f < families.size(); f++)
        {
            int rowY = headerHeight + margin + static_cast<int>(f) * (cellSize + labelHeight);

            for (size_t s = 0; s < shapesByFamily[f].size(); s++)
            {
                std::string file = shapesByFamily[f][s] + "/" + variant;
                if (!FileExists(file.c_str())) continue;

                SheetEntry entry;
                entry.texture = LoadTexture(file.c_str());
                entry.label = GetFileName(shapesByFamily[f][s].c_str());
                entry.cellX = margin + static_cast<int>(s) * cellSize;
                entry.cellY = rowY;
                entries.push_back(entry);
            }
        }

        RenderTexture2D target = LoadRenderTexture(sheetWidth, sheetHeight);

        BeginTextureMode(target);
        ClearBackground({18, 18, 30, 255});

        DrawText(TextFormat("Crystal sample sprites  -  %s", variant.c_str()),
                 margin, 14, 18, {200, 220, 255, 255});

        for (const SheetEntry& entry : entries)
        {
            // Fit the sprite inside the cell, preserving aspect ratio.
            float scale = std::min(static_cast<float>(cellSize - 10) / entry.texture.width,
                                   static_cast<float>(cellSize - 10) / entry.texture.height);
            float drawW = entry.texture.width * scale;
            float drawH = entry.texture.height * scale;

            DrawTextureEx(entry.texture,
                          {entry.cellX + (cellSize - drawW) / 2.0f,
                           entry.cellY + (cellSize - drawH) / 2.0f},
                          0.0f, scale, WHITE);

            DrawText(entry.label.c_str(), entry.cellX + 6, entry.cellY + cellSize, 11,
                     {150, 165, 190, 255});
        }

        EndTextureMode();

        for (SheetEntry& entry : entries) UnloadTexture(entry.texture);

        Image sheet = LoadImageFromTexture(target.texture);
        ImageFlipVertical(&sheet);  // render textures are stored bottom-up
        bool exported = ExportImage(sheet, options.outPath.c_str());
        UnloadImage(sheet);
        UnloadRenderTexture(target);

        if (exported)
        {
            std::cout << "Wrote " << options.outPath << " (" << families.size()
                      << " families, variant " << variant << ")\n";
        }
        else
        {
            std::cout << "Failed to write " << options.outPath << "\n";
            status = 1;
        }
    }

    CloseWindow();
    return status;
}

// Renders a whole game view (--view) rather than a single module panel.
// Playtest-only overlay: put a crosshair where OrbitalLatLonToScreen says
// a known crater is. The globe's pixels come from the shader and these
// marks come from the C++ projection, so if they land on the real
// craters the two are demonstrably running the same camera.
static void DrawGlobeMarks(const PreviewOptions& options)
{
    struct Mark { const char* name; double lat, lon; };
    static const Mark marks[] = {
        { "Tycho",         -43.3,  -11.4 },
        { "Copernicus",      9.6,  -20.1 },
        { "Mare Crisium",   17.0,   59.1 },
        { "Grimaldi",       -5.5,  -68.3 },
        { "Mare Imbrium",   32.8,  -15.6 },
        { "Tsiolkovskiy",  -21.2,  128.9 },   // far side: hidden until turned
    };
    for (const Mark& m : marks)
    {
        float x = 0.0f, y = 0.0f;
        if (!OrbitalLatLonToScreen(m.lat, m.lon, options.width, options.height,
                                   &x, &y))
            continue;
        Color c = Color{ 120, 220, 255, 235 };
        DrawCircleLines((int)x, (int)y, 9.0f, c);
        DrawLine((int)x - 16, (int)y, (int)x - 11, (int)y, c);
        DrawLine((int)x + 11, (int)y, (int)x + 16, (int)y, c);
        DrawLine((int)x, (int)y - 16, (int)x, (int)y - 11, c);
        DrawLine((int)x, (int)y + 11, (int)x, (int)y + 16, c);
        DrawText(m.name, (int)x + 14, (int)y - 6, 15, c);
    }
}

static int RenderGameView(const PreviewOptions& options)
{
    SetTraceLogLevel(LOG_WARNING);
    if (options.subFloor) SetSubFloorEnabled(true);
    InitWindow(options.width, options.height, "Colony View Preview");

    int status = 0;
    {
        // GPU-owning objects live in this scope so they are destroyed while
        // the GL context is alive; destructing after CloseWindow() segfaults.
        RenderManager renderManager(options.width, options.height);
        renderManager.LoadFonts();
        // One frame is drawn: the globe's deep zoom cannot wait for the
        // globe to be still.
        renderManager.SetGlobeDetailImmediate(true);

        TimeManager timeManager;
        InputManager inputManager;

        Planet planet;
        planet.GenerateMap(PREVIEW_MAP_SEED);   // reproducible ground
        std::vector<Colony*> colonies;

        // A colony of one sect at the picked place, for the colony and
        // sect views. The colony owns the sect.
        Colony* colony = nullptr;
        Sect* sect = nullptr;
        LunarPoint here;
        here.latDeg = options.pickLat;
        here.lonDeg = options.pickLon;
        if (options.view == "sect" || options.view == "colony")
        {
            colony = new Colony();
            sect = new Sect(here, planet.GetResourceManager(), timeManager);
            colony->AddSect(sect);
            colonies.push_back(colony);
            std::cout << "Colony at lat " << here.latDeg << ", lon " << here.lonDeg << "\n";
        }
        if (options.view == "sect")
        {
            double lat = here.latDeg;
            double lon = here.lonDeg;
            // Raw terrain dump alongside the composed view, for style
            // comparison. Named presets vary the non-crater surface layers.
            TerrainTuning tune;
            if (options.tune == "silky")
            {
                tune.grain = 0.5f; tune.undulation = 0.6f;
                tune.boulders = 0.0f; tune.speckle = 0.5f;
                tune.relWeight = 0.30f; tune.lightWeight = 0.45f;
                tune.sCurve = 0.12f;
            }
            else if (options.tune == "rough")
            {
                tune.grain = 2.2f; tune.undulation = 1.2f;
                tune.boulders = 1.5f; tune.boulderAmp = 1.2f;
                tune.speckle = 1.6f;
            }
            else if (options.tune == "rolling")
            {
                tune.grain = 0.7f; tune.undulation = 2.8f;
                tune.boulders = 0.4f; tune.relWeight = 0.50f;
                tune.speckle = 0.8f;
            }
            else if (options.tune == "boulders")
            {
                tune.grain = 0.9f; tune.undulation = 0.8f;
                tune.boulders = 4.0f; tune.boulderAmp = 1.6f;
                tune.speckle = 1.1f;
            }
            // The world-anchored sub-floor, until it is the default. This is
            // the one preset that changes what KIND of detail the ground has
            // rather than how much: wavelengths in kilometres and populations
            // on a lattice pinned to the moon, so zooming gets closer instead
            // of swapping one texture for another.
            else if (options.tune == "subfloor")
            {
                tune.subFloor = 1;
            }
            else if (options.tune == "subfloor-crisp")
            {
                tune.subFloor = 1; tune.crisp = 1;
            }
            else if (options.tune == "dramatic")
            {
                tune.grain = 1.4f; tune.undulation = 1.6f;
                tune.formRelief = 1.5f; tune.relWeight = 0.55f;
                tune.lightWeight = 0.75f; tune.sCurve = 0.40f;
                tune.boulders = 1.0f; tune.speckle = 1.2f;
            }
            // --subfloor is a switch on the whole program, so it has to
            // reach the explicit tuning here too -- otherwise the raw dump
            // and the view beside it disagree about what was rendered.
            if (IsSubFloorEnabled()) tune.subFloor = 1;
            Image ground = GenerateSectTerrain(lat, lon, 512, &tune);
            std::string groundPath = options.outPath + ".ground.png";
            ExportImage(ground, groundPath.c_str());
            UnloadImage(ground);
        }

        // The colony view draws in the colony's frame (origin at its
        // centre); fit the 25 km window across the width.
        Camera2D camera = {0};
        camera.target = {0.0f, 0.0f};
        camera.offset = {options.width / 2.0f, options.height / 2.0f};
        camera.rotation = 0.0f;
        camera.zoom = options.width / (float)(COLONY_WINDOW_KM * LOCAL_UNITS_PER_KM);

        if (options.globeFixed)
        {
            OrbitalCamera cam;
            cam.subLatDeg = options.globeLat;
            cam.subLonDeg = options.globeLon;
            cam.zoom = options.globeZoom;
            SetOrbitalCamera(cam);
            SetLunarGlobeSpin(0.0);      // a drifting globe is not reproducible
        }
        if (options.globeSun >= 0.0f)
            SetLunarGlobeSun(options.globeSunLon, options.globeSunLat,
                             options.globeSun);

        // The descent, driven to the asked rung by the shared script with
        // instant flights, then one frame of it drawn by the game's own
        // renderer with the pointer resting on the target.
        SurveyFlow flow;
        if (options.view == "survey")
        {
            const LolaDem* dem = GetLunarDem();
            SiteSelectionController& ctl = flow.Controller();
            SetLunarGlobeSpin(0.0);
            if (!options.globeFixed) SurveyScript::FaceGlobe(options.pickLat, options.pickLon);
            LunarPoint target = LunarOffsetPoint(here, options.aimDxKm, options.aimDyKm);
            if (options.rung == "district" || options.rung == "site")
            {
                if (!SurveyScript::ClickAt(ctl, options.width, options.height, dem,
                                           options.pickLat, options.pickLon))
                    std::cerr << "survey: the pick is not on the visible globe\n";
            }
            if (options.rung == "site" && ctl.Level() == 1)
            {
                SurveyScript::ClickAt(ctl, options.width, options.height, dem,
                                      target.latDeg, target.lonDeg);
            }
            Vector2 pointer;
            double aimLat = (ctl.Level() == 0) ? options.pickLat : target.latDeg;
            double aimLon = (ctl.Level() == 0) ? options.pickLon : target.lonDeg;
            bool havePointer = SurveyScript::PointerFor(ctl, options.width, options.height,
                                                        aimLat, aimLon, &pointer);
            if (!options.hint.empty())
            {
                // The pointer on a row of the (fixed) region card, so the
                // row's hint opens. Below the globe the card is always
                // drawn; on the globe it needs ground under the pointer.
                SurveyLayout l = ComputeSurveyLayout(options.width, options.height, pointer,
                                                     ctl.Level(), false);
                int count = 0;
                const SurveyCardRow* rows = GetRegionCardRows(&count);
                for (int r = 0; r < count; r++)
                {
                    if (options.hint == rows[r].hintKey)
                    {
                        pointer = Vector2{ (float)(l.regionX + 20),
                                           (float)(l.regionY + rows[r].yOffset + 5) };
                        havePointer = true;
                    }
                }
            }
            if (havePointer)
            {
                SurveyScript::Settle(ctl, options.width, options.height, dem, pointer);
                SurveyInput in = SurveyScript::Base(pointer);
                flow.BeginFrame(in, options.width, options.height, colonies);
            }
            std::cout << "survey rung " << ctl.Level() << " (" << options.rung << ")\n";
        }

        // Draw twice: the first frame lets fonts and textures settle.
        for (int frame = 0; frame < 2; frame++)
        {
            if (frame == 1 && options.globeThen)
            {
                // Built on the first frame; moved for the second, which
                // draws it and, the globe having just moved, builds none.
                renderManager.SetGlobeDetailImmediate(false);
                OrbitalCamera cam = GetOrbitalCamera();
                cam.subLatDeg = options.thenLat;
                cam.subLonDeg = options.thenLon;
                cam.zoom = options.thenZoom;
                SetOrbitalCamera(cam);
                WaitTime(0.4);          // past the fade-in
            }
            BeginDrawing();
            ClearBackground(BLACK);

            if (options.view == "survey")
            {
                flow.Draw(renderManager, &planet, colonies, nullptr);
            }
            else if (options.view == "colony")
            {
                renderManager.DrawColonyView(camera, colony, &planet, colonies,
                                              inputManager, timeManager);
            }
            else if (options.view == "sect")
            {
                renderManager.DrawSectView(sect, timeManager);
            }
            else
            {
                renderManager.DrawOrbitalView();
                if (options.globeMarks) DrawGlobeMarks(options);
            }

            EndDrawing();
        }

        delete colony;      // frees the sect too

        Image screenshot = LoadImageFromScreen();
        bool exported = ExportImage(screenshot, options.outPath.c_str());
        UnloadImage(screenshot);

        if (exported)
        {
            std::cout << "Wrote " << options.outPath
                      << " (view=" << options.view << ")\n";
        }
        else
        {
            std::cout << "Failed to write " << options.outPath << "\n";
            status = 1;
        }
    }

    CloseWindow();
    return status;
}

int main(int argc, char** argv)
{
    PreviewOptions options;
    if (!ParseArgs(argc, argv, options)) return 0;

    if (!options.view.empty()) return RenderGameView(options);

    if (options.module == "sprites") return RenderSpriteSheet(options);

    SetTraceLogLevel(LOG_WARNING);
    InitWindow(options.width, options.height, "Colony UI Preview");

    // Everything holding GPU resources lives in this scope so it is destroyed
    // while the GL context is still alive. Destructing after CloseWindow()
    // unloads fonts and textures against a dead context and segfaults.
    int status = 0;
    {
    RenderManager renderManager(options.width, options.height);
    renderManager.LoadFonts();

    // A fixed seed keeps previews reproducible -- the default seed (0) uses
    // random_device, which would make every screenshot show a different
    // Moon and defeat visual comparison.
    ResourceManager resourceManager(PREVIEW_MAP_SEED);
    TimeManager timeManager;

    // The unit stands on Mare Imbrium: populated mare ground to sample.
    LunarPoint unitPosition;
    unitPosition.latDeg = 32.8;
    unitPosition.lonDeg = -15.6;

    std::map<ResourceType, float> storage;
    std::map<ResourceType, float> capacity;

    Unit unit(options.unitType, unitPosition, resourceManager, timeManager, storage, capacity);

    // Stock the build materials a module needs, so --tier reaches built and
    // upgraded states. Without this every preview would show NOT BUILT with an
    // unaffordable cost list, which is not what most previews are checking.
    for (ResourceType material : {ResourceType::CONSTRUCTION_MATERIALS, ResourceType::MACHINERY,
                                  ResourceType::ELECTRONICS, ResourceType::ALLOYS,
                                  ResourceType::Fe, ResourceType::Si, ResourceType::WATER})
    {
        unit.AddResource(material, 5000.0f);
    }

    if (options.energy >= 0.0f)
    {
        storage[ResourceType::ENERGY] = options.energy;
    }

    std::string moduleType = ModuleTypeFromName(options.module);

    if (moduleType.empty())
    {
        // "overview" (or an unrecognised name) renders the unit resource overview.
        unit.SetIsInModuleView(false);
    }
    else
    {
        int moduleIndex = FindModuleIndex(unit, moduleType);
        if (moduleIndex < 0)
        {
            std::cout << "No module of type " << moduleType << " on this unit.\n";
            status = 1;
        }
        else
        {

        // Modules 3 and 4 of each unit start unbuilt. Build before upgrading so
        // the preview shows a coherent state -- otherwise the panel reports a
        // tier-2 energy draw next to a NOT BUILT badge and a locked tier arc.
        // Requesting --tier 0 leaves an unbuilt module alone, which is how the
        // not-built state is previewed.
        if (options.tier > 0 && !unit.GetModules()[moduleIndex].isBuilt)
        {
            unit.PublicBuildModule(moduleIndex);
        }

        for (int t = 0; t < options.tier; t++)
        {
            unit.DebugUpgradeModuleTier(moduleIndex);
        }

        unit.ActivateModule(moduleIndex);
        unit.SetSelectedModuleIndex(moduleIndex);
        unit.SetIsInModuleView(true);

        if (moduleType == "PROSPECTING" && unit.HasProspectingSystem())
        {
            ProspectingSystem* system = unit.GetProspectingSystem();
            system->activeTab = TabFromName(options.tab);

            ApplyProspectingState(*system, options.state);

            // Select a cell inside instrument reach, so the cell readout shows
            // real data rather than an out-of-range cell.
            int centre = system->GetGrid().GetGridSize() / 2;
            system->selectedCellX = centre;
            system->selectedCellY = centre;
            if (system->GetTray().GetCount() > 0) system->selectedSampleIndex = 0;
        }
        }
    }

    if (status == 0)
    {
        // Draw twice: the first frame lets fonts and textures settle before capture.
        for (int frame = 0; frame < 2; frame++)
        {
            BeginDrawing();
            ClearBackground(BLACK);
            renderManager.DrawUnitView(&unit, timeManager);
            EndDrawing();
        }

        Image screenshot = LoadImageFromScreen();
        bool exported = ExportImage(screenshot, options.outPath.c_str());
        UnloadImage(screenshot);

        if (exported)
        {
            std::cout << "Wrote " << options.outPath
                      << " (unit=" << options.unitType
                      << " module=" << options.module
                      << " tab=" << options.tab
                      << " state=" << options.state
                      << " tier=" << options.tier << ")\n";
        }
        else
        {
            std::cout << "Failed to write " << options.outPath << "\n";
            status = 1;
        }
    }
    }

    CloseWindow();
    return status;
}
