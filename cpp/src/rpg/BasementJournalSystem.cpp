#include "rpg/BasementJournalSystem.hpp"

#include <algorithm>
#include <cmath>

#include "core/Input.hpp"
#include "rlgl.h"

namespace {
constexpr Color kJournalBg{8, 14, 20, 246};
constexpr Color kJournalHeader{12, 24, 34, 250};
constexpr Color kJournalBorder{68, 212, 248, 235};
constexpr Color kJournalTitle{156, 236, 255, 255};
constexpr Color kJournalMuted{112, 166, 192, 215};
constexpr Color kJournalPaneBg{11, 20, 29, 232};
constexpr Color kJournalPaneBorder{52, 118, 152, 195};
constexpr Color kJournalCyan{64, 224, 255, 255};
constexpr Color kMediumAmber{246, 174, 58, 255};
}  // namespace

void BasementJournalSystem::configure(const BasementSpec& basement) {
    enabled_ = basement.enabled && basement.hasCommandSideRoom;
    hasMediumBay_ = basement.enabled && basement.hasMediumFactorySideRoom;
    floorY_ = basement.floorY;
    roomMinX_ = basement.commandRoomMinX;
    roomMaxX_ = basement.commandRoomMaxX;
    roomMinZ_ = basement.commandRoomMinZ;
    roomMaxZ_ = basement.commandRoomMaxZ;
    consolePos_ = basement.commandConsolePos;
    mediumBeaconPos_ = Vector3{basement.mediumFactoryPos.x - 20.5f,
                               basement.floorY,
                               basement.mediumFactoryPos.z - 12.5f};
    open_ = false;
    selectedIndex_ = -1;
}

void BasementJournalSystem::openJournal() {
    if (!enabled_) return;
    open_ = true;
}

void BasementJournalSystem::closeJournal() {
    open_ = false;
}

BasementJournalSystem::PromptInfo BasementJournalSystem::queryPrompt(
    const Vector3& playerPos) const {
    PromptInfo info{};
    if (!enabled_) return info;
    if (std::fabs(playerPos.y - floorY_) > 5.0f) return info;

    // Must be inside the Command Room (or just inside its entrance).
    if (playerPos.x < roomMinX_ + 2.0f || playerPos.x > roomMaxX_ + 1.0f ||
        playerPos.z < roomMinZ_ - 1.0f || playerPos.z > roomMaxZ_ + 1.0f) {
        return info;
    }

    // Trigger when standing near the main East console bank OR either side control panel.
    const bool nearEastConsole = playerPos.x >= roomMaxX_ - 22.0f;
    const bool nearSouthConsole = playerPos.z <= roomMinZ_ + 17.0f;
    const bool nearNorthConsole = playerPos.z >= roomMaxZ_ - 17.0f;
    const bool nearMainDesk = Vector3Distance(playerPos, consolePos_) <= 18.0f;
    if (nearMainDesk || nearEastConsole || nearSouthConsole || nearNorthConsole) {
        info.visible = true;
        info.text = "[E] ACCESS COMMAND CONSOLE (JOURNAL)";
    }
    return info;
}

BasementJournalSystem::Layout BasementJournalSystem::computeLayout() const {
    Layout lay{};
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    const float pw = std::clamp(sw * 0.62f, 680.0f, 940.0f);
    const float ph = std::clamp(sh * 0.68f, 440.0f, 620.0f);
    const float px = (sw - pw) * 0.5f;
    const float py = (sh - ph) * 0.5f;

    lay.panel = Rectangle{px, py, pw, ph};
    lay.closeBtn = Rectangle{px + pw - 110.0f, py + 11.0f, 94.0f, 28.0f};

    const float pad = 18.0f;
    const float bodyY = py + 60.0f;
    const float bodyH = ph - 98.0f;
    const float listW = std::clamp(pw * 0.31f, 210.0f, 280.0f);
    lay.listPane = Rectangle{px + pad, bodyY, listW, bodyH};
    lay.detailPane = Rectangle{px + pad + listW + 14.0f, bodyY,
                               pw - pad * 2.0f - listW - 14.0f, bodyH};
    return lay;
}

void BasementJournalSystem::updateUi() {
    if (!open_) return;
    if (InputManager::uiBackPressed()) {
        closeJournal();
        return;
    }
    const Layout lay = computeLayout();
    const Vector2 mouse = GetMousePosition();
    if (InputManager::uiConfirmPressed()) {
        if (CheckCollisionPointRec(mouse, lay.closeBtn)) {
            closeJournal();
            return;
        }
    }
}

void BasementJournalSystem::drawEffects(float timeSec) const {
    if (!enabled_ && !hasMediumBay_) return;
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    const float pulse = 0.68f + 0.32f * std::sin(timeSec * 3.4f);

    if (enabled_) {
        // Subtle animated holographic data projection hovering above the Journal Command Station.
        const Vector3 beacon{roomMaxX_ - 4.55f, floorY_ + 7.25f, consolePos_.z};
        DrawSphere(beacon, 0.30f * pulse, Fade(kJournalCyan, 0.58f * pulse));
        DrawSphereWires(beacon, 0.72f + 0.08f * std::sin(timeSec * 2.2f), 6, 10,
                        Fade(kJournalCyan, 0.34f * pulse));

        // Rotating segmented holographic ring around the Journal core
        constexpr int kSegs = 12;
        const float ringR = 1.18f;
        const float rot = timeSec * 0.95f;
        for (int i = 0; i < kSegs; ++i) {
            if (i % 3 == 2) continue;
            const float a0 = rot + static_cast<float>(i) * (2.0f * PI / static_cast<float>(kSegs));
            const float a1 = a0 + (2.0f * PI / static_cast<float>(kSegs)) * 0.78f;
            const Vector3 p0{beacon.x + std::cos(a0) * ringR, beacon.y - 0.12f,
                             beacon.z + std::sin(a0) * ringR};
            const Vector3 p1{beacon.x + std::cos(a1) * ringR, beacon.y - 0.12f,
                             beacon.z + std::sin(a1) * ringR};
            DrawLine3D(p0, p1, Fade(kJournalCyan, 0.62f));
        }

        // Gentle vertical holographic scanlines gliding smoothly across the 3 East panoramic monitors
        const float scrTilt = 0.14f;
        const float cT = std::cos(scrTilt);
        const float sT = std::sin(scrTilt);
        const float crMidZ = (roomMinZ_ + roomMaxZ_) * 0.5f;
        const float monZs[3] = {crMidZ - 24.0f, crMidZ, crMidZ + 24.0f};
        const float monWs[3] = {16.4f, 20.4f, 16.4f};
        const float monHs[3] = {6.0f, 7.2f, 6.0f};
        const Color monCols[3] = {Color{46, 230, 182, 255}, kJournalCyan, kMediumAmber};
        for (int m = 0; m < 3; ++m) {
            const float phase = std::fmod(timeSec * (0.28f + 0.05f * static_cast<float>(m)) +
                                              static_cast<float>(m) * 0.37f,
                                          1.0f);
            const float vY = (0.5f - phase) * monHs[m];
            const float dOut = 0.62f;
            const float my = floorY_ + ((m == 1) ? 10.65f : 10.55f);
            const float sx = (roomMaxX_ - 2.25f) - dOut * cT - vY * sT;
            const float sy = my - dOut * sT + vY * cT;
            DrawLine3D(Vector3{sx, sy, monZs[m] - monWs[m] * 0.5f},
                       Vector3{sx, sy, monZs[m] + monWs[m] * 0.5f},
                       Fade(monCols[m], 0.42f));
        }
    }
    if (hasMediumBay_) {
        // Subtle standby beacon above the empty Allied Medium Construction Building console.
        const Vector3 mBeacon{mediumBeaconPos_.x, floorY_ + 6.25f, mediumBeaconPos_.z};
        DrawSphere(mBeacon, 0.42f * pulse, Fade(kMediumAmber, 0.62f * pulse));
    }

    rlEnableDepthMask();
    EndBlendMode();
}

void BasementJournalSystem::drawUi() const {
    if (!open_) return;

    const Layout lay = computeLayout();
    const Vector2 mouse = GetMousePosition();

    // Subtle dim backdrop + retro-CRT Command Console Journal frame.
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Color{0, 0, 0, 128});
    DrawRectangleRec(lay.panel, kJournalBg);
    DrawRectangle(static_cast<int>(lay.panel.x), static_cast<int>(lay.panel.y),
                  static_cast<int>(lay.panel.width), 48, kJournalHeader);
    for (int sy = static_cast<int>(lay.panel.y) + 4;
         sy < static_cast<int>(lay.panel.y + lay.panel.height); sy += 4) {
        DrawLine(static_cast<int>(lay.panel.x + 2.0f), sy,
                 static_cast<int>(lay.panel.x + lay.panel.width - 2.0f), sy,
                 Color{52, 162, 206, 12});
    }
    DrawRectangleLinesEx(lay.panel, 2.2f, kJournalBorder);
    DrawLine(static_cast<int>(lay.panel.x), static_cast<int>(lay.panel.y + 48.0f),
             static_cast<int>(lay.panel.x + lay.panel.width),
             static_cast<int>(lay.panel.y + 48.0f), kJournalBorder);

    DrawText("COMMAND CONSOLE  //  JOURNAL",
             static_cast<int>(lay.panel.x + 18.0f),
             static_cast<int>(lay.panel.y + 15.0f), 17, kJournalTitle);

    const bool closeHot = CheckCollisionPointRec(mouse, lay.closeBtn);
    DrawRectangleRec(lay.closeBtn, closeHot ? Color{30, 68, 92, 245} : kJournalPaneBg);
    DrawRectangleLinesEx(lay.closeBtn, 1.4f, kJournalBorder);
    DrawText("[X] CLOSE", static_cast<int>(lay.closeBtn.x + 14.0f),
             static_cast<int>(lay.closeBtn.y + 8.0f), 12, kJournalTitle);

    // Left Pane: Journal Entries Index
    DrawRectangleRec(lay.listPane, kJournalPaneBg);
    DrawRectangleLinesEx(lay.listPane, 1.4f, kJournalPaneBorder);
    DrawText(TextFormat("ENTRIES (%d)", static_cast<int>(entries_.size())),
             static_cast<int>(lay.listPane.x + 12.0f),
             static_cast<int>(lay.listPane.y + 10.0f), 13, kJournalCyan);
    DrawLine(static_cast<int>(lay.listPane.x + 10.0f),
             static_cast<int>(lay.listPane.y + 30.0f),
             static_cast<int>(lay.listPane.x + lay.listPane.width - 10.0f),
             static_cast<int>(lay.listPane.y + 30.0f), kJournalPaneBorder);

    // Right Pane: Entry Reader
    DrawRectangleRec(lay.detailPane, kJournalPaneBg);
    DrawRectangleLinesEx(lay.detailPane, 1.4f, kJournalPaneBorder);
    DrawText("LOG READER",
             static_cast<int>(lay.detailPane.x + 14.0f),
             static_cast<int>(lay.detailPane.y + 10.0f), 13, kJournalCyan);
    DrawLine(static_cast<int>(lay.detailPane.x + 10.0f),
             static_cast<int>(lay.detailPane.y + 30.0f),
             static_cast<int>(lay.detailPane.x + lay.detailPane.width - 10.0f),
             static_cast<int>(lay.detailPane.y + 30.0f), kJournalPaneBorder);

    if (entries_.empty()) {
        const char* listEmpty = "(EMPTY)";
        const int lew = MeasureText(listEmpty, 13);
        DrawText(listEmpty,
                 static_cast<int>(lay.listPane.x + (lay.listPane.width - lew) * 0.5f),
                 static_cast<int>(lay.listPane.y + lay.listPane.height * 0.48f),
                 13, kJournalMuted);

        const char* headMsg = "NO JOURNAL ENTRIES RECORDED";
        const char* subMsg = "Mission logs, intel records, and field notes will appear here.";
        const int hw = MeasureText(headMsg, 16);
        const int sw = MeasureText(subMsg, 12);
        const float dcx = lay.detailPane.x + lay.detailPane.width * 0.5f;
        const float dcy = lay.detailPane.y + lay.detailPane.height * 0.46f;
        DrawText(headMsg, static_cast<int>(dcx - hw * 0.5f), static_cast<int>(dcy),
                 16, kJournalTitle);
        DrawText(subMsg, static_cast<int>(dcx - sw * 0.5f), static_cast<int>(dcy + 28.0f),
                 12, kJournalMuted);
    }

    // Footer hint
    DrawText("[ESC] CLOSE TERMINAL  |  COMMAND ROOM JOURNAL SYSTEM ONLINE",
             static_cast<int>(lay.panel.x + 18.0f),
             static_cast<int>(lay.panel.y + lay.panel.height - 24.0f),
             11, kJournalMuted);
}
