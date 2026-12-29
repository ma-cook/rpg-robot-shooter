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
    const char* filenames[2] = {
        (mech == StarterMech::SR1) ? "intro_sr1.png" : "intro_sr2.png",
        (mech == StarterMech::SR1) ? "intro_sr1.jpg" : "intro_sr2.jpg",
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
            if (doneHoldElapsed_ >= kUploadDoneHoldSec) {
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
    const int pct = std::clamp(static_cast<int>(std::lround(p * 100.0f)), 0, 100);
    const std::string timeStr = formattedTimeTaken();
    const char* unitCode = (mech_ == StarterMech::SR1) ? "SR1-RECON" : "SR2-COMBAT";

    const int panelW = std::min(780, sw - 120);
    const int panelX = (sw - panelW) / 2;
    const int centerY = sh / 2;

    const Color termBright{96, 255, 178, 255};
    const Color termDim{52, 168, 122, 220};
    const Color termBorder{48, 190, 138, 200};

    // Subtle terminal header line
    const char* sysLine = TextFormat("> NEURAL TRANSFER // TARGET CHASSIS: %s", unitCode);
    DrawText(sysLine, panelX, centerY - 126, 18, termDim);
    DrawRectangle(panelX, centerY - 96, panelW, 1, Color{36, 120, 88, 150});

    // Main terminal status text: "upload in progress" with blinking cursor
    const int titleSize = 36;
    const bool blink = std::fmod(uploadElapsed_, 0.6f) < 0.35f;
    const char* statusText =
        (p >= 1.0f) ? "upload in progress [COMPLETE]"
                    : (blink ? "upload in progress_" : "upload in progress");
    DrawText(statusText, panelX, centerY - 64, titleSize, termBright);

    // Percentage bar underneath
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
        // Vertical segment dividers for crisp terminal bar look
        for (int sx = barX + pad + 18; sx < barX + pad + fillW; sx += 18) {
            DrawRectangle(sx, barY + pad, 2, innerH, Color{8, 22, 16, 180});
        }
    }

    // Percentage number to the right of the bar
    const char* pctText = TextFormat("%3d%%", pct);
    DrawText(pctText, barX + barW + 16, barY + 4, 30, termBright);

    // Under the percentage bar: "time taken: <hours -> days -> 10.2 years>"
    const int timeY = barY + barH + 28;
    const int timeFont = 28;
    const char* label = "time taken:";
    DrawText(label, panelX, timeY, timeFont, termDim);
    const int labelW = MeasureText(label, timeFont);
    DrawText(timeStr.c_str(), panelX + labelW + 18, timeY, timeFont, termBright);

    // Final boot confirmation line right as neural transfer completes
    if (p >= 1.0f) {
        DrawText("> SYNAPTIC LINK ESTABLISHED. INITIALIZING OPTIC FEED...",
                 panelX, timeY + 52, 20, Color{135, 245, 255, 245});
    }
}
