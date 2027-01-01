/**
 * InputManager — keyboard, mouse, and Xbox controller input for FPS & UI controls.
 *
 * Keyboard + Mouse:
 *  - WASD movement, Shift shoulder aim, Space jump + jumpjet, C crouch, Ctrl dash
 *  - LMB shoot lasers (while pointer-locked), RMB shoulder rocket
 *  - E interact, I inventory, M world map, U loadout/skills, V change view, F1 lights, ESC menu
 *
 * Xbox Controller (auto-detected via raylib / XInput):
 *  - Left Stick: move                 | Right Stick: look / aim
 *  - Right Trigger (RT): shoot lasers | Left Trigger (LT): shoot rockets
 *  - Right Bumper (RB): dash          | Left Bumper (LB): shoulder aim
 *  - Right Stick Click (R3): toggle crouch
 *  - A: jump                          | Left Stick Click (L3): jump jets (after jumping)
 *  - X: interact                      | Y: change view (1st / 3rd person)
 *  - Start: menu                      | Back (View): world map
 *  - D-Pad Up: inventory              | D-Pad Left: loadout / skills
 */

#pragma once

#include "common.hpp"

class InputManager {
public:
    /** Raw gamepad snapshot (populated from raylib or scripted in smoke tests). */
    struct GamepadSnapshot {
        bool connected = false;
        float leftX = 0.0f;
        float leftY = 0.0f;
        float rightX = 0.0f;
        float rightY = 0.0f;
        float leftTrigger = -1.0f;   // raylib axis: -1 resting .. +1 fully pulled
        float rightTrigger = -1.0f;  // raylib axis: -1 resting .. +1 fully pulled
        bool leftTriggerButton = false;
        bool rightTriggerButton = false;
        bool leftBumper = false;
        bool rightBumperPressed = false;
        bool rightBumperDown = false;
        bool aPressed = false;
        bool yPressed = false;
        bool xPressed = false;
        bool leftThumbPressed = false;
        bool leftThumbDown = false;
        bool rightThumbPressed = false;
        bool startPressed = false;
        bool backPressed = false;
        bool dpadUpPressed = false;
        bool dpadLeftPressed = false;
        bool dpadRightPressed = false;
    };

    /** First connected gamepad slot [0..3], or -1 if none is attached. */
    [[nodiscard]] static int activeGamepad();
    [[nodiscard]] static bool isAnyGamepadConnected() { return activeGamepad() >= 0; }

    /** Shared keyboard + Xbox controller UI navigation helpers. */
    [[nodiscard]] static bool uiMenuPressed();
    [[nodiscard]] static bool uiBackPressed();
    [[nodiscard]] static bool uiConfirmPressed();
    [[nodiscard]] static bool uiConfirmReleased();
    [[nodiscard]] static bool uiConfirmDown();
    [[nodiscard]] static bool uiSecondaryPressed();
    /** Gently move the OS cursor with the Left Stick while a 2D menu/overlay is open. */
    static void updateMenuGamepadCursor(float dt);

    /** Poll OS keyboard, mouse, and Xbox controller state. Call once per frame, first.
     *  Pass `allowPointerLock = false` while an interactive 2D UI overlay
     *  (Mech Loadout / Skills / Repair Bay / Inventory) owns the cursor. */
    void update(bool allowPointerLock = true, float dt = 0.0f);

    /** Apply a scripted GamepadSnapshot directly (used internally by update() and smoke tests). */
    void applyGamepadSnapshot(const GamepadSnapshot& snap, float dt,
                              bool allowPointerLock = true);

    /** Keep L3 jump-jet latch synced with grounded state (clears on touchdown). */
    void notifyGrounded(bool grounded);

    /** Drain the accumulated look movement (mouse + right thumbstick) since the previous call. */
    [[nodiscard]] Vector2 consumeMouseDelta() const;

    /** Exit pointer lock (e.g. when the game ends). No-op if not locked. */
    void releasePointerLock();

    /** Held-state & edge accessors. */
    [[nodiscard]] bool isPointerLocked() const { return pointerLocked_; }
    [[nodiscard]] bool isGamepadConnected() const { return gamepadConnected_; }
    [[nodiscard]] bool fireHeld() const { return fire_; }
    /** One-frame edge: locked left-click or RT pull happened this frame. */
    [[nodiscard]] bool firePressed() const { return firePressed_; }
    [[nodiscard]] bool forward() const { return forward_; }
    [[nodiscard]] bool back() const { return back_; }
    [[nodiscard]] bool left() const { return left_; }
    [[nodiscard]] bool right() const { return right_; }
    /** Combined analog/digital horizontal move axis in [-1..+1] (+1 = right). */
    [[nodiscard]] float moveX() const { return moveX_; }
    /** Combined analog/digital forward move axis in [-1..+1] (+1 = forward). */
    [[nodiscard]] float moveZ() const { return moveZ_; }
    /** Shift or LB held: raise the arms from hip-fire to shoulder aim. */
    [[nodiscard]] bool raiseArms() const { return raiseArms_; }
    /** One-frame edge: Space or Xbox A was pressed this frame (jump from ground). */
    [[nodiscard]] bool jumpPressed() const { return jumpPressed_; }
    /** Space held (legacy alias for jumpjetHeld()). */
    [[nodiscard]] bool jumpHeld() const { return jumpHeld_; }
    /** One-frame edge: Space or Xbox L3 was pressed this frame (activate jump jets in air). */
    [[nodiscard]] bool jumpjetPressed() const { return jumpjetPressed_; }
    /** Space held or Xbox L3 held/latched while airborne: sustain active jump jets. */
    [[nodiscard]] bool jumpjetHeld() const { return jumpjetHeld_; }
    /** C held or Xbox R3 toggled on: crouched stance. */
    [[nodiscard]] bool crouchHeld() const { return crouchHeld_; }
    /** One-frame edge: Ctrl or Xbox RB was pressed this frame (dash trigger). */
    [[nodiscard]] bool dashPressed() const { return dashPressed_; }
    /** Held state: Ctrl or Xbox RB is currently held down (sustains hold-to-dash). */
    [[nodiscard]] bool dashHeld() const { return dashHeld_; }
    /** One-frame edge: right-click or Xbox LT pulled (rocket trigger). */
    [[nodiscard]] bool rocketPressed() const { return rocketPressed_; }
    /** One-frame edge: middle-mouse click or Xbox D-Pad Right (homing missile trigger). */
    [[nodiscard]] bool missilePressed() const { return missilePressed_; }
    /** One-frame edge: E or Xbox X was pressed this frame (interact/examine/repair). */
    [[nodiscard]] bool interactPressed() const { return interactPressed_; }
    /** One-frame edge: I or Xbox D-Pad Up was pressed this frame (toggle inventory). */
    [[nodiscard]] bool inventoryToggled() const { return inventoryToggled_; }
    /** One-frame edge: M or Xbox Back was pressed this frame (toggle world map). */
    [[nodiscard]] bool worldMapToggled() const { return worldMapToggled_; }
    /** One-frame edge: U or Xbox D-Pad Left was pressed this frame (toggle loadout). */
    [[nodiscard]] bool loadoutToggled() const { return loadoutToggled_; }
    /** One-frame edge: V or Xbox Y was pressed this frame (change 1st/3rd view). */
    [[nodiscard]] bool viewToggled() const { return viewToggled_; }
    /** One-frame edge: F1 was pressed this frame (toggle player robot lights on/off). */
    [[nodiscard]] bool lightsToggled() const { return lightsToggled_; }
    /** One-frame edge: ESC or Xbox Start was pressed this frame (menu). */
    [[nodiscard]] bool menuPressed() const { return menuPressed_; }

    /** Smoke-test hook for scripted jump input (sets both jump and jumpjet for keyboard parity). */
    void setJumpState(bool pressed, bool held) {
        jumpPressed_ = pressed;
        jumpHeld_ = held;
        jumpjetPressed_ = pressed;
        jumpjetHeld_ = held;
    }

    /** Smoke-test hook for scripted crouch input. */
    void setCrouchState(bool held) {
        crouchToggled_ = false;
        crouchHeld_ = held;
    }

    /** Smoke-test hook for scripted dash (Ctrl / RB) input (edge + hold). */
    void setDashState(bool pressed, bool held) {
        dashPressed_ = pressed;
        dashHeld_ = held;
    }
    void setDashState(bool pressed) {
        dashPressed_ = pressed;
        dashHeld_ = pressed;
    }

    /** Smoke-test hook for scripted rocket (RMB / LT) input. */
    void setRocketState(bool pressed) { rocketPressed_ = pressed; }

    /** Smoke-test hook for scripted missile (MMB / D-Pad Right) input. */
    void setMissileState(bool pressed) { missilePressed_ = pressed; }

    /** Smoke-test hook for scripted WASD input. */
    void setMoveState(bool forward, bool back, bool left, bool right) {
        forward_ = forward;
        back_ = back;
        left_ = left;
        right_ = right;
        moveX_ = (right ? 1.0f : 0.0f) - (left ? 1.0f : 0.0f);
        moveZ_ = (forward ? 1.0f : 0.0f) - (back ? 1.0f : 0.0f);
    }

    /** Smoke-test hook for scripted aim (Shift / LB held = shoulder-aim stance). */
    void setAimState(bool held) { raiseArms_ = held; }

    /** Smoke-test hook for scripted E / X (interact) press. */
    void setInteractState(bool pressed) { interactPressed_ = pressed; }

    /** Smoke-test hook for scripted I / D-Pad Up (inventory toggle) press. */
    void setInventoryToggleState(bool pressed) { inventoryToggled_ = pressed; }

    /** Smoke-test hook for scripted M / Back (world map toggle) press. */
    void setWorldMapToggleState(bool pressed) { worldMapToggled_ = pressed; }

    /** Smoke-test hook for scripted U / D-Pad Left (loadout toggle) press. */
    void setLoadoutToggleState(bool pressed) { loadoutToggled_ = pressed; }

    /** Smoke-test hook for scripted V / Y (view toggle) press. */
    void setViewToggleState(bool pressed) { viewToggled_ = pressed; }

    /** Smoke-test hook for scripted F1 (player robot lights toggle) press. */
    void setLightsToggleState(bool pressed) { lightsToggled_ = pressed; }

private:
    void reset();

    bool forward_ = false;
    bool back_ = false;
    bool left_ = false;
    bool right_ = false;
    float moveX_ = 0.0f;
    float moveZ_ = 0.0f;
    bool raiseArms_ = false;
    bool jumpPressed_ = false;
    bool jumpHeld_ = false;
    bool jumpjetPressed_ = false;
    bool jumpjetHeld_ = false;
    bool crouchHeld_ = false;
    bool crouchToggled_ = false;
    bool dashPressed_ = false;
    bool dashHeld_ = false;
    bool mouseFire_ = false;
    bool suppressFireUntilRelease_ = false;
    bool fire_ = false;
    bool firePressed_ = false;
    bool rocketPressed_ = false;
    bool missilePressed_ = false;
    bool interactPressed_ = false;
    bool inventoryToggled_ = false;
    bool worldMapToggled_ = false;
    bool loadoutToggled_ = false;
    bool viewToggled_ = false;
    bool lightsToggled_ = false;
    bool menuPressed_ = false;
    bool pointerLocked_ = false;
    bool gamepadConnected_ = false;

    // Trigger & L3 jumpjet state across frames.
    bool prevRtDown_ = false;
    bool prevLtDown_ = false;
    bool l3WasDown_ = false;
    bool l3JetLatched_ = false;
    float l3HoldTime_ = 0.0f;
    bool groundedLast_ = true;

    mutable float dx_ = 0.0f;
    mutable float dy_ = 0.0f;
};
