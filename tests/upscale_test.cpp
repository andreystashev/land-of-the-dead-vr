#include "../src/ffvr_upscale.hpp"
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <chrono>
template <class T> void Release(T *&p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}
void Check(bool ok, const char *text) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", text);
        std::exit(1);
    }
}
int wmain(int argc, wchar_t **argv) {
    Check(argc == 2, "shader file argument");
    ID3D11Device *device = nullptr;
    ID3D11DeviceContext *context = nullptr;
    D3D_FEATURE_LEVEL level{}, levels[] = {D3D_FEATURE_LEVEL_11_0};
    HRESULT hr =
        D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                          levels, 1, D3D11_SDK_VERSION, &device, &level, &context);
    bool hardware = SUCCEEDED(hr);
    if (FAILED(hr))
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                               levels, 1, D3D11_SDK_VERSION, &device, &level, &context);
    Check(SUCCEEDED(hr), "D3D11 test device");
    ffvr::upscale::Renderer renderer;
    bool ready = renderer.Initialize(device, argv[1]);
    if (!ready)
        std::fprintf(stderr, "%s\n", renderer.Error().c_str());
    Check(ready, "compile original AMD EASU and RCAS shaders");
    auto render = [&](unsigned w, unsigned h, unsigned ow, unsigned oh, bool fsr, bool pattern,
                      DXGI_FORMAT format) {
        std::vector<unsigned char> input(size_t(w) * h * 4);
        for (unsigned y = 0; y < h; ++y)
            for (unsigned x = 0; x < w; ++x) {
                auto *p = &input[(size_t(y) * w + x) * 4];
                if (pattern) {
                    p[0] = p[1] = p[2] = ((x + y) % 7 < 3) ? 0 : 255;
                } else {
                    p[0] = 13;
                    p[1] = 92;
                    p[2] = 173;
                }
                p[3] = 0;
            }
        D3D11_TEXTURE2D_DESC d{};
        d.Width = ow;
        d.Height = oh;
        d.MipLevels = d.ArraySize = 1;
        d.Format = format;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        ID3D11Texture2D *target = nullptr;
        ID3D11RenderTargetView *view = nullptr;
        Check(SUCCEEDED(device->CreateTexture2D(&d, nullptr, &target)), "output texture");
        Check(SUCCEEDED(device->CreateRenderTargetView(target, nullptr, &view)), "output view");
        Check(renderer.Render(context, input.data(), w, h, w * 4, view, ow, oh, fsr, .35f),
              "GPU upscale pass");
        if (format == DXGI_FORMAT_B8G8R8A8_UNORM) {
            auto srgbDesc = d;
            srgbDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
            srgbDesc.BindFlags = 0;
            ID3D11Texture2D *srgb = nullptr;
            Check(SUCCEEDED(device->CreateTexture2D(&srgbDesc, nullptr, &srgb)), "SRGB compositor target");
            context->CopyResource(srgb, target);
            context->CopyResource(target, srgb);
            Release(srgb);
        }
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        d.Usage = D3D11_USAGE_STAGING;
        ID3D11Texture2D *staging = nullptr;
        Check(SUCCEEDED(device->CreateTexture2D(&d, nullptr, &staging)), "readback texture");
        context->CopyResource(staging, target);
        D3D11_MAPPED_SUBRESOURCE pixels{};
        Check(SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &pixels)), "readback");
        unsigned filtered = 0;
        for (unsigned y = 0; y < oh; ++y)
            for (unsigned x = 0; x < ow; ++x) {
                auto *p = static_cast<unsigned char *>(pixels.pData) + size_t(y) * pixels.RowPitch + x * 4;
                Check(p[3] == 255, "opaque output including borders");
                if (pattern) {
                    if (!fsr && ow == w && oh == h) {
                        int expected = ((x + y) % 7 < 3) ? 0 : 255;
                        Check(p[0] == expected && p[1] == expected && p[2] == expected,
                              "Original mode preserves source pixels exactly");
                    } else if (p[0] > 3 && p[0] < 252)
                        ++filtered;
                } else {
                    bool rgba = format == DXGI_FORMAT_R8G8B8A8_UNORM;
                    Check(std::abs(int(p[0]) - (rgba ? 173 : 13)) <= 1 && std::abs(int(p[1]) - 92) <= 1 &&
                              std::abs(int(p[2]) - (rgba ? 13 : 173)) <= 1,
                          "flat color/channel order preserved");
                }
            }
        if (pattern && (fsr || ow != w || oh != h))
            Check(filtered > ow, "edge reconstruction produces filtered diagonal pixels");
        context->Unmap(staging, 0);
        Release(staging);
        Release(view);
        Release(target);
    };
    render(53, 47, 53, 47, false, true, DXGI_FORMAT_B8G8R8A8_UNORM);
    render(32, 24, 97, 83, true, false, DXGI_FORMAT_B8G8R8A8_UNORM);
    render(320, 240, 320, 240, false, false, DXGI_FORMAT_B8G8R8A8_UNORM);
    render(1600, 1200, 1056, 1152, true, false, DXGI_FORMAT_B8G8R8A8_UNORM);
    render(320, 240, 3072, 3328, true, false, DXGI_FORMAT_B8G8R8A8_UNORM);
    render(31, 23, 97, 83, true, true, DXGI_FORMAT_B8G8R8A8_UNORM);
    render(31, 23, 97, 83, false, true, DXGI_FORMAT_B8G8R8A8_UNORM);
    render(64, 48, 64, 48, true, false, DXGI_FORMAT_R8G8B8A8_UNORM);
    auto start = std::chrono::steady_clock::now();
    render(1600, 1200, 1920, 1920, true, false, DXGI_FORMAT_B8G8R8A8_UNORM);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)
                  .count();
    std::printf("FSR 1 GPU tests passed: %s, Original 1:1 exact; output above 2560 (3072x3328); native "
                "1600x1200 -> 1920x1920, large test with CPU readback=%lld ms\n",
                hardware ? "hardware" : "WARP", static_cast<long long>(ms));
    context->ClearState();
    context->Flush();
    Release(context);
    Release(device);
    return 0;
}
