#pragma once

#include <map>
#include <array>
#include <string>
#include "prospecting_types.h"
#include "resource_types.h"

// What excavation sees at one spot (sub-cell) at one depth.
//
// Units are named at this boundary on purpose. `quantity` is an ABSOLUTE
// deposit amount (hundreds to thousands); `composition` is FRACTIONS that sum
// to ~1. Mixing the two is the most expensive bug this codebase has had --
// see docs/guides/module-architecture.md Part II §2. `targetYield` is the
// product, and is the only one of the three worth optimising against.
struct SpotView
{
    int x = 0;
    int y = 0;
    DepthLayer depth = DepthLayer::SURFACE;

    // Access
    bool inReach = false;         // within THIS module's tier reach
    int  tierRequired = -1;       // lowest excavation tier that reaches it
    bool depthAccessible = false; // within this tier's depth ceiling

    // Ground truth
    float quantity = 0.0f;                      // absolute -- how much is there
    std::map<ResourceType, float> composition;  // fractions -- what it is made of
    float targetYield = 0.0f;                   // quantity * composition[target]

    // Knowledge
    float confidence = 0.0f;      // 0-1, for this spot AND this depth
    bool  hasBeenSwept = false;
    int   samplesHere = 0;        // samples taken at this exact spot and depth
};

// ---------------------------------------------------------------------------
// Machines
// ---------------------------------------------------------------------------

enum class MachineId
{
    SCOOP,
    BUCKET_WHEEL,
    BUCKET_DRUM,
    PERCUSSIVE,
    AUGER,
    PNEUMATIC,
    COUNT
};

// One machine's character. All six differ on every axis, so no machine is a
// strict upgrade on another -- which is what makes the choice a choice.
struct Machine
{
    MachineId id = MachineId::SCOOP;
    const char* displayName = "Scoop";

    int   maxDepthLayers = 1;   // how many depth layers it can reach (1-4)

    // How tightly it digs the spot you aimed at. Below 1.0 it also pulls up
    // the neighbours, averaging your chosen spot with them -- which is what
    // throws away a survey you paid for.
    float precision = 1.0f;

    float paceCeiling = 1.0f;   // how hard it can be pushed
    float powerFloor = 1.0f;    // baseline draw, before pace
    float wearRate = 1.0f;      // relative wear per unit of work

    // How much surrounding waste it leaves in the ground rather than loading.
    // Higher means a cleaner mix handed to beneficiation, not a bigger number.
    float selectivity = 0.0f;

    int   requiredTier = 0;
    const char* requiredTech = "";
};

// ---------------------------------------------------------------------------
// The site's worked state
// ---------------------------------------------------------------------------

// How much of each spot is left. Lives on the facade, not in the engine --
// engines stay pure. Indexed [depth][y][x].
struct DigSite
{
    // Sized by the lattice it indexes, never a literal. A stale literal 8
    // survived the 8 -> 16 migration unnoticed: Remaining() bounds-checks
    // against GRID, so every spot with x or y >= 8 read as exhausted -- half
    // the lattice un-diggable, silently -- and at 32x32 the centre spot
    // itself fell outside it and every sim player stalled from tick one.
    static constexpr int GRID = PROSPECTING_GRID_SIZE;
    static constexpr int DEPTHS = 4;

    std::array<float, GRID * GRID * DEPTHS> remaining;

    DigSite() { remaining.fill(1.0f); }

    static int Index(int x, int y, DepthLayer depth)
    {
        return (static_cast<int>(depth) * GRID * GRID) + (y * GRID) + x;
    }

    float Remaining(int x, int y, DepthLayer depth) const
    {
        if (x < 0 || x >= GRID || y < 0 || y >= GRID) return 0.0f;
        return remaining[Index(x, y, depth)];
    }

    void Take(int x, int y, DepthLayer depth, float fraction)
    {
        if (x < 0 || x >= GRID || y < 0 || y >= GRID) return;
        float& left = remaining[Index(x, y, depth)];
        left = left - fraction < 0.0f ? 0.0f : left - fraction;
    }

    bool IsExhausted(int x, int y, DepthLayer depth) const
    {
        return Remaining(x, y, depth) <= 0.0f;
    }
};

// ---------------------------------------------------------------------------
// One tick of digging
// ---------------------------------------------------------------------------

// How a dig is run, beyond the machine and the dials.
struct DigOptions
{
    // A pit's bench is cut whole: the machine takes the rock, not the best of
    // it, so a spot does not slow down as it empties. Between pits the
    // automation scrapes a face, and the last of a face comes up slower.
    bool wholeFace = false;

    // Wear on top of the machine's own, per second -- a directive that drives
    // the fleet harder than its table rate.
    float extraWearPerSec = 0.0f;
};

// What a tick of work produced. `yield` IS the composition handed onward --
// how dirty the dig was needs no separate field, because a dirtier dig simply
// carries more of everything that is not the target.
struct DigResult
{
    std::map<ResourceType, float> yield;

    float totalMass = 0.0f;     // everything loaded, target and waste alike
    float targetMass = 0.0f;    // just the resource being aimed at
    float powerDraw = 0.0f;

    // Share of the fleet's time out of the shop at this pace, 0..1. Already
    // folded into the masses; carried so the console can say what wear costs.
    float availability = 1.0f;

    // The interval those masses were dug over, in SECONDS. The masses are
    // QUANTITIES, not rates -- they scale with the tick length -- so nothing
    // downstream can turn one into a rate without this. It used to be inferred
    // from the frame time at draw time, which was only ever right by accident:
    // the caller passes deltaTime * efficiencyMultiplier, and the preview
    // harness passes a fixed step that has nothing to do with a frame at all.
    // Carrying it makes the division exact instead of assumed.
    float dtSeconds = 0.0f;

    // Fraction of the spot this tick used up. The ENGINE does not apply it --
    // the caller does, so the engine stays pure and can be run speculatively
    // (which is what the AI needs to compare spots without digging them).
    float depletionFraction = 0.0f;

    bool  throttledByPower = false;  // the power cap held the pace back
    bool  spotExhausted = false;     // the spot ran out during this tick
    float effectivePace = 0.0f;      // after the power cap was applied
};

// ---------------------------------------------------------------------------
// Automation
// ---------------------------------------------------------------------------

// How much of the operation the module runs for itself.
//
// The ladder is about ONE thing: how the automation treats what it does not
// know. Basic assumes the worst of it. Trained weighs the upside. Expert also
// notices when the cheapest way forward is to go and find out.
enum class AiLevel
{
    OFF,        // the player chooses the spot and the pace
    BASIC,      // scores a spot by its worst case; uncertainty counts against
    TRAINED,    // scores by the upside; uncertainty attracts
    EXPERT,     // also says where knowing more would pay for itself
    COUNT
};

// What the automation decided this tick. Pure data -- the facade applies it,
// so the decision can be inspected and tested without digging anything.
struct AutoDecision
{
    int spotX = -1;
    int spotY = -1;
    DepthLayer depth = DepthLayer::SURFACE;
    MachineId machine = MachineId::SCOOP;
    float pace = 1.0f;

    // Where resolving uncertainty would most change what the operation does,
    // and how much the best spot could improve if it were resolved. EXPERT
    // only; -1 when there is nothing worth surveying.
    int surveyHintX = -1;
    int surveyHintY = -1;
    float surveyGain = 0.0f;

    // What handing the decision to the machine costs against a player making
    // it. 1.0 means no penalty.
    float efficiency = 1.0f;

    bool valid = false;
};
