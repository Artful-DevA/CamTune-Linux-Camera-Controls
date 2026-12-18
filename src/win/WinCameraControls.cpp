// SPDX-License-Identifier: GPL-3.0-or-later
// Windows camera controls through IAMVideoProcAmp / IAMCameraControl on the
// Media Foundation device source, exposed under the V4L2 control ids so the
// UI, presets and settings are shared with Linux.
//
// Values are the camera's own units. Exposure is DirectShow's log2 seconds
// (for example -6 = 1/64 s), which the UI shows as a slider like any other.
#include "WinCommon.h"
#include "v4l2/CameraControls.h"
#include "v4l2/V4l2Defs.h"

#include <strmif.h>

#include <map>
#include <mutex>

namespace cam::v4l2 {

using win::ComPtr;

namespace {

enum class Iface { ProcAmp, Camera };

struct Mapping {
    uint32_t id;      // V4L2 control id
    Iface iface;
    long property;    // VideoProcAmp_* or CameraControl_*
    const char *name;
    uint32_t autoId;  // V4L2 id of the matching auto switch (0: none)
};

// KSPROPERTY_VIDEOPROCAMP_POWERLINE_FREQUENCY; not in VideoProcAmpProperty.
constexpr long kPowerLine = 13;

const Mapping kMappings[] = {
    {V4L2_CID_BRIGHTNESS, Iface::ProcAmp, VideoProcAmp_Brightness, "Brightness", 0},
    {V4L2_CID_CONTRAST, Iface::ProcAmp, VideoProcAmp_Contrast, "Contrast", 0},
    {V4L2_CID_SATURATION, Iface::ProcAmp, VideoProcAmp_Saturation, "Saturation", 0},
    {V4L2_CID_HUE, Iface::ProcAmp, VideoProcAmp_Hue, "Hue", 0},
    {V4L2_CID_SHARPNESS, Iface::ProcAmp, VideoProcAmp_Sharpness, "Sharpness", 0},
    {V4L2_CID_GAMMA, Iface::ProcAmp, VideoProcAmp_Gamma, "Gamma", 0},
    {V4L2_CID_WHITE_BALANCE_TEMPERATURE, Iface::ProcAmp, VideoProcAmp_WhiteBalance, "White Balance Temperature",
     V4L2_CID_AUTO_WHITE_BALANCE},
    {V4L2_CID_BACKLIGHT_COMPENSATION, Iface::ProcAmp, VideoProcAmp_BacklightCompensation, "Backlight Compensation",
     0},
    {V4L2_CID_GAIN, Iface::ProcAmp, VideoProcAmp_Gain, "Gain", V4L2_CID_AUTOGAIN},
    {V4L2_CID_POWER_LINE_FREQUENCY, Iface::ProcAmp, kPowerLine, "Power Line Frequency", 0},
    {V4L2_CID_EXPOSURE_ABSOLUTE, Iface::Camera, CameraControl_Exposure, "Exposure Time", V4L2_CID_EXPOSURE_AUTO},
    {V4L2_CID_FOCUS_ABSOLUTE, Iface::Camera, CameraControl_Focus, "Focus", V4L2_CID_FOCUS_AUTO},
    {V4L2_CID_ZOOM_ABSOLUTE, Iface::Camera, CameraControl_Zoom, "Zoom", 0},
    {V4L2_CID_PAN_ABSOLUTE, Iface::Camera, CameraControl_Pan, "Pan", 0},
    {V4L2_CID_TILT_ABSOLUTE, Iface::Camera, CameraControl_Tilt, "Tilt", 0},
    {V4L2_CID_IRIS_ABSOLUTE, Iface::Camera, CameraControl_Iris, "Iris", 0},
};

const Mapping *mappingFor(uint32_t id)
{
    for (const Mapping &m : kMappings)
        if (m.id == id)
            return &m;
    return nullptr;
}
const Mapping *mappingForAuto(uint32_t autoId)
{
    for (const Mapping &m : kMappings)
        if (m.autoId == autoId)
            return &m;
    return nullptr;
}

struct Handle {
    std::string path;
    ComPtr<IAMVideoProcAmp> procAmp;
    ComPtr<IAMCameraControl> camera;
};

std::mutex s_mutex;
std::map<int, Handle> s_handles;
int s_next = 1;

bool getRange(const Handle &h, const Mapping &m, long &mn, long &mx, long &step, long &def, long &caps)
{
    if (m.iface == Iface::ProcAmp)
        return h.procAmp && SUCCEEDED(h.procAmp->GetRange(m.property, &mn, &mx, &step, &def, &caps));
    return h.camera && SUCCEEDED(h.camera->GetRange(m.property, &mn, &mx, &step, &def, &caps));
}

bool getValue(const Handle &h, const Mapping &m, long &value, long &flags)
{
    if (m.iface == Iface::ProcAmp)
        return h.procAmp && SUCCEEDED(h.procAmp->Get(m.property, &value, &flags));
    return h.camera && SUCCEEDED(h.camera->Get(m.property, &value, &flags));
}

HRESULT setValue(const Handle &h, const Mapping &m, long value, long flags)
{
    if (m.iface == Iface::ProcAmp)
        return h.procAmp ? h.procAmp->Set(m.property, value, flags) : E_NOINTERFACE;
    return h.camera ? h.camera->Set(m.property, value, flags) : E_NOINTERFACE;
}

// The "auto" flag value is the same for both interfaces (1 = auto, 2 = manual).
constexpr long kAuto = VideoProcAmp_Flags_Auto;
constexpr long kManual = VideoProcAmp_Flags_Manual;

Handle *find(int handle)
{
    auto it = s_handles.find(handle);
    return it == s_handles.end() ? nullptr : &it->second;
}

void fill(const Handle &h, std::vector<ControlInfo> &out)
{
    for (const Mapping &m : kMappings) {
        long mn = 0, mx = 0, step = 1, def = 0, caps = 0;
        if (!getRange(h, m, mn, mx, step, def, caps) || mx < mn)
            continue;
        long value = def, flags = 0;
        getValue(h, m, value, flags);
        const bool canAuto = (caps & kAuto) && m.autoId;
        const bool isAuto = canAuto && (flags & kAuto);

        if (canAuto) {
            ControlInfo a;
            a.id = m.autoId;
            if (m.autoId == V4L2_CID_EXPOSURE_AUTO) {
                a.name = "Auto Exposure";
                a.type = ControlInfo::Type::Menu;
                a.minimum = V4L2_EXPOSURE_MANUAL;
                a.maximum = V4L2_EXPOSURE_APERTURE_PRIORITY;
                a.menu = {{V4L2_EXPOSURE_MANUAL, "Manual Mode"}, {V4L2_EXPOSURE_APERTURE_PRIORITY, "Aperture Priority Mode"}};
                a.defaultValue = V4L2_EXPOSURE_APERTURE_PRIORITY;
                a.value = isAuto ? V4L2_EXPOSURE_APERTURE_PRIORITY : V4L2_EXPOSURE_MANUAL;
            } else {
                a.name = m.autoId == V4L2_CID_AUTO_WHITE_BALANCE ? "White Balance, Automatic"
                         : m.autoId == V4L2_CID_FOCUS_AUTO       ? "Focus, Automatic Continuous"
                                                                 : "Gain, Automatic";
                a.type = ControlInfo::Type::Boolean;
                a.minimum = 0;
                a.maximum = 1;
                a.defaultValue = 1;
                a.value = isAuto ? 1 : 0;
            }
            out.push_back(a);
        }

        ControlInfo c;
        c.id = m.id;
        c.name = m.name;
        c.minimum = mn;
        c.maximum = mx;
        c.step = step > 0 ? step : 1;
        c.defaultValue = def;
        c.value = value;
        c.autoControl = canAuto ? m.autoId : 0;
        c.inactive = isAuto;
        if (m.id == V4L2_CID_POWER_LINE_FREQUENCY) {
            c.type = ControlInfo::Type::Menu;
            static const char *names[] = {"Disabled", "50 Hz", "60 Hz", "Auto"};
            for (long v = std::max(0L, mn); v <= std::min(3L, mx); ++v)
                c.menu.emplace_back(v, names[v]);
        } else if (mn == 0 && mx == 1) {
            c.type = ControlInfo::Type::Boolean;
        }
        out.push_back(c);
    }
}

} // namespace

int openControls(const std::string &path)
{
    if (path.empty())
        return -1;
    ComPtr<IMFMediaSource> source;
    if (FAILED(win::acquireSource(path, source)))
        return -1;
    Handle h;
    h.path = path;
    h.procAmp = source.as<IAMVideoProcAmp>();
    h.camera = source.as<IAMCameraControl>();
    std::lock_guard<std::mutex> lock(s_mutex);
    const int id = s_next++;
    s_handles[id] = std::move(h);
    return id;
}

void closeControls(int handle)
{
    std::string path;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        Handle *h = find(handle);
        if (!h)
            return;
        path = h->path;
        s_handles.erase(handle);
    }
    win::releaseSource(path);
}

std::vector<ControlInfo> enumerateControls(int handle)
{
    win::ensureCom();
    std::vector<ControlInfo> out;
    std::lock_guard<std::mutex> lock(s_mutex);
    if (Handle *h = find(handle))
        fill(*h, out);
    return out;
}

void refreshControls(int handle, std::vector<ControlInfo> &controls)
{
    std::vector<ControlInfo> fresh = enumerateControls(handle);
    for (ControlInfo &c : controls)
        for (const ControlInfo &f : fresh)
            if (f.id == c.id) {
                c.value = f.value;
                c.inactive = f.inactive;
            }
}

bool setControl(int handle, uint32_t id, int64_t value, std::string &error)
{
    win::ensureCom();
    std::lock_guard<std::mutex> lock(s_mutex);
    Handle *h = find(handle);
    if (!h) {
        error = "camera is not open";
        return false;
    }
    HRESULT hr = E_INVALIDARG;
    if (const Mapping *m = mappingForAuto(id)) {
        // Turning auto on or off keeps the current manual value.
        long current = 0, flags = 0;
        getValue(*h, *m, current, flags);
        const bool on = id == V4L2_CID_EXPOSURE_AUTO ? value != V4L2_EXPOSURE_MANUAL : value != 0;
        hr = setValue(*h, *m, current, on ? kAuto : kManual);
    } else if (const Mapping *m = mappingFor(id)) {
        hr = setValue(*h, *m, long(value), kManual);
    }
    if (FAILED(hr)) {
        error = win::hresultMessage(hr);
        return false;
    }
    return true;
}

bool getControl(int handle, uint32_t id, int64_t &value, bool)
{
    win::ensureCom();
    std::lock_guard<std::mutex> lock(s_mutex);
    Handle *h = find(handle);
    if (!h)
        return false;
    long v = 0, flags = 0;
    if (const Mapping *m = mappingForAuto(id)) {
        if (!getValue(*h, *m, v, flags))
            return false;
        const bool on = flags & kAuto;
        value = id == V4L2_CID_EXPOSURE_AUTO ? (on ? V4L2_EXPOSURE_APERTURE_PRIORITY : V4L2_EXPOSURE_MANUAL) : on;
        return true;
    }
    if (const Mapping *m = mappingFor(id)) {
        if (!getValue(*h, *m, v, flags))
            return false;
        value = v;
        return true;
    }
    return false;
}

} // namespace cam::v4l2
