#pragma once

#include "common.hpp"

enum class SurfaceKind {
    Default,
    Concrete,
    Metal,
};

class SurfaceTextures {
public:
    SurfaceTextures() = default;
    ~SurfaceTextures();

    SurfaceTextures(const SurfaceTextures&) = delete;
    SurfaceTextures& operator=(const SurfaceTextures&) = delete;

    void init();
    void shutdown();

    [[nodiscard]] bool isReady() const { return ready_; }

    [[nodiscard]] const Texture2D& textureFor(SurfaceKind kind) const;
    [[nodiscard]] const Texture2D& concreteTexture() const { return concrete_; }
    [[nodiscard]] const Texture2D& pillarMetalTexture() const { return pillarMetal_; }
    [[nodiscard]] const Texture2D& robotMetalTexture() const { return robotMetal_; }
    [[nodiscard]] const Texture2D& whiteTexture() const { return white_; }

private:
    Texture2D concrete_{};
    Texture2D pillarMetal_{};
    Texture2D robotMetal_{};
    Texture2D white_{};
    bool ready_ = false;
};
