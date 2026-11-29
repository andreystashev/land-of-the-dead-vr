#pragma once
#include <windows.h>
#include <d3d11.h>
#include <string>
namespace ffvr::upscale {
class Renderer {
  public:
    ~Renderer();
    bool Initialize(ID3D11Device *device, const std::wstring &shaderPath);
    bool Render(ID3D11DeviceContext *context, const void *bgra, unsigned width, unsigned height,
                unsigned stride, ID3D11RenderTargetView *output, unsigned outWidth, unsigned outHeight,
                bool fsr, float sharpness);
    const std::string &Error() const { return error_; }

  private:
    ID3D11Device *device_ = nullptr;
    ID3D11VertexShader *vs_ = nullptr;
    ID3D11PixelShader *linear_ = nullptr, *easu_ = nullptr, *rcas_ = nullptr;
    ID3D11Buffer *constants_ = nullptr;
    ID3D11SamplerState *sampler_ = nullptr;
    ID3D11RasterizerState *raster_ = nullptr;
    ID3D11Texture2D *input_ = nullptr, *temporary_ = nullptr;
    ID3D11ShaderResourceView *inputView_ = nullptr, *temporaryView_ = nullptr;
    ID3D11RenderTargetView *temporaryTarget_ = nullptr;
    unsigned inputW_ = 0, inputH_ = 0, outW_ = 0, outH_ = 0;
    std::string error_;
    bool Targets(unsigned width, unsigned height, unsigned outWidth, unsigned outHeight, bool fsr);
};
inline DXGI_FORMAT LinearFormat(DXGI_FORMAT f) {
    return f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB   ? DXGI_FORMAT_B8G8R8A8_UNORM
           : f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ? DXGI_FORMAT_R8G8B8A8_UNORM
                                                  : f;
}
} // namespace ffvr::upscale
