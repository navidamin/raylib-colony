#ifndef SURVEY_CURSOR_H
#define SURVEY_CURSOR_H

// The survey cursor and the descent ladder it walks.
//
// Design: docs/design/site-selection/site-selection-master-design.md
//
// One idea carries the whole interaction: at every zoom level the
// cursor is the FOOTPRINT OF THE LEVEL BELOW. It is always "the thing
// you are about to enter", so descending is picking, not just moving
// the camera. Three levels, from the whole disc down to the 1.5 km patch
// the base actually sits on.
//
// This module is deliberately free of game and render code — it is pure
// geometry (screen <-> km <-> lat/lon, grid snapping, descent stack), so
// the game and the lunar_map instrument can share one implementation
// instead of drifting apart.

#include "raylib.h"

// ---------------------------------------------------------------------------
// The ladder
// ---------------------------------------------------------------------------

// THE level ladder. There is exactly one, and this is it:
//
//   level  name      window                     cursor              question
//   1      ORBITAL   the globe (3000 km usable) 200 km, snapped     which economy?
//   2      DISTRICT  200 km                     25 km, snapped      which mix?
//   3      SITE      25 km                      1.5 km, free        which ground?
//
// The descent zooms 15x then 8x, and every cursor is the window of the
// level below, so what you frame is what you arrive in. The site cursor is
// the base's own footprint; clicking it founds the colony. The design is
// docs/design/site-selection/README.md.
//
// Not levels, though they are easy to confuse with them: the game's
// Planet / Colony / Sect views (100 / 25 / 5 km, the views AFTER a colony
// exists), the terrain chain's internal steps (terrain_synthesis.cpp), and
// the crater bench's free zoom (prototypes/). Four other ladders lived
// beside this one until 2026-09-23 -- graveyard entry 10.
//
// Level 1 is projected (OrbitalPickToLatLon), not a top-down km window, so
// its span is nominal: the part of the disc that can actually be picked
// on. Ground within ~15% of the limb is too foreshortened to aim at, so
// the usable width is ~86% of the diameter.
//
// Three levels, and it was five. A 500 km REGIONAL rung went because the
// region card freezes at level 1, so it had nothing new to read; LOCALITY
// (a 25 km window choosing a 5 km cell) merged into SITE because choosing
// a cell and then placing inside it is one decision wearing two framings.
// survey_cursor_test fails if this count changes, and says what else has
// to change with it.
const int SURVEY_LEVEL_COUNT = 3;

// The base's own footprint: what the site cursor IS, and the size the
// buildable verdict is measured over. It is about 6% of the site
// window, deliberately under the band below: the band keeps a cursor
// you are choosing BETWEEN cells with readable, and this one is a
// placement, so drawing it larger would misreport the ground the
// verdict actually covers.
const double SURVEY_BUILD_FOOTPRINT_KM = 1.5;
const double SURVEY_MOON_DIAMETER_KM = 3474.8;
const double SURVEY_ORBITAL_USABLE_KM = 3000.0;

struct SurveyLevelDef
{
    const char* name;
    double windowSpanKm;     // the view's extent
    double footprintKm;      // the cursor = the next level's window
    bool snapToGrid;         // navigation levels snap; the site level does not
};

// The table above, index 0..SURVEY_LEVEL_COUNT-1.
const SurveyLevelDef* GetSurveyLadder();

// The cursor:window ratio band from the design. Below the floor the
// cursor is a dot and its readout is unreadable; above the ceiling
// there is nothing left to choose between. The floor was 15% until
// 2026-09-02: the 8x district rung puts its 25 km cursor at 12.5% of
// the 200 km window, so it is 12% now.
const double SURVEY_CURSOR_MIN_RATIO = 0.12;
const double SURVEY_CURSOR_MAX_RATIO = 0.30;

// How far a level may zoom in, as a multiple of its own window.
//
// Zooming reads the ground; it does not change rung. The ceiling is the
// zoom at which the cursor fills the TOP of the band above -- past that
// the cursor is most of the screen and there is nothing left to choose
// between. The site level is a special case: it does not zoom at all,
// because its cursor is already the base's footprint and its window is
// already the ground being chosen within.
//
// The useful consequence is that the tightest view a level can reach is
// still wider than the window of the level below it, so no amount of
// scrolling arrives at a neighbouring level's picture. Crossing a rung
// is a click. survey_cursor_test checks that this holds for every rung.
double SurveyZoomMax(int level);

// One wheel notch.
const double SURVEY_ZOOM_NOTCH = 1.25;

// How far a level may zoom OUT, as a multiple of its own window.
//
// There is nothing free here: the camera already frames the window's full
// WIDTH, so the only unshown ground is above and below and zooming out
// needs both axes at once. A wider view means a wider WINDOW, built for
// it, spending the same texture budget on more ground -- which is why
// this is a design constant and not a function of the screen.
//
// Bounded by the rung above, the mirror of SurveyZoomMax: the widest view
// stays well inside the window above, so no amount of scrolling reaches a
// neighbour's picture from either direction.
double SurveyZoomMin(int level);

// ---------------------------------------------------------------------------
// Cursor state
// ---------------------------------------------------------------------------

// A window on the moon plus the cursor inside it. The cursor offset is
// stored in km relative to the window centre (not in pixels), so it
// survives a resize and is meaningful without a viewport.
struct SurveyCursor
{
    int level = 0;                  // 0-based index into the ladder
    double windowSpanKm = 0.0;
    // How much ground is on screen, per axis, which is not the rung's
    // nominal span: a wide screen shows spanKm down and spanKm * aspect
    // across, and zooming out shows more of both. The instrument states
    // these because only it knows the screen and the zoom -- deriving
    // them from the viewport does not work, since LadderViewport is a
    // square of side screenH and would just hand back windowSpanKm.
    // Either left at 0 means "the window", which is what an unwidened,
    // unzoomed caller wants.
    double reachAcrossKm = 0.0;
    double reachDownKm = 0.0;
    // Where that reach is centred, east / north of the window centre: the
    // middle of the screen once the view has been zoomed about the pointer.
    double reachCentreXKm = 0.0;
    double reachCentreYKm = 0.0;
    double windowLatDeg = 0.0;      // window centre on the moon
    double windowLonDeg = 0.0;
    double footprintKm = 0.0;
    double offsetXKm = 0.0;         // cursor centre, east of window centre
    double offsetYKm = 0.0;         // cursor centre, north of window centre
    bool snapToGrid = true;
};

// Build the cursor for a ladder level, centred on the given ground.
SurveyCursor MakeSurveyCursor(int level, double windowLatDeg,
                              double windowLonDeg);

// Real coordinates of the cursor centre.
void SurveyCursorLatLon(const SurveyCursor& cursor,
                        double* latDeg, double* lonDeg);

// ---------------------------------------------------------------------------
// Screen mapping
// ---------------------------------------------------------------------------

// The rect the window span is drawn into: north up, window centre at
// the rect centre, and the span mapped onto the rect's SMALLER
// dimension. In practice callers pass a square -- the centred square of
// side min(screenW, screenH) -- which is what keeps the whole window
// visible at any aspect ratio. Passing a non-square rect still behaves:
// the span fills the short axis and the long axis simply shows more
// ground, but the cursor is clamped to the square the span occupies.
struct SurveyViewport
{
    float x = 0.0f;         // viewport origin in screen pixels
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

// Pixels per km for a window drawn in this viewport.
float SurveyPixelsPerKm(const SurveyViewport& viewport, double spanKm);

// Screen point -> km offset from the window centre (east, north).
void SurveyScreenToOffsetKm(const SurveyViewport& viewport, double spanKm,
                            float screenX, float screenY,
                            double* offsetXKm, double* offsetYKm);

// The inverse.
void SurveyOffsetKmToScreen(const SurveyViewport& viewport, double spanKm,
                            double offsetXKm, double offsetYKm,
                            float* screenX, float* screenY);

// Real coordinates -> km offset in this cursor's window. The inverse of
// SurveyCursorLatLon, for aiming the cursor at a known place (a target
// site, an existing colony) rather than at the mouse.
void SurveyLatLonToOffsetKm(const SurveyCursor& cursor,
                            double latDeg, double lonDeg,
                            double* offsetXKm, double* offsetYKm);

// Where the cursor is drawn.
Rectangle SurveyCursorRect(const SurveyCursor& cursor,
                           const SurveyViewport& viewport);

// Move the cursor to follow the mouse: maps the screen point into the
// window, snaps it to the level's grid if the level snaps, and clamps
// it so the footprint stays wholly inside the window.
void SurveyCursorTrack(SurveyCursor* cursor, const SurveyViewport& viewport,
                       float screenX, float screenY);

// ---------------------------------------------------------------------------
// Descent stack
// ---------------------------------------------------------------------------

// Descent is reversible and free, so the path is a STACK rather than a
// single position: ascending restores the parent view with its cursor
// exactly where the player left it. Backing out of one region to try its
// neighbour must not reset the whole descent.
struct SurveyDescent
{
    SurveyCursor levels[SURVEY_LEVEL_COUNT];
    int depth = 1;          // number of levels on the stack, >= 1
};

// Start at the orbital level, looking at the given ground.
SurveyDescent MakeSurveyDescent(double latDeg, double lonDeg);

SurveyCursor* SurveyCurrent(SurveyDescent* descent);
const SurveyCursor* SurveyCurrent(const SurveyDescent* descent);

// Enter the region under the cursor. The child window is centred on the
// cursor centre, so the ground under the cursor expands to fill the
// frame. Returns false at the deepest level (there is nothing below the
// site level but the build itself).
bool SurveyDescend(SurveyDescent* descent);

// Back out one level. Returns false at the orbital level.
bool SurveyAscend(SurveyDescent* descent);

#endif // SURVEY_CURSOR_H
