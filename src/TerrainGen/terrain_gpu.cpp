// GPU terrain synthesis. See terrain_gpu.h for the contract and
// terrain_synthesis.cpp for the chain this reproduces.
//
// Why a second implementation: the CPU chain costs ~0.5 s per cell even
// after the pyramid blur, and the browser build has no worker threads
// to hide that behind, so every cell crossing there froze the page. A
// GPU does the same work in milliseconds, and every target has one --
// phone, browser, desktop -- except a software GL stack, which
// GetTerrainPath() detects and leaves on the CPU.
//
// Fidelity: the same stages in the same order (crop, unsharp, adaptive
// contrast, relief blur, grain, undulation, boulders, site disturbance,
// hillshade, cast shadows, speckle, S-curve, tone ramp), driven by the
// same location seed, so a cell always looks the same. What differs is
// the noise itself: the CPU draws lattices from a xorshift stream, the
// shader hashes lattice coordinates. Each octave is scaled to the CPU's
// measured per-octave deviation (0.135 for its blurred bilinear lattice
// against 0.214 for smoothstep interpolation), so the ground carries
// the same texture statistics without being the same pixels.
//
// Storage: no float textures anywhere, because WebGL1 has none. The
// chain is FUSED -- the height field is never written out. The shading
// pass evaluates height procedurally at the pixel, at its four
// neighbours for the hillshade gradient, and along the sun line for the
// shadow march. Only 8-bit luminance lives between passes, plus the WAC
// crop and one 1x1 texture of site means, both packed 16-bit into two
// 8-bit channels.
//
// Orientation: raylib render targets come out upside down relative to
// images (GL's origin is bottom-left). Every pass here draws a full
// quad and samples its inputs through rtuv(), which flips v, so the
// content stays screen-aligned from pass to pass; the final ramp pass
// samples unflipped, which lands the colour texture in image
// orientation -- exactly what DrawTexturePro expects, so the render
// manager draws CPU and GPU chains the same way.

#include "terrain_gpu.h"
#include "relief.h"
#include "lola_dem.h"
#include "lunar_dem_shared.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>

#if defined(PLATFORM_WEB) || defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

namespace
{

// ---------------------------------------------------------------------------
// Shaders
// ---------------------------------------------------------------------------

// Three dialects, one body. The prefix supplies version, precision and
// the in/out spelling; the body is written against TEX() and OUT.
const char* PREFIX_330 =
    "#version 330\n"
    "in vec2 fragTexCoord;\n"
    "out vec4 finalColor;\n"
    "#define TEX(s, uv) texture(s, uv)\n"
    "#define OUT finalColor\n"
    // detail_noise.h's hash is a 32-bit integer chain. GLSL ES 1.00 has no
    // uint, so only this profile can reproduce it exactly.
    "#define DHASH_UINT 1\n";

const char* PREFIX_100 =
    "#version 100\n"
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "precision highp int;\n"
    "#else\n"
    "precision mediump float;\n"
    "precision mediump int;\n"
    "#endif\n"
    "varying vec2 fragTexCoord;\n"
    "#define TEX(s, uv) texture2D(s, uv)\n"
    "#define OUT gl_FragColor\n";

// WebGL2. GLSL ES 3.00 has uint, bitwise operators and a 32-bit highp int,
// so -- unlike ES 1.00 -- it runs the regolith's integer hash exactly as
// the desktop does, and the browser no longer has to build the ground on
// its one CPU thread at a size small enough to finish.
const char* PREFIX_300ES =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp int;\n"
    "in vec2 fragTexCoord;\n"
    "out vec4 finalColor;\n"
    "#define TEX(s, uv) texture(s, uv)\n"
    "#define OUT finalColor\n"
    "#define DHASH_UINT 1\n";

// A program's two stages must be the same GLSL version, and raylib's
// default vertex shader on the web is ES 1.00 -- so the ES 3.00 fragment
// shaders bring their own, with raylib's attribute and uniform names.
const char* VS_300ES =
    "#version 300 es\n"
    "in vec3 vertexPosition;\n"
    "in vec2 vertexTexCoord;\n"
    "in vec4 vertexColor;\n"
    "out vec2 fragTexCoord;\n"
    "out vec4 fragColor;\n"
    "uniform mat4 mvp;\n"
    "void main()\n"
    "{\n"
    "    fragTexCoord = vertexTexCoord;\n"
    "    fragColor = vertexColor;\n"
    "    gl_Position = mvp*vec4(vertexPosition, 1.0);\n"
    "}\n";

// Shared by every pass: the target size and the flipped sampler.
const char* COMMON = R"GLSL(
uniform float uRes;
vec2 rtuv(vec2 pix) { return vec2(pix.x / uRes, 1.0 - pix.y / uRes); }
)GLSL";

// Hash noise standing in for the CPU's seeded lattices.
const char* NOISE = R"GLSL(
float hash21(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
// One octave of value noise on a lattice of s pixels. 0.63 brings a
// smoothstep lattice's deviation (0.214) down to the CPU's blurred
// bilinear one (0.135).
float vnoise(vec2 p, float s, vec2 seed)
{
    vec2 q = p / s;
    vec2 i = floor(q);
    vec2 f = q - i;
    vec2 u = f * f * (3.0 - 2.0 * f);
    // The lattice is global now, so i runs to hundreds of thousands and
    // hash21 loses its spread long before that. Wrap it. 4096 cells is
    // 356 km at the finest lattice and 78,000 km at the coarsest --
    // wider than any window at either end, so nothing repeats on screen.
    vec2 w = mod(i + seed, 4096.0);
    float a = hash21(w);
    float b = hash21(mod(i + vec2(1.0, 0.0) + seed, 4096.0));
    float c = hash21(mod(i + vec2(0.0, 1.0) + seed, 4096.0));
    float d = hash21(mod(i + vec2(1.0, 1.0) + seed, 4096.0));
    float v = mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
    return 0.5 + (v - 0.5) * 0.63;
}
float fbm(vec2 p, float base, float pers, int oct, vec2 seed)
{
    float amp = 1.0;
    float norm = 0.0;
    float s = base;
    float acc = 0.0;
    for (int o = 0; o < 5; o++)
    {
        if (o >= oct) break;
        acc += amp * vnoise(p, s, seed + vec2(float(o) * 17.0, float(o) * 31.0));
        norm += amp;
        amp *= pers;
        s = max(2.0, floor(s * 0.5));
    }
    return acc / norm;
}
// Zero-mean, unit-deviation regolith grain: the CPU's GrainNoise, with
// its two per-field normalisations replaced by the measured constants
// (fbm 0.06, white 0.2887, mix 0.93).
// The CPU's per-pixel component is white noise blurred at sigma 0.5,
// and its hillshade blurs the height by another 0.6 before taking
// gradients -- about 0.8 px of smoothing in all. The hillshade reads
// the grain's GRADIENT, so unblurred white noise would shade nearly
// twice as hard for the same deviation. A 2 px value-noise lattice has
// that smoothed spectrum at four hashes; 0.135 is one octave's
// deviation, so the result has unit deviation like the CPU's.
float fineNoise(vec2 p, vec2 seed)
{
    return (vnoise(p, 2.0, seed * 0.37 + vec2(3.1, 7.7)) - 0.5) / 0.135;
}
float grain(vec2 p, vec2 seed)
{
    float g = (fbm(p, 64.0, 0.8, 5, seed) - 0.5) / 0.06;
    return (0.55 * g + 0.75 * fineNoise(p, seed)) / 0.93;
}
)GLSL";

// Level 0 macro: the packed 16-bit WAC crop, upsampled bilinearly on
// pixel centres exactly as ResizeBilinear does.
const char* FS_MACRO = R"GLSL(
uniform sampler2D uCrop;
uniform vec2 uCropSize;
// The window inside the block: top-left texel and texel span. Sampling
// by position rather than stretching the block is what keeps the
// imagery a pure function of ground -- see TerrainMacroCrop.
uniform vec4 uCropWin;
float texel(vec2 t)
{
    vec4 c = TEX(uCrop, (t + 0.5) / uCropSize);
    return (floor(c.r * 255.0 + 0.5) * 256.0 + floor(c.g * 255.0 + 0.5)) / 65535.0;
}
void main()
{
    vec2 pix = fragTexCoord * uRes;
    vec2 f = uCropWin.xy + pix * uCropWin.zw / uRes;
    vec2 i0 = clamp(floor(f), vec2(0.0), uCropSize - 1.0);
    vec2 i1 = min(i0 + 1.0, uCropSize - 1.0);
    vec2 t = clamp(f - i0, 0.0, 1.0);
    float top = mix(texel(vec2(i0.x, i0.y)), texel(vec2(i1.x, i0.y)), t.x);
    float bot = mix(texel(vec2(i0.x, i1.y)), texel(vec2(i1.x, i1.y)), t.x);
    float v = mix(top, bot, t.y);
    OUT = vec4(v, v, v, 1.0);
}
)GLSL";

// Levels 1 and 2: the centre crop of the level above, bilinear.
const char* FS_CROP = R"GLSL(
uniform sampler2D uSrc;
uniform vec2 uLoFrac;
void main()
{
    vec2 pix = fragTexCoord * uRes;
    vec2 src = uLoFrac.x + pix * uLoFrac.y;
    float v = TEX(uSrc, rtuv(src)).r;
    OUT = vec4(v, v, v, 1.0);
}
)GLSL";

// Box-average f x f source texels into one: the pyramid's decimation.
const char* FS_DOWN = R"GLSL(
uniform sampler2D uSrc;
uniform float uSrcRes;
uniform float uF;
void main()
{
    vec2 sp = floor(fragTexCoord * uRes) * uF;
    float acc = 0.0;
    float n = 0.0;
    for (int j = 0; j < 8; j++)
    {
        if (float(j) >= uF) break;
        for (int i = 0; i < 8; i++)
        {
            if (float(i) >= uF) break;
            vec2 q = sp + vec2(float(i), float(j)) + 0.5;
            if (q.x < uSrcRes && q.y < uSrcRes)
            {
                acc += TEX(uSrc, vec2(q.x / uSrcRes, 1.0 - q.y / uSrcRes)).r;
                n += 1.0;
            }
        }
    }
    float v = (n > 0.0) ? acc / n : 0.0;
    OUT = vec4(v, v, v, 1.0);
}
)GLSL";

// One separable Gaussian pass, edges clamped like the CPU's.
// Half size, each pixel the mean of the 2x2 under it: a supersampled
// window brought down to the size it is drawn (TerrainGpuHalve). All four
// channels -- it runs on the finished colour, not a height.
const char* FS_HALF = R"GLSL(
uniform sampler2D uSrc;
void main()
{
    vec2 sp = floor(fragTexCoord * uRes) * 2.0;
    float sr = uRes * 2.0;
    vec4 acc = vec4(0.0);
    for (int j = 0; j < 2; j++)
    {
        for (int i = 0; i < 2; i++)
        {
            vec2 q = sp + vec2(float(i), float(j)) + 0.5;
            acc += TEX(uSrc, vec2(q.x / sr, 1.0 - q.y / sr));
        }
    }
    OUT = acc * 0.25;
}
)GLSL";

const char* FS_BLUR = R"GLSL(
uniform sampler2D uSrc;
uniform vec2 uDir;
uniform float uKern[19];
uniform int uRadius;
void main()
{
    vec2 pix = fragTexCoord * uRes;
    float acc = 0.0;
    for (int i = -9; i <= 9; i++)
    {
        if (i < -uRadius || i > uRadius) continue;
        vec2 q = clamp(pix + uDir * float(i), vec2(0.5), vec2(uRes - 0.5));
        acc += TEX(uSrc, rtuv(q)).r * uKern[i + 9];
    }
    OUT = vec4(acc, acc, acc, 1.0);
}
)GLSL";

// Unsharp mask, plus the adaptive contrast gain on level 0.
const char* FS_SHARPEN = R"GLSL(
uniform sampler2D uSrc;
uniform sampler2D uBlur;
uniform vec3 uGainMid;
void main()
{
    vec2 uv = vec2(fragTexCoord.x, 1.0 - fragTexCoord.y);
    float m = TEX(uSrc, uv).r;
    float b = TEX(uBlur, uv).r;
    m = clamp(m + 0.40 * (m - b), 0.0, 1.0);
    if (uGainMid.z > 0.5)
        m = clamp(uGainMid.y + (m - uGainMid.y) * uGainMid.x, 0.0, 1.0);
    OUT = vec4(m, m, m, 1.0);
}
)GLSL";

// Everything the shading and the site-mean passes share: the site's
// footprint, the tone-levelled macro, the relief, and the fused height.
const char* HEIGHT = R"GLSL(
uniform sampler2D uMacro;
uniform sampler2D uRelief;
uniform float uAmp;
uniform float uK;
uniform vec4 uTune;        // grain, undulation, formRelief, -
uniform vec4 uSite;        // cx, cy, workedR, outerR (px); outerR <= 0: none
uniform vec4 uSiteAmp;     // toneLevel, levelAmount, undulationAmp, roughAmp
uniform vec4 uSpots[9];    // x, y, r (px), amp
uniform int uSpotCount;
uniform vec2 uBoulder;     // cell size (px, 0 = none), amp
uniform vec2 uSeedU;
uniform vec2 uSeedG;
uniform vec2 uSeedL;
uniform vec2 uSeedF;
uniform vec2 uSeedB;
// Where a pixel sits on the moon. Noise reads world(pix), never pix, so
// the lattice is pinned to the ground and the same site invents the same
// detail from any window that frames it.
//
// This is lola_dem's frame and terrain_synthesis.cpp's FrameWorldKm: u
// is the east-west arc from the prime meridian at the pixel's OWN
// latitude, v the north-south arc from the equator, both divided by the
// level's km/px so a lattice of s still means s pixels. The cos belongs
// to the pixel: taking it once per window makes the east-west scale
// depend on where the window is, which slid the lattice 7 px at the
// sect level. Bounded by half the moon's circumference over kmPerPx --
// about 560k at 5 km, well inside exact integer range for a float.
uniform vec4 uFrame;      // lat0, dLat/px, lon0, dLon/px  (degrees)
uniform float uKmPerPx;
const float MOON_KM_DEG = 30.32268;
vec2 world(vec2 pix)
{
    float lat = uFrame.x + (pix.y + 0.5) * uFrame.y;
    float lon = uFrame.z + (pix.x + 0.5) * uFrame.w;
    return vec2(lon * MOON_KM_DEG * cos(radians(lat)),
                lat * MOON_KM_DEG) / uKmPerPx;
}
// The exact inverse: v gives the latitude, and the latitude gives the
// cosine that u needs. Only the boulders need it, to put a cell's rock
// back on the pixel it belongs to.
vec2 worldToPix(vec2 w)
{
    float lat = w.y * uKmPerPx / MOON_KM_DEG;
    float c = cos(radians(lat));
    float lon = (w.x * uKmPerPx) / (MOON_KM_DEG * (abs(c) < 1e-6 ? 1e-6 : c));
    return vec2((lon - uFrame.z) / uFrame.w - 0.5,
                (lat - uFrame.x) / uFrame.y - 0.5);
}

float siteW(vec2 p)
{
    if (uSite.w <= 0.0) return 0.0;
    float d = distance(p, uSite.xy);
    if (d <= uSite.z) return 1.0;
    if (d >= uSite.w) return 0.0;
    float t = 1.0 - (d - uSite.z) / max(1e-3, uSite.w - uSite.z);
    return t * t * (3.0 - 2.0 * t);
}
float macroAt(vec2 pix) { return TEX(uMacro, rtuv(pix)).r; }
float toneAt(vec2 pix, float w, float tone)
{
    return mix(macroAt(pix), tone, uSiteAmp.x * w);
}
// The albedo proxy the sub-floor used to concentrate its relief with.
// Still here for the shipped chain's grain and the albedo speckle, which
// were calibrated against it; the sub-floor now uses roughMeasured.
float roughAt(float m)
{
    return 0.45 + 0.55 * clamp((m - 0.22) / 0.45, 0.15, 1.0);
}

uniform sampler2D uRoughTex;  // the CPU's roughness field, 8-bit
uniform vec4 uRoughFrame;     // lat0, dLat/px, lon0, dLon/px  (degrees)
uniform vec3 uRoughCfg;       // res, unpack min, unpack span; res 0 = absent
const float ROUGH_MASK_MEAN = 0.56;   // keep in step with terrain_synthesis.cpp

// Where the sub-floor's relief is concentrated. Not computed here: this
// samples the very field terrain_synthesis.cpp built and the CPU chain
// reads, so the two cannot drift. Sampled by lat/lon, because the field
// belongs to the ground and not to this window.
float roughMeasured(vec2 pix, float m)
{
    if (uRoughCfg.x < 1.5) return roughAt(m);
    float lat = uFrame.x + (pix.y + 0.5) * uFrame.y;
    float lon = uFrame.z + (pix.x + 0.5) * uFrame.w;
    vec2 f = vec2((lon - uRoughFrame.z) / uRoughFrame.w,
                  (lat - uRoughFrame.x) / uRoughFrame.y);
    // Clamped to the field: a rung wider than the one it was built for
    // gets the edge value, never a wrap.
    vec2 uv = clamp(f / uRoughCfg.x, vec2(0.5 / uRoughCfg.x),
                    vec2(1.0 - 0.5 / uRoughCfg.x));
    // A plain texture, not a render target, so no rtuv flip here.
    return ROUGH_MASK_MEAN
         * (uRoughCfg.y + TEX(uRoughTex, uv).r * uRoughCfg.z);
}
// Levelling the macro before the relief blur commutes with the blur to
// within the site's fade width, so it is applied to the blurred value.
float reliefAt(vec2 pix, float w, float tone)
{
    float r = mix(TEX(uRelief, rtuv(pix)).r, tone, uSiteAmp.x * w);
    return (r - 0.5) * 0.13 * uTune.z;
}
// One boulder per cell, on a hashed pixel; sometimes it also lifts the
// pixel to its right or below, like SprinkleBoulders.
float boulderAt(vec2 pix)
{
    if (uBoulder.x <= 0.0) return 0.0;
    vec2 ip = floor(pix);
    float h = 0.0;
    for (int n = 0; n < 3; n++)
    {
        vec2 off = (n == 1) ? vec2(1.0, 0.0) : ((n == 2) ? vec2(0.0, 1.0) : vec2(0.0));
        vec2 target = ip - off;
        // The cell a boulder belongs to is a patch of moon, so it is
        // chosen in world pixels; only the comparison comes back to
        // local ones. Both sides are integers under 2^24, so the trip
        // out and back is exact.
        vec2 wtarget = world(target);
        vec2 cell = floor(wtarget / uBoulder.x);
        vec2 sd = mod(cell, 4096.0) * 7.13 + uSeedB;
        vec2 bw = (cell + vec2(hash21(sd), hash21(sd + 11.7))) * uBoulder.x;
        vec2 bp = floor(worldToPix(bw) + 0.5);
        if (all(equal(bp, target)))
        {
            float a = uBoulder.y * (0.4 + hash21(sd + 23.1));
            if (n == 0) h += a;
            else if (n == 1) { if (hash21(sd + 5.5) < 0.5) h += 0.6 * a; }
            else { if (hash21(sd + 9.9) < 0.3) h += 0.5 * a; }
        }
    }
    return h;
}
// The height field at a pixel. grainAmp scales the regolith grain:
// 1 for the height itself, 0 for the far shadow march (grain is a
// 1-2 px texture, cannot cast a long shadow, and costs a 5-octave
// fbm), and 0.62 for the hillshade stencil -- the CPU blurs its height
// 0.6 px before differencing, which takes the grain's gradient from
// 0.80 to 0.46 while this lattice's sits at 0.74; the same ratio, the
// same shading.
// Everything in the height field that is NOT the pixel-anchored grain and
// undulation: the imagery's own form as relief, the boulders, and the site
// work. The world stack replaces those two terms, so it needs this half on
// its own -- which is also why the two paths cannot drift apart.
float heightCommon(vec2 pix, float tone, float hmean, float grainAmp,
                   float extra)
{
    float w = siteW(pix);
    float m = toneAt(pix, w, tone);
    float rough = roughAt(m);
    float h = reliefAt(pix, w, tone) + extra;
    h += boulderAt(pix);
    if (w > 0.0)
    {
        h = mix(h, hmean, uSiteAmp.y * w);
        float lumps = fbm(world(pix), max(4.0, floor(uRes / 12.0)),
                          0.55, 3, uSeedL);
        float domeW = 0.0;
        float spotH = 0.0;
        for (int i = 0; i < 9; i++)
        {
            if (i >= uSpotCount) break;
            vec4 sp = uSpots[i];
            float d = distance(pix, sp.xy) / max(1.0, sp.z);
            if (d < 1.0)
            {
                float t = 1.0 - d;
                float ww = t * t * (3.0 - 2.0 * t);
                domeW = max(domeW, ww);
                spotH += sp.w * ww;
            }
        }
        h += uSiteAmp.z * (lumps - 0.5) * 2.0 * w;
        if (grainAmp > 0.0)
            h += uSiteAmp.w * grain(world(pix), uSeedF)
                 * (0.35 * w + 0.65 * domeW) * grainAmp;
        h += spotH;
    }
    return h;
}
// The shipped chain's height: grain and undulation anchored to the pixel.
float heightAt(vec2 pix, float tone, float hmean, float grainAmp)
{
    float w = siteW(pix);
    float rough = roughAt(toneAt(pix, w, tone));
    float extra = 0.02 * uAmp * uTune.y
                * (fbm(world(pix), 64.0 * uK, 0.5, 3, uSeedU) - 0.5) * rough;
    if (grainAmp > 0.0)
        extra += 0.004 * uAmp * uTune.x * grain(world(pix), uSeedG)
               * rough * grainAmp;
    return heightCommon(pix, tone, hmean, grainAmp, extra);
}
)GLSL";

// ---------------------------------------------------------------------------
// The world-anchored sub-floor, as a per-pixel GATHER.
//
// terrain_synthesis.cpp builds these layers by SCATTER: loop over the craters,
// splat each into the pixels it covers. A fragment shader cannot scatter, so
// every loop here is inverted -- for this pixel, which lattice cells could
// reach it? A crater or clast reaches at most about three quarters of its own
// cell, so the 3x3 neighbourhood is the whole search, and that inversion is
// what makes the port possible at all.
//
// This is far too expensive to sit inside heightAt(), which the fused pass
// calls up to 69 times per pixel (5 hillshade taps + 64 march steps). It runs
// ONCE per pixel into a packed height target, and the fused pass reads that
// texture instead. Same reason the bench's WebGL path is two-pass.
const char* SUBFLOOR = R"GLSL(
uniform float uSubOn;         // 0 = the shipped chain, nothing below runs
uniform float uKmPerPxSub;
uniform float uHeightScaleM;
uniform vec4 uSub;            // subRough, subGrit, subCraters, popDensity
uniform vec4 uPop;            // dMin, dMax, rim, rimWidth
uniform vec4 uPop2;           // ejecta, floorFlat, cosineBowl, (unused)
uniform vec4 uClast;          // clasts, clastDensity, clastPx, popPx

uniform float uSubFloorKm;   // where the data under this stops resolving

// detail_noise.h, in GLSL. The 32-bit integer chain needs `uint`: GLSL 330
// (desktop) and ES 3.00 (WebGL2) have it and reproduce the CPU's hash.
// GLSL ES 1.00 (WebGL1) has no uint, and its highp int is only guaranteed to 2^16 --
// far too small for these lattice indices, which run to millions at the sect
// level. So the whole stack compiles to a stub there and GetTerrainPath sends
// such a device down the CPU path instead. A wrong-but-fast second look is
// worse than one slow correct one.
//
// A stub rather than a compile error on purpose: the shaders have to BUILD so
// that the startup probe can still run and decide the chain resolution and
// whether the site layer is affordable. Letting them fail skipped all of that
// and left the site layer on unmeasured, which on a slow phone is exactly the
// case the probe exists to catch.
#ifndef DHASH_UINT
float subFloorM(vec2 p, float rough) { return 0.0; }
#else
float dhash(int x, int y, uint salt)
{
    uint h = uint(x) * 0x8da6b343u ^ uint(y) * 0xd8163841u ^ salt * 0xcb1ab31fu;
    h ^= h >> 13; h *= 0x9e3779b1u; h ^= h >> 16;
    return float(h & 0xFFFFFFu) / 16777215.0;
}
// The salts, exactly as detail_noise.h's callers spell them. SubFloorNoise's
// stride wraps a uint32 deliberately -- it is a hash seed, not a number -- so
// it has to be computed in uint, not cast in from a float that cannot hold it.
#define SALT_ROUGH(o)   (0x51u + uint(o) * 2654435761u)
#define SALT_CLAST(b,i) uint(0x5EED17 + (b) * 26417 + (i))
#define SALT_POP(b,i)   uint(0xC7A7E5 + (b) * 7919 + (i))
#define SALT_GRIT       0x6A09E667u
#define SALTT uint

float dnoise(float u, float v, float waveKm, SALTT salt)
{
    float gu = u / waveKm, gv = v / waveKm;
    float fx0 = floor(gu), fy0 = floor(gv);
    int x0 = int(fx0), y0 = int(fy0);
    float fx = gu - fx0, fy = gv - fy0;
    fx = fx * fx * (3.0 - 2.0 * fx);
    fy = fy * fy * (3.0 - 2.0 * fy);
    float n00 = dhash(x0, y0, salt), n10 = dhash(x0 + 1, y0, salt);
    float n01 = dhash(x0, y0 + 1, salt), n11 = dhash(x0 + 1, y0 + 1, salt);
    float top = n00 + (n10 - n00) * fx, bot = n01 + (n11 - n01) * fx;
    return (top + (bot - top) * fy) * 2.0 - 1.0;
}

float subfade(float lambdaKm)
{
    return clamp(log2(uSubFloorKm * 2.0 / lambdaKm) / 1.5, 0.0, 1.0);
}

float bowlProf(float r, float flatR, float cosine)
{
    if (r >= 1.0) return 0.0;
    if (r <= flatR) return -1.0;
    float u = (r - flatR) / max(1e-4, 1.0 - flatR);
    return cosine > 0.5 ? -0.5 * (1.0 + cos(3.14159265358979 * u))
                        : -(1.0 - u * u);
}
float rimRise(float t, float invW, float ejectaR)
{
    float g = exp(-t * t * invW);
    if (t <= 0.0 || ejectaR <= 0.001) return g;
    float x = min(1.0, t / ejectaR);
    float sf = 1.0 - x * x * (3.0 - 2.0 * x);
    return 0.55 * g + 0.45 * sf;
}

// The world position of a pixel in KILOMETRES -- world() divides by
// kmPerPx, and every lattice here is in km.
vec2 worldKm(vec2 pix)
{
    float lat = uFrame.x + (pix.y + 0.5) * uFrame.y;
    float lon = uFrame.z + (pix.x + 0.5) * uFrame.w;
    return vec2(lon * MOON_KM_DEG * cos(radians(lat)), lat * MOON_KM_DEG);
}
// Its inverse: the gather loops work from a lattice cell back to a pixel.
vec2 pixOfWorldKm(vec2 w)
{
    float lat = w.y / MOON_KM_DEG;
    float c = cos(radians(lat));
    float lon = w.x / (MOON_KM_DEG * (abs(c) < 1e-6 ? 1e-6 : c));
    return vec2((lon - uFrame.z) / uFrame.w - 0.5,
                (lat - uFrame.x) / uFrame.y - 0.5);
}

// Everything the mosaic cannot carry, in METRES at this pixel.
float subFloorM(vec2 p, float rough)
{
    vec2 w = worldKm(p);
    float accM = 0.0;

    // The fractal residual: relief at a wavelength is a fraction of that
    // wavelength, which is what makes it scale-free.
    if (uSub.x > 0.0)
    {
        float lambda = uSubFloorKm * 2.0;
        for (int o = 0; o < 16; o++)
        {
            if (lambda < 3.0 * uKmPerPxSub) break;
            float fw = subfade(lambda);
            if (fw > 0.001)
                accM += fw * uSub.x * lambda * 1000.0 * rough
                      * dnoise(w.x, w.y, lambda, SALT_ROUGH(o));
            lambda *= 0.5;
        }
    }

    // Clasts: little domes on a world lattice, so zooming turns a speck
    // into a rock and finds new specks under it.
    if (uClast.x > 0.001)
    {
        float diamKm = 0.045;
        for (int b = 0; b < 12; b++)
        {
            if (diamKm < uClast.z * uKmPerPxSub) break;
            float cellKm = diamKm / 0.42;
            float occ = min(0.9, uClast.y * (0.35 + 0.65 * float(b) / 4.0));
            int ci0 = int(floor(w.x / cellKm)), cj0 = int(floor(w.y / cellKm));
            for (int dj = -1; dj <= 1; dj++)
            {
                for (int di = -1; di <= 1; di++)
                {
                    int ci = ci0 + di, cj = cj0 + dj;
                    if (dhash(ci, cj, SALT_CLAST(b, 0)) > occ) continue;
                    float cu = (float(ci) + 0.15 + 0.70 * dhash(ci, cj, SALT_CLAST(b, 1))) * cellKm;
                    float cv = (float(cj) + 0.15 + 0.70 * dhash(ci, cj, SALT_CLAST(b, 2))) * cellKm;
                    float dKm = diamKm * (0.55 + 0.75 * dhash(ci, cj, SALT_CLAST(b, 3)));
                    float R = (dKm * 0.5) / uKmPerPxSub;
                    if (R < 0.7) continue;
                    vec2 d = (p - pixOfWorldKm(vec2(cu, cv))) / R;
                    float q = 1.0 - dot(d, d);
                    if (q > 0.0)
                        accM += uClast.x * dKm * 1000.0 * 0.33
                              * (0.6 + 0.8 * dhash(ci, cj, SALT_CLAST(b, 4)))
                              * sqrt(q);
                }
            }
            diamKm *= 0.5;
        }
    }

    // The impact population. Deepest bowl wins WITHIN a band, rims add
    // across all of them -- without that rule a saturated field digs
    // runaway pits.
    if (uSub.z > 0.001)
    {
        float rOuter = 1.0 + max(3.0 * uPop.w, uPop2.x);
        float invW = 1.0 / (2.0 * uPop.w * uPop.w);
        float diamKm = uSubFloorKm * 1.4;
        for (int b = 0; b < 16; b++)
        {
            if (diamKm < uClast.w * uKmPerPxSub) break;
            float fw = subfade(diamKm);
            if (fw > 0.001)
            {
                float cellKm = diamKm / 0.55;
                int ci0 = int(floor(w.x / cellKm)), cj0 = int(floor(w.y / cellKm));
                float bowl = 0.0;
                for (int dj = -1; dj <= 1; dj++)
                {
                    for (int di = -1; di <= 1; di++)
                    {
                        int ci = ci0 + di, cj = cj0 + dj;
                        // The clustering is the CRATER'S cell's, never the
                        // pixel's. Hoisting it to the pixel was 17% faster
                        // and drew straight lines across the ground: a
                        // crater near the density threshold was kept in one
                        // lattice cell and dropped in the next, so it got
                        // cut off along an axis-aligned boundary.
                        float cluster = 0.5 + 0.5 *
                            dnoise((float(ci) + 0.5) * cellKm,
                                   (float(cj) + 0.5) * cellKm,
                                   cellKm * 11.0, SALT_POP(b, 900));
                        if (dhash(ci, cj, SALT_POP(b, 0)) > uSub.w * cluster) continue;
                        float cu = (float(ci) + 0.12 + 0.76 * dhash(ci, cj, SALT_POP(b, 1))) * cellKm;
                        float cv = (float(cj) + 0.12 + 0.76 * dhash(ci, cj, SALT_POP(b, 2))) * cellKm;
                        float dKm = cellKm * (0.30 + 0.70 * dhash(ci, cj, SALT_POP(b, 3)));
                        float R = (dKm * 0.5) / uKmPerPxSub;
                        if (R < 0.9) continue;
                        float r = length(p - pixOfWorldKm(vec2(cu, cv))) / R;
                        if (r >= rOuter) continue;
                        float age = dhash(ci, cj, SALT_POP(b, 4));
                        float fresh = age * age * age;
                        float depthM = fw * uSub.z * dKm * 1000.0
                                     * (uPop.x + (uPop.y - uPop.x) * fresh);
                        float rimM = depthM * uPop.z * fresh;
                        if (r < 1.0)
                            bowl = min(bowl, bowlProf(r, uPop2.y, uPop2.z) * depthM);
                        if (rimM > 0.001) accM += rimM * rimRise(r - 1.0, invW, uPop2.x);
                    }
                }
                accM += bowl;
            }
            diamKm *= 0.5;
        }
    }

    // The last octave is the pixel itself, and nothing world-anchored can
    // live there: this is the grit the previous zoom could not show.
    if (uSub.y > 0.0)
    {
        float cellKm = max(1e-12, uKmPerPxSub);
        float g = dhash(int(floor(w.x / cellKm)), int(floor(w.y / cellKm)),
                        SALT_GRIT) - 0.5;
        accM += uSub.y * 1.4 * uKmPerPxSub * 1000.0 * g * rough;
    }

    return accM;
}
#endif
)GLSL";

// The site's weighted means of tone and height over a 64x64 grid, into
// one packed 16-bit texel. Replaces the CPU's two reductions.
const char* FS_MEANS = R"GLSL(
void main()
{
    float step = uRes / 64.0;
    float tsum = 0.0;
    float wsum = 0.0;
    for (int j = 0; j < 64; j++)
    {
        for (int i = 0; i < 64; i++)
        {
            vec2 p = (vec2(float(i), float(j)) + 0.5) * step;
            float w = siteW(p);
            if (w <= 0.0) continue;
            tsum += macroAt(p) * w;
            wsum += w;
        }
    }
    float tone = (wsum > 0.0) ? tsum / wsum : 0.5;
    float hsum = 0.0;
    wsum = 0.0;
    for (int j = 0; j < 64; j++)
    {
        for (int i = 0; i < 64; i++)
        {
            vec2 p = (vec2(float(i), float(j)) + 0.5) * step;
            float w = siteW(p);
            if (w <= 0.0) continue;
            float m = toneAt(p, w, tone);
            float h = reliefAt(p, w, tone)
                    + 0.02 * uAmp * uTune.y
                      * (fbm(world(p), 64.0 * uK, 0.5, 3, uSeedU) - 0.5)
                        * roughAt(m);
            hsum += h * w;
            wsum += w;
        }
    }
    float hm = (wsum > 0.0) ? hsum / wsum : 0.0;
    float tq = floor(clamp(tone, 0.0, 1.0) * 65535.0 + 0.5);
    float hq = floor(clamp(hm * 0.5 + 0.5, 0.0, 1.0) * 65535.0 + 0.5);
    OUT = vec4(floor(tq / 256.0) / 255.0, mod(tq, 256.0) / 255.0,
               floor(hq / 256.0) / 255.0, mod(hq, 256.0) / 255.0);
}
)GLSL";

// The fused relight: TextureModulate's hillshade, cast shadows, speckle
// and S-curve in one pass, on a height field that is never stored.
// The full height field, once, into a packed 16-bit target.
//
// The fused pass below calls its height function up to 69 times per pixel
// (5 hillshade taps + 64 march steps), which is affordable for a couple of
// noise octaves and ruinous for the sub-floor's gather loops. So when the
// world stack is on, the height is built here ONCE and the fused pass reads
// it back. Same packing FS_FIELDS already uses: h + 0.5 across R and G.
const char* FS_HEIGHTPACK = R"GLSL(
uniform sampler2D uMeans;
vec2 unpackMeansH()
{
    vec4 m = TEX(uMeans, vec2(0.5, 0.5));
    float tone = (floor(m.r * 255.0 + 0.5) * 256.0 + floor(m.g * 255.0 + 0.5)) / 65535.0;
    float hm = (floor(m.b * 255.0 + 0.5) * 256.0 + floor(m.a * 255.0 + 0.5)) / 65535.0;
    return vec2(tone, hm * 2.0 - 1.0);
}
void main()
{
    vec2 pix = fragTexCoord * uRes;
    vec2 mm = unpackMeansH();
    float w = siteW(pix);
    float m = toneAt(pix, w, mm.x);
    // heightAt with grain and undulation left out -- the world stack
    // replaces both -- and the stack handed in as `extra`, NOT added after.
    // Order matters: the CPU adds the sub-floor to the height and then runs
    // ApplySiteDisturbance over the result, so the settlement levels the
    // invented ground along with the real. Added afterwards the stack
    // escapes that levelling entirely, and the sect view came back at std
    // 0.032 against the CPU's 0.012.
    float h = heightCommon(pix, mm.x, mm.y, 1.0,
                           subFloorM(pix, roughMeasured(pix, m))
                             / uHeightScaleM);
    float q = clamp(h + 0.5, 0.0, 1.0) * 65535.0;
    float hi = floor(q / 256.0);
    OUT = vec4(hi / 255.0, floor(q - hi * 256.0) / 255.0, 0.0, 1.0);
}
)GLSL";

const char* FS_FUSED = R"GLSL(
uniform sampler2D uMeans;
uniform float uShadowSteps;
uniform vec2 uSeedS;
uniform sampler2D uHeightTex;
// The district level (relief.h): uHeightTex holds the moon's measured
// relief, packed as below, and nothing is invented on top of it.
uniform float uReliefOn;
// One height lookup, from wherever this run keeps it. With the world stack
// on it is a texture read of the pass above; otherwise it is the shipped
// chain's per-pixel evaluation, unchanged.
float texH(vec2 pix)
{
    vec4 t = TEX(uHeightTex, rtuv(pix));
    return (floor(t.r * 255.0 + 0.5) * 256.0
          + floor(t.g * 255.0 + 0.5)) / 65535.0 - 0.5;
}
float H(vec2 pix, float tone, float hmean, float grainAmp)
{
    if (uReliefOn > 0.5) return texH(pix);
    if (uSubOn > 0.5)
    {
        // The CPU blurs its height by 0.6 px before differencing it for the
        // hillshade, and reads it raw for the march. The grainAmp weighting
        // below was this shader's way of imitating that blur while the height
        // was rebuilt per tap; with the height in a texture the blur can just
        // be done, as a cross whose weights are a sigma-0.6 gaussian. Left
        // out, the GPU shaded visibly harder than the CPU -- sect std 0.035
        // against 0.012.
        if (grainAmp > 0.0 && grainAmp < 1.0)
            return 0.52 * texH(pix)
                 + 0.12 * (texH(pix - vec2(1.0, 0.0)) + texH(pix + vec2(1.0, 0.0))
                         + texH(pix - vec2(0.0, 1.0)) + texH(pix + vec2(0.0, 1.0)));
        return texH(pix);
    }
    return heightAt(pix, tone, hmean, grainAmp);
}
vec2 unpackMeans()
{
    vec4 m = TEX(uMeans, vec2(0.5, 0.5));
    float tone = (floor(m.r * 255.0 + 0.5) * 256.0 + floor(m.g * 255.0 + 0.5)) / 65535.0;
    float hm = (floor(m.b * 255.0 + 0.5) * 256.0 + floor(m.a * 255.0 + 0.5)) / 65535.0;
    return vec2(tone, hm * 2.0 - 1.0);
}
void main()
{
    vec2 pix = fragTexCoord * uRes;
    vec2 mm = unpackMeans();
    float tone = mm.x;
    float hmean = mm.y;
    float w = siteW(pix);
    float m = toneAt(pix, w, tone);
    float rough = roughAt(m);

    // Lambertian hillshade from central differences, sun NW at 35 deg.
    const float z = 110.0;
    const float HS_GRAIN = 0.62;
    float hHere = H(pix, tone, hmean, 1.0);
    float hL = H(pix - vec2(1.0, 0.0), tone, hmean, HS_GRAIN);
    float hR = H(pix + vec2(1.0, 0.0), tone, hmean, HS_GRAIN);
    float hU = H(pix - vec2(0.0, 1.0), tone, hmean, HS_GRAIN);
    float hD = H(pix + vec2(0.0, 1.0), tone, hmean, HS_GRAIN);
    float dy = (hD - hU) * z * 0.5;
    float dx = (hR - hL) * z * 0.5;
    float slope = atan(length(vec2(dx, dy)));
    float aspect = atan(dy, -dx);
    float az = radians(360.0 - 315.0 + 90.0);
    float alt = radians(35.0);
    float hs = clamp(cos(slope) * sin(alt)
                     + sin(slope) * cos(alt) * cos(az - aspect), 0.0, 1.0);
    float rel = clamp(hs / sin(alt), 0.0, 1.6);

    // Horizon march toward the sun: grain for the first steps (it makes
    // the pixel-scale micro-shadows), the smooth terms beyond.
    float tanAlt = tan(alt);
    vec2 sdir = vec2(cos(az), -sin(az));
    float hz = hHere * z;
    float maxBlock = -1e9;
    for (int s = 1; s <= 64; s++)
    {
        if (float(s) > uShadowSteps) break;
        float dist = float(s) * 1.5;
        vec2 q = clamp(pix + sdir * dist, vec2(0.0), vec2(uRes - 1.0));
        float hb = H(q, tone, hmean, (s <= 3) ? 1.0 : 0.0) * z;
        maxBlock = max(maxBlock, (hb - hz) / dist);
    }
    float light = 1.0 - clamp((maxBlock - tanAlt) / (tanAlt * 0.35), 0.0, 1.0);

    float speckle = fbm(world(pix), 4.0, 0.5, 2, uSeedS);
    float lum = m * (0.62 + 0.38 * rel) * (0.45 + 0.55 * light);
    lum *= 1.0 + 0.04 * min(uAmp, 1.6) * (speckle - 0.5) * rough * (1.0 - uReliefOn);
    lum = clamp(lum, 0.0, 1.0);
    float sc = lum * lum * (3.0 - 2.0 * lum);
    lum = clamp(sc * 0.20 + lum * 0.80, 0.0, 1.0);
    OUT = vec4(lum, lum, lum, 1.0);
}
)GLSL";

// Lunar tone ramp, sampled unflipped so the colour lands in image
// orientation (see the header comment).
// The two fields the fused pass builds before it lights anything --
// TerrainChainFields, on the GPU. No hillshade and no shadow march: the
// march is up to 64 heightAt calls per pixel, each a five-octave fbm,
// and skipping it is the whole reason fields are cheaper than a picture.
const char* FS_FIELDS = R"GLSL(
uniform sampler2D uMeans;
uniform vec2 uSeedS;
uniform sampler2D uHeightTex;   // measured relief, when uReliefOn (relief.h)
uniform float uReliefOn;
float texHF(vec2 pix)
{
    vec4 t = TEX(uHeightTex, rtuv(pix));
    return (floor(t.r * 255.0 + 0.5) * 256.0
          + floor(t.g * 255.0 + 0.5)) / 65535.0 - 0.5;
}
vec2 unpackMeansF()
{
    vec4 m = TEX(uMeans, vec2(0.5, 0.5));
    float tone = (floor(m.r * 255.0 + 0.5) * 256.0 + floor(m.g * 255.0 + 0.5)) / 65535.0;
    float hm = (floor(m.b * 255.0 + 0.5) * 256.0 + floor(m.a * 255.0 + 0.5)) / 65535.0;
    return vec2(tone, hm * 2.0 - 1.0);
}
void main()
{
    // Flipped, so the read-back lands in image order the way the ramp
    // pass leaves the colour targets. Every other pass keeps the working
    // orientation because the next pass samples it through rtuv(); this
    // one has no next pass, only a glReadPixels.
    vec2 pix = vec2(fragTexCoord.x, 1.0 - fragTexCoord.y) * uRes;
    vec2 mm = unpackMeansF();
    float tone = mm.x;
    float hmean = mm.y;
    float w = siteW(pix);
    float m = toneAt(pix, w, tone);
    float rough = roughAt(m);

    // One height call per pixel here -- no hillshade taps, no march -- so
    // the world stack goes straight in rather than through a target.
    float h = (uReliefOn > 0.5) ? texHF(pix)
        : (uSubOn > 0.5)
        ? heightCommon(pix, tone, hmean, 1.0,
                       subFloorM(pix, roughMeasured(pix, m))
                         / uHeightScaleM)
        : heightAt(pix, tone, hmean, 1.0);
    float speckle = fbm(world(pix), 4.0, 0.5, 2, uSeedS);
    float alb = clamp(m * (1.0 + 0.04 * min(uAmp, 1.6)
                               * (speckle - 0.5) * rough * (1.0 - uReliefOn)), 0.0, 1.0);

    // Height packed 16-bit across R:G, the way the macro crop travels.
    // Eight bits would be torn apart by the caller's high-pass, which
    // subtracts a blur of this field from itself. Zero sits at 0.5.
    float e = clamp(h + 0.5, 0.0, 1.0);
    float q = floor(e * 65535.0 + 0.5);
    float hi = floor(q / 256.0);
    OUT = vec4(hi / 255.0, (q - hi * 256.0) / 255.0, alb, 1.0);
}
)GLSL";

const char* FS_RAMP = R"GLSL(
uniform sampler2D uSrc;
void main()
{
    float t = TEX(uSrc, fragTexCoord).r;
    vec3 lo = vec3(16.0, 17.0, 24.0) / 255.0;
    vec3 mid = vec3(108.0, 105.0, 102.0) / 255.0;
    vec3 hi = vec3(236.0, 232.0, 220.0) / 255.0;
    vec3 c = (t < 0.5) ? mix(lo, mid, t / 0.5) : mix(mid, hi, (t - 0.5) / 0.5);
    OUT = vec4(c, 1.0);
}
)GLSL";

// ---------------------------------------------------------------------------
// GL objects
// ---------------------------------------------------------------------------

struct SmallSet
{
    int size = 0;
    RenderTexture2D rt[3] = {};
};

struct Gpu
{
    bool init = false;
    bool ok = false;
    Shader macroSh = {}, cropSh = {}, downSh = {}, halfSh = {}, blurSh = {};
    Shader sharpenSh = {}, meansSh = {}, fusedSh = {}, rampSh = {};
    Shader fieldsSh = {}, hpackSh = {};
    int res = 0;
    // Full-resolution scratch: macro, blur temp, sharpened macro, blur
    // destination, and the two luminance targets the levels ping-pong.
    RenderTexture2D A = {}, B = {}, C = {}, D = {}, L0 = {}, L1 = {};
    RenderTexture2D H = {};       // the packed height, when the world stack is on
    Texture2D reliefTex = {};     // the district's measured relief, packed the same way
    SmallSet small[3];
    RenderTexture2D means = {};
    Texture2D cropTex = {};
    Texture2D white = {};      // 1x1: a quad drawn through it gets 0..1 texcoords
    std::unordered_map<std::string, int> locs;
};

Gpu G;

// Set for the length of one fields run: the GPU path builds its tuning
// locally in BindHeight, so this is how a caller's data floor reaches the
// shader without threading a parameter through every pass.
double g_dataFloorKm = 0.0;

// The CPU's roughness field, uploaded once per chain and sampled by the
// sub-floor. Built by terrain_synthesis so there is one definition of it,
// packed to 8 bits so no float texture is needed (WebGL1 has none).
// File-global for the same reason g_dataFloorKm is, and safe for the same
// one: the GPU path runs on the GL thread, one chain at a time.
Texture2D g_roughTex = {};
float g_roughFrame[4] = {0, 0, 0, 0};
float g_roughCfg[3] = {0, 0, 0};

void ReleaseRoughTexture()
{
    if (g_roughTex.id != 0) { UnloadTexture(g_roughTex); g_roughTex = Texture2D{}; }
    g_roughCfg[0] = 0.0f;
}

void UploadRoughField(double latDeg, double lonDeg, double spanKm,
                      double floorKm)
{
    ReleaseRoughTexture();
    TerrainRoughField f = BuildTerrainRoughField(latDeg, lonDeg, spanKm,
                                                 floorKm);
    if (!f.Valid()) return;
    const float lo = TerrainRoughFieldMin(), span = TerrainRoughFieldSpan();
    std::vector<unsigned char> px((size_t)f.res * f.res);
    for (size_t i = 0; i < px.size(); i++)
        px[i] = (unsigned char)std::clamp(
            std::lround((f.v[i] - lo) / span * 255.0f), 0L, 255L);
    Image img = {};
    img.data = px.data();
    img.width = f.res; img.height = f.res; img.mipmaps = 1;
    img.format = PIXELFORMAT_UNCOMPRESSED_GRAYSCALE;
    g_roughTex = LoadTextureFromImage(img);        // copies; px stays ours
    SetTextureFilter(g_roughTex, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(g_roughTex, TEXTURE_WRAP_CLAMP);
    g_roughFrame[0] = (float)f.lat0Deg;
    g_roughFrame[1] = (float)f.dLatPerPx;
    g_roughFrame[2] = (float)f.lon0Deg;
    g_roughFrame[3] = (float)f.dLonPerPx;
    g_roughCfg[0] = (float)f.res;
    g_roughCfg[1] = lo;
    g_roughCfg[2] = span;
}

enum ShaderDialect
{
    DIALECT_330,        // desktop GL 3.3
    DIALECT_300ES,      // WebGL2
    DIALECT_100         // WebGL1, desktop GLES: no uint, so no regolith
};

// Asked of the context, not the build: the page requests WebGL2
// (MAX_WEBGL_VERSION=2) and the browser falls back to WebGL1 where it has
// nothing better, with raylib's own ES 1.00 shaders running on either.
ShaderDialect Dialect()
{
#if defined(PLATFORM_WEB) || defined(__EMSCRIPTEN__)
    static int webgl2 = -1;
    if (webgl2 < 0)
    {
        webgl2 = EM_ASM_INT({
            return (typeof WebGL2RenderingContext != 'undefined'
                    && typeof GLctx != 'undefined'
                    && GLctx instanceof WebGL2RenderingContext) ? 1 : 0;
        });
        TraceLog(LOG_INFO, "TERRAIN: %s context, shaders GLSL %s",
                 webgl2 ? "WebGL2" : "WebGL1", webgl2 ? "ES 3.00" : "ES 1.00");
    }
    return webgl2 ? DIALECT_300ES : DIALECT_100;
#else
    int v = rlGetVersion();
    return (v == RL_OPENGL_ES_20 || v == RL_OPENGL_ES_30) ? DIALECT_100 : DIALECT_330;
#endif
}

Shader Build(const char* const* parts, int count)
{
    ShaderDialect d = Dialect();
    std::string fs = (d == DIALECT_330) ? PREFIX_330
                   : (d == DIALECT_300ES) ? PREFIX_300ES : PREFIX_100;
    for (int i = 0; i < count; i++) fs += parts[i];
    Shader sh = LoadShaderFromMemory((d == DIALECT_300ES) ? VS_300ES : nullptr, fs.c_str());
    return sh;
}

bool ShaderOk(Shader sh)
{
    // raylib hands back the default shader when compilation fails.
    return sh.id != 0 && sh.id != rlGetShaderIdDefault();
}

int Loc(Shader sh, const char* name)
{
    std::string key = std::to_string(sh.id) + ":" + name;
    auto it = G.locs.find(key);
    if (it != G.locs.end()) return it->second;
    int loc = rlGetLocationUniform(sh.id, name);
    if (loc < 0)
    {
        // Arrays are "name[0]" on GLSL ES 1.00.
        std::string alt = std::string(name) + "[0]";
        loc = rlGetLocationUniform(sh.id, alt.c_str());
    }
    G.locs[key] = loc;
    return loc;
}

void SetF(Shader sh, const char* n, float v)
{
    int l = Loc(sh, n);
    if (l >= 0) SetShaderValue(sh, l, &v, SHADER_UNIFORM_FLOAT);
}
void SetI(Shader sh, const char* n, int v)
{
    int l = Loc(sh, n);
    if (l >= 0) SetShaderValue(sh, l, &v, SHADER_UNIFORM_INT);
}
void SetV2(Shader sh, const char* n, float x, float y)
{
    float v[2] = {x, y};
    int l = Loc(sh, n);
    if (l >= 0) SetShaderValue(sh, l, v, SHADER_UNIFORM_VEC2);
}
void SetV3(Shader sh, const char* n, float x, float y, float z)
{
    float v[3] = {x, y, z};
    int l = Loc(sh, n);
    if (l >= 0) SetShaderValue(sh, l, v, SHADER_UNIFORM_VEC3);
}
void SetV4(Shader sh, const char* n, const float v[4])
{
    int l = Loc(sh, n);
    if (l >= 0) SetShaderValue(sh, l, v, SHADER_UNIFORM_VEC4);
}
void SetV4Array(Shader sh, const char* n, const float* v, int count)
{
    int l = Loc(sh, n);
    if (l >= 0) SetShaderValueV(sh, l, v, SHADER_UNIFORM_VEC4, count);
}
void SetFArray(Shader sh, const char* n, const float* v, int count)
{
    int l = Loc(sh, n);
    if (l >= 0) SetShaderValueV(sh, l, v, SHADER_UNIFORM_FLOAT, count);
}
void SetTex(Shader sh, const char* n, Texture2D t)
{
    int l = Loc(sh, n);
    if (l >= 0) SetShaderValueTexture(sh, l, t);
}

RenderTexture2D MakeTarget(int w, int h, bool bilinear)
{
    RenderTexture2D rt = LoadRenderTexture(w, h);
    SetTextureFilter(rt.texture, bilinear ? TEXTURE_FILTER_BILINEAR
                                          : TEXTURE_FILTER_POINT);
    SetTextureWrap(rt.texture, TEXTURE_WRAP_CLAMP);
    return rt;
}

void FreeTarget(RenderTexture2D& rt)
{
    if (rt.id != 0) UnloadRenderTexture(rt);
    rt = {};
}

bool InitGpu()
{
    if (G.init) return G.ok;
    G.init = true;

    const char* macro[] = {COMMON, FS_MACRO};
    const char* crop[] = {COMMON, FS_CROP};
    const char* down[] = {COMMON, FS_DOWN};
    const char* half[] = {COMMON, FS_HALF};
    const char* blur[] = {COMMON, FS_BLUR};
    const char* sharpen[] = {COMMON, FS_SHARPEN};
    const char* means[] = {COMMON, NOISE, HEIGHT, SUBFLOOR, FS_MEANS};
    const char* fused[] = {COMMON, NOISE, HEIGHT, SUBFLOOR, FS_FUSED};
    const char* fields[] = {COMMON, NOISE, HEIGHT, SUBFLOOR, FS_FIELDS};
    const char* hpack[] = {COMMON, NOISE, HEIGHT, SUBFLOOR, FS_HEIGHTPACK};
    const char* ramp[] = {COMMON, FS_RAMP};
    G.macroSh = Build(macro, 2);
    G.cropSh = Build(crop, 2);
    G.downSh = Build(down, 2);
    G.halfSh = Build(half, 2);
    G.blurSh = Build(blur, 2);
    G.sharpenSh = Build(sharpen, 2);
    G.meansSh = Build(means, 5);
    G.fusedSh = Build(fused, 5);
    G.fieldsSh = Build(fields, 5);
    G.hpackSh = Build(hpack, 5);
    G.rampSh = Build(ramp, 2);
    G.ok = ShaderOk(G.macroSh) && ShaderOk(G.cropSh) && ShaderOk(G.downSh)
        && ShaderOk(G.halfSh)
        && ShaderOk(G.blurSh) && ShaderOk(G.sharpenSh) && ShaderOk(G.meansSh)
        && ShaderOk(G.fusedSh) && ShaderOk(G.rampSh)
        && ShaderOk(G.fieldsSh) && ShaderOk(G.hpackSh);
    if (!G.ok)
    {
        TraceLog(LOG_WARNING, "TERRAIN: GPU shaders failed to build, CPU path");
        return false;
    }
    G.means = MakeTarget(1, 1, false);
    Image px = GenImageColor(1, 1, WHITE);
    G.white = LoadTextureFromImage(px);
    UnloadImage(px);
    return true;
}

bool EnsureScratch(int res)
{
    if (G.res == res) return true;
    FreeTarget(G.A); FreeTarget(G.B); FreeTarget(G.C);
    FreeTarget(G.D); FreeTarget(G.L0); FreeTarget(G.L1); FreeTarget(G.H);
    for (auto& s : G.small) { for (auto& r : s.rt) FreeTarget(r); s.size = 0; }
    G.A = MakeTarget(res, res, true);
    G.B = MakeTarget(res, res, true);
    G.C = MakeTarget(res, res, true);
    G.D = MakeTarget(res, res, true);
    G.L0 = MakeTarget(res, res, true);
    G.L1 = MakeTarget(res, res, true);
    G.H = MakeTarget(res, res, true);
    G.res = res;
    return G.A.id != 0 && G.L1.id != 0;
}

SmallSet& SmallFor(int size)
{
    for (auto& s : G.small) if (s.size == size) return s;
    for (auto& s : G.small)
    {
        if (s.size == 0)
        {
            for (auto& r : s.rt) r = MakeTarget(size, size, true);
            s.size = size;
            return s;
        }
    }
    SmallSet& s = G.small[0];
    for (auto& r : s.rt) FreeTarget(r);
    for (auto& r : s.rt) r = MakeTarget(size, size, true);
    s.size = size;
    return s;
}

// Draw one full-target quad through a shader. The quad goes through a
// 1x1 texture so its texcoords run 0..1 -- DrawRectangle would texture
// it with a few texels of the font atlas and fragTexCoord would barely
// move. Blending off: the means pass writes real data into alpha, and
// nothing here composites.
template <typename Bind>
void Pass(Shader sh, RenderTexture2D& dst, Bind bind)
{
    BeginTextureMode(dst);
    rlDisableColorBlend();
    BeginShaderMode(sh);
    SetF(sh, "uRes", (float)dst.texture.width);
    bind();
    DrawTexturePro(G.white, Rectangle{0, 0, 1, 1},
                   Rectangle{0, 0, (float)dst.texture.width, (float)dst.texture.height},
                   Vector2{0, 0}, 0.0f, WHITE);
    EndShaderMode();
    rlEnableColorBlend();
    EndTextureMode();
}

void Blur1D(RenderTexture2D& src, RenderTexture2D& dst, float sigma, bool horizontal)
{
    int radius = std::min(9, (int)std::ceil(sigma * 3.0f));
    float kern[19] = {0};
    float norm = 0.0f;
    for (int i = -radius; i <= radius; i++)
    {
        float v = std::exp(-0.5f * (i * i) / (sigma * sigma));
        kern[i + 9] = v;
        norm += v;
    }
    for (float& k : kern) k /= norm;
    Pass(G.blurSh, dst, [&]() {
        SetTex(G.blurSh, "uSrc", src.texture);
        SetV2(G.blurSh, "uDir", horizontal ? 1.0f : 0.0f, horizontal ? 0.0f : 1.0f);
        SetFArray(G.blurSh, "uKern", kern, 19);
        SetI(G.blurSh, "uRadius", radius);
    });
}

// Gaussian blur of a full-res target, the CPU's way: wide blurs run on
// a decimated copy (a wide blur is a low-pass filter, so nothing is
// lost), narrow ones exactly. Returns the target holding the result --
// a small one to be sampled bilinearly, or `dst` (which may be `src`).
RenderTexture2D& Blur(RenderTexture2D& src, RenderTexture2D& dst,
                      RenderTexture2D& tmp, float sigma)
{
    int res = src.texture.width;
    int f = 1;
    if (sigma >= 3.0f)
    {
        f = (int)(sigma / 2.0f);
        while (f > 1 && res / f < 32) f--;
        if (f > 8) f = 8;
    }
    if (f <= 1)
    {
        Blur1D(src, tmp, sigma, true);
        Blur1D(tmp, dst, sigma, false);
        return dst;
    }
    SmallSet& s = SmallFor(res / f);
    Pass(G.downSh, s.rt[0], [&]() {
        SetTex(G.downSh, "uSrc", src.texture);
        SetF(G.downSh, "uSrcRes", (float)res);
        SetF(G.downSh, "uF", (float)f);
    });
    Blur1D(s.rt[0], s.rt[1], sigma / (float)f, true);
    Blur1D(s.rt[1], s.rt[2], sigma / (float)f, false);
    return s.rt[2];
}

// GL state the passes disturb. EndTextureMode always returns to the
// screen, so a caller inside its own render texture or a camera would
// otherwise lose both.
struct SavedGl
{
    Matrix proj, view;
    unsigned int fbo;
    int w, h;
};

SavedGl SaveGl()
{
    rlDrawRenderBatchActive();
    SavedGl s;
    s.proj = rlGetMatrixProjection();
    s.view = rlGetMatrixModelview();
    s.fbo = rlGetActiveFramebuffer();
    s.w = rlGetFramebufferWidth();
    s.h = rlGetFramebufferHeight();
    // On the screen, its size is the window's now: rlgl's own record is set
    // at start-up and by texture targets, never by a resize, so once the
    // window could change size (the browser canvas fills the viewport) the
    // record put the screen back at 1280x720 and every frame after a build
    // was drawn in its corner.
    if (s.fbo == 0)
    {
        s.w = GetRenderWidth();
        s.h = GetRenderHeight();
    }
    return s;
}

void RestoreGl(const SavedGl& s)
{
    rlDrawRenderBatchActive();
    if (s.fbo != 0) rlEnableFramebuffer(s.fbo);
    else rlDisableFramebuffer();
    rlViewport(0, 0, s.w, s.h);
    rlSetFramebufferWidth(s.w);
    rlSetFramebufferHeight(s.h);
    rlSetMatrixProjection(s.proj);
    rlSetMatrixModelview(s.view);
}

// Seeds: the CPU's uint32 becomes lattice offsets, kept small so the
// float hash stays precise.
void SeedVec(unsigned int seed, float purpose, float* out)
{
    out[0] = (float)(seed & 0x3FFu) * 0.731f + purpose;
    out[1] = (float)((seed >> 10) & 0x3FFu) * 0.517f + purpose * 1.7f;
}

float Hash01(unsigned int x)
{
    x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16;
    return (x >> 8) * (1.0f / 16777216.0f);
}

struct SiteUniforms
{
    bool enabled = false;
    float site[4] = {0, 0, 0, 0};
    float amp[4] = {0, 0, 0, 0};
    int spotCount = 0;
    float spots[9 * 4] = {0};
};

SiteUniforms BuildSite(const TerrainSiteDisturbance* site, int res,
                       float pxPerKm, unsigned int seed, int lvl)
{
    SiteUniforms u;
    if (!site || !site->enabled || !IsSiteDisturbanceEnabled() || pxPerKm <= 0.0f)
        return u;
    float cx = res * 0.5f, cy = res * 0.5f;
    float workedR = site->workedRadiusKm * pxPerKm;
    float outerR = (site->workedRadiusKm + site->fadeKm) * pxPerKm;
    if (outerR < 2.0f) return u;             // site smaller than a pixel
    u.enabled = true;
    u.site[0] = cx; u.site[1] = cy; u.site[2] = workedR; u.site[3] = outerR;
    u.amp[0] = site->toneLevelAmount; u.amp[1] = site->levelAmount;
    u.amp[2] = site->undulationAmp; u.amp[3] = site->roughAmp;
    unsigned int s = seed ^ (0x9E3779B9u * (unsigned int)lvl) ^ 0x51ED270Bu;
    int n = 0;
    u.spots[n * 4 + 0] = cx; u.spots[n * 4 + 1] = cy;
    u.spots[n * 4 + 2] = site->coreRadiusKm * pxPerKm;
    u.spots[n * 4 + 3] = site->spotAmp * (Hash01(s) - 0.5f) * 2.0f;
    n++;
    int domes = std::min(site->domeCount, 8);
    for (int i = 0; i < domes; i++)
    {
        float ang = (90.0f - i * (360.0f / site->domeCount)) * DEG2RAD;
        float ring = site->ringRadiusKm * pxPerKm;
        u.spots[n * 4 + 0] = cx + ring * std::cos(ang);
        u.spots[n * 4 + 1] = cy - ring * std::sin(ang);
        u.spots[n * 4 + 2] = site->domeWorkKm * pxPerKm;
        u.spots[n * 4 + 3] = site->spotAmp * (Hash01(s + 17u * (i + 1)) - 0.5f) * 2.0f;
        n++;
    }
    u.spotCount = n;
    return u;
}

void BindHeight(Shader sh, RenderTexture2D& macro, RenderTexture2D& relief,
                float amp, float k, const SiteUniforms& su, float boulderCell,
                float boulderAmp, unsigned int salt,
                const float frame[4], float kmPerPx)
{
    SetTex(sh, "uMacro", macro.texture);
    SetTex(sh, "uRelief", relief.texture);
    SetF(sh, "uReliefOn", 0.0f);         // the district branch turns it on
    SetF(sh, "uAmp", amp);
    SetF(sh, "uK", k);
    TerrainTuning tune;
    // The GPU path takes no tuning of its own, so the global switch is how
    // the world stack reaches it -- the same switch the CPU chain reads.
    // Never claim the world stack on a profile whose shaders compile it to
    // a stub -- that would draw ground silently missing every crater.
    tune.subFloor = (IsSubFloorEnabled() && TerrainGpuCanSubFloor()) ? 1 : 0;
    if (g_dataFloorKm > 0.0) tune.subFloorKm = (float)g_dataFloorKm;
    float t[4] = {tune.grain, tune.undulation, tune.formRelief, 0.0f};
    SetV4(sh, "uTune", t);
    SetF(sh, "uSubOn", tune.subFloor ? 1.0f : 0.0f);
    SetF(sh, "uSubFloorKm", tune.subFloorKm);
    if (g_roughCfg[0] > 1.5f) SetTex(sh, "uRoughTex", g_roughTex);
    SetV4(sh, "uRoughFrame", g_roughFrame);
    SetV3(sh, "uRoughCfg", g_roughCfg[0], g_roughCfg[1], g_roughCfg[2]);
    SetF(sh, "uKmPerPxSub", kmPerPx);
    SetF(sh, "uHeightScaleM", 110.0f * kmPerPx * 1000.0f);
    float sub[4] = {tune.subRough, tune.subGrit, tune.subCraters, tune.popDensity};
    SetV4(sh, "uSub", sub);
    float pop[4] = {tune.dMin, tune.dMax, tune.rim, tune.rimWidth};
    SetV4(sh, "uPop", pop);
    float pop2[4] = {tune.ejecta, tune.floorFlat, (float)tune.cosineBowl, 0.0f};
    SetV4(sh, "uPop2", pop2);
    float cl[4] = {tune.clasts, tune.clastDensity, tune.clastPx, tune.popPx};
    SetV4(sh, "uClast", cl);
    SetV4(sh, "uSite", su.site);
    SetV4(sh, "uSiteAmp", su.amp);
    SetV4Array(sh, "uSpots", su.spots, 9);
    SetI(sh, "uSpotCount", su.spotCount);
    SetV2(sh, "uBoulder", boulderCell, boulderAmp);
    SetV4(sh, "uFrame", frame);
    SetF(sh, "uKmPerPx", kmPerPx);
    // The salt separates LAYERS and levels, nothing else. Where the
    // ground is no longer enters here: it enters through uWorldPx, which
    // is the whole point -- a seed keyed to the window would put
    // different detail on the same rock the moment the window moved.
    float v[2];
    SeedVec(salt, 3.0f, v);  SetV2(sh, "uSeedU", v[0], v[1]);
    SeedVec(salt, 11.0f, v); SetV2(sh, "uSeedG", v[0], v[1]);
    SeedVec(salt, 19.0f, v); SetV2(sh, "uSeedL", v[0], v[1]);
    SeedVec(salt, 29.0f, v); SetV2(sh, "uSeedF", v[0], v[1]);
    SeedVec(salt, 41.0f, v); SetV2(sh, "uSeedB", v[0], v[1]);
}

// The district's measured relief (relief.h) as the fused pass reads a height:
// height units (metres over 110 x the level's metres per pixel, the scale the
// hillshade's z-factor assumes), about the window's mean, packed 16-bit over
// R:G with zero at 0.5, and rows stored south first because the passes read
// through rtuv(), which flips them.
void UploadReliefHeights(const std::vector<float>& metres, int res, float kmPerPx)
{
    double mean = 0.0;
    for (float v : metres) mean += v;
    mean /= (double)metres.size();
    const double toUnits = 1.0 / (110.0 * kmPerPx * 1000.0);
    Image img = GenImageColor(res, res, BLANK);
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    unsigned char* p = (unsigned char*)img.data;
    for (int y = 0; y < res; y++)
    {
        unsigned char* row = p + (size_t)(res - 1 - y) * res * 4;
        const float* src = metres.data() + (size_t)y * res;
        for (int x = 0; x < res; x++)
        {
            double e = std::clamp((src[x] - mean) * toUnits + 0.5, 0.0, 1.0);
            double q = std::floor(e * 65535.0 + 0.5);
            double hi = std::floor(q / 256.0);
            row[x * 4 + 0] = (unsigned char)hi;
            row[x * 4 + 1] = (unsigned char)(q - hi * 256.0);
            row[x * 4 + 2] = 0;
            row[x * 4 + 3] = 255;
        }
    }
    if (G.reliefTex.id != 0) UnloadTexture(G.reliefTex);
    G.reliefTex = LoadTextureFromImage(img);
    SetTextureFilter(G.reliefTex, TEXTURE_FILTER_POINT);
    SetTextureWrap(G.reliefTex, TEXTURE_WRAP_CLAMP);
    UnloadImage(img);
}

// ---------------------------------------------------------------------------
// Path selection
// ---------------------------------------------------------------------------

int g_path = -1;
int g_gpuRes = 1024;
std::string g_pathWhy;
// What the probe measured for its 512 px chain, or -1 with no probe
// (COLONY_TERRAIN / ?terrain chose the path): the cost a window's size is
// scaled from.
double g_probeMs = -1.0;
// A window chain is built once, on the way into a level, while the flight
// hides it: it may take this long, and is built as big as that allows.
const double WINDOW_GPU_BUDGET_MS = 400.0;
// The same for a supersampled window, four times the work (relief.h).
const double SUPERSAMPLE_GPU_BUDGET_MS = 1000.0;

// One 512 px chain, timed to completion (the read-back is what forces
// the GPU to finish). A discrete GPU does it in a couple of
// milliseconds, an integrated one in ten or so, llvmpipe in over a
// hundred. Call it once untimed first: the mosaic decode and the
// shader compile are one-time costs, not the per-cell cost this
// decision is about.
double ProbeMs()
{
    TerrainGpuChain chain;
    double t0 = GetTime();
    if (!GenerateTerrainChainGPU(TERRAIN_REFERENCE_LAT, TERRAIN_REFERENCE_LON, 512,
                                 &chain, nullptr))
        return 1e9;
    void* px = rlReadTexturePixels(chain.color[2].texture.id, 512, 512,
                                   chain.color[2].texture.format);
    double ms = (GetTime() - t0) * 1000.0;
    if (px) RL_FREE(px);
    UnloadTerrainGpuChain(&chain);
    return ms;
}

// Measured once, the first time anyone asks. 256 is small enough that a
// slow machine is not punished for the question and big enough that the
// answer means something.
const int CPU_PROBE_RES = 256;
double g_cpuChainMs = -1.0;

// Doubling the resolution costs about 6x, not 4x -- see the table on
// TerrainCpuChainMs. Measured on one machine, but the superlinearity is
// the algorithm's (octaves and populations both grow), not that machine's.
const double CPU_CHAIN_EXPONENT = 2.6;

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

double TerrainCpuChainMs(int res)
{
    if (res < 1) return 0.0;
    if (g_cpuChainMs < 0.0)
    {
        TerrainChainFields f;
        double t0 = GetTime();
        bool ok = GenerateTerrainFields(TERRAIN_REFERENCE_LAT, TERRAIN_REFERENCE_LON,
                                        CPU_PROBE_RES, 25.0, &f, nullptr, 0.0);
        g_cpuChainMs = ok ? (GetTime() - t0) * 1000.0 : 0.0;
        if (ok)
            TraceLog(LOG_INFO, "TERRAIN: CPU chain %d px in %.0f ms",
                     CPU_PROBE_RES, g_cpuChainMs);
    }
    if (g_cpuChainMs <= 0.0) return 0.0;
    return g_cpuChainMs * std::pow((double)res / CPU_PROBE_RES,
                                   CPU_CHAIN_EXPONENT);
}

int TerrainCpuChainResFor(double budgetMs)
{
    double base = TerrainCpuChainMs(CPU_PROBE_RES);
    if (base <= 0.0) return 0;                  // nothing measured
    if (base > budgetMs) return 0;              // the floor already overruns
    double scale = std::pow(budgetMs / base, 1.0 / CPU_CHAIN_EXPONENT);
    int res = (int)(CPU_PROBE_RES * scale);
    return std::clamp(res - (res % 64), CPU_PROBE_RES, 2048);
}

// Whether this device's shaders can run the world-anchored regolith. GLSL
// ES 1.00 cannot: no uint, no bitwise operators, and a highp int only
// guaranteed to 2^16 where the lattice indices reach millions. The CPU
// path has no such limit, so a caller that needs the regolith asks this
// and stays off the GPU rather than doing without.
bool TerrainGpuCanSubFloor() { return Dialect() != DIALECT_100; }

bool TerrainGpuGlsl3() { return Dialect() != DIALECT_100; }

const char* TerrainGpuVertexShader()
{
    return (Dialect() == DIALECT_300ES) ? VS_300ES : nullptr;
}

const char* TerrainGpuFragmentPrefix()
{
    static const std::string p330 = std::string(PREFIX_330) + "#define GLSL3 1\n";
    static const std::string p300 = std::string(PREFIX_300ES) + "#define GLSL3 1\n";
    ShaderDialect d = Dialect();
    return (d == DIALECT_330) ? p330.c_str() : (d == DIALECT_300ES) ? p300.c_str() : PREFIX_100;
}

bool TerrainChainOnGpu()
{
    const bool gpuKeepsTheRegolith = !IsSubFloorEnabled() || TerrainGpuCanSubFloor();
    return gpuKeepsTheRegolith && (GetTerrainPath() == TERRAIN_PATH_GPU);
}

TerrainPath GetTerrainPath()
{
    if (g_path >= 0) return (TerrainPath)g_path;

    const char* env = std::getenv("COLONY_TERRAIN");
    const char* envName = "COLONY_TERRAIN";
#if defined(PLATFORM_WEB) || defined(__EMSCRIPTEN__)
    // A browser has no environment: ?terrain=cpu|gpu is the same switch.
    // It is how a test puts a software-rendered browser on the GPU path
    // that a real device's browser takes.
    if (!env)
    {
        int v = EM_ASM_INT({
            var m = /[?&]terrain=(cpu|gpu)/.exec(window.location.search);
            return m ? (m[1] == 'gpu' ? 2 : 1) : 0;
        });
        if (v != 0) env = (v == 2) ? "gpu" : "cpu";
        envName = "?terrain";
    }
#endif
    if (env && (std::strcmp(env, "cpu") == 0 || std::strcmp(env, "CPU") == 0))
    {
        g_path = TERRAIN_PATH_CPU;
        g_pathWhy = std::string(envName) + "=cpu";
    }
    else if (env && (std::strcmp(env, "gpu") == 0 || std::strcmp(env, "GPU") == 0))
    {
        g_path = InitGpu() ? TERRAIN_PATH_GPU : TERRAIN_PATH_CPU;
        g_pathWhy = std::string(envName) + (InitGpu() ? "=gpu" : "=gpu, but shaders failed");
    }
    else
    {
        // The browser used to skip the probe on the grounds that WebGL
        // means a real GPU. It does not: under SwiftShader -- locked-down
        // machines, some phones in power saving -- WebGL is a rasteriser
        // running on the CPU, and site-ground-texture.md 3.2 measured a
        // 2048 chain there at 44 SECONDS with nothing to catch it. Every
        // platform measures now. The probe costs what it finds: about
        // 22 ms twice on a real GPU, and a second or so twice on
        // SwiftShader, which is the price of not discovering that later.
        if (!InitGpu())
        {
            g_path = TERRAIN_PATH_CPU;
            g_pathWhy = "shaders failed to build";
        }
        else
        {
            ProbeMs();                       // warm: mosaic, shaders, targets
            double ms = ProbeMs();
            g_probeMs = ms;
            // Tiers: a chain that costs a frame or less can be built at
            // 1024 (four times the work) and still prefetch one
            // neighbour per frame without a visible hitch; a modest GPU
            // stays at 512; anything slower is a rasterizer on the CPU,
            // where the threaded path wins.
            double gpuLimitMs = 40.0;
#if defined(PLATFORM_WEB) || defined(__EMSCRIPTEN__)
            // Not in a browser: there the CPU path is one thread that
            // stops the page for its whole cost, 470 ms for a 512 chain on
            // the machine that timed SwiftShader's GPU chain at 3500. Since
            // WebGL2 the probe draws the regolith too, and a GPU it takes
            // past 40 ms is still several times faster than that CPU --
            // sending it there built the site level at 512 px, blurred. So
            // the browser keeps the GPU unless it is the slower of the two.
            if (ms > gpuLimitMs)
                gpuLimitMs = std::max(gpuLimitMs, TerrainCpuChainMs(512));
#endif
            if (ms <= 12.0) { g_path = TERRAIN_PATH_GPU; g_gpuRes = 1024; }
            else if (ms <= gpuLimitMs) { g_path = TERRAIN_PATH_GPU; g_gpuRes = 512; }
            else g_path = TERRAIN_PATH_CPU;
            g_pathWhy = TextFormat("512 px chain in %.1f ms", ms);
            if (gpuLimitMs > 40.0)
                g_pathWhy += TextFormat(", on the CPU %.0f ms", gpuLimitMs);
        }
    }
    TraceLog(LOG_INFO, "TERRAIN: %s path (%s), %d px",
             GetTerrainPathName(), g_pathWhy.c_str(),
             GetTerrainPathResolution());
    return (TerrainPath)g_path;
}

const char* GetTerrainPathName()
{
    return (GetTerrainPath() == TERRAIN_PATH_GPU) ? "GPU" : "CPU";
}

int TerrainGpuWindowRes(int screenWidth)
{
    const char* env = std::getenv("COLONY_TERRAIN_RES");
    if (env)
    {
        int r = std::atoi(env);
        if (r >= 256 && r <= 2048) return r;
    }
    GetTerrainPath();                       // the probe sets g_probeMs
    int want = (screenWidth + 63) / 64 * 64;
    // The GPU's cost grows with the area: a chain N px across costs the
    // probe's time times (N/512)^2. A fixed 1024 cap for anything over
    // 12 ms built a laptop's site level at 1024 on a 1280 screen (38 ms
    // probe, 2026-09-24), where 1280 would have taken about 240 ms.
    int cap = 2048;
    if (g_probeMs > 0.0)
    {
        double fits = 512.0 * std::sqrt(WINDOW_GPU_BUDGET_MS / g_probeMs);
        cap = std::clamp((int)fits / 64 * 64, 512, 2048);
    }
    return std::clamp(want, 512, cap);
}

int TerrainGpuSupersampledWindowRes(int screenWidth)
{
    static_assert(DISTRICT_SUPERSAMPLE == 2, "TerrainGpuHalve halves; a ratio of 2 is what it builds for");
    const char* env = std::getenv("COLONY_TERRAIN_RES");
    if (env)
    {
        int r = std::atoi(env);
        if (r >= 256 && r <= 2048) return r * 2;
    }
    GetTerrainPath();                       // the probe sets g_probeMs
    int want = (screenWidth * 2 + 127) / 128 * 128;
    int cap = 3072;
    if (g_probeMs > 0.0)
    {
        double fits = 512.0 * std::sqrt(SUPERSAMPLE_GPU_BUDGET_MS / g_probeMs);
        cap = std::clamp((int)fits / 128 * 128, 1024, 3072);
    }
    return std::clamp(want, 1024, cap);
}

int GetTerrainPathResolution()
{
    if (GetTerrainPath() == TERRAIN_PATH_CPU) return 512;
    // COLONY_TERRAIN_RES overrides the GPU resolution (256..2048), for
    // trying a phone's budget on a desktop or a desktop's on llvmpipe.
    const char* env = std::getenv("COLONY_TERRAIN_RES");
    if (env)
    {
        int r = std::atoi(env);
        if (r >= 256 && r <= 2048) return r;
    }
#if defined(PLATFORM_WEB) || defined(__EMSCRIPTEN__)
    return 512;
#else
    return g_gpuRes;
#endif
}

// outFields, when given, replaces the last level's relight and colour
// with the unlit fields pass and reads the result back. Every level above
// it is still lit, because the next one down is a crop of its output.
static bool RunChainGPU(double latDeg, double lonDeg, int res,
                        TerrainGpuChain* out,
                        const TerrainSiteDisturbance* site,
                        const TerrainChainSpans* spans,
                        TerrainChainFields* outFields)
{
    if (!out || res < 64) return false;
    if (!InitGpu() || !EnsureScratch(res)) return false;

    TerrainChainSpans game;
    const TerrainChainSpans& ladder = spans ? *spans : game;
    const int levelCount = std::clamp(ladder.count, 1,
                                      TERRAIN_CHAIN_MAX_LEVELS);
    out->levels = levelCount;

    // Built for the WIDEST rung, so every rung below samples inside it.
    if (IsSubFloorEnabled() && TerrainGpuCanSubFloor())
    {
        double floorKm = (g_dataFloorKm > 0.0) ? g_dataFloorKm
                                               : TerrainTuning{}.subFloorKm;
        UploadRoughField(latDeg, lonDeg, ladder.km[0], floorKm);
    }
    else ReleaseRoughTexture();

    TerrainMacroCrop crop;
    if (!GetTerrainMacroCrop(latDeg, lonDeg, &crop, ladder.km[0]))
    {
        // No mosaic: the CPU path's flat grey, so the views still draw.
        for (int i = 0; i < levelCount; i++)
        {
            out->color[i] = MakeTarget(res, res, true);
            BeginTextureMode(out->color[i]);
            ClearBackground(Color{40, 40, 48, 255});
            EndTextureMode();
        }
        return true;
    }

    double t0 = GetTime();
    SavedGl saved = SaveGl();

    if (G.cropTex.id != 0) UnloadTexture(G.cropTex);
    G.cropTex = LoadTextureFromImage(crop.image);
    SetTextureFilter(G.cropTex, TEXTURE_FILTER_POINT);
    SetTextureWrap(G.cropTex, TEXTURE_WRAP_CLAMP);
    int cropW = crop.image.width, cropH = crop.image.height;
    const float cropWin[4] = {crop.originX, crop.originY,
                              crop.spanX, crop.spanY};
    UnloadImage(crop.image);

    // Level geometry, as GenerateChainInternal has it.
    const float k = res / 300.0f;
    const float* levelSpanKm = ladder.km;
    double spanDeg[TERRAIN_CHAIN_MAX_LEVELS] = {};
    for (int i = 0; i < levelCount; i++)
        spanDeg[i] = levelSpanKm[i] / MOON_KM_PER_DEG;
    const float SECT_SITE_SCALE = 0.63f;
    TerrainSiteDisturbance sectSite;
    const TerrainSiteDisturbance* siteFor[TERRAIN_CHAIN_MAX_LEVELS] =
        {site, site, site};
    if (site)
    {
        sectSite = *site;
        sectSite.ringRadiusKm *= SECT_SITE_SCALE;
        sectSite.coreRadiusKm *= SECT_SITE_SCALE;
        sectSite.domeWorkKm *= SECT_SITE_SCALE;
        sectSite.workedRadiusKm *= SECT_SITE_SCALE;
        sectSite.fadeKm *= SECT_SITE_SCALE;
        for (int i = 0; i < levelCount; i++)
            if (levelSpanKm[i] <= 5.0f + 1e-3f) siteFor[i] = &sectSite;
    }
    TerrainTuning tune;

    for (int i = 0; i < levelCount; i++)
        out->color[i] = MakeTarget(res, res, true);

    // The district level: the moon's measured relief instead of the
    // synthesizer, when the tiles are there (relief.h). A window, so one
    // level and no site.
    std::vector<float> reliefM;
    const bool useRelief = levelCount == 1 && site == nullptr
                        && ladder.km[0] >= RELIEF_MIN_SPAN_KM
                        && ReliefWindowM(latDeg, lonDeg, ladder.km[0], res, &reliefM);
    if (useRelief)
        UploadReliefHeights(reliefM, res, (float)(ladder.km[0] / (double)res));

    RenderTexture2D* lumPrev = &G.L0;
    RenderTexture2D* lumCur = &G.L1;
    for (int lvl = 0; lvl < levelCount; lvl++)
    {
        // 1. The macro: WAC crop upsampled, or the level above's centre.
        if (lvl == 0)
        {
            Pass(G.macroSh, G.A, [&]() {
                SetTex(G.macroSh, "uCrop", G.cropTex);
                SetV2(G.macroSh, "uCropSize", (float)cropW, (float)cropH);
                float w[4] = {cropWin[0], cropWin[1], cropWin[2], cropWin[3]};
                SetV4(G.macroSh, "uCropWin", w);
            });
        }
        else
        {
            // Exact bounds, as GenerateChainInternal has them: rounding
            // to whole pixels of the level above made a level cover
            // 4.98 km where it claimed 5.
            double frac = spanDeg[lvl] / spanDeg[lvl - 1];
            double half = frac * res / 2.0;
            Pass(G.cropSh, G.A, [&]() {
                SetTex(G.cropSh, "uSrc", lumPrev->texture);
                SetV2(G.cropSh, "uLoFrac", (float)(res / 2.0 - half),
                      (float)(2.0 * half / res));
            });
            Blur(G.A, G.A, G.B, 0.6f * k);
        }

        // 2. Unsharp mask (plus the adaptive contrast on level 0).
        RenderTexture2D& wide = Blur(G.A, G.D, G.B, 5.0f * k);
        Pass(G.sharpenSh, G.C, [&]() {
            SetTex(G.sharpenSh, "uSrc", G.A.texture);
            SetTex(G.sharpenSh, "uBlur", wide.texture);
            if (lvl == 0) SetV3(G.sharpenSh, "uGainMid", crop.gain, crop.mid, 1.0f);
            else SetV3(G.sharpenSh, "uGainMid", 1.0f, 0.5f, 0.0f);
        });

        // 3. The relief proxy: the macro smoothed. With measured relief
        //    it is the albedo instead: blurred until the light the mosaic
        //    was photographed under is gone, so the relief's is the only
        //    light on the ground (RELIEF_ALBEDO_BLUR_KM).
        float reliefBlurPx = (float)(RELIEF_ALBEDO_BLUR_KM * res / levelSpanKm[lvl]);
        RenderTexture2D& relief = Blur(G.C, G.D, G.B, useRelief ? reliefBlurPx : 2.5f * k);
        RenderTexture2D& tone = useRelief ? relief : G.C;

        // 4. Site geometry and its means; boulders on the sect level.
        float pxPerKm = (float)res / levelSpanKm[lvl];
        unsigned int lvlSalt = 0x9E3779B9u * (unsigned int)(lvl + 1);

        // This level's geographic extent, the same one MakeNoiseFrame
        // builds for the CPU path and the same CropMacro cuts: spanKm
        // north-south, widened by 1/cos so the window is square on the
        // ground. The shader turns it into a per-pixel world position.
        const double D2R = 3.14159265358979323846 / 180.0;
        double latSpanDeg = levelSpanKm[lvl] / MOON_KM_PER_DEG;
        double lonSpanDeg = latSpanDeg
                          / std::max(0.2, std::cos(latDeg * D2R));
        float frame[4] = {
            (float)(latDeg + latSpanDeg * 0.5),
            (float)(-latSpanDeg / (double)res),
            (float)(lonDeg - lonSpanDeg * 0.5),
            (float)(lonSpanDeg / (double)res)
        };
        float kmPerPx = (float)(levelSpanKm[lvl] / (double)res);

        SiteUniforms su = BuildSite(siteFor[lvl], res, pxPerKm, lvlSalt, lvl);
        float boulderCell = 0.0f, boulderAmp = 0.0f;
        if (levelSpanKm[lvl] <= 5.0f + 1e-3f)
        {
            int count = (int)(120 * k * k * tune.boulders);
            if (count > 0)
            {
                boulderCell = std::max(2.0f, (float)res / std::sqrt((float)count));
                boulderAmp = 0.010f * tune.boulderAmp;
            }
        }
        float amp = useRelief ? 0.0f : 1.0f + 0.7f * lvl;
        if (su.enabled)
        {
            Pass(G.meansSh, G.means, [&]() {
                SetF(G.meansSh, "uRes", (float)res);   // the grid spans the macro, not the 1x1 target
                BindHeight(G.meansSh, G.C, relief, amp, k, su,
                           boulderCell, boulderAmp, lvlSalt,
                           frame, kmPerPx);
            });
        }

        // 5. The fused relight -- or, on the last level of a fields
        //    run, the two fields instead, which skips the shadow march.
        if (outFields && lvl == levelCount - 1)
        {
            Pass(G.fieldsSh, out->color[lvl], [&]() {
                BindHeight(G.fieldsSh, tone, relief, amp, k, su,
                           boulderCell, boulderAmp, lvlSalt,
                           frame, kmPerPx);
                if (useRelief)
                {
                    SetTex(G.fieldsSh, "uHeightTex", G.reliefTex);
                    SetF(G.fieldsSh, "uReliefOn", 1.0f);
                }
                SetTex(G.fieldsSh, "uMeans", G.means.texture);
                float v[2];
                SeedVec(lvlSalt, 53.0f, v);
                SetV2(G.fieldsSh, "uSeedS", v[0], v[1]);
            });

            Image img = LoadImageFromTexture(out->color[lvl].texture);
            if (img.data == nullptr) { RestoreGl(saved); return false; }
            ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
            const unsigned char* px = (const unsigned char*)img.data;
            outFields->height.resize((size_t)res * res);
            outFields->albedo.resize((size_t)res * res);
            for (size_t i = 0; i < outFields->height.size(); i++)
            {
                float q = (float)px[i * 4 + 0] * 256.0f + (float)px[i * 4 + 1];
                outFields->height[i] = q / 65535.0f - 0.5f;
                outFields->albedo[i] = px[i * 4 + 2] / 255.0f;
            }
            UnloadImage(img);
            break;
        }

        // The height field, once, when the world stack is on. The fused
        // pass reads it instead of rebuilding the height 69 times a pixel.
        if (IsSubFloorEnabled() && !useRelief)
        {
            Pass(G.hpackSh, G.H, [&]() {
                BindHeight(G.hpackSh, G.C, relief, amp, k, su,
                           boulderCell, boulderAmp, lvlSalt,
                           frame, kmPerPx);
                SetTex(G.hpackSh, "uMeans", G.means.texture);
            });
        }

        Pass(G.fusedSh, *lumCur, [&]() {
            BindHeight(G.fusedSh, tone, relief, amp, k, su,
                       boulderCell, boulderAmp, lvlSalt,
                       frame, kmPerPx);
            SetTex(G.fusedSh, "uHeightTex", useRelief ? G.reliefTex : G.H.texture);
            if (useRelief) SetF(G.fusedSh, "uReliefOn", 1.0f);
            SetTex(G.fusedSh, "uMeans", G.means.texture);
            SetF(G.fusedSh, "uShadowSteps", (float)(int)(22.0f * k / 1.5f));
            float v[2];
            SeedVec(lvlSalt, 53.0f, v);
            SetV2(G.fusedSh, "uSeedS", v[0], v[1]);
        });

        // 6. Colour.
        Pass(G.rampSh, out->color[lvl], [&]() {
            SetTex(G.rampSh, "uSrc", lumCur->texture);
        });

        std::swap(lumPrev, lumCur);
    }

    RestoreGl(saved);
    TraceLog(LOG_INFO, "TERRAIN: GPU chain at (%.3f, %.3f) %d px%s submitted in %.1f ms",
             latDeg, lonDeg, res, useRelief ? ", real relief," : "",
             (GetTime() - t0) * 1000.0);
    return true;
}

bool GenerateTerrainChainGPU(double latDeg, double lonDeg, int res,
                             TerrainGpuChain* out,
                             const TerrainSiteDisturbance* site,
                             const TerrainChainSpans* spans)
{
    return RunChainGPU(latDeg, lonDeg, res, out, site, spans, nullptr);
}

bool GenerateTerrainFieldsGPU(double latDeg, double lonDeg, int res,
                              double spanKm, TerrainChainFields* out,
                              const TerrainSiteDisturbance* site,
                              double dataFloorKm)
{
    if (!out || res < 8 || spanKm <= 0.0) return false;
    TerrainChainSpans ladder = TerrainChainSpansForWindow(spanKm);
    TerrainGpuChain chain = {};
    g_dataFloorKm = dataFloorKm;
    bool ok = RunChainGPU(latDeg, lonDeg, res, &chain, site, &ladder, out);
    g_dataFloorKm = 0.0;
    UnloadTerrainGpuChain(&chain);
    if (!ok || out->height.empty()) return false;
    out->res = res;
    // The same factor the CPU fills in, and for the same reason: it is
    // the scale at which the chain's own hillshade treats this field as
    // terrain. See GenerateTerrainFields.
    out->heightScaleM = 110.0f * (float)(spanKm * 1000.0 / res);
    return true;
}

// ---------------------------------------------------------------------------
// The one surface (phase 1 of the ladder overhaul; relief.h GroundStyle)
// ---------------------------------------------------------------------------
//
// A window drawn from ONE model of the ground, a function of place and
// scale only, instead of a chain built for the window: so the site is the
// district's own ground seen closer, not a second synthesis of it.
//
//   height  the measured relief (relief.h: LOLA + Kaguya stereo, 237 m),
//           cubic between samples, plus what was not measured: fractal
//           relief scaled by how rough the measured ground nearby is, and
//           a crater population from 400 m down. Each wavelength fades in
//           between four and two pixels, so detail arrives with the zoom.
//   albedo  the mosaic blurred 2.5 km (its photographed light removed),
//           with a fine mottle and the halos of fresh craters.
//   light   the chain's sun (north-west, 35 deg): lunar-Lambert relative
//           to flat ground, cast shadows marched along the sun, relief
//           drawn 1.6x steep.
//
// Every lattice is the Moon's: anchored to x = lon * K * cos(lat),
// y = lat * K (km), its origin at the window's centre computed here in
// double, so a float in the shader only holds an offset in view.
// Prototype and numbers: tools/onesurface/README.md.

namespace
{

const char* FS_SURFACE = R"GLSL(
uniform sampler2D uHD;       // measured height, packed 16-bit R:G, row 0 north
uniform vec2 uHDSize;
uniform float uHMean, uHScale;
uniform sampler2D uAlb;      // albedo, row 0 north, bilinear
uniform sampler2D uRough;    // roughness, metres / 255
uniform float uDataOver;     // data extent / window span
uniform float uSpan;         // window, km (square)
uniform vec2 uLatLonC;       // window centre, degrees
uniform vec2 uLatLonSpan;    // window, degrees
uniform vec3 uSun;           // x east, y north, z up
uniform vec2 uNoiseO[14];
uniform vec2 uCratO[12];
uniform float uFloorKm;      // what the measured relief resolves, km
uniform vec2 uMottO[8];

const float KMDEG = 30.32268;
const float D2R = 0.017453292519943295;
const float EXAG = 1.6;      // relief drawn this much steeper than measured

uvec2 pcg2d(uvec2 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * 1664525u; v.y += v.x * 1664525u;
    v = v ^ (v >> 16u);
    v.x += v.y * 1664525u; v.y += v.x * 1664525u;
    v = v ^ (v >> 16u);
    return v;
}
vec4 rnd4(ivec2 c, uint salt)
{
    uvec2 a = pcg2d(uvec2(c & 4095) + uvec2(salt * 7919u, salt * 104729u));
    uvec2 b = pcg2d(a ^ uvec2(0x9E3779B9u, 0x85EBCA6Bu));
    return vec4(a, b) * (1.0 / 4294967295.0);
}
float gnoise(vec2 q, uint salt)
{
    vec2 fl = floor(q);
    ivec2 i = ivec2(fl);
    vec2 f = q - fl;
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = dot(rnd4(i, salt).xy * 2.0 - 1.0, f);
    float b = dot(rnd4(i + ivec2(1, 0), salt).xy * 2.0 - 1.0, f - vec2(1.0, 0.0));
    float c = dot(rnd4(i + ivec2(0, 1), salt).xy * 2.0 - 1.0, f - vec2(0.0, 1.0));
    float d = dot(rnd4(i + ivec2(1, 1), salt).xy * 2.0 - 1.0, f - vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

// The world's km from the window's centre to a point of the window
// (wf: 0..1 across, row 0 north).
vec2 WorldOffset(vec2 wf)
{
    float dLat = (0.5 - wf.y) * uLatLonSpan.x;
    float dLon = (wf.x - 0.5) * uLatLonSpan.y;
    float lat = uLatLonC.x + dLat;
    float dx = dLon * cos(lat * D2R)
             - 2.0 * uLatLonC.y * sin((lat + uLatLonC.x) * 0.5 * D2R) * sin(dLat * 0.5 * D2R);
    return vec2(dx, dLat) * KMDEG;
}

float HDtexel(ivec2 t)
{
    t = clamp(t, ivec2(0), ivec2(uHDSize) - 1);
    vec4 c = texelFetch(uHD, t, 0);
    float v = (floor(c.r * 255.0 + 0.5) * 256.0 + floor(c.g * 255.0 + 0.5)) / 65535.0;
    return uHMean + (v - 0.5) * 2.0 * uHScale;
}
vec2 DataPx(vec2 wf) { return (0.5 + (wf - 0.5) / uDataOver) * uHDSize - 0.5; }
float Hdata(vec2 wf)
{
    vec2 p = DataPx(wf);
    vec2 fl = floor(p);
    ivec2 i = ivec2(fl);
    vec2 t = p - fl;
    return mix(mix(HDtexel(i), HDtexel(i + ivec2(1, 0)), t.x),
               mix(HDtexel(i + ivec2(0, 1)), HDtexel(i + ivec2(1, 1)), t.x), t.y);
}

// The impact population below what was measured: the chain's design
// (terrain_synthesis.cpp, CraterPopulation), in the Moon's km. Bands of
// sizes halving from just above the data's floor, each a jittered world
// lattice whose crater diameters overlap the next band's, so the sizes
// are one power law with no size of their own. Most craters are old and
// soft: shallow cosine dishes, no rim, out of round; the few fresh ones are
// deep, rimmed and bright-haloed. A slow density field leaves some ground busy
// and some nearly clean. Deepest bowl wins within a band (a saturated field
// summed digs runaway pits); rims add.
//
// The stand-in this replaced drew every crater as a crisp parabola with a
// rim and one in sixteen black-floored: at the site they read as bubbles
// pasted on, and none of them were in the district (playtest 2026-12-18).
// Each crater's relief fades in as it grows from three to eight pixels
// across, so the district already shows the biggest of what the site shows.
// Height (m) and albedo factor.
float Cluster(ivec2 cc, uint salt)
{
    // Value noise sixteen cells wide, periodic with the hash's 4096 so a
    // window either side of the lattice's wrap agrees.
    vec2 p = (vec2(cc & 4095) + 0.5) / 16.0;
    vec2 fl = floor(p);
    ivec2 i = ivec2(fl);
    vec2 f = p - fl;
    f = f * f * (3.0 - 2.0 * f);
    float a = rnd4(i & 255, salt).x, b = rnd4((i + ivec2(1, 0)) & 255, salt).x;
    float c = rnd4((i + ivec2(0, 1)) & 255, salt).x, d = rnd4((i + ivec2(1, 1)) & 255, salt).x;
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
float DishProfile(float r)
{
    // Flat at the floor and tangent at the rim: a parabola meets the plain
    // in a crease, which a hillshade draws as a black circle round every
    // crater (CraterProfile in terrain_synthesis.cpp).
    const float FLAT = 0.2;
    if (r <= FLAT) return -1.0;
    float u = (r - FLAT) / (1.0 - FLAT);
    return -0.5 * (1.0 + cos(3.14159265 * u));
}
vec2 Craters(vec2 w, float fp)
{
    const float DENSITY = 0.42, D_MIN = 0.02, D_MAX = 0.19, RIM = 0.34, RIM_W = 0.16, EJECTA = 0.55;
    float h = 0.0, a = 1.0;
    float band = uFloorKm * 1.4;
    float invW = 1.0 / (2.0 * RIM_W * RIM_W);
    for (int b = 0; b < 12; b++)
    {
        float cell = band / 0.55;
        if (cell < 1.5 * fp) break;                 // its biggest under 1.5 pixels
        float fw = clamp(log2(uFloorKm * 2.0 / band) / 1.5, 0.0, 1.0);
        vec2 q = uCratO[b] + w / cell;
        vec2 fl = floor(q);
        ivec2 ci = ivec2(fl);
        float bowl = 0.0;
        for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
        {
            ivec2 cc = ci + ivec2(dx, dy);
            vec4 r = rnd4(cc, uint(100 + b));
            if (r.x > DENSITY * (0.2 + 0.8 * Cluster(cc, uint(300 + b)))) continue;
            float D = cell * (0.30 + 0.70 * r.w);
            // Relief from three pixels across, the halo from one and a
            // half: a crater at the edge of resolution is a bright speck in
            // a photograph, not a dark one.
            float vis = fw * smoothstep(3.0 * fp, 8.0 * fp, D);
            float seen = fw * smoothstep(1.5 * fp, 4.0 * fp, D);
            if (seen <= 0.0) continue;
            vec2 at = fl + vec2(dx, dy) + 0.12 + 0.76 * r.yz;
            vec4 r2 = rnd4(cc, uint(200 + b));
            // Not circles: a slight ellipse and a wobble of the rim, which
            // is most of what tells a crater from a bubble.
            vec2 v = (q - at) * cell / (0.5 * D);
            float ang = r2.y * 6.2831853;
            vec2 ax = vec2(cos(ang), sin(ang));
            v = vec2(dot(v, ax), dot(v, vec2(-ax.y, ax.x)) * (1.0 + 0.22 * r2.z));
            float th = atan(v.y, v.x);
            float d = length(v) * (1.0 + 0.05 * sin(3.0 * th + 6.2831853 * r2.w)
                                       + 0.035 * sin(5.0 * th + 17.0 * r2.w));
            if (d >= 1.0 + EJECTA) continue;
            // Gardened ground: three in four craters are dimples, about
            // one in thirty fresh (age^8).
            float age = r2.x;
            float a2 = age * age, a4 = a2 * a2;
            float fresh = a4 * a4;
            float depth = vis * D * 1000.0 * mix(D_MIN, D_MAX, fresh);
            if (d < 1.0) bowl = min(bowl, DishProfile(d) * depth);
            float t = d - 1.0;
            float rise = exp(-t * t * invW);
            if (t > 0.0)
            {
                float x = min(1.0, t / EJECTA);
                rise = 0.55 * rise + 0.45 * (1.0 - x * x * (3.0 - 2.0 * x));
            }
            h += depth * RIM * fresh * rise;
            // Fresh ejecta is immature regolith: bright, out to about a
            // radius past the rim, fading as the crater ages.
            float halo = 0.32 * smoothstep(0.45, 1.0, fresh) * seen;
            if (halo > 0.0) a *= 1.0 + halo * (1.0 - smoothstep(0.6, 2.0, d));
        }
        h += bowl;
        band *= 0.5;
    }
    return vec2(h, a);
}

float H(vec2 wf, float fp)
{
    float h = Hdata(wf);
    vec2 w = WorldOffset(wf);
    float rough = TEX(uRough, 0.5 + (wf - 0.5) / uDataOver).r * 255.0;
    float lam = 0.48, amp = 0.35 * rough;
    for (int k = 0; k < 14; k++)
    {
        float wt = smoothstep(2.0 * fp, 4.0 * fp, lam);
        if (wt <= 0.0) break;
        h += amp * wt * (k == 0 ? 0.5 : 1.0) * gnoise(uNoiseO[k] + w / lam, uint(k + 1));
        lam *= 0.5;
        amp *= 0.56;
    }
    // The craters are drawn at their own depth: the exaggeration is for
    // the measured relief, which its 237 m samples flatten.
    return h + Craters(w, fp).x / EXAG;
}

void main()
{
    // In image order, north in row 0, as the chain's last passes leave
    // their targets: the window is drawn with an unflipped source rect.
    // Unflipped here it came out upside down -- Triesnecker 18 km south of
    // a cursor it stands 42 km north of (2026-12-18).
    vec2 wf = vec2(fragTexCoord.x, 1.0 - fragTexCoord.y);
    float fp = uSpan / uRes;                    // km per pixel
    float e = 1.0 / uRes;                       // one pixel, as a fraction

    float h0 = H(wf, fp);
    float hx = H(wf + vec2(e, 0.0), fp);
    float hy = H(wf - vec2(0.0, e), fp);        // north is up the rows
    vec3 n = normalize(vec3(-EXAG * (hx - h0) / (fp * 1000.0),
                            -EXAG * (hy - h0) / (fp * 1000.0), 1.0));

    vec2 s2 = normalize(uSun.xy);
    float tanE = uSun.z / length(uSun.xy);
    float occ = 0.0;
    float t = 1.5 * fp;
    for (int i = 0; i < 26; i++)
    {
        if (t > 60.0) break;
        vec2 at = wf + vec2(s2.x, -s2.y) * (t / uSpan);
        if (abs(at.x - 0.5) > 0.5 * uDataOver || abs(at.y - 0.5) > 0.5 * uDataOver) break;
        float cone = max(fp, t * 0.06);
        float hs = H(at, cone);
        occ = max(occ, (hs - (h0 + t * 1000.0 * tanE / EXAG)) / (t * 1000.0 * 0.06 + 1.0));
        t *= 1.32;
    }
    float lit = 1.0 - smoothstep(0.0, 1.0, occ);

    float mu0 = max(dot(n, uSun), 0.0) * lit;
    float flat0 = uSun.z;
    float shade = (mu0 / (mu0 + 1.0)) / (flat0 / (flat0 + 1.0));

    vec2 w = WorldOffset(wf);
    float alb = TEX(uAlb, 0.5 + (wf - 0.5) / uDataOver).r;
    float m = 0.0, lam = 2.0, a = 0.05;
    for (int k = 0; k < 8; k++)
    {
        float wt = smoothstep(2.0 * fp, 4.0 * fp, lam);
        if (wt <= 0.0) break;
        m += a * wt * gnoise(uMottO[k] + w / lam, uint(40 + k));
        lam *= 0.5;
        a *= 0.8;
    }
    alb *= (1.0 + m) * Craters(w, fp).y;
    float v = clamp(alb * shade * 0.84 + 0.02, 0.0, 1.0);
    v = mix(v, v * v * (3.0 - 2.0 * v), 0.35);
    OUT = vec4(clamp(v * vec3(1.0, 0.975, 0.94), 0.0, 1.0), 1.0);
}
)GLSL";

Shader g_surfaceSh = {};
bool g_surfaceTried = false;

// Box blur, separable, three passes (about a Gaussian), edges clamped.
void BoxBlur3(std::vector<float>& f, int w, int h, int r)
{
    if (r < 1) return;
    std::vector<float> tmp(f.size());
    for (int pass = 0; pass < 3; pass++)
    {
        for (int y = 0; y < h; y++)
        {
            const float* row = f.data() + (size_t)y * w;
            double acc = 0.0;
            for (int x = -r; x <= r; x++) acc += row[std::clamp(x, 0, w - 1)];
            for (int x = 0; x < w; x++)
            {
                tmp[(size_t)y * w + x] = (float)(acc / (2 * r + 1));
                acc += row[std::min(x + r + 1, w - 1)] - row[std::max(x - r, 0)];
            }
        }
        for (int x = 0; x < w; x++)
        {
            double acc = 0.0;
            for (int y = -r; y <= r; y++) acc += tmp[(size_t)std::clamp(y, 0, h - 1) * w + x];
            for (int y = 0; y < h; y++)
            {
                f[(size_t)y * w + x] = (float)(acc / (2 * r + 1));
                acc += tmp[(size_t)std::min(y + r + 1, h - 1) * w + x]
                     - tmp[(size_t)std::max(y - r, 0) * w + x];
            }
        }
    }
}

// A square grid resampled to another size with a cubic B-spline, on
// coefficients half-way to interpolating (the full prefilter brings up the
// relief tiles' 8 px JPEG blocks; none blurs the relief a sample).
std::vector<float> SplineResample(const std::vector<float>& m, int n, int out)
{
    std::vector<float> c = m;
    const double z = std::sqrt(3.0) - 2.0;
    auto line = [&](float* p, int len, int stride)
    {
        std::vector<double> v(len);
        for (int k = 0; k < len; k++) v[k] = p[(size_t)k * stride];
        double zk = z, sum = v[0];
        for (int k = 1; k < std::min(len, 24); k++) { sum += zk * v[k]; zk *= z; }
        v[0] = sum;
        for (int k = 1; k < len; k++) v[k] += z * v[k - 1];
        v[len - 1] = (z / (z * z - 1.0)) * (v[len - 1] + z * v[len - 2]);
        for (int k = len - 2; k >= 0; k--) v[k] = z * (v[k + 1] - v[k]);
        for (int k = 0; k < len; k++) p[(size_t)k * stride] = (float)(0.5 * (6.0 * v[k] + p[(size_t)k * stride]));
    };
    for (int y = 0; y < n; y++) line(c.data() + (size_t)y * n, n, 1);
    for (int x = 0; x < n; x++) line(c.data() + x, n, n);

    auto weights = [](double f, double w[4])
    {
        double g = 1.0 - f;
        w[0] = g * g * g / 6.0;
        w[1] = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
        w[2] = (1.0 + 3.0 * f + 3.0 * f * f - 3.0 * f * f * f) / 6.0;
        w[3] = f * f * f / 6.0;
    };
    // Rows first (n x out), then columns (out x out).
    std::vector<float> rows((size_t)n * out), res((size_t)out * out);
    std::vector<int> i0(out);
    std::vector<double> ws((size_t)out * 4);
    for (int x = 0; x < out; x++)
    {
        double s = (x + 0.5) * n / out - 0.5;
        int i = (int)std::floor(s);
        i0[x] = i;
        weights(s - i, &ws[(size_t)x * 4]);
    }
    for (int y = 0; y < n; y++)
    {
        const float* src = c.data() + (size_t)y * n;
        for (int x = 0; x < out; x++)
        {
            double acc = 0.0;
            for (int k = 0; k < 4; k++) acc += ws[(size_t)x * 4 + k] * src[std::clamp(i0[x] - 1 + k, 0, n - 1)];
            rows[(size_t)y * out + x] = (float)acc;
        }
    }
    for (int y = 0; y < out; y++)
    {
        for (int x = 0; x < out; x++)
        {
            double acc = 0.0;
            for (int k = 0; k < 4; k++)
                acc += ws[(size_t)y * 4 + k] * rows[(size_t)std::clamp(i0[y] - 1 + k, 0, n - 1) * out + x];
            res[(size_t)y * out + x] = (float)acc;
        }
    }
    return res;
}

// The measured height over a square extent, n x n, row 0 north: the relief
// tiles where they cover it, else LOLA alone.
bool MeasuredHeights(double lat, double lon, double extentKm, int n, std::vector<float>* m,
                     bool* relief, double scaleLat)
{
    *relief = ReliefWindowM(lat, lon, extentKm, n, m, scaleLat);
    if (*relief) return true;
    const LolaDem* dem = GetLunarDem();
    if (!dem || !dem->IsLoaded()) return false;
    m->resize((size_t)n * n);
    double latSpan = extentKm / 30.32268;
    double lonSpan = latSpan / std::max(0.2, std::cos(scaleLat * DEG2RAD));
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++)
            (*m)[(size_t)y * n + x] = dem->GlobalBilinearM(lat + latSpan * 0.5 - (y + 0.5) * latSpan / n,
                                                         lon - lonSpan * 0.5 + (x + 0.5) * lonSpan / n);
    return true;
}

Texture2D UploadGrey(const std::vector<float>& v, int n, float scale, bool bilinear)
{
    Image img = GenImageColor(n, n, BLACK);
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_GRAYSCALE);
    unsigned char* p = (unsigned char*)img.data;
    for (size_t i = 0; i < v.size(); i++) p[i] = (unsigned char)std::clamp(v[i] * scale, 0.0f, 255.0f);
    Texture2D t = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureFilter(t, bilinear ? TEXTURE_FILTER_BILINEAR : TEXTURE_FILTER_POINT);
    SetTextureWrap(t, TEXTURE_WRAP_CLAMP);
    return t;
}

} // namespace

bool SurfaceWindowAvailable()
{
    return GetTerrainPath() == TERRAIN_PATH_GPU && Dialect() != DIALECT_100;
}

bool SurfaceGroundInUse()
{
    static const bool inUse = []()
    {
        const bool asked = GetGroundStyle() == GroundStyle::SURFACE;
        const bool on = asked && SurfaceWindowAvailable();
        if (asked && !on)
            TraceLog(LOG_INFO, "TERRAIN: the one surface needs the GPU path and GLSL 3; the chain draws");
        SetSurfaceInUse(on);
        return on;
    }();
    return inUse;
}

bool GenerateSurfaceWindowGPU(double latDeg, double lonDeg, double spanKm, int res,
                              TerrainGpuChain* out, bool* usedRelief, double scaleLatDeg)
{
    const double scaleLat = (scaleLatDeg > 90.0) ? latDeg : scaleLatDeg;
    if (!out || res < 64 || spanKm <= 0.0 || !InitGpu() || Dialect() == DIALECT_100) return false;
    if (!g_surfaceTried)
    {
        g_surfaceTried = true;
        const char* parts[] = { COMMON, FS_SURFACE };
        g_surfaceSh = Build(parts, 2);
        if (!ShaderOk(g_surfaceSh))
            TraceLog(LOG_WARNING, "TERRAIN: the one-surface shader did not build; windows use the chain");
    }
    if (!ShaderOk(g_surfaceSh)) return false;
    double t0 = GetTime();

    // The data cover the window and half as much again, so shadows cast
    // from outside it and the shading at its edge are honest.
    const double OVER = 1.5;
    double extentKm = spanKm * OVER;
    int native = std::clamp((int)std::ceil(extentKm / 0.237), 64, 4096);
    int dataN = std::clamp((int)(res * OVER), 256, 2048);
    std::vector<float> m;
    bool relief = false;
    int fetchN = std::min(native, dataN);
    if (!MeasuredHeights(latDeg, lonDeg, extentKm, fetchN, &m, &relief, scaleLat)) return false;
    if (!relief)
    {
        // LOLA alone resolves 1.9 km; fetch it at that and let the spline
        // carry it, rather than bilinear facets at the window's size.
        fetchN = std::clamp((int)std::ceil(extentKm / 1.9), 32, 2048);
        MeasuredHeights(latDeg, lonDeg, extentKm, fetchN, &m, &relief, scaleLat);
    }
    if (usedRelief) *usedRelief = relief;

    // Roughness: the measured relief's RMS above ~1.7 km, over ~3 km.
    std::vector<float> rough;
    {
        double px = extentKm / fetchN;
        std::vector<float> lo = m;
        BoxBlur3(lo, fetchN, fetchN, std::max(1, (int)std::lround(0.85 / px)));
        rough.resize(m.size());
        for (size_t i = 0; i < m.size(); i++) rough[i] = (m[i] - lo[i]) * (m[i] - lo[i]);
        BoxBlur3(rough, fetchN, fetchN, std::max(1, (int)std::lround(1.0 / px)));
        for (float& r : rough) r = std::sqrt(r);
    }

    std::vector<float> h = (dataN > fetchN) ? SplineResample(m, fetchN, dataN) : m;
    int hn = (dataN > fetchN) ? dataN : fetchN;
    double mean = 0.0, dev = 1.0;
    for (float v : h) mean += v;
    mean /= (double)h.size();
    for (float v : h) dev = std::max(dev, std::fabs(v - mean));
    dev *= 1.05;
    Image hp = GenImageColor(hn, hn, BLACK);
    unsigned char* hb = (unsigned char*)hp.data;
    for (size_t i = 0; i < h.size(); i++)
    {
        double q = std::floor(std::clamp((h[i] - mean) / dev * 0.5 + 0.5, 0.0, 1.0) * 65535.0 + 0.5);
        hb[i * 4 + 0] = (unsigned char)(q / 256.0);
        hb[i * 4 + 1] = (unsigned char)std::fmod(q, 256.0);
        hb[i * 4 + 2] = 0;
        hb[i * 4 + 3] = 255;
    }
    Texture2D hdTex = LoadTextureFromImage(hp);
    UnloadImage(hp);
    SetTextureFilter(hdTex, TEXTURE_FILTER_POINT);
    SetTextureWrap(hdTex, TEXTURE_WRAP_CLAMP);
    Texture2D roughTex = UploadGrey(rough, fetchN, 1.0f, true);

    // Albedo: the mosaic over the data extent, blurred until the light it
    // was photographed under is gone.
    Texture2D albTex = {};
    {
        const unsigned char* wac = nullptr;
        int ww = 0, wh = 0;
        // Half a kilometre a sample is ample for a field blurred 1.4 km;
        // a window wider than 512 km keeps 1024, a site 256.
        int an = std::clamp((int)std::ceil(extentKm / 0.5), 256, 1024);
        std::vector<float> alb((size_t)an * an, 0.45f);
        if (TerrainWacGrey(&wac, &ww, &wh))
        {
            double latSpan = extentKm / 30.32268;
            double lonSpan = latSpan / std::max(0.2, std::cos(scaleLat * DEG2RAD));
            for (int y = 0; y < an; y++)
            {
                double lat = latDeg + latSpan * 0.5 - (y + 0.5) * latSpan / an;
                double fy = (90.0 - lat) / 180.0 * wh - 0.5;
                int y0 = (int)std::floor(fy);
                double ty = fy - y0;
                for (int x = 0; x < an; x++)
                {
                    double lon = lonDeg - lonSpan * 0.5 + (x + 0.5) * lonSpan / an;
                    double fx = (lon + 180.0) / 360.0 * ww - 0.5;
                    int x0 = (int)std::floor(fx);
                    double tx = fx - x0;
                    auto at = [&](int xx, int yy) {
                        xx = ((xx % ww) + ww) % ww;
                        yy = std::clamp(yy, 0, wh - 1);
                        return wac[(size_t)yy * ww + xx] / 255.0;
                    };
                    alb[(size_t)y * an + x] = (float)((at(x0, y0) * (1 - tx) + at(x0 + 1, y0) * tx) * (1 - ty)
                                                    + (at(x0, y0 + 1) * (1 - tx) + at(x0 + 1, y0 + 1) * tx) * ty);
                }
            }
            BoxBlur3(alb, an, an, std::max(1, (int)std::lround(1.4 / (extentKm / an))));
        }
        albTex = UploadGrey(alb, an, 255.0f, true);
    }

    // The lattices' origins at the window's centre, in the Moon's km.
    const double K = 30.32268;
    double xc = lonDeg * K * std::cos(latDeg * DEG2RAD), yc = latDeg * K;
    auto origin = [&](double size, float* o)
    {
        double ox = xc / size, oy = yc / size;
        o[0] = (float)(ox - std::floor(ox / 4096.0) * 4096.0);
        o[1] = (float)(oy - std::floor(oy / 4096.0) * 4096.0);
    };
    // The craters start just above what the measured relief resolves:
    // the Kaguya tiles hold a crater of about a kilometre, LOLA alone one
    // of about four.
    const double floorKm = relief ? 0.5 : 1.9;
    float noiseO[28], cratO[24], mottO[16];
    { double s = 0.48; for (int k = 0; k < 14; k++, s *= 0.5) origin(s, noiseO + 2 * k); }
    { double s = floorKm * 1.4 / 0.55; for (int j = 0; j < 12; j++, s *= 0.5) origin(s, cratO + 2 * j); }
    { double s = 2.0;  for (int k = 0; k < 8; k++, s *= 0.5) origin(s, mottO + 2 * k); }

    double latSpan = spanKm / 30.32268;
    double lonSpan = latSpan / std::max(0.2, std::cos(scaleLat * DEG2RAD));
    double az = 315.0 * DEG2RAD, el = 35.0 * DEG2RAD;

    SavedGl saved = SaveGl();
    *out = TerrainGpuChain{};
    out->levels = 1;
    out->color[0] = MakeTarget(res, res, true);
    Shader sh = g_surfaceSh;
    Pass(sh, out->color[0], [&]() {
        SetTex(sh, "uHD", hdTex);
        SetV2(sh, "uHDSize", (float)hn, (float)hn);
        SetF(sh, "uHMean", (float)mean);
        SetF(sh, "uHScale", (float)dev);
        SetTex(sh, "uAlb", albTex);
        SetTex(sh, "uRough", roughTex);
        SetF(sh, "uDataOver", (float)OVER);
        SetF(sh, "uSpan", (float)spanKm);
        SetV2(sh, "uLatLonC", (float)latDeg, (float)lonDeg);
        SetV2(sh, "uLatLonSpan", (float)latSpan, (float)lonSpan);
        SetV3(sh, "uSun", (float)(std::sin(az) * std::cos(el)), (float)(std::cos(az) * std::cos(el)),
              (float)std::sin(el));
        SetShaderValueV(sh, Loc(sh, "uNoiseO"), noiseO, SHADER_UNIFORM_VEC2, 14);
        SetShaderValueV(sh, Loc(sh, "uCratO"), cratO, SHADER_UNIFORM_VEC2, 12);
        SetF(sh, "uFloorKm", (float)floorKm);
        SetShaderValueV(sh, Loc(sh, "uMottO"), mottO, SHADER_UNIFORM_VEC2, 8);
    });
    RestoreGl(saved);
    UnloadTexture(hdTex);
    UnloadTexture(roughTex);
    UnloadTexture(albTex);
    TraceLog(LOG_INFO, "TERRAIN: one surface at (%.3f, %.3f) %.1f km, %d px, %s, data %d px, %.0f ms",
             latDeg, lonDeg, spanKm, res, relief ? "real relief" : "LOLA only", hn,
             (GetTime() - t0) * 1000.0);
    return true;
}

bool TerrainGpuHalve(TerrainGpuChain* chain)
{
    if (!chain || !InitGpu()) return false;
    SavedGl saved = SaveGl();
    for (int i = 0; i < chain->levels; i++)
    {
        RenderTexture2D& big = chain->color[i];
        if (big.id == 0) continue;
        RenderTexture2D half = MakeTarget(big.texture.width / 2, big.texture.height / 2, true);
        Pass(G.halfSh, half, [&]() { SetTex(G.halfSh, "uSrc", big.texture); });
        FreeTarget(big);
        big = half;
    }
    RestoreGl(saved);
    return true;
}

void UnloadTerrainGpuChain(TerrainGpuChain* chain)
{
    if (!chain) return;
    // Every slot, not just the real ones: a chain reused for a shorter
    // ladder would otherwise leak the targets the longer one made.
    for (int i = 0; i < TERRAIN_CHAIN_MAX_LEVELS; i++)
        FreeTarget(chain->color[i]);
    chain->levels = TERRAIN_CHAIN_MAX_LEVELS;
}

void UnloadTerrainGpu()
{
    if (!G.init) return;
    FreeTarget(G.A); FreeTarget(G.B); FreeTarget(G.C);
    FreeTarget(G.D); FreeTarget(G.L0); FreeTarget(G.L1);
    for (auto& s : G.small) { for (auto& r : s.rt) FreeTarget(r); s.size = 0; }
    FreeTarget(G.means);
    if (G.cropTex.id != 0) { UnloadTexture(G.cropTex); G.cropTex = {}; }
    if (G.reliefTex.id != 0) { UnloadTexture(G.reliefTex); G.reliefTex = {}; }
    if (G.white.id != 0) { UnloadTexture(G.white); G.white = {}; }
    if (G.ok)
    {
        UnloadShader(G.macroSh); UnloadShader(G.cropSh); UnloadShader(G.downSh);
        UnloadShader(G.halfSh);
        UnloadShader(G.blurSh); UnloadShader(G.sharpenSh); UnloadShader(G.meansSh);
        UnloadShader(G.fusedSh); UnloadShader(G.rampSh);
    UnloadShader(G.fieldsSh); UnloadShader(G.hpackSh);
    }
    G.locs.clear();
    G.res = 0;
    G.init = false;
    G.ok = false;
}
