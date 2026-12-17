// SPDX-License-Identifier: GPL-3.0-or-later
// Small helpers shared by the filter and decoration renderers (internal).
#pragma once

#include "Frame.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace cam::fun_detail {

constexpr double kPi = 3.14159265358979323846;

inline uint8_t clamp8(int v) { return uint8_t(v < 0 ? 0 : (v > 255 ? 255 : v)); }
inline uint8_t clampY(double v) { return uint8_t(std::clamp(std::lround(v), 16L, 235L)); }
inline uint8_t clampC(double v) { return uint8_t(std::clamp(std::lround(v), 16L, 240L)); }
inline double mix(double a, double b, double t) { return a + (b - a) * t; }

inline double smoothstep(double e0, double e1, double x)
{
    const double t = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

// Limited-range BT.601.
inline void yuvToRgb(double y, double u, double v, double &r, double &g, double &b)
{
    const double c = 1.164 * (y - 16), d = u - 128, e = v - 128;
    r = (c + 1.596 * e) / 255.0;
    g = (c - 0.392 * d - 0.813 * e) / 255.0;
    b = (c + 2.017 * d) / 255.0;
}

inline void rgbToYuv(double r, double g, double b, double &y, double &u, double &v)
{
    r *= 255;
    g *= 255;
    b *= 255;
    y = 16 + (65.481 * r + 128.553 * g + 24.966 * b) / 255.0;
    u = 128 + (-37.797 * r - 74.203 * g + 112.0 * b) / 255.0;
    v = 128 + (112.0 * r - 93.786 * g - 18.214 * b) / 255.0;
}

inline uint32_t xorshift(uint32_t &s)
{
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

// Copies a frame plane into a tightly packed buffer.
inline void copyPlane(const Frame &f, int p, std::vector<uint8_t> &out)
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
// Converts straight ARGB into premultiplied Y', U', V' (chroma centred on 0,
// stored +128) and alpha, so bilinear sampling gives clean edges.
inline void argbToPremultiplied(uint32_t px, uint8_t &y, uint8_t &u, uint8_t &v, uint8_t &a)
{
    a = uint8_t(px >> 24);
    double yy, uu, vv;
    rgbToYuv(((px >> 16) & 255) / 255.0, ((px >> 8) & 255) / 255.0, (px & 255) / 255.0, yy, uu, vv);
    const double k = a / 255.0;
    y = clamp8(int(std::lround(yy * k)));
    u = clamp8(int(std::lround((uu - 128) * k + 128)));
    v = clamp8(int(std::lround((vv - 128) * k + 128)));
}


} // namespace cam::fun_detail
