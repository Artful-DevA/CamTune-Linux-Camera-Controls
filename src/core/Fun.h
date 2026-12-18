// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Blur.h"
#include "Frame.h"
#include "Params.h"
#include "ThreadPool.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cam {

// Parses an Adobe/Resolve .cube 3D LUT. Returns false with a message on error.
bool parseCubeLut(const std::string &text, CubeLut &out, std::string &error);
bool loadCubeLut(const std::string &path, CubeLut &out, std::string &error);

// Where the person's head is, in luma pixels of the current frame.
struct HeadPosition {
    bool found = false;
    double cx = 0, cy = 0; // centre of the head
    double top = 0;        // top of the head
    double width = 0;      // head width
};

// Estimates the head from a person mask (255 = person, luma resolution).
HeadPosition findHead(const uint8_t *mask, int w, int h);

// Picture filters, distortions, custom looks and overlays (see EffectParams).
// Not thread-safe; owned by the processing thread.
class FunRenderer {
public:
    void setParams(const EffectParams &p);
    bool active() const;
    // Whether apply() would use a person mask to find the head.
    bool needsHead() const;
    // mask: person mask at the frame's luma resolution, or null.
    void apply(Frame &frame, ThreadPool &pool, const uint8_t *mask);

private:
    void trackHead(const uint8_t *mask, int w, int h);
    void applyLook(Frame &f, ThreadPool &pool);
    void applyDistortion(Frame &f, ThreadPool &pool);
    void applyCustomLook(Frame &f, ThreadPool &pool);
    void drawOverlay(Frame &f, ThreadPool &pool);
    void drawHolidayLights(Frame &f);

    // Decorations (Decorations.cpp)
    bool particleSeason() const;
    bool builtinFrame() const;
    void drawFrameStyle(Frame &f, ThreadPool &pool);
    void drawSeasonal(Frame &f, ThreadPool &pool);
    void updateParticles(int w, int h);
    void drawParticles(Frame &f);
    void drawHalloween(Frame &f);
    void updateFireworks(int w, int h);
    void drawFireworks(Frame &f);
    void drawHud(Frame &f);
    void prepareOverlay(int w, int h);
    void prepareLookTable();

    EffectParams m_params;
    uint64_t m_frame = 0;
    uint32_t m_rng = 0x9e3779b9u;

    HeadPosition m_head;      // smoothed
    int m_headMissing = 0;    // frames since the head was last seen

    std::vector<uint8_t> m_copy[3]; // source planes for warps / neighbourhood filters
    std::vector<uint8_t> m_tmp;
    GaussianBlur m_blur;

    // Overlay converted at frame resolution.
    const RgbaImage *m_overlaySrc = nullptr;
    int m_overlayW = 0, m_overlayH = 0;
    std::vector<uint8_t> m_overlayY, m_overlayA, m_overlayU, m_overlayV, m_overlayCA;

    // Holiday-light bulb shape, computed once per bulb size: body coverage,
    // glow falloff and hot-centre weight, at luma and chroma resolution.
    double m_lightS = 0;
    int m_lightR = 0, m_lightRc = 0;
    std::vector<float> m_lBody, m_lGlow, m_lHot, m_cBody, m_cGlow;

    // Falling seasonal particles (snow, leaves, petals).
    struct Particle {
        double x = 0, y = 0, vx = 0, vy = 0, baseVx = 0;
        double size = 1, phase = 0, angle = 0, spin = 0, alpha = 1;
        int colour = 0;
        bool passer = false; // ignores the face, so a few drift across it
    };
    std::vector<Particle> m_particles;
    std::string m_particleKind;
    int m_particleW = 0, m_particleH = 0;
    uint32_t m_particleRng = 0x2545f491u;
    uint64_t m_nextPasser = 0; // frame when the next particle is sent across the face

    // Fireworks: rockets climbing to their burst point, then flat cartoon
    // bursts of rounded rays and dots.
    struct Spark {
        double x = 0, y = 0, vx = 0, vy = 0;
        double burstY = 0;     // rockets: where they burst
        double age = 0;        // bursts: frames since the burst
        double radius = 0;     // bursts: how far the rays reach
        double angle = 0;      // bursts: rotation of the ray pattern
        int rays = 12;
        int colour = 0, colour2 = 0;
        bool rocket = false;
        bool done = false;
        bool passer = false;   // the occasional burst near the head
    };
    std::vector<Spark> m_sparks;
    int m_fireW = 0, m_fireH = 0;
    uint64_t m_nextShow = 0;   // frame of the next launch
    int m_shows = 0;

    // Cached per-size masks for the built-in frame styles and the cobweb.
    std::string m_frameKind;
    int m_frameW = 0, m_frameH = 0;
    std::vector<float> m_frameMap, m_frameMap2;
    int m_webW = 0, m_webH = 0;
    std::vector<float> m_web;

    // Name tag / badge images converted to premultiplied Y, U, V, A.
    struct HudCache {
        const RgbaImage *src = nullptr;
        int w = 0, h = 0;
        std::vector<uint8_t> planes[4];
    };
    std::vector<HudCache> m_hudCache;

    // Custom look as a YUV -> YUV grid.
    const CubeLut *m_lookSrc = nullptr;
    static constexpr int kLookGrid = 33;
    std::vector<uint8_t> m_lookTable; // kLookGrid^3 * 3
};

} // namespace cam
