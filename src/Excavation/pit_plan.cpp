#include "pit_plan.h"
#include "estimate_engine.h"
#include "prospecting_grid.h"
#include "prospecting_constants.h"

#include <algorithm>
#include <vector>

OreClass OreClassOf(float confidence)
{
    if (confidence >= EXC_CLASS_MEASURED) return OreClass::MEASURED;
    if (confidence >= EXC_CLASS_INDICATED) return OreClass::INDICATED;
    return OreClass::INFERRED;
}

bool PitPlan::IsValid() const
{
    if (x0 < 0 || y0 < 0 || x1 >= PROSPECTING_GRID_SIZE || y1 >= PROSPECTING_GRID_SIZE) return false;
    if (x1 < x0 || y1 < y0) return false;
    return benches >= 1 && benches <= MaxBenchesFor(Width(), Height());
}

int PitPlan::MaxBenchesFor(int width, int height)
{
    const int side = std::min(width, height);
    if (side < 1) return 0;
    return std::min(EXC_PIT_BENCHES_MAX, (side + 1) / 2);
}

bool PitPlan::Bench(int b, int& bx0, int& by0, int& bx1, int& by1) const
{
    if (b < 0 || b >= benches) return false;
    bx0 = x0 + b;
    by0 = y0 + b;
    bx1 = x1 - b;
    by1 = y1 - b;
    return bx1 >= bx0 && by1 >= by0;
}

int PitPlan::BenchSpots(int b) const
{
    int bx0, by0, bx1, by1;
    if (!Bench(b, bx0, by0, bx1, by1)) return 0;
    return (bx1 - bx0 + 1) * (by1 - by0 + 1);
}

bool PitPlan::BenchSpot(int b, int k, int& x, int& y) const
{
    int bx0, by0, bx1, by1;
    if (!Bench(b, bx0, by0, bx1, by1)) return false;
    const int w = bx1 - bx0 + 1;
    if (k < 0 || k >= w * (by1 - by0 + 1)) return false;
    x = bx0 + k % w;
    y = by0 + k / w;
    return true;
}

bool PitPlan::Contains(int x, int y) const
{
    return x >= x0 && x <= x1 && y >= y0 && y <= y1;
}

bool PitPlan::Overlaps(const PitPlan& o) const
{
    return !(o.x0 > x1 || o.x1 < x0 || o.y0 > y1 || o.y1 < y0);
}

PitGrades PitLayerGrades(const ProspectingGrid& grid, DepthLayer depth, ResourceType target)
{
    PitGrades out;
    const int n = grid.GetGridSize();
    std::vector<float> g;
    g.reserve(static_cast<size_t>(n * n));
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++)
            g.push_back(grid.GetGroundTruthFraction(x, y, depth, target));
    if (g.empty()) return out;
    std::sort(g.begin(), g.end());
    const size_t last = g.size() - 1;
    out.median = g[g.size() / 2];
    out.low = g[static_cast<size_t>(static_cast<float>(last) * 0.05f)];
    out.high = g[static_cast<size_t>(static_cast<float>(last) * 0.95f)];
    if (out.high <= 0.0f)
    {
        out.cutoff = 0.0f;
        return out;
    }
    const bool uniform = (out.high - out.low) / out.high < EXC_PIT_MIN_SPREAD;
    out.cutoff = uniform ? out.low : out.low + (out.high - out.low) * EXC_PIT_ORE_SPLIT;
    return out;
}

float PitOreStrength(float grade, const PitGrades& g)
{
    if (g.high <= 0.0f || grade < g.cutoff) return 0.0f;
    const float span = g.high - g.cutoff;
    if (span <= 1e-6f) return 1.0f;
    return std::clamp(0.25f + 0.75f * (grade - g.cutoff) / span, 0.0f, 1.0f);
}

PitSummary SummarisePit(const PitPlan& plan, const ProspectingGrid& grid,
                        const DigSite& worked, const EstimateEngine& estimator,
                        ResourceType target, const PitConfidenceFn& confidence)
{
    PitSummary s;
    if (!plan.IsValid()) return s;
    s.benches = plan.benches;

    for (int b = 0; b < plan.benches; b++)
    {
        const DepthLayer depth = static_cast<DepthLayer>(b);
        const PitGrades grades = PitLayerGrades(grid, depth, target);
        const float median = grades.median;
        const float cutoff = grades.cutoff;
        PitBenchSummary& B = s.bench[b];

        const int spots = plan.BenchSpots(b);
        for (int k = 0; k < spots; k++)
        {
            int x, y;
            plan.BenchSpot(b, k, x, y);
            const float rock = worked.Remaining(x, y, depth) * EXC_SPOT_MASS_T;
            if (rock <= 0.0f) continue;

            const float conf = confidence ? std::clamp(confidence(x, y, depth), 0.0f, 1.0f) : 0.0f;
            const float truth = grid.GetGroundTruthFraction(x, y, depth, target);
            // Blurred toward the layer's median, not toward the spot: an
            // unsurveyed spot reads like ordinary ground (estimate_engine.h).
            const SpotEstimate est = estimator.EstimateAt(truth, median, conf,
                                                          grid.GetParentGridX(), grid.GetParentGridY(),
                                                          x, y, depth, target);
            // A SHARE, so at most all of it. The engine is unit-agnostic --
            // other callers hand it yields -- and its blind reading is the
            // mean pushed up by a per-spot offset, which on ground that is
            // mostly one element went past 1: the plan read "C 131%".
            const float shown = std::clamp(est.shown, 0.0f, 1.0f);
            B.rockT += rock;
            if (grades.high > 0.0f && shown >= cutoff)
            {
                B.oreT += rock;
                B.metalT += rock * shown;
                B.classT[static_cast<int>(OreClassOf(conf))] += rock;
            }
            else
            {
                B.wasteT += rock;
            }
        }
        B.grade = B.oreT > 0.0f ? B.metalT / B.oreT : 0.0f;

        s.rockT += B.rockT;
        s.oreT += B.oreT;
        s.wasteT += B.wasteT;
        s.metalT += B.metalT;
        for (int c = 0; c < static_cast<int>(OreClass::COUNT); c++) s.classT[c] += B.classT[c];
    }
    s.grade = s.oreT > 0.0f ? s.metalT / s.oreT : 0.0f;
    s.stripRatio = s.oreT > 0.0f ? s.wasteT / s.oreT : 0.0f;
    return s;
}

float PitBenchTop01(int bench)
{
    bench = std::clamp(bench, 0, 3);
    return LayerTopM(bench) / FULL_COLUMN_M;
}

float PitBenchFloor01(int bench)
{
    bench = std::clamp(bench, 0, 3);
    return LayerBottomM(bench) / FULL_COLUMN_M;
}
