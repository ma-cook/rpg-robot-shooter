#include "core/Input.hpp"

void InputManager::update(bool allowPointerLock) {
    firePressed_ = false;
    rocketPressed_ = false;
    interactPressed_ = false;
    inventoryToggled_ = false;
    worldMapToggled_ = false;
    loadoutToggled_ = false;

    // Window lost focus: clear every pressed key/button and pending mouse
    // movement (the JS original resets on the window blur event).
    if (!IsWindowFocused()) {
        reset();
        return;
    }

    // WASD movement + Shift arm raise.
    forward_ = IsKeyDown(KEY_W);
    back_ = IsKeyDown(KEY_S);
    left_ = IsKeyDown(KEY_A);
    right_ = IsKeyDown(KEY_D);
    raiseArms_ = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    jumpPressed_ = IsKeyPressed(KEY_SPACE);
    jumpHeld_ = IsKeyDown(KEY_SPACE);
    crouchHeld_ = IsKeyDown(KEY_C);
    dashPressed_ = IsKeyPressed(KEY_LEFT_CONTROL) || IsKeyPressed(KEY_RIGHT_CONTROL);
    interactPressed_ = IsKeyPressed(KEY_E);
    inventoryToggled_ = IsKeyPressed(KEY_I);
    worldMapToggled_ = IsKeyPressed(KEY_M);
    loadoutToggled_ = IsKeyPressed(KEY_U);

    // While an interactive 2D overlay owns the mouse, keep the cursor visible
    // and never re-acquire pointer lock on left-click.
    if (!allowPointerLock) {
        if (pointerLocked_) releasePointerLock();
        fire_ = false;
        return;
    }

    // Pointer lock ≈ disabled cursor. Click acquires it; Escape releases it
    // (the browser exits pointer lock on Escape too).
    if (!pointerLocked_) {
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            DisableCursor();
            pointerLocked_ = true;
        }
    } else {
        if (IsKeyPressed(KEY_ESCAPE)) {
            releasePointerLock();
        } else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            // Only treat as "fire" when already locked: the very click that
            // requests pointer lock (this branch was not taken) must not shoot.
            fire_ = true;
            firePressed_ = true;
        }
        if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
            fire_ = false;
        }
        // Right-click launches the shoulder rocket (edge-triggered; the
        // button is otherwise unused while the pointer is locked).
        rocketPressed_ = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    }

    // Accumulate mouse movement while the pointer is locked.
    if (pointerLocked_) {
        const Vector2 delta = GetMouseDelta();
        dx_ += delta.x;
        dy_ += delta.y;
    }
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
        pointerLocked_ = false;
        // Losing lock must not leave the trigger held down.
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
    raiseArms_ = false;
    jumpPressed_ = false;
    jumpHeld_ = false;
    crouchHeld_ = false;
    dashPressed_ = false;
    fire_ = false;
    firePressed_ = false;
    rocketPressed_ = false;
    interactPressed_ = false;
    inventoryToggled_ = false;
    worldMapToggled_ = false;
    loadoutToggled_ = false;
    dx_ = 0.0f;
    dy_ = 0.0f;
}
