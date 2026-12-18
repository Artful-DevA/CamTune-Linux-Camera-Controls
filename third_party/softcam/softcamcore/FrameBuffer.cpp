#include "FrameBuffer.h"

#include <windows.h>
#include <cstring>
#include <mutex> // lock_guard


namespace softcam {


const char NamedMutexName[] = "CamTune Camera/NamedMutex";
const char SharedMemoryName[] = "CamTune Camera/SharedMemory";
const uint8_t ProtocolVersion = 2;


struct FrameBuffer::Header
{
    uint32_t    m_image_offset;
    uint16_t    m_width;
    uint16_t    m_height;
    float       m_framerate;
    uint8_t     m_is_active;
    uint8_t     m_connected_min_version; // 0 or 1 or 2
    uint8_t     m_watchdog_sender_heartbeat;
    uint8_t     m_watchdog_receiver_heartbeat;
    uint64_t    m_frame_counter;

    uint8_t*    imageData();
};


uint8_t* FrameBuffer::Header::imageData()
{
    uint8_t *image = reinterpret_cast<uint8_t*>(this) + m_image_offset;
    return image;
}


FrameBuffer FrameBuffer::create(
                        int             width,
                        int             height,
                        float           framerate)
{
    FrameBuffer fb(NamedMutexName);

    if (!checkDimensions(width, height))
    {
        return fb;
    }
    if (framerate < 0.0f)
    {
        return fb;
    }

    auto shmem_size = calcMemorySize((uint16_t)width, (uint16_t)height);
    fb.m_shmem = SharedMemory::create(SharedMemoryName, shmem_size);
    if (fb.m_shmem)
    {
        std::lock_guard<NamedMutex> lock(fb.m_mutex);

        auto frame = fb.header();
        frame->m_image_offset = sizeof(Header);
        frame->m_width = (uint16_t)width;
        frame->m_height = (uint16_t)height;
        frame->m_framerate = framerate;
        frame->m_is_active = 1;
        frame->m_connected_min_version = 0;
        frame->m_watchdog_sender_heartbeat = 0;
        frame->m_watchdog_receiver_heartbeat = 0;
        frame->m_frame_counter = 0;

        auto mutex = fb.m_mutex;
        fb.m_sender_watchdog = Watchdog::createHeartbeat(
            WATCHDOG_HEARTBEAT_INTERVAL,
            [mutex, frame]() mutable
            {
                std::lock_guard<NamedMutex> lock(mutex);
                frame->m_watchdog_sender_heartbeat += 1;
            });
        fb.m_receiver_watchdog = Watchdog::createMonitor(
            WATCHDOG_MONITOR_INTERVAL,
            WATCHDOG_TIMEOUT,
            [mutex, frame]() mutable
            {
                std::lock_guard<NamedMutex> lock(mutex);
                return frame->m_watchdog_receiver_heartbeat;
            });
    }
    return fb;
}

FrameBuffer FrameBuffer::open()
{
    FrameBuffer fb(NamedMutexName);

    fb.m_shmem = SharedMemory::open(SharedMemoryName);
    if (fb.m_shmem)
    {
        std::lock_guard<NamedMutex> lock(fb.m_mutex);

        auto size = fb.m_shmem.size();
        if (size < sizeof(Header))
        {
            fb.m_shmem = {};
            return fb;
        }
        auto frame = fb.header();
        if (!checkDimensions(frame->m_width, frame->m_height) ||
            frame->m_framerate < 0.0f)
        {
            fb.m_shmem = {};
            return fb;
        }
        uint32_t image_size = (uint32_t)frame->m_width * (uint32_t)frame->m_height * 3;
        if (size <= frame->m_image_offset ||
            size - frame->m_image_offset < image_size)
        {
            fb.m_shmem = {};
            return fb;
        }

        auto mutex = fb.m_mutex;
        fb.m_sender_watchdog = Watchdog::createMonitor(
            WATCHDOG_MONITOR_INTERVAL,
            WATCHDOG_TIMEOUT,
            [mutex, frame]() mutable
            {
                std::lock_guard<NamedMutex> lock(mutex);
                return frame->m_watchdog_sender_heartbeat;
            });
        fb.m_receiver_watchdog = Watchdog::createHeartbeat(
            WATCHDOG_HEARTBEAT_INTERVAL,
            [mutex, frame]() mutable
            {
                std::lock_guard<NamedMutex> lock(mutex);
                frame->m_watchdog_receiver_heartbeat += 1;
            });
        if (0 == frame->m_connected_min_version ||
            ProtocolVersion <= frame->m_connected_min_version)
        {
            frame->m_connected_min_version = ProtocolVersion;
        }
        frame->m_watchdog_receiver_heartbeat += 1;
    }

    return fb;
}

FrameBuffer&
FrameBuffer::operator =(const FrameBuffer& fb)
{
    m_receiver_watchdog = {};
    m_sender_watchdog = {};
    m_shmem = {};
    m_shmem = fb.m_shmem;
    m_sender_watchdog = fb.m_sender_watchdog;
    m_receiver_watchdog = fb.m_receiver_watchdog;
    return *this;
}

void* FrameBuffer::handle() const
{
    return const_cast<void*>(m_shmem.get());
}

int FrameBuffer::width() const
{
    std::lock_guard<NamedMutex> lock(m_mutex);
    return m_shmem ? header()->m_width : 0;
}

int FrameBuffer::height() const
{
    std::lock_guard<NamedMutex> lock(m_mutex);
    return m_shmem ? header()->m_height : 0;
}

float FrameBuffer::framerate() const
{
    std::lock_guard<NamedMutex> lock(m_mutex);
    return m_shmem ? header()->m_framerate : 0.0f;
}

uint64_t FrameBuffer::frameCounter() const
{
    std::lock_guard<NamedMutex> lock(m_mutex);
    return m_shmem ? header()->m_frame_counter : 0;
}

bool FrameBuffer::active() const
{
    std::lock_guard<NamedMutex> lock(m_mutex);
    return m_shmem && header()->m_is_active;
}

bool FrameBuffer::connected() const
{
    std::lock_guard<NamedMutex> lock(m_mutex);
    if (m_shmem)
    {
        auto ver = header()->m_connected_min_version;
        if (0 == ver)
        {
            // No receivers connected
            return false;
        }
        if (1 == ver)
        {
            // At least one of the connected receivers is version 1.
            // Since receivers of version 1 don't have receiver-watchdog,
            // we won't know their disconnection.
            return true;
        }
        return m_receiver_watchdog.alive();
    }
    return false;
}

void FrameBuffer::deactivate()
{
    if (!m_shmem) return;
    std::lock_guard<NamedMutex> lock(m_mutex);
    header()->m_is_active = 0;
}

void FrameBuffer::write(const void* image_bits)
{
    if (!m_shmem) return;
    std::lock_guard<NamedMutex> lock(m_mutex);
    auto frame = header();
    std::memcpy(
            frame->imageData(),
            image_bits,
            (std::size_t)3 * frame->m_width * frame->m_height);
    frame->m_frame_counter += 1;
}

void FrameBuffer::transferToDIB(void* image_bits, int dst_width, int dst_height, uint64_t* out_frame_counter)
{
    if (!m_shmem)
    {
        *out_frame_counter = 0;
        return;
    }
    std::lock_guard<NamedMutex> lock(m_mutex);

    auto frame = header();
    {
        const int w = frame->m_width;
        const int h = frame->m_height;
        const std::uint8_t* image = frame->imageData();
        std::uint8_t* dest = (std::uint8_t*)image_bits;
        const int dst_stride = (dst_width * 3 + 3) & ~3;
        if (w == dst_width && h == dst_height)
        {
            // The DIB is bottom-up.
            for (int y = 0; y < h; y++)
                std::memcpy(dest + (size_t)dst_stride * y, image + 3 * (size_t)w * (h - 1 - y), 3 * (size_t)w);
        }
        else
        {
            // CamTune: the consumer connected at another size (for example
            // before CamTune was started). Scale bilinearly to fit.
            const float sx = (float)w / dst_width, sy = (float)h / dst_height;
            for (int y = 0; y < dst_height; y++)
            {
                float fy = (y + 0.5f) * sy - 0.5f;
                fy = fy < 0 ? 0 : fy > h - 1 ? (float)(h - 1) : fy;
                const int y0 = (int)fy, y1 = y0 + 1 < h ? y0 + 1 : y0;
                const int ay = (int)((fy - y0) * 256);
                const std::uint8_t* r0 = image + 3 * (size_t)w * y0;
                const std::uint8_t* r1 = image + 3 * (size_t)w * y1;
                std::uint8_t* d = dest + (size_t)dst_stride * (dst_height - 1 - y);
                for (int x = 0; x < dst_width; x++)
                {
                    float fx = (x + 0.5f) * sx - 0.5f;
                    fx = fx < 0 ? 0 : fx > w - 1 ? (float)(w - 1) : fx;
                    const int x0 = (int)fx, x1 = x0 + 1 < w ? x0 + 1 : x0;
                    const int ax = (int)((fx - x0) * 256);
                    for (int c = 0; c < 3; c++)
                    {
                        const int top = r0[3 * x0 + c] * (256 - ax) + r0[3 * x1 + c] * ax;
                        const int bottom = r1[3 * x0 + c] * (256 - ax) + r1[3 * x1 + c] * ax;
                        d[3 * x + c] = (std::uint8_t)((top * (256 - ay) + bottom * ay) >> 16);
                    }
                }
            }
        }
        *out_frame_counter = frame->m_frame_counter;
    }
}

bool FrameBuffer::waitForNewFrame(uint64_t frame_counter, float time_out)
{
    if (!m_shmem) return false;
    Timer timer;
    while (active() && m_sender_watchdog.alive())
    {
        if (frameCounter() > frame_counter)
        {
            return true;
        }
        Timer::sleep(0.001f);
        if (0.0f < time_out && time_out <= timer.get())
        {
            return true;
        }
    }
    return false;
}

void FrameBuffer::release()
{
    m_receiver_watchdog.stop();
    m_sender_watchdog.stop();
    m_shmem = SharedMemory{};
}

FrameBuffer::Header* FrameBuffer::header()
{
    return static_cast<Header*>(m_shmem.get());
}

const FrameBuffer::Header* FrameBuffer::header() const
{
    return static_cast<const Header*>(m_shmem.get());
}

bool FrameBuffer::checkDimensions(
                        int width,
                        int height)
{
    // We reject big numbers and numbers not multiple of four.
    // Too large pictures may exceed the 32-bit limit of DIBitmap and shared memory.
    // Sizes which are not multiple of four tend to cause problems in the subsequent
    // processes such as color conversion or compression in video applications.
    if (width < 1 || width > 16384 || width % 4 != 0 ||
        height < 1 || height > 16384 || height % 4 != 0)
    {
        return false;
    }
    return true;
}

uint32_t FrameBuffer::calcMemorySize(
                        uint16_t width,
                        uint16_t height)
{
    uint32_t header_size = sizeof(Header);
    uint32_t image_size = (uint32_t)width * height * 3;
    uint32_t shmem_size = header_size + image_size;
    return shmem_size;
}


} //namespace softcam
