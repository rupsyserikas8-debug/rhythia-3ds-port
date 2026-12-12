#include "judgment.hpp"

#include <algorithm>

namespace rhythia3ds {

bool cursorHitsNote(float cursorX, float cursorY, const Note& note) {
    double h = kHitBoxSize;
    return static_cast<double>(cursorX) + h >= static_cast<double>(note.x) - 0.5 &&
           static_cast<double>(cursorX) - h <= static_cast<double>(note.x) + 0.5 &&
           static_cast<double>(cursorY) + h >= static_cast<double>(note.y) - 0.5 &&
           static_cast<double>(cursorY) - h <= static_cast<double>(note.y) + 0.5;
}

bool isPastHitWindow(int noteMs, double progressMs, double speed, int hitWindowMs) {
    return static_cast<double>(noteMs) < progressMs - static_cast<double>(hitWindowMs) * speed;
}

Vec2f clampCursor(float x, float y) {
    const float b = static_cast<float>(kBounds);
    return {std::clamp(x, -b, b), std::clamp(y, -b, b)};
}

double timingFactor(double errorMs) {
    return 1.0 - std::max(0.0, std::abs(errorMs) - 25.0) / 150.0;
}

std::uint32_t scoreGainForHit(double errorMs, std::uint32_t comboMultiplier, double modsMultiplier,
                              double speed) {
    double gain = 100.0 * static_cast<double>(comboMultiplier) * modsMultiplier *
                  timingFactor(errorMs) * ((speed - 1.0) / 2.5 + 1.0);
    if (gain <= 0.0) return 0;
    return static_cast<std::uint32_t>(gain);
}

void AttemptStats::init(std::uint32_t totalNotes, double speedValue, double modsMultiplierValue) {
    hits = 0;
    misses = 0;
    judged = 0;
    score = 0;
    combo = 0;
    maxCombo = 0;
    comboMultiplier = 1;
    comboMultiplierProgress = 0;
    comboMultiplierIncrement = std::max<std::uint32_t>(2u, totalNotes / 200u);
    health = 100.0;
    healthStep = 15.0;
    accuracyValue = 100.0;
    speed = speedValue;
    modsMultiplier = modsMultiplierValue;
    lastErrorMs = 0.0;
    lastGain = 0;
}

void AttemptStats::recomputeAccuracy() {
    if (judged == 0) {
        accuracyValue = 100.0;
        return;
    }
    accuracyValue = std::floor(static_cast<double>(hits) / static_cast<double>(judged) * 10000.0) / 100.0;
}

void AttemptStats::applyHealth(bool hit) {
    if (hit) {
        healthStep = std::max(healthStep / 1.45, 15.0);
        health = std::min(100.0, health + healthStep / 1.75);
    } else {
        health = std::max(0.0, health - healthStep);
        healthStep = std::min(healthStep * 1.2, 100.0);
    }
}

void AttemptStats::onHit(int noteIndex, double progressMs, const Note& note) {
    (void)noteIndex;
    double errorMs = (progressMs - static_cast<double>(note.millisecond)) / speed;
    lastErrorMs = errorMs;
    lastGain = scoreGainForHit(errorMs, comboMultiplier, modsMultiplier, speed);
    hits++;
    judged++;
    recomputeAccuracy();
    combo++;
    if (combo > maxCombo) maxCombo = combo;
    comboMultiplierProgress++;
    score += lastGain;
    if (comboMultiplierProgress == comboMultiplierIncrement && comboMultiplier < 8) {
        comboMultiplierProgress = (comboMultiplier == 7) ? comboMultiplierIncrement : 0;
        comboMultiplier++;
    }
    applyHealth(true);
}

void AttemptStats::onMiss(int noteIndex) {
    (void)noteIndex;
    misses++;
    judged++;
    recomputeAccuracy();
    combo = 0;
    comboMultiplierProgress = 0;
    comboMultiplier = std::max<std::uint32_t>(1u, comboMultiplier - 1);
    applyHealth(false);
}

} // namespace rhythia3ds
