/**
 * StartupLoadingScreen — futuristic holographic loading spinner shown on launch
 * while background PBR surface textures and audio banks decode and upload to
 * the GPU / audio device before transitioning cleanly into the Main Menu.
 */

#pragma once

#include "common.hpp"

class StartupLoadingScreen {
public:
    /** Reset state and begin polling background asset prewarm. */
    void start();

    /**
     * Advance spinner animation and step non-blocking asset loading/uploads.
     * @returns true once all startup assets are loaded and the fade-out finishes.
     */
    bool update(float dt);

    /** Render the futuristic loading spinner overlay (call inside BeginDrawing/EndDrawing). */
    void draw() const;

    /** Smooth normalized progress in [0, 1]. */
    [[nodiscard]] float progress() const { return displayedProgress_; }
    [[nodiscard]] bool isDone() const { return done_; }

private:
    enum class Stage {
        WaitingBackground,
        UploadTextures,
        UploadAudio,
        Finishing,
    };

    Stage stage_ = Stage::WaitingBackground;
    float elapsed_ = 0.0f;
    float finishElapsed_ = 0.0f;
    float displayedProgress_ = 0.0f;
    int framesDrawn_ = 0;
    bool texturesUploaded_ = false;
    bool audioUploaded_ = false;
    bool done_ = false;
};
