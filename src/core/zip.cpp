#include "zip.hpp"

#include "inflate.hpp"

#include <cstdio>
#include <cstring>

namespace rhythia3ds {
namespace {

std::uint16_t u16le(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

std::uint32_t u32le(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

bool failWith(std::string* error, const char* msg) {
    if (error) *error = msg;
    return false;
}

} // namespace

bool readZip(const std::uint8_t* data, std::size_t size, std::vector<ZipEntry>& entries,
             std::string* error) {
    entries.clear();
    if (!data || size < 22) return failWith(error, "zip too small");
    std::size_t eocd = size;
    std::size_t scanStart = size > (65536 + 22) ? size - (65536 + 22) : 0;
    for (std::size_t i = size - 22 + 1; i-- > scanStart;) {
        if (u32le(data + i) == 0x06054b50u) {
            eocd = i;
            break;
        }
        if (i == scanStart) break;
    }
    if (eocd == size) return failWith(error, "zip end of central directory not found");
    std::size_t cdOffset = u32le(data + eocd + 16);
    std::size_t cdSize = u32le(data + eocd + 12);
    unsigned count = u16le(data + eocd + 10);
    if (cdOffset + cdSize > size) return failWith(error, "zip central directory out of bounds");
    std::size_t pos = cdOffset;
    for (unsigned idx = 0; idx < count; ++idx) {
        if (pos + 46 > size || u32le(data + pos) != 0x02014b50u) {
            return failWith(error, "bad zip central directory entry");
        }
        std::uint16_t method = u16le(data + pos + 10);
        std::uint32_t compSize = u32le(data + pos + 20);
        std::uint32_t uncompSize = u32le(data + pos + 24);
        std::uint16_t nameLen = u16le(data + pos + 28);
        std::uint16_t extraLen = u16le(data + pos + 30);
        std::uint16_t commentLen = u16le(data + pos + 32);
        std::uint32_t localOffset = u32le(data + pos + 42);
        if (pos + 46 + nameLen > size) return failWith(error, "zip entry name out of bounds");
        std::string name(reinterpret_cast<const char*>(data + pos + 46), nameLen);
        if (name.empty() || name.back() == '/') {
            pos += 46 + nameLen + extraLen + commentLen;
            continue;
        }
        if (localOffset + 30 > size || u32le(data + localOffset) != 0x04034b50u) {
            return failWith(error, "bad zip local header");
        }
        std::uint16_t localNameLen = u16le(data + localOffset + 26);
        std::uint16_t localExtraLen = u16le(data + localOffset + 28);
        std::size_t dataStart = localOffset + 30 + localNameLen + localExtraLen;
        if (dataStart + compSize > size) return failWith(error, "zip entry data out of bounds");
        ZipEntry entry;
        entry.name = name;
        if (method == 0) {
            entry.data.assign(data + dataStart, data + dataStart + compSize);
        } else if (method == 8) {
            std::string inflateError;
            if (!inflateRaw(data + dataStart, compSize, entry.data, &inflateError)) {
                if (error) *error = "zip entry '" + name + "': " + inflateError;
                return false;
            }
        } else {
            if (error) *error = "unsupported zip compression method in '" + name + "'";
            return false;
        }
        if (entry.data.size() != uncompSize) {
            return failWith(error, "zip entry size mismatch");
        }
        entries.push_back(std::move(entry));
        pos += 46 + nameLen + extraLen + commentLen;
    }
    return true;
}

bool readZipFile(const std::string& path, std::vector<ZipEntry>& entries, std::string* error) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return failWith(error, "cannot open file");
    std::fseek(f, 0, SEEK_END);
    long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (len < 0) {
        std::fclose(f);
        return failWith(error, "cannot size file");
    }
    std::vector<std::uint8_t> bytes(static_cast<size_t>(len));
    if (len > 0 && std::fread(bytes.data(), 1, bytes.size(), f) != bytes.size()) {
        std::fclose(f);
        return failWith(error, "cannot read file");
    }
    std::fclose(f);
    return readZip(bytes.data(), bytes.size(), entries, error);
}

const ZipEntry* findEntry(const std::vector<ZipEntry>& entries, const std::string& name) {
    for (const auto& e : entries) {
        if (e.name == name) return &e;
    }
    return nullptr;
}

} // namespace rhythia3ds
