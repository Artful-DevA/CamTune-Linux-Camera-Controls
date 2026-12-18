// SPDX-License-Identifier: GPL-3.0-or-later
// Windows camera capture with a Media Foundation source reader in
// asynchronous mode. The reader's callback keeps only the newest sample, so
// latency stays at one frame however slow the consumer is; frames are handed
// to the pipeline zero-copy while their media buffer stays locked.
#include "WinCommon.h"
#include "core/Clock.h"
#include "v4l2/CaptureDevice.h"
#include "v4l2/V4l2Defs.h"

#include <mferror.h>
#include <mfreadwrite.h>

#include <algorithm>
#include <atomic>
#include <cerrno>

namespace cam::v4l2 {

using win::ComPtr;

namespace {

struct NativeType {
    DWORD index = 0;
    uint32_t fourcc = 0;
    int width = 0, height = 0;
    uint32_t rateNum = 30, rateDen = 1;
};

uint32_t fourccForSubtype(const GUID &subtype)
{
    if (subtype == MFVideoFormat_MJPG)
        return V4L2_PIX_FMT_MJPEG;
    if (subtype == MFVideoFormat_NV12)
        return V4L2_PIX_FMT_NV12;
    if (subtype == MFVideoFormat_YUY2)
        return V4L2_PIX_FMT_YUYV;
    if (subtype == MFVideoFormat_I420 || subtype == MFVideoFormat_IYUV)
        return V4L2_PIX_FMT_YUV420;
    if (subtype == MFVideoFormat_YV12)
        return V4L2_PIX_FMT_YVU420;
    if (subtype == MFVideoFormat_UYVY)
        return V4L2_PIX_FMT_UYVY;
    if (subtype == MFVideoFormat_YVYU)
        return V4L2_PIX_FMT_YVYU;
    return 0;
}

// Keeps a media buffer locked for as long as a Frame points into it.
struct LockedBuffer {
    ComPtr<IMFMediaBuffer> buffer;
    ComPtr<IMF2DBuffer> buffer2d;
    ~LockedBuffer()
    {
        if (buffer2d)
            buffer2d->Unlock2D();
        else if (buffer)
            buffer->Unlock();
    }
};

} // namespace

struct CaptureDevice::Impl final : public IMFSourceReaderCallback {
    std::atomic<ULONG> refs{1};
    std::mutex mutex;
    ComPtr<IMFSample> latest;
    int64_t latestNs = 0;
    int dropped = 0;
    HRESULT error = S_OK;
    std::atomic<bool> streaming{false};
    HANDLE frameEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE flushEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ComPtr<IMFSourceReader> reader;
    std::vector<NativeType> types;

    ~Impl()
    {
        CloseHandle(frameEvent);
        CloseHandle(flushEvent);
    }

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID iid, void **out) override
    {
        if (!out)
            return E_POINTER;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMFSourceReaderCallback)) {
            *out = static_cast<IMFSourceReaderCallback *>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs; }
    STDMETHODIMP_(ULONG) Release() override
    {
        const ULONG n = --refs;
        if (n == 0)
            delete this;
        return n;
    }

    // IMFSourceReaderCallback
    STDMETHODIMP OnReadSample(HRESULT hr, DWORD, DWORD flags, LONGLONG, IMFSample *sample) override
    {
        const int64_t now = monotonicNs();
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (FAILED(hr))
                error = hr;
            else if (flags & MF_SOURCE_READERF_ERROR)
                error = E_FAIL;
            else if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                error = MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED;
            if (sample && SUCCEEDED(hr)) {
                if (latest)
                    ++dropped;
                sample->AddRef();
                latest = ComPtr<IMFSample>(sample);
                latestNs = now;
            }
        }
        bool failed = FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM));
        if (!failed && streaming.load() && reader) {
            HRESULT next = reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, nullptr, nullptr,
                                              nullptr);
            if (FAILED(next)) {
                std::lock_guard<std::mutex> lock(mutex);
                error = next;
            }
        }
        SetEvent(frameEvent);
        return S_OK;
    }
    STDMETHODIMP OnFlush(DWORD) override
    {
        SetEvent(flushEvent);
        return S_OK;
    }
    STDMETHODIMP OnEvent(DWORD, IMFMediaEvent *) override { return S_OK; }

    void stopReading()
    {
        if (!reader)
            return;
        const bool wasStreaming = streaming.exchange(false);
        if (wasStreaming) {
            ResetEvent(flushEvent);
            if (SUCCEEDED(reader->Flush(MF_SOURCE_READER_ALL_STREAMS)))
                WaitForSingleObject(flushEvent, 2000);
        }
        std::lock_guard<std::mutex> lock(mutex);
        latest.reset();
        dropped = 0;
        error = S_OK;
    }
};

CaptureDevice::~CaptureDevice() { close(); }

bool CaptureDevice::isOpen() const { return m_impl && m_impl->reader; }

bool CaptureDevice::open(const std::string &path, std::string &error)
{
    close();
    win::ensureMediaFoundation();
    ComPtr<IMFMediaSource> source;
    HRESULT hr = win::acquireSource(path, source);
    if (FAILED(hr)) {
        error = "Could not open the camera: " + win::hresultMessage(hr);
        return false;
    }
    m_path = path;
    auto *impl = new Impl;
    m_impl = std::shared_ptr<Impl>(impl, [](Impl *p) { p->Release(); });

    ComPtr<IMFAttributes> attrs;
    hr = MFCreateAttributes(attrs.put(), 4);
    if (SUCCEEDED(hr))
        hr = attrs->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, static_cast<IMFSourceReaderCallback *>(impl));
    if (SUCCEEDED(hr))
        hr = attrs->SetUINT32(MF_READWRITE_DISABLE_CONVERTERS, TRUE);
    if (SUCCEEDED(hr))
        hr = attrs->SetUINT32(MF_SOURCE_READER_DISCONNECT_MEDIASOURCE_ON_SHUTDOWN, TRUE);
    if (SUCCEEDED(hr))
        attrs->SetUINT32(MF_LOW_LATENCY, TRUE);
    if (SUCCEEDED(hr))
        hr = MFCreateSourceReaderFromMediaSource(source.get(), attrs.get(), impl->reader.put());
    if (FAILED(hr)) {
        error = "Could not open the camera: " + win::hresultMessage(hr);
        close();
        return false;
    }
    // Only the first video stream is used.
    impl->reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    impl->reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

    for (DWORD i = 0; i < 1024; ++i) {
        ComPtr<IMFMediaType> type;
        if (impl->reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, type.put()) != S_OK)
            break;
        GUID subtype{};
        if (FAILED(type->GetGUID(MF_MT_SUBTYPE, &subtype)))
            continue;
        NativeType t;
        t.index = i;
        t.fourcc = fourccForSubtype(subtype);
        if (!t.fourcc)
            continue;
        UINT32 w = 0, h = 0, num = 0, den = 0;
        if (FAILED(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &w, &h)) || !w || !h)
            continue;
        t.width = int(w);
        t.height = int(h);
        if (SUCCEEDED(MFGetAttributeRatio(type.get(), MF_MT_FRAME_RATE, &num, &den)) && num && den) {
            t.rateNum = num;
            t.rateDen = den;
        }
        impl->types.push_back(t);
    }
    return true;
}

std::vector<CameraMode> CaptureDevice::modes() const
{
    std::vector<CameraMode> out;
    if (!m_impl)
        return out;
    for (const NativeType &t : m_impl->types) {
        auto it = std::find_if(out.begin(), out.end(), [&](const CameraMode &m) {
            return m.fourcc == t.fourcc && m.width == t.width && m.height == t.height;
        });
        if (it == out.end()) {
            CameraMode m;
            m.fourcc = t.fourcc;
            m.width = t.width;
            m.height = t.height;
            out.push_back(m);
            it = out.end() - 1;
        }
        bool have = false;
        for (auto &r : it->rates)
            have |= uint64_t(r.num) * t.rateDen == uint64_t(t.rateNum) * r.den;
        if (!have)
            it->rates.push_back({t.rateNum, t.rateDen});
    }
    for (auto &m : out)
        std::sort(m.rates.begin(), m.rates.end(),
                  [](const CameraMode::Rate &a, const CameraMode::Rate &b) { return a.fps() > b.fps(); });
    return out;
}

bool CaptureDevice::configure(uint32_t fourcc, int width, int height, CameraMode::Rate rate, std::string &error,
                              int &errnoOut)
{
    errnoOut = 0;
    if (!isOpen()) {
        error = "camera is not open";
        errnoOut = EIO;
        return false;
    }
    // Exact match first, then the same format and size at any rate.
    const NativeType *pick = nullptr;
    for (const NativeType &t : m_impl->types)
        if (t.fourcc == fourcc && t.width == width && t.height == height) {
            if (uint64_t(t.rateNum) * rate.den == uint64_t(rate.num) * t.rateDen) {
                pick = &t;
                break;
            }
            if (!pick)
                pick = &t;
        }
    if (!pick) {
        error = "the camera does not offer " + fourccToString(fourcc) + " " + std::to_string(width) + "×" +
                std::to_string(height);
        errnoOut = EINVAL;
        return false;
    }
    ComPtr<IMFMediaType> type;
    HRESULT hr = m_impl->reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, pick->index, type.put());
    if (SUCCEEDED(hr))
        hr = m_impl->reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type.get());
    if (FAILED(hr)) {
        error = win::hresultMessage(hr);
        errnoOut = win::errnoFor(hr);
        return false;
    }
    ComPtr<IMFMediaType> current;
    UINT32 w = UINT32(width), h = UINT32(height), num = pick->rateNum, den = pick->rateDen;
    LONG stride = 0;
    if (SUCCEEDED(m_impl->reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, current.put()))) {
        MFGetAttributeSize(current.get(), MF_MT_FRAME_SIZE, &w, &h);
        MFGetAttributeRatio(current.get(), MF_MT_FRAME_RATE, &num, &den);
        UINT32 s = 0;
        if (SUCCEEDED(current->GetUINT32(MF_MT_DEFAULT_STRIDE, &s)))
            stride = LONG(int32_t(s));
    }
    m_fourcc = fourcc;
    m_width = int(w);
    m_height = int(h);
    m_fps = den ? double(num) / den : 30.0;
    m_bytesPerLine = stride > 0 ? int(stride) : 0;
    return true;
}

bool CaptureDevice::start(int, std::string &error, int &errnoOut)
{
    errnoOut = 0;
    if (!isOpen()) {
        error = "camera is not open";
        errnoOut = EIO;
        return false;
    }
    Impl &impl = *m_impl;
    {
        std::lock_guard<std::mutex> lock(impl.mutex);
        impl.error = S_OK;
        impl.latest.reset();
    }
    ResetEvent(impl.frameEvent);
    impl.streaming = true;
    HRESULT hr = impl.reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, nullptr, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        // A camera in use elsewhere only reports it with the first sample;
        // wait briefly so "busy" is recognised here rather than as a stream error.
        if (WaitForSingleObject(impl.frameEvent, 3000) == WAIT_OBJECT_0) {
            std::lock_guard<std::mutex> lock(impl.mutex);
            hr = impl.error;
            impl.error = S_OK;
            if (SUCCEEDED(hr))
                SetEvent(impl.frameEvent); // the first frame is still waiting to be taken
        }
    }
    if (FAILED(hr)) {
        impl.stopReading();
        error = win::hresultMessage(hr);
        errnoOut = win::errnoFor(hr);
        return false;
    }
    m_streaming = true;
    m_sequence = 0;
    return true;
}

int CaptureDevice::wait(WakeSignal &wake, int timeoutMs)
{
    if (!isOpen())
        return wake.wait(timeoutMs) ? kWoken : 0;
    HANDLE handles[2] = {m_impl->frameEvent, reinterpret_cast<HANDLE>(wake.native())};
    const DWORD r = WaitForMultipleObjects(2, handles, FALSE, DWORD(timeoutMs < 0 ? INFINITE : timeoutMs));
    int out = 0;
    if (r == WAIT_OBJECT_0) {
        out |= kFrameReady;
        if (WaitForSingleObject(handles[1], 0) == WAIT_OBJECT_0)
            out |= kWoken;
    } else if (r == WAIT_OBJECT_0 + 1) {
        out |= kWoken;
        if (WaitForSingleObject(handles[0], 0) == WAIT_OBJECT_0)
            out |= kFrameReady;
    }
    return out;
}

CaptureDevice::Status CaptureDevice::dequeueLatest(FramePtr &out, int &errnoOut, int &droppedOut)
{
    errnoOut = 0;
    droppedOut = 0;
    if (!isOpen())
        return Status::Error;
    ComPtr<IMFSample> sample;
    int64_t when = 0;
    {
        std::lock_guard<std::mutex> lock(m_impl->mutex);
        if (FAILED(m_impl->error)) {
            const HRESULT hr = m_impl->error;
            m_impl->error = S_OK;
            errnoOut = win::errnoFor(hr);
            return win::isDisconnectError(hr) ? Status::Disconnected : Status::Error;
        }
        sample = m_impl->latest;
        m_impl->latest.reset();
        when = m_impl->latestNs;
        droppedOut = m_impl->dropped;
        m_impl->dropped = 0;
    }
    if (!sample)
        return Status::NoFrame;

    auto locked = std::make_shared<LockedBuffer>();
    if (FAILED(sample->ConvertToContiguousBuffer(locked->buffer.put())))
        return Status::NoFrame;
    BYTE *base = nullptr;
    LONG pitch = 0;
    DWORD length = 0;
    const PixelFormat format = fromFourcc(m_fourcc);
    if (format != PixelFormat::MJPEG) {
        ComPtr<IMF2DBuffer> b2 = locked->buffer.as<IMF2DBuffer>();
        if (b2 && SUCCEEDED(b2->Lock2D(&base, &pitch))) {
            if (pitch <= 0) { // bottom-up layouts are not used for YUV
                b2->Unlock2D();
                return Status::NoFrame;
            }
            locked->buffer2d = b2;
            DWORD cur = 0;
            locked->buffer->GetCurrentLength(&cur);
            length = cur ? cur : DWORD(pitch) * DWORD(m_height) * 2;
        }
    }
    if (!base) {
        DWORD maxLen = 0;
        if (FAILED(locked->buffer->Lock(&base, &maxLen, &length)))
            return Status::NoFrame;
        pitch = m_bytesPerLine;
    }

    auto frame = std::make_shared<Frame>();
    frame->keepAlive = locked;
    frame->width = m_width;
    frame->height = m_height;
    frame->format = format;
    frame->bytesUsed = length;
    frame->sequence = ++m_sequence;
    frame->timestampNs = when ? when : monotonicNs();
    frame->fullRange = false;
    const int w = m_width, h = m_height;
    int bpl = int(pitch);
    switch (format) {
    case PixelFormat::YUYV:
    case PixelFormat::YVYU:
    case PixelFormat::UYVY:
        if (bpl < w * 2)
            bpl = w * 2;
        if (size_t(bpl) * h > length)
            return Status::NoFrame;
        frame->plane[0] = base;
        frame->stride[0] = bpl;
        break;
    case PixelFormat::NV12:
        if (bpl < w)
            bpl = w;
        if (size_t(bpl) * h * 3 / 2 > length)
            return Status::NoFrame;
        frame->plane[0] = base;
        frame->stride[0] = bpl;
        frame->plane[1] = base + size_t(bpl) * h;
        frame->stride[1] = bpl;
        break;
    case PixelFormat::I420:
    case PixelFormat::YV12: {
        if (bpl < w)
            bpl = w;
        const int cbpl = bpl / 2;
        const size_t ySize = size_t(bpl) * h, cSize = size_t(cbpl) * ((h + 1) / 2);
        if (ySize + 2 * cSize > length)
            return Status::NoFrame;
        frame->plane[0] = base;
        frame->stride[0] = bpl;
        uint8_t *first = base + ySize, *second = base + ySize + cSize;
        const bool yv = format == PixelFormat::YV12;
        frame->plane[1] = yv ? second : first;
        frame->plane[2] = yv ? first : second;
        frame->stride[1] = frame->stride[2] = cbpl;
        break;
    }
    case PixelFormat::MJPEG:
        frame->plane[0] = base;
        frame->fullRange = true;
        break;
    default:
        return Status::NoFrame;
    }
    out = std::move(frame);
    return Status::Ok;
}

void CaptureDevice::requeueReturned() {}

void CaptureDevice::stop()
{
    if (m_impl)
        m_impl->stopReading();
    m_streaming = false;
}

void CaptureDevice::close()
{
    if (m_impl) {
        m_impl->stopReading();
        m_impl->reader.reset(); // releases the reader's reference to our callback
        m_impl.reset();
    }
    if (!m_path.empty())
        win::releaseSource(m_path);
    m_path.clear();
    m_streaming = false;
    m_fourcc = 0;
    m_width = m_height = m_bytesPerLine = 0;
    m_fps = 0;
}

} // namespace cam::v4l2
