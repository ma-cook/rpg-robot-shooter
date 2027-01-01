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
    EmissivePanel,    // armored industrial light-diffuser panel: louvers, mullions, LED cells, frosted glass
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

    /**
     * Begin generating procedural textures and decoding/resizing bundled CC0
     * JPGs across worker threads (pure CPU, no OpenGL calls). Safe to call
     * right after InitWindow() so textures are ready before a match starts.
     */
    static void startBackgroundPrewarm();
    /** Non-blocking check: true once CPU texture decode/synthesis is ready to upload. */
    [[nodiscard]] static bool isBackgroundPrewarmReady();
    /** Upload prewarmed textures into the process-wide GPU cache on the main GL thread. */
    static void finishBackgroundPrewarmUpload();
    /**
     * Release the process-wide cached GPU textures once before CloseWindow().
     */
    static void releaseProcessCache();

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
    /** Dual-region 1024x512 robot chassis atlas (left 512x512 = main brushed titanium armor,
     *  right 512x512 = decorative carbon-weave & ribbed anodized mech trim) + matching normal. */
    [[nodiscard]] const Texture2D& robotMetalTexture() const { return robotMetal_; }
    [[nodiscard]] const Texture2D& robotMetalNormalTexture() const {
        return robotMetalNormal_.id != 0 ? robotMetalNormal_ : flatNormal_;
    }
    [[nodiscard]] bool hasRobotMetalNormal() const { return robotMetalNormal_.id != 0; }
    /** Dedicated 512x512 milled gunmetal / diamond-knurled / fluted rail weapon texture + normal. */
    [[nodiscard]] const Texture2D& weaponMetalTexture() const { return weaponMetal_; }
    [[nodiscard]] const Texture2D& weaponMetalNormalTexture() const {
        return weaponMetalNormal_.id != 0 ? weaponMetalNormal_ : flatNormal_;
    }
    [[nodiscard]] bool hasWeaponMetalNormal() const { return weaponMetalNormal_.id != 0; }
    [[nodiscard]] const Texture2D& whiteTexture() const {
        return diffuse_[static_cast<int>(SurfaceKind::Default)];
    }

private:
    Texture2D diffuse_[kSurfaceKindCount]{};
    Texture2D normal_[kSurfaceKindCount]{};
    Texture2D robotMetal_{};
    Texture2D robotMetalNormal_{};
    Texture2D weaponMetal_{};
    Texture2D weaponMetalNormal_{};
    Texture2D flatNormal_{};
    bool ready_ = false;
};
