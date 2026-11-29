#pragma once
#include <cstdint>
namespace lotd_media {
inline bool CopyEyes(std::uint64_t ready, std::uint64_t displayed, bool hands) {
    return hands || !displayed || ready != displayed;
}
enum class Presentation { None, Stereo, Panel };
inline bool ProjectionFresh(bool active, bool ready, std::uint32_t age) {
    return active && ready && age <= 1500;
}
inline Presentation Choose(bool stereoReady, bool hasMono, std::uint32_t monoAge, bool video,
                           bool immersiveGameplay = false) {
    if (stereoReady && !video)
        return Presentation::Stereo;
    if (immersiveGameplay && !video)
        return Presentation::None;
    if (hasMono && (video || monoAge <= 1000))
        return Presentation::Panel;
    return Presentation::None;
}
} // namespace lotd_media
