// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Frame.h"

#include <memory>
#include <string>
#include <vector>

namespace cam {

// Software color adjustments, applied with lookup tables fused into the
// resampling pass (no extra pass over the image).
struct ColorParams {
    double brightness = 0.0; // -1 .. 1   (additive, in fraction of full scale)
    double contrast = 1.0;   //  0 .. 3
    double saturation = 1.0; //  0 .. 3
    double gamma = 1.0;      //  0.2 .. 5 (>1 brightens midtones)
    double sharpness = 0.0;  //  0 .. 2   (unsharp mask amount, extra pass when > 0)
    double warmth = 0.0;     // -1 .. 1   (blue <-> amber chroma shift)
    double tint = 0.0;       // -1 .. 1   (green <-> magenta chroma shift)
    double exposure = 0.0;   // -2 .. 2   stops, applied in approximately linear light
    double blackPoint = 0.0; //  0 .. 0.5 input level that becomes black
    double whitePoint = 1.0; //  0.5 .. 1 input level that becomes white
    double highlights = 0.0; // -1 .. 1   recovers (-) or brightens (+) the bright tones
    double shadows = 0.0;    // -1 .. 1   deepens (-) or lifts (+) the dark tones
    double vibrance = 0.0;   // -1 .. 1   saturation weighted towards muted colors, sparing skin
    double hue = 0.0;        // -180 .. 180 degrees of chroma rotation

    // True when vibrance or hue need the per-pixel chroma pass.
    bool hasChromaMap() const { return vibrance != 0.0 || hue != 0.0; }
    bool isIdentity() const
    {
        return brightness == 0.0 && contrast == 1.0 && saturation == 1.0 && gamma == 1.0 &&
               warmth == 0.0 && tint == 0.0 && exposure == 0.0 && blackPoint == 0.0 && whitePoint == 1.0 &&
               highlights == 0.0 && shadows == 0.0 && !hasChromaMap();
    }
    bool operator==(const ColorParams &o) const
    {
        return brightness == o.brightness && contrast == o.contrast && saturation == o.saturation &&
               gamma == o.gamma && sharpness == o.sharpness && warmth == o.warmth && tint == o.tint &&
               exposure == o.exposure && blackPoint == o.blackPoint && whitePoint == o.whitePoint &&
               highlights == o.highlights && shadows == o.shadows && vibrance == o.vibrance && hue == o.hue;
    }
    bool operator!=(const ColorParams &o) const { return !(*this == o); }
};

enum class AspectMode : int { Fill = 0, Fit = 1, Stretch = 2 };

struct FramingParams {
    double zoom = 1.0;     // 1 .. 8
    double panX = 0.0;     // -1 .. 1, fraction of available travel (+ = view moves right)
    double panY = 0.0;     // -1 .. 1 (+ = view moves down)
    double rotation = 0.0; // degrees, clockwise
    bool mirror = false;   // horizontal flip of the output
    bool flip = false;     // vertical flip of the output
    AspectMode aspect = AspectMode::Fill;
    // Manual crop, as fractions of the source removed from each edge.
    double cropLeft = 0.0, cropTop = 0.0, cropRight = 0.0, cropBottom = 0.0;

    bool operator==(const FramingParams &o) const
    {
        return zoom == o.zoom && panX == o.panX && panY == o.panY && rotation == o.rotation &&
               mirror == o.mirror && flip == o.flip && aspect == o.aspect && cropLeft == o.cropLeft &&
               cropTop == o.cropTop && cropRight == o.cropRight && cropBottom == o.cropBottom;
    }
    bool operator!=(const FramingParams &o) const { return !(*this == o); }
};

struct RectF {
    double x = 0, y = 0, w = 0, h = 0; // normalized 0..1 output coordinates
    bool operator==(const RectF &o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
};

// Background effects. None of these need machine learning.
enum class EffectMode : int {
    Off = 0,
    BlurAll = 1,        // blur the entire picture
    BlurRegions = 2,    // blur only user-drawn rectangles
    Foreground = 3,     // keep a user-drawn ellipse/rectangle, replace the rest
    MaskImage = 4,      // keep where a fixed mask image is white, replace the rest
    ChromaKey = 5,      // green screen
    Person = 6,         // local person detection (embedded MediaPipe model)
};

enum class BackgroundFill : int { Blur = 0, Color = 1, Image = 2 };

// Fun picture filters, applied after the background effect.
enum class FunFilter : int {
    None = 0,
    // Looks
    Mono, Sepia, OldFilm, Comic, Sketch, Neon, Pixel, Thermal, NightVision, Glitch, Negative,
    // Silly distortions, centred on the person's head when it can be found
    BigHead, TinyHead, Swirl, Funhouse, MirrorTwin, Squish,
    // A user-supplied .cube color look (EffectParams::lookPath)
    CustomLook,
    // Added in 0.3.1 (appended so saved settings keep their meaning)
    Vivid, Warm, Cool, Matte, Cinematic, Noir, Airy, SoftGlow, Vintage, Halftone,
    Count
};

// Overlay value used by 0.4.0 for the holiday lights (now Seasonal "lights").
inline constexpr const char *kHolidayLightsOverlay = "builtin:holiday-lights";
// Built-in frame styles (EffectParams::overlayPath).
inline constexpr const char *kSoftFrameOverlay = "builtin:soft-frame";
inline constexpr const char *kVignetteOverlay = "builtin:vignette";
inline constexpr const char *kWindowLightOverlay = "builtin:window-light";


// Straight (not premultiplied) ARGB image, row-major.
struct RgbaImage {
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;
};

// A small image placed on the picture (name tag, corner badge). Position and
// width are fractions of the output; height follows the image's aspect ratio.
struct PlacedImage {
    std::shared_ptr<const RgbaImage> image;
    double x = 0, y = 0, width = 0.3;
};

// A 3D color lookup table from a .cube file: size^3 RGB triplets, red fastest.
struct CubeLut {
    int size = 0;
    std::vector<float> rgb;
    float domainMin[3] = {0, 0, 0};
    float domainMax[3] = {1, 1, 1};
};

struct EffectParams {
    EffectMode mode = EffectMode::Off;
    BackgroundFill fill = BackgroundFill::Blur;
    double blurStrength = 0.5;          // 0 .. 1
    uint32_t fillColor = 0xff202020;    // ARGB
    std::vector<RectF> blurRegions;
    RectF foreground{0.2, 0.05, 0.6, 0.95};
    bool foregroundEllipse = true;
    double feather = 0.08;              // edge softness: fraction of the shorter side (shape), 0..0.3 (person)
    uint32_t keyColor = 0xff00b140;     // ARGB, typical chroma green
    double keySimilarity = 0.25;        // 0 .. 1
    double keySmoothness = 0.08;        // 0 .. 1
    std::string backgroundImagePath;
    std::string maskImagePath;

    FunFilter filter = FunFilter::None;
    double filterStrength = 0.7;        // 0 .. 1
    std::string lookPath;               // .cube file for FunFilter::CustomLook
    std::string overlayPath;            // full-frame image drawn on top (transparency respected),
                                        // or a built-in frame style (k...Overlay)
    // Seasonal decoration: "", "lights", "snow", "leaves", "confetti", "blossoms",
    // "halloween", or "auto" (picked by date in the app; the renderer never sees "auto").
    std::string seasonal;
    bool seasonalText = true;           // "Happy New Year!" with confetti
    bool nameTag = false;
    std::string nameTagName, nameTagTitle;
    int badge = 0;                      // 0 none, 1 clock, 2 "LIVE" while the virtual camera is on

    // Prepared by the UI layer at the current output size (I420 / 8-bit plane).
    std::shared_ptr<const Frame> backgroundImage;
    std::shared_ptr<const std::vector<uint8_t>> maskImage; // w*h, 255 = foreground
    int maskWidth = 0, maskHeight = 0;
    std::shared_ptr<const CubeLut> look;
    std::shared_ptr<const RgbaImage> overlayImage;
    std::vector<PlacedImage> hud;       // name tag, badge, seasonal text (rendered by the app)
};

enum class OutputPixelFormat : int { I420 = 0, YUYV = 1 };

struct OutputConfig {
    bool enabled = false;
    std::string devicePath; // empty = auto-detect a v4l2loopback device
    int width = 1280;
    int height = 720;
    int fps = 30;
    OutputPixelFormat pixelFormat = OutputPixelFormat::I420;
};

} // namespace cam
