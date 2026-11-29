#pragma once
#include <cstdint>
#include <cstring>
#include <algorithm>
namespace ffvr {
enum class PixelFormat { Bgra32, Rgb565, Rgb555 };
inline bool ResizeBgra(const void *source, unsigned width, unsigned height, int pitch, PixelFormat format,
                       std::uint8_t *output, unsigned outWidth, unsigned outHeight) {
    const unsigned bytes = format == PixelFormat::Bgra32 ? 4 : 2;
    if (!source || !output || !width || !height || !outWidth || !outHeight || width > 8192 || height > 8192 ||
        outWidth > 8192 || outHeight > 8192 || pitch <= 0 || unsigned(pitch) < width * bytes)
        return false;
    if (format == PixelFormat::Bgra32 && width == outWidth && height == outHeight) {
        for (unsigned y = 0; y < height; ++y) {
            const auto *row = static_cast<const std::uint8_t *>(source) + std::size_t(y) * pitch;
            auto *dst = output + std::size_t(y) * width * 4;
            std::memcpy(dst, row, std::size_t(width) * 4);
            for (unsigned x = 0; x < width; ++x)
                dst[x * 4 + 3] = 255;
        }
        return true;
    }
    for (unsigned y = 0; y < outHeight; ++y) {
        const auto *row =
            static_cast<const std::uint8_t *>(source) + std::size_t(y * height / outHeight) * pitch;
        for (unsigned x = 0; x < outWidth; ++x) {
            const auto *in = row + std::size_t(x * width / outWidth) * bytes;
            auto *out = output + (std::size_t(y) * outWidth + x) * 4;
            if (format == PixelFormat::Bgra32)
                std::memcpy(out, in, 3);
            else {
                std::uint16_t pixel;
                std::memcpy(&pixel, in, sizeof(pixel));
                const unsigned greenBits = format == PixelFormat::Rgb565 ? 6 : 5;
                const unsigned b = pixel & 31, g = (pixel >> 5) & ((1u << greenBits) - 1),
                               r = (pixel >> (greenBits + 5)) & 31;
                out[0] = std::uint8_t((b << 3) | (b >> 2));
                out[1] = std::uint8_t((g << (8 - greenBits)) | (g >> (2 * greenBits - 8)));
                out[2] = std::uint8_t((r << 3) | (r >> 2));
            }
            out[3] = 255;
        }
    }
    return true;
}
} // namespace ffvr
