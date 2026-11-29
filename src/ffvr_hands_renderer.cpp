#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "ffvr_hands_renderer.hpp"
#include <d3dcompiler.h>
#include <cstring>

namespace ffvr::hands {
namespace {
constexpr UINT kVertices = 4096;
template <class T> void Release(T *&pointer) {
    if (pointer) {
        pointer->Release();
        pointer = nullptr;
    }
}
constexpr char shader[] = R"(
struct V { float4 position : SV_POSITION; float4 color : COLOR0; };
V VS(float4 position : POSITION, float4 color : COLOR0) {
    V o; o.position=position; o.color=color; return o;
}
float4 PS(V input) : SV_TARGET { return input.color; }
)";
} // namespace
Renderer::~Renderer() { Reset(); }
void Renderer::Reset() {
    Release(depthView_);
    Release(depthTexture_);
    Release(depthState_);
    Release(blend_);
    Release(raster_);
    Release(buffer_);
    Release(layout_);
    Release(pixel_);
    Release(vertex_);
    Release(device_);
    width_ = height_ = samples_ = 0;
    vertices_ = 0;
}
bool Renderer::Initialize(ID3D11Device *device) {
    Reset();
    result_ = E_INVALIDARG;
    if (!device)
        return false;
    device_ = device;
    device_->AddRef();
    HMODULE compiler = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!compiler) {
        result_ = HRESULT_FROM_WIN32(GetLastError());
        Reset();
        return false;
    }
    const auto compile = reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(compiler, "D3DCompile"));
    if (!compile) {
        result_ = HRESULT_FROM_WIN32(GetLastError());
        FreeLibrary(compiler);
        Reset();
        return false;
    }
    ID3DBlob *vertexCode = nullptr;
    ID3DBlob *pixelCode = nullptr;
    ID3DBlob *messages = nullptr;
    result_ =
        compile(shader, sizeof(shader) - 1, "ffvr_tracked_controller", nullptr, nullptr, "VS", "vs_4_0",
                D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vertexCode, &messages);
    Release(messages);
    if (SUCCEEDED(result_))
        result_ =
            compile(shader, sizeof(shader) - 1, "ffvr_tracked_controller", nullptr, nullptr, "PS", "ps_4_0",
                    D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pixelCode, &messages);
    Release(messages);
    if (SUCCEEDED(result_))
        result_ = device_->CreateVertexShader(vertexCode->GetBufferPointer(), vertexCode->GetBufferSize(),
                                              nullptr, &vertex_);
    if (SUCCEEDED(result_))
        result_ = device_->CreatePixelShader(pixelCode->GetBufferPointer(), pixelCode->GetBufferSize(),
                                             nullptr, &pixel_);
    const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    if (SUCCEEDED(result_))
        result_ = device_->CreateInputLayout(elements, 2, vertexCode->GetBufferPointer(),
                                             vertexCode->GetBufferSize(), &layout_);
    Release(vertexCode);
    Release(pixelCode);
    FreeLibrary(compiler);
    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = kVertices * sizeof(Vertex);
    buffer.Usage = D3D11_USAGE_DYNAMIC;
    buffer.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    buffer.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (SUCCEEDED(result_))
        result_ = device_->CreateBuffer(&buffer, nullptr, &buffer_);
    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    raster.MultisampleEnable = TRUE;
    if (SUCCEEDED(result_))
        result_ = device_->CreateRasterizerState(&raster, &raster_);
    D3D11_BLEND_DESC blend{};
    auto &target = blend.RenderTarget[0];
    target.BlendEnable = TRUE;
    target.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    target.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOp = D3D11_BLEND_OP_ADD;
    target.SrcBlendAlpha = D3D11_BLEND_ONE;
    target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (SUCCEEDED(result_))
        result_ = device_->CreateBlendState(&blend, &blend_);
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthEnable = TRUE;
    depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    depth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    if (SUCCEEDED(result_))
        result_ = device_->CreateDepthStencilState(&depth, &depthState_);
    if (FAILED(result_)) {
        Reset();
        return false;
    }
    return true;
}
bool Renderer::Depth(ID3D11RenderTargetView *target) {
    ID3D11Resource *resource = nullptr;
    target->GetResource(&resource);
    ID3D11Texture2D *texture = nullptr;
    result_ = resource->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void **>(&texture));
    resource->Release();
    if (FAILED(result_))
        return false;
    D3D11_TEXTURE2D_DESC targetDesc{};
    texture->GetDesc(&targetDesc);
    texture->Release();
    if (depthView_ && width_ == targetDesc.Width && height_ == targetDesc.Height &&
        samples_ == targetDesc.SampleDesc.Count)
        return true;
    Release(depthView_);
    Release(depthTexture_);
    width_ = height_ = samples_ = 0;
    D3D11_TEXTURE2D_DESC depth{};
    depth.Width = targetDesc.Width;
    depth.Height = targetDesc.Height;
    depth.MipLevels = 1;
    depth.ArraySize = 1;
    depth.Format = DXGI_FORMAT_D32_FLOAT;
    depth.SampleDesc = targetDesc.SampleDesc;
    depth.Usage = D3D11_USAGE_DEFAULT;
    depth.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    result_ = device_->CreateTexture2D(&depth, nullptr, &depthTexture_);
    if (SUCCEEDED(result_))
        result_ = device_->CreateDepthStencilView(depthTexture_, nullptr, &depthView_);
    if (FAILED(result_)) {
        Release(depthTexture_);
        return false;
    }
    width_ = targetDesc.Width;
    height_ = targetDesc.Height;
    samples_ = targetDesc.SampleDesc.Count;
    return true;
}
bool Renderer::Render(ID3D11DeviceContext *context, ID3D11RenderTargetView *target,
                      const D3D11_VIEWPORT &viewport, const Eye &eye, const std::array<Controller, 2> &hands,
                      std::uint32_t now, bool focused) {
    vertices_ = 0;
    if (!device_ || !context || !target || !std::isfinite(viewport.Width) ||
        !std::isfinite(viewport.Height) || viewport.Width <= 0 || viewport.Height <= 0) {
        result_ = E_INVALIDARG;
        return false;
    }
    const auto mesh = BuildMesh(eye, hands, now, focused);
    vertices_ = mesh.size();
    if (mesh.empty()) {
        result_ = S_OK;
        return true;
    }
    if (mesh.size() > kVertices) {
        result_ = HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
        return false;
    }
    if (!Depth(target))
        return false;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    result_ = context->Map(buffer_, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(result_))
        return false;
    std::memcpy(mapped.pData, mesh.data(), mesh.size() * sizeof(Vertex));
    context->Unmap(buffer_, 0);
    const UINT stride = sizeof(Vertex), offset = 0;
    context->IASetVertexBuffers(0, 1, &buffer_, &stride, &offset);
    context->IASetInputLayout(layout_);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vertex_, nullptr, 0);
    context->PSSetShader(pixel_, nullptr, 0);
    context->GSSetShader(nullptr, nullptr, 0);
    context->HSSetShader(nullptr, nullptr, 0);
    context->DSSetShader(nullptr, nullptr, 0);
    context->RSSetState(raster_);
    context->RSSetViewports(1, &viewport);
    const float factors[4] = {0, 0, 0, 0};
    context->OMSetBlendState(blend_, factors, 0xffffffff);
    context->OMSetDepthStencilState(depthState_, 0);
    context->OMSetRenderTargets(1, &target, depthView_);
    context->ClearDepthStencilView(depthView_, D3D11_CLEAR_DEPTH, 1.f, 0);
    context->Draw(static_cast<UINT>(mesh.size()), 0);
    // Release the acquired XR texture from the context before xrReleaseSwapchainImage.
    context->OMSetRenderTargets(0, nullptr, nullptr);
    result_ = S_OK;
    return true;
}
} // namespace ffvr::hands
