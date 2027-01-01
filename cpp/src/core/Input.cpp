#include "core/Input.hpp"

#include <algorithm>
#include <cmath>

namespace {
constexpr float kMoveDeadzone = 0.18f;
constexpr float kLookDeadzone = 0.16f;
constexpr float kTriggerThreshold = 0.30f;
// Convert right-stick deflection to equivalent mouse-delta pixels so CameraController's
// kLookSensitivity (0.0022 rad/px) produces ~2.65 rad/s max yaw and ~2.05 rad/s max pitch.
constexpr float kStickYawPixelsPerSec = 1200.0f;
constexpr float kStickPitchPixelsPerSec = 930.0f;
constexpr float kMenuCursorSpeedPx = 780.0f;
constexpr float kL3QuickClickMaxSec = 0.24f;

Vector2 applyRadialDeadzone(float x, float y, float deadzone) {
    const float mag = std::sqrt(x * x + y * y);
    if (mag <= deadzone) return Vector2{0.0f, 0.0f};
    const float rescaled = std::min(1.0f, (mag - deadzone) / (1.0f - deadzone));
    return Vector2{(x / mag) * rescaled, (y / mag) * rescaled};
}
}  // namespace

int InputManager::activeGamepad() {
    for (int i = 0; i < 4; ++i) {
        if (IsGamepadAvailable(i)) return i;
    }
    return -1;
}

bool InputManager::uiMenuPressed() {
    if (IsKeyPressed(KEY_ESCAPE)) return true;
    const int pad = activeGamepad();
    return pad >= 0 && IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_MIDDLE_RIGHT);
}

bool InputManager::uiBackPressed() {
    if (IsKeyPressed(KEY_ESCAPE)) return true;
    const int pad = activeGamepad();
    return pad >= 0 &&
           (IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT) ||
            IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_MIDDLE_RIGHT));
}

bool InputManager::uiConfirmPressed() {
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) return true;
    const int pad = activeGamepad();
    return pad >= 0 && IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
}

bool InputManager::uiConfirmReleased() {
    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) return true;
    const int pad = activeGamepad();
    return pad >= 0 && IsGamepadButtonReleased(pad, GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
}

bool InputManager::uiConfirmDown() {
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return true;
    const int pad = activeGamepad();
    return pad >= 0 && IsGamepadButtonDown(pad, GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
}

bool InputManager::uiSecondaryPressed() {
    if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) return true;
    const int pad = activeGamepad();
    return pad >= 0 && IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
}

void InputManager::updateMenuGamepadCursor(float dt) {
    const int pad = activeGamepad();
    if (pad < 0 || dt <= 0.0f) return;
    const Vector2 stick = applyRadialDeadzone(
        GetGamepadAxisMovement(pad, GAMEPAD_AXIS_LEFT_X),
        GetGamepadAxisMovement(pad, GAMEPAD_AXIS_LEFT_Y),
        kMoveDeadzone);
    if (stick.x == 0.0f && stick.y == 0.0f) return;

    const Vector2 cur = GetMousePosition();
    const float maxX = static_cast<float>(std::max(1, GetScreenWidth() - 1));
    const float maxY = static_cast<float>(std::max(1, GetScreenHeight() - 1));
    const float nx = std::clamp(cur.x + stick.x * kMenuCursorSpeedPx * dt, 0.0f, maxX);
    const float ny = std::clamp(cur.y + stick.y * kMenuCursorSpeedPx * dt, 0.0f, maxY);
    SetMousePosition(static_cast<int>(std::lround(nx)), static_cast<int>(std::lround(ny)));
}

void InputManager::notifyGrounded(bool grounded) {
    if (grounded) {
        l3JetLatched_ = false;
    }
    groundedLast_ = grounded;
}

void InputManager::applyGamepadSnapshot(const GamepadSnapshot& snap, float dt,
                                        bool allowPointerLock) {
    gamepadConnected_ = snap.connected;
    if (!snap.connected) {
        prevRtDown_ = false;
        prevLtDown_ = false;
        l3WasDown_ = false;
        l3JetLatched_ = false;
        l3HoldTime_ = 0.0f;
        return;
    }

    const float stepDt = dt > 0.0f ? std::min(dt, 0.05f) : (1.0f / 60.0f);

    // 1. UI / System buttons (always active even while overlays are open).
    if (snap.startPressed) menuPressed_ = true;
    if (snap.backPressed) worldMapToggled_ = true;
    if (snap.dpadUpPressed) inventoryToggled_ = true;
    if (snap.dpadLeftPressed) loadoutToggled_ = true;

    // While an interactive 2D overlay owns input, don't fire weapons or move the robot.
    if (!allowPointerLock) {
        prevRtDown_ = snap.rightTrigger > kTriggerThreshold || snap.rightTriggerButton;
        prevLtDown_ = snap.leftTrigger > kTriggerThreshold || snap.leftTriggerButton;
        return;
    }

    // 2. Left Thumbstick -> analog movement (blended cleanly with WASD).
    const Vector2 moveStick = applyRadialDeadzone(snap.leftX, snap.leftY, kMoveDeadzone);
    if (moveStick.x != 0.0f || moveStick.y != 0.0f) {
        // Raylib LEFT_Y is negative when pushed up (forward).
        moveX_ = std::clamp(moveX_ + moveStick.x, -1.0f, 1.0f);
        moveZ_ = std::clamp(moveZ_ - moveStick.y, -1.0f, 1.0f);
        if (moveStick.y < -0.15f) forward_ = true;
        if (moveStick.y > 0.15f) back_ = true;
        if (moveStick.x < -0.15f) left_ = true;
        if (moveStick.x > 0.15f) right_ = true;
    }

    // 3. Right Thumbstick -> smooth camera look (nonlinear curve for fine aiming).
    const Vector2 lookStick = applyRadialDeadzone(snap.rightX, snap.rightY, kLookDeadzone);
    if (lookStick.x != 0.0f || lookStick.y != 0.0f) {
        const float mag = std::sqrt(lookStick.x * lookStick.x + lookStick.y * lookStick.y);
        const float curve = 0.35f + 0.65f * mag;
        dx_ += lookStick.x * curve * kStickYawPixelsPerSec * stepDt;
        dy_ += lookStick.y * curve * kStickPitchPixelsPerSec * stepDt;
    }

    // 4. Triggers: RT shoots laser weapons, LT shoots rockets.
    const bool rtDown = (snap.rightTrigger > kTriggerThreshold) || snap.rightTriggerButton;
    const bool ltDown = (snap.leftTrigger > kTriggerThreshold) || snap.leftTriggerButton;
    if (rtDown) {
        fire_ = true;
        if (!prevRtDown_) firePressed_ = true;
    }
    if (ltDown && !prevLtDown_) {
        rocketPressed_ = true;
    }
    prevRtDown_ = rtDown;
    prevLtDown_ = ltDown;

    // 5. Bumpers: RB dashes (hold to control dash length), LB raises arms to shoulder aim.
    if (snap.rightBumperPressed) dashPressed_ = true;
    if (snap.rightBumperDown || snap.rightBumperPressed) dashHeld_ = true;
    if (snap.leftBumper) raiseArms_ = true;

    // 6. Right Thumbstick Click (R3): toggle crouch.
    if (snap.rightThumbPressed) {
        crouchToggled_ = !crouchToggled_;
    }
    if (crouchToggled_) crouchHeld_ = true;

    // 7. A Button: jump from ground.
    if (snap.aPressed) {
        jumpPressed_ = true;
    }

    // 8. Left Thumbstick Click (L3): activate jump jets after jumping.
    //    Supports BOTH quick-click toggle while airborne AND click-and-hold flight!
    if (snap.leftThumbPressed) {
        jumpjetPressed_ = true;
        if (!groundedLast_) {
            if (l3JetLatched_) {
                // Second click while latched cuts the jump jets cleanly.
                l3JetLatched_ = false;
                l3HoldTime_ = kL3QuickClickMaxSec + 0.1f;
            } else {
                l3HoldTime_ = 0.0f;
            }
        }
    }
    if (snap.leftThumbDown) {
        if (!groundedLast_) {
            l3HoldTime_ += stepDt;
            jumpjetHeld_ = true;
        }
    } else if (l3WasDown_) {
        // Released L3: a quick click while airborne latches jets on until landing/fuel/re-click.
        if (!groundedLast_ && l3HoldTime_ < kL3QuickClickMaxSec) {
            l3JetLatched_ = true;
        }
        l3HoldTime_ = 0.0f;
    }
    l3WasDown_ = snap.leftThumbDown;
    if (l3JetLatched_ && !groundedLast_) {
        jumpjetHeld_ = true;
    }

    // 9. Face buttons: X interacts, Y changes view (1st / 3rd person); D-Pad Right fires missiles.
    if (snap.xPressed) interactPressed_ = true;
    if (snap.yPressed) viewToggled_ = true;
    if (snap.dpadRightPressed) missilePressed_ = true;
}

void InputManager::update(bool allowPointerLock, float dt) {
    firePressed_ = false;
    rocketPressed_ = false;
    missilePressed_ = false;
    interactPressed_ = false;
    inventoryToggled_ = false;
    worldMapToggled_ = false;
    loadoutToggled_ = false;
    viewToggled_ = false;
    lightsToggled_ = false;
    menuPressed_ = false;

    // Window lost focus: release pointer lock cleanly so cursor state stays in sync
    // with the OS and clear transient button states until focus returns.
    if (!IsWindowFocused()) {
        if (pointerLocked_) {
            EnableCursor();
            pointerLocked_ = false;
        }
        reset();
        return;
    }

    // Keyboard controls (WASD, Shift aim, Space jump/jets, C crouch, Ctrl dash,
    // E interact, I inventory, M map, U loadout, V view, ESC menu).
    forward_ = IsKeyDown(KEY_W);
    back_ = IsKeyDown(KEY_S);
    left_ = IsKeyDown(KEY_A);
    right_ = IsKeyDown(KEY_D);
    moveX_ = (right_ ? 1.0f : 0.0f) - (left_ ? 1.0f : 0.0f);
    moveZ_ = (forward_ ? 1.0f : 0.0f) - (back_ ? 1.0f : 0.0f);
    raiseArms_ = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    jumpPressed_ = IsKeyPressed(KEY_SPACE);
    jumpHeld_ = IsKeyDown(KEY_SPACE);
    jumpjetPressed_ = jumpPressed_;
    jumpjetHeld_ = jumpHeld_;
    crouchHeld_ = IsKeyDown(KEY_C) || crouchToggled_;
    dashPressed_ = IsKeyPressed(KEY_LEFT_CONTROL) || IsKeyPressed(KEY_RIGHT_CONTROL);
    dashHeld_ = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    interactPressed_ = IsKeyPressed(KEY_E);
    inventoryToggled_ = IsKeyPressed(KEY_I);
    worldMapToggled_ = IsKeyPressed(KEY_M);
    loadoutToggled_ = IsKeyPressed(KEY_U);
    viewToggled_ = IsKeyPressed(KEY_V);
    lightsToggled_ = IsKeyPressed(KEY_F1);
    menuPressed_ = IsKeyPressed(KEY_ESCAPE);

    // Mouse pointer lock & fire/rocket buttons:
    // Automatically keep mouse look active during gameplay (no "Click to Play"
    // required) and unlock/center the cursor only while a menu owns the mouse.
    bool justLockedThisFrame = false;
    if (!allowPointerLock) {
        if (pointerLocked_) releasePointerLock();
        mouseFire_ = false;
        suppressFireUntilRelease_ = false;
    } else {
        if (!pointerLocked_ || !IsCursorHidden()) {
            DisableCursor();
            pointerLocked_ = true;
            justLockedThisFrame = true;
            // Discard raw cursor-warp delta on lock transition and wait for any
            // button held from clicking a menu item to be released before firing.
            (void)GetMouseDelta();
            dx_ = 0.0f;
            dy_ = 0.0f;
            mouseFire_ = false;
            suppressFireUntilRelease_ = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
        } else {
            if (suppressFireUntilRelease_) {
                if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                    suppressFireUntilRelease_ = false;
                }
                mouseFire_ = false;
            } else {
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    mouseFire_ = true;
                    firePressed_ = true;
                }
                if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) ||
                    !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                    mouseFire_ = false;
                }
            }
            rocketPressed_ = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
            missilePressed_ = IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE);
        }
    }

    fire_ = mouseFire_;

    if (pointerLocked_ && allowPointerLock && !justLockedThisFrame) {
        const Vector2 delta = GetMouseDelta();
        dx_ += delta.x;
        dy_ += delta.y;
    }

    // Poll Xbox controller (first available gamepad slot 0..3).
    GamepadSnapshot snap{};
    const int pad = activeGamepad();
    if (pad >= 0) {
        snap.connected = true;
        snap.leftX = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_LEFT_X);
        snap.leftY = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_LEFT_Y);
        snap.rightX = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_RIGHT_X);
        snap.rightY = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_RIGHT_Y);
        snap.leftTrigger = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_LEFT_TRIGGER);
        snap.rightTrigger = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_RIGHT_TRIGGER);
        snap.leftTriggerButton = IsGamepadButtonDown(pad, GAMEPAD_BUTTON_LEFT_TRIGGER_2);
        snap.rightTriggerButton = IsGamepadButtonDown(pad, GAMEPAD_BUTTON_RIGHT_TRIGGER_2);
        snap.leftBumper = IsGamepadButtonDown(pad, GAMEPAD_BUTTON_LEFT_TRIGGER_1);
        snap.rightBumperPressed = IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_RIGHT_TRIGGER_1);
        snap.rightBumperDown = IsGamepadButtonDown(pad, GAMEPAD_BUTTON_RIGHT_TRIGGER_1);
        snap.aPressed = IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
        snap.yPressed = IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_RIGHT_FACE_UP);
        snap.xPressed = IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
        snap.leftThumbPressed = IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_LEFT_THUMB);
        snap.leftThumbDown = IsGamepadButtonDown(pad, GAMEPAD_BUTTON_LEFT_THUMB);
        snap.rightThumbPressed = IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_RIGHT_THUMB);
        snap.startPressed = IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_MIDDLE_RIGHT);
        snap.backPressed = IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_MIDDLE_LEFT);
        snap.dpadUpPressed = IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_LEFT_FACE_UP);
        snap.dpadLeftPressed = IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_LEFT_FACE_LEFT);
        snap.dpadRightPressed = IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_LEFT_FACE_RIGHT);
    }
    applyGamepadSnapshot(snap, dt > 0.0f ? dt : GetFrameTime(), allowPointerLock);
}

Vector2 InputManager::consumeMouseDelta() const {
    const Vector2 delta{dx_, dy_};
    dx_ = 0.0f;
    dy_ = 0.0f;
    return delta;
}

void InputManager::releasePointerLock() {
    if (pointerLocked_) {
        EnableCursor();
        // Center cursor safely inside the game window so switching from raw
        // locked mouse-look to a UI menu never warps the OS cursor off-window
        // (which could cause accidental focus loss on right-click / menu clicks).
        const int sw = GetScreenWidth();
        const int sh = GetScreenHeight();
        if (sw > 0 && sh > 0) {
            SetMousePosition(sw / 2, sh / 2);
        }
        pointerLocked_ = false;
        mouseFire_ = false;
        suppressFireUntilRelease_ = false;
        fire_ = false;
        dx_ = 0.0f;
        dy_ = 0.0f;
    }
}

void InputManager::reset() {
    forward_ = false;
    back_ = false;
    left_ = false;
    right_ = false;
    moveX_ = 0.0f;
    moveZ_ = 0.0f;
    raiseArms_ = false;
    jumpPressed_ = false;
    jumpHeld_ = false;
    jumpjetPressed_ = false;
    jumpjetHeld_ = false;
    crouchHeld_ = false;
    crouchToggled_ = false;
    dashPressed_ = false;
    dashHeld_ = false;
    mouseFire_ = false;
    fire_ = false;
    firePressed_ = false;
    rocketPressed_ = false;
    missilePressed_ = false;
    interactPressed_ = false;
    inventoryToggled_ = false;
    worldMapToggled_ = false;
    loadoutToggled_ = false;
    viewToggled_ = false;
    lightsToggled_ = false;
    menuPressed_ = false;
    prevRtDown_ = false;
    prevLtDown_ = false;
    l3WasDown_ = false;
    l3JetLatched_ = false;
    l3HoldTime_ = 0.0f;
    dx_ = 0.0f;
    dy_ = 0.0f;
}
