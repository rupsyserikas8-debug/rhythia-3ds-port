#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rhythia3ds {

bool inflateRaw(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& out,
                std::string* error = nullptr);

} // namespace rhythia3ds
