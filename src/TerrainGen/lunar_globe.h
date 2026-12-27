#ifndef LUNAR_GLOBE_H
#define LUNAR_GLOBE_H

#include "raylib.h"
#include "terrain_synthesis.h"

// The moon as a globe you can turn, zoom and click.
//
// Drawn as ONE screen-space quad through a fragment shader that inverts
// an orthographic projection per pixel. No sphere mesh, which buys three
// things: the silhouette is a perfect circle at every zoom instead of a
// polygon, there is no UV seam or pole pinch where the mosaic wraps, and
// the shader runs the same projection the picker does
// (OrbitalPickToLatLon, terrain_synthesis.h) -- so what you click is
// always the pixel you pointed at.
//
// The imagery is the real LROC WAC global mosaic the terrain synthesizer
// already ships, sampled equirectangularly, so the globe is the same
// moon the ground below it is built from.
//
// Camera state lives in terrain_synthesis.h (GetOrbitalCamera), not
// here, because the projection functions need it and they must not
// depend on GL.

// Build the shader and upload the mosaic. Needs a live GL context; safe
// to call every frame (it returns immediately once ready). Returns false
// if the mosaic or the shader could not be loaded, in which case the
// caller should fall back to the baked disc texture.
bool LunarGlobeReady();

// A picture of the ground laid into the globe where it lies -- the deep
// zoom's ground (RenderManager::SurveyGlobeDetail): an image in latitude
// and longitude about (latDeg, lonDeg), widthKm x heightKm, its longitude
// scaled by cos(scaleLatDeg) -- the window chains' own projection -- with
// north at v = 0, as they draw. Mixed over the mosaic by `mix` times its
// alpha, faded out over its last few per cent at the edges. Needs GLSL 330
// or ES 3.00; ignored on ES 1.00. The caller owns the texture.
struct LunarGlobeDetail
{
    Texture2D texture = {};
    // The picture and the mosaic, each averaged over the same cells (a
    // few tens of km): the picture is drawn at the photograph's tone at
    // that scale, so it meets the globe round it without a step. Without
    // them it is drawn as built.
    Texture2D low = {}, photoLow = {};
    double latDeg = 0.0, lonDeg = 0.0;
    double widthKm = 0.0, heightKm = 0.0;
    double scaleLatDeg = 0.0;
    float mix = 0.0f;
    float edge = 0.03f;                     // its edge fades over this fraction of it
    float match = 1.0f;                     // with low and photoLow: 1 at the photograph's tone, 0 as built
    float tone = 0.0f;                      // as an `over`: how far the tone round it follows it
};

// Draw the globe filling the given viewport, centred. Pure 2D: no depth
// buffer, no camera mode, nothing to restore -- HUD drawn afterwards
// simply lands on top. With a detail, that picture where it lies; with
// `over`, a second one laid over it (in a second pass: the first can take
// all the texture units a draw has).
void DrawLunarGlobe(int screenWidth, int screenHeight,
                    const LunarGlobeDetail* detail = nullptr,
                    const LunarGlobeDetail* over = nullptr);

// The same, through a given camera rather than the orbital one, and at any
// zoom -- the orbital camera stops at ORBITAL_ZOOM_MAX. What a window rung
// shows past the edge of its ground while it is dragged.
void DrawLunarGlobeView(const OrbitalCamera& camera, int screenWidth, int screenHeight,
                        const LunarGlobeDetail* detail = nullptr,
                        const LunarGlobeDetail* over = nullptr);

// The mosaic's texel, km: what the globe can show before it only magnifies.
double LunarGlobeTexelKm();

// Turn and zoom from the mouse: left-drag spins, the wheel zooms about
// the centre, and the globe drifts on its own when left alone if
// SetLunarGlobeSpin has asked it to. dtSeconds drives the drift.
// Returns true on frames where the drag actually turned the globe.
bool UpdateLunarGlobeInput(int screenWidth, int screenHeight, float dtSeconds);

// Did the press that is happening (or just ended) move far enough to be
// a drag rather than a click? A caller that treats a click on the moon
// as "go here" asks this on mouse-release, so spinning the globe does
// not also select a landing site. Stays true until the next press.
bool LunarGlobeWasDragged();

// The drift rate, degrees of longitude per second (0 stops it, and is
// where it starts). LUNAR_GLOBE_SPIN_DEG_PER_SEC is the one the game and
// lunar_map switch on with a right-click at level 1.
const double LUNAR_GLOBE_SPIN_DEG_PER_SEC = 2.5;
void SetLunarGlobeSpin(double degreesPerSecond);

// Sunlight. mix 0 draws the mosaic flat, as the baked discs did; 1 is a
// full terminator with the night side in earthshine. The direction is a
// longitude in the moon's own frame, so it can be driven from game time.
void SetLunarGlobeSun(double sunLonDeg, double sunLatDeg, float mix);

void UnloadLunarGlobe();

#endif // LUNAR_GLOBE_H
