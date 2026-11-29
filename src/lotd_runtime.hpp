#pragma once
#include "vr_mod_shared/connection.hpp"
namespace lotd::runtime {
inline std::wstring Resolve(const std::wstring &backend, const std::wstring &custom, std::wstring &error) {
    if (!custom.empty())
        return VrModConnection::ValidateRuntime(custom, error) ? custom : L"";
    auto mode = VrModConnection::Parse(backend);
    if (mode == VrModConnection::Mode::Auto)
        mode = VrModConnection::Mode::OpenXR;
    if (mode == VrModConnection::Mode::Meta) {
        for (auto variable : {L"ProgramW6432", L"ProgramFiles"}) {
            auto base = VrModConnection::Detail::Environment(variable);
            auto candidate = base + L"\\Oculus\\Support\\oculus-runtime\\oculus_openxr_64.json";
            if (!base.empty() && VrModConnection::ValidateRuntime(candidate, error)) {
                error.clear();
                return candidate;
            }
        }
    } else if (mode != VrModConnection::Mode::Invalid) {
        auto found = VrModConnection::DiscoverRuntime(mode);
        if (!found.empty()) {
            error.clear();
            return found;
        }
    }
    error = L"No 64-bit OpenXR runtime found. Select a runtime JSON or choose Auto.";
    return {};
}
} // namespace lotd::runtime
