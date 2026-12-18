// SPDX-License-Identifier: GPL-3.0-or-later
// Unit tests for the Qt-free core. Run with ctest or directly.

#include "core/ColorConvert.h"
#include "core/Blur.h"
#include "core/Effects.h"
#include "core/PersonSegmenter.h"
#include "core/Frame.h"
#include "core/Framing.h"
#include "core/Fun.h"
#include "core/Mailbox.h"
#include "core/MjpegDecoder.h"
#include "core/Processor.h"
#include "core/ThreadPool.h"
#include "pipeline/Engine.h"
#include "v4l2/V4l2Util.h"

#include "v4l2/V4l2Defs.h"
#include <turbojpeg.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace cam;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                                                    \
    do {                                                                                               \
        ++g_checks;                                                                                    \
        if (!(cond)) {                                                                                 \
            ++g_failures;                                                                              \
            std::fprintf(stderr, "  FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);                   \
        }                                                                                              \
    } while (0)

#define CHECK_NEAR(a, b, tol)                                                                          \
    do {                                                                                               \
        ++g_checks;                                                                                    \
        double va_ = (a), vb_ = (b);                                                                   \
        if (!(std::fabs(va_ - vb_) <= (tol))) {                                                        \
            ++g_failures;                                                                              \
            std::fprintf(stderr, "  FAILED %s:%d: %s = %g, expected %g (±%g)\n", __FILE__, __LINE__, #a, \
                         va_, vb_, double(tol));                                                       \
        }                                                                                              \
    } while (0)

static std::vector<std::pair<const char *, std::function<void()>>> &registry()
{
    static std::vector<std::pair<const char *, std::function<void()>>> r;
    return r;
}
struct Register {
    Register(const char *n, std::function<void()> f) { registry().emplace_back(n, std::move(f)); }
};
#define TEST(name)                                                                                     \
    static void name();                                                                                \
    static Register reg_##name(#name, name);                                                           \
    static void name()

// Y = f(x, y), U/V = 128 unless given.
static void fillI420(Frame &f, const std::function<int(int, int)> &yf, int u = 128, int v = 128)
{
    for (int y = 0; y < f.height; ++y)
        for (int x = 0; x < f.width; ++x)
            f.plane[0][y * f.stride[0] + x] = uint8_t(yf(x, y));
    for (int y = 0; y < f.height / 2; ++y) {
        std::memset(f.plane[1] + y * f.stride[1], u, size_t(f.width / 2));
        std::memset(f.plane[2] + y * f.stride[2], v, size_t(f.width / 2));
    }
}

static int Y(const Frame &f, int x, int y) { return f.plane[0][y * f.stride[0] + x]; }

TEST(framing_identity)
{
    FramingParams p;
    Affine m = computeFramingTransform(640, 480, 640, 480, p);
    CHECK_NEAR(m.a, 1, 1e-9);
    CHECK_NEAR(m.b, 0, 1e-9);
    CHECK_NEAR(m.c, 0, 1e-9);
    CHECK_NEAR(m.d, 0, 1e-9);
    CHECK_NEAR(m.e, 1, 1e-9);
    CHECK_NEAR(m.f, 0, 1e-9);
    CHECK(m.isAxisAligned());
}

TEST(framing_fill_crops_to_aspect)
{
    // 4:3 source into 16:9 output: full width, centered vertical band.
    FramingParams p;
    Affine m = computeFramingTransform(640, 480, 1280, 720, p);
    CHECK_NEAR(m.a * 1280, 640, 1e-6);
    CHECK_NEAR(m.e * 720, 360, 1e-6);
    CHECK_NEAR(m.f, 60, 1e-6); // (480 - 360) / 2
}

TEST(framing_pan_limits)
{
    FramingParams p;
    p.zoom = 2;
    p.panX = 1;
    p.panY = -1;
    Affine m = computeFramingTransform(640, 480, 640, 480, p);
    // Right edge of the output maps to the right edge of the source.
    CHECK_NEAR(m.a * 640 + m.c, 640, 1e-6);
    // Top edge maps to the top of the source.
    CHECK_NEAR(m.f, 0, 1e-6);
}

TEST(processor_identity_copy)
{
    Frame src, dst;
    src.allocI420(320, 240);
    renderTestPattern(src, 5);
    dst.allocI420(320, 240);
    Processor proc(2);
    CHECK(proc.process(src, dst, FramingParams()));
    CHECK(std::memcmp(src.plane[0], dst.plane[0], src.i420Size()) == 0);
}

TEST(processor_yuyv_input)
{
    const int w = 64, h = 32;
    Frame src;
    src.allocBytes(size_t(w) * h * 2);
    src.format = PixelFormat::YUYV;
    src.width = w;
    src.height = h;
    src.stride[0] = w * 2;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w / 2; ++x) {
            uint8_t *p = src.plane[0] + y * w * 2 + x * 4;
            p[0] = uint8_t(16 + 2 * x);
            p[1] = 100;
            p[2] = uint8_t(17 + 2 * x);
            p[3] = 150;
        }
    Frame dst;
    dst.allocI420(w, h);
    Processor proc(1);
    CHECK(proc.process(src, dst, FramingParams()));
    CHECK(Y(dst, 0, 0) == 16);
    CHECK(Y(dst, 1, 0) == 17);
    CHECK(Y(dst, 10, 7) == 26);
    CHECK(dst.plane[1][0] == 100);
    CHECK(dst.plane[2][5] == 150);
}

TEST(processor_mirror_and_rotate180)
{
    Frame src, a, b;
    src.allocI420(64, 48);
    fillI420(src, [](int x, int y) { return 16 + x + y * 2; });
    a.allocI420(64, 48);
    b.allocI420(64, 48);
    Processor proc(2);
    FramingParams m;
    m.mirror = true;
    proc.process(src, a, m);
    CHECK(Y(a, 0, 3) == Y(src, 63, 3));
    CHECK(Y(a, 63, 10) == Y(src, 0, 10));

    FramingParams r;
    r.rotation = 180;
    proc.process(src, b, r);
    CHECK(Y(b, 0, 0) == Y(src, 63, 47));
    CHECK(Y(b, 10, 20) == Y(src, 53, 27));
}

TEST(processor_rotate90_clockwise)
{
    // 64x48 source rotated 90° clockwise into a 48x64 output (exact fill).
    Frame src, dst;
    src.allocI420(64, 48);
    fillI420(src, [](int x, int y) { return 16 + x + y * 3; });
    dst.allocI420(48, 64);
    Processor proc(1);
    FramingParams p;
    p.rotation = 90;
    CHECK(proc.process(src, dst, p));
    // Clockwise: the source's left column becomes the output's top row,
    // with the source's bottom-left corner at the output's top-left.
    for (int x = 0; x < 48; x += 7)
        CHECK(std::abs(Y(dst, x, 0) - Y(src, 0, 47 - x)) <= 1);
    CHECK(std::abs(Y(dst, 47, 63) - Y(src, 63, 0)) <= 1);
}

TEST(processor_zoom_bilinear_gradient)
{
    // A horizontal ramp stays a ramp under 2x zoom (bilinear is exact on linear data).
    Frame src, dst;
    src.allocI420(200, 100);
    fillI420(src, [](int x, int) { return 16 + x; });
    dst.allocI420(200, 100);
    Processor proc(2);
    FramingParams p;
    p.zoom = 2;
    CHECK(proc.process(src, dst, p));
    for (int x = 2; x < 198; x += 13) {
        double srcPos = (x + 0.5) / 2.0 + 50 - 0.5;
        CHECK_NEAR(Y(dst, x, 50), 16 + srcPos, 1.01);
    }
}

TEST(processor_fit_letterbox)
{
    Frame src, dst;
    src.allocI420(640, 480);
    fillI420(src, [](int, int) { return 200; });
    dst.allocI420(1280, 720);
    Processor proc(2);
    FramingParams p;
    p.aspect = AspectMode::Fit;
    CHECK(proc.process(src, dst, p));
    CHECK(Y(dst, 5, 360) == 16);     // pillarbox
    CHECK(Y(dst, 1274, 360) == 16);
    CHECK(Y(dst, 640, 360) == 200);  // picture
}

TEST(processor_fine_rotation_fill_has_no_borders)
{
    Frame src, dst;
    src.allocI420(320, 240);
    fillI420(src, [](int, int) { return 120; });
    dst.allocI420(320, 180);
    Processor proc(2);
    FramingParams p;
    p.rotation = 7.5;
    CHECK(proc.process(src, dst, p));
    CHECK(Y(dst, 0, 0) == 120);
    CHECK(Y(dst, 319, 179) == 120);
    CHECK(Y(dst, 0, 179) == 120);
}

TEST(color_luts)
{
    uint8_t y[256], u[256], v[256];
    buildColorLuts(ColorParams(), true, y, u, v);
    CHECK(y[0] == 16);
    CHECK(y[255] == 235);
    CHECK(u[128] == 128);
    buildColorLuts(ColorParams(), false, y, u, v);
    for (int i = 16; i <= 235; ++i)
        CHECK(y[i] == i);
    ColorParams c;
    c.saturation = 0;
    buildColorLuts(c, false, y, u, v);
    CHECK(u[40] == 128 && v[200] == 128);
    c = ColorParams();
    c.brightness = 0.2;
    buildColorLuts(c, false, y, u, v);
    CHECK(y[100] > 100);
    c = ColorParams();
    c.gamma = 2.0;
    buildColorLuts(c, false, y, u, v);
    CHECK(y[126] > 126);
    CHECK(y[16] == 16 && y[235] == 235);
}

TEST(tone_controls)
{
    uint8_t y[256], u[256], v[256];
    auto monotonic = [&] {
        for (int i = 17; i <= 235; ++i)
            if (y[i] < y[i - 1])
                return false;
        return true;
    };
    ColorParams c;
    c.blackPoint = 0.2; // limited-range input level 16 + 0.2 * 219 ≈ 60
    c.whitePoint = 0.8; // ≈ 191
    buildColorLuts(c, false, y, u, v);
    CHECK(y[50] == 16 && y[60] <= 17);
    CHECK(y[200] == 235 && y[191] >= 234);
    CHECK(y[126] > 120 && y[126] < 132); // midpoint stays near the middle
    CHECK(monotonic());

    c = ColorParams();
    c.exposure = 1.0;
    buildColorLuts(c, false, y, u, v);
    CHECK(y[100] > 115 && y[16] == 16 && monotonic());
    c.exposure = -1.0;
    buildColorLuts(c, false, y, u, v);
    CHECK(y[100] < 85 && monotonic());

    // Shadows act on dark tones, highlights on bright ones; extremes stay monotonic.
    for (double s : {-1.0, 1.0}) {
        for (double hl : {-1.0, 1.0}) {
            c = ColorParams();
            c.shadows = s;
            c.highlights = hl;
            buildColorLuts(c, false, y, u, v);
            CHECK(monotonic());
            CHECK(y[16] == 16 && y[235] == 235);
        }
    }
    c = ColorParams();
    c.shadows = 1.0;
    buildColorLuts(c, false, y, u, v);
    CHECK(y[89] > 89 + 20 && y[200] < 200 + 8);
    c = ColorParams();
    c.highlights = -1.0;
    buildColorLuts(c, false, y, u, v);
    CHECK(y[162] < 162 - 20 && y[50] > 50 - 8);
}

TEST(chroma_controls)
{
    std::vector<uint16_t> map(65536);
    ColorParams c;
    CHECK(!buildChromaMap(c, map.data()));
    auto at = [&](int u, int v) { return map[(u << 8) | v]; };
    auto chroma = [](uint16_t m) { return std::hypot((m >> 8) - 128.0, (m & 255) - 128.0); };

    c.hue = 180;
    CHECK(buildChromaMap(c, map.data()));
    CHECK(at(128, 128) == ((128 << 8) | 128));
    CHECK(at(168, 108) == ((88 << 8) | 148)); // rotated half a turn

    c = ColorParams();
    c.vibrance = 1.0;
    CHECK(buildChromaMap(c, map.data()));
    CHECK(at(128, 128) == ((128 << 8) | 128)); // grey stays grey
    // A muted blue gains proportionally more than a strong blue.
    const double mutedGain = chroma(at(143, 123)) / std::hypot(15.0, 5.0);
    const double strongGain = chroma(at(220, 100)) / std::hypot(92.0, 28.0);
    CHECK(mutedGain > 1.5 && strongGain < 1.15);
    // Skin tones (low Cb, high Cr) are boosted less than an equally muted blue.
    const double skinGain = chroma(at(113, 143)) / std::hypot(15.0, 15.0);
    const double blueGain = chroma(at(143, 113)) / std::hypot(15.0, 15.0);
    CHECK(skinGain < blueGain);

    c.vibrance = -1.0;
    buildChromaMap(c, map.data());
    CHECK(chroma(at(220, 100)) < 10); // strong colors fade out
}

TEST(mjpeg_roundtrip)
{
    const int w = 320, h = 240;
    Frame src;
    src.allocI420(w, h);
    renderTestPattern(src, 3);
    // Encode with 4:2:2 like most webcams.
    tjhandle enc = tjInitCompress();
    std::vector<uint8_t> yuv422(size_t(w) * h * 2);
    // Build 4:2:2 planes from the I420 frame.
    uint8_t *yp = yuv422.data(), *up = yp + w * h, *vp = up + (w / 2) * h;
    for (int y = 0; y < h; ++y) {
        std::memcpy(yp + y * w, src.plane[0] + y * src.stride[0], size_t(w));
        std::memcpy(up + y * (w / 2), src.plane[1] + (y / 2) * src.stride[1], size_t(w / 2));
        std::memcpy(vp + y * (w / 2), src.plane[2] + (y / 2) * src.stride[2], size_t(w / 2));
    }
    const unsigned char *planes[3] = {yp, up, vp};
    unsigned char *jpeg = nullptr;
    unsigned long jpegSize = 0;
    int rc = tjCompressFromYUVPlanes(enc, planes, w, nullptr, h, TJSAMP_422, &jpeg, &jpegSize, 95, 0);
    CHECK(rc == 0);
    tjDestroy(enc);

    MjpegDecoder dec;
    Frame out;
    CHECK(dec.decode(jpeg, jpegSize, out, 1));
    CHECK(out.format == PixelFormat::Planar);
    CHECK(out.width == w && out.height == h);
    CHECK(out.planeWidth[1] == w / 2 && out.planeHeight[1] == h);
    CHECK(out.fullRange);

    Frame half;
    CHECK(dec.decode(jpeg, jpegSize, half, 2));
    CHECK(half.width == w / 2 && half.height == h / 2);

    // Truncated / garbage frames are rejected, not crashed on.
    CHECK(!dec.decode(jpeg, 3, out, 1));
    std::vector<uint8_t> junk(1000, 0x55);
    junk[0] = 0xFF;
    junk[1] = 0xD8;
    CHECK(!dec.decode(junk.data(), junk.size(), out, 1));
    // Well-formed segments but no frame header (libjpeg-turbo 3.x would reuse
    // the previous frame's header for this).
    const uint8_t noFrame[] = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x04, 0x00, 0x00, 0xFF, 0xDA,
                               0x00, 0x02, 0x55, 0x55, 0xFF, 0xD9};
    CHECK(!dec.decode(noFrame, sizeof noFrame, out, 1));
    // A good frame still decodes after the rejected ones.
    CHECK(dec.decode(jpeg, jpegSize, out, 1));

    // Decoded output feeds the processor directly.
    Frame dst;
    dst.allocI420(w, h);
    Processor proc(2);
    CHECK(proc.process(out, dst, FramingParams()));
    // Full range JPEG data is mapped to limited range; luma close to the original.
    int maxDiff = 0;
    for (int y = 0; y < h; y += 9)
        for (int x = 0; x < w; x += 7)
            maxDiff = std::max(maxDiff, std::abs(Y(dst, x, y) - (16 + (Y(src, x, y) * 219 + 127) / 255)));
    CHECK(maxDiff < 24);
    tjFree(jpeg);
}

TEST(mailbox_drops_stale)
{
    Mailbox<int> mb;
    CHECK(!mb.put(1));
    CHECK(mb.put(2)); // replaced
    int v = 0;
    CHECK(mb.tryTake(v));
    CHECK(v == 2);
    CHECK(!mb.tryTake(v));
    CHECK(!mb.waitTake(v, std::chrono::milliseconds(5)));
}

TEST(frame_pool_reuses)
{
    auto pool = FramePool::create(2);
    Frame *first = nullptr;
    for (int i = 0; i < 1000; ++i) {
        FramePtr f = pool->acquire();
        f->allocI420(64, 64);
        if (!first)
            first = f.get();
        CHECK(f.get() == first);
    }
    CHECK(pool->outstanding() == 0);
    FramePtr survivor = pool->acquire();
    pool.reset(); // frames may outlive their pool
    survivor.reset();
}

TEST(thread_pool_covers_range)
{
    ThreadPool pool(4);
    for (int iter = 0; iter < 2000; ++iter) {
        const int n = 1 + iter % 777;
        std::vector<std::atomic<int>> hits(static_cast<size_t>(n));
        for (auto &h : hits)
            h = 0;
        pool.parallelFor(n, [&](int b, int e) {
            for (int i = b; i < e; ++i)
                hits[size_t(i)].fetch_add(1);
        }, 4);
        bool ok = true;
        for (auto &h : hits)
            ok &= h.load() == 1;
        CHECK(ok);
    }
}

TEST(choose_mode)
{
    using v4l2::CameraMode;
    std::vector<CameraMode> modes;
    auto add = [&](uint32_t f, int w, int h, std::vector<CameraMode::Rate> r) {
        CameraMode m;
        m.fourcc = f;
        m.width = w;
        m.height = h;
        m.rates = r;
        modes.push_back(m);
    };
    add(V4L2_PIX_FMT_YUYV, 1920, 1080, {{5, 1}});
    add(V4L2_PIX_FMT_YUYV, 1280, 720, {{10, 1}});
    add(V4L2_PIX_FMT_YUYV, 640, 480, {{30, 1}});
    add(V4L2_PIX_FMT_MJPEG, 1920, 1080, {{30, 1}});
    add(V4L2_PIX_FMT_MJPEG, 1280, 720, {{60, 1}, {30, 1}});
    CameraMode m;
    CameraMode::Rate r;
    CHECK(v4l2::chooseMode(modes, 1280, 720, 30, m, r));
    CHECK(m.fourcc == V4L2_PIX_FMT_MJPEG && m.width == 1280 && r.fps() == 30);
    CHECK(v4l2::chooseMode(modes, 1920, 1080, 30, m, r));
    CHECK(m.fourcc == V4L2_PIX_FMT_MJPEG && m.width == 1920);
    CHECK(v4l2::chooseMode(modes, 640, 480, 30, m, r));
    CHECK(m.fourcc == V4L2_PIX_FMT_YUYV && m.width == 640);
    CHECK(v4l2::chooseMode(modes, 1280, 720, 60, m, r));
    CHECK(m.width == 1280 && r.fps() == 60);
    CHECK(v4l2::chooseMode(modes, 1920, 1080, 60, m, r)); // impossible: best effort
    CHECK(r.fps() == 60);
}

TEST(effects_blur_and_foreground)
{
    Frame f;
    f.allocI420(160, 120);
    fillI420(f, [](int, int) { return 90; });
    ThreadPool pool(2);
    EffectsRenderer fx;
    EffectParams e;
    e.mode = EffectMode::BlurAll;
    fx.setParams(e);
    fx.apply(f, pool);
    CHECK(Y(f, 80, 60) == 90); // a flat image stays flat

    e = EffectParams();
    e.mode = EffectMode::Foreground;
    e.fill = BackgroundFill::Color;
    e.fillColor = 0xff000000; // black -> Y 16
    e.foreground = {0.25, 0.25, 0.5, 0.5};
    e.feather = 0.02;
    fx.setParams(e);
    fx.apply(f, pool);
    CHECK(Y(f, 80, 60) == 90);
    CHECK(Y(f, 2, 2) == 16);

    // Chroma key: a green frame is fully replaced.
    Frame g;
    g.allocI420(64, 64);
    uint8_t gy, gu, gv;
    argbToYuv(0xff00b140, gy, gu, gv);
    fillI420(g, [&](int, int) { return gy; }, gu, gv);
    e = EffectParams();
    e.mode = EffectMode::ChromaKey;
    e.fill = BackgroundFill::Color;
    e.fillColor = 0xffffffff;
    fx.setParams(e);
    fx.apply(g, pool);
    CHECK(Y(g, 10, 10) == 235);
}

TEST(animator_interpolates)
{
    FramingAnimator a;
    FramingParams p0, p1;
    p1.zoom = 4;
    p1.panX = 1;
    a.setTarget(p0, 0, 0);
    a.setTarget(p1, 1000, 0);
    FramingParams mid = a.current(500 * 1000000LL);
    CHECK_NEAR(mid.zoom, 2.0, 1e-6); // geometric midpoint
    CHECK_NEAR(mid.panX, 0.5, 1e-6);
    CHECK(a.animating());
    FramingParams end = a.current(2000 * 1000000LL);
    CHECK(end == p1);
    CHECK(!a.animating());
}

TEST(pack_yuyv)
{
    Frame f;
    f.allocI420(4, 2);
    fillI420(f, [](int x, int y) { return 20 + x + 10 * y; }, 50, 60);
    std::vector<uint8_t> out(4 * 2 * 2);
    packI420ToYuyv(f, out.data(), 8);
    const uint8_t expect[8] = {20, 50, 21, 60, 22, 50, 23, 60};
    CHECK(std::memcmp(out.data(), expect, 8) == 0);
    CHECK(out[8] == 30);
}

TEST(malformed_inputs_do_not_crash)
{
    Processor proc(2);
    Frame dst;
    dst.allocI420(64, 64);
    Frame empty;
    CHECK(!proc.process(empty, dst, FramingParams()));
    Frame src;
    src.allocI420(64, 64);
    renderTestPattern(src, 1);
    FramingParams p;
    p.zoom = std::nan("");
    p.rotation = std::numeric_limits<double>::infinity();
    p.cropLeft = 5;
    p.cropRight = 5;
    p.panX = 1e9;
    CHECK(proc.process(src, dst, p));
}

TEST(gaussian_blur_quality)
{
    const int w = 320, h = 200;
    std::vector<uint8_t> src(size_t(w) * h, 120), dst(size_t(w) * h);
    ThreadPool pool(2);
    GaussianBlur blur;
    // A flat image stays exactly flat at every strength (no blocks or ripples).
    for (double sigma : {1.0, 4.0, 12.0, 40.0}) {
        blur.blur(src.data(), w, dst.data(), w, w, h, sigma, &pool);
        bool flat = true;
        for (uint8_t v : dst)
            flat &= std::abs(int(v) - 120) <= 1;
        CHECK(flat);
    }
    // A step edge becomes a monotonic ramp: no overshoot, no streaks.
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            src[size_t(y) * w + x] = x < w / 2 ? 40 : 200;
    blur.blur(src.data(), w, dst.data(), w, w, h, 10, &pool);
    bool monotonic = true;
    for (int y = 0; y < h; ++y)
        for (int x = 1; x < w; ++x)
            monotonic &= dst[size_t(y) * w + x] + 1 >= dst[size_t(y) * w + x - 1];
    CHECK(monotonic);
    CHECK(dst[size_t(h / 2) * w + w / 2] > 90 && dst[size_t(h / 2) * w + w / 2] < 150);
    CHECK(dst[size_t(h / 2) * w + 5] <= 41 && dst[size_t(h / 2) * w + w - 5] >= 199);

    // Masked blur: pixels with zero weight (the person) must not bleed into
    // the blurred background next to them.
    std::vector<uint8_t> weight(size_t(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            weight[size_t(y) * w + x] = x < w / 2 ? 0 : 255;
    std::fill(dst.begin(), dst.end(), 0);
    blur.blur(src.data(), w, dst.data(), w, w, h, 10, &pool, weight.data(), w);
    CHECK(std::abs(int(dst[size_t(h / 2) * w + w / 2 + 2]) - 200) <= 3);
}

TEST(person_segmenter_runs)
{
    PersonSegmenter seg;
    CHECK(seg.available());
    Frame f;
    f.allocI420(640, 360);
    renderTestPattern(f, 1);
    ThreadPool pool(2);
    std::vector<uint8_t> mask;
    CHECK(seg.compute(f, pool, 0.3, mask));
    CHECK(mask.size() == size_t(640) * 360);
    // Malformed input is rejected rather than crashing.
    Frame tiny;
    tiny.allocI420(8, 8);
    CHECK(!seg.compute(tiny, pool, 0.3, mask));

    EffectsRenderer fx;
    EffectParams e;
    e.mode = EffectMode::Person;
    fx.setParams(e);
    fx.apply(f, pool);
    CHECK(fx.personDetectionAvailable());
}

TEST(cube_lut_parsing)
{
    CubeLut lut;
    std::string err;
    const std::string identity = "TITLE \"id\"\n# comment\nLUT_3D_SIZE 2\n"
                                 "0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n";
    CHECK(parseCubeLut(identity, lut, err));
    CHECK(lut.size == 2 && lut.rgb.size() == 24);
    CHECK(!parseCubeLut("LUT_3D_SIZE 2\n0 0 0\n", lut, err)); // too few entries
    CHECK(!parseCubeLut("LUT_1D_SIZE 4\n0 0 0\n", lut, err));
    CHECK(!parseCubeLut("hello", lut, err));

    // Identity look leaves the picture (nearly) unchanged; an inverting look inverts it.
    Frame src;
    src.allocI420(64, 48);
    renderTestPattern(src, 1);
    ThreadPool pool(2);
    auto run = [&](const std::string &text, Frame &out) {
        auto l = std::make_shared<CubeLut>();
        CHECK(parseCubeLut(text, *l, err));
        out.allocI420(64, 48);
        std::memcpy(out.plane[0], src.plane[0], src.i420Size());
        EffectParams e;
        e.filter = FunFilter::CustomLook;
        e.filterStrength = 1.0;
        e.look = l;
        FunRenderer fun;
        fun.setParams(e);
        CHECK(fun.active());
        fun.apply(out, pool, nullptr);
    };
    Frame same, inverted;
    run(identity, same);
    int maxDiff = 0;
    for (size_t i = 0; i < size_t(64 * 48); ++i)
        maxDiff = std::max(maxDiff, std::abs(same.plane[0][i] - src.plane[0][i]));
    CHECK(maxDiff <= 6);
    run("LUT_3D_SIZE 2\n1 1 1\n0 1 1\n1 0 1\n0 0 1\n1 1 0\n0 1 0\n1 0 0\n0 0 0\n", inverted);
    // A bright test-pattern pixel becomes dark.
    int bright = 0;
    for (size_t i = 1; i < size_t(64 * 48); ++i)
        if (src.plane[0][i] > src.plane[0][bright])
            bright = int(i);
    CHECK(inverted.plane[0][bright] < 80);
}

TEST(head_finding)
{
    const int w = 160, h = 120;
    std::vector<uint8_t> mask(size_t(w) * h, 0);
    // A head (circle) at (100, 40) r=15 on top of shoulders.
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double dx = x - 100, dy = y - 40;
            if (dx * dx + dy * dy < 15 * 15 || (y > 60 && std::abs(x - 100) < 45))
                mask[size_t(y) * w + x] = 255;
        }
    HeadPosition head = findHead(mask.data(), w, h);
    CHECK(head.found);
    CHECK(std::abs(head.cx - 100) < 4);
    CHECK(std::abs(head.top - 25) < 3);
    CHECK(head.width > 20 && head.width < 36);
    std::fill(mask.begin(), mask.end(), 0);
    CHECK(!findHead(mask.data(), w, h).found);
}

TEST(fun_filters_run)
{
    const int w = 128, h = 96;
    Frame src;
    src.allocI420(w, h);
    renderTestPattern(src, 2);
    ThreadPool pool(2);
    for (int i = 1; i < int(FunFilter::Count); ++i) {
        if (FunFilter(i) == FunFilter::CustomLook)
            continue;
        Frame f;
        f.allocI420(w, h);
        std::memcpy(f.plane[0], src.plane[0], src.i420Size());
        EffectParams e;
        e.filter = FunFilter(i);
        e.filterStrength = 1.0;
        FunRenderer fun;
        fun.setParams(e);
        CHECK(fun.active());
        for (int k = 0; k < 3; ++k) // animated filters change over frames
            fun.apply(f, pool, nullptr);
        bool changed = false, inRange = true;
        for (size_t j = 0; j < src.i420Size(); ++j) {
            changed |= f.plane[0][j] != src.plane[0][j];
            inRange &= f.plane[0][j] >= 16 && f.plane[0][j] <= 240;
        }
        if (!changed)
            std::printf("  filter %d left the picture unchanged\n", i);
        CHECK(changed);
        CHECK(inRange);
    }
    // Zero strength or "None" is a no-op.
    EffectParams off;
    FunRenderer fun;
    fun.setParams(off);
    CHECK(!fun.active());
}

// Each look moves the picture in the direction its name promises.
TEST(look_filters_behave)
{
    const int w = 128, h = 96;
    ThreadPool pool(2);
    Frame src;
    src.allocI420(w, h);
    renderTestPattern(src, 2);
    auto run = [&](FunFilter filter) {
        auto f = std::make_shared<Frame>();
        f->allocI420(w, h);
        std::memcpy(f->plane[0], src.plane[0], src.i420Size());
        EffectParams e;
        e.filter = filter;
        e.filterStrength = 1.0;
        FunRenderer fun;
        fun.setParams(e);
        fun.apply(*f, pool, nullptr);
        return f;
    };
    struct Stats {
        double y = 0, u = 0, v = 0, chroma = 0;
        int minY = 255;
    };
    auto stats = [&](const Frame &f) {
        Stats st;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int yv = f.plane[0][size_t(y) * f.stride[0] + x];
                st.y += yv;
                st.minY = std::min(st.minY, yv);
            }
        for (int y = 0; y < h / 2; ++y)
            for (int x = 0; x < w / 2; ++x) {
                const int u = f.plane[1][size_t(y) * f.stride[1] + x], v = f.plane[2][size_t(y) * f.stride[2] + x];
                st.u += u;
                st.v += v;
                st.chroma += std::hypot(u - 128.0, v - 128.0);
            }
        const double nl = double(w) * h, nc = nl / 4;
        st.y /= nl;
        st.u /= nc;
        st.v /= nc;
        st.chroma /= nc;
        return st;
    };
    const Stats base = stats(src);
    const Stats warm = stats(*run(FunFilter::Warm));
    CHECK(warm.v > base.v + 5 && warm.u < base.u - 5);
    const Stats cool = stats(*run(FunFilter::Cool));
    CHECK(cool.u > base.u + 5 && cool.v < base.v - 3);
    const Stats vivid = stats(*run(FunFilter::Vivid));
    CHECK(vivid.chroma > base.chroma * 1.15);
    const Stats noir = stats(*run(FunFilter::Noir));
    CHECK(noir.chroma < 1.0);
    const Stats matte = stats(*run(FunFilter::Matte));
    CHECK(matte.minY >= 16 + 20 && matte.chroma < base.chroma);
    const Stats airy = stats(*run(FunFilter::Airy));
    CHECK(airy.y > base.y + 5);
    const Stats vintage = stats(*run(FunFilter::Vintage));
    CHECK(vintage.chroma < base.chroma * 1.1 && vintage.minY > 16 + 10);

    // Soft glow only ever brightens.
    auto glow = run(FunFilter::SoftGlow);
    bool darker = false;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            darker |= glow->plane[0][size_t(y) * glow->stride[0] + x] + 1 < src.plane[0][size_t(y) * src.stride[0] + x];
    CHECK(!darker);

    // Cinematic: dark areas lean teal (U up, V down) and bright areas warm.
    Frame grad;
    grad.allocI420(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            grad.plane[0][size_t(y) * grad.stride[0] + x] = uint8_t(16 + 219 * x / (w - 1));
    std::memset(grad.plane[1], 128, size_t(grad.stride[1]) * (h / 2));
    std::memset(grad.plane[2], 128, size_t(grad.stride[2]) * (h / 2));
    {
        EffectParams e;
        e.filter = FunFilter::Cinematic;
        e.filterStrength = 1.0;
        FunRenderer fun;
        fun.setParams(e);
        fun.apply(grad, pool, nullptr);
        const int row = h / 4;
        CHECK(grad.plane[1][size_t(row) * grad.stride[1] + 2] > 132);           // shadows: more blue
        CHECK(grad.plane[2][size_t(row) * grad.stride[2] + 2] < 124);           // shadows: less red
        CHECK(grad.plane[2][size_t(row) * grad.stride[2] + w / 2 - 3] > 132);   // highlights: warmer
    }

    // Halftone: light areas become paper, dark areas ink dots.
    auto dots = run(FunFilter::Halftone);
    int paper = 0, ink = 0;
    for (size_t i = 0; i < size_t(w) * h; ++i) {
        const int yv = dots->plane[0][i];
        paper += yv > 200;
        ink += yv < 60;
    }
    CHECK(paper > w * h / 10 && ink > w * h / 20);
}

TEST(holiday_lights)
{
    const int w = 320, h = 180;
    ThreadPool pool(2);
    EffectParams e;
    e.seasonal = "lights";
    FunRenderer fun;
    fun.setParams(e);
    CHECK(fun.active() && !fun.needsHead());
    auto grey = [&](Frame &f) {
        std::memset(f.plane[0], 120, size_t(f.stride[0]) * h);
        std::memset(f.plane[1], 128, size_t(f.stride[1]) * (h / 2));
        std::memset(f.plane[2], 128, size_t(f.stride[2]) * (h / 2));
    };
    Frame a;
    a.allocI420(w, h);
    grey(a);
    fun.apply(a, pool, nullptr);
    // Only the top strip changes; the rest of the picture is untouched.
    int changedTop = 0, changedBelow = 0, colourful = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const bool changed = a.plane[0][size_t(y) * a.stride[0] + x] != 120;
            (y < h * 0.2 ? changedTop : changedBelow) += changed;
        }
    for (int y = 0; y < h / 2; ++y)
        for (int x = 0; x < w / 2; ++x)
            colourful += std::hypot(a.plane[1][size_t(y) * a.stride[1] + x] - 128.0,
                                    a.plane[2][size_t(y) * a.stride[2] + x] - 128.0) > 30;
    CHECK(changedTop > w * 4);
    CHECK(changedBelow == 0);
    CHECK(colourful > 20);
    // The bulbs twinkle: a later frame differs.
    Frame b;
    b.allocI420(w, h);
    for (int i = 0; i < 20; ++i) {
        grey(b);
        fun.apply(b, pool, nullptr);
    }
    bool differs = false;
    for (size_t i = 0; i < size_t(b.stride[0]) * h && !differs; ++i)
        differs = a.plane[0][i] != b.plane[0][i];
    CHECK(differs);
}

namespace {
void fillGrey(Frame &f, uint8_t y)
{
    for (int r = 0; r < f.height; ++r)
        std::memset(f.plane[0] + size_t(r) * f.stride[0], y, size_t(f.width));
    for (int p = 1; p < 3; ++p)
        for (int r = 0; r < f.height / 2; ++r)
            std::memset(f.plane[p] + size_t(r) * f.stride[p], 128, size_t(f.width / 2));
}
} // namespace

// Falling decorations flow around the face; a few still pass across it.
TEST(seasonal_particles_avoid_face)
{
    const int w = 320, h = 180;
    ThreadPool pool(2);
    std::vector<uint8_t> mask(size_t(w) * h, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double dx = x - 160, dy = y - 55;
            if (dx * dx + dy * dy < 26 * 26 || (y > 85 && std::abs(x - 160) < 70))
                mask[size_t(y) * w + x] = 255;
        }
    for (const char *kind : {"snow", "leaves", "blossoms"}) {
        EffectParams e;
        e.seasonal = kind;
        FunRenderer fun;
        fun.setParams(e);
        CHECK(fun.active() && fun.needsHead());
        Frame f;
        f.allocI420(w, h);
        long faceHits = 0, sideHits = 0, faceArea = 0, sideArea = 0;
        bool inRange = true;
        for (int i = 0; i < 1500; ++i) {
            fillGrey(f, 120);
            fun.apply(f, pool, mask.data());
            for (int y = 30; y < 85; ++y)
                for (int x = 0; x < w; ++x) {
                    const int v = f.plane[0][size_t(y) * f.stride[0] + x];
                    inRange &= v >= 16 && v <= 235;
                    const bool hit = std::abs(v - 120) > 10;
                    const double dx = x - 160, dy = y - 55;
                    if (dx * dx + dy * dy < 24 * 24) {
                        faceHits += hit;
                        if (i == 0)
                            ++faceArea;
                    } else if (std::abs(x - 160) > 60) {
                        sideHits += hit;
                        if (i == 0)
                            ++sideArea;
                    }
                }
        }
        const double faceRate = double(faceHits) / faceArea, sideRate = double(sideHits) / sideArea;
        std::printf("  %-9s face %.3f  sides %.3f per pixel\n", kind, faceRate, sideRate);
        CHECK(inRange);
        CHECK(sideRate > 0);
        CHECK(faceRate < sideRate / 3); // mostly avoided...
        CHECK(faceHits > 0);            // ...but something passes by now and then
    }
}

// Fireworks: a show every several seconds, bursting at the sides; now and then
// one bursts above the head so its sparks rain past the face.
TEST(fireworks_are_occasional_and_avoid_face)
{
    const int w = 320, h = 180;
    ThreadPool pool(2);
    std::vector<uint8_t> mask(size_t(w) * h, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double dx = x - 160, dy = y - 55;
            if (dx * dx + dy * dy < 26 * 26 || (y > 85 && std::abs(x - 160) < 70))
                mask[size_t(y) * w + x] = 255;
        }
    EffectParams e;
    e.seasonal = "fireworks";
    FunRenderer fun;
    fun.setParams(e);
    CHECK(fun.active() && fun.needsHead());
    Frame f;
    f.allocI420(w, h);
    long faceHits = 0, sideHits = 0, faceArea = 0, sideArea = 0;
    int quietFrames = 0, shows = 0;
    bool inRange = true, wasQuiet = true;
    for (int i = 0; i < 30 * 60; ++i) { // one minute
        fillGrey(f, 60);
        fun.apply(f, pool, mask.data());
        long changed = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int v = f.plane[0][size_t(y) * f.stride[0] + x];
                inRange &= v >= 16 && v <= 235;
                const bool hit = std::abs(v - 60) > 10;
                changed += hit;
                if (y < 30 || y >= 85)
                    continue;
                const double dx = x - 160, dy = y - 55;
                if (dx * dx + dy * dy < 24 * 24) {
                    faceHits += hit;
                    if (i == 0)
                        ++faceArea;
                } else if (std::abs(x - 160) > 60) {
                    sideHits += hit;
                    if (i == 0)
                        ++sideArea;
                }
            }
        quietFrames += changed == 0;
        if (changed > 0 && wasQuiet)
            ++shows;
        wasQuiet = changed == 0;
    }
    const double faceRate = double(faceHits) / faceArea, sideRate = double(sideHits) / sideArea;
    std::printf("  fireworks shows %d, quiet %.0f%%, face %.3f sides %.3f per pixel\n", shows,
                100.0 * quietFrames / (30 * 60), faceRate, sideRate);
    CHECK(inRange);
    CHECK(shows >= 4 && shows <= 10);        // occasional, not constant
    CHECK(quietFrames > 30 * 60 * 0.45);     // the sky is empty much of the time
    CHECK(faceRate < sideRate / 3);
    CHECK(faceHits > 0);                     // one passes by now and then
}

// The Windows virtual camera sends BGR; check the conversion against BT.601.
TEST(i420_to_bgr_matches_bt601)
{
    Frame f;
    CHECK(f.allocI420(8, 4));
    struct Px {
        int y, u, v;
    } samples[] = {{16, 128, 128}, {235, 128, 128}, {81, 90, 240}, {145, 54, 34}, {41, 240, 110}, {128, 128, 128}};
    for (const Px &p : samples) {
        std::memset(f.plane[0], p.y, size_t(f.stride[0]) * 4);
        std::memset(f.plane[1], p.u, size_t(f.stride[1]) * 2);
        std::memset(f.plane[2], p.v, size_t(f.stride[2]) * 2);
        std::vector<uint8_t> bgr(8 * 3 * 4);
        i420ToBgr24(f, bgr.data(), 8 * 3);
        const double yy = 1.164 * (p.y - 16), u = p.u - 128, v = p.v - 128;
        const double r = yy + 1.596 * v, g = yy - 0.392 * u - 0.813 * v, b = yy + 2.017 * u;
        auto clampd = [](double x) { return std::clamp(x, 0.0, 255.0); };
        const uint8_t *px = &bgr[3 * 5 + 8 * 3 * 2];
        CHECK(std::abs(px[2] - clampd(r)) < 1.5);
        CHECK(std::abs(px[1] - clampd(g)) < 1.5);
        CHECK(std::abs(px[0] - clampd(b)) < 1.5);
    }
}

TEST(halloween_stays_in_its_corner)
{
    const int w = 320, h = 180;
    ThreadPool pool(2);
    EffectParams e;
    e.seasonal = "halloween";
    FunRenderer fun;
    fun.setParams(e);
    Frame f;
    f.allocI420(w, h);
    fillGrey(f, 120);
    fun.apply(f, pool, nullptr);
    int left = 0, right = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            (x < w / 3 ? left : right) += f.plane[0][size_t(y) * f.stride[0] + x] != 120;
    CHECK(left > 100 && right == 0);
}

TEST(frame_styles)
{
    const int w = 320, h = 180;
    ThreadPool pool(2);
    auto run = [&](const char *style, Frame &f) {
        EffectParams e;
        e.overlayPath = style;
        FunRenderer fun;
        fun.setParams(e);
        CHECK(fun.active());
        f.allocI420(w, h);
        fillGrey(f, 150);
        fun.apply(f, pool, nullptr);
    };
    auto at = [](const Frame &f, int x, int y) { return int(f.plane[0][size_t(y) * f.stride[0] + x]); };
    Frame soft, vig, win;
    run(kSoftFrameOverlay, soft);
    CHECK(at(soft, 160, 90) == 150 && at(soft, 1, 1) < 60 && at(soft, 160, 1) < 60);
    run(kVignetteOverlay, vig);
    CHECK(at(vig, 160, 90) == 150 && at(vig, 2, 2) < 120);
    run(kWindowLightOverlay, win);
    int brighterTopLeft = 0;
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 100; ++x)
            brighterTopLeft = std::max(brighterTopLeft, at(win, x, y));
    CHECK(brighterTopLeft > 155 && at(win, w - 2, h - 2) == 150);
}

TEST(name_tag_layer)
{
    const int w = 320, h = 180;
    ThreadPool pool(2);
    auto tag = std::make_shared<RgbaImage>();
    tag->width = 40;
    tag->height = 10;
    tag->pixels.assign(400, 0xffffffffu);
    EffectParams e;
    e.hud.push_back(PlacedImage{tag, 0.05, 0.8, 0.25});
    FunRenderer fun;
    fun.setParams(e);
    CHECK(fun.active());
    Frame f;
    f.allocI420(w, h);
    fillGrey(f, 60);
    fun.apply(f, pool, nullptr);
    CHECK(f.plane[0][size_t(150) * f.stride[0] + 40] > 230);  // inside the tag
    CHECK(f.plane[0][size_t(40) * f.stride[0] + 200] == 60);   // elsewhere untouched
}

TEST(pixel_size_follows_slider)
{
    const int w = 640, h = 360;
    ThreadPool pool(2);
    auto blocksAcross = [&](double strength) -> double {
        Frame f;
        f.allocI420(w, h);
        // Random noise, so neighbouring blocks average to different values.
        uint32_t seed = 12345;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                seed = seed * 1664525u + 1013904223u;
                f.plane[0][size_t(y) * f.stride[0] + x] = uint8_t(16 + (seed >> 24) % 220);
            }
        for (int p = 1; p < 3; ++p)
            for (int y = 0; y < h / 2; ++y)
                std::memset(f.plane[p] + size_t(y) * f.stride[p], 128, size_t(w / 2));
        EffectParams e;
        e.filter = FunFilter::Pixel;
        e.filterStrength = strength;
        FunRenderer fun;
        fun.setParams(e);
        fun.apply(f, pool, nullptr);
        // Inside a block every row is the same, so the share of rows identical
        // to the next one grows with the block size (about 1 - 1/size).
        int identical = 0;
        for (int y = 0; y + 1 < h; ++y)
            identical += std::memcmp(f.plane[0] + size_t(y) * f.stride[0], f.plane[0] + size_t(y + 1) * f.stride[0],
                                     size_t(w)) == 0;
        return double(identical) / (h - 1);
    };
    const double fine = blocksAcross(0.05), medium = blocksAcross(0.5), chunky = blocksAcross(1.0);
    std::printf("  rows repeated: %.2f (5%%)  %.2f (50%%)  %.2f (100%%)\n", fine, medium, chunky);
    CHECK(fine < medium && medium < chunky);
    CHECK(fine < 0.6 && chunky > 0.9);
}

TEST(overlay_placement)
{
    const int w = 160, h = 120;
    ThreadPool pool(2);
    // Full-frame overlay: opaque white left half, transparent right half.
    auto overlay = std::make_shared<RgbaImage>();
    overlay->width = 2;
    overlay->height = 1;
    overlay->pixels = {0xffffffffu, 0x00000000u};
    EffectParams o;
    o.overlayImage = overlay;
    FunRenderer fo;
    fo.setParams(o);
    Frame g;
    g.allocI420(w, h);
    std::memset(g.plane[0], 16, size_t(w) * h);
    std::memset(g.plane[1], 128, size_t(w / 2) * (h / 2) * 2);
    fo.apply(g, pool, nullptr);
    CHECK(g.plane[0][size_t(60) * g.stride[0] + 10] > 230);
    CHECK(g.plane[0][size_t(60) * g.stride[0] + 150] == 16);
}

// The camera must be released when neither the preview nor the virtual camera
// uses it, so other applications (Zoom, the browser) can open it.
TEST(engine_releases_camera_when_unused)
{
    std::atomic<int> state{-1};
    EngineCallbacks cb;
    cb.cameraState = [&](CameraState s, const std::string &) { state.store(int(s)); };
    Engine engine(cb);
    CameraSelection sel;
    sel.testPattern = true;
    OutputConfig out;
    out.width = 320;
    out.height = 240;
    out.fps = 30;
    out.enabled = false;
    engine.setOutput(out);
    engine.selectCamera(sel);
    engine.setPreviewWanted(true);
    engine.start();

    auto waitFor = [&](CameraState want, int ms) {
        for (int i = 0; i < ms / 20; ++i) {
            if (state.load() == int(want))
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return state.load() == int(want);
    };
    CHECK(waitFor(CameraState::Streaming, 2000));

    // A brief hide (shorter than the grace period) keeps the camera.
    engine.setPreviewWanted(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    CHECK(state.load() == int(CameraState::Streaming));
    engine.setPreviewWanted(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    CHECK(state.load() == int(CameraState::Streaming));

    // Hidden with the virtual camera off: released after the grace period.
    engine.setPreviewWanted(false);
    CHECK(waitFor(CameraState::Idle, 3000));
    // Showing the window again reopens it promptly.
    engine.setPreviewWanted(true);
    CHECK(waitFor(CameraState::Streaming, 1000));

    // The virtual camera alone keeps the camera.
    out.enabled = true;
    engine.setOutput(out);
    engine.setPreviewWanted(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(2500));
    CHECK(state.load() == int(CameraState::Streaming));
    engine.stop();
}

int main()
{
    for (auto &t : registry()) {
        int before = g_failures;
        t.second();
        std::printf("%-40s %s\n", t.first, g_failures == before ? "ok" : "FAILED");
    }
    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
