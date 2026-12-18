/* dash_chrome.h — the Dashboard's own drawing, ported from
 * js/dashboard.html 1290-1670 against docs/CANVAS2D_PORT_SPEC.md.
 *
 * Everything here draws through c2d.h. This is the subset the three-pane
 * console needs: the bracket panel, the message log and the drill bar, plus
 * the primitives they share. The layers blurb, the tool-stats block and the
 * drill-stats block are not ported -- the three-pane layout has no place for
 * them.
 *
 * ONE KNOWN DEVIATION: the JS sets several strings in a sans stack
 * ("Inter", system-ui, ...). Only JetBrains Mono is shipped, so those draw
 * mono. Recorded rather than silently approximated; shipping Inter would
 * close it.
 */
#ifndef DASH_CHROME_H
#define DASH_CHROME_H

#include "c2d.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Dashboard palette C (dashboard.html:1299), the entries this subset uses. */
Color DashC_Bg(void);
Color DashC_Accent(void);

/* ---- the message log (drawLog, 1506) --------------------------------- */

typedef struct DashLogPart { const char *text; bool tag; } DashLogPart;

typedef struct DashLogEntry {
    const char        *time;
    DashLogPart        parts[6];
    int                partCount;
    const char        *chips[6];      /* CHIP keys, NULL-terminated set */
    int                chipCount;
} DashLogEntry;

/* The log, scrolled `scroll` design units down from the newest entry. The
 * scrollbar is real: its thumb shows the visible share and where it sits. */
void Dash_Log(float x, float y, float w, float h,
              const DashLogEntry *entries, int count, float scroll);

/* The log's geometry, shared by the painter and the console's input so the
 * two cannot drift apart. MaxScroll is how far the rows can scroll (0 while
 * they fit). The rects are the scrollbar's parts, in design space. */
float Dash_LogMaxScroll(float h, const DashLogEntry *entries, int count);

/* One entry's words and tags, on a baseline at y, cut to end by maxX -- the
 * ticker's line, drawn the way the log draws its rows. */
void  Dash_LogLine(float x, float y, float maxX, const DashLogEntry *entry);
float Dash_LogRowH(void);
void  Dash_LogBar(float x, float y, float w, float h,
                  Rectangle *up, Rectangle *down, Rectangle *track);
/* The thumb's rect at this scroll; returns the scroll per design unit the
   thumb is dragged (0 while nothing scrolls). */
float Dash_LogThumb(float x, float y, float w, float h, const DashLogEntry *entries, int count,
                    float scroll, Rectangle *thumb);

/* ---- the depth scale ---------------------------------------------------- */

/* A graduation on the borehole ruler. `m` is what places it -- the ticks sit
 * at their true depth, because the strata bands beside them always did and an
 * evenly-spaced ruler only agreed with them while the depths happened to be an
 * arithmetic sequence. `name` marks the hole's own landmarks (the collar, the
 * target); the ROCK is named inside its band, where the rock is. */
typedef struct DashDepth { float m; const char *depth, *name; } DashDepth;

/* ---- the drill well (A3's DRILL tab) ---------------------------------
 *
 * The drill bar's hole and string, without the bar: a rect that holds the
 * well -- strata, the live rig driven by DrillSim, the hole it has cut -- and
 * the depth ruler on a strip of its own at the right. The two gauges the bar
 * carried went with the bar; TELEMETRY below the well reads the same
 * simulation in more ways.
 *
 * `sim` may be NULL, in which case the well draws its static pose. `planM`
 * marks a depth on the ruler (the plan, or the depth being stretched); < 0
 * marks none. */
struct DrillSim;
void Dash_DrillWell(float x, float y, float w, float h,
                    const DashDepth *depths, int depthCount,
                    const struct DrillSim *sim, float planM, float dt);

/* Where the well's ruler runs: the line's x, and its y at 0 m and at
 * DRILL_TARGET_M. Same rect as Dash_DrillWell. */
void Dash_WellSpan(float x, float y, float w, float h,
                   float *rx, float *ry0, float *ry1);

/* C6: the ruler is a depth control. The depth in metres a click at (px, py)
 * selects, or -1 when it is not on the ruler. */
float Dash_WellPickDepth(float x, float y, float w, float h, float px, float py);

/* The depth ruler itself, free-standing: a vertical line from y0 (the
 * surface) to y1 (the base of the column) at x, graduated every 5 m of real
 * depth, labelled to the RIGHT. The well draws one; the block draws one
 * beside itself so the two read as the same scale. */
void Dash_DepthRuler(float x, float y0, float y1, const DashDepth *depths, int n);

/* TELEMETRY: rotary speed, load, temperature, bit wear and vibration, eight
 * segments each on the drill's green-to-red ramp. Reads the simulation, so
 * the bars move while the bit turns. `live` false draws the rows empty with
 * a dash for the value -- there is nothing turning to read. */
void Dash_Telemetry(float x, float y, float w, const struct DrillSim *sim, bool live);

/* ---- the A3 controls -----------------------------------------------------
 *
 * Plain widgets, drawn from what they are told: the console decides what they
 * say and whether they answer. `hot` is the pointer over it. */

/* a segmented pair: two labels, one of them pressed */
void Dash_Tabs(float x, float y, float w, float h, const char *a, const char *b,
               int pressed, int hot);

/* the column's pinned button, in one of its looks */
typedef enum {
    DASH_BTN_WAIT = 0,    /* dashed and dim: not yet -- says what comes first */
    DASH_BTN_GO,          /* amber, filled: the one act the loop waits on     */
    DASH_BTN_DRIVE,       /* cyan outline: the rhythm, tap after tap          */
    DASH_BTN_PLAIN        /* a quiet outline: CANCEL                          */
} DashBtnLook;
void Dash_Button(float x, float y, float w, float h, const char *label, float size,
                 DashBtnLook look, bool hot, float kick);

/* a small chip: a status word on a tinted plate */
float Dash_Chip(float x, float y, const char *word, Color ink, Color fill);

/* the delineation, as a button: DELINEATION, the percentage and its tier,
 * the bar with the gate marked, what the gate does, and a map glyph */
void Dash_DelinButton(float x, float y, float w, float h, float delineation,
                      const char *tier, bool measured, bool pressed, bool hot);

/* a pill: a dot (filled, or a ring) and a line, right-aligned on `right` */
void Dash_Pill(float right, float y, float h, const char *text, Color ink,
               Color edge, Color fill, bool ring);

#ifdef __cplusplus
}
#endif

#endif /* DASH_CHROME_H */
