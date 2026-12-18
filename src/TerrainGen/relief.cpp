#include "relief.h"

#include "raylib.h"
#include "lunar_dem_shared.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

#if defined(PLATFORM_WEB) || defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#define RELIEF_WEB 1
#else
#define RELIEF_WEB 0
#endif

namespace
{

// The tile grid: tools/relief/build_relief.py writes level 0's. Level 1
// is half its resolution, each tile the 2x2 average of four level-0 tiles,
// made here as they are read -- exact, because the LOLA base the codes
// sit above is bilinear within every level-1 pixel (its cell edges fall
// on 1/64 deg), so the average of the details is the detail of the
// average. A window too wide to resolve level 0's 237 m reads level 1:
// the district zoomed out, 1066 km across, wanted 100 level-0 tiles from
// a cache of 96, and thrashed for ever on the 1.9 km model (2026-12-18).
struct Level
{
    int ppd;            // pixels per degree
    int tile;           // pixels per tile side
    int cols, rows;
    int globalW, globalH;
};
const Level LEVELS[2] = {
    { 128, 512, 90, 45, 360 * 128, 180 * 128 },     // 4 deg tiles, from the files
    {  64, 512, 45, 23, 360 * 64,  180 * 64 },      // 8 deg tiles, the last row half past the pole
};
const int LEVEL_KEY = 10000;             // key = level * LEVEL_KEY + row * cols + col
const double STEP_M = 7.0;               // metres per code step
const double MOON_KM_PER_DEG = 30.32268;

// A window's data are at most 2048 px across (GenerateSurfaceWindowGPU);
// past this span they cannot resolve level 0, and level 1 is as good.
const double LEVEL1_SPAN_KM = 2048.0 * (MOON_KM_PER_DEG / 64.0) / 1.33;     // ~730 km
// Nor may one window want more tiles than the cache keeps.
const int MAX_WINDOW_TILES = 64;

// A window with less than this share of measured relief keeps the
// synthesizer: LOLA alone, at 1.9 km, is smoother than what it replaces.
const double MIN_COVERAGE = 0.5;

// Decoded tiles kept: 512x512 bytes each, so 96 is 24 MB -- a district
// window touches about 36, a zoomed-out one about as many of level 1's.
// A tile asked about in the last few seconds is never the one let go, so
// a window that needs more than this costs memory, never a reload loop.
const size_t MAX_READY = 96;
const double KEEP_S = 3.0;

enum class State { UNKNOWN, LOADING, READY, ABSENT };

struct Tile
{
    State state = State::UNKNOWN;
    std::vector<unsigned char> px;       // tile x tile codes, row 0 north
    unsigned int lastUsed = 0;
    double lastAsked = 0.0;              // seconds, Now()
    int pending = 0;                     // level 1: children still on their way
    bool anyChild = false;               // level 1: a child arrived with codes
};

std::unordered_map<int, Tile> g_tiles;
unsigned int g_clock = 0;
// The desktop builds CPU windows on worker threads; the browser's fetch
// callbacks run on its one thread between frames.
std::recursive_mutex g_lock;
std::string g_source;
bool g_sourceSet = false;

double Now()
{
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

int KeyOf(int level, int row, int col)
{
    return level * LEVEL_KEY + row * LEVELS[level].cols + col;
}

const std::string& Source()
{
    if (!g_sourceSet)
    {
#if RELIEF_WEB
        g_source = emscripten_run_script_string(
            "(window.COLONY_RELIEF_URL || 'relief/')");
#else
        g_source = "data/relief";
#endif
        g_sourceSet = true;
    }
    return g_source;
}

void EvictIfFull()
{
    size_t ready = 0;
    for (auto& kv : g_tiles) if (kv.second.state == State::READY) ready++;
    double now = Now();
    while (ready > MAX_READY)
    {
        auto victim = g_tiles.end();
        for (auto it = g_tiles.begin(); it != g_tiles.end(); ++it)
        {
            if (it->second.state != State::READY) continue;
            if (now - it->second.lastAsked < KEEP_S) continue;
            if (victim == g_tiles.end() || it->second.lastUsed < victim->second.lastUsed)
                victim = it;
        }
        if (victim == g_tiles.end()) break;
        g_tiles.erase(victim);          // UNKNOWN again: fetched again if wanted
        ready--;
    }
}

bool Decode(const unsigned char* data, int size, std::vector<unsigned char>* out)
{
    const int TILE = LEVELS[0].tile;
    Image img = LoadImageFromMemory(".jpg", data, size);
    if (img.data == nullptr) return false;
    bool ok = (img.width == TILE && img.height == TILE);
    if (ok)
    {
        ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_GRAYSCALE);
        const unsigned char* p = (const unsigned char*)img.data;
        out->assign(p, p + (size_t)TILE * TILE);
    }
    UnloadImage(img);
    return ok;
}

void Arrived(int key, const unsigned char* data, int size)
{
    Tile& t = g_tiles[key];
    t.state = Decode(data, size, &t.px) ? State::READY : State::ABSENT;
    t.lastUsed = ++g_clock;
    if (t.state == State::READY) EvictIfFull();
}

// A level-1 tile's quadrant q (0 NW, 1 NE, 2 SW, 3 SE) from a level-0
// tile's codes, averaged 2x2; null for a child that does not exist.
void AddChild(Tile& parent, int q, const unsigned char* child)
{
    const int T = LEVELS[0].tile, H = T / 2;
    if (child)
    {
        parent.anyChild = true;
        int ox = (q & 1) * H, oy = (q >> 1) * H;
        for (int y = 0; y < H; y++)
        {
            const unsigned char* a = child + (size_t)(2 * y) * T;
            const unsigned char* b = a + T;
            unsigned char* o = parent.px.data() + (size_t)(oy + y) * T + ox;
            for (int x = 0; x < H; x++)
                o[x] = (unsigned char)((a[2 * x] + a[2 * x + 1] + b[2 * x] + b[2 * x + 1] + 2) / 4);
        }
    }
    if (--parent.pending == 0)
    {
        parent.state = parent.anyChild ? State::READY : State::ABSENT;
        if (!parent.anyChild) parent.px.clear();
        parent.lastUsed = ++g_clock;
        if (parent.state == State::READY) EvictIfFull();
    }
}

std::string TileName(int row, int col)
{
    char name[64];
    std::snprintf(name, sizeof(name), "r128_%02d_%02d.jpg", row, col);
    return name;
}

#if RELIEF_WEB
void OnLoad(void* arg, void* buffer, int size)
{
    Arrived((int)(intptr_t)arg, (const unsigned char*)buffer, size);
}
void OnError(void* arg)
{
    g_tiles[(int)(intptr_t)arg].state = State::ABSENT;
}
// A level-1 tile's child: arg is the parent's key * 4 + quadrant. A parent
// dropped meanwhile (SetReliefSource) takes nothing.
Tile* ParentOf(void* arg)
{
    auto it = g_tiles.find((int)((intptr_t)arg / 4));
    return (it != g_tiles.end() && it->second.state == State::LOADING) ? &it->second : nullptr;
}
void OnChildLoad(void* arg, void* buffer, int size)
{
    Tile* p = ParentOf(arg);
    if (!p) return;
    std::vector<unsigned char> codes;
    bool ok = Decode((const unsigned char*)buffer, size, &codes);
    AddChild(*p, (int)((intptr_t)arg % 4), ok ? codes.data() : nullptr);
}
void OnChildError(void* arg)
{
    Tile* p = ParentOf(arg);
    if (p) AddChild(*p, (int)((intptr_t)arg % 4), nullptr);
}
#endif

// A level-0 tile's codes, read now (the desktop) -- false if it is absent.
bool ReadLevel0(int row, int col, std::vector<unsigned char>* codes)
{
#if RELIEF_WEB
    (void)row; (void)col; (void)codes;
    return false;
#else
    std::string path = Source() + "/" + TileName(row, col);
    int size = 0;
    unsigned char* data = FileExists(path.c_str()) ? LoadFileData(path.c_str(), &size) : nullptr;
    if (!data) return false;
    bool ok = Decode(data, size, codes);
    UnloadFileData(data);
    return ok;
#endif
}

// Ask for a tile. On the desktop it is there (or absent) when this returns.
void Request(int level, int row, int col)
{
    int key = KeyOf(level, row, col);
    Tile& t = g_tiles[key];
    t.lastAsked = Now();
    if (t.state != State::UNKNOWN) return;
    if (level == 0)
    {
#if RELIEF_WEB
        t.state = State::LOADING;
        std::string url = Source() + TileName(row, col);
        emscripten_async_wget_data(url.c_str(), (void*)(intptr_t)key, OnLoad, OnError);
#else
        std::vector<unsigned char> codes;
        if (ReadLevel0(row, col, &codes))
        {
            t.px.swap(codes);
            t.state = State::READY;
            t.lastUsed = ++g_clock;
            EvictIfFull();
        }
        else t.state = State::ABSENT;
#endif
        return;
    }

    // Level 1: four level-0 children, from the cache where they are in it.
    t.state = State::LOADING;
    t.px.assign((size_t)LEVELS[0].tile * LEVELS[0].tile, 128);
    t.pending = 4;
    t.anyChild = false;
    for (int q = 0; q < 4; q++)
    {
        int cr = 2 * row + (q >> 1), cc = 2 * col + (q & 1);
        // g_tiles may rehash below: find the parent again each time.
        Tile& parent = g_tiles[key];
        if (cr >= LEVELS[0].rows)
        {
            AddChild(parent, q, nullptr);
            continue;
        }
        auto it = g_tiles.find(KeyOf(0, cr, cc));
        if (it != g_tiles.end() && it->second.state == State::READY)
        {
            it->second.lastUsed = ++g_clock;
            AddChild(parent, q, it->second.px.data());
            continue;
        }
        if (it != g_tiles.end() && it->second.state == State::ABSENT)
        {
            AddChild(parent, q, nullptr);
            continue;
        }
#if RELIEF_WEB
        std::string url = Source() + TileName(cr, cc);
        emscripten_async_wget_data(url.c_str(), (void*)(intptr_t)(key * 4 + q),
                                   OnChildLoad, OnChildError);
#else
        std::vector<unsigned char> codes;
        bool ok = ReadLevel0(cr, cc, &codes);
        AddChild(parent, q, ok ? codes.data() : nullptr);
#endif
    }
}

// The window's extent in degrees, as the chains frame it.
struct Extent
{
    double latTop, latSpan, lon0, lonSpan;
};

Extent ExtentOf(double latDeg, double lonDeg, double spanKm, double scaleLatDeg)
{
    const double D2R = 3.14159265358979323846 / 180.0;
    Extent e;
    e.latSpan = spanKm / MOON_KM_PER_DEG;
    double sl = (scaleLatDeg > 90.0) ? latDeg : scaleLatDeg;
    e.lonSpan = e.latSpan / std::max(0.2, std::cos(sl * D2R));
    e.latTop = latDeg + e.latSpan * 0.5;
    e.lon0 = lonDeg - e.lonSpan * 0.5;
    return e;
}

// Every tile of a level the extent touches, one pixel of margin for the
// bilinear.
template <typename F>
void ForEachTile(const Extent& e, int level, F fn)
{
    const Level& L = LEVELS[level];
    double m = 1.0 / L.ppd;
    int r0 = std::clamp((int)std::floor((90.0 - (e.latTop + m)) * L.ppd) / L.tile, 0, L.rows - 1);
    int r1 = std::clamp((int)std::floor((90.0 - (e.latTop - e.latSpan - m)) * L.ppd) / L.tile, 0, L.rows - 1);
    long long c0 = (long long)std::floor((e.lon0 - m + 180.0) * L.ppd) / L.tile;
    long long c1 = (long long)std::floor((e.lon0 + e.lonSpan + m + 180.0) * L.ppd) / L.tile;
    if (c1 - c0 >= L.cols) c1 = c0 + L.cols - 1;
    for (int r = r0; r <= r1; r++)
        for (long long c = c0; c <= c1; c++)
            fn(r, (int)(((c % L.cols) + L.cols) % L.cols));
}

// The level a window of this span reads: the finest it can resolve and
// the cache can hold.
int LevelFor(const Extent& e, double spanKm)
{
    if (spanKm > LEVEL1_SPAN_KM) return 1;
    int n = 0;
    ForEachTile(e, 0, [&](int, int) { n++; });
    return (n > MAX_WINDOW_TILES) ? 1 : 0;
}

// The tiles one window reads, looked up once rather than per tap.
struct TileTable
{
    const Level* L = &LEVELS[0];
    const unsigned char* px[45][90] = {};
    // One code-grid value, in metres of detail; 0 where there is no tile.
    float DetailAt(long long gx, long long gy) const
    {
        gy = std::clamp(gy, 0LL, (long long)L->globalH - 1);
        gx = ((gx % L->globalW) + L->globalW) % L->globalW;
        const unsigned char* p = px[gy / L->tile][gx / L->tile];
        if (!p) return 0.0f;
        unsigned char v = p[(size_t)(gy % L->tile) * L->tile + (size_t)(gx % L->tile)];
        return (float)(((int)v - 128) * STEP_M);
    }
};

} // namespace

DistrictStyle GetDistrictStyle()
{
    // Decided once, and the first ask can come from a worker thread (the
    // desktop builds windows off the main one): a static's initialiser is
    // the one place that is safe.
    static const DistrictStyle style = []()
    {
        const char* v = std::getenv("COLONY_DISTRICT");
#if RELIEF_WEB
        // A browser has no environment: ?district= is the same switch.
        if (!v)
        {
            int web = EM_ASM_INT({
                var m = /[?&]district=(relief|super)/.exec(window.location.search);
                return m ? (m[1] == 'super' ? 2 : 1) : 0;
            });
            if (web != 0) v = (web == 2) ? "super" : "relief";
        }
#endif
        // Supersampled unless relief is asked for: the playtests found it
        // the style that continues into level 3 (level2-relief.md 6).
        bool super = !(v && std::strcmp(v, "relief") == 0);
        TraceLog(LOG_INFO, "TERRAIN: district style: %s",
                 super ? "supersampled" : "real relief");
        return super ? DistrictStyle::SUPERSAMPLED : DistrictStyle::RELIEF;
    }();
    return style;
}

GroundStyle GetGroundStyle()
{
    static const GroundStyle style = []()
    {
        const char* v = std::getenv("COLONY_GROUND");
        bool districtAsked = std::getenv("COLONY_DISTRICT") != nullptr;
#if RELIEF_WEB
        if (!v)
        {
            int web = EM_ASM_INT({
                var m = /[?&]ground=(surface|chain)/.exec(window.location.search);
                return m ? (m[1] == 'chain' ? 2 : 1) : 0;
            });
            if (web != 0) v = (web == 2) ? "chain" : "surface";
        }
        if (!districtAsked)
            districtAsked = EM_ASM_INT({
                return /[?&]district=(relief|super)/.test(window.location.search) ? 1 : 0;
            }) != 0;
#endif
        // The one surface unless the chain is asked for -- by name, or by
        // asking for one of its district styles.
        bool chain = v ? std::strcmp(v, "chain") == 0 : districtAsked;
        TraceLog(LOG_INFO, "TERRAIN: ground: %s", chain ? "chain" : "one surface");
        return chain ? GroundStyle::CHAIN : GroundStyle::SURFACE;
    }();
    return style;
}

namespace
{
std::atomic<bool> g_surfaceInUse{false};
}

void SetSurfaceInUse(bool on)
{
    g_surfaceInUse = on;
}

bool ReliefActive()
{
    return GetDistrictStyle() == DistrictStyle::RELIEF || g_surfaceInUse;
}

const char* DistrictStyleName()
{
    return GetDistrictStyle() == DistrictStyle::RELIEF ? "real relief" : "supersampled";
}

void SetReliefSource(const char* dirOrUrl)
{
    std::lock_guard<std::recursive_mutex> hold(g_lock);
    g_source = dirOrUrl ? dirOrUrl : "";
    g_sourceSet = true;
    g_tiles.clear();
}

void ReliefPrefetch(double latDeg, double lonDeg, double spanKm, double scaleLatDeg)
{
    if (!ReliefActive()) return;
    std::lock_guard<std::recursive_mutex> hold(g_lock);
    Extent e = ExtentOf(latDeg, lonDeg, spanKm, scaleLatDeg);
    int level = LevelFor(e, spanKm);
    ForEachTile(e, level, [&](int r, int c) { Request(level, r, c); });
}

namespace
{
// The tiles a window reads, counted: how many, how many have codes, and
// whether any is still unknown or on its way. Asking keeps them cached.
struct Census
{
    int want = 0, ready = 0;
    bool settled = true;
};
Census Count(double latDeg, double lonDeg, double spanKm, double scaleLatDeg)
{
    Census n;
    Extent e = ExtentOf(latDeg, lonDeg, spanKm, scaleLatDeg);
    int level = LevelFor(e, spanKm);
    double now = Now();
    ForEachTile(e, level, [&](int r, int c) {
        n.want++;
        auto it = g_tiles.find(KeyOf(level, r, c));
        if (it == g_tiles.end() || it->second.state == State::UNKNOWN
            || it->second.state == State::LOADING)
        {
            n.settled = false;
            return;
        }
        it->second.lastAsked = now;
        if (it->second.state == State::READY) n.ready++;
    });
    return n;
}
} // namespace

bool ReliefWindowSettled(double latDeg, double lonDeg, double spanKm, double scaleLatDeg)
{
    if (!ReliefActive()) return true;
    std::lock_guard<std::recursive_mutex> hold(g_lock);
    return Count(latDeg, lonDeg, spanKm, scaleLatDeg).settled;
}

bool ReliefWindowCovered(double latDeg, double lonDeg, double spanKm, double scaleLatDeg)
{
    if (!ReliefActive()) return false;
    std::lock_guard<std::recursive_mutex> hold(g_lock);
    Census n = Count(latDeg, lonDeg, spanKm, scaleLatDeg);
    return n.settled && n.want > 0 && (double)n.ready / n.want >= MIN_COVERAGE;
}

bool ReliefWindowM(double latDeg, double lonDeg, double spanKm, int res,
                   std::vector<float>* metres, double scaleLatDeg)
{
    if (!metres || res < 8 || spanKm <= 0.0) return false;
    if (!ReliefActive()) return false;
    const LolaDem* dem = GetLunarDem();
    if (!dem || !dem->IsLoaded()) return false;

    std::lock_guard<std::recursive_mutex> hold(g_lock);
    Extent e = ExtentOf(latDeg, lonDeg, spanKm, scaleLatDeg);
    int level = LevelFor(e, spanKm);
    // Every tile asked for first, then looked up: on the desktop a request
    // can let an older tile go, and a pointer taken before it would dangle.
    ForEachTile(e, level, [&](int r, int c) { Request(level, r, c); });
    int want = 0, ready = 0;
    bool loading = false;
    static TileTable table;              // under g_lock; 32 KB, so not on the stack
    table = TileTable{};
    table.L = &LEVELS[level];
    ForEachTile(e, level, [&](int r, int c) {
        Tile& t = g_tiles[KeyOf(level, r, c)];
        want++;
        if (t.state == State::LOADING || t.state == State::UNKNOWN) loading = true;
        if (t.state == State::READY)
        {
            ready++;
            t.lastUsed = ++g_clock;
            table.px[r][c] = t.px.data();
        }
    });
    if (loading) return false;
    if (want == 0 || (double)ready / want < MIN_COVERAGE) return false;

    const double ppd = LEVELS[level].ppd;
    metres->resize((size_t)res * res);
    const double dLat = e.latSpan / res, dLon = e.lonSpan / res;
    for (int y = 0; y < res; y++)
    {
        double lat = e.latTop - (y + 0.5) * dLat;
        double gy = (90.0 - lat) * ppd - 0.5;
        long long y0 = (long long)std::floor(gy);
        float fy = (float)(gy - (double)y0);
        float* row = metres->data() + (size_t)y * res;
        for (int x = 0; x < res; x++)
        {
            double lon = e.lon0 + (x + 0.5) * dLon;
            double gx = (lon + 180.0) * ppd - 0.5;
            long long x0 = (long long)std::floor(gx);
            float fx = (float)(gx - (double)x0);
            float d = (table.DetailAt(x0, y0) * (1.0f - fx) + table.DetailAt(x0 + 1, y0) * fx) * (1.0f - fy)
                    + (table.DetailAt(x0, y0 + 1) * (1.0f - fx) + table.DetailAt(x0 + 1, y0 + 1) * fx) * fy;
            row[x] = dem->GlobalBilinearM(lat, lon) + d;
        }
    }
    return true;
}
