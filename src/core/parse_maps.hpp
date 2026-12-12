#pragma once

#include "beatmap.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace rhythia3ds {

struct ParseOptions {
    bool keepMedia = true;
};

std::string sniffAudioExt(const std::uint8_t* data, std::size_t size);
void splitArtistTitle(const std::string& combined, std::string& artist, std::string& title);

bool parsePhxmo(const std::uint8_t* data, std::size_t size, std::vector<Note>& notes,
                std::string* error = nullptr);
bool parseRhmBytes(const std::uint8_t* data, std::size_t size, MapData& out,
                   std::string* error = nullptr, const ParseOptions& options = {});
bool parseSspmBytes(const std::uint8_t* data, std::size_t size, MapData& out,
                    std::string* error = nullptr, const ParseOptions& options = {});
bool parsePhxmEntries(const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& files,
                      MapData& out, std::string* error = nullptr,
                      const ParseOptions& options = {});
bool parseSsMapV1Text(const std::string& text, const std::string& titleHint, MapData& out,
                      std::string* error = nullptr);
bool parseMapBytes(const std::uint8_t* data, std::size_t size, const std::string& fileName,
                   MapData& out, std::string* error = nullptr,
                   const ParseOptions& options = {});
bool parsePhxmMetadataJson(const std::string& jsonText, MapData& out, std::string* error = nullptr);

} // namespace rhythia3ds
