// The site-selection descent as the game draws it.
//
// The state is the controller's (src/SiteSelection); this file only draws
// what it says: the globe with the region under the pointer lit, the
// district and site windows on the terrain chain's own ground, the ladder
// cursor tinted by the verdict, the two cards, the prompt strip. The card
// and cursor drawing is the instrument's (tools/lunarmap), ported so the
// game and the instrument show one design; the ground is the game's.
//
// Design: docs/design/site-selection/site-selection-master-design.md, and
// game-integration-plan.md Part B (D3: the chain draws the rungs, the DEM
// only judges them).

#include "rendermanager.h"

#include "lunar_dem_shared.h"
#include "lunar_globe.h"
#include "relief.h"
#include "terrain_gpu.h"
#include "lunar_regions.h"
#include "region_identity.h"
#include "site_selection_constants.h"
#include "survey_cursor.h"
#include "survey_hints.h"
#include "terrain_synthesis.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace
{

// The survey layer's palette, from the dark kit (docs/guides/ui-panels.md).
const Color SV_SPACE      = { 6, 7, 12, 255 };
const Color SV_CARD_BG    = { 12, 12, 16, 220 };
const Color SV_LINE       = { 120, 150, 205, 255 };
const Color SV_LINE_FAINT = { 120, 150, 205, 140 };
const Color SV_DIM        = { 205, 210, 220, 255 };
const Color SV_FAINT      = { 128, 134, 146, 255 };
const Color SV_NOTE       = { 96, 104, 118, 255 };
const Color SV_GREEN      = { 60, 235, 120, 255 };
const Color SV_RED        = { 255, 70, 70, 255 };
const Color SV_AMBER      = { 235, 195, 110, 255 };
const Color SV_CURSOR     = { 232, 238, 255, 255 };
const Color SV_HINT       = { 150, 190, 255, 255 };
const Color SV_STRIP_LINE = { 90, 110, 150, 255 };
const Color SV_STRIP_TEXT = { 210, 218, 232, 255 };
const Color SV_MARKER     = { 255, 220, 150, 220 };

// The default font has no en dash ("South Pole–Aitken").
std::string Clean(const char* text)
{
    std::string s = text ? text : "";
    for (size_t at = s.find("\xE2\x80\x93"); at != std::string::npos; at = s.find("\xE2\x80\x93"))
        s.replace(at, 3, "-");
    return s;
}

// The ladder's type: Exo 2, the face the unit screens already use, set by
// DrawSurveyView from the loaded fonts. Until then (or in a tool that loads
// none) raylib's bitmap font, which had been the ladder's only face -- a
// 10 px font scaled to nine sizes.
const Font* g_svBody = nullptr;
const Font* g_svBold = nullptr;

float SvSpacing(int size) { return std::max(0.5f, size * 0.03f); }

int SvMeasure(const char* text, int size, bool bold = false)
{
    const Font* f = bold ? g_svBold : g_svBody;
    if (!f) return MeasureText(Clean(text).c_str(), size);
    return (int)std::ceil(MeasureTextEx(*f, text, (float)size, SvSpacing(size)).x);
}

void SvText(const char* text, int x, int y, int size, Color color, bool bold = false)
{
    const Font* f = bold ? g_svBold : g_svBody;
    if (!f) { DrawText(Clean(text).c_str(), x, y, size, color); return; }
    DrawTextEx(*f, text, Vector2{ (float)x, (float)y }, (float)size, SvSpacing(size), color);
}

void SvRight(const char* text, int right, int y, int size, Color color)
{
    SvText(text, right - SvMeasure(text, size), y, size, color);
}

void SvTextB(const char* text, int x, int y, int size, Color color)
{
    SvText(text, x, y, size, color, true);
}

// A dark plate under text that sits on the ground, which is mid-grey
// everywhere: grey-blue 13 px type straight on regolith read at about
// 1.3:1.
const Color SV_PLATE = { 8, 9, 14, 178 };
void SvPlate(float x, float y, float w, float h)
{
    DrawRectangleRounded(Rectangle{ x, y, w, h }, 0.35f, 6, SV_PLATE);
}

// One label over the ground, on its plate.
void SvLabel(const char* text, int x, int y, int size, Color color)
{
    int tw = SvMeasure(text, size);
    SvPlate((float)x - 6.0f, (float)y - 3.0f, (float)tw + 12.0f, (float)size + 6.0f);
    SvText(text, x, y, size, color);
}

int WrappedText(const char* text, int x, int y, int width, int fontSize, Color color)
{
    char word[64], line[256];
    line[0] = '\0';
    int lines = 0;
    const char* c = text;
    while (*c)
    {
        int wl = 0;
        while (*c && *c != ' ' && wl < 63) word[wl++] = *c++;
        word[wl] = '\0';
        while (*c == ' ') c++;
        char trial[256];
        std::snprintf(trial, sizeof(trial), "%s%s%s", line, line[0] ? " " : "", word);
        if (SvMeasure(trial, fontSize) > width && line[0])
        {
            SvText(line, x, y + lines * (fontSize + 5), fontSize, color);
            lines++;
            std::snprintf(line, sizeof(line), "%s", word);
        }
        else
        {
            std::snprintf(line, sizeof(line), "%s", trial);
        }
    }
    if (line[0])
    {
        SvText(line, x, y + lines * (fontSize + 5), fontSize, color);
        lines++;
    }
    return lines;
}

// A dotted underline marks a row as hoverable -- the affordance for
// "there is a hint here".
void HintUnderline(int x, int y, int w, Color color)
{
    for (int i = 0; i < w; i += 5) DrawRectangle(x + i, y, 2, 1, color);
}

void MiniBar(int x, int y, int w, float frac, Color tint)
{
    DrawRectangle(x, y, w, 6, Color{ 34, 36, 42, 255 });
    DrawRectangle(x, y, (int)(w * Clamp(frac, 0.0f, 1.0f)), 6,
                  Color{ tint.r, tint.g, tint.b, 200 });
}

void Crosshair(Vector2 m, Color tint)
{
    DrawCircleLinesV(m, 6.0f, tint);
    DrawLineEx(Vector2{ m.x - 16, m.y }, Vector2{ m.x - 7, m.y }, 2.0f, tint);
    DrawLineEx(Vector2{ m.x + 7, m.y }, Vector2{ m.x + 16, m.y }, 2.0f, tint);
    DrawLineEx(Vector2{ m.x, m.y - 16 }, Vector2{ m.x, m.y - 7 }, 2.0f, tint);
    DrawLineEx(Vector2{ m.x, m.y + 7 }, Vector2{ m.x, m.y + 16 }, 2.0f, tint);
}

// A named region is a circle ON A SPHERE: walk its rim in real bearings
// and project each point, dropping the ones turned away, so a feature
// near the limb foreshortens instead of spilling off the edge.
void GlobeCircleAt(double latDeg, double lonDeg, double radiusKm,
                   int w, int h, Vector2* out, bool* vis, int n)
{
    double angRad = (radiusKm / MOON_KM_PER_DEG) * DEG2RAD;
    double lat = latDeg * DEG2RAD, lon = lonDeg * DEG2RAD;
    for (int i = 0; i < n; i++)
    {
        double bearing = (2.0 * PI * i) / n;
        double sinLat = std::sin(lat) * std::cos(angRad)
                      + std::cos(lat) * std::sin(angRad) * std::cos(bearing);
        sinLat = std::clamp(sinLat, -1.0, 1.0);
        double pLat = std::asin(sinLat);
        double pLon = lon + std::atan2(std::sin(bearing) * std::sin(angRad) * std::cos(lat),
                                       std::cos(angRad) - std::sin(lat) * sinLat);
        float sx = 0.0f, sy = 0.0f;
        vis[i] = OrbitalLatLonToScreen(pLat / DEG2RAD, pLon / DEG2RAD, w, h, &sx, &sy);
        out[i] = Vector2{ sx, sy };
    }
}

void GlobeRing(const Vector2* pts, const bool* vis, int n, Color c, float thick)
{
    for (int i = 0; i < n; i++)
    {
        int j = (i + 1) % n;
        if (!vis[i] || !vis[j]) continue;     // crossing the limb
        DrawLineEx(pts[i], pts[j], thick, c);
    }
}

void GlobeFeatureOutlines(int w, int h, int hoverFeature, Color hoverTint)
{
    const int N = 48;
    Vector2 pts[N]; bool vis[N];
    const std::vector<LunarRegion>& all = GetLunarRegions();
    for (int i = 0; i < (int)all.size(); i++)
    {
        const LunarRegion& f = all[i];
        float cx = 0.0f, cy = 0.0f;
        if (!OrbitalLatLonToScreen(f.latDeg, f.lonDeg, w, h, &cx, &cy)) continue;
        GlobeCircleAt(f.latDeg, f.lonDeg, f.radiusKm, w, h, pts, vis, N);
        if (i == hoverFeature)
        {
            // The one shape that is both real data and pickable, so the
            // only one allowed to lift off the imagery.
            GlobeRing(pts, vis, N, hoverTint, 2.0f);
            GlobeRing(pts, vis, N, Color{ hoverTint.r, hoverTint.g, hoverTint.b, 120 }, 4.0f);
        }
        else
        {
            GlobeRing(pts, vis, N, Color{ 255, 255, 255, 70 }, 1.0f);
        }
    }
}

// The cursor on the globe: the district window the next rung would
// open, a box in km on the sphere.
void GlobeCursorBox(double latDeg, double lonDeg, double spanKm, int w, int h, Color tint)
{
    double halfLat = (spanKm * 0.5) / MOON_KM_PER_DEG;
    double cosLat = std::max(0.2, std::cos(latDeg * DEG2RAD));
    double halfLon = halfLat / cosLat;

    const int PER_EDGE = 10;
    const int N = PER_EDGE * 4;
    Vector2 pts[N]; bool vis[N];
    int k = 0;
    for (int e = 0; e < 4; e++)
    {
        for (int s = 0; s < PER_EDGE; s++)
        {
            double u = (double)s / PER_EDGE;
            double dLat = 0.0, dLon = 0.0;
            if (e == 0) { dLat = -halfLat; dLon = -halfLon + 2 * halfLon * u; }
            if (e == 1) { dLon =  halfLon; dLat = -halfLat + 2 * halfLat * u; }
            if (e == 2) { dLat =  halfLat; dLon =  halfLon - 2 * halfLon * u; }
            if (e == 3) { dLon = -halfLon; dLat =  halfLat - 2 * halfLat * u; }
            float sx = 0.0f, sy = 0.0f;
            vis[k] = OrbitalLatLonToScreen(latDeg + dLat, lonDeg + dLon, w, h, &sx, &sy);
            pts[k] = Vector2{ sx, sy };
            k++;
        }
    }
    GlobeRing(pts, vis, N, tint, 2.0f);
}

// The hover chip: what is under the cursor, named. The whole answer on
// the globe -- no numbers, no rectangle.
void HoverChip(float mx, float my, const char* name, const char* sub, Color tint,
               int screenW, int screenH, const char* coord)
{
    std::string n = Clean(name), su = Clean(sub);
    int tw = std::max(SvMeasure(n.c_str(), 19), SvMeasure(su.c_str(), 12));
    if (coord) tw = std::max(tw, SvMeasure(coord, 12));
    int bw = tw + 26, bh = coord ? 64 : 46;
    float bx = mx + 22.0f, by = my - 12.0f;
    if (bx + bw > screenW - 8) bx = mx - bw - 22.0f;
    if (bx < 8.0f) bx = 8.0f;
    by = Clamp(by, 8.0f, (float)(screenH - SURVEY_STRIP_H - bh - 8));
    DrawRectangleRounded(Rectangle{ bx, by, (float)bw, (float)bh }, 0.12f, 6, Color{ 12, 12, 16, 226 });
    DrawRectangleRoundedLinesEx(Rectangle{ bx, by, (float)bw, (float)bh }, 0.12f, 6, 2.0f, tint);
    SvTextB(n.c_str(), (int)bx + 12, (int)by + 6, 19, WHITE);
    SvText(su.c_str(), (int)bx + 12, (int)by + 28, 12, Color{ 175, 180, 192, 255 });
    if (coord) SvText(coord, (int)bx + 12, (int)by + 45, 12, SV_HINT);
}

// Named-region boundaries at the window rungs: arcs of the real feature
// circles crossing the view, over the ground.
void FeatureArcsInWindow(const SurveyCursor& c, const SurveyViewport& vp, int w, int h,
                         Rectangle cursorRect)
{
    // The rim is the feature's true circle on the sphere -- the one the
    // globe draws and the naming tests against -- walked in real bearings
    // and put on screen the way the colony markers are. It had been an
    // ellipse in lat/lon degrees, off the true rim by 30 km at Imbrium and
    // 240 km at South Pole-Aitken.
    double cLat = c.windowLatDeg, cLon = c.windowLonDeg, spanKm = c.windowSpanKm;
    const LunarRegion* inside = nullptr;
    const std::vector<LunarRegion>& all = GetLunarRegions();
    const int N = 720;
    for (int i = 0; i < (int)all.size(); i++)
    {
        const LunarRegion& f = all[i];
        double dist = LunarRegionDistanceKm(f, cLat, cLon);
        if (dist > f.radiusKm + spanKm) continue;
        if (dist < f.radiusKm - spanKm)
        {
            // The one the card names: the smallest that holds the window.
            if (!inside || f.radiusKm < inside->radiusKm) inside = &f;
            continue;
        }
        double ang = f.radiusKm / 1737.4;      // angular radius on the moon
        double lat0 = f.latDeg * DEG2RAD, lon0 = f.lonDeg * DEG2RAD;
        Vector2 prev = { 0 };
        bool havePrev = false;
        Vector2 best = { 0 };
        float bestD = 1e9f;
        for (int k = 0; k <= N; k++)
        {
            double bearing = 2.0 * PI * k / N;
            double sinLat = std::sin(lat0) * std::cos(ang)
                          + std::cos(lat0) * std::sin(ang) * std::cos(bearing);
            sinLat = std::clamp(sinLat, -1.0, 1.0);
            double la = std::asin(sinLat);
            double lo = lon0 + std::atan2(std::sin(bearing) * std::sin(ang) * std::cos(lat0),
                                          std::cos(ang) - std::sin(lat0) * sinLat);
            double dx = 0.0, dy = 0.0;
            SurveyLatLonToOffsetKm(c, la / DEG2RAD, lo / DEG2RAD, &dx, &dy);
            float x = 0.0f, y = 0.0f;
            SurveyOffsetKmToScreen(vp, spanKm, dx, dy, &x, &y);
            Vector2 pt = { x, y };
            bool on = x > -w && x < 2 * w && y > -h && y < 2 * h;
            if (on && havePrev && Vector2Distance(prev, pt) < 60.0f)
            {
                DrawLineEx(prev, pt, 3.0f, Color{ 6, 8, 14, 70 });
                DrawLineEx(prev, pt, 1.5f, Color{ 240, 244, 255, 150 });
            }
            prev = pt;
            havePrev = on;
            float dC = Vector2Distance(pt, Vector2{ w * 0.5f, h * 0.5f });
            // The name sits on the rim where it is nearest the middle of
            // the view, clear of the cards and of the cursor it would hide.
            Rectangle keepOut = { cursorRect.x - 150.0f, cursorRect.y - 40.0f,
                                  cursorRect.width + 170.0f, cursorRect.height + 80.0f };
            if (on && x > 380 && x < w - 380 && y > 80 && y < h - 90 && dC < bestD
                && !CheckCollisionPointRec(pt, keepOut))
            {
                bestD = dC;
                best = pt;
            }
        }
        if (bestD < h * 0.7f)
        {
            SvLabel(f.name.c_str(), (int)best.x + 8, (int)best.y + 6, 15, Color{ 240, 244, 255, 230 });
        }
    }
    if (inside)
    {
        const char* t = TextFormat("inside %s", inside->name.c_str());
        SvLabel(t, (w - SvMeasure(t, 15)) / 2, 66, 15, Color{ 235, 240, 250, 220 });
    }
}

// A line of text riding just above the cursor, in the cursor's own
// colour: the answer where the question is.
// Kept on screen and off the cards: centred on the cursor it was cut off
// within 120 px of either edge, and the cards drew over it.
void CursorCallout(Rectangle r, const char* text, Color tint, int w, int h,
                   const Rectangle* avoid, int avoidCount)
{
    const int fs = 15;
    int tw = SvMeasure(text, fs);
    float bw = (float)tw + 20.0f, bh = 26.0f;
    float bx = Clamp(r.x + r.width * 0.5f - bw * 0.5f, 8.0f, (float)w - bw - 8.0f);
    auto clear = [&](float y)
    {
        if (y < 62.0f || y + bh > (float)h - SURVEY_STRIP_H - 4.0f) return false;
        Rectangle b = { bx, y, bw, bh };
        for (int i = 0; i < avoidCount; i++)
            if (CheckCollisionRecs(b, avoid[i])) return false;
        return true;
    };
    float above = r.y - bh - 8.0f, below = r.y + r.height + 8.0f;
    float by = clear(above) ? above : clear(below) ? below : above;
    DrawRectangleRounded(Rectangle{ bx, by, bw, bh }, 0.3f, 6, Color{ 10, 11, 16, 232 });
    DrawRectangleRoundedLinesEx(Rectangle{ bx, by, bw, bh }, 0.3f, 6, 1.5f, tint);
    SvText(text, (int)(bx + 10.0f), (int)(by + 5.0f), fs, tint);
}

void LadderCursor(const SurveyCursor& cursor, const SurveyViewport& viewport, Color tint)
{
    Rectangle r = SurveyCursorRect(cursor, viewport);
    DrawRectangleRec(r, Color{ tint.r, tint.g, tint.b, 30 });
    DrawRectangleLinesEx(r, 2.5f, tint);
    float t = r.width * 0.5f * 0.35f;
    for (int i = 0; i < 4; i++)
    {
        float ox = (i & 1) ? r.x + r.width : r.x;
        float oy = (i & 2) ? r.y + r.height : r.y;
        float sx = (i & 1) ? -1.0f : 1.0f;
        float sy = (i & 2) ? -1.0f : 1.0f;
        DrawLineEx(Vector2{ ox, oy }, Vector2{ ox + sx * t, oy }, 4.0f, tint);
        DrawLineEx(Vector2{ ox, oy }, Vector2{ ox, oy + sy * t }, 4.0f, tint);
    }
    DrawCircleV(Vector2{ r.x + r.width * 0.5f, r.y + r.height * 0.5f }, 3.0f, tint);
}

const char* CoordText(double lat, double lon)
{
    return TextFormat("%.1f%c  %.1f%c",
                      std::fabs(lat), (lat >= 0.0) ? 'N' : 'S',
                      std::fabs(lon), (lon >= 0.0) ? 'E' : 'W');
}

const double DIVE_FADE_S = 0.15;        // a picture that arrives late fades in
// The flights' pictures are built in 5 x 5 pieces: the work is the same as
// 3 x 3 (each piece reads its relief over half as much again round it),
// but a frame carries a third of it -- a 3 x 3 district piece took 70 ms
// of CPU natively and up to 145 ms in a browser, a slow frame at a time
// through the flight (2026-12-29).
const int SURFACE_CANVAS_PIECES = 5;
// A window rung's picture streamed in after a drag's release or the first
// zoom out (GroundStream): it waits this long for its relief tiles (a drag
// fetched them on its way), then builds on what there is; whole, it fades
// in over the backdrop in this long.
const double GROUND_STREAM_RELIEF_WAIT_S = 1.5;
const double GROUND_STREAM_FADE_S = 0.2;

} // namespace

// ---------------------------------------------------------------------------

void RenderManager::DrawSurveyView(const SiteSelectionController& ctl, const SurveyLayout& layout,
                                   Planet* planet, std::vector<Colony*>& colonies,
                                   const Colony* current)
{
    (void)planet;
    g_svBody = fontsLoaded ? &uiFont : nullptr;
    g_svBold = fontsLoaded ? &uiHeaderFont : nullptr;
    int w = GetScreenWidth();
    int h = GetScreenHeight();
    pendingHintRowY = -1;
    pendingHint = { nullptr, nullptr };
    surveyFrame++;

    if (ctl.FlightActive())
    {
        SurveyDrawFlight(ctl, colonies, current, w, h);
        return;
    }
    if (ctl.Level() == 0) SurveyDrawGlobeRung(ctl, layout, colonies, current, w, h);
    else                  SurveyDrawWindowRung(ctl, layout, colonies, current, w, h);
    SurveyDrawHintTooltip();
    SurveyDrawStrip(ctl, layout, w, h);
}

// ---------------------------------------------------------------------------
// Rung 0: the globe. The region under the pointer lights up and names
// itself; the card previews it; a click claims it.

void RenderManager::SurveyDrawGlobeRung(const SiteSelectionController& ctl,
                                        const SurveyLayout& layout,
                                        std::vector<Colony*>& colonies, const Colony* current,
                                        int w, int h)
{
    ClearBackground(SV_SPACE);
    if (dive.planned) ReleaseDive();
    if (groundStream.Active() || !backdropSkirt.empty()) ReleaseGroundStream();
    // What a flight left (out to here, or a claim that did not land) goes;
    // a district being built for where the pointer rests stays.
    if (landing.serial >= 0 && (landing.canvas.n > 0 || landing.toneAt >= 0.0))
    {
        ReleaseGlobeLanding();
        landing.serial = -1;
        landing.spanKm = 0.0f;
    }
    if (LunarGlobeReady())
    {
        UpdateGlobeDetail(w, h);
        PrepareGlobeLanding(ctl, w);
        LunarGlobeDetail detail;
        DrawLunarGlobe(w, h, CurrentGlobeDetail(w, h, &detail) ? &detail : nullptr);
    }
    else if (orbitalNearTexture.id != 0)
    {
        DrawTexture(orbitalNearTexture, (w - orbitalNearTexture.width) / 2,
                    (h - orbitalNearTexture.height) / 2, WHITE);
    }

    const SurveyLevelDef* ladder = GetSurveyLadder();
    const RegionIdentity& hoverId = ctl.Hover();
    Color tint = GetSiteArchetypeDescriptor(hoverId.archetype).tint;
    bool onGround = ctl.OnGround();
    Vector2 m = layout.pointer;

    GlobeFeatureOutlines(w, h, hoverId.featureIndex, tint);
    if (onGround)
    {
        // The cursor is what you are about to take, not a note about it.
        GlobeCursorBox(ctl.HoverLat(), ctl.HoverLon(), ladder[0].footprintKm, w, h, tint);
    }

    int hoverIndex = 0;
    SurveyDrawGlobeMarkers(colonies, current, m, w, h, &hoverIndex);

    // Header: the rung. (Where the globe is turned and how far it is zoomed
    // were a debug readout; the shell's ?debug=1 badge is the place for
    // those.)
    SvTextB("LUNAR ORBIT", 14, 12, 19, Color{ 232, 236, 245, 255 });
    SvText("Level 1 of 3 - which economy?", 14, 36, 14, Color{ 170, 180, 200, 255 });

    if (hoverIndex > 0)
    {
        HoverChip(m.x, m.y, TextFormat("COLONY %d", hoverIndex), "click to open it",
                  GOLD, w, h, nullptr);
    }
    else if (onGround)
    {
        Crosshair(m, tint);
        if (!layout.hintKey)
        {
            HoverChip(m.x, m.y, hoverId.name, hoverId.terrane, tint, w, h,
                      CoordText(ctl.HoverLat(), ctl.HoverLon()));
        }
    }
    if (onGround)
    {
        float psrKm = (std::fabs(ctl.HoverLat()) > 80.0) ? 4.0f : 999.0f;
        SurveyDrawRegionCard(ctl.Shown(), 0, layout.regionX, layout.regionY, layout.cardW,
                             layout.hintKey, psrKm);
    }
}

// ---------------------------------------------------------------------------
// Rungs 1 and 2: a window on the ground, the cursor the next rung's
// footprint (or, at the site, the base's own).

void RenderManager::SurveyDrawWindowRung(const SiteSelectionController& ctl,
                                         const SurveyLayout& layout,
                                         std::vector<Colony*>& colonies, const Colony* current,
                                         int w, int h)
{
    ClearBackground(BLACK);
    if (globeShown.target.id != 0 || globeBuilding.target.id != 0) ReleaseGlobeDetail();
    if (dive.flying) LandDive(ctl);
    if (landing.active) LandGlobeLanding(ctl);
    else if (landing.toneAt >= 0.0) ReleaseGlobeLanding();
    const SurveyCursor* c = ctl.Cursor();
    const SurveyViewport& vp = ctl.Viewport();
    const SurveyLevelDef* ladder = GetSurveyLadder();
    bool siteRung = ctl.AtSiteRung();
    bool haveVerdict = ctl.HaveVerdict();
    const PlacementVerdict& verdict = ctl.Verdict();

    if (ctl.Panning())
    {
        SurveyDrawPanBackdrop(ctl, w, h);
        // The ground the release will build: have its relief tiles on the
        // way while the hand is still moving (relief.h; free on the desktop).
        double vLat = 0.0, vLon = 0.0;
        ctl.ViewCentreLatLon(&vLat, &vLon);
        double span = WindowTextureSpanKm(c->windowSpanKm);
        if (SurfaceGroundInUse()) ReliefPrefetch(vLat, vLon, span * 1.5);
        else if (span >= RELIEF_MIN_SPAN_KM) ReliefPrefetch(vLat, vLon, span);
    }
    SurveyDrawGroundBackdrop(ctl, *c, vp, w, h);
    {
        // What SurveyDrawGround's picture covers, for the skirt round it:
        // while it streams in, only the rung's own window is there (if
        // that), and the skirt draws what it has but builds nothing.
        LunarPoint centre;
        float covered = 0.0f;
        GroundWanted(*c, ctl.ZoomK(), &centre, &covered);
        if (groundStreaming) covered = WindowTextureSpanKm(c->windowSpanKm);
        SurveyDrawSkirt(*c, vp, covered, w, h, !groundStreaming);
    }
    SurveyDrawGround(*c, vp, ctl.ZoomK(), w, h, 1.0f, true);
    PrepareDive(ctl, w, h);
    if (c->windowSpanKm >= 25.0) FeatureArcsInWindow(*c, vp, w, h, SurveyCursorRect(*c, vp));
    SurveyDrawWindowMarkers(*c, vp, colonies, current);

    Color tint = haveVerdict ? (verdict.allowed ? SV_GREEN : SV_RED) : SV_CURSOR;
    LadderCursor(*c, vp, tint);
    if (siteRung && !ctl.Founded())
    {
        const char* say = (haveVerdict && verdict.allowed)
            ? "Click to found the colony here"
            : "Refused - move to better ground";
        Rectangle cards[2] = {
            { (float)layout.regionX, (float)layout.regionY, (float)layout.cardW,
              (float)(layout.fullRegionCard ? SURVEY_REGION_CARD_H : 30) },
            { (float)layout.levelX, (float)layout.levelY, (float)layout.cardW,
              (float)SurveyLevelCardHeight(ctl.Level()) },
        };
        CursorCallout(SurveyCursorRect(*c, vp), say, tint, w, h, cards, 2);
    }

    // Header: the rung, its window, where it is.
    double lat = 0.0, lon = 0.0;
    SurveyCursorLatLon(*c, &lat, &lon);
    {
        const char* top = TextFormat("LEVEL %d  %s", ctl.Level() + 1, ladder[ctl.Level()].name);
        std::string sub = TextFormat("%.0f km window   -   cursor %.1f km   -   %s",
                                     c->windowSpanKm, c->footprintKm, CoordText(lat, lon));
        int tw = std::max(SvMeasure(top, 19, true), SvMeasure(sub.c_str(), 14));
        SvPlate(6.0f, 6.0f, (float)tw + 18.0f, 52.0f);
        SvTextB(top, 14, 10, 19, Color{ 232, 236, 245, 255 });
        SvText(sub.c_str(), 14, 34, 14, Color{ 180, 190, 210, 255 });
    }

    // Cards. The region is fixed from the claim; the level card is the
    // rung's own measured ground.
    const RegionIdentity& shown = ctl.Shown();
    float psrKm = (std::fabs(lat) > 80.0) ? 4.0f : 999.0f;
    int levelY = layout.levelY;
    if (layout.fullRegionCard)
    {
        SurveyDrawRegionCard(shown, ctl.Level(), layout.regionX, layout.regionY, layout.cardW,
                             layout.hintKey, psrKm);
    }
    else
    {
        // Narrow: the region reduced to its name and archetype -- claimed,
        // fixed, and no longer the question being asked.
        int sh = 30;
        const SiteArchetypeDescriptor& arch = GetSiteArchetypeDescriptor(shown.archetype);
        DrawRectangle(layout.regionX, layout.regionY, layout.cardW, sh, SV_CARD_BG);
        DrawRectangleLinesEx(Rectangle{ (float)layout.regionX, (float)layout.regionY,
                                        (float)layout.cardW, (float)sh }, 1.0f, SV_LINE);
        std::string n = Clean(shown.name);
        SvText(n.c_str(), layout.regionX + 10, layout.regionY + 8, 15, WHITE);
        int aw = SvMeasure(arch.name, 12) + 12;
        DrawRectangleLinesEx(Rectangle{ (float)(layout.regionX + layout.cardW - aw - 8),
                                        (float)(layout.regionY + 5), (float)aw, 20.0f },
                             1.0f, arch.tint);
        SvText(arch.name, layout.regionX + layout.cardW - aw - 2, layout.regionY + 9, 12,
                 arch.tint);
    }
    SurveyDrawLevelCard(ctl.Level(), ctl.Ground(),
                        haveVerdict ? &ctl.Buildability() : nullptr,
                        haveVerdict ? &verdict : nullptr,
                        layout.levelX, levelY, layout.cardW);
}

// The rung's ground: the window's chain texture, widened past the rung's
// span to cover the screen, drawn through the controller's viewport so
// zoom and camera come for free. Zoomed out past the window, the picture
// is the same cache's 1/zoomMin window.
void RenderManager::GroundWanted(const SurveyCursor& cursor, float zoomK, LunarPoint* centre,
                                 float* texSpanKm) const
{
    double spanKm = cursor.windowSpanKm;
    if (zoomK < 1.0f - 1e-4f)
    {
        double zoomMin = SurveyZoomMin(cursor.level);
        if (zoomMin > 0.0 && zoomMin < 1.0) spanKm = cursor.windowSpanKm / zoomMin;
    }
    *texSpanKm = WindowTextureSpanKm(spanKm);
    centre->latDeg = cursor.windowLatDeg;
    centre->lonDeg = cursor.windowLonDeg;
}

void RenderManager::SurveyDrawGround(const SurveyCursor& cursor, const SurveyViewport& vp,
                                     float zoomK, int w, int h, float sx, bool stream)
{
    (void)h;
    LunarPoint centre;
    float texSpan = 0.0f;
    GroundWanted(cursor, zoomK, &centre, &texSpan);
    // Not built, and something on screen to build it under: a piece a
    // frame (StreamGround) while SurveyDrawGroundBackdrop shows what was.
    if (stream && groundStreaming && StreamGround(centre, texSpan, w)) return;
    EnsureTerrainAt(centre, texSpan);
    const Texture2D* tex = BoundTerrainWindow();
    if (!tex) return;
    bool widePending = (texSpan != WindowTextureSpanKm(cursor.windowSpanKm)) && BoundTerrainPending();

    // Just streamed in: it fades in over the backdrop, which then goes.
    float alpha = 1.0f;
    if (stream && groundStream.readyAt >= 0.0)
    {
        const bool same = std::fabs(groundStream.latDeg - centre.latDeg) < 1e-9
            && std::fabs(std::remainder(groundStream.lonDeg - centre.lonDeg, 360.0)) < 1e-9
            && groundStream.spanKm == texSpan;
        const double t = (GetTime() - groundStream.readyAt) / GROUND_STREAM_FADE_S;
        if (same && t < 1.0)
        {
            const double u = std::max(0.0, t);
            alpha = (float)(u * u * (3.0 - 2.0 * u));
        }
        else ReleaseGroundStream();
    }
    if (stream)
    {
        groundLat = centre.latDeg;
        groundLon = centre.lonDeg;
        groundSpanKm = texSpan;
        groundLevel = cursor.level;
    }

    float pxPerKm = vp.height / (float)cursor.windowSpanKm;
    float side = texSpan * pxPerKm;
    Vector2 vc = { vp.x + vp.width * 0.5f, vp.y + vp.height * 0.5f };
    Rectangle src = { 0, 0, (float)tex->width, (float)tex->height };
    Rectangle dst = { vc.x - side * sx * 0.5f, vc.y - side * 0.5f, side * sx, side };
    DrawTexturePro(*tex, src, dst, Vector2{ 0, 0 }, 0.0f, Fade(WHITE, alpha));

    // Zoomed out before the wider window's relief tiles are in, it is the
    // 1.9 km model alone for a second or two: the rung's own window, built
    // already, covers the middle of it meanwhile.
    if (widePending)
    {
        float ownSpan = WindowTextureSpanKm(cursor.windowSpanKm);
        const Texture2D* own = CachedTerrainWindow(centre, ownSpan);
        if (own)
        {
            float ownSide = ownSpan * pxPerKm;
            Rectangle osrc = { 0, 0, (float)own->width, (float)own->height };
            Rectangle odst = { vc.x - ownSide * sx * 0.5f, vc.y - ownSide * 0.5f,
                               ownSide * sx, ownSide };
            DrawTexturePro(*own, osrc, odst, Vector2{ 0, 0 }, 0.0f, WHITE);
        }
    }
}

// ---------------------------------------------------------------------------
// The ground stream (rendermanager.h GroundStream).

namespace
{

// A rectangle of ground in one window's frame -- km east (x) and north (y)
// of its centre, in its projection -- where it lies on screen in another
// window's. Two such projections (plate carree, widened by the cosine of
// the centre's latitude, as the surface and the cursor both are) map onto
// each other by a rectangle: east-west by the ratio of the cosines, and
// shifted by the centres' difference.
Rectangle FrameRectOnScreen(double lat0, double lon0, double xa, double xb, double ya, double yb,
                            const SurveyCursor& to, Vector2 vc, float pxPerKm)
{
    const double c0 = std::max(0.2, std::cos(lat0 * DEG2RAD));
    const double c1 = std::max(0.2, std::cos(to.windowLatDeg * DEG2RAD));
    const double k = c1 / c0;
    const double dx = std::remainder(lon0 - to.windowLonDeg, 360.0) * MOON_KM_PER_DEG * c1;
    const double dy = (lat0 - to.windowLatDeg) * MOON_KM_PER_DEG;
    const double x0 = xa * k + dx, x1 = xb * k + dx, y0 = ya + dy, y1 = yb + dy;
    return Rectangle{ vc.x + (float)(x0 * pxPerKm), vc.y - (float)(y1 * pxPerKm),
                      (float)((x1 - x0) * pxPerKm), (float)((y1 - y0) * pxPerKm) };
}

}   // namespace

bool RenderManager::GroundBackdropAvailable(const SurveyCursor& cursor) const
{
    if (!backdropSkirt.empty()) return true;
    if (groundLevel != cursor.level || groundSpanKm <= 0.0f) return false;
    LunarPoint was;
    was.latDeg = groundLat;
    was.lonDeg = groundLon;
    return CachedTerrainWindow(was, groundSpanKm) != nullptr;
}

// First thing on a window rung, under everything: if the window moved, the
// skirt's pieces are kept as backdrop; if the rung's picture is not built
// and is to stream, the backdrop is drawn -- the globe, the window drawn
// before, the old skirt -- where it lies in the window's frame now.
void RenderManager::SurveyDrawGroundBackdrop(const SiteSelectionController& ctl,
                                             const SurveyCursor& cursor, const SurveyViewport& vp,
                                             int w, int h)
{
    groundStreaming = false;
    if (!DiveStreams())
    {
        if (groundStream.Active() || !backdropSkirt.empty()) ReleaseGroundStream();
        return;
    }
    // The window moved under the skirt: its pieces lie in the old frame,
    // which the backdrop draws exactly. An empty skirt (built nothing yet)
    // leaves the backdrop's as it was.
    if (!skirtPieces.empty() && skirtPieceKm > 0.0f
        && (cursor.windowLatDeg != skirtLat || cursor.windowLonDeg != skirtLon))
    {
        for (SkirtPiece& p : backdropSkirt)
            if (p.target.id != 0) UnloadRenderTexture(p.target);
        backdropSkirt = std::move(skirtPieces);
        skirtPieces.clear();
        backdropSkirtLat = skirtLat;
        backdropSkirtLon = skirtLon;
        backdropSkirtKm = skirtPieceKm;
        skirtPieceKm = 0.0f;
    }
    LunarPoint centre;
    float texSpan = 0.0f;
    GroundWanted(cursor, ctl.ZoomK(), &centre, &texSpan);
    const bool built = CachedTerrainWindow(centre, texSpan) != nullptr;
    const bool fading = groundStream.readyAt >= 0.0;
    if (built && !fading)
    {
        if (groundStream.Active() || !backdropSkirt.empty()) ReleaseGroundStream();
        return;
    }
    if (!built && !(groundStream.canvas.n > 0 || GroundBackdropAvailable(cursor))) return;
    groundStreaming = !built;

    const float pxPerKm = vp.height / (float)cursor.windowSpanKm;
    const Vector2 vc = { vp.x + vp.width * 0.5f, vp.y + vp.height * 0.5f };
    if (groundStreaming && !ctl.Panning()) SurveyDrawPanBackdrop(ctl, w, h);
    for (const SkirtPiece& p : backdropSkirt)
    {
        if (p.target.id == 0) continue;
        const double S = backdropSkirtKm;
        Rectangle dst = FrameRectOnScreen(backdropSkirtLat, backdropSkirtLon, p.i * S, (p.i + 1) * S,
                                          p.j * S, (p.j + 1) * S, cursor, vc, pxPerKm);
        Rectangle src = { 0, 0, (float)p.target.texture.width, (float)p.target.texture.height };
        DrawTexturePro(p.target.texture, src, dst, Vector2{ 0, 0 }, 0.0f, WHITE);
    }
    if (groundLevel == cursor.level && groundSpanKm > 0.0f)
    {
        LunarPoint was;
        was.latDeg = groundLat;
        was.lonDeg = groundLon;
        const bool wanted = std::fabs(groundLat - centre.latDeg) < 1e-9
            && std::fabs(std::remainder(groundLon - centre.lonDeg, 360.0)) < 1e-9
            && groundSpanKm == texSpan;
        const Texture2D* t = wanted ? nullptr : CachedTerrainWindow(was, groundSpanKm);
        if (t)
        {
            const double half = groundSpanKm * 0.5;
            Rectangle dst = FrameRectOnScreen(groundLat, groundLon, -half, half, -half, half,
                                              cursor, vc, pxPerKm);
            Rectangle src = { 0, 0, (float)t->width, (float)t->height };
            DrawTexturePro(*t, src, dst, Vector2{ 0, 0 }, 0.0f, WHITE);
        }
    }
}

// The rung's picture, a piece a frame: once its relief is in (a drag
// fetched it on the way) or after GROUND_STREAM_RELIEF_WAIT_S on what
// there is. True while it is building; false once it is in the cache (or
// cannot be built this way, and is built whole).
bool RenderManager::StreamGround(const LunarPoint& centre, float texSpanKm, int w)
{
    GroundStream& g = groundStream;
    const bool same = g.canvas.n > 0
        && std::fabs(g.latDeg - centre.latDeg) < 1e-9
        && std::fabs(std::remainder(g.lonDeg - centre.lonDeg, 360.0)) < 1e-9
        && g.spanKm == texSpanKm;
    if (!same)
    {
        FreeSurfaceCanvas(g.canvas);
        g = GroundStream{};
        g.latDeg = centre.latDeg;
        g.lonDeg = centre.lonDeg;
        g.spanKm = texSpanKm;
        g.startedAt = GetTime();
        StartSurfaceCanvas(g.canvas, centre.latDeg, centre.lonDeg, texSpanKm,
                           TerrainGpuWindowRes(w), SURFACE_CANVAS_PIECES, centre.latDeg);
    }
    SurfaceCanvas& cv = g.canvas;
    const double reliefKm = SurfaceCanvasReliefKm(cv);
    g.frames++;
    // Each piece reads its own relief (a piece of a wide window reads the
    // tiles a whole one would read a level coarser): the next few are
    // fetched, and the next waits for its own.
    bool settled = true;
    for (int k = cv.next; k < std::min(cv.next + 3, cv.n * cv.n); k++)
    {
        double lat = 0.0, lon = 0.0;
        const double pieceKm = SurfaceCanvasPiece(cv, k, &lat, &lon);
        ReliefPrefetch(lat, lon, pieceKm * 1.5, cv.scaleLatDeg);
        if (k == cv.next) settled = ReliefWindowSettled(lat, lon, pieceKm * 1.5, cv.scaleLatDeg);
    }
    if (pieceFrame != surveyFrame
        && (settled || GetTime() - g.startedAt >= GROUND_STREAM_RELIEF_WAIT_S))
    {
        if (!StepSurfaceCanvas(cv))
        {
            TraceLog(LOG_WARNING, "TERRAIN: the window's stream did not build; built whole");
            FreeSurfaceCanvas(cv);
            g = GroundStream{};
            return false;
        }
        pieceFrame = surveyFrame;
    }
    if (!cv.Ready()) return true;
    AdoptTerrainWindow(centre, texSpanKm, cv.target, cv.reliefPending, cv.buildMs, reliefKm);
    TraceLog(LOG_INFO, "TERRAIN: the window streamed in %d pieces over %d frames, %.2f s; "
             "%.0f ms of work, longest piece %.0f ms%s", cv.n * cv.n, g.frames,
             GetTime() - g.startedAt, cv.buildMs, cv.longestMs,
             cv.reliefPending ? ", relief to come" : "");
    cv.target = RenderTexture2D{};
    FreeSurfaceCanvas(cv);
    g.readyAt = GetTime();
    return false;
}

void RenderManager::ReleaseGroundStream()
{
    FreeSurfaceCanvas(groundStream.canvas);
    groundStream = GroundStream{};
    for (SkirtPiece& p : backdropSkirt)
        if (p.target.id != 0) UnloadRenderTexture(p.target);
    backdropSkirt.clear();
    backdropSkirtKm = 0.0f;
}

// The skirt (rendermanager.h). The window's picture is exactly the screen
// wide, so any drag -- and the edge of a zoomed-out one -- runs off it; the
// pieces round it are the same surface, framed in the window's projection
// (scaleLatDeg) so they meet it and each other edge to edge. A piece the
// screen needs is built at once, on whatever relief has arrived, and again
// when the rest is in; the ring beyond waits for its relief, so a piece is
// built once, and for the dive the pointer rests over, which comes first.
// A piece is a quarter of the picture's side: half was 170 km at the
// district, 85-190 ms a piece in a browser, a slow frame every tenth of a
// second for seconds after each landing (2026-12-29).
const int SKIRT_MAX_PIECES = 64;

void RenderManager::ReleaseSkirt()
{
    for (SkirtPiece& p : skirtPieces)
        if (p.target.id != 0) UnloadRenderTexture(p.target);
    skirtPieces.clear();
    skirtPieceKm = 0.0f;
}

void RenderManager::SurveyDrawSkirt(const SurveyCursor& cursor, const SurveyViewport& vp,
                                    float coveredKm, int w, int h, bool build)
{
    if (!SurfaceGroundInUse() || !TerrainChainOnGpu() || cursor.windowSpanKm <= 0.0)
        return;
    const float pieceKm = WindowTextureSpanKm(cursor.windowSpanKm) * 0.25f;
    if (cursor.windowLatDeg != skirtLat || cursor.windowLonDeg != skirtLon
        || pieceKm != skirtPieceKm)
    {
        ReleaseSkirt();
        skirtLat = cursor.windowLatDeg;
        skirtLon = cursor.windowLonDeg;
        skirtPieceKm = pieceKm;
    }
    const double S = pieceKm;
    const float pxPerKm = vp.height / (float)cursor.windowSpanKm;
    const Vector2 vc = { vp.x + vp.width * 0.5f, vp.y + vp.height * 0.5f };
    // The screen, in the window's km (x east, y north).
    double xMin = -vc.x / pxPerKm, xMax = (w - vc.x) / pxPerKm;
    double yMin = (vc.y - h) / pxPerKm, yMax = vc.y / pxPerKm;
    int i0 = (int)std::floor(xMin / S), i1 = (int)std::floor(xMax / S);
    int j0 = (int)std::floor(yMin / S), j1 = (int)std::floor(yMax / S);
    const double half = coveredKm * 0.5 + 1e-3;
    auto covered = [&](int i, int j) {
        return i * S >= -half && (i + 1) * S <= half && j * S >= -half && (j + 1) * S <= half;
    };
    auto find = [&](int i, int j) -> SkirtPiece* {
        for (SkirtPiece& p : skirtPieces) if (p.i == i && p.j == j) return &p;
        return nullptr;
    };
    auto centre = [&](int i, int j, double* lat, double* lon) {
        SurveyCursor at = cursor;
        at.offsetXKm = (i + 0.5) * S;
        at.offsetYKm = (j + 0.5) * S;
        SurveyCursorLatLon(at, lat, lon);
        return std::fabs(*lat) < 84.0;
    };
    const double extentKm = S * 1.5;      // what GenerateSurfaceWindowGPU reads
    const double now = GetTime();

    // Draw what is there; pick the nearest piece that is missing, or stale.
    int wantI = 0, wantJ = 0;
    double wantD = 1e30;
    bool want = false;
    for (int j = j0; j <= j1; j++)
    {
        for (int i = i0; i <= i1; i++)
        {
            if (covered(i, j)) continue;
            double lat = 0.0, lon = 0.0;
            if (!centre(i, j, &lat, &lon)) continue;
            double d = std::hypot((i + 0.5) * S - (xMin + xMax) * 0.5,
                                  (j + 0.5) * S - (yMin + yMax) * 0.5);
            SkirtPiece* p = find(i, j);
            if (p)
            {
                p->lastUsed = now;
                float side = (float)S * pxPerKm;
                Rectangle src = { 0, 0, (float)p->target.texture.width,
                                  (float)p->target.texture.height };
                Rectangle dst = { vc.x + (float)(i * S) * pxPerKm,
                                  vc.y - (float)((j + 1) * S) * pxPerKm, side, side };
                DrawTexturePro(p->target.texture, src, dst, Vector2{ 0, 0 }, 0.0f, WHITE);
                if (!p->reliefPending) continue;
                if (!ReliefWindowSettled(lat, lon, extentKm, skirtLat)) continue;
                if (!ReliefWindowCovered(lat, lon, extentKm, skirtLat))
                {
                    p->reliefPending = false;
                    continue;
                }
            }
            if (d < wantD) { wantD = d; wantI = i; wantJ = j; want = true; }
        }
    }
    // Nothing on screen wanting: the ring a piece beyond it, once its
    // relief is in and the window's own picture is built, a few a second.
    LunarPoint here;
    here.latDeg = cursor.windowLatDeg;
    here.lonDeg = cursor.windowLonDeg;
    bool diveBuilding = false;
    if (dive.planned)
        for (const DivePicture& dp : dive.pictures)
            if (!dp.canvas.Ready()) diveBuilding = true;
    if (!want && !diveBuilding && now - skirtLastBuild > 0.1
        && CachedTerrainWindow(here, WindowTextureSpanKm(cursor.windowSpanKm)))
    {
        for (int j = j0 - 1; j <= j1 + 1; j++)
        {
            for (int i = i0 - 1; i <= i1 + 1; i++)
            {
                if (covered(i, j) || find(i, j)) continue;
                double lat = 0.0, lon = 0.0;
                if (!centre(i, j, &lat, &lon)) continue;
                ReliefPrefetch(lat, lon, extentKm, skirtLat);
                if (!ReliefWindowSettled(lat, lon, extentKm, skirtLat)) continue;
                double d = std::hypot((i + 0.5) * S - (xMin + xMax) * 0.5,
                                      (j + 0.5) * S - (yMin + yMax) * 0.5);
                if (d < wantD) { wantD = d; wantI = i; wantJ = j; want = true; }
            }
        }
    }
    if (!want || !build) return;

    double lat = 0.0, lon = 0.0;
    centre(wantI, wantJ, &lat, &lon);
    int res = std::max(64, (TerrainGpuWindowRes(GetScreenWidth()) * 3 / 16) & ~7);
    TerrainGpuChain chain;
    bool relief = false;
    if (!GenerateSurfaceWindowGPU(lat, lon, S, res, &chain, &relief, skirtLat)) return;
    skirtLastBuild = GetTime();
    pieceFrame = surveyFrame;
    SkirtPiece* p = find(wantI, wantJ);
    if (!p)
    {
        // At most SKIRT_MAX_PIECES: the least recently drawn goes.
        if ((int)skirtPieces.size() >= SKIRT_MAX_PIECES)
        {
            auto old = std::min_element(skirtPieces.begin(), skirtPieces.end(),
                [](const SkirtPiece& a, const SkirtPiece& b) { return a.lastUsed < b.lastUsed; });
            if (old->target.id != 0) UnloadRenderTexture(old->target);
            skirtPieces.erase(old);
        }
        skirtPieces.push_back(SkirtPiece{});
        p = &skirtPieces.back();
        p->i = wantI;
        p->j = wantJ;
    }
    else if (p->target.id != 0)
    {
        UnloadRenderTexture(p->target);
    }
    p->target = chain.color[0];
    p->lastUsed = now;
    p->reliefPending = !ReliefWindowSettled(lat, lon, extentKm, skirtLat);
}

// ---------------------------------------------------------------------------
// The globe's deep zoom (rendermanager.h GlobeDetail).
//
// Below about two screen pixels to a texel the globe has nothing left to
// show but the mosaic magnified. The ground the district would draw for
// the same view has: it is a function of place, so once the globe stops,
// the view is built, and the globe draws it where it lies -- by latitude
// and longitude, through the window's own projection, so a drag or a
// zoom carries it with the globe until the next stop builds again. It is
// built in pieces, one a frame, so the stop never freezes, and shown when
// it is whole.

namespace
{

const double GLOBE_DETAIL_SETTLE_S = 0.35;      // still this long before a build
const double GLOBE_DETAIL_FADE_S = 0.3;
const double GLOBE_DETAIL_RELIEF_WAIT_S = 1.5;  // pieces wait this long for tiles
const double GLOBE_DETAIL_MAX_LAT = 72.0;       // the windows' projection gives out
bool g_globeDetailFailed = false;               // the surface would not build: stop asking

double SmoothStep(double a, double b, double x)
{
    double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// km a screen pixel spans at the middle of the disc (OrbitalDiscRadiusPx's
// formula on this camera).
double GlobeKmPerPx(double zoom, int w, int h)
{
    return 1737.4 / (std::min(w, h) * 0.46 * std::max(zoom, 1e-6));
}

// How much of the deep zoom's ground the view wants: none while each
// mosaic texel still covers 1.3 screen pixels or fewer, all of it from two.
double GlobeDetailWanted(double kmPerPx)
{
    return SmoothStep(1.3, 2.0, LunarGlobeTexelKm() / kmPerPx);
}

// (east, north) km of a place from a picture's centre, in its projection.
void GlobeDetailOffset(double centreLat, double centreLon, double latDeg, double lonDeg,
                       double* eastKm, double* northKm)
{
    double dLon = std::remainder(lonDeg - centreLon, 360.0);
    *eastKm = dLon * MOON_KM_PER_DEG * std::cos(centreLat * DEG2RAD);
    *northKm = (latDeg - centreLat) * MOON_KM_PER_DEG;
}

// The one surface only. The district's default style was tried here too,
// built in one go: at this scale (half a kilometre a pixel, over 800 km)
// its regolith turns to a stipple and the photograph's rilles wash out --
// worse than the mosaic it would replace, supersampled or not, regolith
// or not (2026-12-18).
bool GlobeDetailGround()
{
    return !g_globeDetailFailed && SurfaceGroundInUse() && TerrainChainOnGpu();
}

} // namespace

void RenderManager::FreeGlobeDetail(GlobeDetail& d)
{
    if (d.target.id != 0) UnloadRenderTexture(d.target);
    if (d.low.id != 0) UnloadRenderTexture(d.low);
    if (d.photoLow.id != 0) UnloadTexture(d.photoLow);
    d = GlobeDetail{};
}

void RenderManager::ReleaseGlobeDetail()
{
    FreeGlobeDetail(globeShown);
    FreeGlobeDetail(globeBuilding);
}

// The surface is its own exposure and a warm grey; the globe is the
// photograph, neutral and about a fifth brighter (0.78..0.89 the
// photograph's light over one view, 2026-12-18). So the globe draws the
// picture's light times the photograph's over the picture's, each
// averaged over the same cells: at the cells' size and above the tone is
// the photograph's, and only the detail below it the surface's. The
// canvas is averaged by halving, which is exact -- a bilinear tap half
// way between four texels -- where a mipmap would need a power of two
// (raylib's ES2 build on WebGL2 makes none for any other size).
void RenderManager::MatchGlobeDetail(GlobeDetail& d)
{
    ToneMatch(d.target.texture, d.latDeg, d.lonDeg, d.widthKm, d.heightKm, &d.low, &d.photoLow);
}

bool RenderManager::ToneMatch(Texture2D picture, double latDeg, double lonDeg,
                              double widthKm, double heightKm,
                              RenderTexture2D* lowOut, Texture2D* photoLowOut)
{
    const int HALVINGS = 5;                  // cells of 32 texels: ~16 km at x8
    const int cw = picture.width >> HALVINGS, ch = picture.height >> HALVINGS;
    if (cw < 1 || ch < 1 || picture.id == 0) return false;
    Texture2D src = picture;
    RenderTexture2D owned = {};
    for (int k = 0; k < HALVINGS; k++)
    {
        const int hw = src.width / 2, hh = src.height / 2;
        RenderTexture2D half = LoadRenderTexture(hw, hh);
        if (half.id == 0) break;
        SetTextureFilter(src, TEXTURE_FILTER_BILINEAR);
        BeginTextureMode(half);
        ClearBackground(BLANK);
        DrawTexturePro(src, Rectangle{ 0, 0, (float)src.width, -(float)src.height },
                       Rectangle{ 0, 0, (float)hw, (float)hh }, Vector2{ 0, 0 }, 0.0f, WHITE);
        EndTextureMode();
        if (owned.id != 0) UnloadRenderTexture(owned);
        owned = half;
        src = half.texture;
    }
    if (owned.id == 0 || src.width != cw || src.height != ch)
    {
        if (owned.id != 0) UnloadRenderTexture(owned);
        return false;
    }
    SetTextureFilter(owned.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(owned.texture, TEXTURE_WRAP_CLAMP);

    // The mosaic over the same cells, from the decode the globe's own
    // texture is: 8x8 bilinear taps a cell, row 0 the north, as the
    // halved canvas's first row is.
    const unsigned char* wac = nullptr;
    int ww = 0, wh = 0;
    if (!TerrainWacGrey(&wac, &ww, &wh) || !wac)
    {
        UnloadRenderTexture(owned);
        return false;
    }
    const double cosLat = std::max(0.05, std::cos(latDeg * DEG2RAD));
    auto at = [&](int x, int y)
    {
        x = ((x % ww) + ww) % ww;
        y = std::clamp(y, 0, wh - 1);
        return (double)wac[(size_t)y * ww + x];
    };
    Image img = GenImageColor(cw, ch, BLACK);
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_GRAYSCALE);
    unsigned char* out = (unsigned char*)img.data;
    const int TAPS = 8;
    for (int r = 0; r < ch; r++)
    {
        for (int c = 0; c < cw; c++)
        {
            double sum = 0.0;
            for (int ty = 0; ty < TAPS; ty++)
            {
                const double v = (r + (ty + 0.5) / TAPS) / ch;
                const double lat = latDeg + (0.5 - v) * heightKm / MOON_KM_PER_DEG;
                const double fy = (90.0 - lat) / 180.0 * wh - 0.5;
                const int y0 = (int)std::floor(fy);
                const double sy = fy - y0;
                for (int tx = 0; tx < TAPS; tx++)
                {
                    const double u = (c + (tx + 0.5) / TAPS) / cw;
                    const double lon = lonDeg + (u - 0.5) * widthKm / (MOON_KM_PER_DEG * cosLat);
                    const double fx = (lon + 180.0) / 360.0 * ww - 0.5;
                    const int x0 = (int)std::floor(fx);
                    const double sx = fx - x0;
                    sum += (at(x0, y0) * (1.0 - sx) + at(x0 + 1, y0) * sx) * (1.0 - sy)
                         + (at(x0, y0 + 1) * (1.0 - sx) + at(x0 + 1, y0 + 1) * sx) * sy;
                }
            }
            out[(size_t)r * cw + c] = (unsigned char)std::clamp(std::lround(sum / (TAPS * TAPS)), 0L, 255L);
        }
    }
    *photoLowOut = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureFilter(*photoLowOut, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(*photoLowOut, TEXTURE_WRAP_CLAMP);
    *lowOut = owned;
    return true;
}

// Watch the globe; once it has been still for a moment at a zoom past the
// mosaic, and what is shown does not already serve the view, build it.
void RenderManager::UpdateGlobeDetail(int w, int h)
{
    if (!GlobeDetailGround()) return;
    const OrbitalCamera cam = GetOrbitalCamera();
    const double now = GetTime();
    const bool moved = std::fabs(cam.subLatDeg - globeSeenLat) > 1e-7
                    || std::fabs(std::remainder(cam.subLonDeg - globeSeenLon, 360.0)) > 1e-7
                    || std::fabs(cam.zoom - globeSeenZoom) > 1e-7 * cam.zoom;
    if (moved)
    {
        globeSeenLat = cam.subLatDeg;
        globeSeenLon = cam.subLonDeg;
        globeSeenZoom = cam.zoom;
        globeStillSince = now;
        // A build under way is for a view that is gone.
        if (globeBuilding.target.id != 0 && !globeDetailImmediate) FreeGlobeDetail(globeBuilding);
    }
    const double kmPerPx = GlobeKmPerPx(cam.zoom, w, h);
    if (GlobeDetailWanted(kmPerPx) <= 0.0) return;

    if (globeBuilding.target.id != 0)
    {
        StepGlobeDetail();
        return;
    }
    if (!globeDetailImmediate && now - globeStillSince < GLOBE_DETAIL_SETTLE_S) return;
    const double wKm = w * kmPerPx, hKm = h * kmPerPx;
    if (std::fabs(cam.subLatDeg) + hKm * 0.5 / MOON_KM_PER_DEG > GLOBE_DETAIL_MAX_LAT) return;

    // Already built for this view -- covering the screen, at about its
    // resolution -- unless it was built before its relief was in.
    const GlobeDetail& d = globeShown;
    if (d.target.id != 0)
    {
        double east = 0.0, north = 0.0;
        GlobeDetailOffset(d.latDeg, d.lonDeg, cam.subLatDeg, cam.subLonDeg, &east, &north);
        // Against the scale it was built for: its texels can be coarser
        // than the screen's pixels, where the GPU builds less than a
        // screen's width.
        const double ratio = kmPerPx / d.kmPerPx;
        const bool serves = ratio > 0.8 && ratio < 1.6
                         && std::fabs(east) + wKm * 0.5 <= d.widthKm * 0.5 * 1.01
                         && std::fabs(north) + hKm * 0.5 <= d.heightKm * 0.5 * 1.01;
        if (serves)
        {
            if (!d.reliefPending) return;
            double extent = std::max(d.widthKm, d.heightKm) + d.pieceKm * 0.5;
            if (!ReliefWindowSettled(d.latDeg, d.lonDeg, extent, d.latDeg)) return;
            globeShown.reliefPending = false;
            if (!ReliefWindowCovered(d.latDeg, d.lonDeg, extent, d.latDeg)) return;
            // Its tiles are in: the same view again, on them.
            StartGlobeDetail(d.latDeg, d.lonDeg, d.kmPerPx, w, h);
            return;
        }
    }
    StartGlobeDetail(cam.subLatDeg, cam.subLonDeg, kmPerPx, w, h);
}

void RenderManager::StartGlobeDetail(double latDeg, double lonDeg, double kmPerPx, int w, int h)
{
    FreeGlobeDetail(globeBuilding);
    GlobeDetail d;
    d.latDeg = latDeg;
    d.lonDeg = lonDeg;
    d.kmPerPx = kmPerPx;
    d.startedAt = GetTime();
    const int res = TerrainGpuWindowRes(w);
    const double wKm = w * kmPerPx, hKm = h * kmPerPx;
    // Square pieces about a third of the screen's short side, sized to
    // tile it with as little overhang as that allows (15 on a landscape
    // screen), in one projection -- the view centre's -- into a canvas
    // shown when it is whole.
    const double third = std::min(wKm, hKm) / 3.0;
    d.pieceKm = std::max(wKm / std::max(1, (int)(wKm / third)),
                         hKm / std::max(1, (int)(hKm / third)));
    d.cols = std::max(1, (int)std::ceil(wKm / d.pieceKm - 1e-6));
    d.rows = std::max(1, (int)std::ceil(hKm / d.pieceKm - 1e-6));
    d.widthKm = d.cols * d.pieceKm;
    d.heightKm = d.rows * d.pieceKm;
    // A multiple of 32, so the canvas halves exactly (MatchGlobeDetail).
    d.pieceRes = std::max(64, (int)std::lround(res * d.pieceKm / wKm / 32.0) * 32);
    d.kmPerTexel = d.pieceKm / d.pieceRes;
    d.target = LoadRenderTexture(d.cols * d.pieceRes, d.rows * d.pieceRes);
    if (d.target.id == 0) return;
    SetTextureFilter(d.target.texture, TEXTURE_FILTER_BILINEAR);
    BeginTextureMode(d.target);
    ClearBackground(BLANK);
    EndTextureMode();
    for (int j = 0; j < d.rows; j++)
    {
        for (int i = 0; i < d.cols; i++)
        {
            double east = (i + 0.5) * d.pieceKm - d.widthKm * 0.5;
            double north = d.heightKm * 0.5 - (j + 0.5) * d.pieceKm;
            ReliefPrefetch(latDeg + north / MOON_KM_PER_DEG,
                           lonDeg + east / (MOON_KM_PER_DEG * std::cos(latDeg * DEG2RAD)),
                           d.pieceKm * 1.5, latDeg);
        }
    }
    globeBuilding = d;
    StepGlobeDetail();
}

// The one surface's next piece (all of them, when immediate). A piece
// waits a moment for its relief tiles, then is built on what is there.
void RenderManager::StepGlobeDetail()
{
    GlobeDetail& d = globeBuilding;
    if (d.target.id == 0) return;
    const int total = d.cols * d.rows;
    const double cosLat = std::cos(d.latDeg * DEG2RAD);
    while (d.next < total)
    {
        const int i = d.next % d.cols, j = d.next / d.cols;      // j = 0 the north row
        const double east = (i + 0.5) * d.pieceKm - d.widthKm * 0.5;
        const double north = d.heightKm * 0.5 - (j + 0.5) * d.pieceKm;
        const double lat = d.latDeg + north / MOON_KM_PER_DEG;
        const double lon = d.lonDeg + east / (MOON_KM_PER_DEG * cosLat);
        const double extent = d.pieceKm * 1.5;      // what GenerateSurfaceWindowGPU reads
        const bool settled = ReliefWindowSettled(lat, lon, extent, d.latDeg);
        if (!settled && !globeDetailImmediate
            && GetTime() - d.startedAt < GLOBE_DETAIL_RELIEF_WAIT_S)
            return;
        const double t0 = GetTime();
        TerrainGpuChain chain;
        bool relief = false;
        if (!GenerateSurfaceWindowGPU(lat, lon, d.pieceKm, d.pieceRes, &chain, &relief, d.latDeg))
        {
            TraceLog(LOG_WARNING, "TERRAIN: globe deep zoom: the surface did not build; none from now on");
            g_globeDetailFailed = true;
            FreeGlobeDetail(d);
            return;
        }
        if (!settled) d.reliefPending = true;
        // Into the canvas with north at v = 0, as the window chains draw:
        // a render texture's first row is the bottom of what was drawn
        // into it, so the north row goes at the bottom, the piece flipped.
        const Texture2D& t = chain.color[0].texture;
        BeginTextureMode(d.target);
        DrawTexturePro(t, Rectangle{ 0, 0, (float)t.width, -(float)t.height },
                       Rectangle{ (float)(i * d.pieceRes), (float)((d.rows - 1 - j) * d.pieceRes),
                                  (float)d.pieceRes, (float)d.pieceRes },
                       Vector2{ 0, 0 }, 0.0f, WHITE);
        EndTextureMode();
        UnloadTerrainGpuChain(&chain);
        const double ms = (GetTime() - t0) * 1000.0;
        d.buildMs += ms;
        d.longestMs = std::max(d.longestMs, ms);
        d.next++;
        pieceFrame = surveyFrame;
        if (!globeDetailImmediate) break;
    }
    if (d.next < total) return;

    const double tm = GetTime();
    MatchGlobeDetail(d);
    const double matchMs = (GetTime() - tm) * 1000.0;
    d.readyAt = GetTime();
    // Taking over from a picture already in view, it swaps in: fading
    // from nothing would show the mosaic for a moment between the two.
    if (globeShown.target.id != 0 && globeShown.readyAt >= 0.0)
        d.readyAt -= GLOBE_DETAIL_FADE_S;
    TraceLog(LOG_INFO, "TERRAIN: globe deep zoom, %.0f x %.0f km, one surface in %d pieces "
             "of %d px, %.0f ms over %.2f s, longest piece %.0f ms, tone %s in %.0f ms%s",
             d.widthKm, d.heightKm, total, d.pieceRes, d.buildMs, GetTime() - d.startedAt,
             d.longestMs, d.low.id != 0 ? "matched" : "NOT matched", matchMs,
             d.reliefPending ? ", relief to come" : "");
    FreeGlobeDetail(globeShown);
    globeShown = d;
    globeBuilding = GlobeDetail{};
}

// What to lay into the globe this frame: the shown picture, as much of it
// as the zoom wants, faded in after it arrives and out again when the view
// is zoomed so far out past it that it would alias.
bool RenderManager::CurrentGlobeDetail(int w, int h, LunarGlobeDetail* out)
{
    const GlobeDetail& d = globeShown;
    if (d.target.id == 0 || d.readyAt < 0.0) return false;
    const OrbitalCamera cam = GetOrbitalCamera();
    const double kmPerPx = GlobeKmPerPx(cam.zoom, w, h);
    const double fade = globeDetailImmediate ? 1.0
                      : std::clamp((GetTime() - d.readyAt) / GLOBE_DETAIL_FADE_S, 0.0, 1.0);
    const double fine = 1.0 - SmoothStep(1.6, 2.6, kmPerPx / d.kmPerTexel);
    const double mix = GlobeDetailWanted(kmPerPx) * fade * fine;
    if (mix <= 0.0) return false;
    out->texture = d.target.texture;
    out->low = d.low.texture;
    out->photoLow = d.photoLow;
    out->latDeg = d.latDeg;
    out->lonDeg = d.lonDeg;
    out->widthKm = d.widthKm;
    out->heightKm = d.heightKm;
    out->scaleLatDeg = d.latDeg;
    out->mix = (float)mix;
    return true;
}

// ---------------------------------------------------------------------------
// A picture of the one surface built in pieces (rendermanager.h
// SurfaceCanvas), and the dive that streams them (Dive).

namespace
{

bool g_diveFailed = false;              // the surface would not build: stop asking

// The landing window's east-west scale against the rung's own: windows are
// widened by the cosine of their own centre's latitude.
double DiveEastWestScale(const SurveyCursor& c)
{
    double lat = 0.0, lon = 0.0;
    SurveyCursorLatLon(c, &lat, &lon);
    return std::max(0.05, std::cos(c.windowLatDeg * DEG2RAD))
         / std::max(0.05, std::cos(lat * DEG2RAD));
}

// A texture drawn with its edge faded out over featherPx, so a sharper
// picture laid on a coarser one has no seam: nine quads, the outer ring's
// outer corners transparent. rlgl, so it needs no shader of its own.
void DrawTextureFeathered(const Texture2D& t, Rectangle dst, float featherPx, float alpha)
{
    if (alpha <= 0.0f || t.id == 0 || dst.width <= 0.0f || dst.height <= 0.0f) return;
    const float fx = std::clamp(featherPx, 0.0f, dst.width * 0.5f);
    const float fy = std::clamp(featherPx, 0.0f, dst.height * 0.5f);
    const float xs[4] = { dst.x, dst.x + fx, dst.x + dst.width - fx, dst.x + dst.width };
    const float ys[4] = { dst.y, dst.y + fy, dst.y + dst.height - fy, dst.y + dst.height };
    const float us[4] = { 0.0f, fx / dst.width, 1.0f - fx / dst.width, 1.0f };
    const float vs[4] = { 0.0f, fy / dst.height, 1.0f - fy / dst.height, 1.0f };
    const float edge[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
    auto vertex = [&](int i, int j) {
        rlColor4ub(255, 255, 255, (unsigned char)std::lround(255.0f * alpha * edge[i] * edge[j]));
        rlTexCoord2f(us[i], vs[j]);
        rlVertex2f(xs[i], ys[j]);
    };
    rlSetTexture(t.id);
    rlBegin(RL_QUADS);
    for (int j = 0; j < 3; j++)
    {
        for (int i = 0; i < 3; i++)
        {
            // raylib's own order: top-left, bottom-left, bottom-right, top-right.
            vertex(i, j);
            vertex(i, j + 1);
            vertex(i + 1, j + 1);
            vertex(i + 1, j);
        }
    }
    rlEnd();
    rlSetTexture(0);
}

} // namespace

void RenderManager::StartSurfaceCanvas(SurfaceCanvas& c, double latDeg, double lonDeg,
                                       double spanKm, int res, int n, double scaleLatDeg)
{
    FreeSurfaceCanvas(c);
    c.latDeg = latDeg;
    c.lonDeg = lonDeg;
    c.scaleLatDeg = scaleLatDeg;
    c.spanKm = spanKm;
    c.n = std::max(1, n);
    c.pieceRes = std::max(64, (res + 8 * c.n - 1) / (8 * c.n) * 8);
    ReliefPrefetch(latDeg, lonDeg, SurfaceCanvasReliefKm(c), scaleLatDeg);
}

// Each piece reads half as much again round itself (shadows, the edge's
// shading): the outer ones reach a quarter piece past the side.
double RenderManager::SurfaceCanvasReliefKm(const SurfaceCanvas& c)
{
    return c.spanKm * (1.0 + 0.5 / std::max(1, c.n));
}

double RenderManager::SurfaceCanvasPiece(const SurfaceCanvas& c, int k, double* latDeg,
                                         double* lonDeg)
{
    const int i = k % c.n, j = k / c.n;                 // j = 0 the north row
    const double pieceKm = c.spanKm / c.n;
    const double east = (i + 0.5) * pieceKm - c.spanKm * 0.5;
    const double north = c.spanKm * 0.5 - (j + 0.5) * pieceKm;
    *latDeg = c.latDeg + north / MOON_KM_PER_DEG;
    *lonDeg = c.lonDeg + east / (MOON_KM_PER_DEG
                                 * std::max(0.05, std::cos(c.scaleLatDeg * DEG2RAD)));
    return pieceKm;
}

// The next piece, into the canvas with north at v = 0 as the window chains
// draw (a render texture's first row is the bottom of what was drawn into
// it, so the north row goes at the bottom, the piece flipped).
bool RenderManager::StepSurfaceCanvas(SurfaceCanvas& c)
{
    if (c.Ready()) return true;
    if (c.target.id == 0)
    {
        c.target = LoadRenderTexture(c.n * c.pieceRes, c.n * c.pieceRes);
        if (c.target.id == 0) return false;
        SetTextureFilter(c.target.texture, TEXTURE_FILTER_BILINEAR);
        BeginTextureMode(c.target);
        ClearBackground(BLANK);
        EndTextureMode();
    }
    const int i = c.next % c.n, j = c.next / c.n;      // j = 0 the north row
    double lat = 0.0, lon = 0.0;
    const double pieceKm = SurfaceCanvasPiece(c, c.next, &lat, &lon);
    const double t0 = GetTime();
    if (!ReliefWindowSettled(lat, lon, pieceKm * 1.5, c.scaleLatDeg)) c.reliefPending = true;
    TerrainGpuChain chain;
    bool relief = false;
    if (!GenerateSurfaceWindowGPU(lat, lon, pieceKm, c.pieceRes, &chain, &relief, c.scaleLatDeg))
        return false;
    const Texture2D& t = chain.color[0].texture;
    BeginTextureMode(c.target);
    DrawTexturePro(t, Rectangle{ 0, 0, (float)t.width, -(float)t.height },
                   Rectangle{ (float)(i * c.pieceRes), (float)((c.n - 1 - j) * c.pieceRes),
                              (float)c.pieceRes, (float)c.pieceRes },
                   Vector2{ 0, 0 }, 0.0f, WHITE);
    EndTextureMode();
    UnloadTerrainGpuChain(&chain);
    const double ms = (GetTime() - t0) * 1000.0;
    c.buildMs += ms;
    c.longestMs = std::max(c.longestMs, ms);
    c.next++;
    if (c.Ready()) c.readyAt = GetTime();
    return true;
}

void RenderManager::FreeSurfaceCanvas(SurfaceCanvas& c)
{
    if (c.target.id != 0) UnloadRenderTexture(c.target);
    c = SurfaceCanvas{};
}

bool RenderManager::DiveStreams() const
{
    return !g_diveFailed && SurfaceGroundInUse() && TerrainChainOnGpu();
}

bool RenderManager::DiveMatches(const SurveyCursor& c, const SurveyDivePath& p) const
{
    const double e = 1e-3;
    return dive.planned
        && std::fabs(dive.windowLat - c.windowLatDeg) < 1e-9
        && std::fabs(dive.windowLon - c.windowLonDeg) < 1e-9
        && std::fabs(dive.path.z0 - p.z0) < 1e-4f && std::fabs(dive.path.z1 - p.z1) < 1e-4f
        && std::fabs(dive.path.fromXKm - p.fromXKm) < e && std::fabs(dive.path.fromYKm - p.fromYKm) < e
        && std::fabs(dive.path.targetXKm - p.targetXKm) < e
        && std::fabs(dive.path.targetYKm - p.targetYKm) < e;
}

// Plan a dive's pictures (none is built yet).
//
// The zoom climbs by octaves (x8 from the district to the site is three):
// at each octave's end the camera is somewhere on its path, and a picture
// a quarter wider than the screen there, at the screen's resolution, is
// the ground at that moment pixel for pixel. Built coarse to fine -- in
// the order the dive needs them -- and drawn once sharper than what is
// under them, each covers the screen as its octave ends, and the one
// before it the rim until then. The last is the site's own window, the
// one the rung would build on landing. About four site windows' work in
// all, against the one built whole as the dive began.
void RenderManager::PlanDive(const SurveyCursor& c, const SurveyDivePath& path, int w, int h)
{
    ReleaseDive();
    if (!DiveStreams() || c.footprintKm <= 0.0 || c.windowSpanKm <= 0.0) return;
    // The site is the cursor's cell: where a dive lands, and where the
    // flight back up starts from (its path's target is the view there,
    // which a zoom at the site may have moved off the cell's centre).
    double siteLat = 0.0, siteLon = 0.0;
    SurveyCursorLatLon(c, &siteLat, &siteLon);
    if (std::fabs(siteLat) > 84.0) return;
    dive.planned = true;
    dive.path = path;
    dive.windowLat = c.windowLatDeg;
    dive.windowLon = c.windowLonDeg;
    dive.siteLat = siteLat;
    dive.siteLon = siteLon;
    dive.siteXKm = c.offsetXKm;
    dive.siteYKm = c.offsetYKm;
    dive.siteSpanKm = WindowTextureSpanKm(c.footprintKm);
    dive.gx = DiveEastWestScale(c);
    dive.startedAt = GetTime();

    const float z0 = path.z0, z1 = path.z1;
    const int res = TerrainGpuWindowRes(w);
    const int octaves = (z1 > z0) ? std::max(1, (int)std::lround(std::log2(z1 / z0))) : 1;
    for (int k = 1; k < octaves; k++)
    {
        const double e = (double)k / octaves;
        const double zoom = z0 * std::pow(z1 / z0, e);
        double camX = 0.0, camY = 0.0;
        SurveyDiveCamAtZoom(path, (float)zoom, &camX, &camY);
        const double sx = 1.0 + (1.0 / dive.gx - 1.0) * e;
        const double pxPerKm = h * zoom / c.windowSpanKm;
        // The screen there, in the destination's km, a quarter again so
        // the feathered edge stays off it.
        const double wKm = w / (pxPerKm * sx * dive.gx), hKm = h / pxPerKm;
        const double span = 1.25 * std::max(wKm, hKm);
        const int pres = (int)std::min({ span * pxPerKm * std::max(1.0, sx * dive.gx),
                                         res * 1.25, 2048.0 });
        SurveyCursor at = c;
        at.offsetXKm = camX;
        at.offsetYKm = camY;
        double lat = 0.0, lon = 0.0;
        SurveyCursorLatLon(at, &lat, &lon);
        DivePicture p;
        p.xKm = camX;
        p.yKm = camY;
        p.zoom = (float)zoom;
        StartSurfaceCanvas(p.canvas, lat, lon, span, pres, SURFACE_CANVAS_PIECES, siteLat);
        dive.pictures.push_back(p);
    }
    LunarPoint site;
    site.latDeg = siteLat;
    site.lonDeg = siteLon;
    if (!CachedTerrainWindow(site, dive.siteSpanKm))
    {
        DivePicture p;
        p.xKm = dive.siteXKm;
        p.yKm = dive.siteYKm;
        p.zoom = (float)(c.windowSpanKm / c.footprintKm);
        p.destination = true;
        StartSurfaceCanvas(p.canvas, siteLat, siteLon, dive.siteSpanKm, res,
                           SURFACE_CANVAS_PIECES, siteLat);
        dive.pictures.push_back(p);
    }
}

// The next piece, coarse to fine -- fine to coarse flying back up. False
// when there is nothing left. In flight, a picture whose zoom the camera
// has passed is skipped: on a machine too slow to keep up, a dive's
// destination comes first; on the way up, one already fading out (its
// texels under 0.8 of a pixel) is not worth a piece.
bool RenderManager::StepDive(float zoomNow, bool ascending)
{
    const int count = (int)dive.pictures.size();
    for (int i = 0; i < count; i++)
    {
        DivePicture& p = dive.pictures[ascending ? count - 1 - i : i];
        if (p.canvas.Ready()) continue;
        if (ascending ? (p.zoom * 0.8f > zoomNow)
                      : (!p.destination && p.zoom <= zoomNow)) continue;
        if (!StepSurfaceCanvas(p.canvas))
        {
            TraceLog(LOG_WARNING, "TERRAIN: dive: the surface did not build; none from now on");
            g_diveFailed = true;
            ReleaseDive();
            return false;
        }
        pieceFrame = surveyFrame;
        return true;
    }
    return false;
}

// On a window rung: once the pointer has rested on a cell a moment, the
// dive a click there would fly is planned and built, a piece a frame,
// in the frames the skirt leaves free. A move to another cell, a zoom or
// a drag drops it.
void RenderManager::PrepareDive(const SiteSelectionController& ctl, int w, int h)
{
    const double DIVE_REST_S = 0.4;
    SurveyDivePath p;
    const SurveyCursor* c = ctl.Cursor();
    if (!DiveStreams() || !c || !ctl.NextDivePath(&p))
    {
        // A landed dive stays for the way back up while its site is the
        // rung on screen; a drag there moves the window and lets it go.
        const bool site = dive.kept && ctl.AtSiteRung() && c
            && std::fabs(c->windowLatDeg - dive.siteLat) < 0.01
            && std::fabs(std::remainder(c->windowLonDeg - dive.siteLon, 360.0)) < 0.01;
        if (dive.planned && !dive.flying && !site) ReleaseDive();
        diveRestLat = 999.0;
        return;
    }
    const double now = GetTime();
    const double e = 1e-3;
    const bool same = std::fabs(diveRestLat - c->windowLatDeg) < 1e-9
        && std::fabs(diveRestLon - c->windowLonDeg) < 1e-9
        && std::fabs(diveRestPath.z0 - p.z0) < 1e-4f
        && std::fabs(diveRestPath.fromXKm - p.fromXKm) < e && std::fabs(diveRestPath.fromYKm - p.fromYKm) < e
        && std::fabs(diveRestPath.targetXKm - p.targetXKm) < e
        && std::fabs(diveRestPath.targetYKm - p.targetYKm) < e;
    if (!same)
    {
        diveRestPath = p;
        diveRestLat = c->windowLatDeg;
        diveRestLon = c->windowLonDeg;
        diveRestSince = now;
        if (dive.planned && !DiveMatches(*c, p)) ReleaseDive();
        return;
    }
    if (now - diveRestSince < DIVE_REST_S) return;
    if (!DiveMatches(*c, p)) PlanDive(*c, p, w, h);
    if (dive.planned && pieceFrame != surveyFrame) StepDive();
}

// A dive under way: the one planned at rest if it is this one, else
// planned now; then a piece a frame.
void RenderManager::UpdateDive(const SiteSelectionController& ctl, int w, int h)
{
    const int kind = ctl.FlightKind();
    if (kind != 2 && kind != 3) return;
    if (ctl.FlightSerial() != dive.serial)
    {
        const SurveyCursor* c = ctl.Cursor();
        const SurveyDivePath p = ctl.FlightPath();
        // A dive's own pictures serve the way back up, and the way back
        // up's a second dive into the same cell, wherever they still cover
        // the screen along the path.
        if (c && !DiveMatches(*c, p) && !DiveCovers(*c, p, w, h)) PlanDive(*c, p, w, h);
        dive.serial = ctl.FlightSerial();
        dive.flying = dive.planned;
        dive.ascending = (kind == 3);
        dive.kept = false;
        dive.flightStartedAt = GetTime();
        dive.piecesBefore = 0;
        for (const DivePicture& q : dive.pictures) dive.piecesBefore += q.canvas.next;
    }
    if (dive.planned) StepDive(ctl.FlightZoomK(), dive.ascending);
}

// Whether the pictures planned already are good for this path too: over
// the same window and cell, each covering the screen where the path's
// camera is at its zoom, inside its feathered edge.
bool RenderManager::DiveCovers(const SurveyCursor& c, const SurveyDivePath& p, int w, int h) const
{
    if (!dive.planned || dive.pictures.empty()
        || std::fabs(dive.windowLat - c.windowLatDeg) > 1e-9
        || std::fabs(dive.windowLon - c.windowLonDeg) > 1e-9
        || std::fabs(dive.siteXKm - c.offsetXKm) > 1e-3
        || std::fabs(dive.siteYKm - c.offsetYKm) > 1e-3)
        return false;
    for (const DivePicture& q : dive.pictures)
    {
        if (q.destination) continue;
        if (q.zoom < p.z0 || q.zoom > p.z1) continue;      // off this path: not drawn on it
        double camX = 0.0, camY = 0.0;
        SurveyDiveCamAtZoom(p, q.zoom, &camX, &camY);
        const double e = SurveyDiveProgressAt(p, q.zoom);
        const double sx = 1.0 + (1.0 / dive.gx - 1.0) * e;
        const double pxPerKm = h * q.zoom / c.windowSpanKm;
        const double span = q.canvas.spanKm, edge = 0.06 * span;
        if (std::fabs(camX - q.xKm) + w * 0.5 / (pxPerKm * sx) > span * dive.gx * 0.5 - edge
            || std::fabs(camY - q.yKm) + h * 0.5 / pxPerKm > span * 0.5 - edge)
            return false;
    }
    return true;
}

// Each picture where it lies, fading in as its texels grow from half a
// screen pixel to 0.8 -- while the picture under it, an octave coarser,
// magnifies from one pixel towards two. The destination's feathered edge
// closes as it comes to fill the screen, so the last frame is the landing
// rung's own picture, drawn as the rung draws it.
void RenderManager::DrawDive(const SiteSelectionController& ctl, int w, int h,
                             float pxPerKm, float sx)
{
    // Not streamed (the chain's ground, or the surface failed): no
    // pictures, but the site's window, where the cache has it -- the one
    // just left, flying back up -- is still the sharpest ground there is.
    const bool streamed = dive.flying && dive.serial == ctl.FlightSerial()
                       && dive.siteSpanKm > 0.0f;
    const SurveyCursor* c = ctl.Cursor();
    double gx = dive.gx, siteX = dive.siteXKm, siteY = dive.siteYKm;
    LunarPoint site;
    site.latDeg = dive.siteLat;
    site.lonDeg = dive.siteLon;
    float siteSpanKm = dive.siteSpanKm;
    if (!streamed)
    {
        if (!c || c->footprintKm <= 0.0) return;
        SurveyCursorLatLon(*c, &site.latDeg, &site.lonDeg);
        gx = DiveEastWestScale(*c);
        siteX = c->offsetXKm;
        siteY = c->offsetYKm;
        siteSpanKm = WindowTextureSpanKm(c->footprintKm);
    }
    const double now = GetTime();
    const float e = ctl.FlightProgress();
    const double camX = ctl.FlightCamXKm(), camY = ctl.FlightCamYKm();
    auto draw = [&](const Texture2D& tex, double spanKm, double xKm, double yKm,
                    bool destination, double readyAt) {
        const double m = spanKm / tex.height * pxPerKm;     // its texel, in screen pixels
        const double fade = (readyAt < 0.0) ? 1.0
                          : std::clamp((now - readyAt) / DIVE_FADE_S, 0.0, 1.0);
        const float a = (float)(SmoothStep(0.5, 0.8, m) * fade);
        if (a <= 0.0f) return;
        const float pw = (float)(spanKm * gx * pxPerKm * sx);
        const float ph = (float)(spanKm * pxPerKm);
        const float cx = w * 0.5f + (float)((xKm - camX) * pxPerKm * sx);
        const float cy = h * 0.5f - (float)((yKm - camY) * pxPerKm);
        float feather = 0.06f * std::min(pw, ph);
        if (destination) feather *= (float)(1.0 - SmoothStep(0.75, 1.0, e));
        DrawTextureFeathered(tex, Rectangle{ cx - pw * 0.5f, cy - ph * 0.5f, pw, ph },
                             feather, a);
    };
    bool destination = false;
    if (streamed)
    {
        for (const DivePicture& p : dive.pictures)
        {
            if (!p.canvas.Ready()) continue;
            draw(p.canvas.target.texture, p.canvas.spanKm, p.xKm, p.yKm, p.destination,
                 p.canvas.readyAt);
            destination = destination || p.destination;
        }
    }
    if (!destination)
    {
        // The site seen before: its window is in the cache already.
        const Texture2D* tex = CachedTerrainWindow(site, siteSpanKm);
        if (tex) draw(*tex, siteSpanKm, siteX, siteY, true, -1.0);
    }
}

// Landed: the destination, finished now if the flight was too short for
// it, goes into the cache under the rung's own window, so the rung binds
// it this frame; the rest goes.
void RenderManager::LandDive(const SiteSelectionController& ctl)
{
    const SurveyCursor* c = ctl.Cursor();
    if (dive.ascending)
    {
        // Back on the rung the dive left, framed as it arrives: the
        // pictures are that dive's again, should the pointer rest on the
        // same cell.
        int pieces = 0;
        for (const DivePicture& p : dive.pictures) pieces += p.canvas.next;
        TraceLog(LOG_INFO, "TERRAIN: back up, %d pictures, %d pieces built in flight, "
                 "flight %.2f s", (int)dive.pictures.size(), pieces - dive.piecesBefore,
                 GetTime() - dive.flightStartedAt);
        dive.flying = false;
        dive.ascending = false;
        dive.path = SurveyDivePath{};
        if (c && c->footprintKm > 0.0)
        {
            dive.path.z1 = (float)(c->windowSpanKm / c->footprintKm);
            dive.path.targetXKm = dive.siteXKm;
            dive.path.targetYKm = dive.siteYKm;
        }
        return;
    }
    int pieces = 0, total = 0, count = 0;
    double ms = 0.0, longest = 0.0;
    for (DivePicture& p : dive.pictures)
    {
        pieces += p.canvas.next;
        total += p.canvas.n * p.canvas.n;
        ms += p.canvas.buildMs;
        longest = std::max(longest, p.canvas.longestMs);
        count++;
    }
    std::string landed = "the site's window was in the cache already";
    for (DivePicture& p : dive.pictures)
    {
        if (!p.destination) continue;
        const bool here = c && std::fabs(c->windowLatDeg - dive.siteLat) < 0.01
                       && std::fabs(std::remainder(c->windowLonDeg - dive.siteLon, 360.0)) < 0.01
                       && WindowTextureSpanKm(c->windowSpanKm) == dive.siteSpanKm;
        if (!here)
        {
            landed = "landed elsewhere";
            break;
        }
        const double t0 = GetTime();
        const int before = p.canvas.next;
        while (!p.canvas.Ready())
        {
            if (!StepSurfaceCanvas(p.canvas))
            {
                g_diveFailed = true;
                break;
            }
        }
        if (!p.canvas.Ready())
        {
            landed = "the surface failed";
            break;
        }
        landed = (p.canvas.next > before)
               ? std::string(TextFormat("%d pieces of the site finished on landing in %.0f ms",
                                        p.canvas.next - before, (GetTime() - t0) * 1000.0))
               : std::string("the site's own window built ahead of the landing");
        LunarPoint here2;
        here2.latDeg = c->windowLatDeg;
        here2.lonDeg = c->windowLonDeg;
        AdoptTerrainWindow(here2, dive.siteSpanKm, p.canvas.target, p.canvas.reliefPending,
                           p.canvas.buildMs, SurfaceCanvasReliefKm(p.canvas));
        p.canvas.target = RenderTexture2D{};
        break;
    }
    TraceLog(LOG_INFO, "TERRAIN: dive, %d pictures, %d pieces: %d before the click, %d in "
             "flight; %.0f ms of work, longest piece %.0f ms, flight %.2f s; %s", count, total,
             dive.piecesBefore, pieces - dive.piecesBefore, ms, longest,
             GetTime() - dive.flightStartedAt, landed.c_str());
    // The rest stay for the way back up; the destination is the cache's
    // now (or was never built, landing elsewhere).
    for (size_t i = 0; i < dive.pictures.size();)
    {
        if (dive.pictures[i].destination)
        {
            FreeSurfaceCanvas(dive.pictures[i].canvas);
            dive.pictures.erase(dive.pictures.begin() + i);
        }
        else i++;
    }
    dive.flying = false;
    dive.kept = !dive.pictures.empty();
    if (!dive.kept) ReleaseDive();
}

void RenderManager::ReleaseDive()
{
    for (DivePicture& p : dive.pictures) FreeSurfaceCanvas(p.canvas);
    dive.pictures.clear();
    dive.planned = false;
    dive.flying = false;
    dive.ascending = false;
    dive.kept = false;
}

// ---------------------------------------------------------------------------
// The flights between the globe and a district (rendermanager.h
// GlobeLanding): the district's own window, laid into the globe where it
// lies once its texels are half a screen pixel, opaque from 0.8 -- the
// last octave or so of the zoom. The surface is not the photograph's tone
// (it is lit by one sun, the photograph by many), so as the camera nears
// the district the picture goes from the photograph's tone to its own, and
// the globe round it goes the other way, the two meeting at the picture's
// edge at every step (lunar_globe.cpp, the tone pass). The edge feathers
// as it comes in and closes as the claim lands, so the last frame is the
// district's picture and the landing swaps nothing.

namespace
{
// The globe's zoom, as a fraction of the district's, over which the
// picture goes from the photograph's tone to its own: the last two octaves.
const double LANDING_TONE_FROM = 0.25;
} // namespace

// The tone of what is to be laid in, and the photograph's, once.
void RenderManager::LandingTone(GlobeLanding& l, Texture2D picture)
{
    if (l.toneAt >= 0.0) return;
    l.toneAt = GetTime();
    if (!ToneMatch(picture, l.latDeg, l.lonDeg, l.spanKm, l.spanKm,
                                  &l.low, &l.photoLow))
        TraceLog(LOG_WARNING, "TERRAIN: claim: no tone match; the picture keeps its own");
}

void RenderManager::UpdateGlobeLanding(const SiteSelectionController& ctl, int w, int h)
{
    const int kind = ctl.FlightKind();
    if (kind != 1 && kind != 4) return;
    if (ctl.FlightSerial() == landing.serial)
    {
        // A piece a frame, while the globe turns and zooms in -- once the
        // relief is in, if it comes in the first half of the flight (in a
        // browser it is fetched): built before it, the window would be
        // built again when it comes, whole, after the landing.
        SurfaceCanvas& cv = landing.canvas;
        const bool reliefWait = landing.active && !cv.Ready() && ctl.FlightT() < 0.5f
            && !ReliefWindowSettled(cv.latDeg, cv.lonDeg, SurfaceCanvasReliefKm(cv),
                                    cv.scaleLatDeg);
        if (reliefWait) return;
        if (landing.active && !landing.canvas.Ready() && !StepSurfaceCanvas(landing.canvas))
        {
            TraceLog(LOG_WARNING, "TERRAIN: claim: the surface did not build; none from now on");
            g_diveFailed = true;
            ReleaseGlobeLanding();
        }

        else if (landing.active && landing.canvas.Ready())
        {
            LandingTone(landing, landing.canvas.target.texture);
        }
        return;
    }
    SurveyCursor d;
    float zoomK = 1.0f;
    const bool district = ctl.FlightDistrict(&d, &zoomK);
    // The claim of the place the pointer rested on: its district is
    // already built, or partly, and the flight finishes it.
    if (district && kind == 1 && landing.serial < 0 && landing.active
        && landing.canvas.n > 0
        && std::fabs(landing.latDeg - d.windowLatDeg) < 1e-9
        && std::fabs(std::remainder(landing.lonDeg - d.windowLonDeg, 360.0)) < 1e-9
        && landing.spanKm == WindowTextureSpanKm(d.windowSpanKm))
    {
        landing.serial = ctl.FlightSerial();
        landing.piecesBefore = landing.canvas.next;
        landing.startedAt = GetTime();
        return;
    }
    ReleaseGlobeLanding();
    landing.serial = ctl.FlightSerial();
    landing.spanKm = 0.0f;
    landing.piecesBefore = 0;
    if (!district) return;
    landing.latDeg = d.windowLatDeg;
    landing.lonDeg = d.windowLonDeg;
    landing.startedAt = GetTime();
    LunarPoint centre;
    centre.latDeg = d.windowLatDeg;
    centre.lonDeg = d.windowLonDeg;
    if (kind == 4)
    {
        // The picture the district drew as it was left: zoomed out, the
        // wider window (SurveyDrawGround), if it got built.
        landing.spanKm = WindowTextureSpanKm(d.windowSpanKm);
        if (zoomK < 1.0f - 1e-4f)
        {
            const double zoomMin = SurveyZoomMin(d.level);
            const float wide = (zoomMin > 0.0 && zoomMin < 1.0)
                             ? WindowTextureSpanKm(d.windowSpanKm / zoomMin) : landing.spanKm;
            if (CachedTerrainWindow(centre, wide)) landing.spanKm = wide;
        }
        const Texture2D* tex = CachedTerrainWindow(centre, landing.spanKm);
        if (tex) LandingTone(landing, *tex);
        TraceLog(LOG_INFO, "TERRAIN: out to the globe, %s", !tex ? "the district's window was gone"
                 : landing.low.id != 0 ? "the district's window fading into it"
                 : "the district's window fading into it, not tone-matched");
        return;
    }
    landing.spanKm = WindowTextureSpanKm(d.windowSpanKm);
    if (const Texture2D* tex = CachedTerrainWindow(centre, landing.spanKm))
    {
        LandingTone(landing, *tex);
        return;
    }
    if (!DiveStreams() || std::fabs(d.windowLatDeg) > 84.0)
        return;
    StartSurfaceCanvas(landing.canvas, d.windowLatDeg, d.windowLonDeg, landing.spanKm,
                       TerrainGpuWindowRes(w), SURFACE_CANVAS_PIECES, d.windowLatDeg);
    landing.active = true;
    (void)h;
}

// On the globe: once the pointer has rested a moment, the district a click
// there would land on is built, a piece a frame (after the deep zoom's, if
// it is building one) and once its relief is in, so with a mouse the claim
// finds most or all of it built. Only while it rests: a globe being turned
// or a pointer moving builds nothing. A rest somewhere else lets it go.
void RenderManager::PrepareGlobeLanding(const SiteSelectionController& ctl, int w)
{
    double lat = 0.0, lon = 0.0;
    if (!DiveStreams() || !ctl.GlobeRestPoint(&lat, &lon)
        || std::fabs(lat) > SITE_POLAR_FRAME_LAT_DEG)
        return;
    const SurveyCursor d = MakeSurveyCursor(1, lat, lon);
    const float span = WindowTextureSpanKm(d.windowSpanKm);
    const bool same = landing.spanKm == span
        && std::fabs(landing.latDeg - d.windowLatDeg) < 1e-9
        && std::fabs(std::remainder(landing.lonDeg - d.windowLonDeg, 360.0)) < 1e-9;
    if (!same)
    {
        ReleaseGlobeLanding();
        landing.serial = -1;
        landing.latDeg = d.windowLatDeg;
        landing.lonDeg = d.windowLonDeg;
        landing.spanKm = span;
        LunarPoint centre;
        centre.latDeg = d.windowLatDeg;
        centre.lonDeg = d.windowLonDeg;
        if (CachedTerrainWindow(centre, span)) return;
        StartSurfaceCanvas(landing.canvas, d.windowLatDeg, d.windowLonDeg, span,
                           TerrainGpuWindowRes(w), SURFACE_CANVAS_PIECES, d.windowLatDeg);
        landing.active = true;
    }
    SurfaceCanvas& cv = landing.canvas;
    if (!landing.active || cv.n == 0 || cv.Ready() || pieceFrame == surveyFrame) return;
    if (!ReliefWindowSettled(cv.latDeg, cv.lonDeg, SurfaceCanvasReliefKm(cv), cv.scaleLatDeg))
        return;
    if (!StepSurfaceCanvas(cv))
    {
        TraceLog(LOG_WARNING, "TERRAIN: claim: the surface did not build; none from now on");
        g_diveFailed = true;
        ReleaseGlobeLanding();
        return;
    }
    pieceFrame = surveyFrame;
}

bool RenderManager::GlobeLandingDetail(const SiteSelectionController& ctl, int w, int h,
                                       LunarGlobeDetail* out)
{
    const int kind = ctl.FlightKind();
    if ((kind != 1 && kind != 4) || landing.serial != ctl.FlightSerial()
        || landing.spanKm <= 0.0f)
        return false;
    const Texture2D* tex = nullptr;
    double fade = 1.0;
    if (landing.canvas.n > 0)
    {
        if (!landing.canvas.Ready()) return false;
        tex = &landing.canvas.target.texture;
        fade = std::clamp((GetTime() - landing.canvas.readyAt) / DIVE_FADE_S, 0.0, 1.0);
    }
    else
    {
        LunarPoint centre;
        centre.latDeg = landing.latDeg;
        centre.lonDeg = landing.lonDeg;
        tex = CachedTerrainWindow(centre, landing.spanKm);
        if (!tex || tex->id == 0) return false;
        // Built by the cache in flight (the chain's ground, on the CPU
        // path): it fades in from when it arrived.
        if (landing.toneAt < 0.0)
        {
            LandingTone(landing, *tex);
            landing.lateAt = landing.toneAt;
        }
        if (landing.lateAt >= 0.0)
            fade = std::clamp((GetTime() - landing.lateAt) / DIVE_FADE_S, 0.0, 1.0);
    }
    if (!tex || tex->id == 0 || tex->height <= 0) return false;
    double lat = 0.0, lon = 0.0, zoom = 1.0;
    ctl.FlightGlobeView(&lat, &lon, &zoom);
    const double m = landing.spanKm / tex->height / GlobeKmPerPx(zoom, w, h);
    // How near the district's own scale the camera is: 1 there.
    const double q = std::min(1.0, zoom / std::max(1e-6, ctl.FlightDistrictGlobeZoom()));
    const bool toned = landing.low.id != 0 && landing.photoLow.id != 0;
    out->texture = *tex;
    out->low = toned ? landing.low.texture : Texture2D{};
    out->photoLow = toned ? landing.photoLow : Texture2D{};
    out->latDeg = landing.latDeg;
    out->lonDeg = landing.lonDeg;
    out->widthKm = landing.spanKm;
    out->heightKm = landing.spanKm;
    out->scaleLatDeg = landing.latDeg;
    out->mix = (float)(SmoothStep(0.5, 0.8, m) * fade);
    out->edge = (float)(0.03 * (1.0 - SmoothStep(0.8, 1.0, q)));
    out->match = (float)(1.0 - SmoothStep(LANDING_TONE_FROM, 1.0, q));
    out->tone = toned ? (float)fade : 0.0f;
    return out->mix > 0.0f || out->tone > 0.0f;
}

// Landed on the district: the window, finished now if the flight was too
// short for it, goes into the cache under the rung's own key, so the rung
// binds it this frame.
void RenderManager::LandGlobeLanding(const SiteSelectionController& ctl)
{
    const SurveyCursor* c = ctl.Cursor();
    SurfaceCanvas& cv = landing.canvas;
    const int before = cv.next;
    const double t0 = GetTime();
    std::string landed;
    const bool here = c && ctl.Level() == 1
        && std::fabs(c->windowLatDeg - landing.latDeg) < 1e-6
        && std::fabs(std::remainder(c->windowLonDeg - landing.lonDeg, 360.0)) < 1e-6
        && WindowTextureSpanKm(c->windowSpanKm) == landing.spanKm;
    if (!here)
    {
        landed = "landed elsewhere";
    }
    else
    {
        while (!cv.Ready())
        {
            if (!StepSurfaceCanvas(cv))
            {
                g_diveFailed = true;
                break;
            }
        }
        if (!cv.Ready())
        {
            landed = "the surface failed";
        }
        else
        {
            landed = (cv.next > before)
                   ? std::string(TextFormat("%d pieces finished on landing in %.0f ms",
                                            cv.next - before, (GetTime() - t0) * 1000.0))
                   : std::string("all of it built in flight");
            LunarPoint point;
            point.latDeg = c->windowLatDeg;
            point.lonDeg = c->windowLonDeg;
            AdoptTerrainWindow(point, landing.spanKm, cv.target, cv.reliefPending, cv.buildMs,
                               SurfaceCanvasReliefKm(cv));
            cv.target = RenderTexture2D{};
        }
    }
    const int inFlight = before - landing.piecesBefore;
    TraceLog(LOG_INFO, "TERRAIN: claim, the district's window in %d pieces: %d before the click, "
             "%d in flight; %.0f ms of work, longest piece %.0f ms, flight %.2f s; %s",
             cv.n * cv.n, landing.piecesBefore, std::max(0, inFlight), cv.buildMs, cv.longestMs,
             GetTime() - landing.startedAt, landed.c_str());
    ReleaseGlobeLanding();
}

void RenderManager::ReleaseGlobeLanding()
{
    FreeSurfaceCanvas(landing.canvas);
    if (landing.low.id != 0) UnloadRenderTexture(landing.low);
    if (landing.photoLow.id != 0) UnloadTexture(landing.photoLow);
    landing.low = RenderTexture2D{};
    landing.photoLow = Texture2D{};
    landing.toneAt = -1.0;
    landing.lateAt = -1.0;
    landing.active = false;
}

// While the ground is dragged, the picture built for the window slides
// with it, and the edge it uncovers shows the globe beneath: the mosaic
// the ground was made from, turned to the middle of the screen at the
// view's own scale, so the two meet where they should (at a 200 km view
// an orthographic globe and the flat window differ by under a pixel).
// Coarse -- the mosaic is 1.3 km a pixel -- and only until the release
// builds the ground where the view now is.
void RenderManager::SurveyDrawPanBackdrop(const SiteSelectionController& ctl, int w, int h)
{
    if (!LunarGlobeReady()) return;
    OrbitalCamera cam;
    ctl.ViewCentreLatLon(&cam.subLatDeg, &cam.subLonDeg);
    double pxPerKm = (double)h * ctl.ZoomK() / ctl.Cursor()->windowSpanKm;
    cam.zoom = pxPerKm * 1737.4 / (std::min(w, h) * 0.46);
    DrawLunarGlobeView(cam, w, h);
}

// A descent in flight: leaving the globe, the globe under the moving
// camera; diving into a window, the rung being left under the zoom; and
// flying back up out of one, the rung being landed on.
void RenderManager::SurveyDrawFlight(const SiteSelectionController& ctl,
                                     std::vector<Colony*>& colonies, const Colony* current,
                                     int w, int h)
{
    if (ctl.FlightKind() == 1 || ctl.FlightKind() == 4)
    {
        ClearBackground(SV_SPACE);
        UpdateGlobeLanding(ctl, w, h);
        OrbitalCamera cam;
        ctl.FlightGlobeView(&cam.subLatDeg, &cam.subLonDeg, &cam.zoom);
        if (LunarGlobeReady())
        {
            // The deep zoom's ground stays where it lies as the camera
            // dives: drawn, not rebuilt. Over it, the district's.
            LunarGlobeDetail detail, district;
            const bool deep = CurrentGlobeDetail(w, h, &detail);
            const bool lay = GlobeLandingDetail(ctl, w, h, &district);
            DrawLunarGlobeView(cam, w, h, deep ? &detail : nullptr, lay ? &district : nullptr);
        }
        // The markers follow the orbital camera, which stops at
        // ORBITAL_ZOOM_MAX; past it they would slide.
        if (cam.zoom <= ORBITAL_ZOOM_MAX)
        {
            int hoverIndex = 0;
            SurveyDrawGlobeMarkers(colonies, current, Vector2{ -1000.0f, -1000.0f }, w, h,
                                   &hoverIndex);
        }
    }
    else
    {
        ClearBackground(BLACK);
        const SurveyCursor* c = ctl.Cursor();
        UpdateDive(ctl, w, h);
        float zoomK = ctl.FlightZoomK();
        float pxPerKm = (float)h * zoomK / (float)c->windowSpanKm;
        // Ease the frame east-west into the destination's projection: a
        // window is widened by the cosine of its own latitude, so the
        // landing rung's picture is narrower or wider than the same ground
        // in this one's -- 3% for a cursor 100 km north at 30 degrees, 10%
        // at 60 -- and the dive must land on it without a jump.
        float sx = (float)(1.0 + (1.0 / DiveEastWestScale(*c) - 1.0) * ctl.FlightProgress());
        SurveyViewport vp;
        vp.width = (float)h * zoomK * sx;
        vp.height = (float)h * zoomK;
        float centreX = w * 0.5f - (float)ctl.FlightCamXKm() * pxPerKm * sx;
        float centreY = h * 0.5f + (float)ctl.FlightCamYKm() * pxPerKm;
        vp.x = centreX - vp.width * 0.5f;
        vp.y = centreY - vp.height * 0.5f;
        SurveyDrawGround(*c, vp, zoomK, w, h, sx);
        DrawDive(ctl, w, h, pxPerKm, sx);
    }
    // The strip stays put so the frame does not read as a different UI.
    int sh = SURVEY_STRIP_H, y = h - sh;
    DrawRectangle(0, y, w, sh, SV_CARD_BG);
    DrawRectangle(0, y, w, 1, SV_STRIP_LINE);
    SvText(ctl.FlightKind() >= 3 ? "Ascending..." : "Descending...", 16, y + 12, 16, SV_HINT);
}

// ---------------------------------------------------------------------------
// Cards

// The region card. Drawn IDENTICALLY at every rung -- the whole design in
// one visual fact: below the globe its numbers never refine. They belong
// to the region, so they change only when a drag takes the window into
// another one (master design SS2: different ground, different numbers).
void RenderManager::SurveyDrawRegionCard(const RegionIdentity& id, int level, int px, int py,
                                         int pw, const char* hoverKey, float psrKm)
{
    int hintRowY = -1;
    SurveyHintResult hint = { nullptr, nullptr };
    int ph = SURVEY_REGION_CARD_H;
    const SiteArchetypeDescriptor& arch = GetSiteArchetypeDescriptor(id.archetype);
    std::string name = Clean(id.name);
    std::string sub = Clean(TextFormat("%s  -  %s", id.terrane, id.rock));

    DrawRectangle(px, py, pw, ph, SV_CARD_BG);
    DrawRectangleLinesEx(Rectangle{ (float)px, (float)py, (float)pw, (float)ph }, 2.0f, SV_LINE);
    SvText(level == 0 ? "REGION - CLAIMING" : "REGION - UNDER THIS WINDOW",
             px + 12, py + 10, 15, SV_LINE);
    // Fitted: "140 km NW of Mare Serenitatis" does not fit at 25.
    int nameSize = 25;
    while (nameSize > 17 && SvMeasure(name.c_str(), nameSize, true) > pw - 24) nameSize--;
    SvTextB(name.c_str(), px + 12, py + 32 + (25 - nameSize) / 2, nameSize, WHITE);
    // The compound rock strings ran up to 130 px past the card.
    int subSize = 13;
    while (subSize > 10 && SvMeasure(sub.c_str(), subSize) > pw - 24) subSize--;
    SvText(sub.c_str(), px + 12, py + 62, subSize, SV_FAINT);
    HintUnderline(px + 12, py + 77, std::min(pw - 24, SvMeasure(sub.c_str(), subSize)), SV_LINE_FAINT);
    if (hoverKey && std::strcmp(hoverKey, "rock") == 0)
    {
        hintRowY = py + 62;
        hint = GetRockHint(id.rock);
    }

    // archetype chip
    int chipW = SvMeasure(arch.name, 14) + 16;
    DrawRectangle(px + 12, py + 82, chipW, 22, Color{ arch.tint.r, arch.tint.g, arch.tint.b, 40 });
    DrawRectangleLinesEx(Rectangle{ (float)(px + 12), (float)(py + 82), (float)chipW, 22.0f },
                         1.0f, arch.tint);
    SvText(arch.name, px + 20, py + 86, 14, arch.tint);

    int rowY = py + 116;
    struct Row { const char* label; const char* key; float value; float scale; const char* unit; };
    const Row rows[3] = {
        { "iron",     "iron",     id.fePct, 22.0f, "wt%%" },
        { "titanium", "titanium", id.tiPct, 13.0f, "wt%%" },
        { "thorium",  "thorium",  id.thPpm, 12.0f, "ppm" },
    };
    for (int i = 0; i < 3; i++)
    {
        const Row& r = rows[i];
        SvText(r.label, px + 12, rowY, 14, SV_DIM);
        HintUnderline(px + 12, rowY + 15, SvMeasure(r.label, 14), SV_LINE_FAINT);
        const char* v = TextFormat(TextFormat("%%.1f %s", r.unit), r.value);
        SvText(v, px + pw - 12 - SvMeasure(v, 14), rowY, 14, SV_DIM);
        MiniBar(px + 12, rowY + 17, pw - 24, r.value / r.scale, SV_LINE);
        if (hoverKey && std::strcmp(hoverKey, r.key) == 0)
        {
            hintRowY = rowY;
            hint = GetSurveyHint(r.key, r.value);
        }
        rowY += (i == 2) ? 34 : 32;
    }
    SvText(id.latitudeNote, px + 12, rowY, 13, SV_FAINT);
    HintUnderline(px + 12, rowY + 15, SvMeasure(id.latitudeNote, 13), SV_LINE_FAINT);
    if (hoverKey && std::strcmp(hoverKey, "psr") == 0)
    {
        hintRowY = rowY;
        hint = GetPsrHint(psrKm);
    }
    SvText("orbital survey - one value per region, never refines",
             px + 12, py + ph - 20, 12, SV_NOTE);

    if (hintRowY >= 0)
    {
        // Queued, not drawn: the tooltip must sit on top of every card,
        // so the pass flushes it last.
        pendingHint = hint;
        pendingHintRowY = hintRowY;
        pendingHintRight = px + pw;
    }
}

void RenderManager::SurveyDrawHintTooltip()
{
    if (pendingHintRowY < 0 || !pendingHint.title) { pendingHintRowY = -1; return; }
    int rowY = pendingHintRowY, x = pendingHintRight + 14, pad = 12, w = 306;
    int lines = WrappedText(pendingHint.text, -4000, -4000, w - 2 * pad, 13, BLANK);
    int h = 34 + lines * 18 + pad;
    DrawLineEx(Vector2{ (float)pendingHintRight, (float)rowY + 7.0f },
               Vector2{ (float)x, (float)rowY + 7.0f }, 1.0f,
               Color{ SV_HINT.r, SV_HINT.g, SV_HINT.b, 130 });
    DrawRectangle(x, rowY - 10, w, h, Color{ 16, 17, 22, 236 });
    DrawRectangleLinesEx(Rectangle{ (float)x, (float)(rowY - 10), (float)w, (float)h }, 1.0f, SV_HINT);
    SvText(pendingHint.title, x + pad, rowY - 10 + 10, 14, SV_HINT);
    WrappedText(pendingHint.text, x + pad, rowY - 10 + 32, w - 2 * pad, 13,
                Color{ 208, 212, 222, 255 });
    pendingHintRowY = -1;
    pendingHint.title = nullptr;
}

// The per-rung question card: the rung's own measured geometry.
void RenderManager::SurveyDrawLevelCard(int level, const GroundStats& g,
                                        const TerrainBuildability* siteB,
                                        const PlacementVerdict* verdict, int px, int py, int pw)
{
    int ph = SurveyLevelCardHeight(level);
    Color line = (level == SITE_LEVELS - 1 && verdict)
        ? (verdict->allowed ? SV_GREEN : SV_RED) : SV_CURSOR;
    DrawRectangle(px, py, pw, ph, SV_CARD_BG);
    DrawRectangleLinesEx(Rectangle{ (float)px, (float)py, (float)pw, (float)ph }, 2.0f, line);
    SvText(TextFormat("LEVEL %d / %d", level + 1, SITE_LEVELS), px + 12, py + 10, 15, SV_FAINT);
    SvTextB(SiteLevelQuestion(level), px + 12, py + 30, 21, line);

    int rowY = py + 64;
    if (level == 0)
    {
        SvText("terrane, rock and latitude decide the", px + 12, rowY, 14, SV_DIM);
        SvText("economy. Chemistry locks HERE - the",   px + 12, rowY + 19, 14, SV_DIM);
        SvText("region card never changes below this.", px + 12, rowY + 38, 14, SV_DIM);
        SvText("click = claim the region, fly to its district", px + 12, rowY + 62, 13, SV_FAINT);
        return;
    }

    if (level <= SITE_LEVELS - 2)
    {
        SvText("window mean slope", px + 12, rowY, 14, SV_DIM);
        SvRight(TextFormat("%.1f deg", g.meanSlope), px + pw - 12, rowY, 14, SV_DIM);
        rowY += 21;
        SvText("buildable ground", px + 12, rowY, 14, SV_DIM);
        Color bTint = g.buildableFrac > 0.7f ? Color{ 120, 220, 140, 255 }
                    : g.buildableFrac > 0.3f ? SV_AMBER : Color{ 240, 120, 100, 255 };
        SvRight(TextFormat("%.0f %%", g.buildableFrac * 100.0f), px + pw - 12, rowY, 14, bTint);
        rowY += 21;
        SvText("relief", px + 12, rowY, 14, SV_DIM);
        SvRight(TextFormat("%.0f m", g.reliefM), px + pw - 12, rowY, 14, SV_DIM);
        rowY += 25;
        SvText("click = descend into the cursor", px + 12, rowY, 13, SV_FAINT);
    }
    else if (siteB)
    {
        // Same source as the verdict below it, or the panel argues with
        // itself.
        Color bad = Color{ 240, 120, 100, 255 };
        SvText("mean slope", px + 12, rowY, 14, SV_DIM);
        SvRight(TextFormat("%.1f deg", siteB->meanSlopeDeg), px + pw - 12, rowY, 14,
                 siteB->meanSlopeDeg > SITE_MAX_MEAN_SLOPE_DEG ? bad : SV_DIM);
        rowY += 21;
        SvText("peak slope", px + 12, rowY, 14, SV_DIM);
        SvRight(TextFormat("%.1f deg", siteB->maxSlopeDeg), px + pw - 12, rowY, 14,
                 siteB->maxSlopeDeg > SITE_MAX_PEAK_SLOPE_DEG ? bad : SV_DIM);
        rowY += 21;
        SvText("roughness", px + 12, rowY, 14, SV_DIM);
        SvRight(TextFormat("%.0f m", siteB->roughnessM), px + pw - 12, rowY, 14,
                 siteB->roughnessM > SITE_MAX_ROUGHNESS_M ? bad : SV_DIM);
        rowY += 21;
        SvText("relief", px + 12, rowY, 14, SV_DIM);
        SvRight(TextFormat("%.0f m", siteB->reliefM), px + pw - 12, rowY, 14, SV_DIM);
        rowY += 25;
    }
    else
    {
        SvText("no elevation model: the ground cannot be judged", px + 12, rowY, 13, SV_FAINT);
        return;
    }

    if (level == SITE_LEVELS - 1 && siteB && verdict)
    {
        SvText("illumination", px + 12, rowY, 14, SV_DIM);
        SvRight(TextFormat("%.0f %%", siteB->illumination * 100.0f), px + pw - 12, rowY, 14, SV_DIM);
        rowY += 21;
        SvText("permanent shadow", px + 12, rowY, 14, SV_DIM);
        SvRight(siteB->isPsr ? "YES" : "no", px + pw - 12, rowY, 14, siteB->isPsr ? SV_HINT : SV_DIM);
        rowY += 21;
        SvText("Earth link", px + 12, rowY, 14, SV_DIM);
        SvRight(TextFormat("%.0f %%", siteB->earthVisibility * 100.0f), px + pw - 12, rowY, 14, SV_DIM);
        rowY += 27;
        SvText(verdict->reason, px + 12, rowY, 16, line);
    }
}

// ---------------------------------------------------------------------------
// The prompt strip: what a click does here, and the way back.

void RenderManager::SurveyDrawStrip(const SiteSelectionController& ctl, const SurveyLayout& layout,
                                    int w, int h)
{
    bool narrow = layout.narrow;
    bool siteRung = ctl.AtSiteRung();
    const char* msg;
    if (ctl.Founded())
        msg = "COLONY FOUNDED.";
    else if (ctl.Level() == 0 && layout.polarBlocked)
        msg = narrow ? "Polar cap: not drawn yet."
                     : "Inside the polar cap: the window there is not drawn truthfully yet, so it cannot be claimed.";
    else if (ctl.Level() == 0)
        msg = ctl.TouchStyle()
            ? (narrow ? "Tap to aim, tap again to claim."
                      : "Tap to aim - the region under the mark names itself.  Tap again to claim it.")
            : (narrow ? "Click a region to claim it."
                      : layout.globeSpin
                        ? "The region under the cursor names itself.  Click to claim it.  A colony's marker opens it.  Right-click: spin off."
                        : "The region under the cursor names itself.  Click to claim it.  A colony's marker opens it.  Right-click: spin on.");
    else if (siteRung)
    {
        if (ctl.HaveVerdict() && ctl.Verdict().allowed)
            msg = narrow ? "Found the colony here." : "Click to found the colony here.  Drag to move.  Esc to back out.";
        else if (ctl.HaveVerdict())
            msg = narrow ? "Refused - move to better ground."
                         : "Red: this ground is refused. Move to better ground, or drag to look further.  Esc to back out.";
        else
            msg = "No elevation model: this ground cannot be judged.  Esc to back out.";
    }
    else
        msg = ctl.TouchStyle()
            ? (narrow ? "Tap to aim, tap again to descend."
                      : "Tap to aim, tap again to descend into the cursor.  Drag to move.  Esc to back out.")
            : (narrow ? "Click to descend." : "Click to descend into the cursor.  Drag to move.  Esc to back out.");

    int sh = SURVEY_STRIP_H, y = h - sh;
    DrawRectangle(0, y, w, sh, SV_CARD_BG);
    DrawRectangle(0, y, w, 1, SV_STRIP_LINE);
    int msgX = 16;
    if (layout.backShown)
    {
        const Rectangle& b = layout.backBtn;
        bool over = layout.pointerOnBack;
        DrawRectangleRec(b, over ? Color{ 44, 52, 70, 255 } : Color{ 30, 34, 44, 255 });
        DrawRectangleLinesEx(b, 1.0f, Color{ 120, 145, 190, 255 });
        SvText("< BACK", (int)b.x + 9, (int)b.y + 5, 14, Color{ 190, 205, 230, 255 });
        msgX = (int)(b.x + b.width) + 14;
    }
    SvText(msg, msgX, y + 12, narrow ? 14 : 16, SV_STRIP_TEXT);
    if (!narrow)
    {
        const char* lvl = TextFormat("LEVEL %d / %d", ctl.Level() + 1, SITE_LEVELS);
        SvText(lvl, w - SvMeasure(lvl, 16) - 16, y + 12, 16, SV_HINT);
    }
}

// ---------------------------------------------------------------------------
// Colonies, wherever they fall in the picture.

void RenderManager::SurveyDrawGlobeMarkers(std::vector<Colony*>& colonies, const Colony* current,
                                           Vector2 pointer, int w, int h, int* hoverIndex)
{
    if (hoverIndex) *hoverIndex = 0;
    int index = 0;
    for (const Colony* colony : colonies)
    {
        index++;
        if (!colony->HasCentre()) continue;
        float x, y;
        if (!OrbitalLatLonToScreen(colony->GetCentre().latDeg, colony->GetCentre().lonDeg,
                                   w, h, &x, &y))
            continue;
        bool near = Vector2Distance(pointer, Vector2{ x, y }) <= ORBITAL_MARKER_PICK_PX;
        if (near && hoverIndex) *hoverIndex = index;
        Color c = (colony == current) ? GOLD : SV_MARKER;
        float r = ORBITAL_MARKER_RADIUS_PX + (near ? 3.0f : 0.0f);
        DrawCircleV(Vector2{ x, y }, r, ColorAlpha(c, 0.25f));
        DrawRing(Vector2{ x, y }, r - 2.0f, r, 0.0f, 360.0f, 24, c);
        DrawCircleV(Vector2{ x, y }, 2.5f, c);
        SvLabel(TextFormat("COLONY %d", index), (int)x + 14, (int)y - 8, 14, c);
    }
}

void RenderManager::SurveyDrawWindowMarkers(const SurveyCursor& cursor, const SurveyViewport& vp,
                                            std::vector<Colony*>& colonies, const Colony* current)
{
    float pxPerKm = vp.height / (float)cursor.windowSpanKm;
    int index = 0;
    for (const Colony* colony : colonies)
    {
        index++;
        if (!colony->HasCentre()) continue;
        double dx = 0.0, dy = 0.0;
        SurveyLatLonToOffsetKm(cursor, colony->GetCentre().latDeg, colony->GetCentre().lonDeg,
                               &dx, &dy);
        float x = 0.0f, y = 0.0f;
        SurveyOffsetKmToScreen(vp, cursor.windowSpanKm, dx, dy, &x, &y);
        float rPx = std::max(8.0f, (float)(colony->GetRadiusKm() * pxPerKm));
        if (x < -rPx || y < -rPx || x > GetScreenWidth() + rPx || y > GetScreenHeight() + rPx)
            continue;
        Color c = (colony == current) ? GOLD : SV_MARKER;
        DrawCircleV(Vector2{ x, y }, rPx, ColorAlpha(c, 0.18f));
        DrawRing(Vector2{ x, y }, rPx - 2.0f, rPx, 0.0f, 360.0f, 48, c);
        DrawCircleV(Vector2{ x, y }, 3.0f, c);
        SvLabel(TextFormat("COLONY %d", index), (int)(x + rPx + 8.0f), (int)y - 8, 14, c);
    }
}
