#include "ui/MainMenu.hpp"

#include "core/Input.hpp"

namespace {
constexpr Color kMenuBg{11, 14, 20, 245};         // rgba(11, 14, 20, 0.96)
constexpr Color kTitle{140, 235, 255, 242};       // rgba(140, 235, 255, 0.95)
constexpr Color kSubtitle{230, 237, 243, 153};    // rgba(230, 237, 243, 0.6)
constexpr Color kButtonText{230, 237, 243, 230};  // rgba(230, 237, 243, 0.9)
constexpr Color kButtonBg{20, 27, 40, 230};       // rgba(20, 27, 40, 0.9)
constexpr Color kButtonBorder{140, 235, 255, 115};// rgba(140, 235, 255, 0.45)
constexpr Color kHoverBg{64, 156, 255, 56};       // rgba(64, 156, 255, 0.22)
constexpr Color kHoverBorder{140, 235, 255, 230}; // rgba(140, 235, 255, 0.9)

constexpr int kTitleFontSize = 44;
constexpr int kSubtitleFontSize = 13;
constexpr int kButtonFontSize = 16;
constexpr float kButtonWidth = 240.0f;
constexpr float kButtonHeight = 46.0f;  // 16px text + 12px padding top/bottom
constexpr float kGap = 18.0f;
}  // namespace

MainMenu::MainMenu() {
    // Center column layout (the DOM menu used flexbox with an 18px gap).
    const float cx = static_cast<float>(GetScreenWidth()) * 0.5f;
    const float cy = static_cast<float>(GetScreenHeight()) * 0.5f;

    const float titleW = static_cast<float>(MeasureText("FPS ROBOT DUEL", kTitleFontSize));
    const float subtitleW = static_cast<float>(MeasureText("Select an option", kSubtitleFontSize));
    const float columnW = std::max(kButtonWidth * 3.0f, titleW + 40.0f);

    titleArea_ = Rectangle{cx - titleW * 0.5f, cy - 185.0f, titleW, 54.0f};
    subtitleArea_ = Rectangle{cx - subtitleW * 0.5f, titleArea_.y + titleArea_.height + 6.0f,
                              subtitleW, 20.0f};

    static constexpr const char* kLabels[5] = {
        "New Game", "Load Game", "Skirmish", "Options", "Quit",
    };
    float y = subtitleArea_.y + subtitleArea_.height + 16.0f;
    for (int i = 0; i < 5; i++) {
        buttons_[i] = Button{Rectangle{cx - kButtonWidth * 0.5f, y, kButtonWidth, kButtonHeight},
                             kLabels[i]};
        y += kButtonHeight + kGap;
    }
    (void)columnW;
}

MainMenuAction MainMenu::update() {
    if (removed_) return MainMenuAction::None;

    // Click = press + release on a button (or Xbox A on hovered button).
    if (InputManager::uiConfirmReleased()) {
        if (hovered(buttons_[0])) {
            removed_ = true;  // New Game: the menu removes itself, then starts
            return MainMenuAction::NewGame;
        }
        if (hovered(buttons_[1])) {
            return MainMenuAction::LoadGame;
        }
        if (hovered(buttons_[2])) {
            removed_ = true;
            return MainMenuAction::Skirmish;
        }
        if (hovered(buttons_[3])) {
            TraceLog(LOG_INFO, "Options — coming soon");
        }
        if (hovered(buttons_[4])) {
            return MainMenuAction::Quit;
        }
    }
    return MainMenuAction::None;
}

void MainMenu::draw() const {
    if (removed_) return;

    // Full-screen dimmer above the (not yet started) scene.
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), kMenuBg);

    DrawText("FPS ROBOT DUEL", static_cast<int>(titleArea_.x), static_cast<int>(titleArea_.y),
             kTitleFontSize, kTitle);
    DrawText("Select an option", static_cast<int>(subtitleArea_.x),
             static_cast<int>(subtitleArea_.y), kSubtitleFontSize, kSubtitle);

    for (const Button& button : buttons_) {
        const bool hot = hovered(button);
        DrawRectangleRec(button.rect, hot ? kHoverBg : kButtonBg);
        DrawRectangleLinesEx(button.rect, 1.0f, hot ? kHoverBorder : kButtonBorder);
        const int textWidth = MeasureText(button.label, kButtonFontSize);
        DrawText(button.label,
                 static_cast<int>(button.rect.x + (button.rect.width - textWidth) * 0.5f),
                 static_cast<int>(button.rect.y + (button.rect.height - kButtonFontSize) * 0.5f),
                 kButtonFontSize, kButtonText);
    }
}

bool MainMenu::hovered(const Button& button) const {
    const Vector2 mouse = GetMousePosition();
    return mouse.x >= button.rect.x && mouse.x <= button.rect.x + button.rect.width &&
           mouse.y >= button.rect.y && mouse.y <= button.rect.y + button.rect.height;
}
