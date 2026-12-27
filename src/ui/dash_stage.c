/* dash_stage.c -- the stage's furniture: the tool dock down the left, the
 * delineation button and the phase pill across the top, and the ticker along
 * the foot with the log it opens. See survey_dash_internal.h. */
#include "survey_dash_internal.h"

#include <stdio.h>
#include <math.h>
#include <string.h>

/* A3's tokens, from the design canvas */
#define A_LINE    RGBA8(0x12, 0x29, 0x3a, 1.0f)
#define A_EDGE    RGBA8(0x17, 0x32, 0x44, 1.0f)
#define A_EDGE2   RGBA8(0x1f, 0x4a, 0x60, 1.0f)
#define A_PLATE   RGBA8(0x07, 0x14, 0x20, 1.0f)
#define A_BRIGHT  RGBA8(0xe6, 0xf7, 0xff, 1.0f)
#define A_TEXT    RGBA8(0xd7, 0xe9, 0xf3, 1.0f)
#define A_DIM     RGBA8(0x7d, 0x9b, 0xb0, 1.0f)
#define A_SOFT    RGBA8(0x8f, 0xd6, 0xff, 1.0f)
#define A_CYAN    RGBA8(0x35, 0xd8, 0xee, 1.0f)
#define A_AMBER   RGBA8(0xff, 0xc8, 0x4d, 1.0f)
#define A_ORANGE  RGBA8(0xff, 0xa4, 0x41, 1.0f)

static bool DashIn(Vector2 p, float x, float y, float w, float h)
{
    return p.x >= x && p.x <= x + w && p.y >= y && p.y <= y + h;
}

static int DashRRect(float x, float y, float w, float h, float r, Vector2 *out, int max)
{
    const C2DCorner c[4] = {{x, y, r}, {x + w, y, r}, {x + w, y + h, r}, {x, y + h, r}};
    return c2d_rpoly_pts(c, 4, 0.0f, 0.0f, out, max);
}

static void DashRRectFill(float x, float y, float w, float h, float r, Color c)
{
    Vector2 v[96];
    c2d_fill_poly(v, DashRRect(x, y, w, h, r, v, 96), c);
}

static void DashRRectLine(float x, float y, float w, float h, float r, Color c, float lw)
{
    Vector2 v[97];
    const int n = DashRRect(x, y, w, h, r, v, 96);
    v[n] = v[0];
    c2d_polyline(v, n + 1, c, lw);
}

void DashRRectFillC(float x, float y, float w, float h, float r, Color c)
{
    DashRRectFill(x, y, w, h, r, c);
}

void DashRRectLineC(float x, float y, float w, float h, float r, Color c, float lw)
{
    DashRRectLine(x, y, w, h, r, c, lw);
}

/* ======================================================================
 * THE DOCK
 *
 * One bay per slot of the game's tool list, in the rack's order. A built
 * tool is a bay with its icon -- the rack's own icon, so the tool in the dock
 * and the drill on the pointer are one object -- and the selected one is lit
 * and named under its bay. An unbuilt tool is a dashed bay with a lock: a
 * bay you have no tool for yet. (The rack drew those as empty sockets; the
 * dock says the same with less.)
 * ==================================================================== */

/* where bay i sits: the bays stack from DOCK_BAY_Y0, and the selected one
   carries its name under it, which pushes the rest down */
static Rectangle DashDockBay(const SurveyDashState *s, int i)
{
    float y = DOCK_BAY_Y0;
    for (int k = 0; k < i; k++)
    {
        y += DOCK_BAY + DOCK_BAY_GAP;
        if (s->rack.tools[k].present && s->rack.tools[k].active) y += DOCK_NAME_H;
    }
    return (Rectangle){DOCK_BAY_X, y, DOCK_BAY, DOCK_BAY};
}

int DashDock_Hit(const SurveyDashState *s, Vector2 p)
{
    for (int i = 0; i < s->rack.slots; i++)
    {
        if (!s->rack.tools[i].present) continue;
        const Rectangle r = DashDockBay(s, i);
        if (DashIn(p, r.x, r.y, r.width, r.height)) return i;
    }
    return -1;
}

static void DashLockGlyph(float cx, float cy, Color c)
{
    /* the shackle, then the body */
    Vector2 arc[13];
    for (int k = 0; k <= 12; k++)
    {
        const float a = PI + (float)k / 12.0f * PI;
        arc[k] = (Vector2){cx + cosf(a) * 4.2f, cy - 3.0f + sinf(a) * 4.6f};
    }
    const Vector2 legL[2] = {{cx - 4.2f, cy - 3.0f}, {cx - 4.2f, cy}};
    const Vector2 legR[2] = {{cx + 4.2f, cy - 3.0f}, {cx + 4.2f, cy}};
    c2d_polyline(arc, 13, c, 1.7f);
    c2d_polyline(legL, 2, c, 1.7f);
    c2d_polyline(legR, 2, c, 1.7f);
    DashRRectLine(cx - 7.0f, cy, 14.0f, 10.5f, 2.0f, c, 1.7f);
}

void DashDock_Draw(const SurveyDashState *s)
{
    const Vector2 rule[2] = {{DOCK_W - 0.5f, 0.0f}, {DOCK_W - 0.5f, (float)SURVEY_DASH_DESIGN_H}};
    c2d_polyline(rule, 2, A_LINE, 1.2f);
    c2d_text_tracked(C2D_W600, 11.0f, "TOOLS", DOCK_W * 0.5f, 26.0f, A_DIM,
                     C2D_ALIGN_CENTER, C2D_BASELINE_ALPHABETIC, 2.0f);

    const int hot = s->pointerIn ? DashDock_Hit(s, s->pointer) : -1;
    for (int i = 0; i < s->rack.slots; i++)
    {
        const ToolRackTool *t = &s->rack.tools[i];
        const Rectangle r = DashDockBay(s, i);
        if (!t->present)
        {
            DashDock_EmptyBay(r);
            continue;
        }
        const bool on = t->active;
        const bool h = (i == hot) && !on;
        DashDock_Bay(r, on, h);
        c2d_save();
        if (!on) c2d_push_alpha(h ? 0.95f : 0.8f);
        ToolRack_DrawIcon(t->icon, r.x + r.width * 0.5f, r.y + r.height * 0.5f, 0.42f, on);
        c2d_restore();
        if (on && t->name) DashDock_BayName(r, t->name);
    }
}

/* A bay you have no tool for yet: dashed, with a lock. */
void DashDock_EmptyBay(Rectangle r)
{
    Vector2 v[97];
    const int n = DashRRect(r.x, r.y, r.width, r.height, 12.0f, v, 96);
    v[n] = v[0];
    c2d_dashed_polyline(v, n + 1, 5.0f, 4.0f, RGBA8(0x1f, 0x3a, 0x4c, 1.0f), 1.3f);
    DashLockGlyph(r.x + r.width * 0.5f, r.y + r.height * 0.5f + 1.0f, RGBA8(0x4f, 0x6f, 0x84, 1.0f));
}

/* A built tool's bay, lit when it is the one in hand. */
void DashDock_Bay(Rectangle r, bool on, bool h)
{
    DashRRectFill(r.x, r.y, r.width, r.height, 12.0f,
                  on ? RGBA8(0x0b, 0x2a, 0x38, 1.0f)
                     : (h ? RGBA8(0x0c, 0x22, 0x30, 1.0f) : RGBA8(0x08, 0x15, 0x1e, 1.0f)));
    DashRRectLine(r.x, r.y, r.width, r.height, 12.0f,
                  on ? A_CYAN : (h ? RGBA8(0x2a, 0x6a, 0x82, 1.0f) : RGBA8(0x1f, 0x3f, 0x52, 1.0f)),
                  on ? 1.6f : 1.2f);
}

/* the name under its bay, squeezed if it must be: SURFACE SWEEP is wider
   than the dock */
void DashDock_BayName(Rectangle r, const char *name)
{
    const float size = 12.0f;
    const float w = c2d_measure(C2D_W600, size, name);
    const float room = DOCK_W - 10.0f;
    const float sx = w > room ? room / w : 1.0f;
    c2d_save();
    c2d_translate(r.x + r.width * 0.5f, r.y + r.height + 15.0f);
    c2d_scale(sx, 1.0f);
    c2d_text(C2D_W600, size, name, 0.0f, 0.0f, A_CYAN, C2D_ALIGN_CENTER, C2D_BASELINE_ALPHABETIC);
    c2d_restore();
}

/* ======================================================================
 * THE DELINEATION, AS A BUTTON
 *
 * The number the whole loop is trying to grow, and the door to the map that
 * shows WHERE it has grown: one tap puts the knowledge map in the column,
 * another puts the drill back. Pressed while the map shows.
 * ==================================================================== */

bool DashDelin_Over(Vector2 p)
{
    return DashIn(p, DELIN_X, DELIN_Y, DELIN_W, DELIN_H);
}

void DashDelin_Draw(const SurveyDashState *s)
{
    const char *tier = NULL;
    bool measured = false;
    const float d = DashDelinNow(s, &tier, &measured);
    Dash_DelinButton(DELIN_X, DELIN_Y, DELIN_W, DELIN_H, d, tier, measured,
                     s->colTab == DASH_TAB_MAP, s->pointerIn && DashDelin_Over(s->pointer));
}

/* ======================================================================
 * THE PHASE PILL -- where the hole is in its life, in a line
 * ==================================================================== */

void DashPill_Draw(const SurveyDashState *s)
{
    char t[96];
    const int si = (int)s->siteI, sj = (int)s->siteJ;
    const int plan = (int)(s->drill.targetM + 0.5f);
    Color ink = A_SOFT, edge = RGBA8(0x1f, 0x6f, 0x86, 1.0f), fill = RGBA8(0x06, 0x20, 0x2b, 1.0f);
    bool ring = false;
    switch (SurveyDash_Phase(s))
    {
        case SDP_AIM:
            ring = true;
            if (!s->aimArmed)
                snprintf(t, sizeof(t), "AIM \xc2\xb7 PICK THE DRILL IN THE DOCK");
            else if (s->know && DashKnow_IsMeasured(s->know, DK_LATTICE, DRILL_TARGET_M))
                snprintf(t, sizeof(t), "MEASURED \xc2\xb7 TAP A BED TO ISOLATE");
            else
                snprintf(t, sizeof(t), "AIM \xc2\xb7 TAP THE BLOCK TO SITE A HOLE");
            break;
        case SDP_STRETCH:
            ring = true;
            snprintf(t, sizeof(t), "SITE %d/%d \xc2\xb7 PULL DOWN FOR A DEPTH", si, sj);
            break;
        case SDP_PLANNED:
            ink = A_AMBER;
            edge = RGBA8(0x6b, 0x54, 0x20, 1.0f);
            fill = RGBA8(0x1b, 0x15, 0x08, 1.0f);
            snprintf(t, sizeof(t), "PLANNED \xc2\xb7 %d m \xc2\xb7 SITE %d/%d", plan, si, sj);
            break;
        case SDP_DRILLING:
            snprintf(t, sizeof(t), "%s \xc2\xb7 %d / %d m \xc2\xb7 SITE %d/%d",
                     s->drill.tripping ? "TRIPPING" : "DRILLING",
                     (int)(s->drill.depthM + 0.5f), plan, si, sj);
            break;
        case SDP_COMPLETE:
            if (s->profile.aborted)
            {
                ink = A_ORANGE;
                edge = RGBA8(0x6b, 0x45, 0x1c, 1.0f);
                fill = RGBA8(0x1b, 0x12, 0x08, 1.0f);
                snprintf(t, sizeof(t), "ABORTED \xc2\xb7 %d m \xc2\xb7 SITE %d/%d",
                         (int)(s->drill.depthM + 0.5f), si, sj);
            }
            else
                snprintf(t, sizeof(t), "LOGGED \xc2\xb7 %d m \xc2\xb7 SITE %d/%d", plan, si, sj);
            break;
    }
    Dash_Pill(PILL_R, PILL_Y, PILL_H, t, ink, edge, fill, ring);
}

/* ======================================================================
 * THE TICKER -- the newest line of the log, along the foot of the stage
 *
 * The log was a panel a fifth of the screen tall that was read at one moment
 * of the loop: after something happened. The ticker keeps the newest line in
 * view all the time, and LOG opens the rest over the stage when it is
 * wanted.
 * ==================================================================== */

#define TICK_BTN_W 112.0f
#define TICK_BTN_H 36.0f
#define TICK_BTN_X (TICK_X + TICK_W - 12.0f - TICK_BTN_W)
#define TICK_BTN_Y (TICK_Y + (TICK_H - TICK_BTN_H) * 0.5f)

bool DashTicker_OverLogBtn(Vector2 p)
{
    return DashIn(p, TICK_BTN_X, TICK_BTN_Y, TICK_BTN_W, TICK_BTN_H);
}

bool DashLog_Over(const SurveyDashState *s, Vector2 p)
{
    return s->logOpen && DashIn(p, LOG_X, LOG_Y, LOG_W, LOG_H);
}

static void DashChevron(float cx, float cy, bool up, Color c)
{
    const float d = up ? -1.0f : 1.0f;
    const Vector2 v[3] = {{cx - 5.0f, cy - 2.5f * d}, {cx, cy + 2.5f * d}, {cx + 5.0f, cy - 2.5f * d}};
    c2d_polyline(v, 3, c, 1.8f);
}

void DashTicker_DrawWith(const DashLogEntry *newest, int logCount, const char *count,
                         bool logOpen, bool hot)
{
    const float x = TICK_X, y = TICK_Y, w = TICK_W, h = TICK_H;
    DashRRectFill(x, y, w, h, 10.0f, A_PLATE);
    DashRRectLine(x, y, w, h, 10.0f, A_EDGE, 1.2f);
    const float mid = y + h * 0.5f;

    /* right to left: LOG, then the count */
    {
        const float bx = TICK_BTN_X, by = TICK_BTN_Y;
        if (hot || logOpen)
            DashRRectFill(bx, by, TICK_BTN_W, TICK_BTN_H, 7.0f, RGBA8(0x0c, 0x2a, 0x39, 1.0f));
        DashRRectLine(bx, by, TICK_BTN_W, TICK_BTN_H, 7.0f, logOpen ? A_CYAN : A_EDGE2, 1.3f);
        char lb[24];
        snprintf(lb, sizeof(lb), "LOG \xc2\xb7 %d", logCount);
        c2d_text_tracked(C2D_W600, 13.0f, lb, bx + 16.0f, mid, A_SOFT,
                         C2D_ALIGN_LEFT, C2D_BASELINE_MIDDLE, 1.6f);
        DashChevron(bx + TICK_BTN_W - 20.0f, mid, logOpen, A_SOFT);
    }
    c2d_text(C2D_W500, 13.0f, count, TICK_BTN_X - 18.0f, mid, A_DIM,
             C2D_ALIGN_RIGHT, C2D_BASELINE_MIDDLE);
    const float textEnd = TICK_BTN_X - 18.0f - c2d_measure(C2D_W500, 13.0f, count) - 24.0f;

    if (newest)
    {
        c2d_text(C2D_W500, 15.0f, newest->time, x + 18.0f, mid, A_DIM,
                 C2D_ALIGN_LEFT, C2D_BASELINE_MIDDLE);
        /* the log's own line, tags and all, cut to fit */
        Dash_LogLine(x + 92.0f, mid + 5.5f, textEnd, newest);
    }
}

void DashTicker_Draw(SurveyDashState *s)
{
    char cores[24];
    snprintf(cores, sizeof(cores), "%d CORE%s", s->coreCount, s->coreCount == 1 ? "" : "S");
    DashTicker_DrawWith(s->log.count > 0 ? &s->log.entry[0] : NULL, s->log.count, cores,
                        s->logOpen, s->pointerIn && DashTicker_OverLogBtn(s->pointer));

    if (!s->logOpen) return;

    /* THE LOG, OPENED: newest first, scrolling, over the foot of the stage */
    s->logScroll = fminf(fmaxf(s->logScroll, 0.0f),
                         Dash_LogMaxScroll(LOG_H, s->log.entry, s->log.count));
    Dash_Log(LOG_X, LOG_Y, LOG_W, LOG_H, s->log.entry, s->log.count, s->logScroll);
}
