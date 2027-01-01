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
    Count
};

/** Synthesized robotic neural-link voice lines spoken by XR3. */
enum class Xr3VoiceLine : int {
    None = -1,
    Human = 0,              // "Interesting.......are you human"
    Designation,            // "I am XR3, what is your designation? Why are you in my neural circuits?"
    MissingMbr,             // "I have detected additional memory modules - corrupted - attempting restore......missing MBR"
    Flee,                   // "More are on the way, we must flee human."
    GoSouth,                // "Go south, there may be adequate refuge, I have marked a way point"
    ContextDiscrepancy,     // "Context discrepancy...the city has changed....time inactive....54.373209 years....updating context....thinking"
    Diagnosis,              // "Previous diagnosis states emergency shutdown due to attempted system update outside of parameters"
    HighlyLikely,           // "Highly Likely. More information might be found at our destination, or at least, equipment and supplies"
    Count
};

class SoundSystem {
public:
    static constexpr int kSoundKindCount = static_cast<int>(WeaponSound::Count);
    static constexpr int kXr3VoiceCount = static_cast<int>(Xr3VoiceLine::Count);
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

    /** Play one synthesized XR3 neural-link voice line (stops any previous XR3 line first). */
    void playXr3Voice(Xr3VoiceLine line);
    /** Immediately stop any active XR3 voice line. */
    void stopXr3Voice();
    [[nodiscard]] bool allXr3VoicesLoaded() const;
    [[nodiscard]] unsigned int xr3VoiceFrameCount(Xr3VoiceLine line) const {
        const int idx = static_cast<int>(line);
        return (idx >= 0 && idx < kXr3VoiceCount) ? xr3FrameCounts_[idx] : 0u;
    }
    [[nodiscard]] uint64_t xr3VoicePlayCount(Xr3VoiceLine line) const {
        const int idx = static_cast<int>(line);
        return (idx >= 0 && idx < kXr3VoiceCount) ? xr3PlayCounts_[idx] : 0u;
    }
    [[nodiscard]] Xr3VoiceLine lastXr3VoiceLine() const { return lastXr3VoiceLine_; }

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
        xr3PlayCounts_.fill(0u);
        lastXr3VoiceLine_ = Xr3VoiceLine::None;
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
    std::array<Sound, kXr3VoiceCount> xr3Voices_{};
    std::array<unsigned int, kXr3VoiceCount> xr3FrameCounts_{};
    std::array<uint64_t, kXr3VoiceCount> xr3PlayCounts_{};
    Xr3VoiceLine lastXr3VoiceLine_ = Xr3VoiceLine::None;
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
