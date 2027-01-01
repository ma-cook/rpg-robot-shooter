#include "ui/MechSelectMenu.hpp"

#include "core/Input.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
Texture2D loadUiPortrait(const char* filename) {
    const char* prefixes[] = {
        "assets/ui/",
        "../assets/ui/",
        "cpp/assets/ui/",
    };
    char path[256];
    for (const char* prefix : prefixes) {
        std::snprintf(path, sizeof(path), "%s%s", prefix, filename);
        if (!FileExists(path)) continue;
        Texture2D tex = LoadTexture(path);
        if (tex.id != 0) {
            SetTextureFilter(tex, TEXTURE_FILTER_BILINEAR);
            return tex;
        }
    }
    return Texture2D{};
}
}  // namespace

namespace {
constexpr Color kBg{10, 14, 21, 248};
constexpr Color kCardBg{18, 25, 37, 238};
constexpr Color kCardHoverBg{25, 36, 54, 244};
constexpr Color kCardSelBg{22, 38, 60, 248};
constexpr Color kCardBorder{68, 92, 124, 185};
constexpr Color kTitleCol{146, 232, 255, 255};
constexpr Color kSubCol{192, 210, 228, 190};
constexpr Color kTextMain{232, 240, 248, 255};
constexpr Color kTextMuted{164, 182, 204, 215};
constexpr Color kSr1Accent{244, 178, 64, 255};
constexpr Color kSr2Accent{84, 188, 255, 255};
constexpr Color kSr3Accent{242, 108, 72, 255};
constexpr Color kPositive{98, 236, 152, 255};
constexpr Color kTradeoff{242, 134, 98, 255};
constexpr Color kNeutral{152, 206, 248, 255};

constexpr StarterMech kStarterOrder[3] = {
    StarterMech::SR1,
    StarterMech::SR2,
    StarterMech::SR3,
};

int starterOrderIndex(StarterMech m) {
    for (int i = 0; i < 3; ++i) {
        if (kStarterOrder[i] == m) return i;
    }
    return 1;
}

void drawStatBar(float x, float y, float w, const char* label,
                 const char* valueText, float fillFrac, Color barCol,
                 Color valueCol) {
    DrawText(label, static_cast<int>(x), static_cast<int>(y), 12, kTextMuted);
    const int vw = MeasureText(valueText, 12);
    DrawText(valueText, static_cast<int>(x + w - static_cast<float>(vw)),
             static_cast<int>(y), 12, valueCol);
    const Rectangle track{x, y + 16.0f, w, 7.0f};
    DrawRectangleRec(track, Color{10, 15, 24, 230});
    DrawRectangleLinesEx(track, 1.0f, Color{58, 76, 102, 160});
    const float fillW = std::clamp(fillFrac, 0.0f, 1.0f) * (track.width - 2.0f);
    if (fillW > 0.5f) {
        DrawRectangleRec(Rectangle{track.x + 1.0f, track.y + 1.0f, fillW, track.height - 2.0f},
                         barCol);
    }
}
}  // namespace

MechSelectMenu::~MechSelectMenu() {
    unloadPortraits();
}

void MechSelectMenu::unloadPortraits() {
    if (IsWindowReady()) {
        if (sr1Portrait_.id != 0) UnloadTexture(sr1Portrait_);
        if (sr2Portrait_.id != 0) UnloadTexture(sr2Portrait_);
        if (sr3Portrait_.id != 0) UnloadTexture(sr3Portrait_);
    }
    sr1Portrait_ = Texture2D{};
    sr2Portrait_ = Texture2D{};
    sr3Portrait_ = Texture2D{};
    portraitsAttempted_ = false;
}

void MechSelectMenu::ensurePortraitTextures() const {
    if (portraitsAttempted_ || !IsWindowReady()) return;
    portraitsAttempted_ = true;
    sr1Portrait_ = loadUiPortrait("mech_sr1.png");
    sr2Portrait_ = loadUiPortrait("mech_sr2.png");
    sr3Portrait_ = loadUiPortrait("mech_sr3.png");
}

void MechSelectMenu::open(StarterMech defaultChoice) {
    selected_ = defaultChoice;
    armed_ = false;
    openCooldown_ = 0.16f;
}

MechSelectMenu::Layout MechSelectMenu::computeLayout() const {
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    const float cx = sw * 0.5f;

    const float gap = std::clamp(sw * 0.016f, 16.0f, 28.0f);
    const float cardW = std::min(430.0f, (sw - 80.0f - gap * 2.0f) / 3.0f);
    const float cardH = std::min(620.0f, sh - 210.0f);
    const float totalW = cardW * 3.0f + gap * 2.0f;
    const float cardsTop = std::max(98.0f, (sh - cardH) * 0.5f - 6.0f);

    Layout lay{};
    lay.titleY = std::max(22.0f, cardsTop - 74.0f);
    lay.subtitleY = lay.titleY + 38.0f;
    const float leftX = cx - totalW * 0.5f;
    lay.sr1Card = Rectangle{leftX, cardsTop, cardW, cardH};
    lay.sr2Card = Rectangle{leftX + cardW + gap, cardsTop, cardW, cardH};
    lay.sr3Card = Rectangle{leftX + (cardW + gap) * 2.0f, cardsTop, cardW, cardH};

    const float btnY = cardsTop + cardH + 20.0f;
    const float btnH = 46.0f;
    const float startW = 260.0f;
    const float backW = 160.0f;
    const float btnGap = 22.0f;
    const float btnTotal = backW + btnGap + startW;
    lay.backBtn = Rectangle{cx - btnTotal * 0.5f, btnY, backW, btnH};
    lay.startBtn = Rectangle{lay.backBtn.x + backW + btnGap, btnY, startW, btnH};
    return lay;
}

bool MechSelectMenu::hit(const Rectangle& r, Vector2 p) {
    return p.x >= r.x && p.x <= r.x + r.width &&
           p.y >= r.y && p.y <= r.y + r.height;
}

MechSelectAction MechSelectMenu::update() {
    const float dt = std::clamp(GetFrameTime(), 0.0f, 0.05f);
    if (openCooldown_ > 0.0f) {
        openCooldown_ = std::max(0.0f, openCooldown_ - dt);
    }
    const bool anyConfirmHeldOrReleased =
        IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonReleased(MOUSE_BUTTON_LEFT) ||
        InputManager::uiConfirmPressed() || InputManager::uiConfirmReleased() ||
        IsKeyDown(KEY_ENTER) || IsKeyDown(KEY_KP_ENTER);
    if (!armed_) {
        if (openCooldown_ <= 0.0f && !anyConfirmHeldOrReleased) {
            armed_ = true;
        }
        return MechSelectAction::None;
    }

    if (InputManager::uiBackPressed()) return MechSelectAction::Back;
    const int pad = InputManager::activeGamepad();
    const bool padLeft = pad >= 0 && IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_LEFT_FACE_LEFT);
    const bool padRight = pad >= 0 && IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_LEFT_FACE_RIGHT);
    if (IsKeyPressed(KEY_ONE)) {
        selected_ = StarterMech::SR1;
    } else if (IsKeyPressed(KEY_TWO)) {
        selected_ = StarterMech::SR2;
    } else if (IsKeyPressed(KEY_THREE)) {
        selected_ = StarterMech::SR3;
    } else if (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A) || padLeft) {
        const int idx = starterOrderIndex(selected_);
        selected_ = kStarterOrder[(idx + 2) % 3];
    } else if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D) || padRight) {
        const int idx = starterOrderIndex(selected_);
        selected_ = kStarterOrder[(idx + 1) % 3];
    }
    if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) {
        return MechSelectAction::Start;
    }

    const Layout lay = computeLayout();
    const Vector2 mouse = GetMousePosition();
    if (InputManager::uiConfirmReleased()) {
        if (hit(lay.backBtn, mouse)) return MechSelectAction::Back;
        if (hit(lay.startBtn, mouse)) return MechSelectAction::Start;
        if (hit(lay.sr1Card, mouse)) {
            if (selected_ == StarterMech::SR1) return MechSelectAction::Start;
            selected_ = StarterMech::SR1;
        } else if (hit(lay.sr2Card, mouse)) {
            if (selected_ == StarterMech::SR2) return MechSelectAction::Start;
            selected_ = StarterMech::SR2;
        } else if (hit(lay.sr3Card, mouse)) {
            if (selected_ == StarterMech::SR3) return MechSelectAction::Start;
            selected_ = StarterMech::SR3;
        }
    }
    return MechSelectAction::None;
}

void MechSelectMenu::drawSchematicPreview(const Rectangle& box, StarterMech mech,
                                          Color accent) {
    DrawRectangleRec(box, Color{11, 16, 25, 240});
    DrawRectangleLinesEx(box, 1.0f, Color{52, 74, 102, 175});

    // Subtle hangar blueprint grid lines
    const int gx0 = static_cast<int>(box.x);
    const int gy0 = static_cast<int>(box.y);
    const int gw = static_cast<int>(box.width);
    const int gh = static_cast<int>(box.height);
    for (int x = gx0 + 24; x < gx0 + gw; x += 28) {
        DrawLine(x, gy0 + 1, x, gy0 + gh - 1, Color{42, 64, 92, 42});
    }
    for (int y = gy0 + 24; y < gy0 + gh; y += 28) {
        DrawLine(gx0 + 1, y, gx0 + gw - 1, y, Color{42, 64, 92, 42});
    }

    const bool isSr1 = mech == StarterMech::SR1;
    const bool isSr3 = mech == StarterMech::SR3;
    const float cx = box.x + box.width * 0.5f;
    const float top = box.y + 14.0f;
    const float s = std::min((box.width - 20.0f) / 172.0f, (box.height - 28.0f) / 240.0f);

    const Color armorLight = isSr1 ? Color{124, 146, 172, 255}
                                   : (isSr3 ? Color{126, 138, 118, 255} : Color{148, 170, 196, 255});
    const Color armorMid   = isSr1 ? Color{76, 94, 118, 255}
                                   : (isSr3 ? Color{76, 86, 70, 255} : Color{92, 112, 138, 255});
    const Color armorDark  = Color{40, 52, 68, 255};
    const Color outline    = isSr3 ? Color{218, 152, 124, 195} : Color{176, 206, 236, 185};
    const Color visorGlow  = isSr3 ? Color{255, 132, 68, 255} : Color{96, 224, 255, 255};
    const float wScale = isSr1 ? 0.74f : (isSr3 ? 1.18f : 1.0f);

    // Dorsal booster wings / jumpjet pack & shoulder weapon pods behind torso
    if (isSr1) {
        // Swept-back oversized SR1 aero wing boosters (CCW winding for both sides)
        DrawTriangle(
            Vector2{cx - 24.0f * s, top + 64.0f * s},
            Vector2{cx - 74.0f * s, top + 34.0f * s},
            Vector2{cx - 32.0f * s, top + 96.0f * s},
            Fade(accent, 0.85f));
        DrawTriangle(
            Vector2{cx + 24.0f * s, top + 64.0f * s},
            Vector2{cx + 32.0f * s, top + 96.0f * s},
            Vector2{cx + 74.0f * s, top + 34.0f * s},
            Fade(accent, 0.85f));
        // SR1 left-shoulder mounted rocket pod (viewer's right side on front-facing blueprint)
        DrawRectangleRounded(Rectangle{cx + 28.0f * s, top + 28.0f * s, 24.0f * s, 28.0f * s},
                             0.16f, 4, armorDark);
        DrawRectangleLinesEx(Rectangle{cx + 28.0f * s, top + 28.0f * s, 24.0f * s, 28.0f * s},
                             1.2f, accent);
        DrawCircle(static_cast<int>(cx + 40.0f * s), static_cast<int>(top + 42.0f * s),
                   5.0f * s, Color{255, 134, 72, 255});
    } else if (isSr3) {
        // SR3 dual 3-cell homing missile launchers mounted on BOTH shoulders!
        for (const float dir : {-1.0f, 1.0f}) {
            const float px = cx + dir * 56.0f * s - 16.0f * s;
            const Rectangle pod{px, top + 22.0f * s, 32.0f * s, 34.0f * s};
            DrawRectangleRounded(pod, 0.14f, 4, armorDark);
            DrawRectangleLinesEx(pod, 1.4f, accent);
            for (int t = 0; t < 3; ++t) {
                const float tx = pod.x + (6.5f + static_cast<float>(t) * 9.5f) * s;
                DrawCircle(static_cast<int>(tx), static_cast<int>(pod.y + 12.0f * s),
                           3.1f * s, Color{255, 108, 62, 255});
                DrawCircle(static_cast<int>(tx), static_cast<int>(pod.y + 23.0f * s),
                           3.1f * s, Color{255, 178, 84, 255});
            }
        }
    } else {
        // SR2 right-shoulder mounted rocket pod
        DrawRectangleRounded(Rectangle{cx - 64.0f * s, top + 28.0f * s, 26.0f * s, 30.0f * s},
                             0.16f, 4, armorDark);
        DrawRectangleLinesEx(Rectangle{cx - 64.0f * s, top + 28.0f * s, 26.0f * s, 30.0f * s},
                             1.2f, accent);
        DrawCircle(static_cast<int>(cx - 51.0f * s), static_cast<int>(top + 43.0f * s),
                   5.5f * s, Color{255, 134, 72, 255});
    }

    // Legs (thinner on SR1, wide heavy armored greaves on SR3)
    const float legOff = (isSr1 ? 19.0f : (isSr3 ? 30.0f : 26.0f)) * s;
    const float legW = (isSr1 ? 18.0f : (isSr3 ? 29.0f : 24.0f)) * s;
    for (const float dir : {-1.0f, 1.0f}) {
        const float lx = cx + dir * legOff;
        DrawRectangleRounded(Rectangle{lx - legW * 0.5f, top + 132.0f * s, legW, 44.0f * s},
                             0.15f, 4, armorLight);
        DrawCircle(static_cast<int>(lx), static_cast<int>(top + 178.0f * s),
                   (isSr1 ? 6.5f : 8.5f) * s, accent);
        DrawRectangleRounded(Rectangle{lx - legW * 0.48f, top + 184.0f * s, legW * 0.96f, 38.0f * s},
                             0.15f, 4, armorMid);
        DrawRectangleRounded(Rectangle{lx - legW * 0.62f, top + 220.0f * s, legW * 1.24f, 12.0f * s},
                             0.22f, 4, armorDark);
    }

    // Pelvis + upper torso
    DrawRectangleRounded(Rectangle{cx - 28.0f * wScale * s, top + 112.0f * s,
                                   56.0f * wScale * s, 26.0f * s},
                         0.15f, 4, armorMid);
    DrawRectangleRounded(Rectangle{cx - 38.0f * wScale * s, top + 54.0f * s,
                                   76.0f * wScale * s, 62.0f * s},
                         0.14f, 4, armorLight);
    DrawRectangleLinesEx(Rectangle{cx - 38.0f * wScale * s, top + 54.0f * s,
                                   76.0f * wScale * s, 62.0f * s},
                         1.5f, outline);
    // Shared MK-I Fusion Reactor core window
    DrawRectangleRounded(Rectangle{cx - 21.0f * wScale * s, top + 64.0f * s,
                                   42.0f * wScale * s, 32.0f * s},
                         0.16f, 4, armorDark);
    DrawCircle(static_cast<int>(cx), static_cast<int>(top + 80.0f * s), 10.0f * s,
               Fade(visorGlow, 0.45f));
    DrawCircle(static_cast<int>(cx), static_cast<int>(top + 80.0f * s), 6.0f * s,
               visorGlow);
    if (isSr1) {
        // Pointed gold sternum keel
        DrawTriangle(Vector2{cx - 10.0f * s, top + 100.0f * s},
                     Vector2{cx + 10.0f * s, top + 100.0f * s},
                     Vector2{cx, top + 116.0f * s}, accent);
    }

    // Head + distinct visor
    DrawRectangle(static_cast<int>(cx - 8.0f * s), static_cast<int>(top + 43.0f * s),
                  static_cast<int>(16.0f * s), static_cast<int>(13.0f * s), armorDark);
    const float headW = (isSr1 ? 28.0f : 36.0f) * s;
    const float headH = 30.0f * s;
    DrawRectangleRounded(Rectangle{cx - headW * 0.5f, top + 14.0f * s, headW, headH},
                         0.22f, 4, armorLight);
    DrawRectangleLinesEx(Rectangle{cx - headW * 0.5f, top + 14.0f * s, headW, headH},
                         1.4f, outline);
    if (isSr1) {
        // SR1 twin V-tail recon ear fins (CCW winding) + V-chevron & vertical diamond visor
        DrawTriangle(Vector2{cx - headW * 0.46f, top + 18.0f * s},
                     Vector2{cx - headW * 0.22f, top + 15.0f * s},
                     Vector2{cx - headW * 0.96f, top + 2.0f * s}, accent);
        DrawTriangle(Vector2{cx + headW * 0.22f, top + 15.0f * s},
                     Vector2{cx + headW * 0.46f, top + 18.0f * s},
                     Vector2{cx + headW * 0.96f, top + 2.0f * s}, accent);
        DrawLineEx(Vector2{cx - 11.0f * s, top + 24.0f * s},
                   Vector2{cx, top + 29.0f * s}, 3.5f * s, visorGlow);
        DrawLineEx(Vector2{cx + 11.0f * s, top + 24.0f * s},
                   Vector2{cx, top + 29.0f * s}, 3.5f * s, visorGlow);
        DrawRectangle(static_cast<int>(cx - 2.5f * s), static_cast<int>(top + 26.0f * s),
                      static_cast<int>(5.0f * s), static_cast<int>(11.0f * s),
                      Color{225, 250, 255, 255});
    } else {
        // SR2 asymmetric whip antenna + flat horizontal visor bar
        DrawLineEx(Vector2{cx + 12.0f * s, top + 14.0f * s},
                   Vector2{cx + 18.0f * s, top + 2.0f * s}, 2.4f * s, accent);
        DrawRectangleRounded(Rectangle{cx - 13.0f * s, top + 24.0f * s, 26.0f * s, 8.0f * s},
                             0.3f, 4, visorGlow);
        DrawRectangle(static_cast<int>(cx - 10.0f * s), static_cast<int>(top + 26.0f * s),
                      static_cast<int>(20.0f * s), static_cast<int>(3.0f * s),
                      Color{225, 250, 255, 255});
    }

    // Arms & weapon stance
    if (isSr1) {
        // Both slim arms angled inward gripping a single centered tactical handgun!
        for (const float dir : {-1.0f, 1.0f}) {
            const Vector2 sh{cx + dir * 34.0f * s, top + 64.0f * s};
            const Vector2 el{cx + dir * 42.0f * s, top + 96.0f * s};
            const Vector2 wr{cx + dir * 10.0f * s, top + 92.0f * s};
            // Slim swept shoulder fin (CCW winding for both sides)
            if (dir < 0.0f) {
                DrawTriangle(Vector2{sh.x + 4.0f * s, sh.y - 8.0f * s},
                             Vector2{sh.x - 16.0f * s, sh.y - 12.0f * s},
                             Vector2{sh.x - 8.0f * s, sh.y + 8.0f * s}, armorMid);
            } else {
                DrawTriangle(Vector2{sh.x - 4.0f * s, sh.y - 8.0f * s},
                             Vector2{sh.x + 8.0f * s, sh.y + 8.0f * s},
                             Vector2{sh.x + 16.0f * s, sh.y - 12.0f * s}, armorMid);
            }
            DrawLineEx(sh, el, 10.5f * s, armorLight);
            DrawCircleV(el, 5.5f * s, accent);
            DrawLineEx(el, wr, 9.5f * s, armorMid);
        }
        // Single centered handgun held in both hands
        DrawRectangleRounded(Rectangle{cx - 8.0f * s, top + 82.0f * s, 16.0f * s, 16.0f * s},
                             0.2f, 4, Color{210, 224, 240, 255});
        DrawRectangle(static_cast<int>(cx - 4.0f * s), static_cast<int>(top + 78.0f * s),
                      static_cast<int>(8.0f * s), static_cast<int>(6.0f * s), visorGlow);
    } else {
        // SR2 / SR3 heavy pauldrons + both arms holding dual handguns
        const float armOut = (isSr3 ? 55.0f : 49.0f) * s;
        const float pauldronW = (isSr3 ? 34.0f : 28.0f) * s;
        const float armW = (isSr3 ? 20.0f : 16.0f) * s;
        for (const float dir : {-1.0f, 1.0f}) {
            const float ax = cx + dir * armOut;
            DrawRectangleRounded(Rectangle{ax - pauldronW * 0.5f, top + 50.0f * s, pauldronW, 24.0f * s},
                                 0.2f, 4, armorMid);
            if (isSr3) {
                DrawRectangleLinesEx(Rectangle{ax - pauldronW * 0.5f, top + 50.0f * s, pauldronW, 24.0f * s},
                                     1.3f, accent);
            }
            DrawRectangleRounded(Rectangle{ax - armW * 0.5f, top + 72.0f * s, armW, 32.0f * s},
                                 0.15f, 4, armorLight);
            DrawCircle(static_cast<int>(ax), static_cast<int>(top + 106.0f * s), 6.0f * s, accent);
            DrawRectangleRounded(Rectangle{ax - armW * 0.46f, top + 112.0f * s, armW * 0.92f, 28.0f * s},
                                 0.15f, 4, armorMid);
            // Handgun in each hand
            DrawRectangleRounded(Rectangle{ax - 6.0f * s, top + 140.0f * s, 12.0f * s, 18.0f * s},
                                 0.2f, 4, Color{208, 224, 242, 255});
            DrawRectangle(static_cast<int>(ax - 3.0f * s), static_cast<int>(top + 154.0f * s),
                          static_cast<int>(6.0f * s), static_cast<int>(5.0f * s), visorGlow);
        }
    }
}

void MechSelectMenu::drawMechCard(const Rectangle& card, StarterMech mech,
                                  bool selected, bool hovered) const {
    const bool isSr1 = mech == StarterMech::SR1;
    const bool isSr3 = mech == StarterMech::SR3;
    const RobotBuild b = isSr1 ? scoutSR1Build() : (isSr3 ? smallSR3Build() : standardBuild());
    const Color accent = isSr1 ? kSr1Accent : (isSr3 ? kSr3Accent : kSr2Accent);

    const Color bg = selected ? kCardSelBg : (hovered ? kCardHoverBg : kCardBg);
    const Color border = selected ? accent : (hovered ? Fade(accent, 0.72f) : kCardBorder);
    DrawRectangleRec(card, bg);
    DrawRectangleLinesEx(card, selected ? 2.5f : 1.2f, border);
    // Top color accent strip
    DrawRectangleRec(Rectangle{card.x + 2.0f, card.y + 2.0f, card.width - 4.0f, 5.0f},
                     selected ? accent : Fade(accent, 0.55f));

    const float pad = 16.0f;
    const float ix = card.x + pad;
    const float iw = card.width - pad * 2.0f;
    float y = card.y + 16.0f;

    // Header: Designation + Role + Selected Pill
    const char* title = isSr1 ? "SR1 | RECON SCOUT"
                              : (isSr3 ? "SR3 | HEAVY SIEGE" : "SR2 | STANDARD");
    DrawText(title, static_cast<int>(ix), static_cast<int>(y), 19, accent);
    if (selected) {
        const char* pill = "SELECTED";
        const int pw = MeasureText(pill, 11) + 14;
        const Rectangle pillR{card.x + card.width - pad - static_cast<float>(pw),
                              y + 1.0f, static_cast<float>(pw), 20.0f};
        DrawRectangleRec(pillR, Fade(accent, 0.24f));
        DrawRectangleLinesEx(pillR, 1.2f, accent);
        DrawText(pill, static_cast<int>(pillR.x) + 7, static_cast<int>(pillR.y) + 4, 11,
                 kTextMain);
    }
    y += 24.0f;
    const char* tagline =
        isSr1 ? "Agile interceptor: +30% speed, dash & jets, lighter armor."
              : (isSr3 ? "Heavy armored brawler: +30% HP & shield, dual missile pods."
                       : "Balanced frontline mech: dual pistols & rocket/missile pods.");
    DrawText(tagline, static_cast<int>(ix), static_cast<int>(y), 11, kTextMuted);
    y += 20.0f;

    // Visual preview box on the left, stat bars on the right
    const float previewW = std::min(156.0f, iw * 0.40f);
    const float previewH = std::min(258.0f, card.height * 0.43f);
    const Rectangle previewBox{ix, y, previewW, previewH};
    ensurePortraitTextures();
    const Texture2D& portrait = isSr1 ? sr1Portrait_ : (isSr3 ? sr3Portrait_ : sr2Portrait_);
    if (portrait.id != 0) {
        DrawRectangleRec(previewBox, Color{11, 16, 25, 245});
        const float texAspect =
            static_cast<float>(portrait.width) / std::max(1.0f, static_cast<float>(portrait.height));
        const float boxAspect = previewBox.width / std::max(1.0f, previewBox.height);
        float drawW = previewBox.width - 4.0f;
        float drawH = previewBox.height - 4.0f;
        if (boxAspect > texAspect) {
            drawW = drawH * texAspect;
        } else {
            drawH = drawW / texAspect;
        }
        const Rectangle src{0.0f, 0.0f, static_cast<float>(portrait.width),
                            static_cast<float>(portrait.height)};
        const Rectangle dst{previewBox.x + (previewBox.width - drawW) * 0.5f,
                            previewBox.y + (previewBox.height - drawH) * 0.5f,
                            drawW, drawH};
        DrawTexturePro(portrait, src, dst, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
        DrawRectangleLinesEx(previewBox, 1.2f, selected ? accent : Color{52, 74, 102, 185});
    } else {
        drawSchematicPreview(previewBox, mech, accent);
    }

    const float statX = ix + previewW + 14.0f;
    const float statW = iw - previewW - 14.0f;
    float sy = y + 2.0f;
    const float rowStep = std::max(36.0f, (previewH - 18.0f) / 6.0f);
    const float maxHpBar = kRobotTorsoHealth * 1.30f;
    const float maxShieldBar = kRobotShield * 1.30f;

    drawStatBar(statX, sy, statW, "TORSO ARMOR",
                isSr1 ? TextFormat("%.0f (-30%%)", b.torsoHealth)
                      : (isSr3 ? TextFormat("%.0f (+30%%)", b.torsoHealth)
                               : TextFormat("%.0f HP", b.torsoHealth)),
                b.torsoHealth / maxHpBar,
                isSr1 ? kTradeoff : (isSr3 ? kPositive : accent),
                isSr1 ? kTradeoff : (isSr3 ? kPositive : kTextMain));
    sy += rowStep;

    drawStatBar(statX, sy, statW, "ENERGY SHIELD",
                isSr1 ? TextFormat("%.0f (-30%%)", b.shield)
                      : (isSr3 ? TextFormat("%.0f (+30%%)", b.shield)
                               : TextFormat("%.0f", b.shield)),
                b.shield / maxShieldBar,
                isSr1 ? kTradeoff : (isSr3 ? kPositive : accent),
                isSr1 ? kTradeoff : (isSr3 ? kPositive : kTextMain));
    sy += rowStep;

    drawStatBar(statX, sy, statW, "MOVE SPEED",
                isSr1 ? TextFormat("%.1f (+30%%)", b.speed)
                      : (isSr3 ? TextFormat("%.1f (-30%%)", b.speed)
                               : TextFormat("%.1f u/s", b.speed)),
                b.speed / (kRobotBaseSpeed * 1.30f),
                isSr1 ? kPositive : (isSr3 ? kTradeoff : accent),
                isSr1 ? kPositive : (isSr3 ? kTradeoff : kTextMain));
    sy += rowStep;

    drawStatBar(statX, sy, statW, "DASH ENERGY",
                isSr1 ? "130% (+30%)" : (isSr3 ? "70% (-30%)" : "100%"),
                b.maxDashFuel / 1.30f,
                isSr1 ? kPositive : (isSr3 ? kTradeoff : accent),
                isSr1 ? kPositive : (isSr3 ? kTradeoff : kTextMain));
    sy += rowStep;

    drawStatBar(statX, sy, statW, "JUMPJET FUEL",
                isSr1 ? TextFormat("%.1fs (+30%%)", b.maxJumpjetFuel)
                      : TextFormat("%.1fs", b.maxJumpjetFuel),
                b.maxJumpjetFuel / 6.5f, isSr1 ? kPositive : accent,
                isSr1 ? kPositive : kTextMain);
    sy += rowStep;

    drawStatBar(statX, sy, statW, "MAIN ENERGY",
                TextFormat("%.0f CORE", b.maxEnergy),
                1.0f, kNeutral, kNeutral);

    y += previewH + 14.0f;

    // Armament box
    const Rectangle armBox{ix, y, iw, 50.0f};
    DrawRectangleRec(armBox, Color{13, 19, 30, 232});
    DrawRectangleLinesEx(armBox, 1.0f, Fade(accent, 0.45f));
    DrawText("STARTING ARMAMENT", static_cast<int>(armBox.x) + 10,
             static_cast<int>(armBox.y) + 7, 11, accent);
    const char* armText =
        isSr1 ? "1x 2H Pistol (200u) + L.Rocket / R.Missile"
              : (isSr3 ? "2x Dual Pistols (200u) + Dual Shoulder Missiles"
                       : "2x Dual Pistols (200u) + R.Rocket / L.Missile");
    DrawText(armText, static_cast<int>(armBox.x) + 10,
             static_cast<int>(armBox.y) + 25, 12, kTextMain);
    y += 60.0f;

    // Chassis Parts box
    const float partsH = std::max(112.0f, card.y + card.height - y - 14.0f);
    const Rectangle partsBox{ix, y, iw, partsH};
    DrawRectangleRec(partsBox, Color{12, 17, 27, 232});
    DrawRectangleLinesEx(partsBox, 1.0f, Color{52, 70, 96, 170});
    DrawText("CHASSIS & PROPULSION PARTS", static_cast<int>(partsBox.x) + 10,
             static_cast<int>(partsBox.y) + 8, 11, accent);

    const ChassisPartNames& p = b.partNames;
    const float col1X = partsBox.x + 10.0f;
    const float col2X = partsBox.x + iw * 0.51f;
    const float py = partsBox.y + 28.0f;
    const float pStep = 22.0f;

    DrawText(TextFormat("HEAD: %s", p.head), static_cast<int>(col1X),
             static_cast<int>(py), 11, kTextMain);
    DrawText(TextFormat("TORSO: %s", p.torso), static_cast<int>(col1X),
             static_cast<int>(py + pStep), 11, kTextMain);
    DrawText(TextFormat("ARMS: %s", p.leftArm), static_cast<int>(col1X),
             static_cast<int>(py + pStep * 2.0f), 11, kTextMain);

    DrawText(TextFormat("LEGS: %s", p.leftLeg), static_cast<int>(col2X),
             static_cast<int>(py), 11, kTextMain);
    DrawText(TextFormat("JETS: %s", p.jumpJets), static_cast<int>(col2X),
             static_cast<int>(py + pStep), 11, kTextMain);
    DrawText(TextFormat("CORE: %s", p.reactor), static_cast<int>(col2X),
             static_cast<int>(py + pStep * 2.0f), 11, kNeutral);
}

void MechSelectMenu::draw() const {
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    DrawRectangle(0, 0, static_cast<int>(sw), static_cast<int>(sh), kBg);

    const Layout lay = computeLayout();
    const Vector2 mouse = GetMousePosition();

    const char* heading = "SELECT STARTING MECH";
    const int hw = MeasureText(heading, 34);
    DrawText(heading, static_cast<int>((sw - static_cast<float>(hw)) * 0.5f),
             static_cast<int>(lay.titleY), 34, kTitleCol);

    const char* sub =
        "NEW GAME  |  CHOOSE SR1 RECON, SR2 STANDARD, OR SR3 HEAVY SIEGE  (CLICK OR 1/2/3 + ENTER)";
    const int subW = MeasureText(sub, 13);
    DrawText(sub, static_cast<int>((sw - static_cast<float>(subW)) * 0.5f),
             static_cast<int>(lay.subtitleY), 13, kSubCol);

    drawMechCard(lay.sr1Card, StarterMech::SR1, selected_ == StarterMech::SR1,
                 hit(lay.sr1Card, mouse));
    drawMechCard(lay.sr2Card, StarterMech::SR2, selected_ == StarterMech::SR2,
                 hit(lay.sr2Card, mouse));
    drawMechCard(lay.sr3Card, StarterMech::SR3, selected_ == StarterMech::SR3,
                 hit(lay.sr3Card, mouse));

    // Back button
    const bool backHot = hit(lay.backBtn, mouse);
    DrawRectangleRec(lay.backBtn, backHot ? Color{44, 58, 80, 240} : Color{22, 29, 42, 232});
    DrawRectangleLinesEx(lay.backBtn, 1.4f,
                         backHot ? Color{176, 214, 248, 235} : kCardBorder);
    const char* backTxt = "BACK  [ESC]";
    const int bw = MeasureText(backTxt, 15);
    DrawText(backTxt,
             static_cast<int>(lay.backBtn.x + (lay.backBtn.width - static_cast<float>(bw)) * 0.5f),
             static_cast<int>(lay.backBtn.y + (lay.backBtn.height - 15.0f) * 0.5f),
             15, kTextMain);

    // Deploy button
    const Color deployAccent = selected_ == StarterMech::SR1
        ? kSr1Accent
        : (selected_ == StarterMech::SR3 ? kSr3Accent : kSr2Accent);
    const bool startHot = hit(lay.startBtn, mouse);
    DrawRectangleRec(lay.startBtn,
                     startHot ? Fade(deployAccent, 0.34f) : Fade(deployAccent, 0.20f));
    DrawRectangleLinesEx(lay.startBtn, 2.0f, deployAccent);
    const char* startTxt = selected_ == StarterMech::SR1
        ? "DEPLOY  SR1  [ENTER]"
        : (selected_ == StarterMech::SR3 ? "DEPLOY  SR3  [ENTER]" : "DEPLOY  SR2  [ENTER]");
    const int stw = MeasureText(startTxt, 16);
    DrawText(startTxt,
             static_cast<int>(lay.startBtn.x + (lay.startBtn.width - static_cast<float>(stw)) * 0.5f),
             static_cast<int>(lay.startBtn.y + (lay.startBtn.height - 16.0f) * 0.5f),
             16, kTextMain);
}
