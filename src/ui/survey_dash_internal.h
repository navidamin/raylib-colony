/* survey_dash_internal.h -- what the console's own files share, and nothing
 * outside src/ui/survey_dash*.c and the dash_*.c it is built from should
 * include.
 *
 * survey_dash.c keeps the console's state, its phases and its input.
 * dash_stage.c draws the stage's furniture -- the tool dock, the delineation
 * button, the phase pill, the ticker and the log it opens.
 * dash_column.c draws the right-hand column: the DRILL and MAP tabs, the
 * well and its telemetry, the knowledge map, and the phase button.
 * dash_overlay.c draws everything that floats over the block -- the cursor
 * tag, the drill cursor and the grab hand, the core barrels and their card,
 * the block's height log -- and places all of it by one rule (DashPlace). */
#ifndef SURVEY_DASH_INTERNAL_H
#define SURVEY_DASH_INTERNAL_H

#include "survey_dash.h"
#include "c2d.h"

#ifndef PI
#define PI 3.14159265358979323846f
#endif
#define RGBA8(r,g,b,a) ((Color){(r),(g),(b),(unsigned char)((a)*255.0f)})

/* A3: DOCK, STAGE, COLUMN -- the block first.
 *
 * The three panes (rack | block + log | drill bar) gave the block the middle
 * third and spent the rest on instruments that are only read at one moment of
 * the loop each. A3 (the design canvas's chosen direction) turns that round:
 *
 *      dock    a slim column of tool bays, the drill lit
 *      stage   the block, large, with its ruler; the delineation as a button
 *              at the top left, the hole's phase as a pill at the top right,
 *              and the log as a one-line ticker along the foot
 *      column  DRILL | MAP tabs: the drill well and its telemetry, or the
 *              knowledge map seen from above -- whichever the loop is at
 *
 * The artboards are 1280 wide; this canvas is 1536, so every artboard pixel
 * is 1.2 units here. 1536 = 92 + 1120 + 324. */
#define DOCK_W    92.0f
#define COL_W    324.0f
#define STAGE_X   DOCK_W
#define STAGE_W   ((float)SURVEY_DASH_DESIGN_W - DOCK_W - COL_W)
#define COL_X     (STAGE_X + STAGE_W)

/* the column's own margins, and what is left between them */
#define COL_PAD_X 22.0f
#define COL_PAD_Y 20.0f
#define COL_IN_X  (COL_X + COL_PAD_X)
#define COL_IN_W  (COL_W - COL_PAD_X * 2.0f)

/* down the column: the tabs, then (DRILL) the status row, the well and the
 * telemetry, and the phase button pinned at the foot under both tabs */
#define TABS_Y     COL_PAD_Y
#define TABS_H     40.0f
#define CTRL_ROW_Y (TABS_Y + TABS_H + 16.0f)
#define CTRL_ROW_H 34.0f
#define PHASE_BTN_H 56.0f
#define PHASE_BTN_Y ((float)SURVEY_DASH_DESIGN_H - COL_PAD_Y - PHASE_BTN_H)
#define TELE_H     134.0f
#define TELE_Y     (PHASE_BTN_Y - 20.0f - TELE_H)
#define WELL_Y     (CTRL_ROW_Y + CTRL_ROW_H + 12.0f)
#define WELL_H     (TELE_Y - 16.0f - WELL_Y)

/* (MAP) the map, square, the full width of the column */
#define MAP_HEAD_Y (TABS_Y + TABS_H + 18.0f)
#define MAP_Y      (MAP_HEAD_Y + 26.0f)
#define MAP_S      COL_IN_W
#define MAP_LEGEND_Y (MAP_Y + MAP_S + 22.0f)
#define MAP_LIST_Y (MAP_LEGEND_Y + 30.0f)
#define MAP_ROW_H  24.0f

/* the stage's furniture */
#define STAGE_PAD 24.0f
#define DELIN_X   (STAGE_X + STAGE_PAD)
#define DELIN_Y   18.0f
#define DELIN_W   356.0f
#define DELIN_H   124.0f
#define PILL_Y    DELIN_Y
#define PILL_H    40.0f
#define PILL_R    (STAGE_X + STAGE_W - STAGE_PAD)      /* its right edge */
#define TICK_X    (STAGE_X + 28.0f)
#define TICK_W    (STAGE_W - 56.0f)
#define TICK_H    56.0f
#define TICK_Y    ((float)SURVEY_DASH_DESIGN_H - 22.0f - TICK_H)

/* THE LOG, OPENED, rises out of the ticker over the foot of the stage. It is
 * read between holes, not during one, so it folds -- the same call the
 * resource statement made. */
#define LOG_H     300.0f
#define LOG_X     TICK_X
#define LOG_W     TICK_W
#define LOG_Y     (TICK_Y - 10.0f - LOG_H)

/* the dock's bays */
#define DOCK_BAY   62.0f
#define DOCK_BAY_X ((DOCK_W - DOCK_BAY) * 0.5f)
#define DOCK_BAY_Y0 46.0f
#define DOCK_BAY_GAP 12.0f
#define DOCK_NAME_H 18.0f

/* THE BLOCK AND ITS RULER ARE CENTRED AS ONE, in the room the stage leaves
 * between the delineation button and the ticker. The ruler stands off the
 * block's right edge, so the block sits DASH_BLOCK_DX left of the stage's
 * middle; DASH_BLOCK_DY down, so the tallest core barrel stays clear of the
 * button above. */
#define STAGE_TOP     (DELIN_Y + DELIN_H + 8.0f)
#define STAGE_BOT     (TICK_Y - 8.0f)
#define DASH_BLOCK_DX (-44.0f)
#define DASH_BLOCK_DY 12.0f
#define DASH_BLOCK_CX (STAGE_X + STAGE_W * 0.5f + DASH_BLOCK_DX)
#define DASH_BLOCK_CY ((STAGE_TOP + STAGE_BOT) * 0.5f + DASH_BLOCK_DY)

/* The block's size on the stage. It was 0.34 in a pane 744 wide; the stage
 * is half as wide again and the block is what it is for.
 *
 * THE VIEW IS FIXED BUT FOR YAW. The block turns about its vertical axis
 * and nothing else: no zoom, no tilt. Every depth reading on it -- the
 * height log, the stretch, the cutaway -- is read at this one tilt, and a
 * view that moved in three ways gave three ways to lose the thread (see the
 * graveyard, console-block-zoom-and-tilt.md). */
#define DASH_BLOCK_ZOOM  0.49f
#define DASH_BLOCK_PITCH 0.42f

/* the rect inside which a drag rotates the block: the stage, less its
 * furniture */
#define DASH_BLOCK_X0 (STAGE_X + 20.0f)
#define DASH_BLOCK_Y0 STAGE_TOP
#define DASH_BLOCK_X1 (STAGE_X + STAGE_W - 20.0f)
#define DASH_BLOCK_Y1 STAGE_BOT

/* The tip reticle's radius, as a fraction of the block's width: about the
 * size the target mark it replaced read at, with its ticks clear of the
 * drill's point. */
#define DASH_TIP_RETICLE_R 0.10f

/* How long the model takes a hole in, with the cut still open: the beds
 * morph, the fog lifts, the delineation climbs. Then the cavity closes over
 * DASH_CLOSE_S -- slowly at first, gathering speed, shut at the end -- and
 * the whole block is back. */
#define DASH_REVEAL_S 3.0f
#define DASH_CLOSE_S  2.0f

/* Core barrels: sized to be seen. At 5.5 wide and 18-46 tall the first cut
 * was a faint dashed sliver on the bright cap, and the playtest could not
 * find it. */
#define DASH_BARREL_RW 9.0f
#define DASH_BARREL_RISE_S 0.4f        /* a new barrel rising out of its collar */

#define DASH_RULER_TICKS (DRILL_STRATA_COUNT + 1)

/* the one block geometry, shared by every console (survey_dash.c owns it) */
extern Holo3DModel *g_dashModel;

static inline float Clampf01v(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

typedef struct DashBarrel { float cx, gy, top, rw, rh; } DashBarrel;

/* ---- survey_dash.c: phases and geometry the overlays read ------------- */
bool         DashCutActive(const SurveyDashState *s);
bool         DashClosing(const SurveyDashState *s);
bool         DashInStage(Vector2 p);
const char  *DashBedAt(const SurveyDashState *s, float screenY);
float        DashStretchMetres(const SurveyDashState *s, Vector2 pt);
const DashDepth *DashRuler(void);
void         DashCutPoint(const SurveyDashState *s, float *u, float *v);
float        DashRevealF(const SurveyDashState *s);   /* 1 when no reveal runs */
/* the monitor's reading this frame: climbs with the fog during a reveal */
float        DashDelinNow(const SurveyDashState *s, const char **tier, bool *measured);

/* ---- dash_stage.c ------------------------------------------------------ */

/* THE DOCK: one bay per tool slot, the selected one lit. An unbuilt tool is
 * a dashed bay with a lock -- a bay you have no tool for yet. */
void      DashDock_Draw(const SurveyDashState *s);
int       DashDock_Hit(const SurveyDashState *s, Vector2 p);   /* a built tool's slot, or -1 */

/* THE DELINEATION, AS A BUTTON: the reading, and the way to the map. */
void      DashDelin_Draw(const SurveyDashState *s);
bool      DashDelin_Over(Vector2 p);

/* where the hole is in its life, top right of the stage */
void      DashPill_Draw(const SurveyDashState *s);

/* THE TICKER: the newest log line, the core count, and LOG to open the rest */
void      DashTicker_Draw(SurveyDashState *s);
bool      DashTicker_OverLogBtn(Vector2 p);
bool      DashLog_Over(const SurveyDashState *s, Vector2 p);   /* the open log */

/* ---- dash_column.c ----------------------------------------------------- */

typedef enum { DASH_TAB_DRILL = 0, DASH_TAB_MAP = 1 } DashTab;

/* THE COLUMN FOLLOWS THE LOOP: the map while a site is being chosen, the
 * drill from the moment one is taken. Only on a change of phase, so a tab
 * the player picked stays picked until the hole moves on. */
void      DashColumn_Follow(SurveyDashState *s);
void      DashColumn_Draw(SurveyDashState *s, float dt);
int       DashColumn_TabAt(Vector2 p);                          /* DashTab, or -1 */
bool      DashColumn_OverWell(const SurveyDashState *s, Vector2 p);
float     DashColumn_PickDepth(const SurveyDashState *s, Vector2 p);   /* metres, or -1 */
bool      DashColumn_OverButton(Vector2 p);
bool      DashColumn_ButtonLive(const SurveyDashState *s);
/* CANCEL / ABORT, in the drill tab's status row */
typedef enum { DASH_CTRL_NONE, DASH_CTRL_CANCEL, DASH_CTRL_ABORT } DashCtrl;
DashCtrl  DashColumn_Ctrl(const SurveyDashState *s);
bool      DashOverCtrl(const SurveyDashState *s, Vector2 p);
/* the map's reading at a lattice point (0..1), and the word for it */
float     DashColumn_KnownAt(const SurveyDashState *s, float i, float j);
const char *DashCellWord(float conf);

/* ---- dash_overlay.c ---------------------------------------------------- */

/* Where a floating thing may not go this frame: the rulers. Cleared at the
 * top of SurveyDash_Draw, added to as each ruler is drawn. */
void      DashKeepOut_Clear(void);
void      DashKeepOut_Add(Rectangle r);

/* THE PLACEMENT RULE, for everything that floats. A w x h box beside an
 * anchor: to its right (gap from it), else to its left, whichever overlaps
 * no keep-out and stays in the region; then clamped into the region. y is
 * the caller's. CENTRED instead centres it on the anchor and clamps. */
typedef enum { DASH_PLACE_SIDE, DASH_PLACE_CENTRED } DashPlaceMode;
Vector2   DashPlace(Vector2 anchor, float y, float w, float h, float gap,
                    Rectangle region, DashPlaceMode mode);

/* the ruler beside the block; where it stands, if asked: its x, and its y
   at the surface and at the base of the column */
void      DashDrawHeightLog(float *rx, float *ry0, float *ry1);
DashBarrel DashBarrelOf(const DrillCoreLog *l);
bool      DashBarrelShown(const SurveyDashState *s, int i);
int       DashBarrelAt(const SurveyDashState *s, Vector2 p);
void      DashDrawBarrels(const SurveyDashState *s);
void      DashDrawCoreCard(const SurveyDashState *s, int i);
bool      DashDragging(const SurveyDashState *s);
bool      DashWantsGrab(const SurveyDashState *s);
void      DashDrawCursor(const SurveyDashState *s);
void      DashDrawHoleTag(const SurveyDashState *s);
/* what a floating thing may cover: the stage, less the ticker */
Rectangle DashStageRect(void);

/* ---- shared with the excavation console (exc_dash.c) ------------------
 *
 * The two consoles are one frame with two acts in it: one render surface,
 * one block, one ground. The excavation console is built from the same
 * parts rather than copies of them, so the stage cannot drift. */

/* the process's render surface, after SurveyDash_Init */
C2DSurface *DashSurface(void);
/* carry this ground on the one model, if it is not already */
void      DashApplyGround(int beds, H3DDepthFn fn, void *ctx, int revision,
                          const H3DBedText *text);
/* the knowledge model as the block's fog; ctx is a const DashKnowledge * */
float     DashFogKnow(void *ctx, float u, float v, float depth01);
/* the log, newest first, shared by both consoles */
void      DashLog_PushTo(SurveyDashLog *L, float *scroll, float t, const char *text, const char *tag);
void      DashLog_BindTo(SurveyDashLog *L);
/* the grab hand, and the two-line tag hung off the pointer */
void      DashDrawGrabHand(Vector2 p, bool closed);
void      DashCursorTag(Vector2 at, const char *caption, const char *main, Color mainCol);
/* the ticker, drawn from what it is told: the newest entry, a count on the
   right, and LOG */
void      DashTicker_DrawWith(const DashLogEntry *newest, int logCount, const char *count,
                              bool logOpen, bool logHot);
/* a dock bay: its plate, and the name under a lit one; a lock for one not
   built yet */
void      DashDock_Bay(Rectangle r, bool on, bool hot);
void      DashDock_EmptyBay(Rectangle r);
void      DashDock_BayName(Rectangle r, const char *name);
void      DashRRectFillC(float x, float y, float w, float h, float r, Color c);
void      DashRRectLineC(float x, float y, float w, float h, float r, Color c, float lw);

#endif
