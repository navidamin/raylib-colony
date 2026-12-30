#ifndef RENDER_MANAGER_H
#define RENDER_MANAGER_H

#include "raylib.h"
#include "game_constants.h"
#include "planet.h"
#include "colony.h"
#include "sect.h"
#include "unit.h"
#include "time_manager.h"
#include "inputmanager.h"
#include "transport_types.h"
#include "game_enums.h"
#include "game_structs.h"
#include "lunar_frame.h"
#include "site_selection_controller.h"
#include "survey_hints.h"
#include <vector>
#include <string>
#include <map>

struct LunarGlobeDetail;

class RenderManager {
public:
    RenderManager(int screenWidth, int screenHeight);
    ~RenderManager();

    void LoadFonts();

    void BeginDraw();
    void EndDraw();

    void DrawMenuView();
    // The globe, with every colony marked at its real place; `current`
    // is drawn brighter. The argument-less form is for harnesses with
    // no colonies to show.
    void DrawOrbitalView(std::vector<Colony*>& colonies, const Colony* current);
    void DrawOrbitalView();

    // The site-selection descent, at whatever rung the controller is on:
    // the globe with the region under the pointer lit and named, the
    // district and site windows with the ladder cursor, the region and
    // level cards, the verdict, the prompt strip. Flights draw the rung
    // being left under the moving camera. Colonies are marked wherever
    // they fall in the picture. The globe's own drag/zoom input is the
    // caller's to run first (SurveyFlow does), so hover lands on this
    // frame's orientation. rendermanager_survey.cpp.
    void DrawSurveyView(const SiteSelectionController& ctl, const SurveyLayout& layout,
                        Planet* planet, std::vector<Colony*>& colonies,
                        const Colony* current);
    // Have a window's ground ready for the frames ahead (a flight's
    // destination). spanKm as for EnsureTerrainAt.
    void RequestGround(const LunarPoint& point, float spanKm);
    // A dive into the cursor builds its own ground on the way down, the
    // destination's included, a piece a frame: the one surface on the GPU.
    // Where it does, the flow does not ask for the destination too.
    bool DiveStreams() const;
    // The texture span the survey and Colony views build for a window of
    // spanKm on this screen: widened so a landscape screen's width is
    // covered too.
    float WindowTextureSpanKm(double spanKm) const;
    void SetScreenSize(int w, int h) { screenWidth = w; screenHeight = h; }
    // The globe's deep zoom without the waiting: built the frame it is
    // wanted, all at once, shown without a fade -- for the tools that draw
    // one frame (preview, viewtest).
    void SetGlobeDetailImmediate(bool on) { globeDetailImmediate = on; }
    void DrawHudHeader(const char* title, const char* sub);
    void DrawHudKeys(const char* keys);
    void DrawHudText(const char* text, int x, int y, int size, Color c, bool bold);
    void DrawColonyView(Camera2D camera, Colony* colony, Planet* planet, std::vector<Colony *> &colonies,
                        InputManager& inputManager, TimeManager& timeManager, Road* selectedRoad = nullptr,
                        bool buildRoadMode = false, Sect* roadBuildStartSect = nullptr);
    void DrawSectView(Sect* sect, TimeManager& timeManager);
    void DrawUnitView(Unit* unit, TimeManager& timeManager);

    // The ground under the cursor: where it is, whose it is, what is in it.
    void DrawPointInfo(Vector2 mousePosition, const LunarPoint& point, Planet* planet,
                       std::vector<Colony*>& colonies);
    void DrawPlusIndicator(Vector2 mousePos, View currentView);

    // Transport visualization
    void DrawRoads(Colony* colony, Road* selectedRoad = nullptr);
    void DrawTransportPackets(Colony* colony);
    void DrawRoadInfoPanel(Road* selectedRoad, Colony* colony);

private:
    int screenWidth;
    int screenHeight;

    // UI fonts
    Font uiFont;        // Exo 2 Regular - body text, data readouts
    Font uiHeaderFont;  // Exo 2 Bold - section headers
    bool fontsLoaded;

    // Font size multiplier (XL preset: 1.30x)
    float FS(float baseSize);

    // Crystal sample sprites, lazy-loaded from src/assets/sprites/samples/
    std::map<std::string, Texture2D> crystalTextures;
    const Texture2D* GetCrystalTexture(const CrystalVisual& visual);
    void DrawCrystalSprite(const CrystalVisual& visual, Rectangle dest);

    // Orbital view textures (baked by prototypes/planet_visuals/asset_bake.py)
    Texture2D orbitalNearTexture;
    bool orbitalAssetsLoaded;
    void LoadOrbitalAssets();
    void UnloadOrbitalAssets();

    // Generated terrain (real-imagery amplification).
    //
    // One chain per place gives the views their ground: step 0 (100 km,
    // once the retired Planet view's), 1 = COLONY (25 km), 2 = SECT (5 km),
    // each the centre crop of the one above and all registered on the
    // same LunarPoint, so zooming is continuous. (The chain's steps, not
    // levels: the level ladder is Globe -> District -> Site.) The colony you are
    // looking at is kept alongside the chains of its sects — the only
    // places one click away — and those are built before they are asked
    // for, which is what makes opening a sect free rather than a
    // 33-frame hitch. Two ways to build one, chosen by
    // TerrainChainOnGpu(): the CPU chain (~0.5 s, so it runs on worker
    // threads -- or on demand, in a browser) or the GPU chain
    // (milliseconds, main thread, one per frame). Nine chains at 512 is about 28 MB; at the GPU's 1024,
    // 113 MB.
    static const int TERRAIN_CACHE_SLOTS = 9;
    static const int TERRAIN_RES = 512;     // the CPU path's resolution

public:
    // What a cache entry is: a place, and either the game's own 100/25/5
    // chain with the occupied-site disturbance (spanTenths 0, what the
    // Sect view draws) or a single window of spanKm on natural ground
    // (what the survey rungs and the Colony view draw). Public because
    // the worker pool's jobs carry one.
    struct TerrainKey
    {
        LunarKey place;
        int spanTenths = 0;
        bool operator==(const TerrainKey& o) const
        {
            return place == o.place && spanTenths == o.spanTenths;
        }
    };
    static TerrainKey MakeTerrainKey(const LunarPoint& point, float spanKm);

private:

    struct TerrainCacheEntry
    {
        Texture2D levels[3] = {};
        RenderTexture2D targets[3] = {};    // GPU-built: owns the textures
        int levelCount = 0;                 // how many of levels are real
        TerrainKey key;
        unsigned int lastUsed = 0;          // LRU stamp
        bool valid = false;
        // A district window built before its real-relief tiles had all
        // arrived (the browser): built without them, rebuilt when they are
        // in (relief.h).
        bool reliefPending = false;
    };
    TerrainCacheEntry terrainCache[TERRAIN_CACHE_SLOTS];
    unsigned int terrainClock;          // increments per lookup

    // The chain the view layers currently draw from. For a window entry
    // the picture is the last real level.
    Texture2D terrainLevels[3];
    int terrainLevelCount;
    bool terrainLoaded;
    TerrainKey terrainKey;

    // Bind the chain registered on a place, building it now on a miss.
    // spanKm 0 is the game chain; otherwise one window of that span.
    void EnsureTerrainAt(const LunarPoint& point, float spanKm = 0.0f);
    // Queue a place's chain for the frames ahead.
    void RequestTerrainAt(const LunarPoint& point, float spanKm = 0.0f);
    // The bound window picture (the last real level), or nullptr.
    const Texture2D* BoundTerrainWindow() const;
    // The bound window was built before its relief tiles were in.
    bool BoundTerrainPending() const;
    // A window's picture if it is in the cache already, without building
    // or binding it; nullptr otherwise.
    const Texture2D* CachedTerrainWindow(const LunarPoint& point, float spanKm) const;
    void UnloadTerrainLevels();

    // Cache plumbing.
    int FindTerrainSlot(const TerrainKey& key) const;
    int ClaimTerrainSlot();                       // LRU victim, unloaded
    void BindTerrainSlot(int slot);               // slot -> terrainLevels
    void ReleaseTerrainEntry(TerrainCacheEntry& e);
    void UploadReadyTerrain();                    // finished work -> cache
    void ShutdownTerrainWorkers();

    void DrawSectTerrainBackground(Sect* sect);
    // Ground for the panned Colony view. spanCells is how many 5 km sect
    // footprints the level covers; centre is the point in the view's
    // frame the level is registered on.
    void DrawWorldTerrainLayer(int level, Vector2 centre, float spanCells);

    // Survey drawing (rendermanager_survey.cpp). The hint tooltip is
    // queued by the card that owns its row and flushed last, on top.
    SurveyHintResult pendingHint = { nullptr, nullptr };
    int pendingHintRowY = -1;
    int pendingHintRight = 0;
    void SurveyDrawGlobeRung(const SiteSelectionController& ctl, const SurveyLayout& layout,
                             std::vector<Colony*>& colonies, const Colony* current,
                             int w, int h);
    void SurveyDrawWindowRung(const SiteSelectionController& ctl, const SurveyLayout& layout,
                              std::vector<Colony*>& colonies, const Colony* current,
                              int w, int h);
    void SurveyDrawFlight(const SiteSelectionController& ctl, std::vector<Colony*>& colonies,
                          const Colony* current, int w, int h);
    void SurveyDrawPanBackdrop(const SiteSelectionController& ctl, int w, int h);
    // sx widens the picture east-west about the viewport's centre (a dive
    // easing into its destination's projection); 1 everywhere else.
    // stream: a window rung's own draw, which may build its picture a
    // piece a frame (GroundStream) instead of whole.
    void SurveyDrawGround(const SurveyCursor& cursor, const SurveyViewport& viewport,
                          float zoomK, int w, int h, float sx = 1.0f, bool stream = false);
    // The picture a window rung wants: its window, or the wider one a
    // zoom out draws.
    void GroundWanted(const SurveyCursor& cursor, float zoomK, LunarPoint* centre,
                      float* texSpanKm) const;
    // The one surface's skirt: pieces of ground round a window rung's
    // picture, in the window's own projection, so a drag uncovers ground
    // and not the globe. Each is a quarter of the picture's side, at a
    // little over a third of its pixels; built one a frame, the visible
    // first, then a ring beyond the screen once nothing else is building;
    // dropped when the window moves.
    struct SkirtPiece
    {
        int i = 0, j = 0;                   // window km / piece side, floored
        RenderTexture2D target = {};
        bool reliefPending = false;
        double lastUsed = 0.0;
    };
    std::vector<SkirtPiece> skirtPieces;
    double skirtLat = 0.0, skirtLon = 0.0;
    float skirtPieceKm = 0.0f;
    double skirtLastBuild = 0.0;
    void SurveyDrawSkirt(const SurveyCursor& cursor, const SurveyViewport& viewport,
                         float coveredKm, int w, int h, bool build = true);
    void ReleaseSkirt();
    // The globe's deep zoom: past the zoom where the mosaic only
    // magnifies, the one surface for the view the globe stopped on, laid
    // into the globe where it lies (LunarGlobeDetail). Built a piece a
    // frame into a canvas, a third of a second after the globe stops, and
    // shown when it is whole; where the one surface draws only; dropped
    // below the globe.
    struct GlobeDetail
    {
        RenderTexture2D target = {};        // the canvas, north at v = 0
        RenderTexture2D low = {};           // the canvas averaged over 32x32 cells
        Texture2D photoLow = {};            // the mosaic averaged over the same cells
        double latDeg = 0.0, lonDeg = 0.0;  // its centre, and scale latitude
        double widthKm = 0.0, heightKm = 0.0;
        double kmPerTexel = 0.0;
        double kmPerPx = 0.0;               // the view's scale it was built for
        int cols = 0, rows = 0, next = 0;   // its pieces
        int pieceRes = 0;
        double pieceKm = 0.0;
        double startedAt = 0.0;             // when the build began
        double buildMs = 0.0, longestMs = 0.0;
        bool reliefPending = false;         // built before its relief was in
        double readyAt = -1.0;              // whole: when (the fade runs from it)
    };
    GlobeDetail globeShown, globeBuilding;
    static void FreeGlobeDetail(GlobeDetail& d);
    static void MatchGlobeDetail(GlobeDetail& d);
    // A picture's tone and the photograph's, averaged over cells of 32
    // texels, for the globe shader to draw one at the other's.
    static bool ToneMatch(Texture2D picture, double latDeg, double lonDeg,
                          double widthKm, double heightKm,
                          RenderTexture2D* low, Texture2D* photoLow);
    double globeSeenLat = 999.0, globeSeenLon = 999.0, globeSeenZoom = 0.0;
    double globeStillSince = 0.0;
    bool globeDetailImmediate = false;
    void UpdateGlobeDetail(int w, int h);
    void StartGlobeDetail(double latDeg, double lonDeg, double kmPerPx, int w, int h);
    void StepGlobeDetail();
    bool CurrentGlobeDetail(int w, int h, LunarGlobeDetail* out);
    void ReleaseGlobeDetail();
    // A square picture of the one surface, built a piece a frame into a
    // canvas (north at v = 0) in one projection -- scaleLatDeg's -- so the
    // pieces meet edge to edge. The canvas is made at the first piece.
    struct SurfaceCanvas
    {
        RenderTexture2D target = {};
        double latDeg = 0.0, lonDeg = 0.0;  // its centre
        double scaleLatDeg = 0.0;           // its projection
        double spanKm = 0.0;                // its side
        int n = 0, pieceRes = 0, next = 0;  // n x n pieces
        bool reliefPending = false;         // a piece was built before its relief
        double buildMs = 0.0, longestMs = 0.0;
        double readyAt = -1.0;              // whole: when
        bool Ready() const { return n > 0 && next >= n * n; }
    };
    static void StartSurfaceCanvas(SurfaceCanvas& c, double latDeg, double lonDeg,
                                   double spanKm, int res, int n, double scaleLatDeg);
    static bool StepSurfaceCanvas(SurfaceCanvas& c);   // one piece; false: it cannot build
    static void FreeSurfaceCanvas(SurfaceCanvas& c);
    static double SurfaceCanvasReliefKm(const SurfaceCanvas& c);  // the relief its pieces read
    // Piece k's centre; returns its side in km.
    static double SurfaceCanvasPiece(const SurfaceCanvas& c, int k, double* latDeg, double* lonDeg);
    // A window rung's picture that is not built -- after a drag's release
    // moved the window, or at the first zoom out to the wider one -- is
    // built a piece a frame where the surface streams, while what was on
    // screen stays: the window drawn before and the skirt round it, in
    // their own frame, laid where they lie in the new one (two windows'
    // projections map onto each other by a rectangle, so this is exact).
    // Whole, it goes into the terrain cache and fades in over them.
    struct GroundStream
    {
        SurfaceCanvas canvas;               // building, until adopted
        double latDeg = 0.0, lonDeg = 0.0;  // the window it is for
        float spanKm = 0.0f;
        double startedAt = 0.0;
        double readyAt = -1.0;              // adopted: fading in since
        int frames = 0;                     // frames it was building
        bool Active() const { return canvas.n > 0 || readyAt >= 0.0; }
    };
    GroundStream groundStream;
    bool groundStreaming = false;           // this frame: building, the backdrop drawn
    // The window last drawn on a window rung (by place, span and rung),
    // and the skirt that lay round it when the window moved.
    double groundLat = 0.0, groundLon = 0.0;
    float groundSpanKm = 0.0f;
    int groundLevel = -1;
    std::vector<SkirtPiece> backdropSkirt;
    double backdropSkirtLat = 0.0, backdropSkirtLon = 0.0;
    float backdropSkirtKm = 0.0f;
    bool GroundBackdropAvailable(const SurveyCursor& cursor) const;
    void SurveyDrawGroundBackdrop(const SiteSelectionController& ctl, const SurveyCursor& cursor,
                                  const SurveyViewport& viewport, int w, int h);
    bool StreamGround(const LunarPoint& centre, float texSpanKm, int w);
    void ReleaseGroundStream();
    // A dive (a flight into the cursor, rendermanager_survey.cpp): the
    // ground ahead of the camera, streamed coarse to fine -- one picture
    // an octave of the zoom, each the screen at that zoom where the camera
    // will be then, and last the landing rung's own window, which goes
    // into the terrain cache when the dive lands so the rung has nothing
    // left to build. Built a piece a frame, in that order -- from the
    // moment the pointer rests on a cell, so with a mouse most of it is
    // there before the click -- and each drawn where it lies once it is
    // sharper than what is under it. Landed, the pictures stay while the
    // site does, and Esc flies back up through them (finest first, any
    // missing built on the way).
    struct DivePicture
    {
        SurfaceCanvas canvas;
        double xKm = 0.0, yKm = 0.0;        // its centre, km in the rung's window
        float zoom = 0.0f;                  // the zoom it is the screen at
        bool destination = false;
    };
    struct Dive
    {
        bool planned = false;
        SurveyDivePath path;                // what it was planned for
        double windowLat = 0.0, windowLon = 0.0;    // over the rung's window here
        bool flying = false;                // its flight has begun
        bool ascending = false;             // ...and it is the flight back up
        bool kept = false;                  // landed: kept for the way back up
        int serial = -1;                    // the controller's FlightSerial
        double siteLat = 0.0, siteLon = 0.0;
        double siteXKm = 0.0, siteYKm = 0.0;        // the site's centre in the window
        float siteSpanKm = 0.0f;            // the landing window's texture span
        double gx = 1.0;                    // its east-west scale against the rung's
        double startedAt = 0.0;             // planned
        double flightStartedAt = 0.0;
        int piecesBefore = 0;               // built before the click
        std::vector<DivePicture> pictures;  // coarse to fine
        bool failed = false;
    };
    Dive dive;
    SurveyDivePath diveRestPath;            // the dive a click would fly, as last seen
    double diveRestLat = 999.0, diveRestLon = 999.0;
    double diveRestSince = 0.0;
    // One piece of ground a frame between the skirt and the dive.
    unsigned int surveyFrame = 0, pieceFrame = ~0u;
    bool DiveMatches(const SurveyCursor& c, const SurveyDivePath& p) const;
    bool DiveCovers(const SurveyCursor& c, const SurveyDivePath& p, int w, int h) const;
    void PlanDive(const SurveyCursor& c, const SurveyDivePath& p, int w, int h);
    bool StepDive(float zoomNow = 0.0f, bool ascending = false);
    void PrepareDive(const SiteSelectionController& ctl, int w, int h);
    void UpdateDive(const SiteSelectionController& ctl, int w, int h);
    void DrawDive(const SiteSelectionController& ctl, int w, int h, float pxPerKm, float sx);
    void LandDive(const SiteSelectionController& ctl);
    void ReleaseDive();
    // A flight between the globe and a district (rendermanager_survey.cpp):
    // the district's window laid into the globe where it lies, fading in
    // as it becomes sharper than the photograph. Into a district it is
    // built during the flight, a piece a frame, and handed to the terrain
    // cache on landing; out of one it is the window the district drew.
    struct GlobeLanding
    {
        SurfaceCanvas canvas;               // into a district, unless cached; built
                                            // from when the pointer rests on the globe
        RenderTexture2D low = {};           // its tone, over cells (ToneMatch)
        Texture2D photoLow = {};            // the photograph's, over the same cells
        double toneAt = -1.0;               // when they were made
        double lateAt = -1.0;               // a cached window that came in flight: when
        int piecesBefore = 0;               // built while the pointer rested, before the click
        int serial = -1;                    // the controller's FlightSerial
        bool active = false;                // a canvas is waiting to land
        double latDeg = 0.0, lonDeg = 0.0;  // the window's centre
        float spanKm = 0.0f;                // its texture span
        double startedAt = 0.0;
    };
    GlobeLanding landing;
    void UpdateGlobeLanding(const SiteSelectionController& ctl, int w, int h);
    void PrepareGlobeLanding(const SiteSelectionController& ctl, int w);
    bool GlobeLandingDetail(const SiteSelectionController& ctl, int w, int h,
                            LunarGlobeDetail* out);
    void LandGlobeLanding(const SiteSelectionController& ctl);
    void ReleaseGlobeLanding();
    static void LandingTone(GlobeLanding& l, Texture2D picture);
    // A window built elsewhere (a dive's destination, a claim's district),
    // handed to the cache. It was built in pieces, which read their relief
    // over reliefKm round the centre, less than a whole window reads.
    void AdoptTerrainWindow(const LunarPoint& point, float spanKm, RenderTexture2D target,
                            bool reliefPending, double ms, double reliefKm = 0.0);
    void SurveyDrawRegionCard(const RegionIdentity& id, int level, int px, int py, int pw,
                              const char* hoverKey, float psrKm);
    void SurveyDrawLevelCard(int level, const GroundStats& g,
                             const TerrainBuildability* siteB,
                             const PlacementVerdict* verdict, int px, int py, int pw);
    void SurveyDrawHintTooltip();
    void SurveyDrawStrip(const SiteSelectionController& ctl, const SurveyLayout& layout,
                         int w, int h);
    void SurveyDrawGlobeMarkers(std::vector<Colony*>& colonies, const Colony* current,
                                Vector2 pointer, int w, int h, int* hoverIndex);
    void SurveyDrawWindowMarkers(const SurveyCursor& cursor, const SurveyViewport& viewport,
                                 std::vector<Colony*>& colonies, const Colony* current);

    // Shared modular unit UI: chrome used by every unit type
    void DrawModularUnitView(Unit* unit, TimeManager& timeManager);
    void DrawUnitTopBar(Unit* unit, TimeManager& timeManager);
    void DrawUnitBottomBar(Unit* unit);
    void DrawUnitModuleList(Unit* unit);
    void DrawUnitModuleCenter(Unit* unit);
    void DrawUnitControlPanel(Unit* unit);

    // Module-specific center panels (Extraction)
    void DrawProspectingPanel(Unit* unit, int x, int y, int w, int h);
    void DrawExcavationPanel(Unit* unit, int x, int y, int w, int h);
    void DrawBeneficiationPanel(Unit* unit, int x, int y, int w, int h);
    void DrawOperationsPanel(Unit* unit, int x, int y, int w, int h);
    void DrawDirectivesPanel(Unit* unit, int x, int y, int w, int h);

    // Fallback center panel for modules without a bespoke layout yet
    void DrawGenericModulePanel(Unit* unit, int x, int y, int w, int h);

    void DrawUnitResourceOverview(Unit* unit, int x, int y, int w, int h);

    // Styled drawing helpers
    void DrawStyledBar(float x, float y, float w, float h, float value, Color fillColor);
    void DrawWearBar(float x, float y, float w, float h, float wear);
    void DrawTierIndicator(float x, float y, int tier, int maxTier = 3);

    // Helper for drawing styled roads
    void DrawDashedLine(Vector2 start, Vector2 end, float dashLength, float gapLength,
                        float thickness, Color color);

};

#endif // RENDER_MANAGER_H
