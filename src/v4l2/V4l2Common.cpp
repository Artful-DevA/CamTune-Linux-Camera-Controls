// SPDX-License-Identifier: GPL-3.0-or-later
// Format and mode helpers shared by every platform's camera backend.
#include "CameraControls.h"
#include "V4l2Util.h"

#include "V4l2Defs.h"

#include <algorithm>
#include <tuple>

namespace cam::v4l2 {

std::string fourccToString(uint32_t f)
{
    std::string s;
    for (int i = 0; i < 4; ++i) {
        char c = char((f >> (8 * i)) & 0xff);
        s.push_back(c >= 32 && c < 127 ? c : '?');
    }
    return s;
}

PixelFormat fromFourcc(uint32_t f)
{
    switch (f) {
    case V4L2_PIX_FMT_MJPEG:
    case V4L2_PIX_FMT_JPEG:
        return PixelFormat::MJPEG;
    case V4L2_PIX_FMT_YUYV: return PixelFormat::YUYV;
    case V4L2_PIX_FMT_YVYU: return PixelFormat::YVYU;
    case V4L2_PIX_FMT_UYVY: return PixelFormat::UYVY;
    case V4L2_PIX_FMT_NV12: return PixelFormat::NV12;
    case V4L2_PIX_FMT_NV21: return PixelFormat::NV21;
    case V4L2_PIX_FMT_YUV420: return PixelFormat::I420;
    case V4L2_PIX_FMT_YVU420: return PixelFormat::YV12;
    case V4L2_PIX_FMT_GREY: return PixelFormat::Grey;
    default: return PixelFormat::Invalid;
    }
}

bool chooseMode(const std::vector<CameraMode> &modes, int tw, int th, int tfps, CameraMode &best,
                CameraMode::Rate &bestRate)
{
    if (modes.empty())
        return false;
    tw = std::max(tw, 16);
    th = std::max(th, 16);
    const double aspect = double(tw) / th;
    bool found = false;
    // Lexicographic score; larger is better.
    std::tuple<int, int, double, int, double> bestScore;
    for (const auto &m : modes) {
        // Usable area once cropped to the output aspect (fill mode).
        double usableW = std::min<double>(m.width, m.height * aspect);
        double usableH = std::min<double>(m.height, m.width / aspect);
        bool covers = usableW + 0.5 >= tw && usableH + 0.5 >= th;
        double pixels = double(m.width) * m.height;
        bool raw = fromFourcc(m.fourcc) != PixelFormat::MJPEG;
        for (const auto &r : m.rates) {
            double fps = r.fps();
            bool fpsOk = fps + 0.5 >= tfps;
            // Size preference: smallest covering size, else the largest.
            double sizeScore = covers ? -pixels : pixels;
            // Rate preference: closest to the target from above, else the highest.
            double rateScore = fpsOk ? -fps : fps;
            auto score = std::make_tuple(int(fpsOk), int(covers), sizeScore, int(raw), rateScore);
            if (!found || score > bestScore) {
                found = true;
                bestScore = score;
                best = m;
                bestRate = r;
            }
        }
    }
    return found;
}

uint32_t autoControlFor(uint32_t id)
{
    switch (id) {
    case V4L2_CID_EXPOSURE_ABSOLUTE:
    case V4L2_CID_EXPOSURE:
    case V4L2_CID_IRIS_ABSOLUTE:
        return V4L2_CID_EXPOSURE_AUTO;
    case V4L2_CID_WHITE_BALANCE_TEMPERATURE:
    case V4L2_CID_RED_BALANCE:
    case V4L2_CID_BLUE_BALANCE:
        return V4L2_CID_AUTO_WHITE_BALANCE;
    case V4L2_CID_FOCUS_ABSOLUTE:
    case V4L2_CID_FOCUS_RELATIVE:
        return V4L2_CID_FOCUS_AUTO;
    case V4L2_CID_GAIN:
        return V4L2_CID_AUTOGAIN;
    case V4L2_CID_HUE:
        return V4L2_CID_HUE_AUTO;
    default:
        return 0;
    }
}

ControlGroup controlGroup(uint32_t id)
{
    switch (id) {
    case V4L2_CID_EXPOSURE_AUTO:
    case V4L2_CID_EXPOSURE_ABSOLUTE:
    case V4L2_CID_EXPOSURE:
    case V4L2_CID_EXPOSURE_AUTO_PRIORITY:
    case V4L2_CID_AUTO_EXPOSURE_BIAS:
    case V4L2_CID_FOCUS_AUTO:
    case V4L2_CID_FOCUS_ABSOLUTE:
    case V4L2_CID_AUTOGAIN:
    case V4L2_CID_GAIN:
    case V4L2_CID_AUTO_WHITE_BALANCE:
    case V4L2_CID_WHITE_BALANCE_TEMPERATURE:
    case V4L2_CID_BACKLIGHT_COMPENSATION:
    case V4L2_CID_POWER_LINE_FREQUENCY:
    case V4L2_CID_ZOOM_ABSOLUTE:
    case V4L2_CID_PAN_ABSOLUTE:
    case V4L2_CID_TILT_ABSOLUTE:
        return ControlGroup::Camera;
    case V4L2_CID_BRIGHTNESS:
    case V4L2_CID_CONTRAST:
    case V4L2_CID_SATURATION:
    case V4L2_CID_HUE:
    case V4L2_CID_GAMMA:
    case V4L2_CID_SHARPNESS:
        return ControlGroup::Color;
    default:
        return ControlGroup::Advanced;
    }
}

} // namespace cam::v4l2
