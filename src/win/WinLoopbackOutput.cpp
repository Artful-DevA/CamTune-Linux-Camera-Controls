// SPDX-License-Identifier: GPL-3.0-or-later
// Windows virtual camera: frames go through shared memory to the "CamTune
// Camera" DirectShow filter (camtune-vcam.dll, based on softcam), which call
// applications such as Zoom, Teams, Meet in Chrome/Edge and Discord list as a
// camera. The filter is registered by the installer.
#include "WinCommon.h"
#include "core/ColorConvert.h"
#include "v4l2/LoopbackOutput.h"

#include "softcamcore/FrameBuffer.h"

#include <algorithm>
#include <cerrno>
#include <memory>

namespace cam::v4l2 {

namespace {

const char kDevicePath[] = "CamTune Camera";
const wchar_t kFilterKey[] = L"CLSID\\{83CCA0C0-0E07-4CCE-9794-BA13563DB04A}\\InprocServer32";

bool filterRegistered()
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CLASSES_ROOT, kFilterKey, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    return true;
}

// The open shared frame buffer. One per process: the filter reads one stream.
struct Sender {
    explicit Sender(int w, int h, float fps) : buffer(softcam::FrameBuffer::create(w, h, fps)) {}
    softcam::FrameBuffer buffer;
    bool lastConnected = false;
    bool reportedOnce = false;
};
std::unique_ptr<Sender> s_sender;

} // namespace

LoopbackOutput::~LoopbackOutput() { close(); }

std::vector<DeviceInfo> LoopbackOutput::findDevices()
{
    std::vector<DeviceInfo> out;
    if (filterRegistered()) {
        DeviceInfo d;
        d.path = kDevicePath;
        d.card = kDevicePath;
        d.driver = "DirectShow";
        d.isLoopback = true;
        out.push_back(d);
    }
    return out;
}

bool LoopbackOutput::deviceExists(const std::string &path) { return path == kDevicePath && filterRegistered(); }

std::string LoopbackOutput::unavailableMessage()
{
    return "The CamTune virtual camera is not installed. Run the CamTune installer again to set it up.";
}

bool LoopbackOutput::open(const std::string &path, int width, int height, int fps, OutputPixelFormat fmt,
                          std::string &error, bool &adoptedExisting)
{
    close();
    adoptedExisting = false;
    if (!deviceExists(path)) {
        error = unavailableMessage();
        return false;
    }
    // The filter needs sizes that are multiples of four.
    width = std::max(4, width & ~3);
    height = std::max(4, height & ~3);
    auto sender = std::make_unique<Sender>(width, height, float(fps > 0 ? fps : 30));
    if (!sender->buffer) {
        error = "The CamTune virtual camera is already being fed by another CamTune window. Close it and try again.";
        return false;
    }
    s_sender = std::move(sender);
    m_fd = 1; // marks "open" for isOpen()
    m_path = path;
    m_width = width;
    m_height = height;
    m_format = fmt;
    m_frameSize = size_t(width) * height * 3;
    m_packed.assign(m_frameSize, 0);
    return true;
}

void LoopbackOutput::close()
{
    if (m_fd >= 0 && s_sender) {
        s_sender->buffer.deactivate(); // the filter switches back to its placeholder
        s_sender->buffer.release();
        s_sender.reset();
    }
    m_fd = -1;
    m_path.clear();
    m_width = m_height = 0;
    m_frameSize = 0;
}

bool LoopbackOutput::watchReaders() { return m_fd >= 0 && s_sender; }

int LoopbackOutput::pollReaders()
{
    if (m_fd < 0 || !s_sender)
        return -1;
    const bool connected = s_sender->buffer.connected();
    if (s_sender->reportedOnce && connected == s_sender->lastConnected)
        return -1;
    s_sender->reportedOnce = true;
    s_sender->lastConnected = connected;
    return connected ? 1 : 0;
}

LoopbackOutput::WriteResult LoopbackOutput::write(const Frame &i420, int &errnoOut)
{
    errnoOut = 0;
    if (m_fd < 0 || !s_sender) {
        errnoOut = ENODEV;
        return WriteResult::Error;
    }
    if (i420.format != PixelFormat::I420 || i420.width < m_width || i420.height < m_height) {
        errnoOut = EINVAL;
        return WriteResult::Dropped;
    }
    if (i420.width == m_width && i420.height == m_height) {
        i420ToBgr24(i420, m_packed.data(), m_width * 3);
    } else {
        // Frames are rendered at the device size; a frame up to 3 pixels larger
        // (sizes rounded down to multiples of four) is cropped.
        Frame view;
        view.format = PixelFormat::I420;
        view.width = m_width;
        view.height = m_height;
        view.fullRange = i420.fullRange;
        for (int p = 0; p < 3; ++p) {
            view.plane[p] = i420.plane[p];
            view.stride[p] = i420.stride[p];
        }
        i420ToBgr24(view, m_packed.data(), m_width * 3);
    }
    s_sender->buffer.write(m_packed.data());
    return WriteResult::Ok;
}

} // namespace cam::v4l2
