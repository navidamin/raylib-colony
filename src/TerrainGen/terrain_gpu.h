#ifndef TERRAIN_GPU_H
#define TERRAIN_GPU_H

#include "raylib.h"
#include "terrain_synthesis.h"

// GPU terrain synthesis: the real-imagery amplification chain of
// terrain_synthesis.cpp run as fragment-shader passes, for the targets
// that have a GPU to spare -- which is every target except a software
// GL stack (WSL without /dev/dri, a headless CI box).
//
// The two paths are picked between once, by GetTerrainPath(): an
// override (COLONY_TERRAIN=cpu|gpu; in a browser, ?terrain=cpu|gpu),
// else a timed probe on every platform -- a software rasterizer takes
// hundreds of milliseconds for what a GPU does in a few, so the
// threshold is not delicate, and a browser's WebGL can be one.
// Everything that draws terrain asks TerrainChainOnGpu(), never the
// platform.

enum TerrainPath
{
    TERRAIN_PATH_CPU = 0,   // GenerateTerrainChain on worker threads
    TERRAIN_PATH_GPU = 1    // GenerateTerrainChainGPU on the main thread
};

// Needs a live GL context on the first call. Cached afterwards.
TerrainPath GetTerrainPath();

// True when this device's shaders can run the world-anchored regolith.
// False on GLSL ES 1.00 (WebGL1), where the CPU path must be used instead.
bool TerrainGpuCanSubFloor();

// GLSL 330 (desktop GL) or ES 3.00 (WebGL2): the dialects with uint,
// textureLod and textureSize. False on ES 1.00 (WebGL1). Asked of the
// context; needs one on the first call.
bool TerrainGpuGlsl3();
// The vertex shader a fragment shader in this context's dialect must be
// linked with -- a program's two stages share one version, so an ES 3.00
// fragment shader cannot use raylib's ES 1.00 one -- or nullptr for
// raylib's default. The fragment prefix to go with it:
// TerrainGpuFragmentPrefix() (#version, precision, in/out, TEX, FRAG_OUT,
// and GLSL3 defined where the dialect has it).
const char* TerrainGpuVertexShader();
const char* TerrainGpuFragmentPrefix();
const char* GetTerrainPathName();

// The chain resolution each path can afford: 512 on the CPU (the
// pyramid blur made 1024 cost 2.4 s per cell), 1024 on a desktop GPU,
// 512 on the web where the 9-cell cache would otherwise be 113 MB of
// phone memory.
int GetTerrainPathResolution();

// The GPU resolution for a WINDOW chain -- one picture drawn across the
// whole screen: the ladder's district and site levels, and the Colony view
// that shares the site's window. The screen's own width, so it is drawn
// 1:1 rather than stretched: 2048 at most, and no bigger than the probe's
// measured cost says can be built in 400 ms (a 38 ms probe: 1600; a
// 100 ms one: 1024). GetTerrainPathResolution() stays the size of the
// game's 100/25/5 chains, nine of which are cached at once. (At 512 the
// site level in a browser was drawn 3x magnified: visibly blurred.)
int TerrainGpuWindowRes(int screenWidth);

// The size to BUILD a supersampled window at (the SUPERSAMPLED district,
// relief.h): twice the size it is drawn, which TerrainGpuHalve then
// averages down. It is four times a plain window's work, so it is held to a
// longer budget (1000 ms at the probe's cost: a 38 ms probe builds 2560 for
// a 1280 screen) and to 3072 at most, where the chain's own targets already
// hold about 300 MB of video memory. Always even.
int TerrainGpuSupersampledWindowRes(int screenWidth);


// How long one CPU chain at `res` would take here, in milliseconds.
//
// Exists because "can this machine afford the site layer" and "which path
// builds it" drifted apart: on the web the shaders cannot run the regolith
// (GLSL ES 1.00), so the layer is always built on the CPU -- while the gate
// deciding whether to build it was reading a GPU measurement. The browser
// was being asked a 1523 px CPU chain on the strength of a 12 ms GPU probe.
//
// Measured once, at 256, the first time it is asked; scaled from there.
// The chain is superlinear in resolution -- more octaves fit under the
// data floor as pixels shrink, and the crater and clast populations grow
// with area -- so this scales by a measured exponent, not by res^2. From
// one browser's ?chainbench=1 on a software rasteriser:
//
//   256 px   620 ms      512 -> 256 ratio 5.72  (exponent 2.52)
//   512 px  3546 ms     1024 -> 512 ratio 6.35  (exponent 2.67)
//  1024 px 22532 ms
//
// Returns 0 when the mosaic is not loaded and there is nothing to measure.
double TerrainCpuChainMs(int res);

// The largest resolution whose CPU chain fits `budgetMs`, or 0 if even the
// floor (256) does not. Use it to SIZE the layer rather than to veto it:
// a smaller chain resampled up is worth far more than no chain at all.
int TerrainCpuChainResFor(double budgetMs);

// What one blocking CPU build may cost when a view arrives: a pause, not
// frames, and the result is cached after.
const double TERRAIN_CHAIN_BUDGET_MS = 1200.0;

// Who builds a chain: the GPU when the probe chose it AND this device's
// shaders can run the regolith, the CPU otherwise. On WebGL1 the shaders
// compile the regolith to a stub, so a GPU-built chain there is the vague
// picture with no craters in it.
//
// Every consumer asks this one question -- the game's terrain cache and
// lunar_map's layer alike -- so the cost model and the builder cannot
// disagree about who builds. They did on 2026-09-23, twice: lunar_map's
// site layer came up grey in the browser, and the game's site level,
// once the ladder was wired in, came up without its craters on any
// device with a real GPU.
bool TerrainChainOnGpu();

// One generated chain: PLANET (100 km), COLONY (25 km), SECT (5 km),
// each a res x res colour render target. Caller owns all three.
struct TerrainGpuChain
{
    RenderTexture2D color[TERRAIN_CHAIN_MAX_LEVELS] = {};
    int levels = TERRAIN_CHAIN_MAX_LEVELS;   // how many of them are real
};

// Same contract as GenerateTerrainChain, same registration between
// levels, same seed. Must be called on the main thread with a GL
// context; safe to call mid-frame, inside a camera or another render
// texture -- the GL state it disturbs is put back before returning.
// Returns false if the shaders failed to build (caller uses the CPU).
// spans == nullptr walks the game's own 100 / 25 / 5; anything else
// walks the ladder it is given, exactly as the CPU path does. The last
// real level is out->color[out->levels - 1].
bool GenerateTerrainChainGPU(double latDeg, double lonDeg, int res,
                             TerrainGpuChain* out,
                             const TerrainSiteDisturbance* site = nullptr,
                             const TerrainChainSpans* spans = nullptr);

void UnloadTerrainGpuChain(TerrainGpuChain* chain);

// Every level of a chain, averaged 2x2 down to half its size in place: a
// supersampled window built at TerrainGpuSupersampledWindowRes becomes the
// size it is drawn at, each pixel the mean of the four under it -- the
// anti-aliasing the supersample is for, which drawing the big one minified
// (four texels read of every sixteen) would not give. Main thread, GL
// state put back, like the rest of this file.
bool TerrainGpuHalve(TerrainGpuChain* chain);

// The one surface (relief.h GroundStyle::SURFACE): a window drawn from one
// model of the ground -- the measured relief, synthetic detail below it,
// one sun -- a function of place and scale only, so the site is the
// district's ground seen closer. One res x res level in out->color[0],
// north up, as a window chain's. spanKm is the window's width (it is
// square in km). False where it cannot run: no GPU path, WebGL1 (its
// hash needs uint), or the shader failed -- the caller draws the chain.
// usedRelief says whether the relief tiles covered it (else LOLA alone).
// scaleLatDeg: the latitude whose cosine widens it east-west -- its own
// by default (999); a piece of a bigger picture passes the picture's, so
// the pieces share one projection and meet edge to edge.
bool SurfaceWindowAvailable();
// The one surface draws the game's windows: asked for (relief.h
// GetGroundStyle, the default) and this GPU can run it. Decided once, on
// the first ask -- which needs the GL context -- and told to the relief
// tiles (SetSurfaceInUse), which are read for it. Everything that draws
// the surface asks this, not the style.
bool SurfaceGroundInUse();
bool GenerateSurfaceWindowGPU(double latDeg, double lonDeg, double spanKm, int res,
                              TerrainGpuChain* out, bool* usedRelief = nullptr,
                              double scaleLatDeg = 999.0);

// The chain's two unlit fields on the GPU -- the same contract as
// GenerateTerrainFields (terrain_synthesis.h), and the same fields, from
// the shader passes instead of the CPU. Needs a live GL context and the
// main thread, like the rest of this file. Returns false if the shaders
// are unavailable, in which case the caller uses the CPU function.
//
// The height comes back 16-bit and the albedo 8-bit, which is what
// survives the caller's high-pass; heightScaleM is filled in the same
// way the CPU fills it.
bool GenerateTerrainFieldsGPU(double latDeg, double lonDeg, int res,
                              double spanKm, TerrainChainFields* out,
                              const TerrainSiteDisturbance* site = nullptr,
                              double dataFloorKm = 0.0);

// Shaders and scratch targets. Call once at shutdown.
void UnloadTerrainGpu();

#endif // TERRAIN_GPU_H
