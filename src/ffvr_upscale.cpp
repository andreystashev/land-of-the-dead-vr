#include "ffvr_upscale.hpp"
#include <d3dcompiler.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <utility>
namespace ffvr::upscale {
namespace {
template <class T> void Release(T *&p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}
struct Constants {
    std::uint32_t c[4][4]{};
    float sizes[4]{};
};
static_assert(sizeof(Constants) == 80);
std::uint32_t Bits(float v) {
    std::uint32_t u;
    std::memcpy(&u, &v, 4);
    return u;
}
} // namespace
Renderer::~Renderer() {
    Release(inputView_);
    Release(temporaryView_);
    Release(temporaryTarget_);
    Release(input_);
    Release(temporary_);
    Release(vs_);
    Release(linear_);
    Release(easu_);
    Release(rcas_);
    Release(constants_);
    Release(sampler_);
    Release(raster_);
    Release(device_);
}
bool Renderer::Initialize(ID3D11Device *device, const std::wstring &shaderPath) {
    if (!device || device_)
        return false;
    device_ = device;
    device_->AddRef();
    HMODULE compiler = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!compiler) {
        error_ = "d3dcompiler_47.dll unavailable";
        return false;
    }
    auto compile =
        reinterpret_cast<decltype(&D3DCompileFromFile)>(GetProcAddress(compiler, "D3DCompileFromFile"));
    if (!compile) {
        FreeLibrary(compiler);
        return false;
    }
    auto make = [&](const char *entry, const char *target, const char *define, ID3DBlob **code) {
        D3D_SHADER_MACRO macros[] = {{define, "1"}, {nullptr, nullptr}};
        ID3DBlob *messages = nullptr;
        HRESULT hr = compile(shaderPath.c_str(), define ? macros : nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
                             entry, target, D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                             code, &messages);
        if (FAILED(hr) && messages)
            error_.assign(static_cast<const char *>(messages->GetBufferPointer()), messages->GetBufferSize());
        Release(messages);
        return hr;
    };
    ID3DBlob *code = nullptr;
    HRESULT hr = make("VS", "vs_5_0", nullptr, &code);
    if (SUCCEEDED(hr))
        hr = device_->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vs_);
    Release(code);
    for (auto item : {std::pair<const char *, ID3D11PixelShader **>{nullptr, &linear_},
                      {"EASU", &easu_},
                      {"RCAS", &rcas_}}) {
        if (FAILED(hr))
            break;
        hr = make("PS", "ps_5_0", item.first, &code);
        if (SUCCEEDED(hr))
            hr = device_->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr,
                                            item.second);
        Release(code);
    }
    FreeLibrary(compiler);
    if (FAILED(hr))
        return false;
    D3D11_BUFFER_DESC b{};
    b.ByteWidth = sizeof(Constants);
    b.Usage = D3D11_USAGE_DEFAULT;
    b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    hr = device_->CreateBuffer(&b, nullptr, &constants_);
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    if (SUCCEEDED(hr))
        hr = device_->CreateSamplerState(&sampler, &sampler_);
    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    if (SUCCEEDED(hr))
        hr = device_->CreateRasterizerState(&raster, &raster_);
    return SUCCEEDED(hr);
}
bool Renderer::Targets(unsigned w, unsigned h, unsigned ow, unsigned oh, bool fsr) {
    if (w == inputW_ && h == inputH_ && ow == outW_ && oh == outH_ && (!fsr || temporary_))
        return true;
    Release(inputView_);
    Release(temporaryView_);
    Release(temporaryTarget_);
    Release(input_);
    Release(temporary_);
    inputW_ = inputH_ = outW_ = outH_ = 0;
    D3D11_TEXTURE2D_DESC t{};
    t.Width = w;
    t.Height = h;
    t.MipLevels = t.ArraySize = 1;
    t.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    t.SampleDesc.Count = 1;
    t.Usage = D3D11_USAGE_DEFAULT;
    t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    HRESULT hr = device_->CreateTexture2D(&t, nullptr, &input_);
    if (SUCCEEDED(hr))
        hr = device_->CreateShaderResourceView(input_, nullptr, &inputView_);
    if (fsr) {
        t.Width = ow;
        t.Height = oh;
        t.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        t.BindFlags |= D3D11_BIND_RENDER_TARGET;
        if (SUCCEEDED(hr))
            hr = device_->CreateTexture2D(&t, nullptr, &temporary_);
        if (SUCCEEDED(hr))
            hr = device_->CreateShaderResourceView(temporary_, nullptr, &temporaryView_);
        if (SUCCEEDED(hr))
            hr = device_->CreateRenderTargetView(temporary_, nullptr, &temporaryTarget_);
    }
    if (FAILED(hr))
        return false;
    inputW_ = w;
    inputH_ = h;
    outW_ = ow;
    outH_ = oh;
    return true;
}
bool Renderer::Render(ID3D11DeviceContext *context, const void *bgra, unsigned w, unsigned h, unsigned stride,
                      ID3D11RenderTargetView *output, unsigned ow, unsigned oh, bool fsr, float sharpness) {
    if (!context || !bgra || !output || !w || !h || w > 1920 || h > 1920 || stride < w * 4 || !ow || !oh ||
        ow > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || oh > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || !vs_ ||
        !Targets(w, h, ow, oh, fsr))
        return false;
    context->UpdateSubresource(input_, 0, nullptr, bgra, stride, 0);
    Constants data{};
    data.sizes[0] = float(w);
    data.sizes[1] = float(h);
    data.sizes[2] = float(ow);
    data.sizes[3] = float(oh);
    auto set = [&](int n, float a, float b, float c, float d) {
        data.c[n][0] = Bits(a);
        data.c[n][1] = Bits(b);
        data.c[n][2] = Bits(c);
        data.c[n][3] = Bits(d);
    };
    set(0, float(w) / ow, float(h) / oh, .5f * w / ow - .5f, .5f * h / oh - .5f);
    set(1, 1.f / w, 1.f / h, 1.f / w, -1.f / h);
    set(2, -1.f / w, 2.f / h, 1.f / w, 2.f / h);
    set(3, 0, 4.f / h, 0, 0);
    D3D11_VIEWPORT viewport{0, 0, float(ow), float(oh), 0, 1};
    context->RSSetViewports(1, &viewport);
    context->RSSetState(raster_);
    context->OMSetBlendState(nullptr, nullptr, ~0u);
    context->OMSetDepthStencilState(nullptr, 0);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vs_, nullptr, 0);
    context->GSSetShader(nullptr, nullptr, 0);
    context->PSSetSamplers(0, 1, &sampler_);
    context->PSSetConstantBuffers(0, 1, &constants_);
    auto draw = [&](ID3D11PixelShader *shader, ID3D11ShaderResourceView *source,
                    ID3D11RenderTargetView *target) {
        context->UpdateSubresource(constants_, 0, nullptr, &data, 0, 0);
        context->OMSetRenderTargets(1, &target, nullptr);
        context->PSSetShader(shader, nullptr, 0);
        context->PSSetShaderResources(0, 1, &source);
        context->Draw(3, 0);
        ID3D11ShaderResourceView *empty = nullptr;
        context->PSSetShaderResources(0, 1, &empty);
        context->OMSetRenderTargets(0, nullptr, nullptr);
    };
    if (fsr) {
        draw(ow >= w && oh >= h ? easu_ : linear_, inputView_, temporaryTarget_);
        std::memset(data.c, 0, sizeof(data.c));
        float s = std::clamp(sharpness, 0.f, 1.f);
        data.c[0][0] = Bits(s > 0 ? std::exp2(-2.f * (1.f - s)) : 0.f);
        draw(rcas_, temporaryView_, output);
    } else
        draw(linear_, inputView_, output);
    return true;
}
} // namespace ffvr::upscale
