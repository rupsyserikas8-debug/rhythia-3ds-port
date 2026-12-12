#include "parse_maps.hpp"

#include "json.hpp"
#include "zip.hpp"

#include <algorithm>
#include <cstring>

namespace rhythia3ds {
namespace {

struct Reader {
    const std::uint8_t* data;
    std::size_t size;
    std::size_t pos = 0;
    bool ok = true;

    std::uint8_t u8() {
        if (pos + 1 > size) { ok = false; return 0; }
        return data[pos++];
    }
    std::uint16_t u16() {
        if (pos + 2 > size) { ok = false; return 0; }
        std::uint16_t v = static_cast<std::uint16_t>(data[pos] | (data[pos + 1] << 8));
        pos += 2;
        return v;
    }
    std::uint32_t u32() {
        if (pos + 4 > size) { ok = false; return 0; }
        std::uint32_t v = static_cast<std::uint32_t>(data[pos]) |
                          (static_cast<std::uint32_t>(data[pos + 1]) << 8) |
                          (static_cast<std::uint32_t>(data[pos + 2]) << 16) |
                          (static_cast<std::uint32_t>(data[pos + 3]) << 24);
        pos += 4;
        return v;
    }
    std::uint64_t u64() {
        std::uint64_t lo = u32();
        std::uint64_t hi = u32();
        return lo | (hi << 32);
    }
    float f32() {
        std::uint32_t v = u32();
        float f = 0.0f;
        std::memcpy(&f, &v, sizeof(f));
        return f;
    }
    void skip(std::size_t n) {
        if (pos + n > size) { ok = false; pos = size; return; }
        pos += n;
    }
    void seek(std::size_t p) {
        if (p > size) { ok = false; return; }
        pos = p;
    }
    std::string bytes(std::size_t n) {
        if (pos + n > size) { ok = false; return ""; }
        std::string s(reinterpret_cast<const char*>(data + pos), n);
        pos += n;
        return s;
    }
    std::vector<std::uint8_t> blob(std::size_t n) {
        if (pos + n > size) { ok = false; return {}; }
        std::vector<std::uint8_t> v(data + pos, data + pos + n);
        pos += n;
        return v;
    }
    std::string prefixed() {
        std::uint16_t len = u16();
        return bytes(len);
    }
    std::string line() {
        std::size_t start = pos;
        while (pos < size && data[pos] != '\n') ++pos;
        std::size_t n = pos - start;
        if (pos < size) ++pos;
        if (n > 0 && data[start + n - 1] == '\r') --n;
        return std::string(reinterpret_cast<const char*>(data + start), n);
    }
};

bool failMsg(std::string* error, const char* msg) {
    if (error) *error = msg;
    return false;
}

std::string trim(const std::string& s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

std::vector<std::string> stringArray(const JsonValue* v) {
    std::vector<std::string> out;
    if (v && v->type == JsonValue::Type::Array) {
        for (const auto& e : v->array) out.push_back(e.asString());
    }
    return out;
}

void finishNotes(MapData& out) {
    for (size_t i = 0; i < out.notes.size(); ++i) {
        out.notes[i].index = static_cast<int>(i);
    }
    if (!out.notes.empty() && out.lengthMs == 0) {
        out.lengthMs = out.notes.back().millisecond;
    }
    if (out.difficultyName.empty()) {
        out.difficultyName = difficultyName(out.difficulty);
    }
}

bool readNoteRecord(Reader& r, Note& note) {
    note.millisecond = static_cast<int>(r.u32());
    r.skip(1);
    std::uint8_t isFloat = r.u8();
    if (!r.ok) return false;
    if (isFloat) {
        note.x = r.f32();
        note.y = r.f32();
    } else {
        note.x = static_cast<float>(r.u8());
        note.y = static_cast<float>(r.u8());
    }
    return r.ok;
}

void attachMedia(MapData& out, const std::vector<ZipEntry>& entries, const std::string& audioName,
                 const std::string& coverName, const ParseOptions& options) {
    if (!options.keepMedia) return;
    const ZipEntry* audio = nullptr;
    if (!audioName.empty()) audio = findEntry(entries, audioName);
    if (!audio) audio = findEntry(entries, "audio");
    if (!audio) {
        for (const auto& e : entries) {
            if (e.name.rfind("audio.", 0) == 0) { audio = &e; break; }
        }
    }
    const ZipEntry* cover = nullptr;
    if (!coverName.empty()) cover = findEntry(entries, coverName);
    if (!cover) cover = findEntry(entries, "cover.png");
    if (!cover) cover = findEntry(entries, "cover");
    if (audio) {
        out.audio = audio->data;
        out.audioExt = sniffAudioExt(out.audio.data(), out.audio.size());
    }
    if (cover) out.cover = cover->data;
}

} // namespace

std::string sniffAudioExt(const std::uint8_t* data, std::size_t size) {
    if (!data || size < 4) return "";
    if (std::memcmp(data, "OggS", 4) == 0) return "ogg";
    if (std::memcmp(data, "ID3", 3) == 0) return "mp3";
    if (data[0] == 0xFF && (data[1] & 0xE0) == 0xE0) return "mp3";
    if (std::memcmp(data, "fLaC", 4) == 0) return "flac";
    if (std::memcmp(data, "RIFF", 4) == 0) return "wav";
    return "";
}

void splitArtistTitle(const std::string& combined, std::string& artist, std::string& title) {
    std::size_t at = combined.find(" - ");
    if (at == std::string::npos) {
        artist.clear();
        title = combined;
    } else {
        artist = combined.substr(0, at);
        title = combined.substr(at + 3);
    }
}

bool parsePhxmo(const std::uint8_t* data, std::size_t size, std::vector<Note>& notes,
                std::string* error) {
    notes.clear();
    Reader r{data, size};
    r.u32();
    std::uint32_t count = r.u32();
    if (!r.ok) return failMsg(error, "PHXMO truncated header");
    if (count > size / 6 + 1) return failMsg(error, "PHXMO note count implausible");
    notes.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        Note note;
        note.millisecond = static_cast<int>(r.u32());
        std::uint8_t isFloat = r.u8();
        if (!r.ok) return failMsg(error, "PHXMO truncated note");
        if (isFloat) {
            note.x = r.f32();
            note.y = r.f32();
        } else {
            note.x = static_cast<float>(static_cast<int>(r.u8()) - 1);
            note.y = static_cast<float>(static_cast<int>(r.u8()) - 1);
        }
        if (!r.ok) return failMsg(error, "PHXMO truncated note");
        note.index = static_cast<int>(i);
        notes.push_back(note);
    }
    return true;
}

bool parseRhmBytes(const std::uint8_t* data, std::size_t size, MapData& out, std::string* error,
                   const ParseOptions& options) {
    out = MapData{};
    out.sourceFormat = "rhm";
    std::vector<ZipEntry> entries;
    std::string zipError;
    if (!readZip(data, size, entries, &zipError)) {
        if (error) *error = "RHM: " + zipError;
        return false;
    }
    const ZipEntry* mapEntry = findEntry(entries, "map");
    if (!mapEntry) return failMsg(error, "RHM file corrupted: missing 'map' entry");
    JsonValue root;
    std::string jsonText(mapEntry->data.begin(), mapEntry->data.end());
    std::string jsonError;
    if (!parseJson(jsonText, root, &jsonError)) {
        if (error) *error = "RHM map JSON: " + jsonError;
        return false;
    }
    const JsonValue* notesVal = root.find("Notes");
    if (!notesVal || notesVal->type != JsonValue::Type::Array) {
        return failMsg(error, "RHM file corrupted: missing Notes");
    }
    out.notes.reserve(notesVal->array.size());
    for (size_t i = 0; i < notesVal->array.size(); ++i) {
        const JsonValue& n = notesVal->array[i];
        Note note;
        note.index = static_cast<int>(i);
        const JsonValue* t = n.find("Time");
        const JsonValue* x = n.find("X");
        const JsonValue* y = n.find("Y");
        if (!t || !x || !y) return failMsg(error, "RHM note missing Time/X/Y");
        note.millisecond = static_cast<int>(t->asNumber());
        note.x = static_cast<float>(x->asNumber()) - 1.0f;
        note.y = 1.0f - static_cast<float>(y->asNumber());
        out.notes.push_back(note);
    }
    std::string titleText = root.find("Title") ? root.find("Title")->asString() : "";
    if (titleText.empty()) {
        titleText = root.find("SongName") ? root.find("SongName")->asString() : "";
    }
    splitArtistTitle(titleText, out.artist, out.title);
    out.mappers = stringArray(root.find("Mappers"));
    out.tags = stringArray(root.find("Tags"));
    out.difficulty = root.find("Difficulty") ? static_cast<int>(root.find("Difficulty")->asNumber()) : 0;
    const JsonValue* customDiff = root.find("CustomDifficultyName");
    if (customDiff && customDiff->type == JsonValue::Type::String) out.difficultyName = customDiff->str;
    if (root.find("StarRating")) out.starRating = root.find("StarRating")->asNumber();
    if (root.find("Duration")) out.durationMs = static_cast<int>(root.find("Duration")->asNumber());
    if (root.find("LegacyId")) out.legacyId = root.find("LegacyId")->asString();
    std::string audioName = root.find("AudioFileName") ? root.find("AudioFileName")->asString() : "audio";
    std::string coverName = root.find("ImagePath") ? root.find("ImagePath")->asString() : "cover";
    attachMedia(out, entries, audioName, coverName, options);
    finishNotes(out);
    return true;
}

bool parseSspmV2(Reader& r, MapData& out, std::string* error, const ParseOptions& options) {
    r.skip(4);
    r.skip(20);
    std::uint32_t length = r.u32();
    std::uint32_t count = r.u32();
    r.skip(4);
    int difficulty = r.u8();
    r.skip(2);
    std::uint8_t hasAudio = r.u8();
    std::uint8_t hasCover = r.u8();
    r.skip(1);
    std::uint64_t metaOffset = r.u64();
    r.u64();
    std::uint64_t audioOffset = r.u64();
    std::uint64_t audioLen = r.u64();
    std::uint64_t coverOffset = r.u64();
    std::uint64_t coverLen = r.u64();
    r.skip(16);
    std::uint64_t notesOffset = r.u64();
    r.skip(8);
    if (!r.ok) return failMsg(error, "SSPMV2 file corrupted");
    if (count > (r.size / 7) + 1) return failMsg(error, "SSPMV2 note count implausible");
    std::string id = r.prefixed();
    (void)id;
    std::string combined = r.prefixed();
    r.prefixed();
    std::uint16_t mapperCount = r.u16();
    std::vector<std::string> mappers;
    for (std::uint16_t i = 0; i < mapperCount && r.ok; ++i) mappers.push_back(r.prefixed());
    if (!r.ok) return failMsg(error, "SSPMV2 file corrupted");
    splitArtistTitle(trim(combined), out.artist, out.title);
    out.mappers = mappers;
    out.difficulty = difficulty;
    out.lengthMs = static_cast<int>(length);
    std::string difficultyName;
    if (metaOffset != 0 && metaOffset + 2 <= r.size) {
        Reader mr{r.data, r.size};
        mr.seek(static_cast<std::size_t>(metaOffset));
        mr.skip(2);
        std::string key = mr.prefixed();
        if (mr.ok && key == "difficulty_name") {
            std::uint8_t type = mr.u8();
            std::size_t nameLen = 0;
            if (type == 9) nameLen = mr.u16();
            else if (type == 11) nameLen = mr.u32();
            if (mr.ok && nameLen > 0 && nameLen <= r.size) difficultyName = mr.bytes(nameLen);
        }
    }
    out.difficultyName = difficultyName;
    if (hasAudio && options.keepMedia) {
        if (audioOffset + audioLen <= r.size) {
            out.audio.assign(r.data + audioOffset, r.data + audioOffset + audioLen);
            out.audioExt = sniffAudioExt(out.audio.data(), out.audio.size());
        } else {
            return failMsg(error, "SSPMV2 audio block out of bounds");
        }
    }
    if (hasCover && options.keepMedia) {
        if (coverOffset + coverLen <= r.size) {
            out.cover.assign(r.data + coverOffset, r.data + coverOffset + coverLen);
        } else {
            return failMsg(error, "SSPMV2 cover block out of bounds");
        }
    }
    r.seek(static_cast<std::size_t>(notesOffset));
    out.notes.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        Note raw;
        if (!readNoteRecord(r, raw)) return failMsg(error, "SSPMV2 truncated notes");
        raw.x = raw.x - 1.0f;
        raw.y = 1.0f - raw.y;
        out.notes.push_back(raw);
    }
    std::sort(out.notes.begin(), out.notes.end(),
              [](const Note& a, const Note& b) { return a.millisecond < b.millisecond; });
    finishNotes(out);
    return true;
}

bool parseSspmV1(Reader& r, MapData& out, std::string* error, const ParseOptions& options) {
    r.skip(2);
    std::string id = r.line();
    (void)id;
    std::string combined = r.line();
    std::string mapperLine = r.line();
    std::uint32_t length = r.u32();
    std::uint32_t count = r.u32();
    int difficulty = r.u8();
    std::uint8_t coverType = r.u8();
    if (!r.ok) return failMsg(error, "SSPMV1 file corrupted");
    if (count > (r.size / 7) + 1) return failMsg(error, "SSPMV1 note count implausible");
    if (coverType == 2) {
        std::uint64_t coverLen = r.u64();
        if (options.keepMedia) {
            out.cover = r.blob(static_cast<std::size_t>(coverLen));
        } else {
            r.skip(static_cast<std::size_t>(coverLen));
        }
    }
    std::uint8_t hasAudio = r.u8();
    if (hasAudio) {
        std::uint64_t audioLen = r.u64();
        if (options.keepMedia) {
            out.audio = r.blob(static_cast<std::size_t>(audioLen));
            out.audioExt = sniffAudioExt(out.audio.data(), out.audio.size());
        } else {
            r.skip(static_cast<std::size_t>(audioLen));
        }
    }
    if (!r.ok) return failMsg(error, "SSPMV1 file corrupted");
    splitArtistTitle(trim(combined), out.artist, out.title);
    std::vector<std::string> mappers;
    std::size_t start = 0;
    for (size_t i = 0; i <= mapperLine.size(); ++i) {
        if (i == mapperLine.size() || mapperLine[i] == '&' || mapperLine[i] == ',') {
            std::string part = trim(mapperLine.substr(start, i - start));
            if (!part.empty()) mappers.push_back(part);
            start = i + 1;
        }
    }
    out.mappers = mappers;
    out.difficulty = difficulty;
    out.lengthMs = static_cast<int>(length);
    out.notes.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        Note raw;
        if (!readNoteRecord(r, raw)) return failMsg(error, "SSPMV1 truncated notes");
        raw.x = raw.x - 1.0f;
        raw.y = 1.0f - raw.y;
        out.notes.push_back(raw);
    }
    std::sort(out.notes.begin(), out.notes.end(),
              [](const Note& a, const Note& b) { return a.millisecond < b.millisecond; });
    finishNotes(out);
    return true;
}

bool parseSspmBytes(const std::uint8_t* data, std::size_t size, MapData& out, std::string* error,
                    const ParseOptions& options) {
    out = MapData{};
    out.sourceFormat = "sspm";
    Reader r{data, size};
    std::string magic = r.bytes(4);
    if (!r.ok || magic != "SS+m") return failMsg(error, "Incorrect file signature");
    std::uint16_t version = r.u16();
    if (!r.ok) return failMsg(error, "SSPM file corrupted");
    if (version == 1) return parseSspmV1(r, out, error, options);
    if (version == 2) return parseSspmV2(r, out, error, options);
    return failMsg(error, "Invalid SSPM version");
}

bool applyPhxmJson(const JsonValue& root, MapData& out, std::string* error) {
    const JsonValue* title = root.find("Title");
    const JsonValue* artist = root.find("Artist");
    if (!title) return failMsg(error, "PHXM metadata missing Title");
    out.title = title->asString();
    out.artist = artist ? artist->asString() : "";
    out.mappers = stringArray(root.find("Mappers"));
    if (root.find("Difficulty")) out.difficulty = static_cast<int>(root.find("Difficulty")->asNumber());
    if (root.find("DifficultyName")) out.difficultyName = root.find("DifficultyName")->asString();
    if (root.find("Length")) out.lengthMs = static_cast<int>(root.find("Length")->asNumber());
    if (root.find("Rating")) out.starRating = root.find("Rating")->asNumber();
    if (root.find("ArtistLink")) out.artistLink = root.find("ArtistLink")->asString();
    if (root.find("ArtistPlatform")) out.artistPlatform = root.find("ArtistPlatform")->asString();
    return true;
}

bool parsePhxmMetadataJson(const std::string& jsonText, MapData& out, std::string* error) {
    out = MapData{};
    out.sourceFormat = "phxm";
    JsonValue root;
    std::string jsonError;
    if (!parseJson(jsonText, root, &jsonError)) {
        if (error) *error = "PHXM metadata JSON: " + jsonError;
        return false;
    }
    return applyPhxmJson(root, out, error);
}

bool parsePhxmEntries(const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& files,
                      MapData& out, std::string* error, const ParseOptions& options) {
    out = MapData{};
    out.sourceFormat = "phxm";
    auto find = [&](const std::string& name) -> const std::vector<std::uint8_t>* {
        for (const auto& f : files) {
            if (f.first == name) return &f.second;
        }
        return nullptr;
    };
    auto findPrefix = [&](const std::string& prefix) -> const std::pair<std::string, std::vector<std::uint8_t>>* {
        for (const auto& f : files) {
            if (f.first.rfind(prefix, 0) == 0) return &f;
        }
        return nullptr;
    };
    const std::vector<std::uint8_t>* meta = find("metadata.json");
    if (!meta) return failMsg(error, "PHXM missing metadata.json");
    std::string metaText(meta->begin(), meta->end());
    MapData metaData;
    if (!parsePhxmMetadataJson(metaText, metaData, error)) return false;
    out.artist = metaData.artist;
    out.title = metaData.title;
    out.mappers = metaData.mappers;
    out.difficulty = metaData.difficulty;
    out.difficultyName = metaData.difficultyName;
    out.lengthMs = metaData.lengthMs;
    out.starRating = metaData.starRating;
    out.artistLink = metaData.artistLink;
    out.artistPlatform = metaData.artistPlatform;
    const std::vector<std::uint8_t>* objects = find("objects.phxmo");
    if (!objects) return failMsg(error, "PHXM missing objects.phxmo");
    if (!parsePhxmo(objects->data(), objects->size(), out.notes, error)) return false;
    if (options.keepMedia) {
        if (const auto* audio = findPrefix("audio.")) {
            out.audio = audio->second;
            out.audioExt = sniffAudioExt(out.audio.data(), out.audio.size());
            if (out.audioExt.empty() && audio->first.size() > 6) {
                out.audioExt = audio->first.substr(6);
            }
        }
        if (const std::vector<std::uint8_t>* cover = find("cover.png")) {
            out.cover = *cover;
        } else if (const auto* cover = findPrefix("cover.")) {
            out.cover = cover->second;
        }
    }
    out.hasVideo = find("video.mp4") != nullptr;
    finishNotes(out);
    return true;
}

bool parseSsMapV1Text(const std::string& text, const std::string& titleHint, MapData& out,
                      std::string* error) {
    out = MapData{};
    out.sourceFormat = "ssmapv1";
    out.title = titleHint;
    std::size_t lineEnd = text.find('\n');
    std::string firstLine = text.substr(0, lineEnd == std::string::npos ? text.size() : lineEnd);
    std::vector<std::string> tokens;
    std::size_t start = 0;
    for (size_t i = 0; i <= firstLine.size(); ++i) {
        if (i == firstLine.size() || firstLine[i] == ',') {
            tokens.push_back(firstLine.substr(start, i - start));
            start = i + 1;
        }
    }
    if (tokens.size() < 2) return failMsg(error, "SSMapV1 file corrupted");
    out.notes.reserve(tokens.size() - 1);
    for (size_t i = 1; i < tokens.size(); ++i) {
        const std::string& tok = tokens[i];
        if (tok.empty()) continue;
        std::size_t p1 = tok.find('|');
        std::size_t p2 = p1 == std::string::npos ? p1 : tok.find('|', p1 + 1);
        if (p1 == std::string::npos || p2 == std::string::npos) {
            return failMsg(error, "SSMapV1 file corrupted");
        }
        float a = std::strtof(tok.substr(0, p1).c_str(), nullptr);
        float b = std::strtof(tok.substr(p1 + 1, p2 - p1 - 1).c_str(), nullptr);
        int ms = std::atoi(tok.substr(p2 + 1).c_str());
        Note note;
        note.index = static_cast<int>(out.notes.size());
        note.millisecond = ms;
        note.x = 1.0f - a;
        note.y = b - 1.0f;
        out.notes.push_back(note);
    }
    if (out.notes.empty()) return failMsg(error, "SSMapV1 file corrupted: no notes");
    finishNotes(out);
    return true;
}

bool parseMapBytes(const std::uint8_t* data, std::size_t size, const std::string& fileName,
                   MapData& out, std::string* error, const ParseOptions& options) {
    if (!data || size == 0) return failMsg(error, "empty map file");
    if (size >= 4 && std::memcmp(data, "SS+m", 4) == 0) {
        return parseSspmBytes(data, size, out, error, options);
    }
    if (size >= 4 && std::memcmp(data, "PK\x03\x04", 4) == 0) {
        std::vector<ZipEntry> entries;
        std::string zipError;
        if (!readZip(data, size, entries, &zipError)) {
            if (error) *error = zipError;
            return false;
        }
        if (findEntry(entries, "map")) {
            return parseRhmBytes(data, size, out, error, options);
        }
        std::vector<std::pair<std::string, std::vector<std::uint8_t>>> files;
        for (auto& e : entries) files.emplace_back(e.name, std::move(e.data));
        return parsePhxmEntries(files, out, error, options);
    }
    std::string text(reinterpret_cast<const char*>(data), size);
    std::string titleHint = fileName;
    std::size_t slash = titleHint.find_last_of("/\\");
    if (slash != std::string::npos) titleHint = titleHint.substr(slash + 1);
    std::size_t dot = titleHint.find_last_of('.');
    if (dot != std::string::npos) titleHint = titleHint.substr(0, dot);
    return parseSsMapV1Text(text, titleHint, out, error);
}

} // namespace rhythia3ds
