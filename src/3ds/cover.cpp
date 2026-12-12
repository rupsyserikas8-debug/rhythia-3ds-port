#include "cover.hpp"

#include "inflate.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace rhythia3ds {
namespace {

std::uint32_t readBe32(const std::uint8_t* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}

int nextPow2(int v) {
    int p = 1;
    while (p < v) p <<= 1;
    return p;
}

// PICA200 tiled texel index: 8x8 tiles laid out row-major across the
// texture width, Morton (Z-order, x bits in even positions) inside a
// tile. Verified empirically against Azahar (tex-probe v4/v5).
int tiledIndex(int x, int y, int potWidth) {
    int tilesPerRow = potWidth >> 3;
    int tile = ((y >> 3) * tilesPerRow) + (x >> 3);
    int mx = x & 7, my = y & 7;
    int m = 0;
    for (int i = 0; i < 3; ++i) {
        m |= ((mx >> i) & 1) << (2 * i);
        m |= ((my >> i) & 1) << (2 * i + 1);
    }
    return tile * 64 + m;
}

int channelsForColorType(int colorType) {
    switch (colorType) {
        case 0: return 1; // grayscale
        case 2: return 3; // RGB
        case 3: return 1; // palette
        case 4: return 2; // gray + alpha
        case 6: return 4; // RGBA
        default: return 0;
    }
}

} // namespace

bool loadPngCover(const std::string& path, int maxDimension, CoverImage& out) {
    out = CoverImage{};

    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long fileSize = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (fileSize <= 0 || fileSize > 2 * 1024 * 1024) {
        std::fclose(f);
        return false;
    }
    std::vector<std::uint8_t> file(static_cast<size_t>(fileSize));
    if (std::fread(file.data(), 1, file.size(), f) != file.size()) {
        std::fclose(f);
        return false;
    }
    std::fclose(f);

    static const std::uint8_t kSignature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (file.size() < 8 || std::memcmp(file.data(), kSignature, 8) != 0) return false;

    int width = 0, height = 0, bitDepth = 0, colorType = 0, interlace = 0;
    std::vector<std::uint8_t> palette; // RGB triples
    std::vector<std::uint8_t> paletteAlpha;
    std::vector<std::uint8_t> idat;
    bool haveIhdr = false;

    size_t pos = 8;
    while (pos + 8 <= file.size()) {
        std::uint32_t chunkLen = readBe32(&file[pos]);
        const char* type = reinterpret_cast<const char*>(&file[pos + 4]);
        size_t dataPos = pos + 8;
        if (dataPos + chunkLen + 4 > file.size()) return false;
        const std::uint8_t* chunk = &file[dataPos];

        if (std::memcmp(type, "IHDR", 4) == 0 && chunkLen >= 13) {
            width = static_cast<int>(readBe32(chunk));
            height = static_cast<int>(readBe32(chunk + 4));
            bitDepth = chunk[8];
            colorType = chunk[9];
            interlace = chunk[12];
            haveIhdr = true;
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            palette.assign(chunk, chunk + chunkLen);
        } else if (std::memcmp(type, "tRNS", 4) == 0 && colorType == 3) {
            paletteAlpha.assign(chunk, chunk + chunkLen);
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), chunk, chunk + chunkLen);
            if (idat.size() > 8 * 1024 * 1024) return false;
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos = dataPos + chunkLen + 4;
    }

    if (!haveIhdr || width < 1 || height < 1 || width > 2048 || height > 2048) return false;
    if (interlace != 0) return false;
    int channels = channelsForColorType(colorType);
    if (channels == 0) return false;
    bool depthOk = false;
    switch (colorType) {
        case 0: depthOk = (bitDepth == 1 || bitDepth == 2 || bitDepth == 4 || bitDepth == 8); break;
        case 2: depthOk = (bitDepth == 8); break;
        case 3: depthOk = (bitDepth == 1 || bitDepth == 2 || bitDepth == 4 || bitDepth == 8); break;
        case 4: depthOk = (bitDepth == 8); break;
        case 6: depthOk = (bitDepth == 8); break;
        default: break;
    }
    if (!depthOk) return false;
    if (colorType == 3 && palette.empty()) return false;

    size_t rowBytes = (static_cast<size_t>(width) * channels * bitDepth + 7) / 8;
    size_t expectedRaw = (rowBytes + 1) * static_cast<size_t>(height);
    if (expectedRaw > 16 * 1024 * 1024) return false;
    if (idat.size() < 2) return false;

    std::vector<std::uint8_t> raw;
    // PNG IDAT is zlib: 2-byte header, raw deflate stream, Adler-32.
    // inflateRaw stops at the final block and ignores the trailer.
    if (!inflateRaw(idat.data() + 2, idat.size() - 2, raw)) return false;
    if (raw.size() != expectedRaw) return false;

    // Undo per-row filtering in place.
    int filterBpp = std::max(1, (channels * bitDepth) / 8);
    std::vector<std::uint8_t> prevRow(rowBytes, 0);
    std::vector<std::uint8_t>& rows = raw; // row stride rowBytes+1 incl. filter byte
    for (int y = 0; y < height; ++y) {
        std::uint8_t* row = &rows[static_cast<size_t>(y) * (rowBytes + 1) + 1];
        int filter = rows[static_cast<size_t>(y) * (rowBytes + 1)];
        for (size_t i = 0; i < rowBytes; ++i) {
            int left = i >= static_cast<size_t>(filterBpp) ? row[i - filterBpp] : 0;
            int up = prevRow[i];
            int upLeft = i >= static_cast<size_t>(filterBpp) ? prevRow[i - filterBpp] : 0;
            int v = row[i];
            switch (filter) {
                case 1: v += left; break;
                case 2: v += up; break;
                case 3: v += (left + up) / 2; break;
                case 4: {
                    int p = left + up - upLeft;
                    int pa = std::abs(p - left);
                    int pb = std::abs(p - up);
                    int pc = std::abs(p - upLeft);
                    int pred = (pa <= pb && pa <= pc) ? left : (pb <= pc ? up : upLeft);
                    v += pred;
                    break;
                }
                default: break;
            }
            row[i] = static_cast<std::uint8_t>(v & 0xFF);
        }
        std::memcpy(prevRow.data(), row, rowBytes);
    }

    auto sampleAt = [&](int x, int y, std::uint8_t rgba[4]) {
        const std::uint8_t* row = &rows[static_cast<size_t>(y) * (rowBytes + 1) + 1];
        if (bitDepth == 8) {
            const std::uint8_t* px = row + static_cast<size_t>(x) * channels;
            switch (colorType) {
                case 0: rgba[0] = rgba[1] = rgba[2] = px[0]; rgba[3] = 255; break;
                case 2: rgba[0] = px[0]; rgba[1] = px[1]; rgba[2] = px[2]; rgba[3] = 255; break;
                case 3: {
                    size_t idx = static_cast<size_t>(px[0]) * 3;
                    if (idx + 2 >= palette.size()) { rgba[0] = rgba[1] = rgba[2] = 0; }
                    else { rgba[0] = palette[idx]; rgba[1] = palette[idx + 1]; rgba[2] = palette[idx + 2]; }
                    rgba[3] = static_cast<size_t>(px[0]) < paletteAlpha.size()
                                  ? paletteAlpha[px[0]]
                                  : static_cast<std::uint8_t>(255);
                    break;
                }
                case 4: rgba[0] = rgba[1] = rgba[2] = px[0]; rgba[3] = px[1]; break;
                case 6: rgba[0] = px[0]; rgba[1] = px[1]; rgba[2] = px[2]; rgba[3] = px[3]; break;
                default: rgba[0] = rgba[1] = rgba[2] = rgba[3] = 0; break;
            }
            return;
        }
        // Sub-byte grayscale / palette samples, MSB first.
        size_t bitPos = static_cast<size_t>(x) * bitDepth;
        size_t byteIdx = bitPos / 8;
        int shift = 8 - bitDepth - static_cast<int>(bitPos % 8);
        int mask = (1 << bitDepth) - 1;
        int v = (row[byteIdx] >> shift) & mask;
        if (colorType == 3) {
            size_t idx = static_cast<size_t>(v) * 3;
            if (idx + 2 >= palette.size()) { rgba[0] = rgba[1] = rgba[2] = 0; }
            else { rgba[0] = palette[idx]; rgba[1] = palette[idx + 1]; rgba[2] = palette[idx + 2]; }
            rgba[3] = static_cast<size_t>(v) < paletteAlpha.size()
                          ? paletteAlpha[static_cast<size_t>(v)]
                          : static_cast<std::uint8_t>(255);
        } else {
            int maxV = mask;
            int g = maxV > 0 ? (v * 255) / maxV : 0;
            rgba[0] = rgba[1] = rgba[2] = static_cast<std::uint8_t>(g);
            rgba[3] = 255;
        }
    };

    int outW = width, outH = height;
    if (outW > maxDimension || outH > maxDimension) {
        double scale = std::min(static_cast<double>(maxDimension) / outW,
                                static_cast<double>(maxDimension) / outH);
        outW = std::max(1, static_cast<int>(width * scale));
        outH = std::max(1, static_cast<int>(height * scale));
    }

    CoverImage result;
    result.width = outW;
    result.height = outH;
    result.potWidth = std::max(8, nextPow2(outW));
    result.potHeight = std::max(8, nextPow2(outH));
    // Linear RGBA first (top-down rows), converted to GPU tiled ABGR below.
    std::vector<std::uint8_t> linear(
        static_cast<size_t>(result.potWidth) * result.potHeight * 4, 0);

    // Box-average downscale (nearest source rect per output pixel).
    for (int oy = 0; oy < outH; ++oy) {
        int sy0 = oy * height / outH;
        int sy1 = std::max(sy0 + 1, (oy + 1) * height / outH);
        for (int ox = 0; ox < outW; ++ox) {
            int sx0 = ox * width / outW;
            int sx1 = std::max(sx0 + 1, (ox + 1) * width / outW);
            long r = 0, g = 0, b = 0, a = 0, n = 0;
            std::uint8_t px[4];
            for (int sy = sy0; sy < sy1 && sy < height; ++sy) {
                for (int sx = sx0; sx < sx1 && sx < width; ++sx) {
                    sampleAt(sx, sy, px);
                    r += px[0]; g += px[1]; b += px[2]; a += px[3]; ++n;
                }
            }
            if (n == 0) n = 1;
            std::uint8_t* dst = &linear[(static_cast<size_t>(oy) * result.potWidth + ox) * 4];
            dst[0] = static_cast<std::uint8_t>(r / n);
            dst[1] = static_cast<std::uint8_t>(g / n);
            dst[2] = static_cast<std::uint8_t>(b / n);
            dst[3] = static_cast<std::uint8_t>(a / n);
        }
    }

    // Convert linear RGBA to PICA200 GPU layout: tiled order, ABGR bytes.
    // C3D_TexUpload does a plain memcpy, so the data must already be in
    // the format the GPU fetches (verified with tex-probe v3/v4/v5).
    result.gpuData.assign(linear.size(), 0);
    for (int y = 0; y < result.potHeight; ++y) {
        for (int x = 0; x < result.potWidth; ++x) {
            const std::uint8_t* src =
                &linear[(static_cast<size_t>(y) * result.potWidth + x) * 4];
            std::uint8_t* dst =
                &result.gpuData[static_cast<size_t>(tiledIndex(x, y, result.potWidth)) * 4];
            dst[0] = src[3]; // A
            dst[1] = src[2]; // B
            dst[2] = src[1]; // G
            dst[3] = src[0]; // R
        }
    }

    out = std::move(result);
    return true;
}

} // namespace rhythia3ds
