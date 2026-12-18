#include "rendermanager.h"
#include "survey_dash.h"
#include "bed_palette.h"
#include "rlgl.h"
#include "web_mouse.h"
#include "display_scale.h"
#include "resource_manager.h"
#include "terrain_synthesis.h"
#include "resource_types.h"
#include "survey_progress_engine.h"
#include "excavation_constants.h"
#include "block_pick.h"
#include "survey_block.h"
#include "survey_layout.h"
#include "survey_chrome.h"
#include "survey_rig.h"
#include "survey_rack.h"
#include "rock_texture.h"
#include <algorithm>
#include <iostream>
#include <cmath>

RenderManager::RenderManager(int screenWidth, int screenHeight)
    : screenWidth(screenWidth),
      screenHeight(screenHeight),
      fontsLoaded(false),
      tilesLoaded(false),
      orbitalAssetsLoaded(false),
      terrainLoaded(false),
      terrainCellX(-1),
      terrainCellY(-1),
      terrainAnchorVersion(0),
      planetMapLoaded(false)
{
    planetMapTexture = {0};
    orbitalNearTexture = {0};
    orbitalFarTexture = {0};
    for (int i = 0; i < 3; i++) terrainLevels[i] = {0};
}


// ---------------------------------------------------------------------------
// Design tokens
// ---------------------------------------------------------------------------
// These live at the TOP of the file on purpose. They were declared beside the
// extraction UI two thirds of the way down, which meant every view above that
// point -- planet, colony, site selection -- physically could not reach them
// and kept whatever colours it was born with. That is a large part of how
// this file came to hold three visual generations at once. A token any view
// might want belongs where any view can see it.
// Design tokens for the extraction UI (dark sci-fi kit)
static const Color EXT_SCREEN_BG     = {5, 7, 14, 255};       // near-black backdrop
static const Color EXT_PANEL_BG      = {10, 15, 28, 255};     // card fill
static const Color EXT_PANEL_BG2     = {14, 21, 38, 255};     // raised fill (buttons, chips)
static const Color EXT_PANEL_BORDER  = {36, 62, 92, 255};     // dim slate-cyan hairline
static const Color EXT_FRAME_ACCENT  = {70, 190, 230, 170};   // corner bracket accents
static const Color EXT_HEADER_COLOR  = {168, 130, 255, 255};  // purple section headers
static const Color EXT_ACCENT_CYAN   = {80, 225, 255, 255};
static const Color EXT_ACCENT_GREEN  = {80, 230, 150, 255};
static const Color EXT_ACCENT_GOLD   = {255, 200, 80, 255};
static const Color EXT_ACCENT_RED    = {235, 70, 70, 255};
static const Color EXT_ACCENT_VIOLET = {170, 110, 255, 255};
static const Color EXT_DIM_TEXT      = {120, 138, 165, 255};

// Inferred needs its own token. EXT_ACCENT_VIOLET {170,110,255} cannot be
// reused -- it is within a few units of EXT_HEADER_COLOR {168,130,255}, so
// section headings and Inferred ground would read as the same thing. The
// muted violet is deliberate: Inferred is the class the eye should settle
// on least.
static const Color EXT_CLASS_INFERRED = {124, 143, 214, 255};
static const Color EXT_TEXT          = {225, 235, 245, 255};

void RenderManager::LoadFonts()
{
    uiFont = LoadFontEx("src/assets/fonts/Exo2-Regular.ttf", 48, nullptr, 0);
    uiHeaderFont = LoadFontEx("src/assets/fonts/Exo2-Bold.ttf", 48, nullptr, 0);

    if (uiFont.glyphCount > 0 && uiHeaderFont.glyphCount > 0)
    {
        SetTextureFilter(uiFont.texture, TEXTURE_FILTER_BILINEAR);
        SetTextureFilter(uiHeaderFont.texture, TEXTURE_FILTER_BILINEAR);
        fontsLoaded = true;
    }
    else
    {
        std::cout << "WARNING: Failed to load UI fonts, falling back to default" << std::endl;
    }
}

RenderManager::~RenderManager() {
    // Unload fonts
    if (fontsLoaded)
    {
        UnloadFont(uiFont);
        UnloadFont(uiHeaderFont);
    }

    // Unload moon surface tiles when done
    UnloadMoonTiles();
    UnloadStrataTextures();

    // Unload cached crystal sample sprites
    for (auto& [path, texture] : crystalTextures)
    {
        UnloadTexture(texture);
    }
    crystalTextures.clear();

    UnloadOrbitalAssets();

    UnloadTerrainLevels();

    if (planetMapLoaded)
    {
        UnloadTexture(planetMapTexture);
    }
}

// --- Crystal sample sprites ------------------------------------------------
// Pre-rendered 3D crystal sprites live in src/assets/sprites/samples/, one
// directory per shape family/template, one file per size x glow variant.
// CrystalVisual encodes exactly those coordinates, plus the element tint.

const Texture2D* RenderManager::GetCrystalTexture(const CrystalVisual& visual)
{
    static const char* familyDirs[4] = {"family_a", "family_b", "family_c", "family_d"};
    static const char* shapeDirs[4][5] = {
        {"a1_cleaved", "a2_shatter", "a3_wedge", "a4_stacked", "a5_corner"},
        {"b1_crystal", "b2_twin", "b3_needle", "b4_tabular", "b5_druzy"},
        {"c1_cobble", "c2_botryoidal", "c3_concretion", "c4_pebble", "c5_split"},
        {"d1_flagstone", "d2_shale", "d3_crossbed", "d4_laminate", "d5_breccia"},
    };

    int family = std::min(std::max(static_cast<int>(visual.shapeFamily), 0), 3);
    int shape = std::min(std::max(visual.templateIndex, 0), 4);
    int size = std::min(std::max(visual.sizeLevel, 1), 4);
    int glow = std::min(std::max(visual.glowLevel, 0), 4);

    std::string path = TextFormat("src/assets/sprites/samples/%s/%s/size_%d_glow_%d.png",
                                  familyDirs[family], shapeDirs[family][shape], size, glow);

    auto it = crystalTextures.find(path);
    if (it != crystalTextures.end()) return &it->second;

    if (!FileExists(path.c_str())) return nullptr;

    Texture2D texture = LoadTexture(path.c_str());
    if (texture.id == 0) return nullptr;

    SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
    auto [inserted, ok] = crystalTextures.emplace(path, texture);
    return &inserted->second;
}

void RenderManager::DrawCrystalSprite(const CrystalVisual& visual, Rectangle dest)
{
    const Texture2D* texture = GetCrystalTexture(visual);
    if (!texture)
    {
        // Fallback: element-colored chip if the sprite set is missing
        Color c = visual.elementColor;
        c.a = 200;
        DrawRectangleRounded(dest, 0.3f, 4, c);
        return;
    }

    // Fit inside dest preserving aspect ratio. The sprites carry generous
    // transparent margins, so overscan slightly to make the crystal fill
    // the slot.
    float scale = std::min(dest.width / texture->width, dest.height / texture->height) * 1.4f;
    float drawW = texture->width * scale;
    float drawH = texture->height * scale;
    Rectangle target = {dest.x + (dest.width - drawW) / 2.0f,
                        dest.y + (dest.height - drawH) / 2.0f, drawW, drawH};

    // Tint toward the dominant element, lifted so dark tints don't kill the
    // sprite's baked-in lighting
    Color tint = visual.elementColor;
    tint.r = static_cast<unsigned char>(tint.r + (255 - tint.r) * 0.5f);
    tint.g = static_cast<unsigned char>(tint.g + (255 - tint.g) * 0.5f);
    tint.b = static_cast<unsigned char>(tint.b + (255 - tint.b) * 0.5f);

    DrawTexturePro(*texture, {0, 0, static_cast<float>(texture->width), static_cast<float>(texture->height)},
                   target, {0, 0}, 0.0f, tint);
}

void RenderManager::BeginDraw() {
    // Any terrain a view asked for last frame is built here, before the
    // frame draws -- see RequestTerrainForCell.
    ServicePendingTerrain();
    pointerClaimed = false;
    BeginDrawing();
    ClearBackground(RAYWHITE);
    DisplayScale_BeginFrame();
}

void RenderManager::EndDraw() {
    RestorePointerIfUnclaimed();
    DisplayScale_EndFrame();
    EndDrawing();
}

void RenderManager::ApplyPointer(int kind)
{
    pointerClaimed = true;
    if (kind == pointerApplied) return;
    if (kind == SDC_HIDDEN) HideCursor();
    else
    {
        ShowCursor();
        SetMouseCursor(kind == SDC_HAND ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT);
    }
    pointerApplied = kind;
}

void RenderManager::RestorePointerIfUnclaimed()
{
    if (!pointerClaimed && pointerApplied != SDC_ARROW) ApplyPointer(SDC_ARROW);
    pointerClaimed = false;
}

void RenderManager::DrawMenuView() {
    Color IVORY = {249,246,231,255};
    int fontSize = 60;
    Texture2D image = LoadTexture("src/assets/Logo.png");

    int textX = DisplayScale_LogicalW()/2 - MeasureText("COLONY", 60)/2;
    int textY = DisplayScale_LogicalH()/3;
    int imageX = textX - image.width + 30;  // Position image 10 pixels to the left of the text
    int imageY = DisplayScale_LogicalH()/2;  // Center the image vertically with the text

    ClearBackground(IVORY);
    DrawTexture(image, imageX, imageY, WHITE);  // Draw the image on the left
    DrawText("COLONY", DisplayScale_LogicalW()/2 - MeasureText("COLONY", 60)/2, DisplayScale_LogicalH()/3, 60, BLACK);
    DrawText("Press ENTER to start", DisplayScale_LogicalW()/2 - MeasureText("Press ENTER to start", 20)/2, DisplayScale_LogicalH()/2, 20, GRAY);
}

void RenderManager::DrawPlanetView(Camera2D camera, Planet* planet, std::vector<Colony*>& colonies,
                                  InputManager& inputManager, TimeManager& timeManager) {
    // Build anything asked for on the previous frame. Doing this here as well
    // as in BeginDraw keeps the mechanism working for callers that drive the
    // view directly -- the preview and viewtest harnesses open their own
    // frames, so a request serviced only in BeginDraw would never be built
    // and they would screenshot the loading notice forever.
    ServicePendingTerrain();

    bool terrainReady = false;

    DisplayScale_BeginMode2D(camera);

    if (planet) {  // Guard against null planet
        ClearBackground(BLACK);

        // The whole moon underneath, so zooming out leaves the
        // playfield and reveals the globe around it.
        DrawPlanetMapLayer(camera);

        // Ground: level 0 of the terrain chain (100 km) spans the whole
        // 20x20 grid, registered on the playfield anchor. This is the
        // same generated ground the sect stands on, seen from 100 km —
        // so zooming in approaches it instead of cutting to tiles.
        // NEVER take the whole view over for a loading state. The previous
        // cut returned early and drew nothing but the notice, so the view's
        // success depended entirely on generation succeeding: any path where
        // the ground failed to arrive left a screen with nothing on it, and
        // no way to tell a stall from a crash. A loading state that can
        // strand the player is worse than the stall it explains.
        //
        // Ask, draw the view either way on fallback ground, and report in a
        // banner rather than instead of everything else.
        terrainReady = RequestTerrainForCell(PLANET_SIZE / 2, PLANET_SIZE / 2);
        if (terrainReady && terrainLoaded && terrainLevels[0].id != 0) {
            DrawWorldTerrainLayer(0,
                Vector2{PLANET_WIDTH / 2.0f, PLANET_HEIGHT / 2.0f},
                (float)PLANET_SIZE);
        } else {
            // Fallback: the legacy 3-tile shuffle.
            if (!tilesLoaded) {
                LoadMoonTiles();
                GenerateTilePattern();
                tilesLoaded = true;
            }
            RenderMoonSurface();
        }
        // The playfield lattice. This was commented out when the generated
        // terrain replaced the tile shuffle, and with it went the only thing
        // on screen saying the 100 km square is divided into places you can
        // put a colony. An empty planet view then drew ground and nothing
        // else: correct, and unplayable -- there was no target to aim at and
        // no sign the view was interactive at all.
        //
        // Thickness is divided by zoom so a line stays about a pixel on
        // screen at any zoom; drawn in world space it would otherwise
        // thicken into bars as you pull out.
        {
            float px = 1.0f / std::max(camera.zoom, 0.0001f);
            Color gridLine = {150, 170, 190, 60};

            for (int i = 0; i <= PLANET_SIZE; i++) {
                float linePos = i * SECT_CORE_RADIUS * 2.0f;
                DrawLineEx({linePos, 0.0f}, {linePos, PLANET_HEIGHT}, px, gridLine);
                DrawLineEx({0.0f, linePos}, {PLANET_WIDTH, linePos}, px, gridLine);
            }

            // The playfield edge, brighter than the lattice: at low zoom the
            // moon map surrounds the square, and without a border the two
            // read as one continuous grey.
            DrawRectangleLinesEx({0.0f, 0.0f, PLANET_WIDTH, PLANET_HEIGHT},
                                 px * 2.0f, Color{190, 210, 230, 130});

            // The cell under the pointer, always -- not only while Ctrl is
            // held. A view that only admits it is interactive once you guess
            // the modifier is a view nobody finds their way into.
            Vector2 hoverWorld = GetScreenToWorld2D(inputManager.GetMousePosition(), camera);
            int hx = static_cast<int>(hoverWorld.x / (SECT_CORE_RADIUS * 2.0f));
            int hy = static_cast<int>(hoverWorld.y / (SECT_CORE_RADIUS * 2.0f));
            if (hx >= 0 && hx < PLANET_SIZE && hy >= 0 && hy < PLANET_SIZE) {
                float cell = SECT_CORE_RADIUS * 2.0f;
                Rectangle r = {hx * cell, hy * cell, cell, cell};
                DrawRectangleRec(r, Color{120, 200, 255, 28});
                DrawRectangleLinesEx(r, px * 2.0f, Color{140, 215, 255, 200});
            }
        }

        // Draw colonies if any
        for (const auto& colony : colonies) {
            colony->Draw(camera);
        }
    }

    // Show the resource map if TAB is held
    if (inputManager.IsInfoKeyPressed()) {
        planet->DrawResourceDebug(camera.zoom);
    }

    DisplayScale_EndMode2D();

    // Show the Cell info if Ctrl+I is held
    if (inputManager.IsInfoKeyPressed()) {
        DrawCellInfo(inputManager.GetMousePosition(), camera, planet, colonies);
    }

    // Draw Add Sect when Left_ctrl pressed
    if (inputManager.IsCommandPressed()) {
        Vector2 mousePos = inputManager.GetMousePosition();
        DrawCellInfo(mousePos, camera, planet, colonies);
        DrawPlusIndicator(mousePos, View::Planet);
    }

    // Draw UI elements including time
    timeManager.Draw(screenWidth, screenHeight);
    DrawText("Planet View", 10, 10, 20, BLACK);
    // With no colony on the map, "Press C for Colony View" is the one
    // instruction on screen and it cannot work: SwitchToColonyView(nullptr)
    // logs "FAILED to switch" and returns. Tell the player the thing that
    // does work instead -- placing the first colony is the only move
    // available here, and it was behind an undocumented modifier.
    if (colonies.empty()) {
        DrawText("Ctrl+click a cell to survey a landing site", 10, 40, 20, DARKBLUE);
    } else {
        DrawText("Press C for Colony View   |   Ctrl+click to survey a new site",
                 10, 40, 20, GRAY);
    }

    // While the ground is building, a banner -- not a takeover. If it came
    // back empty, say so plainly rather than showing a loading state forever:
    // the player is on fallback tiles and is entitled to know.
    if (!terrainReady || terrainFailed) {
        const char* msg = terrainFailed ? "TERRAIN UNAVAILABLE - fallback ground"
                                        : "GENERATING TERRAIN";
        int mw = MeasureText(msg, 18);
        int bx = screenWidth / 2 - mw / 2;
        Color c = terrainFailed ? EXT_ACCENT_RED : EXT_ACCENT_CYAN;
        DrawRectangle(bx - 14, 54, mw + 28, 30, Color{8, 10, 14, 230});
        DrawRectangleLines(bx - 14, 54, mw + 28, 30, c);
        DrawText(msg, bx, 60, 18, c);
    }

    // A labelled state. This view has black-screened twice on the web build
    // for reasons that could not be reproduced off-device, and "black" told
    // us nothing at all. This can be read straight off a screenshot.
    DrawText(TextFormat("terrain: %s  tex=%u",
                        terrainFailed ? "failed" : (terrainReady ? "ready" : "pending"),
                        terrainLevels[0].id),
             10, screenHeight - 62, 14, DARKGRAY);
    DrawText(TextFormat("Zoom: %.2f", camera.zoom), 10, screenHeight - 20, 20, GRAY);
    DrawText("Press Ctrl+I to see map info", 10, DisplayScale_LogicalH() - 40, 20, DARKGRAY);
}

void RenderManager::DrawColonyView(Camera2D camera, Colony* colony, Planet* planet,
                                   std::vector<Colony*>& colonies, InputManager& inputManager,
                                   TimeManager& timeManager, Road* selectedRoad,
                                   bool buildRoadMode, Sect* roadBuildStartSect) {
    ServicePendingTerrain();
    // Start drawing with camera transformation
    DisplayScale_BeginMode2D(camera);

    if (colony) {
        // Ground: level 1 of the chain (25 km) centred on the colony —
        // the same ground as the planet view above and the sect below,
        // one zoom step closer.
        Vector2 colonyCentre = colony->GetSects().empty()
            ? Vector2{PLANET_WIDTH / 2.0f, PLANET_HEIGHT / 2.0f}
            : colony->GetSects()[0]->GetPosition();
        int cgx = std::clamp((int)(colonyCentre.x / (SECT_CORE_RADIUS * 2.0f)),
                             0, PLANET_SIZE - 1);
        int cgy = std::clamp((int)(colonyCentre.y / (SECT_CORE_RADIUS * 2.0f)),
                             0, PLANET_SIZE - 1);
        // Ask, and let the next frame build it -- but draw the view either
        // way, on fallback ground. Same reason as the planet view.
        bool colonyTerrainReady = RequestTerrainForCell(cgx, cgy);
        if (colonyTerrainReady && terrainLoaded && terrainLevels[1].id != 0) {
            // The level is registered on its cell centre, not the sect's
            // arbitrary position, so it lines up with the grid.
            Vector2 cellCentre = {
                (cgx + 0.5f) * SECT_CORE_RADIUS * 2.0f,
                (cgy + 0.5f) * SECT_CORE_RADIUS * 2.0f};
            DrawWorldTerrainLayer(1, cellCentre, 5.0f);
        } else {
            if (!tilesLoaded) {
                LoadMoonTiles();
                GenerateTilePattern();
                tilesLoaded = true;
            }
            RenderMoonSurface();
        }

        // Calculate visible area in world coordinates
        Vector2 topLeft = GetScreenToWorld2D({0, 0}, camera);
        Vector2 bottomRight = GetScreenToWorld2D(
            {static_cast<float>(screenWidth),
             static_cast<float>(screenHeight)},
            camera
        );

        // Calculate grid line positions
        float cellSize = SECT_CORE_RADIUS * 2.0f;
        float planetWidth = PLANET_SIZE * cellSize;  // Total width of planet
        float planetHeight = PLANET_SIZE * cellSize; // Total height of planet
/*
        // Draw vertical grid lines
        int startX = std::max(0, static_cast<int>(topLeft.x / cellSize));
        int endX = std::min(PLANET_SIZE, static_cast<int>(bottomRight.x / cellSize) + 1);

        for (int i = startX; i <= endX; i++) {
            float x = i * cellSize;
            if (x <= planetWidth) {  // Only draw if within planet width
                Vector2 start = {x, 0};
                Vector2 end = {x, planetHeight};
                DrawLineV(start, end, Fade(LIGHTGRAY, 0.5f));
            }
        }

        // Draw horizontal grid lines
        int startY = std::max(0, static_cast<int>(topLeft.y / cellSize));
        int endY = std::min(PLANET_SIZE, static_cast<int>(bottomRight.y / cellSize) + 1);

        for (int i = startY; i <= endY; i++) {
            float y = i * cellSize;
            // Draw horizontal line from 0 to planetWidth (not screen width)
            DrawLineV(
                {0, y},
                {planetWidth, y},
                Fade(LIGHTGRAY, 0.5f)
            );
        }
*/
        // Draw roads between sects (behind sects)
        DrawRoads(colony, selectedRoad);

        // Draw all sects in the current colony
        for (const auto& sect : colony->GetSects()) {
            sect->DrawInColonyView(sect->GetPosition());

            // In build road mode, highlight sects
            if (buildRoadMode) {
                Vector2 sectPos = sect->GetPosition();
                float sectRadius = sect->GetRadius();

                if (sect == roadBuildStartSect) {
                    // Highlight start sect in green
                    DrawCircleLinesV(sectPos, sectRadius + 10.0f, GREEN);
                    DrawCircleLinesV(sectPos, sectRadius + 12.0f, GREEN);
                    DrawText("START", sectPos.x - 20, sectPos.y - sectRadius - 25, 12, GREEN);
                } else {
                    // Highlight other sects as potential targets
                    DrawCircleLinesV(sectPos, sectRadius + 8.0f, ColorAlpha(YELLOW, 0.5f));
                }
            }
        }

        // In build mode with start sect selected, draw line to cursor
        if (buildRoadMode && roadBuildStartSect) {
            Vector2 startPos = roadBuildStartSect->GetPosition();
            Vector2 cursorWorldPos = GetScreenToWorld2D(inputManager.GetMousePosition(), camera);
            DrawLineEx(startPos, cursorWorldPos, 3.0f, ColorAlpha(GREEN, 0.6f));
            DrawCircleV(cursorWorldPos, 8.0f, ColorAlpha(GREEN, 0.6f));
        }

        // Draw transport packets on roads (in front of sects)
        DrawTransportPackets(colony);
    }

    // Show the resource map if TAB is held
    if (inputManager.IsInfoKeyPressed()) {
        planet->DrawResourceDebug(camera.zoom);
    }

    DisplayScale_EndMode2D();

    // Draw road info panel (screen-space, after EndMode2D)
    if (selectedRoad) {
        DrawRoadInfoPanel(selectedRoad, colony);
    }

    // Build road mode indicator (screen-space)
    if (buildRoadMode) {
        // Mode indicator at top center
        const char* modeText = "ROAD BUILD MODE";
        int textWidth = MeasureText(modeText, 24);
        DrawRectangle(screenWidth/2 - textWidth/2 - 10, 5, textWidth + 20, 35, ColorAlpha(GREEN, 0.8f));
        DrawText(modeText, screenWidth/2 - textWidth/2, 10, 24, WHITE);

        // Instructions
        const char* instructions = roadBuildStartSect ?
            "Click another sect to complete road | B to exit" :
            "Click a sect to start | B to exit";
        int instrWidth = MeasureText(instructions, 16);
        DrawText(instructions, screenWidth/2 - instrWidth/2, 45, 16, GREEN);
    }

    // Show the Cell info if Ctrl+I is held
    if (inputManager.IsInfoKeyPressed()) {
        DrawCellInfo(inputManager.GetMousePosition(), camera, planet, colonies);
    }

    if (inputManager.IsCommandPressed()) {
        Vector2 mousePos = inputManager.GetMousePosition();
        DrawCellInfo(mousePos, camera, planet, colonies);
        DrawPlusIndicator(mousePos, View::Colony);

        // Resource preview overlay for sect placement
        if (planet)
        {
            Vector2 worldPos = GetScreenToWorld2D(mousePos, camera);
            float cellSize = SECT_CORE_RADIUS * 2.0f;
            int gx = static_cast<int>(std::floor(worldPos.x / cellSize));
            int gy = static_cast<int>(std::floor(worldPos.y / cellSize));

            if (gx >= 0 && gx < PLANET_SIZE && gy >= 0 && gy < PLANET_SIZE)
            {
                auto survey = planet->GetResourceManager().GetOrbitalSurveyAt(gx, gy);
                auto resources = planet->GetResourceManager().GetResourcesAtGrid(gx, gy);

                // Draw tooltip near cursor
                int tooltipX = static_cast<int>(mousePos.x) + 20;
                int tooltipY = static_cast<int>(mousePos.y) - 120;
                int tooltipW = 200;
                int tooltipH = 140;

                // Clamp to screen
                if (tooltipX + tooltipW > screenWidth) tooltipX = static_cast<int>(mousePos.x) - tooltipW - 20;
                if (tooltipY < 0) tooltipY = static_cast<int>(mousePos.y) + 20;

                DrawRectangle(tooltipX, tooltipY, tooltipW, tooltipH, {20, 20, 40, 220});
                DrawRectangleLines(tooltipX, tooltipY, tooltipW, tooltipH, {100, 100, 200, 200});

                int ty = tooltipY + 5;
                DrawText("ORBITAL SURVEY", tooltipX + 5, ty, 12, {200, 255, 200, 255});
                ty += 16;

                // Show key resources — categories only, no exact values
                const ResourceType rawTypes[] = {
                    ResourceType::Fe, ResourceType::Ti, ResourceType::Si,
                    ResourceType::Al, ResourceType::Ca, ResourceType::H2
                };
                const char* rawNames[] = {"Fe", "Ti", "Si", "Al", "Ca", "H2"};

                for (int i = 0; i < 6; i++)
                {
                    float abundance = 0.0f;
                    for (const auto& [type, val] : resources)
                    {
                        if (type == rawTypes[i])
                        {
                            abundance = val;
                            break;
                        }
                    }

                    const char* level = abundance > 3000.0f ? "HIGH" :
                                        abundance > 500.0f ? "MED" : "LOW";
                    Color levelColor = abundance > 3000.0f ? GREEN :
                                       abundance > 500.0f ? YELLOW : RED;

                    DrawText(TextFormat("%-4s %s", rawNames[i], level),
                             tooltipX + 5, ty, 11, levelColor);
                    ty += 14;
                }

                // Overall site rating
                float totalScore = 0.0f;
                for (const auto& [type, val] : resources)
                {
                    totalScore += val;
                }
                const char* scoreLabel = totalScore > 15000.0f ? "HIGH" :
                                         totalScore > 5000.0f ? "MED" : "LOW";
                Color scoreColor = totalScore > 15000.0f ? GREEN :
                                   totalScore > 5000.0f ? YELLOW : RED;

                DrawText(TextFormat("Overall: %s", scoreLabel),
                         tooltipX + 5, ty, 12, scoreColor);
                ty += 16;
                DrawText("(prospect for detail)", tooltipX + 5, ty, 10, {150, 150, 180, 200});
            }
        }
    }

    // Draw UI elements including time
    timeManager.Draw(screenWidth, screenHeight);
    DrawText("Colony View", 10, 10, 20, BLACK);
    DrawText("Press S for Sect View", 10, 40, 20, GRAY);
    DrawText("Press P for Planet View", 10, 70, 20, GRAY);

    DrawText(TextFormat("Zoom: %.2f", camera.zoom), 10, screenHeight - 20, 20, GRAY);
    DrawText("Press Ctrl+I to see map info", 10, DisplayScale_LogicalH() - 40, 20, DARKGRAY);

    // Draw colony reserve dashboard (left side)
    if (colony)
    {
        const auto& reserves = colony->GetStrategicReserves();
        const auto& resCap = colony->GetReserveCapacity();
        const auto& resources = GetResourceDescriptors();

        int dashX = 10;
        int dashY = 110;
        int dashW = 240;

        DrawRectangle(dashX, dashY, dashW, 20, Color{30, 30, 40, 220});
        DrawText("COLONY RESERVES", dashX + 5, dashY + 3, 14, WHITE);
        dashY += 22;

        for (const auto& res : resources)
        {
            if (res.category != ResourceCategory::SINGULAR) continue;

            auto sIt = reserves.find(res.type);
            auto cIt = resCap.find(res.type);
            float stored = (sIt != reserves.end()) ? sIt->second : 0.0f;
            float cap = (cIt != resCap.end()) ? cIt->second : 0.0f;

            if (cap <= 0.0f && stored <= 0.0f) continue;

            float fill = cap > 0.0f ? stored / cap : 0.0f;
            Color barColor;
            if (fill > 0.9f) barColor = Color{255, 100, 100, 255};
            else if (fill > 0.7f) barColor = YELLOW;
            else barColor = Color{80, 180, 220, 255};

            DrawText(res.name, dashX + 5, dashY + 1, 11, LIGHTGRAY);
            float barX = (float)(dashX + 80);
            float barW = (float)(dashW - 80 - 5);
            DrawRectangle((int)barX, dashY, (int)barW, 14, Color{40, 40, 60, 200});
            DrawRectangle((int)barX, dashY, (int)(barW * fill), 14, barColor);
            DrawText(TextFormat("%.0f/%.0f", stored, cap), (int)barX + 3, dashY + 1, 11, WHITE);

            dashY += 16;
        }
    }

    // Draw colony reserve upgrade panel (bottom-right)
    if (colony)
    {
        int panelW = 280;
        int panelH = 100;
        int panelX = screenWidth - panelW - 10;
        int panelY = screenHeight - panelH - 10;

        DrawRectangle(panelX, panelY, panelW, panelH, Color{30, 30, 40, 220});
        DrawRectangleLines(panelX, panelY, panelW, panelH, Color{80, 80, 100, 255});

        int level = colony->GetReserveLevel();
        float currentCap = COLONY_BASE_RESERVES * STORAGE_LEVEL_MULTIPLIERS[level];
        DrawText(TextFormat("Reserves Lv.%d (%.0f)", level, currentCap),
                 panelX + 10, panelY + 10, 16, WHITE);

        if (level < MAX_STORAGE_LEVEL)
        {
            int next = level + 1;
            float nextCap = COLONY_BASE_RESERVES * STORAGE_LEVEL_MULTIPLIERS[next];
            DrawText(TextFormat("Next: %.0f  Cost: Fe %.0f Si %.0f E %.0f",
                     nextCap, COLONY_UPGRADE_COST_FE[next],
                     COLONY_UPGRADE_COST_SI[next], COLONY_UPGRADE_COST_ENERGY[next]),
                     panelX + 10, panelY + 32, 12, LIGHTGRAY);

            Rectangle btnRect = {(float)(panelX + 10), (float)(panelY + 55), 120.0f, 30.0f};
            bool canUpgrade = colony->CanUpgradeReserves();
            Color btnColor = canUpgrade ? Color{60, 140, 60, 255} : Color{80, 80, 80, 255};
            Color btnTextColor = canUpgrade ? WHITE : GRAY;

            DrawRectangleRec(btnRect, btnColor);
            DrawRectangleLinesEx(btnRect, 1.0f, canUpgrade ? GREEN : DARKGRAY);
            DrawText("UPGRADE", (int)btnRect.x + 20, (int)btnRect.y + 8, 14, btnTextColor);

            if (canUpgrade && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            {
                Vector2 mouse = ColonyGetMousePosition();
                if (CheckCollisionPointRec(mouse, btnRect))
                {
                    colony->UpgradeReserves();
                }
            }
        }
        else
        {
            DrawText("MAX LEVEL", panelX + 10, panelY + 55, 16, Color{100, 200, 100, 255});
        }
    }
}

// ---------------------------------------------------------------------------
// Full-planet map
//
// The 20x20 grid covers 100 km of real moon centred on the playfield
// anchor. Extending that same projection across the whole globe gives
// the planet view something to zoom out INTO: one world space holding
// both the playfield and the entire moon, aligned exactly where they
// meet, so zooming out never cuts to a different scene.
//
// Longitude uses the anchor's cos(lat) scale, which is what makes the
// playfield land on the grid exactly. The cost is that the far side of
// the globe is squashed horizontally by that same factor — acceptable
// while the map is context rather than a place you operate.
// ---------------------------------------------------------------------------

static float PlanetUnitsPerDegLat()
{
    double latSpanDeg = (PLANET_SIZE * TERRAIN_CELL_KM) / MOON_KM_PER_DEG;
    return (float)(PLANET_HEIGHT / latSpanDeg);
}

static float PlanetUnitsPerDegLon()
{
    double alat, alon;
    GetTerrainAnchor(&alat, &alon);
    (void)alon;
    return PlanetUnitsPerDegLat()
           * (float)std::max(0.2, std::cos(alat * DEG2RAD));
}

// World rect the whole moon occupies (lon -180..180, lat +90..-90).
static Rectangle PlanetMapWorldRect()
{
    double alat, alon;
    GetTerrainAnchor(&alat, &alon);
    float updLat = PlanetUnitsPerDegLat();
    float updLon = PlanetUnitsPerDegLon();
    float originX = PLANET_WIDTH * 0.5f - (float)(alon + 180.0) * updLon;
    float originY = PLANET_HEIGHT * 0.5f - (float)(90.0 - alat) * updLat;
    return Rectangle{originX, originY, 360.0f * updLon, 180.0f * updLat};
}

void RenderManager::LoadPlanetMap()
{
    if (planetMapLoaded) return;
    Image img = LoadImage("src/assets/planet/wac_global.jpg");
    if (img.data == nullptr)
    {
        planetMapLoaded = true;       // don't retry every frame
        return;
    }
    // 8K is far more than this view needs and costs VRAM; half of one
    // screen width per 180 degrees is plenty at full zoom-out.
    ImageResize(&img, 2048, 1024);
    planetMapTexture = LoadTextureFromImage(img);
    SetTextureFilter(planetMapTexture, TEXTURE_FILTER_BILINEAR);
    UnloadImage(img);
    planetMapLoaded = true;
}

void RenderManager::DrawPlanetMapLayer(Camera2D camera)
{
    LoadPlanetMap();
    if (planetMapTexture.id == 0) return;

    Rectangle dst = PlanetMapWorldRect();
    Rectangle src = {0, 0, (float)planetMapTexture.width,
                     (float)planetMapTexture.height};
    DrawTexturePro(planetMapTexture, src, dst, Vector2{0, 0}, 0.0f, WHITE);

    // Once the playfield is small on screen, mark it so it stays findable.
    float playfieldPx = PLANET_WIDTH * camera.zoom;
    if (playfieldPx < 220.0f)
    {
        Color gold = Color{255, 200, 100, 255};
        float pad = 6.0f / std::max(camera.zoom, 0.0001f);
        DrawRectangleLinesEx(
            Rectangle{-pad, -pad, PLANET_WIDTH + pad * 2,
                      PLANET_HEIGHT + pad * 2},
            2.0f / std::max(camera.zoom, 0.0001f), gold);
    }
}

void RenderManager::UnloadTerrainLevels()
{
    if (!terrainLoaded) return;
    for (int i = 0; i < 3; i++)
    {
        if (terrainLevels[i].id != 0) UnloadTexture(terrainLevels[i]);
        terrainLevels[i] = {0};
    }
    terrainLoaded = false;
}

// Generate (and cache) the whole 100 / 25 / 5 km chain registered on a
// grid cell. Regenerates when the cell changes or the playfield anchor
// moves (the player picking a new region from orbit).
bool RenderManager::TerrainReadyFor(int gx, int gy) const
{
    return terrainLoaded && gx == terrainCellX && gy == terrainCellY
        && GetTerrainAnchorVersion() == terrainAnchorVersion;
}

// Ask for a cell's ground. Returns true if it is already there to draw.
// Otherwise the request is queued and serviced at the top of the next
// frame, so the caller gets one frame in which to say what is happening.
bool RenderManager::RequestTerrainForCell(int gx, int gy)
{
    if (TerrainReadyFor(gx, gy)) return true;
    terrainRequestPending = true;
    terrainRequestX = gx;
    terrainRequestY = gy;
    return false;
}

// Runs from BeginDraw, before anything draws: the notice that prompted this
// request was presented at the end of the previous frame, so the stall now
// happens with an explanation already on screen.
void RenderManager::ServicePendingTerrain()
{
    if (!terrainRequestPending) return;
    terrainRequestPending = false;
    EnsureTerrainForCell(terrainRequestX, terrainRequestY);
}

void RenderManager::DrawTerrainLoadingNotice()
{
    int w = DisplayScale_LogicalW();
    int h = DisplayScale_LogicalH();
    DrawRectangle(0, 0, w, h, Color{8, 10, 14, 255});

    const char* title = "GENERATING TERRAIN";
    const char* sub = "amplifying the LROC mosaic for this location";
    int tw = MeasureText(title, 28);
    int sw = MeasureText(sub, 16);
    DrawText(title, w / 2 - tw / 2, h / 2 - 26, 28, Color{150, 200, 240, 255});
    DrawText(sub, w / 2 - sw / 2, h / 2 + 12, 16, Color{120, 140, 165, 255});
}

void RenderManager::EnsureTerrainForCell(int gx, int gy)
{
    unsigned int anchorVersion = GetTerrainAnchorVersion();
    if (terrainLoaded && gx == terrainCellX && gy == terrainCellY
        && anchorVersion == terrainAnchorVersion)
    {
        return;
    }

    UnloadTerrainLevels();

    double lat, lon;
    TerrainGridCellToLatLon(gx, gy, &lat, &lon);
    // The cell we generate for is occupied, so work its ground over.
    TerrainSiteDisturbance site;
    site.enabled = true;
    Image levels[3] = {};
    GenerateTerrainChain(lat, lon, 512, levels, &site);
    for (int i = 0; i < 3; i++)
    {
        terrainLevels[i] = LoadTextureFromImage(levels[i]);
        SetTextureFilter(terrainLevels[i], TEXTURE_FILTER_BILINEAR);
        UnloadImage(levels[i]);
    }
    terrainLoaded = true;
    terrainCellX = gx;
    terrainCellY = gy;
    terrainAnchorVersion = anchorVersion;

    // If the chain came back with nothing usable -- the mosaic failed to
    // load, the device refused the textures -- latch it. Without this the
    // view asks again every frame, pays the whole cost every frame, and shows
    // a loading state that can never finish.
    terrainFailed = (terrainLevels[0].id == 0);
}

// Draw a chain level as world-space ground. Called inside BeginMode2D,
// so it pans and zooms with the camera exactly like the entities on it.
void RenderManager::DrawWorldTerrainLayer(int level, Vector2 centre,
                                          float spanCells)
{
    if (!terrainLoaded || level < 0 || level > 2) return;
    if (terrainLevels[level].id == 0) return;

    float cellUnits = SECT_CORE_RADIUS * 2.0f;      // 100 units = 5 km
    float span = spanCells * cellUnits;
    Rectangle src = {0, 0, (float)terrainLevels[level].width,
                     (float)terrainLevels[level].height};
    Rectangle dst = {centre.x - span / 2.0f, centre.y - span / 2.0f,
                     span, span};
    DrawTexturePro(terrainLevels[level], src, dst, Vector2{0, 0}, 0.0f,
                   WHITE);
}

void RenderManager::DrawSectTerrainBackground(Sect* sect)
{
    if (!sect) return;

    Vector2 pos = sect->GetPosition();
    int gx = std::clamp((int)(pos.x / (SECT_CORE_RADIUS * 2.0f)), 0,
                        PLANET_SIZE - 1);
    int gy = std::clamp((int)(pos.y / (SECT_CORE_RADIUS * 2.0f)), 0,
                        PLANET_SIZE - 1);
    // This one already tolerates having no ground -- the sect draws over it
    // either way -- so it just asks and skips this frame.
    if (!RequestTerrainForCell(gx, gy)) return;
    if (!terrainLoaded || terrainLevels[2].id == 0) return;

    // Sect view is screen-space: the 5 km cell fills the screen.
    float scale = std::max(screenWidth / (float)terrainLevels[2].width,
                           screenHeight / (float)terrainLevels[2].height);
    float drawW = terrainLevels[2].width * scale;
    float drawH = terrainLevels[2].height * scale;
    Rectangle src = {0, 0, (float)terrainLevels[2].width,
                     (float)terrainLevels[2].height};
    Rectangle dst = {(screenWidth - drawW) / 2.0f,
                     (screenHeight - drawH) / 2.0f, drawW, drawH};
    DrawTexturePro(terrainLevels[2], src, dst, Vector2{0, 0}, 0.0f, WHITE);
}

void RenderManager::DrawSectView(Sect* sect, TimeManager& timeManager) {
    DrawSectTerrainBackground(sect);
    if (sect) {
        sect->DrawInSectView(Vector2{screenWidth/2.0f, screenHeight/2.0f});
    }

    // Draw UI elements including time
    timeManager.Draw(screenWidth, screenHeight);
    DrawText("Sect View", 10, 10, 20, RAYWHITE);
    DrawText("Press U for Unit View", 10, 40, 20, LIGHTGRAY);
    DrawText("Press C for Colony View", 10, 70, 20, LIGHTGRAY);

    // Draw sect resource dashboard (left side)
    if (sect)
    {
        const auto& storage = sect->GetResourceStorage();
        const auto& capacity = sect->GetStorageCapacity();
        const auto& resources = GetResourceDescriptors();

        int dashX = 10;
        int dashY = 110;
        int dashW = 220;

        DrawRectangle(dashX, dashY, dashW, 20, Color{30, 30, 40, 220});
        DrawText("RESOURCES", dashX + 5, dashY + 3, 14, WHITE);
        dashY += 22;

        for (const auto& res : resources)
        {
            if (res.category != ResourceCategory::SINGULAR) continue;

            auto sIt = storage.find(res.type);
            auto cIt = capacity.find(res.type);
            float stored = (sIt != storage.end()) ? sIt->second : 0.0f;
            float cap = (cIt != capacity.end()) ? cIt->second : 0.0f;

            if (cap <= 0.0f && stored <= 0.0f) continue;

            float fill = cap > 0.0f ? stored / cap : 0.0f;
            Color barColor;
            if (fill > 0.9f) barColor = Color{255, 100, 100, 255};
            else if (fill > 0.7f) barColor = YELLOW;
            else barColor = Color{80, 180, 220, 255};

            DrawText(res.name, dashX + 5, dashY + 1, 11, LIGHTGRAY);
            float barX = (float)(dashX + 70);
            float barW = (float)(dashW - 70 - 5);
            DrawRectangle((int)barX, dashY, (int)barW, 14, Color{40, 40, 60, 200});
            DrawRectangle((int)barX, dashY, (int)(barW * fill), 14, barColor);
            DrawText(TextFormat("%.0f", stored), (int)barX + 3, dashY + 1, 11, WHITE);

            dashY += 16;
        }
    }

    // Draw storage upgrade panel (bottom-right)
    if (sect)
    {
        int panelW = 250;
        int panelH = 100;
        int panelX = screenWidth - panelW - 10;
        int panelY = screenHeight - panelH - 10;

        DrawRectangle(panelX, panelY, panelW, panelH, Color{30, 30, 40, 220});
        DrawRectangleLines(panelX, panelY, panelW, panelH, Color{80, 80, 100, 255});

        int level = sect->GetStorageLevel();
        float currentCap = SECT_BASE_STORAGE * STORAGE_LEVEL_MULTIPLIERS[level];
        DrawText(TextFormat("Storage Lv.%d (%.0f)", level, currentCap),
                 panelX + 10, panelY + 10, 16, WHITE);

        if (level < MAX_STORAGE_LEVEL)
        {
            int next = level + 1;
            float nextCap = SECT_BASE_STORAGE * STORAGE_LEVEL_MULTIPLIERS[next];
            DrawText(TextFormat("Next: %.0f  Cost: Fe %.0f Si %.0f E %.0f",
                     nextCap, SECT_UPGRADE_COST_FE[next],
                     SECT_UPGRADE_COST_SI[next], SECT_UPGRADE_COST_ENERGY[next]),
                     panelX + 10, panelY + 32, 12, LIGHTGRAY);

            // Upgrade button
            Rectangle btnRect = {(float)(panelX + 10), (float)(panelY + 55), 120.0f, 30.0f};
            bool canUpgrade = sect->CanUpgradeStorage();
            Color btnColor = canUpgrade ? Color{60, 140, 60, 255} : Color{80, 80, 80, 255};
            Color btnTextColor = canUpgrade ? WHITE : GRAY;

            DrawRectangleRec(btnRect, btnColor);
            DrawRectangleLinesEx(btnRect, 1.0f, canUpgrade ? GREEN : DARKGRAY);
            DrawText("UPGRADE", (int)btnRect.x + 20, (int)btnRect.y + 8, 14, btnTextColor);

            // Check click
            if (canUpgrade && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            {
                Vector2 mouse = ColonyGetMousePosition();
                if (CheckCollisionPointRec(mouse, btnRect))
                {
                    sect->UpgradeStorage();
                }
            }
        }
        else
        {
            DrawText("MAX LEVEL", panelX + 10, panelY + 55, 16, Color{100, 200, 100, 255});
        }
    }
}

void RenderManager::DrawUnitView(Unit* unit, TimeManager& timeManager) {
    if (!unit) return;

    // Every unit type shares the dark-themed modular chrome. Modules without a
    // bespoke centre panel fall back to DrawGenericModulePanel.
    pointerClaimed = false;
    DrawModularUnitView(unit, timeManager);
    // The harnesses draw this view without BeginDraw/EndDraw, so the pointer
    // is settled here as well: another module tab must not inherit the hand.
    RestorePointerIfUnclaimed();
    pointerClaimed = true;
}

void RenderManager::DrawCellInfo(Vector2 mousePosition, Camera2D camera, Planet* planet, std::vector<Colony*>& colonies) {
    // Convert screen coordinates to world coordinates
    Vector2 worldPos = GetScreenToWorld2D(mousePosition, camera);

    // Get grid coordinates
    int gridX = static_cast<int>(worldPos.x / (SECT_CORE_RADIUS * 2));
    int gridY = static_cast<int>(worldPos.y / (SECT_CORE_RADIUS * 2));

    // Check if position is within planet bounds
    if (gridX < 0 || gridX >= PLANET_SIZE || gridY < 0 || gridY >= PLANET_SIZE) {
        return;
    }

    // Get resource information
    Vector2 gridWorldPos = {
        static_cast<float>(gridX) * SECT_CORE_RADIUS * 2,
        static_cast<float>(gridY) * SECT_CORE_RADIUS * 2
    };
    auto resources = planet->GetResourceInfo(gridWorldPos);

    // Build info text
    std::vector<std::string> infoLines;

    // Add coordinates
    infoLines.push_back(TextFormat("Grid: %d, %d", gridX, gridY));

    // Add resources
    if (!resources.empty()) {
        infoLines.push_back("Resources:");
        for (const auto& [type, abundance] : resources) {
            std::string resourceName = ResourceUtils::GetResourceName(type);
            int kiloTonnes = static_cast<int>(abundance * 100);
            infoLines.push_back(TextFormat("  %s: %d kilo Tonnes", resourceName.c_str(), kiloTonnes));
        }
    } else {
        infoLines.push_back("No resources");
    }

    // Check jurisdiction
    std::string jurisdiction = "Unclaimed";
    for (const auto& colony : colonies) {
        Vector2 colonyCenter = colony->GetCentroid();
        float colonyRadius = colony->GetRadius();
        if (CheckCollisionPointCircle(gridWorldPos, colonyCenter, colonyRadius)) {
            jurisdiction = "Colony Territory";
            break;
        }
    }
    infoLines.push_back(TextFormat("Status: %s", jurisdiction.c_str()));

    // Calculate popup dimensions
    int padding = 10;
    int lineHeight = 20;
    int maxWidth = 0;
    for (const auto& line : infoLines) {
        int width = MeasureText(line.c_str(), lineHeight);
        maxWidth = std::max(maxWidth, width);
    }
    int boxWidth = maxWidth + (padding * 2);
    int boxHeight = (lineHeight * infoLines.size()) + (padding * 2);

    // Adjust popup position to stay within screen bounds
    int screenWidth = DisplayScale_LogicalW();
    int screenHeight = DisplayScale_LogicalH();
    Vector2 popupPos = mousePosition;
    popupPos.x += 20; // Offset from cursor
    popupPos.y += 20;

    // Ensure popup stays within screen bounds
    if (popupPos.x + boxWidth > screenWidth) {
        popupPos.x = screenWidth - boxWidth;
    }
    if (popupPos.y + boxHeight > screenHeight) {
        popupPos.y = screenHeight - boxHeight;
    }

    // Draw popup background
    DrawRectangle(popupPos.x, popupPos.y, boxWidth, boxHeight, ColorAlpha(BLACK, 0.8f));
    DrawRectangleLines(popupPos.x, popupPos.y, boxWidth, boxHeight, WHITE);

    // Draw text
    for (size_t i = 0; i < infoLines.size(); i++) {
        DrawText(
            infoLines[i].c_str(),
            popupPos.x + padding,
            popupPos.y + padding + (i * lineHeight),
            lineHeight,
            WHITE
        );
    }
}

void RenderManager::DrawPlusIndicator(Vector2 mousePos, View currentView) {
    // Draw the + symbol
    const int crossSize = 20;  // Size of the plus symbol
    const int lineThickness = 2;  // Thickness of the lines
    Color plusColor = BLACK;

    // Draw vertical line of the +
    DrawRectangle(
        mousePos.x - lineThickness/2,
        mousePos.y - crossSize/2,
        lineThickness,
        crossSize,
        plusColor
    );

    // Draw horizontal line of the +
    DrawRectangle(
        mousePos.x - crossSize/2,
        mousePos.y - lineThickness/2,
        crossSize,
        lineThickness,
        plusColor
    );

    // Draw the text "add a new sect/colony" with transparency
    const int fontSize = 20;
    const int textPadding = 5;  // Padding between plus and text
    Color textColor = BLACK;
    textColor.a = 128;  // 50% transparency

    const char* text;

    if (currentView == View::Planet) {
        text = "DOUBLE-CLICK to add a new colony";
    } else if (currentView == View::Colony) {
        text = "DOUBLE-CLICK to add a new sect";
    } else {
        text = "";
    }

    // Calculate text dimensions
    int textWidth = MeasureText(text, fontSize);
    int textHeight = fontSize;

    // Position text above the plus symbol
    int textX = mousePos.x - textWidth/2;
    int textY = mousePos.y - crossSize/2 - textHeight - textPadding;

    DrawText(text, textX, textY, fontSize, textColor);
}

// Function to load the moon surface tiles
void RenderManager::LoadMoonTiles() {
    const char* tileFiles[3] = {
        "src/assets/moonsurface_tile1.png",
        "src/assets/moonsurface_tile2.png",
        "src/assets/moonsurface_tile3.png"
    };

    for (int i = 0; i < 3; i++) {
        moonTiles[i] = LoadTexture(tileFiles[i]);

        if (moonTiles[i].id == 0) {
            std::cout << "ERROR: Failed to load tile texture: " << tileFiles[i] << std::endl;
        } else {
            std::cout << "Loaded tile texture: " << tileFiles[i] << std::endl;
        }
    }
}

// The strata textures: four procedural rocks, built once. Power-of-two and
// REPEAT-wrapped, because the strip tiles them down a band of any height and
// WebGL only repeats POT textures (a clamped tile shows its edges at once).
void RenderManager::LoadStrataTextures() {
    for (int L = 0; L < 4; L++) {
        std::vector<unsigned char> px = RockTexture::Generate(L, RockTexture::SIZE);
        Image img = { px.data(), RockTexture::SIZE, RockTexture::SIZE, 1,
                      PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
        strataTex[L] = LoadTextureFromImage(img);
        if (strataTex[L].id != 0) {
            SetTextureFilter(strataTex[L], TEXTURE_FILTER_BILINEAR);
            SetTextureWrap(strataTex[L], TEXTURE_WRAP_REPEAT);
        }
    }
    strataLoaded = true;
}

void RenderManager::UnloadStrataTextures() {
    for (int L = 0; L < 4; L++) {
        if (strataTex[L].id != 0) {
            UnloadTexture(strataTex[L]);
            strataTex[L].id = 0;
        }
    }
    strataLoaded = false;
}

// Function to generate random tile pattern for the planet surface
void RenderManager::GenerateTilePattern() {
    // Calculate total number of tiles needed
    int tilesX = (PLANET_WIDTH / 100) + 2;  // Add extra for coverage
    int tilesY = (PLANET_HEIGHT / 100) + 2;
    int totalTiles = tilesX * tilesY;

    tilePattern.clear();
    tilePattern.reserve(totalTiles);

    // Use a fixed seed for consistent pattern
    SetRandomSeed(12345);

    // Generate random tile indices (0-2)
    for (int i = 0; i < totalTiles; i++) {
        tilePattern.push_back(GetRandomValue(0, 2));
    }
}

// Function to render the tiled moon surface
void RenderManager::RenderMoonSurface() {
    // Safety check before rendering
    if (!tilesLoaded || moonTiles[0].id == 0) {
        return;
    }

    // Get tile size (assuming all tiles are same size)
    int tileWidth = moonTiles[0].width;
    int tileHeight = moonTiles[0].height;

    // Calculate how many tiles we need
    int tilesX = (PLANET_WIDTH / tileWidth) + 2;
    int tilesY = (PLANET_HEIGHT / tileHeight) + 2;

    // Draw tiles across the planet surface
    int patternIndex = 0;
    for (int y = -1; y < tilesY; y++) {
        for (int x = -1; x < tilesX; x++) {
            // Get which tile to use from pattern
            int tileIndex = tilePattern[patternIndex % tilePattern.size()];
            patternIndex++;

            // Calculate position
            Vector2 position = {
                static_cast<float>(x * tileWidth),
                static_cast<float>(y * tileHeight)
            };

            // Draw the tile
            DrawTextureV(moonTiles[tileIndex], position, WHITE);
        }
    }
}

// Function to unload moon surface tiles
void RenderManager::UnloadMoonTiles() {
    for (int i = 0; i < 3; i++) {
        if (moonTiles[i].id != 0) {
            UnloadTexture(moonTiles[i]);
            moonTiles[i].id = 0;
        }
    }
    tilesLoaded = false;
}


// Transport visualization functions

void RenderManager::DrawDashedLine(Vector2 start, Vector2 end, float dashLength, float gapLength,
                                   float thickness, Color color) {
    float dx = end.x - start.x;
    float dy = end.y - start.y;
    float distance = sqrtf(dx*dx + dy*dy);

    if (distance < 0.001f) return;

    // Normalize direction
    float nx = dx / distance;
    float ny = dy / distance;

    float currentPos = 0.0f;
    bool drawing = true;

    while (currentPos < distance) {
        float segmentLength = drawing ? dashLength : gapLength;
        float endPos = std::min(currentPos + segmentLength, distance);

        if (drawing) {
            Vector2 segStart = {
                start.x + nx * currentPos,
                start.y + ny * currentPos
            };
            Vector2 segEnd = {
                start.x + nx * endPos,
                start.y + ny * endPos
            };
            DrawLineEx(segStart, segEnd, thickness, color);
        }

        currentPos = endPos;
        drawing = !drawing;
    }
}

void RenderManager::DrawRoads(Colony* colony, Road* selectedRoad) {
    if (!colony) return;

    const auto& roads = colony->GetRoads();

    for (const auto& road : roads) {
        if (!road.sectA || !road.sectB || !road.isConstructed) continue;

        Vector2 posA = road.sectA->GetPosition();
        Vector2 posB = road.sectB->GetPosition();

        // Check if this road is selected
        bool isSelected = (selectedRoad != nullptr &&
                          selectedRoad->sectA == road.sectA &&
                          selectedRoad->sectB == road.sectB);

        // Choose color based on transport mode
        Color roadColor;
        switch (road.mode) {
            case TransportMode::AUTO_BALANCE:
                roadColor = ColorAlpha(BLUE, 0.7f);
                break;
            case TransportMode::MANUAL:
                roadColor = ColorAlpha(YELLOW, 0.7f);
                break;
            case TransportMode::DEFICIT_TRIGGERED:
                roadColor = ColorAlpha(ORANGE, 0.7f);
                break;
            default:
                roadColor = ColorAlpha(GRAY, 0.7f);
        }

        // If selected, draw highlight first (thicker white line behind)
        if (isSelected) {
            DrawDashedLine(posA, posB, 15.0f, 8.0f, 8.0f, WHITE);  // Thicker white background
            DrawCircleV(posA, 10.0f, WHITE);
            DrawCircleV(posB, 10.0f, WHITE);
        }

        // Draw dashed road
        float thickness = isSelected ? 5.0f : 3.0f;  // Thicker if selected
        DrawDashedLine(posA, posB, 15.0f, 8.0f, thickness, roadColor);

        // Draw small indicators at road endpoints
        float endpointRadius = isSelected ? 8.0f : 5.0f;
        DrawCircleV(posA, endpointRadius, roadColor);
        DrawCircleV(posB, endpointRadius, roadColor);

        // Draw selection indicator text at midpoint
        if (isSelected) {
            Vector2 midpoint = {(posA.x + posB.x) / 2.0f, (posA.y + posB.y) / 2.0f - 20.0f};
            DrawText("SELECTED", midpoint.x - 30, midpoint.y, 12, WHITE);
        }
    }
}

void RenderManager::DrawTransportPackets(Colony* colony) {
    if (!colony) return;

    const auto& jobs = colony->GetTransportJobs();

    for (const auto& job : jobs) {
        if (job.status != TransportStatus::IN_TRANSIT) continue;

        Vector2 packetPos = job.GetCurrentPosition();

        // Get resource color for packet
        Color packetColor = ResourceUtils::GetResourceColor(job.resourceType);

        // Draw the packet as a colored circle with a ring
        float packetRadius = 8.0f;
        DrawCircleV(packetPos, packetRadius, packetColor);
        DrawCircleLinesV(packetPos, packetRadius + 2.0f, WHITE);

        // Draw small progress indicator
        float progressWidth = 20.0f;
        float progressHeight = 4.0f;
        Vector2 progressPos = {packetPos.x - progressWidth/2.0f, packetPos.y - packetRadius - 8.0f};
        DrawRectangle(progressPos.x, progressPos.y, progressWidth, progressHeight, DARKGRAY);
        DrawRectangle(progressPos.x, progressPos.y, progressWidth * job.progress, progressHeight, GREEN);
    }
}

void RenderManager::DrawRoadInfoPanel(Road* selectedRoad, Colony* colony) {
    if (!selectedRoad || !colony) return;

    // Panel dimensions and position (top-right corner)
    int panelWidth = 250;
    int panelHeight = 150;
    int panelX = screenWidth - panelWidth - 10;
    int panelY = 100;
    int padding = 10;
    int lineHeight = 20;

    // Draw panel background
    DrawRectangle(panelX, panelY, panelWidth, panelHeight, ColorAlpha(BLACK, 0.8f));
    DrawRectangleLines(panelX, panelY, panelWidth, panelHeight, WHITE);

    // Panel title
    DrawText("SELECTED ROAD", panelX + padding, panelY + padding, 16, WHITE);

    int y = panelY + padding + lineHeight + 5;

    // Transport mode
    const char* modeStr;
    Color modeColor;
    switch (selectedRoad->mode) {
        case TransportMode::AUTO_BALANCE:
            modeStr = "AUTO_BALANCE";
            modeColor = BLUE;
            break;
        case TransportMode::MANUAL:
            modeStr = "MANUAL";
            modeColor = YELLOW;
            break;
        case TransportMode::DEFICIT_TRIGGERED:
            modeStr = "DEFICIT_TRIGGERED";
            modeColor = ORANGE;
            break;
        default:
            modeStr = "UNKNOWN";
            modeColor = GRAY;
    }
    DrawText(TextFormat("Mode: %s", modeStr), panelX + padding, y, 14, modeColor);
    y += lineHeight;

    // Road length and travel time
    DrawText(TextFormat("Length: %.1f units", selectedRoad->length), panelX + padding, y, 14, LIGHTGRAY);
    y += lineHeight;

    DrawText(TextFormat("Travel Time: %.1f sec", selectedRoad->travelTime), panelX + padding, y, 14, LIGHTGRAY);
    y += lineHeight;

    // Count active jobs on this road
    int activeJobs = 0;
    const auto& jobs = colony->GetTransportJobs();
    for (const auto& job : jobs) {
        if (job.road == selectedRoad && job.status == TransportStatus::IN_TRANSIT) {
            activeJobs++;
        }
    }
    DrawText(TextFormat("Active Jobs: %d", activeJobs), panelX + padding, y, 14, GREEN);
    y += lineHeight;

    // Controls hint
    DrawText("Press T to cycle mode", panelX + padding, y, 12, DARKGRAY);
}

// ============================================================================
// SITE SELECTION VIEW
// ============================================================================


// ============================================================================
// EXTRACTION UNIT UI
// ============================================================================

// (Design tokens moved to the top of this file -- see the note there.)

// One colour key for the three named classes, used identically by the grid,
// the readout and the resource ring. Green is minable now, violet is not.
static Color ExtClassColor(ResourceClass cls)
{
    switch (cls)
    {
        case ResourceClass::MEASURED:  return EXT_ACCENT_GREEN;
        case ResourceClass::INDICATED: return EXT_ACCENT_GOLD;
        case ResourceClass::INFERRED:  return EXT_CLASS_INFERRED;
        default:                       return EXT_DIM_TEXT;
    }
}

// Layout constants
static const int EXT_TOP_BAR_H    = 56;
static const int EXT_BOTTOM_BAR_H = 118;   // status segments bar + message bar
static const int EXT_LEFT_PANEL_W  = 280;
static const int EXT_RIGHT_PANEL_W = 300;
static const int EXT_GAP           = 8;    // margin around floating cards

// The extraction view's type scale. It lived only inside RenderManager::FS,
// which the free-standing block-model helpers cannot call -- so their labels
// were the one text in the panel drawn at its raw base size, and the level
// name came out at 8 px against everything else's 10-18. Same number, one
// home, reachable from both.
static constexpr float EXT_FONT_SCALE = 1.30f;
static float ExtFS(float baseSize) { return baseSize * EXT_FONT_SCALE; }

float RenderManager::FS(float baseSize)
{
    return ExtFS(baseSize);
}

// --- Procedural UI-kit widgets -------------------------------------------
// The visual design uses simple line icons and framed cards; everything is
// drawn from primitives so it stays resolution-independent and theme-driven.

// Sci-fi card: rounded fill, hairline border, bracket accents on the corners.
static void ExtDrawPanelFrame(Rectangle r)
{
    DrawRectangleRounded(r, 0.04f, 4, EXT_PANEL_BG);
    DrawRectangleRoundedLinesEx(r, 0.04f, 4, 1.0f, EXT_PANEL_BORDER);

    const float len = 14.0f;
    const float t = 2.0f;
    Color c = EXT_FRAME_ACCENT;
    DrawRectangleRec({r.x, r.y, len, t}, c);
    DrawRectangleRec({r.x, r.y, t, len}, c);
    DrawRectangleRec({r.x + r.width - len, r.y, len, t}, c);
    DrawRectangleRec({r.x + r.width - t, r.y, t, len}, c);
    DrawRectangleRec({r.x, r.y + r.height - t, len, t}, c);
    DrawRectangleRec({r.x, r.y + r.height - len, t, len}, c);
    DrawRectangleRec({r.x + r.width - len, r.y + r.height - t, len, t}, c);
    DrawRectangleRec({r.x + r.width - t, r.y + r.height - len, t, len}, c);
}

enum class ExtIcon
{
    RADAR, EXCAVATOR, NODES, GEAR, CROSSHAIR,
    FLASK, SLIDERS, BOLT, WARNING, OVERVIEW, HAMBURGER,
    // Farming
    DROPLET, GREENHOUSE, TRAYS, SHEAF, CRATE,
    // Energy
    SOLAR_PANEL, BATTERY, ATOM, PYLON, BEACON,
    // Manufacture
    FURNACE, ROBOT_ARM, MAGNIFIER, PALLET, CHIP,
    // Research
    CHART, ORB, SERVER_RACK, BROADCAST,
    // Construction
    STAKES, REBAR, GIRDER, FITOUT, WRENCH,
    // Transport
    HAULER, ROUTE_NODES, DEPOT, LIFT, CLIPBOARD,
    // Core (centre dome)
    LIFE_LOOP, CREW, COMMAND, WAVEFORM, HAZARD,
    // Communication
    DISH, RELAY_TOWER, PADLOCK, MESH
};

// Line icon set matching the UI kit. (cx, cy) is the center, s the half-size.
static void ExtDrawIcon(ExtIcon icon, float cx, float cy, float s, Color c)
{
    switch (icon)
    {
        case ExtIcon::RADAR:
        {
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy), s, c);
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy), s * 0.55f, Fade(c, 0.7f));
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy), s * 0.18f, c);
            break;
        }
        case ExtIcon::EXCAVATOR:
        {
            // tracks + cab + articulated boom + bucket claw
            DrawRectangleLinesEx({cx - s, cy + s * 0.05f, s * 0.85f, s * 0.6f}, 1.5f, c);
            DrawLineEx({cx - s * 1.05f, cy + s * 0.85f}, {cx + s * 0.15f, cy + s * 0.85f}, 2.5f, c);
            DrawLineEx({cx - s * 0.15f, cy + s * 0.05f}, {cx + s * 0.35f, cy - s * 0.75f}, 1.6f, c);
            DrawLineEx({cx + s * 0.35f, cy - s * 0.75f}, {cx + s * 0.95f, cy - s * 0.05f}, 1.6f, c);
            DrawLineEx({cx + s * 0.95f, cy - s * 0.05f}, {cx + s * 0.65f, cy + s * 0.35f}, 1.6f, c);
            DrawLineEx({cx + s * 0.65f, cy + s * 0.35f}, {cx + s * 0.95f, cy + s * 0.45f}, 1.6f, c);
            break;
        }
        case ExtIcon::NODES:
        {
            Vector2 a = {cx, cy - s * 0.65f};
            Vector2 b = {cx - s * 0.7f, cy + s * 0.55f};
            Vector2 d = {cx + s * 0.7f, cy + s * 0.55f};
            DrawLineEx(a, b, 1.2f, Fade(c, 0.7f));
            DrawLineEx(b, d, 1.2f, Fade(c, 0.7f));
            DrawLineEx(d, a, 1.2f, Fade(c, 0.7f));
            DrawCircleLines(static_cast<int>(a.x), static_cast<int>(a.y), s * 0.3f, c);
            DrawCircleLines(static_cast<int>(b.x), static_cast<int>(b.y), s * 0.3f, c);
            DrawCircleLines(static_cast<int>(d.x), static_cast<int>(d.y), s * 0.3f, c);
            break;
        }
        case ExtIcon::GEAR:
        {
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy), s * 0.6f, c);
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy), s * 0.22f, c);
            for (int i = 0; i < 8; i++)
            {
                float ang = i * PI / 4.0f;
                Vector2 in = {cx + cosf(ang) * s * 0.6f, cy + sinf(ang) * s * 0.6f};
                Vector2 out = {cx + cosf(ang) * s, cy + sinf(ang) * s};
                DrawLineEx(in, out, 2.2f, c);
            }
            break;
        }
        case ExtIcon::CROSSHAIR:
        {
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy), s * 0.62f, c);
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy), s * 0.14f, c);
            DrawLineEx({cx, cy - s}, {cx, cy - s * 0.45f}, 1.5f, c);
            DrawLineEx({cx, cy + s * 0.45f}, {cx, cy + s}, 1.5f, c);
            DrawLineEx({cx - s, cy}, {cx - s * 0.45f, cy}, 1.5f, c);
            DrawLineEx({cx + s * 0.45f, cy}, {cx + s, cy}, 1.5f, c);
            break;
        }
        case ExtIcon::FLASK:
        {
            DrawLineEx({cx - s * 0.25f, cy - s}, {cx - s * 0.25f, cy - s * 0.15f}, 1.5f, c);
            DrawLineEx({cx + s * 0.25f, cy - s}, {cx + s * 0.25f, cy - s * 0.15f}, 1.5f, c);
            DrawLineEx({cx - s * 0.25f, cy - s * 0.15f}, {cx - s * 0.7f, cy + s * 0.8f}, 1.5f, c);
            DrawLineEx({cx + s * 0.25f, cy - s * 0.15f}, {cx + s * 0.7f, cy + s * 0.8f}, 1.5f, c);
            DrawLineEx({cx - s * 0.7f, cy + s * 0.8f}, {cx + s * 0.7f, cy + s * 0.8f}, 1.5f, c);
            DrawLineEx({cx - s * 0.45f, cy - s}, {cx + s * 0.45f, cy - s}, 1.5f, c);
            DrawLineEx({cx - s * 0.42f, cy + s * 0.35f}, {cx + s * 0.42f, cy + s * 0.35f}, 1.5f, Fade(c, 0.6f));
            break;
        }
        case ExtIcon::SLIDERS:
        {
            float rows[3] = {cy - s * 0.6f, cy, cy + s * 0.6f};
            float knobs[3] = {cx - s * 0.35f, cx + s * 0.4f, cx - s * 0.05f};
            for (int i = 0; i < 3; i++)
            {
                DrawLineEx({cx - s, rows[i]}, {cx + s, rows[i]}, 1.5f, Fade(c, 0.7f));
                DrawCircle(static_cast<int>(knobs[i]), static_cast<int>(rows[i]), s * 0.18f, c);
            }
            break;
        }
        case ExtIcon::BOLT:
        {
            DrawLineEx({cx + s * 0.45f, cy - s}, {cx - s * 0.25f, cy - s * 0.05f}, 2.4f, c);
            DrawLineEx({cx - s * 0.25f, cy - s * 0.05f}, {cx + s * 0.25f, cy + s * 0.05f}, 2.4f, c);
            DrawLineEx({cx + s * 0.25f, cy + s * 0.05f}, {cx - s * 0.45f, cy + s}, 2.4f, c);
            break;
        }
        case ExtIcon::WARNING:
        {
            Vector2 top = {cx, cy - s};
            Vector2 bl = {cx - s * 0.95f, cy + s * 0.75f};
            Vector2 br = {cx + s * 0.95f, cy + s * 0.75f};
            DrawLineEx(top, bl, 2.0f, c);
            DrawLineEx(bl, br, 2.0f, c);
            DrawLineEx(br, top, 2.0f, c);
            DrawLineEx({cx, cy - s * 0.4f}, {cx, cy + s * 0.2f}, 2.0f, c);
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy + s * 0.48f), 1.5f, c);
            break;
        }
        case ExtIcon::OVERVIEW:
        {
            DrawRectangleLinesEx({cx - s, cy - s * 0.75f, s * 2.0f, s * 1.5f}, 1.5f, c);
            DrawLineEx({cx - s * 0.6f, cy - s * 0.25f}, {cx + s * 0.6f, cy - s * 0.25f}, 1.5f, Fade(c, 0.7f));
            DrawLineEx({cx - s * 0.6f, cy + s * 0.2f}, {cx + s * 0.15f, cy + s * 0.2f}, 1.5f, Fade(c, 0.5f));
            break;
        }
        case ExtIcon::HAMBURGER:
        {
            for (int i = -1; i <= 1; i++)
            {
                float ly = cy + i * s * 0.6f;
                DrawLineEx({cx - s, ly}, {cx + s, ly}, 2.0f, c);
            }
            break;
        }

        // --- Farming ---
        case ExtIcon::DROPLET:
        {
            // Teardrop: two shoulders curving up to a point
            Vector2 tip = {cx, cy - s};
            for (int side = -1; side <= 1; side += 2)
            {
                Vector2 prev = tip;
                for (int i = 1; i <= 8; i++)
                {
                    float t = i / 8.0f;
                    Vector2 next = {cx + side * sinf(t * PI * 0.86f) * s * 0.78f,
                                    cy - s + t * s * 1.75f};
                    DrawLineEx(prev, next, 1.6f, c);
                    prev = next;
                }
            }
            DrawLineEx({cx - s * 0.34f, cy + s * 0.72f}, {cx + s * 0.34f, cy + s * 0.72f}, 1.6f, c);
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy + s * 0.24f), s * 0.24f, Fade(c, 0.55f));
            break;
        }
        case ExtIcon::GREENHOUSE:
        {
            // Arched hoop house with a sprout inside
            Vector2 bl = {cx - s, cy + s * 0.8f};
            Vector2 br = {cx + s, cy + s * 0.8f};
            DrawLineEx(bl, br, 1.8f, c);
            DrawLineEx(bl, {bl.x, cy - s * 0.1f}, 1.6f, c);
            DrawLineEx(br, {br.x, cy - s * 0.1f}, 1.6f, c);
            Vector2 prev = {cx - s, cy - s * 0.1f};
            for (int i = 1; i <= 10; i++)
            {
                float t = i / 10.0f;
                Vector2 next = {cx - s + t * s * 2.0f, cy - s * 0.1f - sinf(t * PI) * s * 0.82f};
                DrawLineEx(prev, next, 1.6f, c);
                prev = next;
            }
            DrawLineEx({cx, cy + s * 0.75f}, {cx, cy + s * 0.05f}, 1.5f, Fade(c, 0.8f));
            DrawLineEx({cx, cy + s * 0.35f}, {cx - s * 0.36f, cy + s * 0.02f}, 1.4f, Fade(c, 0.7f));
            DrawLineEx({cx, cy + s * 0.35f}, {cx + s * 0.36f, cy + s * 0.02f}, 1.4f, Fade(c, 0.7f));
            break;
        }
        case ExtIcon::TRAYS:
        {
            // Stacked grow trays fed by a riser pipe
            for (int i = 0; i < 3; i++)
            {
                float ty = cy - s * 0.62f + i * s * 0.72f;
                DrawRectangleLinesEx({cx - s * 0.85f, ty, s * 1.7f, s * 0.34f}, 1.4f,
                                     Fade(c, 1.0f - i * 0.16f));
                for (int k = 0; k < 3; k++)
                {
                    float sx = cx - s * 0.5f + k * s * 0.5f;
                    DrawLineEx({sx, ty}, {sx, ty - s * 0.22f}, 1.3f, Fade(c, 0.7f));
                }
            }
            DrawLineEx({cx + s * 0.95f, cy - s * 0.7f}, {cx + s * 0.95f, cy + s * 0.85f}, 1.6f, Fade(c, 0.8f));
            break;
        }
        case ExtIcon::SHEAF:
        {
            // Bundled grain stalks tied at the waist
            for (int i = -2; i <= 2; i++)
            {
                float lean = i * 0.17f;
                Vector2 top = {cx + lean * s * 1.5f, cy - s};
                Vector2 mid = {cx + lean * s * 0.4f, cy + s * 0.15f};
                DrawLineEx(top, mid, 1.5f, Fade(c, 0.85f));
                DrawLineEx(mid, {cx + lean * s * 0.9f, cy + s * 0.9f}, 1.5f, Fade(c, 0.85f));
                DrawCircle(static_cast<int>(top.x), static_cast<int>(top.y), s * 0.13f, c);
            }
            DrawLineEx({cx - s * 0.5f, cy + s * 0.2f}, {cx + s * 0.5f, cy + s * 0.2f}, 1.8f, c);
            break;
        }
        case ExtIcon::CRATE:
        {
            // Sealed shipping crate with corner banding
            Rectangle box = {cx - s * 0.88f, cy - s * 0.7f, s * 1.76f, s * 1.5f};
            DrawRectangleLinesEx(box, 1.7f, c);
            DrawLineEx({box.x, box.y + box.height * 0.32f},
                       {box.x + box.width, box.y + box.height * 0.32f}, 1.4f, Fade(c, 0.6f));
            DrawLineEx({cx, box.y}, {cx, box.y + box.height}, 1.4f, Fade(c, 0.45f));
            DrawLineEx({box.x, box.y}, {box.x + s * 0.4f, box.y}, 2.4f, c);
            DrawLineEx({box.x + box.width - s * 0.4f, box.y + box.height},
                       {box.x + box.width, box.y + box.height}, 2.4f, c);
            break;
        }

        // --- Energy ---
        case ExtIcon::SOLAR_PANEL:
        {
            // Tilted PV array on a mast, sun overhead
            Vector2 tl = {cx - s * 0.95f, cy - s * 0.15f};
            Vector2 tr = {cx + s * 0.7f, cy - s * 0.6f};
            Vector2 br2 = {cx + s * 0.95f, cy + s * 0.2f};
            Vector2 bl2 = {cx - s * 0.7f, cy + s * 0.62f};
            DrawLineEx(tl, tr, 1.6f, c);
            DrawLineEx(tr, br2, 1.6f, c);
            DrawLineEx(br2, bl2, 1.6f, c);
            DrawLineEx(bl2, tl, 1.6f, c);
            for (int i = 1; i <= 2; i++)
            {
                float t = i / 3.0f;
                DrawLineEx({tl.x + (tr.x - tl.x) * t, tl.y + (tr.y - tl.y) * t},
                           {bl2.x + (br2.x - bl2.x) * t, bl2.y + (br2.y - bl2.y) * t},
                           1.2f, Fade(c, 0.5f));
            }
            DrawLineEx({cx + s * 0.1f, cy + s * 0.4f}, {cx + s * 0.1f, cy + s}, 1.5f, Fade(c, 0.8f));
            DrawCircleLines(static_cast<int>(cx - s * 0.55f), static_cast<int>(cy - s * 0.78f),
                            s * 0.22f, Fade(c, 0.85f));
            break;
        }
        case ExtIcon::BATTERY:
        {
            // Cell body, terminal nub, three charge bars
            Rectangle body = {cx - s * 0.9f, cy - s * 0.55f, s * 1.65f, s * 1.1f};
            DrawRectangleLinesEx(body, 1.7f, c);
            DrawRectangleRec({body.x + body.width, cy - s * 0.22f, s * 0.16f, s * 0.44f}, c);
            for (int i = 0; i < 3; i++)
            {
                DrawRectangleRec({body.x + s * 0.16f + i * s * 0.48f, body.y + s * 0.2f,
                                  s * 0.3f, body.height - s * 0.4f},
                                 Fade(c, 0.9f - i * 0.25f));
            }
            break;
        }
        case ExtIcon::ATOM:
        {
            // Nucleus with two crossed electron shells
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy), s * 0.2f, c);
            for (int orbit = 0; orbit < 2; orbit++)
            {
                float rot = orbit * PI / 3.0f + PI / 6.0f;
                Vector2 prev = {0};
                for (int i = 0; i <= 20; i++)
                {
                    float a = i / 20.0f * 2.0f * PI;
                    float ex = cosf(a) * s * 0.98f;
                    float ey = sinf(a) * s * 0.42f;
                    Vector2 p = {cx + ex * cosf(rot) - ey * sinf(rot),
                                 cy + ex * sinf(rot) + ey * cosf(rot)};
                    if (i > 0) DrawLineEx(prev, p, 1.3f, Fade(c, 0.8f));
                    prev = p;
                }
            }
            break;
        }
        case ExtIcon::PYLON:
        {
            // Transmission tower with a sagging cable
            DrawLineEx({cx - s * 0.6f, cy + s * 0.9f}, {cx - s * 0.12f, cy - s * 0.9f}, 1.6f, c);
            DrawLineEx({cx + s * 0.6f, cy + s * 0.9f}, {cx + s * 0.12f, cy - s * 0.9f}, 1.6f, c);
            DrawLineEx({cx - s * 0.78f, cy - s * 0.3f}, {cx + s * 0.78f, cy - s * 0.3f}, 1.5f, c);
            DrawLineEx({cx - s * 0.42f, cy + s * 0.28f}, {cx + s * 0.42f, cy + s * 0.28f}, 1.4f, Fade(c, 0.7f));
            DrawLineEx({cx - s * 0.36f, cy - s * 0.3f}, {cx + s * 0.36f, cy + s * 0.28f}, 1.1f, Fade(c, 0.4f));
            DrawLineEx({cx + s * 0.36f, cy - s * 0.3f}, {cx - s * 0.36f, cy + s * 0.28f}, 1.1f, Fade(c, 0.4f));
            Vector2 prev = {cx - s, cy - s * 0.44f};
            for (int i = 1; i <= 6; i++)
            {
                float t = i / 6.0f;
                Vector2 next = {cx - s + t * s * 2.0f, cy - s * 0.44f + sinf(t * PI) * s * 0.3f};
                DrawLineEx(prev, next, 1.2f, Fade(c, 0.6f));
                prev = next;
            }
            break;
        }
        case ExtIcon::BEACON:
        {
            // Alarm dome on a base, radiating arcs
            DrawLineEx({cx - s * 0.7f, cy + s * 0.85f}, {cx + s * 0.7f, cy + s * 0.85f}, 1.8f, c);
            DrawLineEx({cx - s * 0.45f, cy + s * 0.85f}, {cx - s * 0.45f, cy + s * 0.35f}, 1.5f, c);
            DrawLineEx({cx + s * 0.45f, cy + s * 0.85f}, {cx + s * 0.45f, cy + s * 0.35f}, 1.5f, c);
            Vector2 prev = {cx - s * 0.45f, cy + s * 0.35f};
            for (int i = 1; i <= 10; i++)
            {
                float t = i / 10.0f;
                Vector2 next = {cx - s * 0.45f + t * s * 0.9f, cy + s * 0.35f - sinf(t * PI) * s * 0.5f};
                DrawLineEx(prev, next, 1.6f, c);
                prev = next;
            }
            for (int side = -1; side <= 1; side += 2)
            {
                DrawLineEx({cx + side * s * 0.68f, cy - s * 0.15f},
                           {cx + side * s * 0.98f, cy - s * 0.42f}, 1.4f, Fade(c, 0.75f));
                DrawLineEx({cx + side * s * 0.6f, cy + s * 0.15f},
                           {cx + side * s * 1.0f, cy + s * 0.12f}, 1.4f, Fade(c, 0.5f));
            }
            break;
        }

        // --- Manufacture ---
        case ExtIcon::FURNACE:
        {
            // Melting furnace: shell, glowing port, exhaust stack
            Rectangle shell = {cx - s * 0.85f, cy - s * 0.5f, s * 1.7f, s * 1.35f};
            DrawRectangleLinesEx(shell, 1.7f, c);
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy + s * 0.22f), s * 0.36f, c);
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy + s * 0.22f), s * 0.16f, Fade(c, 0.8f));
            DrawLineEx({cx - s * 0.4f, cy - s * 0.5f}, {cx - s * 0.4f, cy - s}, 1.5f, c);
            DrawLineEx({cx + s * 0.4f, cy - s * 0.5f}, {cx + s * 0.4f, cy - s}, 1.5f, c);
            DrawLineEx({cx - s * 0.55f, cy - s}, {cx - s * 0.25f, cy - s}, 1.5f, Fade(c, 0.7f));
            DrawLineEx({cx + s * 0.25f, cy - s}, {cx + s * 0.55f, cy - s}, 1.5f, Fade(c, 0.7f));
            break;
        }
        case ExtIcon::ROBOT_ARM:
        {
            // Articulated arm: base, two links, gripper
            DrawLineEx({cx - s * 0.85f, cy + s * 0.9f}, {cx - s * 0.15f, cy + s * 0.9f}, 2.0f, c);
            Vector2 shoulder = {cx - s * 0.5f, cy + s * 0.9f};
            Vector2 elbow = {cx - s * 0.05f, cy - s * 0.1f};
            Vector2 wrist = {cx + s * 0.7f, cy - s * 0.55f};
            DrawLineEx(shoulder, elbow, 1.9f, c);
            DrawLineEx(elbow, wrist, 1.7f, c);
            DrawCircleLines(static_cast<int>(shoulder.x), static_cast<int>(shoulder.y), s * 0.2f, c);
            DrawCircleLines(static_cast<int>(elbow.x), static_cast<int>(elbow.y), s * 0.17f, c);
            DrawLineEx(wrist, {wrist.x + s * 0.3f, wrist.y - s * 0.3f}, 1.5f, c);
            DrawLineEx(wrist, {wrist.x + s * 0.34f, wrist.y + s * 0.16f}, 1.5f, c);
            break;
        }
        case ExtIcon::MAGNIFIER:
        {
            // Inspection lens with a pass tick inside
            float lr = s * 0.6f;
            float lx = cx - s * 0.18f, ly = cy - s * 0.2f;
            DrawCircleLines(static_cast<int>(lx), static_cast<int>(ly), lr, c);
            DrawCircleLines(static_cast<int>(lx), static_cast<int>(ly), lr - 1.5f, Fade(c, 0.4f));
            DrawLineEx({lx + lr * 0.72f, ly + lr * 0.72f}, {cx + s * 0.85f, cy + s * 0.88f}, 2.2f, c);
            DrawLineEx({lx - lr * 0.4f, ly}, {lx - lr * 0.08f, ly + lr * 0.34f}, 1.6f, c);
            DrawLineEx({lx - lr * 0.08f, ly + lr * 0.34f}, {lx + lr * 0.48f, ly - lr * 0.36f}, 1.6f, c);
            break;
        }
        case ExtIcon::PALLET:
        {
            // Loaded pallet with a routing arrow
            DrawRectangleLinesEx({cx - s * 0.9f, cy + s * 0.42f, s * 1.8f, s * 0.34f}, 1.6f, c);
            DrawLineEx({cx - s * 0.5f, cy + s * 0.76f}, {cx - s * 0.5f, cy + s * 0.95f}, 1.5f, Fade(c, 0.7f));
            DrawLineEx({cx + s * 0.5f, cy + s * 0.76f}, {cx + s * 0.5f, cy + s * 0.95f}, 1.5f, Fade(c, 0.7f));
            DrawRectangleLinesEx({cx - s * 0.62f, cy - s * 0.28f, s * 0.7f, s * 0.7f}, 1.5f, c);
            DrawRectangleLinesEx({cx + s * 0.1f, cy - s * 0.05f, s * 0.5f, s * 0.47f}, 1.4f, Fade(c, 0.75f));
            DrawLineEx({cx - s * 0.3f, cy - s * 0.72f}, {cx + s * 0.62f, cy - s * 0.72f}, 1.5f, Fade(c, 0.8f));
            DrawLineEx({cx + s * 0.34f, cy - s * 0.95f}, {cx + s * 0.62f, cy - s * 0.72f}, 1.5f, Fade(c, 0.8f));
            DrawLineEx({cx + s * 0.34f, cy - s * 0.49f}, {cx + s * 0.62f, cy - s * 0.72f}, 1.5f, Fade(c, 0.8f));
            break;
        }
        case ExtIcon::CHIP:
        {
            // Controller die with pins on all four edges
            Rectangle die = {cx - s * 0.58f, cy - s * 0.58f, s * 1.16f, s * 1.16f};
            DrawRectangleLinesEx(die, 1.7f, c);
            DrawRectangleLinesEx({cx - s * 0.24f, cy - s * 0.24f, s * 0.48f, s * 0.48f}, 1.3f, Fade(c, 0.6f));
            for (int i = -1; i <= 1; i++)
            {
                float o = i * s * 0.34f;
                DrawLineEx({cx + o, die.y}, {cx + o, die.y - s * 0.36f}, 1.4f, Fade(c, 0.85f));
                DrawLineEx({cx + o, die.y + die.height}, {cx + o, die.y + die.height + s * 0.36f}, 1.4f, Fade(c, 0.85f));
                DrawLineEx({die.x, cy + o}, {die.x - s * 0.36f, cy + o}, 1.4f, Fade(c, 0.85f));
                DrawLineEx({die.x + die.width, cy + o}, {die.x + die.width + s * 0.36f, cy + o}, 1.4f, Fade(c, 0.85f));
            }
            break;
        }

        // --- Research ---
        case ExtIcon::CHART:
        {
            // Axes with a rising trend line and plotted points
            DrawLineEx({cx - s * 0.8f, cy - s * 0.85f}, {cx - s * 0.8f, cy + s * 0.8f}, 1.6f, c);
            DrawLineEx({cx - s * 0.8f, cy + s * 0.8f}, {cx + s * 0.9f, cy + s * 0.8f}, 1.6f, c);
            Vector2 pts[4] = {{cx - s * 0.45f, cy + s * 0.35f}, {cx - s * 0.05f, cy - s * 0.15f},
                              {cx + s * 0.32f, cy + s * 0.1f}, {cx + s * 0.72f, cy - s * 0.62f}};
            for (int i = 0; i < 3; i++) DrawLineEx(pts[i], pts[i + 1], 1.6f, Fade(c, 0.9f));
            for (const Vector2& p : pts) DrawCircle(static_cast<int>(p.x), static_cast<int>(p.y), s * 0.13f, c);
            break;
        }
        case ExtIcon::ORB:
        {
            // Holographic globe: sphere with latitude/longitude rings
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy), s * 0.85f, c);
            for (int i = -1; i <= 1; i++)
            {
                float ry = s * 0.85f * sqrtf(std::max(0.0f, 1.0f - (i * 0.5f) * (i * 0.5f)));
                DrawEllipseLines(static_cast<int>(cx), static_cast<int>(cy + i * s * 0.42f),
                                 ry, ry * 0.22f, Fade(c, 0.55f));
            }
            DrawEllipseLines(static_cast<int>(cx), static_cast<int>(cy), s * 0.3f, s * 0.85f, Fade(c, 0.55f));
            break;
        }
        case ExtIcon::SERVER_RACK:
        {
            // Archive rack: cabinet with stacked drives and activity dots
            Rectangle cab = {cx - s * 0.68f, cy - s * 0.9f, s * 1.36f, s * 1.8f};
            DrawRectangleLinesEx(cab, 1.7f, c);
            for (int i = 0; i < 4; i++)
            {
                float ry = cab.y + s * 0.16f + i * s * 0.42f;
                DrawRectangleLinesEx({cab.x + s * 0.14f, ry, cab.width - s * 0.28f, s * 0.26f},
                                     1.3f, Fade(c, 0.85f));
                DrawCircle(static_cast<int>(cab.x + cab.width - s * 0.28f),
                           static_cast<int>(ry + s * 0.13f), s * 0.07f, Fade(c, 0.9f));
            }
            break;
        }
        // --- Construction ---
        case ExtIcon::STAKES:
        {
            // Survey stakes on graded ground, with a level line between them
            DrawLineEx({cx - s, cy + s * 0.75f}, {cx + s, cy + s * 0.75f}, 1.7f, c);
            for (int i = -1; i <= 1; i += 2)
            {
                float sx = cx + i * s * 0.62f;
                DrawLineEx({sx, cy + s * 0.75f}, {sx, cy - s * 0.5f}, 1.6f, c);
                DrawLineEx({sx - s * 0.16f, cy - s * 0.5f}, {sx + s * 0.16f, cy - s * 0.62f},
                           1.4f, Fade(c, 0.85f));
            }
            DrawLineEx({cx - s * 0.62f, cy - s * 0.28f}, {cx + s * 0.62f, cy - s * 0.28f},
                       1.3f, Fade(c, 0.6f));
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy - s * 0.28f), s * 0.11f, c);
            break;
        }
        case ExtIcon::REBAR:
        {
            // Poured footing with a rebar lattice showing through
            Rectangle slab = {cx - s * 0.92f, cy + s * 0.1f, s * 1.84f, s * 0.72f};
            DrawRectangleLinesEx(slab, 1.7f, c);
            for (int i = 0; i < 3; i++)
            {
                float gx = slab.x + s * 0.42f + i * s * 0.5f;
                DrawLineEx({gx, slab.y + slab.height}, {gx, cy - s * 0.72f}, 1.4f, Fade(c, 0.8f));
            }
            DrawLineEx({cx - s * 0.7f, cy - s * 0.34f}, {cx + s * 0.7f, cy - s * 0.34f},
                       1.3f, Fade(c, 0.6f));
            DrawLineEx({cx - s * 0.7f, cy - s * 0.7f}, {cx + s * 0.7f, cy - s * 0.7f},
                       1.3f, Fade(c, 0.6f));
            break;
        }
        case ExtIcon::GIRDER:
        {
            // Steel frame: two columns, a top beam, and cross bracing
            DrawLineEx({cx - s * 0.75f, cy + s * 0.85f}, {cx - s * 0.75f, cy - s * 0.7f}, 1.8f, c);
            DrawLineEx({cx + s * 0.75f, cy + s * 0.85f}, {cx + s * 0.75f, cy - s * 0.7f}, 1.8f, c);
            DrawLineEx({cx - s * 0.95f, cy - s * 0.7f}, {cx + s * 0.95f, cy - s * 0.7f}, 1.8f, c);
            DrawLineEx({cx - s * 0.75f, cy - s * 0.7f}, {cx + s * 0.75f, cy + s * 0.3f},
                       1.3f, Fade(c, 0.6f));
            DrawLineEx({cx + s * 0.75f, cy - s * 0.7f}, {cx - s * 0.75f, cy + s * 0.3f},
                       1.3f, Fade(c, 0.6f));
            DrawLineEx({cx - s * 0.75f, cy + s * 0.3f}, {cx + s * 0.75f, cy + s * 0.3f},
                       1.3f, Fade(c, 0.75f));
            break;
        }
        case ExtIcon::FITOUT:
        {
            // Wall panel being fitted: outlet, conduit run, and a partial panel edge
            Rectangle wall = {cx - s * 0.9f, cy - s * 0.85f, s * 1.8f, s * 1.7f};
            DrawRectangleLinesEx(wall, 1.7f, c);
            DrawLineEx({cx + s * 0.1f, wall.y}, {cx + s * 0.1f, wall.y + wall.height},
                       1.4f, Fade(c, 0.7f));
            DrawRectangleLinesEx({cx - s * 0.62f, cy - s * 0.4f, s * 0.42f, s * 0.42f},
                                 1.4f, Fade(c, 0.9f));
            DrawLineEx({cx - s * 0.41f, cy + s * 0.02f}, {cx - s * 0.41f, cy + s * 0.6f},
                       1.3f, Fade(c, 0.7f));
            DrawLineEx({cx - s * 0.41f, cy + s * 0.6f}, {cx + s * 0.1f, cy + s * 0.6f},
                       1.3f, Fade(c, 0.7f));
            DrawLineEx({cx + s * 0.34f, cy - s * 0.5f}, {cx + s * 0.72f, cy - s * 0.5f},
                       1.3f, Fade(c, 0.55f));
            DrawLineEx({cx + s * 0.34f, cy - s * 0.14f}, {cx + s * 0.72f, cy - s * 0.14f},
                       1.3f, Fade(c, 0.55f));
            break;
        }
        case ExtIcon::WRENCH:
        {
            // Open-ended spanner laid diagonally
            Vector2 dir = {0.66f, -0.75f};
            Vector2 tail = {cx - dir.x * s * 0.85f, cy - dir.y * s * 0.85f};
            Vector2 head = {cx + dir.x * s * 0.5f, cy + dir.y * s * 0.5f};
            DrawLineEx(tail, head, 2.4f, c);
            // Jaw: a broken ring opening away from the shaft
            Vector2 prev = {0};
            for (int i = 0; i <= 14; i++)
            {
                float a = -0.85f + i / 14.0f * 4.6f;
                float rot = atan2f(dir.y, dir.x);
                Vector2 p = {head.x + cosf(a + rot) * s * 0.42f,
                             head.y + sinf(a + rot) * s * 0.42f};
                if (i > 0) DrawLineEx(prev, p, 1.8f, c);
                prev = p;
            }
            DrawCircleLines(static_cast<int>(tail.x), static_cast<int>(tail.y), s * 0.2f,
                            Fade(c, 0.7f));
            break;
        }

        // --- Transport ---
        case ExtIcon::HAULER:
        {
            // Cab plus cargo box on two wheels
            DrawRectangleLinesEx({cx - s * 0.95f, cy - s * 0.55f, s * 1.1f, s * 0.95f}, 1.6f, c);
            DrawLineEx({cx + s * 0.15f, cy + s * 0.4f}, {cx + s * 0.15f, cy - s * 0.15f}, 1.6f, c);
            DrawLineEx({cx + s * 0.15f, cy - s * 0.15f}, {cx + s * 0.55f, cy - s * 0.15f}, 1.6f, c);
            DrawLineEx({cx + s * 0.55f, cy - s * 0.15f}, {cx + s * 0.95f, cy + s * 0.15f}, 1.6f, c);
            DrawLineEx({cx + s * 0.95f, cy + s * 0.15f}, {cx + s * 0.95f, cy + s * 0.4f}, 1.6f, c);
            DrawLineEx({cx - s * 0.95f, cy + s * 0.4f}, {cx + s * 0.95f, cy + s * 0.4f}, 1.6f, c);
            DrawCircleLines(static_cast<int>(cx - s * 0.5f), static_cast<int>(cy + s * 0.62f),
                            s * 0.26f, c);
            DrawCircleLines(static_cast<int>(cx + s * 0.58f), static_cast<int>(cy + s * 0.62f),
                            s * 0.26f, c);
            break;
        }
        case ExtIcon::ROUTE_NODES:
        {
            // Waypoints joined by a chosen path, with one alternate branch dimmed
            Vector2 a = {cx - s * 0.8f, cy + s * 0.6f};
            Vector2 b = {cx - s * 0.05f, cy - s * 0.1f};
            Vector2 d = {cx + s * 0.8f, cy - s * 0.7f};
            Vector2 alt = {cx + s * 0.5f, cy + s * 0.62f};
            DrawLineEx(a, b, 1.7f, c);
            DrawLineEx(b, d, 1.7f, c);
            DrawLineEx(b, alt, 1.3f, Fade(c, 0.4f));
            for (const Vector2& p : {a, b, d})
            {
                DrawCircle(static_cast<int>(p.x), static_cast<int>(p.y), s * 0.16f, c);
            }
            DrawCircleLines(static_cast<int>(alt.x), static_cast<int>(alt.y), s * 0.15f,
                            Fade(c, 0.5f));
            break;
        }
        case ExtIcon::DEPOT:
        {
            // Shed with a roller door and a loading apron
            DrawLineEx({cx - s, cy - s * 0.15f}, {cx, cy - s * 0.85f}, 1.7f, c);
            DrawLineEx({cx, cy - s * 0.85f}, {cx + s, cy - s * 0.15f}, 1.7f, c);
            DrawLineEx({cx - s * 0.85f, cy - s * 0.15f}, {cx - s * 0.85f, cy + s * 0.8f}, 1.6f, c);
            DrawLineEx({cx + s * 0.85f, cy - s * 0.15f}, {cx + s * 0.85f, cy + s * 0.8f}, 1.6f, c);
            DrawLineEx({cx - s * 0.85f, cy + s * 0.8f}, {cx + s * 0.85f, cy + s * 0.8f}, 1.7f, c);
            DrawRectangleLinesEx({cx - s * 0.42f, cy + s * 0.1f, s * 0.84f, s * 0.7f}, 1.4f,
                                 Fade(c, 0.85f));
            for (int i = 0; i < 2; i++)
            {
                float ly = cy + s * 0.32f + i * s * 0.22f;
                DrawLineEx({cx - s * 0.42f, ly}, {cx + s * 0.42f, ly}, 1.2f, Fade(c, 0.5f));
            }
            break;
        }
        case ExtIcon::LIFT:
        {
            // Vehicle on a service lift: platform raised on a column
            DrawLineEx({cx - s * 0.85f, cy + s * 0.9f}, {cx + s * 0.85f, cy + s * 0.9f}, 1.7f, c);
            DrawLineEx({cx, cy + s * 0.9f}, {cx, cy + s * 0.1f}, 2.0f, c);
            DrawLineEx({cx - s * 0.8f, cy + s * 0.1f}, {cx + s * 0.8f, cy + s * 0.1f}, 1.8f, c);
            DrawRectangleLinesEx({cx - s * 0.6f, cy - s * 0.55f, s * 1.2f, s * 0.65f}, 1.5f,
                                 Fade(c, 0.9f));
            DrawCircleLines(static_cast<int>(cx - s * 0.34f), static_cast<int>(cy - s * 0.55f),
                            s * 0.17f, Fade(c, 0.7f));
            DrawCircleLines(static_cast<int>(cx + s * 0.34f), static_cast<int>(cy - s * 0.55f),
                            s * 0.17f, Fade(c, 0.7f));
            for (int i = -1; i <= 1; i += 2)
            {
                DrawLineEx({cx, cy + s * 0.5f}, {cx + i * s * 0.3f, cy + s * 0.9f},
                           1.3f, Fade(c, 0.55f));
            }
            break;
        }
        case ExtIcon::CLIPBOARD:
        {
            // Dispatch board: schedule rows with a clock overlay
            Rectangle board = {cx - s * 0.72f, cy - s * 0.78f, s * 1.44f, s * 1.7f};
            DrawRectangleLinesEx(board, 1.7f, c);
            DrawRectangleLinesEx({cx - s * 0.26f, board.y - s * 0.16f, s * 0.52f, s * 0.3f},
                                 1.4f, c);
            for (int i = 0; i < 3; i++)
            {
                float ly = board.y + s * 0.42f + i * s * 0.34f;
                DrawLineEx({board.x + s * 0.16f, ly}, {board.x + s * 0.8f, ly}, 1.3f,
                           Fade(c, 0.8f - i * 0.15f));
            }
            DrawCircleLines(static_cast<int>(cx + s * 0.52f), static_cast<int>(cy + s * 0.6f),
                            s * 0.35f, c);
            DrawLineEx({cx + s * 0.52f, cy + s * 0.6f}, {cx + s * 0.52f, cy + s * 0.38f}, 1.3f, c);
            DrawLineEx({cx + s * 0.52f, cy + s * 0.6f}, {cx + s * 0.72f, cy + s * 0.6f}, 1.3f, c);
            break;
        }

        // --- Communication ---
        case ExtIcon::DISH:
        {
            // Satellite dish: an elliptical face tilted up-left on a short mast.
            // Drawn as a filled-outline ellipse rather than a parabola -- at list
            // size a bare parabola plus mast reads as the letter "A".
            Vector2 face = {cx - s * 0.12f, cy - s * 0.2f};
            DrawEllipseLines(static_cast<int>(face.x), static_cast<int>(face.y),
                             s * 0.72f, s * 0.5f, c);
            DrawEllipseLines(static_cast<int>(face.x), static_cast<int>(face.y),
                             s * 0.4f, s * 0.27f, Fade(c, 0.45f));
            // Feed arm reaching out of the dish to a horn at the focus
            DrawLineEx(face, {face.x + s * 0.62f, face.y - s * 0.52f}, 1.4f, c);
            DrawCircle(static_cast<int>(face.x + s * 0.62f),
                       static_cast<int>(face.y - s * 0.52f), s * 0.13f, c);
            // Mast and tripod foot
            DrawLineEx({face.x, face.y + s * 0.42f}, {cx, cy + s * 0.72f}, 1.6f, c);
            DrawLineEx({cx - s * 0.42f, cy + s * 0.88f}, {cx + s * 0.42f, cy + s * 0.88f}, 1.6f, c);
            DrawLineEx({cx, cy + s * 0.72f}, {cx - s * 0.3f, cy + s * 0.88f}, 1.3f, Fade(c, 0.8f));
            DrawLineEx({cx, cy + s * 0.72f}, {cx + s * 0.3f, cy + s * 0.88f}, 1.3f, Fade(c, 0.8f));
            break;
        }
        case ExtIcon::RELAY_TOWER:
        {
            // Mast with paired transmission arcs on both sides
            DrawLineEx({cx - s * 0.42f, cy + s * 0.9f}, {cx - s * 0.12f, cy - s * 0.55f}, 1.6f, c);
            DrawLineEx({cx + s * 0.42f, cy + s * 0.9f}, {cx + s * 0.12f, cy - s * 0.55f}, 1.6f, c);
            for (int i = 0; i < 2; i++)
            {
                float ly = cy + s * 0.42f - i * s * 0.5f;
                float half = s * (0.32f - i * 0.08f);
                DrawLineEx({cx - half, ly}, {cx + half, ly}, 1.3f, Fade(c, 0.7f));
            }
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy - s * 0.68f), s * 0.13f, c);
            for (int side = -1; side <= 1; side += 2)
            {
                for (int ring = 1; ring <= 2; ring++)
                {
                    float r = s * 0.3f * ring;
                    Vector2 prev = {0};
                    for (int k = 0; k <= 8; k++)
                    {
                        float a = 0.5f + k / 8.0f * 1.4f;
                        Vector2 p = {cx + side * sinf(a) * r,
                                     cy - s * 0.68f - cosf(a) * r};
                        if (k > 0) DrawLineEx(prev, p, 1.3f, Fade(c, 0.8f - ring * 0.22f));
                        prev = p;
                    }
                }
            }
            break;
        }
        case ExtIcon::PADLOCK:
        {
            // Closed padlock with a keyhole
            Rectangle body = {cx - s * 0.62f, cy - s * 0.1f, s * 1.24f, s * 0.95f};
            DrawRectangleLinesEx(body, 1.7f, c);
            Vector2 prev = {cx - s * 0.38f, cy - s * 0.1f};
            for (int i = 1; i <= 12; i++)
            {
                float a = PI - i / 12.0f * PI;
                Vector2 p = {cx + cosf(a) * s * 0.38f, cy - s * 0.1f - sinf(a) * s * 0.52f};
                DrawLineEx(prev, p, 1.6f, c);
                prev = p;
            }
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy + s * 0.3f), s * 0.15f, c);
            DrawLineEx({cx, cy + s * 0.42f}, {cx, cy + s * 0.62f}, 1.4f, c);
            break;
        }
        case ExtIcon::MESH:
        {
            // Hub-and-spoke network: four outer nodes around a larger hub. A
            // fully-connected five-node graph was tried first and filled in to a
            // solid blob at list size -- spokes plus a partial ring stay legible.
            Vector2 outer[4] = {
                {cx, cy - s * 0.82f}, {cx + s * 0.82f, cy},
                {cx, cy + s * 0.82f}, {cx - s * 0.82f, cy}
            };
            Vector2 hub = {cx, cy};

            for (int i = 0; i < 4; i++)
            {
                DrawLineEx(hub, outer[i], 1.4f, Fade(c, 0.85f));
                DrawLineEx(outer[i], outer[(i + 1) % 4], 1.0f, Fade(c, 0.3f));
            }
            for (const Vector2& n : outer)
            {
                DrawCircle(static_cast<int>(n.x), static_cast<int>(n.y), s * 0.16f, c);
            }
            DrawCircleLines(static_cast<int>(hub.x), static_cast<int>(hub.y), s * 0.28f, c);
            DrawCircle(static_cast<int>(hub.x), static_cast<int>(hub.y), s * 0.13f, c);
            break;
        }

        // --- Core (centre dome) ---
        case ExtIcon::LIFE_LOOP:
        {
            // Closed-loop life support: recirculation arrows around a bubble
            for (int half = 0; half < 2; half++)
            {
                Vector2 prev = {0};
                float base = half * PI;
                for (int i = 0; i <= 12; i++)
                {
                    float a = base + 0.35f + i / 12.0f * 2.2f;
                    Vector2 p = {cx + cosf(a) * s * 0.78f, cy + sinf(a) * s * 0.78f};
                    if (i > 0) DrawLineEx(prev, p, 1.6f, c);
                    prev = p;
                }
                // Arrowhead closing each half-loop
                float tipA = base + 0.35f + 2.2f;
                Vector2 tip = {cx + cosf(tipA) * s * 0.78f, cy + sinf(tipA) * s * 0.78f};
                Vector2 back = {cx + cosf(tipA - 0.3f) * s * 0.78f,
                                cy + sinf(tipA - 0.3f) * s * 0.78f};
                DrawLineEx(tip, {back.x + (tip.x - cx) * 0.28f, back.y + (tip.y - cy) * 0.28f}, 1.5f, c);
                DrawLineEx(tip, {back.x - (tip.x - cx) * 0.18f, back.y - (tip.y - cy) * 0.18f}, 1.5f, c);
            }
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy), s * 0.3f, Fade(c, 0.85f));
            DrawCircle(static_cast<int>(cx - s * 0.1f), static_cast<int>(cy - s * 0.08f), s * 0.08f, Fade(c, 0.6f));
            break;
        }
        case ExtIcon::CREW:
        {
            // Three crew figures, the centre one forward
            struct Figure { float dx; float dy; float scale; float alpha; };
            Figure figures[3] = {{-0.62f, 0.1f, 0.82f, 0.65f},
                                 {0.62f, 0.1f, 0.82f, 0.65f},
                                 {0.0f, -0.05f, 1.0f, 1.0f}};
            for (const Figure& f : figures)
            {
                float fx = cx + f.dx * s;
                float fy = cy + f.dy * s;
                float fs = s * f.scale;
                Color fc = Fade(c, f.alpha);
                DrawCircleLines(static_cast<int>(fx), static_cast<int>(fy - fs * 0.42f), fs * 0.26f, fc);
                // Shoulders: a shallow arc under the head
                Vector2 prev = {0};
                for (int i = 0; i <= 10; i++)
                {
                    float a = PI + i / 10.0f * PI;
                    Vector2 p = {fx + cosf(a) * fs * 0.44f, fy + fs * 0.68f + sinf(a) * fs * 0.52f};
                    if (i > 0) DrawLineEx(prev, p, 1.5f, fc);
                    prev = p;
                }
            }
            break;
        }
        case ExtIcon::COMMAND:
        {
            // Rank chevrons over a command console bar
            for (int i = 0; i < 3; i++)
            {
                float cyy = cy - s * 0.55f + i * s * 0.38f;
                DrawLineEx({cx - s * 0.62f, cyy}, {cx, cyy + s * 0.3f}, 1.8f,
                           Fade(c, 1.0f - i * 0.22f));
                DrawLineEx({cx, cyy + s * 0.3f}, {cx + s * 0.62f, cyy}, 1.8f,
                           Fade(c, 1.0f - i * 0.22f));
            }
            DrawLineEx({cx - s * 0.8f, cy + s * 0.82f}, {cx + s * 0.8f, cy + s * 0.82f}, 1.7f, c);
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy + s * 0.82f), s * 0.11f, c);
            break;
        }
        case ExtIcon::WAVEFORM:
        {
            // Monitoring: a live trace across a framed screen
            DrawRectangleLinesEx({cx - s * 0.95f, cy - s * 0.7f, s * 1.9f, s * 1.4f}, 1.6f, c);
            Vector2 prev = {cx - s * 0.8f, cy};
            for (int i = 1; i <= 24; i++)
            {
                float t = i / 24.0f;
                float amp = (i % 8 < 4) ? 0.42f : 0.2f;
                Vector2 p = {cx - s * 0.8f + t * s * 1.6f,
                             cy - sinf(t * PI * 4.0f) * s * amp};
                DrawLineEx(prev, p, 1.5f, c);
                prev = p;
            }
            DrawLineEx({cx - s * 0.95f, cy}, {cx - s * 0.8f, cy}, 1.2f, Fade(c, 0.5f));
            break;
        }
        case ExtIcon::HAZARD:
        {
            // Radiation trefoil: three blades around a central source
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy), s * 0.19f, c);
            for (int blade = 0; blade < 3; blade++)
            {
                float mid = -PI * 0.5f + blade * (2.0f * PI / 3.0f);
                float halfWidth = 0.52f;
                Vector2 inner1 = {cx + cosf(mid - halfWidth) * s * 0.34f,
                                  cy + sinf(mid - halfWidth) * s * 0.34f};
                Vector2 inner2 = {cx + cosf(mid + halfWidth) * s * 0.34f,
                                  cy + sinf(mid + halfWidth) * s * 0.34f};
                Vector2 outer1 = {cx + cosf(mid - halfWidth) * s * 0.92f,
                                  cy + sinf(mid - halfWidth) * s * 0.92f};
                Vector2 outer2 = {cx + cosf(mid + halfWidth) * s * 0.92f,
                                  cy + sinf(mid + halfWidth) * s * 0.92f};
                DrawLineEx(inner1, outer1, 1.5f, c);
                DrawLineEx(inner2, outer2, 1.5f, c);
                Vector2 prev = outer1;
                for (int i = 1; i <= 6; i++)
                {
                    float a = mid - halfWidth + i / 6.0f * halfWidth * 2.0f;
                    Vector2 p = {cx + cosf(a) * s * 0.92f, cy + sinf(a) * s * 0.92f};
                    DrawLineEx(prev, p, 1.5f, c);
                    prev = p;
                }
            }
            break;
        }


        case ExtIcon::BROADCAST:
        {
            // Publication: transmitter point with expanding wavefronts
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy + s * 0.5f), s * 0.16f, c);
            DrawLineEx({cx, cy + s * 0.5f}, {cx, cy + s * 0.95f}, 1.5f, Fade(c, 0.7f));
            for (int i = 1; i <= 3; i++)
            {
                float r = s * 0.3f * i;
                for (int side = -1; side <= 1; side += 2)
                {
                    Vector2 prev = {0};
                    for (int k = 0; k <= 8; k++)
                    {
                        float a = -PI * 0.5f + side * (0.12f + k / 8.0f * 0.62f) * PI;
                        Vector2 p = {cx + cosf(a) * r, cy + s * 0.5f + sinf(a) * r};
                        if (k > 0) DrawLineEx(prev, p, 1.4f, Fade(c, 0.85f - i * 0.16f));
                        prev = p;
                    }
                }
            }
            break;
        }
    }
}

// Per-module icon lookup for the module list and status segments.
static ExtIcon ExtModuleIcon(const std::string& moduleType)
{
    // Extraction
    if (moduleType == "PROSPECTING") return ExtIcon::RADAR;
    if (moduleType == "EXCAVATION") return ExtIcon::EXCAVATOR;
    if (moduleType == "BENEFICIATION") return ExtIcon::NODES;
    if (moduleType == "OPERATIONS") return ExtIcon::GEAR;
    if (moduleType == "DIRECTIVES") return ExtIcon::CROSSHAIR;

    // Farming
    if (moduleType == "IRRIGATION") return ExtIcon::DROPLET;
    if (moduleType == "GREENHOUSE") return ExtIcon::GREENHOUSE;
    if (moduleType == "HYDROPONICS") return ExtIcon::TRAYS;
    if (moduleType == "HARVEST") return ExtIcon::SHEAF;
    if (moduleType == "STORAGE") return ExtIcon::CRATE;

    // Energy
    if (moduleType == "SOLAR_ARRAY") return ExtIcon::SOLAR_PANEL;
    if (moduleType == "BATTERY") return ExtIcon::BATTERY;
    if (moduleType == "NUCLEAR") return ExtIcon::ATOM;
    if (moduleType == "GRID") return ExtIcon::PYLON;
    if (moduleType == "EMERGENCY") return ExtIcon::BEACON;

    // Manufacture
    if (moduleType == "FABRICATION") return ExtIcon::FURNACE;
    if (moduleType == "ASSEMBLY") return ExtIcon::ROBOT_ARM;
    if (moduleType == "QUALITY") return ExtIcon::MAGNIFIER;
    if (moduleType == "LOGISTICS") return ExtIcon::PALLET;
    if (moduleType == "AUTOMATION") return ExtIcon::CHIP;

    // Research
    if (moduleType == "LABORATORY") return ExtIcon::FLASK;
    if (moduleType == "ANALYSIS") return ExtIcon::CHART;
    if (moduleType == "SIMULATION") return ExtIcon::ORB;
    if (moduleType == "ARCHIVE") return ExtIcon::SERVER_RACK;
    if (moduleType == "PUBLICATION") return ExtIcon::BROADCAST;

    // Construction
    if (moduleType == "SITE_PREP") return ExtIcon::STAKES;
    if (moduleType == "FOUNDATION") return ExtIcon::REBAR;
    if (moduleType == "STRUCTURES") return ExtIcon::GIRDER;
    if (moduleType == "FITOUT") return ExtIcon::FITOUT;
    if (moduleType == "MAINTENANCE") return ExtIcon::WRENCH;

    // Transport
    if (moduleType == "FLEET") return ExtIcon::HAULER;
    if (moduleType == "ROUTING") return ExtIcon::ROUTE_NODES;
    if (moduleType == "DEPOT") return ExtIcon::DEPOT;
    if (moduleType == "SERVICING") return ExtIcon::LIFT;
    if (moduleType == "DISPATCH") return ExtIcon::CLIPBOARD;

    // Communication
    if (moduleType == "ANTENNA") return ExtIcon::DISH;
    if (moduleType == "RELAY") return ExtIcon::RELAY_TOWER;
    if (moduleType == "TELEMETRY") return ExtIcon::WAVEFORM;
    if (moduleType == "ENCRYPTION") return ExtIcon::PADLOCK;
    if (moduleType == "NETWORK") return ExtIcon::MESH;

    // Core
    if (moduleType == "LIFE_SUPPORT") return ExtIcon::LIFE_LOOP;
    if (moduleType == "ROSTER") return ExtIcon::CREW;
    if (moduleType == "COMMAND") return ExtIcon::COMMAND;
    if (moduleType == "MONITORING") return ExtIcon::WAVEFORM;
    if (moduleType == "SAFETY") return ExtIcon::HAZARD;

    return ExtIcon::OVERVIEW;
}

// Unit-type identity for the top bar: icon chip, display title, accent colour.
struct UnitIdentity
{
    ExtIcon icon;
    const char* title;
    Color accent;
};

static UnitIdentity ExtUnitIdentity(const std::string& unitType)
{
    if (unitType == "Extraction")  return {ExtIcon::EXCAVATOR, "EXTRACTION UNIT",  EXT_ACCENT_CYAN};
    if (unitType == "Farming")     return {ExtIcon::GREENHOUSE, "FARMING UNIT",    EXT_ACCENT_GREEN};
    if (unitType == "Energy")      return {ExtIcon::BOLT,       "ENERGY UNIT",     EXT_ACCENT_GOLD};
    if (unitType == "Manufacture") return {ExtIcon::ROBOT_ARM,  "MANUFACTURE UNIT", EXT_ACCENT_CYAN};
    if (unitType == "Research")    return {ExtIcon::ORB,        "RESEARCH UNIT",   EXT_ACCENT_VIOLET};
    if (unitType == "Construction") return {ExtIcon::GIRDER, "CONSTRUCTION UNIT", EXT_ACCENT_GOLD};
    if (unitType == "Transport")   return {ExtIcon::HAULER,     "TRANSPORT UNIT",  EXT_ACCENT_CYAN};
    if (unitType == "Core")        return {ExtIcon::CREW,       "CORE / HABITAT",  EXT_ACCENT_GREEN};
    if (unitType == "Communication") return {ExtIcon::DISH, "COMMUNICATION UNIT", EXT_ACCENT_VIOLET};
    return {ExtIcon::OVERVIEW, "UNIT", EXT_ACCENT_CYAN};
}

// Blueprint plate stamped under the control-panel art, per the UI kit.
static const char* ExtUnitBlueprintTag(const std::string& unitType)
{
    if (unitType == "Extraction")  return "UE-3";
    if (unitType == "Farming")     return "UF-1";
    if (unitType == "Energy")      return "UN-2";
    if (unitType == "Manufacture") return "UM-4";
    if (unitType == "Research")    return "UR-5";
    if (unitType == "Construction") return "UC-6";
    if (unitType == "Transport")   return "UT-7";
    if (unitType == "Core")        return "CR-0";
    if (unitType == "Communication") return "UK-8";
    return "U-0";
}

// Segmented meter (calibration gauge in the kit).
static void ExtDrawSegBar(float x, float y, float w, float h, float value, Color color)
{
    const int segs = 10;
    DrawRectangleRounded({x, y, w, h}, 0.5f, 3, {18, 26, 44, 255});
    DrawRectangleRoundedLinesEx({x, y, w, h}, 0.5f, 3, 1.0f, EXT_PANEL_BORDER);

    float segW = (w - 6.0f) / segs;
    int lit = static_cast<int>(value * segs + 0.5f);
    for (int i = 0; i < lit; i++)
    {
        DrawRectangleRec({x + 3.0f + i * segW + 1.0f, y + 3.0f, segW - 2.0f, h - 6.0f},
                         Fade(color, 0.45f + 0.55f * (i + 1) / segs));
    }
}

// Diagonal hazard stripes clipped to a rectangle (danger button edges).
static void ExtDrawHazardStripes(Rectangle r, Color c)
{
    const float stride = 14.0f;
    DisplayScale_BeginScissor(static_cast<int>(r.x), static_cast<int>(r.y),
                              static_cast<int>(r.width), static_cast<int>(r.height));
    for (float sx = r.x - r.height; sx < r.x + r.width; sx += stride)
    {
        DrawLineEx({sx, r.y + r.height}, {sx + r.height, r.y}, 4.0f, c);
    }
    EndScissorMode();
}

// Double chevron ">>" (action buttons in the kit).
// ---------------------------------------------------------------------------
// Site selection
// ---------------------------------------------------------------------------
// Lives here, below the design tokens and the widget helpers, because it uses
// them. It sat above them for seven months and could reach neither, which is
// most of why it kept the look of the day it was written.

void RenderManager::DrawSiteSelectionView(Camera2D camera, Planet* planet, Vector2 hoveredGridPos,
                                          TimeManager& timeManager) {
    if (!planet) return;

    ResourceManager& rm = planet->GetResourceManager();
    float cellSize = SECT_CORE_RADIUS * 2.0f;

    // One local type scale. The rest of the game reaches its scale through
    // FS()/ExtFS(); that multiplier is tuned for the extraction view's much
    // wider panels and would overflow this 330 px column, so this view keeps
    // its own -- but keeps it in ONE place rather than as fourteen literals.
    const float SS_TITLE = 22.0f;
    const float SS_HEAD  = 13.0f;
    const float SS_BODY  = 12.5f;

    // The ground outside the playfield: the console's own backdrop rather
    // than raw black, so the view reads as one instrument.
    DrawRectangle(0, 0, screenWidth, screenHeight, EXT_SCREEN_BG);

    // --- World-space: the survey map -------------------------------------
    DisplayScale_BeginMode2D(camera);

    if (tilesLoaded)
    {
        RenderMoonSurface();
    }

    // World-space line widths must be divided by zoom or they vanish: at the
    // ~0.28 this view sits at, a 1.0f hairline is a third of a pixel and the
    // cell edges disappeared entirely. Same law as the planet view's lattice.
    float px1 = 1.0f / std::max(camera.zoom, 0.0001f);

    for (int y = 0; y < PLANET_SIZE; y++)
    {
        for (int x = 0; x < PLANET_SIZE; x++)
        {
            auto survey = rm.GetOrbitalSurveyAt(x, y);

            // Composition drives LUMINANCE, hydrogen drives a cool tint --
            // the same reading as before, in the game's palette instead of
            // the lavender it used to mix. Mare (Fe/Ti) is dark and iron
            // warm; highland (Si/Al) is pale; ice-bearing ground goes cyan.
            // These arrive as ABSOLUTE fractions, and they are small: dumped
            // over the whole 20x20 grid, (Si+Al)/2 spans 0.000-0.193 and
            // (Fe+Ti)/2 spans 0.000-0.187. Treating them as 0-1 -- which the
            // first cut of this restyle did -- crushes every cell to within a
            // few levels of black and the map stops distinguishing anything.
            // Normalise against the measured span so the ramp uses its range.
            const float SS_COMPOSITION_SPAN = 0.19f;
            float mare = std::clamp((survey.fePercent + survey.tiPercent) * 0.5f
                                    / SS_COMPOSITION_SPAN, 0.0f, 1.0f);
            float highland = std::clamp((survey.siPercent + survey.alPercent) * 0.5f
                                        / SS_COMPOSITION_SPAN, 0.0f, 1.0f);
            float wet = survey.hydrogenSignal;

            float lum = 0.22f + highland * 0.78f;
            lum *= (1.0f - mare * 0.50f);

            unsigned char r = (unsigned char)std::clamp((lum * 185.0f + mare * 34.0f), 0.0f, 255.0f);
            unsigned char g = (unsigned char)std::clamp((lum * 200.0f + wet * 26.0f), 0.0f, 255.0f);
            unsigned char b = (unsigned char)std::clamp((lum * 220.0f + wet * 75.0f), 0.0f, 255.0f);

            float worldX = x * cellSize;
            float worldY = y * cellSize;
            DrawRectangleRec({worldX, worldY, cellSize, cellSize}, Color{r, g, b, 165});
            DrawRectangleLinesEx({worldX, worldY, cellSize, cellSize}, px1,
                                 Fade(EXT_PANEL_BORDER, 0.7f));
        }
    }

    // The hovered cell. Same cyan as the planet view's hover cell, because it
    // is the same gesture on the same grid one view up -- a different colour
    // here would read as a different kind of thing.
    int hx = static_cast<int>(hoveredGridPos.x);
    int hy = static_cast<int>(hoveredGridPos.y);
    if (hx >= 0 && hx < PLANET_SIZE && hy >= 0 && hy < PLANET_SIZE)
    {
        float wx = hx * cellSize;
        float wy = hy * cellSize;
        DrawRectangleRec({wx, wy, cellSize, cellSize}, Color{120, 200, 255, 30});
        DrawRectangleLinesEx({wx, wy, cellSize, cellSize}, px1 * 2.0f,
                             Color{140, 215, 255, 230});

        // Corner ticks: this is the cell about to be COMMITTED to, so it gets
        // the aiming decoration the plain outline never had.
        float tick = cellSize * 0.30f;
        float tw = px1 * 2.0f;
        Color acc = EXT_ACCENT_GOLD;
        DrawRectangleRec({wx, wy, tick, tw}, acc);
        DrawRectangleRec({wx, wy, tw, tick}, acc);
        DrawRectangleRec({wx + cellSize - tick, wy, tick, tw}, acc);
        DrawRectangleRec({wx + cellSize - tw, wy, tw, tick}, acc);
        DrawRectangleRec({wx, wy + cellSize - tw, tick, tw}, acc);
        DrawRectangleRec({wx, wy + cellSize - tick, tw, tick}, acc);
        DrawRectangleRec({wx + cellSize - tick, wy + cellSize - tw, tick, tw}, acc);
        DrawRectangleRec({wx + cellSize - tw, wy + cellSize - tick, tw, tick}, acc);
    }

    DisplayScale_EndMode2D();

    // --- Screen-space chrome ---------------------------------------------

    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    float sp = 1.0f;

    // Title bar: a panel with a hairline under it, not a flat navy slab.
    DrawRectangle(0, 0, screenWidth, 42, EXT_PANEL_BG);
    DrawRectangle(0, 41, screenWidth, 1, EXT_PANEL_BORDER);
    DrawTextEx(headerFont, "COLONY SITE SELECTION", {20.0f, 10.0f}, SS_TITLE, sp, EXT_TEXT);

    // Key hints: the KEY is the bright token, the verb is the quiet one.
    {
        float kx = (float)(screenWidth - 300);
        auto Key = [&](const char* key, const char* verb) {
            DrawTextEx(bodyFont, key, {kx, 15.0f}, SS_BODY, sp, EXT_ACCENT_CYAN);
            kx += MeasureTextEx(bodyFont, key, SS_BODY, sp).x + 5.0f;
            DrawTextEx(bodyFont, verb, {kx, 15.0f}, SS_BODY, sp, EXT_DIM_TEXT);
            kx += MeasureTextEx(bodyFont, verb, SS_BODY, sp).x + 16.0f;
        };
        Key("ENTER", "confirm");
        Key("ESC", "cancel");
    }

    if (hx >= 0 && hx < PLANET_SIZE && hy >= 0 && hy < PLANET_SIZE)
    {
        auto survey = rm.GetOrbitalSurveyAt(hx, hy);
        SiteArchetype archetype = rm.GetSiteArchetype(hx, hy);

        const char* archetypeNames[] = {
            "MARE INDUSTRIAL", "HIGHLAND CONSTRUCTION", "POLAR VOLATILE",
            "KREEP SCIENTIFIC", "LAVA TUBE", "MIXED"
        };

        float panelX = (float)(screenWidth - 344);
        float panelY = 56.0f;
        float panelW = 332.0f;
        float panelH = 520.0f;

        ExtDrawPanelFrame({panelX, panelY, panelW, panelH});

        float padding = 14.0f;
        float px = panelX + padding;
        float innerW = panelW - padding * 2.0f;
        float yPos = panelY + padding;
        float lineH = 19.0f;

        // A section header and the rule under it -- the structure the rest of
        // the game's panels use to separate instruments.
        auto Section = [&](const char* label) {
            DrawTextEx(headerFont, label, {px, yPos}, SS_HEAD, sp, EXT_HEADER_COLOR);
            yPos += lineH - 3.0f;
            DrawRectangleRec({px, yPos, innerW, 1.0f}, Fade(EXT_PANEL_BORDER, 0.8f));
            yPos += 7.0f;
        };

        // Dim label, bright value: colour and weight carry the grammar, so
        // the eye finds the figure without reading the words. (dark-plating 7a2)
        auto Row = [&](const char* label, const char* value, Color valueColor) {
            DrawTextEx(bodyFont, label, {px, yPos}, SS_BODY, sp, EXT_DIM_TEXT);
            float vw = MeasureTextEx(bodyFont, value, SS_BODY, sp).x;
            DrawTextEx(bodyFont, value, {px + innerW - vw, yPos}, SS_BODY, sp, valueColor);
            yPos += lineH;
        };

        // Segmented gauge, the same widget the extraction panel reads through.
        auto Bar = [&](const char* label, float value, Color color) {
            DrawTextEx(bodyFont, label, {px, yPos + 1.0f}, SS_BODY, sp, EXT_DIM_TEXT);
            const char* pct = TextFormat("%.0f%%", value * 100.0f);
            float pw = MeasureTextEx(bodyFont, pct, SS_BODY, sp).x;
            float barX = px + 34.0f;
            float barW = innerW - 34.0f - pw - 8.0f;
            ExtDrawSegBar(barX, yPos, barW, 12.0f, std::clamp(value, 0.0f, 1.0f), color);
            DrawTextEx(bodyFont, pct, {px + innerW - pw, yPos + 1.0f}, SS_BODY, sp, EXT_TEXT);
            yPos += lineH;
        };

        DrawTextEx(headerFont, TextFormat("CELL %d, %d", hx, hy),
                   {px, yPos}, 15.0f, sp, EXT_TEXT);
        yPos += lineH + 6.0f;

        Section("GAMMA-RAY SPECTROMETER");
        Bar("Fe", survey.fePercent, EXT_ACCENT_GOLD);
        Bar("Ti", survey.tiPercent, EXT_ACCENT_VIOLET);
        Bar("Si", survey.siPercent, EXT_ACCENT_GREEN);
        Bar("Al", survey.alPercent, EXT_ACCENT_CYAN);
        Bar("Ca", survey.caPercent, Color{210, 205, 190, 255});
        Row("Thorium", TextFormat("%.1f ppm", survey.thPpm), EXT_TEXT);
        Row("Potassium", TextFormat("%.0f ppm", survey.kPpm), EXT_TEXT);
        yPos += 6.0f;

        Section("NEUTRON SPECTROMETER");
        Bar("H", survey.hydrogenSignal, EXT_ACCENT_CYAN);
        const char* ice = survey.hydrogenSignal > 0.6f ? "HIGH" :
                          survey.hydrogenSignal > 0.3f ? "MODERATE" : "LOW";
        Color iceColor = survey.hydrogenSignal > 0.6f ? EXT_ACCENT_GREEN :
                         survey.hydrogenSignal > 0.3f ? EXT_ACCENT_GOLD : EXT_ACCENT_RED;
        Row("Ice likelihood", ice, iceColor);
        yPos += 6.0f;

        Section("THERMAL MAPPER");
        Bar("Solar", survey.solarIllumination, EXT_ACCENT_GOLD);
        float dayTemp = -173.0f + survey.solarIllumination * 300.0f;
        float nightTemp = -173.0f + survey.solarIllumination * 20.0f;
        Row("Day / night", TextFormat("%+.0f / %+.0f C", dayTemp, nightTemp), EXT_TEXT);
        yPos += 6.0f;

        Section("SITE ASSESSMENT");
        const char* terrainDesc = survey.terrainSlope < 5.0f ? "Flat" :
                                  survey.terrainSlope < 15.0f ? "Moderate" : "Steep";
        Color terrainColor = survey.terrainSlope < 5.0f ? EXT_ACCENT_GREEN :
                             survey.terrainSlope < 15.0f ? EXT_ACCENT_GOLD : EXT_ACCENT_RED;
        Row("Terrain", TextFormat("%.0f deg  %s", survey.terrainSlope, terrainDesc), terrainColor);

        const char* solarDesc = survey.solarIllumination > 0.7f ? "Excellent" :
                                survey.solarIllumination > 0.4f ? "Good" : "Poor";
        Color solarColor = survey.solarIllumination > 0.7f ? EXT_ACCENT_GREEN :
                           survey.solarIllumination > 0.4f ? EXT_ACCENT_GOLD : EXT_ACCENT_RED;
        Row("Solar access", TextFormat("%.0f%%  %s", survey.solarIllumination * 100.0f, solarDesc),
            solarColor);

        const char* earthDesc = survey.earthVisibility > 0.7f ? "Reliable" :
                                survey.earthVisibility > 0.4f ? "Intermittent" : "Poor";
        Color earthColor = survey.earthVisibility > 0.7f ? EXT_ACCENT_GREEN :
                           survey.earthVisibility > 0.4f ? EXT_ACCENT_GOLD : EXT_ACCENT_RED;
        Row("Earth comms", TextFormat("%.0f%%  %s", survey.earthVisibility * 100.0f, earthDesc),
            earthColor);
        yPos += 8.0f;

        // The verdict. A raised chip rather than a flat blue slab: this is the
        // one line the whole panel exists to produce.
        {
            Rectangle chip = {px, yPos, innerW, 42.0f};
            DrawRectangleRounded(chip, 0.18f, 4, EXT_PANEL_BG2);
            DrawRectangleRoundedLinesEx(chip, 0.18f, 4, 1.0f, Fade(EXT_ACCENT_GOLD, 0.55f));
            DrawRectangleRec({chip.x, chip.y + 6.0f, 2.0f, chip.height - 12.0f}, EXT_ACCENT_GOLD);

            DrawTextEx(headerFont, archetypeNames[static_cast<int>(archetype)],
                       {px + 10.0f, yPos + 6.0f}, SS_HEAD, sp, EXT_ACCENT_GOLD);
            const char* bonusDesc[] = {
                "+20% Fe/Ti extraction",
                "+20% Si/Al extraction",
                "+50% water extraction",
                "+30% Science generation",
                "+15% all production",
                "No special bonus"
            };
            DrawTextEx(bodyFont, bonusDesc[static_cast<int>(archetype)],
                       {px + 10.0f, yPos + 23.0f}, SS_BODY, sp, EXT_DIM_TEXT);
        }
    }

    // Bottom bar, matching the title.
    float bottomY = (float)(screenHeight - 40);
    DrawRectangle(0, (int)bottomY, screenWidth, 40, EXT_PANEL_BG);
    DrawRectangle(0, (int)bottomY, screenWidth, 1, EXT_PANEL_BORDER);
    DrawTextEx(bodyFont, "hover a cell to survey it    ENTER confirms    ESC cancels",
               {20.0f, bottomY + 13.0f}, SS_BODY, sp, EXT_DIM_TEXT);
    DrawTextEx(bodyFont, TextFormat("Day %d", timeManager.GetCurrentDay()),
               {(float)(screenWidth - 90), bottomY + 13.0f}, SS_BODY, sp, EXT_TEXT);
}


static void ExtDrawChevrons(float x, float y, float s, Color c)
{
    for (int i = 0; i < 2; i++)
    {
        float ox = x + i * s * 0.9f;
        DrawLineEx({ox, y - s}, {ox + s * 0.75f, y}, 2.0f, c);
        DrawLineEx({ox + s * 0.75f, y}, {ox, y + s}, 2.0f, c);
    }
}

// One cuboid of the wireframe illustration, in a simple isometric projection.
static void ExtDrawWireBox(Vector2 origin, float scale,
                           float x, float y, float z, float w, float d, float h, Color c)
{
    auto project = [&](float wx, float wy, float wz) -> Vector2
    {
        return {origin.x + (wx - wy) * 0.866f * scale,
                origin.y + (wx + wy) * 0.5f * scale - wz * scale};
    };

    Vector2 p[8] = {
        project(x, y, z),         project(x + w, y, z),
        project(x + w, y + d, z), project(x, y + d, z),
        project(x, y, z + h),         project(x + w, y, z + h),
        project(x + w, y + d, z + h), project(x, y + d, z + h)
    };

    const int edges[12][2] = {
        {0,1},{1,2},{2,3},{3,0}, {4,5},{5,6},{6,7},{7,4}, {0,4},{1,5},{2,6},{3,7}
    };
    for (const auto& e : edges) DrawLineEx(p[e[0]], p[e[1]], 1.0f, c);
}

// Blueprint drawing of the extraction unit (control panel art).
static void ExtDrawWireframeExtraction(Rectangle area, Color c)
{
    Vector2 origin = {area.x + area.width * 0.5f, area.y + area.height * 0.62f};
    float scale = std::min(area.width, area.height) * 0.058f;

    Color dim = Fade(c, 0.35f);
    Color mid = Fade(c, 0.55f);

    // Base platform, processing block, small annex
    ExtDrawWireBox(origin, scale, -4.0f, -4.0f, 0.0f, 8.0f, 8.0f, 0.8f, dim);
    ExtDrawWireBox(origin, scale, -2.8f, -2.2f, 0.8f, 4.2f, 4.2f, 2.0f, mid);
    ExtDrawWireBox(origin, scale, 1.6f, -3.2f, 0.8f, 1.9f, 1.9f, 1.2f, dim);

    // Derrick tower: four legs converging, with cross braces
    auto project = [&](float wx, float wy, float wz) -> Vector2
    {
        return {origin.x + (wx - wy) * 0.866f * scale,
                origin.y + (wx + wy) * 0.5f * scale - wz * scale};
    };
    float baseZ = 2.8f, topZ = 7.2f;
    Vector2 legs[4] = {project(-1.4f, -1.4f, baseZ), project(1.4f, -1.4f, baseZ),
                       project(1.4f, 1.4f, baseZ), project(-1.4f, 1.4f, baseZ)};
    Vector2 apex = project(0.0f, 0.0f, topZ);
    for (const Vector2& leg : legs) DrawLineEx(leg, apex, 1.0f, mid);
    for (int level = 0; level < 3; level++)
    {
        float t = 0.22f + level * 0.26f;
        float half = 1.4f * (1.0f - t);
        float z = baseZ + (topZ - baseZ) * t;
        Vector2 ring[4] = {project(-half, -half, z), project(half, -half, z),
                           project(half, half, z), project(-half, half, z)};
        for (int k = 0; k < 4; k++) DrawLineEx(ring[k], ring[(k + 1) % 4], 1.0f, dim);
    }
    DrawLineEx(apex, {apex.x, apex.y - scale * 1.2f}, 1.0f, mid);
    DrawCircle(static_cast<int>(apex.x), static_cast<int>(apex.y - scale * 1.4f), 1.5f, c);
}

// Blueprint of the farming unit: platform with a row of arched grow houses.
static void ExtDrawWireframeFarming(Rectangle area, Color c)
{
    Vector2 origin = {area.x + area.width * 0.5f, area.y + area.height * 0.62f};
    float scale = std::min(area.width, area.height) * 0.058f;
    Color dim = Fade(c, 0.35f);
    Color mid = Fade(c, 0.55f);

    auto project = [&](float wx, float wy, float wz) -> Vector2
    {
        return {origin.x + (wx - wy) * 0.866f * scale,
                origin.y + (wx + wy) * 0.5f * scale - wz * scale};
    };

    ExtDrawWireBox(origin, scale, -4.0f, -4.0f, 0.0f, 8.0f, 8.0f, 0.8f, dim);

    // Three barrel-vault greenhouses running along the platform. The arch rises
    // ~3 units so it reads at the control panel's small art size.
    for (int bay = 0; bay < 3; bay++)
    {
        float bx = -3.4f + bay * 2.4f;
        const float span = 2.0f;
        Vector2 prevNear = project(bx, -3.0f, 0.8f);
        Vector2 prevFar = project(bx, 3.0f, 0.8f);
        for (int i = 1; i <= 10; i++)
        {
            float t = i / 10.0f;
            float ax = bx + t * span;
            float az = 0.8f + sinf(t * PI) * 3.0f;
            Vector2 near2 = project(ax, -3.0f, az);
            Vector2 far2 = project(ax, 3.0f, az);
            DrawLineEx(prevNear, near2, 1.0f, mid);
            DrawLineEx(prevFar, far2, 1.0f, dim);
            prevNear = near2;
            prevFar = far2;
        }
        // Ridge and eaves running the length of the bay
        DrawLineEx(project(bx + span * 0.5f, -3.0f, 3.8f),
                   project(bx + span * 0.5f, 3.0f, 3.8f), 1.0f, mid);
        DrawLineEx(project(bx, -3.0f, 0.8f), project(bx, 3.0f, 0.8f), 1.0f, dim);
        DrawLineEx(project(bx + span, -3.0f, 0.8f), project(bx + span, 3.0f, 0.8f), 1.0f, dim);
    }

    // Irrigation mast with a sprinkler head
    Vector2 mastBase = project(3.4f, 3.2f, 0.8f);
    Vector2 mastTop = project(3.4f, 3.2f, 4.4f);
    DrawLineEx(mastBase, mastTop, 1.0f, mid);
    DrawCircle(static_cast<int>(mastTop.x), static_cast<int>(mastTop.y), 1.5f, c);
    for (int i = -1; i <= 1; i++)
    {
        DrawLineEx(mastTop, project(3.4f + i * 1.4f, 3.2f - 1.2f, 3.5f), 1.0f, dim);
    }
}

// Blueprint of the energy unit: solar field, reactor drum, transmission mast.
static void ExtDrawWireframeEnergy(Rectangle area, Color c)
{
    Vector2 origin = {area.x + area.width * 0.5f, area.y + area.height * 0.62f};
    float scale = std::min(area.width, area.height) * 0.058f;
    Color dim = Fade(c, 0.35f);
    Color mid = Fade(c, 0.55f);

    auto project = [&](float wx, float wy, float wz) -> Vector2
    {
        return {origin.x + (wx - wy) * 0.866f * scale,
                origin.y + (wx + wy) * 0.5f * scale - wz * scale};
    };

    ExtDrawWireBox(origin, scale, -4.0f, -4.0f, 0.0f, 8.0f, 8.0f, 0.8f, dim);

    // Tilted solar panels in two rows
    for (int row = 0; row < 2; row++)
    {
        for (int col = 0; col < 3; col++)
        {
            float sx = -3.4f + col * 1.7f;
            float sy = -3.0f + row * 1.9f;
            Vector2 lo1 = project(sx, sy, 0.8f);
            Vector2 lo2 = project(sx + 1.3f, sy, 0.8f);
            Vector2 hi1 = project(sx, sy + 0.1f, 2.0f);
            Vector2 hi2 = project(sx + 1.3f, sy + 0.1f, 2.0f);
            DrawLineEx(lo1, lo2, 1.0f, dim);
            DrawLineEx(hi1, hi2, 1.0f, mid);
            DrawLineEx(lo1, hi1, 1.0f, mid);
            DrawLineEx(lo2, hi2, 1.0f, mid);
        }
    }

    // Reactor containment drum
    for (int ring = 0; ring < 4; ring++)
    {
        float rz = 0.8f + ring * 1.1f;
        Vector2 prev = {0};
        for (int i = 0; i <= 16; i++)
        {
            float a = i / 16.0f * 2.0f * PI;
            Vector2 p = project(2.4f + cosf(a) * 1.3f, 2.4f + sinf(a) * 1.3f, rz);
            if (i > 0) DrawLineEx(prev, p, 1.0f, ring == 3 ? mid : dim);
            prev = p;
        }
    }
    DrawLineEx(project(1.1f, 2.4f, 0.8f), project(1.1f, 2.4f, 4.1f), 1.0f, mid);
    DrawLineEx(project(3.7f, 2.4f, 0.8f), project(3.7f, 2.4f, 4.1f), 1.0f, mid);

    // Transmission mast with cross-arms
    Vector2 mastBase = project(-3.2f, 3.2f, 0.8f);
    Vector2 mastTop = project(-3.2f, 3.2f, 5.6f);
    DrawLineEx(mastBase, mastTop, 1.0f, mid);
    for (int i = 0; i < 2; i++)
    {
        float az = 3.6f + i * 1.2f;
        DrawLineEx(project(-4.4f, 3.2f, az), project(-2.0f, 3.2f, az), 1.0f, dim);
    }
    DrawCircle(static_cast<int>(mastTop.x), static_cast<int>(mastTop.y), 1.5f, c);
}

// Blueprint of the manufacture unit: shop floor, gantry, stack of finished goods.
static void ExtDrawWireframeManufacture(Rectangle area, Color c)
{
    Vector2 origin = {area.x + area.width * 0.5f, area.y + area.height * 0.62f};
    float scale = std::min(area.width, area.height) * 0.058f;
    Color dim = Fade(c, 0.35f);
    Color mid = Fade(c, 0.55f);

    auto project = [&](float wx, float wy, float wz) -> Vector2
    {
        return {origin.x + (wx - wy) * 0.866f * scale,
                origin.y + (wx + wy) * 0.5f * scale - wz * scale};
    };

    ExtDrawWireBox(origin, scale, -4.0f, -4.0f, 0.0f, 8.0f, 8.0f, 0.8f, dim);

    // Main shop hall with a saw-tooth roof
    ExtDrawWireBox(origin, scale, -3.4f, -3.0f, 0.8f, 5.2f, 4.2f, 2.6f, mid);
    for (int tooth = 0; tooth < 3; tooth++)
    {
        float tx = -3.2f + tooth * 1.7f;
        DrawLineEx(project(tx, -3.0f, 3.4f), project(tx + 0.9f, -3.0f, 4.3f), 1.0f, mid);
        DrawLineEx(project(tx + 0.9f, -3.0f, 4.3f), project(tx + 0.9f, -3.0f, 3.4f), 1.0f, dim);
        DrawLineEx(project(tx, 1.2f, 3.4f), project(tx + 0.9f, 1.2f, 4.3f), 1.0f, dim);
        DrawLineEx(project(tx + 0.9f, -3.0f, 4.3f), project(tx + 0.9f, 1.2f, 4.3f), 1.0f, dim);
    }

    // Overhead gantry crane spanning the yard
    DrawLineEx(project(-3.6f, 2.4f, 0.8f), project(-3.6f, 2.4f, 3.6f), 1.0f, mid);
    DrawLineEx(project(3.6f, 2.4f, 0.8f), project(3.6f, 2.4f, 3.6f), 1.0f, mid);
    DrawLineEx(project(-3.6f, 2.4f, 3.6f), project(3.6f, 2.4f, 3.6f), 1.0f, mid);
    DrawLineEx(project(0.6f, 2.4f, 3.6f), project(0.6f, 2.4f, 2.2f), 1.0f, dim);

    // Palletised output stacked in the yard
    ExtDrawWireBox(origin, scale, 2.0f, -2.6f, 0.8f, 1.5f, 1.5f, 1.1f, mid);
    ExtDrawWireBox(origin, scale, 2.0f, -2.6f, 1.9f, 1.5f, 1.5f, 0.9f, dim);
    ExtDrawWireBox(origin, scale, 2.2f, -0.7f, 0.8f, 1.1f, 1.1f, 0.8f, dim);
}

// Blueprint of the research unit: lab block under an observation dome.
static void ExtDrawWireframeResearch(Rectangle area, Color c)
{
    Vector2 origin = {area.x + area.width * 0.5f, area.y + area.height * 0.62f};
    float scale = std::min(area.width, area.height) * 0.058f;
    Color dim = Fade(c, 0.35f);
    Color mid = Fade(c, 0.55f);

    auto project = [&](float wx, float wy, float wz) -> Vector2
    {
        return {origin.x + (wx - wy) * 0.866f * scale,
                origin.y + (wx + wy) * 0.5f * scale - wz * scale};
    };

    ExtDrawWireBox(origin, scale, -4.0f, -4.0f, 0.0f, 8.0f, 8.0f, 0.8f, dim);
    ExtDrawWireBox(origin, scale, -3.0f, -3.0f, 0.8f, 6.0f, 6.0f, 1.6f, mid);

    // Geodesic observation dome: latitude rings plus meridians
    const float domeR = 2.6f;
    const float domeZ = 2.4f;
    for (int ring = 1; ring <= 3; ring++)
    {
        float t = ring / 4.0f;
        float rr = domeR * cosf(t * PI * 0.5f);
        float rz = domeZ + domeR * sinf(t * PI * 0.5f);
        Vector2 prev = {0};
        for (int i = 0; i <= 20; i++)
        {
            float a = i / 20.0f * 2.0f * PI;
            Vector2 p = project(cosf(a) * rr, sinf(a) * rr, rz);
            if (i > 0) DrawLineEx(prev, p, 1.0f, ring == 1 ? mid : dim);
            prev = p;
        }
    }
    Vector2 apex = project(0.0f, 0.0f, domeZ + domeR);
    for (int m = 0; m < 6; m++)
    {
        float a = m / 6.0f * 2.0f * PI;
        Vector2 prev = project(cosf(a) * domeR, sinf(a) * domeR, domeZ);
        for (int i = 1; i <= 6; i++)
        {
            float t = i / 6.0f;
            float rr = domeR * cosf(t * PI * 0.5f);
            float rz = domeZ + domeR * sinf(t * PI * 0.5f);
            Vector2 p = project(cosf(a) * rr, sinf(a) * rr, rz);
            DrawLineEx(prev, p, 1.0f, dim);
            prev = p;
        }
    }
    DrawCircle(static_cast<int>(apex.x), static_cast<int>(apex.y), 1.5f, c);

    // Dish antenna on the corner of the lab block
    Vector2 dishBase = project(3.2f, 3.2f, 0.8f);
    Vector2 dishTop = project(3.2f, 3.2f, 3.0f);
    DrawLineEx(dishBase, dishTop, 1.0f, mid);
    Vector2 prevRim = {0};
    for (int i = 0; i <= 12; i++)
    {
        float a = i / 12.0f * PI;
        Vector2 p = project(3.2f + cosf(a) * 1.0f, 3.2f, 3.0f + sinf(a) * 1.0f);
        if (i > 0) DrawLineEx(prevRim, p, 1.0f, dim);
        prevRim = p;
    }
    DrawLineEx(project(2.2f, 3.2f, 3.0f), project(4.2f, 3.2f, 3.0f), 1.0f, mid);
}

// Blueprint of the construction unit: tower crane over a half-built frame.
static void ExtDrawWireframeConstruction(Rectangle area, Color c)
{
    Vector2 origin = {area.x + area.width * 0.5f, area.y + area.height * 0.62f};
    float scale = std::min(area.width, area.height) * 0.058f;
    Color dim = Fade(c, 0.35f);
    Color mid = Fade(c, 0.55f);

    auto project = [&](float wx, float wy, float wz) -> Vector2
    {
        return {origin.x + (wx - wy) * 0.866f * scale,
                origin.y + (wx + wy) * 0.5f * scale - wz * scale};
    };

    ExtDrawWireBox(origin, scale, -4.0f, -4.0f, 0.0f, 8.0f, 8.0f, 0.8f, dim);

    // Structure under construction: three storeys, the top one only a frame
    ExtDrawWireBox(origin, scale, -3.0f, -2.4f, 0.8f, 3.6f, 3.6f, 1.3f, mid);
    ExtDrawWireBox(origin, scale, -3.0f, -2.4f, 2.1f, 3.6f, 3.6f, 1.3f, mid);
    for (int corner = 0; corner < 4; corner++)
    {
        float px2 = (corner == 0 || corner == 3) ? -3.0f : 0.6f;
        float py2 = (corner < 2) ? -2.4f : 1.2f;
        DrawLineEx(project(px2, py2, 3.4f), project(px2, py2, 4.7f), 1.0f, dim);
    }
    DrawLineEx(project(-3.0f, -2.4f, 4.7f), project(0.6f, -2.4f, 4.7f), 1.0f, dim);
    DrawLineEx(project(-3.0f, 1.2f, 4.7f), project(0.6f, 1.2f, 4.7f), 1.0f, dim);

    // Tower crane: mast, horizontal jib, counter-jib, and hook line
    Vector2 mastBase = project(2.8f, 2.8f, 0.8f);
    Vector2 mastTop = project(2.8f, 2.8f, 7.0f);
    DrawLineEx(mastBase, mastTop, 1.4f, mid);
    for (int i = 1; i < 5; i++)
    {
        float z = 0.8f + i * 1.24f;
        DrawLineEx(project(2.4f, 2.8f, z), project(3.2f, 2.8f, z), 1.0f, dim);
    }
    Vector2 jibEnd = project(-2.6f, 2.8f, 7.0f);
    Vector2 counterEnd = project(4.6f, 2.8f, 7.0f);
    DrawLineEx(mastTop, jibEnd, 1.2f, mid);
    DrawLineEx(mastTop, counterEnd, 1.2f, dim);
    DrawLineEx({mastTop.x, mastTop.y - scale * 1.1f}, jibEnd, 1.0f, dim);
    DrawLineEx({mastTop.x, mastTop.y - scale * 1.1f}, counterEnd, 1.0f, dim);
    DrawLineEx(mastTop, {mastTop.x, mastTop.y - scale * 1.1f}, 1.0f, mid);

    // Hook and suspended load
    Vector2 hookTop = project(-1.2f, 2.8f, 7.0f);
    Vector2 hookBottom = project(-1.2f, 2.8f, 4.0f);
    DrawLineEx(hookTop, hookBottom, 1.0f, mid);
    ExtDrawWireBox(origin, scale, -1.7f, 2.3f, 3.2f, 1.0f, 1.0f, 0.8f, c);
}

// Blueprint of the transport unit: depot shed, apron loop, and parked haulers.
static void ExtDrawWireframeTransport(Rectangle area, Color c)
{
    Vector2 origin = {area.x + area.width * 0.5f, area.y + area.height * 0.62f};
    float scale = std::min(area.width, area.height) * 0.058f;
    Color dim = Fade(c, 0.35f);
    Color mid = Fade(c, 0.55f);

    auto project = [&](float wx, float wy, float wz) -> Vector2
    {
        return {origin.x + (wx - wy) * 0.866f * scale,
                origin.y + (wx + wy) * 0.5f * scale - wz * scale};
    };

    ExtDrawWireBox(origin, scale, -4.0f, -4.0f, 0.0f, 8.0f, 8.0f, 0.8f, dim);

    // Depot shed with three open bays along the front
    ExtDrawWireBox(origin, scale, -3.4f, -3.2f, 0.8f, 5.0f, 2.6f, 2.2f, mid);
    for (int bay = 0; bay < 3; bay++)
    {
        float bx = -3.0f + bay * 1.6f;
        DrawLineEx(project(bx, -0.6f, 0.8f), project(bx, -0.6f, 2.4f), 1.0f, dim);
        DrawLineEx(project(bx + 1.1f, -0.6f, 0.8f), project(bx + 1.1f, -0.6f, 2.4f), 1.0f, dim);
        DrawLineEx(project(bx, -0.6f, 2.4f), project(bx + 1.1f, -0.6f, 2.4f), 1.0f, dim);
    }

    // Apron loop road in front of the bays
    Vector2 prev = {0};
    for (int i = 0; i <= 28; i++)
    {
        float a = i / 28.0f * 2.0f * PI;
        Vector2 p = project(0.2f + cosf(a) * 2.9f, 1.8f + sinf(a) * 1.7f, 0.8f);
        if (i > 0) DrawLineEx(prev, p, 1.0f, mid);
        prev = p;
    }

    // Two haulers on the apron, one boxier than the other
    ExtDrawWireBox(origin, scale, -1.6f, 2.6f, 0.8f, 1.6f, 0.9f, 0.9f, c);
    ExtDrawWireBox(origin, scale, 1.6f, 0.4f, 0.8f, 1.3f, 0.8f, 0.7f, mid);
}

// Blueprint of the Core: pressurised dome with habitat modules and an airlock.
static void ExtDrawWireframeCore(Rectangle area, Color c)
{
    Vector2 origin = {area.x + area.width * 0.5f, area.y + area.height * 0.62f};
    float scale = std::min(area.width, area.height) * 0.058f;
    Color dim = Fade(c, 0.35f);
    Color mid = Fade(c, 0.55f);

    auto project = [&](float wx, float wy, float wz) -> Vector2
    {
        return {origin.x + (wx - wy) * 0.866f * scale,
                origin.y + (wx + wy) * 0.5f * scale - wz * scale};
    };

    ExtDrawWireBox(origin, scale, -4.0f, -4.0f, 0.0f, 8.0f, 8.0f, 0.8f, dim);

    // Regolith berm ringing the dome -- the radiation shielding
    Vector2 prevBerm = {0};
    for (int i = 0; i <= 28; i++)
    {
        float a = i / 28.0f * 2.0f * PI;
        Vector2 p = project(cosf(a) * 3.5f, sinf(a) * 3.5f, 1.1f);
        if (i > 0) DrawLineEx(prevBerm, p, 1.0f, dim);
        prevBerm = p;
    }

    // Main pressurised dome: latitude rings plus meridians
    const float domeR = 2.7f;
    const float domeZ = 0.8f;
    for (int ring = 0; ring < 3; ring++)
    {
        float t = ring / 3.0f;
        float rr = domeR * cosf(t * PI * 0.5f);
        float rz = domeZ + domeR * sinf(t * PI * 0.5f);
        Vector2 prev = {0};
        for (int i = 0; i <= 24; i++)
        {
            float a = i / 24.0f * 2.0f * PI;
            Vector2 p = project(cosf(a) * rr, sinf(a) * rr, rz);
            if (i > 0) DrawLineEx(prev, p, 1.0f, ring == 0 ? mid : dim);
            prev = p;
        }
    }
    Vector2 apex = project(0.0f, 0.0f, domeZ + domeR);
    for (int m = 0; m < 6; m++)
    {
        float a = m / 6.0f * 2.0f * PI;
        Vector2 prev = project(cosf(a) * domeR, sinf(a) * domeR, domeZ);
        for (int i = 1; i <= 6; i++)
        {
            float t = i / 6.0f;
            float rr = domeR * cosf(t * PI * 0.5f);
            float rz = domeZ + domeR * sinf(t * PI * 0.5f);
            Vector2 p = project(cosf(a) * rr, sinf(a) * rr, rz);
            DrawLineEx(prev, p, 1.0f, mid);
            prev = p;
        }
    }
    DrawCircle(static_cast<int>(apex.x), static_cast<int>(apex.y), 1.5f, c);

    // Airlock vestibule and connecting tunnel to the ring
    ExtDrawWireBox(origin, scale, 2.4f, -0.7f, 0.8f, 1.5f, 1.4f, 1.2f, mid);
    DrawLineEx(project(2.4f, 0.0f, 1.4f), project(1.6f, 0.0f, 1.4f), 1.0f, mid);
    DrawLineEx(project(2.4f, -0.7f, 1.4f), project(1.6f, -0.7f, 1.4f), 1.0f, dim);

    // Life-support plant: two tanks and a radiator panel
    ExtDrawWireBox(origin, scale, -3.6f, 1.6f, 0.8f, 0.9f, 0.9f, 1.6f, dim);
    ExtDrawWireBox(origin, scale, -2.4f, 1.9f, 0.8f, 0.8f, 0.8f, 1.3f, dim);
    for (int fin = 0; fin < 4; fin++)
    {
        float fx = -3.4f + fin * 0.42f;
        DrawLineEx(project(fx, -2.6f, 0.8f), project(fx, -2.6f, 2.1f), 1.0f, dim);
    }
    DrawLineEx(project(-3.4f, -2.6f, 2.1f), project(-2.14f, -2.6f, 2.1f), 1.0f, mid);
}

static void ExtDrawWireframeCommunication(Rectangle area, Color c)
{
    Vector2 origin = {area.x + area.width * 0.5f, area.y + area.height * 0.62f};
    float scale = std::min(area.width, area.height) * 0.058f;
    Color dim = Fade(c, 0.35f);
    Color mid = Fade(c, 0.55f);

    auto project = [&](float wx, float wy, float wz) -> Vector2
    {
        return {origin.x + (wx - wy) * 0.866f * scale,
                origin.y + (wx + wy) * 0.5f * scale - wz * scale};
    };

    ExtDrawWireBox(origin, scale, -4.0f, -4.0f, 0.0f, 8.0f, 8.0f, 0.8f, dim);
    ExtDrawWireBox(origin, scale, -2.6f, -1.4f, 0.8f, 3.0f, 3.0f, 1.2f, mid);

    // Steerable dish: concentric rings on a tilted axis, on a pedestal
    Vector2 dishCentre = {-1.1f, 0.1f};
    float dishZ = 4.4f;
    DrawLineEx(project(dishCentre.x, dishCentre.y, 2.0f),
               project(dishCentre.x, dishCentre.y, dishZ), 1.3f, mid);
    for (int ring = 1; ring <= 3; ring++)
    {
        float rr = 0.62f * ring;
        Vector2 prev = {0};
        for (int i = 0; i <= 20; i++)
        {
            float a = i / 20.0f * 2.0f * PI;
            // Tilt the dish face back by squashing one axis and lifting with it
            Vector2 p = project(dishCentre.x + cosf(a) * rr,
                                dishCentre.y + sinf(a) * rr * 0.45f,
                                dishZ + sinf(a) * rr * 0.72f);
            if (i > 0) DrawLineEx(prev, p, 1.0f, ring == 3 ? mid : dim);
            prev = p;
        }
    }
    DrawCircle(static_cast<int>(project(dishCentre.x, dishCentre.y, dishZ).x),
               static_cast<int>(project(dishCentre.x, dishCentre.y, dishZ).y), 1.5f, c);

    // Relay mast array of three guyed poles at descending heights
    for (int m = 0; m < 3; m++)
    {
        float mx = 1.4f + m * 1.1f;
        float my = 2.6f - m * 0.7f;
        float mz = 5.4f - m * 1.1f;
        Vector2 base = project(mx, my, 0.8f);
        Vector2 top = project(mx, my, mz);
        DrawLineEx(base, top, 1.1f, mid);
        DrawCircle(static_cast<int>(top.x), static_cast<int>(top.y), 1.3f, c);
        for (int guy = -1; guy <= 1; guy += 2)
        {
            DrawLineEx(top, project(mx + guy * 0.8f, my + guy * 0.5f, 0.8f), 1.0f, dim);
        }
    }
}

// Control-panel blueprint art, chosen by unit type.
static void ExtDrawWireframeUnit(Rectangle area, Color c, const std::string& unitType)
{
    if (unitType == "Farming")           ExtDrawWireframeFarming(area, c);
    else if (unitType == "Energy")       ExtDrawWireframeEnergy(area, c);
    else if (unitType == "Manufacture")  ExtDrawWireframeManufacture(area, c);
    else if (unitType == "Research")     ExtDrawWireframeResearch(area, c);
    else if (unitType == "Construction") ExtDrawWireframeConstruction(area, c);
    else if (unitType == "Transport")    ExtDrawWireframeTransport(area, c);
    else if (unitType == "Core")         ExtDrawWireframeCore(area, c);
    else if (unitType == "Communication") ExtDrawWireframeCommunication(area, c);
    else                                 ExtDrawWireframeExtraction(area, c);
}

// ============================================================================

/* ---------------------------------------------------------------------------
   THE CONSOLE'S FEED
   ---------------------------------------------------------------------------
   Everything the ported console needs from the game, refilled each frame.
   colony_c2d is C and knows nothing about SurveyTool, ProspectingSystem or
   any of it, so this is where a game concept becomes a plain-C row -- the
   icon included, because which picture stands for a penetrometer is knowledge
   about the tool, not about the rack.
   --------------------------------------------------------------------------- */
static TRIcon SurveyToolIcon(SurveyTool tool)
{
    switch (tool)
    {
        case SurveyTool::DRILL:        return TR_ICON_DRILL_STRIPED;
        case SurveyTool::SWEEP:        return TR_ICON_ROVER;   // a body on wheels
        case SurveyTool::SEISMIC:      return TR_ICON_SEISMIC_WIDE;
        case SurveyTool::GPR:          return TR_ICON_SONAR;   // a radiating face
        // The ported icon set has no needle-and-collar. Unbuilt, so it draws
        // as an empty bay and never needs one; give it one when it is built.
        case SurveyTool::PENETROMETER: return TR_ICON_NONE;
        default:                       return TR_ICON_NONE;
    }
}

static const char* SurveyToolKind(SurveyToolMark mark)
{
    return mark == SurveyToolMark::POINT ? "Point" : "Line";
}

/* The block samples the ground the console generates. Depth comes back as a
   fraction of the column, which is the only unit Holo3D has -- it draws
   everything as depth/columnM and so does SurveyBlock. */
static float SurveyGroundDepth01(void* ctx, int boundary, float u, float v)
{
    const SurveyGround* g = static_cast<const SurveyGround*>(ctx);
    return g->SampleDepth(boundary, u, v) / g->ColumnM();
}

static void FeedSurveyConsole(ProspectingSystem* ps, SurveyDashState* dash,
                              const char* unitMessage)
{
    SurveyDashFeed feed = {};
    feed.unitMessage = unitMessage;
    feed.tier = ps->GetTier();
    feed.toolCount = static_cast<int>(SurveyTool::COUNT);
    if (feed.toolCount > SURVEY_DASH_TOOLS_MAX) feed.toolCount = SURVEY_DASH_TOOLS_MAX;

    for (int i = 0; i < feed.toolCount; i++)
    {
        const SurveyTool t = static_cast<SurveyTool>(i);
        const SurveyToolInfo& info = SurveyToolOf(t);
        feed.tool[i].name  = info.name;
        feed.tool[i].kind  = SurveyToolKind(info.mark);
        feed.tool[i].icon  = SurveyToolIcon(t);
        feed.tool[i].built = info.built;
        feed.tool[i].isDrill = (t == SurveyTool::DRILL);
    }
    feed.selectedTool = static_cast<int>(ps->Survey().SelectedTool());

    /* THE GROUND. SurveyGround's four beds are the game's four depth layers
       (P4), and its interfaces already carry the error model -- each one is
       wrong by an amount scaled by 1 - confidence -- so the block is an
       ESTIMATE that re-fits itself as holes land, with no code here for the
       effect. */
    SurveyConsole& console = ps->Survey();
    const SurveyGround& ground = console.Ground();

    feed.knowledge      = &dash->own;
    feed.bedCount       = SURVEY_BEDS;
    feed.groundAt       = SurveyGroundDepth01;
    feed.groundCtx      = const_cast<SurveyGround*>(&ground);
    feed.groundRevision = console.GroundRevision();

    /* The bed text is only drawn behind hud->callouts, which this console
       leaves off -- but a bed labelled "0 - 200 m" when it is 0 - 12 m is a
       lie waiting for someone to switch them on. The names are the strata the
       drill bar already draws; the ranges are the ground's own interfaces. */
    static char rangeBuf[SURVEY_BEDS][24];
    const DrillStratum* strata = DrillSim_Strata();
    for (int k = 0; k < SURVEY_BEDS; k++)
    {
        snprintf(rangeBuf[k], sizeof(rangeBuf[k]), "%d - %d m",
                 static_cast<int>(ground.EdgeM(k) + 0.5f),
                 static_cast<int>(ground.EdgeM(k + 1) + 0.5f));
        feed.bedText[k].name  = strata[k].name;
        feed.bedText[k].range = rangeBuf[k];
    }

    SurveyDash_Feed(dash, &feed);
}

/* Which modules the survey console owns. Prospecting today; excavation when
   its panel is ported, because the two share the block and must not disagree
   about the ground. Everything else keeps the three-column unit view. */
static bool SurveyConsoleModule(Unit* unit)
{
    if (!unit || !unit->IsInModuleView()) return false;
    const auto& modules = unit->GetModules();
    const int idx = unit->GetSelectedModuleIndex();
    if (idx < 0 || idx >= static_cast<int>(modules.size())) return false;
    return modules[idx].moduleType == "PROSPECTING" && unit->HasProspectingSystem();
}

void RenderManager::DrawModularUnitView(Unit* unit, TimeManager& timeManager)
{
    // Full dark background
    DrawRectangle(0, 0, screenWidth, screenHeight, EXT_SCREEN_BG);

    /* THE SURVEY CONSOLE TAKES THE WHOLE WINDOW under one header (A3). It is
       not a centre panel with chrome either side of it: the unit's bar, the
       module selector and the unit's actions are one header, and the status
       strip and message bar under the console are gone -- which is what pays
       for the block being the size it is. Scoped to prospecting (and, when it
       is ported, excavation) by the design's own decision 7 -- the look does
       not propagate to the other modules yet, so every other module still
       draws the three-column view between the two bars. */
    if (SurveyConsoleModule(unit))
    {
        DrawSurveyHeader(unit, timeManager);
        /* The ported console (src/ui/), drawn in its own fixed 1536x796
           design space and fitted in: 1280 x 664 takes it at 0.833 with
           nothing to spare. */
        Rectangle console = { 0.0f, static_cast<float>(EXT_TOP_BAR_H),
                              static_cast<float>(screenWidth),
                              static_cast<float>(screenHeight - EXT_TOP_BAR_H) };
        /* The console's state belongs to the MODULE, not to the renderer:
           each prospecting unit keeps its own hole, log and turned block,
           and finds them again when the player comes back to it. */
        ProspectingSystem* ps = unit->GetProspectingSystem();
        SurveyDashState* dash = &ps->Dash();
        /* Regenerates the ground when a hole has landed since the last frame.
           Nothing has called this since the old panel became unreachable, so
           the block could not have re-fitted even if it had been reading the
           real ground. */
        ps->Survey().Step(GetFrameTime());
        /* the unit's message, while it is showing: it has no bar of its own
           under the console any more, so it goes into the console's log */
        const UIMessage& um = unit->GetCurrentMessage();
        FeedSurveyConsole(ps, dash, (um.opacity > 0.0f && !um.text.empty()) ? um.text.c_str() : nullptr);
        /* ColonyGetMousePosition, not raylib's: on a touch screen the shell
           publishes the last touch and never clears it, so a tap reads as a
           hover that stays -- which is the only hover a phone has. Read
           BEFORE the draw, so the tag on the pointer is this frame's. */
        const Vector2 mouse = ColonyGetMousePosition();
        SurveyDash_Hover(dash, console, mouse);
        SurveyDash_Draw(dash, console, GetFrameTime());

        /* IMGUI, like the rest of this file: the console's input is handled
           here, next to its draw. Every hit test goes through design space --
           SurveyDash_* take screen points and convert internally, because
           hit-testing in screen space is the mistake the port spec names. */
        ApplyPointer(CheckCollisionPointRec(mouse, console) ? SurveyDash_Cursor(dash) : SDC_ARROW);
        if (CheckCollisionPointRec(mouse, console))
        {
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) SurveyDash_Press(dash, console, mouse);
            /* the wheel scrolls the log; the block neither zooms nor tilts */
            const float wheel = GetMouseWheelMove();
            if (wheel != 0.0f) SurveyDash_Wheel(dash, console, mouse, wheel);
            if (IsMouseButtonDown(MOUSE_BUTTON_LEFT))
            {
                const Vector2 d = DisplayScale_MouseDelta();
                if (d.x != 0.0f || d.y != 0.0f) SurveyDash_Drag(dash, console, d);
            }
        }
        if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) SurveyDash_Release(dash, console, mouse);
        /* the secondary button undoes the last choice (the web shell keeps
           the browser's context menu off the canvas) */
        if (CheckCollisionPointRec(mouse, console) && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))
            SurveyDash_Cancel(dash);

        /* The game owns the selection: the console reports the bay, we set it,
           and the next frame's feed hands it back. */
        const int picked = SurveyDash_TakeToolPick(dash);
        if (picked >= 0 && picked < static_cast<int>(SurveyTool::COUNT))
            ps->Survey().SelectTool(static_cast<SurveyTool>(picked));
        return;
    }

    DrawUnitTopBar(unit, timeManager);
    DrawUnitBottomBar(unit);

    DrawUnitModuleList(unit);
    DrawUnitModuleCenter(unit);
    DrawUnitControlPanel(unit);

    // Update message fade (done in unit since it owns the state)
    // The unit still handles UpdateMessage in its own Update/Draw cycle
}

void RenderManager::DrawUnitTopBar(Unit* unit, TimeManager& timeManager)
{
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    float sp = 1.0f;

    DrawRectangle(0, 0, screenWidth, EXT_TOP_BAR_H, EXT_PANEL_BG);
    DrawLine(0, EXT_TOP_BAR_H, screenWidth, EXT_TOP_BAR_H, EXT_PANEL_BORDER);

    float midY = EXT_TOP_BAR_H / 2.0f;

    UnitIdentity identity = ExtUnitIdentity(unit->GetUnitType());

    // Unit icon chip
    Rectangle chip = {14.0f, midY - 16.0f, 32.0f, 32.0f};
    DrawRectangleRounded(chip, 0.3f, 4, EXT_PANEL_BG2);
    DrawRectangleRoundedLinesEx(chip, 0.3f, 4, 1.0f, EXT_PANEL_BORDER);
    ExtDrawIcon(identity.icon, chip.x + 16.0f, chip.y + 16.0f, 9.0f, identity.accent);

    // Unit title + status, measured so they never collide
    float titleSize = FS(18.0f);
    const char* title = identity.title;
    float titleX = chip.x + chip.width + 14.0f;
    Vector2 titleDim = MeasureTextEx(headerFont, title, titleSize, sp);
    DrawTextEx(headerFont, title, {titleX, midY - titleDim.y / 2.0f}, titleSize, sp, EXT_TEXT);

    bool isActive = unit->IsActive();
    Color statusColor = isActive ? identity.accent : EXT_ACCENT_RED;
    const char* statusText = isActive ? "ONLINE" : "OFFLINE";
    float statusSize = FS(12.0f);
    Vector2 statusDim = MeasureTextEx(bodyFont, statusText, statusSize, sp);
    DrawTextEx(bodyFont, statusText,
               {titleX + titleDim.x + 18.0f, midY - statusDim.y / 2.0f}, statusSize, sp, statusColor);

    // Right side: nav hint, day counter, menu icon
    ExtDrawIcon(ExtIcon::HAMBURGER, screenWidth - 26.0f, midY, 8.0f, EXT_DIM_TEXT);

    const char* dayText = TextFormat("DAY %d", timeManager.GetCurrentDay());
    float daySize = FS(14.0f);
    Vector2 dayDim = MeasureTextEx(headerFont, dayText, daySize, sp);
    float dayX = screenWidth - 52.0f - dayDim.x;
    DrawTextEx(headerFont, dayText, {dayX, midY - dayDim.y / 2.0f}, daySize, sp, EXT_TEXT);

    const char* hint = "Press S for Sect View";
    float hintSize = FS(11.0f);
    Vector2 hintDim = MeasureTextEx(bodyFont, hint, hintSize, sp);
    DrawTextEx(bodyFont, hint, {dayX - hintDim.x - 24.0f, midY - hintDim.y / 2.0f},
               hintSize, sp, Fade(EXT_DIM_TEXT, 0.7f));
}

void RenderManager::DrawUnitBottomBar(Unit* unit)
{
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    float sp = 1.0f;

    // Region: [gap][status segments 60][gap][message bar 40][gap]
    float statusY = static_cast<float>(screenHeight - EXT_BOTTOM_BAR_H + 6);
    float statusH = 60.0f;
    float msgY = statusY + statusH + 6.0f;
    float msgH = 40.0f;
    float barX = static_cast<float>(EXT_GAP);
    float barW = static_cast<float>(screenWidth - EXT_GAP * 2);

    // --- Status segments ---
    ExtDrawPanelFrame({barX, statusY, barW, statusH});

    struct Segment
    {
        ExtIcon icon;
        const char* name;
        std::string value;
        std::string sub;
        Color subColor;
    };
    std::vector<Segment> segments;

    if (unit->HasProspectingSystem())
    {
        auto* ps = unit->GetProspectingSystem();
        CellSurveyResult sr = SurveyProgressEngine::Calculate(ps->GetGrid(), ps->GetTray());
        float calQ = ps->GetSweep().GetCalibrationQuality();
        bool marked = ps->IsMarkedSite();

        segments.push_back({ExtIcon::RADAR, "SWEEP",
                            TextFormat("%.0f%%", sr.sweepConfidence * 100.0f),
                            marked ? "MARKED SITE" : "UNMARKED",
                            marked ? EXT_ACCENT_GREEN : EXT_DIM_TEXT});
        segments.push_back({ExtIcon::FLASK, "CORES",
                            TextFormat("%.0f%%", sr.sampleConfidence * 100.0f),
                            TextFormat("CAL: %.0f%%", calQ * 100.0f),
                            calQ >= 0.8f ? EXT_ACCENT_GREEN : EXT_ACCENT_GOLD});
        // TESTING is gone with the lab. The slot shows the survey total
        // instead, which is the number the extraction pipeline multiplies by.
        segments.push_back({ExtIcon::SLIDERS, "SURVEY",
                            TextFormat("%.0f%%", sr.surveyProgress * 100.0f),
                            TextFormat("TIER %d", ps->GetTier()),
                            EXT_DIM_TEXT});
    }
    else
    {
        // Units without a bespoke subsystem show generic module telemetry, so the
        // status bar keeps the same three-segments-plus-energy shape.
        const auto& mods = unit->GetModules();
        int built = 0;
        int maxTier = 0;
        float totalOutput = 0.0f;
        for (const auto& m : mods)
        {
            if (!m.isBuilt) continue;
            built++;
            maxTier = std::max(maxTier, m.tier);
            if (!m.isActive) continue;
            for (const auto& [type, rate] : m.productionRates) totalOutput += rate;
        }
        int activeCount = static_cast<int>(unit->GetActiveModuleIndices().size());

        segments.push_back({ExtIcon::OVERVIEW, "MODULES",
                            TextFormat("%d / %d", built, static_cast<int>(mods.size())),
                            TextFormat("%d ACTIVE", activeCount),
                            activeCount > 0 ? EXT_ACCENT_GREEN : EXT_DIM_TEXT});
        segments.push_back({ExtIcon::NODES, "OUTPUT",
                            TextFormat("%.1f /s", totalOutput),
                            totalOutput > 0.0f ? "PRODUCING" : "IDLE",
                            totalOutput > 0.0f ? EXT_ACCENT_GREEN : EXT_ACCENT_GOLD});
        segments.push_back({ExtIcon::SLIDERS, "TIER",
                            TextFormat("%d / 3", maxTier),
                            "HIGHEST BUILT",
                            EXT_DIM_TEXT});
    }

    // Energy segment: selected module in module view, else total active draw
    float energy = 0.0f;
    const auto& modules = unit->GetModules();
    int selIdx = unit->GetSelectedModuleIndex();
    if (unit->IsInModuleView() && selIdx >= 0 && selIdx < static_cast<int>(modules.size()))
    {
        energy = modules[selIdx].energyRequired;
    }
    else
    {
        for (int i : unit->GetActiveModuleIndices()) energy += modules[i].energyRequired;
    }
    // Stored energy is the spendable resource for prospecting actions; the
    // module draw is shown underneath as context.
    float storedEnergy = unit->GetStoredResource(ResourceType::ENERGY);
    Color energyColor = storedEnergy < 100.0f ? EXT_ACCENT_RED
                                              : (storedEnergy < 300.0f ? EXT_ACCENT_GOLD
                                                                       : EXT_DIM_TEXT);
    segments.push_back({ExtIcon::BOLT, "ENERGY",
                        TextFormat("%.0f E", storedEnergy),
                        TextFormat("%.1f kW draw", energy), energyColor});

    float segW = barW / segments.size();
    for (size_t i = 0; i < segments.size(); i++)
    {
        const Segment& seg = segments[i];
        float segX = barX + i * segW;

        if (i > 0)
        {
            DrawLineEx({segX, statusY + 10.0f}, {segX, statusY + statusH - 10.0f},
                       1.0f, Fade(EXT_PANEL_BORDER, 0.8f));
        }

        ExtDrawIcon(seg.icon, segX + 28.0f, statusY + statusH / 2.0f, 10.0f, EXT_ACCENT_CYAN);

        float textX = segX + 50.0f;
        DrawTextEx(bodyFont, seg.name, {textX, statusY + 12.0f}, FS(11.0f), sp, EXT_DIM_TEXT);

        float valSize = FS(12.0f);
        Vector2 valDim = MeasureTextEx(headerFont, seg.value.c_str(), valSize, sp);
        DrawTextEx(headerFont, seg.value.c_str(),
                   {segX + segW - valDim.x - 22.0f, statusY + 11.0f}, valSize, sp, EXT_TEXT);

        if (!seg.sub.empty())
        {
            DrawTextEx(bodyFont, seg.sub.c_str(), {textX, statusY + 33.0f},
                       FS(10.0f), sp, seg.subColor);
        }
    }

    // --- Message bar ---
    ExtDrawPanelFrame({barX, msgY, barW, msgH});

    const UIMessage& msg = unit->GetCurrentMessage();
    if (msg.opacity > 0 && !msg.text.empty())
    {
        float alpha = msg.opacity;
        float textX = barX + 16.0f;
        float textY = msgY + msgH / 2.0f - FS(12.0f) / 2.0f - 2.0f;

        // "[TAG]" prefix rendered as a violet accent, body in plain text
        std::string text = msg.text;
        if (!text.empty() && text.front() == '[')
        {
            size_t close = text.find(']');
            if (close != std::string::npos)
            {
                std::string tag = text.substr(0, close + 1);
                DrawTextEx(headerFont, tag.c_str(), {textX, textY}, FS(12.0f), sp,
                           Fade(EXT_ACCENT_VIOLET, alpha));
                textX += MeasureTextEx(headerFont, tag.c_str(), FS(12.0f), sp).x + 10.0f;
                text = text.substr(close + 1);
                while (!text.empty() && text.front() == ' ') text.erase(text.begin());
            }
        }
        DrawTextEx(bodyFont, text.c_str(), {textX, textY}, FS(12.0f), sp, Fade(EXT_TEXT, alpha));
    }
}

// --- Shared Helpers ---

void RenderManager::DrawStyledBar(float x, float y, float w, float h, float value, Color fillColor)
{
    value = Clamp(value, 0.0f, 1.0f);
    Rectangle track = {x, y, w, h};
    DrawRectangleRounded(track, 0.5f, 3, {18, 26, 44, 255});
    if (w * value > 3.0f)
    {
        DrawRectangleRounded({x + 1.5f, y + 1.5f, w * value - 3.0f, h - 3.0f}, 0.5f, 3, fillColor);
    }
    DrawRectangleRoundedLinesEx(track, 0.5f, 3, 1.0f, EXT_PANEL_BORDER);
}

void RenderManager::DrawWearBar(float x, float y, float w, float h, float wear)
{
    Color wearColor;
    if (wear < 0.3f) wearColor = GREEN;
    else if (wear < 0.7f) wearColor = YELLOW;
    else wearColor = RED;
    DrawStyledBar(x, y, w, h, wear, wearColor);
}

void RenderManager::DrawTierIndicator(float x, float y, int tier, int maxTier)
{
    // Tier pips: cyan -> blue -> purple -> violet, like the kit's color dots
    Color tierColors[] = {
        {80, 225, 255, 255}, {80, 140, 255, 255}, {150, 110, 255, 255}, {200, 120, 255, 255}
    };
    for (int i = 0; i <= maxTier; i++)
    {
        float cx = x + i * 17.0f;
        float cy = y;
        if (i <= tier)
        {
            Color c = tierColors[std::min(i, 3)];
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy), 5, c);
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy), 6, Fade(c, 0.35f));
        }
        else
        {
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy), 5, Fade(EXT_DIM_TEXT, 0.7f));
        }
    }
}

// --- Left Panel: Module List ---

void RenderManager::DrawUnitModuleList(Unit* unit)
{
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    float sp = 1.0f;

    int panelY = EXT_TOP_BAR_H;
    int panelH = screenHeight - EXT_TOP_BAR_H - EXT_BOTTOM_BAR_H;

    // Floating card
    Rectangle panel = {static_cast<float>(EXT_GAP), static_cast<float>(panelY + EXT_GAP),
                       static_cast<float>(EXT_LEFT_PANEL_W - EXT_GAP * 2),
                       static_cast<float>(panelH - EXT_GAP * 2)};
    ExtDrawPanelFrame(panel);

    float padding = 12.0f;
    float innerX = panel.x + padding;
    float innerW = panel.width - padding * 2;
    float yPos = panel.y + padding;

    // "UNIT OVERVIEW" button: icon + label + chevron
    Rectangle overviewBtn = {innerX, yPos, innerW, 44.0f};
    bool overviewHovered = CheckCollisionPointRec(ColonyGetMousePosition(), overviewBtn);
    bool overviewSelected = !unit->IsInModuleView();

    DrawRectangleRounded(overviewBtn, 0.2f, 4,
                         overviewSelected ? Color{16, 38, 54, 255}
                                          : (overviewHovered ? Color{16, 28, 46, 255} : EXT_PANEL_BG2));
    DrawRectangleRoundedLinesEx(overviewBtn, 0.2f, 4, overviewSelected ? 1.5f : 1.0f,
                                overviewSelected ? EXT_ACCENT_CYAN : EXT_PANEL_BORDER);

    ExtDrawIcon(ExtIcon::OVERVIEW, overviewBtn.x + 20.0f, overviewBtn.y + 22.0f, 9.0f,
                overviewSelected ? EXT_ACCENT_CYAN : EXT_DIM_TEXT);
    DrawTextEx(headerFont, "UNIT OVERVIEW", {overviewBtn.x + 40.0f, overviewBtn.y + 13.0f},
               FS(13.0f), sp, overviewSelected ? EXT_ACCENT_CYAN : Fade(EXT_TEXT, 0.85f));
    ExtDrawChevrons(overviewBtn.x + overviewBtn.width - 22.0f, overviewBtn.y + 22.0f, 5.0f,
                    Fade(EXT_DIM_TEXT, 0.8f));

    if (overviewHovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
    {
        unit->SetIsInModuleView(false);
        unit->SetShowingStats(false);
        unit->PublicShowMessage("Switched to unit overview");
    }

    yPos += 60.0f;

    // Section label
    DrawTextEx(bodyFont, "MODULES", {innerX, yPos}, FS(11.0f), sp, EXT_DIM_TEXT);
    yPos += 24.0f;

    // Module cards
    const auto& modules = unit->GetModules();
    int selectedIdx = unit->GetSelectedModuleIndex();

    for (size_t i = 0; i < modules.size(); i++)
    {
        const auto& mod = modules[i];

        Rectangle btn = {innerX, yPos, innerW, 62.0f};
        bool isHovered = CheckCollisionPointRec(ColonyGetMousePosition(), btn);
        bool isSelected = unit->IsInModuleView() && selectedIdx == static_cast<int>(i);

        Color btnBg;
        if (isSelected) btnBg = {16, 38, 54, 255};
        else if (isHovered) btnBg = {16, 28, 46, 255};
        else if (!mod.isBuilt) btnBg = {11, 16, 30, 255};
        else btnBg = EXT_PANEL_BG2;

        DrawRectangleRounded(btn, 0.15f, 4, btnBg);
        DrawRectangleRoundedLinesEx(btn, 0.15f, 4, isSelected ? 1.5f : 1.0f,
                                    isSelected ? EXT_ACCENT_CYAN
                                               : Fade(EXT_PANEL_BORDER, mod.isBuilt ? 1.0f : 0.6f));

        // Icon
        Color iconColor = !mod.isBuilt ? Fade(EXT_DIM_TEXT, 0.7f)
                                       : (isSelected ? EXT_ACCENT_CYAN : Fade(EXT_TEXT, 0.75f));
        ExtDrawIcon(ExtModuleIcon(mod.moduleType), btn.x + 22.0f, btn.y + 31.0f, 10.0f, iconColor);

        // Name (uppercase per the kit)
        std::string nameUpper = mod.name;
        for (auto& ch : nameUpper) ch = static_cast<char>(toupper(ch));
        Color nameColor = mod.isBuilt ? EXT_TEXT : EXT_DIM_TEXT;
        DrawTextEx(headerFont, nameUpper.c_str(), {btn.x + 44.0f, btn.y + 12.0f},
                   FS(12.0f), sp, nameColor);

        // Tier pips
        DrawTierIndicator(btn.x + 50.0f, btn.y + 43.0f, mod.isBuilt ? mod.tier : -1);

        // Status text
        const char* statusText = !mod.isBuilt ? "NOT BUILT" : (mod.isActive ? "ACTIVE" : "INACTIVE");
        Color statusColor = !mod.isBuilt ? Fade(EXT_DIM_TEXT, 0.8f)
                                         : (mod.isActive ? EXT_ACCENT_GREEN : EXT_ACCENT_GOLD);
        float statusWidth = MeasureTextEx(bodyFont, statusText, FS(10.0f), sp).x;
        DrawTextEx(bodyFont, statusText,
                   {btn.x + btn.width - statusWidth - 12.0f, btn.y + 38.0f}, FS(10.0f), sp, statusColor);

        if (isHovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            unit->SetSelectedModuleIndex(static_cast<int>(i));
            unit->SetIsInModuleView(true);
            unit->SetShowingStats(false);
            unit->PublicShowMessage("Viewing " + mod.name);
        }

        yPos += 68.0f;
    }

    // Decorative hazard strip at the card's bottom-left, per the kit
    ExtDrawHazardStripes({panel.x + 8.0f, panel.y + panel.height - 14.0f, 70.0f, 6.0f},
                         Fade(EXT_DIM_TEXT, 0.25f));
}

// --- Center Panel Router ---

void RenderManager::DrawUnitModuleCenter(Unit* unit)
{
    int panelX = EXT_LEFT_PANEL_W;
    int panelY = EXT_TOP_BAR_H;
    int panelW = screenWidth - EXT_LEFT_PANEL_W - EXT_RIGHT_PANEL_W;
    int panelH = screenHeight - EXT_TOP_BAR_H - EXT_BOTTOM_BAR_H;

    // Shared floating card behind every center panel
    ExtDrawPanelFrame({static_cast<float>(panelX + EXT_GAP), static_cast<float>(panelY + EXT_GAP),
                       static_cast<float>(panelW - EXT_GAP * 2),
                       static_cast<float>(panelH - EXT_GAP * 2)});

    if (!unit->IsInModuleView())
    {
        DrawUnitResourceOverview(unit, panelX, panelY, panelW, panelH);
        return;
    }

    int idx = unit->GetSelectedModuleIndex();
    const auto& modules = unit->GetModules();
    if (idx < 0 || idx >= static_cast<int>(modules.size())) return;

    const std::string& moduleType = modules[idx].moduleType;

    if (moduleType == "PROSPECTING")
        DrawProspectingPanel(unit, panelX, panelY, panelW, panelH);
    else if (moduleType == "EXCAVATION")
        DrawExcavationPanel(unit, panelX, panelY, panelW, panelH);
    else if (moduleType == "BENEFICIATION")
        DrawBeneficiationPanel(unit, panelX, panelY, panelW, panelH);
    else if (moduleType == "OPERATIONS")
        DrawOperationsPanel(unit, panelX, panelY, panelW, panelH);
    else if (moduleType == "DIRECTIVES")
        DrawDirectivesPanel(unit, panelX, panelY, panelW, panelH);
    else
        DrawGenericModulePanel(unit, panelX, panelY, panelW, panelH);
}

// --- Generic Center Panel ---
//
// Stands in for modules that have no bespoke layout yet (every Farming, Energy,
// Manufacture, and Research module). It renders the module's real data -- tier
// arc, throughput, energy, dependencies -- so the module is inspectable rather
// than merely present, and states plainly that the mechanic is not built.

void RenderManager::DrawGenericModulePanel(Unit* unit, int x, int y, int w, int h)
{
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    float sp = 1.0f;

    int idx = unit->GetSelectedModuleIndex();
    const auto& modules = unit->GetModules();
    if (idx < 0 || idx >= static_cast<int>(modules.size())) return;
    const auto& mod = modules[idx];

    UnitIdentity identity = ExtUnitIdentity(unit->GetUnitType());

    float padding = 22.0f;
    float px = static_cast<float>(x) + EXT_GAP + padding;
    float innerW = static_cast<float>(w) - (EXT_GAP + padding) * 2.0f;
    float yPos = static_cast<float>(y) + EXT_GAP + padding;

    // --- Header: icon, name, status pill ---
    Rectangle chip = {px, yPos, 44.0f, 44.0f};
    DrawRectangleRounded(chip, 0.25f, 4, EXT_PANEL_BG2);
    DrawRectangleRoundedLinesEx(chip, 0.25f, 4, 1.0f, Fade(identity.accent, 0.5f));
    ExtDrawIcon(ExtModuleIcon(mod.moduleType), chip.x + 22.0f, chip.y + 22.0f, 13.0f,
                mod.isBuilt ? identity.accent : EXT_DIM_TEXT);

    std::string nameUpper = mod.name;
    for (auto& ch : nameUpper) ch = static_cast<char>(toupper(ch));
    DrawTextEx(headerFont, nameUpper.c_str(), {chip.x + 58.0f, yPos + 4.0f},
               FS(20.0f), sp, EXT_TEXT);
    DrawTextEx(bodyFont, TextFormat("%s  /  %s MODULE",
                                    mod.moduleType.c_str(), unit->GetUnitType().c_str()),
               {chip.x + 58.0f, yPos + 28.0f}, FS(11.0f), sp, EXT_DIM_TEXT);

    const char* stateText = !mod.isBuilt ? "NOT BUILT" : (mod.isActive ? "ACTIVE" : "STANDBY");
    Color stateColor = !mod.isBuilt ? EXT_DIM_TEXT
                                    : (mod.isActive ? EXT_ACCENT_GREEN : EXT_ACCENT_GOLD);
    float stateW = MeasureTextEx(bodyFont, stateText, FS(11.0f), sp).x;
    Rectangle pill = {px + innerW - stateW - 26.0f, yPos + 10.0f, stateW + 22.0f, 24.0f};
    DrawRectangleRounded(pill, 0.5f, 4, Fade(stateColor, 0.12f));
    DrawRectangleRoundedLinesEx(pill, 0.5f, 4, 1.0f, Fade(stateColor, 0.7f));
    DrawTextEx(bodyFont, stateText, {pill.x + 11.0f, pill.y + 6.0f}, FS(11.0f), sp, stateColor);

    yPos += 60.0f;
    DrawLine(static_cast<int>(px), static_cast<int>(yPos),
             static_cast<int>(px + innerW), static_cast<int>(yPos), EXT_PANEL_BORDER);
    yPos += 18.0f;

    // --- Description ---
    if (!mod.description.empty())
    {
        std::string line;
        for (size_t i = 0; i <= mod.description.size(); i++)
        {
            if (i == mod.description.size() || mod.description[i] == '\n')
            {
                DrawTextEx(bodyFont, line.c_str(), {px, yPos}, FS(13.0f), sp, Fade(EXT_TEXT, 0.8f));
                yPos += 20.0f;
                line.clear();
            }
            else
            {
                line += mod.description[i];
            }
        }
        yPos += 10.0f;
    }

    // --- Tier arc ---
    DrawTextEx(headerFont, "TIER PROGRESSION", {px, yPos}, FS(13.0f), sp, identity.accent);
    yPos += 24.0f;

    float stepW = innerW / 4.0f;
    for (int t = 0; t <= 3; t++)
    {
        float sx = px + t * stepW;
        bool reached = mod.isBuilt && t <= mod.tier;
        bool current = mod.isBuilt && t == mod.tier;

        Rectangle step = {sx, yPos, stepW - 10.0f, 46.0f};
        DrawRectangleRounded(step, 0.18f, 4, current ? Color{16, 38, 54, 255} : EXT_PANEL_BG2);
        DrawRectangleRoundedLinesEx(step, 0.18f, 4, current ? 1.5f : 1.0f,
                                    current ? identity.accent
                                            : Fade(EXT_PANEL_BORDER, reached ? 1.0f : 0.5f));

        Color labelColor = reached ? EXT_TEXT : Fade(EXT_DIM_TEXT, 0.8f);
        DrawTextEx(headerFont, TextFormat("TIER %d", t), {step.x + 12.0f, step.y + 9.0f},
                   FS(12.0f), sp, labelColor);
        DrawTextEx(bodyFont, current ? "CURRENT" : (reached ? "UNLOCKED" : "LOCKED"),
                   {step.x + 12.0f, step.y + 27.0f}, FS(10.0f), sp,
                   current ? identity.accent : Fade(EXT_DIM_TEXT, reached ? 0.9f : 0.6f));

        if (t < 3)
        {
            // Sits in the 10px gutter between steps; nudged left so both
            // chevrons stay clear of the next step's border.
            ExtDrawChevrons(sx + stepW - 8.0f, yPos + 23.0f, 3.5f,
                            Fade(reached ? identity.accent : EXT_DIM_TEXT, reached ? 0.8f : 0.45f));
        }
    }
    yPos += 62.0f;

    // --- Throughput: production and consumption side by side ---
    DrawTextEx(headerFont, "THROUGHPUT", {px, yPos}, FS(13.0f), sp, identity.accent);
    yPos += 24.0f;

    float colW = innerW / 2.0f - 8.0f;
    float colTop = yPos;

    struct RateColumn
    {
        const char* title;
        const std::map<ResourceType, float>* rates;
        Color color;
        char sign;
    };
    RateColumn columns[2] = {
        {"PRODUCES", &mod.productionRates, EXT_ACCENT_GREEN, '+'},
        {"CONSUMES", &mod.consumptionRates, EXT_ACCENT_RED, '-'}
    };

    float maxColBottom = colTop;
    for (int col = 0; col < 2; col++)
    {
        float cx2 = px + col * (colW + 16.0f);
        float cy2 = colTop;

        DrawTextEx(bodyFont, columns[col].title, {cx2, cy2}, FS(11.0f), sp, EXT_DIM_TEXT);
        cy2 += 20.0f;

        bool any = false;
        for (const auto& [type, rate] : *columns[col].rates)
        {
            if (rate <= 0.0f) continue;
            any = true;
            std::string resName = ResourceUtils::GetResourceName(type);
            DrawCircle(static_cast<int>(cx2 + 4.0f), static_cast<int>(cy2 + 7.0f), 3.0f,
                       columns[col].color);
            DrawTextEx(bodyFont, resName.c_str(), {cx2 + 14.0f, cy2}, FS(12.0f), sp, EXT_TEXT);
            const char* rateText = TextFormat("%c%.2f/s", columns[col].sign, rate);
            float rw = MeasureTextEx(bodyFont, rateText, FS(12.0f), sp).x;
            DrawTextEx(bodyFont, rateText, {cx2 + colW - rw, cy2}, FS(12.0f), sp,
                       columns[col].color);
            cy2 += 19.0f;
        }
        if (!any)
        {
            DrawTextEx(bodyFont, "None", {cx2 + 14.0f, cy2}, FS(12.0f), sp,
                       Fade(EXT_DIM_TEXT, 0.8f));
            cy2 += 19.0f;
        }
        maxColBottom = std::max(maxColBottom, cy2);
    }
    yPos = maxColBottom + 14.0f;

    // --- Efficiency and energy meters ---
    DrawTextEx(bodyFont, "EFFICIENCY", {px, yPos}, FS(11.0f), sp, EXT_DIM_TEXT);
    DrawTextEx(bodyFont, TextFormat("%.0f%%", mod.efficiency * 100.0f),
               {px + colW - 44.0f, yPos}, FS(11.0f), sp, EXT_TEXT);
    ExtDrawSegBar(px, yPos + 18.0f, colW, 12.0f, Clamp(mod.efficiency, 0.0f, 1.0f),
                  identity.accent);

    float ex = px + colW + 16.0f;
    float storedEnergy = unit->GetStoredResource(ResourceType::ENERGY);
    DrawTextEx(bodyFont, "ENERGY DRAW", {ex, yPos}, FS(11.0f), sp, EXT_DIM_TEXT);
    DrawTextEx(bodyFont, TextFormat("%.1f kW", mod.energyRequired),
               {ex + colW - 54.0f, yPos}, FS(11.0f), sp, EXT_TEXT);
    // Drawn against a nominal 20 kW ceiling purely as a visual reference; the
    // real per-tier energy budget arrives with each module's own design.
    ExtDrawSegBar(ex, yPos + 18.0f, colW, 12.0f,
                  Clamp(mod.energyRequired / 20.0f, 0.0f, 1.0f), EXT_ACCENT_GOLD);
    DrawTextEx(bodyFont, TextFormat("Unit store: %.0f E", storedEnergy),
               {ex, yPos + 36.0f}, FS(10.0f), sp, Fade(EXT_DIM_TEXT, 0.9f));

    yPos += 62.0f;

    // --- Required tech ---
    if (!mod.tierDependencies.empty())
    {
        DrawTextEx(bodyFont, "REQUIRED TECH", {px, yPos}, FS(11.0f), sp, EXT_DIM_TEXT);
        yPos += 20.0f;
        float chipX = px;
        for (const auto& dep : mod.tierDependencies)
        {
            float dw = MeasureTextEx(bodyFont, dep.c_str(), FS(11.0f), sp).x;
            if (chipX + dw + 22.0f > px + innerW)
            {
                chipX = px;
                yPos += 28.0f;
            }
            Rectangle tag = {chipX, yPos, dw + 18.0f, 22.0f};
            DrawRectangleRounded(tag, 0.5f, 4, EXT_PANEL_BG2);
            DrawRectangleRoundedLinesEx(tag, 0.5f, 4, 1.0f, Fade(EXT_ACCENT_VIOLET, 0.6f));
            DrawTextEx(bodyFont, dep.c_str(), {tag.x + 9.0f, tag.y + 5.0f}, FS(11.0f), sp,
                       Fade(EXT_TEXT, 0.85f));
            chipX += tag.width + 8.0f;
        }
        yPos += 34.0f;
    }

    // --- Stub notice, pinned to the bottom of the card ---
    float cardBottom = static_cast<float>(y + h) - EXT_GAP - padding;
    Rectangle notice = {px, cardBottom - 46.0f, innerW, 46.0f};
    if (notice.y > yPos)
    {
        DrawRectangleRounded(notice, 0.15f, 4, Color{26, 20, 8, 255});
        DrawRectangleRoundedLinesEx(notice, 0.15f, 4, 1.0f, Fade(EXT_ACCENT_GOLD, 0.55f));
        ExtDrawIcon(ExtIcon::WARNING, notice.x + 24.0f, notice.y + 23.0f, 9.0f, EXT_ACCENT_GOLD);
        DrawTextEx(headerFont, "PRELIMINARY MODULE",
                   {notice.x + 44.0f, notice.y + 8.0f}, FS(12.0f), sp, EXT_ACCENT_GOLD);
        DrawTextEx(bodyFont, "Build, tier, and activation work. Bespoke mechanics not designed yet.",
                   {notice.x + 44.0f, notice.y + 26.0f}, FS(11.0f), sp, Fade(EXT_DIM_TEXT, 0.95f));
    }
}

// --- Right Panel: Controls ---

void RenderManager::DrawUnitControlPanel(Unit* unit)
{
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    float sp = 1.0f;

    int panelX = screenWidth - EXT_RIGHT_PANEL_W;
    int panelY = EXT_TOP_BAR_H;
    int panelH = screenHeight - EXT_TOP_BAR_H - EXT_BOTTOM_BAR_H;
    int padding = EXT_GAP + 12;   // card inset + inner padding, keeps x math below simple

    // Floating card
    Rectangle panel = {static_cast<float>(panelX + EXT_GAP), static_cast<float>(panelY + EXT_GAP),
                       static_cast<float>(EXT_RIGHT_PANEL_W - EXT_GAP * 2),
                       static_cast<float>(panelH - EXT_GAP * 2)};
    ExtDrawPanelFrame(panel);

    float yPos = panel.y + 14.0f;

    if (!unit->IsInModuleView())
    {
        // Unit overview mode - production rate controls
        DrawTextEx(headerFont, "PRODUCTION CONTROLS", {static_cast<float>(panelX + padding), yPos},
                   FS(14.0f), sp, EXT_HEADER_COLOR);
        yPos += 34.0f;

        const auto& modules = unit->GetModules();
        const auto& activeIndices = unit->GetActiveModuleIndices();

        if (activeIndices.empty())
        {
            DrawTextEx(bodyFont, "No active modules",
                       {static_cast<float>(panelX + padding), yPos}, FS(14.0f), sp, EXT_DIM_TEXT);
        }
        return;
    }

    int idx = unit->GetSelectedModuleIndex();
    const auto& modules = unit->GetModules();
    if (idx < 0 || idx >= static_cast<int>(modules.size())) return;
    const auto& mod = modules[idx];

    DrawTextEx(headerFont, "CONTROL PANEL", {static_cast<float>(panelX + padding), yPos},
               FS(14.0f), sp, EXT_HEADER_COLOR);
    yPos += 34.0f;

    float btnW = static_cast<float>(EXT_RIGHT_PANEL_W - padding * 2);
    float btnH = 40.0f;

    // Build button (if not built)
    if (!mod.isBuilt)
    {
        Rectangle buildBtn = {static_cast<float>(panelX + padding), yPos, btnW, btnH};
        bool canBuild = unit->PublicCanBuildModule(idx);
        bool isHovered = CheckCollisionPointRec(ColonyGetMousePosition(), buildBtn);

        Color btnColor = canBuild ? Color{14, 40, 70, 255} : Color{16, 22, 38, 255};
        if (isHovered && canBuild) btnColor = Color{20, 56, 96, 255};

        DrawRectangleRounded(buildBtn, 0.25f, 4, btnColor);
        DrawRectangleRoundedLinesEx(buildBtn, 0.25f, 4, 1.0f,
                                    canBuild ? EXT_ACCENT_CYAN : Fade(EXT_DIM_TEXT, 0.6f));

        const char* buildText = "BUILD MODULE";
        float textW = MeasureTextEx(headerFont, buildText, FS(16.0f), sp).x;
        DrawTextEx(headerFont, buildText,
                   {buildBtn.x + (btnW - textW) / 2.0f, buildBtn.y + 12.0f}, FS(16.0f), sp,
                   canBuild ? WHITE : EXT_DIM_TEXT);

        if (isHovered && canBuild && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            unit->PublicBuildModule(idx);
        }

        yPos += btnH + 10.0f;

        // Show build costs
        auto costIter = mod.upgradeCosts.find(1);
        if (costIter != mod.upgradeCosts.end())
        {
            DrawTextEx(bodyFont, "Build Cost:", {static_cast<float>(panelX + padding), yPos},
                       FS(13.0f), sp, EXT_DIM_TEXT);
            yPos += 18.0f;

            const auto& storage = unit->GetResourceStorage();
            for (const auto& [resource, amount] : costIter->second)
            {
                std::string resName = ResourceUtils::GetResourceName(resource);
                float stored = 0.0f;
                auto it = storage.find(resource);
                if (it != storage.end()) stored = it->second;

                Color costColor = (stored >= amount) ? EXT_ACCENT_GREEN : Color{255, 100, 100, 255};
                DrawTextEx(bodyFont, TextFormat("  %s: %.0f / %.0f", resName.c_str(), stored, amount),
                           {static_cast<float>(panelX + padding), yPos}, FS(12.0f), sp, costColor);
                yPos += 16.0f;
            }
        }
        return;
    }

    // Tier upgrade button
    if (mod.tier < 3)
    {
        Rectangle upgradeBtn = {static_cast<float>(panelX + padding), yPos, btnW, btnH};
        bool canUpgrade = unit->PublicCanUpgradeModule(idx);
        bool isHovered = CheckCollisionPointRec(ColonyGetMousePosition(), upgradeBtn);

        Color btnColor = canUpgrade ? Color{14, 40, 70, 255} : Color{16, 22, 38, 255};
        if (isHovered && canUpgrade) btnColor = Color{20, 56, 96, 255};

        DrawRectangleRounded(upgradeBtn, 0.25f, 4, btnColor);
        DrawRectangleRoundedLinesEx(upgradeBtn, 0.25f, 4, 1.0f,
                                    canUpgrade ? EXT_ACCENT_CYAN : Fade(EXT_DIM_TEXT, 0.6f));

        const char* upgradeText = TextFormat("UPGRADE TO TIER %d", mod.tier + 1);
        float textW = MeasureTextEx(headerFont, upgradeText, FS(13.0f), sp).x;
        DrawTextEx(headerFont, upgradeText,
                   {upgradeBtn.x + (btnW - textW) / 2.0f - 8.0f, upgradeBtn.y + 12.0f}, FS(13.0f), sp,
                   canUpgrade ? WHITE : EXT_DIM_TEXT);
        ExtDrawChevrons(upgradeBtn.x + (btnW + textW) / 2.0f + 6.0f, upgradeBtn.y + btnH / 2.0f,
                        5.0f, canUpgrade ? EXT_ACCENT_CYAN : Fade(EXT_DIM_TEXT, 0.6f));

        if (isHovered && canUpgrade && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            unit->UpgradeModuleTier(idx);
        }

        yPos += btnH + 10.0f;

        // Show upgrade costs
        auto costIter = mod.upgradeCosts.find(mod.tier + 1);
        if (costIter != mod.upgradeCosts.end())
        {
            DrawTextEx(bodyFont, "Upgrade Cost:", {static_cast<float>(panelX + padding), yPos},
                       FS(13.0f), sp, EXT_DIM_TEXT);
            yPos += 18.0f;

            const auto& storage = unit->GetResourceStorage();
            for (const auto& [resource, amount] : costIter->second)
            {
                std::string resName = ResourceUtils::GetResourceName(resource);
                float stored = 0.0f;
                auto it = storage.find(resource);
                if (it != storage.end()) stored = it->second;

                Color costColor = (stored >= amount) ? EXT_ACCENT_GREEN : Color{255, 100, 100, 255};
                DrawTextEx(bodyFont, TextFormat("  %s: %.0f / %.0f", resName.c_str(), stored, amount),
                           {static_cast<float>(panelX + padding), yPos}, FS(12.0f), sp, costColor);
                yPos += 16.0f;
            }
        }
    }
    else
    {
        ExtDrawIcon(ExtIcon::WARNING, panelX + padding + 8.0f, yPos + 8.0f, 8.0f, EXT_ACCENT_GOLD);
        DrawTextEx(headerFont, "MAX TIER REACHED",
                   {static_cast<float>(panelX + padding + 26), yPos}, FS(13.0f), sp, EXT_ACCENT_GOLD);
        yPos += 30.0f;
    }

    yPos += 12.0f;

    // Activate/Deactivate toggle: hazard-striped danger/confirm button
    Rectangle toggleBtn = {static_cast<float>(panelX + padding), yPos, btnW, btnH};
    bool isHovered = CheckCollisionPointRec(ColonyGetMousePosition(), toggleBtn);

    bool danger = mod.isActive;
    Color fillCol = danger ? Color{52, 12, 16, 255} : Color{12, 44, 26, 255};
    if (isHovered) fillCol = danger ? Color{72, 16, 22, 255} : Color{16, 58, 34, 255};
    Color edgeCol = danger ? EXT_ACCENT_RED : EXT_ACCENT_GREEN;

    DrawRectangleRounded(toggleBtn, 0.25f, 4, fillCol);
    ExtDrawHazardStripes({toggleBtn.x + 3.0f, toggleBtn.y + 3.0f, 26.0f, btnH - 6.0f},
                         Fade(edgeCol, 0.22f));
    ExtDrawHazardStripes({toggleBtn.x + btnW - 29.0f, toggleBtn.y + 3.0f, 26.0f, btnH - 6.0f},
                         Fade(edgeCol, 0.22f));
    DrawRectangleRoundedLinesEx(toggleBtn, 0.25f, 4, 1.5f, edgeCol);

    const char* toggleText = mod.isActive ? "DEACTIVATE" : "ACTIVATE";
    float textW = MeasureTextEx(headerFont, toggleText, FS(15.0f), sp).x;
    DrawTextEx(headerFont, toggleText,
               {toggleBtn.x + (btnW - textW) / 2.0f, toggleBtn.y + 12.0f}, FS(15.0f), sp, WHITE);

    if (isHovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
    {
        unit->PublicHandleModuleActivation(idx);
    }

    yPos += btnH + 20.0f;

    // Module status section
    DrawTextEx(headerFont, "MODULE STATUS", {static_cast<float>(panelX + padding), yPos},
               FS(13.0f), sp, EXT_ACCENT_CYAN);
    yPos += 24.0f;

    DrawTextEx(bodyFont, TextFormat("Tier: %d / 3", mod.tier),
               {static_cast<float>(panelX + padding), yPos}, FS(12.0f), sp, EXT_TEXT);
    yPos += 20.0f;

    DrawTextEx(bodyFont, TextFormat("Efficiency: %.0f%%", mod.efficiency * 100.0f),
               {static_cast<float>(panelX + padding), yPos}, FS(12.0f), sp, EXT_TEXT);
    yPos += 20.0f;

    if (mod.energyRequired > 0)
    {
        DrawTextEx(bodyFont, TextFormat("Energy: %.1f kW", mod.energyRequired),
                   {static_cast<float>(panelX + padding), yPos}, FS(12.0f), sp, EXT_TEXT);
        yPos += 20.0f;
    }

    // Tier dependencies
    if (!mod.tierDependencies.empty())
    {
        yPos += 10.0f;
        DrawTextEx(bodyFont, "Required Tech:",
                   {static_cast<float>(panelX + padding), yPos}, FS(12.0f), sp, EXT_DIM_TEXT);
        yPos += 16.0f;
        for (const auto& dep : mod.tierDependencies)
        {
            DrawTextEx(bodyFont, TextFormat("  - %s", dep.c_str()),
                       {static_cast<float>(panelX + padding), yPos}, FS(11.0f), sp, EXT_DIM_TEXT);
            yPos += 14.0f;
        }
    }

    // Decorative blueprint of the unit fills the remaining space
    float artTop = yPos + 10.0f;
    float artBottom = panel.y + panel.height - 48.0f;
    if (artBottom - artTop > 110.0f)
    {
        ExtDrawWireframeUnit({panel.x + 14.0f, artTop, panel.width - 28.0f, artBottom - artTop},
                             ExtUnitIdentity(unit->GetUnitType()).accent, unit->GetUnitType());

        float tagY = panel.y + panel.height - 40.0f;
        DrawTextEx(bodyFont, TextFormat("// %s //", ExtUnitBlueprintTag(unit->GetUnitType())),
                   {panel.x + 18.0f, tagY}, FS(10.0f), sp, Fade(EXT_DIM_TEXT, 0.8f));

        // Barcode strip
        float bx = panel.x + 18.0f;
        float by = tagY + 18.0f;
        for (int i = 0; i < 46; i++)
        {
            float lineW = ((i * 37) % 3 == 0) ? 2.0f : 1.0f;
            DrawRectangleRec({bx, by, lineW, 9.0f},
                             Fade(EXT_DIM_TEXT, ((i * 23) % 4 == 0) ? 0.85f : 0.4f));
            bx += lineW + 2.0f;
        }
    }
}

// ============================================================================
// CENTER PANELS (Module-Specific)
// ============================================================================

void RenderManager::DrawUnitResourceOverview(Unit* unit, int x, int y, int w, int h)
{
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    float sp = 1.0f;
    int padding = 15;

    float yPos = static_cast<float>(y + padding);
    float px = static_cast<float>(x + padding);

    DrawTextEx(headerFont, "RESOURCE OVERVIEW", {px, yPos}, FS(18.0f), sp, EXT_HEADER_COLOR);
    yPos += 30.0f;

    // Aggregate production/consumption from active modules
    const auto& modules = unit->GetModules();
    const auto& activeIndices = unit->GetActiveModuleIndices();

    std::map<ResourceType, float> totalProduction;
    std::map<ResourceType, float> totalConsumption;

    for (int moduleIndex : activeIndices)
    {
        const auto& mod = modules[moduleIndex];
        for (const auto& [type, rate] : mod.productionRates)
            totalProduction[type] += rate;
        for (const auto& [type, rate] : mod.consumptionRates)
            totalConsumption[type] += rate;
    }

    // Status line
    DrawTextEx(bodyFont, TextFormat("Active Modules: %d", static_cast<int>(activeIndices.size())),
               {px, yPos}, FS(14.0f), sp, LIGHTGRAY);
    yPos += 20.0f;

    const char* statusText = unit->IsActive() ? "ACTIVE" : "IDLE";
    Color statusColor = unit->IsActive() ? EXT_ACCENT_GREEN : YELLOW;
    DrawTextEx(bodyFont, TextFormat("Status: %s", statusText), {px, yPos}, FS(14.0f), sp, statusColor);
    yPos += 30.0f;

    // Resource rates table
    struct ResourceInfo {
        ResourceType type;
        const char* name;
    };
    ResourceInfo resources[] = {
        {ResourceType::ENERGY, "Energy"}, {ResourceType::H2, "Hydrogen"},
        {ResourceType::O2, "Oxygen"}, {ResourceType::C, "Carbon"},
        {ResourceType::Fe, "Iron"}, {ResourceType::Si, "Silicon"},
        {ResourceType::Ti, "Titanium"}, {ResourceType::Al, "Aluminum"},
        {ResourceType::Ca, "Calcium"}, {ResourceType::WATER, "Water"},
        {ResourceType::FOOD, "Food"}, {ResourceType::SCIENCE, "Science"},
        {ResourceType::MANPOWER, "Manpower"}
    };

    // Column headers
    DrawTextEx(bodyFont, "Resource", {px, yPos}, FS(13.0f), sp, EXT_DIM_TEXT);
    DrawTextEx(bodyFont, "Production", {px + 120.0f, yPos}, FS(13.0f), sp, EXT_DIM_TEXT);
    DrawTextEx(bodyFont, "Consumption", {px + 240.0f, yPos}, FS(13.0f), sp, EXT_DIM_TEXT);
    yPos += 20.0f;
    DrawLine(static_cast<int>(px), static_cast<int>(yPos),
             static_cast<int>(px + w - padding * 2), static_cast<int>(yPos), EXT_PANEL_BORDER);
    yPos += 5.0f;

    for (const auto& res : resources)
    {
        float prod = totalProduction[res.type];
        float cons = totalConsumption[res.type];
        if (prod <= 0 && cons <= 0) continue;

        DrawTextEx(bodyFont, res.name, {px, yPos}, FS(13.0f), sp, LIGHTGRAY);

        if (prod > 0)
            DrawTextEx(bodyFont, TextFormat("+%.2f/s", prod), {px + 120.0f, yPos}, FS(13.0f), sp, EXT_ACCENT_GREEN);
        else
            DrawTextEx(bodyFont, "-", {px + 120.0f, yPos}, FS(13.0f), sp, EXT_DIM_TEXT);

        if (cons > 0)
            DrawTextEx(bodyFont, TextFormat("-%.2f/s", cons), {px + 240.0f, yPos}, FS(13.0f), sp, Color{255, 100, 100, 255});
        else
            DrawTextEx(bodyFont, "-", {px + 240.0f, yPos}, FS(13.0f), sp, EXT_DIM_TEXT);

        yPos += 18.0f;
    }

    // Storage section
    yPos += 20.0f;
    DrawTextEx(headerFont, "STORAGE", {px, yPos}, FS(16.0f), sp, EXT_HEADER_COLOR);
    yPos += 25.0f;

    const auto& storage = unit->GetResourceStorage();
    const auto& capacity = unit->GetStorageCapacity();
    const auto& overflow = unit->GetOverflowBuffer();
    float barW = static_cast<float>(w - padding * 2 - 140);

    bool hasStorage = false;
    for (const auto& res : resources)
    {
        float stored = 0.0f;
        float cap = 0.0f;
        float buffered = 0.0f;
        auto sIt = storage.find(res.type);
        auto cIt = capacity.find(res.type);
        auto oIt = overflow.find(res.type);
        if (sIt != storage.end()) stored = sIt->second;
        if (cIt != capacity.end()) cap = cIt->second;
        if (oIt != overflow.end()) buffered = oIt->second;

        if (cap <= 0 && stored <= 0) continue;
        hasStorage = true;

        DrawTextEx(bodyFont, res.name, {px, yPos + 2.0f}, FS(12.0f), sp, LIGHTGRAY);

        float fillFraction = cap > 0 ? stored / cap : 0.0f;
        Color barColor;
        if (fillFraction > 0.9f) barColor = Color{255, 100, 100, 255};
        else if (fillFraction > 0.7f) barColor = YELLOW;
        else barColor = EXT_ACCENT_CYAN;

        DrawStyledBar(px + 90.0f, yPos, barW, 16.0f, fillFraction, barColor);

        // Show overflow indicator if buffer has content
        if (buffered > 0.0f)
        {
            DrawTextEx(bodyFont, TextFormat("%.0f/%.0f +%.0f", stored, cap, buffered),
                       {px + 90.0f + barW + 5.0f, yPos + 1.0f}, FS(11.0f), sp, Color{255, 180, 100, 255});
        }
        else
        {
            DrawTextEx(bodyFont, TextFormat("%.0f/%.0f", stored, cap),
                       {px + 90.0f + barW + 5.0f, yPos + 1.0f}, FS(11.0f), sp, LIGHTGRAY);
        }

        yPos += 22.0f;
    }

    if (!hasStorage)
    {
        DrawTextEx(bodyFont, "Storage is empty", {px, yPos}, FS(13.0f), sp, EXT_DIM_TEXT);
    }
}

// --- Prospecting UI color constants ---
static const Color PROS_CELL_BG         = {26, 26, 46, 255};
static const Color PROS_CELL_BORDER     = {51, 51, 85, 255};
static const Color PROS_HOVER_BORDER    = {102, 255, 255, 255};
static const Color PROS_TAB_ACTIVE      = {102, 255, 255, 60};
static const Color PROS_TAB_BORDER      = {51, 102, 119, 255};
static const Color PROS_TAB_ACTIVE_BDR  = {102, 255, 255, 255};
static const Color PROS_BTN_BORDER      = {51, 102, 119, 255};
static const Color PROS_BTN_HOVER       = {102, 255, 255, 38};
static const Color PROS_BTN_TEXT        = {170, 187, 204, 255};
static const Color PROS_BTN_TEXT_HOVER  = {238, 238, 255, 255};
static const Color PROS_BTN_DISABLED    = {64, 84, 106, 255};
static const Color PROS_MSG_STATUS      = {85, 85, 85, 255};
static const Color PROS_MSG_ALERT       = {204, 170, 68, 255};

// Sweep signal, as a single-hue luminance ramp.
//
// It used to run navy -> cyan -> green -> magenta, which collided head-on
// with the class ring drawn over it: green meant both "strong signal" and
// "Measured", and cyan is already the selection accent. Two variables on the
// same cell need two different channels, so signal is now INTENSITY along one
// plum family and class is HUE on the ring. Per the implementation plan, when
// shade and class clash, class wins -- the signal number is on the readout
// anyway, and confidence has no other home.
static Color ProsSweepHeatColor(float signal)
{
    if (signal < 0.05f) return {16,  14,  42, 102};
    if (signal < 0.15f) return {38,  22,  72, 102};
    if (signal < 0.30f) return {68,  30, 104, 102};
    if (signal < 0.50f) return {108, 38, 132, 102};
    if (signal < 0.70f) return {154, 46, 152, 102};
    if (signal < 0.85f) return {200, 58, 168, 102};
    return {242, 86, 190, 102};
}

static Color ProsElementColor(ResourceType type)
{
    switch (type)
    {
        case ResourceType::Fe: return {181, 70, 60, 255};
        case ResourceType::Ti: return {160, 176, 192, 255};
        case ResourceType::Si: return {212, 168, 80, 255};
        case ResourceType::Al: return {192, 192, 200, 255};
        case ResourceType::Ca: return {232, 220, 192, 255};
        case ResourceType::H2: return {136, 204, 238, 255};
        case ResourceType::O2: return {85, 170, 153, 255};
        case ResourceType::C:  return {64, 64, 64, 255};
        default: return {150, 150, 150, 255};
    }
}


static const char* ProsConfLabel(float conf)
{
    if (conf >= 0.80f) return "Certain";
    if (conf >= 0.60f) return "High";
    if (conf >= 0.40f) return "Moderate";
    if (conf >= 0.20f) return "Low";
    return "Very Low";
}

// --- Prospecting energy accounting -----------------------------------------
// Sweeps, drills, and lab work all cost energy from the unit's storage. The
// UI gates on affordability so costs are visible before committing, and
// charges only when the action actually succeeds.

static bool ProsCanAfford(const Unit* unit, float cost)
{
    if (cost <= 0.0f) return true;
    return unit->GetStoredResource(ResourceType::ENERGY) >= cost;
}

static bool ProsChargeEnergy(Unit* unit, float cost, const char* action)
{
    if (cost <= 0.0f) return true;

    if (!unit->ConsumeResource(ResourceType::ENERGY, cost))
    {
        unit->PublicShowMessage(
            TextFormat("Not enough energy for %s: need %.0f E, have %.0f E.",
                       action, cost, unit->GetStoredResource(ResourceType::ENERGY)));
        return false;
    }
    return true;
}

// Rounded grid cell base: state-driven fill, hover/selection borders.
// The class ring.
//
// The cell's FILL already carries sweep signal, so class goes on the border
// instead of competing for the same pixels: how much is there is the shade,
// how well you know it is the ring. Unclassified ground draws no ring at all,
// which is what makes surveyed ground stand out from blind ground at a
// glance across the whole lattice.
static void ProsDrawClassRing(Rectangle r, ResourceClass cls)
{
    if (cls == ResourceClass::UNCLASSIFIED) return;

    Color c = ExtClassColor(cls);
    float thickness = (cls == ResourceClass::MEASURED) ? 2.2f : 1.6f;
    DrawRectangleRoundedLinesEx({r.x + 1.0f, r.y + 1.0f, r.width - 2.0f, r.height - 2.0f},
                                0.22f, 4, thickness, c);
}

// ---------------------------------------------------------------------------
// The block model: four depth layers as exploded isometric plates.
//
// Replaces the flat one-depth-at-a-time grid. Three channels carry three
// variables and none of them fight:
//
//     height of the surface  = grade      how good
//     colour of the surface  = class      how sure
//     position in the stack  = depth      how hard to reach
//
// Height for grade is what makes it legible at a glance: an ore body becomes
// a hill, and a hill has an obvious peak, shape and extent. Sixty-four shaded
// squares do not. See docs/design/prospecting/block-model-design.md.
// ---------------------------------------------------------------------------

struct BlockCell
{
    float grade = 0.0f;          // targeted-resource yield, normalised 0-1
    ResourceClass cls = ResourceClass::UNCLASSIFIED;
};

// Screen geometry for the stack. GAP is DERIVED, never hand-tuned: an
// isometric diamond of an NxN lattice is 2*N*tileY tall, and relief lifts its
// surface up to reliefMax above its own base plane, so the next plate can only
// begin below both plus a visible clearance. Hand-tuning this is exactly how
// plates end up silently overlapping.
struct BlockModelGeom
{
    float tileX = 0.0f, tileY = 0.0f, relief = 0.0f, gap = 0.0f;
    float originX = 0.0f, originY = 0.0f;
    int   size = PROSPECTING_GRID_SIZE;
    // How far this plate is pushed down so that its HIGHEST point lands on
    // its own slot, whatever its data. Filled in once the layers are built.
    //
    // Without it a plate's position depends on how rich it is relative to the
    // rest of the stack: lift is normalised against the max grade across ALL
    // four layers, so on an unsurveyed field -- every cell holding its own
    // layer mean -- the richest layer floats to the full relief and the
    // poorer ones sit lower, by more the poorer they are. Measured on the
    // playtest: plate-to-line gaps of 24 / 27 / 35 / 40 px going down, read
    // as the stack drifting away from its own borders.
    //
    // Amplitude still comes from the shared scale, so a barren layer is still
    // visibly flatter than the ore -- it is only the plate's PLACEMENT that
    // is now its own business.
    float plateDrop[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

    Vector2 Iso(float gx, float gy, int layer, float lift) const
    {
        int L = layer < 0 ? 0 : (layer > 3 ? 3 : layer);
        return { originX + (gx - gy) * tileX,
                 originY + (gx + gy) * tileY + layer * gap + plateDrop[L] - lift };
    }
};

static BlockModelGeom MakeBlockGeom(int gridSize, float x, float y, float w, float h)
{
    BlockModelGeom g;
    g.size = gridSize;

    // Fit the whole stack inside the area given, then derive the gap from it.
    g.tileX = (w - 84.0f) / (2.0f * gridSize);
    // Flatter than a 2:1 isometric on purpose, for two reasons. Four exploded
    // plates plus their relief have to fit one panel, and every degree of
    // extra tilt costs vertical budget that then gets scaled back out of the
    // width -- at 0.46 the stack shrank 42% and the model used less than half
    // the space it had. And the flatter the plate, the more plainly it reads
    // as a HORIZONTAL PLANE at one depth: tilt invites the axis running away
    // from the viewer to be read as depth, which is exactly the misreading
    // PlateDepthM exists to kill. 0.28 -> 0.22 on that second count.
    g.tileY = g.tileX * 0.22f;
    float diamondH = 2.0f * gridSize * g.tileY;
    // Relief 0.30 -> 0.45 -> 0.60 across two playtest rounds ("the curvature
    // is not enough to be clearly visible"). Height alone never reads well
    // from a flat-lit iso plate, so DrawBlockLayer also hill-shades the
    // surface by slope -- which is what finally makes the shape legible --
    // and the gap below is derived from this, so plates never overlap.
    g.relief = std::max(24.0f, diamondH * 0.60f);
    const float clearance = 7.0f;
    g.gap = diamondH + g.relief + clearance;

    float stackH = 3.0f * g.gap + diamondH + g.relief;
    float scale = std::min(1.0f, (h - 14.0f) / stackH);
    g.tileX *= scale; g.tileY *= scale; g.relief *= scale; g.gap *= scale;

    g.originX = x + 74.0f + gridSize * g.tileX;
    g.originY = y + g.relief * scale + 6.0f;
    return g;
}

// One plate. Painter's algorithm front-to-back within the plate; corner
// heights are averaged from the blocks that touch them, so the surface reads
// as ground rather than as data resolution.
// The strata palette, shared by the borehole strip (full strength) and the
// plates' resting tone (dimmed) -- declared ahead of both users.
// Basalt was {39,42,48}: so dark that everything drawn on it -- vesicles,
// joints, the whole texture -- was multiplied down into a flat smudge, and
// the band read as dim rather than as dense. Lifted enough to carry detail,
// and NEUTRAL rather than blue: the first lift went to {52,56,64} and put it
// in the fractured layer's cool grey, so the two deepest bands stopped
// telling apart. Blue is now layer 2's alone, and basalt is still plainly
// the darkest rock in the column.
// From bed_palette.h, like every other picture of the ground: the textured
// body is BED_ROCK, which is lifted just far enough that the texture reads.
static constexpr Color DP_ROCK_COL[4]  = {BedPalette(0, BED_ROCK), BedPalette(1, BED_ROCK),
                                          BedPalette(2, BED_ROCK), BedPalette(3, BED_ROCK)};
// How the one texture per stratum is laid into each projection. In the strip
// it is EXACTLY 1:1 -- one texel per screen pixel. This was 118, a 0.92
// minification, and that alone was enough to average the finest grain into a
// wash: anything a pixel or two across arrived blurred, so regolith read as
// mush next to basalt's chunkier vesicles. A texture whose smallest feature
// is a pixel has to be sampled at the size it was drawn.
// On a plate, which is far wider, one stretched tile would magnify the grain
// past recognition, so it repeats: at x2 a clast on the plate is about the
// size of the same clast in the band.
static constexpr float DP_ROCK_TEX_PX = static_cast<float>(RockTexture::SIZE);
static constexpr float BLOCK_TEX_REPEAT = 2.0f;
// How far a plate's DRAWN surface hangs below its stratum's top boundary,
// as a fraction of the plate diamond's half-height (see DockFromBlock).
static constexpr float BLOCK_PLATE_TUCK = 0.50f;

// The y of a stratum's top boundary -- the line the plate hangs under, the
// line the strip's band starts at, and the line the depth label names.
// Derived in ONE place so those three cannot drift apart; they did, the first
// time the plates moved and the labels stayed anchored to the plate instead.
static float BlockPlateLineY(const BlockModelGeom& g, int layer)
{
    // The plate's own ceiling sits at its slot (see plateDrop), so the line is
    // simply a little above that -- no relief term, and the same offset for
    // every plate however rich or poor its layer is.
    float slot = g.originY + layer * g.gap + g.size * g.tileY;
    return slot - g.size * g.tileY * BLOCK_PLATE_TUCK;
}


// The one lift law. Everything that has to sit ON a plate's surface -- the
// plate itself, the hover outline, the pick, the ends of the prescribed line
// -- goes through these, so none of them can drift from the drawn ground
// when the relief or the law changes (the x1.5 relief pass put the rim a
// plate-height under its plate; the x2 lattice would have done it again).
// Corner heights average the blocks that touch them, so the surface reads
// as ground rather than as data resolution; the 0.8 power lifts the middle
// grades, which is where most of a mound's flank lives.
static float BlockCornerLift(const std::vector<BlockCell>& cells, int N, float maxGrade,
                            float relief, int i, int j)
{
    float sum = 0.0f; int n = 0;
    for (int dj = -1; dj <= 0; dj++)
        for (int di = -1; di <= 0; di++)
        {
            int a = i + di, b = j + dj;
            if (a < 0 || b < 0 || a >= N || b >= N) continue;
            sum += cells[b * N + a].grade; n++;
        }
    if (n == 0) return 0.0f;
    float t = std::min((sum / n) / std::max(maxGrade, 0.0001f), 1.0f);
    return powf(t, 0.8f) * relief;
}
// The surface at a cell's centre: the mean of its four drawn corners.
static float BlockCellLift(const std::vector<BlockCell>& cells, int N, float maxGrade,
                          float relief, int i, int j)
{
    i = std::clamp(i, 0, N - 1); j = std::clamp(j, 0, N - 1);
    return 0.25f * (BlockCornerLift(cells, N, maxGrade, relief, i,     j)
                  + BlockCornerLift(cells, N, maxGrade, relief, i + 1, j)
                  + BlockCornerLift(cells, N, maxGrade, relief, i + 1, j + 1)
                  + BlockCornerLift(cells, N, maxGrade, relief, i,     j + 1));
}
// What the plates were drawn with this frame, handed to whatever draws on them.
struct BlockPlateLift
{
    const std::vector<std::vector<BlockCell>>* layers = nullptr;
    float maxGrade = 0.0001f;
    float At(const BlockModelGeom& g, int L, int i, int j) const
    {
        if (!layers || L < 0 || L >= static_cast<int>(layers->size())) return 0.0f;
        return BlockCellLift((*layers)[L], g.size, maxGrade, g.relief, i, j);
    }
};

static void DrawBlockLayer(const BlockModelGeom& g, const std::vector<BlockCell>& cells,
                               int layer, float maxGrade, float plateLight,
                               Font labelFont, float sp,
                               const char* depthLabel, const char* levelLabel,
                               std::vector<Rectangle>* hitBoxes, std::vector<int>* hitIndex,
                               const Texture2D* tex = nullptr, float rimPulse = 0.0f)
{
    const int N = g.size;
    // How lit this plate is, decided by the focus law on the facade and
    // eased there. It used to be powf(0.84, layer) -- depth alone, so all
    // four competed for attention at once and the deep ones were never fully
    // readable however long you looked at them.
    const float fade = plateLight;
    // The stratum's generated rock (rock_texture.h), laid over the plate so
    // a clast spans about a cell -- the same ground the borehole strip shows
    // in section, read here as a surface instead of as data. Modulated by the
    // cell's fill, so class colour and stratum tone survive underneath it.
    // The gain is exactly 2 against the texture's mean of exactly 128: a
    // textured plate averages the tone the flat fill would have had, which is
    // why texture could be added without re-tuning a single palette entry.
    const bool textured = tex != nullptr && tex->id != 0;
    const float texGain = 2.0f;

    auto cornerLift = [&](int i, int j) -> float
    {
        return BlockCornerLift(cells, N, maxGrade, g.relief, i, j);
    };
    auto clamp255 = [](float v) {
        return static_cast<unsigned char>(std::clamp(v, 0.0f, 255.0f));
    };
    if (textured) rlSetTexture(tex->id);

    for (int j = 0; j < N; j++)
    {
        for (int i = 0; i < N; i++)
        {
            const BlockCell& c = cells[j * N + i];
            float l00 = cornerLift(i, j),     l10 = cornerLift(i + 1, j);
            float l11 = cornerLift(i + 1, j + 1), l01 = cornerLift(i, j + 1);
            Vector2 q[4] = {
                g.Iso(static_cast<float>(i),     static_cast<float>(j),     layer, l00),
                g.Iso(static_cast<float>(i + 1), static_cast<float>(j),     layer, l10),
                g.Iso(static_cast<float>(i + 1), static_cast<float>(j + 1), layer, l11),
                g.Iso(static_cast<float>(i),     static_cast<float>(j + 1), layer, l01)
            };

            // A plate's resting tone IS its stratum: the same DP_ROCK_COL
            // the borehole strip paints full-strength, dimmed to a quieter
            // twin. Colour = class still holds, but the class fades toward
            // the rock as certainty falls -- MEASURED speaks in full class
            // colour, INFERRED is mostly a guess so it is mostly rock, and
            // UNCLASSIFIED ground simply looks like its stratum. Relief
            // lightness keeps tracking believed grade.
            Color rock = DP_ROCK_COL[layer];
            Color ground = {
                static_cast<unsigned char>(EXT_PANEL_BG.r + (rock.r - EXT_PANEL_BG.r) * 0.80f),
                static_cast<unsigned char>(EXT_PANEL_BG.g + (rock.g - EXT_PANEL_BG.g) * 0.80f),
                static_cast<unsigned char>(EXT_PANEL_BG.b + (rock.b - EXT_PANEL_BG.b) * 0.80f),
                255 };
            Color base = ExtClassColor(c.cls);
            float classW = c.cls == ResourceClass::MEASURED   ? 0.90f
                         : c.cls == ResourceClass::INDICATED  ? 0.75f
                         : c.cls == ResourceClass::INFERRED   ? 0.40f : 0.12f;
            Color tone = {
                static_cast<unsigned char>(ground.r + (base.r - ground.r) * classW),
                static_cast<unsigned char>(ground.g + (base.g - ground.g) * classW),
                static_cast<unsigned char>(ground.b + (base.b - ground.b) * classW),
                255 };
            float lit = (0.65f + 0.35f * std::min(c.grade / std::max(maxGrade, 0.0001f), 1.0f)) * fade;
            Color fill = {
                static_cast<unsigned char>(EXT_PANEL_BG.r + (tone.r - EXT_PANEL_BG.r) * lit),
                static_cast<unsigned char>(EXT_PANEL_BG.g + (tone.g - EXT_PANEL_BG.g) * lit),
                static_cast<unsigned char>(EXT_PANEL_BG.b + (tone.b - EXT_PANEL_BG.b) * lit),
                255 };

            // Hill-shading (Dark Plating: light implied from the upper-left).
            // A face tilting toward the viewer (front corner above the back)
            // and toward the left catches light; one falling away loses it.
            // Slope, not height, is what the eye reads as shape -- this is
            // what makes the curvature legible at any relief. Slope is
            // measured in relief-per-plate-width, so a mound keeps the same
            // shading whether the lattice is 8 or 32 cells across (a denser
            // lattice halves the per-cell rise; it must not halve the light).
            // tanh keeps the gradation: steep flanks saturate gently instead
            // of clipping to a flat two-tone.
            float perCell = static_cast<float>(N) / std::max(g.relief, 1.0f);
            float toward  = (l11 - l00) * perCell;
            float left    = (l01 - l10) * perCell;
            // The lit side swings further than the shadowed side: a face in
            // shadow still has to show its craters and its class colour.
            float slope   = tanhf(0.45f * toward + 0.25f * left);
            float shade   = 1.0f + (slope >= 0.0f ? 0.70f : 0.50f) * slope;
            Color lit3 = { clamp255(fill.r * shade), clamp255(fill.g * shade),
                           clamp255(fill.b * shade), 255 };

            if (textured)
            {
                // One quad per cell, all on the one texture, so the whole
                // plate is a single batch. Same winding as the triangles.
                Color m = { clamp255(lit3.r * texGain), clamp255(lit3.g * texGain),
                            clamp255(lit3.b * texGain), 255 };
                const float tr = BLOCK_TEX_REPEAT;
                float u0 = static_cast<float>(i) * tr / N,     v0 = static_cast<float>(j) * tr / N;
                float u1 = static_cast<float>(i + 1) * tr / N, v1 = static_cast<float>(j + 1) * tr / N;
                rlCheckRenderBatchLimit(4);
                rlBegin(RL_QUADS);
                rlColor4ub(m.r, m.g, m.b, m.a);
                rlNormal3f(0.0f, 0.0f, 1.0f);
                rlTexCoord2f(u0, v0); rlVertex2f(q[0].x, q[0].y);
                rlTexCoord2f(u0, v1); rlVertex2f(q[3].x, q[3].y);
                rlTexCoord2f(u1, v1); rlVertex2f(q[2].x, q[2].y);
                rlTexCoord2f(u1, v0); rlVertex2f(q[1].x, q[1].y);
                rlEnd();
            }
            else
            {
                // Two triangles rather than a quad -- raylib fills triangles
                // only, and the winding has to be consistent or faces drop out.
                //
                // This is the FALLBACK, and it is brutally slow: measured at
                // 216 ms/frame against 27 for the textured path above, because
                // each DrawTriangle goes through the generic batch while the
                // textured path binds once and pushes 4096 quads into a single
                // batch. Do not "simplify" the textured path into this one --
                // it is 8x faster, not a decoration.
                DrawTriangle(q[0], q[3], q[2], lit3);
                DrawTriangle(q[0], q[2], q[1], lit3);
                DrawLineEx(q[0], q[1], 0.6f, lit3);
                DrawLineEx(q[1], q[2], 0.6f, lit3);
            }

            if (hitBoxes && hitIndex)
            {
                float minX = std::min(std::min(q[0].x, q[1].x), std::min(q[2].x, q[3].x));
                float maxX = std::max(std::max(q[0].x, q[1].x), std::max(q[2].x, q[3].x));
                float minY = std::min(std::min(q[0].y, q[1].y), std::min(q[2].y, q[3].y));
                float maxY = std::max(std::max(q[0].y, q[1].y), std::max(q[2].y, q[3].y));
                hitBoxes->push_back({minX, minY, maxX - minX, maxY - minY});
                hitIndex->push_back(j * N + i);
            }
        }
    }

    if (textured) rlSetTexture(0);

    // The active-plate rim (section 9.4: the stratum being cut rim-lights its
    // plate). Drawn HERE, not with the trace, because only this function knows
    // cornerLift -- the plate's surface floats up to g.relief above its base
    // plane, so a rim computed at lift 0 sat below the plate it was meant to
    // hug, and the x1.5 relief pass made that gap plain. Tracing the boundary
    // through the same cornerLift the surface uses cannot drift by
    // construction, whatever the relief.
    if (rimPulse > 0.0f)
    {
        Color rim = Fade({244, 198, 106, 255}, rimPulse);
        auto edge = [&](int i0, int j0, int i1, int j1)
        {
            int steps = std::max(std::abs(i1 - i0), std::abs(j1 - j0));
            Vector2 prev = g.Iso(static_cast<float>(i0), static_cast<float>(j0),
                                 layer, cornerLift(i0, j0));
            for (int t = 1; t <= steps; t++)
            {
                int i = i0 + (i1 - i0) * t / steps;
                int j = j0 + (j1 - j0) * t / steps;
                Vector2 cur = g.Iso(static_cast<float>(i), static_cast<float>(j),
                                    layer, cornerLift(i, j));
                DrawLineEx(prev, cur, 2.0f, rim);
                prev = cur;
            }
        };
        edge(0, 0, N, 0);   edge(N, 0, N, N);
        edge(N, N, 0, N);   edge(0, N, 0, 0);
    }

    // Depth ruling out to the left edge of this plate. Anchored to the
    // stratum's BOUNDARY, which is the depth the label names -- not to the
    // plate, which hangs below it by design (BlockPlateLineY).
    Vector2 leftCorner = g.Iso(0.0f, static_cast<float>(N), layer, 0.0f);
    leftCorner.y = BlockPlateLineY(g, layer);
    float labelX = g.originX - N * g.tileX - 68.0f;
    for (float dx = labelX + 44.0f; dx < leftCorner.x - 5.0f; dx += 6.0f)
        DrawLineEx({dx, leftCorner.y}, {dx + 2.5f, leftCorner.y}, 1.0f,
                   Fade(EXT_ACCENT_CYAN, 0.12f + 0.20f * std::clamp(fade, 0.0f, 1.0f)));
    // The label belongs to the plate, so it recedes with it -- never all the
    // way out, since it is also the depth scale of the whole stack.
    float labelA = 0.40f + 0.60f * std::clamp(fade, 0.0f, 1.0f);
    // Scaled like every other label in this view (ExtFS). The level name also
    // gains a point of base size: it is the word that says WHICH layer you are
    // looking at, and it was the smallest thing on screen.
    DrawTextEx(labelFont, depthLabel, {labelX, leftCorner.y - 12.0f}, ExtFS(11.0f), sp,
               Fade(EXT_ACCENT_CYAN, labelA));
    DrawTextEx(labelFont, levelLabel, {labelX, leftCorner.y + 2.0f}, ExtFS(9.0f), sp,
               Fade(EXT_DIM_TEXT, labelA));
}


// ===========================================================================
// THE BOREHOLE DOCK -- the drill-dock port (variant b: seam-aligned).
// One ground across the dock strip and the block model; the plate slots sit
// at the strip's band centres so both share one depth mapping, which is what
// lets the prescribed line render dead straight and keeps its cursor level
// with the mud panel's. Recipes per docs/design/graphics/dark-plating.md
// (sections 4-6, 9); reference docs/design/prospecting/prototypes/drill-dock.html.
// ===========================================================================

static const Color DP_OUT          = {10, 14, 20, 255};
// DP_ROCK_COL lives above DrawBlockLayer, which shares it.
// the contact line is the bed's DEEP, and the loose grain its MID (bed_palette.h)
static constexpr Color DP_ROCK_EDGE[4] = {BedPalette(0, BED_DEEP), BedPalette(1, BED_DEEP),
                                          BedPalette(2, BED_DEEP), BedPalette(3, BED_DEEP)};
static constexpr Color DP_ROCK_GRAIN[4]= {BedPalette(0, BED_MID), BedPalette(1, BED_MID),
                                          BedPalette(2, BED_MID), BedPalette(3, BED_MID)};
static const Color DP_ICE_FLECK    = {160, 225, 245, 255};
static const Color PROS_STRING_MID   = {119, 135, 154, 255};
static const Color PROS_STRING_LIT   = {232, 240, 248, 255};
static const Color PROS_SHADOW_HAIR  = {160, 190, 215, 255};

// Deterministic speckle: fixed seed per drawing pass, so the ground never
// shimmers between frames (Dark Plating section 5).
static unsigned dpGrain = 1;
static float DpRnd()
{
    dpGrain = (dpGrain * 16807u) % 2147483647u;
    return static_cast<float>(dpGrain) / 2147483647.0f;
}

// The strip's depth axis, shared by both vertical instruments -- prospecting's
// borehole strip and excavation's shaft. Pure geometry: bands in, depth<->y
// out, and nothing in it knows which module is drawing.
struct DockGeom
{
    float x = 0.0f, w = 0.0f, cx = 0.0f;
    float bandTop[5] = {0, 0, 0, 0, 0};

    float YOf(float m) const
    {
        int d = LayerOfDepthM(std::min(m, FULL_COLUMN_M - 0.01f));
        float t = (m - LayerTopM(d)) / LAYER_THICKNESS_M[d];
        return bandTop[d] + (bandTop[d + 1] - bandTop[d]) * t;
    }
    // ...and back again. The strata bands run the full width of the panel, so
    // any height in it IS a depth -- which is what lets the pointer read a
    // depth off the empty ground between the plates.
    float DepthAtY(float y) const
    {
        if (y <= bandTop[0]) return 0.0f;
        for (int d = 0; d < 4; d++)
        {
            if (y >= bandTop[d + 1]) continue;
            float span = std::max(1.0f, bandTop[d + 1] - bandTop[d]);
            return LayerTopM(d) + LAYER_THICKNESS_M[d] * (y - bandTop[d]) / span;
        }
        return FULL_COLUMN_M;
    }
};

static DockGeom DockFromBlock(const BlockModelGeom& g, float stripX, float stripW)
{
    DockGeom d;
    d.x = stripX; d.w = stripW; d.cx = stripX + stripW * 0.5f;
    float slot[4];
    for (int L = 0; L < 4; L++)
        slot[L] = g.originY + L * g.gap + g.size * g.tileY;
    // Each band STARTS at its own plate: a plate is the top face of its rock,
    // so the rock hangs below it. That makes YOf(PlatePlaneM(L)) land on
    // plate L by construction, at any layout -- the plate and the line that
    // names it cannot drift apart. (The bands used to be CENTRED on the
    // plates, which put a plate in the middle of rock that was half above it.)
    //
    // The boundary sits above the plate so the plate hangs UNDER its own
    // ceiling. Two terms, and the first one is the whole lesson:
    //
    //   g.relief -- because a plate is drawn LIFTED, not at its base plane.
    //     cornerLift raises each corner by (grade/maxGrade)^0.8 * relief, so
    //     a field with nothing surveyed yet -- every cell holding the same
    //     layer mean -- lifts EVERY corner the full relief. Positioning
    //     against the base plane therefore put the visible plate 22 px above
    //     a line that was, on paper, 5 px above its base. The eye sees the
    //     lifted surface; the layout has to be told about it.
    //   the fraction -- the "a bit below" itself, applied to the drawn
    //     surface: a fully lifted plate rests half a half-height under its
    //     line.
    //
    // Referenced to the FULL lift on purpose. The layout must not move as
    // survey data arrives (the bands are the depth scale), so it is pinned to
    // the plate's ceiling: the richest cells rise toward the boundary and
    // poorer ground hangs further below it, which is the right reading.
    (void)slot;
    for (int L = 0; L < 4; L++) d.bandTop[L] = BlockPlateLineY(g, L);
    d.bandTop[4] = d.bandTop[3] + g.gap;
    return d;
}

// Winding per the block-layer convention: quads defined clockwise, filled as
// (0,3,2)+(0,2,1) or faces drop out.
static void DpFillQuad(Vector2 a, Vector2 b, Vector2 c, Vector2 d, Color col)
{
    DrawTriangle(a, d, c, col);
    DrawTriangle(a, c, b, col);
}
static void DpFillDiamond(float cx, float cy, float s, Color col)
{
    Vector2 t = {cx, cy - s}, r = {cx + s, cy}, b = {cx, cy + s}, l = {cx - s, cy};
    DpFillQuad(t, r, b, l, col);
}

// Dashed line with a phase, so a dash train can march (the advance) or spin
// (the string). raylib has no line dash; this is the whole of it.
static void DpDashed(Vector2 a, Vector2 b, float dash, float gap,
                       float phase, float th, Color c)
{
    float dx = b.x - a.x, dy = b.y - a.y;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 1.0f) return;
    dx /= len; dy /= len;
    float period = dash + gap;
    float s = fmodf(phase, period);
    if (s > 0.0f) s -= period;
    for (; s < len; s += period)
    {
        float s0 = std::max(0.0f, s), s1 = std::min(len, s + dash);
        if (s1 <= s0) continue;
        DrawLineEx({a.x + dx * s0, a.y + dy * s0},
                   {a.x + dx * s1, a.y + dy * s1}, th, c);
    }
}

// ---- metal (Dark Plating section 4) ---------------------------------------
// Heat context for the frame being drawn: a Gaussian around the bit, fed to
// every steel call so the glow spreads up the machine from the working point.
static float prosHeatAmt = 0.0f, prosHeatBitY = 0.0f;
static float ProsHeatAt(float y)
{
    float d = y - prosHeatBitY;
    return prosHeatAmt * expf(-(d * d) / (2.0f * 70.0f * 70.0f));
}
static Color DpSteel(float sh, float heat = 0.0f)
{
    sh = std::clamp(sh, 0.0f, 1.0f);
    float r = 96.0f + 142.0f * sh, g = 104.0f + 140.0f * sh, b = 118.0f + 134.0f * sh;
    float t = std::clamp(heat * 1.15f, 0.0f, 1.0f);
    r += (255.0f - r) * t;
    g += ((55.0f + 110.0f * sh) - g) * t;
    b += (25.0f - b) * t;
    return { static_cast<unsigned char>(r), static_cast<unsigned char>(g),
             static_cast<unsigned char>(b), 255 };
}
// One slice of a turned cylinder: five flat bands, specular off-centre left.
//
// Heat is a PARAMETER, not a lookup. It used to call ProsHeatAt, which reads
// the borehole dock's own globals -- so every banded part of excavation's rig
// (rod, joints, lower works, neck) was shaded by the auger's heat field, at
// the auger's sigma, centred on the auger's bit depth. Two machines cannot
// share one hotspot; a helper that reaches for module state is not shared, it
// is borrowed.
static void DpBandedSlice(float cx, float y, float hw, float hh,
                            const float tones[5][2], float heat)
{
    float x = cx - hw, wTot = hw * 2.0f, t = 0.0f;
    for (int k = 0; k < 5; k++)
    {
        DrawRectangleRec({x + wTot * t, y, wTot * tones[k][0] + 0.7f, hh},
                         DpSteel(tones[k][1], heat));
        t += tones[k][0];
    }
}
static const float DP_ROD_TONES[5][2]   = {{0.15f,0.11f},{0.17f,0.98f},{0.21f,0.58f},{0.27f,0.30f},{0.20f,0.07f}};
static const float DP_JOINT_TONES[5][2] = {{0.15f,0.16f},{0.18f,0.94f},{0.22f,0.56f},{0.26f,0.28f},{0.19f,0.10f}};
static const float DP_CHUCK_TONES[5][2] = {{0.17f,0.06f},{0.16f,0.62f},{0.22f,0.34f},{0.26f,0.18f},{0.19f,0.04f}};

// ---- drill string geometry (pass 6 constants, px) -------------------------
static const float PROS_DRILL_R = 15.0f, PROS_DRILL_RS = 8.6f, PROS_DRILL_RSB = 7.2f;
static const float PROS_ROD_TOP = 11.5f, PROS_PITCH = 19.0f;
static const float PROS_TILT = 1.7f, PROS_TH_T = 5.0f, PROS_TH_C = 1.9f;
static const float PROS_TAPER = PROS_PITCH * 1.5f, PROS_CONE = 18.0f;
static const float PROS_THREAD_LEN = PROS_PITCH * 6.2f;

static float prosSpin = 0.0f;          // the string's spin accumulator
struct ProsChip { float y, a, up; int layer; };
static std::vector<ProsChip> prosChips;

struct ProsRig
{
    float cx, surfY, bitY, coneApex, coneTop, threadTop;
};
static float ProsRodHalf(const ProsRig& r, float y)
{
    if (y >= r.coneTop)
        return std::max(0.5f, PROS_DRILL_RSB * (1.0f - (y - r.coneTop) / (r.coneApex - r.coneTop)));
    if (y >= r.threadTop)
        return PROS_DRILL_RS + (PROS_DRILL_RSB - PROS_DRILL_RS)
               * (y - r.threadTop) / std::max(1.0f, r.coneTop - r.threadTop);
    // above the thread: stepped sections handled by the shaft drawing; the
    // envelope just widens toward the chuck
    float t = std::clamp((r.threadTop - y) / 150.0f, 0.0f, 1.0f);
    return PROS_DRILL_RS + 0.5f + (PROS_ROD_TOP - PROS_DRILL_RS - 0.5f) * t;
}
static float ProsCrest(const ProsRig& r, float y)
{
    float start = r.coneTop - PROS_TAPER;
    if (y <= start) return PROS_DRILL_R;
    if (y >= r.coneTop) return ProsRodHalf(r, y);
    float t = std::clamp((y - start) / PROS_TAPER, 0.0f, 1.0f);
    return PROS_DRILL_R + (ProsRodHalf(r, y) - PROS_DRILL_R) * t;
}
static float ProsRadAt(const ProsRig& r, float y)
{
    return (y >= r.threadTop && y <= r.coneTop) ? ProsCrest(r, y) : ProsRodHalf(r, y);
}

// The helicoid, front or back sweep (Dark Plating section 6.1): each theta
// step owns a radial quad from root to crest; the sawtooth is the projection.
static void ProsDrawThread(const ProsRig& r, bool front)
{
    float span = r.coneTop - r.threadTop;
    if (span <= 6.0f) return;
    float thMax = (span / PROS_PITCH) * 2.0f * PI;
    const float step = 0.11f;

    struct Seg { Vector2 r0, c0, r1, c1; float e0x, e1x, c, s; };
    std::vector<Seg> segs;
    segs.reserve(static_cast<size_t>(thMax / step) + 4);
    for (float th = 0.0f; th < thMax; th += step)
    {
        float a0 = th + prosSpin, a1 = th + step + prosSpin;
        float c0 = cosf(a0), c1 = cosf(a1), cm = (c0 + c1) * 0.5f;
        if (front != (cm > 0.0f)) continue;
        float yb0 = r.threadTop + PROS_PITCH * th / (2.0f * PI);
        float yb1 = r.threadTop + PROS_PITCH * (th + step) / (2.0f * PI);
        float rc0 = ProsCrest(r, yb0), rc1 = ProsCrest(r, yb1);
        float rr0 = ProsRodHalf(r, yb0), rr1 = ProsRodHalf(r, yb1);
        if (rc0 - rr0 < 1.2f) continue;
        float s0 = -sinf(a0), s1 = -sinf(a1);        // left-hand helix
        Seg sg;
        sg.r0 = {r.cx + rr0 * s0, yb0 + PROS_TILT * c0 * (rr0 / PROS_DRILL_R)};
        sg.c0 = {r.cx + rc0 * s0, yb0 + PROS_TILT * c0 * (rc0 / PROS_DRILL_R)};
        sg.r1 = {r.cx + rr1 * s1, yb1 + PROS_TILT * c1 * (rr1 / PROS_DRILL_R)};
        sg.c1 = {r.cx + rc1 * s1, yb1 + PROS_TILT * c1 * (rc1 / PROS_DRILL_R)};
        sg.e0x = r.cx + (rc0 + 1.7f) * s0;
        sg.e1x = r.cx + (rc1 + 1.7f) * s1;
        sg.c = cm; sg.s = (s0 + s1) * 0.5f;
        segs.push_back(sg);
    }
    std::sort(segs.begin(), segs.end(), [](const Seg& p, const Seg& q){ return p.c < q.c; });

    // one flood outline pass under the whole sweep, then the faces --
    // per-segment strokes rib the surface (Dark Plating section 2)
    const float M = 1.4f;
    Color outCol = front ? DP_OUT : Color{16, 24, 32, 255};
    for (const Seg& s : segs)
    {
        DpFillQuad({s.r0.x, s.r0.y - M}, {s.e0x, s.c0.y - M},
                     {s.e1x, s.c1.y - M}, {s.r1.x, s.r1.y - M}, outCol);
        DpFillQuad({s.r0.x, s.r0.y - M}, {s.r1.x, s.r1.y - M},
                     {s.r1.x, s.r1.y + PROS_TH_T + M}, {s.r0.x, s.r0.y + PROS_TH_T + M}, outCol);
        DpFillQuad({s.e0x, s.c0.y - M}, {s.e1x, s.c1.y - M},
                     {s.e1x, s.c1.y + PROS_TH_C + M}, {s.e0x, s.c0.y + PROS_TH_C + M}, outCol);
    }
    auto band = [](float v){ return roundf(std::clamp(v, 0.0f, 1.0f) * 7.0f) / 7.0f; };
    auto dim  = [&](float v){ return front ? v : 0.15f + v * 0.44f; };
    for (const Seg& s : segs)
    {
        float c = std::max(0.0f, s.c), lt = (1.0f - s.s) * 0.5f;
        float heat = ProsHeatAt(s.r0.y);
        float shB = dim(band(0.40f + 0.30f * c + 0.18f * lt));
        float shU = dim(band(0.10f + 0.16f * c));
        float shR = dim(band(0.38f + 0.34f * c + 0.22f * lt));
        float shF = dim(band(0.33f + 0.46f * c + 0.14f * lt));
        // body slab (root thickness tapering to crest = the V that sharpens teeth)
        DpFillQuad(s.r0, s.c0, {s.c0.x, s.c0.y + PROS_TH_C}, {s.r0.x, s.r0.y + PROS_TH_T}, DpSteel(shB, heat));
        DpFillQuad(s.r0, s.r1, {s.r1.x, s.r1.y + PROS_TH_T}, {s.r0.x, s.r0.y + PROS_TH_T}, DpSteel(shB, heat));
        // underside in shadow
        DpFillQuad({s.r0.x, s.r0.y + PROS_TH_T * 0.55f}, {s.c0.x, s.c0.y + PROS_TH_C * 0.55f},
                     {s.c1.x, s.c1.y + PROS_TH_C}, {s.r1.x, s.r1.y + PROS_TH_T}, DpSteel(shU, heat));
        // crest rim
        DpFillQuad(s.c0, s.c1, {s.c1.x, s.c1.y + PROS_TH_C}, {s.c0.x, s.c0.y + PROS_TH_C}, DpSteel(shR, heat));
        // the ramp face itself
        DpFillQuad(s.r0, s.c0, s.c1, s.r1, DpSteel(shF, heat));
    }
    if (front)
    {
        for (const Seg& s : segs)
        {
            float g = roundf(std::clamp(0.54f + 0.30f * std::max(0.0f, s.c) + 0.06f, 0.0f, 1.0f) * 3.0f) / 3.0f;
            DrawLineEx({s.c0.x, s.c0.y + 0.8f}, {s.c1.x, s.c1.y + 0.8f}, 1.1f,
                       DpSteel(g, ProsHeatAt(s.c0.y)));
        }
    }
}

static void ProsDrawJoint(float cx, float y, float rr, bool big)
{
    float hh = big ? 5.6f : 4.6f, w = rr + (big ? 3.6f : 2.7f);
    DrawRectangleRec({cx - w - 1.8f, y - hh - 1.8f, (w + 1.8f) * 2.0f, hh * 2.0f + 3.6f}, DP_OUT);
    DpBandedSlice(cx, y - hh, w, hh * 2.0f, DP_JOINT_TONES, ProsHeatAt(y));
    DrawRectangleRec({cx - w, y - hh, w * 2.0f, 1.4f}, Fade(WHITE, 0.34f));
    DrawRectangleRec({cx - w, y + hh - 1.8f, w * 2.0f, 1.8f}, Fade(BLACK, 0.45f));
}

// The rig: powerhead, chuck, jointed rod, threaded stem, carbide cone.
static void ProsDrawString(const ProsRig& r, float topY)
{
    // rod silhouette + banded body, in thin slices so the taper stays banded
    for (float y = topY; y < r.coneApex; y += 1.4f)
    {
        float w = ProsRodHalf(r, y) + 1.8f;
        DrawRectangleRec({r.cx - w, y, w * 2.0f, 2.1f}, DP_OUT);
    }
    for (float y = topY; y < r.coneApex - 1.0f; y += 1.4f)
    {
        float w = ProsRodHalf(r, y);
        if (w < 0.7f) continue;
        DpBandedSlice(r.cx, y, w, 1.8f, DP_ROD_TONES, ProsHeatAt(y));
    }
    // chuck under the head, then joints where sections step
    float chuckTop = r.surfY - 46.0f;
    DrawRectangleRec({r.cx - PROS_ROD_TOP - 5.2f, chuckTop - 1.8f,
                      (PROS_ROD_TOP + 5.2f) * 2.0f, 15.6f}, DP_OUT);
    DpBandedSlice(r.cx, chuckTop, PROS_ROD_TOP + 3.6f, 12.0f, DP_CHUCK_TONES,
                    ProsHeatAt(chuckTop));
    DrawRectangleRec({r.cx - PROS_ROD_TOP - 3.6f, chuckTop, (PROS_ROD_TOP + 3.6f) * 2.0f, 2.0f}, Fade(WHITE, 0.22f));

    float run = r.threadTop - (r.surfY - 30.0f);
    int nj = run > 190.0f ? 2 : (run > 70.0f ? 1 : 0);
    for (int k = 1; k <= nj; k++)
        ProsDrawJoint(r.cx, (r.surfY - 30.0f) + run * k / (nj + 1),
                      ProsRodHalf(r, (r.surfY - 30.0f) + run * k / (nj + 1)), false);
    ProsDrawJoint(r.cx, r.threadTop, PROS_DRILL_RS + 0.8f, true);   // threads begin

    // carbide point: flat facets, brightest left
    float sh = r.coneApex - PROS_CONE + 1.4f, cw = PROS_DRILL_RSB * 0.9f;
    const float fac[3][3] = {{-1.0f, -0.34f, 0.90f}, {-0.34f, 0.28f, 0.52f}, {0.28f, 1.0f, 0.22f}};
    for (int k = 0; k < 3; k++)
    {
        Vector2 a = {r.cx + cw * fac[k][0], sh}, b = {r.cx + cw * fac[k][1], sh};
        DrawTriangle(a, {r.cx, r.coneApex - 1.2f}, b,
                     DpSteel(fac[k][2], std::min(1.0f, ProsHeatAt(sh) * 1.3f)));
    }
    DrawRectangleRec({r.cx - cw - 1.0f, sh - 1.3f, (cw + 1.0f) * 2.0f, 1.5f}, Fade(BLACK, 0.45f));
}

// The powerhead -- amber housing, vents, side pod with the state lamp,
// bolts, collar clamps. Anchored just above the surface and clamped to the
// clip, so it can NEVER be scissored away by a tight layout again.
static void ProsDrawHead(float cx, float surfY, float clipTop,
                         bool turning, bool cooling)
{
    float top = std::max(clipTop + 10.0f, surfY - 55.0f);
    auto box = [](float x, float y, float w, float h, Color fill, bool bev)
    {
        DrawRectangleRec({x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f}, DP_OUT);
        DrawRectangleRec({x, y, w, h}, fill);
        if (bev)
        {
            DrawRectangleRec({x, y, w, 2.6f}, Fade(WHITE, 0.30f));
            DrawRectangleRec({x, y, 2.6f, h}, Fade(WHITE, 0.14f));
            DrawRectangleRec({x, y + h - 2.6f, w, 2.6f}, Fade(BLACK, 0.30f));
            DrawRectangleRec({x + w - 2.6f, y, 2.6f, h}, Fade(BLACK, 0.22f));
        }
    };
    box(cx - 4.5f, top - 8.0f, 9.0f, 8.0f, {57, 66, 78, 255}, false);   // mast strap
    box(cx - 25.0f, top, 50.0f, 27.0f, {217, 150, 47, 255}, true);      // amber housing
    for (int i = 0; i < 3; i++)
    {
        DrawRectangleRec({cx - 15.0f, top + 6.0f + i * 7.0f, 30.0f, 3.4f}, {122, 81, 21, 255});
        DrawRectangleRec({cx - 15.0f, top + 6.0f + i * 7.0f + 2.3f, 30.0f, 1.1f}, Fade(BLACK, 0.5f));
    }
    DrawRectangleRec({cx - 22.0f, top + 2.5f, 3.0f, 3.0f}, {244, 198, 106, 255});  // bolts
    DrawRectangleRec({cx + 19.0f, top + 2.5f, 3.0f, 3.0f}, {244, 198, 106, 255});
    DrawRectangleRec({cx - 22.0f, top + 21.5f, 3.0f, 3.0f}, {244, 198, 106, 255});
    DrawRectangleRec({cx + 19.0f, top + 21.5f, 3.0f, 3.0f}, {244, 198, 106, 255});
    box(cx + 25.0f, top + 6.0f, 16.0f, 13.0f, {57, 66, 78, 255}, true); // motor pod
    DrawRectangleRec({cx + 29.5f, top + 9.5f, 4.0f, 4.0f},
                     cooling ? Color{255, 90, 40, 255}
                             : turning ? Color{255, 200, 77, 255}
                                       : Color{80, 225, 255, 255});
    box(cx - 10.0f, top + 27.0f, 20.0f, 9.0f, {74, 84, 95, 255}, true); // collar clamp
    box(cx - 7.0f, top + 36.0f, 14.0f, 8.0f, {57, 66, 78, 255}, true);
}

// The whole strip. Returns nothing; draws rock, hole, string, mud trace.
// During a trip the string is OUT of the hole: the drawn depth runs the true
// depth out and back on a half-sine (redline's lift) while the sim depth
// holds. Everything visual that follows the bit reads this, never depthM.
// Where the bit rests with no hole under it: just below the collar, so the
// rig reads as parked rather than as drilling nothing. The end-of-hole hoist
// lands EXACTLY here, which is why the handover from RETRACTING to DONE does
// not jump.
static constexpr float PROS_IDLE_DEPTH_M = 1.5f;

static float ProsShownDepthM(const LineHole& hole)
{
    // The hoist at the end of a hole: monotonic, back to the idle pose, on a
    // smoothstep -- a winch takes up, runs, and eases the last rods in. (The
    // trip below is the other motion: out AND BACK on a half-sine, because a
    // trip resumes the same hole.)
    if (hole.state == LineHoleState::RETRACTING)
    {
        float f = hole.pullDur > 0.0f
                ? std::clamp(hole.pullT / hole.pullDur, 0.0f, 1.0f) : 1.0f;
        float s = f * f * (3.0f - 2.0f * f);
        return PROS_IDLE_DEPTH_M + (hole.depthM - PROS_IDLE_DEPTH_M) * (1.0f - s);
    }
    if (!hole.tripping || hole.tripDur <= 0.0f) return hole.depthM;
    float f = std::clamp(hole.tripT / hole.tripDur, 0.0f, 1.0f);
    return hole.depthM * (1.0f - sinf(f * PI));
}

static void ProsDrawBoreholeDock(Unit* unit, ProspectingSystem* ps,
                                 const DockGeom& dg, float clipTop, float clipBot,
                                 float hoverM, float hoverU, float hoverAlpha,
                                 const Font& bodyFont, float sp, float fsSmall,
                                 const Texture2D* strata)
{
    (void)unit;
    const LineHole& hole = ps->lineHole;
    bool turning = hole.state == LineHoleState::DRILLING && !hole.tripping;
    bool cooling = turning && hole.dwelling;
    float surfY = dg.bandTop[0];
    float botY = dg.bandTop[4];

    // The spin is SCREW-TRUE in ground soft enough to bite: rotation rate is
    // derived so one turn descends one thread pitch on screen, which is what
    // locks the auger illusion to the actual advance (campaign: the old fixed
    // rate was HALF screw-true in regolith -- the drill looked pushed, not
    // screwed). Hard rock floors at a grind rate: turning faster than it
    // bites, which is honest. A dwell winds the spin down to a creep; a trip
    // backs the rods off in slow reverse.
    float dt = GetFrameTime();
    if (turning)
    {
        int L = LayerOfDepthM(hole.depthM);
        float pxPerM = (dg.bandTop[L + 1] - dg.bandTop[L]) / LAYER_THICKNESS_M[L];
        float screwTrue = DrillAdvanceAtM(hole.depthM) * pxPerM * 2.0f * PI / PROS_PITCH;
        prosSpin -= (cooling ? 1.1f : std::max(screwTrue, 6.0f) * hole.rpm) * dt;
    }
    else if (hole.tripping)
    {
        prosSpin += 2.4f * dt;
    }

    DisplayScale_BeginScissor(static_cast<int>(dg.x), static_cast<int>(clipTop),
                              static_cast<int>(dg.w), static_cast<int>(clipBot - clipTop));

    // The stage shakes with the work (redline): a rumble scaling with the
    // spindle, a jolt when the bit lets go. The whole dock translates as one
    // rigid console -- rock, string and cursors together -- inside the fixed
    // scissor and frame, so the console rattles in its mount.
    {
        float rpmN0 = hole.rpm / DRILL_RPM_MAX;
        float burst = std::max(0.0f, 1.0f - (ps->gameTime - hole.fracturedTime) / 0.6f);
        // The rumble scales with the GROUND: soft regolith hums, basalt
        // rattles the mount. Base is a whisper -- an idle crawl is near
        // still, and only drive x hardness earns real shake.
        float hardSh = DrillHardnessAtM(hole.depthM);
        float amp = (turning ? rpmN0 * rpmN0 * (0.25f + 1.2f * hardSh) : 0.0f)
                  + burst * 5.0f;
        float sx = amp > 0.01f ? (static_cast<float>(GetRandomValue(-100, 100)) / 100.0f) * amp : 0.0f;
        float sy = amp > 0.01f ? (static_cast<float>(GetRandomValue(-100, 100)) / 100.0f) * amp : 0.0f;
        rlPushMatrix();
        rlTranslatef(sx, sy, 0.0f);
    }

    // sky
    DrawRectangleRec({dg.x, clipTop, dg.w, surfY - clipTop}, {10, 16, 24, 255});
    dpGrain = 3;
    for (int i = 0; i < 8; i++)
        DrawRectangleRec({dg.x + DpRnd() * dg.w, clipTop + DpRnd() * (surfY - clipTop - 8.0f),
                          1.4f, 1.4f}, Fade({200, 220, 240, 255}, 0.5f));

    // The rock, full strength: this is the SAME ground the plates float on --
    // and now literally the same image. One generated texture per stratum,
    // tiled down the band here (a section) and stretched over the plate there
    // (a plan view), so the band and the plate beside it are one rock. The
    // hand-scattered speckle this replaces could not be: it was drawn from a
    // seeded LCG that only this strip ran.
    for (int L = 0; L < 4; L++)
    {
        float y0 = dg.bandTop[L], y1 = dg.bandTop[L + 1];
        if (strata != nullptr && strata[L].id != 0)
        {
            // x2 against the texture's mean of exactly 128 (rock_texture.h):
            // a textured band holds the mean tone the flat fill had, so the
            // stratum palette did not have to be re-tuned for texture.
            Color tint = { static_cast<unsigned char>(std::min(255, DP_ROCK_COL[L].r * 2)),
                           static_cast<unsigned char>(std::min(255, DP_ROCK_COL[L].g * 2)),
                           static_cast<unsigned char>(std::min(255, DP_ROCK_COL[L].b * 2)),
                           255 };
            float k = static_cast<float>(RockTexture::SIZE) / DP_ROCK_TEX_PX;
            // Each band enters the tile at a different row, so four bands of
            // similar height cannot line up into a visible repeat.
            float off = static_cast<float>(L) * 41.0f;
            DrawTexturePro(strata[L], {0.0f, off, dg.w * k, (y1 - y0) * k},
                           {dg.x, y0, dg.w, y1 - y0}, {0.0f, 0.0f}, 0.0f, tint);
        }
        else
        {
            DrawRectangleRec({dg.x, y0, dg.w, y1 - y0}, DP_ROCK_COL[L]);
        }
        DrawRectangleRec({dg.x, y0, dg.w, 2.0f}, DP_ROCK_EDGE[L]);
    }
    DrawRectangleRec({dg.x, surfY - 1.8f, dg.w, 2.0f}, {74, 85, 96, 255});

    // depth figures down the right edge
    for (int L = 0; L <= 4; L++)
    {
        const char* t = TextFormat("%d", static_cast<int>(L == 4 ? FULL_COLUMN_M : LayerTopM(L)));
        float tw = MeasureTextEx(bodyFont, t, fsSmall, sp).x;
        DrawTextEx(bodyFont, t, {dg.x + dg.w - tw - 4.0f, dg.bandTop[L] + 3.0f},
                   fsSmall, sp, Fade(EXT_DIM_TEXT, 0.9f));
    }

    ProsRig rig;
    rig.cx = dg.cx; rig.surfY = surfY;
    prosHeatAmt = hole.heat;
    // The string is only in the ground while it is cutting or coming out; a
    // DONE hole is a hole with the rig parked over it.
    bool stringInGround = hole.state == LineHoleState::DRILLING ||
                          hole.state == LineHoleState::RETRACTING;
    float depthShown = stringInGround ? ProsShownDepthM(hole) : PROS_IDLE_DEPTH_M;
    rig.bitY = dg.YOf(depthShown);
    rig.coneApex = rig.bitY;                    // the tip IS the depth
    rig.coneTop = rig.coneApex - PROS_CONE;
    rig.threadTop = std::max(std::min(rig.bitY - PROS_THREAD_LEN,
                                      rig.coneTop - 3.0f * PROS_PITCH), surfY + 10.0f);
    prosHeatBitY = rig.bitY;

    // borehole with ragged walls, cut to the DEEPEST point the bit reached
    // -- the hole stays a hole while a trip lifts the string out of it
    // The HOLE outlives the string in it: once cut, it stays cut to the
    // deepest point the bit reached, through the hoist and after it.
    float cutY = dg.YOf(hole.state == LineHoleState::NONE ||
                        hole.state == LineHoleState::AIMING
                        ? PROS_IDLE_DEPTH_M : hole.depthM);
    float bw = PROS_DRILL_R * 2.0f + 9.0f;
    DrawRectangleRec({rig.cx - bw / 2.0f, surfY, bw, cutY - surfY + 4.0f}, {14, 11, 8, 255});
    dpGrain = 29;
    for (float y = surfY; y < cutY + 2.0f; y += 7.0f)
    {
        DrawRectangleRec({rig.cx - bw / 2.0f - 2.0f - DpRnd() * 2.6f, y, 3.4f + DpRnd() * 2.6f, 6.0f}, Fade(BLACK, 0.8f));
        DrawRectangleRec({rig.cx + bw / 2.0f - 1.4f + DpRnd() * 2.6f, y, 3.4f + DpRnd() * 2.6f, 6.0f}, Fade(BLACK, 0.8f));
    }
    DrawRectangleRec({rig.cx - bw / 2.0f, surfY, 5.0f, cutY - surfY + 4.0f}, Fade(BLACK, 0.45f));
    DrawRectangleRec({rig.cx + bw / 2.0f - 5.0f, surfY, 5.0f, cutY - surfY + 4.0f}, Fade(BLACK, 0.45f));

    // casing at the collar, spoil mounds either side
    DrawEllipse(static_cast<int>(rig.cx - 34.0f), static_cast<int>(surfY - 1.0f),
                16.0f, 6.0f, {70, 62, 49, 255});
    DrawEllipse(static_cast<int>(rig.cx + 34.0f), static_cast<int>(surfY - 1.0f),
                16.0f, 6.0f, {70, 62, 49, 255});
    DrawEllipse(static_cast<int>(rig.cx - 38.0f), static_cast<int>(surfY - 3.0f),
                6.0f, 2.2f, Fade(WHITE, 0.08f));
    DrawEllipse(static_cast<int>(rig.cx + 30.0f), static_cast<int>(surfY - 3.0f),
                6.0f, 2.2f, Fade(WHITE, 0.08f));
    DrawRectangleRec({rig.cx - 24.0f, surfY - 10.0f, 48.0f, 12.0f}, DP_OUT);
    DrawRectangleRec({rig.cx - 22.0f, surfY - 8.5f, 44.0f, 9.0f}, {28, 37, 48, 255});
    DrawRectangleRec({rig.cx - 22.0f, surfY - 8.5f, 44.0f, 1.8f}, Fade(WHITE, 0.18f));

    // the string
    ProsDrawThread(rig, false);
    ProsDrawString(rig, clipTop + 4.0f);
    ProsDrawThread(rig, true);

    // Cracks climb the string as the bit wears (redline's recipe, Dark
    // Plating hairline over OUT): a 3px near-black jag, a heat-orange glow
    // pass, a white catch-light offset right. They appear past 0.55 wear and
    // multiply toward the fracture; fixed per-crack seeds keep each one a
    // stable feature rather than per-frame noise.
    if (hole.state == LineHoleState::DRILLING && !hole.tripping && hole.wear > 0.55f)
    {
        int n = 1 + static_cast<int>((hole.wear - 0.55f) / 0.45f * 5.0f);
        for (int i = 0; i < n; i++)
        {
            unsigned sd = 48271u * static_cast<unsigned>(i + 3);
            auto crnd = [&sd]() {
                sd = sd * 48271u % 2147483647u;
                return static_cast<float>(sd % 1000u) / 1000.0f;
            };
            float y = rig.bitY - 14.0f - crnd() * 110.0f;
            if (y < surfY + 12.0f) continue;
            Vector2 p = {rig.cx - PROS_DRILL_R + 1.5f + crnd() * 9.0f, y};
            for (int s = 0; s < 6; s++)
            {
                Vector2 q = {p.x + (crnd() - 0.48f) * 11.0f, p.y + 2.5f + crnd() * 4.5f};
                DrawLineEx(p, q, 3.0f, {13, 8, 5, 255});
                DrawLineEx(p, q, 1.2f,
                           Fade({255, 130, 35, 255},
                                std::clamp(0.25f + hole.heat, 0.0f, 1.0f)));
                DrawLineEx({p.x + 1.6f, p.y}, {q.x + 1.6f, q.y}, 1.0f,
                           Fade(WHITE, 0.28f));
                p = q;
            }
        }
    }

    // heat glow pooling at the working point
    if (hole.heat > 0.04f)
    {
        DrawCircleGradient({rig.cx, rig.bitY}, 58.0f,
                           Fade({255, 110, 30, 255}, 0.42f * hole.heat), BLANK);
    }

    // cuttings ride the flights while the string actually cuts -- more of
    // them the harder it is driven
    float rpmN = hole.rpm / DRILL_RPM_MAX;
    if (turning && !cooling &&
        prosChips.size() < static_cast<size_t>(20.0f + 60.0f * rpmN))
        for (int i = 0; i < (rpmN > 0.6f ? 3 : 2); i++)
            prosChips.push_back({rig.bitY - 6.0f, DpRnd() * 6.28f,
                                 22.0f + DpRnd() * 22.0f, LayerOfDepthM(hole.depthM)});
    for (int i = static_cast<int>(prosChips.size()) - 1; i >= 0; i--)
    {
        ProsChip& c = prosChips[i];
        c.y -= c.up * dt * (turning ? (0.4f + 1.2f * rpmN) : 0.2f);
        c.a -= (2.0f + 8.0f * rpmN) * dt;
        if (c.y < surfY - 2.0f) { prosChips.erase(prosChips.begin() + i); continue; }
        Color cc = DP_ROCK_GRAIN[c.layer];
        DrawRectangleRec({rig.cx + (ProsRadAt(rig, c.y) + 2.2f) * sinf(c.a), c.y, 2.8f, 2.1f},
                         Fade(cc, cosf(c.a) > 0.0f ? 0.95f : 0.45f));
    }
    // debris tumbling in the annulus just above the bit -- never below it
    if (turning)
        for (int i = 0; i < 6; i++)
        {
            float a = fmodf(ps->gameTime * 0.7f + i * 1.7f, 6.28f);
            float dy = rig.bitY - 9.0f - fmodf(i * 15.0f + ps->gameTime * 11.0f, 40.0f);
            if (dy < surfY + 4.0f) continue;
            DrawRectangleRec({rig.cx + sinf(a) * (ProsRadAt(rig, dy) + 2.0f), dy, 2.6f, 2.6f},
                             Fade({120, 104, 84, 255}, 0.7f));
        }
    // sparks where hard rock is being cut
    float hardNow = DrillHardnessAtM(hole.depthM);
    if (turning && !cooling && hardNow > 0.5f)
        for (int i = 0; i < static_cast<int>(8.0f * hardNow * (0.3f + rpmN)); i++)
        {
            float a = static_cast<float>(GetRandomValue(0, 314)) / 100.0f;
            float r2 = 6.0f + static_cast<float>(GetRandomValue(0, 220)) / 10.0f;
            DrawRectangleRec({rig.cx + cosf(a) * r2,
                              rig.bitY + 6.0f - static_cast<float>(GetRandomValue(0, 60)) / 10.0f
                              + sinf(a) * 5.0f, 2.2f, 2.2f},
                             Fade({255, static_cast<unsigned char>(170 + GetRandomValue(0, 70)), 60, 255},
                                  0.4f + static_cast<float>(GetRandomValue(0, 50)) / 100.0f));
        }

    // the prescribed line, mud projection: shadow + advance below the bit
    if (hole.state != LineHoleState::NONE)
    {
        float endY = dg.YOf(hole.endM);
        Vector2 tip = {rig.cx, dg.YOf(std::min(ProsShownDepthM(hole), hole.endM)) + 3.0f};
        if (hole.depthM < hole.endM - 0.5f)
        {
            DrawLineEx(tip, {rig.cx, endY}, 6.0f, Fade(EXT_ACCENT_CYAN, 0.10f));
            DrawLineEx(tip, {rig.cx, endY}, 1.0f, Fade(PROS_SHADOW_HAIR, 0.30f));
            DpDashed(tip, {rig.cx, endY}, 4.0f, 8.0f, -ps->gameTime * 26.0f,
                       1.3f, Fade(EXT_ACCENT_CYAN, 0.55f));
            DrawRectangleRec({rig.cx - 5.0f, endY, 10.0f, 1.6f}, EXT_ACCENT_CYAN);
        }
        // assay ticks accrue down the drilled wall, Measured green
        for (float m = 6.0f; m < hole.depthM; m += 6.0f)
            DrawRectangleRec({rig.cx + PROS_DRILL_R + 6.0f, dg.YOf(m), 3.4f, 1.5f}, EXT_ACCENT_GREEN);
        // Twin cursor -- one dot per projection, so it exists only while
        // there is a bit for it to mark (Dark Plating section 9.3).
        if (stringInGround)
        {
            float pulse = 3.9f + 1.1f * sinf(ps->gameTime * 12.6f);
            DpFillDiamond(tip.x, tip.y, pulse + 1.4f, DP_OUT);
            DpFillDiamond(tip.x, tip.y, pulse, {244, 198, 106, 255});
        }
    }

    // past the redline the whole face warms -- felt before the gauge is read
    if (hole.heat > 0.78f)
        DrawRectangleRec({dg.x, clipTop, dg.w, clipBot - clipTop},
                         Fade({255, 60, 20, 255}, 0.10f * (hole.heat - 0.78f) / 0.22f));

    ProsDrawHead(rig.cx, surfY, clipTop, turning, cooling);

    // The core log (redline's third panel, folded into the dock): one lane
    // down the left edge, each stick graded by the thermal dose it was cut
    // under, in redline's own log legend. Sticks are counted PER STRATUM,
    // so they come out equal height on screen AND level with the string --
    // a fixed metre length could not be both, because the strip gives every
    // stratum an equal band while they hold 12/22/34/52 m.
    if (hole.state != LineHoleState::NONE)
    {
        float lx = dg.x + 4.0f, lw = 7.0f;
        float laneH = botY - surfY;
        // One ground joins the panels (Dark Plating section 9.1): the lane
        // reads depth through the SAME mapping as the strip and the string.
        DrawRectangleRec({lx - 1.5f, surfY - 1.5f, lw + 3.0f, laneH + 3.0f},
                         DP_OUT);
        for (int iv = 0; iv < PROS_LOG_INTERVALS; iv++)
        {
            float m0 = ProsLogTopM(iv);
            float m1 = ProsLogBottomM(iv);
            // Drawn through the STRIP's mapping, so the record stands level
            // with the string beside it. Equal sticks per stratum keep every
            // bar the same height even though the mapping is per-band.
            // Pixel-snapped: fractional stick edges rasterised to uneven
            // 0/1/2 px gaps, which read as random breaks in the record.
            float y0 = floorf(dg.YOf(m0)) + 1.0f;
            float y1 = floorf(dg.YOf(m1));
            if (y1 <= y0) continue;
            Color fill = {15, 24, 33, 255};                      // uncut
            switch (hole.logQ[iv])
            {
                case 3: fill = {147, 167, 184, 255}; break;      // intact
                case 2: fill = {92, 102, 117, 255};  break;      // partial
                case 1: fill = {58, 30, 22, 255};    break;      // lost: hot, not a hole
                default: break;
            }
            DrawRectangleRec({lx, y0, lw, y1 - y0}, fill);
            if (hole.logQ[iv] == 1)
                DrawRectangleLinesEx({lx, y0, lw, y1 - y0}, 1.0f, {150, 62, 34, 255});
            // volatiles tick on cut sticks of the icy stratum. Sticks are
            // per-stratum now, so this is a layer test, not a straddle test.
            if (hole.logQ[iv] != 0 && iv / PROS_LOG_PER_LAYER == 2)
                DrawRectangleRec({lx, y0, 2.0f, y1 - y0}, Fade(DP_ICE_FLECK, 0.85f));
        }
        // stratum seams, so the lane's linear scale stays tied to the rock
        for (int L = 1; L < 4; L++)
            DrawRectangleRec({lx - 1.5f, dg.YOf(LayerTopM(L)) - 0.5f,
                              lw + 3.0f, 1.2f}, Fade(DP_ROCK_EDGE[L], 0.9f));
        // the core-landing flash still pings the whole stratum it came from
        for (int L = 0; L < 4; L++)
        {
            if (!hole.cored[L]) continue;
            float flash = 1.0f - (ps->gameTime - hole.coredTime[L]) / 0.5f;
            if (flash > 0.0f)
                DrawRectangleRec({lx, dg.YOf(LayerTopM(L)), lw,
                                  dg.YOf(LayerBottomM(L)) - dg.YOf(LayerTopM(L))},
                                 Fade(WHITE, 0.6f * flash));
        }
        // The bit's own tick rides the lane as a third cursor, centred on the
        // SAME point as the strip's amber diamond (which sits +3 px, on the
        // cone tip) -- twin cursors share one ground, so they must be level to
        // the pixel, not merely close.
        DrawRectangleRec({lx - 1.5f, dg.YOf(std::min(depthShown, hole.endM)) + 2.0f,
                          lw + 3.0f, 2.0f}, {244, 198, 106, 255});

        // The lane's legend, redline's own chip, bottom-right of the box:
        // a small backed console plate so it reads on any rock behind it.
        {
            float gw = 42.0f, gh = 42.0f;
            float gx = dg.x + dg.w - gw - 5.0f;
            float gy = botY - gh - 5.0f;
            DrawRectangleRec({gx - 1.5f, gy - 1.5f, gw + 3.0f, gh + 3.0f}, DP_OUT);
            DrawRectangleRec({gx, gy, gw, gh}, {13, 21, 30, 235});
            struct { Color c; const char* n; } items[4] = {
                {{147, 167, 184, 255}, "INTCT"},
                {{92, 102, 117, 255},  "PART"},
                {{58, 30, 22, 255},    "LOST"},
                {DP_ICE_FLECK,       "ICE"},
            };
            for (int k = 0; k < 4; k++)
            {
                float ry = gy + 3.0f + k * 10.0f;
                DrawRectangleRec({gx + 4.0f, ry + 1.0f, 6.0f, 6.0f}, items[k].c);
                if (k == 2)
                    DrawRectangleLinesEx({gx + 4.0f, ry + 1.0f, 6.0f, 6.0f},
                                         1.0f, {150, 62, 34, 255});
                DrawTextEx(bodyFont, items[k].n, {gx + 14.0f, ry},
                           fsSmall, sp, EXT_DIM_TEXT);
            }
        }
    }

    // The other half of the hover twin cursor. The plane's depth is ONE
    // number, so the guide sits level and only the dot travels -- sideways,
    // tracking where across the section the pointer is. A cursor that walked
    // up and down as the pointer crossed a plane was the whole misreading:
    // it made the screen axis running away from the viewer look like depth.
    if (hoverM >= 0.0f)
    {
        float hy = dg.YOf(hoverM);
        DrawLineEx({dg.x + 14.0f, hy}, {dg.x + dg.w - 24.0f, hy}, 1.0f,
                   Fade(EXT_ACCENT_CYAN, 0.30f * hoverAlpha));
        const char* dm = TextFormat("%.0f", hoverM);
        DrawTextEx(bodyFont, dm, {dg.x + dg.w - 21.0f, hy - 4.0f},
                   fsSmall, sp, Fade(EXT_ACCENT_CYAN, 0.85f * hoverAlpha));
        if (hoverU >= 0.0f)
        {
            float hx = dg.x + 8.0f + std::clamp(hoverU, 0.0f, 1.0f) * (dg.w - 34.0f);
            DrawCircleV({hx, hy}, 3.4f, Fade(DP_OUT, 0.85f * hoverAlpha));
            DrawCircleV({hx, hy}, 2.0f, Fade(EXT_ACCENT_CYAN, hoverAlpha));
        }
    }

    // tag, bottom-right
    {
        const char* tag = "BOREHOLE";
        float tw = MeasureTextEx(bodyFont, tag, fsSmall, sp).x;
        (void)tw;
        DrawTextEx(bodyFont, tag, {dg.x + 5.0f, botY + 5.0f},
                   fsSmall, sp, EXT_DIM_TEXT);
    }
    rlPopMatrix();
    EndScissorMode();

    // border: solid except the model-facing edge, which is a dashed cut mark
    DrawLineEx({dg.x, clipTop}, {dg.x + dg.w, clipTop}, 1.0f, EXT_PANEL_BORDER);
    DrawLineEx({dg.x, clipBot}, {dg.x + dg.w, clipBot}, 1.0f, EXT_PANEL_BORDER);
    DrawLineEx({dg.x + dg.w, clipTop}, {dg.x + dg.w, clipBot}, 1.0f, EXT_PANEL_BORDER);
    DpDashed({dg.x, clipTop}, {dg.x, clipBot}, 4.0f, 5.0f, 0.0f, 1.0f,
               Fade(EXT_PANEL_BORDER, 0.9f));
}

// One point of the prescribed line in BLOCK space: the point sits ON ITS
// PLATE, at the drawn position of the cell the line passes through there --
// on the plate's SURFACE, at the height the cell was drawn with, which is
// also what the pick hit when the player clicked it. (Lift 0 put the collar
// up to a full relief under the mound it was clicked on.)
// The earlier band-space form (dg.YOf(m) + iso row offset) double-counted
// the row -- the row IS the depth under the plate-slab mapping -- so both
// ends drifted off the clicked cells, worst at the plate corners.
static Vector2 ProsLinePoint(ProspectingSystem* ps, const BlockModelGeom& g,
                             const BlockPlateLift& pl, float m)
{
    float fx = 0.0f, fy = 0.0f;
    ps->GetLineCell(m, fx, fy);
    int L = LayerOfDepthM(std::min(m, ps->lineHole.endM));
    int ci = static_cast<int>(floorf(fx)), cj = static_cast<int>(floorf(fy));
    return g.Iso(fx + 0.5f, fy + 0.5f, L, pl.At(g, L, ci, cj));
}
static Vector2 ProsTraceAt(ProspectingSystem* ps, const BlockModelGeom& g,
                           const DockGeom& dg, const BlockPlateLift& pl, float m)
{
    const LineHole& hole = ps->lineHole;
    Vector2 P0 = ProsLinePoint(ps, g, pl, 0.0f);
    Vector2 P1 = ProsLinePoint(ps, g, pl, hole.endM);
    float u = (dg.YOf(m) - dg.YOf(0.0f)) / std::max(1.0f, dg.YOf(hole.endM) - dg.YOf(0.0f));
    return {P0.x + (P1.x - P0.x) * u, P0.y + (P1.y - P0.y) * u};
}

// The prescribed line over the stack: shadow, string, advance, twin cursor,
// crossing rings, flip flash, active-plate rim (Dark Plating section 9).
static void ProsDrawTraceBlock(ProspectingSystem* ps, const BlockModelGeom& g,
                               const DockGeom& dg, const BlockPlateLift& pl)
{
    const LineHole& hole = ps->lineHole;
    // The line over the plates is the LIVE OPERATION, not a record: a hole
    // being aimed, cut, or hoisted out of. When the string clears the collar
    // the line goes with it, leaving the plates showing only what the hole
    // taught them (cored cells, flipped classes). The record of the hole
    // itself lives in the dock -- the borehole and the core log lane.
    if (hole.state == LineHoleState::NONE ||
        hole.state == LineHoleState::DONE) return;

    Vector2 P0 = ProsTraceAt(ps, g, dg, pl, 0.0f);
    Vector2 P1 = ProsTraceAt(ps, g, dg, pl, hole.endM);
    Vector2 Pn = ProsTraceAt(ps, g, dg, pl, std::min(ProsShownDepthM(hole), hole.endM));

    // shadow of the full prescribed path -- always there, quiet
    DrawLineEx(P0, P1, 6.0f, Fade(EXT_ACCENT_CYAN, 0.10f));
    DrawLineEx(P0, P1, 1.0f, Fade(PROS_SHADOW_HAIR, 0.30f));
    // the advance, progressing along the shadow
    if (hole.depthM < hole.endM - 0.5f)
        DpDashed(Pn, P1, 4.0f, 8.0f, -ps->gameTime * 26.0f, 1.3f,
                   Fade(EXT_ACCENT_CYAN, 0.55f));
    // the string: barber-pole banding on the drill's own spin
    if (hole.depthM > 0.5f)
    {
        DrawLineEx(P0, Pn, 5.0f, DP_OUT);
        DrawLineEx(P0, Pn, 3.0f, PROS_STRING_MID);
        DpDashed(P0, Pn, 6.0f, 10.0f, prosSpin * 6.0f, 3.0f, PROS_STRING_LIT);
    }

    // crossing rings + flip flash on the cells the line cored
    for (int L = 0; L <= hole.targetLayer; L++)
    {
        if (!hole.cored[L]) continue;
        int cx = 0, cy = 0;
        ps->GetCrossingCell(L, cx, cy);
        Vector2 c = g.Iso(cx + 0.5f, cy + 0.5f, L, 0.0f);
        DrawCircleV(c, 2.6f, DP_OUT);
        DrawCircleLines(static_cast<int>(c.x), static_cast<int>(c.y), 2.6f, EXT_TEXT);
        float pop = 1.0f - (ps->gameTime - hole.coredTime[L]) / 0.5f;
        if (pop > 0.0f)
        {
            Vector2 q[4] = { g.Iso(static_cast<float>(cx),     static_cast<float>(cy),     L, 0.0f),
                             g.Iso(static_cast<float>(cx + 1), static_cast<float>(cy),     L, 0.0f),
                             g.Iso(static_cast<float>(cx + 1), static_cast<float>(cy + 1), L, 0.0f),
                             g.Iso(static_cast<float>(cx),     static_cast<float>(cy + 1), L, 0.0f) };
            DpFillQuad(q[0], q[1], q[2], q[3], Fade(WHITE, 0.55f * pop));
        }
    }

    // The active-plate rim lives in DrawBlockLayer, which knows the
    // per-corner lifts it has to hug. Its pulse rides this same clock.

    // twin cursor, same clock as the mud panel's
    float pulse = 3.9f + 1.1f * sinf(ps->gameTime * 12.6f);
    DpFillDiamond(Pn.x, Pn.y, pulse + 1.4f, DP_OUT);
    DpFillDiamond(Pn.x, Pn.y, pulse, {244, 198, 106, 255});
}



/* =====================================================================
   THE CONSOLE'S HEADER -- one bar for the unit, its modules and its means
   ---------------------------------------------------------------------
   A3 folds three bands into one. The survey console used to sit under the
   unit's top bar AND a module bar of its own, over a status strip and a
   message bar -- 208 of the window's 720 rows spent on chrome, and the
   console letterboxed into what was left. Now:

     left    the unit's chip (a tap goes back to the unit), its name, and
             ONLINE with the day under it
     middle  the unit's modules as tabs -- prospecting is one of five, and
             the tabs are how you leave it
     right   the module's state and tier, the unit's energy (stored, and
             the module's draw), UPGRADE when one is open, and the menu

   What the bands below used to carry: the unit's messages go into the
   console's own log, where the ticker shows them (SurveyDashFeed::
   unitMessage); the status strip's SWEEP / CORES / SURVEY went with it --
   see docs/design/graveyard/console-window-chrome.md.
   ===================================================================== */
static const Color HD_LINE   = {0x12, 0x29, 0x3a, 255};
static const Color HD_EDGE   = {0x17, 0x32, 0x44, 255};
static const Color HD_EDGE2  = {0x1f, 0x4a, 0x60, 255};
static const Color HD_EDGE3  = {0x2a, 0x6a, 0x82, 255};
static const Color HD_SEL    = {0x0c, 0x27, 0x35, 255};
static const Color HD_BRIGHT = {0xe6, 0xf7, 0xff, 255};
static const Color HD_TAB    = {0x9a, 0xb6, 0xc8, 255};
static const Color HD_OFF    = {0x5f, 0x7d, 0x92, 255};
static const Color HD_DIM    = {0x7d, 0x9b, 0xb0, 255};
static const Color HD_SOFT   = {0x8f, 0xd6, 0xff, 255};
static const Color HD_CYAN   = {0x35, 0xd8, 0xee, 255};

static void HdBox(Rectangle r, Color fill, Color edge)
{
    if (fill.a) DrawRectangleRounded(r, 0.22f, 6, fill);
    DrawRectangleRoundedLinesEx(r, 0.22f, 6, 1.0f, edge);
}

/* letter-spaced text, which raylib only does as a per-glyph spacing */
static float HdMeasure(const Font& f, const char* t, float size, float track)
{
    return MeasureTextEx(f, t, size, track).x;
}

void RenderManager::DrawSurveyHeader(Unit* unit, TimeManager& timeManager)
{
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    const Vector2 mouse = ColonyGetMousePosition();
    const bool press = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const float h = static_cast<float>(EXT_TOP_BAR_H), midY = h * 0.5f;

    DrawRectangle(0, 0, screenWidth, EXT_TOP_BAR_H, {0x05, 0x0d, 0x14, 255});
    DrawLineEx({0.0f, h - 0.5f}, {static_cast<float>(screenWidth), h - 0.5f}, 1.0f, HD_LINE);

    // ---- the unit: its chip is the way back to it ----
    UnitIdentity identity = ExtUnitIdentity(unit->GetUnitType());
    Rectangle chip = {20.0f, midY - 17.0f, 34.0f, 34.0f};
    const bool chipHot = CheckCollisionPointRec(mouse, chip);
    HdBox(chip, chipHot ? HD_SEL : Color{0, 0, 0, 0}, chipHot ? HD_EDGE3 : HD_EDGE2);
    ExtDrawIcon(identity.icon, chip.x + 17.0f, chip.y + 17.0f, 9.0f, HD_CYAN);
    if (chipHot && press)
    {
        unit->SetIsInModuleView(false);
        unit->SetShowingStats(false);
    }

    const float titleX = chip.x + chip.width + 14.0f;
    const char* title = identity.title;
    DrawTextEx(headerFont, title, {titleX, midY - 18.0f}, 17.0f, 1.4f, HD_BRIGHT);
    const bool on = unit->IsActive();
    /* ONLINE, a dot, the day -- the dot drawn, since the UI fonts carry
       ASCII only */
    const char* state = on ? "ONLINE" : "OFFLINE";
    const char* day = TextFormat("DAY %d", timeManager.GetCurrentDay());
    const Color stCol = on ? HD_CYAN : EXT_ACCENT_RED;
    DrawTextEx(bodyFont, state, {titleX, midY + 3.0f}, 12.0f, 1.6f, stCol);
    const float sw0 = HdMeasure(bodyFont, state, 12.0f, 1.6f);
    DrawCircleV({titleX + sw0 + 8.0f, midY + 10.0f}, 1.6f, stCol);
    DrawTextEx(bodyFont, day, {titleX + sw0 + 16.0f, midY + 3.0f}, 12.0f, 1.6f, stCol);
    const float subW = sw0 + 16.0f + HdMeasure(bodyFont, day, 12.0f, 1.6f);
    float x = titleX + std::max(HdMeasure(headerFont, title, 17.0f, 1.4f), subW) + 24.0f;

    // ---- the right-hand cluster, laid out from the right edge in ----
    const auto& modules = unit->GetModules();
    const int idx = unit->GetSelectedModuleIndex();
    float right = screenWidth - 20.0f;

    // the menu, as the unit bar always drew it
    ExtDrawIcon(ExtIcon::HAMBURGER, right - 14.0f, midY, 8.0f, HD_TAB);
    right -= 36.0f;

    if (idx >= 0 && idx < static_cast<int>(modules.size()))
    {
        const auto& mod = modules[idx];
        if (mod.isBuilt && mod.tier < 3)
        {
            const char* label = TextFormat("UPGRADE T%d", mod.tier + 1);
            const float lw = HdMeasure(headerFont, label, 13.0f, 1.8f);
            Rectangle btn = {right - lw - 30.0f, midY - 17.0f, lw + 30.0f, 34.0f};
            const bool can = unit->PublicCanUpgradeModule(idx);
            const bool hov = CheckCollisionPointRec(mouse, btn);
            HdBox(btn, (hov && can) ? HD_SEL : Color{0, 0, 0, 0}, can ? HD_EDGE3 : HD_EDGE);
            DrawTextEx(headerFont, label, {btn.x + 15.0f, midY - 7.5f}, 13.0f, 1.8f,
                       can ? HD_SOFT : HD_OFF);
            if (hov && can && press) unit->UpgradeModuleTier(idx);
            right = btn.x - 12.0f;
        }
    }

    // the unit's energy: what is stored, and what this module draws
    {
        float draw = 0.0f;
        if (idx >= 0 && idx < static_cast<int>(modules.size())) draw = modules[idx].energyRequired;
        const float stored = unit->GetStoredResource(ResourceType::ENERGY);
        const Color storedCol = stored < 100.0f ? EXT_ACCENT_RED
                              : (stored < 300.0f ? EXT_ACCENT_GOLD : HD_BRIGHT);
        const char* a = TextFormat("%.0f E", stored);
        const float aw = HdMeasure(bodyFont, a, 13.0f, 1.0f);
        char b[32];
        snprintf(b, sizeof(b), "%.1f kW", draw);
        const float bw = HdMeasure(bodyFont, b, 13.0f, 1.0f);
        Rectangle box = {right - (aw + bw + 52.0f), midY - 17.0f, aw + bw + 52.0f, 34.0f};
        HdBox(box, {0, 0, 0, 0}, HD_EDGE);
        ExtDrawIcon(ExtIcon::BOLT, box.x + 15.0f, midY, 7.0f, HD_CYAN);
        DrawTextEx(bodyFont, a, {box.x + 28.0f, midY - 7.0f}, 13.0f, 1.0f, storedCol);
        DrawTextEx(bodyFont, b, {box.x + 38.0f + aw, midY - 7.0f}, 13.0f, 1.0f, HD_DIM);
        right = box.x - 16.0f;
    }

    // the module's state and tier pips
    if (idx >= 0 && idx < static_cast<int>(modules.size()))
    {
        const auto& mod = modules[idx];
        DrawTierIndicator(right - 46.0f, midY - 3.0f, mod.isBuilt ? mod.tier : -1);
        right -= 58.0f;
        const char* state = !mod.isBuilt ? "NOT BUILT" : (mod.isActive ? "ACTIVE" : "INACTIVE");
        const float sw = HdMeasure(bodyFont, state, 11.0f, 1.6f);
        DrawTextEx(bodyFont, state, {right - sw, midY - 6.0f}, 11.0f, 1.6f,
                   !mod.isBuilt ? HD_OFF : (mod.isActive ? SC_GOOD : SC_WARN));
        right -= sw + 18.0f;
    }

    // ---- the module tabs, in what is left ----
    const int count = static_cast<int>(modules.size());
    const float tabSize = 12.0f, tabTrack = 1.5f;
    float total = 0.0f;
    for (int i = 0; i < count; i++)
    {
        std::string n = modules[i].name;
        for (auto& ch : n) ch = static_cast<char>(toupper(ch));
        total += HdMeasure(headerFont, n.c_str(), tabSize, tabTrack) + 24.0f + 5.0f;
    }
    // squeezed, never clipped: five names in a narrow window still fit
    const float room = std::max(60.0f, right - x - 12.0f);
    const float squeeze = total > room ? room / total : 1.0f;
    for (int i = 0; i < count; i++)
    {
        const auto& mod = modules[i];
        std::string n = mod.name;
        for (auto& ch : n) ch = static_cast<char>(toupper(ch));
        const float size = tabSize * squeeze;
        const float tw = HdMeasure(headerFont, n.c_str(), size, tabTrack * squeeze);
        Rectangle tab = {x, midY - 16.0f, tw + 24.0f * squeeze, 32.0f};
        const bool selected = unit->IsInModuleView() && idx == i;
        const bool hov = CheckCollisionPointRec(mouse, tab);
        if (selected)      HdBox(tab, HD_SEL, HD_EDGE3);
        else if (hov)      HdBox(tab, Fade(HD_SEL, 0.6f), Color{0, 0, 0, 0});
        const Color col = !mod.isBuilt ? HD_OFF : (selected ? HD_BRIGHT : HD_TAB);
        DrawTextEx(headerFont, n.c_str(), {tab.x + 12.0f * squeeze, midY - size * 0.5f - 1.0f},
                   size, tabTrack * squeeze, col);
        if (hov && press && !selected)
        {
            unit->SetSelectedModuleIndex(i);
            unit->SetIsInModuleView(true);
        }
        x += tab.width + 5.0f * squeeze;
    }

    // the way out of the unit view, where there is room for it
    const char* hint = "Press S for Sect View";
    const float hw = HdMeasure(bodyFont, hint, 11.0f, 1.0f);
    if (x + 24.0f + hw < right)
        DrawTextEx(bodyFont, hint, {right - hw, midY - 6.0f}, 11.0f, 1.0f, Fade(HD_DIM, 0.7f));
}

static void ProsDrawResourceStatement(Unit* unit, ProspectingSystem* ps, ProspectingGrid& grid,
     int gridSize, ResourceType shown, Rectangle r,
     const Font& headerFont, const Font& bodyFont, float sp,
     Vector2 mouse, const DockGeom& dock)
{
    (void)unit; (void)grid; (void)gridSize; (void)shown; (void)mouse; (void)dock;
/* THE RESOURCE STATEMENT -- the number the whole loop is trying to grow.
   Folded behind a button on the LAYERS footer and shown as an overlay: it is
   the module's SCORE, read between decisions rather than during one, and at
   four lines it was the largest thing in a panel that now has to hold five
   tool bays. A score you consult is a better fit for an overlay than for a
   permanent column. */
    int focusDepth = static_cast<int>(ps->selectedDepth);
    float ctrlX = r.x;
    float ctrlY = r.y;
    float ctrlW = r.width;

    bool hasSelection = (ps->selectedCellX >= 0 && ps->selectedCellX < gridSize &&
                         ps->selectedCellY >= 0 && ps->selectedCellY < gridSize);

    // --- Resource statement: the number the whole loop is trying to grow ---
    DrawTextEx(headerFont, "RESOURCE", {ctrlX, ctrlY}, ExtFS(11.0f), sp, EXT_HEADER_COLOR);
    ctrlY += 18.0f;
    {
        ClassSplit split = GetClassSplit(grid, ps->GetTray(), shown, grid.GetTier());
        const ResourceClass rows[3] = { ResourceClass::MEASURED,
                                        ResourceClass::INDICATED,
                                        ResourceClass::INFERRED };
        for (int k = 0; k < 3; k++)
        {
            float v = split.Get(rows[k]);
            Color c = ExtClassColor(rows[k]);
            DrawRectangleRounded({ctrlX, ctrlY + 3.0f, 7.0f, 7.0f}, 0.3f, 4,
                                 v > 0.0f ? c : Fade(c, 0.3f));
            DrawTextEx(bodyFont, ResourceClassName(rows[k]), {ctrlX + 12.0f, ctrlY},
                       ExtFS(9.5f), sp, v > 0.0f ? EXT_TEXT : Fade(EXT_DIM_TEXT, 0.6f));
            const char* amount = v > 0.0f ? TextFormat("%.0f", v) : "-";
            float aw = MeasureTextEx(bodyFont, amount, ExtFS(9.5f), sp).x;
            DrawTextEx(bodyFont, amount, {ctrlX + ctrlW - 12.0f - aw, ctrlY},
                       ExtFS(9.5f), sp, v > 0.0f ? EXT_TEXT : Fade(EXT_DIM_TEXT, 0.6f));
            ctrlY += 13.0f;
        }
        ctrlY += 3.0f;
        DrawLineEx({ctrlX, ctrlY}, {ctrlX + ctrlW - 12.0f, ctrlY}, 1.0f, EXT_PANEL_BORDER);
        ctrlY += 6.0f;
        DrawTextEx(bodyFont, "Committable", {ctrlX, ctrlY}, ExtFS(9.5f), sp, EXT_DIM_TEXT);
        const char* cm = TextFormat("%.0f", split.Committable());
        float cmw = MeasureTextEx(headerFont, cm, ExtFS(13.0f), sp).x;
        DrawTextEx(headerFont, cm, {ctrlX + ctrlW - 12.0f - cmw, ctrlY - 3.0f},
                   ExtFS(13.0f), sp, EXT_ACCENT_GREEN);
        ctrlY += 20.0f;
    }
}

static void ProsDrawSweepInstrument(Unit* unit, ProspectingSystem* ps, ProspectingGrid& grid,
     int gridSize, ResourceType shown, Rectangle r,
     const Font& headerFont, const Font& bodyFont, float sp,
     Vector2 mouse, const DockGeom& dock)
{
    (void)unit; (void)grid; (void)gridSize; (void)shown; (void)mouse; (void)dock;
/* THE SURFACE SWEEP, as the selected tool's own controls. One instrument,
   one button -- which is why it belongs in TOOL STATS under the bay that
   selects it rather than in a rail of its own. */
    int focusDepth = static_cast<int>(ps->selectedDepth);
    float ctrlX = r.x;
    float ctrlY = r.y;
    float ctrlW = r.width;

    bool hasSelection = (ps->selectedCellX >= 0 && ps->selectedCellX < gridSize &&
                         ps->selectedCellY >= 0 && ps->selectedCellY < gridSize);

    // --- Wide survey: one instrument, one button ---------------------------
    // LIBS reads SURFACE chemistry -- element by element, fast and cheap, and
    // blind to everything below the regolith. It shapes where you drill; it
    // never classifies, because you cannot put tonnage in a statement on the
    // strength of a surface reading.
    // (The panel's caption already names the tool -- a header above a caption
    // is a header nobody reads.)
    ctrlY += 17.0f;
    {
        bool sweptAlready = grid.HasSweptFrequency(0);
        bool affordable = ProsCanAfford(unit, SWEEP_ENERGY_COST[0]);
        bool canSweep = ps->GetSweep().CanSweep(grid, 0) && affordable;
        Rectangle btn = {ctrlX, ctrlY, ctrlW - 12.0f, 26.0f};
        bool hover = CheckCollisionPointRec(mouse, btn);

        DrawRectangleRounded(btn, 0.3f, 4, canSweep && hover ? Color{16, 40, 60, 255}
                                                             : EXT_PANEL_BG2);
        DrawRectangleRoundedLinesEx(btn, 0.3f, 4, 1.0f,
                                    canSweep ? PROS_TAB_ACTIVE_BDR : PROS_BTN_DISABLED);
        const char* label = sweptAlready ? "LIBS  -  SWEPT" : "LIBS ROVER SWEEP";
        Vector2 ls = MeasureTextEx(headerFont, label, ExtFS(10.5f), sp);
        DrawTextEx(headerFont, label,
                   {btn.x + (btn.width - ls.x) / 2.0f, btn.y + (26.0f - ls.y) / 2.0f},
                   ExtFS(10.5f), sp,
                   sweptAlready ? EXT_ACCENT_GREEN
                                : (canSweep ? EXT_ACCENT_CYAN : PROS_BTN_DISABLED));
        // Caption BELOW the button. Inside it, the two lines collided.
        DrawTextEx(bodyFont, TextFormat("%.0f E   surface chemistry only, never classifies",
                                        SWEEP_ENERGY_COST[0]),
                   {btn.x + 1.0f, btn.y + 28.0f}, ExtFS(8.0f), sp, EXT_DIM_TEXT);

        if (hover && canSweep && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            float cost = ps->GetSweep().GetSweepCost(0);
            if (unit->ConsumeResource(ResourceType::ENERGY, cost))
            {
                ps->GetSweep().ExecuteSweep(grid, 0, ps->gameTime);
                unit->PublicShowMessage("LIBS sweep complete - surface chemistry mapped");
            }
        }
        ctrlY += 44.0f;
    }
}

static void ProsDrawDrillTelemetry(Unit* unit, ProspectingSystem* ps, ProspectingGrid& grid,
     int gridSize, ResourceType shown, Rectangle r,
     const Font& headerFont, const Font& bodyFont, float sp,
     Vector2 mouse, const DockGeom& dock)
{
    (void)unit; (void)grid; (void)gridSize; (void)shown; (void)mouse; (void)dock;
/* THE DRILL LINE'S TELEMETRY: what it costs, how far down it is, how hot the
   bit is and how worn. This is DRILL STATS by any reading -- it is the rig
   reporting on itself, and it belongs under the borehole bar that shows the
   same hole. */
    int focusDepth = static_cast<int>(ps->selectedDepth);
    float ctrlX = r.x;
    float ctrlY = r.y;
    float ctrlW = r.width;

    bool hasSelection = (ps->selectedCellX >= 0 && ps->selectedCellX < gridSize &&
                         ps->selectedCellY >= 0 && ps->selectedCellY < gridSize);

    // --- Drill: the line, its cost, its progress ---------------------------
    DrawTextEx(headerFont, "DRILL - AUGER", {ctrlX, ctrlY}, ExtFS(11.0f), sp, EXT_HEADER_COLOR);
    ctrlY += 17.0f;

    const LineHole& lh = ps->lineHole;
    if (lh.state == LineHoleState::AIMING && lh.targetLayer > 0)
    {
        float lineCost = DrillEnergyToDepthMetres(lh.endM);
        bool affordable = ProsCanAfford(unit, lineCost);
        static const char* layerNames[4] = {"REGOLITH", "MEGAREGOLITH", "FRACTURED", "BASALT"};
        DrawTextEx(bodyFont, TextFormat("line to %.0f m (%s) - %.0f E",
                                        lh.endM, layerNames[lh.targetLayer], lineCost),
                   {ctrlX, ctrlY}, ExtFS(9.5f), sp,
                   affordable ? EXT_ACCENT_CYAN : EXT_ACCENT_GOLD);
        ctrlY += 13.0f;
        DrawTextEx(bodyFont, "click to drill - the collar block cancels",
                   {ctrlX, ctrlY}, ExtFS(8.0f), sp, EXT_DIM_TEXT);
        ctrlY += 16.0f;
    }
    else if (lh.state == LineHoleState::DRILLING && lh.tripping)
    {
        DrawTextEx(bodyFont, TextFormat("bit fractured at %.0f m - tripping  %.0f / %.0f s",
                                        lh.depthM, lh.tripT, lh.tripDur),
                   {ctrlX, ctrlY}, ExtFS(9.5f), sp, EXT_ACCENT_RED);
        ctrlY += 13.0f;
        DrawTextEx(bodyFont, "out rod by rod, and back - depth is the price",
                   {ctrlX, ctrlY}, ExtFS(8.0f), sp, EXT_DIM_TEXT);
        ctrlY += 16.0f;
    }
    else if (lh.state == LineHoleState::DRILLING)
    {
        DrawTextEx(bodyFont, TextFormat("string down  %.0f / %.0f m%s",
                                        lh.depthM, lh.endM,
                                        lh.dwelling ? "  -  COOLING" : ""),
                   {ctrlX, ctrlY}, ExtFS(9.5f), sp,
                   lh.dwelling ? EXT_ACCENT_GOLD : EXT_TEXT);
        ctrlY += 13.0f;
        DrawTextEx(bodyFont, "click the borehole to drive the string",
                   {ctrlX, ctrlY}, ExtFS(8.0f), sp, EXT_DIM_TEXT);
        ctrlY += 15.0f;
        DrawTextEx(bodyFont, "SPINDLE", {ctrlX, ctrlY + 1.0f}, ExtFS(8.0f), sp, EXT_DIM_TEXT);
        ExtDrawSegBar(ctrlX + 54.0f, ctrlY, ctrlW - 66.0f, 10.0f,
                      lh.rpm / DRILL_RPM_MAX,
                      lh.rpm > 0.9f ? EXT_ACCENT_GOLD : EXT_ACCENT_CYAN);
        ctrlY += 15.0f;
    }
    else if (lh.state == LineHoleState::RETRACTING)
    {
        DrawTextEx(bodyFont, TextFormat("line complete - hoisting  %.0f m",
                                        ProsShownDepthM(lh)),
                   {ctrlX, ctrlY}, ExtFS(9.5f), sp, EXT_ACCENT_GREEN);
        ctrlY += 13.0f;
        DrawTextEx(bodyFont, "the string comes out; the hole and its log stay",
                   {ctrlX, ctrlY}, ExtFS(8.0f), sp, EXT_DIM_TEXT);
        ctrlY += 16.0f;
    }
    else if (lh.state == LineHoleState::DONE)
    {
        DrawTextEx(bodyFont, TextFormat("line complete - %.0f m cored", lh.endM),
                   {ctrlX, ctrlY}, ExtFS(9.5f), sp, EXT_ACCENT_GREEN);
        ctrlY += 13.0f;
        DrawTextEx(bodyFont, "string racked - click a block to line the next",
                   {ctrlX, ctrlY}, ExtFS(8.0f), sp, EXT_DIM_TEXT);
        ctrlY += 16.0f;
    }
    else
    {
        DrawTextEx(bodyFont, "click the ground to collar, then a bed",
                   {ctrlX, ctrlY}, ExtFS(9.0f), sp, EXT_DIM_TEXT);
        ctrlY += 12.0f;
        DrawTextEx(bodyFont, "for the depth - drag the block to turn it",
                   {ctrlX, ctrlY}, ExtFS(9.0f), sp, EXT_DIM_TEXT);
        ctrlY += 16.0f;
    }

    // Bit temperature: the price hard rock charges in time (auto-peck at max)
    if (lh.state == LineHoleState::DRILLING || lh.heat > 0.03f)
    {
        DrawTextEx(bodyFont, "BIT TEMP", {ctrlX, ctrlY + 1.0f}, ExtFS(8.0f), sp, EXT_DIM_TEXT);
        Color hc = lh.heat > 0.8f ? EXT_ACCENT_RED
                 : lh.heat > 0.5f ? EXT_ACCENT_GOLD : EXT_ACCENT_CYAN;
        ExtDrawSegBar(ctrlX + 54.0f, ctrlY, ctrlW - 66.0f, 10.0f, lh.heat, hc);
        ctrlY += 15.0f;
    }
    // Bit wear: time-at-temperature plus metres cut. At full it fractures,
    // and a fracture buys a TRIP -- time scaled by depth, never the run.
    if (lh.state == LineHoleState::DRILLING || lh.wear > 0.02f)
    {
        DrawTextEx(bodyFont, "BIT WEAR", {ctrlX, ctrlY + 1.0f}, ExtFS(8.0f), sp, EXT_DIM_TEXT);
        Color wc = lh.wear > 0.8f ? EXT_ACCENT_RED
                 : lh.wear > 0.55f ? EXT_ACCENT_GOLD : EXT_ACCENT_CYAN;
        ExtDrawSegBar(ctrlX + 54.0f, ctrlY, ctrlW - 66.0f, 10.0f, lh.wear, wc);
        ctrlY += 17.0f;
    }
    ctrlY += 6.0f;
}

static void ProsDrawSpotReadout(Unit* unit, ProspectingSystem* ps, ProspectingGrid& grid,
     int gridSize, ResourceType shown, Rectangle r,
     const Font& headerFont, const Font& bodyFont, float sp,
     Vector2 mouse, const DockGeom& dock)
{
    (void)unit; (void)grid; (void)gridSize; (void)shown; (void)mouse; (void)dock;
/* WHAT IS KNOWN ABOUT THE SELECTED SPOT: its class, its estimate, how many
   cores stand there and what each depth is called. It is a reading taken BY
   the instruments, so it sits with them in TOOL STATS. */
    int focusDepth = static_cast<int>(ps->selectedDepth);
    float ctrlX = r.x;
    float ctrlY = r.y;
    float ctrlW = r.width;

    bool hasSelection = (ps->selectedCellX >= 0 && ps->selectedCellX < gridSize &&
                         ps->selectedCellY >= 0 && ps->selectedCellY < gridSize);

    // --- What is known about the selected spot -----------------------------
    if (hasSelection)
    {
        DrawLineEx({ctrlX, ctrlY - 6.0f}, {ctrlX + ctrlW - 12.0f, ctrlY - 6.0f},
                   1.0f, EXT_PANEL_BORDER);

        const SubCell& selCell = grid.GetSubCell(ps->selectedCellX, ps->selectedCellY);
        float selConf = GetDepthConfidence(grid, ps->GetTray(),
                                           ps->selectedCellX, ps->selectedCellY,
                                           ps->selectedDepth);
        ResourceClass selClass = GetResourceClass(selConf);

        DrawTextEx(headerFont, ResourceClassName(selClass), {ctrlX, ctrlY},
                   ExtFS(11.0f), sp, ExtClassColor(selClass));
        if (!IsCommittable(selClass))
        {
            float nw = MeasureTextEx(headerFont, ResourceClassName(selClass), ExtFS(11.0f), sp).x;
            DrawTextEx(bodyFont, "not minable", {ctrlX + nw + 8.0f, ctrlY + 1.0f},
                       ExtFS(8.5f), sp, Fade(EXT_DIM_TEXT, 0.85f));
        }
        ctrlY += 17.0f;

        {
            bool known = selCell.HasCore(static_cast<int>(ps->selectedDepth)) ||
                         selCell.HasBeenDug(static_cast<int>(ps->selectedDepth));
            DrawTextEx(bodyFont, TextFormat("%s %s  %.0f",
                                            ResourceTypeToString(shown),
                                            known ? "assay" : "estimate",
                                            GetEstimatedYield(grid, ps->selectedCellX,
                                                              ps->selectedCellY,
                                                              ps->selectedDepth, shown)),
                       {ctrlX, ctrlY}, ExtFS(9.0f), sp,
                       known ? EXT_TEXT : EXT_DIM_TEXT);
        }
        ctrlY += 13.0f;
        DrawTextEx(bodyFont, TextFormat("cores here  %d",
                                        static_cast<int>(selCell.sampleIds.size())),
                   {ctrlX, ctrlY}, ExtFS(9.0f), sp, EXT_DIM_TEXT);
        ctrlY += 13.0f;

        // Class per depth. Confidence is per depth, so a spot can be Measured
        // at the surface and Unclassified below it -- which is exactly what
        // decides whether a deep dig is a plan or a gamble.
        DrawTextEx(bodyFont, "CLASS BY DEPTH", {ctrlX, ctrlY}, ExtFS(8.0f), sp,
                   Fade(EXT_DIM_TEXT, 0.8f));
        ctrlY += 12.0f;
        for (int d = 0; d < 4; d++)
        {
            Rectangle chip = {ctrlX + d * 26.0f, ctrlY, 22.0f, 14.0f};
            if (false)
            {
                DrawRectangleRounded(chip, 0.3f, 4, Color{18, 22, 34, 255});
                DrawRectangleRoundedLinesEx(chip, 0.3f, 4, 1.0f, Color{34, 40, 58, 255});
                continue;
            }
            float c = GetDepthConfidence(grid, ps->GetTray(), ps->selectedCellX,
                                         ps->selectedCellY, static_cast<DepthLayer>(d));
            Color col = ExtClassColor(GetResourceClass(c));
            DrawRectangleRounded(chip, 0.3f, 4, Fade(col, 0.22f));
            DrawRectangleRoundedLinesEx(chip, 0.3f, 4, d == focusDepth ? 1.6f : 1.0f, col);
            const char* initial = (d == 0) ? "S" : (d == 1) ? "H" : (d == 2) ? "M" : "D";
            float iw = MeasureTextEx(bodyFont, initial, ExtFS(8.5f), sp).x;
            DrawTextEx(bodyFont, initial, {chip.x + (22.0f - iw) / 2.0f, chip.y + 2.5f},
                       ExtFS(8.5f), sp, col);
        }
        ctrlY += 20.0f;

        int dugLayers = 0;
        for (int d = 0; d < 4; d++) if (selCell.HasBeenDug(d)) dugLayers++;
        if (dugLayers > 0)
        {
            DrawTextEx(bodyFont, TextFormat("Excavated: %d/4 layers", dugLayers),
                       {ctrlX, ctrlY}, ExtFS(9.0f), sp, Color{228, 164, 74, 255});
        }
    }


    // (Survey progress summary now lives in the shared bottom status bar.)
}


void RenderManager::DrawProspectingPanel(Unit* unit, int x, int y, int w, int h)
{
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    float sp = 1.0f;
    int padding = EXT_GAP + 14;   // card inset + inner padding
    float px = static_cast<float>(x + padding);
    float pw = static_cast<float>(w - padding * 2);

    if (!unit->HasProspectingSystem())
    {
        DrawTextEx(headerFont, "No prospecting system.", {px, static_cast<float>(y + padding)},
                   FS(14.0f), sp, EXT_DIM_TEXT);
        return;
    }

    auto* ps = unit->GetProspectingSystem();
    ps->gameTime += GetFrameTime();
    if (ps->UpdateLineHole(GetFrameTime()))
    {
        unit->PublicShowMessage("Line complete - every layer it crossed is cored");
    }
    Vector2 mouse = ColonyGetMousePosition();

    /* The console's own state, taken once: the frame, the rack and the block
       all read it, and the ground is stepped before anything is measured
       against it. */
    SurveyConsole& console = ps->Survey();
    console.Step(GetFrameTime());

    /* =====================================================================
       THE CONSOLE'S FRAME
       ---------------------------------------------------------------------
       Three columns, five panels and the unit's module bar along the top.
       Every rectangle comes out of ComputeSurveyLayout and nothing here is
       a constant, because the console has to survive being re-proportioned
       -- and it already has been: the design is 1536 x 1024 and the game
       renders 1280 x 720 between a top bar and a bottom bar, so what moves
       across is the design's COLUMN RATIOS, not its pixels.
       ===================================================================== */
    const SurveyLayout LO = ComputeSurveyLayout({static_cast<float>(x), static_cast<float>(y),
                                                 static_cast<float>(w), static_cast<float>(h)});
    DrawRectangle(x, y, w, h, SC_BG);
    /* LO.bar is left empty: the module bar became the console's header
       (DrawSurveyHeader), and this panel is only reached by a prospecting
       module without a ProspectingSystem, which returns above. */

    SurveyChrome::Panel(LO.survey);
    SurveyChrome::Connector(LO.leftBranchX, LO.survey.y + LO.survey.height, LO.stats.y);
    SurveyChrome::Panel(LO.stats);
    SurveyChrome::Panel(LO.layers);
    SurveyChrome::Panel(LO.drill);
    SurveyChrome::Connector(LO.rightBranchX, LO.drill.y + LO.drill.height, LO.dstats.y);
    SurveyChrome::Panel(LO.dstats);

    SurveyChrome::Title(headerFont, "SURVEY TOOLS", LO.survey.x + 14.0f, LO.survey.y + 12.0f, FS(12.0f));
    SurveyChrome::Title(headerFont, "TOOL STATS", LO.stats.x + 14.0f, LO.stats.y + 10.0f, FS(11.0f));
    SurveyChrome::Title(headerFont, "LAYERS", LO.layers.x + 14.0f, LO.layers.y + 12.0f, FS(12.0f));
    SurveyChrome::Title(headerFont, "DRILL BAR", LO.drill.x + 12.0f, LO.drill.y + 12.0f, FS(11.0f));
    SurveyChrome::Title(headerFont, "DRILL STATS", LO.dstats.x + 12.0f, LO.dstats.y + 10.0f, FS(11.0f));

    /* The calibration gauge belongs to the instruments, so it sits at the head
       of the rack rather than in a title bar the console no longer has. */
    float calQHeader = ps->GetSweep().GetCalibrationQuality();
    {
        const float gy = LO.survey.y + 38.0f;
        DrawTextEx(bodyFont, "CALIBRATION", {LO.survey.x + 14.0f, gy}, FS(9.0f), sp, SC_DIM);
        SurveyChrome::LabelRight(bodyFont, TextFormat("%.0f%%", calQHeader * 100.0f),
                                 LO.survey.x + LO.survey.width - 14.0f, gy, FS(9.0f), SC_BRIGHT);
        SurveyChrome::SegBar({LO.survey.x + 14.0f, gy + 13.0f, LO.survey.width - 28.0f, 6.0f},
                             calQHeader, calQHeader >= 0.8f ? SC_METER_ON : SC_WARN, 14);
    }

    /* THE RACK. Five bays, and the one thing in this console that is not a
       hologram -- a physical object sitting on top of the readouts, which is
       why it keeps its own greys. Two of the five work and it says so. */
    SurveyRack::Draw(console, { LO.survey.x + 12.0f, LO.survey.y + 64.0f,
                                LO.survey.width - 24.0f, LO.survey.height - 76.0f },
                     mouse, headerFont, bodyFont);
    float contentY = LO.block.y;

    auto& grid = ps->GetGrid();
    int gridSize = grid.GetGridSize();

    // =======================================================================
    // ONE SCREEN. No tabs.
    //
    // The tabs were SWEEP / SAMPLES / LAB. All three are gone:
    //
    //   SWEEP   was one action with one parameter, and never needed a screen.
    //   SAMPLES held the real decision -- where and how deep -- parked next to
    //           a tray of crystals, which is what made it feel like inventory.
    //   LAB     asked you to assay a core you had already paid to drill. That
    //           is not a choice, it is a delay with a UI: a recovered core is
    //           rock you are holding, so what it cuts is known.
    //
    // What is left is the model, and two things you can do to it: sweep the
    // surface, or drill a spot. See docs/design/prospecting/block-model-design.md
    // =======================================================================

    float dockW = LO.drill.width - 16.0f;
    float modelW = LO.block.width;
    float modelH = LO.block.height;
    float gridX = LO.block.x;
    float gridY = LO.block.y;

    // Which element the relief is showing. Confidence -- and so the class
    // envelopes -- are the same for every element, because one core is assayed
    // for all of them; only the height field and the tonnage change. Until the
    // switcher exists, show the cell's richest.
    ResourceType shown = ResourceType::Fe;
    {
        float best = -1.0f;
        for (const auto& kv : grid.GetGroundTruth(gridSize / 2, gridSize / 2,
                                                  DepthLayer::SURFACE))
        {
            if (kv.second > best) { best = kv.second; shown = kv.first; }
        }
    }

    /* The dock lives in the DRILL BAR panel now, so its depth axis is derived
       from that panel rather than from the block beside it. `geom` survives
       only as the thing DockFromBlock measures against: the plates it used to
       place are gone (see the graveyard record), and it is built here purely
       to give the dock a slot height per bed. */
    BlockModelGeom geom = MakeBlockGeom(gridSize, LO.drill.x + 8.0f, LO.drill.y + 56.0f,
                                        dockW, LO.drill.height - 68.0f);
    DockGeom dock = DockFromBlock(geom, LO.drill.x + 8.0f, dockW);
    /* FIT THE DEPTH AXIS TO ITS PANEL, in two passes. The bands are derived
       from plate slots whose spacing MakeBlockGeom decides, so asking for a
       height does not get you one -- the first attempt ran a quarter of the
       column out through the bottom of the panel and straight across DRILL
       STATS. Measure what the first pass produced, scale the request by the
       ratio, and re-derive. The powerhead needs sky above the collar too, or
       it is scissored off at the panel's top edge. */
    {
        const float top = LO.drill.y + 50.0f;          // sky for the powerhead
        const float bottom = LO.drill.y + LO.drill.height - 28.0f;
        for (int pass = 0; pass < 2; pass++)
        {
            const float produced = dock.bandTop[4] - dock.bandTop[0];
            const float wanted = bottom - top;
            if (produced <= 1.0f) break;
            const float h = (LO.drill.height - 68.0f) * (wanted / produced);
            geom = MakeBlockGeom(gridSize, LO.drill.x + 8.0f, LO.drill.y + 56.0f, dockW, h);
            dock = DockFromBlock(geom, LO.drill.x + 8.0f, dockW);
            const float drop = top - dock.bandTop[0];
            geom = MakeBlockGeom(gridSize, LO.drill.x + 8.0f, LO.drill.y + 56.0f + drop, dockW, h);
            dock = DockFromBlock(geom, LO.drill.x + 8.0f, dockW);
        }
    }

    /* THE DIM STRATA BANDS UNDER THE STACK ARE GONE with the stack. They were
       "one ground, both panels" (Dark Plating 9.1): the dock's rock run
       quietly across the block's half of the panel so the plates looked like
       they floated IN the ground rather than over it. The solid block IS the
       ground, and it is in a different panel from the dock now, so a band
       stretched between them would cross the gutter and tie together two
       things the frame deliberately separates. The idea survives where it
       still applies: the dock draws its own bands full-strength, and the
       block carries the same beds in the same order.
       (Covered by docs/design/graveyard/prospecting-exploded-plates.md.) */
    if (!strataLoaded) LoadStrataTextures();

    // Build all four layers first so one grade scale covers the stack --
    // per-layer normalisation would make a barren layer look as rich as the
    // ore, which is the whole thing the relief exists to show.
    std::vector<std::vector<BlockCell>> layers(4);
    float maxGrade = 0.0001f;
    // BELIEVED grade, never ground truth. An undrilled layer is a flat plate
    // at the layer mean -- the relief is what you have learned, and it grows
    // as cores go in. Drawing truth here was the review's first finding: the
    // model was the answer key. Built as ONE field per frame: the per-cell
    // scalar calls were O(N^4) at 16x16 and cost 55 ms/frame on their own.
    EstimateField field = BuildEstimateField(grid, shown);
    for (int L = 0; L < 4; L++)
    {
        layers[L].resize(gridSize * gridSize);
        for (int gy = 0; gy < gridSize; gy++)
        {
            for (int gx = 0; gx < gridSize; gx++)
            {
                BlockCell& c = layers[L][gy * gridSize + gx];
                // Drained by what has already been taken out, so the relief
                // reads as what is LEFT rather than what was once there. That
                // is the whole difference from prospecting's stack, which
                // asks what is in the ground; this one asks what is still
                // worth sending a machine to.
                //
                // Ground that has been dug does not read as ground that was
                // always poor, and it does not need a marker to say so:
                // digging sets confidence to 1.0 at that spot and depth, so a
                // worked-out cell is a MEASURED cell with no relief, while
                // barren unsurveyed ground is UNCLASSIFIED with no relief.
                // The class colour already carries it.
                float left = 1.0f - std::clamp(
                    grid.GetSubCell(gx, gy).workedFraction[L], 0.0f, 1.0f);
                c.grade = field.GradeAt(gx, gy, L) * left;
                c.cls = GetResourceClass(field.ConfidenceAt(gx, gy, L));
                maxGrade = std::max(maxGrade, c.grade);
            }
        }
    }

    // Hang every plate from its own ceiling: push it down by its tallest
    // corner, so that corner lands on the plate's slot and the plate's top is
    // in the same place whatever its layer holds. Taken over CORNERS, not
    // cells, because a corner averages the four blocks that touch it and is
    // what the surface is actually drawn through.
    for (int L = 0; L < 4; L++)
    {
        float top = 0.0f;
        for (int j = 0; j <= gridSize; j++)
            for (int i = 0; i <= gridSize; i++)
            {
                float lift = BlockCornerLift(layers[L], gridSize, maxGrade,
                                            geom.relief, i, j);
                if (lift > top) top = lift;
            }
        geom.plateDrop[L] = top;
    }

    // DEPTH-LEVEL names (the DepthLayer enum), not geology names. The strata
    // are named on the borehole strip, where the rock actually is; naming them
    // here too put "INTACT" (intact basalt) one column from the core log's
    // "INTCT" (intact core recovered), so a rock label read as a core grade.
    // One vocabulary per instrument.
    static const char* depthLabels[4] = {"0 m", "12 m", "34 m", "68 m"};
    static const char* levelLabels[4] = {"SURFACE", "SHALLOW", "MID", "DEEP"};

    int focusDepth = static_cast<int>(ps->selectedDepth);
    // The stratum being cut rim-lights its plate, pulsing on the SAME clock as
    // the twin cursors (Dark Plating section 9.3 -- an unsynced phase breaks
    // the illusion that the two dots are one object).
    int rimLayer = ps->lineHole.state == LineHoleState::DRILLING
                 ? LayerOfDepthM(ps->lineHole.depthM) : -1;
    float rimPulse = 0.45f + 0.25f * sinf(ps->gameTime * 12.6f);
    // ---- Which plate is under the pointer, decided BEFORE anything is
    // drawn: the plates' brightness now depends on it (a hovered plate comes
    // up to full), and a hover computed after the draw would light the plate
    // one frame late -- which on a fast pointer is a visible smear of the
    // wrong layer.
    //
    // Analytic pick: invert the iso transform per plate, so every pixel of a
    // plate maps to its nearest cell -- at 16x16 per-cell hit rects would be
    // smaller than any finger. Inverted against the LIFTED surface the player
    // can see, not each plate's base plane: the lift reaches g.relief while a
    // tile is only ~3.9 px tall, so a flat inversion picked several rows off
    // the block under the cursor, and the x1.5 relief pass widened that.
    // See src/Prospecting/block_pick.h; the round trip is under test.
    /* =====================================================================
       THE BLOCK IS ONE SOLID BODY NOW, not four exploded plates.

       Four beds cut into one volume, turned in yaw and pitch by dragging
       it, and -- the part that matters -- DRAWN ONLY WHERE IT HAS BEEN
       MEASURED. Where nothing has been measured there is no fill and no
       boundary: what is left is the instrument's own wire grid, which
       retreats as the block is drilled. The surface is the one thing known
       for free, because you can see it, so an undrilled block is the real
       terrain standing on a wire volume rather than an empty box.

       The renderer lives in src/Survey/ and is shared with excavation: the
       two modules dig the same rock and must never disagree about it. The
       look was settled in docs/design/prospecting/prototypes/survey-dashboard.html
       against docs/design/prospecting/survey-dashboard-design.md.
       ===================================================================== */
    SurveyBlockState& blockState = console.Block();
    const SurveyGround& blockGround = console.Ground();
    const int blockN = blockGround.Lattice();

    Rectangle blockRect = { gridX, gridY, modelW, modelH };
    SurveyBlockPlacement place;
    place.cx = gridX + modelW * 0.5f;
    place.cy = gridY + modelH * 0.52f;
    /* Sized to fit the BASE RING, not the block: the ring is a circle of
       radius 0.78 W with ticks outside it, so it is wider than the body it
       sits under, and fitting the body alone hangs it off the panel. */
    place.zoom = std::min(modelW / (SURVEY_MODEL_W * 1.82f),
                          modelH / (SURVEY_MODEL_D * 1.66f));
    SurveyCamera blockCam = SurveyBlock::MakeCamera(blockState, place);

    /* Drag to turn. The threshold is what separates a turn from a tap, and
       it is measured in pixels rather than frames so a slow deliberate drag
       still counts as one. */
    bool overBlock = CheckCollisionPointRec(mouse, blockRect);
    /* A tap is a RELEASE that never became a drag. Acting on the press
       instead would collar a hole every time the block was turned, which is
       the one input bug this geometry makes easy. */
    bool blockTap = false;
    if (overBlock && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !console.dragging)
    {
        console.dragging = true; console.dragMoved = false;
        console.dragFrom = mouse;
        console.dragYaw = blockState.yaw; console.dragPitch = blockState.pitch;
    }
    if (console.dragging)
    {
        float dx = mouse.x - console.dragFrom.x, dy = mouse.y - console.dragFrom.y;
        if (std::hypot(dx, dy) > 6.0f) console.dragMoved = true;
        if (console.dragMoved)
        {
            blockState.yaw = console.dragYaw + dx * 0.012f;
            blockState.pitch = std::clamp(console.dragPitch + dy * 0.009f, 0.18f, 1.25f);
            blockCam = SurveyBlock::MakeCamera(blockState, place);
        }
        blockState.fast = console.dragMoved;
        if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT))
        {
            blockTap = !console.dragMoved;
            /* Reset on release, not on the next press. Left set, one drag
               would suppress the cursor for the rest of the session, because
               everything that asks "is the pointer being used to turn the
               block" reads this flag. */
            console.dragging = false; console.dragMoved = false; blockState.fast = false;
        }
    }

    SurveyBlock::DrawCage(blockGround, console.Knowledge(), blockState, blockCam);
    SurveyBlock::DrawBeds(blockGround, console.Knowledge(), blockState, blockCam);
    SurveyBlock::DrawBaseRing(blockState, blockCam, blockGround);

    /* THE RIG IS A READOUT OF THE REAL HOLE, not a second simulation of one.
       What actually exists is ProspectingSystem::lineHole -- it costs energy,
       it cores every bed it crosses and it advances over GAME time, which is
       far slower than any animation. So the rig owns only the short movements
       either side of that -- the spud, the trip-out, the beat, the fade --
       and while it is CUTTING its travel is driven from the real hole's
       depth. Two clocks running the same machine would desync inside one
       hole, and the dock and the block would then disagree about where the
       bit is. */
    {
        SurveyRig& rig = console.Rig();
        const LineHole& lh = ps->lineHole;
        rig.armed = true;
        rig.pointer = rig.previewDriven
                    ? Vector2{ LO.block.x + LO.block.width * 0.5f,
                               LO.block.y + LO.block.height * 0.46f }
                    : mouse;
        if (rig.previewDriven) { /* the preview drives the mode itself */ }
        else if (rig.mode == RigMode::AWAIT && lh.state == LineHoleState::DRILLING)
            SurveyRigDraw::BeginCut(console, blockCam, lh.endM);
        if (rig.mode == RigMode::CUT && !rig.previewDriven)
        {
            rig.externalCut = lh.endM > 1.0f
                            ? std::clamp(lh.depthM / lh.endM, 0.0f, 1.0f) : 1.0f;
            if (lh.state != LineHoleState::DRILLING)
            {
                rig.externalCut = 1.0f;
                SurveyRigDraw::BeginOut(console);
            }
        }
        else
        {
            rig.externalCut = -1.0f;
        }
    }

    /* THE POINTER, in the terms the rest of the panel still speaks. Over the
       cap it is a place on the ground -- a ray march onto the surface, which
       is the only inverse that holds at a grazing camera. Over a wall it is a
       DEPTH and nothing else, because a wall shows you a bed, not a spot: the
       target cell stays the collar's, so the hole is vertical. Deviated holes
       belonged to the old plates, where you could point at four planes at
       once; the console gives depth back on the borehole bar. */
    int hovL = -1, hovX = -1, hovY = -1;
    float pickI = 0.0f, pickJ = 0.0f;
    bool onCap = overBlock && SurveyBlock::PickGround(blockGround, blockState, blockCam,
                                                     mouse, pickI, pickJ);
    auto ToGrid = [&](float v) {
        return std::clamp(static_cast<int>(v / blockN * gridSize), 0, gridSize - 1);
    };
    if (onCap)
    {
        hovL = 0; hovX = ToGrid(pickI); hovY = ToGrid(pickJ);
    }
    else if (overBlock)
    {
        int bed = SurveyBlock::HitBed(blockState, mouse);
        if (bed >= 0)
        {
            hovL = bed;
            hovX = ps->lineHole.collarX; hovY = ps->lineHole.collarY;
        }
    }
    if (hovL < 0 && ps->previewHoverLayer >= 0)
    {
        hovL = std::clamp(ps->previewHoverLayer, 0, 3);
        hovX = gridSize / 2; hovY = gridSize / 2;
    }
    ps->UpdatePlateLight(hovL, rimLayer, GetFrameTime());

    // The reticle sits ON the ground, at the fractional cell the ray march
    // found -- half of a twin cursor (Dark Plating 9.3) whose other half is
    // in the borehole strip at the same depth.
    if (onCap && !console.dragMoved)
    {
        Vector2 c = SurveyBlock::ProjectSurface(blockGround, blockCam, blockState, pickI, pickJ);
        Vector2 r0 = SurveyBlock::ProjectSurface(blockGround, blockCam, blockState,
                                                 std::floor(pickI), std::floor(pickJ));
        Vector2 r1 = SurveyBlock::ProjectSurface(blockGround, blockCam, blockState,
                                                 std::floor(pickI) + 1.0f, std::floor(pickJ));
        Vector2 r2 = SurveyBlock::ProjectSurface(blockGround, blockCam, blockState,
                                                 std::floor(pickI) + 1.0f, std::floor(pickJ) + 1.0f);
        Vector2 r3 = SurveyBlock::ProjectSurface(blockGround, blockCam, blockState,
                                                 std::floor(pickI), std::floor(pickJ) + 1.0f);
        DrawLineEx(r0, r1, 1.2f, Fade(PROS_HOVER_BORDER, 0.9f));
        DrawLineEx(r1, r2, 1.2f, Fade(PROS_HOVER_BORDER, 0.9f));
        DrawLineEx(r2, r3, 1.2f, Fade(PROS_HOVER_BORDER, 0.9f));
        DrawLineEx(r3, r0, 1.2f, Fade(PROS_HOVER_BORDER, 0.9f));
        (void)c;   // the dot's job is the rig's glyph now
    }

    /* THE RIG, on the block's own camera. Stepped after the pointer is known
       and drawn after the block, so the tool stands ON the ground rather than
       inside it. Its `canPlace` is the same test the prototype settled: on the
       cap, with the stack closed, and no hole already in progress -- a bed
       held out on its own is a reading posture, and drilling into an exploded
       model would be drilling into a diagram of the ground. */
    {
        SurveyRig& rig = console.Rig();
        rig.onCanvas = rig.previewDriven || (overBlock && !console.dragMoved);
        rig.canPlace = rig.previewDriven
                    || (onCap && blockState.selected < 0 && !console.dragMoved
                        && (ps->lineHole.state == LineHoleState::NONE ||
                            ps->lineHole.state == LineHoleState::DONE));
        SurveyRigDraw::Step(console, blockCam, GetFrameTime());
        SurveyRigDraw::Draw(console, blockCam, LO.block);
    }

    // ---- The line is drawn with two CLICKS, not a drag: click a SURFACE
    // block to collar it, then click a block on the layer the hole should
    // reach -- the string starts on that second click (and charges energy).
    // While aiming, the dashed preview follows the pointer. Clicking the
    // collar block again cancels; a click anywhere else just selects.
    bool stringDown = ps->lineHole.state == LineHoleState::DRILLING;
    bool aiming = ps->lineHole.state == LineHoleState::AIMING;

    if (aiming && hovL > 0) ps->AimAt(hovL, hovX, hovY);   // preview tracks the pointer

    if (hovL >= 0 && blockTap)
    {
        if (aiming && hovL == 0 &&
            hovX == ps->lineHole.collarX && hovY == ps->lineHole.collarY)
        {
            ps->CancelAim();
        }
        else if (hovL == 0 && !stringDown)
        {
            // Collaring is one act with two records: the mechanic's aim, and
            // the rig spudding in where the pointer was.
            ps->StartAim(hovX, hovY);
            SurveyRigDraw::Click(console, blockCam, mouse);
            ps->selectedCellX = hovX; ps->selectedCellY = hovY;
            ps->selectedDepth = DepthLayer::SURFACE;
        }
        else if (aiming && hovL > 0)
        {
            ps->AimAt(hovL, hovX, hovY);
            float lineCost = DrillEnergyToDepthMetres(ps->lineHole.endM);
            if (unit->ConsumeResource(ResourceType::ENERGY, lineCost))
            {
                ps->CommitHole();
                unit->PublicShowMessage(TextFormat(
                    "String down - drilling the line (%.0f E)", lineCost));
            }
            else
            {
                unit->PublicShowMessage(TextFormat(
                    "The line needs %.0f E - aim shallower or wait for energy", lineCost));
            }
            ps->selectedCellX = hovX; ps->selectedCellY = hovY;
            ps->selectedDepth = static_cast<DepthLayer>(hovL);
        }
        else
        {
            ps->selectedCellX = hovX; ps->selectedCellY = hovY;
            ps->selectedDepth = static_cast<DepthLayer>(hovL);
        }
    }

    // Redline's clicking, in the game: while the string is down, clicking
    // the borehole strip drives the spindle -- more advance, more heat.
    if (stringDown && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
        CheckCollisionPointRec(mouse, {dock.x, contentY, dock.w,
                                       dock.bandTop[4] + 18.0f - contentY}))
    {
        ps->KickString();
    }

    // the line over the stack, after the plates so it reads as through them
    BlockPlateLift plateLift; plateLift.layers = &layers; plateLift.maxGrade = maxGrade;
    /* The prescribed line over the block is NOT drawn here any more. It was
       projected through the old plates' iso frame (geom.Iso), and that frame
       went with the plates -- drawn against the solid body it would float in
       front of ground it has nothing to do with. The hole is still fully
       readable in the borehole dock beside it, which is where the record of
       it always lived; putting it back on the block is the drill stage of
       this port, on the block's own camera.
       ProsDrawTraceBlock(ps, geom, dock, plateLift);  */
    // ONE depth for the whole plane. Moving across a plate slides the strip's
    // cursor sideways, never up or down -- depth is the axis between plates.
    float hoverM = (hovL >= 0) ? PlatePlaneM(hovL) : -1.0f;
    // Off the plates, the pointer still has a height, and the strata bands run
    // the full width of the panel -- so bare ground between the plates is a
    // depth too. Reading it out is what ties the two panels together: sweep
    // the pointer down the empty rock and the strip's cursor tracks it, which
    // says "these two views are the same column" more directly than any
    // static rule can. Paler than the cell cursor, because it marks a height
    // and not a block you could drill.
    bool groundHover = false;
    if (hovL < 0 && mouse.x >= gridX && mouse.x < dock.x &&
        mouse.y >= dock.bandTop[0] && mouse.y <= dock.bandTop[4])
    {
        groundHover = true;
        hoverM = dock.DepthAtY(mouse.y);
    }
    // Where across the section that cell sits. The strip is a vertical slice,
    // so its horizontal axis is the same left-right the plates are drawn with:
    // iso screen x is (gx - gy), so this is that, normalised.
    float hoverU = (hovL >= 0)
        ? (static_cast<float>(hovX - hovY) + gridSize) / (2.0f * gridSize)
        : groundHover
        ? std::clamp((mouse.x - gridX) / std::max(1.0f, dock.x - gridX), 0.0f, 1.0f)
        : -1.0f;
    if (groundHover)
    {
        // the pointer's own mark, on the ground it is reading
        DrawCircleV(mouse, 3.4f, Fade(DP_OUT, 0.30f));
        DrawCircleV(mouse, 2.0f, Fade(Color{198, 232, 250, 255}, 0.60f));
    }
    ProsDrawBoreholeDock(unit, ps, dock, LO.drill.y + 34.0f, dock.bandTop[4] + 10.0f,
                         hoverM, hoverU, groundHover ? 0.55f : 1.0f,
                         bodyFont, sp, FS(7.5f),
                         strataLoaded ? strataTex : nullptr);

    // ONE marker, on the layer it was selected on. The line's own points are
    // drawn by the trace: the collar ring while aiming, crossing rings as the
    // bit cores them.
    if (ps->selectedCellX >= 0 && ps->selectedCellY >= 0 &&
        ps->lineHole.state == LineHoleState::NONE)
    {
        Vector2 c = geom.Iso(ps->selectedCellX + 0.5f, ps->selectedCellY + 0.5f,
                             focusDepth, 0.0f);
        DrawCircleLines(static_cast<int>(c.x), static_cast<int>(c.y), 4.5f,
                        EXT_ACCENT_CYAN);
    }
    if (ps->lineHole.state == LineHoleState::AIMING)
    {
        Vector2 c = geom.Iso(ps->lineHole.collarX + 0.5f,
                             ps->lineHole.collarY + 0.5f, 0, 0.0f);
        DrawCircleLines(static_cast<int>(c.x), static_cast<int>(c.y), 4.5f,
                        Color{244, 198, 106, 255});
    }

    // --- Legend, two rows so the element line and the swatches cannot collide
    /* UNDER THE BLOCK: what it is, how well it is known, and the log.
       The legend went with the plates it described -- height was grade and
       colour was class. On the solid block height is DEPTH and colour is the
       bed, and the claim worth printing is how much of it has been
       established: the delineation reading, and the CONFIDENCE bar below it.
       The class swatches and the LATTICE figure went with the same plates;
       the swatches live on in the resource statement, which is the one place
       a resource class still means something. */
    {
        const float legendY = LO.block.y + LO.block.height - 12.0f;
        DrawTextEx(bodyFont, TextFormat("%s   4 beds   %.1f km of column   %d x %d lattice",
                                        ResourceTypeToString(shown),
                                        console.Ground().ColumnM() / 1000.0f,
                                        console.Ground().Lattice(), console.Ground().Lattice()),
                   {LO.block.x + 4.0f, legendY}, FS(8.0f), sp, Fade(SC_DIM, 0.85f));

        /* THE RESOURCE STATEMENT, FOLDED. It is the module's score -- the
           number the whole loop is trying to grow -- and a score is read
           BETWEEN decisions, not during one. At four lines it was the largest
           thing in the left column, and the rack needed that column. So it
           becomes one chip that carries the committable figure, and the full
           statement opens over the console when you ask for it. */
        {
            const ClassSplit split = GetClassSplit(grid, ps->GetTray(), shown, grid.GetTier());
            const char* label = TextFormat("RESOURCE  %.0f", split.Committable());
            const float lw = MeasureTextEx(bodyFont, label, FS(8.5f), sp).x;
            Rectangle chip = { LO.block.x + LO.block.width - lw - 26.0f, legendY - 3.0f,
                               lw + 22.0f, 15.0f };
            const bool hov = CheckCollisionPointRec(mouse, chip);
            DrawRectangleRounded(chip, 0.4f, 4, hov ? SC_BOX_FILL : Fade(SC_BOX_FILL, 0.7f));
            DrawRectangleRoundedLinesEx(chip, 0.4f, 4, 1.0f,
                                        console.resourceOverlay ? SC_ACCENT : SC_BAR_EDGE);
            DrawTextEx(bodyFont, label, {chip.x + 8.0f, chip.y + 3.0f}, FS(8.5f), sp,
                       hov || console.resourceOverlay ? SC_ACCENT : SC_LABEL);
            ExtDrawChevrons(chip.x + chip.width - 8.0f, chip.y + chip.height * 0.5f, 3.5f,
                            Fade(SC_ACCENT, 0.8f));
            if (hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
                console.resourceOverlay = !console.resourceOverlay;
        }

        const float delin = console.Delineation();
        const char* tier = console.Tier();
        DrawTextEx(bodyFont, "CONFIDENCE", {LO.confidence.x, LO.confidence.y + 2.0f},
                   FS(9.0f), sp, SC_TITLE);
        const float labelW = MeasureTextEx(bodyFont, "CONFIDENCE", FS(9.0f), sp).x + 10.0f;
        const float tierW = MeasureTextEx(bodyFont, tier, FS(9.0f), sp).x + 10.0f;
        SurveyChrome::SegBar({LO.confidence.x + labelW, LO.confidence.y,
                              LO.confidence.width - labelW - tierW - 44.0f, LO.confidence.height},
                             delin, SurveyChrome::Health(delin));
        SurveyChrome::LabelRight(bodyFont, TextFormat("%.0f%%", delin * 100.0f),
                                 LO.confidence.x + LO.confidence.width - tierW,
                                 LO.confidence.y + 2.0f, FS(9.0f), SC_BRIGHT);
        SurveyChrome::LabelRight(bodyFont, tier, LO.confidence.x + LO.confidence.width,
                                 LO.confidence.y + 2.0f, FS(9.0f), SurveyChrome::Health(delin));
    }

    /* THE SURVEY LOG is a box inside LAYERS rather than a panel of its own:
       it is what you read between holes, and it belongs to the block it is
       reporting on. What goes in it -- the discovery messages, in the order
       they arrived -- is the telemetry stage of this port. */
    SurveyChrome::Box(LO.log);
    SurveyChrome::Title(bodyFont, "SURVEY LOG", LO.log.x + 12.0f, LO.log.y + 8.0f, FS(9.0f));
    SurveyChrome::LabelCentre(bodyFont, "the log arrives with the telemetry stage",
                              LO.log.x + LO.log.width * 0.5f,
                              LO.log.y + LO.log.height * 0.6f, FS(8.5f), Fade(SC_DIM, 0.65f));


    /* THE RAIL IS FOUR PANELS NOW. It was one running column beside the
       block, and the console has four places for it: the rack takes SURVEY
       TOOLS, so the sweep's own controls and the spot readout go under it in
       TOOL STATS, the drill line's telemetry goes under the borehole bar in
       DRILL STATS, and the resource statement -- the module's score, read
       between decisions rather than during one -- folds behind a button.

       Each is clipped to its panel. They are running columns whose height
       depends on what the module has found, so on a short panel they will run
       past the bottom, and a control drawn outside its panel is both ugly and
       still clickable. */
    auto InPanel = [&](Rectangle box, auto&& draw) {
        DisplayScale_BeginScissor(static_cast<int>(box.x), static_cast<int>(box.y),
                                  static_cast<int>(box.width), static_cast<int>(box.height));
        draw(box);
        EndScissorMode();
    };
    // Below the title AND its underline: the underline is drawn 5 px under the
    // baseline, and content placed at the title's own height lands on it.
    const Rectangle toolStats = { LO.stats.x + 12.0f, LO.stats.y + 36.0f,
                                  LO.stats.width - 24.0f, LO.stats.height - 46.0f };
    const Rectangle drillStats = { LO.dstats.x + 12.0f, LO.dstats.y + 36.0f,
                                   LO.dstats.width - 24.0f, LO.dstats.height - 46.0f };
    InPanel(toolStats, [&](Rectangle box) {
        /* The selected tool names itself here, with the one line that says
           what it is for. In the rack that line would be five paragraphs; here
           it is a caption on the bay you picked. */
        const SurveyToolInfo& sel = SurveyToolOf(SurveyRack::Selected(console));
        DrawTextEx(headerFont, sel.name, {box.x, box.y}, FS(10.0f), sp, SC_ACCENT);
        DrawTextEx(bodyFont, sel.blurb, {box.x, box.y + 13.0f}, FS(8.0f), sp,
                   Fade(SC_DIM, 0.85f));
        // Clear of the caption AND of the rule the readout draws at its top.
        const float y = box.y + 34.0f;
        const Rectangle inner = { box.x, y, box.width, box.height - 34.0f };
        if (SurveyRack::Selected(console) == SurveyTool::SWEEP)
        {
            ProsDrawSweepInstrument(unit, ps, grid, gridSize, shown, inner,
                                    headerFont, bodyFont, sp, mouse, dock);
        }
        else if (sel.mark == SurveyToolMark::POINT)
        {
            /* The spot readout goes with a POINT tool and not with a line
               one. A tool you put down asks "what is at this spot" and the
               answer belongs beside it; a tool you drag across the ground is
               not asking about a spot at all. It is also the only way both
               fit: the panel holds one of them, not both. */
            ProsDrawSpotReadout(unit, ps, grid, gridSize, shown, inner,
                                headerFont, bodyFont, sp, mouse, dock);
        }
    });
    InPanel(drillStats, [&](Rectangle box) {
        ProsDrawDrillTelemetry(unit, ps, grid, gridSize, shown, box,
                               headerFont, bodyFont, sp, mouse, dock);
    });

    /* THE RESOURCE OVERLAY, drawn last so nothing can be on top of it, and
       dimming what is behind it so it reads as a sheet over the console rather
       than as a sixth panel. A tap anywhere outside closes it -- an overlay
       whose only way out is a small X is an overlay people leave open. */
    if (console.resourceOverlay)
    {
        DrawRectangle(x, y, w, h, Fade(SC_BG, 0.72f));
        const float ow = std::min(300.0f, LO.layers.width * 0.62f), oh = 130.0f;
        Rectangle sheet = { LO.layers.x + (LO.layers.width - ow) * 0.5f,
                            LO.layers.y + (LO.layers.height - oh) * 0.42f, ow, oh };
        SurveyChrome::Panel(sheet, SC_PANEL, SC_BG);
        // The statement writes its own RESOURCE header, so the sheet does not
        // write a second one -- a title above a title is a title nobody reads.
        SurveyChrome::LabelRight(bodyFont, "tap anywhere to close",
                                 sheet.x + sheet.width - 16.0f, sheet.y + 16.0f,
                                 FS(8.0f), Fade(SC_DIM, 0.75f));
        ProsDrawResourceStatement(unit, ps, grid, gridSize, shown,
                                  { sheet.x + 16.0f, sheet.y + 14.0f,
                                    sheet.width - 32.0f, sheet.height - 26.0f },
                                  headerFont, bodyFont, sp, mouse, dock);
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
            !CheckCollisionPointRec(mouse, sheet))
        {
            console.resourceOverlay = false;
        }
    }
}


// ===========================================================================
// Excavation panel helpers
// ===========================================================================

// Yield heat for the excavation grid. Green = rich, slate = poor. Deliberately
// a different ramp from the sweep heat map: that one shows what the radar

// ===========================================================================
// THE SHAFT DOCK -- excavation's vertical instrument
// ===========================================================================
// Excavation's answer to the borehole strip, and deliberately not a copy of
// it. A drill hole is a NEEDLE: prospecting aims a slanted line anywhere it
// likes and records what it crossed. A working face is a VOLUME, and it has
// to connect to the surface -- which is the access rule this module has and
// prospecting does not (docs/design/excavation/excavation-design.md, Access).
//
// So this strip draws a SHAFT: wide, square-shouldered, timbered, with the
// ground it has opened standing empty above the face and the diamond rotary
// rig working at the bottom of it. Beside prospecting's ragged 30 px bore,
// it should read as a thing you could lower a machine down.
//
// Phase 1 of docs/design/excavation/rebuild-plan.md: drawing only. The face
// follows the depth the player has selected; sinking becomes an action that
// costs energy and time in phase 4.
//
// The material this rig is drawn from -- DpSteel, DpBandedSlice, DP_OUT,
// DP_*_TONES -- is Dark Plating's shared layer (style guide sections 2, 4 and
// 5), and the plate stack beside it is the shared block model. Neither belongs
// to prospecting; both are called here rather than duplicated.

// Excavation's own heat field. Same Gaussian law as the drill (style guide
// 4.5), its own hotspot: heat belongs to the machine that made it, and two
// modules can be on screen in the same frame.
static float excHeatAmt = 0.0f, excHeatBitY = 0.0f;
static float ExcHeatAt(float y)
{
    float d = y - excHeatBitY;
    return excHeatAmt * expf(-(d * d) / (2.0f * 30.0f * 30.0f));
}

// Where the machine is. Excavation needs three numbers where the auger needed
// six -- there is no thread and no cone to anchor.
struct ExcRig
{
    float cx, surfY, bitY;
};
static float excSpin = 0.0f;          // the bit's rotation accumulator

// ---- drill string geometry (diamond rotary, px) ---------------------------
// The rig is the concept sheet's diamond rotary drill: bevelled-lid motor box,
// amber collar, slotted neck, rod, the variant's lower works, and a cone of
// diamond-tipped cutters. Dark Plating section 6.5.
//
// EXC_DRILL_R is the widest thing on the string, so it still sizes the hole.
static const float EXC_DRILL_R = 15.0f;      // the bit, and so the bore
static const float EXC_ROD_TOP = 10.4f, EXC_ROD_BOT = 8.8f;
static const float EXC_NECK_R  = 12.6f, EXC_NECK_H = 17.0f;
static const float EXC_BIT_LEN = 22.0f;
// A rotary bit does not screw itself in the way an auger does, so its spin is
// not geometrically locked to advance. What replaces the auger's pitch is the
// bit's DEPTH OF CUT PER REVOLUTION: how far one turn of the teeth takes it
// down. Keeping the coupling means the teeth still visibly turn faster in soft
// ground and grind in hard, which is the read the pitch used to buy.
static const float EXC_BITE_PX = 6.5f;

// One tooth ring: an elliptical annulus at its own height and radius, with n
// teeth marching around it. SQ is how far above the rings the eye sits.
static const float EXC_SQ = 0.36f;
struct ExcRing { float r, y, len, w, pull; int n; };

// The two variants of the sheet. Tier buys the heavier rig: below T2 the
// module is running the compact, at T2 and up the heavy duty -- so an upgrade
// is a thing you SEE in the bar, not only a number in the panel.
struct ExcVariant
{
    const char* name;
    float boxW, boxH, lidH, collarW, collarH;
    bool  litVents;                 // heavy wears three lit vents, compact a slot
    ExcRing ring[2];
    float tipY, tipLen, tipW;
    int   nStack;
    struct { int kind; float h, r; } stack[5];   // 0 collar 1 twotone 2 ventbox
};                                               // 3 amber   4 hex     5 fluted
static const ExcVariant EXC_VARIANTS[2] =
{
    { "COMPACT",
      42.0f, 21.0f, 6.0f, 50.0f, 10.0f, false,
      { {13.4f, 0.0f, 8.6f, 4.2f, 0.20f, 8}, {8.6f, 7.2f, 7.2f, 3.8f, 0.36f, 6} },
      13.0f, 7.8f, 4.6f,
      2, { {0, 6.0f, 11.2f}, {1, 15.0f, 9.6f} } },
    { "HEAVY DUTY",
      50.0f, 27.0f, 7.0f, 58.0f, 11.0f, true,
      { {15.0f, 0.0f, 9.4f, 4.7f, 0.20f, 10}, {9.8f, 8.5f, 8.1f, 4.1f, 0.36f, 7} },
      15.2f, 8.8f, 5.0f,
      4, { {0, 7.0f, 12.0f}, {2, 16.0f, 13.4f}, {3, 13.0f, 15.2f},
           {4, 7.0f, 12.2f} } },
};
static int excVariantIdx = 1;
static const ExcVariant& ExcVar() { return EXC_VARIANTS[excVariantIdx]; }

static float ExcStackH()
{
    const ExcVariant& v = ExcVar();
    float h = 0.0f;
    for (int i = 0; i < v.nStack; i++) h += v.stack[i].h;
    return h;
}
// The outer envelope, so chips ride the machine and never a constant.
static float ExcRadAt(const ExcRig& r, float y)
{
    const ExcVariant& v = ExcVar();
    float bitTop = r.bitY - EXC_BIT_LEN;
    if (y >= bitTop) return EXC_DRILL_R;
    float y1 = bitTop;
    for (int i = 0; i < v.nStack; i++)
    {
        float y0 = y1 - v.stack[i].h;
        if (y >= y0) return v.stack[i].r;
        y1 = y0;
    }
    float t = std::clamp((y - r.surfY) / std::max(1.0f, y1 - r.surfY), 0.0f, 1.0f);
    return EXC_ROD_TOP + (EXC_ROD_BOT - EXC_ROD_TOP) * t;
}

// One cutter: a stubby cone, base at (bx,by), tip pulled toward the axis by

// inx. Four points, so the tip reads as a chisel rather than a needle.
static void ExcTooth(float bx, float by, float w, float len, float inx, Color fill)
{
    Vector2 a = {bx - w * 0.5f, by}, b = {bx + w * 0.5f, by};
    Vector2 c = {bx + inx + w * 0.16f, by + len * 0.86f};
    Vector2 d = {bx + inx - w * 0.10f, by + len};
    DrawTriangle(a, d, c, fill);
    DrawTriangle(a, c, b, fill);
}
static void ExcToothOutline(float bx, float by, float w, float len, float inx)
{
    Vector2 a = {bx - w * 0.5f, by}, b = {bx + w * 0.5f, by};
    Vector2 c = {bx + inx + w * 0.16f, by + len * 0.86f};
    Vector2 d = {bx + inx - w * 0.10f, by + len};
    DrawLineEx(a, d, 2.4f, DP_OUT); DrawLineEx(d, c, 2.4f, DP_OUT);
    DrawLineEx(c, b, 2.4f, DP_OUT); DrawLineEx(a, b, 2.4f, DP_OUT);
}

// The bit (Dark Plating section 6.5). Two rings of diamond-tipped cutters and
// a centre point. Each ring is an elliptical annulus; every tooth owns an
// angle on it, and rotation is the teeth marching around -- the same
// projection the auger's helicoid used, with segments instead of a sweep.
// The cone is a CONSEQUENCE: the outer ring splays (tips pull only 0.20 of
// the ring radius toward the axis), the inner converges at 0.36, the centre
// point sits on the axis. All rings share ONE painter sort -- sorting per
// ring lets a front tooth of the outer ring vanish under a back tooth of the
// inner one.
static void ExcDrawBit(const ExcRig& r)
{
    const ExcVariant& v = ExcVar();
    float bT = r.bitY - EXC_BIT_LEN;
    float heat = ExcHeatAt(r.bitY);

    // the dark body the teeth are set in, so they read against something
    Vector2 o0 = {r.cx - EXC_DRILL_R - 1.6f, bT - 1.6f};
    Vector2 o1 = {r.cx + EXC_DRILL_R + 1.6f, bT - 1.6f};
    Vector2 o2 = {r.cx + EXC_DRILL_R * 0.22f, r.bitY + 1.2f};
    Vector2 o3 = {r.cx - EXC_DRILL_R * 0.22f, r.bitY + 1.2f};
    DrawTriangle(o0, o3, o2, DP_OUT); DrawTriangle(o0, o2, o1, DP_OUT);
    Color body = DpSteel(0.16f, heat);
    Vector2 b0 = {r.cx - EXC_DRILL_R + 1.2f, bT};
    Vector2 b1 = {r.cx + EXC_DRILL_R - 1.2f, bT};
    Vector2 b2 = {r.cx + EXC_DRILL_R * 0.18f, r.bitY - 1.6f};
    Vector2 b3 = {r.cx - EXC_DRILL_R * 0.18f, r.bitY - 1.6f};
    DrawTriangle(b0, b3, b2, body); DrawTriangle(b0, b2, b1, body);

    struct Tooth { float a, f; int ring, idx; };
    std::vector<Tooth> teeth;
    for (int k = 0; k < 2; k++)
    {
        const ExcRing& rg = v.ring[k];
        float step = 2.0f * PI / static_cast<float>(rg.n);
        for (int i = 0; i < rg.n; i++)
        {
            float a = excSpin + k * step * 0.5f + i * step;
            teeth.push_back({a, -cosf(a), k, i});
        }
    }
    std::sort(teeth.begin(), teeth.end(),
              [](const Tooth& p, const Tooth& q) { return p.f < q.f; });

    for (const Tooth& t : teeth)
    {
        const ExcRing& rg = v.ring[t.ring];
        bool front = t.f > 0.0f;
        float bx = r.cx + rg.r * sinf(t.a);
        float by = (bT + rg.y) - EXC_SQ * rg.r * cosf(t.a);
        float sc = front ? 1.0f : 0.78f;
        float inx = -sinf(t.a) * rg.r * rg.pull * sc;
        float lt = 0.5f - 0.5f * sinf(t.a);              // light from upper-left
        // Back teeth are REMAPPED brighter, not merely darkened: a plain dim
        // sinks them into the body they stand on.
        float shade = front ? 0.50f + 0.32f * lt + 0.12f * t.f
                            : 0.15f + (0.48f + 0.30f * lt) * 0.44f;
        if (front) ExcToothOutline(bx, by, rg.w * sc, rg.len * sc, inx);
        ExcTooth(bx, by, rg.w * sc, rg.len * sc, inx,
                  DpSteel(shade, front ? heat : heat * 0.6f));
        if (front)
        {
            DrawLineEx({bx - rg.w * 0.30f, by + 1.0f},
                       {bx + inx - rg.w * 0.06f, by + rg.len * 0.82f},
                       1.0f, DpSteel(0.82f + 0.18f * lt, heat * 0.4f));
            // one diamond speck per tooth, seeded so the grit rides its tooth
            unsigned gs = (2654435761u * static_cast<unsigned>(t.ring * 31 + t.idx)) % 97u;
            DrawRectangleRec({bx - 1.4f + (gs % 3u), by + 2.0f + (gs % 4u), 1.7f, 1.7f},
                             DpSteel(0.94f, heat * 0.3f));
        }
    }
    // the centre point: angle-free, always front, painted last
    ExcToothOutline(r.cx, bT + v.tipY, v.tipW, v.tipLen, 0.0f);
    ExcTooth(r.cx, bT + v.tipY, v.tipW, v.tipLen, 0.0f, DpSteel(0.56f, heat));
    DrawLineEx({r.cx - v.tipW * 0.22f, bT + v.tipY + 1.4f},
               {r.cx - v.tipW * 0.06f, bT + v.tipY + v.tipLen * 0.8f},
               1.0f, DpSteel(0.92f, heat * 0.4f));
}



// variant is a list and never a branch.
static void ExcDrawStackSeg(const ExcRig& r, int kind, float y0, float y1, float rad)
{
    float h = ExcHeatAt((y0 + y1) * 0.5f), hh = (y1 - y0);
    if (kind == 0 || kind == 4)                       // step collar / hex joint
    {
        DrawRectangleRec({r.cx - rad - 2.0f, y0 - 1.5f, (rad + 2.0f) * 2.0f, hh + 3.0f}, DP_OUT);
        for (float y = y0; y < y1; y += 1.4f)
            DpBandedSlice(r.cx, y, rad, 1.8f, DP_JOINT_TONES, ExcHeatAt(y));
        DrawRectangleRec({r.cx - rad, y0, rad * 2.0f, 1.6f}, Fade(WHITE, 0.34f));
        DrawRectangleRec({r.cx - rad, y1 - 2.0f, rad * 2.0f, 2.0f}, Fade(BLACK, 0.45f));
        if (kind == 4)                                // side facets say hexagonal
        {
            DrawTriangle({r.cx - rad, y0}, {r.cx - rad, y1}, {r.cx - rad + 4.0f, (y0 + y1) * 0.5f},
                         Fade(BLACK, 0.35f));
            DrawTriangle({r.cx + rad, y0}, {r.cx + rad - 4.0f, (y0 + y1) * 0.5f}, {r.cx + rad, y1},
                         Fade(BLACK, 0.35f));
        }
    }
    else if (kind == 1)                               // the compact's lower barrel
    {
        DrawRectangleRec({r.cx - rad - 2.0f, y0 - 1.5f, (rad + 2.0f) * 2.0f, hh + 3.0f}, DP_OUT);
        for (float y = y0; y < y1; y += 1.4f)
            DpBandedSlice(r.cx, y, rad, 1.8f, DP_CHUCK_TONES, ExcHeatAt(y));
        DrawRectangleRec({r.cx - rad + 3.0f, y0 + 3.0f, 1.8f, hh - 6.0f}, Fade(BLACK, 0.30f));
        DrawRectangleRec({r.cx + rad - 5.0f, y0 + 3.0f, 1.8f, hh - 6.0f}, Fade(BLACK, 0.30f));
        DrawRectangleRec({r.cx - rad, (y0 + y1) * 0.5f - 0.8f, rad * 2.0f, 1.6f}, Fade(BLACK, 0.38f));
    }
    else if (kind == 2)                               // the vented grey housing
    {
        DrawRectangleRec({r.cx - rad - 2.0f, y0 - 2.0f, (rad + 2.0f) * 2.0f, hh + 4.0f}, DP_OUT);
        DrawRectangleRec({r.cx - rad, y0, rad * 2.0f, hh}, DpSteel(0.34f, h * 0.5f));
        DrawRectangleRec({r.cx - rad, y0, rad * 2.0f, 2.6f}, Fade(WHITE, 0.30f));
        DrawRectangleRec({r.cx - rad, y1 - 2.6f, rad * 2.0f, 2.6f}, Fade(BLACK, 0.30f));
        DrawRectangleRec({r.cx - rad * 0.52f - 1.6f, y0 + 4.0f, 3.2f, 6.0f}, Fade(BLACK, 0.5f));
        DrawRectangleRec({r.cx + rad * 0.52f - 1.6f, y0 + 4.0f, 3.2f, 6.0f}, Fade(BLACK, 0.5f));
    }
    else if (kind == 3)                               // the amber stabiliser
    {
        DrawRectangleRec({r.cx - rad - 2.0f, y0 - 2.0f, (rad + 2.0f) * 2.0f, hh + 4.0f}, DP_OUT);
        DrawRectangleRec({r.cx - rad, y0, rad * 2.0f, hh}, {217, 150, 47, 255});
        DrawRectangleRec({r.cx - rad, y0, rad * 2.0f, 2.6f}, Fade(WHITE, 0.30f));
        DrawRectangleRec({r.cx - rad, y1 - 2.6f, rad * 2.0f, 2.6f}, Fade(BLACK, 0.30f));
        DrawRectangleRec({r.cx - rad * 0.42f - 1.8f, y0 + 3.0f, 3.6f, hh - 6.0f}, Fade(BLACK, 0.46f));
        DrawRectangleRec({r.cx + rad * 0.42f - 1.8f, y0 + 3.0f, 3.6f, hh - 6.0f}, Fade(BLACK, 0.46f));
        DrawRectangleRec({r.cx - rad + 2.5f, y0 + 2.0f, 2.4f, 2.4f}, {244, 198, 106, 255});
        DrawRectangleRec({r.cx + rad - 4.9f, y0 + 2.0f, 2.4f, 2.4f}, {244, 198, 106, 255});
        if (h > 0.02f)
            DrawRectangleRec({r.cx - rad, y0, rad * 2.0f, hh},
                             Fade(Color{255, 110, 30, 255}, std::min(0.5f, h * 0.5f)));
    }
    else                                              // the bundled-column section
    {
        DrawRectangleRec({r.cx - rad - 2.0f, y0 - 1.5f, (rad + 2.0f) * 2.0f, hh + 3.0f}, DP_OUT);
        DrawRectangleRec({r.cx - rad, y0, rad * 2.0f, hh}, DpSteel(0.10f, h * 0.4f));
        float cw = rad * 0.30f;
        for (int k = -1; k <= 1; k++)
            for (float y = y0 + 4.0f; y < y1 - 4.0f; y += 1.4f)
                DpBandedSlice(r.cx + k * rad * 0.60f, y, cw, 1.8f, DP_ROD_TONES,
                                ExcHeatAt(y));
        for (float y = y0; y < y0 + 4.0f; y += 1.4f)
            DpBandedSlice(r.cx, y, rad, 1.8f, DP_JOINT_TONES, ExcHeatAt(y));
        for (float y = y1 - 4.0f; y < y1; y += 1.4f)
            DpBandedSlice(r.cx, y, rad, 1.8f, DP_JOINT_TONES, ExcHeatAt(y));
        DrawRectangleRec({r.cx - rad, y0, rad * 2.0f, 1.3f}, Fade(WHITE, 0.30f));
        DrawRectangleRec({r.cx - rad, y1 - 1.6f, rad * 2.0f, 1.6f}, Fade(BLACK, 0.40f));
    }
}

// The rig below the collar: slotted neck, rod with its joints, the variant's

// fixed offsets above the lower works -- what is bolted together stays
// bolted together as the hole deepens.
static void ExcDrawString(const ExcRig& r, float topY)
{
    const ExcVariant& v = ExcVar();
    float bitTop = r.bitY - EXC_BIT_LEN;
    float stackTop = bitTop - ExcStackH();

    // rod: silhouette then banded body, in thin slices so the taper stays
    // banded. It runs from under the collar to the lower works.
    float rodTopY = std::max(topY, r.surfY - 6.0f);
    if (stackTop > rodTopY)
    {
        for (float y = rodTopY; y < stackTop; y += 1.4f)
        {
            float w = ExcRadAt(r, std::max(y, r.surfY + 0.1f)) + 1.8f;
            DrawRectangleRec({r.cx - w, y, w * 2.0f, 2.1f}, DP_OUT);
        }
        for (float y = rodTopY; y < stackTop - 1.0f; y += 1.4f)
        {
            float w = ExcRadAt(r, std::max(y, r.surfY + 0.1f));
            if (w < 0.7f) continue;
            DpBandedSlice(r.cx, y, w, 1.8f, DP_ROD_TONES, ExcHeatAt(y));
        }
        for (int k = 1; k <= 3; k++)
        {
            float jy = stackTop - k * 78.0f;
            if (jy < r.surfY + 10.0f) break;
            ProsDrawJoint(r.cx, jy, ExcRadAt(r, jy) + 0.8f, false);
        }
    }

    // the lower works, bottom-up from the bit
    float y1 = bitTop;
    for (int i = 0; i < v.nStack; i++)
    {
        float y0 = y1 - v.stack[i].h;
        if (y1 > r.surfY + 2.0f) ExcDrawStackSeg(r, v.stack[i].kind, y0, y1, v.stack[i].r);
        y1 = y0;
    }
    ExcDrawBit(r);
}

// The top works, following the concept sheet: a bevelled-lid motor box on the
// sled, its mouth slot and state lamp, then the amber collar -- one dark mouth
// slot on the compact, three lit vents on the heavy. Anchored just above the
// surface and clamped to the clip, so it can NEVER be scissored away by a

static void ExcDrawHead(float cx, float surfY, float clipTop,
                         bool turning, bool cooling)
{
    const ExcVariant& v = ExcVar();
    auto box = [](float x, float y, float w, float h, Color fill, bool bev)
    {
        DrawRectangleRec({x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f}, DP_OUT);
        DrawRectangleRec({x, y, w, h}, fill);
        if (bev)
        {
            DrawRectangleRec({x, y, w, 2.6f}, Fade(WHITE, 0.30f));
            DrawRectangleRec({x, y, 2.6f, h}, Fade(WHITE, 0.14f));
            DrawRectangleRec({x, y + h - 2.6f, w, 2.6f}, Fade(BLACK, 0.30f));
            DrawRectangleRec({x + w - 2.6f, y, 2.6f, h}, Fade(BLACK, 0.22f));
        }
    };
    float neckY = std::max(clipTop + v.boxH + v.lidH + v.collarH + 8.0f,
                           surfY - 9.0f - EXC_NECK_H);
    float collarY = neckY - v.collarH;
    float boxY = collarY - v.boxH, lidY = boxY - v.lidH;

    // base sled: the rig stands ON the ground rather than hovering over it
    DrawRectangleRec({cx - v.boxW * 0.5f - 12.0f, surfY - 11.0f, v.boxW + 24.0f, 11.0f}, DP_OUT);
    DrawRectangleRec({cx - v.boxW * 0.5f - 10.0f, surfY - 10.0f, v.boxW + 20.0f, 9.0f}, {28, 37, 48, 255});
    DrawRectangleRec({cx - v.boxW * 0.5f - 10.0f, surfY - 10.0f, v.boxW + 20.0f, 2.2f}, Fade(WHITE, 0.18f));

    // the bevelled lid: a trapezoid, so the box reads as a cast housing
    Vector2 l0 = {cx - v.boxW * 0.34f - 2.0f, lidY - 2.0f};
    Vector2 l1 = {cx + v.boxW * 0.34f + 2.0f, lidY - 2.0f};
    Vector2 l2 = {cx + v.boxW * 0.5f + 4.0f, boxY + 1.0f};
    Vector2 l3 = {cx - v.boxW * 0.5f - 4.0f, boxY + 1.0f};
    DrawTriangle(l0, l3, l2, DP_OUT); DrawTriangle(l0, l2, l1, DP_OUT);
    Vector2 m0 = {cx - v.boxW * 0.34f, lidY}, m1 = {cx + v.boxW * 0.34f, lidY};
    Vector2 m2 = {cx + v.boxW * 0.5f + 2.0f, boxY}, m3 = {cx - v.boxW * 0.5f - 2.0f, boxY};
    Color lid = DpSteel(0.62f);
    DrawTriangle(m0, m3, m2, lid); DrawTriangle(m0, m2, m1, lid);
    DrawRectangleRec({cx - v.boxW * 0.34f, lidY, v.boxW * 0.68f, 2.2f}, Fade(WHITE, 0.30f));

    box(cx - v.boxW * 0.5f, boxY, v.boxW, v.boxH, {57, 66, 78, 255}, true);
    DrawRectangleRec({cx - v.boxW * 0.5f + 6.0f, boxY + 5.0f, v.boxW - 12.0f, 1.4f}, Fade(BLACK, 0.35f));
    DrawRectangleRec({cx - 0.7f, boxY + 5.0f, 1.4f, v.boxH - 10.0f}, Fade(BLACK, 0.35f));
    DrawRectangleRec({cx - 7.0f, boxY + v.boxH - 8.0f, 14.0f, 4.6f}, {20, 26, 33, 255});
    DrawRectangleRec({cx - 7.0f, boxY + v.boxH - 8.0f, 14.0f, 1.2f}, Fade(WHITE, 0.14f));
    // the state lamp keeps its semantics: hot cooling, amber turning, cyan idle
    DrawRectangleRec({cx + v.boxW * 0.5f - 10.2f, boxY + v.boxH - 9.2f, 7.4f, 7.4f}, DP_OUT);
    DrawRectangleRec({cx + v.boxW * 0.5f - 9.0f, boxY + v.boxH - 8.0f, 5.0f, 5.0f},
                     cooling ? Color{255, 90, 40, 255}
                             : turning ? Color{255, 200, 77, 255}
                                       : Color{80, 225, 255, 255});

    // the amber collar -- the machine's signature colour (section 1.2)
    box(cx - v.collarW * 0.5f, collarY, v.collarW, v.collarH, {217, 150, 47, 255}, true);
    if (v.litVents)
    {
        for (int k = -1; k <= 1; k++)
        {
            DrawRectangleRec({cx + k * v.collarW * 0.16f - 2.4f, collarY + 2.5f, 4.8f, v.collarH - 5.0f},
                             {122, 81, 21, 255});
            DrawRectangleRec({cx + k * v.collarW * 0.16f - 1.2f, collarY + 3.5f, 2.4f, v.collarH - 7.0f},
                             {244, 198, 106, 255});
        }
    }
    else
    {
        DrawRectangleRec({cx - v.collarW * 0.30f, collarY + v.collarH * 0.5f - 1.8f,
                          v.collarW * 0.60f, 3.6f}, {122, 81, 21, 255});
        DrawRectangleRec({cx - v.collarW * 0.30f, collarY + v.collarH * 0.5f + 0.8f,
                          v.collarW * 0.60f, 1.0f}, Fade(BLACK, 0.4f));
    }
    DrawRectangleRec({cx - v.collarW * 0.5f - 2.5f, collarY + 2.0f, 2.6f, 2.6f}, {244, 198, 106, 255});
    DrawRectangleRec({cx + v.collarW * 0.5f - 0.1f, collarY + 2.0f, 2.6f, 2.6f}, {244, 198, 106, 255});

    // the slotted box the string runs down through, standing on the sled
    DrawRectangleRec({cx - EXC_NECK_R - 2.5f, neckY - 2.5f,
                      (EXC_NECK_R + 2.5f) * 2.0f, EXC_NECK_H + 5.0f}, DP_OUT);
    for (float y = neckY; y < neckY + EXC_NECK_H; y += 1.4f)
        DpBandedSlice(cx, y, EXC_NECK_R, 1.8f, DP_CHUCK_TONES, ExcHeatAt(y));
    DrawRectangleRec({cx - EXC_NECK_R, neckY, EXC_NECK_R * 2.0f, 2.2f}, Fade(WHITE, 0.24f));
    DrawRectangleRec({cx - EXC_NECK_R, neckY + EXC_NECK_H - 2.6f,
                      EXC_NECK_R * 2.0f, 2.6f}, Fade(BLACK, 0.40f));
    int ns = v.litVents ? 3 : 4;
    for (int i = 0; i < ns; i++)
    {
        float t = (i + 0.5f) / ns;
        float sx = cx - EXC_NECK_R + t * EXC_NECK_R * 2.0f - 1.3f;
        DrawRectangleRec({sx, neckY + 3.0f, 2.6f, EXC_NECK_H - 7.0f}, Fade(BLACK, 0.5f));
        if (v.litVents)
            DrawRectangleRec({sx + 0.4f, neckY + 4.0f, 1.8f, EXC_NECK_H - 9.0f},
                             {244, 198, 106, 255});
    }
}

// ---- the shaft itself ------------------------------------------------------
// Sized so it reads as a volume rather than a bore: the rig is 30 px across
// and the shaft is 64, in a strip 16 px wider than prospecting's -- a hole you
// sink a machine down, not one you push a needle through. The extra width is
// spent on ROCK, because the strata either side are what make a depth legible.
static const float EXC_SHAFT_HALF = 32.0f;
static const float EXC_SET_SPACING = 36.0f;   // timber sets down the walls

static void ExcDrawShaft(const DockGeom& dg, float surfY, float faceY)
{
    float x0 = dg.cx - EXC_SHAFT_HALF, x1 = dg.cx + EXC_SHAFT_HALF;
    float h = faceY - surfY;
    if (h < 1.0f) return;

    // the void
    DrawRectangleRec({x0, surfY, x1 - x0, h}, {11, 9, 7, 255});

    // Dressed walls, not ragged ones. A borehole's wall is broken rock and is
    // drawn as jitter; a shaft's is cut to a line and held there, so it gets a
    // straight face with a lit inner edge. That difference is most of what
    // makes this read as built rather than drilled.
    for (int s = -1; s <= 1; s += 2)
    {
        float wx = (s < 0) ? x0 : x1 - 7.0f;
        DrawRectangleRec({wx, surfY, 7.0f, h}, {31, 27, 22, 255});
        DrawRectangleRec({(s < 0) ? x0 + 6.0f : x1 - 7.0f, surfY, 1.4f, h},
                         Fade(Color{198, 214, 232, 255}, 0.13f));
    }
    // the far wall darkens with depth, which is what gives the void a floor
    for (int i = 0; i < 5; i++)
    {
        float t0 = i / 5.0f;
        DrawRectangleRec({x0 + 7.0f, surfY + h * t0, (x1 - x0) - 14.0f, h / 5.0f + 1.0f},
                         Fade(BLACK, 0.10f + 0.14f * t0));
    }

    // Sets: the timbering that holds a shaft open. Spaced by a fixed pixel
    // pitch rather than by depth, because they are structure, not scale.
    for (float y = surfY + EXC_SET_SPACING; y < faceY - 6.0f; y += EXC_SET_SPACING)
    {
        DrawRectangleRec({x0 + 5.0f, y, (x1 - x0) - 10.0f, 4.6f}, {24, 31, 40, 255});
        DrawRectangleRec({x0 + 5.0f, y, (x1 - x0) - 10.0f, 1.3f}, Fade(WHITE, 0.16f));
        DrawRectangleRec({x0 + 5.0f, y + 3.6f, (x1 - x0) - 10.0f, 1.0f}, Fade(BLACK, 0.45f));
    }

    // the face: the floor the rig is standing on and cutting into
    DrawRectangleRec({x0 + 7.0f, faceY - 3.0f, (x1 - x0) - 14.0f, 3.0f}, {46, 40, 32, 255});
    DrawRectangleRec({x0 + 7.0f, faceY - 3.0f, (x1 - x0) - 14.0f, 1.2f}, Fade(WHITE, 0.10f));
}

// ---- the dock's depth axis -------------------------------------------------
// Phase 1 builds it standalone; phase 3 swaps this for DockFromBlock once the
// block model arrives. The bands are spaced EVENLY on purpose -- that is what
// the plate stack will hand over, so the swap changes no pixels. YOf then
// interpolates within a band by true metre fraction, exactly as it does for
// prospecting, which is what keeps a depth in one panel level with the same
// depth in the other.
static DockGeom ExcDockEven(float x, float w, float top, float bottom)
{
    DockGeom d;
    d.x = x; d.w = w; d.cx = x + w * 0.5f;
    float span = (bottom - top) / 4.0f;
    for (int L = 0; L < 5; L++) d.bandTop[L] = top + span * L;
    return d;
}

// ---- the whole strip -------------------------------------------------------
static void ExcDrawShaftDock(ExcavationSystem* es, const DockGeom& dg,
                             float clipTop, float clipBot,
                             const Font& bodyFont, float sp, float fsSmall,
                             const Texture2D* strata)
{
    float surfY = dg.bandTop[0];
    int dIdx = std::clamp(static_cast<int>(es->selectedDepth), 0, 3);

    // The face sits at the CENTRE of the worked layer, matching prospecting's
    // PlateTargetM: aiming at a layer means working inside it, never on the
    // boundary, where the depth would belong to the layer above.
    float faceM = LAYER_CENTRE_M[dIdx];
    float faceY = dg.YOf(faceM);

    // Tier buys the heavier rig, so an upgrade is a thing you SEE in the bar.
    excVariantIdx = es->GetTier() >= 2 ? 1 : 0;

    // Drive the machine from the work it actually did last tick.
    const DigResult& lr = es->GetLastResult();
    float pace = std::max(0.0f, lr.effectivePace);
    bool working = pace > 0.001f;
    bool throttled = lr.throttledByPower;
    float dt = GetFrameTime();

    excSpin -= (working ? (2.0f + 7.0f * pace) : 0.0f) * dt;
    // Heat is integrated on the dig tick, not here: it is a consequence of
    // work, and the renderer only gets two frames in a headless preview.
    excHeatAmt = es->bitHeat;
    excHeatBitY = faceY;

    DisplayScale_BeginScissor(static_cast<int>(dg.x), static_cast<int>(clipTop),
                              static_cast<int>(dg.w), static_cast<int>(clipBot - clipTop));

    // sky
    DrawRectangleRec({dg.x, clipTop, dg.w, surfY - clipTop}, {10, 16, 24, 255});
    dpGrain = 3;
    for (int i = 0; i < 8; i++)
        DrawRectangleRec({dg.x + DpRnd() * dg.w,
                          clipTop + DpRnd() * std::max(1.0f, surfY - clipTop - 8.0f),
                          1.4f, 1.4f}, Fade(Color{200, 220, 240, 255}, 0.5f));

    // The rock: the same four generated textures the plates wear, so the band
    // here and the plate beside it are one rock rather than two palettes.
    for (int L = 0; L < 4; L++)
    {
        float y0 = dg.bandTop[L], y1 = dg.bandTop[L + 1];
        if (strata != nullptr && strata[L].id != 0)
        {
            Color tint = { static_cast<unsigned char>(std::min(255, DP_ROCK_COL[L].r * 2)),
                           static_cast<unsigned char>(std::min(255, DP_ROCK_COL[L].g * 2)),
                           static_cast<unsigned char>(std::min(255, DP_ROCK_COL[L].b * 2)),
                           255 };
            float k = static_cast<float>(RockTexture::SIZE) / DP_ROCK_TEX_PX;
            float off = static_cast<float>(L) * 41.0f;
            DrawTexturePro(strata[L], {0.0f, off, dg.w * k, (y1 - y0) * k},
                           {dg.x, y0, dg.w, y1 - y0}, {0.0f, 0.0f}, 0.0f, tint);
        }
        else
        {
            DrawRectangleRec({dg.x, y0, dg.w, y1 - y0}, DP_ROCK_COL[L]);
        }
        DrawRectangleRec({dg.x, y0, dg.w, 2.0f}, DP_ROCK_EDGE[L]);
    }
    DrawRectangleRec({dg.x, surfY - 1.8f, dg.w, 2.0f}, {74, 85, 96, 255});

    // Depth figures down the right edge, as the borehole strip has them --
    // now actually as it has them: five figures, so the strip states the
    // depth of its own floor instead of trailing off at the last boundary,
    // and in the shared dim-text token rather than a local RGB.
    for (int L = 0; L <= 4; L++)
    {
        const char* t = TextFormat("%d", static_cast<int>(L == 4 ? FULL_COLUMN_M
                                                                : LayerTopM(L)));
        float tw = MeasureTextEx(bodyFont, t, fsSmall, sp).x;
        DrawTextEx(bodyFont, t, {dg.x + dg.w - tw - 4.0f, dg.bandTop[L] + 3.0f},
                   fsSmall, sp, Fade(EXT_DIM_TEXT, 0.9f));
    }

    ExcDrawShaft(dg, surfY, faceY);

    // spoil at the collar: what the shaft took out has to be somewhere
    DrawEllipse(static_cast<int>(dg.cx - EXC_SHAFT_HALF - 12.0f),
                static_cast<int>(surfY - 1.0f), 15.0f, 6.0f, {70, 62, 49, 255});
    DrawEllipse(static_cast<int>(dg.cx + EXC_SHAFT_HALF + 12.0f),
                static_cast<int>(surfY - 1.0f), 15.0f, 6.0f, {70, 62, 49, 255});

    ExcRig rig;
    rig.cx = dg.cx; rig.surfY = surfY; rig.bitY = faceY;
    ExcDrawString(rig, clipTop + 4.0f);
    ExcDrawHead(dg.cx, surfY, clipTop, working, throttled);

    // the glow at the face -- the one overlay this style allows (3.3)
    if (excHeatAmt > 0.02f)
    {
        DrawCircleGradient({dg.cx, faceY}, 46.0f,
                           Fade(Color{255, 110, 30, 255}, 0.34f * excHeatAmt),
                           Fade(Color{255, 110, 30, 255}, 0.0f));
    }

    EndScissorMode();

    // The border: solid on three sides, DASHED on the edge that FACES THE
    // MODEL -- the cut mark the rock passes under (style guide 9.1). That is
    // the LEFT edge here, as it is in the borehole strip: the model sits to
    // the left of both. This dashed the TOP, which marks nothing, and framed
    // itself in DP_OUT -- a near-black outline colour, so on a near-black
    // panel the strip had no visible frame at all while its twin did.
    DrawLineEx({dg.x, clipTop}, {dg.x + dg.w, clipTop}, 1.0f, EXT_PANEL_BORDER);
    DrawLineEx({dg.x, clipBot}, {dg.x + dg.w, clipBot}, 1.0f, EXT_PANEL_BORDER);
    DrawLineEx({dg.x + dg.w, clipTop}, {dg.x + dg.w, clipBot}, 1.0f, EXT_PANEL_BORDER);
    DpDashed({dg.x, clipTop}, {dg.x, clipBot}, 4.0f, 5.0f, 0.0f, 1.0f,
             Fade(EXT_PANEL_BORDER, 0.9f));

    DrawTextEx(bodyFont, "SHAFT", {dg.x + 5.0f, clipBot - 13.0f}, fsSmall, sp,
               EXT_DIM_TEXT);
}



// A horizontal slider. Returns true while being dragged, and writes through
// `value`. IMGUI-style: drawn and hit-tested in one pass.
static bool ExcSlider(Rectangle track, float& value, float minValue, float maxValue,
                      Vector2 mouse, Color accent, bool enabled)
{
    float span = maxValue - minValue;
    if (span <= 0.0f) span = 1.0f;

    float t = (value - minValue) / span;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);

    bool hover = CheckCollisionPointRec(mouse, {track.x - 6.0f, track.y - 9.0f,
                                                track.width + 12.0f, track.height + 18.0f});
    bool dragging = enabled && hover && IsMouseButtonDown(MOUSE_BUTTON_LEFT);

    if (dragging)
    {
        t = (mouse.x - track.x) / track.width;
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        value = minValue + t * span;
    }

    Color line = enabled ? Fade(accent, 0.30f) : Fade(EXT_DIM_TEXT, 0.25f);
    Color fill = enabled ? accent : EXT_DIM_TEXT;

    DrawRectangleRounded(track, 1.0f, 4, line);
    DrawRectangleRounded({track.x, track.y, track.width * t, track.height}, 1.0f, 4,
                         Fade(fill, 0.85f));

    // Knob: bigger while held, so a touch press is visibly acknowledged.
    float knobR = dragging ? 7.0f : (hover && enabled ? 6.0f : 5.0f);
    Vector2 knob = {track.x + track.width * t, track.y + track.height * 0.5f};
    DrawCircleV(knob, knobR, enabled ? fill : EXT_DIM_TEXT);
    DrawCircleV(knob, knobR * 0.45f, EXT_PANEL_BG);

    return dragging;
}

void RenderManager::DrawExcavationPanel(Unit* unit, int x, int y, int w, int h)
{
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    float sp = 1.0f;
    int padding = EXT_GAP + 14;
    float px = static_cast<float>(x + padding);
    float pw = static_cast<float>(w - padding * 2);
    Vector2 mouse = ColonyGetMousePosition();

    if (!unit->HasExcavationSystem() || !unit->HasProspectingSystem())
    {
        DrawTextEx(headerFont, "No excavation system.", {px, static_cast<float>(y + padding)},
                   FS(14.0f), sp, EXT_DIM_TEXT);
        return;
    }

    ExcavationSystem* es = unit->GetExcavationSystem();
    ProspectingSystem* ps = unit->GetProspectingSystem();

    // Make the displayed state coherent before drawing any of it: a target this
    // ground actually holds, and the machine AUTO would really pick. Without
    // this the panel shows the constructor's defaults until the first dig tick.
    es->SyncToGround(*ps);
    const ProspectingGrid& grid = ps->GetGrid();
    const SiteView& site = es->GetSite();
    const EstimateEngine& estimator = es->GetEstimator();
    const DigSite& worked = es->GetWorked();

    // --- Header ---
    float yPos = static_cast<float>(y + padding);
    ExtDrawIcon(ExtIcon::EXCAVATOR, px + 10.0f, yPos + 10.0f, 10.0f, EXT_ACCENT_CYAN);
    DrawTextEx(headerFont, "EXCAVATION", {px + 28.0f, yPos + 1.0f}, FS(15.0f), sp, EXT_TEXT);

    // Machine name, right-aligned, so the active tool is readable at a glance
    // even when the bay is scrolled out of the eye's path.
    const Machine& active = es->GetActiveMachine();
    const char* machineLabel = TextFormat("%s%s", es->autoMachine ? "AUTO  " : "", active.displayName);
    float mlW = MeasureTextEx(bodyFont, machineLabel, FS(10.0f), sp).x;
    DrawTextEx(bodyFont, machineLabel, {px + pw - mlW, yPos + 4.0f}, FS(10.0f), sp,
               es->autoMachine ? EXT_DIM_TEXT : EXT_ACCENT_CYAN);

    yPos += 30.0f;
    float contentY = yPos;
    float contentH = static_cast<float>(y + h - padding) - yPos - 34.0f;   // leave the readout strip

    int gridSize = grid.GetGridSize();

    // =======================================================================
    // Left: the ground, as the block model
    // =======================================================================
    // The same instrument prospecting reads its survey off, asked a different
    // question: the plates are shaded by the estimated yield of the resource
    // being TARGETED, not the cell's richest element. Same stack, same lift
    // law, same four rocks -- so a depth here is the same depth there.
    //
    // Two overlays prospecting has no reason to draw: excavation's OWN reach
    // ring (its tier, never prospecting's -- hauling distance is not
    // instrument range, and that asymmetry is where the module's gamble
    // lives), and the ground already worked out.
    if (!strataLoaded) LoadStrataTextures();

    float dockW = 120.0f;                 // wider than the borehole strip: a shaft
    float modelW = pw * 0.60f - dockW;
    float modelH = contentH - 30.0f;
    float gridX = px;
    float gridY = contentY;

    BlockModelGeom geom = MakeBlockGeom(gridSize, gridX, gridY, modelW, modelH);
    DockGeom dock = DockFromBlock(geom, gridX + modelW + 6.0f, dockW);
    {
        // The rig's head needs sky, for the same reason the auger's does.
        float sky = dock.bandTop[0] - contentY;
        if (sky < 64.0f)
        {
            float push = 64.0f - sky;
            geom = MakeBlockGeom(gridSize, gridX, gridY + push, modelW, modelH - push);
            dock = DockFromBlock(geom, gridX + modelW + 6.0f, dockW);
        }
    }

    // ONE estimate field for the whole stack. The per-cell scalar path is
    // O(N^4) and cost 55 ms/frame at 16x16 -- at 32 it would be 16x worse.
    // One grade scale across all four plates, so a barren layer stays visibly
    // flatter than the ore instead of being normalised up to match it.
    std::vector<std::vector<BlockCell>> layers(4);
    float maxGrade = 0.0001f;
    EstimateField field = BuildEstimateField(grid, es->targetResource);
    for (int L = 0; L < 4; L++)
    {
        layers[L].resize(gridSize * gridSize);
        for (int gy = 0; gy < gridSize; gy++)
        {
            for (int gx = 0; gx < gridSize; gx++)
            {
                BlockCell& c = layers[L][gy * gridSize + gx];
                c.grade = field.GradeAt(gx, gy, L);
                c.cls = GetResourceClass(field.ConfidenceAt(gx, gy, L));
                maxGrade = std::max(maxGrade, c.grade);
            }
        }
    }
    for (int L = 0; L < 4; L++)
    {
        float top = 0.0f;
        for (int j = 0; j <= gridSize; j++)
            for (int i = 0; i <= gridSize; i++)
                top = std::max(top, BlockCornerLift(layers[L], gridSize, maxGrade,
                                                   geom.relief, i, j));
        geom.plateDrop[L] = top;
    }

    auto LiftAt = [&](int L, int i, int j)
    {
        return BlockCellLift(layers[L], gridSize, maxGrade, geom.relief, i, j);
    };

    // Pick BEFORE drawing: plate brightness depends on the hover, and reading
    // it afterwards lights the wrong layer for a frame.
    BlockPickGeom pick;
    pick.originX = geom.originX; pick.originY = geom.originY;
    pick.tileX = geom.tileX;     pick.tileY = geom.tileY;
    pick.gap = geom.gap;         pick.size = gridSize;
    int hovL = -1, hovX = -1, hovY = -1;
    for (int L = 0; L < 4 && hovL < 0; L++)
    {
        int pi = 0, pj = 0;
        if (!BlockPickCell(pick, L, mouse.x, mouse.y - geom.plateDrop[L],
                           [&](int i, int j) { return LiftAt(L, i, j); }, pi, pj)) continue;
        hovL = L; hovX = pi; hovY = pj;
    }
    if (hovL < 0 && es->previewHoverLayer >= 0)
    {
        hovL = std::clamp(es->previewHoverLayer, 0, 3);
        hovX = gridSize / 2; hovY = gridSize / 2;
    }

    int workedDepth = std::clamp(static_cast<int>(es->selectedDepth), 0, 3);
    es->UpdatePlateLight(hovL, workedDepth, GetFrameTime());

    static const char* excDepthLabels[4] = {"0 m", "12 m", "34 m", "68 m"};
    static const char* excLevelLabels[4] = {"SURFACE", "SHALLOW", "MID", "DEEP"};

    // The plate being worked rim-lights, on the same 12.6 rad/s clock the
    // other instruments pulse on -- an unsynced phase reads as two panels.
    // The SAME clock prospecting pulses on. Wall-clock here meant the two
    // block models drifted apart, and a headless preview could not be diffed
    // between builds because every run drew a different phase.
    float rimPulse = 0.45f + 0.25f * sinf(ps->gameTime * 12.6f);
    for (int L = 0; L < 4; L++)
    {
        const Texture2D* tile = (strataLoaded && strataTex[L].id != 0)
                              ? &strataTex[L] : nullptr;
        bool canWork = site.CanWorkDepth(static_cast<DepthLayer>(L));
        // A depth this tier cannot work is still DRAWN, just held back: the
        // player should see the ground waiting for them, not a gap.
        float light = es->plateLight[L] * (canWork ? 1.0f : 0.42f);
        DrawBlockLayer(geom, layers[L], L, maxGrade, light, bodyFont, sp,
                           excDepthLabels[L],
                           canWork ? excLevelLabels[L]
                                   : TextFormat("%s  LOCKED", excLevelLabels[L]),
                           nullptr, nullptr, tile,
                           L == workedDepth ? rimPulse : 0.0f);
    }

    // ---- excavation's reach ---------------------------------------------
    // A centred square that excavation's OWN tier sizes. Drawn as a polyline
    // along the boundary so it rides the lifted surface instead of cutting
    // through it, the same way the active-plate rim does.
    //
    // DASHED, because the active-plate rim is already a solid amber square on
    // the worked plate and two solid amber squares on one plate read as one
    // shape with a mistake in it. A dash says "limit" where a solid line says
    // "this one" -- same colour, different grammar.
    {
        int reach = GetReachForTier(es->GetTier());
        int r0 = (gridSize - reach) / 2, r1 = r0 + reach;
        for (int L = 0; L < 4; L++)
        {
            Color ring = Fade(Color{228, 164, 74, 255},
                              L == workedDepth ? 0.55f : 0.16f);
            auto Edge = [&](int ax, int ay, int bx, int by)
            {
                int steps = std::max(std::abs(bx - ax), std::abs(by - ay));
                Vector2 prev = {0.0f, 0.0f};
                for (int k = 0; k <= steps; k++)
                {
                    float t = static_cast<float>(k) / std::max(1, steps);
                    float fx = ax + (bx - ax) * t, fy = ay + (by - ay) * t;
                    float lift = BlockCornerLift(layers[L], gridSize, maxGrade, geom.relief,
                                                static_cast<int>(fx), static_cast<int>(fy));
                    Vector2 q = geom.Iso(fx, fy, L, lift);
                    if (k > 0 && (k % 2) == 1) DrawLineEx(prev, q, 1.2f, ring);
                    prev = q;
                }
            };
            Edge(r0, r0, r1, r0); Edge(r1, r0, r1, r1);
            Edge(r1, r1, r0, r1); Edge(r0, r1, r0, r0);
        }
    }

    // ---- the spot being worked, and the one under the pointer -------------
    auto CellOutline = [&](int L, int i, int j, Color col, float th)
    {
        float lift = LiftAt(L, i, j);
        Vector2 a = geom.Iso(static_cast<float>(i),     static_cast<float>(j),     L, lift);
        Vector2 b = geom.Iso(static_cast<float>(i + 1), static_cast<float>(j),     L, lift);
        Vector2 c = geom.Iso(static_cast<float>(i + 1), static_cast<float>(j + 1), L, lift);
        Vector2 d = geom.Iso(static_cast<float>(i),     static_cast<float>(j + 1), L, lift);
        DrawLineEx(a, b, th, col); DrawLineEx(b, c, th, col);
        DrawLineEx(c, d, th, col); DrawLineEx(d, a, th, col);
    };
    {
        int sx = std::clamp(es->selectedSpotX, 0, gridSize - 1);
        int sy = std::clamp(es->selectedSpotY, 0, gridSize - 1);
        CellOutline(workedDepth, sx, sy, EXT_ACCENT_CYAN, 1.8f);
        Vector2 dot = geom.Iso(sx + 0.5f, sy + 0.5f, workedDepth,
                               LiftAt(workedDepth, sx, sy));
        DrawCircleV(dot, 3.6f, Fade(DP_OUT, 0.85f));
        DrawCircleV(dot, 2.2f, EXT_ACCENT_CYAN);
    }
    int lockedHoverX = -1, lockedHoverY = -1;
    if (hovL >= 0)
    {
        bool inReach = site.IsInReach(hovX, hovY);
        bool ok = inReach && site.CanWorkDepth(static_cast<DepthLayer>(hovL));
        // The tooltip at the foot of the panel names the tier that would
        // reach here, so out-of-range ground explains itself rather than
        // just refusing the click.
        if (!inReach) { lockedHoverX = hovX; lockedHoverY = hovY; }
        CellOutline(hovL, hovX, hovY, Fade(ok ? PROS_HOVER_BORDER
                                              : Color{255, 90, 40, 255}, 0.9f), 1.2f);
        // Clicking a plate picks BOTH the spot and the depth. The plate is the
        // depth -- which is what let the separate depth row go.
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && ok)
        {
            es->selectedSpotX = hovX;
            es->selectedSpotY = hovY;
            es->selectedDepth = static_cast<DepthLayer>(hovL);
        }
    }

    // ---- legend ----------------------------------------------------------
    {
        const char* targetLabel = ResourceTypeToString(es->targetResource);
        float legendY = gridY + modelH + 2.0f;
        // Right group first, then the left text is given whatever is left --
        // at this width a fixed split collided the two.
        const char* reachTxt = TextFormat("REACH %d", site.GetReach());
        float reachW = MeasureTextEx(bodyFont, reachTxt, FS(8.0f), sp).x;
        float rx = gridX + modelW - reachW;
        DrawTextEx(bodyFont, reachTxt, {rx, legendY}, FS(8.0f), sp,
                   Fade(Color{228, 164, 74, 255}, 0.85f));
        DrawTextEx(bodyFont, TextFormat("relief = est. %s left", targetLabel),
                   {gridX, legendY}, FS(8.5f), sp, EXT_DIM_TEXT);
    }

    // =======================================================================
    // Centre: the shaft
    // =======================================================================
    ExcDrawShaftDock(es, dock, contentY, dock.bandTop[4] + 18.0f,
                     bodyFont, sp, FS(7.5f), strataLoaded ? strataTex : nullptr);

    // =======================================================================
    // Right: the controls
    // =======================================================================
    float ctrlX = dock.x + dock.w + 15.0f;
    float ctrlW = px + pw - ctrlX;
    float cy = contentY;

    // --- Target ---
    DrawTextEx(bodyFont, "TARGET", {ctrlX, cy}, FS(9.0f), sp, EXT_DIM_TEXT);
    cy += 14.0f;

    // The resources this ground actually holds, so the row is never a list of
    // things that are not there.
    std::vector<ResourceType> targets;
    for (const auto& [type, fraction] : grid.GetGroundTruth(es->selectedSpotX,
                                                            es->selectedSpotY,
                                                            es->selectedDepth))
    {
        if (fraction > 0.02f) targets.push_back(type);
    }
    if (targets.empty()) targets.push_back(es->targetResource);

    float tbW = std::min(58.0f, (ctrlW - 6.0f) / std::max<size_t>(1, targets.size()) - 4.0f);
    for (size_t i = 0; i < targets.size(); i++)
    {
        Rectangle tb = {ctrlX + i * (tbW + 4.0f), cy, tbW, 20.0f};
        bool isSelected = (targets[i] == es->targetResource);
        bool hover = CheckCollisionPointRec(mouse, tb);

        DrawRectangleRounded(tb, 0.3f, 4,
                             isSelected ? Fade(EXT_ACCENT_CYAN, 0.16f) : EXT_PANEL_BG2);
        if (isSelected)
        {
            DrawRectangleRoundedLinesEx(tb, 0.3f, 4, 1.0f, Fade(EXT_ACCENT_CYAN, 0.8f));
        }

        const char* name = ResourceTypeToString(targets[i]);
        float nw = MeasureTextEx(bodyFont, name, FS(9.0f), sp).x;
        DrawTextEx(bodyFont, name, {tb.x + (tb.width - nw) * 0.5f, tb.y + 5.0f},
                   FS(9.0f), sp, isSelected ? EXT_ACCENT_CYAN : EXT_DIM_TEXT);

        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            es->targetResource = targets[i];
        }
    }
    cy += 30.0f;

    // --- Pace ---
    DrawTextEx(bodyFont, "PACE", {ctrlX, cy}, FS(9.0f), sp, EXT_DIM_TEXT);
    const char* paceValue = TextFormat("%.2f / %.2f", es->pace, active.paceCeiling);
    float pvW = MeasureTextEx(bodyFont, paceValue, FS(9.0f), sp).x;
    DrawTextEx(bodyFont, paceValue, {ctrlX + ctrlW - pvW, cy}, FS(9.0f), sp, EXT_TEXT);
    cy += 14.0f;
    ExcSlider({ctrlX, cy, ctrlW, 6.0f}, es->pace, 0.0f, active.paceCeiling,
              mouse, EXT_ACCENT_CYAN, true);
    cy += 12.0f;
    DrawTextEx(bodyFont, "harder digs more, and dirtier", {ctrlX, cy}, FS(8.0f), sp,
               Fade(EXT_DIM_TEXT, 0.7f));
    cy += 20.0f;

    // --- Power cap ---
    DrawTextEx(bodyFont, "POWER CAP", {ctrlX, cy}, FS(9.0f), sp, EXT_DIM_TEXT);
    const char* capValue = es->powerCap <= 0.0f ? "uncapped"
                                                : TextFormat("%.1f kW", es->powerCap);
    float cvW = MeasureTextEx(bodyFont, capValue, FS(9.0f), sp).x;
    DrawTextEx(bodyFont, capValue, {ctrlX + ctrlW - cvW, cy}, FS(9.0f), sp,
               es->powerCap > 0.0f ? EXT_ACCENT_GOLD : EXT_TEXT);
    cy += 14.0f;
    ExcSlider({ctrlX, cy, ctrlW, 6.0f}, es->powerCap, 0.0f, 40.0f,
              mouse, EXT_ACCENT_GOLD, true);
    cy += 22.0f;

    // --- Automation ---
    DrawTextEx(bodyFont, "AUTOMATION", {ctrlX, cy}, FS(9.0f), sp, EXT_HEADER_COLOR);
    cy += 14.0f;

    AiLevel maxLevel = es->MaxAiLevel();
    float aiW = (ctrlW - 9.0f) / 4.0f;
    for (int i = 0; i < 4; i++)
    {
        AiLevel level = static_cast<AiLevel>(i);
        Rectangle ab = {ctrlX + i * (aiW + 3.0f), cy, aiW, 19.0f};

        // OFF is always available -- taking control back is never gated.
        bool available = (level == AiLevel::OFF) || (i <= static_cast<int>(maxLevel));
        bool isSelected = (es->aiLevel == level);
        bool hover = CheckCollisionPointRec(mouse, ab);

        Color fill = isSelected ? Fade(EXT_ACCENT_GREEN, 0.16f) : EXT_PANEL_BG2;
        if (!available) fill = Fade(EXT_PANEL_BG2, 0.4f);
        DrawRectangleRounded(ab, 0.3f, 4, fill);
        if (isSelected)
        {
            DrawRectangleRoundedLinesEx(ab, 0.3f, 4, 1.0f, Fade(EXT_ACCENT_GREEN, 0.85f));
        }

        const char* name = AutoPilot::LevelName(level);
        float nw = MeasureTextEx(bodyFont, name, FS(7.5f), sp).x;
        Color textColor = !available ? Fade(EXT_DIM_TEXT, 0.4f)
                                     : (isSelected ? EXT_ACCENT_GREEN : EXT_DIM_TEXT);
        DrawTextEx(bodyFont, name, {ab.x + (ab.width - nw) * 0.5f, ab.y + 5.0f},
                   FS(7.5f), sp, textColor);

        if (hover && available && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            es->aiLevel = level;
        }
    }
    cy += 22.0f;

    // What the current level does, and what handing over costs.
    DrawTextEx(bodyFont, AutoPilot::LevelDescription(es->aiLevel), {ctrlX, cy},
               FS(8.0f), sp, Fade(EXT_DIM_TEXT, 0.8f));
    cy += 11.0f;

    float aiEff = AutoPilot::EfficiencyFor(es->aiLevel);
    if (aiEff < 1.0f)
    {
        DrawTextEx(bodyFont, TextFormat("costs %.0f%% output vs deciding yourself",
                                        (1.0f - aiEff) * 100.0f),
                   {ctrlX, cy}, FS(8.0f), sp, Fade(EXT_ACCENT_GOLD, 0.8f));
    }
    cy += 18.0f;

    // --- Machine bay ---
    DrawTextEx(bodyFont, "MACHINE BAY", {ctrlX, cy}, FS(9.0f), sp, EXT_HEADER_COLOR);

    Rectangle autoChip = {ctrlX + ctrlW - 52.0f, cy - 4.0f, 52.0f, 17.0f};
    bool autoHover = CheckCollisionPointRec(mouse, autoChip);
    DrawRectangleRounded(autoChip, 0.4f, 4,
                         es->autoMachine ? Fade(EXT_ACCENT_GREEN, 0.18f) : EXT_PANEL_BG2);
    DrawRectangleRoundedLinesEx(autoChip, 0.4f, 4, 1.0f,
                                es->autoMachine ? Fade(EXT_ACCENT_GREEN, 0.8f)
                                                : Fade(EXT_DIM_TEXT, 0.5f));
    const char* autoLabel = es->autoMachine ? "AUTO ON" : "AUTO OFF";
    float alW = MeasureTextEx(bodyFont, autoLabel, FS(7.5f), sp).x;
    DrawTextEx(bodyFont, autoLabel,
               {autoChip.x + (autoChip.width - alW) * 0.5f, autoChip.y + 4.0f}, FS(7.5f), sp,
               es->autoMachine ? EXT_ACCENT_GREEN : EXT_DIM_TEXT);
    if (autoHover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
    {
        es->autoMachine = !es->autoMachine;
    }
    cy += 20.0f;

    // Two columns -- six machines in one column overflows the card.
    float cardW = (ctrlW - 6.0f) * 0.5f;
    for (int i = 0; i < EXC_MACHINE_TABLE_SIZE; i++)
    {
        MachineId id = static_cast<MachineId>(i);
        const Machine& m = DigEngine::GetMachine(id);

        int col = i % 2;
        int row = i / 2;
        Rectangle card = {ctrlX + col * (cardW + 6.0f), cy + row * 34.0f, cardW, 30.0f};

        bool available = es->IsMachineAvailable(id);
        bool isActive = (es->activeMachine == id);
        bool hover = CheckCollisionPointRec(mouse, card);
        bool pressed = hover && available && IsMouseButtonDown(MOUSE_BUTTON_LEFT);

        Color fill = EXT_PANEL_BG2;
        if (!available) fill = Fade(EXT_PANEL_BG2, 0.4f);
        else if (pressed) fill = Fade(EXT_ACCENT_CYAN, 0.28f);
        else if (isActive) fill = Fade(EXT_ACCENT_CYAN, 0.16f);

        DrawRectangleRounded(card, 0.25f, 4, fill);
        if (isActive)
        {
            DrawRectangleRoundedLinesEx(card, 0.25f, 4, 1.0f, Fade(EXT_ACCENT_CYAN, 0.85f));
        }

        Color nameColor = !available ? Fade(EXT_DIM_TEXT, 0.4f)
                                     : (isActive ? EXT_ACCENT_CYAN : EXT_TEXT);
        DrawTextEx(bodyFont, m.displayName, {card.x + 6.0f, card.y + 3.0f},
                   FS(8.5f), sp, nameColor);

        // The two stats that decide the choice: how tightly it digs, and how
        // hard it can be pushed.
        DrawTextEx(bodyFont, TextFormat("aim %.0f%%   pace %.1f", m.precision * 100.0f, m.paceCeiling),
                   {card.x + 6.0f, card.y + 16.0f}, FS(7.0f), sp,
                   available ? Fade(EXT_DIM_TEXT, 0.85f) : Fade(EXT_DIM_TEXT, 0.35f));

        if (!available)
        {
            // Name the tier that unlocks it, not a bare number -- "T2" alone
            // reads as a rating rather than a requirement.
            const char* lock = TextFormat("TIER %d", m.requiredTier);
            float lw = MeasureTextEx(bodyFont, lock, FS(7.0f), sp).x;
            DrawTextEx(bodyFont, lock, {card.x + card.width - lw - 5.0f, card.y + 4.0f},
                       FS(7.0f), sp, Fade(EXT_ACCENT_GOLD, 0.65f));
        }

        if (hover && available && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            es->activeMachine = id;
            es->autoMachine = false;   // picking a machine means taking control
        }
    }

    // =======================================================================
    // The readout -- what you thought was there, against what is arriving.
    // This one line is the module.
    // =======================================================================
    float readY = static_cast<float>(y + h - padding) - 26.0f;
    DrawLineEx({px, readY - 8.0f}, {px + pw, readY - 8.0f}, 1.0f, Fade(EXT_PANEL_BORDER, 0.6f));

    SpotEstimate sel = es->EstimateSelected(*ps);
    const DigResult& last = es->GetLastResult();
    const char* targetName = ResourceTypeToString(es->targetResource);

    // Drawn as SEGMENTS, dim label against bright value, the way the control
    // rail states everything else. It was one prose run in one colour -- five
    // numbers and two parenthesised asides with nothing to tell the figure
    // that matters from the words carrying it, and it is the line the whole
    // module reports through.
    auto Segments = [&](float startX, std::initializer_list<std::pair<const char*, Color>> parts)
    {
        float sx = startX;
        for (const auto& part : parts)
        {
            DrawTextEx(bodyFont, part.first, {sx, readY}, FS(10.0f), sp, part.second);
            sx += MeasureTextEx(bodyFont, part.first, FS(10.0f), sp).x;
        }
        return sx - startX;
    };
    auto SegmentsWidth = [&](std::initializer_list<std::pair<const char*, Color>> parts)
    {
        float w = 0.0f;
        for (const auto& part : parts)
            w += MeasureTextEx(bodyFont, part.first, FS(10.0f), sp).x;
        return w;
    };

    // Left: what you believe is in the selected spot.
    Segments(px, {
        {TextFormat("SPOT %d,%d   ", es->selectedSpotX, es->selectedSpotY), EXT_DIM_TEXT},
        {TextFormat("%s %.0f", targetName, sel.shown),
         sel.isCertain ? EXT_TEXT : EXT_DIM_TEXT},
        {sel.isCertain ? "   known"
                       : TextFormat("   %.0f-%.0f  %s", sel.low, sel.high,
                                    ProsConfLabel(sel.confidence)),
         Fade(EXT_DIM_TEXT, 0.85f)},
    });

    // Right side: what actually came up last tick, and the share of it that
    // was the thing being aimed at.
    // Gated on the EASED rate, not on the last tick's mass: a single tick that
    // moved nothing -- the pace dial passing through zero, a spot handing over
    // to the next -- would otherwise flip the whole line to IDLE and back,
    // which is the flicker the easing exists to remove.
    if (es->massPerSecTotal > 0.0f)
    {
        // Both halves of the line come from the same pair of numbers, so the
        // percentage always divides the tonnage printed beside it. Taking the
        // share from the raw tick and the mass from the eased rate would let
        // the two disagree on screen.
        float share = es->massPerSecTarget / es->massPerSecTotal;

        // Per-DAY rate, not the per-frame mass. A frame moves a fraction of a
        // unit, so the raw figure rounded to 0.0 and the panel looked broken
        // while the module was working perfectly well.
        //
        // The rate comes from the module already measured and eased, in mass
        // per second; all that is left here is the day. It used to be
        // reconstructed as mass / GetFrameTime(), which assumed the draw
        // frame's length WAS the interval the dig ran over -- it is not (the
        // caller scales dt by the efficiency multiplier, and the preview
        // harness steps a fixed half-second), and the same panel rendered
        // twice reported 323 and 178 C/day for identical work.
        const float perDay = static_cast<float>(TICKS_PER_DAY);

        Color gotColor = share > 0.6f ? EXT_ACCENT_GREEN
                                      : (share > 0.3f ? EXT_TEXT : EXT_ACCENT_GOLD);
        // The rate is the figure; the rest is what it is a share OF. Putting
        // the percentage against the tonnage it divides beats "(75% useful)"
        // floating at the end of the sentence.
        auto parts = {
            std::make_pair(TextFormat("%.0f %s/day", es->massPerSecTarget * perDay,
                                      targetName), gotColor),
            std::make_pair(TextFormat("   %.0f%% of %.0f moved", share * 100.0f,
                                      es->massPerSecTotal * perDay),
                           Fade(EXT_DIM_TEXT, 0.9f)),
        };
        Segments(px + pw - SegmentsWidth(parts), parts);
    }
    else
    {
        const char* idle = last.throttledByPower ? "THROTTLED BY POWER CAP" : "IDLE";
        float iw = MeasureTextEx(bodyFont, idle, FS(10.0f), sp).x;
        DrawTextEx(bodyFont, idle, {px + pw - iw, readY}, FS(10.0f), sp,
                   last.throttledByPower ? EXT_ACCENT_GOLD : EXT_DIM_TEXT);
    }

    // Expert's survey hint, under the readout. This is the level's entire
    // contribution: it cannot survey, but it can say where looking would pay.
    const AutoDecision& decision = es->lastDecision;
    if (decision.surveyHintX >= 0)
    {
        const char* hint = TextFormat("SURVEY %d,%d  -  could be %.0f more %s than it reads",
                                      decision.surveyHintX, decision.surveyHintY,
                                      decision.surveyGain, targetName);
        DrawTextEx(bodyFont, hint, {px, readY + 12.0f}, FS(8.5f), sp,
                   Fade(EXT_ACCENT_VIOLET, 0.9f));
    }

    // Out-of-range tooltip last, so it sits above the grid.
    if (lockedHoverX >= 0)
    {
        int needTier = TierRequiredForSubCell(lockedHoverX, lockedHoverY);
        const char* line1 = "OUT OF REACH";
        const char* line2 = needTier >= 0
            ? TextFormat("Excavation tier %d reaches here", needTier)
            : "Unreachable";

        float tw = std::max(MeasureTextEx(headerFont, line1, FS(10.0f), sp).x,
                            MeasureTextEx(bodyFont, line2, FS(9.0f), sp).x) + 20.0f;
        float th = 38.0f;
        Rectangle tip = {mouse.x + 12.0f, mouse.y - th - 6.0f, tw, th};
        if (tip.x + tip.width > px + pw) tip.x = px + pw - tip.width;

        DrawRectangleRounded(tip, 0.2f, 4, {8, 12, 24, 240});
        DrawRectangleRoundedLinesEx(tip, 0.2f, 4, 1.0f, Fade(EXT_ACCENT_GOLD, 0.7f));
        DrawTextEx(headerFont, line1, {tip.x + 10.0f, tip.y + 7.0f}, FS(10.0f), sp, EXT_ACCENT_GOLD);
        DrawTextEx(bodyFont, line2, {tip.x + 10.0f, tip.y + 21.0f}, FS(9.0f), sp, EXT_DIM_TEXT);
    }
}

void RenderManager::DrawBeneficiationPanel(Unit* unit, int x, int y, int w, int h)
{
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    float sp = 1.0f;
    int padding = 15;

    float yPos = static_cast<float>(y + padding);
    float px = static_cast<float>(x + padding);
    Vector2 mousePos = ColonyGetMousePosition();

    DrawTextEx(headerFont, "SEPARATION CHAIN", {px, yPos}, FS(18.0f), sp, EXT_HEADER_COLOR);
    yPos += 28.0f;

    const auto& chain = unit->GetSeparationChain();
    if (chain.empty())
    {
        DrawTextEx(bodyFont, "No separation nodes configured", {px, yPos}, FS(13.0f), sp, EXT_DIM_TEXT);
        return;
    }

    float nodeW = static_cast<float>(w - padding * 2);
    float nodeH = 70.0f;
    float arrowBtnW = 30.0f;
    float arrowBtnH = 25.0f;

    for (size_t i = 0; i < chain.size(); i++)
    {
        const auto& node = chain[i];

        // Node background
        Color nodeBg = node.isActive ? Color{30, 40, 60, 255} : Color{30, 30, 40, 200};
        DrawRectangle(static_cast<int>(px), static_cast<int>(yPos),
                      static_cast<int>(nodeW), static_cast<int>(nodeH), nodeBg);
        DrawRectangleLines(static_cast<int>(px), static_cast<int>(yPos),
                           static_cast<int>(nodeW), static_cast<int>(nodeH), EXT_PANEL_BORDER);

        // --- Reorder buttons (left side) ---
        float reorderX = px + nodeW - 80.0f;

        // Up arrow (if not first)
        if (i > 0)
        {
            Rectangle upBtn = {reorderX, yPos + 3.0f, arrowBtnW, arrowBtnH};
            Color upBg = CheckCollisionPointRec(mousePos, upBtn) ? Color{60, 70, 90, 255} : Color{24, 38, 60, 255};
            DrawRectangleRec(upBtn, upBg);
            DrawRectangleLinesEx(upBtn, 1.0f, EXT_PANEL_BORDER);
            // Up arrow triangle
            DrawTriangle(
                {reorderX + arrowBtnW/2.0f, yPos + 6.0f},
                {reorderX + 5.0f, yPos + 22.0f},
                {reorderX + arrowBtnW - 5.0f, yPos + 22.0f},
                EXT_ACCENT_CYAN);

            if (CheckCollisionPointRec(mousePos, upBtn) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            {
                unit->SwapSeparationNodes(static_cast<int>(i), static_cast<int>(i) - 1);
            }
        }

        // Down arrow (if not last)
        if (i < chain.size() - 1)
        {
            Rectangle downBtn = {reorderX + arrowBtnW + 4.0f, yPos + 3.0f, arrowBtnW, arrowBtnH};
            Color downBg = CheckCollisionPointRec(mousePos, downBtn) ? Color{60, 70, 90, 255} : Color{24, 38, 60, 255};
            DrawRectangleRec(downBtn, downBg);
            DrawRectangleLinesEx(downBtn, 1.0f, EXT_PANEL_BORDER);
            // Down arrow triangle
            float dx2 = reorderX + arrowBtnW + 4.0f;
            DrawTriangle(
                {dx2 + 5.0f, yPos + 6.0f},
                {dx2 + arrowBtnW - 5.0f, yPos + 6.0f},
                {dx2 + arrowBtnW/2.0f, yPos + 22.0f},
                EXT_ACCENT_CYAN);

            if (CheckCollisionPointRec(mousePos, downBtn) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            {
                unit->SwapSeparationNodes(static_cast<int>(i), static_cast<int>(i) + 1);
            }
        }

        // Node type name
        const char* typeNames[] = {"SIZE SORT", "MAGNETIC", "ELECTROSTATIC", "THERMAL", "CHEMICAL", "MRE", "DIRECT OUTPUT"};
        int typeIdx = static_cast<int>(node.type);
        DrawTextEx(bodyFont, typeNames[typeIdx], {px + 10.0f, yPos + 5.0f}, FS(14.0f), sp, WHITE);

        // --- Clickable ON/OFF toggle ---
        Color activeColor = node.isActive ? EXT_ACCENT_GREEN : EXT_DIM_TEXT;
        const char* statusText = node.isActive ? "ON" : "OFF";
        float statusX = px + nodeW - 130.0f;
        Rectangle toggleBtn = {statusX, yPos + 3.0f, 35.0f, 18.0f};
        Color toggleBg = CheckCollisionPointRec(mousePos, toggleBtn) ? Color{24, 38, 60, 255} : Color{14, 21, 38, 255};
        DrawRectangleRounded(toggleBtn, 0.4f, 4, toggleBg);
        DrawRectangleRoundedLinesEx(toggleBtn, 0.4f, 4, 1.0f, activeColor);
        DrawTextEx(bodyFont, statusText, {statusX + 5.0f, yPos + 5.0f}, FS(12.0f), sp, activeColor);

        if (CheckCollisionPointRec(mousePos, toggleBtn) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            unit->ToggleSeparationNodeActive(static_cast<int>(i));
        }

        // Efficiency bar
        DrawTextEx(bodyFont, "Eff:", {px + 10.0f, yPos + 25.0f}, FS(11.0f), sp, EXT_DIM_TEXT);
        DrawStyledBar(px + 40.0f, yPos + 25.0f, 120.0f, 12.0f, node.efficiency, EXT_ACCENT_CYAN);
        DrawTextEx(bodyFont, TextFormat("%.0f%%", node.efficiency * 100.0f),
                   {px + 165.0f, yPos + 24.0f}, FS(11.0f), sp, LIGHTGRAY);

        // Wear bar
        DrawTextEx(bodyFont, "Wear:", {px + 210.0f, yPos + 25.0f}, FS(11.0f), sp, EXT_DIM_TEXT);
        DrawWearBar(px + 250.0f, yPos + 25.0f, 80.0f, 12.0f, node.wear);
        DrawTextEx(bodyFont, TextFormat("%.0f%%", node.wear * 100.0f),
                   {px + 335.0f, yPos + 24.0f}, FS(11.0f), sp, LIGHTGRAY);

        // Energy & temperature
        DrawTextEx(bodyFont, TextFormat("Energy: %.0f kW", node.energyConsumption),
                   {px + 10.0f, yPos + 45.0f}, FS(11.0f), sp, LIGHTGRAY);

        if (node.temperature > 25.0f)
        {
            Color tempColor = node.temperature > 500.0f ? Color{255, 150, 50, 255} : LIGHTGRAY;
            DrawTextEx(bodyFont, TextFormat("Temp: %.0f C", node.temperature),
                       {px + 150.0f, yPos + 45.0f}, FS(11.0f), sp, tempColor);
        }

        // Waste ratio
        if (node.wasteRatio > 0)
        {
            DrawTextEx(bodyFont, TextFormat("Waste: %.0f%%", node.wasteRatio * 100.0f),
                       {px + 300.0f, yPos + 45.0f}, FS(11.0f), sp, Color{255, 100, 100, 255});
        }

        yPos += nodeH + 5.0f;

        // Arrow connector between nodes
        if (i < chain.size() - 1)
        {
            float arrowX = px + nodeW / 2.0f;
            DrawLine(static_cast<int>(arrowX), static_cast<int>(yPos - 5.0f),
                     static_cast<int>(arrowX), static_cast<int>(yPos + 8.0f), EXT_ACCENT_CYAN);
            DrawTriangle(
                {arrowX, yPos + 12.0f},
                {arrowX - 5.0f, yPos + 5.0f},
                {arrowX + 5.0f, yPos + 5.0f},
                EXT_ACCENT_CYAN);
            yPos += 15.0f;
        }
    }
}

void RenderManager::DrawOperationsPanel(Unit* unit, int x, int y, int w, int h)
{
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    float sp = 1.0f;
    int padding = 15;

    float yPos = static_cast<float>(y + padding);
    float px = static_cast<float>(x + padding);

    DrawTextEx(headerFont, "OPERATIONS MANAGEMENT", {px, yPos}, FS(18.0f), sp, EXT_HEADER_COLOR);
    yPos += 35.0f;

    // Efficiency modifier display
    float effMod = unit->GetOperationsEfficiencyModifier();
    bool isOpsActive = unit->IsOperationsActive();

    DrawTextEx(bodyFont, "Operations Status:", {px, yPos}, FS(14.0f), sp, LIGHTGRAY);
    yPos += 22.0f;

    Color activeColor = isOpsActive ? EXT_ACCENT_GREEN : EXT_DIM_TEXT;
    DrawTextEx(headerFont, isOpsActive ? "ACTIVE" : "INACTIVE", {px, yPos}, FS(20.0f), sp, activeColor);
    yPos += 35.0f;

    // Large efficiency display
    DrawTextEx(bodyFont, "Efficiency Modifier:", {px, yPos}, FS(14.0f), sp, LIGHTGRAY);
    yPos += 22.0f;

    Color effColor;
    if (effMod < 1.0f) effColor = YELLOW;
    else if (effMod > 1.0f) effColor = EXT_ACCENT_GREEN;
    else effColor = WHITE;

    DrawTextEx(headerFont, TextFormat("x%.2f", effMod), {px, yPos}, FS(36.0f), sp, effColor);
    yPos += 50.0f;

    // Tier description
    int idx = unit->GetSelectedModuleIndex();
    const auto& mod = unit->GetModules()[idx];

    const char* tierDescs[] = {
        "Tier 0: Basic operations\n  -15% efficiency penalty",
        "Tier 1: Standard operations\n  No efficiency bonus",
        "Tier 2: Optimized operations\n  +10% efficiency bonus",
        "Tier 3: AI scheduling\n  +20% efficiency bonus"
    };

    DrawTextEx(bodyFont, tierDescs[std::min(mod.tier, 3)], {px, yPos}, FS(13.0f), sp, LIGHTGRAY);
    yPos += 40.0f;

    // Survey coverage bonus from prospecting system
    float confidence = unit->HasProspectingSystem()
        ? unit->GetProspectingSystem()->GetSurveyProgress() : 0.0f;
    float confBonus = confidence * 0.10f;
    Color confColor = confidence >= 0.8f ? EXT_ACCENT_GREEN :
                      confidence >= 0.4f ? YELLOW : RED;

    DrawTextEx(bodyFont, "Survey Coverage Bonus:", {px, yPos}, FS(13.0f), sp, LIGHTGRAY);
    yPos += 20.0f;
    DrawTextEx(headerFont, TextFormat("+%.1f%%  (%.0f%% surveyed)",
               confBonus * 100.0f, confidence * 100.0f),
               {px, yPos}, FS(16.0f), sp, confColor);
}

void RenderManager::DrawDirectivesPanel(Unit* unit, int x, int y, int w, int h)
{
    const Font& headerFont = fontsLoaded ? uiHeaderFont : GetFontDefault();
    const Font& bodyFont = fontsLoaded ? uiFont : GetFontDefault();
    float sp = 1.0f;
    int padding = 15;

    float yPos = static_cast<float>(y + padding);
    float px = static_cast<float>(x + padding);
    Vector2 mousePos = ColonyGetMousePosition();

    DrawTextEx(headerFont, "ACTIVE DIRECTIVES", {px, yPos}, FS(18.0f), sp, EXT_HEADER_COLOR);
    yPos += 28.0f;

    const auto& directive = unit->GetDirective();

    const char* directiveNames[] = {
        "NONE", "PRIORITIZE", "MAXIMIZE", "CONSERVE",
        "EXPLORATION MODE", "EMERGENCY HARVEST", "THERMAL SYNC"
    };
    const char* directiveDescs[] = {
        "Normal operation.",
        "Focus on specific resource (+40%).",
        "Max output (+25%), more energy.",
        "Conserve energy (-30% output).",
        "Prospecting focus (-50% extraction).",
        "Emergency harvest (+50%, +wear).",
        "Sync with thermal cycles."
    };

    // Current directive display
    int dirIdx = static_cast<int>(directive.type);
    DrawTextEx(bodyFont, "Current:", {px, yPos}, FS(13.0f), sp, LIGHTGRAY);
    Color dirColor = (dirIdx == 0) ? EXT_DIM_TEXT : EXT_ACCENT_CYAN;
    DrawTextEx(headerFont, directiveNames[dirIdx], {px + 65.0f, yPos - 2.0f}, FS(16.0f), sp, dirColor);
    yPos += 22.0f;

    // Target resource for PRIORITIZE
    if (directive.type == Unit::DirectiveType::PRIORITIZE)
    {
        std::string resName = ResourceUtils::GetResourceName(directive.targetResource);
        Color resColor = ResourceUtils::GetResourceColor(directive.targetResource);
        DrawTextEx(bodyFont, TextFormat("Target: %s", resName.c_str()), {px, yPos}, FS(13.0f), sp, resColor);
        yPos += 18.0f;
    }

    yPos += 10.0f;

    // --- Get directives tier for gating ---
    int directivesTier = 0;
    bool directivesActive = false;
    for (const auto& mod : unit->GetModules())
    {
        if (mod.moduleType == "DIRECTIVES" && mod.isActive)
        {
            directivesTier = mod.tier;
            directivesActive = true;
            break;
        }
    }

    DrawTextEx(headerFont, "AVAILABLE DIRECTIVES", {px, yPos}, FS(14.0f), sp, EXT_HEADER_COLOR);
    yPos += 20.0f;

    // Directive cards
    float cardH = 42.0f;
    float cardW = static_cast<float>(w - padding * 2);

    // Tier requirements: Tier 0 = NONE only, Tier 1 = +PRIORITIZE/MAXIMIZE/CONSERVE, Tier 2+ = all
    int minTierRequired[] = {0, 1, 1, 1, 2, 2, 2};

    for (int d = 0; d < 7; d++)
    {
        Unit::DirectiveType dType = static_cast<Unit::DirectiveType>(d);
        bool isCurrentDirective = (directive.type == dType);
        bool isUnlocked = directivesActive && directivesTier >= minTierRequired[d];
        // NONE is always available
        if (d == 0) isUnlocked = true;

        Rectangle card = {px, yPos, cardW, cardH};

        // Card background
        Color cardBg;
        if (isCurrentDirective)
        {
            cardBg = {16, 44, 56, 255};  // Teal-tinted active, matches selection scheme
        }
        else if (isUnlocked)
        {
            cardBg = CheckCollisionPointRec(mousePos, card) ? Color{24, 38, 60, 255} : Color{14, 21, 38, 255};
        }
        else
        {
            cardBg = {11, 16, 30, 200};  // Dim locked
        }
        DrawRectangleRounded(card, 0.2f, 4, cardBg);

        // Border
        if (isCurrentDirective)
        {
            DrawRectangleRoundedLinesEx(card, 0.2f, 4, 1.5f, EXT_ACCENT_CYAN);
        }
        else
        {
            DrawRectangleRoundedLinesEx(card, 0.2f, 4, 1.0f, EXT_PANEL_BORDER);
        }

        // Directive name
        Color nameColor = isUnlocked ? WHITE : EXT_DIM_TEXT;
        DrawTextEx(bodyFont, directiveNames[d], {px + 10.0f, yPos + 5.0f}, FS(13.0f), sp, nameColor);

        // Description
        Color descColor = isUnlocked ? LIGHTGRAY : Color{80, 80, 90, 255};
        DrawTextEx(bodyFont, directiveDescs[d], {px + 10.0f, yPos + 22.0f}, FS(10.0f), sp, descColor);

        // Tier requirement label for locked
        if (!isUnlocked)
        {
            DrawTextEx(bodyFont, TextFormat("Tier %d", minTierRequired[d]),
                       {px + cardW - 50.0f, yPos + 12.0f}, FS(11.0f), sp, EXT_DIM_TEXT);
        }

        // Click to select unlocked directive
        if (isUnlocked && !isCurrentDirective &&
            CheckCollisionPointRec(mousePos, card) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        {
            Unit::ActiveDirective newDir;
            newDir.type = dType;
            newDir.targetResource = ResourceType::Fe;
            newDir.strength = 1.0f;
            unit->SetDirective(newDir);
        }

        yPos += cardH + 3.0f;
    }

    // --- PRIORITIZE resource selector ---
    if (directive.type == Unit::DirectiveType::PRIORITIZE)
    {
        yPos += 8.0f;
        DrawTextEx(headerFont, "TARGET RESOURCE", {px, yPos}, FS(13.0f), sp, EXT_HEADER_COLOR);
        yPos += 18.0f;

        ResourceType resources[] = {
            ResourceType::Fe, ResourceType::Ti, ResourceType::Si, ResourceType::Al,
            ResourceType::Ca, ResourceType::H2, ResourceType::O2, ResourceType::C
        };
        const char* resLabels[] = {"Fe", "Ti", "Si", "Al", "Ca", "H2", "O2", "C"};

        float chipW = 42.0f;
        float chipH = 24.0f;
        float chipX = px;

        for (int r = 0; r < 8; r++)
        {
            // Wrap to next row if needed
            if (chipX + chipW > px + cardW)
            {
                chipX = px;
                yPos += chipH + 4.0f;
            }

            Rectangle chip = {chipX, yPos, chipW, chipH};
            bool isSelected = (directive.targetResource == resources[r]);
            Color chipBg = isSelected ? Color{16, 44, 56, 255} : Color{14, 21, 38, 255};
            if (!isSelected && CheckCollisionPointRec(mousePos, chip))
            {
                chipBg = {24, 38, 60, 255};
            }

            DrawRectangleRounded(chip, 0.4f, 4, chipBg);
            Color chipBorder = isSelected ? EXT_ACCENT_CYAN :
                               ResourceUtils::GetResourceColor(resources[r]);
            DrawRectangleRoundedLinesEx(chip, 0.4f, 4, isSelected ? 1.5f : 1.0f, chipBorder);

            Color labelColor = isSelected ? EXT_ACCENT_CYAN :
                               ResourceUtils::GetResourceColor(resources[r]);
            DrawTextEx(bodyFont, resLabels[r], {chipX + 8.0f, yPos + 5.0f}, FS(12.0f), sp, labelColor);

            if (CheckCollisionPointRec(mousePos, chip) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            {
                Unit::ActiveDirective newDir;
                newDir.type = Unit::DirectiveType::PRIORITIZE;
                newDir.targetResource = resources[r];
                newDir.strength = 1.0f;
                unit->SetDirective(newDir);
            }

            chipX += chipW + 4.0f;
        }
    }
}


// --- Orbital view ---------------------------------------------------------

void RenderManager::LoadOrbitalAssets() {
    if (orbitalAssetsLoaded) return;
    orbitalNearTexture = LoadTexture("src/assets/planet/orbital_near.png");
    orbitalFarTexture  = LoadTexture("src/assets/planet/orbital_far.png");
    if (orbitalNearTexture.id == 0) {
        std::cout << "WARNING: failed to load orbital_near.png" << std::endl;
    }
    if (orbitalFarTexture.id == 0) {
        std::cout << "WARNING: failed to load orbital_far.png" << std::endl;
    }
    orbitalAssetsLoaded = true;
}

void RenderManager::UnloadOrbitalAssets() {
    if (!orbitalAssetsLoaded) return;
    if (orbitalNearTexture.id != 0) UnloadTexture(orbitalNearTexture);
    if (orbitalFarTexture.id  != 0) UnloadTexture(orbitalFarTexture);
    orbitalAssetsLoaded = false;
}

void RenderManager::DrawOrbitalView() {
    if (!orbitalAssetsLoaded) {
        LoadOrbitalAssets();
    }

    Color spaceBg = {6, 7, 12, 255};
    ClearBackground(spaceBg);

    // Centre the disc in the screen. The texture is square (1200x1200).
    // If the screen is smaller in either dimension, the texture overflows
    // the visible area — that's fine, the disc is still centred.
    if (orbitalNearTexture.id != 0) {
        int x = (DisplayScale_LogicalW()  - orbitalNearTexture.width)  / 2;
        int y = (DisplayScale_LogicalH() - orbitalNearTexture.height) / 2;
        DrawTexture(orbitalNearTexture, x, y, WHITE);
    }

    DrawText("Lunar Orbit",            20, 20, 26, RAYWHITE);
    DrawText("ENTER  descend to surface",
             20, DisplayScale_LogicalH() - 60, 18, LIGHTGRAY);
    DrawText("ESC    return to menu",
             20, DisplayScale_LogicalH() - 36, 18, LIGHTGRAY);
}
