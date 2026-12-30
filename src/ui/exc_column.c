/* exc_column.c -- the excavation console's column: DIG | PLAN.
 *
 * DIG is the cut while it runs: the machine in hand and what it is like,
 * the pace and the power cap, and what is coming up -- tonnes a day, the
 * grade, the waste carried with it, and how much the machine dilutes the
 * ground it takes. PLAN is the pit while it is drawn: its benches, the ore
 * and waste in each, and how much of the ore is known rather than guessed.
 * DIG also says who works the unit BETWEEN PITS, and PLAN what the plan
 * counts as ore. The button pinned at the foot is the one act the loop is
 * waiting on. */
#include "exc_dash_internal.h"

#include <stdio.h>
#include <math.h>
#include <string.h>

#define XC_ROW_Y    (TABS_Y + TABS_H + 16.0f)
#define XC_ROW_H    34.0f
#define XC_STOP_W   76.0f
#define XC_CARD_Y   (XC_ROW_Y + XC_ROW_H + 14.0f)
#define XC_CARD_H   190.0f
#define XC_PACE_Y   (XC_CARD_Y + XC_CARD_H + 24.0f)
#define XC_POWER_Y  (XC_PACE_Y + 54.0f)
#define XC_TRACK_DY 20.0f
#define XC_TILE_Y   (XC_POWER_Y + 52.0f)
#define XC_TILE_H   64.0f
#define XC_TILE_GAP 12.0f
#define XC_AI_Y     (XC_TILE_Y + XC_TILE_H * 2.0f + XC_TILE_GAP + 28.0f)   /* label  */
#define XC_AI_CHIP_Y (XC_AI_Y + 12.0f)
#define XC_CHIP_H   30.0f
#define XC_CHIP_GAP 6.0f
#define XC_TGT_Y    (PHASE_BTN_Y - 92.0f)                                  /* label  */
#define XC_TGT_CHIP_Y (XC_TGT_Y + 12.0f)

static bool XcIn(Vector2 p, float x, float y, float w, float h)
{
    return p.x >= x && p.x <= x + w && p.y >= y && p.y <= y + h;
}

static float XcClamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

void ExcColumn_Follow(ExcDashState *s)
{
    const int ph = (int)ExcDash_Phase(s);
    if (ph == s->colPhase) return;
    s->colPhase = ph;
    switch ((ExcDashPhase)ph)
    {
        case EXC_PH_CUTTING:
            s->colTab = EXC_TAB_DIG;
            break;
        case EXC_PH_AIM:
        case EXC_PH_SPAN:
        case EXC_PH_DEPTH:
        case EXC_PH_PLANNED:
            s->colTab = EXC_TAB_PLAN;
            break;
        default:
            break;
    }
}

/* ---- the pinned button --------------------------------------------------- */

static bool XcOverButton(Vector2 p)
{
    return XcIn(p, COL_IN_X, PHASE_BTN_Y, COL_IN_W, PHASE_BTN_H);
}

static bool XcButtonLive(const ExcDashState *s)
{
    const ExcDashPhase ph = ExcDash_Phase(s);
    return ph == EXC_PH_PLANNED || ph == EXC_PH_CUTTING || ph == EXC_PH_PAUSED;
}

void ExcColumn_Drive(ExcDashState *s)
{
    switch (ExcDash_Phase(s))
    {
        case EXC_PH_PLANNED:
        case EXC_PH_PAUSED:
            s->out.start = true;
            break;
        case EXC_PH_CUTTING:
            s->out.pause = true;
            ExcLog(s, "Cut paused. The machine stands where it is.", NULL);
            break;
        default:
            break;
    }
}

static void XcButton(const ExcDashState *s)
{
    const bool hot = s->pointerIn && XcOverButton(s->pointer);
    const char *label = "TAP THE CAP FOR A CORNER";
    DashBtnLook look = DASH_BTN_WAIT;
    float size = 15.0f;
    switch (ExcDash_Phase(s))
    {
        case EXC_PH_SPAN:    label = "TAP THE OPPOSITE CORNER"; break;
        case EXC_PH_DEPTH:   label = "PULL DOWN \xc2\xb7 TAP FOR THE FLOOR"; size = 14.0f; break;
        case EXC_PH_PLANNED: label = "START CUT"; look = DASH_BTN_GO; size = 18.0f; break;
        case EXC_PH_CUTTING: label = "PAUSE THE CUT"; look = DASH_BTN_DRIVE; size = 18.0f; break;
        case EXC_PH_PAUSED:  label = "RESUME THE CUT"; look = DASH_BTN_GO; size = 18.0f; break;
        case EXC_PH_DONE:    label = "TAP THE CAP FOR THE NEXT PIT"; size = 14.0f; break;
        default: break;
    }
    Dash_Button(COL_IN_X, PHASE_BTN_Y, COL_IN_W, PHASE_BTN_H, label, size, look,
                hot && XcButtonLive(s), 0.0f);
}

/* ---- the tabs -------------------------------------------------------------- */

static int XcTabAt(Vector2 p)
{
    if (!XcIn(p, COL_IN_X, TABS_Y, COL_IN_W, TABS_H)) return -1;
    return p.x < COL_IN_X + COL_IN_W * 0.5f ? EXC_TAB_DIG : EXC_TAB_PLAN;
}

/* ---- DIG -------------------------------------------------------------------- */

static bool XcStopShown(const ExcDashState *s)
{
    return s->feed.cut == EXC_CUT_CUTTING || s->feed.cut == EXC_CUT_PAUSED ||
           s->feed.cut == EXC_CUT_PLANNED;
}

static bool XcOverStop(const ExcDashState *s, Vector2 p)
{
    return s->colTab == EXC_TAB_DIG && XcStopShown(s) &&
           XcIn(p, COL_IN_X + COL_IN_W - XC_STOP_W, XC_ROW_Y, XC_STOP_W, XC_ROW_H);
}

static void XcSegments(float x, float y, float f, Color on)
{
    const float cw = 13.0f, ch = 11.0f, gap = 4.0f;
    const int lit = (int)(XcClamp01(f) * 8.0f + 0.5f);
    for (int k = 0; k < 8; k++)
    {
        const float sx = x + (float)k * (cw + gap);
        DashRRectFillC(sx, y - 5.5f, cw, ch, 2.0f, k < lit ? on : RGBA8(0x0f, 0x26, 0x33, 1.0f));
    }
}

/* `heldBy` names who sets the dial when it is not the player's to move (the
   automation between pits): the track reads at rest and takes no touch. */
static void XcSlider(float y, const char *label, const char *value, float f, bool hot,
                     const char *heldBy)
{
    const float x = COL_IN_X, w = COL_IN_W;
    c2d_text_tracked(C2D_W600, 13.0f, label, x, y, X_LABEL, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC, 1.6f);
    if (heldBy)
    {
        const float lw = c2d_measure(C2D_W600, 13.0f, label) + 1.6f * (float)strlen(label);
        c2d_text_tracked(C2D_W600, 11.0f, heldBy, x + lw + 10.0f, y, X_DIM, C2D_ALIGN_LEFT,
                         C2D_BASELINE_ALPHABETIC, 1.2f);
    }
    c2d_text(C2D_W600, 14.0f, value, x + w, y, heldBy ? X_LABEL : X_BRIGHT, C2D_ALIGN_RIGHT,
             C2D_BASELINE_ALPHABETIC);
    const float ty = y + XC_TRACK_DY;
    const Color ink = heldBy ? X_DIM : X_CYAN;
    DashRRectFillC(x, ty - 3.0f, w, 6.0f, 3.0f, X_TRACK);
    const float kx = x + w * XcClamp01(f);
    if (kx > x + 1.0f) DashRRectFillC(x, ty - 3.0f, kx - x, 6.0f, 3.0f, ink);
    c2d_disc((Vector2){kx, ty}, hot ? 10.0f : 9.0f, ink);
    c2d_disc((Vector2){kx, ty}, hot ? 7.0f : 6.5f, heldBy ? X_LABEL : X_BRIGHT);
}

/* Between pits the automation sets the pace every tick, so a dial the
   player could drag there would only snap back. */
static const char *XcPaceHeldBy(const ExcDashState *s)
{
    const bool between = s->feed.cut == EXC_CUT_NONE || s->feed.cut == EXC_CUT_DONE;
    if (!between || s->feed.aiLevel <= 0) return NULL;
    static char held[32];
    snprintf(held, sizeof(held), "SET BY %s",
             s->feed.aiName[s->feed.aiLevel] ? s->feed.aiName[s->feed.aiLevel] : "AUTO");
    return held;
}

static float XcPaceF(const ExcDashState *s)
{
    return s->feed.paceMax > 0.0f ? s->feed.pace / s->feed.paceMax : 0.0f;
}

/* the cap's slider runs to NONE at its right end */
static float XcPowerF(const ExcDashState *s)
{
    if (s->feed.powerCap <= 0.0f || s->feed.powerMax <= 0.0f) return 1.0f;
    return XcClamp01(s->feed.powerCap / s->feed.powerMax);
}

static bool XcOverSlider(Vector2 p, float y)
{
    return XcIn(p, COL_IN_X - 10.0f, y + XC_TRACK_DY - 14.0f, COL_IN_W + 20.0f, 28.0f);
}

static void XcTile(float x, float y, float w, const char *cap, Color capInk, const char *big, const char *unit,
                   Color bigInk)
{
    DashRRectFillC(x, y, w, XC_TILE_H, 8.0f, X_PLATE);
    DashRRectLineC(x, y, w, XC_TILE_H, 8.0f, X_EDGE, 1.2f);
    c2d_text_tracked(C2D_W600, 11.0f, cap, x + 12.0f, y + 20.0f, capInk, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC, 1.8f);
    c2d_text(C2D_W700, 22.0f, big, x + 12.0f, y + 50.0f, bigInk, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    if (unit)
    {
        const float bw = c2d_measure(C2D_W700, 22.0f, big);
        c2d_text(C2D_W500, 12.0f, unit, x + 12.0f + bw + 5.0f, y + 50.0f, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    }
}

/* A row of choices, one lit. Dimmed ones can't be picked. */
static void XcChoice(float x, float y, float w, const char *label, bool on, bool hot, bool live)
{
    const Color fill = on ? RGBA8(0x06, 0x26, 0x30, 1.0f) : (hot && live ? RGBA8(0x0b, 0x1e, 0x2c, 1.0f) : X_PLATE);
    DashRRectFillC(x, y, w, XC_CHIP_H, 7.0f, fill);
    DashRRectLineC(x, y, w, XC_CHIP_H, 7.0f, on ? X_CYAN : (live ? X_EDGE : X_LINE), on ? 1.4f : 1.0f);
    const Color ink = on ? X_CYAN : (live ? X_TEXT : RGBA8(0x3c, 0x52, 0x63, 1.0f));
    const float lw = c2d_measure(C2D_W600, 12.0f, label) + (float)strlen(label) * 0.8f;
    c2d_save();
    c2d_translate(x + w * 0.5f, y + XC_CHIP_H * 0.5f + 4.5f);
    if (lw > w - 10.0f) c2d_scale((w - 10.0f) / lw, 1.0f);
    c2d_text_tracked(C2D_W600, 12.0f, label, 0.0f, 0.0f, ink, C2D_ALIGN_CENTER, C2D_BASELINE_ALPHABETIC, 0.8f);
    c2d_restore();
}

/* which of n equal chips across the column the point is on, or -1 */
static int XcChoiceAt(Vector2 p, float y, int n)
{
    if (n < 1 || !XcIn(p, COL_IN_X, y, COL_IN_W, XC_CHIP_H)) return -1;
    const float cw = (COL_IN_W - XC_CHIP_GAP * (float)(n - 1)) / (float)n;
    const int i = (int)((p.x - COL_IN_X) / (cw + XC_CHIP_GAP));
    if (i < 0 || i >= n) return -1;
    return (p.x - COL_IN_X - (float)i * (cw + XC_CHIP_GAP)) <= cw ? i : -1;
}

static void XcChoices(const ExcDashState *s, float y, int n, const char *const *labels, int on, int liveTo)
{
    const float cw = (COL_IN_W - XC_CHIP_GAP * (float)(n - 1)) / (float)n;
    const int hot = s->pointerIn ? XcChoiceAt(s->pointer, y, n) : -1;
    for (int i = 0; i < n; i++)
        XcChoice(COL_IN_X + (float)i * (cw + XC_CHIP_GAP), y, cw, labels[i] ? labels[i] : "?",
                 i == on, i == hot, i <= liveTo);
}

/* a line squeezed to the column, never wrapped off it */
static void XcFitText(float x, float y, float room, float size, const char *t, Color ink)
{
    const float tw = c2d_measure(C2D_W500, size, t);
    c2d_save();
    c2d_translate(x, y);
    if (tw > room) c2d_scale(room / tw, 1.0f);
    c2d_text(C2D_W500, size, t, 0.0f, 0.0f, ink, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    c2d_restore();
}

static bool XcPitHeld(const ExcDashState *s)
{
    return s->feed.cut == EXC_CUT_PLANNED || s->feed.cut == EXC_CUT_CUTTING || s->feed.cut == EXC_CUT_PAUSED;
}

static void XcDig(const ExcDashState *s)
{
    const float x = COL_IN_X, w = COL_IN_W;
    const ExcDashPhase ph = ExcDash_Phase(s);

    /* THE STATUS ROW: a word, where the cut is, and STOP */
    {
        const char *word = "IDLE";
        Color ink = X_DIM, fill = RGBA8(0x0c, 0x1c, 0x28, 1.0f);
        switch (s->feed.cut)
        {
            case EXC_CUT_CUTTING: word = "DIGGING"; ink = X_CYAN; fill = RGBA8(0x06, 0x26, 0x30, 1.0f); break;
            case EXC_CUT_PAUSED:  word = "PAUSED";  ink = X_ORANGE; fill = RGBA8(0x24, 0x16, 0x08, 1.0f); break;
            case EXC_CUT_PLANNED: word = "PLANNED"; ink = X_AMBER; fill = RGBA8(0x22, 0x1a, 0x08, 1.0f); break;
            case EXC_CUT_DONE:    word = "DONE";    ink = X_GREEN; fill = RGBA8(0x08, 0x22, 0x14, 1.0f); break;
            default: break;
        }
        /* between pits, the automation has the unit */
        if (!XcPitHeld(s) && s->feed.aiLevel > 0)
        {
            word = "AUTO";
            ink = X_GREEN;
            fill = RGBA8(0x08, 0x22, 0x14, 1.0f);
        }
        const float cw = Dash_Chip(x, XC_ROW_Y + 6.0f, word, ink, fill);
        char l1[32], l2[32];
        l1[0] = l2[0] = '\0';
        if (s->feed.cut == EXC_CUT_CUTTING || s->feed.cut == EXC_CUT_PAUSED)
        {
            const int cb = s->feed.cutBench;
            snprintf(l1, sizeof(l1), "bench %d of %d", cb + 1, s->feed.plan.benches);
            snprintf(l2, sizeof(l2), "%d%% cut", (int)(s->feed.benchProgress[cb < EXC_DASH_BENCHES ? cb : 0] * 100.0f));
        }
        else if (s->feed.cut == EXC_CUT_PLANNED)
        {
            snprintf(l1, sizeof(l1), "%d bench%s", s->feed.plan.benches, s->feed.plan.benches == 1 ? "" : "es");
            snprintf(l2, sizeof(l2), "waiting to start");
        }
        else if (s->feed.aiLevel > 0)
        {
            snprintf(l1, sizeof(l1), "between pits");
            snprintf(l2, sizeof(l2), "%s \xc2\xb7 spot %d/%d", s->feed.aiName[s->feed.aiLevel & 3]
                     ? s->feed.aiName[s->feed.aiLevel & 3] : "", s->feed.spotX, s->feed.spotY);
        }
        else
        {
            snprintf(l1, sizeof(l1), "no pit to cut");
            snprintf(l2, sizeof(l2), "the machine waits");
        }
        const float tx = x + cw + 10.0f;
        c2d_text(C2D_W500, 13.0f, l1, tx, l2[0] ? XC_ROW_Y + 14.0f : XC_ROW_Y + 22.0f, X_TEXT,
                 C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        if (l2[0])
            c2d_text(C2D_W500, 13.0f, l2, tx, XC_ROW_Y + 30.0f, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        if (XcStopShown(s))
        {
            const bool hot = s->pointerIn && XcOverStop(s, s->pointer);
            Dash_Button(x + w - XC_STOP_W, XC_ROW_Y, XC_STOP_W, XC_ROW_H,
                        s->feed.cut == EXC_CUT_PLANNED ? "DROP" : "STOP", 13.0f, DASH_BTN_PLAIN, hot, 0.0f);
        }
    }

    /* THE MACHINE: its name, what sets it apart, and what it is like */
    {
        const float cy = XC_CARD_Y;
        DashRRectFillC(x, cy, w, XC_CARD_H, 10.0f, X_PLATE);
        DashRRectLineC(x, cy, w, XC_CARD_H, 10.0f, X_EDGE, 1.2f);
        const ExcDashMachine *m = ExcActiveMachine(s);
        if (!m)
        {
            c2d_text(C2D_W500, 14.0f, "No machine in hand.", x + 16.0f, cy + 34.0f, X_DIM,
                     C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        }
        else
        {
            char name[40];
            snprintf(name, sizeof(name), "%s", m->name);
            for (char *c = name; *c; c++) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
            c2d_text(C2D_W700, 17.0f, name, x + 16.0f, cy + 30.0f, X_BRIGHT, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
            char tag[24];
            if (s->feed.autoMachine) snprintf(tag, sizeof(tag), "AUTO");
            else snprintf(tag, sizeof(tag), "T%d", m->tier);
            c2d_text_tracked(C2D_W600, 12.0f, tag, x + w - 16.0f, cy + 30.0f,
                             s->feed.autoMachine ? X_CYAN : X_DIM, C2D_ALIGN_RIGHT, C2D_BASELINE_ALPHABETIC, 1.4f);
            if (m->blurb)
            {
                const float bwid = c2d_measure(C2D_W500, 12.0f, m->blurb);
                const float room = w - 32.0f;
                c2d_save();
                c2d_translate(x + 16.0f, cy + 52.0f);
                if (bwid > room) c2d_scale(room / bwid, 1.0f);
                c2d_text(C2D_W500, 12.0f, m->blurb, 0.0f, 0.0f, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
                c2d_restore();
            }
            const char *names[4] = {"Precision", "Pace", "Power", "Wear"};
            const float vals[4] = {m->precision, m->pace, m->power, m->wear};
            const Color inks[4] = {X_GREEN, X_CYAN, X_CYAN, X_ORANGE};
            for (int i = 0; i < 4; i++)
            {
                const float ry = cy + 80.0f + (float)i * 23.0f;
                c2d_text(C2D_W500, 14.0f, names[i], x + 16.0f, ry + 5.0f, X_LABEL, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
                XcSegments(x + 124.0f, ry, vals[i], inks[i]);
            }
            char reach[48];
            snprintf(reach, sizeof(reach), "reaches bench %d \xc2\xb7 %d m", m->benches,
                     (int)ExcBenchFloorM(m->benches - 1));
            c2d_text(C2D_W500, 12.0f, reach, x + 16.0f, cy + XC_CARD_H - 14.0f, X_DIM,
                     C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        }
    }

    /* THE PACE AND THE CAP */
    {
        char v[24];
        snprintf(v, sizeof(v), "%.2f", s->feed.pace);
        XcSlider(XC_PACE_Y, "PACE", v, XcPaceF(s), s->slider == 1, XcPaceHeldBy(s));
        if (s->feed.powerCap > 0.0f) snprintf(v, sizeof(v), "%d kW", (int)(s->feed.powerCap + 0.5f));
        else snprintf(v, sizeof(v), "NONE");
        XcSlider(XC_POWER_Y, "POWER CAP", v, XcPowerF(s), s->slider == 2, NULL);
    }

    /* WHAT IS COMING UP */
    {
        const float tw = (w - XC_TILE_GAP) * 0.5f;
        const bool live = s->feed.cut == EXC_CUT_CUTTING || s->feed.outPerDay > 0.0f;
        char big[24];
        if (live) snprintf(big, sizeof(big), "%d", (int)(s->feed.outPerDay + 0.5f));
        else snprintf(big, sizeof(big), "\xe2\x80\x94");
        /* the power cap holding it back is said where the tonnes are */
        const bool capped = live && s->feed.throttled;
        XcTile(x, XC_TILE_Y, tw, capped ? "OUT \xc2\xb7 CAPPED" : "OUT", capped ? X_ORANGE : X_DIM,
               big, live ? "t/day" : NULL, X_BRIGHT);
        if (live) snprintf(big, sizeof(big), "%d%%", (int)(s->feed.gradeOut * 100.0f + 0.5f));
        XcTile(x + tw + XC_TILE_GAP, XC_TILE_Y, tw, "GRADE", X_DIM, big, live ? s->feed.target : NULL, X_ORE_INK);
        if (live) snprintf(big, sizeof(big), "%.1f", s->feed.wasteRatio);
        XcTile(x, XC_TILE_Y + XC_TILE_H + XC_TILE_GAP, tw, "WASTE", X_DIM, big, live ? ": 1" : NULL, X_BRIGHT);
        if (live) snprintf(big, sizeof(big), "%d%%", (int)(s->feed.dilution * 100.0f + 0.5f));
        XcTile(x + tw + XC_TILE_GAP, XC_TILE_Y + XC_TILE_H + XC_TILE_GAP, tw, "DILUTION", X_DIM, big, NULL, X_BRIGHT);
    }

    /* BETWEEN PITS: who works the unit when no pit is being cut. MANUAL
       waits for a pit; the others dig where they judge best, for a cut of
       the output. A level above this tier's is shown, and can't be picked. */
    {
        c2d_text_tracked(C2D_W600, 12.0f, "BETWEEN PITS", x, XC_AI_Y, X_DIM, C2D_ALIGN_LEFT,
                         C2D_BASELINE_ALPHABETIC, 1.8f);
        char c[32];
        if (s->feed.aiCost > 0.005f)
            snprintf(c, sizeof(c), "costs %d%% output", (int)(s->feed.aiCost * 100.0f + 0.5f));
        else
            snprintf(c, sizeof(c), "you decide");
        c2d_text(C2D_W500, 12.0f, c, x + w, XC_AI_Y, s->feed.aiCost > 0.005f ? X_AMBER : X_DIM,
                 C2D_ALIGN_RIGHT, C2D_BASELINE_ALPHABETIC);
        XcChoices(s, XC_AI_CHIP_Y, 4, s->feed.aiName, s->feed.aiLevel, s->feed.aiMax);
        if (s->feed.aiNote)
            XcFitText(x, XC_AI_CHIP_Y + XC_CHIP_H + 22.0f, w, 12.0f, s->feed.aiNote, X_LABEL);
    }
    (void)ph;
}

/* ---- PLAN -------------------------------------------------------------------- */

static void XcRow(float y, const char *label, const char *value, Color valueInk)
{
    c2d_text(C2D_W500, 14.0f, label, COL_IN_X, y, X_LABEL, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    c2d_text(C2D_W700, 16.0f, value, COL_IN_X + COL_IN_W, y, valueInk, C2D_ALIGN_RIGHT, C2D_BASELINE_ALPHABETIC);
}

static void XcPlan(const ExcDashState *s)
{
    const float x = COL_IN_X, w = COL_IN_W;
    float y = XC_ROW_Y + 12.0f;
    ExcDashPlan p;
    const bool has = ExcLivePlan(s, &p);

    c2d_text_tracked(C2D_W600, 13.0f, "PIT PLAN", x, y, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC, 2.2f);
    if (!has)
    {
        y += 36.0f;
        const char *lines[4] = {
            "Tap the cap for one corner,",
            "tap again for the other, pull",
            "down for a floor. Each bench",
            "steps in one spot per side."
        };
        for (int i = 0; i < 4; i++)
            c2d_text(C2D_W500, 14.0f, lines[i], x, y + (float)i * 22.0f, X_LABEL, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        y += 4.0f * 22.0f + 18.0f;
        char t[64];
        snprintf(t, sizeof(t), "This tier: %d bench%s, to %d m.", s->feed.maxBenches,
                 s->feed.maxBenches == 1 ? "" : "es", (int)ExcBenchFloorM(s->feed.maxBenches - 1));
        c2d_text(C2D_W500, 13.0f, t, x, y, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        if (s->feed.pitCount > 0)
        {
            snprintf(t, sizeof(t), "%d pit%s dug so far.", s->feed.pitCount, s->feed.pitCount == 1 ? "" : "s");
            c2d_text(C2D_W500, 13.0f, t, x, y + 22.0f, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        }
        return;
    }

    char t[64];
    snprintf(t, sizeof(t), "%d \xc3\x97 %d SPOTS", p.x1 - p.x0 + 1, p.y1 - p.y0 + 1);
    c2d_text_tracked(C2D_W600, 13.0f, t, x + w, y, X_SOFT, C2D_ALIGN_RIGHT, C2D_BASELINE_ALPHABETIC, 1.4f);
    y += 34.0f;
    snprintf(t, sizeof(t), "%d bench%s \xc2\xb7 0\xe2\x80\x93%d m", p.benches, p.benches == 1 ? "" : "es",
             (int)ExcBenchFloorM(p.benches - 1));
    c2d_text(C2D_W700, 20.0f, t, x, y, X_BRIGHT, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    y += 34.0f;

    if (!s->sumValid) return;
    const ExcDashSummary *m = &s->sum;
    char a[24], b[48];
    ExcTonnes(a, sizeof(a), m->rockT);
    XcRow(y, "Rock to move", a, X_BRIGHT);
    y += 28.0f;
    ExcTonnes(a, sizeof(a), m->oreT);
    snprintf(b, sizeof(b), "%s \xc2\xb7 %d%%", a, (int)(m->grade * 100.0f + 0.5f));
    XcRow(y, "Ore", b, X_ORE_INK);
    y += 28.0f;
    ExcTonnes(a, sizeof(a), m->wasteT);
    XcRow(y, "Waste", a, X_BRIGHT);
    y += 28.0f;
    if (m->oreT > 0.0f) snprintf(b, sizeof(b), "%.1f : 1", m->strip);
    else snprintf(b, sizeof(b), "all waste");
    XcRow(y, "Strip ratio", b, m->oreT > 0.0f && m->strip <= 2.0f ? X_GREEN : X_AMBER);
    y += 30.0f;

    /* HOW THE ORE IS KNOWN */
    c2d_text_tracked(C2D_W600, 12.0f, "HOW THE ORE IS KNOWN", x, y, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC, 1.8f);
    y += 12.0f;
    DashRRectFillC(x, y, w, 10.0f, 4.0f, X_TRACK);
    const float tot = m->oreT > 0.0f ? m->oreT : 1.0f;
    const Color cls[3] = {X_MEASURED, X_INDICATED, X_INFERRED};
    const char *names[3] = {"measured", "indicated", "inferred"};
    float cx = x;
    for (int i = 0; i < 3; i++)
    {
        const float f = m->classT[i] / tot;
        if (f > 0.0f) { c2d_rect(cx, y, w * f, 10.0f, cls[i]); cx += w * f; }
    }
    y += 30.0f;
    /* the legend, squeezed to the column: "indicated 100%" ran it off the edge */
    {
        char lg[3][32];
        float lw = 0.0f;
        for (int i = 0; i < 3; i++)
        {
            snprintf(lg[i], sizeof(lg[i]), "%s %d%%", names[i], (int)(m->classT[i] / tot * 100.0f + 0.5f));
            lw += 13.0f + c2d_measure(C2D_W500, 12.0f, lg[i]) + (i < 2 ? 12.0f : 0.0f);
        }
        c2d_save();
        c2d_translate(x, y);
        if (lw > w) c2d_scale(w / lw, 1.0f);
        cx = 0.0f;
        for (int i = 0; i < 3; i++)
        {
            c2d_rect(cx, -9.0f, 9.0f, 9.0f, cls[i]);
            c2d_text(C2D_W500, 12.0f, lg[i], cx + 13.0f, 0.0f, X_LABEL, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
            cx += 13.0f + c2d_measure(C2D_W500, 12.0f, lg[i]) + 12.0f;
        }
        c2d_restore();
    }
    y += 30.0f;

    /* BENCH BY BENCH */
    c2d_text_tracked(C2D_W600, 11.0f, "BENCH", x, y, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC, 1.6f);
    c2d_text_tracked(C2D_W600, 11.0f, "DEPTH", x + 64.0f, y, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC, 1.6f);
    c2d_text_tracked(C2D_W600, 11.0f, "ORE", x + 196.0f, y, X_DIM, C2D_ALIGN_RIGHT, C2D_BASELINE_ALPHABETIC, 1.6f);
    c2d_text_tracked(C2D_W600, 11.0f, "GRADE", x + w, y, X_DIM, C2D_ALIGN_RIGHT, C2D_BASELINE_ALPHABETIC, 1.6f);
    y += 8.0f;
    for (int bi = 0; bi < p.benches && bi < EXC_DASH_BENCHES; bi++)
    {
        const float ry = y + 22.0f + (float)bi * 26.0f;
        const Vector2 rule[2] = {{x, ry - 18.0f}, {x + w, ry - 18.0f}};
        c2d_polyline(rule, 2, X_LINE, 1.0f);
        const bool cur = (s->feed.cut == EXC_CUT_CUTTING || s->feed.cut == EXC_CUT_PAUSED) &&
                         bi == s->feed.cutBench && s->gesture == 0;
        const bool done = (s->feed.cut == EXC_CUT_CUTTING || s->feed.cut == EXC_CUT_PAUSED) &&
                          bi < s->feed.cutBench && s->gesture == 0;
        snprintf(b, sizeof(b), "%d", bi + 1);
        c2d_text(C2D_W700, 14.0f, b, x + 4.0f, ry, cur ? X_CYAN : (done ? X_DIM : X_BRIGHT),
                 C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        snprintf(b, sizeof(b), "%d\xe2\x80\x93%d m", (int)ExcBenchTopM(bi), (int)ExcBenchFloorM(bi));
        c2d_text(C2D_W500, 13.0f, b, x + 64.0f, ry, X_LABEL, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        if (done)
        {
            c2d_text(C2D_W500, 13.0f, "cut", x + w, ry, X_DIM, C2D_ALIGN_RIGHT, C2D_BASELINE_ALPHABETIC);
            continue;
        }
        ExcTonnes(a, sizeof(a), m->benchOreT[bi]);
        c2d_text(C2D_W600, 13.0f, a, x + 196.0f, ry, X_ORE_INK, C2D_ALIGN_RIGHT, C2D_BASELINE_ALPHABETIC);
        snprintf(b, sizeof(b), "%d%%", (int)(m->benchGrade[bi] * 100.0f + 0.5f));
        c2d_text(C2D_W600, 13.0f, m->benchOreT[bi] > 0.0f ? b : "\xe2\x80\x94", x + w, ry, X_TEXT,
                 C2D_ALIGN_RIGHT, C2D_BASELINE_ALPHABETIC);
    }
    y += 22.0f + (float)p.benches * 26.0f + 8.0f;

    /* WHAT STANDS IN THE WAY */
    const ExcDashMachine *mc = ExcActiveMachine(s);
    if (s->refusal[0])
        c2d_text(C2D_W600, 13.0f, s->refusal, x, y, X_ORANGE, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    else if (mc && !s->feed.autoMachine && mc->benches < p.benches)
    {
        snprintf(b, sizeof(b), "The %s stops at bench %d. Pick AUTO,", mc->shortName ? mc->shortName : mc->name, mc->benches);
        c2d_text(C2D_W500, 13.0f, b, x, y, X_AMBER, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        c2d_text(C2D_W500, 13.0f, "or a machine that reaches the floor.", x, y + 19.0f, X_AMBER,
                 C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    }
    else
    {
        c2d_text(C2D_W500, 12.0f, "Ore: ground estimated in the richer half", x, y, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        c2d_text(C2D_W500, 12.0f, "of what its layer holds.", x, y + 18.0f, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    }
}

/* WHAT THE PLAN COUNTS AS ORE: the resources this ground holds. Fixed at the
   foot of PLAN, above the button, so it sits in the same place with a plan
   and without one. Locked while a cut is under way -- the plan stands. */
static void XcTargets(const ExcDashState *s)
{
    const int n = s->feed.targetCount < EXC_DASH_TARGETS_MAX ? s->feed.targetCount : EXC_DASH_TARGETS_MAX;
    if (n < 1) return;
    c2d_text_tracked(C2D_W600, 12.0f, "ORE MEANS", COL_IN_X, XC_TGT_Y, X_DIM, C2D_ALIGN_LEFT,
                     C2D_BASELINE_ALPHABETIC, 1.8f);
    if (s->feed.targetLocked)
        c2d_text(C2D_W500, 12.0f, "set while no cut runs", COL_IN_X + COL_IN_W, XC_TGT_Y, X_DIM,
                 C2D_ALIGN_RIGHT, C2D_BASELINE_ALPHABETIC);
    else if (s->feed.targetSuggested)
        c2d_text(C2D_W500, 12.0f, "richest here", COL_IN_X + COL_IN_W, XC_TGT_Y,
                 X_DIM, C2D_ALIGN_RIGHT, C2D_BASELINE_ALPHABETIC);
    XcChoices(s, XC_TGT_CHIP_Y, n, s->feed.targets, s->feed.targetIndex,
              s->feed.targetLocked ? -1 : n - 1);
}

/* ---- the column ------------------------------------------------------------- */

void ExcColumn_Draw(ExcDashState *s)
{
    const Vector2 rule[2] = {{COL_X + 0.5f, 0.0f}, {COL_X + 0.5f, (float)SURVEY_DASH_DESIGN_H}};
    c2d_polyline(rule, 2, X_LINE, 1.2f);
    const int hot = s->pointerIn ? XcTabAt(s->pointer) : -1;
    Dash_Tabs(COL_IN_X, TABS_Y, COL_IN_W, TABS_H, "DIG", "PLAN", s->colTab, hot);
    if (s->colTab == EXC_TAB_DIG) XcDig(s);
    else
    {
        XcPlan(s);
        XcTargets(s);
    }
    XcButton(s);
}

bool ExcColumn_Press(ExcDashState *s, Vector2 p)
{
    const int tab = XcTabAt(p);
    if (tab >= 0) { s->colTab = tab; return false; }
    if (XcOverButton(p))
    {
        if (XcButtonLive(s)) ExcColumn_Drive(s);
        return false;
    }
    if (XcOverStop(s, p))
    {
        s->out.clear = true;
        ExcLog(s, s->feed.cut == EXC_CUT_PLANNED ? "Plan dropped."
                                                 : "Cut stopped. What was dug stays dug.", NULL);
        return false;
    }
    if (s->colTab == EXC_TAB_DIG)
    {
        if (XcOverSlider(p, XC_PACE_Y) && !XcPaceHeldBy(s)) { s->slider = 1; ExcColumn_Slide(s, p); return true; }
        if (XcOverSlider(p, XC_POWER_Y)) { s->slider = 2; ExcColumn_Slide(s, p); return true; }
        const int ai = XcChoiceAt(p, XC_AI_CHIP_Y, 4);
        if (ai >= 0 && ai <= s->feed.aiMax && ai != s->feed.aiLevel)
        {
            s->out.setAi = ai;
            char t[96];
            snprintf(t, sizeof(t), ai == 0 ? "Between pits the machine now waits for a plan."
                                           : "Between pits, %s automation works the unit.",
                     s->feed.aiName[ai] ? s->feed.aiName[ai] : "");
            ExcLog(s, t, NULL);
        }
    }
    else
    {
        const int n = s->feed.targetCount < EXC_DASH_TARGETS_MAX ? s->feed.targetCount : EXC_DASH_TARGETS_MAX;
        const int ti = XcChoiceAt(p, XC_TGT_CHIP_Y, n);
        if (ti >= 0 && !s->feed.targetLocked && ti != s->feed.targetIndex)
        {
            s->out.pickTarget = ti;
            char t[64];
            snprintf(t, sizeof(t), "Ore now means %s.", s->feed.targets[ti] ? s->feed.targets[ti] : "?");
            ExcLog(s, t, NULL);
        }
    }
    return false;
}

void ExcColumn_Slide(ExcDashState *s, Vector2 p)
{
    const float f = XcClamp01((p.x - COL_IN_X) / COL_IN_W);
    if (s->slider == 1)
    {
        s->out.setPace = true;
        s->out.pace = f * s->feed.paceMax;
        s->feed.pace = s->out.pace;            /* drawn where the pointer is */
    }
    else if (s->slider == 2)
    {
        s->out.setPower = true;
        /* the right end is no cap at all; short of it, never below a tenth */
        s->out.power = f >= 0.985f ? 0.0f : fmaxf(0.1f, f) * s->feed.powerMax;
        s->feed.powerCap = s->out.power;
    }
}

bool ExcColumn_Hot(const ExcDashState *s, Vector2 p)
{
    if (XcTabAt(p) >= 0) return true;
    if (XcOverButton(p)) return XcButtonLive(s);
    if (XcOverStop(s, p)) return true;
    if (s->colTab == EXC_TAB_DIG)
    {
        if (XcOverSlider(p, XC_PACE_Y) && !XcPaceHeldBy(s)) return true;
        if (XcOverSlider(p, XC_POWER_Y)) return true;
        const int ai = XcChoiceAt(p, XC_AI_CHIP_Y, 4);
        return ai >= 0 && ai <= s->feed.aiMax;
    }
    const int ti = XcChoiceAt(p, XC_TGT_CHIP_Y, s->feed.targetCount);
    return ti >= 0 && !s->feed.targetLocked;
}
