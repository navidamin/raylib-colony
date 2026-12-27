#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include "test_helpers.h"
#include "excavation_system.h"
#include "pit_plan.h"

#include <algorithm>

// The pit (excavation console, direction A): a footprint and a number of
// benches, each one depth layer, each stepped in one spot per side, cut
// top-down. These pin the geometry the console draws, the figures the plan
// button reads, and the order the dig tick follows.

static ResourceManager& PitRM()
{
    static ResourceManager rm = []
    {
        ResourceManager m(20, 100.0f);
        m.GenerateResourceMap(4242u);
        return m;
    }();
    return rm;
}

TEST_CASE("each bench steps in one spot per side", "[pit]")
{
    PitPlan p;
    p.x0 = 10; p.y0 = 12; p.x1 = 17; p.y1 = 17;   // 8 x 6
    p.benches = 3;
    REQUIRE(p.IsValid());
    REQUIRE(PitPlan::MaxBenchesFor(8, 6) == 3);
    REQUIRE(PitPlan::MaxBenchesFor(1, 1) == 1);
    REQUIRE(PitPlan::MaxBenchesFor(9, 9) == 4);

    int x0, y0, x1, y1;
    REQUIRE(p.Bench(1, x0, y0, x1, y1));
    REQUIRE((x0 == 11 && y0 == 13 && x1 == 16 && y1 == 16));
    REQUIRE(p.BenchSpots(0) == 48);
    REQUIRE(p.BenchSpots(1) == 24);
    REQUIRE(p.BenchSpots(2) == 8);
    REQUIRE_FALSE(p.Bench(3, x0, y0, x1, y1));

    // a footprint too narrow for its depth is no plan
    p.benches = 4;
    REQUIRE_FALSE(p.IsValid());
}

TEST_CASE("a bench is cut in rows, along x", "[pit]")
{
    PitPlan p;
    p.x0 = 4; p.y0 = 4; p.x1 = 7; p.y1 = 6;
    p.benches = 1;
    int x, y;
    REQUIRE(p.BenchSpot(0, 0, x, y));
    REQUIRE((x == 4 && y == 4));
    REQUIRE(p.BenchSpot(0, 3, x, y));
    REQUIRE((x == 7 && y == 4));
    REQUIRE(p.BenchSpot(0, 4, x, y));
    REQUIRE((x == 4 && y == 5));
    REQUIRE_FALSE(p.BenchSpot(0, 12, x, y));
}

TEST_CASE("ore is the richer half of its layer, and every tonne is ore or waste", "[pit]")
{
    ProspectingSystem ps(3, 10, 10, PitRM());
    ExcavationSystem es(3);
    PitPlan p;
    p.x0 = 2; p.y0 = 2; p.x1 = 29; p.y1 = 29;
    p.benches = 2;

    // Full knowledge: the estimate is the truth, so ore is exactly the spots
    // above the cutoff.
    DigSite fresh;
    EstimateEngine est;
    PitSummary known = SummarisePit(p, ps.GetGrid(), fresh, est, es.targetResource,
                                    [](int, int, DepthLayer) { return 1.0f; });
    REQUIRE(known.benches == 2);
    REQUIRE_THAT(known.oreT + known.wasteT, Catch::Matchers::WithinRel(known.rockT, 1e-4f));
    REQUIRE_THAT(known.rockT, Catch::Matchers::WithinRel(
        (p.BenchSpots(0) + p.BenchSpots(1)) * EXC_SPOT_MASS_T, 1e-4f));

    int oreSpots = 0;
    for (int b = 0; b < 2; b++)
    {
        const DepthLayer d = static_cast<DepthLayer>(b);
        const PitGrades g = PitLayerGrades(ps.GetGrid(), d, es.targetResource);
        for (int k = 0; k < p.BenchSpots(b); k++)
        {
            int x, y;
            p.BenchSpot(b, k, x, y);
            if (g.high > 0.0f && ps.GetGrid().GetGroundTruthFraction(x, y, d, es.targetResource) >= g.cutoff)
                oreSpots++;
        }
    }
    REQUIRE_THAT(known.oreT, Catch::Matchers::WithinRel(oreSpots * EXC_SPOT_MASS_T, 1e-4f));
    // all of it measured, none of it a bet
    REQUIRE(known.classT[static_cast<int>(OreClass::INFERRED)] == 0.0f);
    REQUIRE_THAT(known.classT[static_cast<int>(OreClass::MEASURED)],
                 Catch::Matchers::WithinRel(known.oreT, 1e-4f));
    if (known.oreT > 0.0f) REQUIRE(known.stripRatio == known.wasteT / known.oreT);

    // Nothing known: whatever reads as ore is inferred -- a bet.
    PitSummary blind = SummarisePit(p, ps.GetGrid(), fresh, est, es.targetResource,
                                    [](int, int, DepthLayer) { return 0.0f; });
    REQUIRE_THAT(blind.rockT, Catch::Matchers::WithinRel(known.rockT, 1e-4f));
    REQUIRE(blind.classT[static_cast<int>(OreClass::MEASURED)] == 0.0f);
    REQUIRE(blind.classT[static_cast<int>(OreClass::INDICATED)] == 0.0f);
    REQUIRE_THAT(blind.classT[static_cast<int>(OreClass::INFERRED)],
                 Catch::Matchers::WithinRel(blind.oreT, 1e-4f));
}

TEST_CASE("a plan must fit the tier: reach, depth, and the pits already dug", "[pit]")
{
    ExcavationSystem es(0);
    REQUIRE(es.MaxBenches() == 1);

    PitPlan p;
    p.x0 = 14; p.y0 = 14; p.x1 = 17; p.y1 = 17;
    p.benches = 2;
    REQUIRE(es.CheckPlan(p) != nullptr);          // tier 0 digs one layer
    p.benches = 1;
    REQUIRE(es.CheckPlan(p) == nullptr);

    PitPlan far = p;
    far.x0 = 0; far.x1 = 3;
    REQUIRE(es.CheckPlan(far) != nullptr);        // outside tier 0's reach

    REQUIRE(es.SetPlan(p));
    REQUIRE(es.GetCutState() == ExcavationSystem::CutState::PLANNED);
}

TEST_CASE("the cut digs bench by bench, in order, and leaves the pit standing", "[pit]")
{
    ProspectingSystem ps(3, 10, 10, PitRM());
    ExcavationSystem es(3);
    es.aiLevel = AiLevel::OFF;
    es.autoMachine = true;
    es.pace = 1.0f;

    PitPlan p;
    p.x0 = 12; p.y0 = 12; p.x1 = 14; p.y1 = 13;   // 3 x 2, one bench
    p.benches = 1;
    REQUIRE(es.SetPlan(p));

    // planned, not started: nothing moves
    DigResult idle = es.Dig(ps, 1, 1.0f, 1.0f);
    REQUIRE(idle.totalMass == 0.0f);
    REQUIRE(es.BenchProgress(0) == 0.0f);

    es.StartCut();
    REQUIRE(es.GetCutState() == ExcavationSystem::CutState::CUTTING);
    es.Dig(ps, 1, 1.0f, 1.0f);
    REQUIRE(es.selectedSpotX == 12);
    REQUIRE(es.selectedSpotY == 12);
    REQUIRE(es.selectedDepth == DepthLayer::SURFACE);
    REQUIRE(es.BenchProgress(0) > 0.0f);

    // paused: nothing moves
    es.PauseCut();
    const float before = es.BenchProgress(0);
    REQUIRE(es.Dig(ps, 1, 1.0f, 5.0f).totalMass == 0.0f);
    REQUIRE(es.BenchProgress(0) == before);

    // run it out
    es.StartCut();
    for (int i = 0; i < 100000 && es.GetCutState() == ExcavationSystem::CutState::CUTTING; i++)
        es.Dig(ps, 1, 1.0f, 1.0f);
    REQUIRE(es.GetCutState() == ExcavationSystem::CutState::DONE);
    REQUIRE(es.GetPits().size() == 1);
    REQUIRE_THAT(es.BenchProgress(0), Catch::Matchers::WithinAbs(1.0f, 1e-4f));
    for (int y = 12; y <= 13; y++)
        for (int x = 12; x <= 14; x++)
            REQUIRE(es.GetWorked().IsExhausted(x, y, DepthLayer::SURFACE));

    // a new pit may not sit on the old one
    REQUIRE(es.CheckPlan(p) != nullptr);
}

TEST_CASE("a deeper bench waits for the one above it", "[pit]")
{
    ProspectingSystem ps(3, 10, 10, PitRM());
    ExcavationSystem es(3);
    es.aiLevel = AiLevel::OFF;
    es.autoMachine = true;

    PitPlan p;
    p.x0 = 10; p.y0 = 10; p.x1 = 12; p.y1 = 12;   // 3 x 3: bench 1 is the middle spot
    p.benches = 2;
    REQUIRE(es.SetPlan(p));
    es.StartCut();

    bool sawShallowLeft = true;
    for (int i = 0; i < 200000 && es.GetCutState() == ExcavationSystem::CutState::CUTTING; i++)
    {
        es.Dig(ps, 1, 1.0f, 1.0f);
        if (es.selectedDepth == DepthLayer::SHALLOW)
        {
            // every spot of bench 0 is out before bench 1 is touched
            for (int k = 0; k < p.BenchSpots(0); k++)
            {
                int x, y;
                p.BenchSpot(0, k, x, y);
                if (!es.GetWorked().IsExhausted(x, y, DepthLayer::SURFACE)) sawShallowLeft = false;
            }
        }
    }
    REQUIRE(sawShallowLeft);
    REQUIRE(es.GetCutState() == ExcavationSystem::CutState::DONE);
    REQUIRE(es.GetWorked().IsExhausted(11, 11, DepthLayer::SHALLOW));
    // the machine had to reach bench 1, and AUTO found one that does
    REQUIRE(DigEngine::CanMachineWorkDepth(es.activeMachine, DepthLayer::SHALLOW));
}

TEST_CASE("the cutoff sits between a layer's background and its richest ground", "[pit]")
{
    ProspectingSystem ps(3, 10, 10, PitRM());
    for (int d = 0; d < 4; d++)
    {
        for (ResourceType t : {ResourceType::C, ResourceType::H2, ResourceType::Fe, ResourceType::Si})
        {
            const PitGrades g = PitLayerGrades(ps.GetGrid(), static_cast<DepthLayer>(d), t);
            REQUIRE(g.low <= g.median);
            REQUIRE(g.median <= g.high + 1e-6f);
            if (g.high <= 0.0f) continue;              // not in this ground at all
            REQUIRE(g.cutoff >= g.low);
            REQUIRE(g.cutoff <= g.high);
            // the richest ground is always ore, and reads as ore on a face
            REQUIRE(PitOreStrength(g.high, g) > 0.0f);
            REQUIRE(PitOreStrength(g.cutoff - 1e-3f, g) == 0.0f);
        }
    }
}

TEST_CASE("a grade is a share: never above 100%, however loose the estimate", "[pit]")
{
    // The estimate is the cell mean nudged by a per-spot offset, and nothing
    // bounds that to a fraction: ground that is mostly one element read 131%
    // C on the live page. Swept across cells and resources with nothing
    // known, where the estimate is loosest.
    DigSite fresh;
    EstimateEngine est;
    PitPlan p;
    p.x0 = 0; p.y0 = 0; p.x1 = 31; p.y1 = 31;
    p.benches = 4;
    float worst = 0.0f;
    for (int gy = 0; gy < 20; gy += 3)
    {
        for (int gx = 0; gx < 20; gx += 3)
        {
            ProspectingSystem ps(3, gx, gy, PitRM());
            for (const auto& [type, f] : ps.GetGrid().GetGroundTruth(16, 16, DepthLayer::SURFACE))
            {
                (void)f;
                PitSummary s = SummarisePit(p, ps.GetGrid(), fresh, est, type,
                                            [](int, int, DepthLayer) { return 0.0f; });
                worst = std::max(worst, s.grade);
                for (int b = 0; b < s.benches; b++) worst = std::max(worst, s.bench[b].grade);
                REQUIRE(s.grade <= 1.0f);
                REQUIRE(s.grade >= 0.0f);
                for (int b = 0; b < s.benches; b++) REQUIRE(s.bench[b].grade <= 1.0f);
            }
        }
    }
    INFO("worst grade " << worst);
    REQUIRE(worst > 0.0f);
}
