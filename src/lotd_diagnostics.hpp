#pragma once
#include "ffvr_native_camera.hpp"
namespace lotd_diagnostics {
bool Initialize(const wchar_t *ini, FFVRNativeCamera::Logger logger);
void Sample(void *actor);
void Shot(const lotd_camera::Vec &start, const lotd_camera::Rot &aim);
void Stop();
} // namespace lotd_diagnostics
