#pragma once
#include <windows.h>
#include <d3d8.h>
namespace ffvr::capture {
// Invoked on the game's rendering thread. No camera or render state writes.
void Initialize();
void InputContext(bool menu, float x = 0, float y = 0, float width = 0, float height = 0);
void Video(const void *pixels, unsigned width, unsigned height, int pitch);
void VideoClosed();
void Present(IDirect3DDevice8 *device);
void Reset();
void Shutdown();
} // namespace ffvr::capture
