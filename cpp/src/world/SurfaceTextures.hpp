#pragma once

#include "common.hpp"

enum class SurfaceKind {
    Default = 0,
    Concrete,
    Metal,
    Brick,
    Asphalt,
    Sidewalk,
    Sand,
    FacadeTrim,
    IndustrialFloor,  // factory floor: saw-cut slabs, diamond tread plate, drain grates, oil stains
    IndustrialWall,   // factory wall: corrugated steel cladding, riveted lap seams, rust streaks
    Count,
};

constexpr int kSurfaceKindCount = static_cast<int>(SurfaceKind::Count);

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
    [[nodiscard]] const Texture2D& normalFor(SurfaceKind kind) const;
    [[nodiscard]] bool hasNormalMap(SurfaceKind kind) const;

    [[nodiscard]] const Texture2D& concreteTexture() const {
        return diffuse_[static_cast<int>(SurfaceKind::Concrete)];
    }
    [[nodiscard]] const Texture2D& pillarMetalTexture() const {
        return diffuse_[static_cast<int>(SurfaceKind::Metal)];
    }
    [[nodiscard]] const Texture2D& brickTexture() const {
        return diffuse_[static_cast<int>(SurfaceKind::Brick)];
    }
    [[nodiscard]] const Texture2D& asphaltTexture() const {
        return diffuse_[static_cast<int>(SurfaceKind::Asphalt)];
    }
    [[nodiscard]] const Texture2D& sidewalkTexture() const {
        return diffuse_[static_cast<int>(SurfaceKind::Sidewalk)];
    }
    [[nodiscard]] const Texture2D& sandTexture() const {
        return diffuse_[static_cast<int>(SurfaceKind::Sand)];
    }
    [[nodiscard]] const Texture2D& facadeTrimTexture() const {
        return diffuse_[static_cast<int>(SurfaceKind::FacadeTrim)];
    }
    [[nodiscard]] const Texture2D& robotMetalTexture() const { return robotMetal_; }
    [[nodiscard]] const Texture2D& robotMetalNormalTexture() const {
        return robotMetalNormal_.id != 0 ? robotMetalNormal_ : flatNormal_;
    }
    [[nodiscard]] bool hasRobotMetalNormal() const { return robotMetalNormal_.id != 0; }
    [[nodiscard]] const Texture2D& whiteTexture() const {
        return diffuse_[static_cast<int>(SurfaceKind::Default)];
    }

private:
    Texture2D diffuse_[kSurfaceKindCount]{};
    Texture2D normal_[kSurfaceKindCount]{};
    Texture2D robotMetal_{};
    Texture2D robotMetalNormal_{};
    Texture2D flatNormal_{};
    bool ready_ = false;
};
