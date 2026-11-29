#pragma once
#include "ffvr_native_camera.hpp"
namespace lotd_weapon {
void DiagnosticTick();
bool Initialize(const wchar_t *ini, FFVRNativeCamera::Logger logger);
void Stop();
} // namespace lotd_weapon
