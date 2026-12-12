#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rhythia3ds {

struct Note {
    int index = 0;
    int millisecond = 0;
    float x = 0.0f;
    float y = 0.0f;
};

struct MapData {
    std::string artist;
    std::string title;
    std::string difficultyName;
    std::string legacyId;
    std::string artistLink;
    std::string artistPlatform;
    std::string sourceFormat;
    std::vector<std::string> mappers;
    std::vector<std::string> tags;
    int difficulty = 0;
    int lengthMs = 0;
    int durationMs = 0;
    double starRating = 0.0;
    std::vector<Note> notes;
    std::vector<std::uint8_t> audio;
    std::string audioExt;
    std::vector<std::uint8_t> cover;
    bool hasVideo = false;
};

inline const char* difficultyName(int difficulty) {
    static const char* names[] = {"N/A", "Easy", "Medium", "Hard", "Insane", "Illogical"};
    if (difficulty < 0 || difficulty > 5) return names[0];
    return names[difficulty];
}

constexpr double kGridSize = 3.0;
constexpr double kCursorSize = 0.2625;
constexpr double kBounds = kGridSize / 2.0 - kCursorSize / 2.0;
constexpr double kHitBoxSize = 0.07;
constexpr int kHitWindowMs = 55;
constexpr int kBreakTimeMs = 4000;

} // namespace rhythia3ds
