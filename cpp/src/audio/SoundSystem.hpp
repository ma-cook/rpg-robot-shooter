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
 *   - footsteps.ogg                -> Footstep (full clip, all robot footsteps)
 *   - jumpjet.ogg                  -> Jumpjet (continuous while robot jumpjets active)
 *   - dash.ogg                     -> Dash (continuous while robot is dashing)
 *   - building_collapse.ogg        -> BuildingDestroyed (building / multi-floor collapse)
 *   - building_piece_destroyed.ogg -> BuildingPieceDestroyed (single piece destroyed)
 *   - enemy_power_source.wav       -> BreacherPowerSource (opening right breacher robot)
 *   - enemy_legacy_system.wav      -> BreacherLegacySystem (opening left breacher robot)
 *   - enemy_destroy_target.wav     -> BreacherDestroyTarget (opening right breacher robot)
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
    BasementAlarm,
    Jumpjet,
    Dash,
    BuildingDestroyed,
    BuildingPieceDestroyed,
    BreacherPowerSource,
    BreacherLegacySystem,
    BreacherDestroyTarget,
    Count
};

class SoundSystem {
public:
    static constexpr int kSoundKindCount = static_cast<int>(WeaponSound::Count);
    static constexpr int kVoicesPerSound = 12;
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
    /** Non-blocking check: true once CPU audio decoding is ready to upload to raudio. */
    [[nodiscard]] static bool isBackgroundPrewarmReady();
    /** Upload prewarmed audio banks into the process-wide raudio cache. */
    static void finishBackgroundPrewarmUpload();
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

    /** Immediately stop all active voices for `kind` (e.g. when basement alarm turns off). */
    void stopSound(WeaponSound kind);

    /**
     * Maintain a continuous thruster sound (Jumpjet or Dash) for a specific robot
     * (`ownerKey`) for the exact duration `active` is true: starts immediately on
     * activation, updates live 3D volume/pan and loops seamlessly if the thruster
     * stays active longer than the clip, and stops immediately when `active` turns false.
     */
    void updateThrusterSound(WeaponSound kind, uintptr_t ownerKey, bool active,
                             const Vector3& sourcePos, bool isPlayer = false,
                             float pitchOverride = 1.0f);
    /** Immediately stop any active thruster voices owned by `ownerKey` (e.g. on death). */
    void stopThrustersForOwner(uintptr_t ownerKey);
    /** Immediately stop all active continuous thruster voices (e.g. on pause/game over). */
    void stopAllThrusters();
    [[nodiscard]] bool isThrusterSoundActive(WeaponSound kind, uintptr_t ownerKey) const;

    /**
     * Trigger a 3D spatialized robot footstep at `sourcePos`.
     * Nearby AI robots play clearly with stereo panning and class-scaled range/weight,
     * independent of the player's own footstep timing, while distant robots beyond
     * `maxRangeOverride` stay silent without consuming voices or throttling close steps.
     */
    void playFootstep(const Vector3& sourcePos, bool isPlayer = false,
                      float pitchOverride = 1.0f, float volumeScale = 1.0f,
                      float maxRangeOverride = 0.0f);

    /** Diagnostics / smoke-test inspection. */
    [[nodiscard]] bool isReady() const { return ready_; }
    [[nodiscard]] unsigned int frameCount(WeaponSound kind) const {
        const int idx = static_cast<int>(kind);
        return (idx >= 0 && idx < kSoundKindCount) ? frameCounts_[idx] : 0u;
    }
    /** Source frame count of footsteps.ogg (for verifying full uncropped clip). */
    [[nodiscard]] unsigned int footstepSourceFrames() const { return footstepSourceFrames_; }
    [[nodiscard]] uint64_t playCount(WeaponSound kind) const {
        const int idx = static_cast<int>(kind);
        return (idx >= 0 && idx < kSoundKindCount) ? playCounts_[idx] : 0u;
    }
    [[nodiscard]] uint64_t audibleFootstepCount() const { return audibleFootstepCount_; }
    [[nodiscard]] float lastFootstepVolume() const { return lastFootstepVolume_; }
    [[nodiscard]] float lastFootstepPan() const { return lastFootstepPan_; }
    void resetPlayCounts() {
        playCounts_.fill(0u);
        lastAiFootstepTime_ = -10.0;
        lastAiFootstepVol_ = 0.0f;
        audibleFootstepCount_ = 0u;
        lastFootstepVolume_ = 0.0f;
        lastFootstepPan_ = 0.5f;
    }

private:
    struct SoundBank {
        Sound base{};
        std::array<Sound, kVoicesPerSound> voices{};
        int nextVoice = 0;
        bool loaded = false;
    };

    struct ActiveThrusterVoice {
        bool inUse = false;
        WeaponSound kind = WeaponSound::Jumpjet;
        uintptr_t ownerKey = 0;
        int voiceIndex = -1;
    };

    std::array<SoundBank, kSoundKindCount> banks_{};
    std::array<unsigned int, kSoundKindCount> frameCounts_{};
    unsigned int footstepSourceFrames_ = 0u;
    std::array<uint64_t, kSoundKindCount> playCounts_{};
    std::array<double, kSoundKindCount> lastPlayTime_{};
    std::array<ActiveThrusterVoice, kVoicesPerSound * 2> activeThrusters_{};
    double lastAiFootstepTime_ = -10.0;
    float lastAiFootstepVol_ = 0.0f;
    uint64_t audibleFootstepCount_ = 0u;
    float lastFootstepVolume_ = 0.0f;
    float lastFootstepPan_ = 0.5f;

    Vector3 listenerPos_{};
    Vector3 listenerRight_{1.0f, 0.0f, 0.0f};
    bool ready_ = false;
    bool muted_ = false;
};
