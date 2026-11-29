// OpenXR bridge: a menu panel plus a bounded, acknowledged alternating-eye
// gameplay path. Two game simulation frames are used per frozen XR view pair.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#define XR_NO_PROTOTYPES
#include "ffvr_hands_renderer.hpp"
#include "ffvr_input.hpp"
#include "ffvr_input_settings.hpp"
#include "ffvr_input_win32.hpp"
#include "ffvr_ipc.hpp"
#include "ffvr_stereo.hpp"
#include "ffvr_upscale.hpp"
#include "lotd_camera_math.hpp"
#include "lotd_config.hpp"
#include "lotd_level_watcher.hpp"
#include "lotd_menu_pointer.hpp"
#include "lotd_presentation.hpp"
#include "lotd_runtime.hpp"
#include "openxr/openxr.h"
#include "openxr/openxr_platform.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <stdexcept>
#include <string>
#include <vector>
#include <windows.h>

namespace {
FILE *logFile = nullptr;
void Log(const char *format, ...) {
    va_list args;
    va_start(args, format);
    std::vfprintf(stdout, format, args);
    va_end(args);
    std::fflush(stdout);
    if (logFile) {
        va_start(args, format);
        std::vfprintf(logFile, format, args);
        va_end(args);
        std::fflush(logFile);
    }
}
void Check(XrResult result, const char *operation) {
    if (XR_FAILED(result)) {
        Log("%s failed: XrResult %d\n", operation, result);
        throw std::runtime_error(operation);
    }
}
void CheckHR(HRESULT result, const char *operation) {
    if (FAILED(result)) {
        Log("%s failed: HRESULT 0x%08lx\n", operation, static_cast<unsigned long>(result));
        throw std::runtime_error(operation);
    }
}
struct Snapshot {
    std::uint64_t id = 0;
    std::uint32_t width = 0, height = 0, stride = 0;
    ffvr::FrameHeader metadata{};
    std::vector<std::uint8_t> pixels;
};
ffvr::WirePose Wire(const XrPosef &pose) {
    return {{pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w},
            {pose.position.x, pose.position.y, pose.position.z}};
}
XrPosef Pose(const ffvr::WirePose &pose) {
    return {{pose.orientation[0], pose.orientation[1], pose.orientation[2], pose.orientation[3]},
            {pose.position[0], pose.position[1], pose.position[2]}};
}
std::uint32_t PoseFlags(XrSpaceLocationFlags flags) {
    return ((flags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) ? ffvr::kOrientationValid : 0) |
           ((flags & XR_SPACE_LOCATION_POSITION_VALID_BIT) ? ffvr::kPositionValid : 0) |
           ((flags & XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT) ? ffvr::kOrientationTracked : 0) |
           ((flags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT) ? ffvr::kPositionTracked : 0);
}
ffvr::hands::Pose HandPose(const ffvr::WirePose &pose) {
    return {{pose.position[0], pose.position[1], pose.position[2]},
            {pose.orientation[0], pose.orientation[1], pose.orientation[2], pose.orientation[3]}};
}
ffvr::hands::Eye HandEye(const ffvr::EyeView &eye) {
    return {HandPose(eye.pose), eye.fov[0], eye.fov[1], eye.fov[2], eye.fov[3]};
}
lotd_camera::Quat Orientation(const ffvr::WirePose &pose) {
    return {pose.orientation[0], pose.orientation[1], pose.orientation[2], pose.orientation[3]};
}
std::array<ffvr::hands::Controller, 2> HandModels(const std::array<ffvr::TrackedHand, 2> &source,
                                                  std::uint32_t tick) {
    std::array<ffvr::hands::Controller, 2> result{};
    constexpr auto valid =
        ffvr::kOrientationValid | ffvr::kPositionValid | ffvr::kOrientationTracked | ffvr::kPositionTracked;
    for (unsigned i = 0; i < 2; ++i)
        result[i] = {HandPose(source[i].grip),
                     HandPose(source[i].aim),
                     (source[i].gripFlags & valid) == valid,
                     (source[i].aimFlags & valid) == valid,
                     source[i].trigger,
                     source[i].squeeze,
                     tick};
    return result;
}
struct Mapping {
    HANDLE handle = nullptr;
    ffvr::SharedFrame *shared = nullptr;
    DWORD gamePid = 0;
    ~Mapping() {
        if (shared) {
            InterlockedExchange(&shared->header.hostReady, 0);
            UnmapViewOfFile(shared);
        }
        if (handle)
            CloseHandle(handle);
    }
    bool Open(DWORD pid) {
        wchar_t name[96]{};
        ffvr::MappingName(name, 96, pid);
        handle = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name);
        if (!handle)
            return false;
        shared = static_cast<ffvr::SharedFrame *>(
            MapViewOfFile(handle, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, ffvr::kMappingBytes));
        if (!shared) {
            CloseHandle(handle);
            handle = nullptr;
            return false;
        }
        if (!ffvr::ValidHeader(shared->header, pid)) {
            UnmapViewOfFile(shared);
            shared = nullptr;
            CloseHandle(handle);
            handle = nullptr;
            return false;
        }
        gamePid = pid;
        return true;
    }
    bool Read(Snapshot &out) {
        if (!shared || !ffvr::ValidHeader(shared->header, gamePid))
            return false;
        auto &h = shared->header;
        for (int attempt = 0; attempt < 3; ++attempt) {
            const LONG before = InterlockedCompareExchange(&h.sequence, 0, 0);
            if (before & 1)
                continue;
            const auto id = h.frameId;
            const auto width = h.width, height = h.height, stride = h.stride;
            if (!id || id == out.id || !ffvr::ValidDimensions(width, height, stride))
                return false;
            out.pixels.resize(static_cast<std::size_t>(stride) * height);
            out.metadata = h;
            std::memcpy(out.pixels.data(), shared->pixels, out.pixels.size());
            MemoryBarrier();
            if (before == InterlockedCompareExchange(&h.sequence, 0, 0)) {
                out.id = id;
                out.width = width;
                out.height = height;
                out.stride = stride;
                return true;
            }
        }
        return false;
    }
    void Heartbeat() {
        if (shared)
            InterlockedExchange(&shared->header.hostHeartbeat, static_cast<LONG>(GetTickCount()));
    }
};
struct TrackingWriter {
    HANDLE handle = nullptr;
    ffvr::SharedTracking *shared = nullptr;
    explicit TrackingWriter(DWORD pid) {
        wchar_t name[96]{};
        ffvr::TrackingName(name, 96, pid);
        handle = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                    sizeof(ffvr::SharedTracking), name);
        if (handle && GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(handle);
            handle = nullptr;
            throw std::runtime_error("Tracking mapping already has a publisher; close that game session "
                                     "before restarting the host");
        }
        if (handle)
            shared = static_cast<ffvr::SharedTracking *>(
                MapViewOfFile(handle, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(ffvr::SharedTracking)));
        if (!shared) {
            if (handle)
                CloseHandle(handle);
            handle = nullptr;
            throw std::runtime_error("Tracking mapping creation failed");
        }
        std::memset(shared, 0, sizeof(*shared));
        shared->magic = ffvr::kTrackingMagic;
        shared->version = ffvr::kVersion;
        shared->bytes = sizeof(*shared);
        shared->gamePid = pid;
    }
    ~TrackingWriter() {
        if (shared) {
            ffvr::TrackingPose pose{};
            pose.tick = GetTickCount();
            ffvr::WriteTracking(*shared, pose);
            UnmapViewOfFile(shared);
        }
        if (handle)
            CloseHandle(handle);
    }
    void Write(const ffvr::TrackingPose &pose) { ffvr::WriteTracking(*shared, pose); }
};
bool SaveBitmap(const wchar_t *path, const Snapshot &s) {
    FILE *file = _wfopen(path, L"wb");
    if (!file)
        return false;
    BITMAPFILEHEADER f{};
    f.bfType = 0x4d42;
    f.bfOffBits = sizeof(f) + sizeof(BITMAPINFOHEADER);
    f.bfSize = f.bfOffBits + static_cast<DWORD>(s.pixels.size());
    BITMAPINFOHEADER i{};
    i.biSize = sizeof(i);
    i.biWidth = s.width;
    i.biHeight = -static_cast<LONG>(s.height);
    i.biPlanes = 1;
    i.biBitCount = 32;
    i.biCompression = BI_RGB;
    i.biSizeImage = static_cast<DWORD>(s.pixels.size());
    const bool ok = std::fwrite(&f, sizeof(f), 1, file) == 1 && std::fwrite(&i, sizeof(i), 1, file) == 1 &&
                    std::fwrite(s.pixels.data(), s.pixels.size(), 1, file) == 1;
    const int closed = std::fclose(file);
    return ok && closed == 0;
}

struct XR {
    struct EyeTarget {
        XrSwapchain chain = XR_NULL_HANDLE;
        std::vector<XrSwapchainImageD3D11KHR> images;
        std::vector<ID3D11RenderTargetView *> targets;
        ID3D11Texture2D *base = nullptr;
        ID3D11RenderTargetView *baseTarget = nullptr;
    };
    HMODULE loader = nullptr;
    XrInstance instance = XR_NULL_HANDLE;
    XrSystemId system = XR_NULL_SYSTEM_ID;
    XrSession session = XR_NULL_HANDLE;
    XrSpace local = XR_NULL_HANDLE, view = XR_NULL_HANDLE;
    XrSwapchain swapchain = XR_NULL_HANDLE;
    XrActionSet actionSet = XR_NULL_HANDLE;
    ID3D11Device *device = nullptr;
    ID3D11DeviceContext *context = nullptr;
    std::vector<XrSwapchainImageD3D11KHR> images;
    std::array<EyeTarget, 2> eyes;
    DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM;
    unsigned outputWidth = 0, outputHeight = 0;
    lotd::resolution::Settings resolutionSettings{};
    lotd::resolution::Limits resolutionLimits{};
    std::array<lotd::resolution::Size, 2> eyeSize{};
    bool fsrEnabled = true;
    float sharpen = .35f;
    ffvr::upscale::Renderer scaler;
#define XR_FUNCTIONS(X)                                                                                      \
    X(GetInstanceProcAddr)                                                                                   \
    X(CreateInstance)                                                                                        \
    X(DestroyInstance)                                                                                       \
    X(GetInstanceProperties) X(GetSystem) X(GetSystemProperties) X(EnumerateViewConfigurationViews)          \
        X(GetD3D11GraphicsRequirementsKHR) X(CreateSession) X(DestroySession) X(CreateReferenceSpace)        \
            X(CreateActionSpace) X(DestroySpace) X(LocateSpace) X(LocateViews) X(EnumerateSwapchainFormats)  \
                X(CreateSwapchain) X(DestroySwapchain) X(EnumerateSwapchainImages) X(AcquireSwapchainImage)  \
                    X(WaitSwapchainImage) X(ReleaseSwapchainImage) X(PollEvent) X(BeginSession)              \
                        X(EndSession) X(RequestExitSession) X(WaitFrame) X(BeginFrame) X(EndFrame)           \
                            X(StringToPath) X(CreateActionSet) X(DestroyActionSet) X(CreateAction)           \
                                X(SuggestInteractionProfileBindings) X(AttachSessionActionSets)              \
                                    X(SyncActions) X(GetActionStateBoolean) X(GetActionStateFloat)           \
                                        X(GetActionStateVector2f) X(GetActionStatePose)
#define DECL(name) PFN_xr##name name = nullptr;
    XR_FUNCTIONS(DECL)
#undef DECL
    ~XR() {
        if (context) {
            context->ClearState();
            context->Flush();
        }
        for (auto &eye : eyes) {
            for (auto *target : eye.targets)
                if (target)
                    target->Release();
            if (eye.baseTarget)
                eye.baseTarget->Release();
            if (eye.base)
                eye.base->Release();
            if (eye.chain)
                DestroySwapchain(eye.chain);
        }
        if (swapchain)
            DestroySwapchain(swapchain);
        if (view)
            DestroySpace(view);
        if (local)
            DestroySpace(local);
        if (session)
            DestroySession(session);
        if (actionSet)
            DestroyActionSet(actionSet);
        if (context)
            context->Release();
        if (device)
            device->Release();
        if (instance)
            DestroyInstance(instance);
        if (loader)
            FreeLibrary(loader);
    }
    template <class T> void Load(T &function, const char *name) {
        PFN_xrVoidFunction value = nullptr;
        Check(GetInstanceProcAddr(instance, name, &value), name);
        function = reinterpret_cast<T>(value);
    }
    void Initialize(const std::wstring &directory, bool checkOnly, const wchar_t *settings) {
        const std::wstring dll = directory + L"\\openxr_loader.dll";
        loader = LoadLibraryExW(dll.c_str(), nullptr,
                                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!loader)
            throw std::runtime_error("openxr_loader.dll missing or cannot load");
        GetInstanceProcAddr =
            reinterpret_cast<PFN_xrGetInstanceProcAddr>(GetProcAddress(loader, "xrGetInstanceProcAddr"));
        if (!GetInstanceProcAddr)
            throw std::runtime_error("xrGetInstanceProcAddr missing");
        Load(CreateInstance, "xrCreateInstance");
        const char *extensions[] = {XR_KHR_D3D11_ENABLE_EXTENSION_NAME};
        XrInstanceCreateInfo create{XR_TYPE_INSTANCE_CREATE_INFO};
        std::strcpy(create.applicationInfo.applicationName, "Land of the Dead VR experiment");
        create.applicationInfo.applicationVersion = 2;
        create.applicationInfo.apiVersion = XR_API_VERSION_1_0;
        create.enabledExtensionCount = 1;
        create.enabledExtensionNames = extensions;
        Check(CreateInstance(&create, &instance), "xrCreateInstance");
#define LOAD(name) Load(name, "xr" #name);
        XR_FUNCTIONS(LOAD)
#undef LOAD
        XrInstanceProperties runtime{XR_TYPE_INSTANCE_PROPERTIES};
        Check(GetInstanceProperties(instance, &runtime), "xrGetInstanceProperties");
        Log("OpenXR runtime: %s; version %llu\n", runtime.runtimeName,
            static_cast<unsigned long long>(runtime.runtimeVersion));
        XrSystemGetInfo get{XR_TYPE_SYSTEM_GET_INFO};
        get.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        Check(GetSystem(instance, &get, &system), "xrGetSystem (headset must be connected)");
        XrSystemProperties properties{XR_TYPE_SYSTEM_PROPERTIES};
        Check(GetSystemProperties(instance, system, &properties), "xrGetSystemProperties");
        Log("Headset: %s; orientationTracking=%u positionTracking=%u\n", properties.systemName,
            properties.trackingProperties.orientationTracking,
            properties.trackingProperties.positionTracking);
        XrGraphicsRequirementsD3D11KHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
        Check(GetD3D11GraphicsRequirementsKHR(instance, system, &requirements),
              "xrGetD3D11GraphicsRequirementsKHR");
        Log("Runtime adapter LUID: %08lx:%08lx; minimum feature level=0x%x\n",
            static_cast<unsigned long>(requirements.adapterLuid.HighPart), requirements.adapterLuid.LowPart,
            requirements.minFeatureLevel);
        std::array<XrViewConfigurationView, 2> recommendations{
            {{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}}};
        std::uint32_t viewCount = 0;
        Check(EnumerateViewConfigurationViews(instance, system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2,
                                              &viewCount, recommendations.data()),
              "xrEnumerateViewConfigurationViews");
        if (viewCount != 2)
            throw std::runtime_error("Expected two stereo views");
        resolutionSettings = lotd::config::Resolution(settings);
        resolutionLimits.maximum = {std::min(properties.graphicsProperties.maxSwapchainImageWidth,
                                             unsigned(D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)),
                                    std::min(properties.graphicsProperties.maxSwapchainImageHeight,
                                             unsigned(D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION))};
        for (const auto &v : recommendations) {
            resolutionLimits.recommended.width =
                std::max(resolutionLimits.recommended.width, v.recommendedImageRectWidth);
            resolutionLimits.recommended.height =
                std::max(resolutionLimits.recommended.height, v.recommendedImageRectHeight);
            resolutionLimits.maximum.width = std::min(resolutionLimits.maximum.width, v.maxImageRectWidth);
            resolutionLimits.maximum.height = std::min(resolutionLimits.maximum.height, v.maxImageRectHeight);
        }
        const auto allocation = lotd::resolution::Allocation(resolutionSettings, resolutionLimits,
                                                             {ffvr::kMaxWidth, ffvr::kMaxHeight});
        outputWidth = allocation.width;
        outputHeight = allocation.height;
        if (!outputWidth || !outputHeight)
            throw std::runtime_error("Runtime reported invalid eye texture dimensions");
        fsrEnabled = resolutionSettings.mode == lotd::resolution::Mode::FSR1;
        sharpen = float(lotd::config::Number(settings, L"VR", L"SharpenPercent", 35, 0, 100)) * .01f;
        Log("Clarity output: allocation=%ux%u per eye; recommended=%ux%u "
            "maximum=%ux%u scale=%u%% mode=%s sharpen=%.2f\n",
            outputWidth, outputHeight, resolutionLimits.recommended.width,
            resolutionLimits.recommended.height, resolutionLimits.maximum.width,
            resolutionLimits.maximum.height, resolutionSettings.percent,
            lotd::config::ModeName(resolutionSettings.mode), double(sharpen));
        if (checkOnly)
            return;
        IDXGIFactory1 *factory = nullptr;
        CheckHR(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory)),
                "CreateDXGIFactory1");
        IDXGIAdapter1 *adapter = nullptr;
        for (UINT i = 0;; ++i) {
            IDXGIAdapter1 *candidate = nullptr;
            const HRESULT enumerated = factory->EnumAdapters1(i, &candidate);
            if (FAILED(enumerated))
                break;
            DXGI_ADAPTER_DESC1 desc{};
            candidate->GetDesc1(&desc);
            if (desc.AdapterLuid.LowPart == requirements.adapterLuid.LowPart &&
                desc.AdapterLuid.HighPart == requirements.adapterLuid.HighPart) {
                adapter = candidate;
                break;
            }
            candidate->Release();
        }
        factory->Release();
        if (!adapter)
            throw std::runtime_error("OpenXR graphics adapter not found");
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                            D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        D3D_FEATURE_LEVEL chosen{};
        const HRESULT created =
            D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                              levels, 4, D3D11_SDK_VERSION, &device, &chosen, &context);
        adapter->Release();
        CheckHR(created, "D3D11CreateDevice");
        if (chosen < requirements.minFeatureLevel)
            throw std::runtime_error("GPU feature level below runtime minimum");
        XrGraphicsBindingD3D11KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
        binding.device = device;
        XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO};
        sessionInfo.next = &binding;
        sessionInfo.systemId = system;
        Check(CreateSession(instance, &sessionInfo, &session), "xrCreateSession");
        XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        space.poseInReferenceSpace.orientation.w = 1;
        space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        Check(CreateReferenceSpace(session, &space, &local), "xrCreateReferenceSpace LOCAL");
        space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        Check(CreateReferenceSpace(session, &space, &view), "xrCreateReferenceSpace VIEW");
        std::uint32_t count = 0;
        Check(EnumerateSwapchainFormats(session, 0, &count, nullptr), "xrEnumerateSwapchainFormats count");
        std::vector<std::int64_t> formats(count);
        Check(EnumerateSwapchainFormats(session, count, &count, formats.data()),
              "xrEnumerateSwapchainFormats");
        bool foundFormat = false;
        for (const auto candidate : {DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
                                     DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB})
            if (std::find(formats.begin(), formats.end(), static_cast<std::int64_t>(candidate)) !=
                formats.end()) {
                format = candidate;
                foundFormat = true;
                break;
            }
        if (!foundFormat)
            throw std::runtime_error("Runtime has no BGRA8/RGBA8 swapchain format");
        XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        sc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        sc.format = format;
        sc.sampleCount = 1;
        sc.width = ffvr::kMaxWidth;
        sc.height = ffvr::kMaxHeight;
        sc.faceCount = 1;
        sc.arraySize = 1;
        sc.mipCount = 1;
        Check(CreateSwapchain(session, &sc, &swapchain), "xrCreateSwapchain");
        Check(EnumerateSwapchainImages(swapchain, 0, &count, nullptr), "xrEnumerateSwapchainImages count");
        images.resize(count, {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
        Check(EnumerateSwapchainImages(swapchain, count, &count,
                                       reinterpret_cast<XrSwapchainImageBaseHeader *>(images.data())),
              "xrEnumerateSwapchainImages");
        sc.width = outputWidth;
        sc.height = outputHeight;
        if (!scaler.Initialize(device, directory + L"\\shaders\\upscale.hlsl"))
            throw std::runtime_error("Upscaler shader initialization: " + scaler.Error());
        for (auto &eye : eyes) {
            Check(CreateSwapchain(session, &sc, &eye.chain), "xrCreateSwapchain eye");
            Check(EnumerateSwapchainImages(eye.chain, 0, &count, nullptr),
                  "xrEnumerateSwapchainImages eye count");
            eye.images.resize(count, {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
            Check(EnumerateSwapchainImages(eye.chain, count, &count,
                                           reinterpret_cast<XrSwapchainImageBaseHeader *>(eye.images.data())),
                  "xrEnumerateSwapchainImages eye");
            for (auto &image : eye.images) {
                D3D11_TEXTURE2D_DESC desc{};
                image.texture->GetDesc(&desc);
                Log("Eye texture: %ux%u format=%u bind=0x%x samples=%u array=%u "
                    "chosen=%u\n",
                    desc.Width, desc.Height, desc.Format, desc.BindFlags, desc.SampleDesc.Count,
                    desc.ArraySize, format);
                D3D11_RENDER_TARGET_VIEW_DESC rtv{};
                rtv.Format = format;
                rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
                ID3D11RenderTargetView *target = nullptr;
                CheckHR(device->CreateRenderTargetView(image.texture, &rtv, &target),
                        "CreateRenderTargetView eye");
                eye.targets.push_back(target);
            }
            D3D11_TEXTURE2D_DESC texture{};
            texture.Width = outputWidth;
            texture.Height = outputHeight;
            texture.MipLevels = 1;
            texture.ArraySize = 1;
            texture.Format = ffvr::upscale::LinearFormat(format);
            texture.BindFlags = D3D11_BIND_RENDER_TARGET;
            texture.SampleDesc.Count = 1;
            texture.Usage = D3D11_USAGE_DEFAULT;
            CheckHR(device->CreateTexture2D(&texture, nullptr, &eye.base), "CreateTexture2D eye cache");
            CheckHR(device->CreateRenderTargetView(eye.base, nullptr, &eye.baseTarget),
                    "CreateRenderTargetView eye cache");
        }
    }
    bool Views(XrTime time, std::array<ffvr::EyeView, 2> &result) {
        XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
        locate.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        locate.displayTime = time;
        locate.space = local;
        XrViewState state{XR_TYPE_VIEW_STATE};
        std::array<XrView, 2> views{{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}}};
        std::uint32_t count = 0;
        if (XR_FAILED(LocateViews(session, &locate, &state, 2, &count, views.data())) || count != 2 ||
            !(state.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) ||
            !(state.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT))
            return false;
        for (unsigned i = 0; i < 2; ++i)
            result[i] = {Wire(views[i].pose),
                         {views[i].fov.angleLeft, views[i].fov.angleRight, views[i].fov.angleUp,
                          views[i].fov.angleDown}};
        return true;
    }
    void UploadEye(unsigned eye, const Snapshot &frame) {
        const auto size =
            lotd::resolution::Output(resolutionSettings, resolutionLimits, {frame.width, frame.height});
        if (size.width > outputWidth || size.height > outputHeight)
            throw std::runtime_error("Eye image exceeds allocated texture");
        eyeSize[eye] = size;
        static unsigned lastW = 0, lastH = 0;
        if (frame.width != lastW || frame.height != lastH) {
            lastW = frame.width;
            lastH = frame.height;
            Log("Clarity source: %ux%u actual captured pixels per eye; submitted "
                "%ux%u; %s\n",
                frame.width, frame.height, size.width, size.height,
                lotd::config::ModeName(resolutionSettings.mode));
        }
        if (!scaler.Render(context, frame.pixels.data(), frame.width, frame.height, frame.stride,
                           eyes[eye].baseTarget, size.width, size.height, fsrEnabled, sharpen))
            throw std::runtime_error("GPU image processing failed: " + scaler.Error());
    }
    std::uint32_t AcquireEye(unsigned eye, std::uint32_t width, std::uint32_t height) {
        auto &target = eyes[eye];
        std::uint32_t index = 0;
        XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        Check(AcquireSwapchainImage(target.chain, &acquire, &index), "xrAcquireSwapchainImage eye");
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout = XR_INFINITE_DURATION;
        Check(WaitSwapchainImage(target.chain, &wait), "xrWaitSwapchainImage eye");
        D3D11_BOX box{0, 0, 0, width, height, 1};
        context->CopySubresourceRegion(target.images[index].texture, 0, 0, 0, 0, target.base, 0, &box);
        return index;
    }
    void ReleaseEye(unsigned eye) {
        context->Flush();
        XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        Check(ReleaseSwapchainImage(eyes[eye].chain, &release), "xrReleaseSwapchainImage eye");
    }
    XrPath Path(const char *path) {
        XrPath result{};
        Check(StringToPath(instance, path, &result), path);
        return result;
    }
};

struct Actions {
    XR &xr;
    XrAction move{}, turn{}, trigger{}, grip{}, a{}, b{}, x{}, y{}, click{}, menu{}, pose{}, aimPose{};
    std::array<XrPath, 2> hands;
    std::array<XrSpace, 2> handSpaces{}, aimSpaces{};
    unsigned trackingMask = 0;
    std::array<ffvr::TrackedHand, 2> trackedHands{};
    ~Actions() {
        for (auto space : handSpaces)
            if (space)
                xr.DestroySpace(space);
        for (auto space : aimSpaces)
            if (space)
                xr.DestroySpace(space);
    }
    explicit Actions(XR &api) : xr(api), hands{xr.Path("/user/hand/left"), xr.Path("/user/hand/right")} {
        XrActionSetCreateInfo set{XR_TYPE_ACTION_SET_CREATE_INFO};
        std::strcpy(set.actionSetName, "game");
        std::strcpy(set.localizedActionSetName, "Land of the Dead controls");
        Check(xr.CreateActionSet(xr.instance, &set, &xr.actionSet), "xrCreateActionSet");
        auto create = [&](const char *name, XrActionType type, XrAction &action, bool both = true) {
            XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
            std::strcpy(info.actionName, name);
            std::strcpy(info.localizedActionName, name);
            info.actionType = type;
            if (both) {
                info.countSubactionPaths = 2;
                info.subactionPaths = hands.data();
            }
            Check(xr.CreateAction(xr.actionSet, &info, &action), name);
        };
        create("move", XR_ACTION_TYPE_VECTOR2F_INPUT, move);
        create("turn", XR_ACTION_TYPE_VECTOR2F_INPUT, turn);
        create("trigger", XR_ACTION_TYPE_FLOAT_INPUT, trigger);
        create("grip", XR_ACTION_TYPE_FLOAT_INPUT, grip);
        create("a", XR_ACTION_TYPE_BOOLEAN_INPUT, a);
        create("b", XR_ACTION_TYPE_BOOLEAN_INPUT, b);
        create("x", XR_ACTION_TYPE_BOOLEAN_INPUT, x);
        create("y", XR_ACTION_TYPE_BOOLEAN_INPUT, y);
        create("stick_click", XR_ACTION_TYPE_BOOLEAN_INPUT, click);
        create("menu", XR_ACTION_TYPE_BOOLEAN_INPUT, menu);
        create("hand_pose", XR_ACTION_TYPE_POSE_INPUT, pose);
        create("aim_pose", XR_ACTION_TYPE_POSE_INPUT, aimPose);
        for (const char *profile :
             {"/interaction_profiles/oculus/touch_controller", "/interaction_profiles/valve/index_controller",
              "/interaction_profiles/microsoft/motion_controller"}) {
            std::vector<XrActionSuggestedBinding> bindings;
            auto bind = [&](XrAction action, const char *path) {
                bindings.push_back({action, xr.Path(path)});
            };
            bind(move, "/user/hand/left/input/thumbstick");
            bind(turn, "/user/hand/right/input/thumbstick");
            bind(trigger, "/user/hand/left/input/trigger/value");
            bind(trigger, "/user/hand/right/input/trigger/value");
            bind(click, "/user/hand/left/input/thumbstick/click");
            bind(click, "/user/hand/right/input/thumbstick/click");
            bind(pose, "/user/hand/left/input/grip/pose");
            bind(pose, "/user/hand/right/input/grip/pose");
            bind(aimPose, "/user/hand/left/input/aim/pose");
            bind(aimPose, "/user/hand/right/input/aim/pose");
            if (std::strstr(profile, "touch_controller")) {
                bind(grip, "/user/hand/left/input/squeeze/value");
                bind(grip, "/user/hand/right/input/squeeze/value");
                bind(a, "/user/hand/right/input/a/click");
                bind(b, "/user/hand/right/input/b/click");
                bind(x, "/user/hand/left/input/x/click");
                bind(y, "/user/hand/left/input/y/click");
                bind(menu, "/user/hand/left/input/menu/click");
            } else if (std::strstr(profile, "index_controller")) {
                bind(grip, "/user/hand/left/input/squeeze/value");
                bind(grip, "/user/hand/right/input/squeeze/value");
                bind(a, "/user/hand/right/input/a/click");
                bind(b, "/user/hand/right/input/b/click");
                bind(x, "/user/hand/left/input/a/click");
                bind(y, "/user/hand/left/input/b/click");
            } else {
                bind(menu, "/user/hand/left/input/menu/click");
            }
            XrInteractionProfileSuggestedBinding suggest{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
            suggest.interactionProfile = xr.Path(profile);
            suggest.countSuggestedBindings = static_cast<std::uint32_t>(bindings.size());
            suggest.suggestedBindings = bindings.data();
            const auto result = xr.SuggestInteractionProfileBindings(xr.instance, &suggest);
            Log("Controller profile %s: %d\n", profile, result);
        }
        XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        attach.countActionSets = 1;
        attach.actionSets = &xr.actionSet;
        Check(xr.AttachSessionActionSets(xr.session, &attach), "xrAttachSessionActionSets");
        for (int hand = 0; hand < 2; ++hand) {
            XrActionSpaceCreateInfo space{XR_TYPE_ACTION_SPACE_CREATE_INFO};
            space.action = pose;
            space.subactionPath = hands[hand];
            space.poseInActionSpace.orientation.w = 1;
            Check(xr.CreateActionSpace(xr.session, &space, &handSpaces[hand]), "xrCreateActionSpace grip");
            space.action = aimPose;
            Check(xr.CreateActionSpace(xr.session, &space, &aimSpaces[hand]), "xrCreateActionSpace aim");
        }
    }
    ffvr::input::Sample Read(bool focused, bool tracking, XrTime time) {
        trackingMask = 0;
        trackedHands = {};
        ffvr::input::Sample sample{};
        sample.focused = focused;
        sample.sessionActive = focused;
        sample.trackingValid = tracking;
        if (!focused)
            return sample;
        XrActiveActionSet active{xr.actionSet, XR_NULL_PATH};
        XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
        sync.countActiveActionSets = 1;
        sync.activeActionSets = &active;
        if (xr.SyncActions(xr.session, &sync) != XR_SUCCESS)
            return {};
        bool handValid[2]{};
        for (int hand = 0; hand < 2; ++hand) {
            auto locate = [&](XrAction action, XrSpace space, ffvr::WirePose &output) -> std::uint32_t {
                XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
                get.action = action;
                get.subactionPath = hands[hand];
                XrActionStatePose active{XR_TYPE_ACTION_STATE_POSE};
                if (XR_FAILED(xr.GetActionStatePose(xr.session, &get, &active)) || !active.isActive)
                    return 0;
                XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
                if (XR_FAILED(xr.LocateSpace(space, xr.local, time, &location)))
                    return 0;
                output = Wire(location.pose);
                return PoseFlags(location.locationFlags);
            };
            auto &output = trackedHands[hand];
            output.gripFlags = locate(pose, handSpaces[hand], output.grip);
            output.aimFlags = locate(aimPose, aimSpaces[hand], output.aim);
            constexpr auto required = ffvr::kOrientationValid | ffvr::kPositionValid;
            handValid[hand] = (output.gripFlags & required) == required;
        }
        trackingMask = (handValid[0] ? 1u : 0u) | (handValid[1] ? 2u : 0u);
        sample.leftTracked = handValid[0];
        sample.rightTracked = handValid[1];
        sample.trackingValid = tracking && (handValid[0] || handValid[1]);
        auto get = [&](XrAction action, int hand) {
            XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
            info.action = action;
            info.subactionPath = hands[hand];
            return info;
        };
        auto scalar = [&](XrAction action, int hand) {
            auto info = get(action, hand);
            XrActionStateFloat state{XR_TYPE_ACTION_STATE_FLOAT};
            return handValid[hand] && XR_SUCCEEDED(xr.GetActionStateFloat(xr.session, &info, &state)) &&
                           state.isActive
                       ? state.currentState
                       : 0.0f;
        };
        auto boolean = [&](XrAction action, int hand) {
            auto info = get(action, hand);
            XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
            return handValid[hand] && XR_SUCCEEDED(xr.GetActionStateBoolean(xr.session, &info, &state)) &&
                   state.isActive && state.currentState;
        };
        auto vector = [&](XrAction action, int hand) {
            auto info = get(action, hand);
            XrActionStateVector2f state{XR_TYPE_ACTION_STATE_VECTOR2F};
            if (!handValid[hand] || XR_FAILED(xr.GetActionStateVector2f(xr.session, &info, &state)) ||
                !state.isActive)
                return XrVector2f{};
            return state.currentState;
        };
        const auto left = vector(move, 0), right = vector(turn, 1);
        sample.leftX = left.x;
        sample.leftY = left.y;
        sample.rightX = right.x;
        sample.rightY = right.y;
        sample.leftTrigger = scalar(trigger, 0);
        sample.rightTrigger = scalar(trigger, 1);
        sample.leftGrip = scalar(grip, 0);
        sample.rightGrip = scalar(grip, 1);
        trackedHands[0].trigger = sample.leftTrigger;
        trackedHands[1].trigger = sample.rightTrigger;
        trackedHands[0].squeeze = sample.leftGrip;
        trackedHands[1].squeeze = sample.rightGrip;
        using namespace ffvr::input;
        if (boolean(a, 1))
            sample.buttons |= A;
        if (boolean(b, 1))
            sample.buttons |= B;
        if (boolean(x, 0))
            sample.buttons |= X;
        if (boolean(y, 0))
            sample.buttons |= Y;
        if (boolean(click, 0))
            sample.buttons |= LeftThumb;
        if (boolean(click, 1))
            sample.buttons |= RightThumb;
        if (boolean(menu, 0))
            sample.buttons |= Menu;
        return sample;
    }
};
XrPosef PanelPose(const XrPosef &head) {
    const auto &q = head.orientation;
    lotd_camera::Quat level{0, 0, 0, 1};
    lotd_camera::HeadingReference({q.x, q.y, q.z, q.w}, level);
    const auto forward = lotd_camera::Rotate(level, {0, 0, -1});
    XrPosef pose{};
    pose.orientation = {level.x, level.y, level.z, level.w};
    pose.position = {head.position.x + 2.1f * forward.x, head.position.y, head.position.z + 2.1f * forward.z};
    return pose;
}
} // namespace

int wmain(int argc, wchar_t **argv) {
    wchar_t executable[32768]{};
    GetModuleFileNameW(nullptr, executable, 32768);
    std::wstring directory(executable);
    directory.resize(directory.find_last_of(L"\\/"));
    logFile = _wfopen((directory + L"\\LOTDVRHost.log").c_str(), L"w");
    const auto profile = ffvr::input::LoadProfile((directory + L"\\lotdvr.ini").c_str());
    const auto ini = directory + L"\\lotdvr.ini";
    const bool immersive = GetPrivateProfileIntW(L"VR", L"Stereo", 1, ini.c_str()) != 0;
    const bool handsEnabled = GetPrivateProfileIntW(L"VR", L"Hands", 1, ini.c_str()) != 0;
    const bool controllerAim = GetPrivateProfileIntW(L"Camera", L"ControllerAim", 1, ini.c_str()) != 0;
    DWORD gamePid = 0, smokeSeconds = 0;
    bool checkOnly = false, gameplay = profile.context == ffvr::input::Context::Gameplay,
         menuPointer = profile.settings.menuPointer;
    const wchar_t *capturePath = nullptr;
    const wchar_t *stereoPath = nullptr;
    float diagnosticYaw = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--check") == 0)
            checkOnly = true;
        else if (std::wcscmp(argv[i], L"--game-pid") == 0 && i + 1 < argc)
            gamePid = std::wcstoul(argv[++i], nullptr, 10);
        else if (std::wcscmp(argv[i], L"--capture-check") == 0 && i + 1 < argc)
            capturePath = argv[++i];
        else if (std::wcscmp(argv[i], L"--capture-stereo") == 0 && i + 1 < argc)
            stereoPath = argv[++i];
        else if (std::wcscmp(argv[i], L"--diagnostic-yaw") == 0 && i + 1 < argc) {
            diagnosticYaw = std::wcstof(argv[++i], nullptr);
            if (!std::isfinite(diagnosticYaw) || std::fabs(diagnosticYaw) > 120)
                return 2;
            diagnosticYaw *= 0.01745329252f;
        } else if (std::wcscmp(argv[i], L"--smoke-seconds") == 0 && i + 1 < argc) {
            wchar_t *end = nullptr;
            const unsigned long seconds = std::wcstoul(argv[++i], &end, 10);
            if (*end || seconds < 1 || seconds > 60) {
                Log("Smoke duration must be 1..60 seconds\n");
                return 2;
            }
            smokeSeconds = seconds;
        } else if (std::wcscmp(argv[i], L"--context") == 0 && i + 1 < argc) {
            const wchar_t *value = argv[++i];
            if (std::wcscmp(value, L"gameplay") == 0)
                gameplay = true;
            else if (std::wcscmp(value, L"menu") != 0) {
                Log("Invalid context\n");
                return 2;
            }
        } else if (std::wcscmp(argv[i], L"--menu-pointer") == 0)
            menuPointer = true;
        else {
            Log("Usage: LOTDVRHost --check | --game-pid N [--context menu|gameplay] "
                "[--menu-pointer] [--capture-check path.bmp] [--smoke-seconds N]\n");
            return 2;
        }
    }
    Log("Land of the Dead VR experiment. Menus use a mono panel; gameplay "
        "requests acknowledged alternating eye renders. Game simulation is not "
        "frozen between the two captures.\n");
    try {
        if (!checkOnly && !gamePid)
            throw std::runtime_error("--game-pid is required");
        Mapping mapping;
        Snapshot frame;
        if (!checkOnly) {
            for (int i = 0; i < 200 && !mapping.Open(gamePid); ++i)
                Sleep(50);
            if (!mapping.shared)
                throw std::runtime_error("Game capture mapping unavailable (10 second timeout)");
            Log("Capture mapping connected, game PID %lu\n", gamePid);
            if (capturePath) {
                InterlockedExchange(&mapping.shared->header.hostReady, 1);
                for (int i = 0; i < 200; ++i) {
                    mapping.Heartbeat();
                    if (mapping.Read(frame))
                        break;
                    Sleep(50);
                }
                if (!frame.id || !SaveBitmap(capturePath, frame))
                    throw std::runtime_error("Capture snapshot unavailable or BMP write failed");
                Log("Capture check: frame %llu, %ux%u BGRA8 saved\n",
                    static_cast<unsigned long long>(frame.id), frame.width, frame.height);
                return 0;
            }
        }
        std::wstring runtimeError;
        const auto runtime =
            lotd::runtime::Resolve(lotd::config::Text(ini.c_str(), L"VR", L"Backend", L"Auto"),
                                   lotd::config::Text(ini.c_str(), L"VR", L"RuntimeJson", L""), runtimeError);
        if (runtime.empty()) {
            Log("OpenXR runtime selection failed: %ls\n", runtimeError.c_str());
            return 1;
        }
        if (!SetEnvironmentVariableW(L"XR_RUNTIME_JSON", runtime.c_str()))
            throw std::runtime_error("Cannot select OpenXR runtime for this process");
        Log("Selected OpenXR runtime: %ls\n", runtime.c_str());
        XR xr;
        xr.Initialize(directory, checkOnly, ini.c_str());
        if (checkOnly) {
            Log("OpenXR runtime check succeeded; no session was created.\n");
            return 0;
        }
        Actions actions(xr);
        ffvr::input::Mapper mapper;
        ffvr::input::Win32Sink sink;
        TrackingWriter trackingWriter(gamePid);
        ffvr::hands::Renderer handsRenderer;
        if (handsEnabled && !handsRenderer.Initialize(xr.device))
            throw std::runtime_error("Tracked controller renderer initialization failed");
        ffvr::input::Settings settings = profile.settings;
        settings.menuPointer = menuPointer;
        ffvr::StereoRequests requests;
        requests.maxAgeMs =
            std::clamp(GetPrivateProfileIntW(L"VR", L"StereoMaxPairAgeMs", 150, ini.c_str()), 50u, 250u);
        requests.maxEyeDeltaMs =
            std::clamp(GetPrivateProfileIntW(L"VR", L"StereoMaxEyeDeltaMs", 100, ini.c_str()), 20u, 120u);
        std::array<Snapshot, 2> collecting{}, readyFrames{};
        std::array<ffvr::EyeView, 2> readyViews{};
        bool stereoReady = false;
        DWORD readyTick = 0, monoTick = 0;
        bool running = false, exit = false, panelRecenter = true, wasF8 = false, smokeExitRequested = false,
             wasPanel = false;
        XrSessionState state = XR_SESSION_STATE_UNKNOWN;
        XrPosef panel{};
        panel.orientation.w = 1;
        panel.position.z = -2.1f;
        XrTime referenceChangeAt = 0;
        std::uint32_t width = 0, height = 0, recenterId = 0;
        bool hasImage = false;
        float turnYaw = 0;
        lotd_camera::Quat gameplayHeading{};
        bool referenceHeadYawValid = false, levelRecenter = true, trackingRecenter = false;
        ffvr::WirePose gameplayReference{};
        std::uint64_t captured = 0, uploaded = 0, submitted = 0, trackedFrames = 0, waitedFrames = 0,
                      handFrames = 0;
        std::uint64_t stereoPairs = 0, projectionFrames = 0, rejectedEyes = 0, expiredPairs = 0,
                      gripFrames[2]{}, aimFrames[2]{};
        std::uint64_t handDrawEyes = 0;
        std::size_t handVerticesMax = 0;
        DWORD maxEyeDelta = 0, maxPairAge = 0, lastRuntimeReport = 0;
        const DWORD smokeStart = GetTickCount();
        if (smokeSeconds)
            Log("Timed runtime smoke: %lu seconds; controller input emission "
                "disabled.\n",
                smokeSeconds);
        InterlockedExchange(&mapping.shared->header.hostReady, 1);
        Log("Bridge ready: stereo=%s. F8 or hold both thumbsticks switches "
            "Menu/Gameplay. Initial context=%s\n",
            immersive ? "enabled" : "disabled", gameplay ? "gameplay" : "menu");
        struct GameHandle {
            HANDLE value = nullptr;
            ~GameHandle() {
                if (value)
                    CloseHandle(value);
            }
        } gameHandle{OpenProcess(SYNCHRONIZE, FALSE, gamePid)};
        const HANDLE game = gameHandle.value;
        if (!game)
            throw std::runtime_error("Game process is no longer available");
        lotd::LevelWatcher levelWatcher(gamePid);
        LONG lastNativeContext = 0;
        while (!exit) {
            if (game && WaitForSingleObject(game, 0) == WAIT_OBJECT_0)
                break;
            auto detected = levelWatcher.Poll(GetTickCount());
            if (levelWatcher.TravelObserved()) {
                levelRecenter = true;
                referenceHeadYawValid = false;
                requests.Cancel();
                stereoReady = false;
                collecting = {};
            }
            const auto nativeContext =
                InterlockedCompareExchange(&mapping.shared->header.nativeContext, 0, 0);
            const DWORD contextTick =
                DWORD(InterlockedCompareExchange(&mapping.shared->header.nativeContextTick, 0, 0));
            const bool nativeFresh = contextTick && DWORD(GetTickCount() - contextTick) < 1500;
            if (nativeFresh && (nativeContext == 1 || nativeContext == 2)) {
                detected =
                    nativeContext != lastNativeContext
                        ? (nativeContext == 1 ? lotd::LevelContext::Menu : lotd::LevelContext::Gameplay)
                        : lotd::LevelContext::Unknown;
                lastNativeContext = nativeContext;
            }
            if (detected != lotd::LevelContext::Unknown) {
                const bool inLevel = detected == lotd::LevelContext::Gameplay;
                if (gameplay != inLevel) {
                    gameplay = inLevel;
                    sink.Release();
                    mapper.Reset();
                    requests.Cancel();
                    stereoReady = false;
                    collecting = {};
                    Log("Input context=%s (automatic %s)\n", gameplay ? "gameplay" : "menu",
                        nativeFresh ? "native GUI state" : "travel/game class");
                }
            }
            if (smokeSeconds && GetTickCount() - smokeStart >= smokeSeconds * 1000) {
                if (!smokeExitRequested) {
                    smokeExitRequested = true;
                    if (running) {
                        const auto requested = xr.RequestExitSession(xr.session);
                        Log("Timed smoke xrRequestExitSession: %d\n", requested);
                        if (XR_FAILED(requested))
                            exit = true;
                    } else
                        exit = true;
                }
                if (GetTickCount() - smokeStart > smokeSeconds * 1000 + 3000) {
                    Log("Timed smoke exit event timeout\n");
                    exit = true;
                }
            }
            if (exit)
                break;
            mapping.Heartbeat();
            XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
            while (xr.PollEvent(xr.instance, &event) == XR_SUCCESS) {
                if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                    state = reinterpret_cast<XrEventDataSessionStateChanged *>(&event)->state;
                    Log("OpenXR session state %d\n", state);
                    if (state == XR_SESSION_STATE_READY) {
                        XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                        begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                        Check(xr.BeginSession(xr.session, &begin), "xrBeginSession");
                        running = true;
                        panelRecenter = trackingRecenter = true;
                    }
                    if (state == XR_SESSION_STATE_STOPPING) {
                        sink.Release();
                        Check(xr.EndSession(xr.session), "xrEndSession");
                        running = false;
                        if (smokeExitRequested)
                            exit = true;
                    }
                    if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING)
                        exit = true;
                } else if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING)
                    exit = true;
                else if (event.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
                    const auto *change =
                        reinterpret_cast<const XrEventDataReferenceSpaceChangePending *>(&event);
                    if (change->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL) {
                        referenceChangeAt = change->changeTime;
                        requests.Cancel();
                        stereoReady = false;
                    }
                }
                event = {XR_TYPE_EVENT_DATA_BUFFER};
            }
            if (exit)
                break;
            if (!running) {
                sink.Release();
                Sleep(20);
                continue;
            }
            XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
            XrFrameState timing{XR_TYPE_FRAME_STATE};
            Check(xr.WaitFrame(xr.session, &wait, &timing), "xrWaitFrame");
            ++waitedFrames;
            if (referenceChangeAt && timing.predictedDisplayTime >= referenceChangeAt) {
                referenceChangeAt = 0;
                panelRecenter = trackingRecenter = true;
            }
            XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
            Check(xr.BeginFrame(xr.session, &begin), "xrBeginFrame");
            XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};
            const bool located =
                XR_SUCCEEDED(xr.LocateSpace(xr.view, xr.local, timing.predictedDisplayTime, &head));
            const bool tracking = located && (head.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) &&
                                  (head.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT);
            std::array<ffvr::EyeView, 2> liveViews{};
            const bool viewsValid = xr.Views(timing.predictedDisplayTime, liveViews);
            if (viewsValid && diagnosticYaw != 0) {
                const float y = -std::sin(diagnosticYaw * .5f), w = std::cos(diagnosticYaw * .5f);
                for (auto &v : liveViews) {
                    auto &q = v.pose.orientation;
                    const float x = q[0], a = q[1], z = q[2], b = q[3];
                    q[0] = x * w - z * y;
                    q[1] = b * y + a * w;
                    q[2] = x * y + z * w;
                    q[3] = b * w - a * y;
                }
            }
            if (tracking)
                ++trackedFrames;
            const bool f6 = !smokeSeconds && ffvr::input::Win32Sink::Focused(gamePid) &&
                            (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
            if (f6 && !wasF8) {
                gameplay = !gameplay;
                sink.Release();
                mapper = ffvr::input::Mapper{};
                Log("Input context=%s (manual F8 selection)\n", gameplay ? "gameplay" : "menu");
            }
            wasF8 = f6;
            auto sample =
                actions.Read(state == XR_SESSION_STATE_FOCUSED, tracking, timing.predictedDisplayTime);
            const auto headWire = Wire(head.pose);
            const auto headOrientation = Orientation(headWire);
            constexpr lotd_camera::Quat localForward{0, 0, 0, 1};
            float headYaw = 0, aimYaw = 0;
            const auto aimOrientation = ffvr::kOrientationValid | ffvr::kOrientationTracked;
            if (controllerAim && tracking &&
                (actions.trackedHands[1].aimFlags & aimOrientation) == aimOrientation &&
                lotd_camera::RelativeViewYaw(localForward, headOrientation, headYaw) &&
                lotd_camera::RelativeViewYaw(localForward, Orientation(actions.trackedHands[1].aim),
                                             aimYaw)) {
                sample.movementYaw = headYaw - aimYaw;
                sample.movementYawValid = true;
            }
            for (unsigned i = 0; i < 2; ++i) {
                if ((actions.trackedHands[i].gripFlags & 3) == 3)
                    ++gripFrames[i];
                if ((actions.trackedHands[i].aimFlags & 3) == 3)
                    ++aimFrames[i];
            }
            if (actions.trackingMask)
                ++handFrames;
            const bool gameFocused = ffvr::input::Win32Sink::Focused(gamePid);
            const bool cameraFocused = state == XR_SESSION_STATE_FOCUSED && (gameFocused || smokeSeconds);
            sample.focused = sample.focused && gameFocused && profile.enabled && !smokeSeconds;
            const DWORD inputTick = GetTickCount();
            const bool videoActive =
                InterlockedCompareExchange(&mapping.shared->header.videoActive, 0, 0) != 0;
            const bool gameplayTracking =
                gameplay && !videoActive && tracking && viewsValid && !referenceChangeAt && cameraFocused;
            const auto centerGameplay = [&] {
                if (!lotd_camera::HeadingReference(headOrientation, gameplayHeading))
                    return false;
                gameplayReference = headWire;
                referenceHeadYawValid = true;
                ++recenterId;
                requests.Cancel();
                stereoReady = false;
                collecting = {};
                return true;
            };
            if ((levelRecenter || trackingRecenter) && gameplayTracking && centerGameplay()) {
                if (levelRecenter) {
                    turnYaw = 0;
                    Log("Level entry: aligned gameplay camera, hands and movement\n");
                }
                levelRecenter = trackingRecenter = false;
            }
            if (tracking && referenceHeadYawValid &&
                lotd_camera::RelativeViewYaw(gameplayHeading, headOrientation, headYaw)) {
                sample.movementYaw = headYaw + turnYaw;
                sample.movementYawValid = true;
            }
            auto desired = mapper.Update(sample, settings,
                                         videoActive ? ffvr::input::Context::Cinematic
                                         : gameplay  ? ffvr::input::Context::Gameplay
                                                     : ffvr::input::Context::Menu,
                                         inputTick);
            if (desired.toggleContext) {
                gameplay = !gameplay;
                sink.Release();
                mapper.Reset();
                desired = {};
                Log("Input context=%s (both-thumbstick chord)\n", gameplay ? "gameplay" : "menu");
            }
            if (desired.recenter) {
                panelRecenter = true;
                trackingRecenter = !gameplayTracking || !centerGameplay();
                const auto &bind = settings.bindings;
                for (auto key : {bind.forward, bind.backward, bind.left, bind.right})
                    desired.keys[key] = false;
                Log("Recenter requested (right stick press)\n");
            }
            if (panelRecenter && tracking) {
                panel = PanelPose(head.pose);
                panelRecenter = false;
            }
            turnYaw += desired.turnRadians;
            float menuU = 0, menuV = 0;
            const bool menuHit = !gameplay && settings.menuPointer && sample.focused && sample.rightTracked &&
                                 std::hypot(sample.rightX, sample.rightY) <= settings.deadzone &&
                                 lotd_menu::Hit(HandPose(actions.trackedHands[1].aim), HandPose(Wire(panel)),
                                                2.4f, width ? 2.4f * height / width : 1.35f, menuU, menuV);
            if (menuHit) {
                desired.mouseX = desired.mouseY = 0;
                if (desired.keys[VK_RETURN]) {
                    desired.keys[VK_RETURN] = false;
                    desired.leftMouse = true;
                }
            }
            sink.Apply(desired, gamePid);
            // Native camera integration owns turnRadians; no uncalibrated mouse
            // movement is injected here. Menu pointer is an explicit option.
            const bool fresh = mapping.Read(frame);
            if (fresh)
                ++captured;
            const bool stereoActive = immersive && gameplay && !videoActive && tracking && viewsValid &&
                                      !referenceChangeAt && state == XR_SESSION_STATE_FOCUSED &&
                                      (gameFocused || smokeSeconds);
            const bool stereoVisible =
                immersive && gameplay && !videoActive && tracking && viewsValid && !referenceChangeAt &&
                (state == XR_SESSION_STATE_FOCUSED || state == XR_SESSION_STATE_VISIBLE);
            if (!stereoActive || !referenceHeadYawValid)
                requests.Cancel();
            if (!stereoVisible)
                stereoReady = false;
            if (stereoActive && fresh) {
                const auto result = requests.Accept(frame.metadata, GetTickCount());
                if (result != ffvr::StereoRequests::Result::Rejected)
                    collecting[frame.metadata.eyeIndex] = frame;
                else if (frame.metadata.eyeIndex != ffvr::kEyeMono)
                    ++rejectedEyes;
                if (result == ffvr::StereoRequests::Result::PairCompleted) {
                    readyFrames = std::move(collecting);
                    readyViews = requests.views;
                    readyTick = requests.startTick;
                    stereoReady = true;
                    ++stereoPairs;
                    if (stereoPath && stereoPairs == 50) {
                        const std::wstring prefix(stereoPath);
                        bool left = SaveBitmap((prefix + L"-left.bmp").c_str(), readyFrames[0]);
                        bool right = SaveBitmap((prefix + L"-right.bmp").c_str(), readyFrames[1]);
                        Log("Stereo fixture saved: left=%d right=%d\n", left, right);
                    }
                    maxEyeDelta = std::max<DWORD>(maxEyeDelta, requests.lastEyeDeltaMs);
                    maxPairAge = std::max<DWORD>(maxPairAge, requests.lastPairAgeMs);
                    for (unsigned i = 0; i < 2; ++i)
                        xr.UploadEye(i, readyFrames[i]);
                    uploaded += 2;
                }
            }
            if (stereoActive && referenceHeadYawValid && (!requests.active || requests.Expired(inputTick))) {
                if (requests.Expired(inputTick))
                    ++expiredPairs;
                requests.Begin(liveViews, timing.predictedDisplayTime, waitedFrames, inputTick, turnYaw,
                               &actions.trackedHands, &headWire);
            }
            ffvr::TrackingPose packet{};
            packet.tick = inputTick;
            packet.recenterId = recenterId;
            packet.reference = gameplayReference;
            packet.turnYaw = turnYaw;
            packet.hostPid = GetCurrentProcessId();
            packet.reserved = desired.weaponWheel;
            packet.menuPointerValid = menuHit ? 1 : 0;
            packet.menuPointerX = menuU;
            packet.menuPointerY = menuV;
            packet.flags = located ? PoseFlags(head.locationFlags) : 0;
            if (referenceHeadYawValid)
                packet.flags |= ffvr::kReferenceValid;
            if (cameraFocused)
                packet.flags |= ffvr::kSessionFocused;
            if (gameplay)
                packet.flags |= ffvr::kGameplay;
            std::copy_n(headWire.orientation, 4, packet.orientation);
            std::copy_n(headWire.position, 3, packet.position);
            std::copy(actions.trackedHands.begin(), actions.trackedHands.end(), packet.hands);
            packet.predictedDisplayTime = timing.predictedDisplayTime;
            packet.sampleId = waitedFrames;
            if (stereoActive && requests.active) {
                std::copy_n(requests.head.orientation, 4, packet.orientation);
                std::copy_n(requests.head.position, 3, packet.position);
                std::copy(requests.hands.begin(), requests.hands.end(), packet.hands);
                packet.predictedDisplayTime = requests.predictedTime;
                packet.sampleId = requests.sampleId;
                std::copy(requests.views.begin(), requests.views.end(), packet.eyes);
                packet.renderPredictedDisplayTime = requests.predictedTime;
                packet.renderSampleId = requests.sampleId;
                packet.pairId = requests.pairId;
                packet.requestId = requests.requestId;
                packet.requestedEye = requests.eye;
                packet.requestTick = requests.requestTick;
                packet.renderFlags = ffvr::kRenderStereo | ffvr::kRenderRequestValid;
                packet.renderWidth = requests.width;
                packet.renderHeight = requests.height;
                packet.renderTurnYaw = requests.turnYaw;
            }
            trackingWriter.Write(packet);
            if (fresh && frame.metadata.eyeIndex == ffvr::kEyeMono && timing.shouldRender &&
                (videoActive || !immersive || !gameplay)) {
                std::uint32_t index = 0;
                XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
                Check(xr.AcquireSwapchainImage(xr.swapchain, &acquire, &index), "xrAcquireSwapchainImage");
                XrSwapchainImageWaitInfo imageWait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                imageWait.timeout = XR_INFINITE_DURATION;
                Check(xr.WaitSwapchainImage(xr.swapchain, &imageWait), "xrWaitSwapchainImage");
                if (xr.format == DXGI_FORMAT_R8G8B8A8_UNORM || xr.format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)
                    for (std::size_t i = 0; i < frame.pixels.size(); i += 4)
                        std::swap(frame.pixels[i], frame.pixels[i + 2]);
                D3D11_BOX box{0, 0, 0, frame.width, frame.height, 1};
                xr.context->UpdateSubresource(xr.images[index].texture, 0, &box, frame.pixels.data(),
                                              frame.stride, 0);
                xr.context->Flush();
                XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                Check(xr.ReleaseSwapchainImage(xr.swapchain, &release), "xrReleaseSwapchainImage");
                width = frame.width;
                height = frame.height;
                hasImage = true;
                monoTick = frame.metadata.frameTick;
                ++uploaded;
            }
            XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
            quad.space = xr.local;
            quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            quad.subImage.swapchain = xr.swapchain;
            quad.subImage.imageRect.extent = {static_cast<std::int32_t>(width),
                                              static_cast<std::int32_t>(height)};
            quad.pose = panel;
            quad.size = {2.4f, width ? 2.4f * height / width : 1.35f};
            std::array<XrCompositionLayerProjectionView, 2> projectionViews{
                {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}, {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}}};
            XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
            projection.space = xr.local;
            projection.viewCount = 2;
            projection.views = projectionViews.data();
            // Short native animation/render stalls keep the last projection in
            // its original XR poses (runtime reprojection), never a flat window.
            static bool stalled = false;
            static std::uint64_t reusedFrames = 0;
            bool stallNow = stereoVisible && stereoReady && DWORD(inputTick - readyTick) > 200;
            if (stallNow != stalled) {
                stalled = stallNow;
                Log("Stereo stall: retained=%d ageMs=%lu pairs=%llu "
                    "reusedFrames=%llu\n",
                    int(stalled), DWORD(inputTick - readyTick), static_cast<unsigned long long>(stereoPairs),
                    static_cast<unsigned long long>(reusedFrames));
            }
            const bool projectionReady =
                lotd_media::ProjectionFresh(stereoVisible, stereoReady, DWORD(inputTick - readyTick));
            if (DWORD(inputTick - lastRuntimeReport) >= 2000) {
                lastRuntimeReport = inputTick;
                Log("Runtime context=%s nativeContext=%ld nativeAgeMs=%lu gameFocus=%d "
                    "xrState=%d hmd=%d hands=%u menuPointer=%d stereoActive=%d "
                    "projection=%d pairs=%llu turnYaw=%.3f inputError=%lu video=%d "
                    "monoAgeMs=%lu\n",
                    gameplay ? "gameplay" : "menu", nativeContext, DWORD(inputTick - contextTick),
                    int(gameFocused), int(state), int(tracking), actions.trackingMask, int(menuHit),
                    int(stereoActive), int(projectionReady), static_cast<unsigned long long>(stereoPairs),
                    double(turnYaw), sink.LastError(), int(videoActive), DWORD(inputTick - monoTick));
            }
            const auto presentation = lotd_media::Choose(
                projectionReady, hasImage, DWORD(inputTick - monoTick), videoActive, immersive && gameplay);
            const bool usePanel = presentation == lotd_media::Presentation::Panel;
            if (usePanel && !wasPanel && tracking) {
                panel = PanelPose(head.pose);
                quad.pose = panel;
                Log("Mono panel fallback: video=%d context=%s frameAgeMs=%lu\n", int(videoActive),
                    gameplay ? "gameplay" : "menu", DWORD(inputTick - frame.metadata.frameTick));
            }
            wasPanel = usePanel;
            static std::uint64_t displayedStereoPair = 0;
            if (timing.shouldRender && presentation == lotd_media::Presentation::Stereo) {
                const auto readyPair = readyFrames[0].metadata.pairId;
                const bool copyEyes = lotd_media::CopyEyes(readyPair, displayedStereoPair, handsEnabled);
                if (!copyEyes)
                    ++reusedFrames;
                const auto models = HandModels(actions.trackedHands, inputTick);
                for (unsigned i = 0; i < 2; ++i) {
                    auto &view = projectionViews[i];
                    const auto &source = readyViews[i];
                    const auto size = xr.eyeSize[i];
                    if (copyEyes) {
                        const auto index = xr.AcquireEye(i, size.width, size.height);
                        D3D11_VIEWPORT viewport{
                            0, 0, static_cast<float>(size.width), static_cast<float>(size.height), 0, 1};
                        if (handsEnabled &&
                            !handsRenderer.Render(xr.context, xr.eyes[i].targets[index], viewport,
                                                  HandEye(source), models, inputTick,
                                                  state == XR_SESSION_STATE_FOCUSED))
                            throw std::runtime_error("Tracked controller draw failed");
                        if (handsEnabled && handsRenderer.LastVertexCount()) {
                            ++handDrawEyes;
                            handVerticesMax = std::max(handVerticesMax, handsRenderer.LastVertexCount());
                        }
                        xr.ReleaseEye(i);
                    }
                    view.pose = Pose(source.pose);
                    view.fov = {source.fov[0], source.fov[1], source.fov[2], source.fov[3]};
                    view.subImage.swapchain = xr.eyes[i].chain;
                    view.subImage.imageRect.extent = {static_cast<std::int32_t>(size.width),
                                                      static_cast<std::int32_t>(size.height)};
                }
                if (copyEyes)
                    displayedStereoPair = readyPair;
            }
            const XrCompositionLayerBaseHeader *layer = nullptr;
            if (presentation == lotd_media::Presentation::Stereo)
                layer = reinterpret_cast<const XrCompositionLayerBaseHeader *>(&projection);
            else if (usePanel)
                layer = reinterpret_cast<const XrCompositionLayerBaseHeader *>(&quad);
            XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
            end.displayTime = timing.predictedDisplayTime;
            end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
            if (timing.shouldRender && layer) {
                end.layerCount = 1;
                end.layers = &layer;
            }
            Check(xr.EndFrame(xr.session, &end), "xrEndFrame");
            if (end.layerCount)
                ++submitted;
            if (end.layerCount && projectionReady)
                ++projectionFrames;
        }
        sink.Release();
        Log("Session stats: waited=%llu captured=%llu uploaded=%llu submitted=%llu "
            "hmdTrackingValid=%llu controllerTracked=%llu\n",
            static_cast<unsigned long long>(waitedFrames), static_cast<unsigned long long>(captured),
            static_cast<unsigned long long>(uploaded), static_cast<unsigned long long>(submitted),
            static_cast<unsigned long long>(trackedFrames), static_cast<unsigned long long>(handFrames));
        Log("Stereo stats: pairs=%llu projectionFrames=%llu rejectedEyes=%llu "
            "expiredPairs=%llu eyeDeltaMaxMs=%lu pairAgeMaxMs=%lu gripValidL=%llu "
            "gripValidR=%llu aimValidL=%llu aimValidR=%llu\n",
            static_cast<unsigned long long>(stereoPairs), static_cast<unsigned long long>(projectionFrames),
            static_cast<unsigned long long>(rejectedEyes), static_cast<unsigned long long>(expiredPairs),
            maxEyeDelta, maxPairAge, static_cast<unsigned long long>(gripFrames[0]),
            static_cast<unsigned long long>(gripFrames[1]), static_cast<unsigned long long>(aimFrames[0]),
            static_cast<unsigned long long>(aimFrames[1]));
        Log("Hands stats: renderedEyeViews=%llu maxVertices=%zu; controller-driven "
            "proxies, no native game depth occlusion.\n",
            static_cast<unsigned long long>(handDrawEyes), handVerticesMax);
        Log("Host stopped.\n");
        if (smokeSeconds && (!uploaded || !submitted)) {
            Log("Timed smoke did not submit a captured panel.\n");
            return 3;
        }
    } catch (const std::exception &error) {
        Log("Host error: %s\n", error.what());
        return 1;
    }
    if (logFile) {
        std::fclose(logFile);
        logFile = nullptr;
    }
    return 0;
}
