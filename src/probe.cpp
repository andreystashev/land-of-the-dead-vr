// Diagnostic adapter for the early Glacier/D3D8 path. No game offsets or writes.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d8.h>
#include <tlhelp32.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <algorithm>
#include "MinHook.h"
#include "ffvr_capture.hpp"
#include "ffvr_native_camera.hpp"

#if defined(_MSC_VER)
#include <intrin.h>
#define FFVR_CALLER() reinterpret_cast<std::uintptr_t>(_ReturnAddress())
#else
#define FFVR_CALLER() reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))
#endif

static_assert(sizeof(void *) == 4, "Land of the Dead probe must be built for x86");

namespace {
// IDirect3DDevice8 includes the three IUnknown slots.
constexpr unsigned kReset = 14, kPresent = 15, kSetTransform = 37, kSetConstants = 79;
constexpr unsigned kMatrixSamplesPerKind = 4, kConstantSamples = 8;
constexpr unsigned kSnapshotPeriod = 120;
using ResetFn = HRESULT(STDMETHODCALLTYPE *)(IDirect3DDevice8 *, D3DPRESENT_PARAMETERS *);
using PresentFn = HRESULT(STDMETHODCALLTYPE *)(IDirect3DDevice8 *, const RECT *, const RECT *, HWND,
                                               const RGNDATA *);
using TransformFn = HRESULT(STDMETHODCALLTYPE *)(IDirect3DDevice8 *, D3DTRANSFORMSTATETYPE,
                                                 const D3DMATRIX *);
using ConstantFn = HRESULT(STDMETHODCALLTYPE *)(IDirect3DDevice8 *, DWORD, const void *, DWORD);
ResetFn originalReset = nullptr;
PresentFn originalPresent = nullptr;
TransformFn originalTransform = nullptr;
ConstantFn originalConstants = nullptr;
HMODULE selfModule = nullptr;
HANDLE worker = nullptr, stopEvent = nullptr;
SRWLOCK lifecycleLock = SRWLOCK_INIT, sampleLock = SRWLOCK_INIT, logLock = SRWLOCK_INIT;
std::atomic<unsigned> activeHooks{0};
std::atomic<bool> started{false};
bool everStarted = false;
DWORD terminalStopResult = 1;
FILE *traceFile = nullptr;
thread_local bool inPresent = false;

struct HookScope {
    HookScope() { activeHooks.fetch_add(1, std::memory_order_acq_rel); }
    ~HookScope() { activeHooks.fetch_sub(1, std::memory_order_acq_rel); }
};
struct MatrixSample {
    unsigned state = 0;
    std::uintptr_t caller = 0;
    float matrix[16]{};
};
struct ConstantSample {
    unsigned first = 0, count = 0, copied = 0;
    std::uintptr_t caller = 0;
    float prefix[16]{};
};
struct Samples {
    std::uint64_t presents = 0, resets = 0, resetFailures = 0;
    std::uint64_t transforms[3]{}, nonIdentityViews = 0, constants = 0;
    unsigned matrixCount[3]{}, constantCount = 0;
    MatrixSample matrices[3][kMatrixSamplesPerKind]{};
    ConstantSample uploads[kConstantSamples]{};
};
Samples samples;

void JsonString(FILE *out, const char *text) {
    std::fputc('"', out);
    for (const auto *p = reinterpret_cast<const unsigned char *>(text); *p; ++p) {
        if (*p == '"' || *p == '\\') {
            std::fputc('\\', out);
            std::fputc(*p, out);
        } else if (*p < 32)
            std::fprintf(out, "\\u%04x", *p);
        else
            std::fputc(*p, out);
    }
    std::fputc('"', out);
}
void Utf8(const wchar_t *source, char *dest, int capacity) {
    if (!WideCharToMultiByte(CP_UTF8, 0, source, -1, dest, capacity, nullptr, nullptr))
        dest[0] = 0;
}
void FloatArray(FILE *out, const float *values, unsigned count) {
    std::fputc('[', out);
    for (unsigned i = 0; i < count; ++i) {
        if (i)
            std::fputc(',', out);
        if (std::isfinite(values[i]))
            std::fprintf(out, "%.9g", static_cast<double>(values[i]));
        else
            std::fputs("null", out);
    }
    std::fputc(']', out);
}
void Caller(FILE *out, std::uintptr_t caller) {
    HMODULE module = nullptr;
    wchar_t path[32768]{};
    char name[1024]{};
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(caller), &module)) {
        GetModuleFileNameW(module, path, static_cast<DWORD>(sizeof(path) / sizeof(path[0])));
        const wchar_t *tail = std::wcsrchr(path, L'\\');
        Utf8(tail ? tail + 1 : path, name, sizeof(name));
    }
    std::fprintf(out, "{\"address\":\"0x%08lx\",\"module\":", static_cast<unsigned long>(caller));
    JsonString(out, name);
    if (module)
        std::fprintf(out, ",\"rva\":\"0x%08lx\"",
                     static_cast<unsigned long>(caller - reinterpret_cast<std::uintptr_t>(module)));
    std::fputc('}', out);
}
void Event(const char *event, const char *detail, long code = 0) {
    AcquireSRWLockExclusive(&logLock);
    if (traceFile) {
        std::fprintf(traceFile, "{\"event\":");
        JsonString(traceFile, event);
        std::fprintf(traceFile,
                     ",\"tick_ms\":%llu,\"detail\":", static_cast<unsigned long long>(GetTickCount64()));
        JsonString(traceFile, detail);
        std::fprintf(traceFile, ",\"code\":%ld}\n", code);
        std::fflush(traceFile);
    }
    ReleaseSRWLockExclusive(&logLock);
}
void ModuleSummary() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE) {
        Event("error", "module_snapshot", GetLastError());
        return;
    }
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    AcquireSRWLockExclusive(&logLock);
    if (traceFile && Module32FirstW(snapshot, &entry))
        do {
            char name[1024]{};
            Utf8(entry.szModule, name, sizeof(name));
            std::fputs("{\"event\":\"module\",\"name\":", traceFile);
            JsonString(traceFile, name);
            std::fprintf(traceFile, ",\"base\":\"0x%08lx\",\"image_size\":%lu}\n",
                         reinterpret_cast<unsigned long>(entry.modBaseAddr),
                         static_cast<unsigned long>(entry.modBaseSize));
        } while (Module32NextW(snapshot, &entry));
    if (traceFile)
        std::fflush(traceFile);
    ReleaseSRWLockExclusive(&logLock);
    CloseHandle(snapshot);
}
void WriteSnapshot(IDirect3DDevice8 *device, const Samples &copy) {
    D3DVIEWPORT8 viewport{};
    const HRESULT viewportResult = device->GetViewport(&viewport);
    AcquireSRWLockExclusive(&logLock);
    if (traceFile) {
        FILE *out = traceFile;
        std::fprintf(out,
                     "{\"event\":\"frame\",\"tick_ms\":%llu,\"device\":\"0x%08lx\","
                     "\"presents\":%llu,\"resets\":%llu,\"reset_failures\":%llu,"
                     "\"view_calls\":%llu,\"projection_calls\":%llu,\"world_calls\":%llu,"
                     "\"non_identity_views\":%llu,\"constant_uploads\":%llu,\"viewport_hr\":%ld,\"viewport\":"
                     "[%lu,%lu,%lu,%lu],\"transforms\":[",
                     static_cast<unsigned long long>(GetTickCount64()),
                     reinterpret_cast<unsigned long>(device), static_cast<unsigned long long>(copy.presents),
                     static_cast<unsigned long long>(copy.resets),
                     static_cast<unsigned long long>(copy.resetFailures),
                     static_cast<unsigned long long>(copy.transforms[0]),
                     static_cast<unsigned long long>(copy.transforms[1]),
                     static_cast<unsigned long long>(copy.transforms[2]),
                     static_cast<unsigned long long>(copy.nonIdentityViews),
                     static_cast<unsigned long long>(copy.constants), static_cast<long>(viewportResult),
                     static_cast<unsigned long>(viewport.X), static_cast<unsigned long>(viewport.Y),
                     static_cast<unsigned long>(viewport.Width), static_cast<unsigned long>(viewport.Height));
        bool comma = false;
        for (unsigned kind = 0; kind < 3; ++kind)
            for (unsigned i = 0; i < copy.matrixCount[kind]; ++i) {
                const auto &sample = copy.matrices[kind][i];
                if (comma)
                    std::fputc(',', out);
                comma = true;
                std::fprintf(out, "{\"state\":%u,\"caller\":", sample.state);
                Caller(out, sample.caller);
                std::fputs(",\"matrix\":", out);
                FloatArray(out, sample.matrix, 16);
                std::fputc('}', out);
            }
        std::fputs("],\"shader_uploads\":[", out);
        for (unsigned i = 0; i < copy.constantCount; ++i) {
            const auto &upload = copy.uploads[i];
            if (i)
                std::fputc(',', out);
            std::fprintf(out, "{\"first_register\":%u,\"register_count\":%u,\"caller\":", upload.first,
                         upload.count);
            Caller(out, upload.caller);
            std::fputs(",\"prefix\":", out);
            FloatArray(out, upload.prefix, upload.copied);
            std::fputc('}', out);
        }
        std::fputs("]}\n", out);
        std::fflush(out);
    }
    ReleaseSRWLockExclusive(&logLock);
    const auto camera = FFVRNativeCamera::GetStats();
    if (camera.installed) {
        char detail[512]{};
        std::snprintf(
            detail, sizeof(detail),
            "observed=%llu applied=%llu rejected=%llu tracked=%llu projection=%llu visibility=%llu aim=%llu "
            "projectionRejected=%llu source=%08lx route=%08lx actor=%08lx native=(%.2f,%.2f,%.2f) "
            "eye=(%.2f,%.2f,%.2f)",
            static_cast<unsigned long long>(camera.observed), static_cast<unsigned long long>(camera.applied),
            static_cast<unsigned long long>(camera.rejected), static_cast<unsigned long long>(camera.tracked),
            static_cast<unsigned long long>(camera.projections),
            static_cast<unsigned long long>(camera.visibility), static_cast<unsigned long long>(camera.aim),
            static_cast<unsigned long long>(camera.projectionRejected),
            static_cast<unsigned long>(camera.source), static_cast<unsigned long>(camera.route),
            static_cast<unsigned long>(camera.actor), double(camera.nativePosition[0]),
            double(camera.nativePosition[1]), double(camera.nativePosition[2]), double(camera.eyePosition[0]),
            double(camera.eyePosition[1]), double(camera.eyePosition[2]));
        Event("camera_stats", detail);
    }
}
HRESULT STDMETHODCALLTYPE PresentHook(IDirect3DDevice8 *device, const RECT *source, const RECT *dest,
                                      HWND window, const RGNDATA *dirty) {
    HookScope active;
    if (inPresent)
        return originalPresent(device, source, dest, window, dirty);
    inPresent = true;
    Samples copy{};
    bool write = false;
    AcquireSRWLockExclusive(&sampleLock);
    ++samples.presents;
    if (samples.presents == 1 || samples.presents % kSnapshotPeriod == 0) {
        copy = samples;
        write = true;
        std::memset(samples.matrixCount, 0, sizeof(samples.matrixCount));
        samples.constantCount = 0;
    }
    ReleaseSRWLockExclusive(&sampleLock);
    if (write)
        WriteSnapshot(device, copy);
    ffvr::capture::Present(device);
    FFVRNativeCamera::EndFrame();
    const HRESULT result = originalPresent(device, source, dest, window, dirty);
    inPresent = false;
    return result;
}
HRESULT STDMETHODCALLTYPE ResetHook(IDirect3DDevice8 *device, D3DPRESENT_PARAMETERS *parameters) {
    HookScope active;
    ffvr::capture::Reset();
    const HRESULT result = originalReset(device, parameters);
    AcquireSRWLockExclusive(&sampleLock);
    ++samples.resets;
    if (FAILED(result))
        ++samples.resetFailures;
    ReleaseSRWLockExclusive(&sampleLock);
    Event("reset", "IDirect3DDevice8::Reset", result);
    return result;
}
HRESULT STDMETHODCALLTYPE TransformHook(IDirect3DDevice8 *device, D3DTRANSFORMSTATETYPE state,
                                        const D3DMATRIX *matrix) {
    HookScope active;
    const auto caller = FFVR_CALLER();
    const int kind = state == D3DTS_VIEW ? 0 : state == D3DTS_PROJECTION ? 1 : state == D3DTS_WORLD ? 2 : -1;
    if (kind >= 0) {
        AcquireSRWLockExclusive(&sampleLock);
        ++samples.transforms[kind];
        if (matrix) {
            if (kind == 0) {
                const auto *values = reinterpret_cast<const float *>(matrix);
                bool nonIdentity = false;
                for (unsigned i = 0; i < 16; ++i) {
                    const float expected = i % 5 == 0 ? 1.f : 0.f;
                    if (!std::isfinite(values[i]) || std::fabs(values[i] - expected) > 0.00001f)
                        nonIdentity = true;
                }
                if (nonIdentity)
                    ++samples.nonIdentityViews;
            }
            if (samples.matrixCount[kind] < kMatrixSamplesPerKind) {
                auto &sample = samples.matrices[kind][samples.matrixCount[kind]++];
                sample.state = static_cast<unsigned>(state);
                sample.caller = caller;
                std::memcpy(sample.matrix, matrix, sizeof(sample.matrix));
            }
        }
        ReleaseSRWLockExclusive(&sampleLock);
    }
    D3DMATRIX adjusted{};
    if (matrix && FFVRNativeCamera::ApplyTransform(state, matrix, adjusted))
        return originalTransform(device, state, &adjusted);
    return originalTransform(device, state, matrix);
}
HRESULT STDMETHODCALLTYPE ConstantsHook(IDirect3DDevice8 *device, DWORD first, const void *data,
                                        DWORD count) {
    HookScope active;
    const auto caller = FFVR_CALLER();
    AcquireSRWLockExclusive(&sampleLock);
    ++samples.constants;
    if (data && count && samples.constantCount < kConstantSamples) {
        auto &sample = samples.uploads[samples.constantCount++];
        sample.first = first;
        sample.count = count;
        sample.caller = caller;
        sample.copied = std::min<DWORD>(count, 4) * 4;
        std::memcpy(sample.prefix, data, sample.copied * sizeof(float));
    }
    ReleaseSRWLockExclusive(&sampleLock);
    return originalConstants(device, first, data, count);
}

bool ProbeTargets(HMODULE d3dModule, void *(&targets)[4]) {
    const auto create =
        reinterpret_cast<IDirect3D8 *(WINAPI *)(UINT)>(GetProcAddress(d3dModule, "Direct3DCreate8"));
    if (!create) {
        Event("error", "Direct3DCreate8 missing");
        return false;
    }
    const wchar_t *className = L"LandOfTheDeadVRD3D8Diagnostic";
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = selfModule;
    wc.lpszClassName = className;
    const bool registered = RegisterClassW(&wc) != 0;
    if (!registered && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        Event("error", "RegisterClassW", GetLastError());
        return false;
    }
    HWND window = CreateWindowExW(0, className, L"", WS_OVERLAPPED, 0, 0, 16, 16, nullptr, nullptr,
                                  selfModule, nullptr);
    IDirect3D8 *d3d = window ? create(D3D_SDK_VERSION) : nullptr;
    IDirect3DDevice8 *device = nullptr;
    HRESULT result = E_FAIL;
    if (d3d) {
        D3DDISPLAYMODE mode{};
        result = d3d->GetAdapterDisplayMode(D3DADAPTER_DEFAULT, &mode);
        if (SUCCEEDED(result)) {
            D3DPRESENT_PARAMETERS pp{};
            pp.Windowed = TRUE;
            pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
            pp.hDeviceWindow = window;
            pp.BackBufferWidth = 16;
            pp.BackBufferHeight = 16;
            pp.BackBufferFormat = mode.Format;
            result = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
                                       D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED, &pp,
                                       &device);
        }
    }
    if (SUCCEEDED(result) && device) {
        auto **table = *reinterpret_cast<void ***>(device);
        targets[0] = table[kPresent];
        targets[1] = table[kReset];
        targets[2] = table[kSetTransform];
        targets[3] = table[kSetConstants];
        AcquireSRWLockExclusive(&logLock);
        if (traceFile)
            for (unsigned i = 0; i < 4; ++i) {
                std::fprintf(traceFile, "{\"event\":\"hook_target\",\"index\":%u,\"location\":", i);
                Caller(traceFile, reinterpret_cast<std::uintptr_t>(targets[i]));
                std::fputs("}\n", traceFile);
            }
        ReleaseSRWLockExclusive(&logLock);
    } else
        Event("error", "dummy D3D8 device failed; no hooks installed", result);
    if (device)
        device->Release();
    if (d3d)
        d3d->Release();
    if (window)
        DestroyWindow(window);
    if (registered)
        UnregisterClassW(className, selfModule);
    return SUCCEEDED(result) && targets[0] != nullptr;
}
DWORD WINAPI Worker(LPVOID) {
    wchar_t path[32768]{};
    const DWORD length =
        GetModuleFileNameW(selfModule, path, static_cast<DWORD>(sizeof(path) / sizeof(path[0])));
    wchar_t *tail = std::wcsrchr(path, L'\\');
    if (!length || length >= sizeof(path) / sizeof(path[0]) || !tail ||
        static_cast<std::size_t>(tail - path) + 50 >= sizeof(path) / sizeof(path[0]))
        return 0;
    std::wcscpy(tail + 1, L"LOTDVR.trace.jsonl");
    traceFile = _wfopen(path, L"ab");
    if (!traceFile)
        return 0;
    Event("start", "FFVR diagnostic D3D8 probe; transform and input pass-through");
    ffvr::capture::Initialize();
    ModuleSummary();
    HMODULE d3dModule = nullptr;
    const ULONGLONG deadline = GetTickCount64() + 60000;
    while (WaitForSingleObject(stopEvent, 100) == WAIT_TIMEOUT && GetTickCount64() < deadline) {
        // The game chooses the renderer. Never force-load d3d8.dll here.
        if (GetModuleHandleW(L"d3d8.dll") && GetModuleHandleExW(0, L"d3d8.dll", &d3dModule))
            break;
    }
    void *targets[4]{};
    bool created[4]{}, enabled[4]{};
    bool ownsMinHook = false;
    bool installed = false;
    if (d3dModule && WaitForSingleObject(stopEvent, 0) == WAIT_TIMEOUT && ProbeTargets(d3dModule, targets)) {
        const MH_STATUS init = MH_Initialize();
        ownsMinHook = init == MH_OK;
        if (init == MH_OK || init == MH_ERROR_ALREADY_INITIALIZED) {
            void *detours[4] = {reinterpret_cast<void *>(&PresentHook), reinterpret_cast<void *>(&ResetHook),
                                reinterpret_cast<void *>(&TransformHook),
                                reinterpret_cast<void *>(&ConstantsHook)};
            void **originals[4] = {
                reinterpret_cast<void **>(&originalPresent), reinterpret_cast<void **>(&originalReset),
                reinterpret_cast<void **>(&originalTransform), reinterpret_cast<void **>(&originalConstants)};
            bool success = true;
            for (unsigned i = 0; i < 4 && success; ++i) {
                const MH_STATUS status = MH_CreateHook(targets[i], detours[i], originals[i]);
                created[i] = status == MH_OK;
                success = created[i];
                if (!success)
                    Event("error", "MH_CreateHook", status);
            }
            for (unsigned i = 0; i < 4 && success; ++i) {
                const MH_STATUS status = MH_EnableHook(targets[i]);
                enabled[i] = status == MH_OK;
                success = enabled[i];
                if (!success)
                    Event("error", "MH_EnableHook", status);
            }
            if (success) {
                installed = true;
                wchar_t config[32768]{};
                const DWORD configured = GetEnvironmentVariableW(L"FFVR_CONFIG", config, 32768);
                if (!configured || configured >= 32768) {
                    std::wcscpy(tail + 1, L"lotdvr.ini");
                    std::wcsncpy(config, path, 32767);
                }
                FFVRNativeCamera::Initialize(config, &Event);
                Event("installed", "dummy device method targets hooked; verify live frame events");
                ModuleSummary();
                WaitForSingleObject(stopEvent, INFINITE);
            }
        } else
            Event("error", "MH_Initialize", init);
    } else if (!d3dModule)
        Event("error", "d3d8.dll not observed within 60 seconds, or stop requested");
    // Never disable MH_ALL_HOOKS: another adapter may share a MinHook runtime.
    FFVRNativeCamera::Stop();
    bool disabled = true;
    bool everEnabled = false;
    for (unsigned i = 0; i < 4; ++i)
        if (enabled[i]) {
            everEnabled = true;
            const MH_STATUS status = MH_DisableHook(targets[i]);
            if (status != MH_OK && status != MH_ERROR_DISABLED) {
                Event("error", "MH_DisableHook", status);
                disabled = false;
            }
        }
    if (disabled) {
        while (activeHooks.load(std::memory_order_acquire))
            Sleep(1);
        ffvr::capture::Shutdown();
        // A thread can be suspended in the detour prologue before HookScope
        // increments the counter. Keep every potentially used trampoline and
        // its module reference alive even after the visible callbacks drain.
        // This adapter deliberately supports one session per game process.
        if (!everEnabled) {
            for (unsigned i = 0; i < 4; ++i)
                if (created[i])
                    MH_RemoveHook(targets[i]);
            if (ownsMinHook)
                MH_Uninitialize();
        }
        Event(installed ? "stopped" : "initialization_failed",
              everEnabled ? "hooks disabled; DLL and trampolines remain resident until game exits"
                          : "no active hooks");
    } else
        Event("stop_failed", "hook targets remain active; module must remain loaded");
    if (d3dModule && disabled && !everEnabled)
        FreeLibrary(d3dModule);
    AcquireSRWLockExclusive(&logLock);
    if (disabled) {
        std::fclose(traceFile);
        traceFile = nullptr;
    }
    ReleaseSRWLockExclusive(&logLock);
    const bool canceled = WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0;
    return disabled && (installed || canceled) ? 1 : 0;
}
} // namespace

extern "C" DWORD WINAPI FFVR_Start(LPVOID) {
    AcquireSRWLockExclusive(&lifecycleLock);
    if (started.load()) {
        const bool active = WaitForSingleObject(worker, 0) == WAIT_TIMEOUT;
        ReleaseSRWLockExclusive(&lifecycleLock);
        return active ? 1 : 0;
    }
    if (everStarted) {
        ReleaseSRWLockExclusive(&lifecycleLock);
        return 0;
    }
    samples = Samples{};
    stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stopEvent)
        worker = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    if (!worker) {
        if (stopEvent)
            CloseHandle(stopEvent);
        stopEvent = nullptr;
        ReleaseSRWLockExclusive(&lifecycleLock);
        return 0;
    }
    everStarted = true;
    started = true;
    ReleaseSRWLockExclusive(&lifecycleLock);
    return 1;
}
extern "C" DWORD WINAPI FFVR_Stop(LPVOID) {
    AcquireSRWLockExclusive(&lifecycleLock);
    if (!started.load()) {
        const DWORD result = terminalStopResult;
        ReleaseSRWLockExclusive(&lifecycleLock);
        return result;
    }
    SetEvent(stopEvent);
    const DWORD waited = WaitForSingleObject(worker, 10000);
    DWORD result = 0;
    if (waited == WAIT_OBJECT_0) {
        if (!GetExitCodeThread(worker, &result))
            result = 0;
        terminalStopResult = result == 1 ? 1 : 0;
        CloseHandle(worker);
        CloseHandle(stopEvent);
        worker = stopEvent = nullptr;
        started = false;
    }
    ReleaseSRWLockExclusive(&lifecycleLock);
    return result == 1 ? 1 : 0;
}
BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        selfModule = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}
