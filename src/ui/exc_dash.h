/* exc_dash.h -- THE EXCAVATION CONSOLE (direction A, "Pit in the block").
 *
 * The survey console's twin: the same dock | stage | column frame, the same
 * block and the same ground, because the two modules must never disagree
 * about what is under the unit. What changes is the act.
 *
 *      dock    the machines, one bay each; the one in hand lit, AUTO under
 *              them, the ones this tier has not built behind a lock
 *      stage   the block, with the pits dug into it. ORE IN THE PLAN at the
 *              top left -- what the planned pit holds, read through what
 *              prospecting knows -- the cut's phase as a pill at the top
 *              right, bench tags beside the ruler, and the ticker
 *      column  DIG | PLAN: the machine and the cut's rates while it digs, the
 *              plan's bench-by-bench figures while one is being drawn
 *
 * THE LOOP: tap the cap for one corner, tap again for the other, pull down
 * for a floor, read the plan, START CUT. The machine takes the pit out bench
 * by bench, top down; each bench is one of the game's four depth layers and
 * steps in one spot per side. The decision is how wide and how deep -- and
 * how much of what the plan calls ore is a bet on ground no hole reached.
 *
 * Like the survey console this module is C, draws only through c2d, takes
 * screen points and converts them itself, and knows nothing about the game:
 * the game fills an ExcDashFeed each frame and drains ExcDashActions after.
 */
#ifndef EXC_DASH_H_INCLUDED
#define EXC_DASH_H_INCLUDED

#include "raylib.h"
#include "survey_dash.h"

#ifdef __cplusplus
extern "C" {
#endif

#define EXC_DASH_MACHINES_MAX 6
#define EXC_DASH_PITS_MAX     16
#define EXC_DASH_BENCHES      4
#define EXC_DASH_TARGETS_MAX 8
#define EXC_DASH_AUTO         100     /* the AUTO bay, as a machine pick */

typedef enum ExcMachineIcon {
    EXC_ICON_SCOOP = 0,
    EXC_ICON_WHEEL,
    EXC_ICON_DRUM,
    EXC_ICON_HAMMER,
    EXC_ICON_AUGER,
    EXC_ICON_BLOWER
} ExcMachineIcon;

typedef struct ExcDashMachine {
    const char    *name;        /* "BUCKET DRUM"                          */
    const char    *shortName;   /* "DRUM", under its bay                  */
    const char    *blurb;       /* what sets it apart, one line           */
    ExcMachineIcon icon;
    bool           built;       /* this tier has it                       */
    int            tier;        /* the tier that builds it                */
    int            benches;     /* the deepest bench it can cut, 1..4     */
    /* its character, 0..1 each, for the card's bars */
    float          precision, pace, power, wear;
} ExcDashMachine;

/* A pit, in lattice spots: bench 0's footprint, inclusive, and how many
 * benches. Bench b is inset b spots per side. */
typedef struct ExcDashPlan { int x0, y0, x1, y1, benches; } ExcDashPlan;

/* What a plan holds, as the player is told it -- estimates, in tonnes. */
typedef struct ExcDashSummary {
    int   benches;
    float rockT, oreT, wasteT, metalT, grade, strip;
    float classT[3];                       /* measured, indicated, inferred */
    float benchRockT[EXC_DASH_BENCHES], benchOreT[EXC_DASH_BENCHES];
    float benchGrade[EXC_DASH_BENCHES];
} ExcDashSummary;

typedef enum ExcDashCut {
    EXC_CUT_NONE = 0,
    EXC_CUT_PLANNED,
    EXC_CUT_CUTTING,
    EXC_CUT_PAUSED,
    EXC_CUT_DONE
} ExcDashCut;

typedef void        (*ExcSummariseFn)(void *ctx, const ExcDashPlan *plan, ExcDashSummary *out);
typedef const char *(*ExcCheckFn)(void *ctx, const ExcDashPlan *plan);   /* NULL: fine */
typedef float       (*ExcOreFn)(void *ctx, float u, float v, float depth01);

typedef struct ExcDashFeed {
    int   lattice;            /* spots per side (PROSPECTING_GRID_SIZE)          */
    int   reach;              /* side of the centred window this tier may dig    */
    int   maxBenches;         /* this tier's deepest pit                         */
    int   tier;

    int            machineCount;
    ExcDashMachine machine[EXC_DASH_MACHINES_MAX];
    int            activeMachine;
    bool           autoMachine;
    const char    *target;    /* "Fe"                                            */
    /* what the ground here holds, and so what the plan can count as ore */
    int            targetCount;
    const char    *targets[EXC_DASH_TARGETS_MAX];
    int            targetIndex;
    bool           targetLocked;  /* a cut is under way: the plan stands     */
    bool           targetSuggested; /* nobody has picked: the richest here    */

    /* BETWEEN PITS: who works the unit when no pit is being cut */
    int            aiLevel;       /* 0 manual .. 3                           */
    int            aiMax;         /* the highest this tier allows            */
    const char    *aiName[4];
    const char    *aiNote;        /* what the level does                     */
    float          aiCost;        /* output it gives up, 0..1                */

    /* the ground and the knowledge, as the survey console is fed them */
    int            bedCount;
    H3DDepthFn     groundAt;
    void          *groundCtx;
    int            groundRevision;
    const DashKnowledge *knowledge;

    /* the cut */
    ExcDashCut  cut;
    ExcDashPlan plan;
    int         cutBench;
    float       benchProgress[EXC_DASH_BENCHES];
    int         spotX, spotY;       /* where the machine is working */
    int         pitCount;
    ExcDashPlan pit[EXC_DASH_PITS_MAX];

    /* the rates */
    float outPerDay;          /* t/day, everything that comes up      */
    float gradeOut;           /* target share of it                   */
    float wasteRatio;         /* waste per tonne of target            */
    float dilution;           /* 1 - dug grade / the ground's grade   */
    float pace, paceMax;
    float powerCap, powerMax; /* 0 cap: none                          */
    float powerDraw;
    bool  throttled;
    float wear;               /* the machine's wear, 0..1             */

    ExcSummariseFn summarise;
    ExcCheckFn     check;
    ExcOreFn       oreAt;
    void          *ctx;

    const char *message;      /* the game's latest word on the cut    */
    int         messageSerial;
    float       clock;        /* seconds, for the log's times         */
} ExcDashFeed;

/* What the player asked for this frame. The game acts and feeds back. */
typedef struct ExcDashActions {
    int         pickMachine;  /* -1 none, EXC_DASH_AUTO, or a machine */
    bool        commit;       /* take `plan`                          */
    ExcDashPlan plan;
    bool        start, pause, clear;
    bool        setPace;
    float       pace;
    bool        setPower;
    float       power;
    int         pickTarget;   /* -1 none, else an index into targets   */
    int         setAi;        /* -1 none, else a level                 */
} ExcDashActions;

typedef enum ExcDashPhase {
    EXC_PH_AIM = 0,       /* the cap is waiting for a corner            */
    EXC_PH_SPAN,          /* one corner down, the footprint follows     */
    EXC_PH_DEPTH,         /* footprint down, the floor follows          */
    EXC_PH_PLANNED,
    EXC_PH_CUTTING,
    EXC_PH_PAUSED,
    EXC_PH_DONE
} ExcDashPhase;

typedef struct ExcDashState {
    bool        started;
    H3DState    block;
    H3DView     view;

    Vector2     pointer;
    bool        pointerIn;
    bool        capOn;          /* the pointer is over the cap          */
    float       capU, capV;
    bool        overBody;       /* over the block's sides: turn it      */

    /* the gesture: 0 none, 1 span, 2 depth */
    int         gesture;
    int         ax, ay, bx, by;
    int         benches;

    bool        down, moved, onBlock;
    Vector2     downPt;

    ExcDashFeed feed;
    bool        fed;

    /* the plan the column and the button read: the one being drawn, or
       the one taken */
    ExcDashSummary sum;
    ExcDashPlan    sumFor;
    int            sumTarget;     /* the ORE MEANS the figures were read for */
    bool           sumValid;
    float          sumAge;
    char           refusal[64];

    int         colTab;         /* 0 DIG, 1 PLAN */
    int         colPhase;
    int         slider;         /* 0 none, 1 pace, 2 power */

    SurveyDashLog log;
    float       logScroll;
    bool        logOpen;
    int         seenSerial;
    int         benchesDone;
    float       t;

    ExcDashActions out;
} ExcDashState;

void         ExcDash_Reset(ExcDashState *s);
void         ExcDash_Feed(ExcDashState *s, const ExcDashFeed *feed);
void         ExcDash_Draw(ExcDashState *s, Rectangle region, float dt);
ExcDashPhase ExcDash_Phase(const ExcDashState *s);
/* The plan the figures are for: the one being drawn, else the one taken.
   False when there is none. */
bool         ExcDash_LivePlan(const ExcDashState *s, ExcDashPlan *out);

void ExcDash_Hover(ExcDashState *s, Rectangle region, Vector2 screenPt);
void ExcDash_Press(ExcDashState *s, Rectangle region, Vector2 screenPt);
void ExcDash_Drag(ExcDashState *s, Rectangle region, Vector2 delta);
void ExcDash_Release(ExcDashState *s, Rectangle region, Vector2 screenPt);
void ExcDash_Wheel(ExcDashState *s, Rectangle region, Vector2 screenPt, float notches);
/* the secondary button: take back the last choice */
void ExcDash_Cancel(ExcDashState *s);
SurveyDashCursor ExcDash_Cursor(const ExcDashState *s);

/* Drain what the player asked for. Cleared on the way out. */
ExcDashActions ExcDash_TakeActions(ExcDashState *s);

/* HARNESS: draw a plan as if the player had, without the gestures. */
void ExcDash_PlanNow(ExcDashState *s, ExcDashPlan plan);

#ifdef __cplusplus
}
#endif

#endif /* EXC_DASH_H_INCLUDED */
