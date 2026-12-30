#include "ui/HUD.hpp"

#include <algorithm>

namespace {
constexpr Color kLabelText{230, 237, 243, 230};
constexpr Color kPanelBg{0, 0, 0, 110};
constexpr Color kTrackBorder{230, 237, 243, 64};
constexpr Color kHintBg{11, 14, 20, 179};
constexpr Color kHintBorder{140, 235, 255, 102};
constexpr Color kOverlayBg{11, 14, 20, 217};
constexpr Color kOverlayBorder{230, 237, 243, 89};

constexpr Color kPartHealthy{70, 200, 100, 255};
constexpr Color kPartHurt{255, 170, 40, 255};
constexpr Color kPartCritical{255, 64, 64, 255};
constexpr Color kPartDead{25, 25, 28, 255};

constexpr Color kPlayerShield{120, 220, 255, 242};
constexpr Color kAllyShield{90, 205, 255, 242};
constexpr Color kEnemyShield{255, 190, 90, 242};
constexpr Color kJumpjetFuel{255, 170, 60, 242};
constexpr Color kDashFuel{90, 235, 200, 242};
constexpr Color kEnergyBar{150, 200, 255, 242};
constexpr Color kRocketBar{255, 120, 90, 242};
constexpr Color kShieldTrackBg{0, 0, 0, 140};
constexpr Color kStatusBg{0, 0, 0, 150};
constexpr Color kStatusBorder{140, 235, 255, 76};

// Round rotating minimap (top-left).
constexpr float kMinimapSize = 220.0f;   // texture + on-screen diameter (px)
constexpr float kMinimapMargin = 20.0f;  // screen inset
constexpr float kMinimapScale = (kMinimapSize * 0.5f - 4.0f) / HUD::kMinimapRange;
constexpr Color kMinimapBg{8, 10, 14, 205};
constexpr Color kMinimapBuilding{52, 58, 70, 235};
constexpr Color kMinimapBorder{140, 235, 255, 190};
constexpr Color kMinimapAlly{90, 205, 255, 255};
constexpr Color kMinimapEnemy{255, 90, 90, 255};
constexpr Color kMinimapSelf{240, 244, 250, 255};

const char* const kMinimapMaskFs = R"(#version 330
in vec2 fragTexCoord;
out vec4 finalColor;
uniform sampler2D texture0;
uniform vec2 uCenter;
uniform float uRadius;
void main() {
    if (distance(fragTexCoord, uCenter) > uRadius) discard;
    finalColor = texture(texture0, fragTexCoord);
}
)";

const char* const kHitEdgeGlowFs = R"(#version 330
out vec4 finalColor;
uniform vec4 uGlowColor;
uniform vec2 uInvScreenSize;
uniform float uTime;
void main() {
    vec2 uv = gl_FragCoord.xy * uInvScreenSize;
    vec2 p = uv * 2.0 - 1.0;
    vec2 a = abs(p);
    float edgeRect = max(a.x, a.y);
    float radial = length(p * vec2(0.86, 1.0));
    float border = mix(edgeRect, radial, 0.42);
    float innerMask = smoothstep(0.56, 1.02, border);
    float rimBoost = smoothstep(0.82, 1.05, border);
    float shimmer = 0.92 + 0.08 * sin(uTime * 16.0 + (p.x - p.y) * 3.5);
    float alpha = (innerMask * 0.46 + rimBoost * 0.36) * uGlowColor.a * shimmer;
    vec3 col = mix(uGlowColor.rgb, min(uGlowColor.rgb * 1.30 + vec3(0.14), vec3(1.0)), rimBoost * 0.48);
    finalColor = vec4(col, clamp(alpha, 0.0, 0.72));
}
)";

constexpr int kBarMargin = 16;
constexpr int kPartFontSize = 10;
constexpr int kLabelFontSize = 12;
constexpr int kShieldFontSize = 10;
constexpr int kStatusFontSize = 14;
constexpr int kSpectatorFontSize = 14;
constexpr float kDiagramWidth = 100.0f;
constexpr float kDiagramHeight = 76.0f;
constexpr float kShieldTextOffsetY = 14.0f;
constexpr float kShieldBarOffsetY = 27.0f;
constexpr float kPanelHeaderHeight = 34.0f;
constexpr float kShieldBarHeight = 4.0f;
constexpr float kJumpjetRowHeight = 24.0f;
constexpr float kJumpjetTextOffsetY = 3.0f;
constexpr float kJumpjetBarOffsetY = 15.0f;

Color partFillColor(const PartVitals& vital) {
    if (vital.destroyed || vital.health <= 0.0f) return kPartDead;
    const float frac = vital.max > 0.0f ? vital.health / vital.max : 0.0f;
    if (frac > 0.5f) return kPartHealthy;
    if (frac > 0.25f) return kPartHurt;
    return kPartCritical;
}

void drawShieldReadout(float x, float y, float shield, float maxShield, Color color) {
    if (maxShield <= 0.0f) return;

    const float current = std::max(0.0f, std::min(shield, maxShield));
    const char* text = TextFormat("SHIELD %d", static_cast<int>(current + 0.5f));
    const int textWidth = MeasureText(text, kShieldFontSize);
    DrawText(text, static_cast<int>(x + kDiagramWidth - static_cast<float>(textWidth)),
             static_cast<int>(y + kShieldTextOffsetY), kShieldFontSize, color);

    const Rectangle track{x, y + kShieldBarOffsetY, kDiagramWidth, kShieldBarHeight};
    DrawRectangleRec(track, kShieldTrackBg);
    DrawRectangleLinesEx(track, 1.0f, kTrackBorder);
    const float fill = track.width * (current / maxShield);
    if (fill > 0.5f) {
        DrawRectangleRec(Rectangle{track.x, track.y, fill, track.height}, color);
    }
}

void drawHpNumber(const PartVitals& vital, float x, float y, bool alignRight,
                  bool centered = false) {
    const char* text = TextFormat("%d", static_cast<int>(vital.health + 0.5f));
    const int width = MeasureText(text, kPartFontSize);
    float tx = x;
    if (alignRight) tx = x - static_cast<float>(width);
    if (centered) tx = x - static_cast<float>(width) * 0.5f;
    DrawText(text, static_cast<int>(tx), static_cast<int>(y), kPartFontSize, kLabelText);
}

void drawCenteredPanelText(const char* text, int y, int fontSize) {
    const int width = MeasureText(text, fontSize);
    const float boxWidth = static_cast<float>(width + 28);
    const Rectangle box{static_cast<float>(GetScreenWidth()) * 0.5f - boxWidth * 0.5f,
                        static_cast<float>(y), boxWidth, static_cast<float>(fontSize + 14)};
    DrawRectangleRec(box, kStatusBg);
    DrawRectangleLinesEx(box, 1.0f, kStatusBorder);
    DrawText(text, static_cast<int>(box.x + 14.0f),
             static_cast<int>(box.y + (box.height - static_cast<float>(fontSize)) * 0.5f),
             fontSize, kLabelText);
}
}  // namespace

void HUD::update(const PartVitals* playerParts, float playerShield, float playerMaxShield,
                 const HudTarget& target) {
    for (int i = 0; i < static_cast<int>(RobotPart::Count); i++) {
        playerParts_[i] = playerParts[i];
    }
    playerShield_ = playerShield;
    playerMaxShield_ = playerMaxShield;
    target_ = target;
}

void HUD::setMatchStatus(bool visible, bool teamMode, int alliesAlive, int alliesTotal,
                         int enemiesAlive, int enemiesTotal, int ffaAlive, int ffaTotal) {
    matchStatusVisible_ = visible;
    teamMode_ = teamMode;
    alliesAlive_ = alliesAlive;
    alliesTotal_ = alliesTotal;
    enemiesAlive_ = enemiesAlive;
    enemiesTotal_ = enemiesTotal;
    ffaAlive_ = ffaAlive;
    ffaTotal_ = ffaTotal;
}

void HUD::setSpectator(bool active, int allyNumber) {
    spectating_ = active;
    spectatorNumber_ = allyNumber;
}

void HUD::setJumpjetFuel(float fuel, float maxFuel, bool regenerating) {
    jumpjetFuel_ = fuel;
    jumpjetMaxFuel_ = maxFuel;
    jumpjetRegenerating_ = regenerating;
}

void HUD::setDashFuel(float fuel, float maxFuel, bool regenerating) {
    dashFuel_ = fuel;
    dashMaxFuel_ = maxFuel;
    dashRegenerating_ = regenerating;
}

void HUD::setEnergy(float energy, float maxEnergy) {
    energy_ = energy;
    maxEnergy_ = maxEnergy;
}

void HUD::setRocketReady(float ready) { rocketReady_ = ready; }

void HUD::setExperience(bool visible, int level, int currentExp, int nextLevelExp,
                        bool maxLevel) {
    expVisible_ = visible;
    expLevel_ = level;
    expCurrent_ = currentExp;
    expNext_ = nextLevelExp;
    expMaxLevel_ = maxLevel;
}

void HUD::setLevelUpBanner(const std::string& title, const std::string& subtitle,
                           float alpha) {
    levelUpTitle_ = title;
    levelUpSubtitle_ = subtitle;
    levelUpAlpha_ = std::clamp(alpha, 0.0f, 1.0f);
}

void HUD::setExaminePrompt(const std::string& prompt) { examinePrompt_ = prompt; }

void HUD::setSalvageToast(const std::string& toast, float alpha) {
    salvageToast_ = toast;
    salvageToastAlpha_ = std::clamp(alpha, 0.0f, 1.0f);
}

void HUD::setPointerLocked(bool locked) { pointerLocked_ = locked; }

void HUD::setMinimapWorld(const std::vector<MinimapRect>& rects) {
    minimapWorld_ = rects;
    minimapDirty_ = true;
}

HUD::~HUD() { unloadMinimapResources(); }

void HUD::updateMinimap(const Vector3& focusPos, float focusYaw,
                        const std::vector<MinimapBlip>& blips) {
    minimapFocus_ = focusPos;
    minimapYaw_ = focusYaw;
    minimapBlips_ = blips;
}

Vector2 HUD::mapWorldToMinimap(const Vector2& world, const Vector2& focus, float yaw) {
    // Player-relative rotating mapping: the focus yaw points up on the map.
    // right = forward x up (right-handed camera basis, matching the FPS view):
    // forward = (sin yaw, cos yaw) in (x, z), right = (-cos yaw, sin yaw).
    const float relX = world.x - focus.x;
    const float relZ = world.y - focus.y;  // Vector2.y carries world z
    const float s = std::sin(yaw);
    const float c = std::cos(yaw);
    const float mapX = -relX * c + relZ * s;
    const float mapY = -(relX * s + relZ * c);
    return Vector2{kMinimapSize * 0.5f + mapX * kMinimapScale,
                   kMinimapSize * 0.5f + mapY * kMinimapScale};
}

void HUD::ensureMinimapResources() const {
    if (minimapResourcesLoaded_) return;
    minimapTarget_ = LoadRenderTexture(static_cast<int>(kMinimapSize),
                                       static_cast<int>(kMinimapSize));
    minimapMask_ = LoadShaderFromMemory(nullptr, kMinimapMaskFs);
    if (minimapMask_.id != 0) {
        const float center[2] = {0.5f, 0.5f};
        SetShaderValue(minimapMask_, GetShaderLocation(minimapMask_, "uCenter"),
                       center, SHADER_UNIFORM_VEC2);
        const float radius = (kMinimapSize * 0.5f - 2.0f) / kMinimapSize;
        SetShaderValue(minimapMask_, GetShaderLocation(minimapMask_, "uRadius"),
                       &radius, SHADER_UNIFORM_FLOAT);
    }
    minimapResourcesLoaded_ = true;
}

void HUD::unloadMinimapResources() {
    if (minimapResourcesLoaded_) {
        UnloadRenderTexture(minimapTarget_);
        if (minimapMask_.id != 0) UnloadShader(minimapMask_);
        minimapResourcesLoaded_ = false;
    }
    if (hitGlowLoaded_) {
        if (hitGlowShader_.id != 0) UnloadShader(hitGlowShader_);
        hitGlowShader_ = Shader{};
        hitGlowLoaded_ = false;
    }
}

void HUD::ensureHitGlowResources() const {
    if (hitGlowLoaded_) return;
    hitGlowShader_ = LoadShaderFromMemory(nullptr, kHitEdgeGlowFs);
    if (hitGlowShader_.id != 0) {
        hitGlowColorLoc_ = GetShaderLocation(hitGlowShader_, "uGlowColor");
        hitGlowInvSizeLoc_ = GetShaderLocation(hitGlowShader_, "uInvScreenSize");
        hitGlowTimeLoc_ = GetShaderLocation(hitGlowShader_, "uTime");
    }
    hitGlowLoaded_ = true;
}

void HUD::drawHitEdgeGlow() const {
    const bool isBodyHit = hitEdgeGlowBody_ > 0.001f;
    const float intensity = isBodyHit ? hitEdgeGlowBody_ : hitEdgeGlowShield_;
    if (intensity <= 0.001f) return;

    const int sw = GetScreenWidth();
    const int sh = GetScreenHeight();
    if (sw <= 0 || sh <= 0) return;

    ensureHitGlowResources();
    // Smooth ease-out curve so the initial impact bloom feels snappy and fades cleanly.
    const float eased = intensity * (0.35f + 0.65f * intensity);
    if (hitGlowShader_.id != 0 && hitGlowColorLoc_ != -1 && hitGlowInvSizeLoc_ != -1) {
        // Shield hit: luminous emerald-green translucent aura; Body hit (shields down): vivid red.
        const float glowCol[4] = {
            isBodyHit ? 0.96f : 0.16f,
            isBodyHit ? 0.14f : 0.96f,
            isBodyHit ? 0.16f : 0.52f,
            eased,
        };
        const float invSize[2] = {1.0f / static_cast<float>(sw), 1.0f / static_cast<float>(sh)};
        const float now = static_cast<float>(GetTime());
        SetShaderValue(hitGlowShader_, hitGlowColorLoc_, glowCol, SHADER_UNIFORM_VEC4);
        SetShaderValue(hitGlowShader_, hitGlowInvSizeLoc_, invSize, SHADER_UNIFORM_VEC2);
        if (hitGlowTimeLoc_ != -1) {
            SetShaderValue(hitGlowShader_, hitGlowTimeLoc_, &now, SHADER_UNIFORM_FLOAT);
        }
        BeginBlendMode(BLEND_ALPHA);
        BeginShaderMode(hitGlowShader_);
        DrawRectangle(0, 0, sw, sh, WHITE);
        EndShaderMode();
        EndBlendMode();
    } else {
        // Fallback 4-edge gradient vignette when shader compilation is unavailable.
        const unsigned char a = static_cast<unsigned char>(std::clamp(eased * 155.0f, 0.0f, 185.0f));
        const Color edgeCol = isBodyHit ? Color{245, 36, 42, a} : Color{42, 245, 132, a};
        const Color clearCol = Color{edgeCol.r, edgeCol.g, edgeCol.b, 0};
        const int bandH = std::max(40, sh / 6);
        const int bandW = std::max(48, sw / 7);
        DrawRectangleGradientV(0, 0, sw, bandH, edgeCol, clearCol);
        DrawRectangleGradientV(0, sh - bandH, sw, bandH, clearCol, edgeCol);
        DrawRectangleGradientH(0, 0, bandW, sh, edgeCol, clearCol);
        DrawRectangleGradientH(sw - bandW, 0, bandW, sh, clearCol, edgeCol);
    }
}

void HUD::drawMinimap() {
    ensureMinimapResources();
    const Vector2 disc{kMinimapSize * 0.5f, kMinimapSize * 0.5f};

    // Throttle offscreen minimap FBO re-renders to <= 14 Hz (or immediate on
    // first draw / layout change) to eliminate mid-HUD FBO pipeline stalls.
    const double now = GetTime();
    const double elapsed = now - minimapLastRenderTime_;
    const float movedSq =
        (minimapFocus_.x - minimapLastFocus_.x) * (minimapFocus_.x - minimapLastFocus_.x) +
        (minimapFocus_.z - minimapLastFocus_.z) * (minimapFocus_.z - minimapLastFocus_.z);
    const float turned = std::fabs(minimapYaw_ - minimapLastYaw_);
    const bool blipDelta = minimapBlips_.size() != minimapLastBlipCount_;
    const bool needsRedraw =
        minimapDirty_ ||
        (elapsed >= 0.072 && (movedSq > 0.12f || turned > 0.025f || blipDelta)) ||
        (!minimapBlips_.empty() && elapsed >= 0.12);

    if (needsRedraw) {
        minimapDirty_ = false;
        minimapLastRenderTime_ = now;
        minimapLastFocus_ = minimapFocus_;
        minimapLastYaw_ = minimapYaw_;
        minimapLastBlipCount_ = minimapBlips_.size();

        const float focusX = minimapFocus_.x;
        const float focusZ = minimapFocus_.z;
        const float s = std::sin(minimapYaw_);
        const float c = std::cos(minimapYaw_);
        const float rotDeg = minimapYaw_ * RAD2DEG;
        const float halfDisc = kMinimapSize * 0.5f;

        BeginTextureMode(minimapTarget_);
        ClearBackground(BLANK);
        DrawCircleV(disc, halfDisc - 1.0f, kMinimapBg);

        // World features: squared-distance pre-cull in world space skips
        // distant city buildings before sin/cos rotation and DrawRectanglePro.
        for (const MinimapRect& rect : minimapWorld_) {
            const float relX = rect.center.x - focusX;
            const float relZ = rect.center.y - focusZ;
            const float worldPad = HUD::kMinimapRange + std::max(rect.half.x, rect.half.y) * 1.45f;
            if (relX * relX + relZ * relZ > worldPad * worldPad) continue;

            const float mapX = -relX * c + relZ * s;
            const float mapY = -(relX * s + relZ * c);
            const Vector2 p{halfDisc + mapX * kMinimapScale,
                            halfDisc + mapY * kMinimapScale};
            const float w = rect.half.x * 2.0f * kMinimapScale;
            const float h = rect.half.y * 2.0f * kMinimapScale;
            DrawRectanglePro(Rectangle{p.x, p.y, w, h}, Vector2{w * 0.5f, h * 0.5f},
                             rotDeg, kMinimapBuilding);
        }

        // Moving-robot blips.
        const float blipMaxDistSq = (halfDisc - 6.0f) * (halfDisc - 6.0f);
        for (const MinimapBlip& blip : minimapBlips_) {
            const float relX = blip.pos.x - focusX;
            const float relZ = blip.pos.y - focusZ;
            const float mapX = (-relX * c + relZ * s) * kMinimapScale;
            const float mapY = (-(relX * s + relZ * c)) * kMinimapScale;
            if (mapX * mapX + mapY * mapY > blipMaxDistSq) continue;
            DrawCircleV(Vector2{halfDisc + mapX, halfDisc + mapY}, 4.5f,
                        blip.ally ? kMinimapAlly : kMinimapEnemy);
        }

        // Player wedge at the center, always pointing up.
        DrawTriangle(Vector2{disc.x, disc.y - 8.0f}, Vector2{disc.x - 5.5f, disc.y + 5.0f},
                     Vector2{disc.x + 5.5f, disc.y + 5.0f}, kMinimapSelf);
        EndTextureMode();
    }

    // Circular mask blit + ring border.
    const Vector2 origin{kMinimapMargin, kMinimapMargin};
    BeginShaderMode(minimapMask_);
    DrawTextureRec(minimapTarget_.texture,
                   Rectangle{0.0f, 0.0f, kMinimapSize, -kMinimapSize}, origin, WHITE);
    EndShaderMode();
    DrawRing(Vector2Add(origin, disc), kMinimapSize * 0.5f - 1.5f,
             kMinimapSize * 0.5f + 1.5f, 0.0f, 360.0f, 48, kMinimapBorder);

    // North tick: world +z direction in map space.
    const float northAngle = std::atan2(-std::cos(minimapYaw_), std::sin(minimapYaw_));
    const Vector2 tick{
        origin.x + disc.x + std::cos(northAngle) * (kMinimapSize * 0.5f - 10.0f),
        origin.y + disc.y + std::sin(northAngle) * (kMinimapSize * 0.5f - 10.0f)};
    DrawCircleV(tick, 8.0f, kMinimapBg);
    DrawCircleLines(static_cast<int>(tick.x), static_cast<int>(tick.y), 8.0f,
                    kMinimapBorder);
    DrawText("N", static_cast<int>(tick.x) - 4, static_cast<int>(tick.y) - 5, 10,
             kMinimapBorder);
}

void HUD::showGameOver(const char* winnerText, bool allowRespawn) {
    if (gameOver_) return;
    gameOver_ = true;
    allowRespawn_ = allowRespawn;
    winnerText_ = winnerText;
    gameOverAction_ = HudGameOverAction::None;
}

void HUD::drawRobotDiagram(float x, float y, const PartVitals* parts) const {
    const int iTorso = static_cast<int>(RobotPart::Torso);
    const int iHead = static_cast<int>(RobotPart::Head);
    const int iArmL = static_cast<int>(RobotPart::ArmL);
    const int iArmR = static_cast<int>(RobotPart::ArmR);
    const int iLegL = static_cast<int>(RobotPart::LegL);
    const int iLegR = static_cast<int>(RobotPart::LegR);

    const Rectangle backing{x, y, kDiagramWidth, kDiagramHeight};
    DrawRectangleRec(backing, kPanelBg);
    DrawRectangleLinesEx(backing, 1.0f, kTrackBorder);

    const float cx = x + kDiagramWidth * 0.5f;
    const Rectangle head{cx - 9.0f, y + 2.0f, 18.0f, 15.0f};
    const Rectangle torso{cx - 18.0f, y + 19.0f, 36.0f, 27.0f};
    const Rectangle armL{cx - 31.0f, y + 19.0f, 11.0f, 29.0f};
    const Rectangle armR{cx + 20.0f, y + 19.0f, 11.0f, 29.0f};
    const Rectangle legL{cx - 16.0f, y + 48.0f, 14.0f, 26.0f};
    const Rectangle legR{cx + 2.0f, y + 48.0f, 14.0f, 26.0f};

    auto drawBox = [&backing](const Rectangle& rect, const PartVitals& vital) {
        (void)backing;
        DrawRectangleRec(rect, partFillColor(vital));
        DrawRectangleLinesEx(rect, 1.0f, kTrackBorder);
    };

    drawBox(head, parts[iHead]);
    drawHpNumber(parts[iHead], head.x + head.width + 4.0f, head.y + 2.0f, false);

    drawBox(armL, parts[iArmL]);
    drawHpNumber(parts[iArmL], armL.x - 4.0f, armL.y + 9.0f, true);
    drawBox(torso, parts[iTorso]);
    drawHpNumber(parts[iTorso], torso.x + torso.width * 0.5f, torso.y + 9.0f, false, true);
    drawBox(armR, parts[iArmR]);
    drawHpNumber(parts[iArmR], armR.x + armR.width + 4.0f, armR.y + 9.0f, false);

    drawBox(legL, parts[iLegL]);
    drawHpNumber(parts[iLegL], legL.x - 4.0f, legL.y + 8.0f, true);
    drawBox(legR, parts[iLegR]);
    drawHpNumber(parts[iLegR], legR.x + legR.width + 4.0f, legR.y + 8.0f, false);
}

void HUD::draw() {
    // Draw translucent weapon-hit screen-edge glow first so it frames the 3D
    // viewport naturally without obscuring HUD text, minimap, or status panels.
    drawHitEdgeGlow();

    // Opening New-Game power-surge screen-edge electric cyan aura + status bar.
    if (openingSurgeActive_ && !gameOver_) {
        const int sw = GetScreenWidth();
        const int sh = GetScreenHeight();
        const float now = static_cast<float>(GetTime());
        const float pulse = 0.55f + 0.45f * std::sin(now * 9.5f);
        ensureHitGlowResources();
        if (hitGlowShader_.id != 0 && hitGlowColorLoc_ != -1 && hitGlowInvSizeLoc_ != -1) {
            const float surgeCol[4] = {0.22f, 0.86f, 1.0f, 0.35f + 0.35f * pulse};
            const float invSize[2] = {1.0f / static_cast<float>(std::max(1, sw)),
                                      1.0f / static_cast<float>(std::max(1, sh))};
            SetShaderValue(hitGlowShader_, hitGlowColorLoc_, surgeCol, SHADER_UNIFORM_VEC4);
            SetShaderValue(hitGlowShader_, hitGlowInvSizeLoc_, invSize, SHADER_UNIFORM_VEC2);
            if (hitGlowTimeLoc_ != -1) {
                SetShaderValue(hitGlowShader_, hitGlowTimeLoc_, &now, SHADER_UNIFORM_FLOAT);
            }
            BeginBlendMode(BLEND_ALPHA);
            BeginShaderMode(hitGlowShader_);
            DrawRectangle(0, 0, sw, sh, WHITE);
            EndShaderMode();
            EndBlendMode();
        }
        const int boxW = std::min(500, sw - 80);
        const int boxH = 84;
        const int boxX = (sw - boxW) / 2;
        const int boxY = sh - 178;
        DrawRectangle(boxX, boxY, boxW, boxH, Color{8, 20, 30, 215});
        DrawRectangleLinesEx(
            Rectangle{static_cast<float>(boxX), static_cast<float>(boxY),
                      static_cast<float>(boxW), static_cast<float>(boxH)},
            2.0f, Color{88, 232, 255, static_cast<unsigned char>(180 + 75 * pulse)});
        const int pct = std::clamp(static_cast<int>(std::lround(openingSurgeProgress_ * 100.0f)), 0, 100);
        const char* hdr = TextFormat("POWER SURGE ACTIVATING  %3d%%", pct);
        const int hw = MeasureText(hdr, 20);
        DrawText(hdr, boxX + (boxW - hw) / 2, boxY + 11, 20, Color{130, 245, 255, 255});

        const int barX = boxX + 20;
        const int barY = boxY + 38;
        const int barW = boxW - 40;
        const int barH = 18;
        DrawRectangle(barX, barY, barW, barH, Color{10, 28, 38, 255});
        DrawRectangleLinesEx(
            Rectangle{static_cast<float>(barX), static_cast<float>(barY),
                      static_cast<float>(barW), static_cast<float>(barH)},
            1.5f, Color{72, 208, 242, 225});
        const int fillW = static_cast<int>(std::lround(static_cast<float>(barW - 4) * openingSurgeProgress_));
        if (fillW > 0) {
            DrawRectangle(barX + 2, barY + 2, fillW, barH - 4, Color{74, 226, 255, 240});
        }
        const char* sub = "LOCOMOTION LOCKED  |  HOSTILE BREACH DETECTED";
        const int swSub = MeasureText(sub, 12);
        DrawText(sub, boxX + (boxW - swSub) / 2, boxY + 62, 12, Color{255, 132, 92, 240});
    }

    if (!minimapWorld_.empty()) drawMinimap();

    // --- Top-left Following Ally sectional health icon (beside radar) --------
    if (!gameOver_ && followingAlly_.visible) {
        const float x = !minimapWorld_.empty()
                            ? (kMinimapMargin + kMinimapSize + 16.0f)
                            : static_cast<float>(kBarMargin);
        const float y = static_cast<float>(kBarMargin);
        const char* title =
            (followingAlly_.label != nullptr && followingAlly_.label[0] != '\0')
                ? followingAlly_.label
                : "ALLY";
        DrawText(title, static_cast<int>(x), static_cast<int>(y),
                 kLabelFontSize, Color{98, 242, 174, 255});
        drawShieldReadout(x, y, followingAlly_.shield, followingAlly_.maxShield, kAllyShield);
        drawRobotDiagram(x, y + kPanelHeaderHeight, followingAlly_.parts);

        // Compact "FOLLOWING" status badge directly underneath the ally diagram.
        const Rectangle badge{x, y + kPanelHeaderHeight + kDiagramHeight + 4.0f,
                              kDiagramWidth, 16.0f};
        DrawRectangleRec(badge, Color{10, 26, 20, 195});
        DrawRectangleLinesEx(badge, 1.0f, Color{72, 224, 152, 210});
        const char* modeTxt = "FOLLOWING";
        const int mw = MeasureText(modeTxt, 10);
        DrawText(modeTxt,
                 static_cast<int>(badge.x + (badge.width - static_cast<float>(mw)) * 0.5f),
                 static_cast<int>(badge.y + 3.0f), 10, Color{118, 250, 186, 245});
    }

    {
        const float panelWidth = kDiagramWidth + 24.0f;
        const int fuelRows = (maxEnergy_ > 0.0f ? 1 : 0) +
                             (jumpjetMaxFuel_ > 0.0f ? 1 : 0) +
                             (dashMaxFuel_ > 0.0f ? 1 : 0) +
                             (rocketReady_ >= 0.0f ? 1 : 0) +
                             (missileLock_.equipped ? 1 : 0) +
                             (expVisible_ ? 1 : 0);
        const float panelHeight = kPanelHeaderHeight + kDiagramHeight +
                                  static_cast<float>(fuelRows) * kJumpjetRowHeight;
        const float x = static_cast<float>(GetScreenWidth()) - panelWidth -
                        static_cast<float>(kBarMargin);
        const float y = static_cast<float>(GetScreenHeight()) - panelHeight -
                        static_cast<float>(kBarMargin);
        if (expVisible_) {
            DrawText(TextFormat("LVL %d", expLevel_), static_cast<int>(x) + 12,
                     static_cast<int>(y), kLabelFontSize, Color{245, 206, 98, 255});
        } else {
            DrawText("Player", static_cast<int>(x) + 12, static_cast<int>(y),
                     kLabelFontSize, kLabelText);
        }
        if (shieldInvulnRemaining_ > 0.01f && !openingSurgeActive_ && !gameOver_) {
            const float pulse = 0.65f + 0.35f * std::sin(static_cast<float>(GetTime()) * 8.0f);
            const char* invTxt = TextFormat("SHIELD INVULNERABLE  %ds",
                                            static_cast<int>(std::ceil(shieldInvulnRemaining_)));
            const int iw = MeasureText(invTxt, 12);
            const float bw = std::max(kDiagramWidth, static_cast<float>(iw + 16));
            const Rectangle badge{x + panelWidth - bw - 12.0f, y - 24.0f, bw, 20.0f};
            DrawRectangleRec(badge, Color{10, 32, 46, 220});
            DrawRectangleLinesEx(badge, 1.5f,
                                 Color{105, 242, 255, static_cast<unsigned char>(180 + 75 * pulse)});
            DrawText(invTxt,
                     static_cast<int>(badge.x + (badge.width - static_cast<float>(iw)) * 0.5f),
                     static_cast<int>(badge.y + 4.0f), 12, Color{145, 248, 255, 255});
        }
        const Color shieldBarCol =
            shieldInvulnRemaining_ > 0.01f ? Color{120, 248, 255, 255} : kPlayerShield;
        drawShieldReadout(x + 12.0f, y, playerShield_, playerMaxShield_, shieldBarCol);
        drawRobotDiagram(x + 12.0f, y + kPanelHeaderHeight, playerParts_);

        const float rowsY = y + kPanelHeaderHeight + kDiagramHeight;
        auto drawFuelRow = [&](float rowY, float fuel, float maxFuel, Color color,
                               const char* label) {
            const float current = std::max(0.0f, std::min(fuel, maxFuel));
            const int percent =
                static_cast<int>(current / maxFuel * 100.0f + 0.5f);
            const char* text = TextFormat("%s %d%%", label, percent);
            const int textWidth = MeasureText(text, kShieldFontSize);
            DrawText(text, static_cast<int>(x + kDiagramWidth + 12.0f -
                                            static_cast<float>(textWidth)),
                     static_cast<int>(rowY + kJumpjetTextOffsetY), kShieldFontSize,
                     color);
            const Rectangle track{x + 12.0f, rowY + kJumpjetBarOffsetY, kDiagramWidth,
                                  kShieldBarHeight};
            DrawRectangleRec(track, kShieldTrackBg);
            DrawRectangleLinesEx(track, 1.0f, kTrackBorder);
            const float fill = track.width * (current / maxFuel);
            if (fill > 0.5f) {
                DrawRectangleRec(Rectangle{track.x, track.y, fill, track.height},
                                 color);
            }
        };

        int rowIndex = 0;
        if (maxEnergy_ > 0.0f) {
            drawFuelRow(rowsY + static_cast<float>(rowIndex++) * kJumpjetRowHeight,
                        energy_, maxEnergy_, kEnergyBar, "NRG");
        }
        if (jumpjetMaxFuel_ > 0.0f) {
            const Color jetColor =
                jumpjetRegenerating_ ? Fade(kJumpjetFuel, 0.42f) : kJumpjetFuel;
            drawFuelRow(rowsY + static_cast<float>(rowIndex++) * kJumpjetRowHeight,
                        jumpjetFuel_, jumpjetMaxFuel_, jetColor, "JET");
        }
        if (dashMaxFuel_ > 0.0f) {
            const Color dashColor =
                dashRegenerating_ ? Fade(kDashFuel, 0.42f) : kDashFuel;
            drawFuelRow(rowsY + static_cast<float>(rowIndex++) * kJumpjetRowHeight,
                        dashFuel_, dashMaxFuel_, dashColor, "DASH");
        }
        if (rocketReady_ >= 0.0f) {
            const Color rocketColor =
                rocketReady_ < 1.0f ? Fade(kRocketBar, 0.42f) : kRocketBar;
            drawFuelRow(rowsY + static_cast<float>(rowIndex++) * kJumpjetRowHeight,
                        rocketReady_ * 100.0f, 100.0f, rocketColor, "RKT");
        }
        if (missileLock_.equipped) {
            constexpr Color kMissileBar{255, 66, 78, 255};
            const Color missileColor =
                missileLock_.cooldownReady < 1.0f ? Fade(kMissileBar, 0.42f) : kMissileBar;
            drawFuelRow(rowsY + static_cast<float>(rowIndex++) * kJumpjetRowHeight,
                        missileLock_.cooldownReady * 100.0f, 100.0f, missileColor, "MSL");
        }
        if (expVisible_) {
            const float expRowY =
                rowsY + static_cast<float>(rowIndex++) * kJumpjetRowHeight;
            constexpr Color kExpBarColor{245, 198, 78, 255};
            const char* expText = expMaxLevel_
                                      ? "EXP MAX"
                                      : TextFormat("EXP %d/%d", expCurrent_, expNext_);
            const int textWidth = MeasureText(expText, kShieldFontSize);
            DrawText(expText, static_cast<int>(x + kDiagramWidth + 12.0f -
                                               static_cast<float>(textWidth)),
                     static_cast<int>(expRowY + kJumpjetTextOffsetY), kShieldFontSize,
                     kExpBarColor);
            const Rectangle track{x + 12.0f, expRowY + kJumpjetBarOffsetY, kDiagramWidth,
                                  kShieldBarHeight};
            DrawRectangleRec(track, kShieldTrackBg);
            DrawRectangleLinesEx(track, 1.0f, kTrackBorder);
            const float frac = expMaxLevel_
                                   ? 1.0f
                                   : (expNext_ > 0
                                          ? std::clamp(static_cast<float>(expCurrent_) /
                                                           static_cast<float>(expNext_),
                                                       0.0f, 1.0f)
                                          : 1.0f);
            const float fill = track.width * frac;
            if (fill > 0.5f) {
                DrawRectangleRec(Rectangle{track.x, track.y, fill, track.height},
                                 kExpBarColor);
            }
        }
    }

    if (target_.visible) {
        const float panelWidth = kDiagramWidth + 24.0f;
        const float x = static_cast<float>(GetScreenWidth()) - panelWidth -
                        static_cast<float>(kBarMargin);
        const float y = static_cast<float>(kBarMargin);
        const char* label =
            target_.ally
                ? (target_.classTag != nullptr
                       ? TextFormat("ALLY %s #%d", target_.classTag, target_.number)
                       : TextFormat("ALLY %d", target_.number))
                : (target_.classTag != nullptr
                       ? TextFormat("%s #%d", target_.classTag, target_.number)
                       : TextFormat("ENEMY %d", target_.number));
        const Color shieldColor = target_.ally ? kAllyShield : kEnemyShield;
        DrawText(label, static_cast<int>(x) + 12, static_cast<int>(y), kLabelFontSize,
                 kLabelText);
        drawShieldReadout(x + 12.0f, y, target_.shield, target_.maxShield, shieldColor);
        drawRobotDiagram(x + 12.0f, y + kPanelHeaderHeight, target_.parts);
    }

    if (matchStatusVisible_ && !gameOver_) {
        if (teamMode_) {
            drawCenteredPanelText(
                TextFormat("YOUR TEAM %d/%d    ENEMY %d/%d", alliesAlive_, alliesTotal_,
                           enemiesAlive_, enemiesTotal_),
                14, kStatusFontSize);
        } else {
            drawCenteredPanelText(TextFormat("ALIVE %d/%d", ffaAlive_, ffaTotal_), 14,
                                  kStatusFontSize);
        }
        if (spectating_) {
            drawCenteredPanelText(TextFormat("SPECTATING ALLY %d", spectatorNumber_), 48,
                                  kSpectatorFontSize);
        }
    }

    // --- Shoulder Missile Target-Lock Red Square & Weapons Lock Meter --------
    if (!gameOver_ && missileLock_.active && missileLock_.onScreen) {
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(GetTime()) *
                                                   (missileLock_.locked ? 11.0f : 6.0f));
        // Tighten the red tracking square slightly as lock approaches 100%.
        const float tighten = 1.0f + (1.0f - missileLock_.lockFrac) * 0.22f;
        const float sz = std::clamp(missileLock_.boxSize * tighten, 38.0f, 190.0f);
        const float half = sz * 0.5f;
        const float bx = missileLock_.screenCenter.x - half;
        const float by = missileLock_.screenCenter.y - half;
        const Rectangle sq{bx, by, sz, sz};

        const Color redMain =
            missileLock_.locked
                ? Color{255, static_cast<unsigned char>(34 + 34 * pulse),
                        static_cast<unsigned char>(42 + 24 * pulse), 245}
                : (missileLock_.losingLock
                       ? Color{255, 118, 52, static_cast<unsigned char>(160 + 85 * pulse)}
                       : Color{242, 48, 54, 225});
        const Color redDim = Fade(redMain, 0.45f);

        // Crisp red square outline around the target.
        DrawRectangleLinesEx(sq, missileLock_.locked ? 2.4f : 1.7f, redMain);

        // Reinforced red corner brackets for high-visibility tactical lock feel.
        const float br = std::clamp(sz * 0.22f, 8.0f, 22.0f);
        const float th = missileLock_.locked ? 3.2f : 2.4f;
        // Top-left
        DrawLineEx(Vector2{bx - 1.0f, by}, Vector2{bx + br, by}, th, redMain);
        DrawLineEx(Vector2{bx, by - 1.0f}, Vector2{bx, by + br}, th, redMain);
        // Top-right
        DrawLineEx(Vector2{bx + sz - br, by}, Vector2{bx + sz + 1.0f, by}, th, redMain);
        DrawLineEx(Vector2{bx + sz, by - 1.0f}, Vector2{bx + sz, by + br}, th, redMain);
        // Bottom-left
        DrawLineEx(Vector2{bx - 1.0f, by + sz}, Vector2{bx + br, by + sz}, th, redMain);
        DrawLineEx(Vector2{bx, by + sz - br}, Vector2{bx, by + sz + 1.0f}, th, redMain);
        // Bottom-right
        DrawLineEx(Vector2{bx + sz - br, by + sz}, Vector2{bx + sz + 1.0f, by + sz}, th, redMain);
        DrawLineEx(Vector2{bx + sz, by + sz - br}, Vector2{bx + sz, by + sz + 1.0f}, th, redMain);

        // Subtle center lock diamond when fully locked.
        if (missileLock_.locked) {
            const float cx = missileLock_.screenCenter.x;
            const float cy = missileLock_.screenCenter.y;
            const float d = 7.0f;
            DrawLineEx(Vector2{cx, cy - d}, Vector2{cx + d, cy}, 1.6f, redDim);
            DrawLineEx(Vector2{cx + d, cy}, Vector2{cx, cy + d}, 1.6f, redDim);
            DrawLineEx(Vector2{cx, cy + d}, Vector2{cx - d, cy}, 1.6f, redDim);
            DrawLineEx(Vector2{cx - d, cy}, Vector2{cx, cy - d}, 1.6f, redDim);
        }

        // Top tag: lock status + range.
        const char* statusTag =
            missileLock_.locked
                ? (missileLock_.cooldownReady >= 0.999f ? "LOCKED [MMB]" : "LOCKED (RELOAD)")
                : (missileLock_.losingLock ? "REACQUIRE" : "LOCKING");
        const char* header = TextFormat("%s  %.0fm", statusTag, missileLock_.distance);
        const int hdrFont = 11;
        const int hdrW = MeasureText(header, hdrFont);
        const float hdrX = missileLock_.screenCenter.x - static_cast<float>(hdrW) * 0.5f;
        const float hdrY = by - 16.0f;
        DrawRectangle(static_cast<int>(hdrX - 4.0f), static_cast<int>(hdrY - 2.0f),
                      hdrW + 8, hdrFont + 4, Color{10, 12, 18, 185});
        DrawText(header, static_cast<int>(hdrX), static_cast<int>(hdrY), hdrFont, redMain);

        // Weapons Lock Meter directly underneath the red square!
        const float meterW = std::max(74.0f, sz);
        const float meterH = 7.0f;
        const float meterX = missileLock_.screenCenter.x - meterW * 0.5f;
        const float meterY = by + sz + 7.0f;
        const Rectangle meterTrack{meterX, meterY, meterW, meterH};
        DrawRectangleRec(meterTrack, Color{12, 14, 20, 215});
        DrawRectangleLinesEx(meterTrack, 1.0f, redMain);
        const float lockFillW = (meterW - 2.0f) * std::clamp(missileLock_.lockFrac, 0.0f, 1.0f);
        if (lockFillW > 0.5f) {
            const Color fillCol = missileLock_.locked ? Color{255, 56, 64, 250}
                                                      : Color{238, 62, 68, 235};
            DrawRectangleRec(Rectangle{meterX + 1.0f, meterY + 1.0f, lockFillW, meterH - 2.0f},
                             fillCol);
        }

        // Percentage / lock timer caption under the meter.
        const int pct = static_cast<int>(std::clamp(missileLock_.lockFrac, 0.0f, 1.0f) * 100.0f + 0.5f);
        const char* meterCaption =
            missileLock_.locked
                ? "WEAPONS LOCK 100%"
                : TextFormat("LOCK %d%%", pct);
        const int capFont = 10;
        const int capW = MeasureText(meterCaption, capFont);
        DrawText(meterCaption,
                 static_cast<int>(missileLock_.screenCenter.x - static_cast<float>(capW) * 0.5f),
                 static_cast<int>(meterY + meterH + 3.0f), capFont, redMain);

        // When reticle moves off target, show remaining grace window & 1s re-acquire bar.
        if (missileLock_.losingLock) {
            const float graceY = meterY + meterH + 15.0f;
            const Rectangle graceTrack{meterX, graceY, meterW, 4.0f};
            DrawRectangleRec(graceTrack, Color{14, 14, 18, 200});
            const float gFill = meterW * std::clamp(missileLock_.graceFrac, 0.0f, 1.0f);
            if (gFill > 0.5f) {
                DrawRectangleRec(Rectangle{meterX, graceY, gFill, 4.0f},
                                 Color{255, 168, 56, 235});
            }
            if (missileLock_.reacquireFrac > 0.01f) {
                const float rFill = meterW * std::clamp(missileLock_.reacquireFrac, 0.0f, 1.0f);
                DrawRectangleRec(Rectangle{meterX, graceY, rFill, 4.0f},
                                 Color{110, 245, 140, 245});
            }
        }
    }

    if (!gameOver_ && levelUpAlpha_ > 0.01f && !levelUpTitle_.empty()) {
        const int titleFont = 24;
        const int subFont = 13;
        const int titleW = MeasureText(levelUpTitle_.c_str(), titleFont);
        const int subW = MeasureText(levelUpSubtitle_.c_str(), subFont);
        const float boxW = static_cast<float>(std::max(titleW, subW) + 56);
        const float boxH = levelUpSubtitle_.empty() ? 46.0f : 66.0f;
        const Rectangle box{
            static_cast<float>(GetScreenWidth()) * 0.5f - boxW * 0.5f,
            58.0f, boxW, boxH};
        DrawRectangleRec(box, Fade(Color{14, 19, 28, 238}, levelUpAlpha_));
        DrawRectangleLinesEx(box, 2.0f,
                             Fade(Color{245, 202, 82, 245}, levelUpAlpha_));
        DrawRectangleRec(Rectangle{box.x + 2.0f, box.y + 2.0f, box.width - 4.0f, 4.0f},
                         Fade(Color{245, 202, 82, 245}, levelUpAlpha_));
        DrawText(levelUpTitle_.c_str(),
                 static_cast<int>(box.x + (box.width - static_cast<float>(titleW)) * 0.5f),
                 static_cast<int>(box.y + 12.0f), titleFont,
                 Fade(Color{255, 224, 118, 255}, levelUpAlpha_));
        if (!levelUpSubtitle_.empty()) {
            DrawText(levelUpSubtitle_.c_str(),
                     static_cast<int>(box.x + (box.width - static_cast<float>(subW)) * 0.5f),
                     static_cast<int>(box.y + 42.0f), subFont,
                     Fade(Color{164, 232, 255, 245}, levelUpAlpha_));
        }
    }

    if (!gameOver_ && !examinePrompt_.empty()) {
        const int y = static_cast<int>(static_cast<float>(GetScreenHeight()) * 0.65f);
        drawCenteredPanelText(examinePrompt_.c_str(), y, 14);
    }

    if (!gameOver_ && salvageToastAlpha_ > 0.01f && !salvageToast_.empty()) {
        const int fontSize = 14;
        const int width = MeasureText(salvageToast_.c_str(), fontSize);
        const float boxW = static_cast<float>(width + 28);
        const float boxH = static_cast<float>(fontSize + 14);
        const Rectangle box{
            static_cast<float>(GetScreenWidth()) * 0.5f - boxW * 0.5f,
            static_cast<float>(GetScreenHeight()) * 0.72f, boxW, boxH};
        DrawRectangleRec(box, Fade(kStatusBg, salvageToastAlpha_));
        DrawRectangleLinesEx(box, 1.0f,
                             Fade(Color{232, 178, 84, 220}, salvageToastAlpha_));
        DrawText(salvageToast_.c_str(), static_cast<int>(box.x + 14.0f),
                 static_cast<int>(box.y + (boxH - fontSize) * 0.5f), fontSize,
                 Fade(Color{255, 226, 150, 255}, salvageToastAlpha_));
    }

    // --- Bottom-left digital ground speedometer (units/s -> KM/H) -----------
    if (!gameOver_) {
        const float sh = static_cast<float>(GetScreenHeight());
        const float boxW = 136.0f;
        const float boxH = 54.0f;
        const float bx = static_cast<float>(kBarMargin);
        const float by = sh - boxH - static_cast<float>(kBarMargin);
        const Rectangle box{bx, by, boxW, boxH};
        DrawRectangleRec(box, kStatusBg);
        DrawRectangleLinesEx(box, 1.0f, kTrackBorder);

        DrawText("SPEED", static_cast<int>(bx + 10.0f), static_cast<int>(by + 6.0f),
                 10, Color{140, 178, 212, 225});

        const char* valTxt = TextFormat("%.1f", speedKmh_);
        const int valFont = 22;
        const int valW = MeasureText(valTxt, valFont);
        const Color valCol =
            (speedKmh_ >= 70.0f)
                ? Color{255, 184, 72, 255}
                : ((speedKmh_ >= 1.0f) ? Color{122, 232, 255, 255}
                                       : Color{168, 184, 200, 220});
        DrawText(valTxt, static_cast<int>(bx + 10.0f), static_cast<int>(by + 18.0f),
                 valFont, valCol);
        DrawText("KM/H", static_cast<int>(bx + 14.0f + static_cast<float>(valW)),
                 static_cast<int>(by + 27.0f), 11, Color{150, 188, 218, 235});

        // Subtle bottom velocity gauge bar (0 .. 120 km/h full scale).
        const float barX = bx + 10.0f;
        const float barY = by + boxH - 8.0f;
        const float barW = boxW - 20.0f;
        DrawRectangleRec(Rectangle{barX, barY, barW, 4.0f}, kShieldTrackBg);
        const float fill = barW * std::clamp(speedKmh_ / 120.0f, 0.0f, 1.0f);
        if (fill > 0.5f) {
            DrawRectangleRec(Rectangle{barX, barY, fill, 4.0f}, valCol);
        }
    }

    // --- Bottom-of-HUD Reactor Power Charge loading bar & active buff pills --
    if (!gameOver_) {
        const float sw = static_cast<float>(GetScreenWidth());
        const float sh = static_cast<float>(GetScreenHeight());

        if (powerCharge_.charging) {
            Color barCol = Color{52, 245, 120, 255};
            const char* kindTag = "LASERS";
            if (powerCharge_.chargingType == ReactorChargeType::Rocket) {
                barCol = Color{255, 146, 36, 255};
                kindTag = "ROCKETS";
            } else if (powerCharge_.chargingType == ReactorChargeType::Missile) {
                barCol = Color{255, 58, 62, 255};
                kindTag = "MISSILES";
            }
            const float boxW = 304.0f;
            const float boxH = 46.0f;
            const float bx = sw * 0.5f - boxW * 0.5f;
            const float by = sh - 88.0f;
            DrawRectangleRec(Rectangle{bx, by, boxW, boxH}, Color{10, 14, 20, 224});
            DrawRectangleLinesEx(Rectangle{bx, by, boxW, boxH}, 1.5f, Fade(barCol, 0.90f));

            const char* title = "POWER CHARGE ACTIVE";
            const int tw = MeasureText(title, 13);
            DrawText(title, static_cast<int>(sw * 0.5f - static_cast<float>(tw) * 0.5f),
                     static_cast<int>(by + 6.0f), 13, barCol);

            const float trackX = bx + 14.0f;
            const float trackY = by + 24.0f;
            const float trackW = boxW - 28.0f;
            const float trackH = 12.0f;
            DrawRectangleRec(Rectangle{trackX, trackY, trackW, trackH}, Color{16, 22, 30, 235});
            DrawRectangleLinesEx(Rectangle{trackX, trackY, trackW, trackH}, 1.0f,
                                 Fade(barCol, 0.65f));
            const float frac = std::clamp(powerCharge_.chargeFrac, 0.0f, 1.0f);
            const float fillW = (trackW - 2.0f) * frac;
            if (fillW > 0.5f) {
                DrawRectangleRec(Rectangle{trackX + 1.0f, trackY + 1.0f, fillW, trackH - 2.0f},
                                 barCol);
            }
            const int pct = static_cast<int>(frac * 100.0f + 0.5f);
            const char* sub = TextFormat("%s  %d%%", kindTag, pct);
            const int subW = MeasureText(sub, 10);
            DrawText(sub, static_cast<int>(sw * 0.5f - static_cast<float>(subW) * 0.5f),
                     static_cast<int>(trackY + 1.0f), 10, Color{245, 250, 255, 245});
        }

        // Active 60s Power Charge badges pinned neatly along the bottom center.
        struct BuffChip {
            const char* name;
            int tier;
            float rem;
            Color reactorCol;
        };
        const BuffChip chips[3] = {
            {"LASERS",   powerCharge_.laserTier,   powerCharge_.laserRemaining,   Color{52, 245, 120, 255}},
            {"ROCKETS",  powerCharge_.rocketTier,  powerCharge_.rocketRemaining,  Color{255, 146, 36, 255}},
            {"MISSILES", powerCharge_.missileTier, powerCharge_.missileRemaining, Color{255, 58, 62, 255}},
        };
        int activeCount = 0;
        for (const BuffChip& ch : chips) {
            if (ch.tier > 0 && ch.rem > 0.0f) ++activeCount;
        }
        if (activeCount > 0) {
            const float chipW = 166.0f;
            const float chipH = 24.0f;
            const float gap = 10.0f;
            const float totalW =
                static_cast<float>(activeCount) * chipW + static_cast<float>(activeCount - 1) * gap;
            float cx = sw * 0.5f - totalW * 0.5f;
            const float cy = sh - 34.0f;
            for (const BuffChip& ch : chips) {
                if (ch.tier <= 0 || ch.rem <= 0.0f) continue;
                const Color glowCol = (ch.tier >= 2) ? Color{196, 86, 255, 255}
                                                     : Color{255, 148, 40, 255};
                const Rectangle r{cx, cy, chipW, chipH};
                DrawRectangleRec(r, Color{12, 14, 22, 220});
                DrawRectangleLinesEx(r, 1.5f, glowCol);
                DrawRectangleRec(Rectangle{cx + 3.0f, cy + 4.0f, 4.0f, chipH - 8.0f}, ch.reactorCol);
                const int pctBonus = ch.tier * 30;
                const char* txt = TextFormat("%s +%d%%  %ds", ch.name, pctBonus,
                                             static_cast<int>(std::ceil(ch.rem)));
                DrawText(txt, static_cast<int>(cx + 12.0f), static_cast<int>(cy + 6.0f),
                         11, glowCol);
                cx += chipW + gap;
            }
        }
    }

    if (!pointerLocked_ && !gameOver_) {
        const char* text = "CLICK TO PLAY";
        const int fontSize = 15;
        const int textWidth = MeasureText(text, fontSize);
        const float w = static_cast<float>(textWidth + 44);
        const float h = 41.0f;
        const float x = static_cast<float>(GetScreenWidth()) * 0.5f - w * 0.5f;
        const float y = static_cast<float>(GetScreenHeight()) * 0.6f - h * 0.5f;
        const Rectangle box{x, y, w, h};
        DrawRectangleRec(box, kHintBg);
        DrawRectangleLinesEx(box, 1.0f, kHintBorder);
        DrawText(text, static_cast<int>(x + (w - textWidth) * 0.5f),
                 static_cast<int>(y + (h - fontSize) * 0.5f), fontSize, kLabelText);
    }

    if (gameOver_) {
        const int fontSize = 36;
        const int textWidth = MeasureText(winnerText_, fontSize);
        const char* penaltyText =
            allowRespawn_ ? "Lose 20% level XP & inventory  |  Respawn at Basement Factory" : "";
        const int penaltyFontSize = 15;
        const int penaltyWidth = allowRespawn_ ? MeasureText(penaltyText, penaltyFontSize) : 0;
        const int btnFontSize = 18;
        const float btnW = 176.0f;
        const float btnH = 44.0f;
        const float gap = 14.0f;
        const float totalW = btnW * 2.0f + gap;
        const float contentW = std::max(static_cast<float>(textWidth + 96),
                                        static_cast<float>(penaltyWidth + 48));
        const float w = std::max(contentW, totalW + 40.0f);
        const float h = allowRespawn_ ? 204.0f : 178.0f;
        const float x = static_cast<float>(GetScreenWidth()) * 0.5f - w * 0.5f;
        const float y = static_cast<float>(GetScreenHeight()) * 0.5f - h * 0.5f;
        const Rectangle box{x, y, w, h};
        DrawRectangleRec(box, kOverlayBg);
        DrawRectangleLinesEx(box, 2.0f, kOverlayBorder);
        DrawText(winnerText_, static_cast<int>(x + (w - textWidth) * 0.5f),
                 static_cast<int>(y + 24.0f), fontSize, kLabelText);
        if (allowRespawn_) {
            DrawText(penaltyText, static_cast<int>(x + (w - penaltyWidth) * 0.5f),
                     static_cast<int>(y + 72.0f), penaltyFontSize, Color{255, 184, 96, 240});
        }

        const float btnY = y + h - btnH - 18.0f;
        const Rectangle primaryRect{x + (w - totalW) * 0.5f, btnY, btnW, btnH};
        const Rectangle menuRect{primaryRect.x + btnW + gap, btnY, btnW, btnH};
        const Vector2 mouse = GetMousePosition();
        const bool primaryHot = CheckCollisionPointRec(mouse, primaryRect);
        const bool menuHot = CheckCollisionPointRec(mouse, menuRect);

        DrawRectangleRec(primaryRect,
                         allowRespawn_
                             ? (primaryHot ? Color{64, 182, 224, 235} : Color{44, 146, 188, 230})
                             : (primaryHot ? Color{80, 180, 80, 230} : Color{60, 160, 60, 230}));
        DrawRectangleLinesEx(primaryRect, 2.0f, kLabelText);
        DrawRectangleRec(menuRect, menuHot ? Color{70, 100, 150, 230}
                                            : Color{45, 65, 95, 230});
        DrawRectangleLinesEx(menuRect, 2.0f, kLabelText);

        const char* primaryText = allowRespawn_ ? "RESPAWN" : "RESTART";
        const char* menuText = "MAIN MENU";
        const int primaryW = MeasureText(primaryText, btnFontSize);
        const int menuW = MeasureText(menuText, btnFontSize);
        DrawText(primaryText,
                 static_cast<int>(primaryRect.x + (btnW - primaryW) * 0.5f),
                 static_cast<int>(btnY + (btnH - btnFontSize) * 0.5f), btnFontSize,
                 kLabelText);
        DrawText(menuText,
                 static_cast<int>(menuRect.x + (btnW - menuW) * 0.5f),
                 static_cast<int>(btnY + (btnH - btnFontSize) * 0.5f), btnFontSize,
                 kLabelText);

        if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
            if (primaryHot) {
                gameOverAction_ =
                    allowRespawn_ ? HudGameOverAction::Respawn : HudGameOverAction::Restart;
            } else if (menuHot) {
                gameOverAction_ = HudGameOverAction::MainMenu;
            }
        }
    }
}
