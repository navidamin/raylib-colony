#pragma once

#include "excavation_types.h"
#include "excavation_constants.h"

#include <functional>

class ProspectingGrid;
class EstimateEngine;

// =====================================================================
// THE PIT -- excavation's plan, and what it is worth
// ---------------------------------------------------------------------
// A pit is a footprint on prospecting's lattice and a number of BENCHES.
// Each bench is one of the game's four depth layers, and each sits one spot
// inside the bench above it on every side -- the wall steps in as it goes
// down, so the deeper the pit, the wider it has to start. That is the whole
// decision: a wide pit reaches more ore but moves more waste, a deep one
// bets on ground the drill holes never reached.
//
// Benches are cut top-down, so a pit is its own access: every spot of a
// bench has the bench above it already taken out (excavation-design.md
// §Access, "stripped").
//
// Pure data and pure logic. The facade owns a plan and digs it; the console
// draws it; the summary is what the plan button reads.
// =====================================================================

constexpr int EXC_PIT_BENCHES_MAX = 4;

// One spot of one layer, as the dig engine moves it: depletion is per mass,
// so a whole spot is this many units whatever it is made of. Called tonnes
// everywhere the player reads it.
constexpr float EXC_SPOT_MASS_T = 1.0f / EXC_DEPLETION_PER_MASS;

// ORE IS RELATIVE TO THE LAYER. A resource sits in clusters on a background,
// so ore is ground estimated at least EXC_PIT_ORE_SPLIT of the way from the
// layer's background (its 5th percentile) to its richest ground (its 95th).
// An absolute cutoff would mean nothing across elements whose fractions
// differ tenfold, and one relative to the MEDIAN called nothing ore wherever
// a cluster covered most of the lattice (H2 at 50% of the rock, "all waste").
// A layer with no real spread is uniform, and all of it is ore.
constexpr float EXC_PIT_ORE_SPLIT = 0.5f;
constexpr float EXC_PIT_MIN_SPREAD = 0.15f;   // (p95 - p5) / p95 below this: uniform

// Confidence classes, the mining industry's own, on the knowledge map's
// thresholds (dash_knowledge.h, DashCellWord): one colour key everywhere.
constexpr float EXC_CLASS_MEASURED = 0.95f;
constexpr float EXC_CLASS_INDICATED = 0.40f;

enum class OreClass
{
    MEASURED,
    INDICATED,
    INFERRED,
    COUNT
};

OreClass OreClassOf(float confidence);

struct PitPlan
{
    // Bench 0's footprint, inclusive, in lattice spots.
    int x0 = 0;
    int y0 = 0;
    int x1 = -1;
    int y1 = -1;
    int benches = 0;     // 1..EXC_PIT_BENCHES_MAX, one depth layer each

    int  Width() const { return x1 - x0 + 1; }
    int  Height() const { return y1 - y0 + 1; }
    bool IsValid() const;

    // The deepest a footprint this size can go: every bench needs at least
    // one spot left after the walls have stepped in.
    static int MaxBenchesFor(int width, int height);

    // Bench b's footprint (inset b spots per side). False past the bottom.
    bool Bench(int b, int& bx0, int& by0, int& bx1, int& by1) const;
    int  BenchSpots(int b) const;

    // The k-th spot of bench b in CUT ORDER: rows of y, along x. The face
    // therefore advances across the bench in v, which is what the console
    // draws -- the order is the picture.
    bool BenchSpot(int b, int k, int& x, int& y) const;

    bool Contains(int x, int y) const;          // bench 0's footprint
    bool Overlaps(const PitPlan& other) const;
};

// What a plan holds, as the player is TOLD it: grades are estimates read
// through the knowledge model, never the truth. Masses in tonnes.
struct PitBenchSummary
{
    float rockT = 0.0f;       // still in the ground
    float oreT = 0.0f;        // the part of it estimated to be ore
    float wasteT = 0.0f;
    float metalT = 0.0f;      // target mass in the ore
    float grade = 0.0f;       // ore-weighted estimated grade, 0..1
    float classT[static_cast<int>(OreClass::COUNT)] = {0.0f, 0.0f, 0.0f};
};

struct PitSummary
{
    int   benches = 0;
    PitBenchSummary bench[EXC_PIT_BENCHES_MAX];

    float rockT = 0.0f;
    float oreT = 0.0f;
    float wasteT = 0.0f;
    float metalT = 0.0f;
    float grade = 0.0f;
    float stripRatio = 0.0f;  // waste per tonne of ore; 0 when there is no ore
    float classT[static_cast<int>(OreClass::COUNT)] = {0.0f, 0.0f, 0.0f};
};

// Confidence (0..1) at a spot and depth. The facade supplies the knowledge
// model's reading -- the same one the console fogs the block with.
using PitConfidenceFn = std::function<float(int x, int y, DepthLayer depth)>;

// A layer's grades for one resource, over the whole lattice: what is
// knowable without surveying, and what the ore cutoff is set from.
struct PitGrades
{
    float median = 0.0f;   // the typical spot: what an unsurveyed spot reads as
    float low = 0.0f;      // the background (5th percentile)
    float high = 0.0f;     // the richest ground (95th percentile)
    float cutoff = 0.0f;   // ore at or above this
};
PitGrades PitLayerGrades(const ProspectingGrid& grid, DepthLayer depth, ResourceType target);

// How much a spot reads as ore in the ground, 0..1: nothing below the
// cutoff, full at the layer's richest. For drawing what a dug face bares.
float PitOreStrength(float grade, const PitGrades& g);

PitSummary SummarisePit(const PitPlan& plan, const ProspectingGrid& grid,
                        const DigSite& worked, const EstimateEngine& estimator,
                        ResourceType target, const PitConfidenceFn& confidence);

// The bench layers' depth, as a fraction of the column: top and floor.
float PitBenchTop01(int bench);
float PitBenchFloor01(int bench);
