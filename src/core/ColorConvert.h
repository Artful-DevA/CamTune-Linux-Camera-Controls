// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Frame.h"

#include <cstdint>

namespace cam {

// Converts an I420 frame (BT.601; limited or full range per frame.fullRange)
// to packed 24-bit BGR, top row first. dst must hold dstStride * height bytes.
void i420ToBgr24(const Frame &src, uint8_t *dst, int dstStride);

} // namespace cam
