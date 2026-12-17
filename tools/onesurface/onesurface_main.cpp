// one_surface: the ladder overhaul's phase 1 prototype.
//
// Today every level of the ladder is a separate picture, built for its own
// window: the district is the synthesizer over 355 km, the site a second
// synthesis over 44 km, and a dive stretches the first until it is mush and
// then cuts to the second. This renders the Moon as ONE surface instead --
// a function of place and scale only -- so any view of it, at any zoom, is
// the same ground seen closer or further:
//
//   height  = the measured relief (LOLA + Kaguya stereo, 237 m), cubic
//             between samples, plus synthetic detail BELOW what was measured:
//             fractal relief scaled by how rough the measured ground is
//             nearby, and a crater population from 400 m down. Every octave
//             and crater fades in as it grows past two pixels and out as it
//             shrinks below, so detail arrives with the zoom, never pops.
//   albedo  = the WAC mosaic blurred 2.5 km (its own photographed light
//             removed), with a fine mottle.
//   light   = one sun (the game's: north-west, 35 deg up), on that height:
//             lunar-Lambert shading and cast shadows marched along the sun.
//
// The prototype evaluates the surface per pixel per frame; the game version
// would cache it in tiles. It renders a continuous dive as frames, the same
// dive as the game shows it today, and the views at the ladder's own spans
// for a side-by-side.
//
//   one_surface [--at LAT,LON] [--from KM] [--to KM] [--frames N]
//               [--size WxH] [--out DIR] [--old] [--views]
//
// --from/--to are the view's height in km (the game's district is 200, the
// site 25, the Sect view about 3). --old also renders today's dive.
// See tools/onesurface/README.md.

#include "raylib.h"
#include "rlgl.h"
#include "relief.h"
#include "lunar_dem_shared.h"
#include "lola_dem.h"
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

const double KM_PER_DEG = 30.32268;   // the Moon's, as relief.cpp has it

const char* FS_SURFACE = R"GLSL(
#version 330
in vec2 fragTexCoord;
out vec4 finalColor;

uniform vec2 uRes;           // output pixels
uniform vec2 uCentre;        // view centre, km from the region's centre (x east, y north)
uniform float uSpan;         // view height, km
uniform sampler2D uH;        // measured height, metres (R32F, row 0 north), mipmapped
uniform sampler2D uHc;       // its cubic B-spline coefficients (interpolating)
uniform sampler2D uAlb;      // albedo 0..1
uniform sampler2D uRough;    // measured roughness, metres
uniform float uRegion;       // km across the region the textures cover
uniform float uTexKm;        // km per height texel
uniform vec3 uSun;           // unit: x east, y north, z up
uniform vec2 uNoiseO[14];    // each octave's lattice origin at the view centre
uniform vec2 uCratO[9];      // each crater scale's cell origin there
uniform float uSynth;        // synthetic detail on (1) or off (0)

// --- hashing: integer, so the lattices do not drift at any zoom ---------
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
    ivec2 i = ivec2(floor(q));
    vec2 f = q - floor(q);
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec2 g00 = rnd4(i, salt).xy * 2.0 - 1.0;
    vec2 g10 = rnd4(i + ivec2(1, 0), salt).xy * 2.0 - 1.0;
    vec2 g01 = rnd4(i + ivec2(0, 1), salt).xy * 2.0 - 1.0;
    vec2 g11 = rnd4(i + ivec2(1, 1), salt).xy * 2.0 - 1.0;
    float a = dot(g00, f), b = dot(g10, f - vec2(1, 0));
    float c = dot(g01, f - vec2(0, 1)), d = dot(g11, f - vec2(1, 1));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

// --- the measured ground ------------------------------------------------
vec2 uvOf(vec2 p) { return vec2(p.x / uRegion + 0.5, 0.5 - p.y / uRegion); }

vec4 cubicW(float v)
{
    vec4 n = vec4(1.0, 2.0, 3.0, 4.0) - v;
    vec4 s = n * n * n;
    float x = s.x, y = s.y - 4.0 * s.x, z = s.z - 4.0 * s.y + 6.0 * s.x;
    return vec4(x, y, z, 6.0 - x - y - z) * (1.0 / 6.0);
}
// Cubic B-spline from four bilinear taps: smooth to the second derivative,
// so the light on it shows no grid where bilinear showed facets.
float bspline(sampler2D t, vec2 uv)
{
    vec2 ts = vec2(textureSize(t, 0));
    vec2 st = uv * ts - 0.5;
    vec2 f = fract(st);
    st -= f;
    vec4 xc = cubicW(f.x), yc = cubicW(f.y);
    vec4 c = st.xxyy + vec2(-0.5, 1.5).xyxy;
    vec4 s = vec4(xc.xz + xc.yw, yc.xz + yc.yw);
    vec4 o = (c + vec4(xc.yw, yc.yw) / s) / ts.xxyy;
    float s0 = textureLod(t, o.xz, 0.0).r, s1 = textureLod(t, o.yz, 0.0).r;
    float s2 = textureLod(t, o.xw, 0.0).r, s3 = textureLod(t, o.yw, 0.0).r;
    float sx = s.x / (s.x + s.y), sy = s.z / (s.z + s.w);
    return mix(mix(s3, s2, sx), mix(s1, s0, sx), sy);
}
// At a pixel coarser than the data, its mip; finer, the spline.
float Hdata(vec2 p, float fp)
{
    vec2 uv = uvOf(p);
    float lod = log2(max(fp / uTexKm, 1e-6));
    if (lod <= 0.0) return bspline(uHc, uv);
    float m = textureLod(uH, uv, lod).r;
    if (lod >= 1.0) return m;
    return mix(bspline(uHc, uv), m, lod);
}

// --- what was not measured ----------------------------------------------
// Simple craters from 400 m down, a power law (a cell's worth of craters at
// every halving of size). Most are old and soft -- shallow bowls, low rims --
// and about one in seven is fresh: deep, sharp, with a bright halo. Each
// fades in between three and eight pixels across, so the smallest never
// read as dots. Returns the height (m) and the albedo factor.
vec2 Craters(vec2 rel, float fp)
{
    float h = 0.0, a = 1.0;
    float cell = 0.6;
    for (int j = 0; j < 9; j++)
    {
        if (0.9 * cell < 3.0 * fp) break;
        vec2 q = uCratO[j] + rel / cell;
        ivec2 ci = ivec2(floor(q));
        for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
        {
            ivec2 cc = ci + ivec2(dx, dy);
            vec4 r = rnd4(cc, uint(100 + j));
            if (r.x > 0.34) continue;
            float R = cell * mix(0.1, 0.45, r.w * r.w);           // km
            float wD = smoothstep(3.0 * fp, 8.0 * fp, 2.0 * R);
            if (wD <= 0.0) continue;
            vec2 ctr = vec2(cc) + r.yz;
            float d = length(q - ctr) * cell / R;                 // radii
            if (d > 2.6) continue;
            float age = fract(r.x * 37.0);
            bool fresh = age > 0.86;
            float dD = fresh ? 0.2 : mix(0.03, 0.11, age / 0.86);
            float depth = dD * 2.0 * R * 1000.0;
            float rim = depth * (fresh ? 0.22 : 0.12);
            float hc;
            if (d < 1.0)
            {
                float b = fresh ? d * d : smoothstep(0.0, 1.0, d);
                hc = depth * (b - 1.0) + rim * d * d * d * d;
            }
            else
            {
                float k = (d - 1.0) / (fresh ? 0.35 : 0.6);
                hc = rim * exp(-k * k);
            }
            h += wD * hc;
            if (fresh) a *= 1.0 + 0.08 * wD * exp(-((d - 1.2) * (d - 1.2)) / 0.8);
        }
        cell *= 0.5;
    }
    return vec2(h, a);
}

// Fractal relief from 480 m down, scaled by how rough the measured ground
// nearby is, and simple craters from 400 m down. Each wavelength fades in
// between four and two pixels, so nothing smaller than the pixel is drawn
// and nothing arrives at once.
float Hsyn(vec2 rel, float fp, float rough)
{
    float h = 0.0;
    float lam = 0.48, amp = 0.35 * rough;
    for (int k = 0; k < 14; k++)
    {
        float w = smoothstep(2.0 * fp, 4.0 * fp, lam);
        if (w <= 0.0) break;
        h += amp * w * (k == 0 ? 0.5 : 1.0) * gnoise(uNoiseO[k] + rel / lam, uint(k + 1));
        lam *= 0.5;
        amp *= 0.56;
    }
    vec2 ca = Craters(rel, fp);
    return h + ca.x;
}

float H(vec2 rel, float fp)
{
    vec2 p = uCentre + rel;
    float h = Hdata(p, fp);
    if (uSynth > 0.5)
    {
        float rough = textureLod(uRough, uvOf(p), 0.0).r;
        h += Hsyn(rel, fp, rough);
    }
    return h;
}

void main()
{
    float aspect = uRes.x / uRes.y;
    vec2 rel = vec2((gl_FragCoord.x / uRes.x - 0.5) * uSpan * aspect,
                    (gl_FragCoord.y / uRes.y - 0.5) * uSpan);
    float fp = uSpan / uRes.y;                      // km per pixel

    float e = fp;
    float h0 = H(rel, fp);
    float hx = H(rel + vec2(e, 0.0), fp);
    float hy = H(rel + vec2(0.0, e), fp);
    // Relief drawn 1.6x steeper than measured, as the synthesizer's own
    // lighting reads it: at a 35 degree sun true slopes look flat.
    const float EXAG = 1.6;
    vec3 n = normalize(vec3(-EXAG * (hx - h0) / (e * 1000.0), -EXAG * (hy - h0) / (e * 1000.0), 1.0));

    // Cast shadow: march toward the sun, coarser with distance (a cone),
    // and take the worst clearance as a soft penumbra.
    vec2 s2 = normalize(uSun.xy);
    float tanE = uSun.z / length(uSun.xy);
    float occ = 0.0;
    float t = 1.5 * fp;
    for (int i = 0; i < 26; i++)
    {
        if (t > 60.0) break;
        float cone = max(fp, t * 0.06);
        float hs = H(rel + s2 * t, cone);
        float hr = h0 + t * 1000.0 * tanE / EXAG;
        occ = max(occ, (hs - hr) / (t * 1000.0 * 0.06 + 1.0));
        t *= 1.32;
    }
    float lit = 1.0 - smoothstep(0.0, 1.0, occ);

    // Lunar-Lambert seen from straight above, relative to flat ground, so
    // flat ground keeps the mosaic's own brightness.
    float mu0 = max(dot(n, uSun), 0.0) * lit;
    float flat0 = uSun.z;
    float shade = (mu0 / (mu0 + 1.0)) / (flat0 / (flat0 + 1.0));

    vec2 uv = uvOf(uCentre + rel);
    float alb = textureLod(uAlb, uv, log2(max(fp / (uRegion / float(textureSize(uAlb, 0).x)), 1e-6))).r;
    if (uSynth > 0.5)
    {
        // Mottle: the regolith's own patchiness, band-limited like the relief.
        float m = 0.0, lam = 2.0, a = 0.05;
        for (int k = 0; k < 8; k++)
        {
            float w = smoothstep(2.0 * fp, 4.0 * fp, lam);
            if (w <= 0.0) break;
            m += a * w * gnoise(rel / lam + vec2(17.3 * float(k), 9.1), uint(40 + k));
            lam *= 0.5;
            a *= 0.8;
        }
        alb *= (1.0 + m) * Craters(rel, fp).y;
    }
    float v = clamp(alb * shade * 0.95 + 0.025, 0.0, 1.0);
    v = mix(v, v * v * (3.0 - 2.0 * v), 0.35);      // the chain's S-curve
    vec3 col = clamp(v * vec3(1.0, 0.975, 0.94), 0.0, 1.0);
    finalColor = vec4(col, 1.0);
}
)GLSL";

struct Options
{
    double lat = 3.0, lon = 8.3;
    double fromKm = 600.0, toKm = 2.8;
    int frames = 150;
    int w = 1280, h = 720;
    std::string out = "build/onesurface";
    bool old = false;
    bool views = false;
};

void Usage()
{
    std::printf("one_surface [--at LAT,LON] [--from KM] [--to KM] [--frames N]\n"
                "            [--size WxH] [--out DIR] [--old] [--views]\n");
}

bool Parse(int argc, char** argv, Options* o)
{
    for (int i = 1; i < argc; i++)
    {
        std::string a = argv[i];
        auto next = [&]() { return (i + 1 < argc) ? argv[++i] : (char*)""; };
        if (a == "--at") { if (std::sscanf(next(), "%lf,%lf", &o->lat, &o->lon) != 2) return false; }
        else if (a == "--from") o->fromKm = std::atof(next());
        else if (a == "--to") o->toKm = std::atof(next());
        else if (a == "--frames") o->frames = std::atoi(next());
        else if (a == "--size") { if (std::sscanf(next(), "%dx%d", &o->w, &o->h) != 2) return false; }
        else if (a == "--out") o->out = next();
        else if (a == "--old") o->old = true;
        else if (a == "--views") o->views = true;
        else return false;
    }
    return true;
}

// Box blur, separable, edges clamped; three passes approximate a Gaussian.
void Blur(std::vector<float>& f, int w, int h, int r)
{
    if (r < 1) return;
    std::vector<float> tmp(f.size());
    for (int pass = 0; pass < 3; pass++)
    {
        for (int y = 0; y < h; y++)
        {
            double acc = 0.0;
            for (int x = -r; x <= r; x++) acc += f[(size_t)y * w + std::clamp(x, 0, w - 1)];
            for (int x = 0; x < w; x++)
            {
                tmp[(size_t)y * w + x] = (float)(acc / (2 * r + 1));
                acc += f[(size_t)y * w + std::min(x + r + 1, w - 1)] - f[(size_t)y * w + std::max(x - r, 0)];
            }
        }
        for (int x = 0; x < w; x++)
        {
            double acc = 0.0;
            for (int y = -r; y <= r; y++) acc += tmp[(size_t)std::clamp(y, 0, h - 1) * w + x];
            for (int y = 0; y < h; y++)
            {
                f[(size_t)y * w + x] = (float)(acc / (2 * r + 1));
                acc += tmp[(size_t)std::min(y + r + 1, h - 1) * w + x] - tmp[(size_t)std::max(y - r, 0) * w + x];
            }
        }
    }
}

// The cubic B-spline's coefficients for a grid, so the spline passes
// through the samples instead of smoothing them (Unser's recursive
// prefilter, pole sqrt(3) - 2): without it the spline blurs the measured
// relief by about a sample, which is most of what it resolves.
void SplineCoefficients(std::vector<float>& f, int w, int h)
{
    const double z = std::sqrt(3.0) - 2.0;
    auto line = [&](float* p, int n, int stride)
    {
        std::vector<double> c(n);
        for (int k = 0; k < n; k++) c[k] = p[(size_t)k * stride];
        double zk = z, sum = c[0];
        for (int k = 1; k < std::min(n, 24); k++) { sum += zk * c[k]; zk *= z; }
        c[0] = sum;
        for (int k = 1; k < n; k++) c[k] += z * c[k - 1];
        c[n - 1] = (z / (z * z - 1.0)) * (c[n - 1] + z * c[n - 2]);
        for (int k = n - 2; k >= 0; k--) c[k] = z * (c[k + 1] - c[k]);
        for (int k = 0; k < n; k++) p[(size_t)k * stride] = (float)(6.0 * c[k]);
    };
    for (int y = 0; y < h; y++) line(f.data() + (size_t)y * w, w, 1);
    for (int x = 0; x < w; x++) line(f.data() + x, h, w);
}

Texture2D FloatTexture(const std::vector<float>& v, int w, int h, bool mips)
{
    Image img = { 0 };
    img.data = (void*)v.data();
    img.width = w;
    img.height = h;
    img.mipmaps = 1;
    img.format = PIXELFORMAT_UNCOMPRESSED_R32;
    Texture2D t = LoadTextureFromImage(img);
    if (mips) GenTextureMipmaps(&t);
    SetTextureFilter(t, mips ? TEXTURE_FILTER_TRILINEAR : TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(t, TEXTURE_WRAP_CLAMP);
    return t;
}

// The region's data: measured height, its roughness, the mosaic's albedo.
struct Region
{
    double km = 0.0;
    int n = 0;
    Texture2D height = { 0 }, coeff = { 0 }, rough = { 0 }, albedo = { 0 };
};

bool BuildRegion(const Options& o, Region* r)
{
    double viewW = o.fromKm * o.w / (double)o.h;
    r->km = viewW * 1.15 + 20.0;
    r->n = 6144;
    std::vector<float> m;
    if (!ReliefWindowM(o.lat, o.lon, r->km, r->n, &m))
    {
        std::printf("no measured relief covers %.1f %.1f; using LOLA alone\n", o.lat, o.lon);
        const LolaDem* dem = GetLunarDem();
        if (!dem || !dem->IsLoaded()) return false;
        m.resize((size_t)r->n * r->n);
        double latSpan = r->km / KM_PER_DEG;
        double lonSpan = latSpan / std::max(0.2, std::cos(o.lat * DEG2RAD));
        for (int y = 0; y < r->n; y++)
            for (int x = 0; x < r->n; x++)
                m[(size_t)y * r->n + x] = dem->GlobalBilinearM(
                    o.lat + latSpan * 0.5 - (y + 0.5) * latSpan / r->n,
                    o.lon - lonSpan * 0.5 + (x + 0.5) * lonSpan / r->n);
    }
    // Roughness: the measured relief's RMS above 1.7 km, over about 3 km,
    // at a quarter of the resolution.
    int q = r->n / 4;
    std::vector<float> small((size_t)q * q);
    for (int y = 0; y < q; y++)
        for (int x = 0; x < q; x++)
        {
            double s = 0.0;
            for (int j = 0; j < 4; j++)
                for (int i = 0; i < 4; i++) s += m[(size_t)(y * 4 + j) * r->n + x * 4 + i];
            small[(size_t)y * q + x] = (float)(s / 16.0);
        }
    std::vector<float> lo = small;
    Blur(lo, q, q, 2);
    std::vector<float> rough((size_t)q * q);
    for (size_t i = 0; i < rough.size(); i++) rough[i] = (small[i] - lo[i]) * (small[i] - lo[i]);
    Blur(rough, q, q, 3);
    for (float& v : rough) v = std::sqrt(v);
    r->height = FloatTexture(m, r->n, r->n, true);
    {
        // Half way to interpolating: the full prefilter brings up the relief
        // tiles' 8 px JPEG blocks (1.9 km squares at the site level).
        std::vector<float> c = m;
        SplineCoefficients(c, r->n, r->n);
        for (size_t i = 0; i < c.size(); i++) c[i] = 0.5f * (c[i] + m[i]);
        r->coeff = FloatTexture(c, r->n, r->n, false);
    }
    r->rough = FloatTexture(rough, q, q, false);

    // Albedo: the mosaic over the region, blurred 2.5 km so the light it was
    // photographed under is gone and only its brightness remains.
    const unsigned char* wac = nullptr;
    int ww = 0, wh = 0;
    if (!TerrainWacGrey(&wac, &ww, &wh)) return false;
    int a = 2048;
    std::vector<float> alb((size_t)a * a);
    double latSpan = r->km / KM_PER_DEG;
    double lonSpan = latSpan / std::max(0.2, std::cos(o.lat * DEG2RAD));
    for (int y = 0; y < a; y++)
    {
        double lat = o.lat + latSpan * 0.5 - (y + 0.5) * latSpan / a;
        for (int x = 0; x < a; x++)
        {
            double lon = o.lon - lonSpan * 0.5 + (x + 0.5) * lonSpan / a;
            double fx = (lon + 180.0) / 360.0 * ww - 0.5, fy = (90.0 - lat) / 180.0 * wh - 0.5;
            int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
            double tx = fx - x0, ty = fy - y0;
            auto at = [&](int xx, int yy) {
                xx = ((xx % ww) + ww) % ww;
                yy = std::clamp(yy, 0, wh - 1);
                return wac[(size_t)yy * ww + xx] / 255.0;
            };
            alb[(size_t)y * a + x] = (float)((at(x0, y0) * (1 - tx) + at(x0 + 1, y0) * tx) * (1 - ty)
                                           + (at(x0, y0 + 1) * (1 - tx) + at(x0 + 1, y0 + 1) * tx) * ty);
        }
    }
    double albKm = r->km / a;
    Blur(alb, a, a, std::max(1, (int)std::lround(1.4 / albKm)));
    r->albedo = FloatTexture(alb, a, a, true);
    std::printf("region %.0f km: height %d px (%.0f m), albedo %d px\n",
                r->km, r->n, r->km / r->n * 1000.0, a);
    return true;
}

struct Surface
{
    Shader sh = { 0 };
    RenderTexture2D rt = { 0 };
};

void RenderView(Surface& s, const Region& r, const Options& o, double spanKm, bool synth,
                const char* path)
{
    int locRes = GetShaderLocation(s.sh, "uRes");
    float res[2] = { (float)o.w, (float)o.h };
    SetShaderValue(s.sh, locRes, res, SHADER_UNIFORM_VEC2);
    float centre[2] = { 0.0f, 0.0f };
    SetShaderValue(s.sh, GetShaderLocation(s.sh, "uCentre"), centre, SHADER_UNIFORM_VEC2);
    float span = (float)spanKm;
    SetShaderValue(s.sh, GetShaderLocation(s.sh, "uSpan"), &span, SHADER_UNIFORM_FLOAT);
    float region = (float)r.km, texKm = (float)(r.km / r.n);
    SetShaderValue(s.sh, GetShaderLocation(s.sh, "uRegion"), &region, SHADER_UNIFORM_FLOAT);
    SetShaderValue(s.sh, GetShaderLocation(s.sh, "uTexKm"), &texKm, SHADER_UNIFORM_FLOAT);
    float on = synth ? 1.0f : 0.0f;
    SetShaderValue(s.sh, GetShaderLocation(s.sh, "uSynth"), &on, SHADER_UNIFORM_FLOAT);
    // The game's sun: from the north-west, 35 degrees up.
    double az = 315.0 * DEG2RAD, el = 35.0 * DEG2RAD;
    float sun[3] = { (float)(std::sin(az) * std::cos(el)), (float)(std::cos(az) * std::cos(el)),
                     (float)std::sin(el) };
    SetShaderValue(s.sh, GetShaderLocation(s.sh, "uSun"), sun, SHADER_UNIFORM_VEC3);
    // Each lattice's origin at the view centre. The prototype's views are
    // all centred on the region's centre, so they are zero; a view that
    // moves computes them in double, wrapped to the hash's 4096-cell
    // period, so a float in the shader only ever holds an offset in view.
    float no[28] = { 0 }, co[18] = { 0 };
    SetShaderValueV(s.sh, GetShaderLocation(s.sh, "uNoiseO"), no, SHADER_UNIFORM_VEC2, 14);
    SetShaderValueV(s.sh, GetShaderLocation(s.sh, "uCratO"), co, SHADER_UNIFORM_VEC2, 9);

    BeginTextureMode(s.rt);
    ClearBackground(BLACK);
    BeginShaderMode(s.sh);
    SetShaderValueTexture(s.sh, GetShaderLocation(s.sh, "uH"), r.height);
    SetShaderValueTexture(s.sh, GetShaderLocation(s.sh, "uHc"), r.coeff);
    SetShaderValueTexture(s.sh, GetShaderLocation(s.sh, "uAlb"), r.albedo);
    SetShaderValueTexture(s.sh, GetShaderLocation(s.sh, "uRough"), r.rough);
    DrawRectangle(0, 0, o.w, o.h, WHITE);
    EndShaderMode();
    EndTextureMode();
    Image img = LoadImageFromTexture(s.rt.texture);
    ImageFlipVertical(&img);
    ExportImage(img, path);
    UnloadImage(img);
}

// Today's dive, as the game draws it: the district's texture (built for
// its 355.6 km window) magnified until the site window is reached, then
// the site's own texture, magnified on down.
void RenderOldDive(const Options& o)
{
    double district = 200.0, site = 25.0;
    double aspect = o.w / (double)o.h;
    double dTex = district * aspect, sTex = site * aspect;
    TerrainGpuChain dc, sc;
    TerrainChainSpans ds = TerrainChainSpansForWindow(dTex), ss = TerrainChainSpansForWindow(sTex);
    if (!GenerateTerrainChainGPU(o.lat, o.lon, 2560, &dc, nullptr, &ds)) return;
    TerrainGpuHalve(&dc);
    if (!GenerateTerrainChainGPU(o.lat, o.lon, 1280, &sc, nullptr, &ss)) return;
    Texture2D dt = dc.color[dc.levels - 1].texture, st = sc.color[sc.levels - 1].texture;
    RenderTexture2D rt = LoadRenderTexture(o.w, o.h);
    for (int f = 0; f < o.frames; f++)
    {
        double u = f / (double)(o.frames - 1);
        double span = o.fromKm * std::pow(o.toKm / o.fromKm, u);
        bool useSite = span <= site;
        Texture2D t = useSite ? st : dt;
        double texKm = useSite ? sTex : dTex;
        double pxPerKm = o.h / span, side = texKm * pxPerKm;
        BeginTextureMode(rt);
        ClearBackground(BLACK);
        // As SurveyDrawGround draws it.
        DrawTexturePro(t, Rectangle{ 0, 0, (float)t.width, (float)t.height },
                       Rectangle{ (float)(o.w * 0.5 - side * 0.5), (float)(o.h * 0.5 - side * 0.5),
                                  (float)side, (float)side },
                       Vector2{ 0, 0 }, 0.0f, WHITE);
        EndTextureMode();
        Image img = LoadImageFromTexture(rt.texture);
        ImageFlipVertical(&img);
        ExportImage(img, TextFormat("%s/old_%04d.png", o.out.c_str(), f));
        UnloadImage(img);
    }
    UnloadRenderTexture(rt);
    UnloadTerrainGpuChain(&dc);
    UnloadTerrainGpuChain(&sc);
}

} // namespace

int main(int argc, char** argv)
{
    Options o;
    if (!Parse(argc, argv, &o)) { Usage(); return 2; }
    // ReliefWindowM answers only in the relief style.
#if defined(_WIN32)
    _putenv_s("COLONY_DISTRICT", "relief");
#else
    setenv("COLONY_DISTRICT", "relief", 1);
#endif
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(64, 64, "one_surface");
    if (MakeDirectory(o.out.c_str()) != 0) { std::printf("cannot make %s\n", o.out.c_str()); return 1; }

    Region r;
    double t0 = GetTime();
    if (!BuildRegion(o, &r)) { std::printf("no data\n"); CloseWindow(); return 1; }
    std::printf("data built in %.1f s\n", GetTime() - t0);

    Surface s;
    s.sh = LoadShaderFromMemory(nullptr, FS_SURFACE);
    if (!IsShaderValid(s.sh)) { std::printf("shader failed\n"); CloseWindow(); return 1; }
    s.rt = LoadRenderTexture(o.w, o.h);

    if (o.views)
    {
        // The ladder's own spans, both with and without what is synthesized.
        const double spans[] = { 200.0, 25.0, 2.8 };
        const char* names[] = { "district", "site", "sect" };
        for (int i = 0; i < 3; i++)
        {
            RenderView(s, r, o, spans[i], true, TextFormat("%s/view_%s.png", o.out.c_str(), names[i]));
            RenderView(s, r, o, spans[i], false, TextFormat("%s/view_%s_data.png", o.out.c_str(), names[i]));
            std::printf("view %s (%.1f km)\n", names[i], spans[i]);
        }
    }
    else
    {
        for (int f = 0; f < o.frames; f++)
        {
            double u = f / (double)(o.frames - 1);
            double span = o.fromKm * std::pow(o.toKm / o.fromKm, u);
            double tf = GetTime();
            RenderView(s, r, o, span, true, TextFormat("%s/new_%04d.png", o.out.c_str(), f));
            if (f % 10 == 0) std::printf("frame %d: %.1f km, %.0f ms\n", f, span, (GetTime() - tf) * 1000.0);
        }
        if (o.old) RenderOldDive(o);
    }
    UnloadShader(s.sh);
    UnloadRenderTexture(s.rt);
    CloseWindow();
    return 0;
}
