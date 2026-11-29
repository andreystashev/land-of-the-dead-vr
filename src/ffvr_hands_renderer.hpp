#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <array>
#include "ffvr_hands_math.hpp"

namespace ffvr::hands {
// Owns its D3D state. Call after the game eye-image draw, before releasing the
// XR eye swapchain. Does not clear the game color target. The proxy has its own
// depth buffer, so it cannot be occluded by the game's world without depth IPC.
class Renderer {
  public:
    Renderer() = default;
    ~Renderer();
    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;
    bool Initialize(ID3D11Device *device);
    bool Render(ID3D11DeviceContext *context, ID3D11RenderTargetView *target, const D3D11_VIEWPORT &viewport,
                const Eye &eye, const std::array<Controller, 2> &hands, std::uint32_t now, bool focused);
    HRESULT LastResult() const { return result_; }
    std::size_t LastVertexCount() const { return vertices_; }

  private:
    bool Depth(ID3D11RenderTargetView *target);
    void Reset();
    ID3D11Device *device_ = nullptr;
    ID3D11VertexShader *vertex_ = nullptr;
    ID3D11PixelShader *pixel_ = nullptr;
    ID3D11InputLayout *layout_ = nullptr;
    ID3D11Buffer *buffer_ = nullptr;
    ID3D11RasterizerState *raster_ = nullptr;
    ID3D11BlendState *blend_ = nullptr;
    ID3D11DepthStencilState *depthState_ = nullptr;
    ID3D11Texture2D *depthTexture_ = nullptr;
    ID3D11DepthStencilView *depthView_ = nullptr;
    UINT width_ = 0, height_ = 0, samples_ = 0;
    HRESULT result_ = S_OK;
    std::size_t vertices_ = 0;
};
} // namespace ffvr::hands
