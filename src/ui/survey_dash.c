/* survey_dash.c — see survey_dash.h. */
#include "survey_dash_internal.h"
#include "bed_palette.h"

#include "c2d.h"

#include <stdio.h>
#include <math.h>
#include <string.h>


/* The console ships supersampled: Canvas antialiases coverage and raylib does
 * not, and 2 is where that stops paying (docs/design/prospecting/
 * holo3d-inventory.md).
 *
 * NOT ON THE WEB. Supersampling multiplies EVERY offscreen target the shim
 * owns. At 2 a design-sized target is 3072x1536 -- 18 MB apiece -- and seven
 * of them are design-sized: the surface, four clip layers and Holo3D's two
 * ghost buffers. That is 126 MB, plus a depth renderbuffer on each and the
 * downsampled blur pairs on top. A browser tab refuses somewhere in there,
 * and raylib answers a refused LoadRenderTexture with id 0. Binding id 0 is
 * binding the CANVAS -- at the viewport the texture asked for. That is
 * exactly "drawing to a destination rect smaller than the viewport rect",
 * and why the page came up broken with no error in it.
 *
 * At 1 the same seven come to 31 MB. The visual diff gate is measured at 2
 * and is a desktop and CI concern; the phone gets a console instead of a
 * blank screen, which is the better trade. */
#if defined(PLATFORM_WEB) || defined(__EMSCRIPTEN__)
  #define DASH_SS 1
#else
  #define DASH_SS 2
#endif

/* THE ONLY FILE STATICS LEFT, and they are the process's, not a console's:
 * one render surface, one set of fonts, one block geometry, shared by every
 * console that draws. Everything a console remembers is in SurveyDashState. */
static bool         g_resReady = false;
static C2DSurface   g_surf;
Holo3DModel *g_dashModel = NULL;

/* What ground the ONE model is currently carrying. It is the model's
 * property, not a console's: two prospecting units have different ground and
 * whichever is on screen has to re-apply its own. */
static void *g_groundCtx = NULL;
static int   g_groundRev = -1;

static float g_revealSlowmo = 1.0f;          /* harness only */
void SurveyDash_SetRevealSlowmo(float f) { g_revealSlowmo = f < 1.0f ? 1.0f : f; }


/* ---- the fog ----------------------------------------------------------
 *
 * The block's fog is the knowledge model read at a point: the same
 * DashKnow_KnowAt, through the same DashKnow_Confidence, that
 * DashKnow_Delineation averages over the volume for the DELINEATION monitor.
 * One model, two readings -- the monitor's number is the fog's mean, so the
 * block and the bar cannot disagree. */
/* While a hole is being taken in (the reveal) the fog is read between the
 * model as it stood before the hole and as it stands now, so the dimness
 * lifts over seconds rather than in a frame. `f` is 1 the rest of the time. */
typedef struct DashFogCtx { const DashKnowledge *from, *to; float f; } DashFogCtx;

static float DashFogOne(const DashKnowledge *k, float u, float v, float depth01)
{
    return DashKnow_Confidence(DashKnow_KnowAt(k, u * (float)DK_LATTICE, v * (float)DK_LATTICE,
                                               depth01 * DRILL_TARGET_M));
}

float DashFogKnow(void *ctx, float u, float v, float depth01)
{
    return ctx ? DashFogOne((const DashKnowledge *)ctx, u, v, depth01) : 1.0f;
}

static float DashFogAt(void *ctx, float u, float v, float depth01)
{
    const DashFogCtx *c = (const DashFogCtx *)ctx;
    const float now = DashFogOne(c->to, u, v, depth01);
    if (c->f >= 1.0f || !c->from) return now;
    const float was = DashFogOne(c->from, u, v, depth01);
    return was + (now - was) * c->f;
}

/* ---- the log ---------------------------------------------------------- */

void DashLog_PushTo(SurveyDashLog *L, float *scroll, float t, const char *text, const char *tag)
{
    for (int i = (L->count < SURVEY_DASH_LOG_MAX ? L->count : SURVEY_DASH_LOG_MAX - 1); i > 0; i--)
    {
        memcpy(L->time[i], L->time[i - 1], sizeof(L->time[0]));
        memcpy(L->text[i], L->text[i - 1], sizeof(L->text[0]));
        memcpy(L->tag [i], L->tag [i - 1], sizeof(L->tag [0]));
    }
    snprintf(L->time[0], sizeof(L->time[0]), "%02d:%02d",
             (int)(t / 60.0f) % 100, (int)t % 60);
    snprintf(L->text[0], sizeof(L->text[0]), "%s", text);
    snprintf(L->tag [0], sizeof(L->tag [0]), "%s", tag ? tag : "");
    if (L->count < SURVEY_DASH_LOG_MAX) L->count++;
    /* Scrolled away to read something older: the new row lands above it and
       the view stays on what was being read. At the top it just appears. */
    if (scroll && *scroll > 0.0f) *scroll += Dash_LogRowH();
}

static void DashLog_Push(SurveyDashState *s, float t, const char *text, const char *tag)
{
    DashLog_PushTo(&s->log, &s->logScroll, t, text, tag);
}

/* Point the entries at this struct's own strings. Done on the way to the
 * draw, never on push, so a copied state is repaired rather than left with
 * pointers into the state it was copied from. */
void DashLog_BindTo(SurveyDashLog *L)
{
    for (int i = 0; i < L->count; i++)
    {
        L->entry[i].time = L->time[i];
        L->entry[i].parts[0] = (DashLogPart){L->text[i], false};
        L->entry[i].partCount = 1;
        if (L->tag[i][0])
        {
            L->entry[i].parts[1] = (DashLogPart){L->tag[i], true};
            L->entry[i].partCount = 2;
        }
        L->entry[i].chipCount = 0;
    }
}

/* The ruler's graduations, from the ground itself rather than from a table:
 * the collar, then the base of each stratum, then the bottom of the column.
 * Those bases ARE the game's four depth layers (LAYER_THICKNESS_M), so the
 * ruler, the bands beside it, the energy a hole costs and the layer it cores
 * are finally all reading the same numbers.
 *
 * The strata are named inside their own bands; what the ruler marks is the
 * HOLE's landmarks. */

const DashDepth *DashRuler(void)
{
    static DashDepth d[DASH_RULER_TICKS];
    static char      label[DASH_RULER_TICKS][12];
    static bool      built = false;
    if (!built)
    {
        const DrillStratum *S = DrillSim_Strata();
        snprintf(label[0], sizeof(label[0]), "%d m", (int)(S[0].top + 0.5f));
        d[0] = (DashDepth){S[0].top, label[0], "SURFACE"};
        for (int i = 0; i < DRILL_STRATA_COUNT; i++)
        {
            snprintf(label[i + 1], sizeof(label[i + 1]), "%d m", (int)(S[i].bot + 0.5f));
            d[i + 1] = (DashDepth){S[i].bot, label[i + 1],
                                   (i == DRILL_STRATA_COUNT - 1) ? "TARGET" : NULL};
        }
        built = true;
    }
    return d;
}

/* ---- the feed ---------------------------------------------------------
 *
 * An UNBUILT tool is an EMPTY BAY, not a dim one. The rack already draws a
 * null entry as an empty machined socket -- the JS data has one -- and "a bay
 * you have no tool for yet" is exactly what that reads as. The alternative,
 * drawing it present but inactive, collides with the state a BUILT tool sits
 * in when it is simply not running, and the player would have no way to tell
 * a tool they can use from one they cannot.
 *
 * What it costs: the rack no longer names what is coming. Nothing else in the
 * game advertises unbuilt tools either, so inventing that here would be
 * designing rather than integrating. Recorded in
 * docs/design/prospecting/console-real-data.md. */
void SurveyDash_Feed(SurveyDashState *s, const SurveyDashFeed *feed)
{
    if (!s || !feed) return;
    if (!s->started) SurveyDash_Reset(s);

    ToolRackData *r = &s->rack;
    r->header = "SURVEY TOOLS";
    r->slots = feed->toolCount > TR_SLOTS_MAX ? TR_SLOTS_MAX : feed->toolCount;

    for (int i = 0; i < TR_SLOTS_MAX; i++)
    {
        ToolRackTool *t = &r->tools[i];
        memset(t, 0, sizeof(*t));
        t->fade = -1.0f;                 /* no transition in flight */
        if (i >= r->slots) continue;

        const SurveyDashTool *g = &feed->tool[i];
        if (!g->built) continue;         /* the empty socket */

        t->present  = true;
        t->name     = g->name;
        t->type     = g->kind;
        t->icon     = g->icon;
        t->active   = (i == feed->selectedTool);
        t->selected = t->active;
        if (t->active) s->aimArmed = g->isDrill;
    }

    /* nothing selected is not armed */
    {
        bool any = false;
        for (int i = 0; i < r->slots; i++) if (r->tools[i].present && r->tools[i].active) any = true;
        if (!any) s->aimArmed = false;
    }

    /* One model for the block and the drill. Repointed every frame, so a
     * copied state stops pointing into the state it was copied from. */
    s->know = feed->knowledge ? feed->knowledge : &s->own;

    /* The unit's own message, once: into the log, so the ticker says it.
     * Cleared when the unit's message has gone, so the same words said again
     * later are logged again. */
    if (feed->unitMessage && feed->unitMessage[0])
    {
        if (strncmp(feed->unitMessage, s->noted, sizeof(s->noted) - 1) != 0)
        {
            snprintf(s->noted, sizeof(s->noted), "%s", feed->unitMessage);
            DashLog_Push(s, s->drill.t, s->noted, NULL);
        }
    }
    else s->noted[0] = '\0';

    /* The ground, only when it has actually moved. Holo3D holds one point
     * grid for the process, so the check is against what the MODEL carries,
     * not against what this console last asked for. */
    DashApplyGround(feed->bedCount, feed->groundAt, feed->groundCtx, feed->groundRevision,
                    feed->bedText);
}

void DashApplyGround(int beds, H3DDepthFn fn, void *ctx, int revision, const H3DBedText *text)
{
    if (g_dashModel && fn && (g_groundCtx != ctx || g_groundRev != revision))
    {
        Holo3D_SetGround(g_dashModel, beds, fn, ctx, text);
        g_groundCtx = ctx;
        g_groundRev = revision;
    }
}

C2DSurface *DashSurface(void) { return g_resReady ? &g_surf : NULL; }

int SurveyDash_TakeToolPick(SurveyDashState *s)
{
    if (!s) return -1;
    const int p = s->toolPick;
    s->toolPick = -1;
    return p;
}

bool SurveyDash_Init(void)
{
    if (g_resReady) return true;

    c2d_set_supersample(DASH_SS);
    c2d_fonts_load("src/assets/fonts/JetBrainsMono-Medium.ttf",
                   "src/assets/fonts/JetBrainsMono-SemiBold.ttf",
                   "src/assets/fonts/JetBrainsMono-Bold.ttf");
    g_surf = c2d_surface_create(SURVEY_DASH_DESIGN_W, SURVEY_DASH_DESIGN_H);
    if (g_surf.tex.id == 0)
    {
        TraceLog(LOG_WARNING,
                 "SURVEY CONSOLE: no %dx%d render target (supersample %d) -- "
                 "the console cannot draw",
                 SURVEY_DASH_DESIGN_W * DASH_SS, SURVEY_DASH_DESIGN_H * DASH_SS, DASH_SS);
        return false;
    }

    H3DBuildOpts opts = {0};
    opts.surfaceW = SURVEY_DASH_DESIGN_W;
    opts.surfaceH = SURVEY_DASH_DESIGN_H;
    opts.plain = true;          /* real ground: no decorative motes */
    /* 32 x 32, the model's maximum: fine enough that a crater is a bowl of
       facets (at the reference's 16 x 13 they fell between samples), coarse
       enough that the faceted cap still reads as low poly */
    opts.nx = 32;
    opts.nz = 32;
    g_dashModel = Holo3D_Build(&opts);
    if (!g_dashModel) { c2d_surface_destroy(&g_surf); return false; }

    g_resReady = true;
    return true;
}

void SurveyDash_Shutdown(void)
{
    if (!g_resReady) return;
    Holo3D_Free(g_dashModel);
    g_dashModel = NULL;
    g_groundCtx = NULL;
    g_groundRev = -1;
    c2d_surface_destroy(&g_surf);
    c2d_fonts_unload();
    g_resReady = false;
}

void SurveyDash_Reset(SurveyDashState *s)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));

    s->block.yaw = -0.1f;
    s->block.pitch = DASH_BLOCK_PITCH;
    s->block.selected = -1;

    s->view.cx = DASH_BLOCK_CX;
    s->view.cy = DASH_BLOCK_CY;
    s->view.zoom = DASH_BLOCK_ZOOM;

    s->rack = ToolRack_Demo();
    DrillSim_Reset(&s->drill);
    DrillProfile_Clear(&s->profile);
    DashKnow_Clear(&s->own);

    /* NOTHING IS SITED until the player sites it. The console used to open
     * with a collar in the middle of the block, which read as a decision
     * already taken and left a large mark sitting idle on the ground. */
    s->sited = false;
    s->siteI = DK_LATTICE * 0.5f;
    s->siteJ = DK_LATTICE * 0.5f;
    s->toolPick = -1;
    s->know = &s->own;
    s->coreOpen = s->coreHover = s->corePinned = -1;
    s->revealT = -1.0f;
    s->colTab = DASH_TAB_MAP;
    s->colPhase = -1;

    DashLog_Push(s, 0.0f, "Console online. Pick the DRILL, then tap the block to site a hole.", NULL);
    s->started = true;
}

/* ---- the target mark ---------------------------------------------------
 *
 * Four ticks around a ring, turning slowly, with a dot at the centre. It is
 * the same mark wherever it appears -- riding the bit's tip while you aim,
 * left on the ground once the site is taken, and carried by the cursor on
 * its way to the ruler -- because they are all the same statement: THIS
 * SPOT. Only the size changes. */
static void DashTargetMarkShapes(Vector2 p, float r, float spin, Color c, float lw)
{
    Vector2 ring[25];
    for (int i = 0; i <= 24; i++)
    {
        const float a = (float)(i % 24) / 24.0f * 2.0f * PI;
        ring[i] = (Vector2){p.x + cosf(a) * r, p.y + sinf(a) * r};
    }
    c2d_polyline(ring, 25, c, lw);

    for (int k = 0; k < 4; k++)
    {
        const float a = spin + (float)k * PI * 0.5f;
        const Vector2 t[2] = {
            {p.x + cosf(a) * r * 1.15f, p.y + sinf(a) * r * 1.15f},
            {p.x + cosf(a) * r * 1.75f, p.y + sinf(a) * r * 1.75f}};
        c2d_polyline(t, 2, c, lw);
    }
    c2d_disc(p, r * 0.22f, c);
}

/* The cap is busy -- imagery, grid, grain -- so the mark carries its own
 * glow. One shadow layer for the whole mark, not a halo per shape: the ring,
 * the four ticks and the dot overlap, and stacking their halos source-over
 * fills the gaps between them (CLAUDE.md, the two ways to draw a shadowBlur). */
static void DashTargetMark(Vector2 p, float r, float spin, Color c, float lw)
{
    c2d_shadow_begin();
    DashTargetMarkShapes(p, r, spin, c, lw);
    c2d_shadow_end(c, 7.0f);
    DashTargetMarkShapes(p, r, spin, c, lw);
}

/* THE SITE, ON THE GROUND. Left where the hole was collared, projected onto
 * the cap so it rides the block's rotation and zoom. */

static void DashDrawSite(const SurveyDashState *s)
{
    /* the site mark and the borehole belong to the hole being made; a
       finished hole is its barrel, and the block is whole again */
    if (!g_dashModel || !s->sited || !DashCutActive(s) || DashClosing(s)) return;
    const Vector2 p = Holo3D_CapPoint(g_dashModel, s->siteU, s->siteV);
    const float pulse = 0.85f + 0.15f * sinf(s->drill.t * 3.0f);
    DashTargetMark(p, 7.0f * pulse, s->drill.t * 0.6f, RGBA8(0xff, 0xc8, 0x4d, 0.95f), 1.6f);
}

/* ---- THE CUTAWAY -------------------------------------------------------
 *
 * Once a site is taken, the quarter of the block between it and the corner
 * nearest the viewer comes out, full depth (Holo3D_DrawCutaway). The site is
 * the inner edge of the cut, so the borehole runs down that edge with the
 * beds on both sides of it.
 *
 * Why it is needed at all: the camera tilts, so a point deep inside the block
 * is drawn higher the further back it sits, and a depth line from a site near
 * the back ended well above the same depth on the front wall -- by up to half
 * the column. Against the cut faces it sits in the rock it goes through, at
 * every yaw and tilt. (A flat slice drawn over the block did the same job
 * first and read as a panel pasted on; see the graveyard.) */

/* The bed a point on the site's borehole is in, by the block's own ground
 * at the site -- the name the tag gives the depth being chosen. */
const char *DashBedAt(const SurveyDashState *s, float screenY)
{
    if (!g_dashModel) return NULL;
    const int beds = Holo3D_LayerCount(g_dashModel);
    for (int k = 0; k < beds; k++)
    {
        Vector2 top, bot;
        Holo3D_BedSpan(g_dashModel, k, s->siteU, s->siteV, &top, &bot);
        if (screenY <= bot.y + 0.5f || k == beds - 1)
        {
            const H3DLayer *ly = Holo3D_Layer(g_dashModel, k);
            return ly ? ly->name : NULL;
        }
    }
    return NULL;
}

/* ---- THE STRETCH -------------------------------------------------------
 *
 * How deep a hole goes is chosen ON THE BLOCK, where the hole is. The ruler
 * in the drill bar still sets a depth too, but it is a remote control for a
 * spatial choice; the block is the thing itself.
 *
 * Depth runs down the vertical under the site -- the one line the camera
 * keeps vertical on screen at every yaw and pitch -- from the collar (0) to
 * the base of the column (1), and the pointer's HEIGHT picks along it. The
 * borehole stays vertical when the pointer drifts sideways, because the
 * drill goes straight down; the label follows the pointer. */
static bool DashStretching(const SurveyDashState *s)
{
    return s->sited && !s->depthPicked;
}

static float DashStretch01(const SurveyDashState *s, Vector2 pt)
{
    if (!g_dashModel) return 0.0f;
    const Vector2 top = Holo3D_CapPoint(g_dashModel, s->siteU, s->siteV);
    const Vector2 bot = Holo3D_ColumnPoint(g_dashModel, s->siteU, s->siteV, 1.0f);
    const float span = bot.y - top.y;
    if (span <= 1.0f) return 0.0f;
    const float f = (pt.y - top.y) / span;
    return f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
}

/* A hole shallower than this is a scratch, and a target at the collar would
 * finish the instant it began. */
#define DASH_MIN_HOLE_M 2.0f

float DashStretchMetres(const SurveyDashState *s, Vector2 pt)
{
    float m = roundf(DashStretch01(s, pt) * DRILL_TARGET_M);
    return m < DASH_MIN_HOLE_M ? DASH_MIN_HOLE_M : m;
}

static Vector2 DashLerp(Vector2 a, Vector2 b, float t)
{
    return (Vector2){a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

/* The borehole, on the block: stretching while a depth is being chosen,
 * then planned (dashed, quieter) with what has actually been drilled drawn
 * solid over it. */
static void DashDrawBorehole(const SurveyDashState *s)
{
    if (!g_dashModel || !s->sited || !DashCutActive(s) || DashClosing(s)) return;
    const Vector2 top = Holo3D_CapPoint(g_dashModel, s->siteU, s->siteV);
    const Vector2 bot = Holo3D_ColumnPoint(g_dashModel, s->siteU, s->siteV, 1.0f);

    if (DashStretching(s))
    {
        if (!s->pointerIn) return;
        const float f = DashStretchMetres(s, s->pointer) / DRILL_TARGET_M;
        const Vector2 end = DashLerp(top, bot, f);
        const Vector2 line[2] = {top, end};
        const Color c = RGBA8(0x35, 0xd8, 0xee, 0.95f);
        c2d_dashed_polyline(line, 2, 6.0f, 4.0f, c, 1.8f);
        DashTargetMark(end, 5.0f, s->drill.t * 0.9f, c, 1.4f);
        return;
    }

    /* Planned: AMBER, the colour of a plan all through the console -- the
     * pill, the READY chip, START DIGGING. It was drawn at 0.55 alpha and 1.4
     * wide once, which the letterbox shrinks to two-thirds of a pixel: it
     * existed and could not be seen. The plan is what the player is about to
     * spend a drill run on, so it gets the stretch's own weight. */
    const float plan = (s->drill.targetM >= 0.0f ? s->drill.targetM : DRILL_TARGET_M) / DRILL_TARGET_M;
    const Vector2 end = DashLerp(top, bot, plan);
    const Vector2 line[2] = {top, end};
    const Color planCol = RGBA8(0xff, 0xc8, 0x4d, 0.95f);
    c2d_dashed_polyline(line, 2, 6.0f, 4.0f, planCol, 2.2f);
    const Vector2 foot[2] = {{end.x - 7.0f, end.y}, {end.x + 7.0f, end.y}};
    c2d_polyline(foot, 2, planCol, 2.2f);

    /* drilled -- the string's real depth, out of the same simulation that
       turns the auger in the well: solid CYAN over the plan, to the bit */
    if (s->drill.depthM > 0.05f)
    {
        const Vector2 bit = DashLerp(top, bot, s->drill.depthM / DRILL_TARGET_M);
        const Vector2 hole[2] = {top, bit};
        const Color cut = RGBA8(0x35, 0xd8, 0xee, 1.0f);
        c2d_shadow_begin();
        c2d_polyline(hole, 2, cut, 4.0f);
        c2d_shadow_end(cut, 5.0f);
        c2d_polyline(hole, 2, cut, 4.0f);
        c2d_disc(bit, 5.5f, cut);
    }
}

/* THE CUT IS FOR THE HOLE BEING MADE. It opens when a site is taken and
 * closes when the hole is finished or aborted: the whole block is back, so
 * every spot on it can be clicked for the next site. */
bool DashCutActive(const SurveyDashState *s)
{
    const SurveyDashPhase ph = SurveyDash_Phase(s);
    if (ph == SDP_COMPLETE && s->revealT >= 0.0f) return true;   /* taking it in, closing */
    return ph == SDP_STRETCH || ph == SDP_PLANNED || ph == SDP_DRILLING;
}

/* Closing: the cavity is shrinking and the hole's line has gone. */
bool DashClosing(const SurveyDashState *s)
{
    return SurveyDash_Phase(s) == SDP_COMPLETE && s->revealT >= DASH_REVEAL_S;
}

/* WHERE THE CUT'S INNER CORNER IS. At the site while the hole is worked and
 * taken in; while closing it travels out to the block's near corner on an
 * ease-in -- slow at first, gathering speed -- so the cavity contracts and
 * shuts rather than vanishing. */
void DashCutPoint(const SurveyDashState *s, float *u, float *v)
{
    *u = s->siteU; *v = s->siteV;
    if (!DashClosing(s) || !g_dashModel) return;
    float cu, cv;
    Holo3D_NearCorner(g_dashModel, &cu, &cv);
    const float t = Clampf01v((s->revealT - DASH_REVEAL_S) / DASH_CLOSE_S);
    const float e = t * t * t;
    *u = s->siteU + (cu - s->siteU) * e;
    *v = s->siteV + (cv - s->siteV) * e;
}

/* How far the reveal has got, eased: 1 when none is running. */
float DashRevealF(const SurveyDashState *s)
{
    if (s->revealT < 0.0f) return 1.0f;
    const float t = Clampf01v(s->revealT / DASH_REVEAL_S);
    return t * t * (3.0f - 2.0f * t);
}

/* A hole has landed (or stopped): remember how the model stood, then let it
 * learn -- the reveal reads between the two. */
static void DashBeginReveal(SurveyDashState *s)
{
    s->fogFrom = *s->know;
    s->revealT = 0.0f;
}

/* ---- THE END OF A HOLE -------------------------------------------------
 *
 * Once a hole has been taken in -- the reveal run, the cavity closed -- the
 * console goes back to where it started: no site, no depth, the string
 * reset, the drill bar dimmed and empty. The hole lives on as its barrel
 * and its log; the bar is for the next one. */
static void DashEndHole(SurveyDashState *s)
{
    s->sited = false;
    s->depthPicked = false;
    DrillSim_Reset(&s->drill);
    DrillProfile_Clear(&s->profile);
    s->coreOpen = -1;
}

/* ---- THE CORE BARRELS -------------------------------------------------
 *
 * Every finished hole stands on the block as a turning core barrel: three
 * dashed staves round a vertical axis between two ellipses, taller the deeper
 * the hole went (the prototype's DrawBores, survey-dashboard.html). It says
 * "drilled here, this deep" at a glance, and it is the handle for the hole's
 * log: hover shows it, a click pins it. An aborted hole's barrel is amber. */

static void DashKeepCore(SurveyDashState *s, float depthM)
{
    int idx = s->coreOpen;
    if (idx < 0 || idx >= s->coreCount)
    {
        if (s->coreCount == SURVEY_DASH_CORES_MAX)
        {
            /* full: the oldest log goes, and every index moves down one */
            memmove(&s->cores[0], &s->cores[1], sizeof(s->cores[0]) * (SURVEY_DASH_CORES_MAX - 1));
            s->coreCount--;
            if (s->corePinned >= 0) s->corePinned--;
        }
        idx = s->coreCount++;
    }
    DrillCoreLog_From(&s->cores[idx], &s->profile, s->siteU, s->siteV, depthM);
    s->coreOpen = idx;
}

/* ---- THE PHASE ------------------------------------------------------- */

SurveyDashPhase SurveyDash_Phase(const SurveyDashState *s)
{
    if (!s || !s->sited)             return SDP_AIM;
    if (!s->depthPicked)             return SDP_STRETCH;
    if (s->drill.running)            return SDP_DRILLING;
    if (s->drill.depthM >= s->drill.targetM) return SDP_COMPLETE;
    return SDP_PLANNED;
}

/* The stage: where the block is, and where a tap means the ground. Its
 * furniture -- the delineation button, the ticker -- is not ground. */
bool DashInStage(Vector2 p)
{
    if (p.x < STAGE_X || p.x > STAGE_X + STAGE_W || p.y < 0.0f || p.y > TICK_Y - 4.0f) return false;
    if (DashDelin_Over(p)) return false;
    return true;
}

static bool DashInLog(const SurveyDashState *s, Vector2 p);
static bool DashLogPress(SurveyDashState *s, Vector2 d);

/* the whole ticker is the way into the log, not only its LOG button: it is a
   long, low target, and a thumb should not have to find the end of it */
static bool DashTickerOver(Vector2 p)
{
    return p.x >= TICK_X && p.x <= TICK_X + TICK_W && p.y >= TICK_Y && p.y <= TICK_Y + TICK_H;
}

/* over one of the open log's scrollbar parts: the arrows or the track */
static bool DashOverLogBar(const SurveyDashState *s, Vector2 p)
{
    if (!s->logOpen) return false;
    Rectangle up, down, track;
    Dash_LogBar(LOG_X, LOG_Y, LOG_W, LOG_H, &up, &down, &track);
    return CheckCollisionPointRec(p, up) || CheckCollisionPointRec(p, down) ||
           CheckCollisionPointRec(p, track);
}

SurveyDashCursor SurveyDash_Cursor(const SurveyDashState *s)
{
    if (!s || !s->started || !s->pointerIn) return SDC_ARROW;
    const Vector2 p = s->pointer;
    if (s->logDrag) return SDC_HAND;
    if (DashInLog(s, p)) return DashOverLogBar(s, p) ? SDC_HAND : SDC_ARROW;

    /* the furniture: everything that answers a tap says so */
    if (DashTickerOver(p) || DashDelin_Over(p) || DashColumn_TabAt(p) >= 0 ||
        DashDock_Hit(s, p) >= 0 || DashOverCtrl(s, p)) return SDC_HAND;
    if (DashColumn_OverButton(p)) return DashColumn_ButtonLive(s) ? SDC_HAND : SDC_ARROW;
    if (DashColumn_OverWell(s, p)) return DashColumn_ButtonLive(s) ? SDC_HAND : SDC_ARROW;
    if (p.x < STAGE_X || p.x > STAGE_X + STAGE_W) return SDC_ARROW;

    if (s->coreHover >= 0 && SurveyDash_Phase(s) != SDP_STRETCH) return SDC_HAND;
    if (DashWantsGrab(s)) return SDC_HIDDEN;           /* the console draws the hand */
    switch (SurveyDash_Phase(s))
    {
        /* the drill only where it could collar -- over the cap; the sides are
           the grab hand (above), and everywhere else is the arrow */
        case SDP_AIM:
        case SDP_COMPLETE:
            return (s->aimArmed && s->aimOn) ? SDC_HIDDEN : SDC_ARROW;
        /* the arrow is the precise thing to pick a height with; a planned or
           running hole is driven from the column */
        default:
            return SDC_ARROW;
    }
}

/* THE DELINEATION, this frame. The monitor climbs with the fog: one model,
 * read between the same two states over the same seconds. The tier word
 * flips half way through, from the model as it stood to the model now. */
float DashDelinNow(const SurveyDashState *s, const char **tier, bool *measured)
{
    const float to = DashKnow_Delineation(s->know, DK_LATTICE, DRILL_TARGET_M);
    float delin = to;
    DashKnowledge *tierFrom = s->know;
    if (s->revealT >= 0.0f)
    {
        DashKnowledge *from = (DashKnowledge *)&s->fogFrom;   /* its cache is written */
        const float was = DashKnow_Delineation(from, DK_LATTICE, DRILL_TARGET_M);
        const float rf = DashRevealF(s);
        delin = was + (to - was) * rf;
        if (rf < 0.5f) tierFrom = from;
    }
    if (tier) *tier = DashKnow_Tier(tierFrom, DK_LATTICE, DRILL_TARGET_M);
    if (measured) *measured = DashKnow_IsMeasured(tierFrom, DK_LATTICE, DRILL_TARGET_M);
    return delin;
}

void SurveyDash_Draw(SurveyDashState *s, Rectangle region, float dt)
{
    if (!s) return;
    DashKeepOut_Clear();
    if (!SurveyDash_Init())
    {
        /* A blank rectangle is indistinguishable from a hung game. Say what
         * happened, on the screen, where the console would have been. */
        DrawRectangleRec(region, DashC_Bg());
        const char *msg = "SURVEY CONSOLE UNAVAILABLE - no render target";
        const int tw = MeasureText(msg, 20);
        DrawText(msg, (int)(region.x + (region.width - tw) * 0.5f),
                 (int)(region.y + region.height * 0.5f - 10.0f), 20,
                 (Color){0xff, 0x8a, 0x5a, 255});
        return;
    }
    if (!s->started) SurveyDash_Reset(s);
    if (!s->know) s->know = &s->own;

    Holo3D_Tick(&s->block, dt, (float)GetTime());
    s->block.time = (float)GetTime();

    c2d_begin(&g_surf, DashC_Bg());

    /* The view is the layout's, not the state's: a console reset under an
     * older layout would otherwise keep the old centre. */
    s->view.cx = DASH_BLOCK_CX;
    s->view.cy = DASH_BLOCK_CY;
    s->view.zoom = DASH_BLOCK_ZOOM;

    /* the hole moves on, and the column follows -- before anything reads it */
    DashColumn_Follow(s);

    DashDock_Draw(s);

    /* drawBlock3D (1611): callouts, brackets and the base ring are OFF in the
     * dashboard -- they belong to the block's own full-screen view. */
    /* THE RETICLE IS THE DRILL'S TIP. The reference parks it at the centre
     * of the cap, where on real ground it read as a site already chosen and
     * never moved. It is drawn only where the drill would collar -- under the
     * pointer, laid on the ground so it follows the terrain and the view --
     * and only while the drill is in hand over the cap. */
    H3DHud hud = {0};
    if (s->aimOn && SurveyDash_Cursor(s) == SDC_HIDDEN && !DashWantsGrab(s))
    {
        hud.reticle   = true;
        hud.reticleAt = true;
        hud.reticleU  = s->aimU;
        hud.reticleV  = s->aimV;
        hud.reticleR  = DASH_TIP_RETICLE_R;
    }
    /* THE REVEAL: advance it, and draw the beds and the fog that far */
    if (s->revealT >= 0.0f)
    {
        s->revealT += dt / g_revealSlowmo;
        if (s->revealT >= DASH_REVEAL_S + DASH_CLOSE_S)
        {
            s->revealT = -1.0f;
            DashEndHole(s);                       /* closed up: back to the start */
        }
    }
    const float rf = DashRevealF(s);
    Holo3D_GroundBlend(g_dashModel, rf);

    /* the model is shared; the knowledge is this console's */
    static DashFogCtx fog;
    fog.from = (s->revealT >= 0.0f) ? &s->fogFrom : NULL;
    fog.to = s->know;
    fog.f = rf;
    Holo3D_SetFog(g_dashModel, DashFogAt, &fog);
    Holo3D_Render(g_dashModel, &s->block, &s->view);
    if (DashCutActive(s))
    {
        float cu, cv;
        DashCutPoint(s, &cu, &cv);
        Holo3D_DrawCutaway(g_dashModel, &s->block, cu, cv, DashC_Bg());
    }
    Holo3D_DrawHud(g_dashModel, &s->block, &s->view, &hud);

    DashDrawHeightLog(NULL, NULL, NULL);
    DashDrawBorehole(s);
    DashDrawSite(s);
    DashDrawBarrels(s);

    DrillSim_Step(&s->drill, dt);
    DrillProfile_Record(&s->profile, &s->drill);
    if (s->drill.completed)
    {
        /* C5+C6 meet here: a finished hole is what the model learns from. */
        DashBeginReveal(s);
        DashKnow_Add(s->know, s->siteI, s->siteJ, s->drill.completedAtM);
        DashKeepCore(s, s->drill.completedAtM);
        char msg[96];
        snprintf(msg, sizeof(msg), "Hole to %d m logged at site %d/%d in ",
                 (int)(s->drill.completedAtM + 0.5f), (int)s->siteI, (int)s->siteJ);
        DashLog_Push(s, s->drill.t, msg, DrillSim_At(s->drill.completedAtM)->name);
        snprintf(msg, sizeof(msg), "Profile: %d readings, one every %.1f m.",
                 s->profile.count, DRILL_PROFILE_STEP_M);
        DashLog_Push(s, s->drill.t, msg, NULL);
        /* announced ONCE -- it fires on a completion, and every later hole
         * is also a completion with the model still measured */
        if (!s->saidMeasured && DashKnow_IsMeasured(s->know, DK_LATTICE, DRILL_TARGET_M))
        {
            DashLog_Push(s, s->drill.t, "Model MEASURED. Isolate unlocked.", NULL);
            s->saidMeasured = true;
        }
    }

    /* the reveal may have ended the hole above, so the column follows again
       before it draws -- otherwise the first frame back at AIM shows the
       drill tab for no hole */
    DashColumn_Follow(s);

    /* the stage's furniture, over the block */
    DashDelin_Draw(s);
    DashPill_Draw(s);
    DashDrawHoleTag(s);

    DashColumn_Draw(s, dt);

    /* a pinned log stays; otherwise the one under the pointer, except while
       a depth is being stretched, when the pointer is busy */
    {
        int card = s->corePinned;
        if (card < 0 && SurveyDash_Phase(s) != SDP_STRETCH) card = s->coreHover;
        DashDrawCoreCard(s, card);
    }

    /* the ticker last but the cursor: the log it opens lies over the block */
    DashLog_BindTo(&s->log);
    DashTicker_Draw(s);

    DashDrawCursor(s);

    c2d_end();

    c2d_present_into(&g_surf, region);
}

Vector2 SurveyDash_ToDesign(Rectangle region, Vector2 p)
{
    (void)region;
    return c2d_to_design(&g_surf, p);
}

/* A hole's look, from where it was sited: two holes differ, and the same
   site redraws the same hole. */
static unsigned int DashHoleSeed(float u, float v)
{
    return (unsigned int)(u * 4096.0f) * 73856093u ^ (unsigned int)(v * 4096.0f) * 19349663u;
}

/* STOP THE STRING: the hole is real to the depth the bit reached, and the
 * model learns from it the same as from one that landed on its plan. */
static void DashAbort(SurveyDashState *s)
{
    const float at = s->drill.depthM;
    if (!DrillSim_Abort(&s->drill)) return;
    DrillProfile_Abort(&s->profile, &s->drill);
    char msg[96];
    if (at >= DASH_MIN_HOLE_M)
    {
        DashBeginReveal(s);
        DashKnow_Add(s->know, s->siteI, s->siteJ, at);
        DashKeepCore(s, at);
        snprintf(msg, sizeof(msg), "Drilling aborted. Hole left at %d m and logged.",
                 (int)(at + 0.5f));
    }
    else
    {
        snprintf(msg, sizeof(msg), "Drilling aborted at the collar. Nothing to log.");
        DashEndHole(s);                   /* nothing to take in: straight back */
    }
    DashLog_Push(s, s->drill.t, msg, NULL);
}

/* The first press STARTS the drill; every later one drives it. Input on
 * PRESS, not release: the loop is a rhythm the player keeps, and waiting for
 * the button to come up puts a lag between the tap and the kick. */
static void DashDrive(SurveyDashState *s)
{
    const SurveyDashPhase ph = SurveyDash_Phase(s);
    if (ph == SDP_PLANNED)
    {
        if (DrillSim_Start(&s->drill))
        {
            char msg[96];
            snprintf(msg, sizeof(msg), "Drilling to %d m. Tap to drive the bit.",
                     (int)(s->drill.targetM + 0.5f));
            DashLog_Push(s, s->drill.t, msg, NULL);
            s->btnKick = 1.0f;
        }
        return;
    }
    if (ph == SDP_DRILLING)
    {
        DrillSim_Bite(&s->drill);
        s->btnKick = 1.0f;
    }
}

void SurveyDash_Press(SurveyDashState *s, Rectangle region, Vector2 screenPt)
{
    if (!s || !s->started) return;
    const Vector2 d = SurveyDash_ToDesign(region, screenPt);
    s->down = true;
    s->moved = false;
    s->downPt = d;
    s->onBlock = (d.x >= DASH_BLOCK_X0 && d.x <= DASH_BLOCK_X1 &&
                  d.y >= DASH_BLOCK_Y0 && d.y <= DASH_BLOCK_Y1);

    /* THE OPEN LOG lies over the stage: its scrollbar takes a press, a press
     * on its rows is only reading, and a press on the stage outside it
     * closes it -- and does nothing else, so closing the log never sites a
     * hole by accident. */
    if (s->logOpen)
    {
        if (DashInLog(s, d))
        {
            DashLogPress(s, d);
            if (!s->logDrag) s->down = false;
            return;
        }
        if (DashInStage(d))
        {
            s->logOpen = false;
            s->down = false;
            return;
        }
    }

    /* the stage's furniture */
    if (DashTickerOver(d))
    {
        s->logOpen = !s->logOpen;
        s->logScroll = 0.0f;
        s->down = false;
        return;
    }
    if (DashDelin_Over(d))
    {
        s->colTab = s->colTab == DASH_TAB_MAP ? DASH_TAB_DRILL : DASH_TAB_MAP;
        s->down = false;
        return;
    }

    /* the dock: report the pick, do not act on it. The game owns the
     * selection and hands it back on the next feed, so the dock can never
     * disagree with SurveyConsole::SelectedTool. A harness with no game
     * behind it takes the pick and feeds it straight back -- the same
     * handshake, not a second code path. */
    {
        const int slot = DashDock_Hit(s, d);
        if (slot >= 0)
        {
            s->toolPick = slot;
            s->down = false;
            return;
        }
        if (d.x < STAGE_X) { s->down = false; return; }
    }

    /* the column */
    if (d.x >= COL_X)
    {
        s->down = false;
        const int tab = DashColumn_TabAt(d);
        if (tab >= 0) { s->colTab = tab; return; }
        if (DashOverCtrl(s, d))
        {
            if (DashColumn_Ctrl(s) == DASH_CTRL_CANCEL) SurveyDash_Cancel(s);
            else                                       DashAbort(s);
            return;
        }
        if (DashColumn_OverButton(d))
        {
            DashDrive(s);
            return;
        }
        /* the well answers once a hole is planned, and not while a finished
           one is being taken in (its ruler used to deepen the finished hole
           -- see the graveyard, deepen-finished-hole.md) */
        if (DashColumn_OverWell(s, d) && DashColumn_ButtonLive(s))
        {
            /* C6: the ruler re-plans the depth -- deeper from where the bit
             * stopped, or shorter before it gets there. Checked before the
             * face, because a click on it must re-plan rather than drill. */
            const float pick = DashColumn_PickDepth(s, d);
            if (pick >= 0.0f)
            {
                const float m = fmaxf(roundf(pick), DASH_MIN_HOLE_M);
                DrillSim_SetTarget(&s->drill, m);
                DrillProfile_Plan(&s->profile, s->siteI, s->siteJ, s->drill.targetM, s->drill.t);
                char msg[96];
                snprintf(msg, sizeof(msg), "Hole re-planned to %d m.", (int)m);
                DashLog_Push(s, s->drill.t, msg, NULL);
                return;
            }
            DashDrive(s);
        }
        return;
    }
}

void SurveyDash_Hover(SurveyDashState *s, Rectangle region, Vector2 screenPt)
{
    if (!s || !s->started) return;
    const Vector2 d = SurveyDash_ToDesign(region, screenPt);
    s->pointer = d;
    s->pointerIn = (d.x >= 0.0f && d.x <= (float)SURVEY_DASH_DESIGN_W &&
                    d.y >= 0.0f && d.y <= (float)SURVEY_DASH_DESIGN_H);

    /* under the open log, or off the stage, the block is not being pointed at */
    const bool onStage = s->pointerIn && DashInStage(d) && !DashInLog(s, d);
    s->coreHover = (g_dashModel && onStage) ? DashBarrelAt(s, d) : -1;

    /* over the block's sides -- not its cap, which is where holes are sited
       -- the pointer is for turning the block */
    s->overBody = false;
    s->aimOn = false;
    if (!onStage) return;
    if (g_dashModel && s->coreHover < 0 &&
        d.x >= DASH_BLOCK_X0 && d.x <= DASH_BLOCK_X1 && d.y >= DASH_BLOCK_Y0 && d.y <= DASH_BLOCK_Y1)
    {
        float u, v;
        s->overBody = !Holo3D_HitCap(g_dashModel, d.x, d.y, &u, &v) && Holo3D_Hit(g_dashModel, d.x, d.y) >= 0;
    }

    if (!s->aimArmed || !g_dashModel) return;
    /* on a barrel the pointer is picking a log, not a site */
    if (s->coreHover >= 0 && SurveyDash_Phase(s) != SDP_STRETCH) return;
    if (d.x < DASH_BLOCK_X0 || d.x > DASH_BLOCK_X1 ||
        d.y < DASH_BLOCK_Y0 || d.y > DASH_BLOCK_Y1) return;
    s->aimOn = Holo3D_HitCap(g_dashModel, d.x, d.y, &s->aimU, &s->aimV);
}

static bool DashInLog(const SurveyDashState *s, Vector2 p)
{
    return DashLog_Over(s, p);
}

void SurveyDash_Wheel(SurveyDashState *s, Rectangle region, Vector2 screenPt, float notches)
{
    if (!s || !s->started || notches == 0.0f) return;
    if (!DashInLog(s, SurveyDash_ToDesign(region, screenPt))) return;
    /* up is newer: the newest entry is at the top */
    s->logScroll -= notches * Dash_LogRowH();
}

/* A press on the log's scrollbar: the arrows step a row, the track pages,
 * the thumb starts a drag. True when it took the press. */
static bool DashLogPress(SurveyDashState *s, Vector2 d)
{
    Rectangle up, down, track, thumb;
    Dash_LogBar(LOG_X, LOG_Y, LOG_W, LOG_H, &up, &down, &track);
    Dash_LogThumb(LOG_X, LOG_Y, LOG_W, LOG_H, s->log.entry, s->log.count, s->logScroll, &thumb);
    const float row = Dash_LogRowH();
    if (CheckCollisionPointRec(d, up))    { s->logScroll -= row; return true; }
    if (CheckCollisionPointRec(d, down))  { s->logScroll += row; return true; }
    if (CheckCollisionPointRec(d, thumb))
    {
        s->logDrag = true;
        s->logDragY0 = d.y;
        s->logScroll0 = s->logScroll;
        return true;
    }
    if (CheckCollisionPointRec(d, track))
    {
        s->logScroll += (d.y < thumb.y ? -1.0f : 1.0f) * (LOG_H - row);   /* a page */
        return true;
    }
    return false;
}

void SurveyDash_Drag(SurveyDashState *s, Rectangle region, Vector2 delta)
{
    if (!s || !s->started || !s->down) return;
    /* the letterbox scale, so a drag turns the block by the same amount
     * whatever the window size */
    const float k = (g_surf.dst.width > 0.0f)
                  ? (float)g_surf.w / g_surf.dst.width : 1.0f;
    if (s->logDrag)
    {
        /* the thumb follows the pointer: design units of travel, times the
           scroll each unit is worth */
        s->moved = true;
        s->logDragY0 += delta.y * k;
        const float per = Dash_LogThumb(LOG_X, LOG_Y, LOG_W, LOG_H, s->log.entry, s->log.count,
                                        s->logScroll0, NULL);
        s->logScroll = s->logScroll0 + (s->logDragY0 - s->downPt.y) * per;
        return;
    }
    if (!s->onBlock) return;
    (void)region;
    if (fabsf(delta.x) + fabsf(delta.y) > 0.0f) s->moved = true;
    /* yaw only: the block turns about its vertical axis, and the tilt stays */
    s->block.yaw += delta.x * k * 0.006f;
    s->block.fast = true;
}

void SurveyDash_Release(SurveyDashState *s, Rectangle region, Vector2 screenPt)
{
    if (!s || !s->started) return;
    if (s->logDrag)
    {
        s->logDrag = false;
        s->down = false;
        s->moved = false;
        return;
    }
    const Vector2 d = SurveyDash_ToDesign(region, screenPt);
    s->block.fast = false;
    const bool onStage = DashInStage(d);
    if (s->down && !s->moved && DashStretching(s) && onStage)
    {
        /* The tap that ends the stretch. Anywhere on the stage, not only on
         * the block -- the base of the column can sit below the block's own
         * rectangle, and reaching for 120 m should not miss. */
        const float m = DashStretchMetres(s, d);
        DrillSim_SetTarget(&s->drill, m);
        s->depthPicked = true;
        /* THE PLAN EXISTS BEFORE THE FIRST TURN: the profile is opened here,
           with its site and target, and fills once the drill is started. */
        DrillProfile_Plan(&s->profile, s->siteI, s->siteJ, m, s->drill.t);
        char msg[96];
        snprintf(msg, sizeof(msg), "Hole planned to %d m. START DIGGING when ready; CANCEL undoes.",
                 (int)m);
        DashLog_Push(s, s->drill.t, msg, NULL);
    }
    else if (s->down && !s->moved && s->onBlock && DashBarrelAt(s, d) >= 0)
    {
        /* a barrel is the hole's log: a click holds it open, or lets it go */
        const int b = DashBarrelAt(s, d);
        s->corePinned = (s->corePinned == b) ? -1 : b;
    }
    else if (s->down && !s->moved)
    {
        if (s->onBlock)
        {
            const int bed = Holo3D_Hit(g_dashModel, d.x, d.y);
            /* C5: isolate is GATED. Until the model is MEASURED a tap on the
             * block moves the drill site instead of peeling a bed -- the
             * control the player has before they have earned the other one. */
            if (DashKnow_IsMeasured(s->know, DK_LATTICE, DRILL_TARGET_M))
            {
                if (bed >= 0) Holo3D_Select(&s->block, bed);
            }
            else if (!s->aimArmed)
            {
                /* THE GATE. Siting a hole is the drill's act, so the drill has
                 * to be the tool in hand. Without this the block answered taps
                 * whatever was selected, which made the rack decorative. */
                DashLog_Push(s, s->drill.t,
                             "Pick the DRILL in the dock before siting a hole.", NULL);
            }
            else if (s->drill.running)
            {
                /* A running string is not abandoned by a stray tap. */
                char msg[96];
                snprintf(msg, sizeof(msg), "Drill running to %d m. Site the next hole when it lands.",
                         (int)(s->drill.targetM + 0.5f));
                DashLog_Push(s, s->drill.t, msg, NULL);
            }
            else
            {
                /* ON THE GROUND, not across the panel. The old mapping took
                 * the tap's position in the pane and called it a position on
                 * the block -- which is only the same thing when the block is
                 * square on and fills the pane. It is neither. */
                float u, v;
                if (Holo3D_HitCap(g_dashModel, d.x, d.y, &u, &v))
                {
                    s->siteU = u; s->siteV = v; s->sited = true;
                    s->siteI = u * (float)DK_LATTICE;
                    s->siteJ = v * (float)DK_LATTICE;
                    s->drill.depthM = 0.0f;      /* a new site is a new hole */
                    s->drill.holeSeed = DashHoleSeed(s->siteU, s->siteV);
                    s->drill.lift = 0.0f;
                    s->drill.done = false;
                    s->drill.running = false;
                    s->depthPicked = false;       /* and now: how deep */
                    s->drill.targetM = -1.0f;
                    DrillProfile_Clear(&s->profile);
                    s->coreOpen = -1;             /* a new hole, a new log */
                    if (s->revealT >= 0.0f) { s->revealT = -1.0f; Holo3D_GroundBlend(g_dashModel, 1.0f); }
                    char msg[96];
                    snprintf(msg, sizeof(msg), "Site set at %d/%d. Pull down for a depth; CANCEL undoes.",
                             (int)s->siteI, (int)s->siteJ);
                    DashLog_Push(s, s->drill.t, msg, NULL);
                }
            }
        }
    }
    s->down = false;
    s->moved = false;
}

void SurveyDash_Cancel(SurveyDashState *s)
{
    if (!s || !s->started) return;
    switch (SurveyDash_Phase(s))
    {
        case SDP_STRETCH:
            /* the site goes; the drill is back in hand */
            s->sited = false;
            DrillProfile_Clear(&s->profile);
            DashLog_Push(s, s->drill.t, "Site cancelled.", NULL);
            return;
        case SDP_PLANNED:
            /* back to choosing the depth, at the same site */
            s->depthPicked = false;
            s->drill.targetM = -1.0f;
            DrillProfile_Clear(&s->profile);
            DashLog_Push(s, s->drill.t, "Depth cancelled. Pull down to choose again.", NULL);
            return;
        case SDP_DRILLING:
            DashLog_Push(s, s->drill.t, "The drill is running. ABORT, in the DRILL column, stops it.", NULL);
            return;
        case SDP_AIM:
        case SDP_COMPLETE:
            /* nothing to take back but a log held open */
            if (s->corePinned >= 0) s->corePinned = -1;
            return;
    }
}

void SurveyDash_DrillNow(SurveyDashState *s, float u, float v, float depthM, bool reveal)
{
    if (!s) return;
    if (!s->started) SurveyDash_Reset(s);
    if (!s->know) s->know = &s->own;
    const float m = fmaxf(DASH_MIN_HOLE_M, fminf(depthM, DRILL_TARGET_M));

    s->siteU = Clampf01v(u); s->siteV = Clampf01v(v);
    s->siteI = s->siteU * (float)DK_LATTICE;
    s->siteJ = s->siteV * (float)DK_LATTICE;
    s->sited = true;
    s->depthPicked = true;
    s->coreOpen = -1;

    DrillSim_Reset(&s->drill);
    s->drill.holeSeed = DashHoleSeed(s->siteU, s->siteV);
    DrillProfile_Clear(&s->profile);
    DrillSim_SetTarget(&s->drill, m);
    DrillProfile_Plan(&s->profile, s->siteI, s->siteJ, m, s->drill.t);
    DrillSim_Start(&s->drill);
    for (int i = 0; i < 200000 && s->drill.running; i++)
    {
        if (i % 6 == 0) DrillSim_Bite(&s->drill);
        DrillSim_Step(&s->drill, 1.0f / 30.0f);
        DrillProfile_Record(&s->profile, &s->drill);
    }
    DashKnow_Add(s->know, s->siteI, s->siteJ, s->drill.depthM);
    DashKeepCore(s, s->drill.depthM);
    if (reveal) DashBeginReveal(s);
    else        { s->revealT = -1.0f; DashEndHole(s); }
}
