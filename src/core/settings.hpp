#pragma once

#include <string>

namespace rhythia3ds {

struct Settings {
    double sensitivity = 0.5;
    double absoluteSensitivity = 1.0;
    bool absoluteInput = false;
    double tabletCenterX = 0.5;
    double tabletCenterY = 0.5;
    double tabletWidth = 0.9;
    double tabletHeight = 0.7;
    double approachRate = 30.0;
    double approachDistance = 15.0;
    bool cursorDrift = true;
    double fadeIn = 10.0;
    double fadeOut = 75.0;
    bool pushback = true;
    double cameraParallax = 0.25;
    double fov = 70.0;
    std::string skin = "default";
    std::string menuSpace = "skin";
    std::string gameSpace = "skin";
    bool spaceHitEffects = true;
    bool spaceEffects = true;
    std::string noteColors = "skin";
    double noteOpacity = 1.0;
    double noteOpacityExponent = 1.25;
    std::string noteMesh = "skin";
    double noteSize = 0.875;
    int noteColorIndex = 2;
    int bgColorIndex = 1;
    bool gridGuides = true;
    double cursorScale = 1.0;
    double cursorOpacity = 1.0;
    double cursorRotation = 0.0;
    bool cursorTrail = false;
    double trailTime = 0.05;
    double trailDetail = 100.0;
    bool useCursorInMenus = false;
    double hpLerpValue = 60.0;
    bool simpleHud = false;
    bool superSimpleHud = false;
    bool altComboCounter = false;
    bool visibilityAssist = false;
    bool hitPopups = true;
    bool missPopups = true;
    bool autoplayJukebox = true;
    double localOffsetMs = 0.0;
    bool alwaysPlayHitSound = false;
    bool enableHitSound = true;
    bool enableMissSound = true;
    bool enableMenuMusic = true;
    double volumeMaster = 50.0;
    double volumeMusic = 50.0;
    double volumeSfx = 50.0;
    double volumeHitSound = 50.0;
    double volumeMissSound = 50.0;
    double volumeMenuMusic = 50.0;
    bool displayFps = true;
    bool noFail = false;
    bool recordReplays = true;

    double approachTimeSeconds() const {
        if (approachRate == 0.0) return 0.0;
        return approachDistance / approachRate;
    }

    double noteDistance(double untilHitMs, double speed) const {
        double t = approachTimeSeconds();
        if (t <= 0.0 || speed == 0.0) return 0.0;
        return untilHitMs / (1000.0 * t) * approachDistance / speed;
    }
};

} // namespace rhythia3ds
