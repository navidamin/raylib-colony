#include <cmath>
#include "excavation_system.h"
#include "excavation_constants.h"
#include "prospecting_system.h"

#include <algorithm>
#include <cstdio>

#include "dash_knowledge.h"

ExcavationSystem::ExcavationSystem(int tier)
    : tier(std::clamp(tier, 0, 3)),
      site(std::clamp(tier, 0, 3))
{
    // Default to the centre of the lattice, which is in reach at every tier
    // because the rings are centred and nest.
    int centre = PROSPECTING_GRID_SIZE / 2;
    selectedSpotX = centre;
    selectedSpotY = centre;
}

void ExcavationSystem::UpdatePlateLight(int hoveredLayer, int activeLayer, float dt)
{
    // Exponential approach, framerate-independent: the same wall-clock rise
    // whether the panel runs at 30 or 144. Lit: the plate under the pointer,
    // and the plate being worked -- the depth you are digging is live whether
    // or not you are pointing at it. Either may be -1.
    float k = 1.0f - std::exp(-std::max(dt, 0.0f) / PLATE_LIGHT_TAU_S);
    for (int L = 0; L < 4; L++)
    {
        float target = (L == hoveredLayer || L == activeLayer)
                     ? PLATE_LIGHT_FULL : PLATE_REST_LIGHT[L];
        plateLight[L] += (target - plateLight[L]) * k;
    }
}

void ExcavationSystem::SetTier(int newTier)
{
    tier = std::clamp(newTier, 0, 3);
    site.SetTier(tier);

    // A tier change only widens reach, so an existing selection stays valid.
    // Clamp anyway -- a future downgrade path would otherwise strand it.
    EnsureSelectionInReach();
}

int ExcavationSystem::GetTier() const
{
    return tier;
}

SiteView& ExcavationSystem::GetSite()
{
    return site;
}

const SiteView& ExcavationSystem::GetSite() const
{
    return site;
}

const EstimateEngine& ExcavationSystem::GetEstimator() const
{
    return estimator;
}

SpotEstimate ExcavationSystem::EstimateSelected(const ProspectingSystem& prospecting) const
{
    return estimator.Estimate(prospecting.GetGrid(), prospecting.GetTray(), site,
                              selectedSpotX, selectedSpotY,
                              selectedDepth, targetResource);
}


void ExcavationSystem::SelectBestReachableSpot(const ProspectingSystem& prospecting)
{
    const ProspectingGrid& grid = prospecting.GetGrid();

    // Weighted by what is LEFT, not by what was originally there. Without that
    // this keeps returning a spot that has already been dug out -- which had
    // the operation grinding away at dead ground and producing nothing, while
    // reporting itself as working the richest spot on the lattice.
    float bestScore = -1.0f;
    int bestX = -1;
    int bestY = -1;

    for (int y = 0; y < grid.GetGridSize(); y++)
    {
        for (int x = 0; x < grid.GetGridSize(); x++)
        {
            if (!site.IsInReach(x, y)) continue;

            float left = worked.Remaining(x, y, selectedDepth);
            if (left <= 0.0f) continue;

            float score = site.GetTargetYield(grid, x, y, selectedDepth,
                                              targetResource) * left;
            if (score > bestScore)
            {
                bestScore = score;
                bestX = x;
                bestY = y;
            }
        }
    }

    if (bestX >= 0)
    {
        selectedSpotX = bestX;
        selectedSpotY = bestY;
        return;
    }

    // This layer is worked out. Go deeper if anything can.
    int next = static_cast<int>(selectedDepth) + 1;
    if (next < 4 && site.CanWorkDepth(static_cast<DepthLayer>(next)))
    {
        selectedDepth = static_cast<DepthLayer>(next);
        SelectBestReachableSpot(prospecting);
    }
}

void ExcavationSystem::EnsureSelectionInReach()
{
    if (site.IsInReach(selectedSpotX, selectedSpotY)) return;

    int centre = PROSPECTING_GRID_SIZE / 2;
    selectedSpotX = centre;
    selectedSpotY = centre;
}

const DigSite& ExcavationSystem::GetWorked() const
{
    return worked;
}

const DigEngine& ExcavationSystem::GetDigger() const
{
    return digger;
}

const DigResult& ExcavationSystem::GetLastResult() const
{
    return lastResult;
}

bool ExcavationSystem::IsMachineAvailable(MachineId id) const
{
    return DigEngine::IsMachineAvailable(id, tier);
}

const Machine& ExcavationSystem::GetActiveMachine() const
{
    return DigEngine::GetMachine(activeMachine);
}

AiLevel ExcavationSystem::MaxAiLevel() const
{
    return AutoPilot::MaxLevelForTier(tier);
}

AutoDecision ExcavationSystem::PreviewAuto(const ProspectingSystem& prospecting) const
{
    return autoPilot.Decide(prospecting.GetGrid(), prospecting.GetTray(), site,
                            estimator, worked, aiLevel, tier,
                            targetResource, selectedDepth,
                            selectedSpotX, selectedSpotY);
}

void ExcavationSystem::SyncToGround(const ProspectingSystem& prospecting)
{
    EnsureTargetPresent(prospecting);

    if (aiLevel != AiLevel::OFF)
    {
        // The automation drives spot, depth and pace, and the machine while
        // the bay is on AUTO. A machine the player picked stays picked: the
        // automation works the ground with it, at its own attitude to pace
        // (BASIC's cautious share of the ceiling) applied to that machine's
        // ceiling. Overriding the pick every tick made the bay look broken --
        // a tap lit a machine for one frame and the card named another. The
        // power cap stays the player's -- it is a standing constraint on the
        // operation rather than part of running it.
        lastDecision = PreviewAuto(prospecting);
        if (lastDecision.valid)
        {
            selectedSpotX = lastDecision.spotX;
            selectedSpotY = lastDecision.spotY;
            selectedDepth = lastDecision.depth;
            if (autoMachine)
            {
                activeMachine = lastDecision.machine;
                pace = lastDecision.pace;
            }
            else
            {
                const float ceiling = DigEngine::GetMachine(lastDecision.machine).paceCeiling;
                const float share = ceiling > 0.0f ? lastDecision.pace / ceiling : 1.0f;
                pace = share * GetActiveMachine().paceCeiling;
            }
        }
        return;
    }

    lastDecision = AutoDecision();

    // Manual: the player picks the spot, but a worked-out one still advances,
    // so walking away never stalls the unit entirely.
    if (autoMachine)
    {
        SelectAutoMachine(prospecting);
    }
}

void ExcavationSystem::EnsureTargetPresent(const ProspectingSystem& prospecting)
{
    if (targetChosen) return;
    const ProspectingGrid& grid = prospecting.GetGrid();
    auto composition = grid.GetGroundTruth(selectedSpotX, selectedSpotY, selectedDepth);

    auto it = composition.find(targetResource);
    if (it != composition.end() && it->second > 0.02f) return;

    // Fall back to whatever this spot is mostly made of.
    ResourceType best = targetResource;
    float bestFraction = 0.0f;
    for (const auto& [type, fraction] : composition)
    {
        if (fraction > bestFraction)
        {
            bestFraction = fraction;
            best = type;
        }
    }
    targetResource = best;
}

void ExcavationSystem::SelectAutoMachine(const ProspectingSystem& prospecting)
{
    // Pick by what the ground and the survey actually call for, rather than by
    // a fixed "best machine per tier" list -- otherwise AUTO would make the
    // machine bay pointless at every tier.
    //
    // Well-surveyed ground rewards precision, because you know which spot you
    // want. Unsurveyed ground rewards reach and volume, because you do not --
    // covering ground beats aiming when you cannot aim.
    float confidence = site.GetConfidence(prospecting.GetGrid(), prospecting.GetTray(),
                                          selectedSpotX, selectedSpotY, selectedDepth);

    MachineId best = MachineId::SCOOP;
    float bestScore = -1.0f;

    for (int i = 0; i < EXC_MACHINE_TABLE_SIZE; i++)
    {
        MachineId id = static_cast<MachineId>(i);
        if (!IsMachineAvailable(id)) continue;
        if (!DigEngine::CanMachineWorkDepth(id, selectedDepth)) continue;

        const Machine& machine = DigEngine::GetMachine(id);

        // Aiming is worth what the survey is worth; volume always counts.
        float aimValue = (machine.precision + machine.selectivity) * confidence;
        float volumeValue = machine.paceCeiling * (1.0f - confidence * 0.5f);
        float score = aimValue + volumeValue - machine.wearRate * 0.15f;

        if (score > bestScore)
        {
            bestScore = score;
            best = id;
        }
    }

    activeMachine = best;
}

int ExcavationSystem::MachineCount() const
{
    return EXC_MACHINE_COUNT_PER_TIER[std::clamp(tier, 0, 3)];
}

DigResult ExcavationSystem::Dig(ProspectingSystem& prospecting,
                                int machineCount, float externalMultiplier,
                                float deltaTime)
{
    // THE PIT IS THE PLAYER'S. While one is planned or being cut the
    // automation keeps its hands off the spot, the depth, the machine (AUTO
    // picks per bench, in AdvanceCut) and the pace -- and the target stays
    // what the plan was read against, rather than flipping to whatever each
    // spot is mostly made of.
    const bool pitHeld = cutState == CutState::PLANNED || cutState == CutState::CUTTING ||
                         cutState == CutState::PAUSED;
    if (!pitHeld) SyncToGround(prospecting);

    // THE PIT. A plan that is waiting, or a cut that is paused, digs nothing:
    // the machine stands where it is. A cut in progress points the dig at
    // its own next spot -- and may pause itself (a machine that cannot reach
    // the bench) or finish, after which the unit digs as it did before.
    const bool cutting = (cutState == CutState::CUTTING) && AdvanceCut(prospecting);

    // BETWEEN PITS the automation works the unit, at its efficiency cost --
    // that is what keeps an unattended unit producing. MANUAL means the player
    // decides what is dug, and the only way the console offers to decide is a
    // pit, so with none the machine waits rather than digging a spot nobody
    // chose and the block cannot show.
    const bool waiting = !cutting && aiLevel == AiLevel::OFF;
    if (cutState == CutState::PLANNED || cutState == CutState::PAUSED || waiting)
    {
        lastResult = DigResult();
        lastResult.dtSeconds = std::max(0.0f, deltaTime);
        massPerSecTarget = 0.0f;
        massPerSecTotal = 0.0f;
        bitHeat += (0.0f - bitHeat) * std::clamp(std::max(0.0f, deltaTime) / 0.55f, 0.0f, 1.0f);
        return lastResult;
    }

    // Automation costs efficiency against a player making the same calls --
    // between pits. Inside a pit the player made them: the footprint, the
    // floor, what counts as ore. The console says the cost is "between pits",
    // and that is where it is charged.
    const float aiEfficiency = cutting ? 1.0f
        : AutoPilot::EfficiencyFor(aiLevel == AiLevel::OFF ? AiLevel::OFF
                                                           : std::min(aiLevel, MaxAiLevel()));

    DigOptions options;
    options.wholeFace = cutting;
    options.extraWearPerSec = extraWearPerSec;

    // A spot-layer holds tens of tonnes, so a long tick -- a stalled frame, a
    // headless step of a whole second, a tier-3 fleet -- can empty one with
    // time to spare. The spare time goes to the next spot rather than being
    // charged against a spot that is already gone: the dig is cut back to
    // what was left, and the rest of the interval carries on.
    DigResult total;
    total.dtSeconds = std::max(0.0f, deltaTime);
    float dtLeft = total.dtSeconds;
    for (int step = 0; step < EXC_MAX_SPOTS_PER_DIG; step++)
    {
        if (step > 0)
        {
            if (cutting)
            {
                if (cutState != CutState::CUTTING || !AdvanceCut(prospecting)) break;
            }
            else
            {
                MoveToNextSpot(prospecting);
                if (worked.IsExhausted(selectedSpotX, selectedSpotY, selectedDepth)) break;
            }
        }

        // A machine that cannot reach this depth digs nothing at all, which
        // would silently stall an unattended unit. Fall back to the deepest
        // layer the active machine can actually work.
        if (!DigEngine::CanMachineWorkDepth(activeMachine, selectedDepth))
        {
            int deepest = DigEngine::GetMachine(activeMachine).maxDepthLayers - 1;
            selectedDepth = static_cast<DepthLayer>(std::clamp(deepest, 0, 3));
        }

        const float left = worked.Remaining(selectedSpotX, selectedSpotY, selectedDepth);
        DigResult r = digger.Dig(prospecting.GetGrid(), site, worked,
                                 selectedSpotX, selectedSpotY, selectedDepth,
                                 targetResource, activeMachine, machineCount,
                                 pace, powerCap, externalMultiplier * aiEfficiency,
                                 dtLeft, options);

        // The share of the interval this spot actually took.
        float used = 1.0f;
        if (r.depletionFraction > left && r.depletionFraction > 0.0f)
        {
            used = left / r.depletionFraction;
            for (auto& [type, mass] : r.yield) mass *= used;
            r.totalMass *= used;
            r.targetMass *= used;
            r.depletionFraction = left;
            r.spotExhausted = true;
        }

        worked.Take(selectedSpotX, selectedSpotY, selectedDepth, r.depletionFraction);

        // Tell prospecting what was dug. A dug layer is observed directly, so
        // the spot stops being a guess -- and it reads differently from a
        // surveyed one, because it also says how much has been taken out.
        if (r.depletionFraction > 0.0f)
        {
            prospecting.GetGrid().RecordExcavation(selectedSpotX, selectedSpotY,
                                                   selectedDepth, r.depletionFraction);
        }

        for (const auto& [type, mass] : r.yield) total.yield[type] += mass;
        total.totalMass += r.totalMass;
        total.targetMass += r.targetMass;
        total.depletionFraction += r.depletionFraction;
        total.powerDraw = r.powerDraw;
        total.availability = r.availability;
        total.throttledByPower = r.throttledByPower;
        total.effectivePace = r.effectivePace;
        total.spotExhausted = r.spotExhausted;

        dtLeft -= dtLeft * used;
        if (used >= 1.0f || dtLeft <= 0.0f) break;
    }
    lastResult = total;

    // The reported rate. Mass is a quantity over dtSeconds, so the division
    // is exact -- and it is done HERE, next to the dig that produced it,
    // rather than at draw time where the interval could only be assumed.
    {
        float dt = std::max(0.0f, lastResult.dtSeconds);
        if (dt > 0.0f)
        {
            float instTarget = lastResult.targetMass / dt;
            float instTotal = lastResult.totalMass / dt;

            if (!rateSeeded)
            {
                // First sample lands whole. A preview renders one dig and two
                // frames; easing in from zero would show a figure that is
                // merely young, and be read as a figure that is wrong.
                massPerSecTarget = instTarget;
                massPerSecTotal = instTotal;
                rateSeeded = true;
            }
            else
            {
                float k = std::clamp(dt / EXC_RATE_SMOOTH_TAU_S, 0.0f, 1.0f);
                massPerSecTarget += (instTarget - massPerSecTarget) * k;
                massPerSecTotal += (instTotal - massPerSecTotal) * k;
            }
        }
    }

    // The bit runs hot in proportion to the work: pace against the rock's
    // hardness. Same easing law as the plate light, on the tick's own clock.
    {
        int dIdx = std::clamp(static_cast<int>(selectedDepth), 0, 3);
        float target = std::clamp(std::max(0.0f, lastResult.effectivePace) *
                                  (0.20f + LAYER_HARDNESS[dIdx] * 0.55f) * 0.62f,
                                  0.0f, 1.0f);
        bitHeat += (target - bitHeat) *
                   std::clamp(std::max(0.0f, deltaTime) / 0.55f, 0.0f, 1.0f);
    }

    // When a spot runs dry, move on rather than stalling. The player can always
    // override; this only stops an unattended unit producing nothing forever.
    // A cut moves itself on, on the next tick.
    if (!cutting && worked.IsExhausted(selectedSpotX, selectedSpotY, selectedDepth))
    {
        MoveToNextSpot(prospecting);
    }

    return lastResult;
}

void ExcavationSystem::MoveToNextSpot(const ProspectingSystem& prospecting)
{
    const ProspectingGrid& grid = prospecting.GetGrid();

    // Best remaining spot this tier can reach, by KNOWN value -- what the
    // player has been told, not the truth. Digging blind should stay blind.
    float bestScore = -1.0f;
    int bestX = -1;
    int bestY = -1;

    const float cellMean = site.GetCellMeanYield(grid, selectedDepth, targetResource);

    for (int y = 0; y < grid.GetGridSize(); y++)
    {
        for (int x = 0; x < grid.GetGridSize(); x++)
        {
            if (!site.IsInReach(x, y)) continue;
            if (worked.IsExhausted(x, y, selectedDepth)) continue;

            SpotEstimate estimate = estimator.Estimate(grid, prospecting.GetTray(),
                                                       site, x, y, selectedDepth,
                                                       targetResource, cellMean);
            float score = estimate.shown * worked.Remaining(x, y, selectedDepth);
            if (score > bestScore)
            {
                bestScore = score;
                bestX = x;
                bestY = y;
            }
        }
    }

    if (bestX >= 0)
    {
        selectedSpotX = bestX;
        selectedSpotY = bestY;
        return;
    }

    // This whole layer is worked out -- go deeper if anything can.
    int next = static_cast<int>(selectedDepth) + 1;
    if (next < 4 && site.CanWorkDepth(static_cast<DepthLayer>(next)))
    {
        selectedDepth = static_cast<DepthLayer>(next);
        MoveToNextSpot(prospecting);
    }
}

// ---- The pit ------------------------------------------------------------

void ExcavationSystem::SayCut(const char* text)
{
    std::snprintf(cutMessage, sizeof(cutMessage), "%s", text);
    cutMessageSerial++;
}

int ExcavationSystem::MaxBenches() const
{
    const int t = std::clamp(tier, 0, 3);
    return std::min(EXC_PIT_BENCHES_MAX, EXC_MAX_DEPTH_PER_TIER[t]);
}

const char* ExcavationSystem::CheckPlan(const PitPlan& candidate) const
{
    if (cutState == CutState::CUTTING) return "A pit is being cut";
    if (!candidate.IsValid()) return "Too small for that depth";
    if (candidate.benches > MaxBenches()) return "Deeper than this tier can dig";
    for (int y = candidate.y0; y <= candidate.y1; y++)
        for (int x = candidate.x0; x <= candidate.x1; x++)
            if (!site.IsInReach(x, y)) return "Outside this tier's reach";
    for (const PitPlan& old : pits)
        if (old.Overlaps(candidate)) return "Over a pit already dug";
    return nullptr;
}

bool ExcavationSystem::SetPlan(const PitPlan& candidate)
{
    if (CheckPlan(candidate)) return false;

    // Between pits the automation owns the pace dial -- SyncToGround sets it
    // every tick, BASIC to a cautious 0.6 of the ceiling -- so what the dial
    // reads when a pit is first planned is the automation's choice, not the
    // player's. The pit is the player's: it starts flat out, on whatever
    // machine AUTO puts on each bench, and the dial is theirs from here
    // (re-planning keeps whatever they set). Carrying BASIC's pace in made
    // every pit 40% slower than its plan without the player having chosen it.
    const bool fresh = cutState == CutState::NONE || cutState == CutState::DONE;
    if (fresh && aiLevel != AiLevel::OFF) pace = DigEngine::FullPace();

    plan = candidate;
    cutBench = 0;
    cutState = CutState::PLANNED;
    return true;
}

void ExcavationSystem::StartCut()
{
    if (cutState == CutState::PLANNED || cutState == CutState::PAUSED)
    {
        cutState = CutState::CUTTING;
        char msg[96];
        std::snprintf(msg, sizeof(msg), "Cutting bench %d of %d.", cutBench + 1, plan.benches);
        SayCut(msg);
    }
}

void ExcavationSystem::PauseCut()
{
    if (cutState == CutState::CUTTING) cutState = CutState::PAUSED;
}

void ExcavationSystem::ClearPlan()
{
    // A pit already started stays in the ground: what was taken out is gone.
    if (cutState == CutState::PAUSED || cutState == CutState::CUTTING)
    {
        bool started = false;
        for (int b = 0; b < plan.benches && !started; b++) started = BenchProgress(b) > 0.0f;
        if (started)
        {
            // Keep it as dug so far: the benches it reached.
            PitPlan kept = plan;
            kept.benches = std::max(1, cutBench + (BenchProgress(cutBench) > 0.0f ? 1 : 0));
            pits.push_back(kept);
        }
    }
    plan = PitPlan();
    cutBench = 0;
    cutState = CutState::NONE;
}

float ExcavationSystem::BenchProgress(int bench) const
{
    const int spots = plan.BenchSpots(bench);
    if (spots <= 0) return 0.0f;
    const DepthLayer depth = static_cast<DepthLayer>(std::clamp(bench, 0, 3));
    float taken = 0.0f;
    for (int k = 0; k < spots; k++)
    {
        int x, y;
        plan.BenchSpot(bench, k, x, y);
        taken += 1.0f - worked.Remaining(x, y, depth);
    }
    return taken / static_cast<float>(spots);
}

bool ExcavationSystem::AdvanceCut(const ProspectingSystem& prospecting)
{
    while (cutBench < plan.benches)
    {
        const DepthLayer depth = static_cast<DepthLayer>(cutBench);
        const int spots = plan.BenchSpots(cutBench);
        for (int k = 0; k < spots; k++)
        {
            int x, y;
            plan.BenchSpot(cutBench, k, x, y);
            if (worked.IsExhausted(x, y, depth)) continue;

            selectedSpotX = x;
            selectedSpotY = y;
            selectedDepth = depth;

            // The machine has to reach the bench. AUTO picks the one the
            // ground calls for at this depth; a machine the player chose is
            // the player's call, so a cut it cannot reach stops and says why.
            if (autoMachine) SelectAutoMachine(prospecting);
            if (!DigEngine::CanMachineWorkDepth(activeMachine, depth))
            {
                bool swapped = false;
                if (autoMachine)
                {
                    for (int m = 0; m < static_cast<int>(MachineId::COUNT) && !swapped; m++)
                    {
                        const MachineId id = static_cast<MachineId>(m);
                        if (IsMachineAvailable(id) && DigEngine::CanMachineWorkDepth(id, depth))
                        {
                            activeMachine = id;
                            swapped = true;
                        }
                    }
                }
                if (!swapped)
                {
                    char msg[96];
                    std::snprintf(msg, sizeof(msg), "The %s cannot reach bench %d. Cut paused.",
                                  DigEngine::GetMachine(activeMachine).displayName, cutBench + 1);
                    SayCut(msg);
                    cutState = CutState::PAUSED;
                    return false;
                }
            }
            return true;
        }

        // This bench is out: the next one down.
        cutBench++;
        char msg[96];
        if (cutBench < plan.benches)
        {
            std::snprintf(msg, sizeof(msg), "Bench %d done. Cutting bench %d.", cutBench, cutBench + 1);
            SayCut(msg);
        }
    }

    pits.push_back(plan);
    cutState = CutState::DONE;
    SayCut("Pit finished. Plan the next one.");
    return false;
}

PitSummary ExcavationSystem::Summarise(const PitPlan& candidate, const ProspectingSystem& prospecting) const
{
    return Summarise(candidate, prospecting, targetResource);
}

PitSummary ExcavationSystem::Summarise(const PitPlan& candidate, const ProspectingSystem& prospecting,
                                       ResourceType target) const
{
    const DashKnowledge& know = prospecting.Survey().Knowledge();
    const int n = prospecting.GetGrid().GetGridSize();
    // The knowledge model's reading at the spot's middle and the layer's
    // middle: the same confidence the console fogs the block with.
    PitConfidenceFn conf = [&know, n](int x, int y, DepthLayer depth)
    {
        const int d = static_cast<int>(depth);
        const float i = (static_cast<float>(x) + 0.5f) / static_cast<float>(n) * static_cast<float>(DK_LATTICE);
        const float j = (static_cast<float>(y) + 0.5f) / static_cast<float>(n) * static_cast<float>(DK_LATTICE);
        const float m = 0.5f * (LayerTopM(d) + LayerBottomM(d));
        return DashKnow_Confidence(DashKnow_KnowAt(&know, i, j, m));
    };
    return SummarisePit(candidate, prospecting.GetGrid(), worked, estimator, target, conf);
}
