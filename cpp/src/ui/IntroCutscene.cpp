#include "ui/IntroCutscene.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Input.hpp"

namespace {
constexpr const char* kDialogueText = "It is finally time.......";
constexpr float kDialoguePopStartSec = 0.55f;
constexpr float kDialogueTypeSpeed = 20.0f;  // chars per second
constexpr double kTimeCurveExp = 10.5;       // smooth hours -> days -> 10.2 years curve
}  // namespace

IntroCutscene::~IntroCutscene() { unload(); }

void IntroCutscene::unload() {
    if (artwork_.id != 0) {
        UnloadTexture(artwork_);
        artwork_ = Texture2D{};
    }
}

Texture2D IntroCutscene::loadArtworkTexture(StarterMech mech) {
    const char* filenames[4] = {
        (mech == StarterMech::SR1) ? "intro_sr1.png"
                                   : ((mech == StarterMech::SR3) ? "intro_sr3.png" : "intro_sr2.png"),
        (mech == StarterMech::SR1) ? "intro_sr1.jpg"
                                   : ((mech == StarterMech::SR3) ? "intro_sr3.jpg" : "intro_sr2.jpg"),
        "intro_sr2.png",
        "intro_sr2.jpg",
    };
    const char* prefixes[] = {
        "assets/cutscenes/",
        "../assets/cutscenes/",
        "cpp/assets/cutscenes/",
    };
    char path[256];
    for (const char* filename : filenames) {
        for (const char* prefix : prefixes) {
            std::snprintf(path, sizeof(path), "%s%s", prefix, filename);
            if (!FileExists(path)) continue;
            Texture2D tex = LoadTexture(path);
            if (tex.id != 0) {
                SetTextureFilter(tex, TEXTURE_FILTER_BILINEAR);
                return tex;
            }
        }
    }
    return Texture2D{};
}

void IntroCutscene::start(StarterMech mech) {
    unload();
    mech_ = mech;
    phase_ = Phase::Scene;
    sceneElapsed_ = 0.0f;
    uploadElapsed_ = 0.0f;
    doneHoldElapsed_ = 0.0f;
    doneHoldDurationSec_ = kUploadDoneHoldSec;
    waitingForLoad_ = false;
    artwork_ = loadArtworkTexture(mech);
    ShowCursor();
}

void IntroCutscene::advanceToUpload() {
    if (phase_ == Phase::Scene) {
        phase_ = Phase::Uploading;
        uploadElapsed_ = 0.0f;
        doneHoldElapsed_ = 0.0f;
        waitingForLoad_ = false;
    }
}

float IntroCutscene::uploadProgress() const {
    if (phase_ == Phase::Scene) return 0.0f;
    if (phase_ == Phase::Done) return 1.0f;
    const float raw = std::clamp(uploadElapsed_ / kUploadDurationSec, 0.0f, 1.0f);
    if (waitingForLoad_) return std::min(raw, 0.99f);
    return raw;
}

float IntroCutscene::mainPowerProgress() const {
    const float p = uploadProgress();
    if (p < kMainPowerStartThreshold) return 0.0f;
    const float span = std::max(0.001f, 1.0f - kMainPowerStartThreshold);
    return std::clamp((p - kMainPowerStartThreshold) / span, 0.0f, 1.0f);
}

bool IntroCutscene::memoryCorruptionWarningActive() const {
    return phase_ == Phase::Uploading && uploadProgress() >= kMemoryCorruptionThreshold;
}

bool IntroCutscene::mainPowerInitActive() const {
    return phase_ == Phase::Uploading &&
           uploadProgress() >= kMainPowerStartThreshold &&
           !proximityAlertActive();
}

bool IntroCutscene::proximityAlertActive() const {
    return phase_ == Phase::Uploading && !waitingForLoad_ && uploadProgress() >= 0.9999f;
}

double IntroCutscene::simulatedHoursForProgress(float progress) {
    const double u = std::clamp(static_cast<double>(progress), 0.0, 1.0);
    if (u <= 0.0) return 0.0;
    if (u >= 1.0) return kFinalHours;
    const double denom = std::exp(kTimeCurveExp) - 1.0;
    return kFinalHours * (std::exp(kTimeCurveExp * u) - 1.0) / denom;
}

std::string IntroCutscene::formatElapsedHours(double hours, float progress) {
    char buf[64];
    if (progress >= 0.9999f) {
        std::snprintf(buf, sizeof(buf), "%.1f years", kFinalYears);
        return std::string(buf);
    }
    if (hours < 48.0) {
        std::snprintf(buf, sizeof(buf), "%.1f hours", std::max(0.0, hours));
    } else if (hours < kHoursPerYear) {
        std::snprintf(buf, sizeof(buf), "%.1f days", hours / 24.0);
    } else {
        const double years = std::min(kFinalYears, hours / kHoursPerYear);
        std::snprintf(buf, sizeof(buf), "%.1f years", years);
    }
    return std::string(buf);
}

double IntroCutscene::simulatedHours() const {
    return simulatedHoursForProgress(uploadProgress());
}

std::string IntroCutscene::formattedTimeTaken() const {
    return formatElapsedHours(simulatedHours(), uploadProgress());
}

IntroCutsceneAction IntroCutscene::update(float dt, bool matchReady) {
    const float clampedDt = std::clamp(dt, 0.0f, 0.1f);
    if (phase_ == Phase::Scene) {
        sceneElapsed_ += clampedDt;
        const bool skipPressed =
            sceneElapsed_ >= kSceneMinSkipSec &&
            (IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_ENTER) ||
             IsKeyPressed(KEY_E) || IsMouseButtonPressed(MOUSE_BUTTON_LEFT) ||
             InputManager::uiConfirmPressed());
        if (skipPressed || sceneElapsed_ >= kSceneAutoAdvanceSec) {
            advanceToUpload();
        }
        return IntroCutsceneAction::None;
    }

    if (phase_ == Phase::Uploading) {
        if (uploadElapsed_ < kUploadDurationSec) {
            uploadElapsed_ = std::min(kUploadDurationSec, uploadElapsed_ + clampedDt);
            waitingForLoad_ = (uploadElapsed_ >= kUploadDurationSec && !matchReady);
        } else if (!matchReady) {
            // Keep the terminal upload animating at 99% until background match loading finishes.
            waitingForLoad_ = true;
        } else {
            waitingForLoad_ = false;
            doneHoldElapsed_ += clampedDt;
            if (doneHoldElapsed_ >= doneHoldDurationSec_) {
                phase_ = Phase::Done;
                return IntroCutsceneAction::Finished;
            }
        }
        return IntroCutsceneAction::None;
    }

    return IntroCutsceneAction::Finished;
}

void IntroCutscene::draw() const {
    const int sw = std::max(1, GetScreenWidth());
    const int sh = std::max(1, GetScreenHeight());

    if (phase_ == Phase::Scene) {
        ClearBackground(BLACK);

        // 1. Detailed fullscreen cutscene artwork with subtle cinematic zoom.
        if (artwork_.id != 0) {
            const float texAspect =
                static_cast<float>(artwork_.width) / std::max(1.0f, static_cast<float>(artwork_.height));
            const float scrAspect = static_cast<float>(sw) / static_cast<float>(sh);
            const float zoom = 1.0f + 0.032f * std::clamp(sceneElapsed_ / kSceneAutoAdvanceSec, 0.0f, 1.0f);

            float drawW = static_cast<float>(sw) * zoom;
            float drawH = static_cast<float>(sh) * zoom;
            if (scrAspect > texAspect) {
                drawH = drawW / texAspect;
            } else {
                drawW = drawH * texAspect;
            }
            const Rectangle src{0.0f, 0.0f, static_cast<float>(artwork_.width),
                                static_cast<float>(artwork_.height)};
            const Rectangle dst{(static_cast<float>(sw) - drawW) * 0.5f,
                                (static_cast<float>(sh) - drawH) * 0.5f,
                                drawW, drawH};
            DrawTexturePro(artwork_, src, dst, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
        } else {
            DrawRectangleGradientV(0, 0, sw, sh, Color{10, 14, 20, 255}, Color{4, 6, 10, 255});
        }

        // Subtle dark lower gradient so the dialogue box reads sharply.
        DrawRectangleGradientV(0, sh - 220, sw, 220, Color{0, 0, 0, 0}, Color{0, 0, 0, 190});

        // 2. Pop-up dialogue box at the bottom of the screen.
        if (sceneElapsed_ >= kDialoguePopStartSec) {
            const float popT = std::clamp((sceneElapsed_ - kDialoguePopStartSec) / 0.28f, 0.0f, 1.0f);
            const float ease = 1.0f - (1.0f - popT) * (1.0f - popT);
            const int boxW = std::min(840, sw - 120);
            const int boxH = 112;
            const int boxX = (sw - boxW) / 2;
            const int targetY = sh - boxH - 46;
            const int boxY = targetY + static_cast<int>((1.0f - ease) * 28.0f);
            const unsigned char bgAlpha = static_cast<unsigned char>(225.0f * ease);
            const unsigned char borderAlpha = static_cast<unsigned char>(235.0f * ease);

            DrawRectangle(boxX, boxY, boxW, boxH, Color{8, 13, 20, bgAlpha});
            DrawRectangleLinesEx(Rectangle{static_cast<float>(boxX), static_cast<float>(boxY),
                                           static_cast<float>(boxW), static_cast<float>(boxH)},
                                 2.0f, Color{72, 198, 232, borderAlpha});
            // Corner accent brackets
            const Color bracketCol{105, 232, 255, borderAlpha};
            const int bLen = 18;
            DrawRectangle(boxX - 1, boxY - 1, bLen, 3, bracketCol);
            DrawRectangle(boxX - 1, boxY - 1, 3, bLen, bracketCol);
            DrawRectangle(boxX + boxW - bLen + 1, boxY - 1, bLen, 3, bracketCol);
            DrawRectangle(boxX + boxW - 2, boxY - 1, 3, bLen, bracketCol);
            DrawRectangle(boxX - 1, boxY + boxH - 2, bLen, 3, bracketCol);
            DrawRectangle(boxX - 1, boxY + boxH - bLen + 1, 3, bLen, bracketCol);
            DrawRectangle(boxX + boxW - bLen + 1, boxY + boxH - 2, bLen, 3, bracketCol);
            DrawRectangle(boxX + boxW - 2, boxY + boxH - bLen + 1, 3, bLen, bracketCol);

            // Typewriter reveal of "It is finally time......."
            const int totalChars = static_cast<int>(std::strlen(kDialogueText));
            const int shownChars = std::clamp(
                static_cast<int>((sceneElapsed_ - kDialoguePopStartSec) * kDialogueTypeSpeed),
                0, totalChars);
            char partial[64];
            std::snprintf(partial, sizeof(partial), "%.*s", shownChars, kDialogueText);
            const int fontSize = 30;
            const int textY = boxY + (boxH - fontSize) / 2 - 4;
            DrawText(partial, boxX + 36, textY, fontSize, Color{230, 244, 252, borderAlpha});

            // Continue prompt once typing finishes
            if (shownChars >= totalChars) {
                const char* prompt = "[SPACE / CLICK]";
                const int pSize = 15;
                const int pw = MeasureText(prompt, pSize);
                const float pulse = 0.55f + 0.45f * std::sin(sceneElapsed_ * 5.0f);
                DrawText(prompt, boxX + boxW - pw - 22, boxY + boxH - 26, pSize,
                         Color{110, 212, 238, static_cast<unsigned char>(210.0f * pulse)});
            }
        }

        // Smooth fade-in from black on opening 0.5s
        if (sceneElapsed_ < 0.5f) {
            const float fade = 1.0f - (sceneElapsed_ / 0.5f);
            DrawRectangle(0, 0, sw, sh,
                          Color{0, 0, 0, static_cast<unsigned char>(255.0f * fade)});
        }
        return;
    }

    // --- Phase 2: Black Screen Terminal Upload -------------------------------
    ClearBackground(BLACK);

    // Subtle CRT terminal horizontal scanlines
    for (int y = 0; y < sh; y += 4) {
        DrawLine(0, y, sw, y, Color{14, 32, 26, 48});
    }

    const float p = uploadProgress();
    const float mp = mainPowerProgress();
    const bool proxAlert = proximityAlertActive();
    const bool memCorrupt = memoryCorruptionWarningActive();
    const bool showMainPowerBar = mainPowerInitActive();
    const int pct = std::clamp(static_cast<int>(std::lround(p * 100.0f)), 0, 100);
    const int mpPct = std::clamp(static_cast<int>(std::lround(mp * 100.0f)), 0, 100);
    const std::string timeStr = formattedTimeTaken();
    const char* unitCode =
        (mech_ == StarterMech::SR1) ? "SR1-RECON"
                                    : ((mech_ == StarterMech::SR3) ? "SR3-HEAVY" : "SR2-COMBAT");

    const int panelW = std::min(780, sw - 120);
    const int panelX = (sw - panelW) / 2;
    const int centerY = sh / 2;

    const Color termBright{96, 255, 178, 255};
    const Color termDim{52, 168, 122, 220};
    const Color termBorder{48, 190, 138, 200};
    const float animClock = uploadElapsed_ + doneHoldElapsed_;

    // Subtle terminal header line
    const char* sysLine = TextFormat("> NEURAL TRANSFER // TARGET CHASSIS: %s", unitCode);
    DrawText(sysLine, panelX, centerY - 146, 18, termDim);
    DrawRectangle(panelX, centerY - 118, panelW, 1, Color{36, 120, 88, 150});

    // Flashing warning on the right side once upload passes 50%:
    // "MEMORY CORRUPTION DETECTED"
    if (memCorrupt) {
        const float flash = 0.5f + 0.5f * std::sin(animClock * 11.5f);
        const bool flashBright = flash > 0.38f;
        const char* warnHeader = "! WARNING !";
        const char* warnLine = "MEMORY CORRUPTION DETECTED";
        const int warnBoxW = 318;
        const int warnBoxH = 66;
        const int warnBoxX = std::min(sw - warnBoxW - 24,
                                      std::max(panelX + panelW - warnBoxW, panelX + panelW + 24));
        const int warnBoxY = centerY - 110;
        const unsigned char bgA = static_cast<unsigned char>(flashBright ? 195 : 85);
        const unsigned char brdA = static_cast<unsigned char>(flashBright ? 255 : 120);
        const Color warnCol = flashBright ? Color{255, 86, 52, 255} : Color{210, 68, 42, 165};
        DrawRectangle(warnBoxX, warnBoxY, warnBoxW, warnBoxH, Color{42, 10, 8, bgA});
        DrawRectangleLinesEx(
            Rectangle{static_cast<float>(warnBoxX), static_cast<float>(warnBoxY),
                      static_cast<float>(warnBoxW), static_cast<float>(warnBoxH)},
            2.0f, Color{255, 92, 54, brdA});
        DrawText(warnHeader, warnBoxX + 14, warnBoxY + 9, 16,
                 Color{255, 186, 78, brdA});
        DrawText(warnLine, warnBoxX + 14, warnBoxY + 34, 17, warnCol);
    }

    if (proxAlert) {
        // Both loading bars are finished: bars disappear!
        // Show urgent "PROXIMITY ALERT" banner above the loading-bar region,
        // and replace the loading bars with "POWER SURGE INITIATING".
        const float alertPulse = 0.5f + 0.5f * std::sin(animClock * 14.0f);
        const unsigned char bannerBgA = static_cast<unsigned char>(175.0f + 65.0f * alertPulse);
        const unsigned char bannerBrdA = static_cast<unsigned char>(190.0f + 65.0f * alertPulse);

        const int alertH = 74;
        const int alertY = centerY - 102;
        DrawRectangle(panelX, alertY, panelW, alertH, Color{78, 10, 14, bannerBgA});
        DrawRectangleLinesEx(
            Rectangle{static_cast<float>(panelX), static_cast<float>(alertY),
                      static_cast<float>(panelW), static_cast<float>(alertH)},
            3.0f, Color{255, 58, 58, bannerBrdA});

        const char* alertText = "PROXIMITY ALERT";
        const int alertFont = 44;
        const int alertW = MeasureText(alertText, alertFont);
        DrawText(alertText, panelX + (panelW - alertW) / 2, alertY + (alertH - alertFont) / 2,
                 alertFont, Color{255, 76, 72, 255});

        // Replacement message where the loading bars stood: "POWER SURGE INITIATING"
        const float surgePulse = 0.65f + 0.35f * std::sin(animClock * 8.5f);
        const int surgeBoxY = centerY + 6;
        const int surgeBoxH = 74;
        DrawRectangle(panelX, surgeBoxY, panelW, surgeBoxH, Color{10, 26, 36, 225});
        DrawRectangleLinesEx(
            Rectangle{static_cast<float>(panelX), static_cast<float>(surgeBoxY),
                      static_cast<float>(panelW), static_cast<float>(surgeBoxH)},
            2.0f, Color{84, 228, 255, static_cast<unsigned char>(255.0f * surgePulse)});

        const bool dotsBlink = std::fmod(doneHoldElapsed_, 0.5f) < 0.28f;
        const char* surgeText =
            dotsBlink ? "POWER SURGE INITIATING..." : "POWER SURGE INITIATING";
        const int surgeFont = 34;
        const int surgeW = MeasureText(surgeText, surgeFont);
        DrawText(surgeText, panelX + (panelW - surgeW) / 2,
                 surgeBoxY + (surgeBoxH - surgeFont) / 2, surgeFont,
                 Color{124, 244, 255, 255});

        // Keep the completed elapsed time visible underneath for continuity.
        const int timeY = surgeBoxY + surgeBoxH + 26;
        const int timeFont = 24;
        const char* label = "time taken:";
        DrawText(label, panelX, timeY, timeFont, termDim);
        const int labelW = MeasureText(label, timeFont);
        DrawText(timeStr.c_str(), panelX + labelW + 16, timeY, timeFont, termBright);
        return;
    }

    // Main terminal status text: "upload in progress" with blinking cursor
    const int titleSize = 36;
    const bool blink = std::fmod(uploadElapsed_, 0.6f) < 0.35f;
    const char* statusText = blink ? "upload in progress_" : "upload in progress";
    DrawText(statusText, panelX, centerY - 64, titleSize, termBright);

    // Primary percentage bar underneath
    const int barX = panelX;
    const int barY = centerY - 4;
    const int pctLabelW = 92;
    const int barW = panelW - pctLabelW;
    const int barH = 38;
    DrawRectangle(barX, barY, barW, barH, Color{8, 22, 16, 255});
    DrawRectangleLinesEx(Rectangle{static_cast<float>(barX), static_cast<float>(barY),
                                   static_cast<float>(barW), static_cast<float>(barH)},
                         2.0f, termBorder);

    // Segmented phosphor fill blocks inside the percentage bar
    const int pad = 5;
    const int innerW = barW - pad * 2;
    const int innerH = barH - pad * 2;
    const int fillW = static_cast<int>(std::lround(static_cast<float>(innerW) * p));
    if (fillW > 0) {
        DrawRectangle(barX + pad, barY + pad, fillW, innerH, Color{58, 232, 152, 235});
        for (int sx = barX + pad + 18; sx < barX + pad + fillW; sx += 18) {
            DrawRectangle(sx, barY + pad, 2, innerH, Color{8, 22, 16, 180});
        }
    }

    // Percentage number to the right of the bar
    const char* pctText = TextFormat("%3d%%", pct);
    DrawText(pctText, barX + barW + 16, barY + 4, 30, termBright);

    // Under the percentage bar: "time taken: <hours -> days -> 10.2 years>"
    const int timeY = barY + barH + 24;
    const int timeFont = 28;
    const char* label = "time taken:";
    DrawText(label, panelX, timeY, timeFont, termDim);
    const int labelW = MeasureText(label, timeFont);
    DrawText(timeStr.c_str(), panelX + labelW + 18, timeY, timeFont, termBright);

    // At 95% upload: secondary loading bar appears underneath saying
    // "main power initialising", finishing simultaneously with the first bar.
    if (showMainPowerBar) {
        const int mpLabelY = timeY + 52;
        const int mpBarY = mpLabelY + 34;
        const int mpBarH = 30;
        const Color pwrBright{112, 232, 255, 255};
        const Color pwrBorder{72, 200, 238, 220};

        DrawText("main power initialising", panelX, mpLabelY, 24, pwrBright);
        DrawRectangle(barX, mpBarY, barW, mpBarH, Color{8, 18, 26, 255});
        DrawRectangleLinesEx(Rectangle{static_cast<float>(barX), static_cast<float>(mpBarY),
                                       static_cast<float>(barW), static_cast<float>(mpBarH)},
                             2.0f, pwrBorder);
        const int mpInnerH = mpBarH - pad * 2;
        const int mpFillW = static_cast<int>(std::lround(static_cast<float>(innerW) * mp));
        if (mpFillW > 0) {
            DrawRectangle(barX + pad, mpBarY + pad, mpFillW, mpInnerH, Color{72, 218, 255, 240});
            for (int sx = barX + pad + 18; sx < barX + pad + mpFillW; sx += 18) {
                DrawRectangle(sx, mpBarY + pad, 2, mpInnerH, Color{8, 18, 26, 180});
            }
        }
        DrawText(TextFormat("%3d%%", mpPct), barX + barW + 16, mpBarY + 2, 24, pwrBright);
    }
}
