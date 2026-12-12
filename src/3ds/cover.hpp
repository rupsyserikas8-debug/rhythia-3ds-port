#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rhythia3ds {

// Decoded cover image. gpuData is ready for C3D_TexUpload: POT-sized
// (at least 8x8), stored in PICA200 tiled order (8x8 tiles row-major,
// Morton order within a tile) with ABGR byte order per texel.
// width/height are the real image dimensions inside the POT buffer
// (row 0 of the PNG is at texture v=1 side, i.e. top).
struct CoverImage {
    int width = 0;
    int height = 0;
    int potWidth = 0;
    int potHeight = 0;
    std::vector<std::uint8_t> gpuData; // potWidth * potHeight * 4, tiled ABGR
};

// Loads a PNG cover from disk and downscales it to at most
// maxDimension x maxDimension. Returns false (placeholder should be
// shown) for anything outside the safety gates: non-PNG data,
// compressed size > 2 MiB, dimensions > 2048, inflated size
// > 16 MiB, interlaced images, or unsupported bit depths/color
// types. JPEG covers are not decoded.
bool loadPngCover(const std::string& path, int maxDimension, CoverImage& out);

} // namespace rhythia3ds
