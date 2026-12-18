// terrain_probe: build one location's terrain chain both ways and put
// the results side by side.
//
// Prints which path GetTerrainPath() would pick here and why, times
// the GPU chain (with the read-back that makes the GPU actually finish)
// and the CPU chain, writes every level of both as PNG, and reports
// per-level luminance statistics with the mean absolute difference
// between the two -- the number to watch when the shader drifts from
// the synthesizer it mirrors. Needs a GL context, so it opens a hidden
// window; run it from the repo root so src/assets resolves.
//
//   terrain_probe [--lat L] [--lon L] [--res N] [--out DIR]
//                 [--site 0|1] [--path cpu|gpu|both]
//   terrain_probe --north [--lat L] [--lon L]
//
// --north builds the one surface's district window (GenerateSurfaceWindowGPU)
// and holds it against the mosaic, as drawn and upside down: it fails
// unless the picture is the right way up. On 2026-12-18 it was not --
// Triesnecker stood 18 km south of a cursor it is 42 km north of -- and
// every check passed, because none of them looked at where anything was.

#include "raylib.h"
#include "rlgl.h"
#include "terrain_synthesis.h"
#include "terrain_gpu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{

struct Stats { double mean, stdev; };

Stats Luminance(const Image& img)
{
    Image g = ImageCopy(img);
    ImageFormat(&g, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    const unsigned char* px = (const unsigned char*)g.data;
    size_t n = (size_t)g.width * g.height;
    double sum = 0.0, sq = 0.0;
    for (size_t i = 0; i < n; i++)
    {
        double l = (px[i * 4] + px[i * 4 + 1] + px[i * 4 + 2]) / (3.0 * 255.0);
        sum += l;
        sq += l * l;
    }
    UnloadImage(g);
    double mean = sum / n;
    return {mean, std::sqrt(std::max(0.0, sq / n - mean * mean))};
}

// Mean absolute luminance difference, both images resized to the
// smaller one so a 1024 GPU chain can be held against a 512 CPU one.
double MeanAbsDiff(const Image& a, const Image& b)
{
    int w = std::min(a.width, b.width);
    Image ra = ImageCopy(a), rb = ImageCopy(b);
    ImageFormat(&ra, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    ImageFormat(&rb, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    ImageResize(&ra, w, w);
    ImageResize(&rb, w, w);
    const unsigned char* pa = (const unsigned char*)ra.data;
    const unsigned char* pb = (const unsigned char*)rb.data;
    double acc = 0.0;
    size_t n = (size_t)w * w;
    for (size_t i = 0; i < n; i++)
    {
        double la = (pa[i * 4] + pa[i * 4 + 1] + pa[i * 4 + 2]) / 3.0;
        double lb = (pb[i * 4] + pb[i * 4 + 1] + pb[i * 4 + 2]) / 3.0;
        acc += std::fabs(la - lb);
    }
    UnloadImage(ra);
    UnloadImage(rb);
    return acc / n;
}

// Correlation of two equal-sized grey fields.
double Correlation(const std::vector<double>& a, const std::vector<double>& b)
{
    double ma = 0.0, mb = 0.0;
    for (size_t i = 0; i < a.size(); i++) { ma += a[i]; mb += b[i]; }
    ma /= a.size(); mb /= b.size();
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (size_t i = 0; i < a.size(); i++)
    {
        ab += (a[i] - ma) * (b[i] - mb);
        aa += (a[i] - ma) * (a[i] - ma);
        bb += (b[i] - mb) * (b[i] - mb);
    }
    return ab / std::sqrt(std::max(1e-12, aa * bb));
}

// The one surface's window against the mosaic over the same frame, both
// reduced to N x N cells of ~6 km so lighting and detail wash out and
// the landforms' albedo is what is compared. 0 = the right way up.
int NorthCheck(double lat, double lon)
{
    if (!SurfaceWindowAvailable())
    {
        std::printf("north: the one surface is unavailable here (needs the GPU path, GLSL 330)\n");
        return 1;
    }
    const double SPAN = 345.0;
    const int RES = 1024, N = 56;
    TerrainGpuChain chain;
    if (!GenerateSurfaceWindowGPU(lat, lon, SPAN, RES, &chain))
    {
        std::printf("north: GenerateSurfaceWindowGPU failed\n");
        return 1;
    }
    // Read back as the game draws it: row 0 at the top of the screen.
    Image img = LoadImageFromTexture(chain.color[0].texture);
    UnloadTerrainGpuChain(&chain);
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_GRAYSCALE);
    ImageResize(&img, N, N);
    std::vector<double> drawn((size_t)N * N), flipped((size_t)N * N), wacCells((size_t)N * N);
    const unsigned char* g = (const unsigned char*)img.data;
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++)
        {
            drawn[(size_t)y * N + x] = g[(size_t)y * N + x];
            flipped[(size_t)y * N + x] = g[(size_t)(N - 1 - y) * N + x];
        }
    UnloadImage(img);

    const unsigned char* wac = nullptr;
    int ww = 0, wh = 0;
    if (!TerrainWacGrey(&wac, &ww, &wh))
    {
        std::printf("north: no mosaic\n");
        return 1;
    }
    // The window's frame: SPAN north-south, widened by 1/cos(lat) east-west.
    double latSpan = SPAN / 30.32268;
    double lonSpan = latSpan / std::max(0.2, std::cos(lat * 3.14159265358979 / 180.0));
    const int SUB = 8;
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++)
        {
            double acc = 0.0;
            for (int sy = 0; sy < SUB; sy++)
                for (int sx = 0; sx < SUB; sx++)
                {
                    double la = lat + latSpan * 0.5 - (y + (sy + 0.5) / SUB) * latSpan / N;
                    double lo = lon - lonSpan * 0.5 + (x + (sx + 0.5) / SUB) * lonSpan / N;
                    int px = ((int)std::floor((lo + 180.0) / 360.0 * ww) % ww + ww) % ww;
                    int py = std::clamp((int)std::floor((90.0 - la) / 180.0 * wh), 0, wh - 1);
                    acc += wac[(size_t)py * ww + px];
                }
            wacCells[(size_t)y * N + x] = acc / (SUB * SUB);
        }
    double up = Correlation(drawn, wacCells), down = Correlation(flipped, wacCells);
    bool ok = up > down + 0.1 && up > 0.3;
    std::printf("north: %.3f, %.3f  one surface vs mosaic: as drawn %.2f, upside down %.2f  -> %s\n",
                lat, lon, up, down, ok ? "PASS, north is up" : "FAIL");
    return ok ? 0 : 1;
}

// One one-surface window, as the game would build it, to a PNG.
int SurfaceShot(double lat, double lon, double spanKm, int res, const std::string& out)
{
    if (!SurfaceWindowAvailable())
    {
        std::printf("surface: unavailable here (needs the GPU path, GLSL 330)\n");
        return 1;
    }
    TerrainGpuChain chain;
    double t0 = GetTime();
    bool relief = false;
    if (!GenerateSurfaceWindowGPU(lat, lon, spanKm, res, &chain, &relief))
    {
        std::printf("surface: GenerateSurfaceWindowGPU failed\n");
        return 1;
    }
    double ms = (GetTime() - t0) * 1000.0;
    Image img = LoadImageFromTexture(chain.color[0].texture);
    UnloadTerrainGpuChain(&chain);
    std::string path = TextFormat("%s/surface_%.0fkm.png", out.c_str(), spanKm);
    ExportImage(img, path.c_str());
    UnloadImage(img);
    std::printf("surface: %.3f, %.3f  %.1f km at %d px  %s  %.0f ms -> %s\n",
                lat, lon, spanKm, res, relief ? "real relief" : "LOLA only", ms, path.c_str());
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    double lat = TERRAIN_REFERENCE_LAT, lon = TERRAIN_REFERENCE_LON;
    int res = 0;
    std::string out = "build/terrain_probe";
    std::string path = "both";
    bool site = true;
    int subFloor = -1, crisp = -1;
    bool north = false;
    double surfaceKm = 0.0;
    for (int i = 1; i < argc; i++)
    {
        std::string a = argv[i];
        bool next = (i + 1 < argc);
        if (a == "--lat" && next) lat = std::atof(argv[++i]);
        else if (a == "--lon" && next) lon = std::atof(argv[++i]);
        else if (a == "--res" && next) res = std::atoi(argv[++i]);
        else if (a == "--out" && next) out = argv[++i];
        else if (a == "--path" && next) path = argv[++i];
        else if (a == "--site" && next) site = std::atoi(argv[++i]) != 0;
        else if (a == "--subfloor" && next) subFloor = std::atoi(argv[++i]);
        else if (a == "--crisp" && next) crisp = std::atoi(argv[++i]);
        else if (a == "--north") north = true;
        else if (a == "--surface" && next) surfaceKm = std::atof(argv[++i]);
        else
        {
            std::printf("usage: terrain_probe [--lat L] [--lon L] [--res N] "
                        "[--subfloor 0|1] [--crisp 0|1] "
                        "[--out DIR] [--site 0|1] [--path cpu|gpu|both] [--north] [--surface KM]\n");
            return (a == "--help" || a == "-h") ? 0 : 1;
        }
    }

    if (north || surfaceKm > 0.0)
    {
        // The one surface, on the GPU, whatever the machine would choose:
        // both are read once, before anything asks.
#if defined(_WIN32)
        _putenv_s("COLONY_GROUND", "surface");
        _putenv_s("COLONY_TERRAIN", "gpu");
#else
        setenv("COLONY_GROUND", "surface", 1);
        setenv("COLONY_TERRAIN", "gpu", 1);
#endif
    }

    SetTraceLogLevel(LOG_INFO);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(320, 240, "terrain_probe");
    // The surface reads the relief tiles only once it is known to draw.
    if ((north || surfaceKm > 0.0) && !SurfaceGroundInUse())
        std::printf("the one surface cannot run here (needs the GPU path and GLSL 3)\n");

    if (surfaceKm > 0.0)
    {
        int rc = SurfaceShot(lat, lon, surfaceKm, res > 0 ? res : 1024, out);
        UnloadTerrainGpu();
        CloseWindow();
        return rc;
    }
    if (north)
    {
        int rc = NorthCheck(lat, lon);
        UnloadTerrainGpu();
        CloseWindow();
        return rc;
    }

    TerrainSiteDisturbance dist;
    dist.enabled = site;
    const TerrainSiteDisturbance* sitePtr = site ? &dist : nullptr;

    std::printf("path here: %s\n", GetTerrainPathName());
    if (res <= 0) res = GetTerrainPathResolution();
    // The tuning the chain will run with. -1 leaves a lever at its default,
    // so the probe measures the shipped look unless it is told otherwise.
    // Start from what the GAME would do, not from a default-constructed
    // struct: TerrainTuning::subFloor is 0, the global switch is what says
    // otherwise, and a probe that quietly measures the un-shipped look is
    // worse than no probe.
    TerrainTuning tune;
    tune.subFloor = IsSubFloorEnabled() ? 1 : 0;
    // The GPU path has no tuning parameter -- it reads the global switch --
    // so --subfloor has to set both or the two paths are not comparable.
    if (subFloor >= 0) { tune.subFloor = subFloor; SetSubFloorEnabled(subFloor != 0); }
    if (crisp >= 0) tune.crisp = crisp;
    std::printf("location %.3f, %.3f  res %d  site %s  subFloor %d  crisp %d  out %s/\n",
                lat, lon, res, site ? "on" : "off", tune.subFloor, tune.crisp,
                out.c_str());

    // What the mosaic says about this ground, before anything is invented
    // on top of it. reliefAtFloor varies ~4.5x across the moon and is real
    // information; lumExponent is reported so the claim that it CANNOT be
    // used as a Hurst exponent stays checkable rather than remembered.
    // See GroundSpectrum in terrain_synthesis.h, and graveyard entry 9.
    {
        GroundSpectrum gs = MeasureGroundSpectrum(lat, lon, tune.subFloorKm);
        float rough = MeanRoughStatistic(lat, lon, 100.0, tune.subFloorKm);
        // 0.00568 is ROUGH_REFERENCE: Mare Imbrium, where subRough was
        // tuned. Everything else is read against it, so this line says how
        // much more or less sub-floor relief this ground gets than the
        // place the look was judged at.
        std::printf("ground: roughness %.5f = %.2fx Imbrium"
                    "   reliefAtFloor %.5f   lumExponent %.3f (never used)\n",
                    rough, rough / 0.00568f, gs.reliefAtFloor, gs.lumExponent);
    }

    Image gpu[3] = {}, cpu[3] = {};
    bool haveGpu = false, haveCpu = false;

    if (path == "gpu" || path == "both")
    {
        TerrainGpuChain chain;
        double t0 = GetTime();
        if (GenerateTerrainChainGPU(lat, lon, res, &chain, sitePtr))
        {
            double tSubmit = (GetTime() - t0) * 1000.0;
            for (int i = 0; i < 3; i++)
            {
                // The colour targets are in image orientation already.
                gpu[i] = LoadImageFromTexture(chain.color[i].texture);
            }
            double tDone = (GetTime() - t0) * 1000.0;
            std::printf("GPU chain: submitted in %.1f ms, finished (read back) in %.1f ms\n",
                        tSubmit, tDone);
            UnloadTerrainGpuChain(&chain);
            haveGpu = true;
        }
        else std::printf("GPU chain: unavailable\n");
    }
    if (path == "cpu" || path == "both")
    {
        double t0 = GetTime();
        GenerateTerrainChain(lat, lon, res, cpu, sitePtr, nullptr, &tune);
        std::printf("CPU chain: %.1f ms\n", (GetTime() - t0) * 1000.0);
        haveCpu = true;
    }

    const char* names[3] = {"planet_100km", "colony_25km", "sect_5km"};
    for (int i = 0; i < 3; i++)
    {
        if (haveGpu)
        {
            std::string f = out + "/gpu_" + names[i] + ".png";
            ExportImage(gpu[i], f.c_str());
            Stats s = Luminance(gpu[i]);
            std::printf("%-13s GPU  mean %.3f  std %.3f", names[i], s.mean, s.stdev);
            if (haveCpu) std::printf("   |diff| vs CPU %.1f / 255", MeanAbsDiff(gpu[i], cpu[i]));
            std::printf("\n");
        }
        if (haveCpu)
        {
            std::string f = out + "/cpu_" + names[i] + ".png";
            ExportImage(cpu[i], f.c_str());
            Stats s = Luminance(cpu[i]);
            std::printf("%-13s CPU  mean %.3f  std %.3f\n", names[i], s.mean, s.stdev);
        }
    }
    for (int i = 0; i < 3; i++)
    {
        if (haveGpu) UnloadImage(gpu[i]);
        if (haveCpu) UnloadImage(cpu[i]);
    }
    UnloadTerrainGpu();
    CloseWindow();
    return 0;
}
