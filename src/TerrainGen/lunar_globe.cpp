// The orbital globe. See lunar_globe.h for what and why.

#include "lunar_globe.h"
#include "terrain_gpu.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#if defined(PLATFORM_WEB) || defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

namespace
{

// ---------------------------------------------------------------------------
// Shader
//
// One quad, one pass, in the context's own dialect (terrain_gpu.h:
// TerrainGpuFragmentPrefix): GLSL 330 on the desktop, ES 3.00 on WebGL2,
// ES 1.00 on WebGL1. The prefix defines TEX(), OUT and, on the first two,
// GLSL3 -- the dialects with textureLod, which the filtering below needs.
// ---------------------------------------------------------------------------

const char* FS_BODY = R"(
uniform sampler2D uAlbedo;     // WAC mosaic, equirectangular, grey
uniform vec2  uResolution;     // viewport, px
uniform vec2  uCentre;         // disc centre, px, y down
uniform float uRadius;         // disc radius, px
uniform vec4  uTurn;           // cos/sin of sub-viewer lat, then lon
uniform vec3  uSunDir;         // toward the sun, in the moon's own frame
uniform float uSunMix;         // 0 flat mosaic .. 1 full terminator
uniform float uLimb;           // limb darkening
uniform float uStars;          // starfield brightness
uniform vec2  uTexSize;        // the mosaic, texels
uniform float uLodBase;        // log2(mosaic texels per screen px), disc centre
#ifdef GLSL3
uniform sampler2D uDetail;     // the deep zoom's ground (LunarGlobeDetail)
uniform float uDetailMix;      // 0: none
uniform vec4  uDetailFrame;    // centre lat, lon (rad); radians to u, to v
uniform sampler2D uDetailLow;  // it, averaged over cells
uniform sampler2D uPhotoLow;   // the mosaic, averaged over the same cells
uniform float uDetailMatch;    // how far toward the photograph's tone: 0 as built .. 1
uniform float uDetailEdge;     // its edge fades over this fraction of it
uniform float uPass;           // 0 the globe; 1 only the picture; 2 the tone round it
#endif

float hash21(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Space is not black: a faint gradient plus sparse stars, so the globe
// sits in something rather than on nothing. Stars are hashed per 3 px
// cell and fixed to the screen -- they are scenery, not a star chart.
vec3 spaceAt(vec2 px)
{
    vec3 base = vec3(0.020, 0.023, 0.040);
    vec2 cell = floor(px / 3.0);
    float h = hash21(cell);
    float s = max(0.0, h - 0.9972) / 0.0028;
    return base + vec3(s * s * uStars);
}

#ifdef GLSL3
// One texel of the full mosaic. v is held off the poles' last half texel,
// where a wrapping sampler would reach the other pole.
float Tap(vec2 uv)
{
    float hv = 0.5 / uTexSize.y;
    return textureLod(uAlbedo, vec2(uv.x, clamp(uv.y, hv, 1.0 - hv)), 0.0).r;
}

// Catmull-Rom through nine bilinear taps (the weights of the middle two
// texels merged into one tap's position). A magnified photograph through
// bilinear filtering is a blur of diamonds; this keeps its edges.
float Bicubic(vec2 uv)
{
    vec2 sp = uv * uTexSize;
    vec2 t1 = floor(sp - 0.5) + 0.5;
    vec2 f = sp - t1;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 a = (t1 - 1.0) / uTexSize;
    vec2 b = (t1 + w2 / w12) / uTexSize;
    vec2 c = (t1 + 2.0) / uTexSize;
    float r = (Tap(vec2(a.x, a.y)) * w0.x + Tap(vec2(b.x, a.y)) * w12.x + Tap(vec2(c.x, a.y)) * w3.x) * w0.y
            + (Tap(vec2(a.x, b.y)) * w0.x + Tap(vec2(b.x, b.y)) * w12.x + Tap(vec2(c.x, b.y)) * w3.x) * w12.y
            + (Tap(vec2(a.x, c.y)) * w0.x + Tap(vec2(b.x, c.y)) * w12.x + Tap(vec2(c.x, c.y)) * w3.x) * w3.y;
    return clamp(r, 0.0, 1.0);
}
#endif

// The mosaic at uv, filtered for how many of its texels one screen pixel
// covers there. The level is worked out, not left to the hardware: the
// hardware's derivatives see longitude jump from +180 to -180 and would
// draw the seam as a line of the coarsest level, and they are undefined
// across the limb, where this shader has already returned for space.
// Toward the limb the ground is foreshortened (1/zn across it, 1 along
// it); the level takes their geometric mean, between shimmer and blur.
// A texel's size is taken as the equator's everywhere -- the mosaic's
// rows near a pole repeat the same ground, so its real resolution is.
float Albedo(vec2 uv, float zn)
{
#ifdef GLSL3
    float lod = uLodBase - 0.5 * log2(max(zn, 0.02));
    if (lod >= 0.0) return textureLod(uAlbedo, uv, lod).r;
    float sharp = Bicubic(uv);
    if (lod > -0.5) sharp = mix(sharp, textureLod(uAlbedo, uv, 0.0).r, 1.0 + lod * 2.0);
    return sharp;
#else
    return TEX(uAlbedo, uv).r;
#endif
}

void main()
{
    vec2 px = fragTexCoord * uResolution;
    vec2 d = (px - uCentre) / uRadius;
    d.y = -d.y;                                  // screen y down, world y up
    float dd = length(d);

    // Two more passes lay a second picture over the globe already drawn
    // (raylib binds four textures a draw, and the first picture's tone
    // match takes three of them with the mosaic). Pass 2 multiplies what
    // is drawn round the picture toward the picture's own tone, as far as
    // it is not drawn at the photograph's (uDetailMatch); pass 1 lays the
    // picture, its coverage the alpha. Between them the picture's edge
    // has the same tone on both sides at any match.
    float pass = 0.0;
#ifdef GLSL3
    pass = uPass;
#endif
    vec3 space = spaceAt(px);
    if (dd > 1.0 + 2.0 / uRadius)
    {
        if (pass > 1.5) discard;
        OUT = vec4(space, (pass > 0.5) ? 0.0 : 1.0);
        return;
    }

    // Unproject onto the near hemisphere, then turn the globe back into
    // its own frame: P = Ry(lon0) . Rx(-lat0) . V
    float zn = sqrt(max(0.0, 1.0 - dd * dd));
    float cl = uTurn.x, sl = uTurn.y, co = uTurn.z, so = uTurn.w;
    float y1 =  d.y * cl + zn * sl;
    float z1 = -d.y * sl + zn * cl;
    vec3 p = vec3(d.x * co + z1 * so, y1, -d.x * so + z1 * co);

    float lat = asin(clamp(p.y, -1.0, 1.0));
    float lon = atan(p.x, p.z);
    vec2 uv = vec2(lon * 0.15915494 + 0.5, 0.5 - lat * 0.31830989);
    float g = (pass > 0.5) ? 0.0 : Albedo(uv, zn);

    // The mosaic is already photographic, so the sun is optional: at
    // mix 0 this is exactly the flat disc the bake produced.
    float shade = 1.0;
    if (uSunMix > 0.0)
    {
        float ndl = dot(p, uSunDir);
        float lit = smoothstep(-0.10, 0.20, ndl);
        shade = mix(1.0, 0.055 + 0.945 * lit, uSunMix);
    }

    // Limb darkening does the work of making a flat circle read as a
    // ball. pow() on a clamped value: zn is 0 exactly at the edge.
    float limb = mix(1.0, pow(max(zn, 0.0001), 0.42), uLimb);

    // The moon is faintly cool -- the photograph is. A picture drawn as
    // built is not: at full strength it is the window rung's own.
    const vec3 COOL = vec3(0.985, 0.99, 1.0);
    vec3 base = vec3(g) * COOL;
    float cover = 0.0;
#ifdef GLSL3
    // The deep zoom's ground, where it lies: the same latitude and
    // longitude, put through the window's own projection.
    if (uDetailMix > 0.0)
    {
        float dLon = lon - uDetailFrame.y;
        dLon -= 6.2831853 * floor((dLon + 3.14159265) / 6.2831853);
        vec2 duv = vec2(0.5 + dLon * uDetailFrame.z, 0.5 - (lat - uDetailFrame.x) * uDetailFrame.w);
        float edge = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
        const vec3 LUMA = vec3(0.299, 0.587, 0.114);
        if (pass > 1.5)
        {
            // The tone pass: out to half the picture's width round it, the
            // photograph's tone times the ratio at the picture's nearest
            // cell, blended as 2 x src x dst (so it can brighten too).
            float w = 1.0 - smoothstep(0.0, 0.5, -edge);
            if (w <= 0.0) discard;
            vec2 cuv = clamp(duv, 0.0, 1.0);
            float dLow = dot(textureLod(uDetailLow, cuv, 0.0).rgb, LUMA);
            float pLow = textureLod(uPhotoLow, cuv, 0.0).r;
            float r = clamp(dLow / max(pLow, 0.02), 0.5, 2.0);
            float f = mix(1.0, mix(r, 1.0, uDetailMatch), w * uDetailMix);
            OUT = vec4(vec3(0.5 * f), 0.5);
            return;
        }
        if (edge > 0.0)
        {
            vec4 dt = textureLod(uDetail, duv, 0.0);
            vec3 ground = dt.rgb;
            if (uDetailMatch > 0.0)
            {
                // Its light, at the photograph's tone above the cells'
                // size and in the photograph's neutral grey.
                float dLow = dot(textureLod(uDetailLow, duv, 0.0).rgb, LUMA);
                float pLow = textureLod(uPhotoLow, duv, 0.0).r;
                vec3 matched = vec3(dot(dt.rgb, LUMA) * pLow / max(dLow, 0.02)) * COOL;
                ground = mix(dt.rgb, matched, uDetailMatch);
            }
            cover = uDetailMix * dt.a * smoothstep(0.0, max(uDetailEdge, 1e-4), edge);
            base = (pass > 0.5) ? ground : mix(base, ground, cover);
        }
    }
#endif

    vec3 col = base * shade * limb;

    // One pixel of coverage at the limb, so the silhouette is smooth at
    // any zoom instead of a staircase.
    float aa = 1.0 - smoothstep(1.0 - 1.5 / uRadius, 1.0 + 0.5 / uRadius, dd);
    if (pass > 0.5)
    {
        OUT = vec4(col, cover * aa);
        return;
    }
    OUT = vec4(mix(space, col, aa), 1.0);
}
)";

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

struct Globe
{
    bool tried = false;          // load attempted (success or not)
    bool ok = false;
    Shader shader = {};
    Texture2D albedo = {};
    Texture2D white = {};        // 1x1, so the quad carries 0..1 texcoords
    int locAlbedo = -1, locResolution = -1, locCentre = -1, locRadius = -1;
    int locTurn = -1, locSunDir = -1, locSunMix = -1, locLimb = -1, locStars = -1;
    int locTexSize = -1, locLodBase = -1;
    int locDetail = -1, locDetailMix = -1, locDetailFrame = -1;
    int locDetailLow = -1, locPhotoLow = -1, locDetailMatch = -1;
    int locDetailEdge = -1, locPass = -1;

    // Still until someone asks: a globe that drifts away from the
    // place a player just came back from loses it for them.
    double spinDegPerSec = 0.0;
    double sunLonDeg = -35.0;    // matches the mosaic's own lighting bias
    double sunLatDeg = 8.0;
    float sunMix = 0.0f;         // flat by default: the bake looked right
    float limb = 0.55f;
    float stars = 0.75f;

    bool dragging = false;
    bool movedThisPress = false;   // press has travelled past the threshold
    Vector2 dragFrom = {0, 0};
    Vector2 pressAt = {0, 0};
};

// How far the pointer must travel before a press counts as turning the
// globe rather than pointing at it. A few pixels: enough to absorb the
// shake of a click, small enough that a deliberate drag feels immediate.
const float DRAG_THRESHOLD_PX = 5.0f;

Globe g;

// The mosaic is 8192x4096, 1.33 km a texel, and the globe zooms in to
// about half a kilometre a screen pixel -- so anything less than the whole
// mosaic is a blur at full zoom. The web build used to take a quarter of
// it (2048, 5.3 km a texel, magnified eleven times), because WebGL1 only
// promises 2048 and a phone should not hold 33 MB of heap for it. Neither
// holds on WebGL2: the GPU says how large a texture it takes, and at full
// size the synthesizer's own decode is uploaded as it stands, with no
// copy on the heap. Mipmaps (11 MB more, on the GPU) keep the zoomed-out
// globe from shimmering. WebGL1 keeps the quarter mosaic, unfiltered.
int AlbedoMaxWidth()
{
    if (!TerrainGpuGlsl3()) return 2048;
#if defined(PLATFORM_WEB) || defined(__EMSCRIPTEN__)
    int maxTex = EM_ASM_INT({
        return (typeof GLctx != 'undefined') ? GLctx.getParameter(GLctx.MAX_TEXTURE_SIZE) : 2048;
    });
    return std::clamp(maxTex, 2048, 8192);
#else
    return 8192;
#endif
}

// Hand the mosaic to the GPU: mipmapped where the shader picks its own
// level (GLSL3), plain bilinear where it cannot.
bool UploadAlbedo(Image img)
{
    g.albedo = LoadTextureFromImage(img);
    if (g.albedo.id == 0) return false;
    if (TerrainGpuGlsl3()) GenTextureMipmaps(&g.albedo);
    // Trilinear across the surface; the equirect wraps in longitude, so
    // the seam at +-180 must repeat rather than clamp or it shows as a
    // bright edge when the globe turns past the far side.
    SetTextureFilter(g.albedo, (g.albedo.mipmaps > 1) ? TEXTURE_FILTER_TRILINEAR
                                                      : TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(g.albedo, TEXTURE_WRAP_REPEAT);
    TraceLog(LOG_INFO, "GLOBE: mosaic %dx%d uploaded (%.1f MB), %d mip levels",
             img.width, img.height, (double)img.width * img.height / (1024.0 * 1024.0),
             g.albedo.mipmaps);
    return true;
}

// The albedo from the synthesizer's own decode of the mosaic: one grey
// byte per texel, already in memory for the terrain chain -- uploaded as
// it is when it fits, box-averaged down to AlbedoMaxWidth() when not. No
// second JPEG decode, no RGB copy.
bool LoadAlbedoShared()
{
    const unsigned char* src = nullptr;
    int sw = 0, sh = 0;
    if (!TerrainWacGrey(&src, &sw, &sh) || src == nullptr || sw <= 0) return false;
    const int dw = std::min(sw, AlbedoMaxWidth());
    const int dh = std::max(1, sh * dw / sw);
    Image img;
    img.width = dw;
    img.height = dh;
    img.mipmaps = 1;
    img.format = PIXELFORMAT_UNCOMPRESSED_GRAYSCALE;
    if (dw == sw)
    {
        // The decode itself: GL copies it to the GPU and it stays the
        // synthesizer's.
        img.data = (void*)src;
        return UploadAlbedo(img);
    }
    unsigned char* dst = (unsigned char*)RL_MALLOC((size_t)dw * dh);
    for (int y = 0; y < dh; y++)
    {
        int y0 = (int)((int64_t)y * sh / dh);
        int y1 = std::max(y0 + 1, (int)((int64_t)(y + 1) * sh / dh));
        for (int x = 0; x < dw; x++)
        {
            int x0 = (int)((int64_t)x * sw / dw);
            int x1 = std::max(x0 + 1, (int)((int64_t)(x + 1) * sw / dw));
            unsigned int sum = 0, n = 0;
            for (int j = y0; j < y1; j++)
            {
                const unsigned char* row = src + (size_t)j * sw;
                for (int i = x0; i < x1; i++) { sum += row[i]; n++; }
            }
            dst[(size_t)y * dw + x] = (unsigned char)(sum / (n ? n : 1));
        }
    }
    img.data = dst;
    bool ok = UploadAlbedo(img);
    RL_FREE(dst);
    return ok;
}

bool LoadAlbedo()
{
    if (LoadAlbedoShared()) return true;

    Image img = LoadImage("src/assets/planet/wac_global.jpg");
    if (img.data == nullptr)
    {
        TraceLog(LOG_WARNING, "GLOBE: src/assets/planet/wac_global.jpg not found");
        return false;
    }
    const int maxWidth = AlbedoMaxWidth();
    // The moon is grey and the shader reads one channel, so this wants to
    // be 8-bit luminance at AlbedoMaxWidth(). Doing that with raylib's
    // ImageFormat + ImageResize costs 536 MB on this mosaic: both convert
    // the WHOLE image through a normalised Vector4 intermediate, sixteen
    // bytes a pixel, and 8192 x 4096 x 16 is exactly the 512 MB jump the
    // web heap probe caught here. emscripten's heap never shrinks, so that
    // peak became the tab's permanent footprint and put the page over what
    // iOS Safari allows -- which is why lunar_map showed a black screen on
    // an iPad and nothing else.
    //
    // Box-averaged straight from the decoded bytes instead: the only
    // allocation is the small destination.
    if (img.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8
        || img.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)
    {
        const int ch = (img.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8) ? 3 : 4;
        const int dw = std::min(img.width, maxWidth);
        const int dh = std::max(1, img.height * dw / img.width);
        const unsigned char* src = (const unsigned char*)img.data;
        unsigned char* dst = (unsigned char*)RL_MALLOC((size_t)dw * dh);
        for (int y = 0; y < dh; y++)
        {
            int y0 = (int)((int64_t)y * img.height / dh);
            int y1 = std::max(y0 + 1, (int)((int64_t)(y + 1) * img.height / dh));
            for (int x = 0; x < dw; x++)
            {
                int x0 = (int)((int64_t)x * img.width / dw);
                int x1 = std::max(x0 + 1, (int)((int64_t)(x + 1) * img.width / dw));
                unsigned int sum = 0, n = 0;
                for (int j = y0; j < y1; j++)
                {
                    const unsigned char* row = src + ((size_t)j * img.width) * ch;
                    for (int i = x0; i < x1; i++)
                    {
                        const unsigned char* px = row + (size_t)i * ch;
                        // The mosaic is grey; one channel is the picture.
                        sum += px[0];
                        n++;
                    }
                }
                dst[(size_t)y * dw + x] = (unsigned char)(sum / (n ? n : 1));
            }
        }
        RL_FREE(img.data);
        img.data = dst;
        img.width = dw;
        img.height = dh;
        img.mipmaps = 1;
        img.format = PIXELFORMAT_UNCOMPRESSED_GRAYSCALE;
    }
    else
    {
        ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_GRAYSCALE);
        if (img.width > maxWidth)
            ImageResize(&img, maxWidth, std::max(1, img.height * maxWidth / img.width));
    }
    bool ok = UploadAlbedo(img);
    UnloadImage(img);
    return ok;
}

bool Init()
{
    if (g.tried) return g.ok;
    g.tried = true;

    std::string fs = std::string(TerrainGpuFragmentPrefix()) + FS_BODY;
    g.shader = LoadShaderFromMemory(TerrainGpuVertexShader(), fs.c_str());
    // raylib hands back the DEFAULT shader when compilation fails, so a
    // non-zero id is not proof of success.
    if (g.shader.id == 0 || g.shader.id == rlGetShaderIdDefault())
    {
        TraceLog(LOG_WARNING, "GLOBE: shader failed to build, keeping the flat disc");
        g.shader = {};
        return false;
    }

    if (!LoadAlbedo())
    {
        UnloadShader(g.shader);
        g.shader = {};
        return false;
    }

    Image px = GenImageColor(1, 1, WHITE);
    g.white = LoadTextureFromImage(px);
    UnloadImage(px);

    g.locAlbedo = GetShaderLocation(g.shader, "uAlbedo");
    g.locResolution = GetShaderLocation(g.shader, "uResolution");
    g.locCentre = GetShaderLocation(g.shader, "uCentre");
    g.locRadius = GetShaderLocation(g.shader, "uRadius");
    g.locTurn = GetShaderLocation(g.shader, "uTurn");
    g.locSunDir = GetShaderLocation(g.shader, "uSunDir");
    g.locSunMix = GetShaderLocation(g.shader, "uSunMix");
    g.locLimb = GetShaderLocation(g.shader, "uLimb");
    g.locStars = GetShaderLocation(g.shader, "uStars");
    g.locTexSize = GetShaderLocation(g.shader, "uTexSize");
    g.locLodBase = GetShaderLocation(g.shader, "uLodBase");
    g.locDetail = GetShaderLocation(g.shader, "uDetail");
    g.locDetailMix = GetShaderLocation(g.shader, "uDetailMix");
    g.locDetailFrame = GetShaderLocation(g.shader, "uDetailFrame");
    g.locDetailLow = GetShaderLocation(g.shader, "uDetailLow");
    g.locPhotoLow = GetShaderLocation(g.shader, "uPhotoLow");
    g.locDetailMatch = GetShaderLocation(g.shader, "uDetailMatch");
    g.locDetailEdge = GetShaderLocation(g.shader, "uDetailEdge");
    g.locPass = GetShaderLocation(g.shader, "uPass");

    g.ok = true;
    return true;
}

} // namespace

bool LunarGlobeReady() { return Init(); }

void DrawLunarGlobe(int screenWidth, int screenHeight, const LunarGlobeDetail* detail,
                    const LunarGlobeDetail* over)
{
    DrawLunarGlobeView(GetOrbitalCamera(), screenWidth, screenHeight, detail, over);
}

double LunarGlobeTexelKm()
{
    const double circumferenceKm = 2.0 * PI * 1737.4;
    int width = (Init() && g.albedo.width > 0) ? g.albedo.width : 8192;
    return circumferenceKm / width;
}

namespace
{

// One draw of the globe shader: 0 the globe with a picture laid in, 1 that
// picture alone (its coverage the alpha), 2 the tone round it (multiplied).
void DrawGlobePass(const OrbitalCamera& cam, int screenWidth, int screenHeight,
                   const LunarGlobeDetail* detail, int pass)
{
    float lat0 = (float)(cam.subLatDeg * DEG2RAD);
    float lon0 = (float)(cam.subLonDeg * DEG2RAD);
    float turn[4] = { std::cos(lat0), std::sin(lat0),
                      std::cos(lon0), std::sin(lon0) };

    // The sun is a direction in the moon's own frame, so it stays put on
    // the surface as the globe turns -- which is the whole point of
    // having a terminator rather than a screen-space vignette.
    float sunLat = (float)(g.sunLatDeg * DEG2RAD);
    float sunLon = (float)(g.sunLonDeg * DEG2RAD);
    float sun[3] = { std::cos(sunLat) * std::sin(sunLon),
                     std::sin(sunLat),
                     std::cos(sunLat) * std::cos(sunLon) };

    float resolution[2] = { (float)screenWidth, (float)screenHeight };
    float centre[2] = { screenWidth * 0.5f, screenHeight * 0.5f };
    // OrbitalDiscRadiusPx's formula, on this camera: the global one is
    // clamped to the descent's zoom range, and a view drawn behind a
    // 25 km window needs far past it.
    float radius = (float)(std::min(screenWidth, screenHeight) * 0.46 * cam.zoom);
    // Mosaic texels per screen pixel at the middle of the disc: a pixel
    // there spans 1/radius of a radian, and the mosaic has width/2pi
    // texels to the radian.
    float texSize[2] = { (float)g.albedo.width, (float)g.albedo.height };
    float lodBase = (float)std::log2(std::max(1e-6, g.albedo.width / (2.0 * PI) / radius));

    BeginShaderMode(g.shader);
    if (g.locAlbedo >= 0) SetShaderValueTexture(g.shader, g.locAlbedo, g.albedo);
    if (g.locResolution >= 0) SetShaderValue(g.shader, g.locResolution, resolution, SHADER_UNIFORM_VEC2);
    if (g.locCentre >= 0) SetShaderValue(g.shader, g.locCentre, centre, SHADER_UNIFORM_VEC2);
    if (g.locRadius >= 0) SetShaderValue(g.shader, g.locRadius, &radius, SHADER_UNIFORM_FLOAT);
    if (g.locTurn >= 0) SetShaderValue(g.shader, g.locTurn, turn, SHADER_UNIFORM_VEC4);
    if (g.locSunDir >= 0) SetShaderValue(g.shader, g.locSunDir, sun, SHADER_UNIFORM_VEC3);
    if (g.locSunMix >= 0) SetShaderValue(g.shader, g.locSunMix, &g.sunMix, SHADER_UNIFORM_FLOAT);
    if (g.locLimb >= 0) SetShaderValue(g.shader, g.locLimb, &g.limb, SHADER_UNIFORM_FLOAT);
    if (g.locStars >= 0) SetShaderValue(g.shader, g.locStars, &g.stars, SHADER_UNIFORM_FLOAT);
    if (g.locTexSize >= 0) SetShaderValue(g.shader, g.locTexSize, texSize, SHADER_UNIFORM_VEC2);
    if (g.locLodBase >= 0) SetShaderValue(g.shader, g.locLodBase, &lodBase, SHADER_UNIFORM_FLOAT);
    float detailMix = 0.0f;
    if (detail && detail->texture.id != 0 && detail->mix > 0.0f
        && detail->widthKm > 0.0 && detail->heightKm > 0.0 && g.locDetailMix >= 0)
    {
        // Radians of latitude to v, of longitude to u: R / extent, the
        // longitude's scaled by the window's cos(scale latitude).
        const double radiusKm = 1737.4;
        float frame[4] = { (float)(detail->latDeg * DEG2RAD), (float)(detail->lonDeg * DEG2RAD),
                           (float)(radiusKm * std::cos(detail->scaleLatDeg * DEG2RAD) / detail->widthKm),
                           (float)(radiusKm / detail->heightKm) };
        detailMix = std::clamp(detail->mix, 0.0f, 1.0f);
        SetShaderValueTexture(g.shader, g.locDetail, detail->texture);
        SetShaderValue(g.shader, g.locDetailFrame, frame, SHADER_UNIFORM_VEC4);
        // With the mosaic these are all four of the extra texture units
        // raylib binds for one draw (RL_DEFAULT_BATCH_MAX_TEXTURE_UNITS):
        // a fifth would be dropped without a word.
        const bool lows = detail->low.id != 0 && detail->photoLow.id != 0
                       && g.locDetailLow >= 0 && g.locPhotoLow >= 0;
        float match = lows ? std::clamp(detail->match, 0.0f, 1.0f) : 0.0f;
        if (lows)
        {
            SetShaderValueTexture(g.shader, g.locDetailLow, detail->low);
            SetShaderValueTexture(g.shader, g.locPhotoLow, detail->photoLow);
        }
        if (g.locDetailMatch >= 0) SetShaderValue(g.shader, g.locDetailMatch, &match, SHADER_UNIFORM_FLOAT);
        float edge = std::clamp(detail->edge, 0.0f, 0.5f);
        if (g.locDetailEdge >= 0) SetShaderValue(g.shader, g.locDetailEdge, &edge, SHADER_UNIFORM_FLOAT);
    }
    if (g.locDetailMix >= 0) SetShaderValue(g.shader, g.locDetailMix, &detailMix, SHADER_UNIFORM_FLOAT);
    float passNo = (float)pass;
    if (g.locPass >= 0) SetShaderValue(g.shader, g.locPass, &passNo, SHADER_UNIFORM_FLOAT);

    // Through a 1x1 texture, not DrawRectangle: a plain rectangle is
    // textured from a few texels of the font atlas, so fragTexCoord
    // barely moves across it and the whole quad samples one point.
    DrawTexturePro(g.white, Rectangle{0, 0, 1, 1},
                   Rectangle{0, 0, (float)screenWidth, (float)screenHeight},
                   Vector2{0, 0}, 0.0f, WHITE);
    // Ending the shader draws the batch: a second pass sets its uniforms
    // only after this one is on screen.
    EndShaderMode();
}

} // namespace

void DrawLunarGlobeView(const OrbitalCamera& cam, int screenWidth, int screenHeight,
                        const LunarGlobeDetail* detail, const LunarGlobeDetail* over)
{
    if (!Init()) return;
    DrawGlobePass(cam, screenWidth, screenHeight, detail, 0);
    if (!over || over->texture.id == 0 || g.locPass < 0) return;
    if (over->match < 1.0f && over->tone > 0.0f && over->low.id != 0 && over->photoLow.id != 0)
    {
        // 2 x src x dst: the tone pass writes half the factor.
        LunarGlobeDetail tone = *over;
        tone.mix = over->tone;
        rlSetBlendFactors(RL_DST_COLOR, RL_SRC_COLOR, RL_FUNC_ADD);
        BeginBlendMode(BLEND_CUSTOM);
        DrawGlobePass(cam, screenWidth, screenHeight, &tone, 2);
        EndBlendMode();
    }
    if (over->mix > 0.0f)
        DrawGlobePass(cam, screenWidth, screenHeight, over, 1);
}

bool UpdateLunarGlobeInput(int screenWidth, int screenHeight, float dtSeconds)
{
    OrbitalCamera cam = GetOrbitalCamera();
    double radius = OrbitalDiscRadiusPx(screenWidth, screenHeight);
    if (radius <= 0.0) return false;

    float wheel = GetMouseWheelMove();
    if (wheel != 0.0f)
    {
        // The wheel stops where the mosaic does; only a descent flight
        // is allowed deeper, and it ends by handing over to the DEM.
        cam.zoom = std::clamp(cam.zoom * std::pow(1.18, (double)wheel),
                              ORBITAL_ZOOM_MIN, ORBITAL_ZOOM_USER_MAX);
    }

    Vector2 m = GetMousePosition();
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
    {
        g.dragging = true;
        g.dragFrom = m;
        g.pressAt = m;
        g.movedThisPress = false;    // cleared here, so it survives the release
    }
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) g.dragging = false;

    bool spun = false;
    if (g.dragging)
    {
        double dx = m.x - g.dragFrom.x;
        double dy = m.y - g.dragFrom.y;
        if (std::hypot(m.x - g.pressAt.x, m.y - g.pressAt.y) > DRAG_THRESHOLD_PX)
            g.movedThisPress = true;
        if (dx != 0.0 || dy != 0.0)
        {
            // Dragging by one radius turns the globe a quarter turn,
            // which keeps the surface moving with the pointer at the
            // centre without running away near the limb.
            cam.subLonDeg -= dx / radius * 90.0;
            cam.subLatDeg += dy / radius * 90.0;
            g.dragFrom = m;
            spun = true;
        }
    }
    else if (g.spinDegPerSec != 0.0)
    {
        cam.subLonDeg += g.spinDegPerSec * (double)dtSeconds;
    }

    SetOrbitalCamera(cam);
    return spun;
}

bool LunarGlobeWasDragged() { return g.movedThisPress; }

void SetLunarGlobeSpin(double degreesPerSecond) { g.spinDegPerSec = degreesPerSecond; }

void SetLunarGlobeSun(double sunLonDeg, double sunLatDeg, float mix)
{
    g.sunLonDeg = sunLonDeg;
    g.sunLatDeg = sunLatDeg;
    g.sunMix = std::clamp(mix, 0.0f, 1.0f);
}

void UnloadLunarGlobe()
{
    if (!g.tried) return;
    if (g.albedo.id != 0) UnloadTexture(g.albedo);
    if (g.white.id != 0) UnloadTexture(g.white);
    if (g.ok) UnloadShader(g.shader);
    g = Globe{};
}
