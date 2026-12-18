/* dash_knowledge.h — what the console knows.
 *
 * The one copy of the model. It began as a transcription of
 * src/Survey/survey_knowledge.{h,cpp}; that twin is gone (see
 * docs/design/graveyard/survey-knowledge-cpp-twin.md), so this is tuned alone.
 *
 * A borehole does not illuminate. It CONSTRAINS A MODEL, and a model is one
 * object: drill anywhere and every section gets better. So the fog has no
 * shape of its own --
 *
 *     fog = 1 - known
 *
 * -- and what it hides is not the truth but the current estimate of it.
 */
#ifndef DASH_KNOWLEDGE_H
#define DASH_KNOWLEDGE_H

#include <stdbool.h>

#include "subsurface.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DK_LATTICE      28
/* TIGHTENED so a hole reads as a place. At 0.68 / 0.15 / 9 every hole lifted
 * the whole block by 0.15 and spread over a third of it: four holes left all
 * 784 cells between 0.40 and 0.86, one tier, and the knowledge map was one
 * teal sheet with no hole standing out. At 0.80 / 0.10 / 6 the same four
 * holes span 0.25 to 0.84, and WHERE a hole goes matters: a 3x3 grid of
 * full-depth holes still clears the MEASURED gate (0.954), a badly spread
 * nine does not. One hole now says 0.24 of the block, not 0.40. */
#define DK_K_NEAR       0.80f    /* what one hole settles where it stands   */
#define DK_K_FAR        0.10f    /* and what it still says from anywhere    */
#define DK_K_RADIUS     6.0f     /* cells over which the near term falls    */
#define DK_K_BELOW      0.20f    /* what it says about ground it never met  */
/* Over what depth it drops to that -- AS A FRACTION OF THE COLUMN. It was
 * 230 m absolute, tuned when the block was 2 km deep, and then run against a
 * 120 m one where a 230 m skirt is nearly twice the whole column and depth
 * therefore cost almost nothing. 230/2000 is the ratio that was meant. */
#define DK_K_SKIRT_FRAC 0.115f
#define DK_K_SKIRT_M  (SUB_COLUMN_M * DK_K_SKIRT_FRAC)
#define DK_K_FULL       0.95f    /* fog at 5% is confidence 1               */
#define DK_DELIN_GATE   0.95f    /* MEASURED, and the gate isolate waits on */

/* The model saturates long before this: nine well-spread full-depth holes
 * clear the MEASURED gate and confidence is capped at 1, so a hole past the
 * cap could not move any output even if it were stored. */
#define DK_HOLES_MAX 64

typedef struct DkHole { float i, j, depthM; } DkHole;

typedef struct DashKnowledge {
    DkHole holes[DK_HOLES_MAX];
    int    count;
    int    revision;
    /* Delineation walks every hole at 567 sample points, so it is cached
     * rather than recomputed per frame. The key is all three inputs, not
     * just the revision: the same holes sampled over a different column
     * are a different question, and keying on revision alone answered the
     * second caller with the first caller's number. */
    int    cachedRevision;
    int    cachedLattice;
    float  cachedColumnM;
    float  cachedGain;
    float  cachedDelineation;
} DashKnowledge;

void  DashKnow_Clear(DashKnowledge *k);

/* DEBUG: how much each hole teaches, as a count -- at 3 every hole weighs as
 * three holes at the same spot, so the fog clears and the delineation climbs
 * faster, in the same shape. 1 is the game. Process-wide. */
void  DashKnow_SetDebugGain(float gain);
float DashKnow_DebugGain(void);
void  DashKnow_Add  (DashKnowledge *k, float i, float j, float depthM);

/* Holes multiply their MISSES, not their hits, which is what makes three
 * mediocre holes worth more than one good one and stops any single hole
 * settling the block on its own. */
float DashKnow_KnowAt(const DashKnowledge *k, float i, float j, float depthM);
float DashKnow_Confidence(float known);

/* Mean confidence over the block's volume: the one number for "how well is
 * this known". Tiers are the mining industry's own -- INFERRED while the
 * shape is a guess, INDICATED once drilling constrains it, MEASURED only
 * when it is dense enough to bet on. */
float       DashKnow_Delineation(DashKnowledge *k, int lattice, float columnM);
const char *DashKnow_Tier       (DashKnowledge *k, int lattice, float columnM);
bool        DashKnow_IsMeasured (DashKnowledge *k, int lattice, float columnM);

#ifdef __cplusplus
}
#endif

#endif /* DASH_KNOWLEDGE_H */
