#ifndef SITE_SELECTION_CONTROLLER_H
#define SITE_SELECTION_CONTROLLER_H

// The descent's state machine: which rung, what is under the pointer,
// what the verdict is, what a click does, and the flights between rungs.
//
// No GL and no drawing. The game and lunar_map each draw what this says
// in their own way, and the headless harnesses drive it with a scripted
// SurveyInput. Per frame:
//
//     controller.Update(input, screenW, screenH, dem, statsWindow);
//     if (controller.FlightActive() || controller.LandedThisFrame()) draw the flight / rebuild ground
//     else                               draw the rung
//     controller.Commit();               apply the click / escape decided in Update
//
// Update reads; Commit changes rung. Drawing sits between them so a frame
// shows the state the input was judged against, the IMGUI way.
//
// Design: docs/design/site-selection/site-selection-master-design.md

#include "raylib.h"

#include "region_identity.h"
#include "site_verdict.h"
#include "survey_cursor.h"
#include "survey_input.h"

class LolaDem;
struct LolaWindow;

// Which region-card row a pointer is over, given where the card is drawn.
// Layout constants come from site_selection_constants.h.
const char* SurveyRegionCardHintAt(Vector2 pointer, int cardX, int cardY, int cardW);

// The rect a rung's window is drawn into: the centred square of side
// screenH, because the span maps onto the screen HEIGHT.
SurveyViewport SurveyLadderViewport(int screenW, int screenH);

// Where the cards, the prompt strip and the BACK button sit on a screen
// of this size, and which of them the pointer is over. One function,
// used by whoever draws and whoever hit-tests, so a click on a card row
// can never be read as a click on the ground.
struct SurveyLayout
{
    Vector2 pointer = { 0.0f, 0.0f };    // the pointer the layout was computed for
    bool narrow = false;
    int cardW = SURVEY_CARD_W;
    int regionX = 16;
    int regionY = SURVEY_CARD_TOP;
    bool fullRegionCard = true;          // else a name strip (narrow, below the globe)
    int levelX = 0;
    int levelY = SURVEY_CARD_TOP;
    Rectangle backBtn = { 0.0f, 0.0f, 0.0f, 0.0f };
    bool backShown = false;
    Rectangle strip = { 0.0f, 0.0f, 0.0f, 0.0f };
    const char* hintKey = nullptr;       // region-card row under the pointer
    bool pointerOnStrip = false;
    bool pointerOnBack = false;
    // Over a card: the click is the card's, not the ground's. A click there
    // used to fall through, and at the site rung could found a colony
    // under the card where the player could not see the cursor.
    bool pointerOnCard = false;
    // The ground under the pointer is inside the polar cap the frames
    // cannot draw yet (SITE_POLAR_FRAME_LAT_DEG): claims there are
    // refused, and the strip says why.
    bool polarBlocked = false;
    // The globe is drifting (level 1, a right-click's doing).
    bool globeSpin = false;
};
SurveyLayout ComputeSurveyLayout(int screenW, int screenH, Vector2 pointer,
                                 int level, bool founded);

// A dive (a flight into the cursor, kind 2): from the view at zoom z0,
// centred at `from`, to the cursor's window at zoom z1, centred at
// `target` (km east/north in the rung's window). The zoom climbs in log
// space and the camera follows the zoom, not the clock, so the path can be
// drawn ahead: where the camera is at any zoom on it.
struct SurveyDivePath
{
    float z0 = 1.0f, z1 = 1.0f;
    double fromXKm = 0.0, fromYKm = 0.0;
    double targetXKm = 0.0, targetYKm = 0.0;
};
// 0..1 along the path's log zoom.
float SurveyDiveProgressAt(const SurveyDivePath& p, float zoom);
// The camera centre at a zoom on the path: the target's screen offset
// falls straight to zero.
void SurveyDiveCamAtZoom(const SurveyDivePath& p, float zoom, double* camXKm, double* camYKm);

class SiteSelectionController
{
public:
    SiteSelectionController();

    // dem may be nullptr (no verdict, highland identity). statsWindow is
    // an elevation window covering the current rung, for the level card's
    // ground statistics; nullptr leaves them zero.
    void Update(const SurveyInput& input, int screenW, int screenH,
                const LolaDem* dem, const LolaWindow* statsWindow);

    // Apply what Update decided the click or escape does. Returns true if
    // the rung changed (the caller rebuilds its ground).
    bool Commit();

    // Back to the globe, unclaimed. What Esc does after founding.
    void ResetToOrbit();

    // ---- where we are -------------------------------------------------
    int Level() const { return level; }                 // 0 globe .. SITE_LEVELS-1
    bool AtSiteRung() const { return level == SURVEY_LEVEL_COUNT - 1; }
    bool Claimed() const { return claimed; }
    const RegionIdentity& Region() const { return region; }
    bool Founded() const { return founded; }
    // Where the base was founded, valid once Founded().
    double FoundLat() const { return foundLat; }
    double FoundLon() const { return foundLon; }
    const TerrainBuildability& FoundBuildability() const { return foundB; }

    const SurveyDescent& Descent() const { return descent; }
    const SurveyCursor* Cursor() const;
    SurveyCursor* CursorMut();

    // ---- dragging the ground (a window rung) ---------------------------
    // While the button is down the view slides by the pan, km east/north;
    // on release the window itself moves there.
    bool Panning() const { return panning; }
    double PanXKm() const { return panXKm; }
    double PanYKm() const { return panYKm; }
    // Where the middle of the screen is on the moon: the window centre,
    // moved by the zoom and the drag.
    void ViewCentreLatLon(double* latDeg, double* lonDeg) const;

    // ---- zoom within the rung -----------------------------------------
    float ZoomK() const { return zoomK; }
    double CamXKm() const { return camXKm; }
    double CamYKm() const { return camYKm; }
    const SurveyViewport& Viewport() const { return viewport; }

    // ---- under the pointer, this frame ----------------------------------
    bool OnGround() const { return onGround; }
    double HoverLat() const { return hoverLat; }
    double HoverLon() const { return hoverLon; }
    const RegionIdentity& Hover() const { return hover; }
    // The card is fixed from the claim; before claiming it previews.
    const RegionIdentity& Shown() const { return claimed ? region : hover; }
    bool TouchStyle() const { return touchStyle; }
    bool PointerJumped() const { return pointerJumped; }
    bool PointerMovedThisFrame() const { return pointerMoved; }

    // ---- measured, this frame -------------------------------------------
    const GroundStats& Ground() const { return ground; }
    bool HaveVerdict() const { return haveVerdict; }
    const TerrainBuildability& Buildability() const { return buildability; }
    const PlacementVerdict& Verdict() const { return verdict; }

    // ---- flights ----------------------------------------------------------
    bool FlightActive() const { return flight.active; }
    // 1 = leaving the globe (the orbital camera is driven directly),
    // 2 = diving into the cursor on a window rung,
    // 3 = flying back up out of the rung just left (Esc): the dive run
    //     backwards, on the rung it lands on,
    // 4 = flying back out of the district to the globe (Esc).
    int FlightKind() const { return flight.kind; }
    float FlightT() const { return flight.t; }
    // For kind 2: how far past the rung's window the camera has pushed
    // (1 = the whole window), and where its centre is, km east/north.
    float FlightZoomK() const { return flight.zoomK; }
    double FlightCamXKm() const { return flight.camXKm; }
    double FlightCamYKm() const { return flight.camYKm; }
    // Kind 2's whole path (SurveyDivePath), for drawing ahead of it. Kind
    // 3 flies the same kind of path the other way: z1 is where it starts
    // (the rung left, in this rung's zoom) and z0 = 1 where it lands.
    SurveyDivePath FlightPath() const;
    // How far along the path's zoom the camera is, 0..1 in log zoom: kind
    // 2 climbs from 0 to 1, kind 3 falls from 1 to 0.
    float FlightProgress() const { return SurveyDiveProgressAt(FlightPath(), flight.zoomK); }
    // Counts the flights begun, so a drawer can tell a new one.
    int FlightSerial() const { return flightSerial; }
    // Kinds 1 and 4: the globe's camera this frame. Unlike the orbital
    // camera it is not held to ORBITAL_ZOOM_MAX, so the flight meets the
    // district at the district's own scale on any screen.
    void FlightGlobeView(double* subLatDeg, double* subLonDeg, double* zoom) const
    {
        *subLatDeg = flight.gLat;
        *subLonDeg = flight.gLon;
        *zoom = flight.gZoom;
    }
    // Kinds 1 and 4: the district the flight lands on or leaves, and (4)
    // the zoom it was left at. False for the other kinds.
    bool FlightDistrict(SurveyCursor* out, float* zoomK) const;
    // Kinds 1 and 4: the globe's zoom at which the district is drawn.
    double FlightDistrictGlobeZoom() const
    {
        return (flight.kind == 4) ? flight.fromGZoom : flight.toGZoom;
    }
    // On the globe: where the pointer has rested a moment, the globe still
    // under it -- the claim a click there makes, so the renderer can build
    // the district ahead. A click within a few pixels of the rest (a
    // finger's second tap) claims exactly this place. False anywhere else.
    bool GlobeRestPoint(double* latDeg, double* lonDeg) const;
    // The dive a click would fly from here, now: on a window rung above
    // the site, still, not dragged. False anywhere else.
    bool NextDivePath(SurveyDivePath* out) const;
    // The flight ended this frame and the rung changed underneath it.
    bool LandedThisFrame() const { return landed; }
    // Esc out of a window rung flies back up (kind 3) instead of jumping.
    // Off by default: a drawer must be able to draw kind 3 (the game's
    // can; lunar_map's cannot, and stays instant).
    void SetAscentFlies(bool on) { ascentFlies = on; }
    // Commit changed the rung this frame (including a reset).
    bool RungChangedThisFrame() const { return rungChanged; }

private:
    struct Flight
    {
        bool active = false;
        int kind = 0;
        float t = 0.0f;
        float seconds = 1.0f;
        // kind 1
        RegionIdentity region;
        double toLat = 0.0, toLon = 0.0;
        double fromLat = 0.0, fromLon = 0.0;
        double fromGZoom = 1.0, toGZoom = 1.0;
        double gLat = 0.0, gLon = 0.0, gZoom = 1.0;    // kinds 1 and 4, this frame
        // kind 4
        SurveyCursor left;                  // the district left, as it was
        // kind 2
        float ratio = 1.0f;                 // fromSpan / toSpan
        double targetXKm = 0.0, targetYKm = 0.0;
        float zoomK = 1.0f;
        double camXKm = 0.0, camYKm = 0.0;
        float fromZoomK = 1.0f;             // the view the dive leaves
        double fromCamXKm = 0.0, fromCamYKm = 0.0;
    };

    enum class Pending { NONE, CLAIM, DESCEND, FOUND, ASCEND, RESET };

    void BeginGlobeDescent(double targetLat, double targetLon, double districtKm);
    void BeginDescentZoom(double targetXKm, double targetYKm,
                          double fromSpanKm, double toSpanKm);
    void BeginAscentZoom(float fromZoomK, double fromXKm, double fromYKm);
    void BeginGlobeAscent(const SurveyCursor& left, float leftZoomK,
                          double viewLat, double viewLon);
    void AdvanceFlight(float dt);
    void LandFlight();
    void ArriveAtRung();
    void PullGlobeOut();
    void MoveWindowByPan(const LolaDem* dem);

    int level = 0;
    bool claimed = false;
    RegionIdentity region;
    SurveyDescent descent;
    bool founded = false;
    double foundLat = 0.0, foundLon = 0.0;
    TerrainBuildability foundB;

    float zoomK = 1.0f;
    double camXKm = 0.0, camYKm = 0.0;
    SurveyViewport viewport;

    bool pressOnGround = false;     // the button went down on the ground
    Vector2 pressAt = { 0.0f, 0.0f };
    bool panning = false;           // ...and has travelled: a drag
    double panXKm = 0.0, panYKm = 0.0;

    bool havePointer = false;
    Vector2 lastPointer = { 0.0f, 0.0f };
    bool pointerJumped = false;
    bool pointerMoved = false;
    bool touchStyle = false;

    bool onGround = false;
    double hoverLat = 0.0, hoverLon = 0.0;
    RegionIdentity hover;

    GroundStats ground;
    bool haveVerdict = false;
    TerrainBuildability buildability;
    PlacementVerdict verdict;

    Flight flight;
    int flightSerial = 0;
    bool ascentFlies = false;
    int lastScreenW = 0, lastScreenH = 0;      // Update's, for the flights Commit begins
    // The globe's rest (GlobeRestPoint): where the pointer stopped, the
    // camera then, how long it has stayed, and the ground under it.
    Vector2 restPointer = { -1.0e6f, -1.0e6f };
    double restCamLat = 0.0, restCamLon = 0.0, restCamZoom = 0.0;
    float restS = 0.0f;
    bool restOnGround = false;
    double restLat = 0.0, restLon = 0.0;
    bool landed = false;
    bool rungChanged = false;

    Pending pending = Pending::NONE;
    bool pendingInstant = false;
    bool pendingReport = false;
};

#endif // SITE_SELECTION_CONTROLLER_H
