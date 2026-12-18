/* dash_column.c -- the column down the right of the console: DRILL and MAP
 * tabs, and the phase button pinned under both. See survey_dash_internal.h.
 *
 *   DRILL  the hole's status and CANCEL / ABORT, the drill well with its
 *          ruler, and the drill's telemetry
 *   MAP    the knowledge model seen from above, every hole on it, and the
 *          holes as a list
 *
 * THE COLUMN FOLLOWS THE LOOP. While a site is being chosen the map is the
 * thing to read -- where is the ground still unknown -- and from the moment a
 * site is taken the drill is. It switches on a change of phase only, so a tab
 * the player picks stays picked until the hole moves on. */
#include "survey_dash_internal.h"

#include <stdio.h>
#include <math.h>
#include <string.h>

#define A_LINE    RGBA8(0x12, 0x29, 0x3a, 1.0f)
#define A_BRIGHT  RGBA8(0xe6, 0xf7, 0xff, 1.0f)
#define A_LABEL   RGBA8(0xa9, 0xc3, 0xd3, 1.0f)
#define A_DIM     RGBA8(0x7d, 0x9b, 0xb0, 1.0f)
#define A_SOFT    RGBA8(0x8f, 0xd6, 0xff, 1.0f)
#define A_CYAN    RGBA8(0x35, 0xd8, 0xee, 1.0f)
#define A_AMBER   RGBA8(0xff, 0xc8, 0x4d, 1.0f)
#define A_ORANGE  RGBA8(0xff, 0xa4, 0x41, 1.0f)
#define A_RED     RGBA8(0xff, 0x5a, 0x5a, 1.0f)

static bool DashIn(Vector2 p, float x, float y, float w, float h)
{
    return p.x >= x && p.x <= x + w && p.y >= y && p.y <= y + h;
}

/* ---- following the loop ------------------------------------------------ */

void DashColumn_Follow(SurveyDashState *s)
{
    const SurveyDashPhase ph = SurveyDash_Phase(s);
    if ((int)ph == s->colPhase) return;
    switch (ph)
    {
        case SDP_AIM:      s->colTab = DASH_TAB_MAP;   break;
        /* a site taken is a hole begun: the depth being pulled is marked on
           the well's ruler as it moves, and CANCEL lives there */
        case SDP_STRETCH:
        case SDP_PLANNED:
        case SDP_DRILLING: s->colTab = DASH_TAB_DRILL; break;
        case SDP_COMPLETE: break;          /* stays on the drill while it closes */
    }
    s->colPhase = (int)ph;
}

int DashColumn_TabAt(Vector2 p)
{
    if (!DashIn(p, COL_IN_X, TABS_Y, COL_IN_W, TABS_H)) return -1;
    return p.x < COL_IN_X + COL_IN_W * 0.5f ? DASH_TAB_DRILL : DASH_TAB_MAP;
}

/* ======================================================================
 * THE DRILL TAB
 * ==================================================================== */

#define CTRL_H 34.0f
static float DashCtrlW(DashCtrl k) { return k == DASH_CTRL_ABORT ? 108.0f : 100.0f; }

DashCtrl DashColumn_Ctrl(const SurveyDashState *s)
{
    if (s->colTab != DASH_TAB_DRILL) return DASH_CTRL_NONE;
    switch (SurveyDash_Phase(s))
    {
        case SDP_STRETCH:
        case SDP_PLANNED:  return DASH_CTRL_CANCEL;
        case SDP_DRILLING: return DASH_CTRL_ABORT;
        default:           return DASH_CTRL_NONE;
    }
}

bool DashOverCtrl(const SurveyDashState *s, Vector2 p)
{
    const DashCtrl k = DashColumn_Ctrl(s);
    if (k == DASH_CTRL_NONE) return false;
    const float w = DashCtrlW(k);
    return DashIn(p, COL_IN_X + COL_IN_W - w, CTRL_ROW_Y, w, CTRL_H);
}

/* CANCEL takes back a choice and is quiet; ABORT stops work and is red */
static void DashDrawCtrl(const SurveyDashState *s)
{
    const DashCtrl k = DashColumn_Ctrl(s);
    if (k == DASH_CTRL_NONE) return;
    const bool hot = s->pointerIn && DashOverCtrl(s, s->pointer);
    const float w = DashCtrlW(k), h = CTRL_H;
    const float x = COL_IN_X + COL_IN_W - w, y = CTRL_ROW_Y;
    if (k == DASH_CTRL_CANCEL)
    {
        Dash_Button(x, y, w, h, "CANCEL", 13.0f, DASH_BTN_PLAIN, hot, 0.0f);
        return;
    }
    const C2DCorner cr[4] = {{x, y, 7.0f}, {x + w, y, 7.0f}, {x + w, y + h, 7.0f}, {x, y + h, 7.0f}};
    Vector2 v[64];
    const int n = c2d_rpoly_pts(cr, 4, 0.0f, 0.0f, v, 63);
    c2d_fill_poly(v, n, hot ? RGBA8(0x5a, 0x14, 0x14, 1.0f) : RGBA8(0x2a, 0x0c, 0x10, 1.0f));
    v[n] = v[0];
    c2d_polyline(v, n + 1, A_RED, hot ? 1.8f : 1.4f);
    const Color ink = RGBA8(0xff, 0x8a, 0x8a, 1.0f);
    c2d_rect(x + 16.0f, y + h * 0.5f - 5.0f, 10.0f, 10.0f, ink);       /* a stop square */
    c2d_text_tracked(C2D_W700, 13.0f, "ABORT", x + 36.0f, y + h * 0.5f, ink,
                     C2D_ALIGN_LEFT, C2D_BASELINE_MIDDLE, 1.6f);
}

/* the status row: a chip that names the state, and the hole in a line */
static void DashDrawStatus(const SurveyDashState *s)
{
    const SurveyDashPhase ph = SurveyDash_Phase(s);
    const DrillSim *d = &s->drill;
    const int si = (int)s->siteI, sj = (int)s->siteJ;
    const char *word = "IDLE";
    Color ink = A_DIM, fill = RGBA8(0x0c, 0x1c, 0x27, 1.0f);
    char line[48] = "no hole sited";
    switch (ph)
    {
        case SDP_AIM: break;
        case SDP_STRETCH:
            word = "SITED"; ink = A_CYAN; fill = RGBA8(0x06, 0x20, 0x2b, 1.0f);
            snprintf(line, sizeof(line), "%d/%d \xc2\xb7 depth?", si, sj);
            break;
        case SDP_PLANNED:
            word = "READY"; ink = A_AMBER; fill = RGBA8(0x2a, 0x21, 0x09, 1.0f);
            snprintf(line, sizeof(line), "%d m at %d/%d", (int)(d->targetM + 0.5f), si, sj);
            break;
        case SDP_DRILLING:
            word = d->tripping ? "TRIPPING" : "DRILLING"; ink = A_CYAN;
            fill = RGBA8(0x06, 0x20, 0x2b, 1.0f);
            snprintf(line, sizeof(line), "%d / %d m", (int)(d->depthM + 0.5f),
                     (int)(d->targetM + 0.5f));
            break;
        case SDP_COMPLETE:
            if (s->profile.aborted)
            {
                word = "ABORTED"; ink = A_ORANGE; fill = RGBA8(0x2a, 0x18, 0x09, 1.0f);
            }
            else
            {
                word = "LOGGED"; ink = A_CYAN; fill = RGBA8(0x06, 0x20, 0x2b, 1.0f);
            }
            snprintf(line, sizeof(line), "%d m at %d/%d", (int)(d->depthM + 0.5f), si, sj);
            break;
    }
    const float cw = Dash_Chip(COL_IN_X, CTRL_ROW_Y + 6.0f, word, ink, fill);
    /* the line has what is left between the chip and the button; a long one
       is squeezed into it rather than run under the button */
    const DashCtrl k = DashColumn_Ctrl(s);
    const float lx = COL_IN_X + cw + 12.0f;
    const float room = COL_IN_X + COL_IN_W - (k == DASH_CTRL_NONE ? 0.0f : DashCtrlW(k) + 10.0f) - lx;
    const float lw = c2d_measure(C2D_W500, 14.0f, line);
    c2d_save();
    c2d_translate(lx, CTRL_ROW_Y + 17.0f);
    if (lw > room && room > 0.0f) c2d_scale(room / lw, 1.0f);
    c2d_text(C2D_W500, 14.0f, line, 0.0f, 0.0f, A_LABEL, C2D_ALIGN_LEFT, C2D_BASELINE_MIDDLE);
    c2d_restore();
    DashDrawCtrl(s);
}

/* The well answers once a hole is planned; until then it is dimmed, so the
 * eye goes to the block, where the next act is. */
static bool DashWellLive(const SurveyDashState *s)
{
    const SurveyDashPhase ph = SurveyDash_Phase(s);
    return ph == SDP_PLANNED || ph == SDP_DRILLING;
}

bool DashColumn_OverWell(const SurveyDashState *s, Vector2 p)
{
    return s->colTab == DASH_TAB_DRILL && DashIn(p, COL_IN_X, WELL_Y, COL_IN_W, WELL_H);
}

float DashColumn_PickDepth(const SurveyDashState *s, Vector2 p)
{
    if (s->colTab != DASH_TAB_DRILL) return -1.0f;
    return Dash_WellPickDepth(COL_IN_X, WELL_Y, COL_IN_W, WELL_H, p.x, p.y);
}

static void DashDrawDrillTab(SurveyDashState *s, float dt)
{
    const SurveyDashPhase ph = SurveyDash_Phase(s);
    DashDrawStatus(s);

    /* the depth marked on the ruler: the one being pulled while it is
       pulled, then the plan */
    float planM = -1.0f;
    if (ph == SDP_STRETCH && s->pointerIn && DashInStage(s->pointer))
        planM = DashStretchMetres(s, s->pointer);
    else if (ph == SDP_PLANNED || ph == SDP_DRILLING || ph == SDP_COMPLETE)
        planM = s->drill.targetM;

    Dash_DrillWell(COL_IN_X, WELL_Y, COL_IN_W, WELL_H, DashRuler(), DASH_RULER_TICKS,
                   &s->drill, planM, dt);
    if (!DashWellLive(s) && ph != SDP_COMPLETE)
    {
        const C2DCorner cr[4] = {{COL_IN_X, WELL_Y, 8.0f}, {COL_IN_X + COL_IN_W, WELL_Y, 8.0f},
                                 {COL_IN_X + COL_IN_W, WELL_Y + WELL_H, 8.0f},
                                 {COL_IN_X, WELL_Y + WELL_H, 8.0f}};
        Vector2 v[64];
        const Color bg = DashC_Bg();
        c2d_fill_poly(v, c2d_rpoly_pts(cr, 4, 0.0f, 0.0f, v, 64), RGBA8(bg.r, bg.g, bg.b, 0.55f));
    }
    Dash_Telemetry(COL_IN_X, TELE_Y, COL_IN_W, &s->drill, ph == SDP_DRILLING);
}

/* ======================================================================
 * THE MAP TAB -- the knowledge model, from above
 *
 * Each cell is the model's mean confidence down its column, the same reading
 * DashKnow_Delineation averages over the block, so the map is the delineation
 * shown WHERE it is: the number is the map's mean. The colours step up
 * through the industry's tiers -- a dark ramp while a cell is only inferred,
 * a brighter one once it is indicated, and the accent itself once it is
 * measured, which is the gate the isolate tool waits on.
 * ==================================================================== */

#define MAP_N   DK_LATTICE
#define MAP_GAP 1.0f
#define MAP_CELL ((MAP_S - MAP_GAP * (float)(MAP_N - 1)) / (float)MAP_N)

typedef struct DashMapCache {
    const DashKnowledge *k;
    int   revision, count;
    float gain;
    bool  ok;
    float v[MAP_N * MAP_N];
} DashMapCache;

/* Two slots: the model now, and the model as it stood before the hole being
 * taken in. A cell walks the holes at seven depths, so the grid is worked out
 * once per change of the model, not once a frame. */
static DashMapCache g_map[2];

static float DashColumnConf(const DashKnowledge *k, float i, float j)
{
    float sum = 0.0f;
    for (int d = 0; d < 7; d++)
        sum += DashKnow_Confidence(DashKnow_KnowAt(k, i, j, ((float)d + 0.5f) / 7.0f * DRILL_TARGET_M));
    return sum / 7.0f;
}

static const float *DashMapOf(const DashKnowledge *k, int slot)
{
    DashMapCache *c = &g_map[slot];
    if (c->ok && c->k == k && c->revision == k->revision && c->count == k->count &&
        c->gain == DashKnow_DebugGain()) return c->v;
    for (int j = 0; j < MAP_N; j++)
        for (int i = 0; i < MAP_N; i++)
            c->v[j * MAP_N + i] = DashColumnConf(k, (float)i + 0.5f, (float)j + 0.5f);
    c->k = k;
    c->revision = k->revision;
    c->count = k->count;
    c->gain = DashKnow_DebugGain();
    c->ok = true;
    return c->v;
}

/* the cell's reading this frame, between the two models while a hole is
   being taken in */
static float DashMapAt(const SurveyDashState *s, int i, int j)
{
    if (i < 0) i = 0;
    if (j < 0) j = 0;
    if (i >= MAP_N) i = MAP_N - 1;
    if (j >= MAP_N) j = MAP_N - 1;
    const float now = DashMapOf(s->know, 0)[j * MAP_N + i];
    if (s->revealT < 0.0f) return now;
    const float was = DashMapOf(&s->fogFrom, 1)[j * MAP_N + i];
    return was + (now - was) * DashRevealF(s);
}

float DashColumn_KnownAt(const SurveyDashState *s, float i, float j)
{
    return DashMapAt(s, (int)floorf(i), (int)floorf(j));
}

const char *DashCellWord(float c)
{
    if (c >= DK_DELIN_GATE) return "MEASURED";
    if (c >= 0.40f) return "INDICATED";
    if (c >= 0.12f) return "INFERRED";
    return "UNKNOWN";
}

static Color DashLerpC(Color a, Color b, float t)
{
    t = Clampf01v(t);
    return (Color){(unsigned char)(a.r + (b.r - a.r) * t), (unsigned char)(a.g + (b.g - a.g) * t),
                   (unsigned char)(a.b + (b.b - a.b) * t), 255};
}

/* THE RAMP IS CONTINUOUS, AND STEEP. A worked block spends almost all its
 * life inside one tier: four holes leave every cell between 0.40 and 0.86,
 * all of it "indicated" -- each hole lifts the whole block by the far term
 * and its near term falls over a third of the map. Stepped by tier, that
 * spread was one teal sheet. So brightness follows confidence all the way up
 * (0.40 and 0.86 are far apart in light), and the tiers are drawn as what
 * they are -- boundaries -- by the contour lines over the cells. MEASURED is
 * the one step left: the accent itself, a notch above the ramp's top. */
typedef struct { float at; Color c; } DashMapStop;
static const DashMapStop MAP_RAMP[] = {
    {0.00f, {0x06, 0x16, 0x20, 255}},
    {0.15f, {0x0a, 0x2a, 0x38, 255}},
    {0.40f, {0x0f, 0x4b, 0x5f, 255}},
    {0.65f, {0x17, 0x72, 0x8a, 255}},
    {0.94f, {0x27, 0xaa, 0xc3, 255}},
};
#define MAP_RAMP_N ((int)(sizeof(MAP_RAMP) / sizeof(MAP_RAMP[0])))
static const Color MAP_MEASURED = {0x35, 0xd8, 0xee, 255};
#define MAP_TIER_LO 0.40f          /* inferred | indicated */

static Color DashMapColor(float c)
{
    if (c >= DK_DELIN_GATE) return MAP_MEASURED;
    if (c <= MAP_RAMP[0].at) return MAP_RAMP[0].c;
    for (int k = 1; k < MAP_RAMP_N; k++)
        if (c <= MAP_RAMP[k].at)
            return DashLerpC(MAP_RAMP[k - 1].c, MAP_RAMP[k].c,
                             (c - MAP_RAMP[k - 1].at) / (MAP_RAMP[k].at - MAP_RAMP[k - 1].at));
    return MAP_RAMP[MAP_RAMP_N - 1].c;
}

/* the cell centre, in design space */
static Vector2 DashCellC(float i, float j);

/* One tier boundary, as a line: marching squares over the cell centres, each
 * crossing placed by linear interpolation, so the line runs between cells
 * rather than along their edges. */
static void DashMapContour(const SurveyDashState *s, float level, Color ink, float lw)
{
    for (int j = 0; j + 1 < MAP_N; j++)
        for (int i = 0; i + 1 < MAP_N; i++)
        {
            const float v[4] = {DashMapAt(s, i, j), DashMapAt(s, i + 1, j),
                                DashMapAt(s, i + 1, j + 1), DashMapAt(s, i, j + 1)};
            const float ci[4] = {(float)i, (float)i + 1.0f, (float)i + 1.0f, (float)i};
            const float cj[4] = {(float)j, (float)j, (float)j + 1.0f, (float)j + 1.0f};
            Vector2 hit[4];
            int n = 0;
            for (int e = 0; e < 4; e++)
            {
                const int f = (e + 1) & 3;
                const bool ae = v[e] >= level, af = v[f] >= level;
                if (ae == af) continue;
                const float t = (level - v[e]) / (v[f] - v[e]);
                hit[n++] = DashCellC(ci[e] + (ci[f] - ci[e]) * t, cj[e] + (cj[f] - cj[e]) * t);
            }
            if (n >= 2) c2d_polyline(hit, 2, ink, lw);
            if (n == 4) c2d_polyline(hit + 2, 2, ink, lw);   /* a saddle: both pairs */
        }
}

static Vector2 DashMapPt(float u, float v)
{
    return (Vector2){COL_IN_X + u * MAP_S, MAP_Y + v * MAP_S};
}

static Vector2 DashCellC(float i, float j)
{
    return (Vector2){COL_IN_X + i * (MAP_CELL + MAP_GAP) + MAP_CELL * 0.5f,
                     MAP_Y + j * (MAP_CELL + MAP_GAP) + MAP_CELL * 0.5f};
}

static void DashRingMark(Vector2 p, float r, Color edge, Color fill, float lw)
{
    c2d_disc(p, r, fill);
    c2d_ring(p, r - lw, r, edge);
}

static void DashDrawMap(const SurveyDashState *s)
{
    c2d_text_tracked(C2D_W700, 14.0f, "KNOWLEDGE MAP", COL_IN_X, MAP_HEAD_Y + 14.0f, A_BRIGHT,
                     C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC, 2.0f);
    c2d_text(C2D_W500, 12.0f, "TOP VIEW", COL_IN_X + COL_IN_W, MAP_HEAD_Y + 14.0f, A_DIM,
             C2D_ALIGN_RIGHT, C2D_BASELINE_ALPHABETIC);

    /* the cells */
    c2d_rect(COL_IN_X - 1.0f, MAP_Y - 1.0f, MAP_S + 2.0f, MAP_S + 2.0f, RGBA8(0x05, 0x0d, 0x14, 1.0f));
    for (int j = 0; j < MAP_N; j++)
        for (int i = 0; i < MAP_N; i++)
            c2d_rect(COL_IN_X + (float)i * (MAP_CELL + MAP_GAP), MAP_Y + (float)j * (MAP_CELL + MAP_GAP),
                     MAP_CELL, MAP_CELL, DashMapColor(DashMapAt(s, i, j)));

    /* the tiers, as boundaries: indicated begins at the dim line, measured
       at the bright one */
    DashMapContour(s, MAP_TIER_LO, RGBA8(0x8f, 0xd6, 0xff, 0.45f), 1.2f);
    DashMapContour(s, DK_DELIN_GATE, RGBA8(0xe6, 0xf7, 0xff, 0.95f), 1.8f);

    c2d_save();
    {
        const Vector2 clip[4] = {{COL_IN_X - 10.0f, MAP_Y - 10.0f}, {COL_IN_X + MAP_S + 10.0f, MAP_Y - 10.0f},
                                 {COL_IN_X + MAP_S + 10.0f, MAP_Y + MAP_S + 10.0f},
                                 {COL_IN_X - 10.0f, MAP_Y + MAP_S + 10.0f}};
        c2d_clip_poly_begin(clip, 4, false);
    }

    /* the pointer, while it is on the cap with the drill in hand: the cell a
       tap would site, crossed on the map -- the block and the map pointing
       at the same ground */
    const SurveyDashPhase ph = SurveyDash_Phase(s);
    if ((ph == SDP_AIM || ph == SDP_COMPLETE) && s->aimOn)
    {
        const int ci = (int)(s->aimU * (float)MAP_N), cj = (int)(s->aimV * (float)MAP_N);
        const float cx = COL_IN_X + ((float)ci + 0.5f) * (MAP_CELL + MAP_GAP) - MAP_GAP * 0.5f;
        const float cy = MAP_Y + ((float)cj + 0.5f) * (MAP_CELL + MAP_GAP) - MAP_GAP * 0.5f;
        const Vector2 hl[2] = {{COL_IN_X, cy}, {COL_IN_X + MAP_S, cy}};
        const Vector2 vl[2] = {{cx, MAP_Y}, {cx, MAP_Y + MAP_S}};
        c2d_polyline(hl, 2, RGBA8(0x35, 0xd8, 0xee, 0.45f), 1.2f);
        c2d_polyline(vl, 2, RGBA8(0x35, 0xd8, 0xee, 0.45f), 1.2f);
        const float hs = MAP_CELL * 0.5f + 3.5f;
        c2d_rect_line(cx - hs, cy - hs, hs * 2.0f, hs * 2.0f, A_CYAN, 2.2f);
    }

    /* every finished hole, numbered as the list numbers them; an aborted one
       amber */
    for (int i = 0; i < s->coreCount; i++)
    {
        const DrillCoreLog *l = &s->cores[i];
        const Vector2 p = DashMapPt(l->u, l->v);
        DashRingMark(p, 6.6f, l->aborted ? A_ORANGE : A_BRIGHT, RGBA8(0x05, 0x20, 0x2b, 1.0f), 2.2f);
        char n[12];
        snprintf(n, sizeof(n), "%d", i + 1);
        c2d_text(C2D_W700, 11.0f, n, p.x + 9.0f, p.y - 7.0f,
                 l->aborted ? A_ORANGE : A_BRIGHT, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    }

    /* the hole being made: an amber ring while it is a plan, cyan once the
       bit turns */
    if (s->sited && (ph == SDP_STRETCH || ph == SDP_PLANNED || ph == SDP_DRILLING))
    {
        const Vector2 p = DashMapPt(s->siteU, s->siteV);
        const Color c = ph == SDP_DRILLING ? A_CYAN : A_AMBER;
        c2d_ring(p, 7.0f, 9.4f, c);
        c2d_disc(p, 2.6f, c);
    }
    c2d_restore();

    /* THE SIDE YOU SEE THE BLOCK FROM: a wedge in the map's corner nearest the
       viewer, so the top view and the turned block can be read together */
    if (g_dashModel)
    {
        float cu, cv;
        Holo3D_NearCorner(g_dashModel, &cu, &cv);
        const float sx = cu > 0.5f ? 1.0f : -1.0f, sy = cv > 0.5f ? 1.0f : -1.0f;
        const Vector2 c = DashMapPt(cu > 0.5f ? 1.0f : 0.0f, cv > 0.5f ? 1.0f : 0.0f);
        const Vector2 o = {c.x + sx * 8.0f, c.y + sy * 8.0f};
        const Vector2 tri[3] = {o, {o.x - sx * 17.0f, o.y}, {o.x, o.y - sy * 17.0f}};
        c2d_fill_poly(tri, 3, A_CYAN);
    }

    /* the legend: the ramp itself, with the two boundaries ticked where the
       contours draw them */
    {
        const float y = MAP_LEGEND_Y;
        c2d_text(C2D_W500, 12.0f, "UNKNOWN", COL_IN_X, y, A_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_MIDDLE);
        const float x0 = COL_IN_X + c2d_measure(C2D_W500, 12.0f, "UNKNOWN") + 9.0f;
        const float x1 = COL_IN_X + COL_IN_W - c2d_measure(C2D_W500, 12.0f, "MEASURED") - 9.0f;
        const float bw = x1 - x0;
        const int steps = 48;
        for (int k = 0; k < steps; k++)
        {
            const float c = ((float)k + 0.5f) / (float)steps;
            c2d_rect(x0 + bw * (float)k / (float)steps, y - 5.0f, bw / (float)steps + 0.6f, 10.0f,
                     DashMapColor(c));
        }
        c2d_rect_line(x0, y - 5.0f, bw, 10.0f, RGBA8(0x1a, 0x36, 0x46, 1.0f), 1.0f);
        const float tl = x0 + bw * MAP_TIER_LO, tg = x0 + bw * DK_DELIN_GATE;
        const Vector2 lo[2] = {{tl, y - 8.0f}, {tl, y + 8.0f}};
        const Vector2 gt[2] = {{tg, y - 8.0f}, {tg, y + 8.0f}};
        c2d_polyline(lo, 2, RGBA8(0x8f, 0xd6, 0xff, 0.70f), 1.2f);
        c2d_polyline(gt, 2, RGBA8(0xe6, 0xf7, 0xff, 0.95f), 1.8f);
        c2d_text(C2D_W500, 12.0f, "MEASURED", COL_IN_X + COL_IN_W, y, A_DIM, C2D_ALIGN_RIGHT,
                 C2D_BASELINE_MIDDLE);
    }

    /* THE HOLES, AS A LIST: number, depth and site, and the rock the hole
     * ended in. The newest that fit, in order, and a last row for the ground
     * under the pointer or the hole being made. */
    {
        const float bottom = PHASE_BTN_Y - 14.0f;
        int rows = (int)((bottom - MAP_LIST_Y) / MAP_ROW_H);
        char live[48] = "", liveR[24] = "";
        Color liveC = A_CYAN;
        if (s->sited && (ph == SDP_STRETCH || ph == SDP_PLANNED || ph == SDP_DRILLING))
        {
            const bool planned = ph != SDP_STRETCH;
            snprintf(live, sizeof(live), planned ? "%d m \xc2\xb7 %d/%d" : "%d/%d \xc2\xb7 this hole",
                     planned ? (int)(s->drill.targetM + 0.5f) : (int)s->siteI,
                     planned ? (int)s->siteI : (int)s->siteJ, (int)s->siteJ);
            snprintf(liveR, sizeof(liveR), "%s", ph == SDP_DRILLING ? "DRILLING"
                                                : (ph == SDP_PLANNED ? "PLANNED" : "SITED"));
            liveC = ph == SDP_DRILLING ? A_CYAN : A_AMBER;
        }
        else if (s->aimOn && (ph == SDP_AIM || ph == SDP_COMPLETE))
        {
            const float i = s->aimU * (float)MAP_N, j = s->aimV * (float)MAP_N;
            snprintf(live, sizeof(live), "%d/%d \xc2\xb7 pointer", (int)i, (int)j);
            snprintf(liveR, sizeof(liveR), "%s", DashCellWord(DashColumn_KnownAt(s, i, j)));
        }
        if (live[0]) rows--;
        const int first = s->coreCount > rows ? s->coreCount - rows : 0;
        float y = MAP_LIST_Y + 14.0f;
        if (s->coreCount == 0 && !live[0])
            c2d_text(C2D_W500, 13.0f, "no holes yet", COL_IN_X, y, A_DIM,
                     C2D_ALIGN_LEFT, C2D_BASELINE_MIDDLE);
        for (int i = first; i < s->coreCount; i++, y += MAP_ROW_H)
        {
            const DrillCoreLog *l = &s->cores[i];
            const Color nc = l->aborted ? A_AMBER : A_BRIGHT;
            char n[12], mid[40];
            snprintf(n, sizeof(n), "%d", i + 1);
            snprintf(mid, sizeof(mid), "%d m \xc2\xb7 %d/%d", (int)(l->depthM + 0.5f),
                     (int)l->siteI, (int)l->siteJ);
            c2d_text(C2D_W700, 13.0f, n, COL_IN_X, y, nc, C2D_ALIGN_LEFT, C2D_BASELINE_MIDDLE);
            c2d_text(C2D_W500, 13.0f, mid, COL_IN_X + 28.0f, y, A_LABEL, C2D_ALIGN_LEFT, C2D_BASELINE_MIDDLE);
            const char *end = l->aborted ? "ABORTED" : DrillSim_At(fmaxf(0.0f, l->depthM - 0.01f))->name;
            c2d_text(C2D_W500, 12.0f, end, COL_IN_X + COL_IN_W, y, l->aborted ? A_AMBER : A_DIM,
                     C2D_ALIGN_RIGHT, C2D_BASELINE_MIDDLE);
        }
        if (live[0])
        {
            c2d_text(C2D_W700, 13.0f, "+", COL_IN_X, y, liveC, C2D_ALIGN_LEFT, C2D_BASELINE_MIDDLE);
            c2d_text(C2D_W500, 13.0f, live, COL_IN_X + 28.0f, y, A_LABEL, C2D_ALIGN_LEFT, C2D_BASELINE_MIDDLE);
            c2d_text(C2D_W500, 12.0f, liveR, COL_IN_X + COL_IN_W, y, liveC,
                     C2D_ALIGN_RIGHT, C2D_BASELINE_MIDDLE);
        }
    }
}

/* ======================================================================
 * THE PHASE BUTTON -- pinned at the foot, under both tabs
 *
 * One place for the act the loop is waiting on, whichever tab shows: what has
 * to come first while there is nothing to drill, START DIGGING once a hole is
 * planned, and then the beat that drives the bit.
 * ==================================================================== */

bool DashColumn_OverButton(Vector2 p)
{
    return DashIn(p, COL_IN_X, PHASE_BTN_Y, COL_IN_W, PHASE_BTN_H);
}

bool DashColumn_ButtonLive(const SurveyDashState *s)
{
    const SurveyDashPhase ph = SurveyDash_Phase(s);
    return ph == SDP_PLANNED || ph == SDP_DRILLING;
}

static void DashDrawButton(const SurveyDashState *s)
{
    const bool hot = s->pointerIn && DashColumn_OverButton(s->pointer);
    const char *label = "SITE A HOLE FIRST";
    DashBtnLook look = DASH_BTN_WAIT;
    switch (SurveyDash_Phase(s))
    {
        case SDP_AIM:
            if (!s->aimArmed) label = "PICK THE DRILL FIRST";
            break;
        case SDP_STRETCH:  label = "PICK A DEPTH FIRST"; break;
        case SDP_PLANNED:  label = "START DIGGING"; look = DASH_BTN_GO; break;
        case SDP_DRILLING: label = "TAP TO DRIVE THE BIT"; look = DASH_BTN_DRIVE; break;
        case SDP_COMPLETE: label = "LOGGING THE HOLE"; break;
    }
    Dash_Button(COL_IN_X, PHASE_BTN_Y, COL_IN_W, PHASE_BTN_H, label,
                look == DASH_BTN_GO ? 17.0f : 15.0f, look, hot, s->btnKick);
}

/* ====================================================================== */

void DashColumn_Draw(SurveyDashState *s, float dt)
{
    const Vector2 rule[2] = {{COL_X + 0.5f, 0.0f}, {COL_X + 0.5f, (float)SURVEY_DASH_DESIGN_H}};
    c2d_polyline(rule, 2, A_LINE, 1.2f);

    const int hot = s->pointerIn ? DashColumn_TabAt(s->pointer) : -1;
    Dash_Tabs(COL_IN_X, TABS_Y, COL_IN_W, TABS_H, "DRILL", "MAP", s->colTab,
              hot == s->colTab ? -1 : hot);

    if (s->colTab == DASH_TAB_MAP) DashDrawMap(s);
    else                           DashDrawDrillTab(s, dt);

    s->btnKick = fmaxf(0.0f, s->btnKick - dt * 4.0f);
    DashDrawButton(s);
}
