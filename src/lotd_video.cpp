#include "lotd_video.hpp"
#include "ffvr_capture.hpp"
#include "MinHook.h"
#include "lotd_test_mode.hpp"
#include <windows.h>
#include <vector>
#include <cstdio>
namespace {
using OpenFn = void *(__stdcall *)(const char *, unsigned);
OpenFn openOriginal = nullptr;
void *openTarget = nullptr;
using FrameFn = int(__stdcall *)(void *);
using CloseFn = void(__stdcall *)(void *);
using CopyFn = int(__stdcall *)(void *, void *, int, unsigned, unsigned, unsigned, unsigned);
FrameFn original = nullptr;
CloseFn closeOriginal = nullptr;
CopyFn copy = nullptr;
void *frameTarget = nullptr;
void *closeTarget = nullptr;
FFVRNativeCamera::Logger logger = nullptr;
thread_local std::vector<unsigned char> pixels;
void *playing = nullptr;
unsigned frames = 0;
bool testSkip = false;
void *__stdcall Open(const char *path, unsigned flags) {
    if (testSkip) {
        if (logger)
            logger("isolated_test",
                   "movie omitted in owned background test; EngineEx null-handle path verified", 0);
        return nullptr;
    }
    return openOriginal(path, flags);
}
int __stdcall Decode(void *movie) {
    int result = original(movie);
    if (!movie || !copy)
        return result;
    // Bink 1 handle starts with Width and Height. Copy flags: BGRx32 and COPYALL.
    const auto *dimensions = static_cast<const unsigned *>(movie);
    unsigned w = dimensions[0], h = dimensions[1];
    if (!w || !h || w > 4096 || h > 2160)
        return result;
    if (playing != movie) {
        playing = movie;
        frames = 0;
        if (logger) {
            char text[120]{};
            std::snprintf(text, sizeof(text), "decoded movie %ux%u: native audio, VR mono panel", w, h);
            logger("video", text, 0);
        }
    }
    pixels.resize(size_t(w) * h * 4);
    copy(movie, pixels.data(), int(w * 4), h, 0, 0, 0x80000003u);
    ffvr::capture::Video(pixels.data(), w, h, int(w * 4));
    ++frames;
    if (testSkip && frames == 8 && dimensions[2] > 20) {
        using GotoFn = void(__stdcall *)(void *, unsigned, int);
        auto go = reinterpret_cast<GotoFn>(GetProcAddress(GetModuleHandleW(L"binkw32.dll"), "_BinkGoto@12"));
        if (go) {
            go(movie, dimensions[2], 1);
            if (logger)
                logger("video", "isolated test: seek to final movie frame without keyboard input", 0);
        }
    }
    return result;
}
void __stdcall Close(void *movie) {
    if (movie == playing) {
        if (logger) {
            char text[100]{};
            std::snprintf(text, sizeof(text), "movie closed frames=%u", frames);
            logger("video", text, 0);
        }
        playing = nullptr;
        ffvr::capture::VideoClosed();
    }
    closeOriginal(movie);
}
} // namespace
namespace lotd_video {
bool Initialize(FFVRNativeCamera::Logger log) {
    logger = log;
    wchar_t ini[32768]{};
    GetEnvironmentVariableW(L"FFVR_CONFIG", ini, 32768);
    testSkip = lotd_test::Enabled(ini);
    HMODULE module = GetModuleHandleW(L"binkw32.dll");
    if (!module)
        return false;
    frameTarget = reinterpret_cast<void *>(GetProcAddress(module, "_BinkDoFrame@4"));
    closeTarget = reinterpret_cast<void *>(GetProcAddress(module, "_BinkClose@4"));
    copy = reinterpret_cast<CopyFn>(GetProcAddress(module, "_BinkCopyToBuffer@28"));
    if (!frameTarget || !closeTarget || !copy)
        return false;
    if (MH_CreateHook(frameTarget, reinterpret_cast<void *>(&Decode), reinterpret_cast<void **>(&original)) !=
        MH_OK)
        return false;
    if (MH_CreateHook(closeTarget, reinterpret_cast<void *>(&Close),
                      reinterpret_cast<void **>(&closeOriginal)) != MH_OK) {
        MH_RemoveHook(frameTarget);
        original = nullptr;
        return false;
    }
    openTarget = reinterpret_cast<void *>(GetProcAddress(module, "_BinkOpen@8"));
    if (openTarget && MH_CreateHook(openTarget, reinterpret_cast<void *>(&Open),
                                    reinterpret_cast<void **>(&openOriginal)) == MH_OK) {
        if (MH_EnableHook(openTarget) != MH_OK) {
            MH_RemoveHook(openTarget);
            openOriginal = nullptr;
        }
    }
    if (MH_EnableHook(frameTarget) != MH_OK || MH_EnableHook(closeTarget) != MH_OK) {
        Stop();
        return false;
    }
    if (logger)
        logger("video", "Bink decode bridge installed", 0);
    return true;
}
void Stop() {
    if (openOriginal) {
        MH_DisableHook(openTarget);
        MH_RemoveHook(openTarget);
        openOriginal = nullptr;
    }
    if (original) {
        MH_DisableHook(frameTarget);
        MH_RemoveHook(frameTarget);
        original = nullptr;
    }
    if (closeOriginal) {
        MH_DisableHook(closeTarget);
        MH_RemoveHook(closeTarget);
        closeOriginal = nullptr;
    }
    playing = nullptr;
    ffvr::capture::VideoClosed();
}
} // namespace lotd_video
