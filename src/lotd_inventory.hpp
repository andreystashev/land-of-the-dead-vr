#pragma once
#include "ffvr_native_camera.hpp"
namespace lotd_inventory {
void Initialize(FFVRNativeCamera::Logger logger);
void Tick(std::uint32_t command);
void ObserveCanvas(void *canvas);
void Draw();
bool Drawing();
bool Active();
void Stop();
} // namespace lotd_inventory
