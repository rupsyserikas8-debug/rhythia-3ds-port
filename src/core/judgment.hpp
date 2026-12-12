#pragma once

#include "beatmap.hpp"

#include <cmath>
#include <cstdint>

namespace rhythia3ds {

struct Vec2f {
    float x = 0.0f;
    float y = 0.0f;
};

bool cursorHitsNote(float cursorX, float cursorY, const Note& note);
bool isPastHitWindow(int noteMs, double progressMs, double speed, int hitWindowMs = kHitWindowMs);
Vec2f clampCursor(float x, float y);

class AttemptStats {
 public:
    void init(std::uint32_t totalNotes, double speed, double modsMultiplier = 1.0);
    void onHit(int noteIndex, double progressMs, const Note& note);
    void onMiss(int noteIndex);

    double accuracy() const { return accuracyValue; }
    bool failed() const { return health <= 0.0; }

    std::uint32_t hits = 0;
    std::uint32_t misses = 0;
    std::uint32_t judged = 0;
    std::uint32_t score = 0;
    std::uint32_t combo = 0;
    std::uint32_t maxCombo = 0;
    std::uint32_t comboMultiplier = 1;
    std::uint32_t comboMultiplierProgress = 0;
    std::uint32_t comboMultiplierIncrement = 2;
    double health = 100.0;
    double healthStep = 15.0;
    double accuracyValue = 100.0;
    double speed = 1.0;
    double modsMultiplier = 1.0;
    double lastErrorMs = 0.0;
    std::uint32_t lastGain = 0;

 private:
    void applyHealth(bool hit);
    void recomputeAccuracy();
};

double timingFactor(double errorMs);
std::uint32_t scoreGainForHit(double errorMs, std::uint32_t comboMultiplier, double modsMultiplier,
                              double speed);

} // namespace rhythia3ds
