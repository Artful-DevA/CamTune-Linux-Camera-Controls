// SPDX-License-Identifier: GPL-3.0-or-later
// Windows: camera enumeration through Media Foundation. A camera's "path" and
// stable id are both its device symbolic link.
#include "WinCommon.h"
#include "v4l2/LoopbackOutput.h"
#include "v4l2/V4l2Util.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace cam::v4l2 {

namespace {

bool sameLink(const std::string &a, const std::string &b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

// "\\?\usb#vid_046d&pid_085e&mi_00#7&2b8e...#{guid}\global" -> "usb#vid_046d&pid_085e&mi_00#7&2b8e..."
// identifies the USB port, like V4L2's bus_info.
std::string busInfoFromLink(const std::string &link)
{
    std::string s = link;
    if (s.rfind("\\\\?\\", 0) == 0)
        s = s.substr(4);
    const size_t brace = s.find("#{");
    if (brace != std::string::npos)
        s = s.substr(0, brace);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

} // namespace

std::string errnoString(int err)
{
    const char *s = std::strerror(err);
    return s ? std::string(s) : std::string("error ") + std::to_string(err);
}

bool resolveStablePath(const std::string &stable, std::string &path)
{
    if (stable.empty())
        return false;
    path = stable;
    return true;
}

std::vector<DeviceInfo> enumerateDevices()
{
    std::vector<DeviceInfo> out;
    if (!win::ensureMediaFoundation())
        return out;
    win::ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(attrs.put(), 1)) ||
        FAILED(attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)))
        return out;
    IMFActivate **devices = nullptr;
    UINT32 count = 0;
    if (FAILED(MFEnumDeviceSources(attrs.get(), &devices, &count)))
        return out;
    for (UINT32 i = 0; i < count; ++i) {
        wchar_t *name = nullptr, *link = nullptr;
        UINT32 len = 0;
        if (SUCCEEDED(devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &len)) &&
            SUCCEEDED(devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &link,
                                                     &len))) {
            DeviceInfo d;
            d.card = win::toUtf8(name);
            d.path = win::toUtf8(link);
            d.byIdPath = d.path;
            d.busInfo = busInfoFromLink(d.path);
            d.driver = "Media Foundation";
            d.isCapture = true;
            // Our own virtual camera is DirectShow-only and never listed here,
            // but skip it by name in case a future version adds a Media
            // Foundation front end.
            if (d.card != "CamTune Camera")
                out.push_back(std::move(d));
        }
        CoTaskMemFree(name);
        CoTaskMemFree(link);
        devices[i]->Release();
    }
    CoTaskMemFree(devices);
    // The CamTune Camera DirectShow filter, if installed, is the output.
    for (auto &d : LoopbackOutput::findDevices())
        out.push_back(std::move(d));
    return out;
}

bool queryDevice(const std::string &path, DeviceInfo &info)
{
    for (auto &d : enumerateDevices())
        if (sameLink(d.path, path)) {
            info = d;
            return true;
        }
    return false;
}

} // namespace cam::v4l2
