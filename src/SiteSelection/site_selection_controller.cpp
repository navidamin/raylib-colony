#include "site_selection_controller.h"

#include "raymath.h"

#include "lola_dem.h"
#include "site_selection_constants.h"
#include "terrain_synthesis.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

SurveyViewport SurveyLadderViewport(int screenW, int screenH)
{
    SurveyViewport v;
    v.x = (screenW - screenH) * 0.5f;
    v.y = 0.0f;
    v.width = (float)screenH;
    v.height = (float)screenH;
    return v;
}

namespace
{

// The same viewport after zooming in by zoomK about a camera centred
// camXKm east / camYKm north of the window centre. Everything that maps
// between screen and ground goes through the viewport, so scaling and
// shifting it is all continuous zoom needs.
SurveyViewport LadderViewportZoomed(int screenW, int screenH, float zoomK,
                                    double camXKm, double camYKm,
                                    double windowSpanKm)
{
    SurveyViewport v;
    v.width = (float)screenH * zoomK;
    v.height = (float)screenH * zoomK;
    if (windowSpanKm <= 0.0) { v.x = 0.0f; v.y = 0.0f; return v; }
    float pxPerKm = v.height / (float)windowSpanKm;
    // SurveyOffsetKmToScreen puts north at smaller y, hence the signs.
    float centreX = screenW * 0.5f - (float)camXKm * pxPerKm;
    float centreY = screenH * 0.5f + (float)camYKm * pxPerKm;
    v.x = centreX - v.width * 0.5f;
    v.y = centreY - v.height * 0.5f;
    return v;
}

// The globe's zoom at which a span of ground fills the screen's height,
// as a window rung draws it. The globe scales by the screen's short side,
// so on a portrait screen this is past OrbitalZoomForSpan's -- and past
// ORBITAL_ZOOM_MAX at the district: the flights hold their own camera.
double GlobeZoomForWindow(double spanKm, int screenW, int screenH)
{
    if (spanKm <= 0.0 || screenW <= 0 || screenH <= 0) return OrbitalZoomForSpan(spanKm);
    return 1737.4 * screenH / (std::min(screenW, screenH) * 0.46 * spanKm);
}

// The globe's rest: how still, and for how long, before the place under
// the pointer is taken as the claim to come (the dive's DIVE_REST_S).
const float GLOBE_REST_PX = 2.0f;
const float GLOBE_REST_S = 0.4f;
// A click this near the rest claims the rested place even if the pointer
// jumped there this frame: a finger's second tap (the first only aims)
// rarely lands on the same pixel.
const float GLOBE_REST_TAP_PX = 12.0f;

float FlightSeconds(double zoomRatio)
{
    float octaves = std::log2((float)std::max(1.001, zoomRatio));
    return std::clamp(octaves / SITE_FLIGHT_OCTAVES_PER_SEC,
                      SITE_FLIGHT_MIN_SECONDS, SITE_FLIGHT_MAX_SECONDS);
}

} // namespace

// ---------------------------------------------------------------------------

const char* SurveyRegionCardHintAt(Vector2 m, int px, int py, int pw)
{
    if (m.x < px || m.x > px + pw) return nullptr;
    int count = 0;
    const SurveyCardRow* rows = GetRegionCardRows(&count);
    for (int i = 0; i < count; i++)
    {
        int y = py + rows[i].yOffset;
        if (m.y >= y && m.y <= y + SURVEY_CARD_ROW_HEIGHT) return rows[i].hintKey;
    }
    return nullptr;
}

SurveyLayout ComputeSurveyLayout(int screenW, int screenH, Vector2 pointer,
                                 int level, bool founded)
{
    SurveyLayout l;
    l.pointer = pointer;
    l.narrow = screenW < SURVEY_NARROW_SCREEN_W;
    int cardX = l.narrow ? 8 : 16;
    l.cardW = l.narrow ? screenW - 16 : SURVEY_CARD_W;
    // The region card wins the globe (it is the decision there); the
    // level card wins the descent (the ground is).
    l.fullRegionCard = (level == 0) || !l.narrow;
    l.regionX = l.narrow ? cardX : 16;
    l.regionY = l.narrow ? 56 : SURVEY_CARD_TOP;
    if (l.narrow && level == 0)
    {
        // Full width means the card covers a third of the moon. Put it in
        // whichever half the pointer is not in, so the ground being read
        // is never the ground hidden.
        l.regionY = (pointer.y < screenH * 0.5f)
            ? (screenH - SURVEY_STRIP_H - SURVEY_REGION_CARD_H - 8) : 56;
    }
    l.hintKey = l.fullRegionCard
        ? SurveyRegionCardHintAt(pointer, l.regionX, l.regionY, l.cardW) : nullptr;
    l.levelX = l.narrow ? cardX : screenW - SURVEY_CARD_W - 16;
    l.levelY = (l.narrow && level > 0) ? l.regionY + 30 + 8 : SURVEY_CARD_TOP;
    l.backBtn = Rectangle{ 8.0f, (float)screenH - 32.0f, 66.0f, 24.0f };
    l.backShown = (level > 0) || founded;
    l.strip = Rectangle{ 0.0f, (float)(screenH - SURVEY_STRIP_H), (float)screenW,
                         (float)SURVEY_STRIP_H };
    l.pointerOnStrip = pointer.y >= screenH - SURVEY_STRIP_H;
    Rectangle regionCard = { (float)l.regionX, (float)l.regionY, (float)l.cardW,
                             (float)(l.fullRegionCard ? SURVEY_REGION_CARD_H : 30) };
    Rectangle levelCard = { (float)l.levelX, (float)l.levelY, (float)l.cardW,
                            (float)SurveyLevelCardHeight(level) };
    l.pointerOnCard = CheckCollisionPointRec(pointer, regionCard)
                   || (level > 0 && CheckCollisionPointRec(pointer, levelCard));
    l.pointerOnBack = l.backShown && CheckCollisionPointRec(pointer, l.backBtn);
    return l;
}

// ---------------------------------------------------------------------------

SiteSelectionController::SiteSelectionController()
{
    descent = MakeSurveyDescent(0.0, 0.0);
}

const SurveyCursor* SiteSelectionController::Cursor() const
{
    return SurveyCurrent(&descent);
}

SurveyCursor* SiteSelectionController::CursorMut()
{
    return SurveyCurrent(&descent);
}

void SiteSelectionController::Update(const SurveyInput& in, int screenW, int screenH,
                                     const LolaDem* dem, const LolaWindow* statsWindow)
{
    landed = false;
    rungChanged = false;
    pending = Pending::NONE;
    pendingInstant = in.instant;
    pendingReport = in.reportGeometry;
    lastScreenW = screenW;
    lastScreenH = screenH;

    viewport = SurveyLadderViewport(screenW, screenH);
    const SurveyLevelDef* ladder = GetSurveyLadder();
    bool siteRung = AtSiteRung();

    // ---------- zoom within the rung ----------
    //
    // Zooming reads the ground; it does not change rung. Both ends are
    // the rung's own geometry, so no amount of scrolling can arrive at a
    // neighbouring level's view: crossing a rung is a click.
    float zoomMax = 1.0f, zoomMin = 1.0f;
    if (level > 0)
    {
        zoomMax = (float)SurveyZoomMax(level);
        if (in.zoomOutAllowed) zoomMin = (float)SurveyZoomMin(level);
    }
    bool zoomable = (level > 0) && !flight.active && !founded;
    float wheel = zoomable ? in.wheel : 0.0f;
    if (wheel != 0.0f && zoomMax > zoomMin)
    {
        float before = zoomK;
        zoomK = std::clamp(zoomK * std::pow((float)SURVEY_ZOOM_NOTCH, wheel),
                           zoomMin, zoomMax);
        if (zoomK != before)
        {
            // About the pointer, as a map zooms: the ground under it stays
            // under it, and the camera then holds still. It used to lean
            // onto the cursor instead, which at the zoom limit meant the
            // camera WAS the cursor: every move of the mouse slid the view,
            // which moved the cursor further, until the view ran off its
            // ground into black (playtest 2026-12-18).
            double span = ladder[level].windowSpanKm;
            double pxBefore = (double)screenH * before / span;
            double pxAfter = (double)screenH * zoomK / span;
            double sx = in.pointer.x - screenW * 0.5, sy = in.pointer.y - screenH * 0.5;
            double gx = sx / pxBefore + camXKm + panXKm;
            double gy = -sy / pxBefore + camYKm + panYKm;
            camXKm = gx - sx / pxAfter - panXKm;
            camYKm = gy + sy / pxAfter - panYKm;
        }
    }
    // The caller can withdraw zoom-out between frames (its wider ground is
    // rebuilt or dropped); the view then comes back to the window at once.
    if (zoomK < zoomMin) zoomK = zoomMin;
    // The camera never shows past the ground built for it: the window's
    // picture (square, as wide as the screen's ground) or, zoomed out,
    // the wider one SurveyDrawGround draws instead.
    if (level > 0)
    {
        double span = ladder[level].windowSpanKm;
        double aspect = std::max(1.0, (double)in.groundAspect);
        double texKm = span * aspect;
        double outMin = SurveyZoomMin(level);
        if (zoomK < 1.0f - 1e-4f && outMin > 0.0 && outMin < 1.0) texKm /= outMin;
        double limX = std::max(0.0, 0.5 * (texKm - span * aspect / zoomK));
        double limY = std::max(0.0, 0.5 * (texKm - span / zoomK));
        camXKm = std::clamp(camXKm, -limX, limX);
        camYKm = std::clamp(camYKm, -limY, limY);
    }

    // ---------- dragging the ground ----------
    //
    // "The player may pan at any level" (master design SS2): nothing locks
    // until the base is founded, and the ground is a function of lat/lon,
    // so a window has no edge to enforce. A press on a window rung that
    // travels slides the view with the pointer -- the ground under it
    // stays under it -- and the release moves the window itself there, so
    // the rung's ground is built about the new place and the region card
    // re-labels if a border was crossed. The globe turns itself.
    bool pannable = (level > 0) && !flight.active && !founded;
    if (pannable && in.held)
    {
        if (!pressOnGround)
        {
            // A press on the caller's controls or a card row is theirs.
            if (!in.uiConsumedClick && !in.hintKey)
            {
                pressOnGround = true;
                pressAt = in.pointer;
            }
        }
        else if (!panning &&
                 Vector2Distance(in.pointer, pressAt) > SURVEY_DRAG_THRESHOLD_PX)
        {
            panning = true;
        }
        if (panning)
        {
            double pxPerKm = (double)screenH * zoomK / ladder[level].windowSpanKm;
            panXKm = -(in.pointer.x - pressAt.x) / pxPerKm;
            panYKm = (in.pointer.y - pressAt.y) / pxPerKm;
            // Not into the polar cap, whose windows are not drawn
            // truthfully yet (D7): the view stops at its edge.
            const SurveyCursor* c = Cursor();
            double dx = 0.0, northKm = 0.0, southKm = 0.0;
            SurveyLatLonToOffsetKm(*c, SITE_POLAR_FRAME_LAT_DEG, c->windowLonDeg, &dx, &northKm);
            SurveyLatLonToOffsetKm(*c, -SITE_POLAR_FRAME_LAT_DEG, c->windowLonDeg, &dx, &southKm);
            panYKm = std::clamp(panYKm, std::min(southKm, 0.0), std::max(northKm, 0.0));
        }
    }
    else
    {
        if (panning && pannable) MoveWindowByPan(dem);
        pressOnGround = false;
        panning = false;
        panXKm = 0.0;
        panYKm = 0.0;
    }

    // Any zoom that is not 1, in either direction, moves the cursor's
    // frame too, or the rectangle stops following the mouse the moment
    // the ground gets wider than the window; so does a drag. This frame's
    // viewport uses last frame's camera: one frame of lag, invisible at
    // 60 Hz.
    if (level > 0 && (std::fabs(zoomK - 1.0f) > 1e-4f || panning
                      || camXKm != 0.0 || camYKm != 0.0))
    {
        viewport = LadderViewportZoomed(screenW, screenH, zoomK,
                                        camXKm + panXKm, camYKm + panYKm,
                                        ladder[level].windowSpanKm);
    }

    // ---------- the pointer ----------
    //
    // A touch screen has no hover: the finger arrives and clicks in the
    // same frame, which would claim whatever it landed on before the
    // player ever saw the card. So a click only counts once the pointer
    // has settled -- a mouse always has, a tap needs a second tap.
    float travel = havePointer ? Vector2Distance(in.pointer, lastPointer) : 1e9f;
    pointerJumped = !havePointer || travel > SURVEY_POINTER_JUMP_PX;
    pointerMoved = !havePointer || travel > SURVEY_POINTER_MOVE_PX;
    lastPointer = in.pointer;
    havePointer = true;

    // ---------- a descent in flight owns the frame ----------
    if (flight.active)
    {
        AdvanceFlight(in.dt);
        if (!flight.active) LandFlight();
        return;
    }

    bool descend = in.click;
    if (descend && pointerJumped) { descend = false; touchStyle = true; }
    bool ascend = in.escape;

    // ---------- state that depends on the pointer ----------
    hover = region;
    onGround = false;
    // The rest as it stood before this frame: a click near it claims it.
    const bool restWas = level == 0 && !flight.active && !founded && restOnGround
                      && restS >= GLOBE_REST_S
                      && Vector2Distance(in.pointer, restPointer) <= GLOBE_REST_TAP_PX;
    const double restWasLat = restLat, restWasLon = restLon;
    if (level == 0)
    {
        // The same projection the globe's shader draws with, inverted --
        // so the region named is the region under the pointer.
        if (OrbitalPickToLatLon(in.pointer.x, in.pointer.y, screenW, screenH,
                                &hoverLat, &hoverLon))
        {
            onGround = true;
            hover = IdentifyRegion(dem, hoverLat, hoverLon);
        }
        // Still: the pointer within a pixel or two of where it stopped,
        // the globe not turned or zoomed under it since.
        const OrbitalCamera cam = GetOrbitalCamera();
        const float dx = in.pointer.x - restPointer.x, dy = in.pointer.y - restPointer.y;
        const bool still = dx * dx + dy * dy <= GLOBE_REST_PX * GLOBE_REST_PX
            && std::fabs(cam.subLatDeg - restCamLat) < 1e-9
            && std::fabs(std::remainder(cam.subLonDeg - restCamLon, 360.0)) < 1e-9
            && std::fabs(cam.zoom - restCamZoom) <= 1e-9 * cam.zoom;
        if (still && !flight.active)
        {
            restS += std::max(0.0f, in.dt);
        }
        else
        {
            restPointer = in.pointer;
            restCamLat = cam.subLatDeg;
            restCamLon = cam.subLonDeg;
            restCamZoom = cam.zoom;
            restS = 0.0f;
            restOnGround = onGround;
            restLat = hoverLat;
            restLon = hoverLon;
        }
    }
    else
    {
        restS = 0.0f;
        restPointer = Vector2{ -1.0e6f, -1.0e6f };
        SurveyCursor* c = CursorMut();
        // What is on screen right now, which zoom changes: the widened
        // window across and the rung's own span down, both opened up by
        // however far the view has zoomed out.
        c->reachAcrossKm = c->windowSpanKm * (double)in.groundAspect / zoomK;
        c->reachDownKm = c->windowSpanKm / zoomK;
        c->reachCentreXKm = camXKm;
        c->reachCentreYKm = camYKm;
        // During a drag the cursor rides the ground like a pin on a map,
        // and the camera holds still under the hand; the pointer takes the
        // cursor back on release.
        if (!panning) SurveyCursorTrack(c, viewport, in.pointer.x, in.pointer.y);
        SurveyCursorLatLon(*c, &hoverLat, &hoverLon);
        onGround = true;
    }

    // ---------- measured ground ----------
    ground = GroundStats();
    haveVerdict = false;
    if (level > 0)
    {
        const SurveyCursor* c = Cursor();
        if (statsWindow)
        {
            ground = CursorGroundStats(*statsWindow, c->offsetXKm, c->offsetYKm,
                                       c->footprintKm);
        }
        if (siteRung && dem)
        {
            buildability = dem->EvaluateSite(hoverLat, hoverLon, c->footprintKm,
                                             SITE_VERDICT_HORIZON_KM);
            verdict = JudgeSite(buildability);
            haveVerdict = true;
        }
    }

    // ---------- what the input asks for; Commit applies it ----------
    if (founded)
    {
        if (ascend) pending = Pending::RESET;
        return;
    }
    if (ascend)
    {
        if (level > 0) pending = Pending::ASCEND;
        return;
    }
    if (descend && onGround && !in.uiConsumedClick)
    {
        if (in.hintKey) return;             // clicking a card row is not a move
        if (level == 0)
        {
            pending = Pending::CLAIM;
            // Where the pointer rested: the place the district was built
            // for while it did, a few pixels at most from this one.
            if (restWas)
            {
                hoverLat = restWasLat;
                hoverLon = restWasLon;
                hover = IdentifyRegion(dem, hoverLat, hoverLon);
            }
        }
        else if (siteRung)
        {
            // The cursor here IS the base's footprint, so a click is
            // always "build here" and the verdict it commits to is
            // measured over exactly the ground the rectangle covers.
            if (haveVerdict && verdict.allowed) pending = Pending::FOUND;
        }
        else pending = Pending::DESCEND;
    }
}

bool SiteSelectionController::Commit()
{
    Pending p = pending;
    pending = Pending::NONE;
    switch (p)
    {
    case Pending::NONE:
        return false;

    case Pending::RESET:
        ResetToOrbit();
        return true;

    case Pending::ASCEND:
    {
        // Where the rung being left was looking. Undragged, that is the
        // parent's cursor, and the parent comes back exactly as it was
        // left; dragged, the parent comes back centred on it instead of
        // where the descent had been.
        double childLat = Cursor()->windowLatDeg;
        double childLon = Cursor()->windowLonDeg;
        // What the rung being left had on screen, for the flight back up.
        const SurveyCursor left = *Cursor();
        const double childSpanKm = left.windowSpanKm;
        const float childZoomK = zoomK;
        const double childCamXKm = camXKm + panXKm, childCamYKm = camYKm + panYKm;
        double viewLat = 0.0, viewLon = 0.0;
        ViewCentreLatLon(&viewLat, &viewLon);
        SurveyAscend(&descent);
        level--;
        if (level == 0)
        {
            claimed = false;
            OrbitalCamera cam = GetOrbitalCamera();
            cam.subLatDeg = childLat;
            cam.subLonDeg = childLon;
            SetOrbitalCamera(cam);
            PullGlobeOut();
            if (ascentFlies && !pendingInstant)
                BeginGlobeAscent(left, childZoomK, viewLat, viewLon);
        }
        else
        {
            SurveyCursor* parent = CursorMut();
            double xKm = 0.0, yKm = 0.0;
            SurveyLatLonToOffsetKm(*parent, childLat, childLon, &xKm, &yKm);
            if (std::fabs(xKm - parent->offsetXKm) > 0.1 ||
                std::fabs(yKm - parent->offsetYKm) > 0.1)
            {
                parent->windowLatDeg = childLat;
                parent->windowLonDeg = childLon;
                parent->offsetXKm = 0.0;
                parent->offsetYKm = 0.0;
            }
        }
        ArriveAtRung();
        if (level > 0 && ascentFlies && !pendingInstant)
        {
            // Back up the way the dive came down: the rung left was the
            // parent's cursor cell, seen from childZoomK times closer.
            // Its km east are the parent's narrowed or widened by the two
            // windows' latitudes, as the dive eases them.
            const SurveyCursor* parent = Cursor();
            double siteLat = 0.0, siteLon = 0.0;
            SurveyCursorLatLon(*parent, &siteLat, &siteLon);
            const double gx = std::max(0.05, std::cos(parent->windowLatDeg * DEG2RAD))
                            / std::max(0.05, std::cos(siteLat * DEG2RAD));
            BeginAscentZoom(childZoomK * (float)(parent->windowSpanKm / childSpanKm),
                            parent->offsetXKm + childCamXKm * gx,
                            parent->offsetYKm + childCamYKm);
        }
        return true;
    }

    case Pending::FOUND:
        founded = true;
        foundLat = hoverLat;
        foundLon = hoverLon;
        foundB = buildability;
        return false;

    case Pending::CLAIM:
    {
        flight.region = hover;
        SurveyCursor next = MakeSurveyCursor(1, hoverLat, hoverLon);
        // Off the globe, not across a flat map: turn the sub-point to
        // what was clicked while the orbital zoom climbs, landing at the
        // framing level 2 opens on.
        BeginGlobeDescent(hoverLat, hoverLon, next.windowSpanKm);
        if (!flight.active)                 // instant: act now
        {
            LandFlight();
            return true;
        }
        return false;
    }

    case Pending::DESCEND:
    {
        const SurveyCursor* c = Cursor();
        BeginDescentZoom(c->offsetXKm, c->offsetYKm, c->windowSpanKm, c->footprintKm);
        if (!flight.active)
        {
            LandFlight();
            return true;
        }
        return false;
    }
    }
    return false;
}

void SiteSelectionController::ResetToOrbit()
{
    founded = false;
    claimed = false;
    level = 0;
    descent.depth = 1;
    PullGlobeOut();
    ArriveAtRung();
}

void SiteSelectionController::PullGlobeOut()
{
    // Only ever out: a player already further out keeps their view.
    OrbitalCamera cam = GetOrbitalCamera();
    if (cam.zoom > SITE_GLOBE_RETURN_ZOOM)
    {
        cam.zoom = SITE_GLOBE_RETURN_ZOOM;
        SetOrbitalCamera(cam);
    }
}

void SiteSelectionController::MoveWindowByPan(const LolaDem* dem)
{
    // The window moves to what is on screen: the zoom's camera and the
    // drag both, so the view does not move at the release and the ground
    // is rebuilt centred on it.
    double moveXKm = camXKm + panXKm;
    double moveYKm = camYKm + panYKm;
    SurveyCursor* c = CursorMut();
    SurveyCursor there = *c;
    there.offsetXKm = moveXKm;
    there.offsetYKm = moveYKm;
    double lat = 0.0, lon = 0.0;
    SurveyCursorLatLon(there, &lat, &lon);
    // The drag stops at the polar cap; the camera it carries must not push
    // the window over.
    lat = std::clamp(lat, -SITE_POLAR_FRAME_LAT_DEG, SITE_POLAR_FRAME_LAT_DEG);
    c->windowLatDeg = lat;
    c->windowLonDeg = lon;
    // The cursor stays on the ground it rode in on; the pointer takes it
    // from there this same frame.
    c->offsetXKm -= moveXKm;
    c->offsetYKm -= moveYKm;
    camXKm = 0.0;
    camYKm = 0.0;
    // Different ground, different numbers: the card re-labels (master
    // design SS2, "The player may pan at any level").
    region = IdentifyRegion(dem, lat, lon);
}

void SiteSelectionController::ViewCentreLatLon(double* latDeg, double* lonDeg) const
{
    SurveyCursor view = *Cursor();
    view.offsetXKm = (level > 0) ? camXKm + panXKm : 0.0;
    view.offsetYKm = (level > 0) ? camYKm + panYKm : 0.0;
    SurveyCursorLatLon(view, latDeg, lonDeg);
}

void SiteSelectionController::ArriveAtRung()
{
    zoomK = 1.0f;
    camXKm = 0.0;
    camYKm = 0.0;
    pressOnGround = false;
    panning = false;
    panXKm = 0.0;
    panYKm = 0.0;
    rungChanged = true;
}

// ---------------------------------------------------------------------------
// Flights

void SiteSelectionController::BeginGlobeDescent(double targetLat, double targetLon,
                                                double districtKm)
{
    const OrbitalCamera& cam = GetOrbitalCamera();
    flight.kind = 1;
    flight.fromLat = cam.subLatDeg;
    flight.fromLon = cam.subLonDeg;
    flight.fromGZoom = cam.zoom;
    // Landing at the district's own scale, so its picture is the last frame.
    flight.toGZoom = GlobeZoomForWindow(districtKm, lastScreenW, lastScreenH);
    flight.gLat = cam.subLatDeg;
    flight.gLon = cam.subLonDeg;
    flight.gZoom = cam.zoom;
    flight.toLat = targetLat;
    flight.toLon = targetLon;

    if (pendingInstant)
    {
        // The step harness does not fly, but it still reports where the
        // flight WOULD land, so the geometry stays checkable headlessly.
        if (pendingReport)
        {
            std::fprintf(stderr, "GLOBECHK sub=(%.2f,%.2f) -> (%.2f,%.2f) "
                                 "zoom %.2f -> %.2f (district %.0f km)\n",
                         flight.fromLat, flight.fromLon, targetLat, targetLon,
                         flight.fromGZoom, flight.toGZoom, districtKm);
        }
        flight.active = false;
        return;
    }
    flight.t = 0.0f;
    flight.seconds = FlightSeconds(flight.toGZoom / flight.fromGZoom);
    flight.active = true;
    flightSerial++;
}

void SiteSelectionController::BeginGlobeAscent(const SurveyCursor& left, float leftZoomK,
                                               double viewLat, double viewLon)
{
    // From the district as it was on screen to the globe the instant
    // ascent shows: PullGlobeOut's zoom, turned to the window's centre.
    const OrbitalCamera to = GetOrbitalCamera();
    const double fromGZoom = GlobeZoomForWindow(left.windowSpanKm / std::max(leftZoomK, 0.05f),
                                                lastScreenW, lastScreenH);
    if (fromGZoom <= to.zoom * 1.5) return;
    flight.kind = 4;
    flight.left = left;
    flight.fromZoomK = leftZoomK;
    flight.fromLat = viewLat;
    flight.fromLon = viewLon;
    flight.toLat = to.subLatDeg;
    flight.toLon = to.subLonDeg;
    flight.fromGZoom = fromGZoom;
    flight.toGZoom = GetOrbitalCamera().zoom;
    flight.gLat = viewLat;
    flight.gLon = viewLon;
    flight.gZoom = fromGZoom;
    flight.t = 0.0f;
    flight.seconds = FlightSeconds(flight.fromGZoom / flight.toGZoom);
    flight.active = true;
    flightSerial++;
}

bool SiteSelectionController::GlobeRestPoint(double* latDeg, double* lonDeg) const
{
    if (level != 0 || flight.active || founded || !restOnGround || restS < GLOBE_REST_S)
        return false;
    *latDeg = restLat;
    *lonDeg = restLon;
    return true;
}

bool SiteSelectionController::FlightDistrict(SurveyCursor* out, float* zoomK) const
{
    if (flight.kind == 1)
    {
        *out = MakeSurveyCursor(1, flight.toLat, flight.toLon);
        *zoomK = 1.0f;
        return true;
    }
    if (flight.kind == 4)
    {
        *out = flight.left;
        *zoomK = flight.fromZoomK;
        return true;
    }
    return false;
}

void SiteSelectionController::BeginDescentZoom(double targetXKm, double targetYKm,
                                               double fromSpanKm, double toSpanKm)
{
    flight.kind = 2;
    flight.ratio = (float)(fromSpanKm / toSpanKm);
    flight.targetXKm = targetXKm;
    flight.targetYKm = targetYKm;
    // From the view as it is, zoomed and moved, not from the rung's own
    // framing: the dive must not jump before it starts.
    flight.fromZoomK = zoomK;
    flight.fromCamXKm = camXKm;
    flight.fromCamYKm = camYKm;
    flight.zoomK = zoomK;
    flight.camXKm = camXKm;
    flight.camYKm = camYKm;

    if (pendingInstant)
    {
        if (pendingReport)
        {
            std::fprintf(stderr, "ZOOMCHK from=%.0fkm to=%.0fkm endVisible=%.2fkm "
                                 "targetKm=(%.2f,%.2f)\n",
                         fromSpanKm, toSpanKm, toSpanKm, targetXKm, targetYKm);
            std::fprintf(stderr, "        zoom=%.1fx flight=%.2fs\n",
                         flight.ratio, FlightSeconds(flight.ratio));
        }
        flight.active = false;
        return;
    }
    flight.t = 0.0f;
    flight.seconds = FlightSeconds(flight.ratio / flight.fromZoomK);
    flight.active = true;
    flightSerial++;
}

void SiteSelectionController::BeginAscentZoom(float fromZoomK, double fromXKm, double fromYKm)
{
    // Nothing to fly from a rung left zoomed out as far as this one is.
    if (fromZoomK < 1.5f) return;
    // Stored as the dive this is the reverse of -- from the rung's own
    // framing (zoom 1, centred) to where the view was -- so the path, the
    // camera at a zoom and the progress are the dive's, read backwards.
    flight.kind = 3;
    flight.fromZoomK = 1.0f;
    flight.fromCamXKm = 0.0;
    flight.fromCamYKm = 0.0;
    flight.ratio = fromZoomK;
    flight.targetXKm = fromXKm;
    flight.targetYKm = fromYKm;
    flight.zoomK = fromZoomK;
    flight.camXKm = fromXKm;
    flight.camYKm = fromYKm;
    flight.t = 0.0f;
    flight.seconds = FlightSeconds(fromZoomK);
    flight.active = true;
    flightSerial++;
}

SurveyDivePath SiteSelectionController::FlightPath() const
{
    SurveyDivePath p;
    p.z0 = flight.fromZoomK;
    p.z1 = flight.ratio;
    p.fromXKm = flight.fromCamXKm;
    p.fromYKm = flight.fromCamYKm;
    p.targetXKm = flight.targetXKm;
    p.targetYKm = flight.targetYKm;
    return p;
}

bool SiteSelectionController::NextDivePath(SurveyDivePath* out) const
{
    const SurveyCursor* c = Cursor();
    if (level <= 0 || AtSiteRung() || flight.active || founded || panning || !c
        || c->footprintKm <= 0.0)
        return false;
    // As BeginDescentZoom would set it, from the view as it is.
    out->z0 = zoomK;
    out->z1 = (float)(c->windowSpanKm / c->footprintKm);
    out->fromXKm = camXKm;
    out->fromYKm = camYKm;
    out->targetXKm = c->offsetXKm;
    out->targetYKm = c->offsetYKm;
    return true;
}

float SurveyDiveProgressAt(const SurveyDivePath& p, float zoom)
{
    if (p.z1 <= p.z0 * 1.0001f) return 1.0f;
    return std::clamp(std::log(zoom / p.z0) / std::log(p.z1 / p.z0), 0.0f, 1.0f);
}

void SurveyDiveCamAtZoom(const SurveyDivePath& p, float zoom, double* camXKm, double* camYKm)
{
    float e = SurveyDiveProgressAt(p, zoom);
    double keep = (1.0 - e) * p.z0 / std::max(zoom, 1e-6f);  // of the target's starting screen offset
    *camXKm = p.targetXKm - (p.targetXKm - p.fromXKm) * keep;
    *camYKm = p.targetYKm - (p.targetYKm - p.fromYKm) * keep;
}

void SiteSelectionController::AdvanceFlight(float dt)
{
    // A stalled frame moves the flight on a tenth of a second at most:
    // reset to a 60th, a machine that draws a frame a second (a software
    // rasteriser building the dive's ground) flew one dive for minutes.
    if (dt <= 0.0f) dt = 1.0f / 60.0f;                  // the first frame
    dt = std::min(dt, 0.1f);
    flight.t += dt / flight.seconds;
    float t = std::clamp(flight.t, 0.0f, 1.0f);
    float e = t * t * (3.0f - 2.0f * t);               // smoothstep

    if (flight.kind == 1)
    {
        // Leaving the globe: turn and zoom rather than pan and zoom, and
        // drive the rotation from the zoom so the target falls straight to
        // the centre instead of swinging out and coming back.
        double zoom = flight.fromGZoom *
                      std::pow(flight.toGZoom / flight.fromGZoom, (double)e);
        double k = 1.0 - (1.0 - e) * (flight.fromGZoom / zoom);
        double dLon = flight.toLon - flight.fromLon;
        while (dLon > 180.0) dLon -= 360.0;            // take the short way round
        while (dLon < -180.0) dLon += 360.0;

        OrbitalCamera cam;
        cam.subLatDeg = flight.fromLat + (flight.toLat - flight.fromLat) * k;
        cam.subLonDeg = flight.fromLon + dLon * k;
        cam.zoom = zoom;
        flight.gLat = cam.subLatDeg;
        flight.gLon = cam.subLonDeg;
        flight.gZoom = zoom;
        SetOrbitalCamera(cam);          // held to ORBITAL_ZOOM_MAX
    }
    else if (flight.kind == 4)
    {
        // Out to the globe, the zoom in log space, from the view's centre
        // to the window's.
        flight.gZoom = flight.fromGZoom *
                       std::pow(flight.toGZoom / flight.fromGZoom, (double)e);
        double dLon = flight.toLon - flight.fromLon;
        while (dLon > 180.0) dLon -= 360.0;
        while (dLon < -180.0) dLon += 360.0;
        flight.gLat = flight.fromLat + (flight.toLat - flight.fromLat) * e;
        flight.gLon = flight.fromLon + dLon * e;
        OrbitalCamera cam;
        cam.subLatDeg = flight.gLat;
        cam.subLonDeg = flight.gLon;
        cam.zoom = flight.gZoom;
        SetOrbitalCamera(cam);
    }
    else
    {
        // Zoom interpolates in log space: a linear ramp between 1x and 8x
        // spends most of its time already deep and reads as a lurch. The
        // camera centre follows the zoom, not the clock, so the
        // destination's screen offset falls straight to zero.
        float z0 = flight.fromZoomK;
        float zoom = (flight.kind == 3) ? flight.ratio * std::pow(z0 / flight.ratio, e)
                                        : z0 * std::pow(flight.ratio / z0, e);
        flight.zoomK = zoom;
        SurveyDiveCamAtZoom(FlightPath(), zoom, &flight.camXKm, &flight.camYKm);
    }

    if (flight.t >= 1.0f) flight.active = false;
}

void SiteSelectionController::LandFlight()
{
    if (flight.kind == 1)
    {
        region = flight.region;
        claimed = true;
        descent = MakeSurveyDescent(flight.toLat, flight.toLon);
        descent.levels[1] = MakeSurveyCursor(1, flight.toLat, flight.toLon);
        descent.depth = 2;
        level = 1;
    }
    else if (flight.kind == 2)
    {
        SurveyDescend(&descent);
        level++;
    }
    // Kinds 3 and 4 ascended as they began: they land on the rung they
    // flew over.
    flight.kind = 0;
    flight.active = false;
    landed = true;
    ArriveAtRung();
}
