// SPDX-License-Identifier: GPL-3.0-or-later
#include "ColorConvert.h"

#include <algorithm>

namespace cam {

namespace {

inline uint8_t clamp255(int v) { return uint8_t(v < 0 ? 0 : v > 255 ? 255 : v); }

} // namespace

void i420ToBgr24(const Frame &src, uint8_t *dst, int dstStride)
{
    // 14-bit fixed point BT.601 coefficients.
    const bool full = src.fullRange;
    const int cy = full ? 16384 : 19077;     // 1.0 / 1.164
    const int yOff = full ? 0 : 16;
    const int crv = full ? 22970 : 26149;    // 1.402 / 1.596
    const int cgu = full ? 5638 : 6419;      // 0.344 / 0.392
    const int cgv = full ? 11700 : 13320;    // 0.714 / 0.813
    const int cbu = full ? 29032 : 33050;    // 1.772 / 2.017
    const int w = src.width, h = src.height;
    for (int y = 0; y < h; ++y) {
        const uint8_t *yr = src.plane[0] + size_t(y) * src.stride[0];
        const uint8_t *ur = src.plane[1] + size_t(y / 2) * src.stride[1];
        const uint8_t *vr = src.plane[2] + size_t(y / 2) * src.stride[2];
        uint8_t *d = dst + size_t(y) * dstStride;
        for (int x = 0; x < w; ++x) {
            const int u = ur[x / 2] - 128, v = vr[x / 2] - 128;
            const int l = (yr[x] - yOff) * cy + (1 << 13);
            d[3 * x + 0] = clamp255((l + cbu * u) >> 14);
            d[3 * x + 1] = clamp255((l - cgu * u - cgv * v) >> 14);
            d[3 * x + 2] = clamp255((l + crv * v) >> 14);
        }
    }
}

} // namespace cam
