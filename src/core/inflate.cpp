#include "inflate.hpp"

#include <cstring>

namespace rhythia3ds {
namespace {

struct BitReader {
    const std::uint8_t* data;
    std::size_t size;
    std::size_t bytePos = 0;
    unsigned bitPos = 0;

    bool bits(int need, unsigned& out) {
        unsigned value = 0;
        for (int i = 0; i < need; ++i) {
            if (bytePos >= size) return false;
            value |= ((data[bytePos] >> bitPos) & 1u) << i;
            if (++bitPos == 8) {
                bitPos = 0;
                ++bytePos;
            }
        }
        out = value;
        return true;
    }

    void alignToByte() {
        if (bitPos != 0) {
            bitPos = 0;
            ++bytePos;
        }
    }
};

struct Huffman {
    std::uint16_t counts[16] = {0};
    std::vector<std::uint16_t> symbols;

    bool build(const std::uint8_t* lengths, int n) {
        std::memset(counts, 0, sizeof(counts));
        for (int i = 0; i < n; ++i) {
            if (lengths[i] > 15) return false;
            counts[lengths[i]]++;
        }
        if (counts[0] == static_cast<std::uint16_t>(n)) return false;
        int left = 1;
        for (int len = 1; len <= 15; ++len) {
            left <<= 1;
            left -= counts[len];
            if (left < 0) return false;
        }
        std::uint16_t offs[16] = {0};
        for (int len = 1; len < 15; ++len) offs[len + 1] = offs[len] + counts[len];
        symbols.assign(static_cast<size_t>(n), 0);
        for (int i = 0; i < n; ++i) {
            if (lengths[i] != 0) symbols[offs[lengths[i]]++] = static_cast<std::uint16_t>(i);
        }
        return true;
    }

    bool decode(BitReader& reader, int& symbol) const {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= 15; ++len) {
            unsigned bit = 0;
            if (!reader.bits(1, bit)) return false;
            code |= static_cast<int>(bit);
            int count = counts[len];
            if (code - first < count) {
                symbol = symbols[static_cast<size_t>(index + (code - first))];
                return true;
            }
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return false;
    }
};

const std::uint16_t kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11, 13, 15, 17, 19,
                                       23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131,
                                       163, 195, 227, 258};
const std::uint8_t kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                       2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const std::uint16_t kDistBase[30] = {1,    2,    3,    4,    5,    7,    9,    13,   17,
                                     25,   33,   49,   65,   97,   129,  193,  257,  385,
                                     513,  769,  1025, 1537, 2049, 3073, 4097, 6145, 8193,
                                     12289, 16385, 24577};
const std::uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                     6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
const std::uint8_t kCodeLengthOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5,
                                           11, 4, 12, 3, 13, 2, 14, 1, 15};

bool inflateBlock(BitReader& reader, Huffman& lit, Huffman& dist,
                  std::vector<std::uint8_t>& out) {
    while (true) {
        int sym = 0;
        if (!lit.decode(reader, sym)) return false;
        if (sym == 256) return true;
        if (sym < 256) {
            out.push_back(static_cast<std::uint8_t>(sym));
            continue;
        }
        int idx = sym - 257;
        if (idx < 0 || idx >= 29) return false;
        unsigned extra = 0;
        if (kLengthExtra[idx] && !reader.bits(kLengthExtra[idx], extra)) return false;
        unsigned length = kLengthBase[idx] + extra;
        int dsym = 0;
        if (!dist.decode(reader, dsym)) return false;
        if (dsym < 0 || dsym >= 30) return false;
        unsigned dextra = 0;
        if (kDistExtra[dsym] && !reader.bits(kDistExtra[dsym], dextra)) return false;
        unsigned distance = kDistBase[dsym] + dextra;
        if (distance > out.size()) return false;
        std::size_t from = out.size() - distance;
        for (unsigned i = 0; i < length; ++i) {
            std::uint8_t b = out[from + i];
            out.push_back(b);
        }
    }
}

} // namespace

bool inflateRaw(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& out,
                std::string* error) {
    out.clear();
    auto fail = [&](const char* msg) {
        if (error) *error = msg;
        return false;
    };
    if (!data || size == 0) return fail("empty deflate stream");
    BitReader reader{data, size, 0, 0};
    while (true) {
        unsigned last = 0;
        unsigned type = 0;
        if (!reader.bits(1, last)) return fail("truncated deflate stream");
        if (!reader.bits(2, type)) return fail("truncated deflate stream");
        if (type == 0) {
            reader.alignToByte();
            if (reader.bytePos + 4 > size) return fail("truncated stored block");
            unsigned len = data[reader.bytePos] | (data[reader.bytePos + 1] << 8);
            unsigned nlen = data[reader.bytePos + 2] | (data[reader.bytePos + 3] << 8);
            reader.bytePos += 4;
            if ((len & 0xFFFFu) != ((~nlen) & 0xFFFFu)) return fail("stored block length mismatch");
            if (reader.bytePos + len > size) return fail("truncated stored block");
            out.insert(out.end(), data + reader.bytePos, data + reader.bytePos + len);
            reader.bytePos += len;
        } else {
            Huffman lit;
            Huffman dist;
            if (type == 1) {
                std::uint8_t litLengths[288];
                for (int i = 0; i < 144; ++i) litLengths[i] = 8;
                for (int i = 144; i < 256; ++i) litLengths[i] = 9;
                for (int i = 256; i < 280; ++i) litLengths[i] = 7;
                for (int i = 280; i < 288; ++i) litLengths[i] = 8;
                std::uint8_t distLengths[32];
                for (int i = 0; i < 32; ++i) distLengths[i] = 5;
                if (!lit.build(litLengths, 288)) return fail("bad fixed literal table");
                if (!dist.build(distLengths, 32)) return fail("bad fixed distance table");
            } else if (type == 2) {
                unsigned hlit = 0, hdist = 0, hclen = 0;
                if (!reader.bits(5, hlit) || !reader.bits(5, hdist) || !reader.bits(4, hclen)) {
                    return fail("truncated dynamic header");
                }
                hlit += 257;
                hdist += 1;
                hclen += 4;
                std::uint8_t codeLengths[19] = {0};
                for (unsigned i = 0; i < hclen && i < 19; ++i) {
                    unsigned v = 0;
                    if (!reader.bits(3, v)) return fail("truncated dynamic header");
                    codeLengths[kCodeLengthOrder[i]] = static_cast<std::uint8_t>(v);
                }
                Huffman codeHuff;
                if (!codeHuff.build(codeLengths, 19)) return fail("bad code length table");
                unsigned total = hlit + hdist;
                std::vector<std::uint8_t> lengths(total, 0);
                unsigned i = 0;
                while (i < total) {
                    int sym = 0;
                    if (!codeHuff.decode(reader, sym)) return fail("bad code length symbol");
                    if (sym >= 0 && sym <= 15) {
                        lengths[i++] = static_cast<std::uint8_t>(sym);
                    } else if (sym == 16) {
                        if (i == 0) return fail("repeat with no previous length");
                        unsigned rep = 0;
                        if (!reader.bits(2, rep)) return fail("truncated repeat");
                        rep += 3;
                        std::uint8_t prev = lengths[i - 1];
                        while (rep-- && i < total) lengths[i++] = prev;
                    } else if (sym == 17) {
                        unsigned rep = 0;
                        if (!reader.bits(3, rep)) return fail("truncated repeat");
                        rep += 3;
                        while (rep-- && i < total) lengths[i++] = 0;
                    } else if (sym == 18) {
                        unsigned rep = 0;
                        if (!reader.bits(7, rep)) return fail("truncated repeat");
                        rep += 11;
                        while (rep-- && i < total) lengths[i++] = 0;
                    } else {
                        return fail("bad code length symbol");
                    }
                }
                if (i != total) return fail("code length overrun");
                if (!lit.build(lengths.data(), static_cast<int>(hlit))) {
                    return fail("bad literal table");
                }
                if (!dist.build(lengths.data() + hlit, static_cast<int>(hdist))) {
                    return fail("bad distance table");
                }
            } else {
                return fail("reserved deflate block type");
            }
            if (!inflateBlock(reader, lit, dist, out)) return fail("deflate decode error");
        }
        if (out.size() > (std::size_t{1} << 28)) return fail("decompressed data too large");
        if (last) break;
    }
    return true;
}

} // namespace rhythia3ds
