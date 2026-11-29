#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ffvr_capture.hpp"
#include "ffvr_ipc.hpp"
#include "ffvr_pixels.hpp"
#include "ffvr_capture_policy.hpp"
#include <algorithm>
#include <cstring>

namespace ffvr::capture {
namespace {
HANDLE mapping = nullptr;
SharedFrame *frame = nullptr;
IDirect3DSurface8 *staging = nullptr;
IDirect3DDevice8 *owner = nullptr;
D3DSURFACE_DESC cached{};
SRWLOCK lock = SRWLOCK_INIT;
DWORD lastTick = 0;
std::uint64_t frameId = 0;
std::uint64_t previousRequest = 0;
void ReleaseSurface() {
    if (staging) {
        staging->Release();
        staging = nullptr;
    }
    if (owner) {
        owner->Release();
        owner = nullptr;
    }
    cached = {};
}
} // namespace
void Initialize() {
    wchar_t enabled[8]{};
    if (GetEnvironmentVariableW(L"FFVR_CAPTURE", enabled, 8) != 1 || enabled[0] != L'1')
        return;
    wchar_t name[96]{};
    MappingName(name, 96, GetCurrentProcessId());
    mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, kMappingBytes, name);
    if (!mapping)
        return;
    // A PID-scoped mapping must be new; don't overwrite another publisher.
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mapping);
        mapping = nullptr;
        return;
    }
    frame = static_cast<SharedFrame *>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, kMappingBytes));
    if (!frame) {
        CloseHandle(mapping);
        mapping = nullptr;
        return;
    }
    frame->header.magic = kMagic;
    frame->header.version = kVersion;
    frame->header.headerBytes = sizeof(FrameHeader);
    frame->header.mappingBytes = kMappingBytes;
    frame->header.gamePid = GetCurrentProcessId();
}
void Reset() {
    AcquireSRWLockExclusive(&lock);
    ReleaseSurface();
    previousRequest = 0;
    lastTick = 0;
    ReleaseSRWLockExclusive(&lock);
    FFVRNativeCamera::EndFrame();
}
void InputContext(bool menu, float x, float y, float width, float height) {
    if (!frame)
        return;
    frame->header.menuX = x;
    frame->header.menuY = y;
    frame->header.menuWidth = width;
    frame->header.menuHeight = height;
    MemoryBarrier();
    InterlockedExchange(&frame->header.nativeContext, menu ? 1 : 2);
    InterlockedExchange(&frame->header.nativeContextTick, LONG(GetTickCount()));
}
void Present(IDirect3DDevice8 *device) {
    if (!frame || !device || InterlockedCompareExchange(&frame->header.hostReady, 0, 0) != 1)
        return;
    const DWORD tick = GetTickCount();
    if (InterlockedCompareExchange(&frame->header.videoActive, 0, 0) &&
        DWORD(tick - DWORD(InterlockedCompareExchange(&frame->header.videoTick, 0, 0))) < 500)
        return;
    if (DWORD(tick - DWORD(InterlockedCompareExchange(&frame->header.hostHeartbeat, 0, 0))) > 2000)
        return;
    AcquireSRWLockExclusive(&lock);
    const auto metadata = FFVRNativeCamera::GetRenderMetadata();
    const bool stereoEye = CanPublishEye(metadata, tick, previousRequest);
    if (!stereoEye && DWORD(tick - lastTick) < 33) {
        ReleaseSRWLockExclusive(&lock);
        return;
    }
    lastTick = tick;
    IDirect3DSurface8 *backbuffer = nullptr;
    HRESULT result = device->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &backbuffer);
    D3DSURFACE_DESC desc{};
    if (SUCCEEDED(result))
        result = backbuffer->GetDesc(&desc);
    PixelFormat format = PixelFormat::Bgra32;
    if (SUCCEEDED(result)) {
        if (!desc.Width || !desc.Height || desc.Width > 8192 || desc.Height > 8192 ||
            desc.MultiSampleType != D3DMULTISAMPLE_NONE)
            result = D3DERR_INVALIDCALL;
        if (desc.Format == D3DFMT_R5G6B5)
            format = PixelFormat::Rgb565;
        else if (desc.Format == D3DFMT_X1R5G5B5 || desc.Format == D3DFMT_A1R5G5B5)
            format = PixelFormat::Rgb555;
        else if (desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8)
            result = E_NOTIMPL;
    }
    if (SUCCEEDED(result) && (!staging || owner != device || cached.Width != desc.Width ||
                              cached.Height != desc.Height || cached.Format != desc.Format)) {
        ReleaseSurface();
        result = device->CreateImageSurface(desc.Width, desc.Height, desc.Format, &staging);
        if (SUCCEEDED(result)) {
            owner = device;
            owner->AddRef();
            cached = desc;
        }
    }
    if (SUCCEEDED(result))
        result = device->CopyRects(backbuffer, nullptr, 0, staging, nullptr);
    if (backbuffer)
        backbuffer->Release();
    D3DLOCKED_RECT pixels{};
    if (SUCCEEDED(result))
        result = staging->LockRect(&pixels, nullptr, D3DLOCK_READONLY);
    if (SUCCEEDED(result)) {
        const double scale =
            stereoEye ? std::min({1.0, double(kMaxWidth) / desc.Width, double(kMaxHeight) / desc.Height})
                      : std::min({1.0, 1280.0 / desc.Width, 720.0 / desc.Height});
        const unsigned width = std::max(1u, unsigned(desc.Width * scale));
        const unsigned height = std::max(1u, unsigned(desc.Height * scale));
        InterlockedIncrement(&frame->header.sequence);
        if (ResizeBgra(pixels.pBits, desc.Width, desc.Height, pixels.Pitch, format, frame->pixels, width,
                       height)) {
            frame->header.width = width;
            frame->header.height = height;
            frame->header.stride = width * 4;
            frame->header.frameTick = tick;
            frame->header.frameId = ++frameId;
            frame->header.eyeIndex = stereoEye ? metadata.eyeIndex : kEyeMono;
            frame->header.pairId = stereoEye ? metadata.pairId : 0;
            frame->header.requestId = stereoEye ? metadata.requestId : 0;
            frame->header.sampleId = stereoEye ? metadata.sampleId : 0;
            frame->header.requestTick = stereoEye ? metadata.requestTick : 0;
            frame->header.captureFlags = stereoEye ? metadata.flags : 0;
            if (stereoEye)
                previousRequest = metadata.requestId;
            InterlockedExchange(&frame->header.hostError, 0);
        }
        MemoryBarrier();
        InterlockedIncrement(&frame->header.sequence);
        staging->UnlockRect();
    }
    if (FAILED(result))
        InterlockedExchange(&frame->header.hostError, LONG(result));
    ReleaseSRWLockExclusive(&lock);
}
void Video(const void *pixels, unsigned width, unsigned height, int pitch) {
    if (!frame || !pixels || !width || !height)
        return;
    AcquireSRWLockExclusive(&lock);
    const double scale = std::min({1.0, double(kMaxWidth) / width, double(kMaxHeight) / height});
    unsigned w = std::max(1u, unsigned(width * scale)), h = std::max(1u, unsigned(height * scale));
    InterlockedIncrement(&frame->header.sequence);
    if (ResizeBgra(pixels, width, height, pitch, PixelFormat::Bgra32, frame->pixels, w, h)) {
        auto &header = frame->header;
        header.width = w;
        header.height = h;
        header.stride = w * 4;
        header.frameTick = GetTickCount();
        header.frameId = ++frameId;
        header.eyeIndex = kEyeMono;
        header.pairId = header.requestId = header.sampleId = 0;
        header.requestTick = 0;
        header.captureFlags = kCaptureVideo;
        InterlockedExchange(&header.videoActive, 1);
        InterlockedExchange(&header.videoTick, LONG(header.frameTick));
    }
    MemoryBarrier();
    InterlockedIncrement(&frame->header.sequence);
    ReleaseSRWLockExclusive(&lock);
}
void VideoClosed() {
    if (frame) {
        InterlockedExchange(&frame->header.videoActive, 0);
        InterlockedExchange(&frame->header.videoTick, LONG(GetTickCount()));
    }
}
void Shutdown() {
    Reset();
    if (frame) {
        UnmapViewOfFile(frame);
        frame = nullptr;
    }
    if (mapping) {
        CloseHandle(mapping);
        mapping = nullptr;
    }
}
} // namespace ffvr::capture
