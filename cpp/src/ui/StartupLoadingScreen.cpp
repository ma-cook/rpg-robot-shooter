#include "ui/StartupLoadingScreen.hpp"

#include <algorithm>
#include <cmath>

#include "audio/SoundSystem.hpp"
#include "world/SurfaceTextures.hpp"

namespace {
constexpr Color kBgDeep{8, 11, 17, 255};
constexpr Color kGridLine{32, 68, 92, 34};
constexpr Color kCyanBright{140, 235, 255, 255};
constexpr Color kCyanCore{76, 206, 255, 255};
constexpr Color kBlueMid{44, 134, 230, 255};
constexpr Color kAmberAccent{248, 178, 62, 255};
constexpr Color kTextMuted{182, 204, 224, 195};

constexpr float kMinDisplaySec = 0.25f;
constexpr float kFadeOutSec = 0.20f;

void drawHexRing(Vector2 center, float radius, float rotationRad, float thickness, Color col) {
    Vector2 pts[7]{};
    for (int i = 0; i <= 6; ++i) {
        const float a = rotationRad + static_cast<float>(i) * (PI / 3.0f);
        pts[i] = Vector2{center.x + std::cos(a) * radius, center.y + std::sin(a) * radius};
    }
    for (int i = 0; i < 6; ++i) {
        DrawLineEx(pts[i], pts[i + 1], thickness, col);
    }
}
}  // namespace

void StartupLoadingScreen::start() {
    stage_ = Stage::WaitingBackground;
    elapsed_ = 0.0f;
    finishElapsed_ = 0.0f;
    displayedProgress_ = 0.0f;
    framesDrawn_ = 0;
    texturesUploaded_ = false;
    audioUploaded_ = false;
    done_ = false;
}

bool StartupLoadingScreen::update(float dt) {
    if (done_) return true;

    const float clampedDt = std::clamp(dt, 0.0f, 0.05f);
    elapsed_ += clampedDt;
    ++framesDrawn_;

    float targetProgress = 0.12f;

    // Wait at least 2 rendered frames before performing main-thread GPU/audio
    // uploads so the futuristic spinner appears immediately on window launch.
    if (stage_ == Stage::WaitingBackground) {
        const bool texReady = SurfaceTextures::isBackgroundPrewarmReady();
        const bool audioReady = SoundSystem::isBackgroundPrewarmReady();
        // Smoothly glide while background threads decode JPGs + OGGs.
        const float timeCrawl = 0.56f * (1.0f - std::exp(-elapsed_ * 1.15f));
        targetProgress = 0.08f + timeCrawl + (texReady ? 0.10f : 0.0f) + (audioReady ? 0.08f : 0.0f);
        if (framesDrawn_ >= 2 && texReady && audioReady) {
            stage_ = Stage::UploadTextures;
        }
    } else if (stage_ == Stage::UploadTextures) {
        targetProgress = 0.84f;
        SurfaceTextures::finishBackgroundPrewarmUpload();
        texturesUploaded_ = true;
        stage_ = Stage::UploadAudio;
    } else if (stage_ == Stage::UploadAudio) {
        targetProgress = 0.96f;
        SoundSystem::finishBackgroundPrewarmUpload();
        audioUploaded_ = true;
        stage_ = Stage::Finishing;
        finishElapsed_ = 0.0f;
    } else if (stage_ == Stage::Finishing) {
        targetProgress = 1.0f;
        if (elapsed_ >= kMinDisplaySec) {
            finishElapsed_ += clampedDt;
            if (finishElapsed_ >= kFadeOutSec) {
                displayedProgress_ = 1.0f;
                done_ = true;
                return true;
            }
        }
    }

    const float blend = 1.0f - std::exp(-8.5f * clampedDt);
    displayedProgress_ = std::max(displayedProgress_,
                                  displayedProgress_ + (targetProgress - displayedProgress_) * blend);
    if (stage_ == Stage::Finishing && displayedProgress_ > 0.992f) {
        displayedProgress_ = 1.0f;
    }
    return false;
}

void StartupLoadingScreen::draw() const {
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    const Vector2 center{sw * 0.5f, sh * 0.47f};

    const float fadeAlpha =
        (stage_ == Stage::Finishing && elapsed_ >= kMinDisplaySec)
            ? std::clamp(1.0f - finishElapsed_ / kFadeOutSec, 0.0f, 1.0f)
            : 1.0f;

    // 1. Deep dark mech-OS backdrop + subtle tactical coordinate grid & scanlines.
    DrawRectangle(0, 0, static_cast<int>(sw), static_cast<int>(sh), kBgDeep);

    constexpr float kGridStep = 64.0f;
    const Color gridCol = Fade(kGridLine, fadeAlpha);
    for (float x = std::fmod(sw * 0.5f, kGridStep); x < sw; x += kGridStep) {
        DrawLine(static_cast<int>(x), 0, static_cast<int>(x), static_cast<int>(sh), gridCol);
    }
    for (float y = std::fmod(sh * 0.5f, kGridStep); y < sh; y += kGridStep) {
        DrawLine(0, static_cast<int>(y), static_cast<int>(sw), static_cast<int>(y), gridCol);
    }

    // Subtle moving horizontal holographic scanline band.
    const float scanY = std::fmod(elapsed_ * 145.0f, sh + 120.0f) - 60.0f;
    DrawRectangleGradientV(0, static_cast<int>(scanY - 34.0f), static_cast<int>(sw), 34,
                           Fade(kCyanCore, 0.0f), Fade(kCyanCore, 0.045f * fadeAlpha));
    DrawRectangleGradientV(0, static_cast<int>(scanY), static_cast<int>(sw), 34,
                           Fade(kCyanCore, 0.045f * fadeAlpha), Fade(kCyanCore, 0.0f));

    // Corner HUD frame brackets.
    const float pad = 34.0f;
    const float arm = 26.0f;
    const Color cornerCol = Fade(kCyanBright, 0.42f * fadeAlpha);
    DrawLineEx(Vector2{pad, pad}, Vector2{pad + arm, pad}, 2.0f, cornerCol);
    DrawLineEx(Vector2{pad, pad}, Vector2{pad, pad + arm}, 2.0f, cornerCol);
    DrawLineEx(Vector2{sw - pad, pad}, Vector2{sw - pad - arm, pad}, 2.0f, cornerCol);
    DrawLineEx(Vector2{sw - pad, pad}, Vector2{sw - pad, pad + arm}, 2.0f, cornerCol);
    DrawLineEx(Vector2{pad, sh - pad}, Vector2{pad + arm, sh - pad}, 2.0f, cornerCol);
    DrawLineEx(Vector2{pad, sh - pad}, Vector2{pad, sh - pad - arm}, 2.0f, cornerCol);
    DrawLineEx(Vector2{sw - pad, sh - pad}, Vector2{sw - pad - arm, sh - pad}, 2.0f, cornerCol);
    DrawLineEx(Vector2{sw - pad, sh - pad}, Vector2{sw - pad, sh - pad - arm}, 2.0f, cornerCol);

    // 2. Futuristic multi-layered counter-rotating orbital loading spinner.
    const float outerR = std::clamp(std::min(sw, sh) * 0.115f, 76.0f, 118.0f);
    const float midR = outerR * 0.74f;
    const float innerR = outerR * 0.49f;
    const float coreR = outerR * 0.24f;
    const float pulse = 0.5f + 0.5f * std::sin(elapsed_ * 4.4f);

    // Soft radial ambient glow behind spinner.
    DrawCircleGradient(static_cast<int>(center.x), static_cast<int>(center.y),
                       outerR * 1.45f,
                       Fade(kCyanCore, (0.14f + 0.05f * pulse) * fadeAlpha),
                       Fade(kBgDeep, 0.0f));

    // Faint structural guide rings.
    DrawRing(center, outerR - 1.2f, outerR + 1.2f, 0.0f, 360.0f, 72,
             Fade(kCyanBright, 0.15f * fadeAlpha));
    DrawRing(center, midR - 1.0f, midR + 1.0f, 0.0f, 360.0f, 64,
             Fade(kBlueMid, 0.20f * fadeAlpha));

    // 24 precision telemetry radial ticks outside the outer ring.
    const float tickBaseDeg = elapsed_ * 18.0f;
    for (int i = 0; i < 24; ++i) {
        const float deg = tickBaseDeg + static_cast<float>(i) * 15.0f;
        const float rad = deg * DEG2RAD;
        const bool major = (i % 6 == 0);
        const float r0 = outerR + (major ? 6.0f : 8.0f);
        const float r1 = outerR + (major ? 18.0f : 13.0f);
        const Color tCol = major ? Fade(kCyanBright, 0.72f * fadeAlpha)
                                 : Fade(kCyanCore, 0.30f * fadeAlpha);
        DrawLineEx(Vector2{center.x + std::cos(rad) * r0, center.y + std::sin(rad) * r0},
                   Vector2{center.x + std::cos(rad) * r1, center.y + std::sin(rad) * r1},
                   major ? 2.2f : 1.3f, tCol);
    }

    // Outer clockwise 3-segment sweeping cyan arcs (with bright leading halo).
    const float outerSpinDeg = elapsed_ * 145.0f;
    for (int s = 0; s < 3; ++s) {
        const float a0 = outerSpinDeg + static_cast<float>(s) * 120.0f;
        const float a1 = a0 + 72.0f;
        DrawRing(center, outerR - 5.5f, outerR + 3.5f, a0, a1, 28,
                 Fade(kCyanCore, 0.22f * fadeAlpha));
        DrawRing(center, outerR - 3.4f, outerR + 1.4f, a0, a1, 28,
                 Fade(kCyanBright, 0.92f * fadeAlpha));
        // Bright leading node on each outer arc.
        const float tipRad = a1 * DEG2RAD;
        const Vector2 tip{center.x + std::cos(tipRad) * (outerR - 1.0f),
                          center.y + std::sin(tipRad) * (outerR - 1.0f)};
        DrawCircleV(tip, 4.2f, Fade(kCyanBright, 0.95f * fadeAlpha));
    }

    // Middle counter-rotating dual-arc gyro ring (warm amber + electric blue).
    const float midSpinDeg = -elapsed_ * 205.0f;
    for (int s = 0; s < 2; ++s) {
        const float a0 = midSpinDeg + static_cast<float>(s) * 180.0f;
        const float a1 = a0 + 112.0f;
        const Color arcCol = (s == 0) ? kAmberAccent : kCyanCore;
        DrawRing(center, midR - 4.5f, midR + 2.5f, a0, a1, 32,
                 Fade(arcCol, 0.22f * fadeAlpha));
        DrawRing(center, midR - 2.6f, midR + 0.8f, a0, a1, 32,
                 Fade(arcCol, 0.90f * fadeAlpha));
        const float nodeRad = a0 * DEG2RAD;
        const Vector2 node{center.x + std::cos(nodeRad) * (midR - 0.9f),
                           center.y + std::sin(nodeRad) * (midR - 0.9f)};
        DrawCircleV(node, 3.6f, Fade(arcCol, 0.98f * fadeAlpha));
    }

    // Inner fast-spinning segmented tech ring.
    const float innerSpinDeg = elapsed_ * 310.0f;
    for (int s = 0; s < 4; ++s) {
        const float a0 = innerSpinDeg + static_cast<float>(s) * 90.0f;
        DrawRing(center, innerR - 2.6f, innerR + 1.4f, a0, a0 + 42.0f, 16,
                 Fade(kCyanBright, 0.78f * fadeAlpha));
    }

    // Center pulsing double-hexagon reactor core glyph.
    drawHexRing(center, coreR * (1.02f + 0.06f * pulse), elapsed_ * 0.95f, 2.2f,
                Fade(kCyanBright, (0.72f + 0.22f * pulse) * fadeAlpha));
    drawHexRing(center, coreR * 0.56f, -elapsed_ * 1.45f, 1.6f,
                Fade(kAmberAccent, (0.65f + 0.25f * pulse) * fadeAlpha));
    DrawCircleV(center, 4.0f + 1.4f * pulse, Fade(kCyanBright, 0.95f * fadeAlpha));

    // 3. Title header above spinner + status & progress readout below.
    const char* title = "FPS ROBOT DUEL";
    constexpr int kTitleSize = 36;
    const int titleW = MeasureText(title, kTitleSize);
    DrawText(title,
             static_cast<int>(center.x - static_cast<float>(titleW) * 0.5f),
             static_cast<int>(center.y - outerR - 84.0f),
             kTitleSize, Fade(kCyanBright, 0.95f * fadeAlpha));

    const int pct = std::clamp(static_cast<int>(std::round(displayedProgress_ * 100.0f)), 0, 100);
    const char* statusLine = "INITIALIZING NEURAL SYSTEMS...";
    if (stage_ == Stage::WaitingBackground) {
        const bool texReady = SurfaceTextures::isBackgroundPrewarmReady();
        const bool audioReady = SoundSystem::isBackgroundPrewarmReady();
        if (!texReady && !audioReady) {
            statusLine = "LOADING SURFACE TEXTURES & AUDIO ASSETS...";
        } else if (!texReady) {
            statusLine = "DECODING PBR SURFACE TEXTURES...";
        } else if (!audioReady) {
            statusLine = "DECODING SPATIAL AUDIO BANKS...";
        } else {
            statusLine = "PREPARING GPU ASSET UPLOAD...";
        }
    } else if (stage_ == Stage::UploadTextures) {
        statusLine = "UPLOADING SURFACE TEXTURES TO GPU...";
    } else if (stage_ == Stage::UploadAudio) {
        statusLine = "INITIALIZING AUDIO BANKS...";
    } else {
        statusLine = "ALL SYSTEMS ONLINE";
    }

    const char* pctTxt = TextFormat("LOADING  %02d%%", pct);
    constexpr int kPctSize = 18;
    const int pctW = MeasureText(pctTxt, kPctSize);
    const float pctY = center.y + outerR + 34.0f;
    DrawText(pctTxt,
             static_cast<int>(center.x - static_cast<float>(pctW) * 0.5f),
             static_cast<int>(pctY),
             kPctSize, Fade(kCyanBright, 0.92f * fadeAlpha));

    // Sleek segmented progress bar under percentage readout.
    const float barW = 280.0f;
    const float barH = 6.0f;
    const Rectangle barBg{center.x - barW * 0.5f, pctY + 28.0f, barW, barH};
    DrawRectangleRec(barBg, Fade(Color{18, 28, 42, 255}, fadeAlpha));
    DrawRectangleLinesEx(Rectangle{barBg.x - 1.0f, barBg.y - 1.0f, barBg.width + 2.0f, barBg.height + 2.0f},
                         1.0f, Fade(kCyanBright, 0.35f * fadeAlpha));
    const float fillW = std::clamp(displayedProgress_, 0.0f, 1.0f) * barW;
    if (fillW > 1.0f) {
        DrawRectangleRec(Rectangle{barBg.x, barBg.y, fillW, barH},
                         Fade(kCyanCore, 0.92f * fadeAlpha));
        DrawRectangleRec(Rectangle{barBg.x + std::max(0.0f, fillW - 10.0f), barBg.y,
                                   std::min(10.0f, fillW), barH},
                         Fade(kAmberAccent, 0.95f * fadeAlpha));
    }

    constexpr int kStatusSize = 13;
    const int statusW = MeasureText(statusLine, kStatusSize);
    DrawText(statusLine,
             static_cast<int>(center.x - static_cast<float>(statusW) * 0.5f),
             static_cast<int>(barBg.y + 18.0f),
             kStatusSize, Fade(kTextMuted, fadeAlpha));
}
