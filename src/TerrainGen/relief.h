#ifndef RELIEF_H
#define RELIEF_H

// The moon's real relief, for the district level.
//
// Heights measured by stereo from Kaguya's Terrain Camera (the USGS
// Astrogeology DTMs), resampled to 128 px/deg (237 m) and stored as the
// height ABOVE the LOLA model the game already ships: 8-bit JPEG tiles, 4 x 4
// degrees each, detail = round((z - base) / 7 m) + 128, where base is the
// bilinear LOLA sample at the pixel centre (LolaDem::GlobalBilinearM). The
// whole moon is 85 MB, so it is streamed, never preloaded: read from disk
// on the desktop, fetched a tile at a time in the browser. Built by
// tools/relief/build_relief.py.
//
// Why it exists: at 200 km the synthesizer's inventions read as noise and
// the 1.33 km mosaic under them is soft; the study on 2026-09-24 (Sinus
// Medii, Tycho, Hadley, Tsiolkovskiy) found real relief lit by the game's
// own sun clearly better at every one, and the mosaic alone better than the
// synthesis. See docs/design/site-selection/level2-relief.md.

#include <vector>

// Windows at least this wide (km north-south) are drawn from real relief:
// the district level (200 km, built 355.6 km across a landscape screen) and
// its zoomed-out view. Level 3 and the Colony view (built 44.4 km) keep the
// synthesizer, whose detail is what they are for.
const double RELIEF_MIN_SPAN_KM = 150.0;

// Their colour is the mosaic blurred by this much. The mosaic was
// photographed under its own sun (at Sinus Medii from the west, 45 deg up);
// left sharp, that light and the relief's -- the game's, north-west at 35 --
// both shade every crater, which reads as ghost craters. Blurred, only its
// albedo remains and all the shading is the relief's.
const double RELIEF_ALBEDO_BLUR_KM = 2.5;

// Which ground the district is drawn with, chosen once:
// COLONY_DISTRICT=relief|super on the desktop, ?district=relief|super in a
// browser.
//   RELIEF: the moon's measured relief, as above.
//   SUPERSAMPLED (the default since 2026-12-17, when the playtests preferred
//     it for continuing into level 3): the terrain synthesizer -- the ground the site level is
//     built from, so a descent continues it unbroken -- built at
//     DISTRICT_SUPERSAMPLE times the size it is drawn and averaged down
//     (on the GPU; the CPU path builds it at its budgeted size). Option 2 of
//     the study, kept as a playtest beside the relief.
// Every relief entry point below answers as if no tile existed unless
// ReliefActive(), so nothing else has to ask.
enum class DistrictStyle { RELIEF, SUPERSAMPLED };
DistrictStyle GetDistrictStyle();
const char* DistrictStyleName();          // "real relief" | "supersampled"
const int DISTRICT_SUPERSAMPLE = 2;

// What every window (district, site, Colony view) is drawn with, chosen
// once: COLONY_GROUND=chain|surface on the desktop, ?ground=chain|surface
// in a browser.
//   SURFACE (the default since 2026-12-18): the one surface (phase 1 of
//     the ladder overhaul, GenerateSurfaceWindowGPU): the measured relief
//     plus synthetic detail below it, one sun, a function of place and
//     scale only -- so the site is the district's own ground seen closer.
//     GPU (GLSL 330 / ES 3.00) only; elsewhere the chain draws, exactly as
//     it did (terrain_gpu.h SurfaceGroundInUse says which).
//   CHAIN: the terrain chain, per window, in the district style above.
//     Asking for a district style (?district=relief|super) without a
//     ground asks for the chain: the old links still mean what they did.
enum class GroundStyle { CHAIN, SURFACE };
GroundStyle GetGroundStyle();

// The relief tiles are read: the district's relief style, or the one
// surface where it is drawn, which stands on them at every scale. Where
// the surface was asked for but cannot run, nothing is read -- the chain
// draws as it did. SetSurfaceInUse is SurfaceGroundInUse's to call.
bool ReliefActive();
void SetSurfaceInUse(bool on);

// Where the tiles live. On the desktop a directory (default data/relief,
// relative to the working directory); in the browser a URL prefix (default
// window.COLONY_RELIEF_URL, set by the deploy, else "relief/").
void SetReliefSource(const char* dirOrUrl);

// scaleLatDeg, in every call below: the latitude whose cosine widens a
// window east-west. By default the window's own; a piece of a bigger
// picture passes the picture's, so the pieces share one projection and
// meet edge to edge (the one surface's skirts, rendermanager_survey.cpp).
const double RELIEF_OWN_LAT = 999.0;

// A window's heights in metres on the chain's own frame -- res x res, row 0
// north, spanKm north-south about the centre and widened by 1/cos(lat) east-
// west, exactly as RunChainGPU and MakeNoiseFrame frame it. False when the
// window cannot be drawn from real relief: a tile it needs is still on its
// way (the browser), or too little of it is covered by measured relief.
bool ReliefWindowM(double latDeg, double lonDeg, double spanKm, int res,
                   std::vector<float>* metres, double scaleLatDeg = RELIEF_OWN_LAT);

// Start fetching the tiles a window will need. Free on the desktop; in the
// browser it lets a flight or a drag hide the download.
void ReliefPrefetch(double latDeg, double lonDeg, double spanKm,
                    double scaleLatDeg = RELIEF_OWN_LAT);

// Every tile the window needs has arrived or is known to be absent, so a
// build now is final. A window built before this was built without relief.
bool ReliefWindowSettled(double latDeg, double lonDeg, double spanKm,
                         double scaleLatDeg = RELIEF_OWN_LAT);

// Settled, and covered well enough that ReliefWindowM draws it from real
// relief rather than handing it back to the synthesizer.
bool ReliefWindowCovered(double latDeg, double lonDeg, double spanKm,
                         double scaleLatDeg = RELIEF_OWN_LAT);

#endif // RELIEF_H
