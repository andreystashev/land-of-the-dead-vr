#pragma once
#include "ffvr_native_camera.hpp"
namespace lotd_test_driver {
void Initialize(const wchar_t *ini, FFVRNativeCamera::Logger log);
void Tick(void *weapon);
} // namespace lotd_test_driver
