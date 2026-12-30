/**
 * SoundSystem — weapon, impact, explosion, and destruction sound effects
 * powered by raylib raudio.
 *
 * Loads bundled .ogg clips from assets/sounds/:
 *   - handgun.ogg                  -> Handgun (small robot / player pistols)
 *   - rifle.ogg                    -> Rifle (medium/large/player rifles & rifle turrets)
 *   - rocket.ogg                   -> Rocket (player/medium/large shoulder rockets)
 *   - gatling                      -> Copy of handgun.ogg cropped to half length
 *   - artillery_cannon.ogg         -> ArtilleryCannon (Titan shoulder artillery fire)
 *   - rocket_explosion.ogg         -> RocketExplosion (rocket detonation)
 *   - artillery_shell_explosion.ogg-> ArtilleryExplosion (artillery shell detonation)
 *   - handgun_shield_hits.ogg      -> HandgunShieldHit (handgun & gatling shield hits)
 *   - rifle_shield_hits.ogg        -> RifleShieldHit (rifle & rifle-turret shield hits)
 *   - handgun_robot_hits.ogg       -> HandgunRobotHit (handgun & gatling unshielded hits)
 *   - rifle_robot_hits.ogg         -> RifleRobotHit (rifle & rifle-turret unshielded hits)
 *   - small_robot_destroyed.ogg    -> SmallRobotDestroyed
 *   - medium_robot_destroyed.ogg   -> MediumRobotDestroyed
 *   - Large_robot_destroyed.ogg    -> LargeRobotDestroyed
 *   - titan_robot_destroyed.ogg    -> TitanRobotDestroyed
 *   - footsteps.ogg                -> Footstep (last half of clip, all robot footsteps)
 *
 * Uses Sound aliases (LoadSoundAlias) for overlapping polyphony, 3D distance
 * attenuation + stereo panning relative to the camera listener, and rate
 * pacing for 100/s gatling fire and hits.
 */

#pragma once

#include <array>
#include <cstdint>

#include "common.hpp"

enum class WeaponSound : int {
    Handgun = 0,
    Rifle,
    Rocket,
    Gatling,
    ArtilleryCannon,
    RocketExplosion,
    ArtilleryExplosion,
    HandgunShieldHit,
    RifleShieldHit,
    HandgunRobotHit,
    RifleRobotHit,
    SmallRobotDestroyed,
    MediumRobotDestroyed,
    LargeRobotDestroyed,
    TitanRobotDestroyed,
    Footstep,
    Count
};

class SoundSystem {
public:
    static constexpr int kSoundKindCount = static_cast<int>(WeaponSound::Count);
    static constexpr int kVoicesPerSound = 8;
    /** Minimum interval between gatling audio triggers (keeps 100/s crisp, no clipping). */
    static constexpr double kGatlingMinInterval = 0.045;
    /** Minimum interval between rapid handgun/gatling impact triggers. */
    static constexpr double kRapidImpactMinInterval = 0.055;

    SoundSystem() = default;
    ~SoundSystem();

    SoundSystem(const SoundSystem&) = delete;
    SoundSystem& operator=(const SoundSystem&) = delete;

    /** Load all weapon sound effects (safe to call even if audio device unavailable). */
    void init();
    /** Stop active voices and detach from the shared sound bank cache. */
    void shutdown();

    /** Begin decoding .ogg sound files across worker threads (pure CPU). */
    static void startBackgroundPrewarm();
    /** Unload process-wide cached sound banks once before CloseAudioDevice(). */
    static void releaseProcessCache();

    /** Update 3D listener pose from the active camera each frame. */
    void setListener(const Camera3D& camera);

    /** Mute actual speaker output (used in automated smoke tests while keeping counters live). */
    void setMuted(bool muted) { muted_ = muted; }
    [[nodiscard]] bool isMuted() const { return muted_; }

    /**
     * Trigger a weapon sound effect at `sourcePos`.
     * Player-originated shots play at full centered volume; AI/turret shots
     * attenuate smoothly over 3D distance with stereo left/right panning.
     */
    void playWeapon(WeaponSound kind, const Vector3& sourcePos,
                    bool isPlayer = false, float pitchOverride = 0.0f);

    /** Diagnostics / smoke-test inspection. */
    [[nodiscard]] bool isReady() const { return ready_; }
    [[nodiscard]] unsigned int frameCount(WeaponSound kind) const {
        const int idx = static_cast<int>(kind);
        return (idx >= 0 && idx < kSoundKindCount) ? frameCounts_[idx] : 0u;
    }
    /** Uncropped source frame count of footsteps.ogg (for verifying last-half crop). */
    [[nodiscard]] unsigned int footstepSourceFrames() const { return footstepSourceFrames_; }
    [[nodiscard]] uint64_t playCount(WeaponSound kind) const {
        const int idx = static_cast<int>(kind);
        return (idx >= 0 && idx < kSoundKindCount) ? playCounts_[idx] : 0u;
    }
    void resetPlayCounts() { playCounts_.fill(0u); }

private:
    struct SoundBank {
        Sound base{};
        std::array<Sound, kVoicesPerSound> voices{};
        int nextVoice = 0;
        bool loaded = false;
    };

    std::array<SoundBank, kSoundKindCount> banks_{};
    std::array<unsigned int, kSoundKindCount> frameCounts_{};
    unsigned int footstepSourceFrames_ = 0u;
    std::array<uint64_t, kSoundKindCount> playCounts_{};
    std::array<double, kSoundKindCount> lastPlayTime_{};

    Vector3 listenerPos_{};
    Vector3 listenerRight_{1.0f, 0.0f, 0.0f};
    bool ready_ = false;
    bool muted_ = false;
};
