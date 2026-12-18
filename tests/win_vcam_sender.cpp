// SPDX-License-Identifier: GPL-3.0-or-later
// Windows CI helper: feeds the CamTune Camera with a solid color through the
// real output path (LoopbackOutput: I420 -> BGR -> shared memory) so a
// DirectShow consumer (ffmpeg -f dshow) can check what call apps would see.
//
//   camtune_vcam_sender WIDTH HEIGHT SECONDS
#include "core/Frame.h"
#include "v4l2/LoopbackOutput.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

int main(int argc, char **argv)
{
    const int w = argc > 1 ? std::atoi(argv[1]) : 640;
    const int h = argc > 2 ? std::atoi(argv[2]) : 480;
    const int seconds = argc > 3 ? std::atoi(argv[3]) : 20;

    auto devices = cam::v4l2::LoopbackOutput::findDevices();
    if (devices.empty()) {
        std::printf("FAIL: %s\n", cam::v4l2::LoopbackOutput::unavailableMessage().c_str());
        return 1;
    }
    cam::v4l2::LoopbackOutput out;
    std::string error;
    bool adopted = false;
    if (!out.open(devices.front().path, w, h, 30, cam::OutputPixelFormat::I420, error, adopted)) {
        std::printf("FAIL open: %s\n", error.c_str());
        return 1;
    }
    std::printf("sending %dx%d to %s\n", out.width(), out.height(), devices.front().path.c_str());
    std::fflush(stdout);

    // Pure red in BT.601 limited range: Y=81 U=90 V=240.
    cam::Frame frame;
    frame.allocI420(out.width(), out.height());
    std::memset(frame.plane[0], 81, size_t(frame.stride[0]) * out.height());
    std::memset(frame.plane[1], 90, size_t(frame.stride[1]) * (out.height() / 2));
    std::memset(frame.plane[2], 240, size_t(frame.stride[2]) * (out.height() / 2));

    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    int lastReaders = -1;
    while (std::chrono::steady_clock::now() < end) {
        int err = 0;
        if (out.write(frame, err) != cam::v4l2::LoopbackOutput::WriteResult::Ok) {
            std::printf("FAIL write (%d)\n", err);
            return 1;
        }
        const int readers = out.pollReaders();
        if (readers >= 0 && readers != lastReaders) {
            std::printf("readers: %d\n", readers);
            std::fflush(stdout);
            lastReaders = readers;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    out.close();
    std::printf("done\n");
    return 0;
}
