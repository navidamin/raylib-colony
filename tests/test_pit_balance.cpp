#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include "test_helpers.h"
#include "unit.h"
#include "time_manager.h"
#include "excavation_system.h"
#include "excavation_constants.h"
#include "dig_engine.h"
#include "pit_plan.h"

#include <map>
#include <memory>

// How long a pit takes. A pit's time is its ground over the dig rate, and the
// two ends were tuned apart: the ground per spot-layer for a lattice a quarter
// as fine, the rate against "full pace" no unit reaches. Measured through the
// real unit, a first pit took 598 game days -- over three hours at x1 -- and a
// tier-3 fleet lost seven of its eight machines to wear nothing repaired.
// colony_pit_timing prints the whole stack; these pin the pieces.

static ResourceManager& BalanceRM()
{
    static ResourceManager rm = []
    {
        ResourceManager m(20, 100.0f);
        m.GenerateResourceMap(4242u);
        return m;
    }();
    return rm;
}

// A system cutting a pit with a machine and pace the test chose.
static void Cut(ExcavationSystem& es, int x0, int y0, int x1, int y1, AiLevel level)
{
    es.aiLevel = level;
    es.autoMachine = false;
    es.activeMachine = MachineId::SCOOP;
    es.pace = 1.0f;
    es.powerCap = 0.0f;

    PitPlan plan;
    plan.x0 = x0;
    plan.y0 = y0;
    plan.x1 = x1;
    plan.y1 = y1;
    plan.benches = 1;
    REQUIRE(es.SetPlan(plan));
    es.StartCut();
}

TEST_CASE("a cut charges no automation cost", "[pitbalance]")
{
    // The console says the automation costs output BETWEEN pits. Inside one
    // the player made the calls, so the level must not change what is dug.
    ProspectingSystem psA(3, 10, 10, BalanceRM());
    ProspectingSystem psB(3, 10, 10, BalanceRM());
    ExcavationSystem manual(3);
    ExcavationSystem basic(3);
    Cut(manual, 4, 4, 4, 4, AiLevel::OFF);
    Cut(basic, 4, 4, 4, 4, AiLevel::BASIC);

    const DigResult a = manual.Dig(psA, 1, 1.0f, 0.5f);
    const DigResult b = basic.Dig(psB, 1, 1.0f, 0.5f);
    REQUIRE(a.totalMass > 0.0f);
    REQUIRE_THAT(b.totalMass, Catch::Matchers::WithinRel(a.totalMass, 1e-5f));
}

TEST_CASE("a bench is cut whole: a spot does not slow as it empties", "[pitbalance]")
{
    ProspectingSystem ps(3, 10, 10, BalanceRM());
    ExcavationSystem es(3);
    Cut(es, 4, 4, 4, 4, AiLevel::OFF);

    const float dt = 0.1f;
    const float first = es.Dig(ps, 1, 1.0f, dt).depletionFraction;
    REQUIRE(first > 0.0f);

    // Dig on until less than a tenth of the spot is left -- deep in what the
    // taper used to slow to a fifth -- and compare a whole step there.
    float late = 0.0f;
    for (int k = 0; k < 10000; k++)
    {
        if (es.GetWorked().Remaining(4, 4, DepthLayer::SURFACE) < 0.1f) break;
        es.Dig(ps, 1, 1.0f, dt);
    }
    REQUIRE(es.GetWorked().Remaining(4, 4, DepthLayer::SURFACE) > first);
    late = es.Dig(ps, 1, 1.0f, dt).depletionFraction;
    REQUIRE_THAT(late, Catch::Matchers::WithinRel(first, 1e-4f));
}

TEST_CASE("a long tick moves on to the next spot instead of over-digging", "[pitbalance]")
{
    // A spot-layer holds tens of tonnes, so one long step -- a stalled frame,
    // a headless second, a tier-3 fleet -- can empty it with time to spare.
    // That time goes to the next spot; it is never charged to empty ground.
    ProspectingSystem ps(3, 10, 10, BalanceRM());
    ExcavationSystem es(3);
    Cut(es, 4, 4, 5, 5, AiLevel::OFF);   // 4 spots

    // What the scoop moves per second here, from a short probe on a copy.
    float perSec = 0.0f;
    {
        ProspectingSystem probePs(3, 10, 10, BalanceRM());
        ExcavationSystem probe(3);
        Cut(probe, 4, 4, 5, 5, AiLevel::OFF);
        perSec = probe.Dig(probePs, 1, 1.0f, 0.1f).depletionFraction * EXC_SPOT_MASS_T / 0.1f;
    }
    REQUIRE(perSec > 0.0f);

    // Two and a half spots' worth in one call: two spots emptied, the third
    // half dug, nothing made out of nothing.
    const float dt = 2.5f * EXC_SPOT_MASS_T / perSec;
    const DigResult r = es.Dig(ps, 1, 1.0f, dt);
    REQUIRE_THAT(r.depletionFraction, Catch::Matchers::WithinRel(2.5f, 1e-3f));

    float left = 0.0f;
    for (int y = 4; y <= 5; y++)
        for (int x = 4; x <= 5; x++)
        {
            const float l = es.GetWorked().Remaining(x, y, DepthLayer::SURFACE);
            REQUIRE(l >= 0.0f);
            left += l;
        }
    REQUIRE_THAT(left, Catch::Matchers::WithinRel(1.5f, 1e-3f));

    // Far more than the pit holds: the pit finishes, and only the pit is dug.
    const DigResult rest = es.Dig(ps, 1, 1.0f, 100.0f * dt);
    REQUIRE_THAT(rest.depletionFraction, Catch::Matchers::WithinRel(1.5f, 1e-3f));
    REQUIRE(es.GetCutState() == ExcavationSystem::CutState::DONE);
}

TEST_CASE("a pit starts at the player's pace, not the automation's", "[pitbalance]")
{
    // Between pits the automation sets the dial every tick. A plan begins
    // from the player's default; after that the dial stays where they put it.
    ProspectingSystem ps(3, 10, 10, BalanceRM());
    ExcavationSystem es(3);
    es.aiLevel = AiLevel::BASIC;
    es.Dig(ps, 1, 1.0f, 0.5f);               // the automation works the unit
    REQUIRE(es.pace < es.GetActiveMachine().paceCeiling);

    PitPlan plan;
    plan.x0 = plan.x1 = 4;
    plan.y0 = plan.y1 = 4;
    plan.benches = 1;
    REQUIRE(es.SetPlan(plan));
    REQUIRE(es.pace == DigEngine::FullPace());   // flat out, on any machine

    es.pace = 0.3f;                          // the player eases off
    REQUIRE(es.SetPlan(plan));               // and re-plans
    REQUIRE(es.pace == 0.3f);
}

TEST_CASE("a machine picked between pits stays picked, and digs", "[pitbalance]")
{
    // The automation chose the machine every tick, so a pick in the bay lit
    // for a frame and was gone. With AUTO off it now works the ground with
    // the player's machine -- and moves as much as it would have on AUTO
    // when the pick is the machine AUTO would have chosen anyway.
    ProspectingSystem psAuto(0, 10, 10, BalanceRM());
    ProspectingSystem psPick(0, 10, 10, BalanceRM());
    ExcavationSystem onAuto(0);
    ExcavationSystem picked(0);
    onAuto.aiLevel = AiLevel::BASIC;
    picked.aiLevel = AiLevel::BASIC;
    picked.activeMachine = MachineId::SCOOP;
    picked.autoMachine = false;

    float movedAuto = 0.0f, movedPick = 0.0f;
    for (int i = 0; i < 200; i++)
    {
        movedAuto += onAuto.Dig(psAuto, 1, 0.5f, 1.0f).totalMass;
        movedPick += picked.Dig(psPick, 1, 0.5f, 1.0f).totalMass;
    }
    REQUIRE(picked.activeMachine == MachineId::SCOOP);
    REQUIRE_FALSE(picked.autoMachine);
    REQUIRE(movedPick > 0.0f);
    REQUIRE_THAT(movedPick, Catch::Matchers::WithinRel(movedAuto, 0.01f));

    // At tier 3 a pick holds against an automation that would choose another.
    ProspectingSystem ps3(3, 10, 10, BalanceRM());
    ExcavationSystem t3(3);
    t3.aiLevel = AiLevel::BASIC;
    t3.activeMachine = MachineId::BUCKET_DRUM;
    t3.autoMachine = false;
    float moved3 = 0.0f;
    for (int i = 0; i < 40; i++) moved3 += t3.Dig(ps3, 8, 0.5f, 1.0f).totalMass;
    REQUIRE(t3.activeMachine == MachineId::BUCKET_DRUM);
    REQUIRE(moved3 > 0.0f);
}

TEST_CASE("wear is time in the shop", "[pitbalance]")
{
    // A fast machine eats itself faster, so it spends more of the day being
    // serviced -- never a dead machine, never a free one.
    const float wheel = DigEngine::Availability(MachineId::BUCKET_WHEEL, 1.8f);
    const float auger = DigEngine::Availability(MachineId::AUGER, 0.6f);
    REQUIRE(wheel > 0.0f);
    REQUIRE(auger <= 1.0f);
    REQUIRE(wheel < auger);

    // Easing off spares it; a directive driving it harder costs time.
    REQUIRE(DigEngine::Availability(MachineId::BUCKET_WHEEL, 0.9f) > wheel);
    REQUIRE(DigEngine::Availability(MachineId::BUCKET_WHEEL, 1.8f, 0.005f) < wheel);
}

TEST_CASE("the fleet comes from the tier", "[pitbalance]")
{
    for (int t = 0; t < 4; t++)
    {
        ExcavationSystem es(t);
        REQUIRE(es.MachineCount() == EXC_MACHINE_COUNT_PER_TIER[t]);
    }
}

namespace
{
    // A real extraction unit, run through its real Update().
    struct UnitRig
    {
        ResourceManager rm;
        TimeManager tm;
        std::map<ResourceType, float> storage;
        std::map<ResourceType, float> capacity;
        Vector2 position = {SECT_CORE_RADIUS * 2.0f * 5.0f, SECT_CORE_RADIUS * 2.0f * 5.0f};
        std::unique_ptr<Unit> unit;

        explicit UnitRig(int tier)
            : rm(PLANET_SIZE, SECT_CORE_RADIUS * 2.0f)
        {
            rm.GenerateResourceMap(20260813u);
            for (const auto& d : GetResourceDescriptors()) capacity[d.type] = 1e9f;
            storage[ResourceType::ENERGY] = 5000.0f;
            unit = std::make_unique<Unit>("Extraction", position, rm, tm, storage, capacity);
            const int pros = Find("PROSPECTING");
            const int exc = Find("EXCAVATION");
            unit->ActivateModule(pros);
            unit->ActivateModule(exc);
            unit->ActivateModule(Find("BENEFICIATION"));
            unit->Start();
            for (int t = 0; t < tier; t++)
            {
                unit->DebugUpgradeModuleTier(pros);
                unit->DebugUpgradeModuleTier(exc);
            }
        }

        int Find(const char* type) const
        {
            const auto& modules = unit->GetModules();
            for (size_t i = 0; i < modules.size(); i++)
            {
                if (modules[i].moduleType == type) return static_cast<int>(i);
            }
            return -1;
        }

        // One game day, a tick a second.
        void Day()
        {
            for (int k = 0; k < TICKS_PER_DAY; k++)
            {
                storage[ResourceType::ENERGY] = 5000.0f;
                unit->GetProspectingSystem()->gameTime += 1.0f;
                unit->Update(1.0f);
            }
        }
    };
}

TEST_CASE("upgrading the unit grows the fleet", "[pitbalance]")
{
    UnitRig rig(3);
    REQUIRE(rig.unit->GetExcavationSystem()->MachineCount() == 8);
}

TEST_CASE("a first pit takes game days, not years", "[pitbalance]")
{
    // A 4 x 4 pit, one bench, at tier 0 on unsurveyed ground: the slowest a
    // player can be, and where a first pit is dug. About nine game days --
    // three minutes at x1. It was 598.
    UnitRig rig(0);
    ExcavationSystem* es = rig.unit->GetExcavationSystem();
    PitPlan plan;
    plan.x0 = 14;
    plan.y0 = 14;
    plan.x1 = 17;
    plan.y1 = 17;
    plan.benches = 1;
    REQUIRE(es->SetPlan(plan));
    es->StartCut();

    int days = 0;
    while (days < 100 && es->GetCutState() == ExcavationSystem::CutState::CUTTING)
    {
        rig.Day();
        days++;
    }
    REQUIRE(es->GetCutState() == ExcavationSystem::CutState::DONE);
    REQUIRE(days >= 5);
    REQUIRE(days <= 20);
}

TEST_CASE("a tier-3 fleet is still eight machines days later", "[pitbalance]")
{
    // The unit kept its own list of excavators that wore out and were never
    // repaired. Each was charged the whole fleet's wear, so eight bucket
    // wheels flat out were all spent in under three game days and the unit
    // dug at one machine's rate from then on. Now wear is availability: the
    // rate four days in matches day one.
    UnitRig rig(3);
    ExcavationSystem* es = rig.unit->GetExcavationSystem();
    es->aiLevel = AiLevel::OFF;
    es->autoMachine = false;
    es->activeMachine = MachineId::BUCKET_WHEEL;
    es->pace = 1.0f;

    // The whole lattice, one bench: more ground than four days can cut.
    PitPlan plan;
    plan.x0 = 0;
    plan.y0 = 0;
    plan.x1 = DigSite::GRID - 1;
    plan.y1 = DigSite::GRID - 1;
    plan.benches = 1;
    REQUIRE(es->SetPlan(plan));
    es->StartCut();

    rig.Day();
    const float early = es->massPerSecTotal;
    for (int d = 0; d < 3; d++) rig.Day();
    REQUIRE(es->GetCutState() == ExcavationSystem::CutState::CUTTING);
    const float late = es->massPerSecTotal;

    REQUIRE(early > 0.0f);
    REQUIRE(late > 0.5f * early);
}
