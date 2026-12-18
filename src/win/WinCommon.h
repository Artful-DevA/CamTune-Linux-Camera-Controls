// SPDX-License-Identifier: GPL-3.0-or-later
// Small helpers shared by the Windows camera and virtual-camera backends.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <mfapi.h>
#include <mfidl.h>

#include <string>

namespace cam::win {

// Minimal owning COM pointer.
template <class T> class ComPtr {
public:
    ComPtr() = default;
    ComPtr(T *p) : m_p(p) {} // adopts a reference
    ComPtr(const ComPtr &o) : m_p(o.m_p)
    {
        if (m_p)
            m_p->AddRef();
    }
    ComPtr(ComPtr &&o) noexcept : m_p(o.m_p) { o.m_p = nullptr; }
    ~ComPtr() { reset(); }
    ComPtr &operator=(ComPtr o) noexcept
    {
        std::swap(m_p, o.m_p);
        return *this;
    }
    void reset()
    {
        if (m_p)
            m_p->Release();
        m_p = nullptr;
    }
    T *get() const { return m_p; }
    T *operator->() const { return m_p; }
    explicit operator bool() const { return m_p != nullptr; }
    // For out-parameters: releases the current pointer first.
    T **put()
    {
        reset();
        return &m_p;
    }
    template <class U> ComPtr<U> as() const
    {
        ComPtr<U> out;
        if (m_p)
            m_p->QueryInterface(__uuidof(U), reinterpret_cast<void **>(out.put()));
        return out;
    }

private:
    T *m_p = nullptr;
};

// Initializes COM (multithreaded) for the calling thread, once per thread.
void ensureCom();
// Starts Media Foundation once per process (and COM for this thread).
bool ensureMediaFoundation();

std::string toUtf8(const wchar_t *s);
std::wstring toWide(const std::string &s);
std::string hresultMessage(HRESULT hr);

// HRESULTs meaning "another application is using the camera".
bool isBusyError(HRESULT hr);
// HRESULTs meaning "the camera went away".
bool isDisconnectError(HRESULT hr);
// Camera access blocked in Windows privacy settings.
bool isAccessDenied(HRESULT hr);
// errno-style code for the pipeline (EBUSY, ENODEV, EACCES or EIO).
int errnoFor(HRESULT hr);

// Opens the Media Foundation source for a camera by its symbolic link.
// Capture and controls share one source per camera: Windows does not always
// allow the same camera to be opened twice by one process.
HRESULT acquireSource(const std::string &symbolicLink, ComPtr<IMFMediaSource> &out);
// Drops this user's reference; the source is shut down when nobody uses it.
void releaseSource(const std::string &symbolicLink);

} // namespace cam::win
