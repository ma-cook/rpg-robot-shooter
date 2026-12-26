/**
 * InputManager — keyboard + mouse input for the FPS controls.
 *
 * Port of src/core/InputManager.js onto raylib's polling API. The DOM events
 * become per-frame polls inside update():
 *
 *  - WASD movement (KeyW/S/A/D held)
 *  - Shift raises the arms to shoulder aim (held)
 *  - Space jumps (edge) and sustains jumpjet thrust (held)
 *  - C holds the crouch stance (held)
 *  - Ctrl dashes (edge)
 *  - left mouse button fire: mousedown while the pointer is locked sets
 *    `fire` (held) and `firePressed` (one-frame edge); the game shell uses
 *    the held state for hold-to-fire with a cooldown; the very click that
 *    ACQUIRES the lock must not shoot, matching the JS ordering of
 *    "InputManager listener runs before the game's"
 *  - pointer lock ≈ raylib's disabled cursor; Escape releases it, click
 *    re-acquires it
 *  - accumulated mouse deltas, drained once per frame via consumeMouseDelta()
 */

#pragma once

#include "common.hpp"

class InputManager {
public:
    /** Poll the OS input state. Call exactly once per frame, first.
     *  Pass `allowPointerLock = false` while an interactive 2D UI overlay
     *  (Mech Loadout / Skills / Repair Bay) owns the mouse cursor so clicking
     *  buttons or dragging items never hides/re-locks the cursor. */
    void update(bool allowPointerLock = true);

    /** Drain the accumulated mouse movement since the previous call. */
    [[nodiscard]] Vector2 consumeMouseDelta() const;

    /** Exit pointer lock (e.g. when the game ends). No-op if not locked. */
    void releasePointerLock();

    /** Held-state accessors (JS: input.forward etc.). */
    [[nodiscard]] bool isPointerLocked() const { return pointerLocked_; }
    [[nodiscard]] bool fireHeld() const { return fire_; }
    /** One-frame edge: a locked left-click happened this frame. */
    [[nodiscard]] bool firePressed() const { return firePressed_; }
    [[nodiscard]] bool forward() const { return forward_; }
    [[nodiscard]] bool back() const { return back_; }
    [[nodiscard]] bool left() const { return left_; }
    [[nodiscard]] bool right() const { return right_; }
    /** Shift held: raise the arms from hip-fire to shoulder aim. */
    [[nodiscard]] bool raiseArms() const { return raiseArms_; }
    /** One-frame edge: Space was pressed this frame. */
    [[nodiscard]] bool jumpPressed() const { return jumpPressed_; }
    /** Space held: sustain an active jumpjet. */
    [[nodiscard]] bool jumpHeld() const { return jumpHeld_; }
    /** C held: hold the crouched stance. */
    [[nodiscard]] bool crouchHeld() const { return crouchHeld_; }
    /** One-frame edge: Ctrl was pressed this frame (dash trigger). */
    [[nodiscard]] bool dashPressed() const { return dashPressed_; }
    /** One-frame edge: right-click while pointer-locked (rocket trigger). */
    [[nodiscard]] bool rocketPressed() const { return rocketPressed_; }
    /** One-frame edge: E was pressed this frame (examine/salvage wreckage). */
    [[nodiscard]] bool interactPressed() const { return interactPressed_; }
    /** One-frame edge: I was pressed this frame (toggle inventory overlay). */
    [[nodiscard]] bool inventoryToggled() const { return inventoryToggled_; }
    /** One-frame edge: M was pressed this frame (toggle world map overlay). */
    [[nodiscard]] bool worldMapToggled() const { return worldMapToggled_; }
    /** One-frame edge: U was pressed this frame (toggle mech loadout overlay). */
    [[nodiscard]] bool loadoutToggled() const { return loadoutToggled_; }

    /** Smoke-test hook for scripted jump input. */
    void setJumpState(bool pressed, bool held) {
        jumpPressed_ = pressed;
        jumpHeld_ = held;
    }

    /** Smoke-test hook for scripted crouch input. */
    void setCrouchState(bool held) { crouchHeld_ = held; }

    /** Smoke-test hook for scripted dash (Ctrl) input. */
    void setDashState(bool pressed) { dashPressed_ = pressed; }

    /** Smoke-test hook for scripted right-click (rocket) input. */
    void setRocketState(bool pressed) { rocketPressed_ = pressed; }

    /** Smoke-test hook for scripted WASD input. */
    void setMoveState(bool forward, bool back, bool left, bool right) {
        forward_ = forward;
        back_ = back;
        left_ = left;
        right_ = right;
    }

    /** Smoke-test hook for scripted aim (Shift held = shoulder-aim stance). */
    void setAimState(bool held) { raiseArms_ = held; }

    /** Smoke-test hook for scripted E (examine/salvage) press. */
    void setInteractState(bool pressed) { interactPressed_ = pressed; }

    /** Smoke-test hook for scripted I (inventory overlay toggle) press. */
    void setInventoryToggleState(bool pressed) { inventoryToggled_ = pressed; }

    /** Smoke-test hook for scripted M (world map overlay toggle) press. */
    void setWorldMapToggleState(bool pressed) { worldMapToggled_ = pressed; }

    /** Smoke-test hook for scripted U (mech loadout overlay toggle) press. */
    void setLoadoutToggleState(bool pressed) { loadoutToggled_ = pressed; }

private:
    void reset();

    bool forward_ = false;
    bool back_ = false;
    bool left_ = false;
    bool right_ = false;
    bool raiseArms_ = false;
    bool jumpPressed_ = false;
    bool jumpHeld_ = false;
    bool crouchHeld_ = false;
    bool dashPressed_ = false;
    bool fire_ = false;
    bool firePressed_ = false;
    bool rocketPressed_ = false;
    bool interactPressed_ = false;
    bool inventoryToggled_ = false;
    bool worldMapToggled_ = false;
    bool loadoutToggled_ = false;
    bool pointerLocked_ = false;

    mutable float dx_ = 0.0f;
    mutable float dy_ = 0.0f;
};
