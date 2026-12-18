// SPDX-License-Identifier: GPL-3.0-or-later
#include "WinCommon.h"

#include <mferror.h>

#include <cerrno>
#include <map>
#include <mutex>

namespace cam::win {

namespace {

struct ComThread {
    bool ok = false;
    ComThread() { ok = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
    ~ComThread()
    {
        if (ok)
            CoUninitialize();
    }
};

struct SharedSource {
    ComPtr<IMFMediaSource> source;
    int users = 0;
};

std::mutex s_sourceMutex;
std::map<std::string, SharedSource> s_sources;

} // namespace

void ensureCom()
{
    thread_local ComThread com;
    (void)com;
}

bool ensureMediaFoundation()
{
    ensureCom();
    static const bool started = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET));
    return started;
}

std::string toUtf8(const wchar_t *s)
{
    if (!s || !*s)
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1)
        return {};
    std::string out(size_t(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring toWide(const std::string &s)
{
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1)
        return {};
    std::wstring out(size_t(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), n);
    return out;
}

std::string hresultMessage(HRESULT hr)
{
    if (isAccessDenied(hr))
        return "Windows is blocking camera access. Turn on Settings → Privacy & security → Camera → "
               "“Let desktop apps access your camera”.";
    if (isBusyError(hr))
        return "the camera is in use by another application";
    if (isDisconnectError(hr))
        return "the camera was disconnected";
    wchar_t *buf = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    std::string text;
    if (FormatMessageW(flags, nullptr, DWORD(hr), 0, reinterpret_cast<wchar_t *>(&buf), 0, nullptr) && buf) {
        text = toUtf8(buf);
        LocalFree(buf);
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == '.'))
            text.pop_back();
    }
    char code[16];
    snprintf(code, sizeof code, "0x%08lX", static_cast<unsigned long>(hr));
    return text.empty() ? std::string("error ") + code : text + " (" + code + ")";
}

bool isBusyError(HRESULT hr)
{
    return hr == MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED || hr == MF_E_HW_MFT_FAILED_START_STREAMING ||
           hr == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) || hr == HRESULT_FROM_WIN32(ERROR_BUSY) ||
           hr == HRESULT(0xC00D3EA4L) /* MF_E_VIDEO_RECORDING_DEVICE_LOCKED */;
}

bool isDisconnectError(HRESULT hr)
{
    return hr == MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED || hr == HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED) ||
           hr == HRESULT_FROM_WIN32(ERROR_DEVICE_REMOVED) || hr == HRESULT_FROM_WIN32(ERROR_GEN_FAILURE) ||
           hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || hr == MF_E_SHUTDOWN;
}

bool isAccessDenied(HRESULT hr) { return hr == E_ACCESSDENIED; }

int errnoFor(HRESULT hr)
{
    if (isBusyError(hr))
        return EBUSY;
    if (isDisconnectError(hr))
        return ENODEV;
    if (isAccessDenied(hr))
        return EACCES;
    return EIO;
}

HRESULT acquireSource(const std::string &symbolicLink, ComPtr<IMFMediaSource> &out)
{
    if (!ensureMediaFoundation())
        return E_FAIL;
    std::lock_guard<std::mutex> lock(s_sourceMutex);
    SharedSource &shared = s_sources[symbolicLink];
    if (!shared.source) {
        ComPtr<IMFAttributes> attrs;
        HRESULT hr = MFCreateAttributes(attrs.put(), 2);
        if (SUCCEEDED(hr))
            hr = attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
        if (SUCCEEDED(hr))
            hr = attrs->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK,
                                  toWide(symbolicLink).c_str());
        if (SUCCEEDED(hr))
            hr = MFCreateDeviceSource(attrs.get(), shared.source.put());
        if (FAILED(hr)) {
            s_sources.erase(symbolicLink);
            return hr;
        }
    }
    ++shared.users;
    out = shared.source;
    return S_OK;
}

void releaseSource(const std::string &symbolicLink)
{
    std::lock_guard<std::mutex> lock(s_sourceMutex);
    auto it = s_sources.find(symbolicLink);
    if (it == s_sources.end())
        return;
    if (--it->second.users <= 0) {
        if (it->second.source)
            it->second.source->Shutdown();
        s_sources.erase(it);
    }
}

} // namespace cam::win
