#pragma once

#include "judgment.hpp"

namespace rhythia3ds {

struct CursorConfig {
    bool absolute = false;
    float sensitivity = 0.5f;
    float absoluteSensitivity = 1.0f;
    bool cursorDrift = true;
    float smoothing = 0.0f;
    float fov = 70.0f;
    float calibX0 = 0.0f;
    float calibX1 = 1.0f;
    float calibY0 = 0.0f;
    float calibY1 = 1.0f;
};

class CursorMapper {
 public:
    explicit CursorMapper(const CursorConfig& config = {}) : config_(config) {}

    void setConfig(const CursorConfig& config) {
        config_ = config;
        if (config_.smoothing < 0.0f) config_.smoothing = 0.0f;
        if (config_.smoothing > 1.0f) config_.smoothing = 1.0f;
    }
    const CursorConfig& config() const { return config_; }

    Vec2f cursor() const { return clamped_; }
    Vec2f rawCursor() const { return raw_; }
    bool touching() const { return touching_; }

    void reset(Vec2f position = {0.0f, 0.0f}) {
        raw_ = position;
        clamped_ = clampCursor(position.x, position.y);
        smoothedDelta_ = {0.0f, 0.0f};
        touching_ = false;
    }

    void touchBegan(float touchX, float touchY, float screenW, float screenH) {
        touching_ = true;
        lastTouch_ = {touchX, touchY};
        smoothedDelta_ = {0.0f, 0.0f};
        if (config_.absolute) applyAbsolute(touchX, touchY, screenW, screenH);
    }

    void touchMoved(float touchX, float touchY, float screenW, float screenH) {
        if (!touching_) {
            touchBegan(touchX, touchY, screenW, screenH);
            return;
        }
        if (config_.absolute) {
            applyAbsolute(touchX, touchY, screenW, screenH);
            lastTouch_ = {touchX, touchY};
            return;
        }
        float dx = touchX - lastTouch_.x;
        float dy = touchY - lastTouch_.y;
        lastTouch_ = {touchX, touchY};
        if (dx == 0.0f && dy == 0.0f) return;
        float base = config_.sensitivity * (config_.fov / 70.0f) / 120.0f;
        float fracW = config_.calibX1 - config_.calibX0;
        float fracH = config_.calibY1 - config_.calibY0;
        if (fracW < 0.05f) fracW = 0.05f;
        if (fracH < 0.05f) fracH = 0.05f;
        Vec2f delta{dx * base / fracW, -dy * base / fracH};
        if (config_.smoothing > 0.0f) {
            float a = config_.smoothing;
            smoothedDelta_.x += (delta.x - smoothedDelta_.x) * a;
            smoothedDelta_.y += (delta.y - smoothedDelta_.y) * a;
            delta = smoothedDelta_;
        } else {
            smoothedDelta_ = {0.0f, 0.0f};
        }
        raw_.x += delta.x;
        raw_.y += delta.y;
        if (config_.cursorDrift) {
            raw_ = clampCursor(raw_.x, raw_.y);
            clamped_ = raw_;
        } else {
            clamped_ = clampCursor(raw_.x, raw_.y);
        }
    }

    void touchEnded() {
        touching_ = false;
        smoothedDelta_ = {0.0f, 0.0f};
    }

    Vec2f update(bool down, float touchX, float touchY, float screenW, float screenH) {
        if (down) {
            if (!touching_) {
                touchBegan(touchX, touchY, screenW, screenH);
            } else {
                touchMoved(touchX, touchY, screenW, screenH);
            }
        } else if (touching_) {
            touchEnded();
        }
        return clamped_;
    }

 private:
    void applyAbsolute(float touchX, float touchY, float screenW, float screenH) {
        float nx = 0.5f;
        float ny = 0.5f;
        if (screenW > 0.0f && config_.calibX1 > config_.calibX0) {
            nx = (touchX / screenW - config_.calibX0) / (config_.calibX1 - config_.calibX0);
        }
        if (screenH > 0.0f && config_.calibY1 > config_.calibY0) {
            ny = (touchY / screenH - config_.calibY0) / (config_.calibY1 - config_.calibY0);
        }
        nx = nx < 0.0f ? 0.0f : (nx > 1.0f ? 1.0f : nx);
        ny = ny < 0.0f ? 0.0f : (ny > 1.0f ? 1.0f : ny);
        float b = static_cast<float>(kBounds) * config_.absoluteSensitivity;
        raw_.x = (nx * 2.0f - 1.0f) * b;
        raw_.y = (1.0f - ny * 2.0f) * b;
        clamped_ = clampCursor(raw_.x, raw_.y);
        if (config_.cursorDrift) raw_ = clamped_;
    }

    CursorConfig config_;
    Vec2f raw_{0.0f, 0.0f};
    Vec2f clamped_{0.0f, 0.0f};
    Vec2f lastTouch_{0.0f, 0.0f};
    Vec2f smoothedDelta_{0.0f, 0.0f};
    bool touching_ = false;
};

} // namespace rhythia3ds
