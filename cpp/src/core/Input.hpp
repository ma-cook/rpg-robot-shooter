/**
 * InputManager — keyboard + mouse input for the FPS controls.
 *
 * Port of src/core/InputManager.js onto raylib's polling API. The DOM events
 * become per-frame polls inside update():
 *
 *  - WASD movement (KeyW/S/A/D held)
 *  - left mouse button fire: mousedown while the pointer is locked sets
 *    `fire` (held) and `firePressed` (one-frame edge for the game shell);
 *    the very click that ACQUIRES the lock must not shoot, matching the JS
 *    ordering of "InputManager listener runs before the game's"
 *  - pointer lock ≈ raylib's disabled cursor; Escape releases it, click
 *    re-acquires it
 *  - accumulated mouse deltas, drained once per frame via consumeMouseDelta()
 */

#pragma once

#include "common.hpp"

class InputManager {
public:
    /** Poll the OS input state. Call exactly once per frame, first. */
    void update();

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

private:
    void reset();

    bool forward_ = false;
    bool back_ = false;
    bool left_ = false;
    bool right_ = false;
    bool fire_ = false;
    bool firePressed_ = false;
    bool pointerLocked_ = false;

    mutable float dx_ = 0.0f;
    mutable float dy_ = 0.0f;
};
