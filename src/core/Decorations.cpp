// SPDX-License-Identifier: GPL-3.0-or-later
// Seasonal decorations, built-in frame styles and the name tag / badge layer
// of FunRenderer. Everything is drawn procedurally so it stays sharp at any
// output size and costs little per frame.
#include "Fun.h"
#include "FunUtil.h"

namespace cam {

using namespace fun_detail;

namespace {

double frand(uint32_t &s) { return (xorshift(s) & 0xffffff) / double(0x1000000); }

struct Yuv {
    double y, u, v;
};

Yuv yuvOf(double r, double g, double b)
{
    Yuv c;
    rgbToYuv(r, g, b, c.y, c.u, c.v);
    return c;
}

// Blends colour c with coverage a (0..1) into the luma pixel (x, y), and into the
// chroma pixel when (x, y) is its top-left luma sample, so each shape costs one
// pass and chroma follows the luma coverage.
inline void blendPixel(Frame &f, int x, int y, const Yuv &c, double a)
{
    if (a <= 0.003 || x < 0 || y < 0 || x >= f.width || y >= f.height)
        return;
    a = std::min(1.0, a);
    uint8_t &p = f.plane[0][size_t(y) * f.stride[0] + x];
    p = clampY(mix(p, c.y, a));
    if (((x | y) & 1) == 0) {
        uint8_t &u = f.plane[1][size_t(y / 2) * f.stride[1] + x / 2];
        uint8_t &v = f.plane[2][size_t(y / 2) * f.stride[2] + x / 2];
        u = clampC(mix(u, c.u, a));
        v = clampC(mix(v, c.v, a));
    }
}

// Draws an anti-aliased line of the given width.
void drawLine(Frame &f, double x0, double y0, double x1, double y1, double width, const Yuv &c, double alpha)
{
    const double minX = std::min(x0, x1) - width - 1, maxX = std::max(x0, x1) + width + 1;
    const double minY = std::min(y0, y1) - width - 1, maxY = std::max(y0, y1) + width + 1;
    const double dx = x1 - x0, dy = y1 - y0, len2 = std::max(1e-9, dx * dx + dy * dy);
    for (int y = std::max(0, int(minY)); y <= std::min(f.height - 1, int(maxY)); ++y)
        for (int x = std::max(0, int(minX)); x <= std::min(f.width - 1, int(maxX)); ++x) {
            const double px = x + 0.5 - x0, py = y + 0.5 - y0;
            const double t = std::clamp((px * dx + py * dy) / len2, 0.0, 1.0);
            const double ex = px - t * dx, ey = py - t * dy;
            const double d = std::sqrt(ex * ex + ey * ey);
            blendPixel(f, x, y, c, alpha * std::clamp(width / 2 - d + 0.5, 0.0, 1.0));
        }
}

} // namespace

bool FunRenderer::particleSeason() const
{
    const std::string &k = m_params.seasonal;
    return k == "snow" || k == "leaves" || k == "blossoms";
}

bool FunRenderer::builtinFrame() const
{
    const std::string &o = m_params.overlayPath;
    return o == kSoftFrameOverlay || o == kVignetteOverlay || o == kWindowLightOverlay;
}

// ---------------------------------------------------------------------------
// Seasonal
// ---------------------------------------------------------------------------

void FunRenderer::drawSeasonal(Frame &f, ThreadPool &)
{
    const std::string &k = m_params.seasonal;
    if (k == "lights")
        drawHolidayLights(f);
    else if (k == "halloween")
        drawHalloween(f);
    else if (k == "fireworks") {
        updateFireworks(f.width, f.height);
        drawFireworks(f);
    }
    else if (particleSeason()) {
        updateParticles(f.width, f.height);
        drawParticles(f);
    }
}

void FunRenderer::updateParticles(int w, int h)
{
    const std::string &kind = m_params.seasonal;
    const double k = h / 720.0; // sizes and speeds are designed at 720p
    const bool fresh = kind != m_particleKind || w != m_particleW || h != m_particleH;
    if (fresh) {
        m_particleKind = kind;
        m_particleW = w;
        m_particleH = h;
        int count = 110;
        if (kind == "leaves")
            count = 12;
        else if (kind == "blossoms")
            count = 26;
        m_particles.assign(size_t(count), Particle{});
    }
    uint32_t &rng = m_particleRng;
    auto spawn = [&](Particle &p, bool anywhere) {
        p.passer = false; // passers are scheduled below, one every 10-18 s
        p.phase = frand(rng) * 2 * kPi;
        p.angle = frand(rng) * 2 * kPi;
        p.alpha = 1;
        if (kind == "snow") {
            p.size = (2.5 + 4.0 * frand(rng)) * k;
            p.vy = (0.45 + 0.9 * frand(rng)) * k * (p.size / (4.5 * k));
            p.baseVx = (frand(rng) - 0.5) * 0.3 * k;
            p.alpha = 0.55 + 0.35 * frand(rng);
            p.x = frand(rng) * w;
        } else if (kind == "leaves") {
            p.size = (15 + 9 * frand(rng)) * k;
            p.vy = (0.55 + 0.45 * frand(rng)) * k;
            p.baseVx = (frand(rng) - 0.5) * 0.4 * k;
            p.spin = (frand(rng) - 0.5) * 0.05;
            p.colour = int(xorshift(rng) % 4);
            // Mostly from the top corners.
            const double side = frand(rng);
            p.x = side < 0.4 ? frand(rng) * w * 0.28 : side < 0.8 ? w - frand(rng) * w * 0.28 : frand(rng) * w;
        } else { // blossoms drift across with the wind
            p.size = (9 + 6 * frand(rng)) * k;
            p.vy = (0.45 + 0.4 * frand(rng)) * k;
            p.baseVx = (0.5 + 0.7 * frand(rng)) * k;
            p.spin = (frand(rng) - 0.5) * 0.04;
            p.colour = int(xorshift(rng) % 2);
            p.x = frand(rng) * w * 1.1 - w * 0.25;
        }
        p.vx = p.baseVx;
        p.y = anywhere ? frand(rng) * h : -p.size * 3 - frand(rng) * h * 0.15;
    };
    if (fresh) {
        for (Particle &p : m_particles)
            spawn(p, true);
        m_nextPasser = m_frame + 30 * 4;
    }

    const double t = m_frame / 30.0;
    const bool face = m_head.found;
    const double fcx = m_head.cx, fcy = m_head.cy;
    const double frx = m_head.width * 0.8, fry = m_head.width * 1.05;
    for (size_t i = 0; i < m_particles.size(); ++i) {
        Particle &p = m_particles[i];
        double sway = 0;
        if (m_particleKind == "snow")
            sway = std::sin(t * 0.7 + p.phase) * 0.35 * k;
        else if (m_particleKind == "leaves")
            sway = std::sin(t * 0.9 + p.phase) * 1.3 * k;
        else
            sway = std::sin(t * 0.8 + p.phase) * 0.4 * k;

        // Steer around the face: a sideways push that grows as the particle
        // approaches, so it flows past instead of crossing it. Passers ignore it.
        double target = p.baseVx + sway;
        if (face && !p.passer) {
            const double dx = (p.x - fcx) / frx, dy = (p.y - fcy) / fry;
            const double d = std::sqrt(dx * dx + dy * dy);
            if (d < 2.0 && p.y < fcy + fry) {
                const double dir = std::fabs(dx) > 0.05 ? (dx > 0 ? 1 : -1) : ((i & 1) ? 1 : -1);
                target += dir * (2.0 - d) * 1.6 * k * (1 + p.vy / k);
            }
        }
        p.vx += (target - p.vx) * 0.15;
        p.x += p.vx;
        p.y += p.vy;
        p.angle += p.spin;
        if (p.y > h + p.size * 3 || p.x < -w * 0.3 || p.x > w * 1.3) {
            spawn(p, false);
            // Now and then (every 10-40 s, depending on the kind) one particle
            // is sent straight across the face.
            if (face && m_frame >= m_nextPasser) {
                p.passer = true;
                if (m_particleKind == "leaves" || m_particleKind == "blossoms")
                    p.vy *= 2.0; // drift by rather than linger
                p.x = fcx + (frand(rng) - 0.5) * frx - p.baseVx * (fcy / std::max(0.1, p.vy));
                // Slow, large particles linger longer, so they pass less often.
                const double base = m_particleKind == "leaves" ? 25 : m_particleKind == "blossoms" ? 15 : 10;
                const double spread = m_particleKind == "leaves" ? 15 : m_particleKind == "blossoms" ? 10 : 8;
                m_nextPasser = m_frame + uint64_t(30 * (base + spread * frand(rng)));
            }
        }
    }
}

void FunRenderer::drawParticles(Frame &f)
{
    const std::string &kind = m_particleKind;
    static const double leafColours[][3] = {
        {0.92, 0.45, 0.1}, {0.8, 0.18, 0.08}, {0.95, 0.72, 0.15}, {0.55, 0.3, 0.12}};
    const Yuv white = yuvOf(1, 1, 1);
    const bool face = m_head.found;
    const double frx = m_head.width * 0.62, fry = m_head.width * 0.85;

    for (const Particle &p : m_particles) {
        // Safety net: fade a non-passer that still ends up over the face.
        double alpha = p.alpha;
        if (face && !p.passer) {
            const double dx = (p.x - m_head.cx) / frx, dy = (p.y - m_head.cy) / fry;
            alpha *= smoothstep(0.85, 1.25, std::sqrt(dx * dx + dy * dy));
        }
        if (alpha <= 0.01)
            continue;
        const double r = p.size * (1.0);
        const int x0 = int(p.x - r * 1.3 - 1), x1 = int(p.x + r * 1.3 + 1);
        const int y0 = int(p.y - r * 1.3 - 1), y1 = int(p.y + r * 1.3 + 1);
        const double ca = std::cos(p.angle), sa = std::sin(p.angle);

        Yuv colour = white;
        if (kind == "leaves") {
            const double *c = leafColours[p.colour % 4];
            colour = yuvOf(c[0], c[1], c[2]);
        } else if (kind == "blossoms") {
            colour = p.colour ? yuvOf(1, 0.78, 0.86) : yuvOf(0.98, 0.62, 0.78);
        }
        const Yuv vein = kind == "leaves" ? Yuv{colour.y * 0.7, colour.u, colour.v} : colour;

        for (int y = std::max(0, y0); y <= std::min(f.height - 1, y1); ++y)
            for (int x = std::max(0, x0); x <= std::min(f.width - 1, x1); ++x) {
                const double dx = x + 0.5 - p.x, dy = y + 0.5 - p.y;
                // Local coordinates along the particle's own axis.
                const double u = dx * ca + dy * sa, v = -dx * sa + dy * ca;
                double cover = 0;
                const Yuv *c = &colour;
                if (kind == "snow") {
                    const double d = std::sqrt(dx * dx + dy * dy);
                    cover = 1 - smoothstep(r * 0.45, r, d);
                } else if (kind == "leaves") {
                    // Pointed leaf: width tapers to both tips, with a darker midrib.
                    const double half = r, t2 = u / half;
                    if (std::fabs(t2) < 1) {
                        const double halfW = r * 0.42 * (1 - t2 * t2);
                        cover = std::clamp(halfW - std::fabs(v) + 0.5, 0.0, 1.0);
                        if (std::fabs(v) < std::max(0.6, r * 0.05))
                            c = &vein;
                    }
                } else { // blossom petal: a soft ellipse, deeper pink at the base
                    const double e = std::sqrt((u * u) / (r * r * 0.36) + (v * v) / (r * r * 0.16));
                    cover = std::clamp((1 - e) * r * 0.4 + 0.5, 0.0, 1.0);
                }
                blendPixel(f, x, y, *c, cover * alpha);
            }
    }
}

// ---------------------------------------------------------------------------
// Fireworks: every several seconds a rocket or two climbs at the side of the
// picture and bursts into flat cartoon rays and dots. Bursts stay clear of the
// face; about one show in four bursts near the head so it passes by you.
// ---------------------------------------------------------------------------

constexpr double kBurstReach = 125; // burst radius at 720p
constexpr double kBurstFrames = 54; // about 1.8 s

void FunRenderer::updateFireworks(int w, int h)
{
    const double k = h / 720.0;
    uint32_t &rng = m_particleRng;
    if (w != m_fireW || h != m_fireH) {
        m_fireW = w;
        m_fireH = h;
        m_sparks.clear();
        m_nextShow = m_frame + 30 * 2;
        m_shows = 0;
    }
    const double rocketGravity = 0.32 * k;

    if (m_frame >= m_nextShow) {
        const bool face = m_head.found;
        const bool passer = face && m_shows % 4 == 3;
        const int rockets = frand(rng) < 0.35 ? 2 : 1;
        for (int r = 0; r < rockets; ++r) {
            Spark s;
            s.rocket = true;
            s.passer = passer && r == 0;
            s.colour = int(xorshift(rng) % 5);
            double bx, by;
            if (s.passer) {
                by = m_head.top - m_head.width * 1.1;
                if (by >= h * 0.15) { // room above the head
                    bx = m_head.cx + (frand(rng) - 0.5) * m_head.width * 0.6;
                } else { // just beside it, so the sparks still drift across
                    const double side = (xorshift(rng) & 1) ? 1 : -1;
                    const double reach = kBurstReach * k;
                    bx = std::clamp(m_head.cx + side * (m_head.width * 0.35 + reach * 0.75), w * 0.08, w * 0.92);
                    by = std::max(h * 0.18, m_head.cy - m_head.width * 0.4);
                }
            } else {
                // A side of the picture, away from the head.
                for (int tries = 0;; ++tries) {
                    const bool left = (xorshift(rng) & 1) != 0;
                    bx = left ? w * (0.07 + 0.22 * frand(rng)) : w * (0.71 + 0.22 * frand(rng));
                    if (!face || std::fabs(bx - m_head.cx) > m_head.width * 1.7 || tries > 6)
                        break;
                }
                by = h * (0.2 + 0.16 * frand(rng));
            }
            s.burstY = by;
            s.x = bx + (frand(rng) - 0.5) * w * 0.04;
            s.y = h + 4 + (r == 1 ? h * 0.15 : 0); // the second follows a moment later
            // Launch speed that just reaches the burst height.
            s.vy = -std::sqrt(2 * rocketGravity * (s.y - by));
            const double frames = -s.vy / rocketGravity;
            s.vx = (bx - s.x) / frames;
            m_sparks.push_back(s);
        }
        ++m_shows;
        m_nextShow = m_frame + uint64_t(30 * (6 + 7 * frand(rng)));
    }

    std::vector<Spark> born;
    for (Spark &s : m_sparks) {
        if (s.rocket) {
            s.x += s.vx;
            s.y += s.vy;
            s.vy += rocketGravity;
            if (s.vy >= 0 || s.y <= s.burstY) {
                s.done = true;
                Spark b;
                b.x = s.x;
                b.y = s.y;
                b.radius = kBurstReach * k * (0.8 + 0.25 * frand(rng));
                b.angle = frand(rng) * 2 * kPi;
                b.rays = 10 + int(xorshift(rng) % 5);
                b.colour = s.colour;
                b.colour2 = (s.colour + 1 + int(xorshift(rng) % 4)) % 6;
                b.passer = s.passer;
                born.push_back(b);
            }
        } else {
            s.age += 1;
            s.y += 0.012 * k * s.age; // the whole burst sinks a little as it goes
            s.done = s.age >= kBurstFrames;
        }
    }
    m_sparks.erase(std::remove_if(m_sparks.begin(), m_sparks.end(), [](const Spark &s) { return s.done; }),
                   m_sparks.end());
    m_sparks.insert(m_sparks.end(), born.begin(), born.end());
}

void FunRenderer::drawFireworks(Frame &f)
{
    const double k = f.height / 720.0;
    // Flat, slightly muted colours: matte paper rather than glowing light.
    static const double colours[][3] = {{0.91, 0.45, 0.38}, {0.93, 0.74, 0.33}, {0.36, 0.66, 0.68},
                                        {0.45, 0.58, 0.80}, {0.68, 0.56, 0.80}, {0.96, 0.92, 0.84}};
    const bool face = m_head.found;
    const double frx = m_head.width * 0.62, fry = m_head.width * 0.85;
    // Fades whatever would land on the face, except for the passer burst.
    auto faceFade = [&](const Spark &s, double x, double y) {
        if (!face || s.passer)
            return 1.0;
        const double dx = (x - m_head.cx) / frx, dy = (y - m_head.cy) / fry;
        return smoothstep(0.85, 1.25, std::sqrt(dx * dx + dy * dy));
    };
    auto dot = [&](double cx, double cy, double r, const Yuv &c, double a) {
        for (int y = int(cy - r - 1); y <= int(cy + r + 1); ++y)
            for (int x = int(cx - r - 1); x <= int(cx + r + 1); ++x) {
                const double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
                blendPixel(f, x, y, c, a * std::clamp(r - std::sqrt(dx * dx + dy * dy) + 0.5, 0.0, 1.0));
            }
    };
    auto colourOf = [&](int i) {
        const double *c = colours[i % 6];
        return yuvOf(c[0], c[1], c[2]);
    };
    const Yuv cream = colourOf(5);

    for (const Spark &s : m_sparks) {
        if (s.rocket) {
            // A little rounded rocket with three "whoosh" dashes behind it.
            const double sp = std::sqrt(s.vx * s.vx + s.vy * s.vy);
            if (sp < 0.01)
                continue;
            const double ux = s.vx / sp, uy = s.vy / sp;
            const double a = faceFade(s, s.x, s.y);
            drawLine(f, s.x, s.y, s.x - ux * 9 * k, s.y - uy * 9 * k, 6 * k + 0.6, colourOf(s.colour), a);
            for (int d = 0; d < 3; ++d) {
                const double d0 = (16 + d * 13) * k, d1 = d0 + 7 * k;
                drawLine(f, s.x - ux * d0, s.y - uy * d0, s.x - ux * d1, s.y - uy * d1, (3.2 - d * 0.7) * k + 0.5,
                         cream, a * 0.9);
            }
            continue;
        }
        const double p = s.age / kBurstFrames; // 0 → 1
        // Rays shoot out (ease-out), then their inner end catches up, so each
        // ray shrinks away towards its tip: no fading glow, just shapes.
        const double outer = s.radius * (1 - std::pow(1 - std::min(1.0, p / 0.45), 3));
        const double inner = s.radius * 0.22 + (outer - s.radius * 0.22) * smoothstep(0.2, 0.95, p);
        const double width = (7.5 - 3.5 * p) * k + 0.6;
        const Yuv c1 = colourOf(s.colour), c2 = colourOf(s.colour2);
        for (int i = 0; i < s.rays; ++i) {
            const double a = s.angle + i * 2 * kPi / s.rays;
            const double ca = std::cos(a), sa = std::sin(a);
            const Yuv &c = (i & 1) ? c2 : c1;
            const double ex = s.x + ca * outer, ey = s.y + sa * outer;
            const double fade = faceFade(s, ex, ey);
            if (outer - inner > width * 0.3)
                drawLine(f, s.x + ca * inner, s.y + sa * inner, ex, ey, width, c, fade);
            // A dot just past every other ray tip, and small ones between rays.
            if (p > 0.15 && p < 0.92) {
                const double shrink = 1 - smoothstep(0.6, 0.92, p);
                if ((i & 1) == 0)
                    dot(s.x + ca * (outer + 12 * k), s.y + sa * (outer + 12 * k), 4.5 * k * shrink + 0.3, c2,
                        fade);
                const double b = a + kPi / s.rays, r2 = outer * 0.62;
                dot(s.x + std::cos(b) * r2, s.y + std::sin(b) * r2, 3 * k * shrink + 0.3, cream,
                    faceFade(s, s.x + std::cos(b) * r2, s.y + std::sin(b) * r2));
            }
        }
        // A quick flat "pop" in the centre as it bursts.
        if (p < 0.2)
            dot(s.x, s.y, s.radius * 0.18 * std::sin(p / 0.2 * kPi), cream, faceFade(s, s.x, s.y));
    }
}

void FunRenderer::drawHalloween(Frame &f)
{
    const int w = f.width, h = f.height;
    const double k = h / 720.0;
    // Cobweb in the top-left corner, cached as a coverage map.
    const int webSize = int(h * 0.3) & ~1;
    if (m_webW != w || m_webH != h) {
        Frame mask;
        mask.allocI420(webSize, webSize);
        std::memset(mask.plane[0], 0, size_t(mask.stride[0]) * webSize);
        std::memset(mask.plane[1], 128, size_t(mask.stride[1]) * (webSize / 2));
        std::memset(mask.plane[2], 128, size_t(mask.stride[2]) * (webSize / 2));
        // Draw white-on-black into a scratch luma, then read it back as coverage.
        const Yuv full{235, 128, 128};
        const int spokes = 7;
        const double L = webSize * 0.98;
        std::vector<double> ang(spokes);
        for (int i = 0; i < spokes; ++i)
            ang[size_t(i)] = (i + 0.15) / (spokes - 0.7) * kPi / 2;
        for (int i = 0; i < spokes; ++i)
            drawLine(mask, 0, 0, std::cos(ang[size_t(i)]) * L, std::sin(ang[size_t(i)]) * L, 1.3 * k + 0.4, full, 1);
        for (int ring = 1; ring <= 6; ++ring) {
            const double rr = L * ring / 6.5;
            for (int i = 0; i + 1 < spokes; ++i) {
                // Each strand sags a little towards the corner.
                const double a0 = ang[size_t(i)], a1 = ang[size_t(i + 1)];
                const int seg = 6;
                for (int s2 = 0; s2 < seg; ++s2) {
                    const double t0 = double(s2) / seg, t1 = double(s2 + 1) / seg;
                    auto pt = [&](double tt, double &px, double &py) {
                        const double a = a0 + (a1 - a0) * tt;
                        const double sagR = rr * (1 - 0.08 * std::sin(kPi * tt));
                        px = std::cos(a) * sagR;
                        py = std::sin(a) * sagR;
                    };
                    double ax, ay, bx, by;
                    pt(t0, ax, ay);
                    pt(t1, bx, by);
                    drawLine(mask, ax, ay, bx, by, 1.0 * k + 0.4, full, 1);
                }
            }
        }
        m_web.assign(size_t(webSize) * webSize, 0);
        for (int y = 0; y < webSize; ++y)
            for (int x = 0; x < webSize; ++x)
                m_web[size_t(y) * webSize + x] = float((mask.plane[0][size_t(y) * mask.stride[0] + x]) / 235.0);
        m_webW = w;
        m_webH = h;
    }
    const Yuv silk = yuvOf(0.86, 0.86, 0.9);
    for (int y = 0; y < std::min(webSize, h); ++y)
        for (int x = 0; x < std::min(webSize, w); ++x)
            blendPixel(f, x, y, silk, m_web[size_t(y) * webSize + x] * 0.7);

    // The spider hangs from the web on a thread. It bobs gently and, every
    // 40 seconds or so, lowers itself much further before climbing back.
    const double t = m_frame / 30.0;
    const double anchorX = webSize * 0.42, anchorY = webSize * 0.42;
    const double cycle = std::fmod(t, 40.0);
    double drop = h * 0.08 + std::sin(t * 0.6) * h * 0.01;
    if (cycle > 28) // a slow descent and climb over 12 seconds
        drop += std::sin((cycle - 28) / 12 * kPi) * h * 0.35;
    const double sx = anchorX + std::sin(t * 0.4) * 3 * k, sy = anchorY + drop;
    drawLine(f, anchorX, anchorY, sx, sy - 13 * k, 1.0 * k + 0.3, silk, 0.8);
    const Yuv body = yuvOf(0.06, 0.05, 0.06), eye = yuvOf(0.9, 0.2, 0.2);
    const double sk = k * 1.5; // spider scale
    // Legs: four on each side, bent.
    for (int side = -1; side <= 1; side += 2)
        for (int leg = 0; leg < 4; ++leg) {
            const double a = (-0.55 + leg * 0.38) + std::sin(t * 3 + leg) * 0.05;
            const double kx = sx + side * 13 * sk * std::cos(a), ky = sy - 2 * sk + 13 * sk * std::sin(a) - 6 * sk;
            const double fx = sx + side * 22 * sk * std::cos(a * 0.8), fy = sy + 16 * sk * std::sin(a) + 2 * sk;
            drawLine(f, sx, sy, kx, ky, 2.2 * sk + 0.3, body, 1);
            drawLine(f, kx, ky, fx, fy, 1.8 * sk + 0.3, body, 1);
        }
    auto disc = [&](double cx, double cy, double rad, const Yuv &c) {
        for (int y = int(cy - rad - 1); y <= int(cy + rad + 1); ++y)
            for (int x = int(cx - rad - 1); x <= int(cx + rad + 1); ++x) {
                const double d = std::hypot(x + 0.5 - cx, y + 0.5 - cy);
                blendPixel(f, x, y, c, std::clamp(rad - d + 0.5, 0.0, 1.0));
            }
    };
    disc(sx, sy + 3 * sk, 10 * sk, body);  // abdomen
    disc(sx, sy - 8 * sk, 6.5 * sk, body); // head
    disc(sx - 2.4 * sk, sy - 9 * sk, 1.4 * sk, eye);
    disc(sx + 2.4 * sk, sy - 9 * sk, 1.4 * sk, eye);
}

// ---------------------------------------------------------------------------
// Built-in frame styles
// ---------------------------------------------------------------------------

void FunRenderer::drawFrameStyle(Frame &f, ThreadPool &pool)
{
    const int w = f.width, h = f.height, cw = w / 2, ch = h / 2;
    const std::string &kind = m_params.overlayPath;
    if (kind != m_frameKind || w != m_frameW || h != m_frameH) {
        m_frameKind = kind;
        m_frameW = w;
        m_frameH = h;
        m_frameMap.assign(size_t(w) * h, 0);
        m_frameMap2.clear();
        if (kind == kSoftFrameOverlay) {
            // Coverage outside a rounded rectangle inset from the edges, with a soft inner shadow.
            const double inset = h * 0.022, radius = h * 0.06, soft = h * 0.018;
            const double hx = w / 2.0 - inset, hy = h / 2.0 - inset;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const double px = std::fabs(x + 0.5 - w / 2.0) - (hx - radius);
                    const double py = std::fabs(y + 0.5 - h / 2.0) - (hy - radius);
                    const double outside = std::hypot(std::max(px, 0.0), std::max(py, 0.0)) +
                                           std::min(std::max(px, py), 0.0) - radius; // >0 outside
                    double a = std::clamp(outside + 0.5, 0.0, 1.0) * 0.94;
                    if (outside < 0)
                        a = std::max(a, 0.35 * std::exp(-(outside * outside) / (soft * soft)));
                    m_frameMap[size_t(y) * w + x] = float(a);
                }
        } else if (kind == kVignetteOverlay) {
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const double nx = (x + 0.5) / w * 2 - 1, ny = (y + 0.5) / h * 2 - 1;
                    const double r = std::sqrt(nx * nx * 0.85 + ny * ny * 1.1);
                    m_frameMap[size_t(y) * w + x] = float(1 - 0.5 * smoothstep(0.45, 1.25, r));
                }
        } else { // window light: falloff from the top-left corner, and the beam coordinate
            m_frameMap2.assign(size_t(w) * h, 0);
            const double reach = std::hypot(w, h) * 0.6;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const double d = std::hypot(x + 0.5, y + 0.5);
                    m_frameMap[size_t(y) * w + x] = float(1 - smoothstep(0, reach, d));
                    m_frameMap2[size_t(y) * w + x] = float(((x + 0.5) * 0.8 - (y + 0.5) * 0.6) / (h * 0.3));
                }
        }
    }

    if (kind == kSoftFrameOverlay) {
        const Yuv frameColour = yuvOf(0.11, 0.11, 0.13);
        pool.parallelFor(h, [&](int jb, int je) {
            for (int y = jb; y < je; ++y) {
                uint8_t *row = f.plane[0] + size_t(y) * f.stride[0];
                const float *a = &m_frameMap[size_t(y) * w];
                for (int x = 0; x < w; ++x)
                    if (a[x] > 0.002f)
                        row[x] = clampY(mix(row[x], frameColour.y, a[x]));
            }
        });
        pool.parallelFor(ch, [&](int jb, int je) {
            for (int y = jb; y < je; ++y) {
                uint8_t *u = f.plane[1] + size_t(y) * f.stride[1], *v = f.plane[2] + size_t(y) * f.stride[2];
                const float *a = &m_frameMap[size_t(2 * y) * w];
                for (int x = 0; x < cw; ++x)
                    if (a[2 * x] > 0.002f) {
                        u[x] = clampC(mix(u[x], frameColour.u, a[2 * x]));
                        v[x] = clampC(mix(v[x], frameColour.v, a[2 * x]));
                    }
            }
        });
    } else if (kind == kVignetteOverlay) {
        pool.parallelFor(h, [&](int jb, int je) {
            for (int y = jb; y < je; ++y) {
                uint8_t *row = f.plane[0] + size_t(y) * f.stride[0];
                const float *g = &m_frameMap[size_t(y) * w];
                for (int x = 0; x < w; ++x)
                    row[x] = clampY(16 + (row[x] - 16) * g[x]);
            }
        });
        pool.parallelFor(ch, [&](int jb, int je) {
            for (int y = jb; y < je; ++y) {
                uint8_t *u = f.plane[1] + size_t(y) * f.stride[1], *v = f.plane[2] + size_t(y) * f.stride[2];
                const float *g = &m_frameMap[size_t(2 * y) * w];
                for (int x = 0; x < cw; ++x) {
                    const double k = 0.8 + 0.2 * g[2 * x];
                    u[x] = clampC(128 + (u[x] - 128) * k);
                    v[x] = clampC(128 + (v[x] - 128) * k);
                }
            }
        });
    } else {
        // Soft warm beams, as if sunlight came through a window; they drift slowly.
        const double drift = m_frame / 30.0 * 0.02;
        auto beam = [&](size_t i) {
            const double s = m_frameMap2[i] + drift;
            const double fr = s - std::floor(s);
            return smoothstep(0.0, 0.35, fr) * (1 - smoothstep(0.4, 0.85, fr)) * m_frameMap[i];
        };
        pool.parallelFor(h, [&](int jb, int je) {
            for (int y = jb; y < je; ++y) {
                uint8_t *row = f.plane[0] + size_t(y) * f.stride[0];
                for (int x = 0; x < w; ++x) {
                    const size_t i = size_t(y) * w + x;
                    if (m_frameMap[i] < 0.01f)
                        continue;
                    const double b = beam(i);
                    row[x] = clampY(row[x] + 18 * b + (235 - row[x]) * 0.08 * b);
                }
            }
        });
        pool.parallelFor(ch, [&](int jb, int je) {
            for (int y = jb; y < je; ++y) {
                uint8_t *u = f.plane[1] + size_t(y) * f.stride[1], *v = f.plane[2] + size_t(y) * f.stride[2];
                for (int x = 0; x < cw; ++x) {
                    const size_t i = size_t(2 * y) * w + 2 * x;
                    if (m_frameMap[i] < 0.01f)
                        continue;
                    const double b = beam(i);
                    u[x] = clampC(u[x] - 14 * b);
                    v[x] = clampC(v[x] + 11 * b);
                }
            }
        });
    }
}

// ---------------------------------------------------------------------------
// Name tag and badge
// ---------------------------------------------------------------------------

void FunRenderer::drawHud(Frame &f)
{
    const int w = f.width, h = f.height;
    m_hudCache.resize(m_params.hud.size());
    for (size_t n = 0; n < m_params.hud.size(); ++n) {
        const PlacedImage &item = m_params.hud[n];
        const RgbaImage *img = item.image.get();
        if (!img || img->width <= 0 || img->height <= 0 ||
            img->pixels.size() < size_t(img->width) * img->height)
            continue;
        HudCache &c = m_hudCache[n];
        if (c.src != img) {
            c.src = img;
            c.w = img->width;
            c.h = img->height;
            for (auto &p : c.planes)
                p.resize(size_t(c.w) * c.h);
            for (size_t i = 0; i < size_t(c.w) * c.h; ++i)
                argbToPremultiplied(img->pixels[i], c.planes[0][i], c.planes[1][i], c.planes[2][i], c.planes[3][i]);
        }
        const double dw = item.width * w, dh = dw * c.h / c.w;
        const double x0 = item.x * w, y0 = item.y * h;
        const double kx = c.w / dw, ky = c.h / dh;
        const int ix0 = std::max(0, int(x0)), ix1 = std::min(w, int(std::ceil(x0 + dw)));
        const int iy0 = std::max(0, int(y0)), iy1 = std::min(h, int(std::ceil(y0 + dh)));
        for (int y = iy0; y < iy1; ++y) {
            uint8_t *row = f.plane[0] + size_t(y) * f.stride[0];
            const double sy = (y + 0.5 - y0) * ky - 0.5;
            for (int x = ix0; x < ix1; ++x) {
                const double sx = (x + 0.5 - x0) * kx - 0.5;
                const int a = sampleBilinear(c.planes[3].data(), c.w, c.h, sx, sy);
                if (!a)
                    continue;
                row[x] = clamp8(sampleBilinear(c.planes[0].data(), c.w, c.h, sx, sy) + (row[x] * (255 - a) + 127) / 255);
            }
        }
        for (int y = iy0 / 2; y < std::min(h / 2, (iy1 + 1) / 2); ++y) {
            uint8_t *u = f.plane[1] + size_t(y) * f.stride[1], *v = f.plane[2] + size_t(y) * f.stride[2];
            const double sy = (2.0 * y + 1 - y0) * ky - 0.5;
            for (int x = ix0 / 2; x < std::min(w / 2, (ix1 + 1) / 2); ++x) {
                const double sx = (2.0 * x + 1 - x0) * kx - 0.5;
                if (sx < -0.5 || sy < -0.5 || sx > c.w - 0.5 || sy > c.h - 0.5)
                    continue;
                const int a = sampleBilinear(c.planes[3].data(), c.w, c.h, sx, sy);
                if (!a)
                    continue;
                const int pu = sampleBilinear(c.planes[1].data(), c.w, c.h, sx, sy) - 128;
                const int pv = sampleBilinear(c.planes[2].data(), c.w, c.h, sx, sy) - 128;
                u[x] = clamp8(128 + pu + ((u[x] - 128) * (255 - a)) / 255);
                v[x] = clamp8(128 + pv + ((v[x] - 128) * (255 - a)) / 255);
            }
        }
    }
}

} // namespace cam
