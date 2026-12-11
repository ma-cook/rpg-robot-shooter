#include "ui/HUD.hpp"

namespace {
constexpr Color kLabelText{230, 237, 243, 230};     // rgba(230, 237, 243, 0.9)
constexpr Color kTrackBg{0, 0, 0, 140};             // rgba(0, 0, 0, 0.55)
constexpr Color kTrackBorder{230, 237, 243, 64};    // rgba(230, 237, 243, 0.25)
constexpr Color kPlayerBar{64, 156, 255, 242};      // rgba(64, 156, 255, 0.95)
constexpr Color kPlayerBarLow{255, 170, 40, 242};   // rgba(255, 170, 40, 0.95)
constexpr Color kAiBar{255, 64, 64, 242};           // rgba(255, 64, 64, 0.95)
constexpr Color kHintBg{11, 14, 20, 179};           // rgba(11, 14, 20, 0.7)
constexpr Color kHintBorder{140, 235, 255, 102};    // rgba(140, 235, 255, 0.4)
constexpr Color kOverlayBg{11, 14, 20, 217};        // rgba(11, 14, 20, 0.85)
constexpr Color kOverlayBorder{230, 237, 243, 89};  // rgba(230, 237, 243, 0.35)

constexpr int kBarWidth = 220;
constexpr int kBarMargin = 16;
constexpr int kBarTrackHeight = 10;
}  // namespace

void HUD::update(float playerHealth, float aiHealth) {
    playerHealth_ = std::max(0.0f, std::min(100.0f, playerHealth));
    aiHealth_ = std::max(0.0f, std::min(100.0f, aiHealth));
}

void HUD::setPointerLocked(bool locked) { pointerLocked_ = locked; }

void HUD::showGameOver(const char* winnerText) {
    if (gameOver_) return;
    gameOver_ = true;
    winnerText_ = winnerText;
}

void HUD::draw() const {
    // ---- Player health bar (blue, top-left) ----
    {
        const int x = kBarMargin;
        const int y = kBarMargin;
        DrawText("Player", x, y, 12, kLabelText);
        const Rectangle track{static_cast<float>(x), static_cast<float>(y + 16),
                              static_cast<float>(kBarWidth), static_cast<float>(kBarTrackHeight)};
        DrawRectangleRec(track, kTrackBg);
        DrawRectangleLinesEx(track, 1.0f, kTrackBorder);
        const float fill = track.width * (playerHealth_ / 100.0f);
        if (fill > 0.5f) {
            DrawRectangleRec(Rectangle{track.x, track.y, fill, track.height},
                             playerHealth_ > 30.0f ? kPlayerBar : kPlayerBarLow);
        }
    }

    // ---- AI health bar (red, top-right) ----
    {
        const int x = GetScreenWidth() - kBarWidth - kBarMargin;
        const int y = kBarMargin;
        const int labelWidth = MeasureText("AI Enemy", 12);
        DrawText("AI Enemy", x + kBarWidth - labelWidth, y, 12, kLabelText);
        const Rectangle track{static_cast<float>(x), static_cast<float>(y + 16),
                              static_cast<float>(kBarWidth), static_cast<float>(kBarTrackHeight)};
        DrawRectangleRec(track, kTrackBg);
        DrawRectangleLinesEx(track, 1.0f, kTrackBorder);
        const float fill = track.width * (aiHealth_ / 100.0f);
        if (fill > 0.5f) {
            // The JS bar is anchored left inside its track; keep that here too.
            DrawRectangleRec(Rectangle{track.x, track.y, fill, track.height}, kAiBar);
        }
    }

    // ---- "CLICK TO PLAY" hint (while the cursor is not locked) ----
    if (!pointerLocked_ && !gameOver_) {
        const char* text = "CLICK TO PLAY";
        const int fontSize = 15;
        const int textWidth = MeasureText(text, fontSize);
        const float w = static_cast<float>(textWidth + 44);
        const float h = 41.0f;  // 15px text + 10px padding top/bottom + border
        const float x = static_cast<float>(GetScreenWidth()) * 0.5f - w * 0.5f;
        const float y = static_cast<float>(GetScreenHeight()) * 0.6f - h * 0.5f;
        const Rectangle box{x, y, w, h};
        DrawRectangleRec(box, kHintBg);
        DrawRectangleLinesEx(box, 1.0f, kHintBorder);
        DrawText(text, static_cast<int>(x + (w - textWidth) * 0.5f),
                 static_cast<int>(y + (h - fontSize) * 0.5f), fontSize, kLabelText);
    }

    // ---- Game-over overlay (winner announcement) ----
    if (gameOver_) {
        const int fontSize = 36;
        const int textWidth = MeasureText(winnerText_, fontSize);
        const float w = static_cast<float>(textWidth + 96);
        const float h = 100.0f;  // 36px text + 24px padding top/bottom + border
        const float x = static_cast<float>(GetScreenWidth()) * 0.5f - w * 0.5f;
        const float y = static_cast<float>(GetScreenHeight()) * 0.5f - h * 0.5f;
        const Rectangle box{x, y, w, h};
        DrawRectangleRec(box, kOverlayBg);
        DrawRectangleLinesEx(box, 2.0f, kOverlayBorder);
        DrawText(winnerText_, static_cast<int>(x + (w - textWidth) * 0.5f),
                 static_cast<int>(y + (h - fontSize) * 0.5f), fontSize, kLabelText);
    }
}
