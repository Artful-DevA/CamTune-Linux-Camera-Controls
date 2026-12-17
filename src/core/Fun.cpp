// SPDX-License-Identifier: GPL-3.0-or-later
#include "Fun.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>

namespace cam {

namespace {

constexpr double kPi = 3.14159265358979323846;

inline uint8_t clamp8(int v) { return uint8_t(v < 0 ? 0 : (v > 255 ? 255 : v)); }
inline uint8_t clampY(double v) { return uint8_t(std::clamp(std::lround(v), 16L, 235L)); }
inline uint8_t clampC(double v) { return uint8_t(std::clamp(std::lround(v), 16L, 240L)); }
inline double mix(double a, double b, double t) { return a + (b - a) * t; }

double smoothstep(double e0, double e1, double x)
{
    const double t = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

// Limited-range BT.601.
void yuvToRgb(double y, double u, double v, double &r, double &g, double &b)
{
    const double c = 1.164 * (y - 16), d = u - 128, e = v - 128;
    r = (c + 1.596 * e) / 255.0;
    g = (c - 0.392 * d - 0.813 * e) / 255.0;
    b = (c + 2.017 * d) / 255.0;
}

void rgbToYuv(double r, double g, double b, double &y, double &u, double &v)
{
    r *= 255;
    g *= 255;
    b *= 255;
    y = 16 + (65.481 * r + 128.553 * g + 24.966 * b) / 255.0;
    u = 128 + (-37.797 * r - 74.203 * g + 112.0 * b) / 255.0;
    v = 128 + (112.0 * r - 93.786 * g - 18.214 * b) / 255.0;
}

uint32_t xorshift(uint32_t &s)
{
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

// Copies a frame plane into a tightly packed buffer.
void copyPlane(const Frame &f, int p, std::vector<uint8_t> &out)
{
    const int pw = p == 0 ? f.width : f.width / 2, ph = p == 0 ? f.height : f.height / 2;
    out.resize(size_t(pw) * ph);
    for (int y = 0; y < ph; ++y)
        std::memcpy(&out[size_t(y) * pw], f.plane[p] + size_t(y) * f.stride[p], size_t(pw));
}

inline uint8_t sampleBilinear(const uint8_t *src, int w, int h, double x, double y)
{
    x = std::clamp(x, 0.0, double(w - 1));
    y = std::clamp(y, 0.0, double(h - 1));
    const int x0 = int(x), y0 = int(y);
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const double fx = x - x0, fy = y - y0;
    const uint8_t *r0 = src + size_t(y0) * w, *r1 = src + size_t(y1) * w;
    const double a = r0[x0] + (r0[x1] - r0[x0]) * fx;
    const double b = r1[x0] + (r1[x1] - r1[x0]) * fx;
    return uint8_t(std::lround(a + (b - a) * fy));
}

// Sobel gradient magnitude of a packed luma plane, scaled to 0..255.
void sobel(const std::vector<uint8_t> &src, int w, int h, std::vector<uint8_t> &out, ThreadPool &pool)
{
    out.resize(size_t(w) * h);
    pool.parallelFor(h, [&](int jb, int je) {
        for (int y = jb; y < je; ++y) {
            const uint8_t *rm = &src[size_t(std::max(0, y - 1)) * w];
            const uint8_t *r0 = &src[size_t(y) * w];
            const uint8_t *rp = &src[size_t(std::min(h - 1, y + 1)) * w];
            uint8_t *o = &out[size_t(y) * w];
            for (int x = 0; x < w; ++x) {
                const int xm = std::max(0, x - 1), xp = std::min(w - 1, x + 1);
                const int gx = (rm[xp] + 2 * r0[xp] + rp[xp]) - (rm[xm] + 2 * r0[xm] + rp[xm]);
                const int gy = (rp[xm] + 2 * rp[x] + rp[xp]) - (rm[xm] + 2 * rm[x] + rm[xp]);
                o[x] = clamp8((std::abs(gx) + std::abs(gy)) / 4);
            }
        }
    });
}

} // namespace

// ---------------------------------------------------------------------------
// .cube files
// ---------------------------------------------------------------------------

bool parseCubeLut(const std::string &text, CubeLut &out, std::string &error)
{
    std::istringstream in(text);
    std::string line;
    int size = 0;
    std::vector<float> values;
    CubeLut lut;
    while (std::getline(in, line)) {
        const size_t hash = line.find('#');
        if (hash != std::string::npos)
            line.erase(hash);
        std::istringstream ls(line);
        std::string key;
        if (!(ls >> key))
            continue;
        if (key == "TITLE")
            continue;
        if (key == "LUT_1D_SIZE") {
            error = "1D LUTs are not supported; use a 3D .cube look";
            return false;
        }
        if (key == "LUT_3D_SIZE") {
            ls >> size;
            if (size < 2 || size > 128) {
                error = "Unsupported LUT size";
                return false;
            }
            values.reserve(size_t(size) * size * size * 3);
            continue;
        }
        if (key == "DOMAIN_MIN") {
            ls >> lut.domainMin[0] >> lut.domainMin[1] >> lut.domainMin[2];
            continue;
        }
        if (key == "DOMAIN_MAX") {
            ls >> lut.domainMax[0] >> lut.domainMax[1] >> lut.domainMax[2];
            continue;
        }
        // A data row: three numbers.
        char *end = nullptr;
        const float r = std::strtof(key.c_str(), &end);
        if (end == key.c_str() || *end) {
            continue; // unknown keyword (e.g. LUT_3D_INPUT_RANGE): ignore
        }
        float g, b;
        if (!(ls >> g >> b)) {
            error = "Malformed data line in .cube file";
            return false;
        }
        values.push_back(r);
        values.push_back(g);
        values.push_back(b);
    }
    if (size == 0) {
        error = "Not a 3D .cube file (no LUT_3D_SIZE)";
        return false;
    }
    if (values.size() != size_t(size) * size * size * 3) {
        error = "The .cube file has the wrong number of entries";
        return false;
    }
    for (int i = 0; i < 3; ++i)
        if (!(lut.domainMax[i] > lut.domainMin[i])) {
            error = "Invalid DOMAIN in .cube file";
            return false;
        }
    lut.size = size;
    lut.rgb = std::move(values);
    out = std::move(lut);
    return true;
}

bool loadCubeLut(const std::string &path, CubeLut &out, std::string &error)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        error = "Cannot open " + path;
        return false;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    if (ss.str().size() > 64u * 1024 * 1024) {
        error = "The .cube file is too large";
        return false;
    }
    return parseCubeLut(ss.str(), out, error);
}

namespace {

void sampleCube(const CubeLut &lut, double r, double g, double b, double &orr, double &og, double &ob)
{
    const int n = lut.size;
    double c[3] = {r, g, b};
    int i0[3], i1[3];
    double f[3];
    for (int k = 0; k < 3; ++k) {
        double t = (c[k] - lut.domainMin[k]) / (lut.domainMax[k] - lut.domainMin[k]);
        t = std::clamp(t, 0.0, 1.0) * (n - 1);
        i0[k] = std::min(int(t), n - 1);
        i1[k] = std::min(i0[k] + 1, n - 1);
        f[k] = t - i0[k];
    }
    auto at = [&](int ri, int gi, int bi, int ch) {
        return double(lut.rgb[(size_t(bi) * n * n + size_t(gi) * n + ri) * 3 + ch]);
    };
    double out[3];
    for (int ch = 0; ch < 3; ++ch) {
        const double c00 = mix(at(i0[0], i0[1], i0[2], ch), at(i1[0], i0[1], i0[2], ch), f[0]);
        const double c10 = mix(at(i0[0], i1[1], i0[2], ch), at(i1[0], i1[1], i0[2], ch), f[0]);
        const double c01 = mix(at(i0[0], i0[1], i1[2], ch), at(i1[0], i0[1], i1[2], ch), f[0]);
        const double c11 = mix(at(i0[0], i1[1], i1[2], ch), at(i1[0], i1[1], i1[2], ch), f[0]);
        out[ch] = mix(mix(c00, c10, f[1]), mix(c01, c11, f[1]), f[2]);
    }
    orr = out[0];
    og = out[1];
    ob = out[2];
}

} // namespace

// ---------------------------------------------------------------------------
// Head tracking
// ---------------------------------------------------------------------------

HeadPosition findHead(const uint8_t *mask, int w, int h)
{
    HeadPosition head;
    if (!mask || w < 8 || h < 8)
        return head;
    const int minCount = std::max(3, w / 50);
    std::vector<int> count(size_t(h), 0);
    for (int y = 0; y < h; ++y) {
        const uint8_t *row = mask + size_t(y) * w;
        int c = 0;
        for (int x = 0; x < w; ++x)
            c += row[x] > 127;
        count[size_t(y)] = c;
    }
    // Top of the head: the first of four consecutive rows with enough person.
    int top = -1;
    for (int y = 0; y + 3 < h; ++y)
        if (count[y] >= minCount && count[y + 1] >= minCount && count[y + 2] >= minCount &&
            count[y + 3] >= minCount) {
            top = y;
            break;
        }
    if (top < 0)
        return head;

    // The head occupies the band below the top; take the median row span in
    // its middle part, where shoulders rarely reach.
    const int band = std::max(4, h / 6);
    const int y0 = std::min(h - 1, top + band * 3 / 10), y1 = std::min(h, top + band * 7 / 10 + 1);
    std::vector<int> spans;
    double sumX = 0, n = 0;
    for (int y = y0; y < y1; ++y) {
        const uint8_t *row = mask + size_t(y) * w;
        int l = -1, r = -1;
        for (int x = 0; x < w; ++x)
            if (row[x] > 127) {
                if (l < 0)
                    l = x;
                r = x;
                sumX += x;
                n += 1;
            }
        if (l >= 0)
            spans.push_back(r - l + 1);
    }
    if (spans.empty() || n == 0)
        return head;
    std::nth_element(spans.begin(), spans.begin() + spans.size() / 2, spans.end());
    head.width = std::max(double(spans[spans.size() / 2]), w * 0.05);
    head.cx = sumX / n + 0.5;
    head.top = top;
    head.cy = top + head.width * 0.62;
    head.found = true;
    return head;
}

void FunRenderer::trackHead(const uint8_t *mask, int w, int h)
{
    HeadPosition now;
    if (mask) {
        now = findHead(mask, w, h);
    } else {
        // No person detection available: assume a centred, framed face.
        now.found = true;
        now.width = h * 0.32;
        now.cx = w * 0.5;
        now.top = h * 0.18;
        now.cy = now.top + now.width * 0.62;
    }
    if (!now.found) {
        ++m_headMissing;
        if (m_headMissing > 15)
            m_head.found = false;
        return;
    }
    m_headMissing = 0;
    if (!m_head.found || std::fabs(now.cx - m_head.cx) > w * 0.25) {
        m_head = now; // first sighting or a jump: no smoothing
        return;
    }
    const double a = 0.35, aw = 0.2;
    m_head.cx = mix(m_head.cx, now.cx, a);
    m_head.cy = mix(m_head.cy, now.cy, a);
    m_head.top = mix(m_head.top, now.top, a);
    m_head.width = mix(m_head.width, now.width, aw);
}

// ---------------------------------------------------------------------------

void FunRenderer::setParams(const EffectParams &p)
{
    if (p.overlayImage.get() != m_overlaySrc)
        m_overlaySrc = nullptr;
    if (p.look.get() != m_lookSrc)
        m_lookSrc = nullptr;
    m_params = p;
}

bool FunRenderer::active() const
{
    return (m_params.filter != FunFilter::None && m_params.filterStrength > 0.001 &&
            (m_params.filter != FunFilter::CustomLook || m_params.look)) ||
           m_params.overlayImage || holidayLights();
}

bool FunRenderer::needsHead() const
{
    switch (m_params.filter) {
    case FunFilter::BigHead:
    case FunFilter::TinyHead:
    case FunFilter::Swirl:
    case FunFilter::MirrorTwin:
    case FunFilter::Squish:
        return true;
    default:
        return false;
    }
}

void FunRenderer::apply(Frame &f, ThreadPool &pool, const uint8_t *mask)
{
    if (f.format != PixelFormat::I420 || f.width < 16 || f.height < 16 || !active())
        return;
    ++m_frame;
    if (needsHead())
        trackHead(mask, f.width, f.height);

    switch (m_params.filter) {
    case FunFilter::None:
    case FunFilter::Count:
        break;
    case FunFilter::BigHead:
    case FunFilter::TinyHead:
    case FunFilter::Swirl:
    case FunFilter::Funhouse:
    case FunFilter::MirrorTwin:
    case FunFilter::Squish:
        applyDistortion(f, pool);
        break;
    case FunFilter::CustomLook:
        applyCustomLook(f, pool);
        break;
    default:
        applyLook(f, pool);
        break;
    }
    if (m_params.overlayImage)
        drawOverlay(f, pool);
    if (holidayLights())
        drawHolidayLights(f);
}

// ---------------------------------------------------------------------------
// Looks
// ---------------------------------------------------------------------------

void FunRenderer::applyLook(Frame &f, ThreadPool &pool)
{
    const int w = f.width, h = f.height, cw = w / 2, ch = h / 2;
    const double s = std::clamp(m_params.filterStrength, 0.0, 1.0);
    uint8_t *Y = f.plane[0], *U = f.plane[1], *V = f.plane[2];
    const int ys = f.stride[0], us = f.stride[1], vs = f.stride[2];

    // Per-pixel chroma map: out = mix(c, target, t) with an optional saturation gain.
    auto mapChroma = [&](auto fn) {
        pool.parallelFor(ch, [&](int jb, int je) {
            for (int y = jb; y < je; ++y) {
                uint8_t *u = U + size_t(y) * us, *v = V + size_t(y) * vs;
                for (int x = 0; x < cw; ++x)
                    fn(x, y, u[x], v[x]);
            }
        });
    };
    auto mapLuma = [&](auto fn) {
        pool.parallelFor(h, [&](int jb, int je) {
            for (int y = jb; y < je; ++y) {
                uint8_t *row = Y + size_t(y) * ys;
                for (int x = 0; x < w; ++x)
                    row[x] = fn(x, y, row[x]);
            }
        });
    };
    auto sepia = [&](double amount) {
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) {
            u = clampC(mix(u, 128 - 13, amount));
            v = clampC(mix(v, 128 + 16, amount));
        });
    };

    switch (m_params.filter) {
    case FunFilter::Mono:
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) {
            u = clampC(mix(u, 128, s));
            v = clampC(mix(v, 128, s));
        });
        break;

    case FunFilter::Sepia:
        sepia(s);
        break;

    case FunFilter::OldFilm: {
        sepia(std::min(1.0, s * 1.2));
        uint32_t seed = uint32_t(m_frame * 2654435761u) | 1u;
        const double flicker = 1.0 + (int(xorshift(seed) % 61) - 30) / 1000.0 * s;
        const double grain = 14 * s;
        // One or two scratches on some frames.
        int scratches[2] = {-1, -1};
        if (xorshift(seed) % 3 == 0)
            scratches[0] = int(xorshift(seed) % uint32_t(w));
        if (xorshift(seed) % 7 == 0)
            scratches[1] = int(xorshift(seed) % uint32_t(w));
        const double cx = w * 0.5, cy = h * 0.5, norm = 1.0 / (cx * cx + cy * cy);
        pool.parallelFor(h, [&](int jb, int je) {
            uint32_t rs = seed ^ uint32_t(jb * 0x85ebca6bu) ^ 0x9e3779b9u;
            for (int y = jb; y < je; ++y) {
                uint8_t *row = Y + size_t(y) * ys;
                for (int x = 0; x < w; ++x) {
                    const double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
                    const double r2 = (dx * dx + dy * dy) * norm;
                    double v = 16 + (row[x] - 16) * flicker * (1 - 0.6 * s * r2 * r2 * 1.6);
                    v += (int(xorshift(rs) & 255) - 128) / 128.0 * grain;
                    if (x == scratches[0] || x == scratches[1])
                        v += 45 * s;
                    row[x] = clampY(v);
                }
            }
        });
        break;
    }

    case FunFilter::Comic: {
        copyPlane(f, 0, m_copy[0]);
        sobel(m_copy[0], w, h, m_tmp, pool);
        const int levels = 5;
        const int edge = int(110 - 60 * s);
        mapLuma([&](int x, int y, uint8_t yv) {
            const double t = std::clamp((yv - 16) / 219.0, 0.0, 1.0);
            double poster = 16 + std::round(t * (levels - 1)) / (levels - 1) * 219;
            if (m_tmp[size_t(y) * w + x] > edge)
                poster = 20;
            return clampY(mix(yv, poster, s));
        });
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) {
            const double gain = 1 + 0.6 * s;
            u = clampC(128 + std::round((u - 128) * gain / 16.0) * 16);
            v = clampC(128 + std::round((v - 128) * gain / 16.0) * 16);
        });
        break;
    }

    case FunFilter::Sketch: {
        copyPlane(f, 0, m_copy[0]);
        m_copy[1].resize(m_copy[0].size());
        for (size_t i = 0; i < m_copy[0].size(); ++i)
            m_copy[1][i] = uint8_t(255 - m_copy[0][i]);
        m_tmp.resize(m_copy[0].size());
        m_blur.blur(m_copy[1].data(), w, m_tmp.data(), w, w, h, 2.0 + 0.004 * std::min(w, h) * 3, &pool);
        mapLuma([&](int x, int y, uint8_t yv) {
            const size_t i = size_t(y) * w + x;
            const double base = m_copy[0][i];
            const double dodge = std::min(255.0, base * 255.0 / std::max(1.0, 256.0 - m_tmp[i]));
            const double pencil = 16 + dodge / 255.0 * 219;
            return clampY(mix(yv, pencil, s));
        });
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) {
            u = clampC(mix(u, 126, s));
            v = clampC(mix(v, 131, s));
        });
        break;
    }

    case FunFilter::Neon: {
        copyPlane(f, 0, m_copy[0]);
        sobel(m_copy[0], w, h, m_tmp, pool);
        mapLuma([&](int x, int y, uint8_t yv) {
            const double e = std::min(1.0, m_tmp[size_t(y) * w + x] / 70.0);
            const double neon = 16 + 219 * e * e * (3 - 2 * e) * 0.95 + 4;
            return clampY(mix(yv, neon, s));
        });
        const double t = m_frame * 0.04;
        mapChroma([&](int x, int y, uint8_t &u, uint8_t &v) {
            const double e = std::min(1.0, m_tmp[size_t(std::min(h - 1, 2 * y)) * w + std::min(w - 1, 2 * x)] / 70.0);
            const double angle = (double(x) / cw + double(y) / ch) * kPi + t;
            const double nu = 128 + 105 * std::cos(angle) * e, nv = 128 + 105 * std::sin(angle) * e;
            u = clampC(mix(u, nu, s));
            v = clampC(mix(v, nv, s));
        });
        break;
    }

    case FunFilter::Pixel: {
        const int block = std::max(2, int(std::lround(4 + s * 28))) & ~1;
        for (int p = 0; p < 3; ++p) {
            const int pw = p == 0 ? w : cw, ph = p == 0 ? h : ch, b = p == 0 ? block : block / 2;
            uint8_t *base = f.plane[p];
            const int stride = f.stride[p];
            const int rowsOfBlocks = (ph + b - 1) / b;
            pool.parallelFor(rowsOfBlocks, [&](int jb, int je) {
                for (int by = jb; by < je; ++by) {
                    const int y0 = by * b, y1 = std::min(ph, y0 + b);
                    for (int x0 = 0; x0 < pw; x0 += b) {
                        const int x1 = std::min(pw, x0 + b);
                        int sum = 0, n = 0;
                        for (int y = y0; y < y1; ++y)
                            for (int x = x0; x < x1; ++x) {
                                sum += base[size_t(y) * stride + x];
                                ++n;
                            }
                        int avg = (sum + n / 2) / n;
                        if (p == 0) // a touch of retro posterisation
                            avg = 16 + int(std::lround((avg - 16) / 219.0 * 11)) * 219 / 11;
                        for (int y = y0; y < y1; ++y)
                            std::memset(base + size_t(y) * stride + x0, avg, size_t(x1 - x0));
                    }
                }
            }, 1);
        }
        break;
    }

    case FunFilter::Thermal: {
        // Black -> blue -> magenta -> red -> orange -> yellow -> white.
        static const double ramp[][3] = {{0, 0, 0.1},  {0.1, 0, 0.55}, {0.6, 0, 0.6}, {0.95, 0.1, 0.1},
                                         {1, 0.55, 0}, {1, 0.9, 0.1},  {1, 1, 0.9}};
        const int stops = 7;
        uint8_t ly[256], lu[256], lv[256];
        for (int i = 0; i < 256; ++i) {
            const double t = std::clamp((i - 16) / 219.0, 0.0, 1.0) * (stops - 1);
            const int k = std::min(int(t), stops - 2);
            const double fr = t - k;
            double yy, uu, vv;
            rgbToYuv(mix(ramp[k][0], ramp[k + 1][0], fr), mix(ramp[k][1], ramp[k + 1][1], fr),
                     mix(ramp[k][2], ramp[k + 1][2], fr), yy, uu, vv);
            ly[i] = clampY(yy);
            lu[i] = clampC(uu);
            lv[i] = clampC(vv);
        }
        copyPlane(f, 0, m_copy[0]);
        mapLuma([&](int, int, uint8_t yv) { return clampY(mix(yv, ly[yv], s)); });
        mapChroma([&](int x, int y, uint8_t &u, uint8_t &v) {
            const uint8_t *r0 = &m_copy[0][size_t(2 * y) * w + 2 * x];
            const int avg = (r0[0] + r0[1] + r0[w] + r0[w + 1] + 2) / 4;
            u = clampC(mix(u, lu[avg], s));
            v = clampC(mix(v, lv[avg], s));
        });
        break;
    }

    case FunFilter::NightVision: {
        uint32_t seed = uint32_t(m_frame * 2246822519u) | 1u;
        const double cx = w * 0.5, cy = h * 0.5, rad = std::min(cx, cy) * 1.15;
        pool.parallelFor(h, [&](int jb, int je) {
            uint32_t rs = seed ^ uint32_t(jb * 0xc2b2ae35u) ^ 0x27d4eb2fu;
            for (int y = jb; y < je; ++y) {
                uint8_t *row = Y + size_t(y) * ys;
                const double scan = (y % 3 == 0) ? 0.85 : 1.0;
                for (int x = 0; x < w; ++x) {
                    const double t = std::clamp((row[x] - 16) / 219.0, 0.0, 1.0);
                    double v = std::pow(t, 0.55) * 219 + 16;
                    v += (int(xorshift(rs) & 255) - 128) / 128.0 * 12;
                    const double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
                    const double vig = 1 - smoothstep(rad * 0.75, rad, std::sqrt(dx * dx + dy * dy));
                    v = 16 + (v - 16) * scan * vig;
                    row[x] = clampY(mix(row[x], v, s));
                }
            }
        });
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) {
            u = clampC(mix(u, 128 - 34, s));
            v = clampC(mix(v, 128 - 42, s));
        });
        break;
    }

    case FunFilter::Glitch: {
        // New glitch pattern every few frames.
        uint32_t seed = uint32_t((m_frame / 3) * 0x9e3779b1u) | 1u;
        for (int p = 0; p < 3; ++p)
            copyPlane(f, p, m_copy[p]);
        const int shift = int(std::lround(2 + 8 * s)); // chroma pixels
        struct Slice {
            int y0, y1, dx;
        } slices[6];
        const int nSlices = 2 + int(xorshift(seed) % 5);
        for (int i = 0; i < nSlices; ++i) {
            const int sh = std::max(2, int(h * (0.02 + (xorshift(seed) % 60) / 1000.0)));
            const int y0 = int(xorshift(seed) % uint32_t(std::max(1, h - sh)));
            const int dx = int((int(xorshift(seed) % 2001) - 1000) / 1000.0 * s * 0.12 * w);
            slices[i] = {y0, y0 + sh, dx};
        }
        auto offsetFor = [&](int lumaY) {
            for (int i = 0; i < nSlices; ++i)
                if (lumaY >= slices[i].y0 && lumaY < slices[i].y1)
                    return slices[i].dx;
            return 0;
        };
        pool.parallelFor(h, [&](int jb, int je) {
            for (int y = jb; y < je; ++y) {
                const int dx = offsetFor(y);
                const uint8_t *src = &m_copy[0][size_t(y) * w];
                uint8_t *row = Y + size_t(y) * ys;
                const double scan = (y & 1) ? 0.92 : 1.0;
                for (int x = 0; x < w; ++x)
                    row[x] = clampY(16 + (src[std::clamp(x - dx, 0, w - 1)] - 16) * scan);
            }
        });
        pool.parallelFor(ch, [&](int jb, int je) {
            for (int y = jb; y < je; ++y) {
                const int dx = offsetFor(2 * y) / 2;
                const uint8_t *su = &m_copy[1][size_t(y) * cw], *sv = &m_copy[2][size_t(y) * cw];
                uint8_t *u = U + size_t(y) * us, *v = V + size_t(y) * vs;
                for (int x = 0; x < cw; ++x) {
                    u[x] = su[std::clamp(x - dx - shift, 0, cw - 1)];
                    v[x] = sv[std::clamp(x - dx + shift, 0, cw - 1)];
                }
            }
        });
        break;
    }

    // --- Professional looks ----------------------------------------------
    case FunFilter::Vivid: {
        // Gentle S-curve plus saturation that favours muted colours.
        uint8_t curve[256];
        for (int i = 0; i < 256; ++i) {
            const double t = std::clamp((i - 16) / 219.0, 0.0, 1.0);
            const double sc = t + 0.6 * s * (t - 0.5) * t * (1 - t) * 2;
            curve[i] = clampY(16 + sc * 219);
        }
        mapLuma([&](int, int, uint8_t yv) { return curve[yv]; });
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) {
            const double du = u - 128, dv = v - 128;
            const double m = std::min(1.0, std::sqrt(du * du + dv * dv) / 80.0);
            const double gain = 1 + s * (0.25 + 0.45 * (1 - m));
            u = clampC(128 + du * gain);
            v = clampC(128 + dv * gain);
        });
        break;
    }

    case FunFilter::Warm:
        mapLuma([&](int, int, uint8_t yv) { return clampY(yv + 4 * s); });
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) {
            u = clampC(u - 11 * s);
            v = clampC(v + 9 * s);
        });
        break;

    case FunFilter::Cool:
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) {
            u = clampC(u + 11 * s);
            v = clampC(v - 6 * s);
        });
        break;

    case FunFilter::Matte:
        // Lifted blacks, softened whites, slightly muted colour.
        mapLuma([&](int, int, uint8_t yv) {
            const double t = std::clamp((yv - 16) / 219.0, 0.0, 1.0);
            return clampY(16 + (0.12 * s + t * (1 - 0.16 * s)) * 219);
        });
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) {
            u = clampC(128 + (u - 128) * (1 - 0.2 * s));
            v = clampC(128 + (v - 128) * (1 - 0.2 * s));
        });
        break;

    case FunFilter::Cinematic: {
        // Teal shadows, warm highlights, a touch more contrast.
        copyPlane(f, 0, m_copy[0]);
        mapLuma([&](int, int, uint8_t yv) {
            const double t = std::clamp((yv - 16) / 219.0, 0.0, 1.0);
            return clampY(16 + (t + 0.35 * s * (t - 0.5) * t * (1 - t) * 2) * 219);
        });
        mapChroma([&](int x, int y, uint8_t &u, uint8_t &v) {
            const uint8_t *r0 = &m_copy[0][size_t(2 * y) * w + 2 * x];
            const double t = std::clamp(((r0[0] + r0[1] + r0[w] + r0[w + 1]) / 4.0 - 16) / 219.0, 0.0, 1.0);
            const double shadow = 1 - smoothstep(0.15, 0.6, t), highlight = smoothstep(0.4, 0.9, t);
            u = clampC(u + s * (12 * shadow - 12 * highlight));
            v = clampC(v + s * (-10 * shadow + 12 * highlight));
        });
        break;
    }

    case FunFilter::Noir: {
        // High-contrast black and white with a soft vignette.
        uint8_t curve[256];
        for (int i = 0; i < 256; ++i) {
            const double t = std::clamp((i - 16) / 219.0, 0.0, 1.0);
            const double c = smoothstep(0.0, 1.0, smoothstep(0.0, 1.0, t)); // strong S-curve
            curve[i] = clampY(16 + mix(t, c, s) * 219);
        }
        const double cx = w * 0.5, cy = h * 0.5, norm = 1.0 / (cx * cx + cy * cy);
        mapLuma([&](int x, int y, uint8_t yv) {
            const double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
            const double r2 = (dx * dx + dy * dy) * norm;
            return clampY(16 + (curve[yv] - 16) * (1 - 0.35 * s * r2));
        });
        // Always fully black and white; strength sets the contrast.
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) { u = v = 128; });
        break;
    }

    case FunFilter::Airy:
        // Bright, soft and slightly cool: lifted midtones, gentler contrast.
        mapLuma([&](int, int, uint8_t yv) {
            const double t = std::clamp((yv - 16) / 219.0, 0.0, 1.0);
            const double bright = std::pow(t, 1.0 - 0.35 * s);
            return clampY(16 + (0.04 * s + bright * (1 - 0.06 * s)) * 219);
        });
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) {
            u = clampC(128 + (u - 128) * (1 - 0.12 * s) + 3 * s);
            v = clampC(128 + (v - 128) * (1 - 0.12 * s) - 1 * s);
        });
        break;

    case FunFilter::SoftGlow: {
        // Screen-blend a blurred copy of the highlights over the picture.
        copyPlane(f, 0, m_copy[0]);
        m_tmp.resize(m_copy[0].size());
        m_blur.blur(m_copy[0].data(), w, m_tmp.data(), w, w, h, 0.02 * std::min(w, h), &pool);
        mapLuma([&](int x, int y, uint8_t yv) {
            const double a = std::clamp((yv - 16) / 219.0, 0.0, 1.0);
            double b = std::clamp((m_tmp[size_t(y) * w + x] - 16) / 219.0, 0.0, 1.0);
            b = smoothstep(0.25, 1.0, b) * 0.95 * s;
            return clampY(16 + (1 - (1 - a) * (1 - b)) * 219);
        });
        break;
    }

    case FunFilter::Vintage: {
        // Faded, warm-yellow print with a light vignette.
        const double cx = w * 0.5, cy = h * 0.5, norm = 1.0 / (cx * cx + cy * cy);
        mapLuma([&](int x, int y, uint8_t yv) {
            const double t = std::clamp((yv - 16) / 219.0, 0.0, 1.0);
            const double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
            const double r2 = (dx * dx + dy * dy) * norm;
            const double faded = 0.1 * s + t * (1 - 0.18 * s);
            return clampY(16 + faded * (1 - 0.3 * s * r2) * 219);
        });
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) {
            u = clampC(128 + (u - 128) * (1 - 0.3 * s) - 14 * s);
            v = clampC(128 + (v - 128) * (1 - 0.3 * s) + 6 * s);
        });
        break;
    }

    case FunFilter::Halftone: {
        // Printed-dot look: dark dots on paper, sized by the local darkness;
        // colour is kept so it reads like a colour print.
        const int cell = std::max(4, int(std::lround(std::min(w, h) * (0.008 + 0.01 * s))));
        copyPlane(f, 0, m_copy[0]);
        const int cellsX = (w + cell - 1) / cell, cellsY = (h + cell - 1) / cell;
        std::vector<float> dark(size_t(cellsX) * cellsY);
        for (int cyI = 0; cyI < cellsY; ++cyI)
            for (int cxI = 0; cxI < cellsX; ++cxI) {
                int sum = 0, n = 0;
                for (int y = cyI * cell; y < std::min(h, (cyI + 1) * cell); ++y)
                    for (int x = cxI * cell; x < std::min(w, (cxI + 1) * cell); ++x) {
                        sum += m_copy[0][size_t(y) * w + x];
                        ++n;
                    }
                dark[size_t(cyI) * cellsX + cxI] =
                    float(1 - std::clamp((double(sum) / n - 16) / 219.0, 0.0, 1.0));
            }
        mapLuma([&](int x, int y, uint8_t yv) {
            const int cxI = x / cell, cyI = y / cell;
            const double r = std::sqrt(dark[size_t(cyI) * cellsX + cxI]) * cell * 0.62;
            const double dx = x + 0.5 - (cxI + 0.5) * cell, dy = y + 0.5 - (cyI + 0.5) * cell;
            const double ink = 1 - smoothstep(r - 0.8, r + 0.8, std::sqrt(dx * dx + dy * dy));
            const double paper = 228, inked = 30;
            return clampY(mix(yv, mix(paper, inked, ink), s));
        });
        break;
    }

    case FunFilter::Negative:
        mapLuma([&](int, int, uint8_t yv) { return clampY(mix(yv, 251 - yv, s)); });
        mapChroma([&](int, int, uint8_t &u, uint8_t &v) {
            u = clampC(mix(u, 256 - u, s));
            v = clampC(mix(v, 256 - v, s));
        });
        break;

    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// Silly distortions
// ---------------------------------------------------------------------------

void FunRenderer::applyDistortion(Frame &f, ThreadPool &pool)
{
    const int w = f.width, h = f.height, cw = w / 2, ch = h / 2;
    const double s = std::clamp(m_params.filterStrength, 0.0, 1.0);
    for (int p = 0; p < 3; ++p)
        copyPlane(f, p, m_copy[p]);

    HeadPosition head = m_head;
    if (!head.found) {
        head.cx = w * 0.5;
        head.width = h * 0.32;
        head.top = h * 0.18;
        head.cy = head.top + head.width * 0.62;
    }
    const double cx = head.cx, cy = head.cy;
    const FunFilter filter = m_params.filter;
    const double R = std::max(8.0, head.width * (filter == FunFilter::Swirl ? 1.3 : 1.05));
    const double phase = m_frame * 0.12;
    // Funhouse waves depend only on the row (horizontal shift) or the column
    // (vertical shift): compute them once per frame.
    std::vector<double> waveX, waveY;
    if (filter == FunFilter::Funhouse) {
        const double amp = s * 0.035 * h, lambda = 0.28 * h;
        waveX.resize(size_t(h));
        waveY.resize(size_t(w));
        for (int y = 0; y < h; ++y)
            waveX[size_t(y)] = amp * std::sin(2 * kPi * (y + 0.5) / lambda + phase);
        for (int x = 0; x < w; ++x)
            waveY[size_t(x)] = amp * 0.6 * std::sin(2 * kPi * (x + 0.5) / (lambda * 1.4) + phase * 1.3);
    }

    // Maps an output position (continuous luma coordinates) to its source.
    auto map = [&](double x, double y, double &sx, double &sy) {
        sx = x;
        sy = y;
        const double dx = x - cx, dy = y - cy;
        const double d = std::sqrt(dx * dx + dy * dy);
        switch (filter) {
        case FunFilter::BigHead:
            if (d < R && d > 0) {
                const double k = std::pow(d / R, 0.9 * s);
                sx = cx + dx * k;
                sy = cy + dy * k;
            }
            break;
        case FunFilter::TinyHead:
            if (d < R && d > 0) {
                const double k = std::pow(d / R, -0.45 * s);
                sx = cx + dx * k;
                sy = cy + dy * k;
            }
            break;
        case FunFilter::Swirl:
            if (d < R) {
                const double t = 1 - d / R;
                const double a = s * 3.2 * t * t;
                const double c = std::cos(a), sn = std::sin(a);
                sx = cx + dx * c - dy * sn;
                sy = cy + dx * sn + dy * c;
            }
            break;
        case FunFilter::Funhouse:
            sx = x + waveX[size_t(std::clamp(int(y), 0, h - 1))];
            sy = y + waveY[size_t(std::clamp(int(x), 0, w - 1))];
            break;
        case FunFilter::MirrorTwin:
            if (x > cx)
                sx = 2 * cx - x;
            break;
        case FunFilter::Squish: {
            const double wgt = 1 - smoothstep(0.6, 1.25, d / R);
            sx = cx + dx / (1 + s * 0.9 * wgt);
            sy = cy + dy * (1 + s * 0.35 * wgt);
            break;
        }
        default:
            break;
        }
    };

    pool.parallelFor(h, [&](int jb, int je) {
        for (int y = jb; y < je; ++y) {
            uint8_t *row = f.plane[0] + size_t(y) * f.stride[0];
            for (int x = 0; x < w; ++x) {
                double sx, sy;
                map(x + 0.5, y + 0.5, sx, sy);
                row[x] = sampleBilinear(m_copy[0].data(), w, h, sx - 0.5, sy - 0.5);
            }
        }
    });
    pool.parallelFor(ch, [&](int jb, int je) {
        for (int y = jb; y < je; ++y) {
            uint8_t *u = f.plane[1] + size_t(y) * f.stride[1];
            uint8_t *v = f.plane[2] + size_t(y) * f.stride[2];
            for (int x = 0; x < cw; ++x) {
                double sx, sy;
                map(2.0 * x + 1, 2.0 * y + 1, sx, sy);
                u[x] = sampleBilinear(m_copy[1].data(), cw, ch, sx / 2 - 0.5, sy / 2 - 0.5);
                v[x] = sampleBilinear(m_copy[2].data(), cw, ch, sx / 2 - 0.5, sy / 2 - 0.5);
            }
        }
    });
}

// ---------------------------------------------------------------------------
// Custom looks (.cube)
// ---------------------------------------------------------------------------

void FunRenderer::prepareLookTable()
{
    const CubeLut &lut = *m_params.look;
    const int n = kLookGrid;
    m_lookTable.resize(size_t(n) * n * n * 3);
    for (int iy = 0; iy < n; ++iy)
        for (int iu = 0; iu < n; ++iu)
            for (int iv = 0; iv < n; ++iv) {
                const double y = 16 + iy * 219.0 / (n - 1);
                const double u = 16 + iu * 224.0 / (n - 1);
                const double v = 16 + iv * 224.0 / (n - 1);
                double r, g, b;
                yuvToRgb(y, u, v, r, g, b);
                r = std::clamp(r, 0.0, 1.0);
                g = std::clamp(g, 0.0, 1.0);
                b = std::clamp(b, 0.0, 1.0);
                double orr, og, ob;
                sampleCube(lut, r, g, b, orr, og, ob);
                double oy, ou, ov;
                rgbToYuv(std::clamp(orr, 0.0, 1.0), std::clamp(og, 0.0, 1.0), std::clamp(ob, 0.0, 1.0), oy, ou, ov);
                uint8_t *t = &m_lookTable[((size_t(iy) * n + iu) * n + iv) * 3];
                t[0] = clampY(oy);
                t[1] = clampC(ou);
                t[2] = clampC(ov);
            }
    m_lookSrc = m_params.look.get();
}

void FunRenderer::applyCustomLook(Frame &f, ThreadPool &pool)
{
    if (!m_params.look || m_params.look->size < 2)
        return;
    if (m_lookSrc != m_params.look.get())
        prepareLookTable();
    const int w = f.width, cw = w / 2, ch = f.height / 2;
    const double s = std::clamp(m_params.filterStrength, 0.0, 1.0);
    const int n = kLookGrid;
    const uint8_t *table = m_lookTable.data();

    auto lookup = [&](double y, double u, double v, int channel) {
        const double fy = std::clamp((y - 16) * (n - 1) / 219.0, 0.0, n - 1.0);
        const double fu = std::clamp((u - 16) * (n - 1) / 224.0, 0.0, n - 1.0);
        const double fv = std::clamp((v - 16) * (n - 1) / 224.0, 0.0, n - 1.0);
        const int y0 = std::min(int(fy), n - 2), u0 = std::min(int(fu), n - 2), v0 = std::min(int(fv), n - 2);
        const double ty = fy - y0, tu = fu - u0, tv = fv - v0;
        auto at = [&](int a, int b, int c) { return double(table[((size_t(a) * n + b) * n + c) * 3 + channel]); };
        const double c00 = mix(at(y0, u0, v0), at(y0, u0, v0 + 1), tv);
        const double c01 = mix(at(y0, u0 + 1, v0), at(y0, u0 + 1, v0 + 1), tv);
        const double c10 = mix(at(y0 + 1, u0, v0), at(y0 + 1, u0, v0 + 1), tv);
        const double c11 = mix(at(y0 + 1, u0 + 1, v0), at(y0 + 1, u0 + 1, v0 + 1), tv);
        return mix(mix(c00, c01, tu), mix(c10, c11, tu), ty);
    };

    pool.parallelFor(ch, [&](int jb, int je) {
        for (int y = jb; y < je; ++y) {
            uint8_t *u = f.plane[1] + size_t(y) * f.stride[1];
            uint8_t *v = f.plane[2] + size_t(y) * f.stride[2];
            uint8_t *r0 = f.plane[0] + size_t(2 * y) * f.stride[0];
            uint8_t *r1 = r0 + f.stride[0];
            for (int x = 0; x < cw; ++x) {
                const double uu = u[x], vv = v[x];
                uint8_t *px[4] = {&r0[2 * x], &r0[2 * x + 1], &r1[2 * x], &r1[2 * x + 1]};
                double avg = 0;
                for (uint8_t *p : px) {
                    avg += *p;
                    *p = clampY(mix(*p, lookup(*p, uu, vv, 0), s));
                }
                avg /= 4;
                u[x] = clampC(mix(uu, lookup(avg, uu, vv, 1), s));
                v[x] = clampC(mix(vv, lookup(avg, uu, vv, 2), s));
            }
        }
    });
}

// ---------------------------------------------------------------------------
// Overlays
// ---------------------------------------------------------------------------

namespace {

// Converts straight ARGB into premultiplied Y', U', V' (chroma centred on 0,
// stored +128) and alpha, so bilinear sampling gives clean edges.
void argbToPremultiplied(uint32_t px, uint8_t &y, uint8_t &u, uint8_t &v, uint8_t &a)
{
    a = uint8_t(px >> 24);
    double yy, uu, vv;
    rgbToYuv(((px >> 16) & 255) / 255.0, ((px >> 8) & 255) / 255.0, (px & 255) / 255.0, yy, uu, vv);
    const double k = a / 255.0;
    y = clamp8(int(std::lround(yy * k)));
    u = clamp8(int(std::lround((uu - 128) * k + 128)));
    v = clamp8(int(std::lround((vv - 128) * k + 128)));
}

} // namespace

void FunRenderer::prepareOverlay(int w, int h)
{
    const RgbaImage &img = *m_params.overlayImage;
    const int cw = w / 2, ch = h / 2;
    m_overlayY.resize(size_t(w) * h);
    m_overlayA.resize(size_t(w) * h);
    m_overlayU.assign(size_t(cw) * ch, 128);
    m_overlayV.assign(size_t(cw) * ch, 128);
    m_overlayCA.assign(size_t(cw) * ch, 0);
    std::vector<uint8_t> u(size_t(w) * h), v(size_t(w) * h);
    // Stretch to the frame (overlays are made for the output's aspect ratio).
    for (int y = 0; y < h; ++y) {
        const int sy = std::min(img.height - 1, int((y + 0.5) * img.height / h));
        for (int x = 0; x < w; ++x) {
            const int sx = std::min(img.width - 1, int((x + 0.5) * img.width / w));
            const size_t i = size_t(y) * w + x;
            argbToPremultiplied(img.pixels[size_t(sy) * img.width + sx], m_overlayY[i], u[i], v[i], m_overlayA[i]);
        }
    }
    for (int y = 0; y < ch; ++y)
        for (int x = 0; x < cw; ++x) {
            const size_t a = size_t(2 * y) * w + 2 * x, b = a + w;
            const size_t c = size_t(y) * cw + x;
            m_overlayU[c] = uint8_t((u[a] + u[a + 1] + u[b] + u[b + 1] + 2) / 4);
            m_overlayV[c] = uint8_t((v[a] + v[a + 1] + v[b] + v[b + 1] + 2) / 4);
            m_overlayCA[c] = uint8_t((m_overlayA[a] + m_overlayA[a + 1] + m_overlayA[b] + m_overlayA[b + 1] + 2) / 4);
        }
    m_overlayW = w;
    m_overlayH = h;
    m_overlaySrc = m_params.overlayImage.get();
}

void FunRenderer::drawOverlay(Frame &f, ThreadPool &pool)
{
    const RgbaImage *img = m_params.overlayImage.get();
    if (!img || img->width <= 0 || img->height <= 0 || img->pixels.size() < size_t(img->width) * img->height)
        return;
    const int w = f.width, h = f.height, cw = w / 2, ch = h / 2;
    if (m_overlaySrc != img || m_overlayW != w || m_overlayH != h)
        prepareOverlay(w, h);
    pool.parallelFor(h, [&](int jb, int je) {
        for (int y = jb; y < je; ++y) {
            uint8_t *row = f.plane[0] + size_t(y) * f.stride[0];
            const uint8_t *oy = &m_overlayY[size_t(y) * w], *oa = &m_overlayA[size_t(y) * w];
            for (int x = 0; x < w; ++x)
                if (oa[x])
                    row[x] = clamp8(oy[x] + (row[x] * (255 - oa[x]) + 127) / 255);
        }
    });
    pool.parallelFor(ch, [&](int jb, int je) {
        for (int y = jb; y < je; ++y) {
            uint8_t *u = f.plane[1] + size_t(y) * f.stride[1];
            uint8_t *v = f.plane[2] + size_t(y) * f.stride[2];
            const size_t base = size_t(y) * cw;
            for (int x = 0; x < cw; ++x) {
                const int a = m_overlayCA[base + x];
                if (!a)
                    continue;
                u[x] = clamp8(m_overlayU[base + x] + ((u[x] - 128) * (255 - a)) / 255);
                v[x] = clamp8(m_overlayV[base + x] + ((v[x] - 128) * (255 - a)) / 255);
            }
        }
    });
}

// ---------------------------------------------------------------------------
// Holiday lights
// ---------------------------------------------------------------------------

void FunRenderer::drawHolidayLights(Frame &f)
{
    const int w = f.width, h = f.height, cw = w / 2, ch = h / 2;
    const double S = std::max(8.0, h * 0.045);   // bulb size
    const double top = h * 0.012;                // where the wire is pinned
    const double sag = h * 0.06;
    const int swags = std::max(2, int(std::lround(w / (h * 0.55))));
    const double swagW = double(w) / swags;
    const int perSwag = 5;
    const double t = m_frame / 30.0; // seconds at 30 fps
    auto wireY = [&](double x) {
        const double frac = std::fmod(std::max(0.0, x), swagW) / swagW;
        return top + sag * std::sin(kPi * frac);
    };

    // Blends a colour into the frame at luma pixel (x, y) and the matching chroma pixel.
    auto blendLuma = [&](int x, int y, double target, double a) {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0)
            return;
        uint8_t &p = f.plane[0][size_t(y) * f.stride[0] + x];
        p = clampY(mix(p, target, std::min(1.0, a)));
    };
    auto blendChroma = [&](int x, int y, double tu, double tv, double a) {
        if (x < 0 || y < 0 || x >= cw || y >= ch || a <= 0)
            return;
        uint8_t &u = f.plane[1][size_t(y) * f.stride[1] + x];
        uint8_t &v = f.plane[2][size_t(y) * f.stride[2] + x];
        u = clampC(mix(u, tu, std::min(1.0, a)));
        v = clampC(mix(v, tv, std::min(1.0, a)));
    };

    // The wire: dark green, anti-aliased.
    double wy, wu, wv;
    rgbToYuv(0.08, 0.17, 0.09, wy, wu, wv);
    const double thick = std::max(1.2, h * 0.0035);
    for (int x = 0; x < w; ++x) {
        const double y = wireY(x + 0.5);
        for (int py = int(y - thick - 1); py <= int(y + thick + 1); ++py) {
            const double a = std::clamp(thick - std::fabs(py + 0.5 - y) + 0.5, 0.0, 1.0) * 0.95;
            blendLuma(x, py, wy, a);
        }
    }
    for (int x = 0; x < cw; ++x) {
        const double y = wireY(2.0 * x + 1) / 2;
        for (int py = int(y - thick); py <= int(y + thick); ++py)
            blendChroma(x, py, wu, wv, std::clamp(thick / 2 - std::fabs(py + 0.5 - y) + 0.5, 0.0, 1.0) * 0.9);
    }

    // Bulbs.
    static const double colours[][3] = {{1.0, 0.16, 0.14}, {0.15, 0.85, 0.3},  {0.25, 0.45, 1.0},
                                        {1.0, 0.82, 0.15}, {1.0, 0.32, 0.78}, {1.0, 0.55, 0.12}};
    double capY, capU, capV;
    rgbToYuv(0.32, 0.32, 0.3, capY, capU, capV);
    if (m_lightS != S) {
        const double rx = S * 0.3, ry = S * 0.46, G = S * 1.6;
        m_lightR = int(std::ceil(G)) + 1;
        m_lightRc = m_lightR / 2 + 1;
        const int n = 2 * m_lightR + 1, nc = 2 * m_lightRc + 1;
        m_lBody.assign(size_t(n) * n, 0);
        m_lGlow.assign(size_t(n) * n, 0);
        m_lHot.assign(size_t(n) * n, 0);
        m_cBody.assign(size_t(nc) * nc, 0);
        m_cGlow.assign(size_t(nc) * nc, 0);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const double dx = i - m_lightR + 0.5, dy = j - m_lightR + 0.5;
                const double e = std::sqrt((dx * dx) / (rx * rx) + (dy * dy) / (ry * ry));
                const size_t k = size_t(j) * n + i;
                m_lBody[k] = float(std::clamp((1 - e) * std::min(rx, ry) + 0.5, 0.0, 1.0));
                m_lGlow[k] = float(std::exp(-(dx * dx + dy * dy) / (G * G * 0.35)));
                m_lHot[k] = float(std::max(0.0, 1 - e * 1.2));
            }
        for (int j = 0; j < nc; ++j)
            for (int i = 0; i < nc; ++i) {
                const double dx = 2.0 * (i - m_lightRc) + 1, dy = 2.0 * (j - m_lightRc) + 1;
                const double e = std::sqrt((dx * dx) / (rx * rx) + (dy * dy) / (ry * ry));
                const size_t k = size_t(j) * nc + i;
                m_cBody[k] = float(std::clamp((1 - e) * std::min(rx, ry) / 2 + 0.5, 0.0, 1.0));
                m_cGlow[k] = float(std::exp(-(dx * dx + dy * dy) / (G * G * 0.35)));
            }
        m_lightS = S;
    }
    const int bulbs = swags * perSwag;
    for (int i = 0; i < bulbs; ++i) {
        const double x0 = (i / perSwag) * swagW + ((i % perSwag) + 0.5) / perSwag * swagW;
        const double hang = wireY(x0);
        const double cx = x0, cy = hang + S * 0.62;
        const double ry = S * 0.46;
        const double *c = colours[i % 6];
        // A slow, gentle shimmer rather than blinking: each bulb drifts between
        // 85 % and full brightness over 7-15 seconds, out of step with its neighbours.
        const double speed = 0.42 + 0.11 * ((i * 7) % 5); // radians per second
        const double intensity = 0.85 + 0.15 * (0.5 + 0.5 * std::sin(t * speed + i * 2.399));
        double by, bu, bv, hy, hu, hv;
        rgbToYuv(c[0] * (0.35 + 0.65 * intensity), c[1] * (0.35 + 0.65 * intensity),
                 c[2] * (0.35 + 0.65 * intensity), by, bu, bv);
        rgbToYuv(std::min(1.0, c[0] * 0.5 + 0.5), std::min(1.0, c[1] * 0.5 + 0.5), std::min(1.0, c[2] * 0.5 + 0.5),
                 hy, hu, hv); // hot centre

        // Centres on even pixels so one precomputed shape fits luma and chroma.
        const int Cx = 2 * int(std::lround(cx / 2)), Cy = 2 * int(std::lround(cy / 2));
        const int R = m_lightR, Rc = m_lightRc, n = 2 * R + 1, nc = 2 * Rc + 1;
        const double glowTarget = std::min(235.0, by + 40);
        for (int j = 0; j < n; ++j) {
            const int y = Cy - R + j;
            if (y < 0 || y >= h)
                continue;
            for (int i = 0; i < n; ++i) {
                const int x = Cx - R + i;
                if (x < 0 || x >= w)
                    continue;
                const size_t k = size_t(j) * n + i;
                blendLuma(x, y, glowTarget, intensity * 0.5 * m_lGlow[k]);
                if (m_lBody[k] > 0)
                    blendLuma(x, y, mix(by, hy, intensity * 0.6 * m_lHot[k]), m_lBody[k]);
            }
        }
        for (int j = 0; j < nc; ++j)
            for (int i = 0; i < nc; ++i) {
                const size_t k = size_t(j) * nc + i;
                blendChroma(Cx / 2 - Rc + i, Cy / 2 - Rc + j, bu, bv,
                            std::max(double(intensity * 0.45 * m_cGlow[k]), double(m_cBody[k])));
            }
        // Socket between the wire and the bulb.
        const double sw = S * 0.15, sTop = hang - 1, sBottom = Cy - ry * 0.75;
        for (int y = int(sTop); y <= int(sBottom); ++y)
            for (int x = int(Cx - sw); x <= int(Cx + sw); ++x) {
                blendLuma(x, y, capY, 0.95);
                if (((x | y) & 1) == 0)
                    blendChroma(x / 2, y / 2, capU, capV, 0.9);
            }
    }
}

} // namespace cam
