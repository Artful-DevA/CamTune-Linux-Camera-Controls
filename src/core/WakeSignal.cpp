// SPDX-License-Identifier: GPL-3.0-or-later
#include "WakeSignal.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#endif

namespace cam {

#ifdef _WIN32

WakeSignal::WakeSignal() { m_native = reinterpret_cast<intptr_t>(CreateEventW(nullptr, FALSE, FALSE, nullptr)); }

WakeSignal::~WakeSignal()
{
    if (m_native)
        CloseHandle(reinterpret_cast<HANDLE>(m_native));
}

void WakeSignal::signal() { SetEvent(reinterpret_cast<HANDLE>(m_native)); }

bool WakeSignal::wait(int timeoutMs)
{
    return WaitForSingleObject(reinterpret_cast<HANDLE>(m_native), DWORD(timeoutMs < 0 ? INFINITE : timeoutMs)) ==
           WAIT_OBJECT_0;
}

void WakeSignal::clear() { ResetEvent(reinterpret_cast<HANDLE>(m_native)); }

#else

WakeSignal::WakeSignal() { m_native = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC); }

WakeSignal::~WakeSignal()
{
    if (m_native >= 0)
        ::close(int(m_native));
}

void WakeSignal::signal()
{
    if (m_native >= 0) {
        uint64_t one = 1;
        ssize_t r = ::write(int(m_native), &one, sizeof one);
        (void)r;
    }
}

bool WakeSignal::wait(int timeoutMs)
{
    pollfd p{int(m_native), POLLIN, 0};
    if (poll(&p, 1, timeoutMs) > 0 && (p.revents & POLLIN)) {
        clear();
        return true;
    }
    return false;
}

void WakeSignal::clear()
{
    uint64_t v;
    ssize_t n = ::read(int(m_native), &v, sizeof v);
    (void)n;
}

#endif

} // namespace cam
