#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rhythia3ds {

struct ZipEntry {
    std::string name;
    std::vector<std::uint8_t> data;
};

bool readZip(const std::uint8_t* data, std::size_t size, std::vector<ZipEntry>& entries,
             std::string* error = nullptr);
bool readZipFile(const std::string& path, std::vector<ZipEntry>& entries,
                 std::string* error = nullptr);
const ZipEntry* findEntry(const std::vector<ZipEntry>& entries, const std::string& name);

} // namespace rhythia3ds
