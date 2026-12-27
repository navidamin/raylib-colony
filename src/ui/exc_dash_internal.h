/* exc_dash_internal.h -- what exc_dash.c and exc_column.c share, and
 * nothing else should include. The frame (dock | stage | column, the ticker,
 * the ruler) is the survey console's, from survey_dash_internal.h. */
#ifndef EXC_DASH_INTERNAL_H
#define EXC_DASH_INTERNAL_H

#include "survey_dash_internal.h"
#include "exc_dash.h"

/* A3's tokens, from the design canvas -- the survey console's own */
#define X_LINE    RGBA8(0x12, 0x29, 0x3a, 1.0f)
#define X_EDGE    RGBA8(0x17, 0x32, 0x44, 1.0f)
#define X_EDGE2   RGBA8(0x1f, 0x4a, 0x60, 1.0f)
#define X_PLATE   RGBA8(0x07, 0x14, 0x20, 1.0f)
#define X_BRIGHT  RGBA8(0xe6, 0xf7, 0xff, 1.0f)
#define X_TEXT    RGBA8(0xd7, 0xe9, 0xf3, 1.0f)
#define X_LABEL   RGBA8(0xa9, 0xc3, 0xd3, 1.0f)
#define X_DIM     RGBA8(0x7d, 0x9b, 0xb0, 1.0f)
#define X_SOFT    RGBA8(0x8f, 0xd6, 0xff, 1.0f)
#define X_CYAN    RGBA8(0x35, 0xd8, 0xee, 1.0f)
#define X_AMBER   RGBA8(0xff, 0xc8, 0x4d, 1.0f)
#define X_ORANGE  RGBA8(0xff, 0xa4, 0x41, 1.0f)
#define X_GREEN   RGBA8(0x4f, 0xd9, 0x7a, 1.0f)
#define X_TRACK   RGBA8(0x10, 0x28, 0x3a, 1.0f)
/* the ore: copper, the colour the pit's faces are tinted where they cut it */
#define X_ORE     RGBA8(0xd9, 0x77, 0x3f, 1.0f)
#define X_ORE_INK RGBA8(0xf2, 0x9a, 0x5c, 1.0f)

/* the three confidence classes, on the knowledge map's own key */
#define X_MEASURED  X_CYAN
#define X_INDICATED RGBA8(0x1c, 0x7f, 0x95, 1.0f)
#define X_INFERRED  RGBA8(0x2a, 0x41, 0x52, 1.0f)

typedef enum { EXC_TAB_DIG = 0, EXC_TAB_PLAN = 1 } ExcTab;

/* THE EXCAVATION BLOCK LOOKS DOWN MORE STEEPLY than the survey's. Its depth
 * is drawn some thirty times exaggerated against its width, so at the survey's tilt
 * (0.42) a bench's near wall hid the floor below it for twelve spots and a
 * three-bench pit read as one slot. At 0.62 the steps read as steps. Still
 * fixed but for yaw, as the survey's is (graveyard,
 * console-block-zoom-and-tilt.md) -- only a different fixed tilt, and a
 * little smaller so the taller cap stays clear of the ticker. */
#define EXC_BLOCK_PITCH 0.62f
#define EXC_BLOCK_ZOOM  0.465f
#define EXC_BLOCK_CY    (DASH_BLOCK_CY - 4.0f)

/* ---- exc_dash.c ---------------------------------------------------------- */
void  ExcLog(ExcDashState *s, const char *text, const char *tag);
/* the plan the column reads: being drawn, or taken; false when there is none */
bool  ExcLivePlan(const ExcDashState *s, ExcDashPlan *out);
/* the deepest a footprint may go, by its size and this tier */
int   ExcMaxBenches(const ExcDashState *s, const ExcDashPlan *p);
/* a bench's top and floor, in metres */
float ExcBenchTopM(int b);
float ExcBenchFloorM(int b);
const ExcDashMachine *ExcActiveMachine(const ExcDashState *s);
/* the machine's picture, centred on (cx, cy), about 40 * k across */
void  ExcMachineIconDraw(ExcMachineIcon icon, float cx, float cy, float k, Color c);
/* tonnes, said the way the plan button says them: 820 t, 12.4 kt */
void  ExcTonnes(char *buf, int n, float t);

/* ---- exc_column.c --------------------------------------------------------- */
void  ExcColumn_Follow(ExcDashState *s);
void  ExcColumn_Draw(ExcDashState *s);
/* true when the press was the column's */
bool  ExcColumn_Press(ExcDashState *s, Vector2 p);
void  ExcColumn_Slide(ExcDashState *s, Vector2 p);
bool  ExcColumn_Hot(const ExcDashState *s, Vector2 p);
/* what the pinned button does now, and whether it does anything */
void  ExcColumn_Drive(ExcDashState *s);

#endif /* EXC_DASH_INTERNAL_H */
