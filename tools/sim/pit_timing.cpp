// How long a pit takes, through the real unit.
//
//   cmake --build build --target colony_pit_timing && ./build/src/colony_pit_timing
//   ./build/src/colony_pit_timing trace TIER [DAYS]     a pit, day by day
//   ./build/src/colony_pit_timing between TIER [DAYS]   no pit, at 60 fps
//
// A pit's time is its ground over the dig rate, and both ends belong to other
// code: the ground per spot to the excavation constants, the rate to every
// multiplier ProcessExtraction stacks on the engine (tier, operations, survey,
// directives, the automation's cost, the machine). Reasoning about either
// alone got the scale wrong by two orders of magnitude, so this runs a real
// Unit through its real Update() and times a typical pit at each tier.
//
// Per tier it prints:
//   - every factor on the dig rate, read off the live unit, and their product
//   - the pit, cut by AUTO from plan to DONE: days per bench, the machine
//     AUTO put on each, the mean rate, and the real time at x1 and x20
//   - each machine that tier can field, held on the same pit for five days:
//     its rate, so AUTO's pick can be judged against the others
//   - five days with no pit at the game's own step, one Update a frame: what
//     the automation moves between pits, and what a frame of it costs
//
// Unsurveyed ground throughout (the survey multiplier at its floor) -- the
// slowest a player can be, and where a first pit is dug.

#include "unit.h"
#include "resource_manager.h"
#include "time_manager.h"
#include "prospecting_system.h"
#include "excavation_system.h"
#include "excavation_constants.h"
#include "dig_engine.h"
#include "pit_plan.h"
#include "auto_pilot.h"
#include "game_constants.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <streambuf>
#include <string>

static const unsigned int SEED = 20260813u;
static const int MAX_DAYS = 4000;

class Quiet
{
public:
    Quiet() : saved(std::cout.rdbuf()) { std::cout.rdbuf(nullptr); }
    ~Quiet() { std::cout.rdbuf(saved); }
private:
    std::streambuf* saved;
};

static int FindModule(Unit& unit, const std::string& type)
{
    const auto& modules = unit.GetModules();
    for (size_t i = 0; i < modules.size(); i++)
    {
        if (modules[i].moduleType == type) return static_cast<int>(i);
    }
    return -1;
}

// A pit a player would plausibly draw at each tier: inside the tier's reach
// window, as deep as the tier allows, wide enough for that depth.
static PitPlan TypicalPit(int tier)
{
    static const int SIZE[4] = {4, 6, 10, 14};
    const int n = SIZE[tier];
    const int x0 = 16 - n / 2;
    PitPlan p;
    p.x0 = x0;
    p.y0 = x0;
    p.x1 = x0 + n - 1;
    p.y1 = x0 + n - 1;
    p.benches = tier + 1;
    return p;
}

struct World
{
    ResourceManager rm{PLANET_SIZE, SECT_CORE_RADIUS * 2.0f};
    TimeManager time;
    std::map<ResourceType, float> storage;
    std::map<ResourceType, float> capacity;
    std::unique_ptr<Unit> unit;
};

static std::unique_ptr<World> MakeWorld(int tier)
{
    auto w = std::make_unique<World>();
    Quiet quiet;
    w->rm.GenerateResourceMap(SEED);
    for (const auto& d : GetResourceDescriptors()) w->capacity[d.type] = 1e9f;
    w->storage[ResourceType::ENERGY] = 5000.0f;
    Vector2 position = {SECT_CORE_RADIUS * 2.0f * 5.0f, SECT_CORE_RADIUS * 2.0f * 5.0f};
    w->unit = std::make_unique<Unit>("Extraction", position, w->rm, w->time, w->storage, w->capacity);
    const int pros = FindModule(*w->unit, "PROSPECTING");
    const int exc = FindModule(*w->unit, "EXCAVATION");
    const int ben = FindModule(*w->unit, "BENEFICIATION");
    w->unit->ActivateModule(pros);
    w->unit->ActivateModule(exc);
    w->unit->ActivateModule(ben);
    w->unit->Start();
    for (int t = 0; t < tier; t++)
    {
        w->unit->DebugUpgradeModuleTier(pros);
        w->unit->DebugUpgradeModuleTier(exc);
    }
    return w;
}

static void RunTick(World& w)
{
    w.storage[ResourceType::ENERGY] = 5000.0f;
    w.unit->GetProspectingSystem()->gameTime += 1.0f;
    Quiet quiet;
    w.unit->Update(1.0f);
}

// One game day of real updates. Returns the mass dug.
static float RunDay(World& w)
{
    float dug = 0.0f;
    ExcavationSystem* es = w.unit->GetExcavationSystem();
    for (int tick = 0; tick < TICKS_PER_DAY; tick++)
    {
        w.storage[ResourceType::ENERGY] = 5000.0f;
        w.unit->GetProspectingSystem()->gameTime += 1.0f;
        {
            Quiet quiet;
            w.unit->Update(1.0f);
        }
        dug += es->GetLastResult().totalMass;
    }
    return dug;
}

static void TimeTier(int tier)
{
    const PitPlan plan = TypicalPit(tier);
    int spotLayers = 0;
    for (int b = 0; b < plan.benches; b++) spotLayers += plan.BenchSpots(b);

    auto w = MakeWorld(tier);
    ExcavationSystem* es = w->unit->GetExcavationSystem();
    es->aiLevel = AiLevel::BASIC;
    es->autoMachine = true;
    if (!es->SetPlan(plan))
    {
        printf("tier %d: plan refused: %s\n", tier, es->CheckPlan(plan));
        return;
    }
    es->StartCut();

    printf("\n--- tier %d: %d x %d, %d bench%s, %d spot-layers, %.0f t at %.0f t a spot-layer ---\n",
           tier, plan.Width(), plan.Height(), plan.benches, plan.benches == 1 ? "" : "es",
           spotLayers, spotLayers * EXC_SPOT_MASS_T, EXC_SPOT_MASS_T);

    // Every factor on the first tick of the cut, read off the live unit. What
    // the product does not explain is the per-spot taper.
    {
        RunTick(*w);
        const DigResult& r = es->GetLastResult();
        const auto& mod = w->unit->GetModules()[FindModule(*w->unit, "EXCAVATION")];
        static const float TIER_MULTS[] = {1.0f, 1.4f, 1.9f, 2.5f};
        const float survey = w->unit->GetProspectingSystem()->GetSurveyProgress();
        const float scan = SURVEY_UNSCANNED_EFFICIENCY + SURVEY_SCANNED_BONUS * survey;
        const float ops = w->unit->GetOperationsEfficiencyModifier();
        const int count = es->MachineCount();
        const float hard = EXC_DEPTH_HARDNESS[static_cast<int>(es->selectedDepth)];
        const float product = EXC_BASE_DIG_MASS * TICKS_PER_DAY * mod.efficiency *
                              TIER_MULTS[tier] * ops * scan * r.effectivePace * r.availability *
                              hard * count;
        const float moved = r.depletionFraction * EXC_SPOT_MASS_T * TICKS_PER_DAY;
        printf("  base %.0f t/day x module %.2f x tier %.2f x ops %.2f x survey %.2f"
               " x pace %.2f%s (%s) x out of the shop %.3f x hardness %.2f x %d machine%s"
               " = %.1f t/day; moved %.1f\n",
               EXC_BASE_DIG_MASS * TICKS_PER_DAY, mod.efficiency, TIER_MULTS[tier], ops, scan,
               r.effectivePace, r.throttledByPower ? " CAPPED" : "",
               DigEngine::GetMachine(es->activeMachine).displayName, r.availability, hard,
               count, count == 1 ? "" : "s", product, moved);
    }

    float dugTotal = 0.0f;
    int day = 0;
    int bench = -1;
    int benchStart = 0;
    float benchDug = 0.0f;
    const char* machine = "";
    while (day < MAX_DAYS && es->GetCutState() == ExcavationSystem::CutState::CUTTING)
    {
        if (es->GetCutBench() != bench)
        {
            if (bench >= 0)
                printf("  bench %d  %-13s %5d days  %8.1f t/day\n", bench + 1, machine,
                       day - benchStart, benchDug / std::max(1, day - benchStart));
            bench = es->GetCutBench();
            benchStart = day;
            benchDug = 0.0f;
        }
        const float d = RunDay(*w);
        machine = DigEngine::GetMachine(es->activeMachine).displayName;
        dugTotal += d;
        benchDug += d;
        day++;
    }
    if (bench >= 0)
        printf("  bench %d  %-13s %5d days  %8.1f t/day\n", bench + 1, machine,
               day - benchStart, benchDug / std::max(1, day - benchStart));
    const bool done = es->GetCutState() == ExcavationSystem::CutState::DONE;
    printf("  %s in %d game days (%.1f t/day)  =  %.1f min at x1, %.0f s at x20\n",
           done ? "DONE" : "NOT DONE", day, dugTotal / std::max(1, day),
           day * TICKS_PER_DAY / 60.0f, day * TICKS_PER_DAY / 20.0f);

    // Every machine this tier can field, on the same pit, for five days.
    printf("  machines, first 5 days on bench 1:\n");
    for (int m = 0; m < static_cast<int>(MachineId::COUNT); m++)
    {
        auto wm = MakeWorld(tier);
        ExcavationSystem* em = wm->unit->GetExcavationSystem();
        const MachineId id = static_cast<MachineId>(m);
        if (!em->IsMachineAvailable(id)) continue;
        em->aiLevel = AiLevel::BASIC;
        em->autoMachine = false;
        em->activeMachine = id;
        em->pace = DigEngine::GetMachine(id).paceCeiling;
        if (!em->SetPlan(plan)) continue;
        em->StartCut();
        float dug = 0.0f;
        for (int d = 0; d < 5; d++) dug += RunDay(*wm);
        printf("    %-13s pace %.2f  %8.1f t/day\n", DigEngine::GetMachine(id).displayName,
               em->pace, dug / 5.0f);
    }
}

// Day by day under AUTO: what was moved, by what, at what pace. For when a
// pit's average disagrees with the machine table.
static void TraceTier(int tier, int days)
{
    const PitPlan plan = TypicalPit(tier);
    auto w = MakeWorld(tier);
    ExcavationSystem* es = w->unit->GetExcavationSystem();
    es->SetPlan(plan);
    es->StartCut();
    printf("trace tier %d\n day  bench  spot   machine        pace   moved t  kept t  storeE\n", tier);
    for (int d = 0; d < days; d++)
    {
        float moved = 0.0f, kept = 0.0f, pace = 0.0f;
        std::map<std::string, int> used;
        for (int t = 0; t < TICKS_PER_DAY; t++)
        {
            RunTick(*w);
            const DigResult& r = es->GetLastResult();
            moved += r.depletionFraction * EXC_SPOT_MASS_T;
            kept += r.totalMass;
            pace += r.effectivePace / TICKS_PER_DAY;
            used[DigEngine::GetMachine(es->activeMachine).displayName]++;
        }
        std::string names;
        for (const auto& [n, c] : used) names += n.substr(0, 6) + ":" + std::to_string(c) + " ";
        printf(" %3d  %5d  %2d,%-2d  %-14s %.2f  %7.1f  %6.1f\n", d + 1, es->GetCutBench() + 1,
               es->selectedSpotX, es->selectedSpotY, names.c_str(), pace, moved, kept);
    }
}

// No pit: the automation works the unit, the way an unattended one runs, at
// the game's own step -- one Update a frame. Reports the rate, how much of the
// block it has worked out, and what a frame of it costs.
static void BetweenPits(int tier, int days)
{
    auto w = MakeWorld(tier);
    ExcavationSystem* es = w->unit->GetExcavationSystem();
    const float dt = 1.0f / 60.0f;
    const int frames = static_cast<int>(days * TICKS_PER_DAY / dt);
    float moved = 0.0f;
    const auto t0 = std::chrono::steady_clock::now();
    for (int f = 0; f < frames; f++)
    {
        w->storage[ResourceType::ENERGY] = 5000.0f;
        w->unit->GetProspectingSystem()->gameTime += dt;
        {
            Quiet quiet;
            w->unit->Update(dt);
        }
        moved += es->GetLastResult().depletionFraction * EXC_SPOT_MASS_T;
    }
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - t0).count();
    const DigSite& worked = es->GetWorked();
    int spent = 0;
    for (int d = 0; d < DigSite::DEPTHS; d++)
        for (int y = 0; y < DigSite::GRID; y++)
            for (int x = 0; x < DigSite::GRID; x++)
                if (worked.Remaining(x, y, static_cast<DepthLayer>(d)) <= EXC_AI_ABANDON_BELOW)
                    spent++;
    printf("  between pits, %d days at 60 fps: %.1f t/day moved, %d of %d spot-layers worked"
           " out (the automation's own measure), %.3f ms a frame\n", days, moved / days, spent,
           DigSite::GRID * DigSite::GRID * DigSite::DEPTHS, ms / frames);
}

int main(int argc, char** argv)
{
    if (argc > 2 && std::string(argv[1]) == "between")
    {
        BetweenPits(std::atoi(argv[2]), argc > 3 ? std::atoi(argv[3]) : 20);
        return 0;
    }
    if (argc > 2 && std::string(argv[1]) == "trace")
    {
        TraceTier(std::atoi(argv[2]), argc > 3 ? std::atoi(argv[3]) : 30);
        return 0;
    }
    printf("PIT TIMING -- seed %u, parent cell (5,5), unsurveyed, BASIC between pits\n", SEED);
    printf("1 game day = %d s at x1\n", TICKS_PER_DAY);
    for (int tier = 0; tier <= 3; tier++)
    {
        TimeTier(tier);
        BetweenPits(tier, 5);
    }
    return 0;
}
