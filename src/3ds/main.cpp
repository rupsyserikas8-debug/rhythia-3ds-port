#include "audio.hpp"
#include "cover.hpp"
#include "input.hpp"
#include "judgment.hpp"
#include "json.hpp"
#include "netapi.hpp"
#include "parse_maps.hpp"
#include "settings.hpp"
#include "store_api.hpp"
#include "zip.hpp"

#include <3ds.h>
#include <citro2d.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <unistd.h>
#include <string>
#include <unordered_map>
#include <vector>
#include <sys/stat.h>

using namespace rhythia3ds;

namespace {

const char* kRoot = "sdmc:/3ds/Rhythia3DS";
const char* kMapsDir = "sdmc:/3ds/Rhythia3DS/maps";
const char* kImportDir = "sdmc:/3ds/Rhythia3DS/import";
const char* kSkinsDir = "sdmc:/3ds/Rhythia3DS/skins";

// Shared menu/settings layout geometry (drawn rows must match touch hit-testing).
const float kMenuRowY = 40.0f;
const float kMenuRowH = 16.0f;
const float kSetRowY = 34.0f;
const float kSetRowH = 17.0f;
const int kSettingsRows = 11;

const char* const kSettingsLabelsShort[2][11] = {
    {"Mode", "Sensitivity", "Abs. sens.", "Tablet width", "Tablet height", "Center X",
     "Center Y", "Note size", "Note color", "Background", "Reset"},
    {"Appr. rate", "Appr. dist", "Local offset", "Parallax", "No fail", "Hit sound",
     "Miss sound", "Show FPS", "Grid guides", "Hit popups", "Miss popups"},
};
const char* const kSettingsLabelsLong[2][11] = {
    {"Mode", "Sensitivity", "Abs. sensitivity", "Tablet width", "Tablet height", "Center X",
     "Center Y", "Note size", "Note color", "Background", "Reset"},
    {"Approach rate", "Approach distance", "Local offset", "Camera parallax", "No fail",
     "Hit sound", "Miss sound", "Show FPS", "Grid guides", "Hit popups", "Miss popups"},
};

struct ColorChoice {
    const char* name;
    u32 color;
};

const ColorChoice kNoteColors[] = {
    {"Pink", C2D_Color32(0xFF, 0x00, 0x59, 0xFF)},    {"White", C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF)},
    {"Cyan", C2D_Color32(0x00, 0xE5, 0xFF, 0xFF)},    {"Yellow", C2D_Color32(0xFF, 0xE6, 0x00, 0xFF)},
    {"Lime", C2D_Color32(0x7C, 0xFF, 0x00, 0xFF)},    {"Orange", C2D_Color32(0xFF, 0x80, 0x00, 0xFF)},
    {"Purple", C2D_Color32(0xB4, 0x00, 0xFF, 0xFF)},  {"Red", C2D_Color32(0xFF, 0x30, 0x30, 0xFF)},
};
const int kNoteColorCount = static_cast<int>(sizeof(kNoteColors) / sizeof(kNoteColors[0]));

const ColorChoice kBgColors[] = {
    {"Midnight", C2D_Color32(0x10, 0x10, 0x18, 0xFF)}, {"Black", C2D_Color32(0x00, 0x00, 0x00, 0xFF)},
    {"Navy", C2D_Color32(0x0A, 0x14, 0x28, 0xFF)},     {"Plum", C2D_Color32(0x18, 0x0A, 0x24, 0xFF)},
    {"Forest", C2D_Color32(0x0A, 0x1E, 0x12, 0xFF)},   {"Maroon", C2D_Color32(0x24, 0x08, 0x12, 0xFF)},
    {"Slate", C2D_Color32(0x20, 0x20, 0x28, 0xFF)},    {"Teal", C2D_Color32(0x06, 0x18, 0x1C, 0xFF)},
};
const int kBgColorCount = static_cast<int>(sizeof(kBgColors) / sizeof(kBgColors[0]));

int wrapIndex(int idx, int count) {
    if (count <= 0) return 0;
    int m = idx % count;
    return m < 0 ? m + count : m;
}

u32 noteColorFor(const Settings& s, unsigned char alpha = 0xFF) {
    u32 c = kNoteColors[wrapIndex(s.noteColorIndex, kNoteColorCount)].color;
    return (c & 0x00FFFFFFu) | (static_cast<u32>(alpha) << 24);
}

u32 bgColorFor(const Settings& s) {
    return kBgColors[wrapIndex(s.bgColorIndex, kBgColorCount)].color;
}

struct InstalledMap {
    std::string folderName;
    std::string folderPath;
    std::string audioPath;
    size_t noteCount = 0;
    MapData meta;
    std::vector<Note> notes;
};

std::string lowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct StarPreset {
    const char* label;
    double minStars;
    double maxStars; // 0 = no upper bound
};

const StarPreset kStarPresets[] = {
    {"Any stars", 0.0, 0.0}, {"0-5 stars", 0.0, 5.0}, {"0-3 stars", 0.0, 3.0},
    {"3-5 stars", 3.0, 5.0}, {"5+ stars", 5.0, 0.0},  {"6+ stars", 6.0, 0.0},
};
const int kStarPresetCount = static_cast<int>(sizeof(kStarPresets) / sizeof(kStarPresets[0]));

struct KbKey {
    float x, y, w, h;
    std::string label;
    int action; // 0 char, 1 shift, 2 backspace, 3 clear, 4 space, 5 done
    char ch;
};
const int kKbRowCounts[5] = {10, 10, 9, 9, 3};

bool mapMatchesFilter(const InstalledMap& m, const std::string& queryLower, double minStars,
                      double maxStars) {
    if (m.meta.starRating < minStars) return false;
    if (maxStars > 0.0 && m.meta.starRating > maxStars) return false;
    if (queryLower.empty()) return true;
    auto contains = [&](const std::string& hay) {
        return lowerCopy(hay).find(queryLower) != std::string::npos;
    };
    if (contains(m.meta.title) || contains(m.meta.artist)) return true;
    for (const std::string& mapper : m.meta.mappers) {
        if (contains(mapper)) return true;
    }
    return false;
}

enum class Screen { Menu, Play, Results, Settings, Search };

std::vector<std::uint8_t> readWholeFile(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    std::fseek(f, 0, SEEK_END);
    long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<std::uint8_t> data(static_cast<size_t>(std::max<long>(len, 0)));
    if (!data.empty()) {
        size_t got = std::fread(data.data(), 1, data.size(), f);
        (void)got;
    }
    std::fclose(f);
    return data;
}

int makeDir(const char* path) {
#ifdef __3DS__
    return mkdir(path, 0777);
#else
    return mkdir(path);
#endif
}

bool writeWholeFile(const std::string& path, const std::uint8_t* data, size_t size) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    size_t written = std::fwrite(data, 1, size, f);
    std::fclose(f);
    return written == size;
}

bool writeTextFile(const std::string& path, const std::string& text) {
    return writeWholeFile(path, reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
}

void writeNetDiagnostic(const std::string& text) {
    writeTextFile(std::string(kRoot) + "/net_status.txt", text);
}

bool fetchOnlineBeatmaps(int page, const std::string& textFilter, double minStars, double maxStars,
                         BeatmapListPage& out, std::string& message) {
    BeatmapQuery query;
    query.page = page;
    query.textFilter = textFilter;
    query.minStars = minStars;
    query.maxStars = maxStars;
    std::string body = buildGetBeatmapsRequest(query);
    HttpResponse resp = httpPostJson(beatmapsEndpoint(), body);
    std::string diag = "fetch page=" + std::to_string(page) +
                       " status=" + std::to_string(resp.statusCode) +
                       " bytes=" + std::to_string(resp.body.size()) + "\n";
    if (!resp.ok) {
        message = "Online fetch failed: " + resp.error;
        std::string snippet(resp.body.begin(), resp.body.begin() + std::min<size_t>(resp.body.size(), 300));
        writeNetDiagnostic(diag + "error=" + resp.error + "\nbody=" + snippet + "\n");
        return false;
    }
    std::string text(resp.body.begin(), resp.body.end());
    std::string err;
    if (!parseBeatmapList(text, out, &err)) {
        message = "Online parse failed: " + err;
        writeNetDiagnostic(diag + "parse error=" + err + "\n");
        return false;
    }
    diag += "total=" + std::to_string(out.total) +
            " items=" + std::to_string(out.beatmaps.size()) + "\n";
    for (size_t i = 0; i < out.beatmaps.size() && i < 5; ++i) {
        diag += " - " + out.beatmaps[i].title + " by " + out.beatmaps[i].ownerUsername + "\n";
    }
    writeNetDiagnostic(diag);
    message = "Online: " + std::to_string(out.total) + " ranked maps. A downloads.";
    return true;
}

bool downloadBeatmapToImport(const BeatmapSummary& beatmap, std::string& message) {
    if (beatmap.beatmapFile.empty()) {
        message = "No download URL for this map.";
        return false;
    }
    HttpResponse resp = httpGet(beatmap.beatmapFile);
    std::string diag = "download url=" + beatmap.beatmapFile +
                       " status=" + std::to_string(resp.statusCode) +
                       " bytes=" + std::to_string(resp.body.size()) + "\n";
    if (!resp.ok) {
        message = "Download failed: " + resp.error;
        writeNetDiagnostic(diag + "error=" + resp.error + "\n");
        return false;
    }
    std::string filename = "download.rhm";
    size_t slash = beatmap.beatmapFile.find_last_of('/');
    if (slash != std::string::npos && slash + 1 < beatmap.beatmapFile.size()) {
        filename = beatmap.beatmapFile.substr(slash + 1);
    }
    size_t question = filename.find('?');
    if (question != std::string::npos) filename = filename.substr(0, question);
    if (filename.empty()) filename = "download.rhm";
    std::string path = std::string(kImportDir) + "/" + filename;
    if (!writeWholeFile(path, resp.body.data(), resp.body.size())) {
        message = "Could not save " + filename;
        writeNetDiagnostic(diag + "error=write failed path=" + path + "\n");
        return false;
    }
    diag += "saved=" + path + "\n";
    writeNetDiagnostic(diag);
    message = "Downloaded " + filename;
    return true;
}

std::string sanitizeFolderName(const std::string& raw) {
    std::string out;
    for (char c : raw) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
            c == '>' || c == '|') {
            out += '_';
        } else {
            out += c;
        }
    }
    while (out.size() > 80) out.pop_back();
    if (out.empty()) out = "map";
    return out;
}

void putU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF));
}

std::vector<std::uint8_t> encodePhxmo(const std::vector<Note>& notes) {
    std::vector<std::uint8_t> out;
    putU32(out, 12);
    putU32(out, static_cast<std::uint32_t>(notes.size()));
    for (const Note& n : notes) {
        auto isFloat = [](float v) {
            return v != std::floor(v) || v < -1.0f || v > 1.0f;
        };
        bool asFloat = isFloat(n.x) || isFloat(n.y);
        putU32(out, static_cast<std::uint32_t>(n.millisecond));
        out.push_back(asFloat ? 1 : 0);
        if (asFloat) {
            std::uint32_t bx = 0, by = 0;
            std::memcpy(&bx, &n.x, 4);
            std::memcpy(&by, &n.y, 4);
            putU32(out, bx);
            putU32(out, by);
        } else {
            out.push_back(static_cast<std::uint8_t>(static_cast<int>(n.x + 1.0f)));
            out.push_back(static_cast<std::uint8_t>(static_cast<int>(n.y + 1.0f)));
        }
    }
    for (int i = 0; i < 12; ++i) putU32(out, 0);
    return out;
}

std::string phxmMetadataJson(const MapData& map) {
    auto arrValues = [](const std::vector<std::string>& values) {
        JsonValue arr;
        arr.type = JsonValue::Type::Array;
        for (const auto& s : values) {
            JsonValue v;
            v.type = JsonValue::Type::String;
            v.str = s;
            arr.array.push_back(v);
        }
        return arr;
    };
    auto strValue = [](const std::string& s) {
        JsonValue v;
        v.type = JsonValue::Type::String;
        v.str = s;
        return v;
    };
    auto numValue = [](double d) {
        JsonValue v;
        v.type = JsonValue::Type::Number;
        v.number = d;
        return v;
    };
    auto boolValue = [](bool b) {
        JsonValue v;
        v.type = JsonValue::Type::Bool;
        v.boolean = b;
        return v;
    };
    JsonValue root;
    root.type = JsonValue::Type::Object;
    root.object.emplace_back("ID", strValue(map.title));
    root.object.emplace_back("Artist", strValue(map.artist));
    root.object.emplace_back("ArtistLink", strValue(map.artistLink));
    root.object.emplace_back("ArtistPlatform", strValue(map.artistPlatform));
    root.object.emplace_back("Title", strValue(map.title));
    root.object.emplace_back("Rating", numValue(map.starRating));
    root.object.emplace_back("Mappers", arrValues(map.mappers));
    root.object.emplace_back("Difficulty", numValue(map.difficulty));
    root.object.emplace_back("DifficultyName", strValue(map.difficultyName));
    root.object.emplace_back("Length", numValue(map.lengthMs));
    root.object.emplace_back("HasAudio", boolValue(!map.audio.empty()));
    root.object.emplace_back("HasCover", boolValue(!map.cover.empty()));
    root.object.emplace_back("HasVideo", boolValue(map.hasVideo));
    root.object.emplace_back("AudioExt", strValue(map.audioExt.empty() ? "ogg" : map.audioExt));
    return jsonStringify(root);
}

bool installMapData(const MapData& map) {
    std::string base = sanitizeFolderName(map.artist.empty() ? map.title : map.artist + " - " + map.title);
    std::string folder = base;
    for (int suffix = 2; suffix < 100; ++suffix) {
        std::string path = std::string(kMapsDir) + "/" + folder;
        struct stat st;
        if (stat(path.c_str(), &st) != 0) break;
        folder = base + "_" + std::to_string(suffix);
    }
    std::string dir = std::string(kMapsDir) + "/" + folder;
    if (makeDir(dir.c_str()) != 0) return false;
    if (!writeTextFile(dir + "/metadata.json", phxmMetadataJson(map))) return false;
    std::vector<std::uint8_t> phxmo = encodePhxmo(map.notes);
    if (!writeWholeFile(dir + "/objects.phxmo", phxmo.data(), phxmo.size())) return false;
    if (!map.audio.empty()) {
        std::string ext = map.audioExt.empty() ? "ogg" : map.audioExt;
        if (!writeWholeFile(dir + "/audio." + ext, map.audio.data(), map.audio.size())) return false;
    }
    if (!map.cover.empty()) {
        if (!writeWholeFile(dir + "/cover.png", map.cover.data(), map.cover.size())) return false;
    }
    return true;
}

std::vector<std::string> listSubdirs(const std::string& path) {
    std::vector<std::string> out;
    DIR* d = opendir(path.c_str());
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        std::string full = path + "/" + e->d_name;
        struct stat st;
        if (stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) out.push_back(e->d_name);
    }
    closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> listFiles(const std::string& path) {
    std::vector<std::string> out;
    DIR* d = opendir(path.c_str());
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        std::string full = path + "/" + e->d_name;
        struct stat st;
        if (stat(full.c_str(), &st) == 0 && S_ISREG(st.st_mode)) out.push_back(e->d_name);
    }
    closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

bool loadInstalledMap(const std::string& folderName, InstalledMap& out) {
    out.folderName = folderName;
    out.folderPath = std::string(kMapsDir) + "/" + folderName;
    std::string metaPath = out.folderPath + "/metadata.json";
    std::string objectsPath = out.folderPath + "/objects.phxmo";
    std::vector<std::uint8_t> metaBytes = readWholeFile(metaPath);
    std::vector<std::uint8_t> objectsBytes = readWholeFile(objectsPath);
    if (metaBytes.empty() || objectsBytes.empty()) return false;
    std::string metaText(metaBytes.begin(), metaBytes.end());
    std::string err;
    if (!parsePhxmMetadataJson(metaText, out.meta, &err)) return false;
    if (!parsePhxmo(objectsBytes.data(), objectsBytes.size(), out.notes, &err)) return false;
    out.noteCount = out.notes.size();
    out.audioPath.clear();
    for (const auto& f : listFiles(out.folderPath)) {
        std::string lower = f;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower.rfind("audio.", 0) == 0 ||
            lower.size() >= 4 && (lower.compare(lower.size() - 4, 4, ".mp3") == 0 ||
                                  lower.compare(lower.size() - 4, 4, ".ogg") == 0 ||
                                  lower.compare(lower.size() - 4, 4, ".wav") == 0)) {
            out.audioPath = out.folderPath + "/" + f;
            break;
        }
    }
    return true;
}

std::vector<InstalledMap> scanInstalledMaps() {
    std::vector<InstalledMap> out;
    for (const auto& dir : listSubdirs(kMapsDir)) {
        InstalledMap m;
        if (loadInstalledMap(dir, m)) {
            m.notes.clear();
            m.notes.shrink_to_fit();
            out.push_back(std::move(m));
        }
    }
    std::sort(out.begin(), out.end(), [](const InstalledMap& a, const InstalledMap& b) {
        return a.meta.title < b.meta.title;
    });
    return out;
}

int processImports() {
    int installed = 0;
    for (const auto& name : listFiles(kImportDir)) {
        std::string lower = name;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        auto endsWith = [&](const char* suffix) {
            size_t n = std::strlen(suffix);
            return lower.size() >= n && lower.compare(lower.size() - n, n, suffix) == 0;
        };
        if (!endsWith(".rhm") && !endsWith(".sspm") && !endsWith(".phxm") && !endsWith(".txt")) {
            continue;
        }
        std::string path = std::string(kImportDir) + "/" + name;
        std::vector<std::uint8_t> bytes = readWholeFile(path);
        if (bytes.empty()) continue;
        MapData map;
        std::string err;
        if (!parseMapBytes(bytes.data(), bytes.size(), name, map, &err)) continue;
        if (installMapData(map)) {
            std::remove(path.c_str());
            ++installed;
        }
    }
    return installed;
}

void ensureDirs() {
    makeDir("sdmc:/3ds");
    makeDir(kRoot);
    makeDir(kMapsDir);
    makeDir(kImportDir);
    makeDir(kSkinsDir);
}

float textWidthPx(C2D_Font font, const std::string& text, float scale) {
    if (text.empty()) return 0.0f;
    static std::unordered_map<std::string, std::unordered_map<int, float>> widthCache;
    int scaleKey = static_cast<int>(scale * 1000.0f + 0.5f);
    auto cacheIt = widthCache.find(text);
    if (cacheIt != widthCache.end()) {
        auto scaleIt = cacheIt->second.find(scaleKey);
        if (scaleIt != cacheIt->second.end()) return scaleIt->second;
    }
    static C2D_TextBuf scratch = C2D_TextBufNew(4096);
    float w;
    if (!scratch) {
        w = static_cast<float>(text.size()) * 8.0f * scale;
    } else {
        C2D_TextBufClear(scratch);
        C2D_Text t;
        C2D_TextFontParse(&t, font, scratch, text.c_str());
        float h = 0.0f;
        w = 0.0f;
        C2D_TextGetDimensions(&t, scale, scale, &w, &h);
        if (w <= 0.0f) w = static_cast<float>(text.size()) * 8.0f * scale;
    }
    if (widthCache.size() > 4000) widthCache.clear();
    widthCache[text][scaleKey] = w;
    return w;
}

const C2D_Text* cachedText(C2D_Font font, const std::string& text) {
    static C2D_TextBuf cacheBuf = C2D_TextBufNew(8192);
    static std::unordered_map<std::string, C2D_Text> cache;
    if (text.empty()) {
        static const C2D_Text emptyText{};
        return &emptyText;
    }
    auto it = cache.find(text);
    if (it != cache.end()) return &it->second;
    if (!cacheBuf || cache.size() >= 240) {
        cache.clear();
        if (cacheBuf) C2D_TextBufClear(cacheBuf);
    }
    C2D_Text t;
    const char* stop = cacheBuf ? C2D_TextFontParse(&t, font, cacheBuf, text.c_str()) : nullptr;
    if ((!stop || *stop != '\0') && cacheBuf) {
        cache.clear();
        C2D_TextBufClear(cacheBuf);
        stop = C2D_TextFontParse(&t, font, cacheBuf, text.c_str());
        (void)stop;
    }
    C2D_TextOptimize(&t);
    auto inserted = cache.emplace(text, t);
    return &inserted.first->second;
}

void drawText(C2D_Font font, C2D_TextBuf buf, float x, float y, float scale, u32 color,
              const std::string& text, float maxWidth = 1e9f) {
    (void)buf;
    float useScale = scale;
    const std::string* drawn = &text;
    std::string shown;
    float w = textWidthPx(font, text, useScale);
    if (w > maxWidth && w > 0.0f) {
        float shrunk = scale * (maxWidth / w);
        if (shrunk >= 0.34f) {
            useScale = shrunk;
        } else {
            useScale = std::max(0.34f, shrunk);
            shown = text;
            while (shown.size() > 3 && textWidthPx(font, shown + "...", useScale) > maxWidth) {
                shown.pop_back();
            }
            shown += "...";
            drawn = &shown;
        }
    }
    const C2D_Text* c2dText = cachedText(font, *drawn);
    C2D_DrawText(c2dText, C2D_WithColor, x, y, 0.5f, useScale, useScale, color);
}

void drawTextRight(C2D_Font font, C2D_TextBuf buf, float rightX, float y, float scale, u32 color,
                   const std::string& text, float maxWidth = 1e9f) {
    float w = textWidthPx(font, text, scale);
    float useScale = scale;
    if (w > maxWidth && w > 0.0f) useScale = std::max(0.34f, scale * (maxWidth / w));
    w = textWidthPx(font, text, useScale);
    drawText(font, buf, rightX - w, y, useScale, color, text, maxWidth);
}

void drawRectOutline(float x, float y, float w, float h, float z, u32 color, float t = 2.0f) {
    C2D_DrawRectSolid(x, y, z, w, t, color);
    C2D_DrawRectSolid(x, y + h - t, z, w, t, color);
    C2D_DrawRectSolid(x, y, z, t, h, color);
    C2D_DrawRectSolid(x + w - t, y, z, t, h, color);
}

u32 lerpColor(u32 a, u32 b, float t) {
    int r0 = static_cast<int>(a & 0xFFu), g0 = static_cast<int>((a >> 8) & 0xFFu),
        b0 = static_cast<int>((a >> 16) & 0xFFu), a0 = static_cast<int>((a >> 24) & 0xFFu);
    int r1 = static_cast<int>(b & 0xFFu), g1 = static_cast<int>((b >> 8) & 0xFFu),
        b1 = static_cast<int>((b >> 16) & 0xFFu), a1 = static_cast<int>((b >> 24) & 0xFFu);
    auto mix = [&](int u, int v) {
        return static_cast<u8>(u + static_cast<int>(static_cast<float>(v - u) * t + 0.5f));
    };
    return C2D_Color32(mix(r0, r1), mix(g0, g1), mix(b0, b1), mix(a0, a1));
}

void drawVerticalGradient(float w, float h, float z, u32 top, u32 bottom, int bands = 8) {
    if (bands < 1) bands = 1;
    float bh = h / static_cast<float>(bands);
    for (int i = 0; i < bands; ++i) {
        float t = bands == 1 ? 0.0f : static_cast<float>(i) / static_cast<float>(bands - 1);
        C2D_DrawRectSolid(0, static_cast<float>(i) * bh, z, w, bh + 1.0f, lerpColor(top, bottom, t));
    }
}

void drawRoundedRect(float x, float y, float w, float h, float z, u32 color, float radius) {
    if (w <= 0.0f || h <= 0.0f) return;
    float r = std::min(radius, std::min(w, h) * 0.5f);
    if (r < 0.5f) {
        C2D_DrawRectSolid(x, y, z, w, h, color);
        return;
    }
    C2D_DrawRectSolid(x + r, y, z, w - 2.0f * r, h, color);
    C2D_DrawRectSolid(x, y + r, z, w, h - 2.0f * r, color);
    C2D_DrawCircleSolid(x + r, y + r, z, r, color);
    C2D_DrawCircleSolid(x + w - r, y + r, z, r, color);
    C2D_DrawCircleSolid(x + r, y + h - r, z, r, color);
    C2D_DrawCircleSolid(x + w - r, y + h - r, z, r, color);
}

void drawPanel(float x, float y, float w, float h, float z = 0.35f) {
    drawRoundedRect(x + 2.0f, y + 3.0f, w, h, z - 0.005f, C2D_Color32(0x00, 0x00, 0x00, 0x59), 6.0f);
    drawRoundedRect(x - 1.0f, y - 1.0f, w + 2.0f, h + 2.0f, z, C2D_Color32(0x3A, 0x3A, 0x50, 0xFF), 7.0f);
    drawRoundedRect(x, y, w, h, z + 0.005f, C2D_Color32(0x1C, 0x1C, 0x28, 0xFF), 6.0f);
}

void drawHollowCircle(float cx, float cy, float z, float radius, float thickness, u32 color,
                      int segCap = 64) {
    if (radius < 1.0f) radius = 1.0f;
    if (thickness < 1.0f) thickness = 1.0f;
    if (thickness > radius * 0.85f) thickness = radius * 0.85f;
    float inner = radius - thickness;
    if (inner < 0.5f) {
        C2D_DrawCircleSolid(cx, cy, z, radius, color);
        return;
    }
    int segments = std::max(12, std::min(segCap, static_cast<int>(radius * 2.0f)));
    struct UnitPoint {
        float c, s;
    };
    static const std::array<UnitPoint, 256> kUnit = [] {
        std::array<UnitPoint, 256> t{};
        const float pi = 3.14159265f;
        for (int i = 0; i < 256; ++i) {
            float a = static_cast<float>(i) / 256.0f * 2.0f * pi;
            t[i].c = std::cos(a);
            t[i].s = std::sin(a);
        }
        return t;
    }();
    for (int i = 0; i < segments; ++i) {
        const UnitPoint& p0 = kUnit[static_cast<size_t>(i * 256 / segments)];
        const UnitPoint& p1 = kUnit[static_cast<size_t>(((i + 1) * 256 / segments) % 256)];
        float ox0 = cx + p0.c * radius, oy0 = cy + p0.s * radius;
        float ox1 = cx + p1.c * radius, oy1 = cy + p1.s * radius;
        float ix0 = cx + p0.c * inner, iy0 = cy + p0.s * inner;
        float ix1 = cx + p1.c * inner, iy1 = cy + p1.s * inner;
        C2D_DrawTriangle(ox0, oy0, color, ox1, oy1, color, ix1, iy1, color, z);
        C2D_DrawTriangle(ox0, oy0, color, ix1, iy1, color, ix0, iy0, color, z);
    }
}

CursorConfig makeCursorConfig(const Settings& s) {
    CursorConfig cfg;
    cfg.absolute = s.absoluteInput;
    cfg.sensitivity = static_cast<float>(s.sensitivity);
    cfg.absoluteSensitivity = static_cast<float>(s.absoluteSensitivity);
    cfg.cursorDrift = s.cursorDrift;
    cfg.fov = static_cast<float>(s.fov);
    cfg.calibX0 = static_cast<float>(std::clamp(s.tabletCenterX - s.tabletWidth / 2.0, 0.0, 1.0));
    cfg.calibX1 = static_cast<float>(std::clamp(s.tabletCenterX + s.tabletWidth / 2.0, 0.0, 1.0));
    cfg.calibY0 = static_cast<float>(std::clamp(s.tabletCenterY - s.tabletHeight / 2.0, 0.0, 1.0));
    cfg.calibY1 = static_cast<float>(std::clamp(s.tabletCenterY + s.tabletHeight / 2.0, 0.0, 1.0));
    if (cfg.calibX1 - cfg.calibX0 < 0.05f) cfg.calibX1 = std::min(1.0f, cfg.calibX0 + 0.05f);
    if (cfg.calibY1 - cfg.calibY0 < 0.05f) cfg.calibY1 = std::min(1.0f, cfg.calibY0 + 0.05f);
    return cfg;
}

void tabletRectPx(const Settings& s, float screenW, float screenH, float& x, float& y, float& w, float& h) {
    w = screenW * static_cast<float>(std::clamp(s.tabletWidth, 0.05, 1.0));
    h = screenH * static_cast<float>(std::clamp(s.tabletHeight, 0.05, 1.0));
    float cx = screenW * static_cast<float>(std::clamp(s.tabletCenterX, 0.0, 1.0));
    float cy = screenH * static_cast<float>(std::clamp(s.tabletCenterY, 0.0, 1.0));
    x = std::clamp(cx - w / 2.0f, 0.0f, std::max(0.0f, screenW - w));
    y = std::clamp(cy - h / 2.0f, 0.0f, std::max(0.0f, screenH - h));
}

bool loadSettings(Settings& s) {
    std::vector<std::uint8_t> bytes = readWholeFile(std::string(kRoot) + "/settings.json");
    if (bytes.empty()) return false;
    std::string text(bytes.begin(), bytes.end());
    JsonValue v;
    std::string err;
    if (!parseJson(text, v, &err)) return false;
    auto num = [&](const char* key, double& dst) {
        const JsonValue* p = v.find(key);
        if (p) dst = p->asNumber();
    };
    num("sensitivity", s.sensitivity);
    num("absoluteSensitivity", s.absoluteSensitivity);
    num("tabletCenterX", s.tabletCenterX);
    num("tabletCenterY", s.tabletCenterY);
    num("tabletWidth", s.tabletWidth);
    num("tabletHeight", s.tabletHeight);
    num("fov", s.fov);
    num("noteSize", s.noteSize);
    num("cursorScale", s.cursorScale);
    num("cameraParallax", s.cameraParallax);
    num("localOffsetMs", s.localOffsetMs);
    num("approachRate", s.approachRate);
    num("approachDistance", s.approachDistance);
    if (const JsonValue* p = v.find("noteColorIndex")) s.noteColorIndex = static_cast<int>(p->asNumber());
    if (const JsonValue* p = v.find("bgColorIndex")) s.bgColorIndex = static_cast<int>(p->asNumber());
    if (const JsonValue* p = v.find("absoluteInput")) {
        if (p->type == JsonValue::Type::Bool) s.absoluteInput = p->boolean;
    }
    if (const JsonValue* p = v.find("displayFps")) {
        if (p->type == JsonValue::Type::Bool) s.displayFps = p->boolean;
    }
    if (const JsonValue* p = v.find("noFail")) {
        if (p->type == JsonValue::Type::Bool) s.noFail = p->boolean;
    }
    auto loadBool = [&](const char* key, bool& dst) {
        const JsonValue* p = v.find(key);
        if (p && p->type == JsonValue::Type::Bool) dst = p->boolean;
    };
    loadBool("enableHitSound", s.enableHitSound);
    loadBool("enableMissSound", s.enableMissSound);
    loadBool("gridGuides", s.gridGuides);
    loadBool("hitPopups", s.hitPopups);
    loadBool("missPopups", s.missPopups);
    s.sensitivity = std::clamp(s.sensitivity, 0.05, 2.5);
    s.absoluteSensitivity = std::clamp(s.absoluteSensitivity, 0.2, 3.0);
    s.tabletCenterX = std::clamp(s.tabletCenterX, 0.15, 0.85);
    s.tabletCenterY = std::clamp(s.tabletCenterY, 0.15, 0.85);
    s.tabletWidth = std::clamp(s.tabletWidth, 0.3, 1.0);
    s.tabletHeight = std::clamp(s.tabletHeight, 0.3, 1.0);
    s.noteSize = std::clamp(s.noteSize, 0.3, 2.0);
    s.cameraParallax = std::clamp(s.cameraParallax, 0.0, 1.0);
    s.localOffsetMs = std::clamp(s.localOffsetMs, -500.0, 500.0);
    s.approachRate = std::clamp(s.approachRate, 0.1, 100.0);
    s.approachDistance = std::clamp(s.approachDistance, 1.0, 100.0);
    s.noteColorIndex = wrapIndex(s.noteColorIndex, kNoteColorCount);
    s.bgColorIndex = wrapIndex(s.bgColorIndex, kBgColorCount);
    return true;
}

void saveSettings(const Settings& s) {
    JsonValue v;
    v.type = JsonValue::Type::Object;
    auto num = [&](const char* key, double val) {
        JsonValue n;
        n.type = JsonValue::Type::Number;
        n.number = val;
        v.object.emplace_back(key, n);
    };
    num("sensitivity", s.sensitivity);
    num("absoluteSensitivity", s.absoluteSensitivity);
    num("tabletCenterX", s.tabletCenterX);
    num("tabletCenterY", s.tabletCenterY);
    num("tabletWidth", s.tabletWidth);
    num("tabletHeight", s.tabletHeight);
    num("fov", s.fov);
    num("noteSize", s.noteSize);
    num("cursorScale", s.cursorScale);
    num("noteColorIndex", s.noteColorIndex);
    num("bgColorIndex", s.bgColorIndex);
    num("cameraParallax", s.cameraParallax);
    num("localOffsetMs", s.localOffsetMs);
    num("approachRate", s.approachRate);
    num("approachDistance", s.approachDistance);
    JsonValue b;
    b.type = JsonValue::Type::Bool;
    b.boolean = s.absoluteInput;
    v.object.emplace_back("absoluteInput", b);
    JsonValue fb;
    fb.type = JsonValue::Type::Bool;
    fb.boolean = s.displayFps;
    v.object.emplace_back("displayFps", fb);
    JsonValue nb;
    nb.type = JsonValue::Type::Bool;
    nb.boolean = s.noFail;
    v.object.emplace_back("noFail", nb);
    auto putBool = [&](const char* key, bool val) {
        JsonValue bv;
        bv.type = JsonValue::Type::Bool;
        bv.boolean = val;
        v.object.emplace_back(key, bv);
    };
    putBool("enableHitSound", s.enableHitSound);
    putBool("enableMissSound", s.enableMissSound);
    putBool("gridGuides", s.gridGuides);
    putBool("hitPopups", s.hitPopups);
    putBool("missPopups", s.missPopups);
    writeTextFile(std::string(kRoot) + "/settings.json", jsonStringify(v));
}

void adjustSettingsRow(Settings& s, int page, int row, int dir) {
    if (page == 1) {
        switch (row) {
            case 0: s.approachRate = std::clamp(s.approachRate + dir * 1.0, 0.1, 100.0); break;
            case 1: s.approachDistance = std::clamp(s.approachDistance + dir * 1.0, 1.0, 100.0); break;
            case 2: s.localOffsetMs = std::clamp(s.localOffsetMs + dir * 5.0, -500.0, 500.0); break;
            case 3: s.cameraParallax = std::clamp(s.cameraParallax + dir * 0.05, 0.0, 1.0); break;
            case 4: s.noFail = !s.noFail; break;
            case 5: s.enableHitSound = !s.enableHitSound; break;
            case 6: s.enableMissSound = !s.enableMissSound; break;
            case 7: s.displayFps = !s.displayFps; break;
            case 8: s.gridGuides = !s.gridGuides; break;
            case 9: s.hitPopups = !s.hitPopups; break;
            case 10: s.missPopups = !s.missPopups; break;
            default: break;
        }
        return;
    }
    switch (row) {
        case 0: s.absoluteInput = !s.absoluteInput; break;
        case 1: s.sensitivity = std::clamp(s.sensitivity + dir * 0.05, 0.05, 2.5); break;
        case 2: s.absoluteSensitivity = std::clamp(s.absoluteSensitivity + dir * 0.05, 0.2, 3.0); break;
        case 3: s.tabletWidth = std::clamp(s.tabletWidth + dir * 0.05, 0.3, 1.0); break;
        case 4: s.tabletHeight = std::clamp(s.tabletHeight + dir * 0.05, 0.3, 1.0); break;
        case 5: s.tabletCenterX = std::clamp(s.tabletCenterX + dir * 0.02, 0.15, 0.85); break;
        case 6: s.tabletCenterY = std::clamp(s.tabletCenterY + dir * 0.02, 0.15, 0.85); break;
        case 7: s.noteSize = std::clamp(s.noteSize + dir * 0.05, 0.3, 2.0); break;
        case 8: s.noteColorIndex = wrapIndex(s.noteColorIndex + dir, kNoteColorCount); break;
        case 9: s.bgColorIndex = wrapIndex(s.bgColorIndex + dir, kBgColorCount); break;
        case 10: if (dir > 0) s = Settings{}; break;
        default: break;
    }
}

std::string settingsValueText(const Settings& s, int page, int row) {
    char buf[96];
    auto onOff = [](bool v) { return v ? "On" : "Off"; };
    if (page == 1) {
        switch (row) {
            case 0: std::snprintf(buf, sizeof(buf), "%.0f", s.approachRate); return buf;
            case 1: std::snprintf(buf, sizeof(buf), "%.0f", s.approachDistance); return buf;
            case 2: std::snprintf(buf, sizeof(buf), "%+d ms", static_cast<int>(s.localOffsetMs)); return buf;
            case 3: std::snprintf(buf, sizeof(buf), "%.2f", s.cameraParallax); return buf;
            case 4: return onOff(s.noFail);
            case 5: return onOff(s.enableHitSound);
            case 6: return onOff(s.enableMissSound);
            case 7: return onOff(s.displayFps);
            case 8: return onOff(s.gridGuides);
            case 9: return onOff(s.hitPopups);
            case 10: return onOff(s.missPopups);
            default: return "";
        }
    }
    switch (row) {
        case 0: return s.absoluteInput ? "Absolute" : "Relative";
        case 1: std::snprintf(buf, sizeof(buf), "%.2f", s.sensitivity); return buf;
        case 2: std::snprintf(buf, sizeof(buf), "%.2f", s.absoluteSensitivity); return buf;
        case 3: std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(s.tabletWidth * 100.0)); return buf;
        case 4: std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(s.tabletHeight * 100.0)); return buf;
        case 5: std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(s.tabletCenterX * 100.0)); return buf;
        case 6: std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(s.tabletCenterY * 100.0)); return buf;
        case 7: std::snprintf(buf, sizeof(buf), "%.2f", s.noteSize); return buf;
        case 8: return kNoteColors[wrapIndex(s.noteColorIndex, kNoteColorCount)].name;
        case 9: return kBgColors[wrapIndex(s.bgColorIndex, kBgColorCount)].name;
        case 10: return "A resets";
        default: return "";
    }
}

struct PlayState {
    const MapData* mapMeta = nullptr;
    const std::vector<Note>* notes = nullptr;
    AttemptStats stats;
    CursorMapper mapper{CursorConfig{}};
    std::vector<std::uint8_t> judged;
    double speed = 1.0;
    double progressMs = 0.0;
    u64 lastTickMs = 0;
    bool paused = false;
    double lastFlashTime = -10000.0;
    bool lastFlashHit = false;
    float lastFlashX = 0.0f;
    float lastFlashY = 0.0f;
    double lastErrorMs = 0.0;
    std::vector<Vec2f> trail;
    size_t firstIdx = 0;
    size_t drawFirst = 0;
    size_t drawEnd = 0;
    std::string audioPath;
    bool audioStarted = false;
    bool audioActive = false;

    void start(const InstalledMap& installed, const Settings& settings) {
        mapMeta = &installed.meta;
        notes = &installed.notes;
        stats.init(static_cast<std::uint32_t>(installed.notes.size()), speed, 1.0);
        judged.assign(installed.notes.size(), 0);
        firstIdx = 0;
        drawFirst = 0;
        drawEnd = 0;
        audioPath = installed.audioPath;
        audioStarted = false;
        audioActive = false;
        trail.clear();
        mapper.setConfig(makeCursorConfig(settings));
        mapper.reset();
        progressMs = speed * -1000.0 - settings.approachTimeSeconds() * 1000.0;
        lastTickMs = osGetTime();
        paused = false;
        lastFlashTime = -10000.0;
    }

    void advance(const Settings& settings) {
        u64 now = osGetTime();
        u64 delta = now >= lastTickMs ? now - lastTickMs : 0;
        lastTickMs = now;
        if (paused) return;
        progressMs += static_cast<double>(delta) * speed;
        (void)settings;
    }

    bool finished() const {
        double endMs = static_cast<double>(mapMeta ? mapMeta->lengthMs : 0) + 1000.0;
        return progressMs > endMs;
    }

    void judgeNotes(const Settings& settings) {
        Vec2f cursor = mapper.cursor();
        size_t n = notes->size();
        double eff = progressMs + settings.localOffsetMs;
        double window = static_cast<double>(kHitWindowMs) * speed;
        while (firstIdx < n && judged[firstIdx]) ++firstIdx;
        for (size_t i = firstIdx; i < n; ++i) {
            const Note& note = (*notes)[i];
            if (static_cast<double>(note.millisecond) > eff + window) break;
            if (judged[i]) continue;
            bool inTime = eff >= static_cast<double>(note.millisecond) - window;
            if (inTime && cursorHitsNote(cursor.x, cursor.y, note)) {
                judged[i] = 1;
                stats.onHit(static_cast<int>(i), eff, note);
                lastFlashTime = progressMs;
                lastFlashHit = true;
                lastFlashX = note.x;
                lastFlashY = note.y;
                lastErrorMs = stats.lastErrorMs;
                playHitSfx();
            } else if (isPastHitWindow(note.millisecond, eff, speed)) {
                judged[i] = 1;
                stats.onMiss(static_cast<int>(i));
                lastFlashTime = progressMs;
                lastFlashHit = false;
                lastFlashX = note.x;
                lastFlashY = note.y;
                lastErrorMs = 0.0;
                playMissSfx();
            }
        }
        while (firstIdx < n && judged[firstIdx]) ++firstIdx;
    }
};

} // namespace

int main() {
    Settings settings;
    gfxInitDefault();
    gfxSet3D(true);
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    ndspInit();
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    sfxInit();

    ensureDirs();
    loadSettings(settings);
    processImports();
    std::vector<InstalledMap> maps = scanInstalledMaps();

    C3D_RenderTarget* top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget* topRight = C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT);
    C3D_RenderTarget* bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    C2D_Font font = nullptr;
    C2D_TextBuf textBuf = C2D_TextBufNew(8192);

    Screen screen = Screen::Menu;
    bool quitApp = false;
    int selected = 0;
    int menuFirstRow = 0;
    bool deleteArmed = false;
    PlayState play;
    MusicPlayer music;
    InstalledMap loadedMap;
    C3D_Tex coverTex;
    bool coverTexReady = false;
    std::string coverTexPath;
    Tex3DS_SubTexture coverSub{};
    std::string coverCacheFolder;
    std::string coverCachePath;
    bool coverCacheValid = false;
    long frameCounter = 0;
    std::string statusLine = maps.empty() ? "No maps installed. R: online maps, X: import."
                                          : "Select a map, press A to play. R: online maps.";
    BeatmapListPage onlinePage;
    bool onlineLoaded = false;
    bool showOnline = false;
    int settingsRow = 0;
    int settingsPage = 0;
    std::string searchText;
    int starPreset = 0;
    std::vector<int> localView;

    auto currentPreset = [&]() -> const StarPreset& {
        return kStarPresets[wrapIndex(starPreset, kStarPresetCount)];
    };
    auto rebuildLocalView = [&]() {
        localView.clear();
        std::string q = lowerCopy(searchText);
        const StarPreset& p = currentPreset();
        for (size_t i = 0; i < maps.size(); ++i) {
            if (mapMatchesFilter(maps[i], q, p.minStars, p.maxStars))
                localView.push_back(static_cast<int>(i));
        }
        if (!showOnline) {
            if (selected >= static_cast<int>(localView.size()))
                selected = localView.empty() ? 0 : static_cast<int>(localView.size()) - 1;
            if (selected < 0) selected = 0;
        }
    };
    auto filterStatusText = [&]() {
        std::string s = std::string("Stars: ") + currentPreset().label;
        if (!searchText.empty()) s += "  Search: '" + searchText + "'";
        return s;
    };
    auto refetchOnline = [&]() {
        const StarPreset& p = currentPreset();
        BeatmapListPage page;
        std::string msg;
        if (fetchOnlineBeatmaps(1, searchText, p.minStars, p.maxStars, page, msg)) {
            onlinePage = std::move(page);
            selected = 0;
        }
        statusLine = msg;
    };
    auto applyFilterChange = [&]() {
        if (showOnline && onlineLoaded) {
            refetchOnline();
        } else {
            rebuildLocalView();
            statusLine = filterStatusText();
        }
    };
    std::string kbDraft;
    bool kbShift = false;
    int kbRow = 1;
    int kbCol = 0;
    auto kbKeys = [&]() {
        std::vector<KbKey> keys;
        const float margin = 4.0f, gap = 2.0f, availW = 312.0f;
        const float rowY0 = 38.0f, keyH = 30.0f, rowGap = 4.0f;
        auto letterRow = [&](int r, const char* letters) {
            int n = static_cast<int>(std::strlen(letters));
            float kw = (availW - (n - 1) * gap) / n;
            float y = rowY0 + r * (keyH + rowGap);
            for (int i = 0; i < n; ++i) {
                char c = letters[i];
                char resolved = kbShift ? c : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                keys.push_back(KbKey{margin + i * (kw + gap), y, kw, keyH,
                                     std::string(1, resolved), 0, resolved});
            }
        };
        letterRow(0, "1234567890");
        letterRow(1, "QWERTYUIOP");
        letterRow(2, "ASDFGHJKL");
        {
            float y = rowY0 + 3 * (keyH + rowGap);
            float sideW = 46.0f;
            float kw = (availW - 2 * sideW - 8 * gap) / 7.0f;
            float x = margin;
            keys.push_back(KbKey{x, y, sideW, keyH, kbShift ? "SHIFT" : "shift", 1, 0});
            x += sideW + gap;
            const char* letters = "ZXCVBNM";
            for (int i = 0; i < 7; ++i) {
                char c = letters[i];
                char resolved = kbShift ? c : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                keys.push_back(KbKey{x, y, kw, keyH, std::string(1, resolved), 0, resolved});
                x += kw + gap;
            }
            keys.push_back(KbKey{x, y, sideW, keyH, "DEL", 2, 0});
        }
        {
            float y = rowY0 + 4 * (keyH + rowGap);
            float x = margin;
            keys.push_back(KbKey{x, y, 140.0f, keyH, "Space", 4, ' '});
            x += 140.0f + gap;
            keys.push_back(KbKey{x, y, 80.0f, keyH, "Clear", 3, 0});
            x += 80.0f + gap;
            keys.push_back(KbKey{x, y, 80.0f, keyH, "Done", 5, 0});
        }
        return keys;
    };
    auto pressKbKey = [&](const KbKey& k) {
        switch (k.action) {
            case 0:
                if (kbDraft.size() < 32) kbDraft.push_back(k.ch);
                break;
            case 1: kbShift = !kbShift; break;
            case 2:
                while (!kbDraft.empty() &&
                       (static_cast<unsigned char>(kbDraft.back()) & 0xC0) == 0x80)
                    kbDraft.pop_back();
                if (!kbDraft.empty()) kbDraft.pop_back();
                break;
            case 3: kbDraft.clear(); break;
            case 4:
                if (kbDraft.size() < 32) kbDraft.push_back(' ');
                break;
            case 5:
                searchText = kbDraft;
                selected = 0;
                screen = Screen::Menu;
                applyFilterChange();
                break;
            default: break;
        }
    };
    auto enterSearch = [&]() {
        kbDraft = searchText;
        kbShift = false;
        kbRow = 1;
        kbCol = 0;
        screen = Screen::Search;
    };
    rebuildLocalView();

    const float topW = 400.0f;
    const float topH = 240.0f;
    const float bottomW = 320.0f;
    const float bottomH = 240.0f;
    const float centerX = topW / 2.0f;
    const float centerY = topH / 2.0f + 12.0f;
    const float pxPerWorld = 66.0f;
    const float camZ = 3.75f;

    float eyeShiftNow = 0.0f;
    float parX = 0.0f;
    float parY = 0.0f;
    auto project = [&](float wx, float wy, float wz, float& sx, float& sy, float& scale) {
        float persp = camZ / (camZ - wz);
        scale = persp;
        sx = centerX + wx * pxPerWorld * persp + (eyeShiftNow + parX) * persp;
        // Uniform scale on both axes: the playfield stays square.
        sy = centerY - wy * pxPerWorld * persp + parY * persp;
    };

    double fpsSmooth = 60.0;
    u64 lastFrameMs = osGetTime();

    while (aptMainLoop() && !quitApp) {
        ++frameCounter;
        {
            u64 nowMs = osGetTime();
            u64 dtMs = nowMs >= lastFrameMs ? nowMs - lastFrameMs : 0;
            lastFrameMs = nowMs;
            if (dtMs > 0) {
                double inst = 1000.0 / static_cast<double>(dtMs);
                fpsSmooth = fpsSmooth * 0.9 + inst * 0.1;
            }
        }
        hidScanInput();
        u32 down = hidKeysDown();
        u32 held = hidKeysHeld();
        touchPosition touch;
        hidTouchRead(&touch);

        if (down & KEY_START) {
            if (screen == Screen::Play) {
                play.paused = !play.paused;
                music.setPaused(play.paused);
            } else if (screen == Screen::Settings) {
                screen = Screen::Menu;
            } else if (screen == Screen::Search) {
                searchText = kbDraft;
                selected = 0;
                screen = Screen::Menu;
                applyFilterChange();
            } else {
                quitApp = true;
            }
        }
        if (down & KEY_B) {
            if (screen == Screen::Play) {
                if (play.paused) {
                    music.stop();
                    play.audioStarted = false;
                    play.audioActive = false;
                    screen = Screen::Menu;
                    statusLine = "Back to menu.";
                } else {
                    play.paused = true;
                    music.setPaused(true);
                }
            } else if (screen == Screen::Search) {
                screen = Screen::Menu;
                statusLine = "Search cancelled.";
            } else if (screen == Screen::Results || screen == Screen::Settings) {
                music.stop();
                play.audioStarted = false;
                play.audioActive = false;
                screen = Screen::Menu;
                statusLine = "Back to menu.";
            }
        }

        if (screen == Screen::Menu) {
            int listCount = (showOnline && onlineLoaded)
                                ? static_cast<int>(onlinePage.beatmaps.size())
                                : static_cast<int>(localView.size());
            if (down & KEY_UP) {
                if (selected > 0) --selected;
                deleteArmed = false;
            }
            if (down & KEY_DOWN) {
                if (selected + 1 < listCount) ++selected;
                deleteArmed = false;
            }
            if (down & KEY_LEFT) {
                starPreset = wrapIndex(starPreset - 1, kStarPresetCount);
                applyFilterChange();
            }
            if (down & KEY_RIGHT) {
                starPreset = wrapIndex(starPreset + 1, kStarPresetCount);
                applyFilterChange();
            }
            if (down & KEY_ZR) {
                enterSearch();
            }
            if (down & KEY_ZL) {
                searchText.clear();
                starPreset = 0;
                selected = 0;
                applyFilterChange();
                statusLine = "Filter cleared.";
            }
            if (down & KEY_TOUCH) {
                if (touch.py >= 206) {
                    if (touch.px < 160) {
                        enterSearch();
                    } else {
                        starPreset = wrapIndex(starPreset + 1, kStarPresetCount);
                        applyFilterChange();
                    }
                } else {
                    int row = static_cast<int>((touch.py - kMenuRowY) / kMenuRowH);
                    int tapped = menuFirstRow + row;
                    if (touch.py >= kMenuRowY && tapped >= 0 && tapped < listCount) {
                        selected = tapped;
                    }
                }
            }
            if (down & KEY_R) {
                std::string msg;
                const StarPreset& p = currentPreset();
                if (fetchOnlineBeatmaps(1, searchText, p.minStars, p.maxStars, onlinePage, msg)) {
                    onlineLoaded = true;
                    showOnline = true;
                    selected = 0;
                }
                statusLine = msg;
            }
            if (down & KEY_SELECT) {
                screen = Screen::Settings;
            }
            if (down & KEY_L) {
                showOnline = false;
                selected = 0;
            }
            if (down & KEY_A) {
                if (showOnline && onlineLoaded) {
                    if (selected >= 0 && selected < static_cast<int>(onlinePage.beatmaps.size())) {
                        std::string msg;
                        if (downloadBeatmapToImport(onlinePage.beatmaps[static_cast<size_t>(selected)], msg)) {
                            int imported = processImports();
                            maps = scanInstalledMaps();
                            rebuildLocalView();
                            statusLine = msg + " imported=" + std::to_string(imported) +
                                         " maps=" + std::to_string(maps.size());
                        } else {
                            statusLine = msg;
                        }
                    }
                } else if (selected >= 0 && selected < static_cast<int>(localView.size())) {
                    InstalledMap reloaded;
                    if (loadInstalledMap(maps[static_cast<size_t>(localView[static_cast<size_t>(selected)])].folderName, reloaded)) {
                        loadedMap = std::move(reloaded);
                        play = PlayState{};
                        play.start(loadedMap, settings);
                        // Open + pre-decode music during the approach
                        // lead-in; begin() releases it at song-time 0.
                        play.audioActive =
                            !loadedMap.audioPath.empty() && music.start(loadedMap.audioPath);
                        screen = Screen::Play;
                    } else {
                        statusLine = "Failed to load selected map.";
                    }
                }
            }
            if ((down & KEY_Y) && !showOnline && selected >= 0 &&
                selected < static_cast<int>(localView.size())) {
                if (!deleteArmed) {
                    deleteArmed = true;
                    statusLine = "Press Y again to delete selected map.";
                } else {
                    int victimIdx = localView[static_cast<size_t>(selected)];
                    std::string dir = maps[static_cast<size_t>(victimIdx)].folderPath;
                    for (const auto& f : listFiles(dir)) {
                        std::remove((dir + "/" + f).c_str());
                    }
                    rmdir(dir.c_str());
                    maps.erase(maps.begin() + victimIdx);
                    rebuildLocalView();
                    deleteArmed = false;
                    statusLine = "Map deleted.";
                }
            }
            if (down & KEY_X) {
                showOnline = false;
                int imported = processImports();
                maps = scanInstalledMaps();
                rebuildLocalView();
                statusLine = imported > 0 ? "Imported map(s)." : "Nothing new to import.";
            }
        } else if (screen == Screen::Settings) {
            if (down & KEY_L) {
                if (settingsPage > 0) --settingsPage;
                settingsRow = 0;
            }
            if (down & KEY_R) {
                if (settingsPage < 1) ++settingsPage;
                settingsRow = 0;
            }
            if (down & KEY_UP) {
                if (settingsRow > 0) --settingsRow;
            }
            if (down & KEY_DOWN) {
                if (settingsRow < kSettingsRows - 1) ++settingsRow;
            }
            if (down & KEY_LEFT) {
                adjustSettingsRow(settings, settingsPage, settingsRow, -1);
                saveSettings(settings);
            }
            if (down & KEY_RIGHT) {
                adjustSettingsRow(settings, settingsPage, settingsRow, 1);
                saveSettings(settings);
            }
            if (down & KEY_A) {
                adjustSettingsRow(settings, settingsPage, settingsRow, 1);
                saveSettings(settings);
            }
            if (down & KEY_TOUCH) {
                int row = static_cast<int>((touch.py - kSetRowY) / kSetRowH);
                if (row >= 0 && row < kSettingsRows && touch.py >= kSetRowY) {
                    settingsRow = row;
                    if (touch.px > 276) {
                        adjustSettingsRow(settings, settingsPage, row, 1);
                        saveSettings(settings);
                    } else if (touch.px >= 236) {
                        adjustSettingsRow(settings, settingsPage, row, -1);
                        saveSettings(settings);
                    }
                }
            }
        } else if (screen == Screen::Search) {
            auto keys = kbKeys();
            auto flatIndex = [&](int r, int c) {
                int idx = c;
                for (int i = 0; i < r; ++i) idx += kKbRowCounts[i];
                return idx;
            };
            if (down & KEY_UP) {
                if (kbRow > 0) --kbRow;
                if (kbCol >= kKbRowCounts[kbRow]) kbCol = kKbRowCounts[kbRow] - 1;
            }
            if (down & KEY_DOWN) {
                if (kbRow < 4) ++kbRow;
                if (kbCol >= kKbRowCounts[kbRow]) kbCol = kKbRowCounts[kbRow] - 1;
            }
            if (down & KEY_LEFT) {
                if (kbCol > 0) --kbCol;
            }
            if (down & KEY_RIGHT) {
                if (kbCol + 1 < kKbRowCounts[kbRow]) ++kbCol;
            }
            if (down & KEY_A) {
                int idx = flatIndex(kbRow, kbCol);
                if (idx >= 0 && idx < static_cast<int>(keys.size())) pressKbKey(keys[static_cast<size_t>(idx)]);
            }
            if (down & KEY_TOUCH) {
                for (const KbKey& k : keys) {
                    if (static_cast<float>(touch.px) >= k.x && static_cast<float>(touch.px) < k.x + k.w &&
                        static_cast<float>(touch.py) >= k.y && static_cast<float>(touch.py) < k.y + k.h) {
                        pressKbKey(k);
                        break;
                    }
                }
            }
        } else if (screen == Screen::Play) {
            touchPosition t = touch;
            bool touching = (held & KEY_TOUCH) != 0;
            play.mapper.update(touching, static_cast<float>(t.px), static_cast<float>(t.py), bottomW, bottomH);
            play.trail.push_back(play.mapper.cursor());
            if (play.trail.size() > 14) play.trail.erase(play.trail.begin());
            play.advance(settings);
            sfxConfigure(settings.enableHitSound, settings.enableMissSound,
                         static_cast<float>(settings.volumeHitSound) / 100.0f,
                         static_cast<float>(settings.volumeMissSound) / 100.0f);
            if (!play.paused && !play.audioStarted && play.progressMs >= 0.0) {
                play.audioStarted = true;
                if (play.audioActive) music.begin();
            }
            if (play.audioStarted && frameCounter % 120 == 0) {
                char diag[900];
                std::snprintf(diag, sizeof(diag),
                              "audioActive=%d playing=%d eof=%d rate=%ld queuedFrames=%lu "
                              "samplePosFrames=%lu positionMs=%.1f progressMs=%.1f status=%s path=%s\n",
                              play.audioActive ? 1 : 0, music.playing() ? 1 : 0,
                              music.eof() ? 1 : 0, music.rate(),
                              static_cast<unsigned long>(music.queuedFrames()),
                              static_cast<unsigned long>(music.samplePosFrames()),
                              music.positionMs(), play.progressMs,
                              music.statusText().c_str(), play.audioPath.c_str());
                char diag2[256];
                std::snprintf(diag2, sizeof(diag2),
                              "bufs=[%d,%d,%d,%d] seqs=[%u,%u,%u,%u] curSeq=%u\n",
                              music.bufferStatus(0), music.bufferStatus(1),
                              music.bufferStatus(2), music.bufferStatus(3),
                              music.bufferSeq(0), music.bufferSeq(1), music.bufferSeq(2),
                              music.bufferSeq(3), music.waveSeq());
                writeTextFile("sdmc:/3ds/Rhythia3DS/audio_status.txt",
                              std::string(diag) + diag2 + music.threadDiag() + "\n");
            }
            if (!play.paused) {
                play.judgeNotes(settings);
                if (play.finished() || (play.stats.health <= 0.0 && !settings.noFail)) {
                    music.stop();
                    play.audioActive = false;
                    screen = Screen::Results;
                }
            }
        }

        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        {
            float slider3d = osGet3DSliderState();
            bool stereo = slider3d > 0.05f;
            float eyeSep = 5.0f * slider3d;
            int eyeCount = stereo ? 2 : 1;
            for (int eye = 0; eye < eyeCount; ++eye) {
                C3D_RenderTarget* eyeTarget = eye == 0 ? top : topRight;
                eyeShiftNow = eye == 0 ? -eyeSep : eyeSep;
                C2D_TextBufClear(textBuf);
                C2D_TargetClear(eyeTarget, screen == Screen::Play ? bgColorFor(settings)
                             : screen == Screen::Menu
                                 ? C2D_Color32(0x16, 0x0C, 0x10, 0xFF)
                                 : C2D_Color32(0x10, 0x10, 0x18, 0xFF));
                C2D_SceneBegin(eyeTarget);
                if (screen == Screen::Menu) {
                    drawVerticalGradient(topW, topH, 0.30f, C2D_Color32(0x20, 0x12, 0x18, 0xFF),
                                         C2D_Color32(0x10, 0x08, 0x0E, 0xFF), 8);
                } else if (screen == Screen::Settings || screen == Screen::Search) {
                    drawVerticalGradient(topW, topH, 0.30f, C2D_Color32(0x18, 0x18, 0x28, 0xFF),
                                         C2D_Color32(0x0C, 0x0C, 0x16, 0xFF), 8);
                }
        if (screen == Screen::Menu) {
            bool onlineList = showOnline && onlineLoaded;
            C2D_DrawRectSolid(0, 0, 0.35f, topW, 26, C2D_Color32(0x1C, 0x17, 0x19, 0xFF));
            C2D_DrawRectSolid(0, 26, 0.36f, topW, 2, noteColorFor(settings));
            drawText(font, textBuf, 10, 4, 0.65f, 0xFFFFFFFF, "Rhythia3DS", 170.0f);
            {
                std::string hdr = onlineList ? "ONLINE" : "LOCAL";
                if (starPreset != 0) hdr += std::string(" ") + currentPreset().label;
                if (!searchText.empty()) hdr += " '" + searchText + "'";
                drawTextRight(font, textBuf, 392, 6, 0.55f, 0xFFAAAAAA, hdr, 210.0f);
            }
            drawRoundedRect(7, 33, 180, 160, 0.38f, C2D_Color32(0x3A, 0x2A, 0x30, 0xFF), 8.0f);
            drawRoundedRect(8, 34, 178, 158, 0.39f, C2D_Color32(0x1C, 0x17, 0x19, 0xFF), 7.0f);
            C2D_DrawRectSolid(16, 42, 0.4f, 162, 82, C2D_Color32(0x2A, 0x12, 0x18, 0xFF));
            {
                std::string coverPath;
                if (!onlineList && selected >= 0 &&
                    selected < static_cast<int>(localView.size())) {
                    const InstalledMap& m = maps[static_cast<size_t>(localView[static_cast<size_t>(selected)])];
                    if (!coverCacheValid || coverCacheFolder != m.folderPath) {
                        coverCacheFolder = m.folderPath;
                        coverCachePath.clear();
                        for (const std::string& fn : listFiles(m.folderPath)) {
                            std::string lower = fn;
                            for (char& c : lower)
                                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                            if (lower.rfind("cover", 0) == 0 &&
                                lower.size() >= 4 && lower.compare(lower.size() - 4, 4, ".png") == 0) {
                                coverCachePath = m.folderPath + "/" + fn;
                                break;
                            }
                        }
                        coverCacheValid = true;
                    }
                    coverPath = coverCachePath;
                }
                if (coverPath != coverTexPath) {
                    coverTexPath = coverPath;
                    if (coverTexReady) {
                        C3D_TexDelete(&coverTex);
                        coverTexReady = false;
                    }
                    if (!coverPath.empty()) {
                        CoverImage img;
                        if (loadPngCover(coverPath, 256, img) &&
                            C3D_TexInit(&coverTex, static_cast<u16>(img.potWidth),
                                        static_cast<u16>(img.potHeight), GPU_RGBA8)) {
                            C3D_TexUpload(&coverTex, img.gpuData.data());
                            C3D_TexSetFilter(&coverTex, GPU_LINEAR, GPU_LINEAR);
                            C3D_TexSetWrap(&coverTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
                            const float targetAspect = 162.0f / 82.0f;
                            float srcAspect = static_cast<float>(img.width) /
                                              static_cast<float>(img.height);
                            float u0 = 0.0f, u1 = 1.0f, v0 = 0.0f, v1 = 1.0f;
                            if (srcAspect > targetAspect) {
                                float keep = targetAspect / srcAspect;
                                u0 = (1.0f - keep) * 0.5f;
                                u1 = 1.0f - u0;
                            } else if (srcAspect < targetAspect) {
                                float keep = srcAspect / targetAspect;
                                v0 = (1.0f - keep) * 0.5f;
                                v1 = 1.0f - v0;
                            }
                            coverSub.width = static_cast<u16>(img.width * (u1 - u0));
                            coverSub.height = static_cast<u16>(img.height * (v1 - v0));
                            coverSub.left = u0 * static_cast<float>(img.width) / img.potWidth;
                            coverSub.right = u1 * static_cast<float>(img.width) / img.potWidth;
                            coverSub.top = (1.0f - v0) * static_cast<float>(img.height) / img.potHeight;
                            coverSub.bottom =
                                (1.0f - v1) * static_cast<float>(img.height) / img.potHeight;
                            coverTexReady = true;
                        }
                    }
                }
                if (coverTexReady) {
                    C2D_Image coverImg{&coverTex, &coverSub};
                    float cw = static_cast<float>(std::max<u16>(coverSub.width, 1));
                    float ch = static_cast<float>(std::max<u16>(coverSub.height, 1));
                    C2D_DrawImageAt(coverImg, 17.0f, 43.0f, 0.41f, nullptr, 160.0f / cw,
                                    80.0f / ch);
                } else {
                    drawHollowCircle(97, 83, 0.42f, 27.0f, 5.0f, noteColorFor(settings));
                    drawHollowCircle(97, 83, 0.42f, 16.0f, 3.0f, 0xFFFFFFFF);
                }
            }
            drawRoundedRect(193, 33, 200, 160, 0.38f, C2D_Color32(0x3A, 0x2A, 0x30, 0xFF), 8.0f);
            drawRoundedRect(194, 34, 198, 158, 0.39f, C2D_Color32(0x1C, 0x17, 0x19, 0xFF), 7.0f);
            int activeCount = onlineList ? static_cast<int>(onlinePage.beatmaps.size())
                                         : static_cast<int>(localView.size());
            {
                const int topRows = 6;
                int first = menuFirstRow;
                if (first < 0) first = 0;
                if (activeCount > 0 && first > activeCount - 1) first = activeCount - 1;
                for (int row = first; row < activeCount && row < first + topRows; ++row) {
                    float y = 38.0f + static_cast<float>(row - first) * 26.0f;
                    std::string title, sub;
                    if (onlineList) {
                        const BeatmapSummary& b = onlinePage.beatmaps[static_cast<size_t>(row)];
                        title = b.title;
                        char sb[96];
                        std::snprintf(sb, sizeof(sb), "by %s  %.2f stars  %02lld:%02lld",
                                      b.ownerUsername.c_str(), b.starRating,
                                      b.lengthMs / 60000, (b.lengthMs / 1000) % 60);
                        sub = sb;
                    } else {
                        const InstalledMap& m = maps[static_cast<size_t>(localView[static_cast<size_t>(row)])];
                        title = m.meta.title;
                        std::string mapper = m.meta.mappers.empty() ? "?" : m.meta.mappers.front();
                        char sb[96];
                        std::snprintf(sb, sizeof(sb), "by %s  %.2f stars  %02lld:%02lld",
                                      mapper.c_str(), m.meta.starRating,
                                      m.meta.lengthMs / 60000, (m.meta.lengthMs / 1000) % 60);
                        sub = sb;
                    }
                    if (row == selected) {
                        drawRoundedRect(198, y - 2, 190, 24, 0.4f, C2D_Color32(0x3D, 0x00, 0x1C, 0xFF), 6.0f);
                        C2D_DrawRectSolid(198, y - 2, 0.41f, 3, 24, noteColorFor(settings));
                    }
                    u32 fg = row == selected ? 0xFFFFFFFF : 0xFFCCCCCC;
                    drawText(font, textBuf, 206, y, 0.5f, fg, title, 180.0f);
                    drawText(font, textBuf, 206, y + 12, 0.42f, 0xFFAAAAAA, sub, 180.0f);
                }
                if (activeCount == 0) {
                    bool filterActive = !searchText.empty() || starPreset != 0;
                    drawText(font, textBuf, 206, 44, 0.5f, 0xFFAAAAAA,
                             onlineList ? "No online maps."
                                        : filterActive ? "No maps match filter."
                                                       : "No maps installed.",
                             180.0f);
                }
            }
            if (onlineList && !onlinePage.beatmaps.empty()) {
                size_t idx = static_cast<size_t>(std::min(selected, static_cast<int>(onlinePage.beatmaps.size()) - 1));
                const BeatmapSummary& b = onlinePage.beatmaps[idx];
                drawText(font, textBuf, 16, 132, 0.6f, 0xFFFFFFFF, b.title, 162.0f);
                drawText(font, textBuf, 16, 152, 0.5f, 0xFFFFFFFF, "by " + b.ownerUsername, 162.0f);
                char infoBuf[128];
                std::snprintf(infoBuf, sizeof(infoBuf), "<%s>  %.2f stars",
                              difficultyName(b.difficulty), b.starRating);
                drawText(font, textBuf, 16, 168, 0.5f, 0xFFAAAAAA, infoBuf, 162.0f);
                std::snprintf(infoBuf, sizeof(infoBuf), "%lld plays  %02lld:%02lld",
                              b.playcount, b.lengthMs / 60000, (b.lengthMs / 1000) % 60);
                drawText(font, textBuf, 16, 182, 0.5f, 0xFFAAAAAA, infoBuf, 162.0f);
            } else if (selected >= 0 && selected < static_cast<int>(localView.size())) {
                const InstalledMap& m = maps[static_cast<size_t>(localView[static_cast<size_t>(selected)])];
                drawText(font, textBuf, 16, 132, 0.6f, 0xFFFFFFFF, m.meta.title, 162.0f);
                drawText(font, textBuf, 16, 152, 0.5f, 0xFFFFFFFF, m.meta.artist, 162.0f);
                char infoBuf[128];
                std::snprintf(infoBuf, sizeof(infoBuf), "<%s>  %.2f stars",
                              difficultyName(m.meta.difficulty), m.meta.starRating);
                drawText(font, textBuf, 16, 168, 0.5f, 0xFFAAAAAA, infoBuf, 162.0f);
                std::snprintf(infoBuf, sizeof(infoBuf), "%zu notes  %02lld:%02lld",
                              m.noteCount, m.meta.lengthMs / 60000, (m.meta.lengthMs / 1000) % 60);
                drawText(font, textBuf, 16, 182, 0.5f, 0xFFAAAAAA, infoBuf, 162.0f);
            } else {
                bool filterActive = !searchText.empty() || starPreset != 0;
                drawText(font, textBuf, 16, 132, 0.55f, 0xFFFFFFFF,
                         filterActive ? "No maps match filter." : "No maps installed.", 162.0f);
                drawText(font, textBuf, 16, 152, 0.45f, 0xFFAAAAAA, "sdmc:/3ds/Rhythia3DS/import/", 162.0f);
            }
            {
                const char* btn = onlineList ? "DOWNLOAD" : "PLAY";
                drawRoundedRect(8, 198, 178, 30, 0.4f, noteColorFor(settings), 8.0f);
                float bw = textWidthPx(font, btn, 0.7f);
                drawText(font, textBuf, 97 - bw * 0.5f, 205, 0.7f, 0xFF000000, btn, 170.0f);
            }
            drawRoundedRect(194, 198, 198, 30, 0.38f, C2D_Color32(0x1C, 0x17, 0x19, 0xFF), 8.0f);
            drawText(font, textBuf, 202, 202, 0.45f, 0xFFFFFFFF, statusLine, 182.0f);
            drawText(font, textBuf, 202, 216, 0.42f, 0xFFAAAAAA,
                     "ZR search  ZL clear  < > stars  SEL setup", 182.0f);
        } else if (screen == Screen::Settings) {
            C2D_DrawRectSolid(0, 0, 0.35f, topW, 46, C2D_Color32(0x18, 0x18, 0x24, 0xFF));
            C2D_DrawRectSolid(0, 46, 0.36f, topW, 2, C2D_Color32(0xFF, 0x00, 0x59, 0xFF));
            drawText(font, textBuf, 12, 8, 0.9f, 0xFFFFFFFF, "Tablet Setup", 240.0f);
            drawTextRight(font, textBuf, 388, 10, 0.7f, C2D_Color32(0xFF, 0x8A, 0xB0, 0xFF),
                          settingsPage == 0 ? "SETTINGS 1/2" : "SETTINGS 2/2", 140.0f);
            drawText(font, textBuf, 12, 30, 0.5f, 0xFFAAAAAA,
                     settingsPage == 0 ? "Tablet, notes and background. Saved automatically."
                                       : "Timing, sound and display. Saved automatically.",
                     376.0f);
            drawPanel(8, 58, 190, 150);
            {
                for (int row = 0; row < kSettingsRows; ++row) {
                    float y = 64.0f + static_cast<float>(row) * 13.0f;
                    std::string line = std::string(row == settingsRow ? "> " : "  ") +
                                       kSettingsLabelsShort[settingsPage][row] + ": " +
                                       settingsValueText(settings, settingsPage, row);
                    u32 col = row == settingsRow ? C2D_Color32(0xFF, 0x5C, 0x8A, 0xFF) : 0xFFFFFFFF;
                    drawText(font, textBuf, 16, y, 0.45f, col, line, 174.0f);
                }
            }
            drawPanel(206, 58, 186, 150);
            float pvW = 154.0f, pvH = 116.0f, pvX = 222.0f, pvY = 86.0f;
            drawText(font, textBuf, 214, 64, 0.55f, 0xFFFFFFFF, "Tablet preview", 120.0f);
            drawHollowCircle(366, 74, 0.44f, 9.0f, 3.0f, noteColorFor(settings));
            C2D_DrawRectSolid(214, 82, 0.36f, 170, 1, C2D_Color32(0x3A, 0x3A, 0x50, 0xFF));
            drawText(font, textBuf, 214, 190, 0.5f, 0xFFAAAAAA, "bottom screen area", 170.0f);
            drawRectOutline(pvX, pvY, pvW, pvH, 0.42f, C2D_Color32(0x66, 0x66, 0x88, 0xFF), 2.0f);
            float tx, ty, tw, th;
            tabletRectPx(settings, pvW, pvH, tx, ty, tw, th);
            C2D_DrawRectSolid(pvX + tx, pvY + ty, 0.43f, tw, th, C2D_Color32(0x38, 0x00, 0x1E, 0xFF));
            drawRectOutline(pvX + tx, pvY + ty, tw, th, 0.44f, C2D_Color32(0xFF, 0x00, 0x59, 0xFF), 2.0f);
            C2D_DrawRectSolid(pvX + tx + tw / 2.0f - 1, pvY + ty, 0.44f, 2, th, C2D_Color32(0x88, 0x88, 0xAA, 0xFF));
            C2D_DrawRectSolid(pvX + tx, pvY + ty + th / 2.0f - 1, 0.44f, tw, 2, C2D_Color32(0x88, 0x88, 0xAA, 0xFF));
            drawPanel(8, 216, topW - 16, 18);
            drawText(font, textBuf, 14, 220, 0.5f, 0xFFAAAAAA, "D-Pad/A adjust - L/R page - touch rows - B back", 372.0f);
        } else if (screen == Screen::Search) {
            C2D_DrawRectSolid(0, 0, 0.35f, topW, 26, C2D_Color32(0x1C, 0x17, 0x19, 0xFF));
            C2D_DrawRectSolid(0, 26, 0.36f, topW, 2, noteColorFor(settings));
            drawText(font, textBuf, 10, 4, 0.65f, 0xFFFFFFFF, "Search maps", 200.0f);
            drawTextRight(font, textBuf, 392, 6, 0.55f, 0xFFAAAAAA, "START done", 160.0f);
            drawPanel(8, 40, topW - 16, 120);
            drawText(font, textBuf, 16, 48, 0.5f, 0xFFAAAAAA, "Filter text (title, artist or mapper):", 368.0f);
            C2D_DrawRectSolid(16, 68, 0.4f, topW - 32, 40, C2D_Color32(0x2A, 0x12, 0x18, 0xFF));
            if (kbDraft.empty()) {
                drawText(font, textBuf, 24, 80, 0.55f, 0xFF888888, "(empty = all maps)", 352.0f);
            } else {
                drawText(font, textBuf, 24, 76, 0.8f, 0xFFFFFFFF, kbDraft, 352.0f);
            }
            drawText(font, textBuf, 16, 120, 0.55f, 0xFFAAAAAA,
                     std::string("Stars: ") + currentPreset().label, 368.0f);
            drawText(font, textBuf, 16, 140, 0.5f, 0xFFAAAAAA,
                     "Type with touch keys or D-Pad + A.", 368.0f);
            drawPanel(8, 170, topW - 16, 56);
            drawText(font, textBuf, 16, 178, 0.5f, 0xFFFFFFFF, "START / Done applies the filter.", 368.0f);
            drawText(font, textBuf, 16, 196, 0.5f, 0xFFAAAAAA, "B cancels. ZL in menu clears all filters.", 368.0f);
        } else if (screen == Screen::Play) {
            float bound = static_cast<float>(kBounds);
            {
                Vec2f cur = play.mapper.cursor();
                float parAmt = std::clamp(static_cast<float>(settings.cameraParallax) * 4.0f, 0.0f, 2.0f);
                float tParX = (bound > 0.0f ? cur.x / bound : 0.0f) * 6.0f * parAmt;
                float tParY = (bound > 0.0f ? -cur.y / bound : 0.0f) * 6.0f * parAmt;
                parX += (tParX - parX) * 0.18f;
                parY += (tParY - parY) * 0.18f;
            }
            float fx0, fy0, fc0, fx1, fy1, fc1;
            project(-bound, bound, 0.0f, fx0, fy0, fc0);
            project(bound, -bound, 0.0f, fx1, fy1, fc1);
            {
                float horizonY = centerY - 78.0f;
                float bs = 0.72f;
                float bx0 = centerX + (fx0 - centerX) * bs;
                float by0 = horizonY + (fy0 - horizonY) * bs;
                float bx1 = centerX + (fx1 - centerX) * bs;
                float by1 = horizonY + (fy1 - horizonY) * bs;
                u32 wallL = C2D_Color32(0x16, 0x17, 0x20, 0xFF);
                u32 wallD = C2D_Color32(0x10, 0x11, 0x16, 0xFF);
                C2D_DrawTriangle(fx0, fy0, wallD, bx0, by0, wallD, bx1, by1, wallD, 0.365f);
                C2D_DrawTriangle(fx0, fy0, wallD, bx1, by1, wallD, fx1, fy1, wallD, 0.365f);
                C2D_DrawTriangle(fx0, fy1, wallL, fx1, fy1, wallL, bx1, by1, wallL, 0.368f);
                C2D_DrawTriangle(fx0, fy1, wallL, bx1, by1, wallL, bx0, by1, wallL, 0.368f);
                C2D_DrawTriangle(fx0, fy0, wallL, fx0, fy1, wallL, bx0, by1, wallL, 0.367f);
                C2D_DrawTriangle(fx0, fy0, wallL, bx0, by1, wallL, bx0, by0, wallL, 0.367f);
                C2D_DrawTriangle(fx1, fy0, wallD, bx1, by0, wallD, bx1, by1, wallD, 0.366f);
                C2D_DrawTriangle(fx1, fy0, wallD, bx1, by1, wallD, fx1, fy1, wallD, 0.366f);
                drawRectOutline(bx0, by0, bx1 - bx0, by1 - by0, 0.37f, C2D_Color32(0x3A, 0x3A, 0x44, 0xFF), 2.0f);
                const float corners[4][4] = {{fx0, fy0, bx0, by0}, {fx1, fy0, bx1, by0},
                                             {fx0, fy1, bx0, by1}, {fx1, fy1, bx1, by1}};
                for (const auto& c : corners) {
                    C2D_DrawLine(c[0], c[1], C2D_Color32(0x55, 0x55, 0x66, 0xAA),
                                 c[2], c[3], C2D_Color32(0x55, 0x55, 0x66, 0xAA), 3.0f, 0.369f);
                    C2D_DrawLine(c[0], c[1], C2D_Color32(0x66, 0x66, 0x88, 0xFF),
                                 c[2], c[3], C2D_Color32(0x66, 0x66, 0x88, 0xFF), 1.5f, 0.37f);
                }
            }
            for (int gi = -1; gi <= 1; ++gi) {
                if (!settings.gridGuides) break;
                float g = static_cast<float>(gi);
                u32 lineCol = gi == 0 ? C2D_Color32(0x51, 0x68, 0x72, 0xFF)
                                      : C2D_Color32(0x2A, 0x36, 0x3C, 0xFF);
                float lx, ly, lc;
                project(g, bound, 0.0f, lx, ly, lc);
                C2D_DrawRectSolid(lx - 1, fy0, 0.38f, 2, fy1 - fy0, lineCol);
                project(bound, g, 0.0f, lx, ly, lc);
                C2D_DrawRectSolid(fx0, ly - 1, 0.38f, fx1 - fx0, 2, lineCol);
            }
            drawRectOutline(fx0, fy0, fx1 - fx0, fy1 - fy0, 0.39f, C2D_Color32(0x66, 0x66, 0x88, 0xFF), 2.0f);
            double approachMs = settings.approachTimeSeconds() * 1000.0;
            const std::vector<Note>& notes = *play.notes;
            while (play.drawFirst < notes.size() &&
                   static_cast<double>(notes[play.drawFirst].millisecond) + approachMs < play.progressMs)
                ++play.drawFirst;
            while (play.drawEnd < notes.size() &&
                   static_cast<double>(notes[play.drawEnd].millisecond) - approachMs <= play.progressMs)
                ++play.drawEnd;
            if (play.drawEnd < play.drawFirst) play.drawEnd = play.drawFirst;
            for (size_t ii = play.drawEnd; ii-- > play.drawFirst;) {
                size_t i = ii;
                if (play.judged[i]) continue;
                const Note& note = notes[i];
                double untilHit = static_cast<double>(note.millisecond) - play.progressMs;
                if (untilHit > approachMs) continue;
                double dist = settings.noteDistance(untilHit, play.speed);
                double travelled = settings.approachDistance > 0.0
                                       ? 1.0 - dist / settings.approachDistance
                                       : 1.0;
                float tx = 0, ty = 0, tc = 0;
                project(note.x, note.y, -static_cast<float>(dist), tx, ty, tc);
                float sx = tx;
                float sy = ty;
                float radius = pxPerWorld * 0.5f * static_cast<float>(settings.noteSize) * tc;
                if (radius < 1.0f) radius = 1.0f;
                float alpha01 = static_cast<float>(std::min(1.0, std::max(0.15, travelled * 1.6)));
                unsigned char a = static_cast<unsigned char>(alpha01 * 255.0f);
                float thickness = std::clamp(radius * 0.32f, 1.5f, 5.0f);
                if (radius < 3.0f) {
                    C2D_DrawCircleSolid(sx, sy, 0.45f, radius, noteColorFor(settings, a));
                } else {
                    drawHollowCircle(sx, sy, 0.45f, radius, thickness, noteColorFor(settings, a));
                    if (radius >= 8.0f) {
                        float grayT = std::min(1.5f, thickness);
                        u32 gray = C2D_Color32(0x8A, 0x8A, 0x92, a);
                        drawHollowCircle(sx, sy, 0.46f, radius - grayT * 0.5f, grayT, gray, 24);
                    }
                }
            }
            if (play.progressMs - play.lastFlashTime < 220.0 &&
                (play.lastFlashHit ? settings.hitPopups : settings.missPopups)) {
                float sx = 0, sy = 0, sc = 0;
                project(play.lastFlashX, play.lastFlashY, 0.0f, sx, sy, sc);
                u32 col = play.lastFlashHit ? C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF)
                                            : C2D_Color32(0xFF, 0x30, 0x30, 0xFF);
                std::string dt = play.lastFlashHit ? ("+" + std::to_string(static_cast<int>(play.lastErrorMs)) + "ms") : "MISS";
                drawText(font, textBuf, sx - 16, sy - 34, 0.55f, col, dt, 140.0f);
            }
            Vec2f cursor = play.mapper.cursor();
            float cursorRadius = pxPerWorld * static_cast<float>(kCursorSize) * 0.5f *
                                 static_cast<float>(settings.cursorScale);
            if (cursorRadius < 2.0f) cursorRadius = 2.0f;
            for (size_t ti = 0; ti < play.trail.size(); ++ti) {
                float f = play.trail.size() > 1
                              ? static_cast<float>(ti) / static_cast<float>(play.trail.size() - 1)
                              : 1.0f;
                float tx, ty, tc;
                project(play.trail[ti].x, play.trail[ti].y, 0.0f, tx, ty, tc);
                unsigned char ta = static_cast<unsigned char>(25.0f + 110.0f * f);
                float tr = cursorRadius * (0.35f + 0.5f * f);
                if (tr < 1.0f) tr = 1.0f;
                C2D_DrawCircleSolid(tx, ty, 0.47f, tr, C2D_Color32(0xFF, 0xFF, 0xFF, ta));
            }
            float csx = 0, csy = 0, csc = 0;
            project(cursor.x, cursor.y, 0.0f, csx, csy, csc);
            float cursorThick = std::clamp(cursorRadius * 0.35f, 2.0f, 4.0f);
            drawHollowCircle(csx, csy, 0.48f, cursorRadius, cursorThick, 0xFFFFFFFF);
            C2D_DrawCircleSolid(csx, csy, 0.49f, std::max(1.5f, cursorRadius * 0.22f),
                                noteColorFor(settings));
            char buf[96];
            float prog = 0.0f;
            long long lenSec = 0;
            if (play.mapMeta && play.mapMeta->lengthMs > 0) {
                prog = static_cast<float>(std::clamp(
                    play.progressMs / static_cast<double>(play.mapMeta->lengthMs), 0.0, 1.0));
                lenSec = play.mapMeta->lengthMs / 1000;
            }
            long long curSec = static_cast<long long>(std::clamp(play.progressMs / 1000.0, 0.0,
                                                                 static_cast<double>(std::max<long long>(lenSec, 0))));
            C2D_DrawRectSolid(0, 0, 0.4f, topW, 2, C2D_Color32(0x2A, 0x2A, 0x33, 0xFF));
            C2D_DrawRectSolid(0, 0, 0.41f, topW * prog, 2, 0xFFFFFFFF);
            float hp01 = std::clamp(static_cast<float>(play.stats.health), 0.0f, 100.0f) / 100.0f;
            C2D_DrawRectSolid(0, 0, 0.39f, 7, topH, C2D_Color32(0x22, 0x22, 0x2B, 0xFF));
            C2D_DrawRectSolid(1, topH * (1.0f - hp01), 0.395f, 5, topH * hp01, 0xFFFFFFFF);
            {
                std::string title = play.mapMeta ? play.mapMeta->title : "";
                float tw = textWidthPx(font, title, 0.55f);
                float tscale = (tw > 300.0f && tw > 0.0f) ? 0.55f * 300.0f / tw : 0.55f;
                tw = textWidthPx(font, title, tscale);
                drawText(font, textBuf, centerX - tw * 0.5f, 6, tscale, 0xFFFFFFFF, title, 300.0f);
                std::snprintf(buf, sizeof(buf), "%02lld:%02lld / %02lld:%02lld",
                              curSec / 60, curSec % 60, lenSec / 60, lenSec % 60);
                float uw = textWidthPx(font, buf, 0.5f);
                drawText(font, textBuf, centerX - uw * 0.5f, 24, 0.5f, 0xFFAAAAAA, buf, 300.0f);
            }
            std::snprintf(buf, sizeof(buf), "%ux", static_cast<unsigned int>(play.stats.comboMultiplier));
            drawText(font, textBuf, 14, 56, 0.85f, 0xFFFFFFFF, buf, 100.0f);
            std::snprintf(buf, sizeof(buf), "%u combo", static_cast<unsigned int>(play.stats.combo));
            drawText(font, textBuf, 14, 84, 0.45f, 0xFFAAAAAA, buf, 100.0f);
            drawText(font, textBuf, 14, 190, 0.45f, 0xFFAAAAAA, "ACCURACY", 100.0f);
            std::snprintf(buf, sizeof(buf), "%.2f%%", play.stats.accuracy());
            drawText(font, textBuf, 14, 204, 0.7f, 0xFFFFFFFF, buf, 100.0f);
            auto rightStat = [&](const char* label, const std::string& value, float y) {
                drawTextRight(font, textBuf, 392, y, 0.45f, 0xFFAAAAAA, label, 110.0f);
                drawTextRight(font, textBuf, 392, y + 14, 0.7f, 0xFFFFFFFF, value, 110.0f);
            };
            {
                std::string scoreStr = std::to_string(play.stats.score);
                std::string grouped;
                for (size_t i = 0; i < scoreStr.size(); ++i) {
                    if (i > 0 && (scoreStr.size() - i) % 3 == 0) grouped += ",";
                    grouped += scoreStr[i];
                }
                rightStat("SCORE", grouped, 24.0f);
            }
            rightStat("POINTS", std::to_string(play.stats.comboMultiplierProgress), 78.0f);
            rightStat("MISSES", std::to_string(play.stats.misses), 132.0f);
            rightStat("NOTES", std::to_string(play.stats.judged) + "/" +
                                   std::to_string(notes.size()), 186.0f);
            if (settings.displayFps) {
                std::snprintf(buf, sizeof(buf), "%u FPS", static_cast<unsigned int>(fpsSmooth + 0.5));
                drawTextRight(font, textBuf, 392, 222, 0.45f, 0xFFAAAAAA, buf, 110.0f);
            }
            if (play.paused) {
                drawPanel(centerX - 110, centerY - 34, 220, 68, 0.49f);
                drawTextRight(font, textBuf, centerX + 54, centerY - 8, 1.0f, 0xFFFFFFFF, "PAUSED", 200.0f);
            }
            if (play.stats.health <= 0.0 && !settings.noFail) {
                drawPanel(centerX - 110, centerY - 34, 220, 68, 0.49f);
                drawTextRight(font, textBuf, centerX + 48, centerY - 8, 0.9f, C2D_Color32(0xFF, 0x30, 0x60, 0xFF), "FAILED", 200.0f);
            }
        } else if (screen == Screen::Results) {
            drawPanel(8, 8, topW - 16, 176);
            drawText(font, textBuf, 12, 16, 1.0f, 0xFFFFFFFF, "Results", 368.0f);
            C2D_DrawRectSolid(12, 38, 0.45f, 64, 3, C2D_Color32(0xFF, 0x00, 0x59, 0xFF));
            char buf[128];
            double acc = play.stats.accuracy();
            const char* grade = (play.stats.health <= 0.0 && !settings.noFail) ? "F"
                                : acc >= 99.0 ? "SS"
                                : acc >= 95.0 ? "S"
                                : acc >= 90.0 ? "A"
                                : acc >= 80.0 ? "B"
                                : acc >= 70.0 ? "C"
                                              : "D";
            std::snprintf(buf, sizeof(buf), "Score: %u  Grade: %s",
                          static_cast<unsigned int>(play.stats.score), grade);
            drawText(font, textBuf, 12, 52, 0.8f, 0xFFFFFFFF, buf, 368.0f);
            std::snprintf(buf, sizeof(buf), "Accuracy: %.2f%%", play.stats.accuracy());
            drawText(font, textBuf, 12, 78, 0.8f, 0xFFFFFFFF, buf, 368.0f);
            std::snprintf(buf, sizeof(buf), "Hits: %u  Misses: %u", static_cast<unsigned int>(play.stats.hits), static_cast<unsigned int>(play.stats.misses));
            drawText(font, textBuf, 12, 104, 0.8f, 0xFFFFFFFF, buf, 368.0f);
            std::snprintf(buf, sizeof(buf), "Max combo: %u", static_cast<unsigned int>(play.stats.maxCombo));
            drawText(font, textBuf, 12, 130, 0.8f, 0xFFFFFFFF, buf, 368.0f);
            drawText(font, textBuf, 12, 170, 0.6f, 0xFFFFFFFF, "Press B for menu", 368.0f);
        }
            }
        }
        eyeShiftNow = 0.0f;

        C2D_TargetClear(bottom, screen == Screen::Menu ? C2D_Color32(0x16, 0x0C, 0x10, 0xFF)
                                                       : C2D_Color32(0x18, 0x18, 0x22, 0xFF));
        C2D_SceneBegin(bottom);
        if (screen == Screen::Menu) {
            drawVerticalGradient(bottomW, bottomH, 0.30f, C2D_Color32(0x20, 0x12, 0x18, 0xFF),
                                 C2D_Color32(0x10, 0x08, 0x0E, 0xFF), 8);
        } else if (screen == Screen::Settings || screen == Screen::Search) {
            drawVerticalGradient(bottomW, bottomH, 0.30f, C2D_Color32(0x1E, 0x1E, 0x2C, 0xFF),
                                 C2D_Color32(0x12, 0x12, 0x1C, 0xFF), 8);
        }
        if (screen == Screen::Menu) {
            bool onlineList = showOnline && onlineLoaded;
            C2D_DrawRectSolid(0, 0, 0.35f, bottomW, 30, C2D_Color32(0x18, 0x18, 0x24, 0xFF));
            C2D_DrawRectSolid(0, 30, 0.36f, bottomW, 2, C2D_Color32(0xFF, 0x00, 0x59, 0xFF));
            drawText(font, textBuf, 10, 7, 0.7f, 0xFFFFFFFF, onlineList ? "Online maps" : "Maps", 180.0f);
            int activeCount = onlineList ? static_cast<int>(onlinePage.beatmaps.size())
                                         : static_cast<int>(localView.size());
            {
                char cnt[32];
                std::snprintf(cnt, sizeof(cnt), "%d/%d", activeCount > 0 ? selected + 1 : 0, activeCount);
                drawTextRight(font, textBuf, 310, 8, 0.6f, 0xFFAAAAAA, cnt, 90.0f);
            }
            int maxRows = 10;
            int first = 0;
            if (selected >= maxRows) first = selected - maxRows + 1;
            if (first > 0 && activeCount - first < maxRows && activeCount >= maxRows)
                first = activeCount - maxRows;
            if (first < 0) first = 0;
            menuFirstRow = first;
            for (int row = first; row < activeCount && row < first + maxRows; ++row) {
                float y = kMenuRowY + static_cast<float>(row - first) * kMenuRowH;
                u32 bg = ((row - first) % 2 == 0) ? C2D_Color32(0x20, 0x20, 0x2C, 0xFF)
                                                  : C2D_Color32(0x26, 0x26, 0x34, 0xFF);
                C2D_DrawRectSolid(4, y, 0.39f, bottomW - 8, kMenuRowH - 2.0f, bg);
                if (row == selected) {
                    C2D_DrawRectSolid(4, y, 0.4f, 4, kMenuRowH - 2.0f, C2D_Color32(0xFF, 0x00, 0x59, 0xFF));
                }
                std::string rowTitle = onlineList ? onlinePage.beatmaps[static_cast<size_t>(row)].title
                                                  : maps[static_cast<size_t>(localView[static_cast<size_t>(row)])].meta.title;
                if (rowTitle.empty())
                    rowTitle = onlineList ? std::to_string(onlinePage.beatmaps[static_cast<size_t>(row)].id) : "?";
                u32 fg = row == selected ? 0xFFFFFFFF : 0xFFCCCCCC;
                drawText(font, textBuf, 12, y + 2, 0.5f, fg, rowTitle, bottomW - 24.0f);
            }
            if (activeCount == 0) {
                bool filterActive = !searchText.empty() || starPreset != 0;
                drawText(font, textBuf, 12, kMenuRowY + 4, 0.55f, 0xFFAAAAAA,
                         onlineList ? "No online maps."
                                    : filterActive ? "No maps match filter."
                                                   : "No maps installed.",
                         296.0f);
            }
            C2D_DrawRectSolid(0, 206, 0.35f, bottomW, 34, C2D_Color32(0x18, 0x18, 0x24, 0xFF));
            C2D_DrawRectSolid(0, 206, 0.36f, bottomW, 2, C2D_Color32(0xFF, 0x00, 0x59, 0xFF));
            {
                std::string starsLine = std::string("ZR search  ZL clear  < > ") +
                                        currentPreset().label + "  SEL setup";
                if (onlineList) {
                    drawText(font, textBuf, 10, 212, 0.5f, 0xFFFFFFFF, "A download  L local  R refresh", 300.0f);
                    drawText(font, textBuf, 10, 226, 0.5f, 0xFFAAAAAA, starsLine, 300.0f);
                } else {
                    drawText(font, textBuf, 10, 212, 0.5f, 0xFFFFFFFF, "A play  R online  X import  Y delete", 300.0f);
                    drawText(font, textBuf, 10, 226, 0.5f, 0xFFAAAAAA, starsLine, 300.0f);
                }
            }
        } else if (screen == Screen::Settings) {
            C2D_DrawRectSolid(0, 0, 0.35f, bottomW, 30, C2D_Color32(0x18, 0x18, 0x24, 0xFF));
            C2D_DrawRectSolid(0, 30, 0.36f, bottomW, 2, C2D_Color32(0xFF, 0x00, 0x59, 0xFF));
            drawText(font, textBuf, 10, 7, 0.7f, 0xFFFFFFFF, "Tablet + notes", 200.0f);
            drawTextRight(font, textBuf, 310, 8, 0.55f, 0xFFAAAAAA, "touch [-] [+]", 100.0f);
            for (int row = 0; row < kSettingsRows; ++row) {
                float y = kSetRowY + static_cast<float>(row) * kSetRowH;
                bool sel = row == settingsRow;
                u32 bg = sel ? C2D_Color32(0x3D, 0x00, 0x1C, 0xFF)
                             : ((row % 2 == 0) ? C2D_Color32(0x20, 0x20, 0x2C, 0xFF)
                                               : C2D_Color32(0x26, 0x26, 0x34, 0xFF));
                C2D_DrawRectSolid(4, y, 0.39f, bottomW - 8, kSetRowH - 2.0f, bg);
                if (sel) C2D_DrawRectSolid(4, y, 0.4f, 4, kSetRowH - 2.0f, C2D_Color32(0xFF, 0x00, 0x59, 0xFF));
                u32 fg = 0xFFFFFFFF;
                drawText(font, textBuf, 12, y + 1, 0.5f, fg, kSettingsLabelsLong[settingsPage][row], 132.0f);
                drawText(font, textBuf, 148, y + 1, 0.5f, fg, settingsValueText(settings, settingsPage, row), 84.0f);
                if (settingsPage == 0 && row == 8) drawHollowCircle(234, y + 8, 0.46f, 5.0f, 2.0f, noteColorFor(settings));
                if (settingsPage == 0 && row == 9) C2D_DrawRectSolid(228, y + 3, 0.46f, 10, 9, bgColorFor(settings));
                drawText(font, textBuf, 240, y + 1, 0.55f, fg, "[-]", 34.0f);
                drawText(font, textBuf, 282, y + 1, 0.55f, fg, "[+]", 34.0f);
            }
            C2D_DrawRectSolid(0, 220, 0.35f, bottomW, 20, C2D_Color32(0x18, 0x18, 0x24, 0xFF));
            drawText(font, textBuf, 10, 225, 0.5f, 0xFFAAAAAA, "B back | L/R page | saved automatically", 300.0f);
        } else if (screen == Screen::Search) {
            C2D_DrawRectSolid(0, 0, 0.35f, bottomW, 30, C2D_Color32(0x18, 0x18, 0x24, 0xFF));
            C2D_DrawRectSolid(0, 30, 0.36f, bottomW, 2, C2D_Color32(0xFF, 0x00, 0x59, 0xFF));
            drawText(font, textBuf, 10, 7, 0.7f, 0xFFFFFFFF, "Keyboard", 180.0f);
            drawTextRight(font, textBuf, 310, 8, 0.55f, 0xFFAAAAAA, "touch / D-Pad + A", 120.0f);
            {
                auto keys = kbKeys();
                int flat = 0;
                int selFlat = kbCol;
                for (int r = 0; r < kbRow; ++r) selFlat += kKbRowCounts[r];
                for (const KbKey& k : keys) {
                    bool sel = flat == selFlat;
                    u32 bg = k.action == 5 ? noteColorFor(settings)
                             : sel ? C2D_Color32(0x3D, 0x00, 0x1C, 0xFF)
                                   : ((flat % 2 == 0) ? C2D_Color32(0x20, 0x20, 0x2C, 0xFF)
                                                      : C2D_Color32(0x26, 0x26, 0x34, 0xFF));
                    C2D_DrawRectSolid(k.x, k.y, 0.39f, k.w, k.h, bg);
                    if (sel && k.action != 5)
                        drawRectOutline(k.x, k.y, k.w, k.h, 0.42f, C2D_Color32(0xFF, 0x00, 0x59, 0xFF), 2.0f);
                    u32 fg = k.action == 5 ? 0xFF000000 : 0xFFFFFFFF;
                    float lw = textWidthPx(font, k.label, 0.55f);
                    drawText(font, textBuf, k.x + (k.w - lw) * 0.5f, k.y + 8, 0.55f, fg, k.label, k.w - 4.0f);
                    ++flat;
                }
            }
            drawText(font, textBuf, 10, 222, 0.5f, 0xFFAAAAAA, "A type | START done | B cancel", 300.0f);
        } else if (screen == Screen::Play) {
            std::string tabletLabel = std::string("Tablet - ") + (settings.absoluteInput ? "Absolute" : "Relative");
            drawText(font, textBuf, 8, 6, 0.7f, 0xFFFFFFFF, tabletLabel, 304.0f);
            float rectX, rectY, rectW, rectH;
            tabletRectPx(settings, bottomW, bottomH, rectX, rectY, rectW, rectH);
            C2D_DrawRectSolid(rectX, rectY, 0.4f, rectW, rectH, C2D_Color32(0x20, 0x00, 0x14, 0xFF));
            drawRectOutline(rectX, rectY, rectW, rectH, 0.41f, C2D_Color32(0xFF, 0x00, 0x59, 0xFF), 2.0f);
            C2D_DrawRectSolid(rectX + rectW / 2.0f - 1, rectY, 0.41f, 2, rectH, C2D_Color32(0x55, 0x55, 0x77, 0xFF));
            C2D_DrawRectSolid(rectX, rectY + rectH / 2.0f - 1, 0.41f, rectW, 2, C2D_Color32(0x55, 0x55, 0x77, 0xFF));
            Vec2f cursor = play.mapper.cursor();
            float gx = rectX + (cursor.x / static_cast<float>(kBounds) * 0.5f + 0.5f) * rectW;
            float gy = rectY + (0.5f - cursor.y / static_cast<float>(kBounds) * 0.5f) * rectH;
            C2D_DrawCircleSolid(gx, gy, 0.45f, 6.0f, C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF));
            C2D_DrawCircleSolid(gx, gy, 0.46f, 3.0f, C2D_Color32(0xFF, 0x00, 0x59, 0xFF));
            drawText(font, textBuf, 8, bottomH - 26, 0.55f, 0xFFFFFFFF,
                     play.paused ? "START resume | B quit" : "Drag stylus | START/B pause", 304.0f);
        } else {
            drawText(font, textBuf, 8, 6, 0.8f, 0xFFFFFFFF, "Results (top screen)", 304.0f);
            drawText(font, textBuf, 8, bottomH - 26, 0.55f, 0xFFFFFFFF, "B menu", 304.0f);
        }
        C3D_FrameEnd(0);
    }

    if (font) C2D_FontFree(font);
    C2D_TextBufDelete(textBuf);
    C2D_Fini();
    C3D_Fini();
    httpExit();
    ndspExit();
    gfxExit();
    return 0;
}
