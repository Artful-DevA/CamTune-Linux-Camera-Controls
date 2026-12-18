// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <thread>

namespace cam {

// Names a thread for debuggers and system monitors (best effort).
void setThreadName(std::thread &thread, const char *name);

} // namespace cam
