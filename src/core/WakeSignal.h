// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace cam {

// A wake-up a worker thread can sleep on together with its device: an
// eventfd on Linux, an auto-reset event on Windows.
class WakeSignal {
public:
    WakeSignal();
    ~WakeSignal();
    WakeSignal(const WakeSignal &) = delete;
    WakeSignal &operator=(const WakeSignal &) = delete;

    void signal();
    // Waits up to timeoutMs; returns true (and consumes the wake-up) if signalled.
    bool wait(int timeoutMs);
    // Consumes a pending wake-up without waiting.
    void clear();
    // The eventfd (Linux) or event HANDLE (Windows), for combined waits.
    intptr_t native() const { return m_native; }

private:
    intptr_t m_native = -1;
};

} // namespace cam
