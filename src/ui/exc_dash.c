/* exc_dash.c -- the excavation console: state, phases, input, and the stage.
 * See exc_dash.h. The column (DIG | PLAN) is exc_column.c. */
#include "exc_dash_internal.h"

#include <stdio.h>
#include <math.h>
#include <string.h>

/* ---- small things ------------------------------------------------------ */

static int Clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static bool XIn(Vector2 p, float x, float y, float w, float h)
{
    return p.x >= x && p.x <= x + w && p.y >= y && p.y <= y + h;
}

void ExcLog(ExcDashState *s, const char *text, const char *tag)
{
    DashLog_PushTo(&s->log, &s->logScroll, s->t, text, tag);
}

void ExcTonnes(char *buf, int n, float t)
{
    if (t >= 9950.0f) snprintf(buf, (size_t)n, "%.1f kt", t / 1000.0f);
    else if (t >= 995.0f) snprintf(buf, (size_t)n, "%.2f kt", t / 1000.0f);
    else snprintf(buf, (size_t)n, "%d t", (int)(t + 0.5f));
}

/* THE BENCHES ARE THE GAME'S DEPTH LAYERS: the drill's strata are the same
   four (LAYER_THICKNESS_M), so a bench's floor is where the ruler already
   has a tick. */
float ExcBenchTopM(int b)
{
    return DrillSim_Strata()[Clampi(b, 0, DRILL_STRATA_COUNT - 1)].top;
}

float ExcBenchFloorM(int b)
{
    return DrillSim_Strata()[Clampi(b, 0, DRILL_STRATA_COUNT - 1)].bot;
}

const ExcDashMachine *ExcActiveMachine(const ExcDashState *s)
{
    const int i = s->feed.activeMachine;
    if (i < 0 || i >= s->feed.machineCount) return NULL;
    return &s->feed.machine[i];
}

static int ExcLattice(const ExcDashState *s) { return s->feed.lattice > 0 ? s->feed.lattice : 32; }

/* the window this tier may dig, centred, inclusive */
static void ExcReach(const ExcDashState *s, int *lo, int *hi)
{
    const int n = ExcLattice(s);
    const int r = Clampi(s->feed.reach > 0 ? s->feed.reach : n, 1, n);
    *lo = (n - r) / 2;
    *hi = *lo + r - 1;
}

int ExcMaxBenches(const ExcDashState *s, const ExcDashPlan *p)
{
    const int w = p->x1 - p->x0 + 1, h = p->y1 - p->y0 + 1;
    const int side = w < h ? w : h;
    int m = (side + 1) / 2;
    const int tier = s->feed.maxBenches > 0 ? s->feed.maxBenches : 1;
    if (m > tier) m = tier;
    if (m > EXC_DASH_BENCHES) m = EXC_DASH_BENCHES;
    return m < 1 ? 1 : m;
}

static ExcDashPlan ExcFootprint(const ExcDashState *s, int benches)
{
    ExcDashPlan p;
    p.x0 = s->ax < s->bx ? s->ax : s->bx;
    p.x1 = s->ax < s->bx ? s->bx : s->ax;
    p.y0 = s->ay < s->by ? s->ay : s->by;
    p.y1 = s->ay < s->by ? s->by : s->ay;
    p.benches = benches;
    return p;
}

bool ExcLivePlan(const ExcDashState *s, ExcDashPlan *out)
{
    if (s->gesture == 1) { *out = ExcFootprint(s, 1); return true; }
    if (s->gesture == 2) { *out = ExcFootprint(s, s->benches); return true; }
    if (s->feed.cut == EXC_CUT_PLANNED || s->feed.cut == EXC_CUT_CUTTING ||
        s->feed.cut == EXC_CUT_PAUSED)
    {
        *out = s->feed.plan;
        return true;
    }
    return false;
}

bool ExcDash_LivePlan(const ExcDashState *s, ExcDashPlan *out)
{
    return ExcLivePlan(s, out);
}

static bool ExcCanPlan(const ExcDashState *s)
{
    return s->feed.cut == EXC_CUT_NONE || s->feed.cut == EXC_CUT_PLANNED ||
           s->feed.cut == EXC_CUT_DONE;
}

/* the lattice spot under a cap point, held inside the reach */
static void ExcSpotAt(const ExcDashState *s, float u, float v, int *x, int *y)
{
    const int n = ExcLattice(s);
    int lo, hi;
    ExcReach(s, &lo, &hi);
    *x = Clampi((int)floorf(u * (float)n), lo, hi);
    *y = Clampi((int)floorf(v * (float)n), lo, hi);
}

/* ---- state ------------------------------------------------------------- */

void ExcDash_Reset(ExcDashState *s)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));
    s->block.yaw = -0.1f;
    s->block.pitch = EXC_BLOCK_PITCH;
    s->block.selected = -1;
    s->view.cx = DASH_BLOCK_CX;
    s->view.cy = EXC_BLOCK_CY;
    s->view.zoom = EXC_BLOCK_ZOOM;
    s->colTab = EXC_TAB_PLAN;
    s->colPhase = -1;
    s->out.pickMachine = -1;
    s->out.pickTarget = -1;
    s->out.setAi = -1;
    s->seenSerial = -1;
    s->feed.lattice = 32;
    s->feed.maxBenches = 1;
    s->started = true;
    ExcLog(s, "Excavation online. Tap the cap for a pit's first corner.", NULL);
}

void ExcDash_Feed(ExcDashState *s, const ExcDashFeed *feed)
{
    if (!s || !feed) return;
    if (!s->started) ExcDash_Reset(s);
    s->feed = *feed;
    s->fed = true;
    if (s->feed.lattice <= 0) s->feed.lattice = 32;

    DashApplyGround(feed->bedCount, feed->groundAt, feed->groundCtx, feed->groundRevision, NULL);

    /* the game's word on the cut, once */
    if (feed->message && feed->message[0] && feed->messageSerial != s->seenSerial)
    {
        if (s->seenSerial >= 0) ExcLog(s, feed->message, NULL);
        s->seenSerial = feed->messageSerial;
    }
    else if (s->seenSerial < 0) s->seenSerial = feed->messageSerial;

    /* a cut the game no longer has cannot be the one being drawn over */
    if (!ExcCanPlan(s) && s->gesture != 0) s->gesture = 0;
}

ExcDashPhase ExcDash_Phase(const ExcDashState *s)
{
    if (!s) return EXC_PH_AIM;
    if (s->gesture == 1) return EXC_PH_SPAN;
    if (s->gesture == 2) return EXC_PH_DEPTH;
    switch (s->feed.cut)
    {
        case EXC_CUT_PLANNED: return EXC_PH_PLANNED;
        case EXC_CUT_CUTTING: return EXC_PH_CUTTING;
        case EXC_CUT_PAUSED:  return EXC_PH_PAUSED;
        case EXC_CUT_DONE:    return EXC_PH_DONE;
        default:              return EXC_PH_AIM;
    }
}

ExcDashActions ExcDash_TakeActions(ExcDashState *s)
{
    ExcDashActions a = s ? s->out : (ExcDashActions){0};
    if (s)
    {
        memset(&s->out, 0, sizeof(s->out));
        s->out.pickMachine = -1;
        s->out.pickTarget = -1;
        s->out.setAi = -1;
    }
    if (!s)
    {
        a.pickMachine = -1;
        a.pickTarget = -1;
        a.setAi = -1;
    }
    return a;
}

void ExcDash_PlanNow(ExcDashState *s, ExcDashPlan plan)
{
    if (!s) return;
    if (!s->started) ExcDash_Reset(s);
    s->gesture = 0;
    s->out.commit = true;
    s->out.plan = plan;
}

/* ---- the summary: what the plan holds ---------------------------------- */

static bool ExcSamePlan(const ExcDashPlan *a, const ExcDashPlan *b)
{
    return a->x0 == b->x0 && a->y0 == b->y0 && a->x1 == b->x1 && a->y1 == b->y1 &&
           a->benches == b->benches;
}

static void ExcRefreshSummary(ExcDashState *s, float dt)
{
    ExcDashPlan p;
    if (!ExcLivePlan(s, &p) || !s->feed.summarise)
    {
        s->sumValid = false;
        s->refusal[0] = '\0';
        return;
    }
    s->sumAge += dt;
    /* The figures answer three things: the footprint, what counts as ore, and
       what is known of the ground. A new footprint or a new ORE MEANS is read
       at once -- the card names the target from the feed, so figures kept
       from the old one would sit under the new name. The ground and the
       knowledge move on their own (a cut, the automation between pits, a
       survey), so whatever the phase they are re-read twice a second. */
    const bool stale = !s->sumValid || !ExcSamePlan(&p, &s->sumFor) ||
                       s->feed.targetIndex != s->sumTarget ||
                       s->sumAge > 0.5f;
    if (stale)
    {
        memset(&s->sum, 0, sizeof(s->sum));
        s->feed.summarise(s->feed.ctx, &p, &s->sum);
        s->sumFor = p;
        s->sumTarget = s->feed.targetIndex;
        s->sumValid = true;
        s->sumAge = 0.0f;
    }
    s->refusal[0] = '\0';
    if (s->gesture != 0 && s->feed.check)
    {
        const char *why = s->feed.check(s->feed.ctx, &p);
        if (why) snprintf(s->refusal, sizeof(s->refusal), "%s", why);
    }
}

/* ======================================================================
 * THE DOCK -- the machines
 *
 * One bay per machine in the game's own order; the one in hand lit and
 * named. A machine this tier has not built is a locked bay, as an unbuilt
 * survey tool is. AUTO sits under them: the cut picks a machine that can
 * reach each bench.
 * ==================================================================== */

#define X_AUTO_H 34.0f

static Rectangle ExcDockBay(const ExcDashState *s, int i)
{
    float y = DOCK_BAY_Y0;
    for (int k = 0; k < i; k++)
    {
        y += DOCK_BAY + DOCK_BAY_GAP;
        if (k == s->feed.activeMachine && s->feed.machine[k].built) y += DOCK_NAME_H;
    }
    return (Rectangle){DOCK_BAY_X, y, DOCK_BAY, DOCK_BAY};
}

static Rectangle ExcAutoBay(const ExcDashState *s)
{
    const int n = s->feed.machineCount;
    const Rectangle last = ExcDockBay(s, n > 0 ? n - 1 : 0);
    float y = last.y + last.height + DOCK_BAY_GAP + 6.0f;
    if (n > 0 && n - 1 == s->feed.activeMachine) y += DOCK_NAME_H;
    return (Rectangle){DOCK_BAY_X, y, DOCK_BAY, X_AUTO_H};
}

static int ExcDockHit(const ExcDashState *s, Vector2 p)
{
    for (int i = 0; i < s->feed.machineCount; i++)
    {
        if (!s->feed.machine[i].built) continue;
        const Rectangle r = ExcDockBay(s, i);
        if (CheckCollisionPointRec(p, r)) return i;
    }
    if (s->feed.machineCount > 0 && CheckCollisionPointRec(p, ExcAutoBay(s))) return EXC_DASH_AUTO;
    return -1;
}

static void ExcLine(float x0, float y0, float x1, float y1, Color c, float w)
{
    const Vector2 v[2] = {{x0, y0}, {x1, y1}};
    c2d_polyline(v, 2, c, w);
}

static void ExcCircle(float cx, float cy, float r, Color c, float w)
{
    Vector2 v[33];
    for (int i = 0; i <= 32; i++)
    {
        const float a = (float)i / 32.0f * 2.0f * PI;
        v[i] = (Vector2){cx + cosf(a) * r, cy + sinf(a) * r};
    }
    c2d_polyline(v, 33, c, w);
}

/* THE MACHINES' PICTURES. Line art on the dock's own weight, each reading as
   the one thing it does to the ground. */
void ExcMachineIconDraw(ExcMachineIcon icon, float cx, float cy, float k, Color c)
{
    const float w = 1.9f;
    #define P(x, y) ((Vector2){cx + (x) * k, cy + (y) * k})
    switch (icon)
    {
        case EXC_ICON_SCOOP:
        {
            /* a loader's bucket on its arm, lip to the ground */
            const Vector2 arm[3] = {P(14, -12), P(2, -12), P(-4, -2)};
            const Vector2 bucket[5] = {P(-4, -8), P(-16, -4), P(-18, 8), P(-2, 8), P(-4, -8)};
            const Vector2 body[5] = {P(4, -4), P(18, -4), P(18, 6), P(4, 6), P(4, -4)};
            c2d_polyline(arm, 3, c, w);
            c2d_polyline(bucket, 5, c, w);
            c2d_polyline(body, 5, c, w);
            ExcCircle(cx + 8.0f * k, cy + 10.0f * k, 3.2f * k, c, w);
            ExcCircle(cx + 15.0f * k, cy + 10.0f * k, 3.2f * k, c, w);
            break;
        }
        case EXC_ICON_WHEEL:
        {
            /* the wheel and its buckets, on a boom */
            ExcCircle(cx - 4.0f * k, cy - 3.0f * k, 11.0f * k, c, w);
            for (int i = 0; i < 8; i++)
            {
                const float a = (float)i / 8.0f * 2.0f * PI;
                const float x0 = cx - 4.0f * k + cosf(a) * 11.0f * k, y0 = cy - 3.0f * k + sinf(a) * 11.0f * k;
                ExcLine(x0, y0, x0 + cosf(a + 0.9f) * 5.0f * k, y0 + sinf(a + 0.9f) * 5.0f * k, c, w);
            }
            ExcLine(cx - 4.0f * k, cy - 3.0f * k, cx + 17.0f * k, cy + 13.0f * k, c, w);
            break;
        }
        case EXC_ICON_DRUM:
        {
            /* two drums turning against each other under one frame */
            ExcCircle(cx - 7.0f * k, cy + 3.0f * k, 7.5f * k, c, w);
            ExcCircle(cx + 7.0f * k, cy + 3.0f * k, 7.5f * k, c, w);
            const Vector2 frame[4] = {P(-15, -4), P(-12, -11), P(12, -11), P(15, -4)};
            c2d_polyline(frame, 4, c, w);
            ExcLine(cx - 18.0f * k, cy + 12.0f * k, cx + 18.0f * k, cy + 12.0f * k, c, w);
            break;
        }
        case EXC_ICON_HAMMER:
        {
            /* the piston and the chisel it drives */
            const Vector2 body[5] = {P(-6, -18), P(6, -18), P(6, -4), P(-6, -4), P(-6, -18)};
            c2d_polyline(body, 5, c, w);
            ExcLine(cx, cy - 4.0f * k, cx, cy + 8.0f * k, c, w);
            const Vector2 bit[4] = {P(-5, 8), P(0, 17), P(5, 8), P(-5, 8)};
            c2d_polyline(bit, 4, c, w);
            ExcLine(cx - 13.0f * k, cy + 12.0f * k, cx - 9.0f * k, cy + 10.0f * k, c, w);
            ExcLine(cx + 13.0f * k, cy + 12.0f * k, cx + 9.0f * k, cy + 10.0f * k, c, w);
            break;
        }
        case EXC_ICON_AUGER:
        {
            /* the flight wound round its shaft */
            ExcLine(cx, cy - 18.0f * k, cx, cy + 16.0f * k, c, w);
            Vector2 flight[41];
            for (int i = 0; i <= 40; i++)
            {
                const float t = (float)i / 40.0f;
                const float a = t * 4.0f * 2.0f * PI;
                const float r = 9.0f * k * (1.0f - t * 0.55f);
                flight[i] = (Vector2){cx + sinf(a) * r, cy - 12.0f * k + t * 26.0f * k + cosf(a) * 1.6f * k};
            }
            c2d_polyline(flight, 41, c, w);
            break;
        }
        case EXC_ICON_BLOWER:
        {
            /* a nozzle, and the regolith it lifts */
            const Vector2 nozzle[5] = {P(-16, -8), P(-2, -4), P(-2, 4), P(-16, 8), P(-16, -8)};
            c2d_polyline(nozzle, 5, c, w);
            for (int i = -1; i <= 1; i++)
            {
                Vector2 arc[9];
                for (int j = 0; j <= 8; j++)
                {
                    const float t = (float)j / 8.0f;
                    arc[j] = (Vector2){cx + (3.0f + t * 14.0f) * k,
                                       cy + (float)i * (4.0f + t * 6.0f) * k + sinf(t * PI) * -2.0f * k};
                }
                c2d_polyline(arc, 9, c, w * 0.85f);
            }
            break;
        }
    }
    #undef P
}

static void ExcDockDraw(const ExcDashState *s)
{
    ExcLine(DOCK_W - 0.5f, 0.0f, DOCK_W - 0.5f, (float)SURVEY_DASH_DESIGN_H, X_LINE, 1.2f);
    c2d_text_tracked(C2D_W600, 11.0f, "MACHINES", DOCK_W * 0.5f, 26.0f, X_DIM,
                     C2D_ALIGN_CENTER, C2D_BASELINE_ALPHABETIC, 1.6f);

    const int hot = s->pointerIn ? ExcDockHit(s, s->pointer) : -1;
    for (int i = 0; i < s->feed.machineCount; i++)
    {
        const ExcDashMachine *m = &s->feed.machine[i];
        const Rectangle r = ExcDockBay(s, i);
        if (!m->built)
        {
            DashDock_EmptyBay(r);
            continue;
        }
        const bool on = (i == s->feed.activeMachine);
        const bool h = (i == hot) && !on;
        DashDock_Bay(r, on, h);
        c2d_save();
        if (!on) c2d_push_alpha(h ? 0.95f : 0.8f);
        ExcMachineIconDraw(m->icon, r.x + r.width * 0.5f, r.y + r.height * 0.5f, 0.82f,
                           on ? X_CYAN : X_SOFT);
        c2d_restore();
        if (on) DashDock_BayName(r, m->shortName ? m->shortName : m->name);
    }

    if (s->feed.machineCount > 0)
    {
        const Rectangle a = ExcAutoBay(s);
        const bool on = s->feed.autoMachine;
        const bool h = (hot == EXC_DASH_AUTO) && !on;
        DashRRectFillC(a.x, a.y, a.width, a.height, 8.0f,
                       on ? RGBA8(0x0b, 0x2a, 0x38, 1.0f)
                          : (h ? RGBA8(0x0c, 0x22, 0x30, 1.0f) : RGBA8(0x08, 0x15, 0x1e, 1.0f)));
        DashRRectLineC(a.x, a.y, a.width, a.height, 8.0f,
                       on ? X_CYAN : (h ? RGBA8(0x2a, 0x6a, 0x82, 1.0f) : RGBA8(0x1f, 0x3f, 0x52, 1.0f)),
                       on ? 1.6f : 1.2f);
        c2d_text_tracked(C2D_W600, 12.0f, "AUTO", a.x + a.width * 0.5f, a.y + a.height * 0.5f,
                         on ? X_CYAN : X_DIM, C2D_ALIGN_CENTER, C2D_BASELINE_MIDDLE, 1.6f);
    }
}

/* ======================================================================
 * ORE IN THE PLAN -- the number the plan is for, and how much of it is a bet
 * ==================================================================== */

static bool ExcOreBtnOver(Vector2 p) { return XIn(p, DELIN_X, DELIN_Y, DELIN_W, DELIN_H); }

static void ExcOreButton(const ExcDashState *s)
{
    const float x = DELIN_X, y = DELIN_Y, w = DELIN_W, h = DELIN_H;
    const bool hot = s->pointerIn && ExcOreBtnOver(s->pointer);
    const bool pressed = s->colTab == EXC_TAB_PLAN;
    DashRRectFillC(x, y, w, h, 12.0f, pressed ? RGBA8(0x0b, 0x25, 0x33, 1.0f)
                                              : (hot ? RGBA8(0x09, 0x1c, 0x2a, 1.0f) : X_PLATE));
    DashRRectLineC(x, y, w, h, 12.0f, pressed ? X_CYAN : (hot ? X_EDGE2 : X_EDGE), pressed ? 1.6f : 1.2f);

    const float lx = x + 17.0f;
    c2d_text_tracked(C2D_W600, 12.0f, "ORE IN THE PLAN", lx, y + 26.0f, X_DIM,
                     C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC, 2.2f);

    /* the plan glyph: three benches stepping down, and the word */
    {
        const float gx = x + w - 46.0f, gy = y + 22.0f;
        for (int k = 0; k < 3; k++)
        {
            const float inset = (float)k * 4.5f;
            ExcLine(gx + inset, gy + (float)k * 8.0f, gx + 26.0f - inset, gy + (float)k * 8.0f, X_CYAN, 1.6f);
            ExcLine(gx + inset, gy + (float)k * 8.0f, gx + inset + 4.5f, gy + (float)k * 8.0f + 8.0f, X_CYAN, 1.4f);
            ExcLine(gx + 26.0f - inset, gy + (float)k * 8.0f, gx + 21.5f - inset, gy + (float)k * 8.0f + 8.0f, X_CYAN, 1.4f);
        }
        c2d_text_tracked(C2D_W600, 11.0f, "PLAN", gx + 13.0f, gy + 42.0f, X_CYAN,
                         C2D_ALIGN_CENTER, C2D_BASELINE_ALPHABETIC, 1.6f);
    }

    if (!s->sumValid)
    {
        c2d_text(C2D_W700, 36.0f, "\xe2\x80\x94", lx, y + 66.0f, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        DashRRectFillC(lx, y + 80.0f, 264.0f, 7.0f, 3.5f, X_TRACK);
        c2d_text(C2D_W500, 12.0f, "no pit planned \xc2\xb7 tap the cap for a corner", lx, y + 110.0f, X_DIM,
                 C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        return;
    }

    const ExcDashSummary *m = &s->sum;
    char big[24];
    ExcTonnes(big, sizeof(big), m->oreT);
    c2d_text(C2D_W700, 36.0f, big, lx, y + 66.0f, X_BRIGHT, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    const float bw0 = c2d_measure(C2D_W700, 36.0f, big);
    char sub[32];
    snprintf(sub, sizeof(sub), "%s \xc2\xb7 %d%%", s->feed.target ? s->feed.target : "",
             (int)(m->grade * 100.0f + 0.5f));
    c2d_text_tracked(C2D_W600, 14.0f, sub, lx + bw0 + 12.0f, y + 66.0f, X_ORE_INK,
                     C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC, 1.4f);

    /* THE BAR: the ore, split by how it is known. The inferred part is
       hatched -- it is what the plan is betting on. */
    const float bx = lx, by = y + 80.0f, bw = 264.0f, bh = 7.0f;
    DashRRectFillC(bx, by, bw, bh, 3.5f, X_TRACK);
    const float total = m->oreT > 0.0f ? m->oreT : 1.0f;
    const float fM = m->classT[0] / total, fI = m->classT[1] / total, fX = m->classT[2] / total;
    if (m->oreT > 0.0f)
    {
        float cx = bx;
        if (fM > 0.0f) { c2d_rect(cx, by, bw * fM, bh, X_MEASURED); cx += bw * fM; }
        if (fI > 0.0f) { c2d_rect(cx, by, bw * fI, bh, X_INDICATED); cx += bw * fI; }
        if (fX > 0.0f)
        {
            c2d_rect(cx, by, bw * fX, bh, X_INFERRED);
            for (float hx = cx + 2.0f; hx < cx + bw * fX - 1.0f; hx += 5.0f)
                ExcLine(hx, by + bh, fminf(hx + 4.0f, cx + bw * fX), by, X_DIM, 1.0f);
        }
    }

    char legend[96];
    const int pM = (int)(fM * 100.0f + 0.5f), pI = (int)(fI * 100.0f + 0.5f);
    const int pX = m->oreT > 0.0f ? 100 - pM - pI : 0;
    if (m->oreT <= 0.0f)
    {
        snprintf(legend, sizeof(legend), "no ore above the cutoff in this footprint");
        c2d_text(C2D_W500, 12.0f, legend, lx, y + 110.0f, X_DIM, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
        return;
    }
    /* The line must end inside the card: the long form when it fits, then
       without "a bet" (the amber still says it), then the short words. */
    const float room = w - 34.0f;
    char bet[40];
    for (int form = 0; form < 3; form++)
    {
        if (form < 2)
            snprintf(legend, sizeof(legend), "%d%% measured \xc2\xb7 %d%% indicated \xc2\xb7 ", pM, pI);
        else
            snprintf(legend, sizeof(legend), "%d%% meas \xc2\xb7 %d%% ind \xc2\xb7 ", pM, pI);
        if (form == 0 && pX >= 30)
            snprintf(bet, sizeof(bet), "%d%% inferred \xe2\x80\x94 a bet", pX);
        else
            snprintf(bet, sizeof(bet), form < 2 ? "%d%% inferred" : "%d%% inf", pX);
        if (c2d_measure(C2D_W500, 12.0f, legend) + c2d_measure(C2D_W500, 12.0f, bet) <= room) break;
    }
    c2d_text(C2D_W500, 12.0f, legend, lx, y + 110.0f, X_LABEL, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    const float lw = c2d_measure(C2D_W500, 12.0f, legend);
    c2d_text(C2D_W500, 12.0f, bet, lx + lw, y + 110.0f, pX >= 30 ? X_AMBER : X_LABEL,
             C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
}

/* ======================================================================
 * THE PILL -- where the cut is in its life
 * ==================================================================== */

static void ExcPill(const ExcDashState *s)
{
    char t[96];
    Color ink = X_SOFT, edge = RGBA8(0x1f, 0x6f, 0x86, 1.0f), fill = RGBA8(0x06, 0x20, 0x2b, 1.0f);
    bool ring = false;
    ExcDashPlan p;
    const bool has = ExcLivePlan(s, &p);
    const int benches = has ? p.benches : 0;
    switch (ExcDash_Phase(s))
    {
        case EXC_PH_AIM:
            ring = true;
            snprintf(t, sizeof(t), "AIM \xc2\xb7 TAP THE CAP FOR A CORNER");
            break;
        case EXC_PH_SPAN:
            ring = true;
            snprintf(t, sizeof(t), "SPAN \xc2\xb7 %d \xc3\x97 %d SPOTS \xc2\xb7 TAP THE OTHER CORNER",
                     p.x1 - p.x0 + 1, p.y1 - p.y0 + 1);
            break;
        case EXC_PH_DEPTH:
            ring = true;
            snprintf(t, sizeof(t), "FLOOR \xc2\xb7 %d BENCH%s \xc2\xb7 %d m \xc2\xb7 TAP TO SET",
                     benches, benches == 1 ? "" : "ES", (int)(ExcBenchFloorM(benches - 1) + 0.5f));
            break;
        case EXC_PH_PLANNED:
            ink = X_AMBER;
            edge = RGBA8(0x6b, 0x54, 0x20, 1.0f);
            fill = RGBA8(0x1b, 0x15, 0x08, 1.0f);
            snprintf(t, sizeof(t), "PLANNED \xc2\xb7 %d BENCH%s \xc2\xb7 %d m",
                     benches, benches == 1 ? "" : "ES", (int)(ExcBenchFloorM(benches - 1) + 0.5f));
            break;
        case EXC_PH_CUTTING:
            snprintf(t, sizeof(t), "DIGGING \xc2\xb7 BENCH %d OF %d", s->feed.cutBench + 1, benches);
            break;
        case EXC_PH_PAUSED:
            ink = X_ORANGE;
            edge = RGBA8(0x6b, 0x45, 0x1c, 1.0f);
            fill = RGBA8(0x1b, 0x12, 0x08, 1.0f);
            snprintf(t, sizeof(t), "PAUSED \xc2\xb7 BENCH %d OF %d", s->feed.cutBench + 1, benches);
            break;
        case EXC_PH_DONE:
            ink = X_GREEN;
            edge = RGBA8(0x24, 0x5e, 0x3a, 1.0f);
            fill = RGBA8(0x07, 0x1b, 0x10, 1.0f);
            snprintf(t, sizeof(t), "PIT DONE \xc2\xb7 TAP THE CAP FOR THE NEXT");
            break;
    }
    Dash_Pill(PILL_R, PILL_Y, PILL_H, t, ink, edge, fill, ring);
}

/* ======================================================================
 * THE PITS, IN THE BLOCK
 * ==================================================================== */

/* bench b of a plan, as Holo3D draws it, cut `done` of the way (0..1) --
   rows of the lattice are taken out one after the other, so the face
   advances across the bench in v */
static bool ExcBenchOf(const ExcDashState *s, const ExcDashPlan *p, int b, float done,
                       H3DPitBench *out)
{
    const float n = (float)ExcLattice(s);
    const int x0 = p->x0 + b, x1 = p->x1 - b, y0 = p->y0 + b, y1 = p->y1 - b;
    if (x1 < x0 || y1 < y0 || done <= 0.0f) return false;
    /* whole rows: those taken out, and the one the machine is in */
    const int rows = y1 - y0 + 1;
    int open = (int)ceilf(fminf(1.0f, done) * (float)rows - 1e-4f);
    if (open < 1) open = 1;
    if (open > rows) open = rows;
    out->u0 = (float)x0 / n;
    out->u1 = (float)(x1 + 1) / n;
    out->v0 = (float)y0 / n;
    out->v1 = (float)(y0 + open) / n;
    out->top01 = b == 0 ? -1.0f : ExcBenchTopM(b) / DRILL_TARGET_M;
    out->floor01 = ExcBenchFloorM(b) / DRILL_TARGET_M;
    return true;
}

typedef struct ExcMarkCtx { const ExcDashState *s; } ExcMarkCtx;

/* THE MACHINE ON THE FLOOR, where it is working, hidden by the rim as the
   floor is */
static void ExcMarkMachine(void *ctx, int bench)
{
    const ExcDashState *s = ((const ExcMarkCtx *)ctx)->s;
    if (bench != s->feed.cutBench) return;
    if (s->feed.cut != EXC_CUT_CUTTING && s->feed.cut != EXC_CUT_PAUSED) return;
    const float n = (float)ExcLattice(s);
    const float u = ((float)s->feed.spotX + 0.5f) / n, v = ((float)s->feed.spotY + 0.5f) / n;
    const Vector2 p = Holo3D_ColumnPoint(g_dashModel, u, v, ExcBenchFloorM(bench) / DRILL_TARGET_M);
    const float k = 0.62f;
    /* a body on two wheels, its lamp lit while it digs */
    DashRRectFillC(p.x - 13.0f * k, p.y - 15.0f * k, 26.0f * k, 12.0f * k, 2.5f, RGBA8(0x1a, 0x2c, 0x38, 1.0f));
    DashRRectLineC(p.x - 13.0f * k, p.y - 15.0f * k, 26.0f * k, 12.0f * k, 2.5f, X_BRIGHT, 1.3f);
    c2d_disc((Vector2){p.x - 7.0f * k, p.y - 2.0f * k}, 4.6f * k, RGBA8(0x0a, 0x12, 0x18, 1.0f));
    c2d_disc((Vector2){p.x + 7.0f * k, p.y - 2.0f * k}, 4.6f * k, RGBA8(0x0a, 0x12, 0x18, 1.0f));
    ExcCircle(p.x - 7.0f * k, p.y - 2.0f * k, 4.6f * k, X_BRIGHT, 1.2f);
    ExcCircle(p.x + 7.0f * k, p.y - 2.0f * k, 4.6f * k, X_BRIGHT, 1.2f);
    const bool lit = s->feed.cut == EXC_CUT_CUTTING && fmodf(s->t, 1.0f) < 0.6f;
    c2d_disc((Vector2){p.x, p.y - 18.0f * k}, 2.6f, lit ? X_AMBER : RGBA8(0x6b, 0x54, 0x20, 1.0f));
}

static void ExcDrawPitOf(const ExcDashState *s, const ExcDashPlan *p, const float *progress,
                         bool marker)
{
    H3DPit pit;
    memset(&pit, 0, sizeof(pit));
    for (int b = 0; b < p->benches && b < H3D_PIT_MAX; b++)
    {
        const float done = progress ? progress[b] : 1.0f;
        if (!ExcBenchOf(s, p, b, done, &pit.bench[pit.count])) break;
        pit.count++;
        if (done < 1.0f) break;           /* the bench below has not begun */
    }
    if (pit.count == 0) return;
    pit.oreAt = (H3DOreFn)s->feed.oreAt;
    pit.oreCtx = s->feed.ctx;
    pit.ore = X_ORE;
    static ExcMarkCtx mark;
    mark.s = s;
    if (marker)
    {
        pit.onBench = ExcMarkMachine;
        pit.benchCtx = &mark;
    }
    Holo3D_DrawPit(g_dashModel, &s->block, &pit);
}

/* a footprint's outline on the cap, following the ground */
static int ExcCapLoop(const ExcDashState *s, int x0, int y0, int x1, int y1, Vector2 *out, int max)
{
    const float n = (float)ExcLattice(s);
    const float u0 = (float)x0 / n, u1 = (float)(x1 + 1) / n, v0 = (float)y0 / n, v1 = (float)(y1 + 1) / n;
    const float cu[5] = {u0, u1, u1, u0, u0}, cv[5] = {v0, v0, v1, v1, v0};
    const int steps = 10;
    int k = 0;
    for (int e = 0; e < 4; e++)
        for (int i = 0; i < steps && k < max - 1; i++)
        {
            const float t = (float)i / (float)steps;
            out[k++] = Holo3D_CapPoint(g_dashModel, cu[e] + (cu[e + 1] - cu[e]) * t,
                                       cv[e] + (cv[e + 1] - cv[e]) * t);
        }
    out[k++] = out[0];
    return k;
}

/* a rectangle at one depth, closed */
static void ExcDepthLoop(const ExcDashState *s, int x0, int y0, int x1, int y1, float depth01, Vector2 *out)
{
    const float n = (float)ExcLattice(s);
    const float u0 = (float)x0 / n, u1 = (float)(x1 + 1) / n, v0 = (float)y0 / n, v1 = (float)(y1 + 1) / n;
    out[0] = Holo3D_ColumnPoint(g_dashModel, u0, v0, depth01);
    out[1] = Holo3D_ColumnPoint(g_dashModel, u1, v0, depth01);
    out[2] = Holo3D_ColumnPoint(g_dashModel, u1, v1, depth01);
    out[3] = Holo3D_ColumnPoint(g_dashModel, u0, v1, depth01);
    out[4] = out[0];
}

/* THE PLAN, NOT YET DUG: the benches as a dashed amber frame through the
   ground -- each bench's floor, and the step down to it */
static void ExcDrawPlanFrame(const ExcDashState *s, const ExcDashPlan *p, int from, Color c)
{
    for (int b = from; b < p->benches; b++)
    {
        const int x0 = p->x0 + b, x1 = p->x1 - b, y0 = p->y0 + b, y1 = p->y1 - b;
        if (x1 < x0 || y1 < y0) break;
        const float fl = ExcBenchFloorM(b) / DRILL_TARGET_M;
        Vector2 floorLoop[5], topLoop[64];
        ExcDepthLoop(s, x0, y0, x1, y1, fl, floorLoop);
        c2d_dashed_polyline(floorLoop, 5, 6.0f, 4.0f, c, 1.5f);
        if (b > 0)
        {
            Vector2 rim[5];
            ExcDepthLoop(s, x0, y0, x1, y1, ExcBenchTopM(b) / DRILL_TARGET_M, rim);
            c2d_dashed_polyline(rim, 5, 6.0f, 4.0f, c, 1.3f);
            for (int k = 0; k < 4; k++)
            {
                const Vector2 e[2] = {rim[k], floorLoop[k]};
                c2d_dashed_polyline(e, 2, 4.0f, 4.0f, c, 1.2f);
            }
        }
        else
        {
            const int nTop = ExcCapLoop(s, x0, y0, x1, y1, topLoop, 64);
            (void)nTop;
            /* the corners, from the cap down to the floor */
            const int idx[4] = {0, 10, 20, 30};
            for (int k = 0; k < 4; k++)
            {
                const Vector2 e[2] = {topLoop[idx[k]], floorLoop[k]};
                c2d_dashed_polyline(e, 2, 4.0f, 4.0f, c, 1.2f);
            }
        }
    }
}

static void ExcDrawFootprint(const ExcDashState *s, const ExcDashPlan *p, Color c, float fillA)
{
    Vector2 loop[64];
    const int n = ExcCapLoop(s, p->x0, p->y0, p->x1, p->y1, loop, 64);
    if (fillA > 0.0f) c2d_fill_poly(loop, n - 1, (Color){c.r, c.g, c.b, (unsigned char)(fillA * 255.0f)});
    c2d_polyline(loop, n, c, 2.0f);
}

static void ExcDrawReach(const ExcDashState *s)
{
    int lo, hi;
    ExcReach(s, &lo, &hi);
    if (lo <= 0 && hi >= ExcLattice(s) - 1) return;
    Vector2 loop[64];
    const int n = ExcCapLoop(s, lo, lo, hi, hi, loop, 64);
    c2d_dashed_polyline(loop, n, 7.0f, 5.0f, RGBA8(0x8f, 0xd6, 0xff, 0.55f), 1.3f);
}

/* ======================================================================
 * THE BENCH TAGS, beside the ruler
 * ==================================================================== */

static float ExcTagW(const char *cap, const char *main, const char *tail)
{
    const float wc = c2d_measure(C2D_W600, 11.0f, cap) + (float)strlen(cap) * 1.4f;
    float wm = c2d_measure(C2D_W700, 16.0f, main);
    if (tail) wm += 6.0f + c2d_measure(C2D_W500, 12.0f, tail);
    return (wc > wm ? wc : wm) + 24.0f;
}

static void ExcTag(float x, float y, const char *cap, const char *main, const char *tail,
                   Color ink, bool dashed)
{
    const float h = 50.0f;
    const float w = ExcTagW(cap, main, tail);
    if (dashed)
    {
        DashRRectFillC(x, y - h * 0.5f, w, h, 7.0f, RGBA8(0x14, 0x10, 0x05, 0.92f));
        Vector2 v[5] = {{x, y - h * 0.5f}, {x + w, y - h * 0.5f}, {x + w, y + h * 0.5f},
                        {x, y + h * 0.5f}, {x, y - h * 0.5f}};
        c2d_dashed_polyline(v, 5, 5.0f, 4.0f, ink, 1.2f);
    }
    else
    {
        DashRRectFillC(x, y - h * 0.5f, w, h, 7.0f, RGBA8(0x05, 0x14, 0x1e, 0.94f));
        DashRRectLineC(x, y - h * 0.5f, w, h, 7.0f, ink, 1.2f);
    }
    c2d_text_tracked(C2D_W600, 11.0f, cap, x + 12.0f, y - 7.0f, ink,
                     C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC, 1.4f);
    c2d_text(C2D_W700, 16.0f, main, x + 12.0f, y + 15.0f, X_BRIGHT, C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    if (tail)
    {
        const float mw = c2d_measure(C2D_W700, 16.0f, main);
        c2d_text(C2D_W500, 12.0f, tail, x + 12.0f + mw + 6.0f, y + 15.0f, ink,
                 C2D_ALIGN_LEFT, C2D_BASELINE_ALPHABETIC);
    }
}

/* beside the ruler's labels, and never off the stage */
static float ExcTagX(float rx, const char *cap, const char *main, const char *tail)
{
    const float w = ExcTagW(cap, main, tail);
    float x = rx + 92.0f;
    const float xMax = STAGE_X + STAGE_W - STAGE_PAD - w;
    return x > xMax ? xMax : x;
}

static void ExcBenchTags(const ExcDashState *s, float rx, float ry0, float ry1)
{
    ExcDashPlan p;
    if (!ExcLivePlan(s, &p) || p.benches < 1) return;
    const float span = ry1 - ry0;
    const ExcDashPhase ph = ExcDash_Phase(s);
    char cap[48], main[24], tail[48], a[16], b[16];

    if (ph == EXC_PH_CUTTING || ph == EXC_PH_PAUSED)
    {
        const int cb = s->feed.cutBench < p.benches ? s->feed.cutBench : p.benches - 1;
        const float top = ExcBenchTopM(cb), bot = ExcBenchFloorM(cb);
        const float yb = ry0 + span * ((top + bot) * 0.5f / DRILL_TARGET_M);
        snprintf(cap, sizeof(cap), "BENCH %d \xc2\xb7 %d\xe2\x80\x93%d m", cb + 1, (int)top, (int)bot);
        snprintf(main, sizeof(main), "%d%%", (int)(s->feed.benchProgress[cb] * 100.0f));
        /* HOW LONG THE PIT HAS LEFT, at the rate it is going: a pit is
           thousands of tonnes and a machine moves hundreds a day, and without
           this the scale of what was planned is invisible */
        char cutTail[48];
        snprintf(cutTail, sizeof(cutTail), "cut");
        if (s->sumValid && ph == EXC_PH_CUTTING && s->feed.outPerDay > 0.5f)
        {
            float left = 0.0f;
            for (int b = cb; b < p.benches && b < EXC_DASH_BENCHES; b++)
            {
                const float done = b == cb ? s->feed.benchProgress[b] : 0.0f;
                left += s->sum.benchRockT[b] * (1.0f - fminf(1.0f, done));
            }
            const float days = left / s->feed.outPerDay;
            if (days >= 2.0f)
                snprintf(cutTail, sizeof(cutTail), "cut \xc2\xb7 pit ~%d days to go", (int)(days + 0.5f));
            else
                snprintf(cutTail, sizeof(cutTail), "cut \xc2\xb7 pit nearly done");
        }
        ExcTag(ExcTagX(rx, cap, main, cutTail), yb, cap, main, cutTail,
               ph == EXC_PH_PAUSED ? X_ORANGE : X_CYAN, false);
        if (cb + 1 < p.benches && s->sumValid)
        {
            const int nb = cb + 1;
            const float y2 = ry0 + span * ((ExcBenchTopM(nb) + ExcBenchFloorM(nb)) * 0.5f / DRILL_TARGET_M);
            snprintf(cap, sizeof(cap), "NEXT \xc2\xb7 BENCH %d TO %d m", nb + 1, (int)ExcBenchFloorM(nb));
            ExcTonnes(a, sizeof(a), s->sum.benchOreT[nb]);
            ExcTonnes(b, sizeof(b), s->sum.benchRockT[nb] - s->sum.benchOreT[nb]);
            snprintf(tail, sizeof(tail), "ore \xc2\xb7 %s waste", b);
            ExcTag(ExcTagX(rx, cap, a, tail), fmaxf(y2, yb + 58.0f), cap, a, tail, X_AMBER, true);
        }
        return;
    }
    if (ph == EXC_PH_DEPTH || ph == EXC_PH_PLANNED)
    {
        const int fb = p.benches - 1;
        const float yb = ry0 + span * (ExcBenchFloorM(fb) / DRILL_TARGET_M);
        snprintf(cap, sizeof(cap), "FLOOR \xc2\xb7 BENCH %d", p.benches);
        snprintf(main, sizeof(main), "%d m", (int)ExcBenchFloorM(fb));
        if (s->sumValid)
        {
            ExcTonnes(a, sizeof(a), s->sum.oreT);
            snprintf(tail, sizeof(tail), "%s ore", a);
        }
        else tail[0] = '\0';
        const char *t = tail[0] ? tail : NULL;
        ExcTag(ExcTagX(rx, cap, main, t), fminf(yb, ry1 - 26.0f), cap, main, t, X_AMBER, true);
    }
}

/* ======================================================================
 * THE CURSOR TAG -- what the next tap does
 * ==================================================================== */

static bool ExcOnStage(const ExcDashState *s, Vector2 p)
{
    if (p.x < STAGE_X || p.x > STAGE_X + STAGE_W || p.y < 0.0f || p.y > TICK_Y - 4.0f) return false;
    if (ExcOreBtnOver(p)) return false;
    if (s->logOpen && XIn(p, LOG_X, LOG_Y, LOG_W, LOG_H)) return false;
    return true;
}

/* how deep the pull reaches: the pointer's height against the footprint's
   own column, in benches */
static int ExcPullBenches(const ExcDashState *s, Vector2 pt, const ExcDashPlan *fp)
{
    const float n = (float)ExcLattice(s);
    const float u = ((float)(fp->x0 + fp->x1) * 0.5f + 0.5f) / n;
    const float v = ((float)(fp->y0 + fp->y1) * 0.5f + 0.5f) / n;
    const Vector2 top = Holo3D_CapPoint(g_dashModel, u, v);
    const Vector2 bot = Holo3D_ColumnPoint(g_dashModel, u, v, 1.0f);
    const float spanY = bot.y - top.y;
    if (spanY <= 1.0f) return 1;
    const float m = Clampf01v((pt.y - top.y) / spanY) * DRILL_TARGET_M;
    int b = 1;
    while (b < EXC_DASH_BENCHES && m > ExcBenchFloorM(b - 1)) b++;
    return b;
}

static void ExcDrawCursor(const ExcDashState *s)
{
    if (!s->pointerIn) return;
    const bool dragging = s->down && s->moved && s->onBlock && s->slider == 0;
    if (dragging || (s->overBody && s->gesture == 0))
    {
        DashDrawGrabHand(s->pointer, dragging);
        return;
    }
    if (!ExcOnStage(s, s->pointer)) return;
    const Vector2 at = {s->pointer.x + 22.0f, s->pointer.y - 44.0f};
    char cap[48], main[48];
    switch (ExcDash_Phase(s))
    {
        case EXC_PH_SPAN:
        {
            /* off the cap the footprint holds where the pointer left it; a
               tag trailing the pointer through empty space read as loose */
            if (!s->capOn) return;
            ExcDashPlan p = ExcFootprint(s, 1);
            snprintf(cap, sizeof(cap), "OPPOSITE CORNER");
            snprintf(main, sizeof(main), "%d \xc3\x97 %d spots", p.x1 - p.x0 + 1, p.y1 - p.y0 + 1);
            DashCursorTag(at, cap, main, s->refusal[0] ? X_ORANGE : X_BRIGHT);
            return;
        }
        case EXC_PH_DEPTH:
        {
            /* the floor itself is tagged on the ruler; the pointer only
               speaks when the pull asks for more than the pit can go */
            ExcDashPlan p = ExcFootprint(s, s->benches);
            const int want = ExcPullBenches(s, s->pointer, &p);
            if (want <= s->benches) return;
            snprintf(cap, sizeof(cap), "FLOOR \xc2\xb7 %s", s->benches >= s->feed.maxBenches
                     ? "THIS TIER'S DEEPEST" : "WIDEN TO GO DEEPER");
            snprintf(main, sizeof(main), "%d m", (int)ExcBenchFloorM(s->benches - 1));
            DashCursorTag(at, cap, main, X_ORANGE);
            return;
        }
        default:
            break;
    }
    if (s->capOn && ExcCanPlan(s))
    {
        int x, y;
        ExcSpotAt(s, s->capU, s->capV, &x, &y);
        snprintf(cap, sizeof(cap), "FIRST CORNER");
        snprintf(main, sizeof(main), "spot %d/%d", x, y);
        DashCursorTag(at, cap, main, X_BRIGHT);
    }
}

/* ======================================================================
 * THE DRAW
 * ==================================================================== */

void ExcDash_Draw(ExcDashState *s, Rectangle region, float dt)
{
    if (!s) return;
    DashKeepOut_Clear();
    if (!SurveyDash_Init())
    {
        DrawRectangleRec(region, DashC_Bg());
        const char *msg = "EXCAVATION CONSOLE UNAVAILABLE - no render target";
        const int tw = MeasureText(msg, 20);
        DrawText(msg, (int)(region.x + (region.width - tw) * 0.5f),
                 (int)(region.y + region.height * 0.5f - 10.0f), 20, (Color){0xff, 0x8a, 0x5a, 255});
        return;
    }
    if (!s->started) ExcDash_Reset(s);
    s->t += dt;

    Holo3D_Tick(&s->block, dt, (float)GetTime());
    s->block.time = (float)GetTime();
    s->block.pitch = EXC_BLOCK_PITCH;
    s->view.cx = DASH_BLOCK_CX;
    s->view.cy = EXC_BLOCK_CY;
    s->view.zoom = EXC_BLOCK_ZOOM;

    ExcRefreshSummary(s, dt);
    ExcColumn_Follow(s);

    C2DSurface *surf = DashSurface();
    c2d_begin(surf, DashC_Bg());

    ExcDockDraw(s);

    /* THE BLOCK: the same ground, fogged by the same knowledge, as the
       survey console draws it */
    Holo3D_GroundBlend(g_dashModel, 1.0f);
    Holo3D_SetFog(g_dashModel, s->feed.knowledge ? DashFogKnow : NULL, (void *)s->feed.knowledge);
    Holo3D_Render(g_dashModel, &s->block, &s->view);

    const ExcDashPhase ph = ExcDash_Phase(s);
    if (ph == EXC_PH_AIM || ph == EXC_PH_SPAN || ph == EXC_PH_DEPTH || ph == EXC_PH_DONE ||
        ph == EXC_PH_PLANNED)
        ExcDrawReach(s);

    /* the pits already dug, then the one being cut */
    for (int i = 0; i < s->feed.pitCount && i < EXC_DASH_PITS_MAX; i++)
        ExcDrawPitOf(s, &s->feed.pit[i], NULL, false);
    if (s->feed.cut == EXC_CUT_CUTTING || s->feed.cut == EXC_CUT_PAUSED)
        ExcDrawPitOf(s, &s->feed.plan, s->feed.benchProgress, true);

    /* the plan's frame: what is still to dig */
    {
        ExcDashPlan p;
        if (ExcLivePlan(s, &p))
        {
            int from = 0;
            if (s->feed.cut == EXC_CUT_CUTTING || s->feed.cut == EXC_CUT_PAUSED)
            {
                from = s->feed.cutBench + 1;
            }
            const bool refused = s->refusal[0] != '\0';
            const Color c = refused ? X_ORANGE : X_AMBER;
            if (ph == EXC_PH_SPAN)
                ExcDrawFootprint(s, &p, refused ? X_ORANGE : X_CYAN, 0.10f);
            else
            {
                ExcDrawFootprint(s, &p, from == 0 ? c : RGBA8(0xff, 0xc8, 0x4d, 0.75f),
                                 ph == EXC_PH_DEPTH ? 0.08f : 0.0f);
                ExcDrawPlanFrame(s, &p, from, c);
            }
        }
    }

    /* the spot a tap would take */
    if (s->capOn && ExcCanPlan(s) && s->gesture == 0 && !s->overBody)
    {
        int x, y;
        ExcSpotAt(s, s->capU, s->capV, &x, &y);
        ExcDashPlan one = {x, y, x, y, 1};
        ExcDrawFootprint(s, &one, X_BRIGHT, 0.18f);
    }

    float rx = 0.0f, ry0 = 0.0f, ry1 = 0.0f;
    DashDrawHeightLog(&rx, &ry0, &ry1);
    ExcBenchTags(s, rx, ry0, ry1);

    ExcOreButton(s);
    ExcPill(s);

    ExcColumn_Draw(s);

    /* the ticker, and the log it opens over the stage */
    DashLog_BindTo(&s->log);
    {
        char count[32];
        snprintf(count, sizeof(count), "%d PIT%s DUG", s->feed.pitCount, s->feed.pitCount == 1 ? "" : "S");
        const bool hot = s->pointerIn && DashTicker_OverLogBtn(s->pointer);
        DashTicker_DrawWith(s->log.count > 0 ? &s->log.entry[0] : NULL, s->log.count, count,
                            s->logOpen, hot);
        if (s->logOpen)
        {
            s->logScroll = fminf(fmaxf(s->logScroll, 0.0f),
                                 Dash_LogMaxScroll(LOG_H, s->log.entry, s->log.count));
            Dash_Log(LOG_X, LOG_Y, LOG_W, LOG_H, s->log.entry, s->log.count, s->logScroll);
        }
    }

    ExcDrawCursor(s);

    c2d_end();
    c2d_present_into(surf, region);
}

/* ======================================================================
 * INPUT -- screen points in, design space inside
 * ==================================================================== */

static Vector2 ExcToDesign(Rectangle region, Vector2 p)
{
    return SurveyDash_ToDesign(region, p);
}

void ExcDash_Hover(ExcDashState *s, Rectangle region, Vector2 screenPt)
{
    if (!s || !s->started) return;
    const Vector2 d = ExcToDesign(region, screenPt);
    s->pointer = d;
    s->pointerIn = d.x >= 0.0f && d.x <= (float)SURVEY_DASH_DESIGN_W &&
                   d.y >= 0.0f && d.y <= (float)SURVEY_DASH_DESIGN_H;
    s->capOn = false;
    s->overBody = false;
    if (!s->pointerIn || !g_dashModel || !ExcOnStage(s, d)) return;
    const bool inBlock = d.x >= DASH_BLOCK_X0 && d.x <= DASH_BLOCK_X1 &&
                         d.y >= DASH_BLOCK_Y0 && d.y <= DASH_BLOCK_Y1;
    if (!inBlock) return;
    s->capOn = Holo3D_HitCap(g_dashModel, d.x, d.y, &s->capU, &s->capV);
    s->overBody = !s->capOn && Holo3D_Hit(g_dashModel, d.x, d.y) >= 0;

    /* the gesture follows the pointer */
    if (s->gesture == 1 && s->capOn)
        ExcSpotAt(s, s->capU, s->capV, &s->bx, &s->by);
    if (s->gesture == 2)
    {
        ExcDashPlan fp = ExcFootprint(s, 1);
        const int want = ExcPullBenches(s, d, &fp);
        const int max = ExcMaxBenches(s, &fp);
        s->benches = want < max ? want : max;
    }
}

void ExcDash_Press(ExcDashState *s, Rectangle region, Vector2 screenPt)
{
    if (!s || !s->started) return;
    const Vector2 d = ExcToDesign(region, screenPt);
    s->down = true;
    s->moved = false;
    s->downPt = d;
    s->onBlock = d.x >= DASH_BLOCK_X0 && d.x <= DASH_BLOCK_X1 &&
                 d.y >= DASH_BLOCK_Y0 && d.y <= DASH_BLOCK_Y1 && ExcOnStage(s, d);

    /* the open log lies over the stage: a press on it is reading, a press
       on the stage outside it closes it and does nothing else */
    if (s->logOpen)
    {
        if (XIn(d, LOG_X, LOG_Y, LOG_W, LOG_H)) { s->down = false; return; }
        if (ExcOnStage(s, d)) { s->logOpen = false; s->down = false; return; }
    }
    if (XIn(d, TICK_X, TICK_Y, TICK_W, TICK_H))
    {
        s->logOpen = !s->logOpen;
        s->logScroll = 0.0f;
        s->down = false;
        return;
    }
    if (ExcOreBtnOver(d))
    {
        s->colTab = s->colTab == EXC_TAB_PLAN ? EXC_TAB_DIG : EXC_TAB_PLAN;
        s->down = false;
        return;
    }
    {
        const int bay = ExcDockHit(s, d);
        if (bay >= 0)
        {
            s->out.pickMachine = bay;
            s->down = false;
            return;
        }
        if (d.x < STAGE_X) { s->down = false; return; }
    }
    if (d.x >= COL_X)
    {
        s->down = false;
        if (ExcColumn_Press(s, d)) s->down = true;     /* a slider: follow the drag */
        return;
    }
}

void ExcDash_Drag(ExcDashState *s, Rectangle region, Vector2 delta)
{
    if (!s || !s->started || !s->down) return;
    if (s->slider != 0)
    {
        ExcColumn_Slide(s, s->pointer);
        return;
    }
    if (!s->onBlock) return;
    (void)region;
    C2DSurface *surf = DashSurface();
    const float k = (surf && surf->dst.width > 0.0f) ? (float)surf->w / surf->dst.width : 1.0f;
    if (fabsf(delta.x) + fabsf(delta.y) > 0.0f) s->moved = true;
    s->block.yaw += delta.x * k * 0.006f;
    s->block.fast = true;
}

void ExcDash_Release(ExcDashState *s, Rectangle region, Vector2 screenPt)
{
    if (!s || !s->started) return;
    const Vector2 d = ExcToDesign(region, screenPt);
    s->block.fast = false;
    if (s->slider != 0)
    {
        ExcColumn_Slide(s, d);
        s->slider = 0;
        s->down = false;
        return;
    }
    const bool tap = s->down && !s->moved;
    s->down = false;
    s->moved = false;
    if (!tap || !ExcOnStage(s, d)) return;

    char msg[96];
    if (s->gesture == 2)
    {
        /* the tap that sets the floor -- anywhere on the stage, since the
           deepest floor can sit below the block's own rectangle */
        ExcDashPlan p = ExcFootprint(s, s->benches);
        const char *why = s->feed.check ? s->feed.check(s->feed.ctx, &p) : NULL;
        if (why)
        {
            snprintf(msg, sizeof(msg), "%s. Pick the corners again.", why);
            ExcLog(s, msg, NULL);
            s->gesture = 0;
            return;
        }
        s->out.commit = true;
        s->out.plan = p;
        s->gesture = 0;
        snprintf(msg, sizeof(msg), "Pit planned: %d \xc3\x97 %d spots, %d bench%s to %d m. START CUT when ready.",
                 p.x1 - p.x0 + 1, p.y1 - p.y0 + 1, p.benches, p.benches == 1 ? "" : "es",
                 (int)ExcBenchFloorM(p.benches - 1));
        ExcLog(s, msg, NULL);
        return;
    }

    if (!s->onBlock) return;
    float u, v;
    if (!Holo3D_HitCap(g_dashModel, d.x, d.y, &u, &v)) return;

    if (!ExcCanPlan(s))
    {
        ExcLog(s, "A pit is being cut. STOP it in the DIG column to plan another.", NULL);
        return;
    }
    if (s->gesture == 0)
    {
        ExcSpotAt(s, u, v, &s->ax, &s->ay);
        s->bx = s->ax;
        s->by = s->ay;
        s->gesture = 1;
        s->colTab = EXC_TAB_PLAN;
        snprintf(msg, sizeof(msg), "Corner at %d/%d. Tap the opposite corner.", s->ax, s->ay);
        ExcLog(s, msg, NULL);
        return;
    }
    if (s->gesture == 1)
    {
        ExcSpotAt(s, u, v, &s->bx, &s->by);
        /* A footprint the game will not take is refused here, at the corner
           that made it, rather than after a floor has been pulled for it.
           The second corner stays live, so the pointer can move off. */
        if (s->feed.check)
        {
            const ExcDashPlan p = ExcFootprint(s, 1);
            const char *why = s->feed.check(s->feed.ctx, &p);
            if (why)
            {
                snprintf(msg, sizeof(msg), "%s. Move the corner and tap again.", why);
                ExcLog(s, msg, NULL);
                return;
            }
        }
        s->gesture = 2;
        s->benches = 1;
        ExcLog(s, "Footprint set. Pull down for a floor, then tap.", NULL);
    }
}

void ExcDash_Wheel(ExcDashState *s, Rectangle region, Vector2 screenPt, float notches)
{
    if (!s || !s->started || !s->logOpen) return;
    const Vector2 d = ExcToDesign(region, screenPt);
    if (!XIn(d, LOG_X, LOG_Y, LOG_W, LOG_H)) return;
    s->logScroll -= notches * Dash_LogRowH() * 2.0f;
}

void ExcDash_Cancel(ExcDashState *s)
{
    if (!s || !s->started) return;
    if (s->gesture == 2) { s->gesture = 1; ExcLog(s, "Floor cancelled. Tap the opposite corner.", NULL); return; }
    if (s->gesture == 1) { s->gesture = 0; ExcLog(s, "Corner cancelled.", NULL); return; }
    if (s->feed.cut == EXC_CUT_PLANNED)
    {
        s->out.clear = true;
        ExcLog(s, "Plan dropped.", NULL);
    }
}

SurveyDashCursor ExcDash_Cursor(const ExcDashState *s)
{
    if (!s || !s->started || !s->pointerIn) return SDC_ARROW;
    const Vector2 p = s->pointer;
    if (s->down && s->moved && s->onBlock && s->slider == 0) return SDC_HIDDEN;
    if (XIn(p, TICK_X, TICK_Y, TICK_W, TICK_H) || ExcOreBtnOver(p) || ExcDockHit(s, p) >= 0 ||
        ExcColumn_Hot(s, p)) return SDC_HAND;
    if (s->logOpen && XIn(p, LOG_X, LOG_Y, LOG_W, LOG_H)) return SDC_ARROW;
    if (s->overBody && s->gesture == 0) return SDC_HIDDEN;   /* the console draws the hand */
    return SDC_ARROW;
}
