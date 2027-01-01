#include "audio/SoundSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <future>
#include <mutex>

namespace {

bool resolveSoundPath(const char* filename, char* outPath, size_t outSize) {
    static constexpr const char* kPrefixes[] = {
        "assets/sounds/",
        "../assets/sounds/",
        "cpp/assets/sounds/",
    };
    for (const char* prefix : kPrefixes) {
        std::snprintf(outPath, outSize, "%s%s", prefix, filename);
        std::error_code ec;
        if (std::filesystem::exists(outPath, ec)) return true;
    }
    return false;
}

/**
 * Apply a short smooth linear fade-out on the trailing 8% of a cropped Wave so
 * trimming handgun.ogg to half length produces zero audio click/pop at the end.
 */
void applyTailFadeOut(Wave& wave) {
    if (wave.data == nullptr || wave.frameCount == 0 || wave.channels == 0) return;
    const unsigned int fadeFrames =
        std::max(1u, std::min(wave.frameCount, wave.frameCount / 12u));
    const unsigned int startFrame = wave.frameCount - fadeFrames;
    const unsigned int ch = wave.channels;

    if (wave.sampleSize == 16) {
        auto* samples = static_cast<short*>(wave.data);
        for (unsigned int f = startFrame; f < wave.frameCount; ++f) {
            const float gain =
                1.0f - static_cast<float>(f - startFrame) / static_cast<float>(fadeFrames);
            for (unsigned int c = 0; c < ch; ++c) {
                const size_t idx = static_cast<size_t>(f) * ch + c;
                samples[idx] = static_cast<short>(std::lround(samples[idx] * gain));
            }
        }
    } else if (wave.sampleSize == 32) {
        auto* samples = static_cast<float*>(wave.data);
        for (unsigned int f = startFrame; f < wave.frameCount; ++f) {
            const float gain =
                1.0f - static_cast<float>(f - startFrame) / static_cast<float>(fadeFrames);
            for (unsigned int c = 0; c < ch; ++c) {
                const size_t idx = static_cast<size_t>(f) * ch + c;
                samples[idx] *= gain;
            }
        }
    } else if (wave.sampleSize == 8) {
        auto* samples = static_cast<unsigned char*>(wave.data);
        for (unsigned int f = startFrame; f < wave.frameCount; ++f) {
            const float gain =
                1.0f - static_cast<float>(f - startFrame) / static_cast<float>(fadeFrames);
            for (unsigned int c = 0; c < ch; ++c) {
                const size_t idx = static_cast<size_t>(f) * ch + c;
                const float centered = (static_cast<float>(samples[idx]) - 128.0f) * gain;
                samples[idx] = static_cast<unsigned char>(
                    std::clamp(centered + 128.0f, 0.0f, 255.0f));
            }
        }
    }
}

float maxAudibleRangeFor(WeaponSound kind) {
    switch (kind) {
        case WeaponSound::Handgun:              return 220.0f;
        case WeaponSound::Gatling:              return 260.0f;
        case WeaponSound::Rifle:                return 340.0f;
        case WeaponSound::Rocket:               return 380.0f;
        case WeaponSound::ArtilleryCannon:      return 560.0f;
        case WeaponSound::RocketExplosion:      return 420.0f;
        case WeaponSound::ArtilleryExplosion:   return 560.0f;
        case WeaponSound::HandgunShieldHit:     return 320.0f;
        case WeaponSound::RifleShieldHit:       return 400.0f;
        case WeaponSound::HandgunRobotHit:      return 320.0f;
        case WeaponSound::RifleRobotHit:        return 400.0f;
        case WeaponSound::SmallRobotDestroyed:  return 340.0f;
        case WeaponSound::MediumRobotDestroyed: return 400.0f;
        case WeaponSound::LargeRobotDestroyed:  return 480.0f;
        case WeaponSound::TitanRobotDestroyed:  return 580.0f;
        case WeaponSound::Footstep:             return 160.0f;
        case WeaponSound::BasementAlarm:        return 300.0f;
        case WeaponSound::Jumpjet:              return 260.0f;
        case WeaponSound::Dash:                 return 240.0f;
        case WeaponSound::BuildingDestroyed:    return 480.0f;
        case WeaponSound::BuildingPieceDestroyed: return 280.0f;
        case WeaponSound::Count:                break;
    }
    return 240.0f;
}

float baseVolumeFor(WeaponSound kind, bool isPlayer) {
    switch (kind) {
        case WeaponSound::Handgun:              return isPlayer ? 0.65f : 0.58f;
        case WeaponSound::Rifle:                return isPlayer ? 0.72f : 0.64f;
        case WeaponSound::Rocket:               return isPlayer ? 0.82f : 0.76f;
        case WeaponSound::Gatling:              return isPlayer ? 0.52f : 0.48f;
        case WeaponSound::ArtilleryCannon:      return 0.90f;
        case WeaponSound::RocketExplosion:      return 0.88f;
        case WeaponSound::ArtilleryExplosion:   return 0.96f;
        case WeaponSound::HandgunShieldHit:     return isPlayer ? 0.62f : 0.58f;
        case WeaponSound::RifleShieldHit:       return isPlayer ? 0.72f : 0.66f;
        case WeaponSound::HandgunRobotHit:      return isPlayer ? 0.64f : 0.60f;
        case WeaponSound::RifleRobotHit:        return isPlayer ? 0.74f : 0.68f;
        case WeaponSound::SmallRobotDestroyed:  return isPlayer ? 0.85f : 0.80f;
        case WeaponSound::MediumRobotDestroyed: return 0.86f;
        case WeaponSound::LargeRobotDestroyed:  return 0.92f;
        case WeaponSound::TitanRobotDestroyed:  return 0.98f;
        case WeaponSound::Footstep:             return isPlayer ? 0.52f : 0.60f;
        case WeaponSound::BasementAlarm:        return 0.68f;
        case WeaponSound::Jumpjet:              return isPlayer ? 0.62f : 0.56f;
        case WeaponSound::Dash:                 return isPlayer ? 0.68f : 0.60f;
        case WeaponSound::BuildingDestroyed:    return 0.92f;
        case WeaponSound::BuildingPieceDestroyed: return 0.66f;
        case WeaponSound::Count:                break;
    }
    return 0.65f;
}

double minIntervalFor(WeaponSound kind) {
    switch (kind) {
        case WeaponSound::Gatling:
            return SoundSystem::kGatlingMinInterval;
        case WeaponSound::HandgunShieldHit:
        case WeaponSound::HandgunRobotHit:
            return SoundSystem::kRapidImpactMinInterval;
        case WeaponSound::RifleShieldHit:
        case WeaponSound::RifleRobotHit:
            return 0.030;
        case WeaponSound::Footstep:
            return 0.065;
        case WeaponSound::BasementAlarm:
            return 0.60;
        case WeaponSound::BuildingDestroyed:
            return 0.18;
        case WeaponSound::BuildingPieceDestroyed:
            return 0.055;
        case WeaponSound::Jumpjet:
        case WeaponSound::Dash:
            return 0.020;
        case WeaponSound::ArtilleryCannon:
        case WeaponSound::RocketExplosion:
        case WeaponSound::ArtilleryExplosion:
        case WeaponSound::SmallRobotDestroyed:
        case WeaponSound::MediumRobotDestroyed:
        case WeaponSound::LargeRobotDestroyed:
        case WeaponSound::TitanRobotDestroyed:
            return 0.015;
        case WeaponSound::Handgun:
        case WeaponSound::Rifle:
        case WeaponSound::Rocket:
        case WeaponSound::Count:
            break;
    }
    return 0.025;
}

struct PreparedWaves {
    std::array<Wave, SoundSystem::kSoundKindCount> waves{};
    std::array<Wave, SoundSystem::kXr3VoiceCount> xr3Waves{};
    unsigned int footstepSourceFrames = 0u;
};

struct SharedAudioBank {
    Sound base{};
    std::array<Sound, SoundSystem::kVoicesPerSound> voices{};
    bool loaded = false;
};

struct SharedAudioCache {
    std::array<SharedAudioBank, SoundSystem::kSoundKindCount> banks{};
    std::array<unsigned int, SoundSystem::kSoundKindCount> frameCounts{};
    std::array<Sound, SoundSystem::kXr3VoiceCount> xr3Voices{};
    std::array<unsigned int, SoundSystem::kXr3VoiceCount> xr3FrameCounts{};
    unsigned int footstepSourceFrames = 0u;
    bool ready = false;
    bool deviceReady = false;
    bool populated = false;
};

std::mutex gAudioPrewarmMutex;
std::future<PreparedWaves> gAudioPrewarmFuture;
bool gAudioPrewarmStarted = false;
SharedAudioCache gSharedAudio{};

void unloadPreparedWaves(PreparedWaves& pw) {
    for (Wave& w : pw.waves) {
        if (w.data != nullptr) UnloadWave(w);
        w = Wave{};
    }
    for (Wave& w : pw.xr3Waves) {
        if (w.data != nullptr) UnloadWave(w);
        w = Wave{};
    }
}

PreparedWaves decodeAllWavesParallel() {
    struct ClipDef {
        WeaponSound kind;
        const char* file;
    };
    static constexpr ClipDef kClips[17] = {
        {WeaponSound::Rifle,                  "rifle.ogg"},
        {WeaponSound::Rocket,                 "rocket.ogg"},
        {WeaponSound::ArtilleryCannon,        "artillery_cannon.ogg"},
        {WeaponSound::RocketExplosion,        "rocket_explosion.ogg"},
        {WeaponSound::ArtilleryExplosion,     "artillery_shell_explosion.ogg"},
        {WeaponSound::HandgunShieldHit,       "handgun_shield_hits.ogg"},
        {WeaponSound::RifleShieldHit,         "rifle_shield_hits.ogg"},
        {WeaponSound::HandgunRobotHit,        "handgun_robot_hits.ogg"},
        {WeaponSound::RifleRobotHit,          "rifle_robot_hits.ogg"},
        {WeaponSound::SmallRobotDestroyed,    "small_robot_destroyed.ogg"},
        {WeaponSound::MediumRobotDestroyed,   "medium_robot_destroyed.ogg"},
        {WeaponSound::LargeRobotDestroyed,    "Large_robot_destroyed.ogg"},
        {WeaponSound::TitanRobotDestroyed,    "titan_robot_destroyed.ogg"},
        {WeaponSound::Jumpjet,                "jumpjet.ogg"},
        {WeaponSound::Dash,                   "dash.ogg"},
        {WeaponSound::BuildingDestroyed,      "building_collapse.ogg"},
        {WeaponSound::BuildingPieceDestroyed, "building_piece_destroyed.ogg"},
    };

    const auto decodeRange = [](int start, int end) {
        std::array<Wave, 17> res{};
        char path[256];
        for (int i = start; i < end; ++i) {
            if (resolveSoundPath(kClips[i].file, path, sizeof(path))) {
                res[i] = LoadWave(path);
            }
        }
        return res;
    };

    auto fA = std::async(std::launch::async, [&]() { return decodeRange(0, 6); });
    auto fB = std::async(std::launch::async, [&]() { return decodeRange(6, 12); });
    auto fC = std::async(std::launch::async, [&]() { return decodeRange(12, 17); });
    auto fXr3 = std::async(std::launch::async, []() {
        static constexpr const char* kXr3Files[SoundSystem::kXr3VoiceCount] = {
            "xr3_01_human.wav",
            "xr3_02_designation.wav",
            "xr3_03_missing_mbr.wav",
            "xr3_04_flee.wav",
            "xr3_05_go_south.wav",
            "xr3_06_context_discrepancy.wav",
            "xr3_07_diagnosis.wav",
            "xr3_08_highly_likely.wav",
        };
        std::array<Wave, SoundSystem::kXr3VoiceCount> res{};
        char xr3Path[256];
        for (int i = 0; i < SoundSystem::kXr3VoiceCount; ++i) {
            if (resolveSoundPath(kXr3Files[i], xr3Path, sizeof(xr3Path))) {
                res[i] = LoadWave(xr3Path);
            }
        }
        return res;
    });

    // Current thread decodes handgun.ogg + half-length Gatling copy and
    // the full footsteps.ogg clip for all robot footsteps.
    PreparedWaves out;
    char path[256];
    if (resolveSoundPath("handgun.ogg", path, sizeof(path))) {
        Wave handgunWave = LoadWave(path);
        if (handgunWave.frameCount > 0 && handgunWave.data != nullptr) {
            Wave gatlingWave = WaveCopy(handgunWave);
            const int halfFrames =
                std::max(1, static_cast<int>(gatlingWave.frameCount / 2u));
            WaveCrop(&gatlingWave, 0, halfFrames);
            applyTailFadeOut(gatlingWave);
            out.waves[static_cast<int>(WeaponSound::Handgun)] = handgunWave;
            out.waves[static_cast<int>(WeaponSound::Gatling)] = gatlingWave;
        }
    }
    if (resolveSoundPath("footsteps.ogg", path, sizeof(path))) {
        Wave footWave = LoadWave(path);
        if (footWave.frameCount > 0 && footWave.data != nullptr) {
            out.footstepSourceFrames = footWave.frameCount;
            out.waves[static_cast<int>(WeaponSound::Footstep)] = footWave;
        }
    }
    if (resolveSoundPath("basement_alarm.wav", path, sizeof(path))) {
        Wave alarmWave = LoadWave(path);
        if (alarmWave.frameCount > 0 && alarmWave.data != nullptr) {
            out.waves[static_cast<int>(WeaponSound::BasementAlarm)] = alarmWave;
        }
    }

    auto rA = fA.get();
    auto rB = fB.get();
    auto rC = fC.get();
    out.xr3Waves = fXr3.get();
    for (int i = 0; i < 6; ++i) out.waves[static_cast<int>(kClips[i].kind)] = rA[i];
    for (int i = 6; i < 12; ++i) out.waves[static_cast<int>(kClips[i].kind)] = rB[i];
    for (int i = 12; i < 17; ++i) out.waves[static_cast<int>(kClips[i].kind)] = rC[i];
    return out;
}

}  // namespace

SoundSystem::~SoundSystem() { shutdown(); }

void SoundSystem::startBackgroundPrewarm() {
    std::lock_guard<std::mutex> lock(gAudioPrewarmMutex);
    if (gSharedAudio.populated || gAudioPrewarmStarted) return;
    gAudioPrewarmStarted = true;
    gAudioPrewarmFuture = std::async(std::launch::async, decodeAllWavesParallel);
}

void SoundSystem::releaseProcessCache() {
    {
        std::lock_guard<std::mutex> lock(gAudioPrewarmMutex);
        if (gAudioPrewarmStarted && gAudioPrewarmFuture.valid()) {
            PreparedWaves unused = gAudioPrewarmFuture.get();
            unloadPreparedWaves(unused);
        }
        gAudioPrewarmStarted = false;
    }
    for (SharedAudioBank& bank : gSharedAudio.banks) {
        if (bank.loaded) {
            for (Sound& alias : bank.voices) {
                if (alias.frameCount > 0) {
                    StopSound(alias);
                    UnloadSoundAlias(alias);
                    alias = Sound{};
                }
            }
            if (bank.base.frameCount > 0) {
                StopSound(bank.base);
                UnloadSound(bank.base);
                bank.base = Sound{};
            }
        }
        bank.loaded = false;
    }
    for (Sound& v : gSharedAudio.xr3Voices) {
        if (v.frameCount > 0) {
            StopSound(v);
            UnloadSound(v);
            v = Sound{};
        }
    }
    gSharedAudio.frameCounts.fill(0u);
    gSharedAudio.xr3FrameCounts.fill(0u);
    gSharedAudio.footstepSourceFrames = 0u;
    gSharedAudio.ready = false;
    gSharedAudio.deviceReady = false;
    gSharedAudio.populated = false;
}

void SoundSystem::init() {
    if (ready_) return;
    shutdown();
    lastPlayTime_.fill(-10.0);

    const bool deviceReady = IsAudioDeviceReady();

    if (!gSharedAudio.populated || gSharedAudio.deviceReady != deviceReady) {
        if (gSharedAudio.populated) releaseProcessCache();
        startBackgroundPrewarm();
        PreparedWaves pw;
        {
            std::lock_guard<std::mutex> lock(gAudioPrewarmMutex);
            if (gAudioPrewarmFuture.valid()) {
                pw = gAudioPrewarmFuture.get();
            } else {
                pw = decodeAllWavesParallel();
            }
            gAudioPrewarmStarted = false;
        }

        gSharedAudio.footstepSourceFrames = pw.footstepSourceFrames;
        for (int idx = 0; idx < kSoundKindCount; ++idx) {
            const Wave& wave = pw.waves[idx];
            gSharedAudio.frameCounts[idx] = wave.frameCount;
            if (!deviceReady || wave.frameCount == 0 || wave.data == nullptr) continue;
            SharedAudioBank& bank = gSharedAudio.banks[idx];
            bank.base = LoadSoundFromWave(wave);
            if (bank.base.frameCount == 0) continue;
            for (int v = 0; v < kVoicesPerSound; ++v) {
                bank.voices[v] = LoadSoundAlias(bank.base);
            }
            bank.loaded = true;
        }
        for (int idx = 0; idx < kXr3VoiceCount; ++idx) {
            const Wave& wave = pw.xr3Waves[idx];
            gSharedAudio.xr3FrameCounts[idx] = wave.frameCount;
            if (!deviceReady || wave.frameCount == 0 || wave.data == nullptr) continue;
            gSharedAudio.xr3Voices[idx] = LoadSoundFromWave(wave);
        }
        unloadPreparedWaves(pw);

        gSharedAudio.ready = true;
        for (int i = 0; i < kSoundKindCount; ++i) {
            if (gSharedAudio.frameCounts[i] == 0u) {
                gSharedAudio.ready = false;
                break;
            }
        }
        gSharedAudio.deviceReady = deviceReady;
        gSharedAudio.populated = true;

        if (gSharedAudio.ready) {
            TraceLog(LOG_INFO,
                     "AUDIO: all %d SFX banks ready (device=%d handgun=%u gatling=%u rifle=%u rocket=%u artillery=%u)",
                     kSoundKindCount,
                     deviceReady ? 1 : 0,
                     gSharedAudio.frameCounts[static_cast<int>(WeaponSound::Handgun)],
                     gSharedAudio.frameCounts[static_cast<int>(WeaponSound::Gatling)],
                     gSharedAudio.frameCounts[static_cast<int>(WeaponSound::Rifle)],
                     gSharedAudio.frameCounts[static_cast<int>(WeaponSound::Rocket)],
                     gSharedAudio.frameCounts[static_cast<int>(WeaponSound::ArtilleryCannon)]);
        } else {
            TraceLog(LOG_WARNING, "AUDIO: one or more .ogg sound clips failed to load");
        }
    }

    for (int i = 0; i < kSoundKindCount; ++i) {
        banks_[i].base = gSharedAudio.banks[i].base;
        banks_[i].voices = gSharedAudio.banks[i].voices;
        banks_[i].nextVoice = 0;
        banks_[i].loaded = gSharedAudio.banks[i].loaded;
        frameCounts_[i] = gSharedAudio.frameCounts[i];
    }
    for (int i = 0; i < kXr3VoiceCount; ++i) {
        xr3Voices_[i] = gSharedAudio.xr3Voices[i];
        xr3FrameCounts_[i] = gSharedAudio.xr3FrameCounts[i];
    }
    footstepSourceFrames_ = gSharedAudio.footstepSourceFrames;
    ready_ = gSharedAudio.ready;
}

void SoundSystem::shutdown() {
    stopAllThrusters();
    stopXr3Voice();
    for (SoundBank& bank : banks_) {
        if (bank.loaded) {
            for (Sound& alias : bank.voices) {
                if (alias.frameCount > 0) StopSound(alias);
                alias = Sound{};
            }
            if (bank.base.frameCount > 0) StopSound(bank.base);
            bank.base = Sound{};
        }
        bank.loaded = false;
        bank.nextVoice = 0;
    }
    xr3Voices_.fill(Sound{});
    frameCounts_.fill(0u);
    xr3FrameCounts_.fill(0u);
    lastXr3VoiceLine_ = Xr3VoiceLine::None;
    footstepSourceFrames_ = 0u;
    ready_ = false;
}

void SoundSystem::setListener(const Camera3D& camera) {
    listenerPos_ = camera.position;
    Vector3 fwd = Vector3Subtract(camera.target, camera.position);
    if (Vector3LengthSqr(fwd) > 1e-6f) {
        fwd = Vector3Normalize(fwd);
        Vector3 right = Vector3CrossProduct(fwd, camera.up);
        if (Vector3LengthSqr(right) > 1e-6f) {
            listenerRight_ = Vector3Normalize(right);
        }
    }
}

void SoundSystem::stopSound(WeaponSound kind) {
    if (!ready_) return;
    const int idx = static_cast<int>(kind);
    if (idx < 0 || idx >= kSoundKindCount) return;
    SoundBank& bank = banks_[idx];
    if (!bank.loaded) return;
    for (Sound& voice : bank.voices) {
        if (voice.frameCount > 0 && IsSoundPlaying(voice)) {
            StopSound(voice);
        }
    }
    if (bank.base.frameCount > 0 && IsSoundPlaying(bank.base)) {
        StopSound(bank.base);
    }
    for (ActiveThrusterVoice& slot : activeThrusters_) {
        if (slot.inUse && slot.kind == kind) {
            slot = ActiveThrusterVoice{};
        }
    }
}

void SoundSystem::stopAllThrusters() {
    for (ActiveThrusterVoice& slot : activeThrusters_) {
        if (!slot.inUse) continue;
        const int idx = static_cast<int>(slot.kind);
        if (idx >= 0 && idx < kSoundKindCount && banks_[idx].loaded &&
            slot.voiceIndex >= 0 && slot.voiceIndex < kVoicesPerSound) {
            Sound& voice = banks_[idx].voices[slot.voiceIndex];
            if (voice.frameCount > 0 && IsSoundPlaying(voice)) {
                StopSound(voice);
            }
        }
        slot = ActiveThrusterVoice{};
    }
}

void SoundSystem::stopThrustersForOwner(uintptr_t ownerKey) {
    if (ownerKey == 0) return;
    for (ActiveThrusterVoice& slot : activeThrusters_) {
        if (!slot.inUse || slot.ownerKey != ownerKey) continue;
        const int idx = static_cast<int>(slot.kind);
        if (idx >= 0 && idx < kSoundKindCount && banks_[idx].loaded &&
            slot.voiceIndex >= 0 && slot.voiceIndex < kVoicesPerSound) {
            Sound& voice = banks_[idx].voices[slot.voiceIndex];
            if (voice.frameCount > 0 && IsSoundPlaying(voice)) {
                StopSound(voice);
            }
        }
        slot = ActiveThrusterVoice{};
    }
}

bool SoundSystem::isThrusterSoundActive(WeaponSound kind, uintptr_t ownerKey) const {
    if (ownerKey == 0) return false;
    for (const ActiveThrusterVoice& slot : activeThrusters_) {
        if (slot.inUse && slot.kind == kind && slot.ownerKey == ownerKey) {
            return true;
        }
    }
    return false;
}

void SoundSystem::updateThrusterSound(WeaponSound kind, uintptr_t ownerKey, bool active,
                                      const Vector3& sourcePos, bool isPlayer,
                                      float pitchOverride) {
    if (ownerKey == 0) return;
    const int idx = static_cast<int>(kind);
    if (idx < 0 || idx >= kSoundKindCount) return;

    // Locate existing continuous slot for this (kind, ownerKey), if any.
    int existingSlot = -1;
    for (int i = 0; i < static_cast<int>(activeThrusters_.size()); ++i) {
        if (activeThrusters_[i].inUse &&
            activeThrusters_[i].kind == kind &&
            activeThrusters_[i].ownerKey == ownerKey) {
            existingSlot = i;
            break;
        }
    }

    // Compute live 3D volume and stereo pan when active.
    float volume = 0.0f;
    float pan = 0.5f;
    bool audible = active;
    if (audible) {
        volume = baseVolumeFor(kind, isPlayer);
        if (!isPlayer) {
            const Vector3 toSrc = Vector3Subtract(sourcePos, listenerPos_);
            const float dist = Vector3Length(toSrc);
            const float maxRange = maxAudibleRangeFor(kind);
            if (dist >= maxRange) {
                audible = false;
            } else {
                const float t = dist / maxRange;
                const float atten = (1.0f / (1.0f + 0.018f * dist)) * (1.0f - t * t);
                volume *= std::clamp(atten, 0.0f, 1.0f);
                if (volume < 0.025f) {
                    audible = false;
                } else if (dist > 0.75f) {
                    const float rightDot =
                        std::clamp(Vector3DotProduct(toSrc, listenerRight_) / dist, -1.0f, 1.0f);
                    pan = std::clamp(0.5f - rightDot * 0.44f, 0.06f, 0.94f);
                }
            }
        }
    }

    SoundBank& bank = banks_[idx];

    if (!audible) {
        if (existingSlot >= 0) {
            const int vIdx = activeThrusters_[existingSlot].voiceIndex;
            if (bank.loaded && vIdx >= 0 && vIdx < kVoicesPerSound) {
                Sound& voice = bank.voices[vIdx];
                if (voice.frameCount > 0 && IsSoundPlaying(voice)) {
                    StopSound(voice);
                }
            }
            activeThrusters_[existingSlot] = ActiveThrusterVoice{};
        }
        return;
    }

    const float pitch = std::clamp(pitchOverride > 0.05f ? pitchOverride : 1.0f, 0.4f, 2.0f);

    if (existingSlot >= 0) {
        // Already playing: smoothly track live 3D volume/pan and seamlessly re-trigger
        // if the audio clip ends while the robot's jumpjets or dash are still firing!
        const int vIdx = activeThrusters_[existingSlot].voiceIndex;
        if (!muted_ && IsAudioDeviceReady() && bank.loaded &&
            vIdx >= 0 && vIdx < kVoicesPerSound) {
            Sound& voice = bank.voices[vIdx];
            SetSoundVolume(voice, volume);
            SetSoundPan(voice, pan);
            SetSoundPitch(voice, pitch);
            if (!IsSoundPlaying(voice)) {
                PlaySound(voice);
            }
        }
        return;
    }

    // Claim a free slot + free voice alias for this robot's active thruster.
    int freeSlot = -1;
    for (int i = 0; i < static_cast<int>(activeThrusters_.size()); ++i) {
        if (!activeThrusters_[i].inUse) {
            freeSlot = i;
            break;
        }
    }
    if (freeSlot < 0) return;

    int chosenVoice = -1;
    for (int v = 0; v < kVoicesPerSound; ++v) {
        const int cand = (bank.nextVoice + v) % kVoicesPerSound;
        bool claimed = false;
        for (const ActiveThrusterVoice& other : activeThrusters_) {
            if (other.inUse && other.kind == kind && other.voiceIndex == cand) {
                claimed = true;
                break;
            }
        }
        if (!claimed) {
            chosenVoice = cand;
            break;
        }
    }
    if (chosenVoice < 0) return;
    bank.nextVoice = (chosenVoice + 1) % kVoicesPerSound;

    activeThrusters_[freeSlot] = ActiveThrusterVoice{true, kind, ownerKey, chosenVoice};
    ++playCounts_[idx];

    if (!muted_ && IsAudioDeviceReady() && bank.loaded) {
        Sound& voice = bank.voices[chosenVoice];
        SetSoundVolume(voice, volume);
        SetSoundPan(voice, pan);
        SetSoundPitch(voice, pitch);
        PlaySound(voice);
    }
}

bool SoundSystem::allXr3VoicesLoaded() const {
    for (int i = 0; i < kXr3VoiceCount; ++i) {
        if (xr3FrameCounts_[i] == 0u) return false;
    }
    return true;
}

void SoundSystem::stopXr3Voice() {
    for (Sound& v : xr3Voices_) {
        if (v.frameCount > 0 && IsSoundPlaying(v)) {
            StopSound(v);
        }
    }
}

void SoundSystem::playXr3Voice(Xr3VoiceLine line) {
    const int idx = static_cast<int>(line);
    if (idx < 0 || idx >= kXr3VoiceCount) return;

    stopXr3Voice();
    ++xr3PlayCounts_[idx];
    lastXr3VoiceLine_ = line;

    if (muted_ || !IsAudioDeviceReady()) return;
    Sound& voice = xr3Voices_[idx];
    if (voice.frameCount == 0) return;

    // Crisp centered neural-link voice straight inside the pilot's cockpit.
    SetSoundVolume(voice, 0.90f);
    SetSoundPan(voice, 0.5f);
    SetSoundPitch(voice, 1.0f);
    PlaySound(voice);
}

void SoundSystem::playFootstep(const Vector3& sourcePos, bool isPlayer,
                               float pitchOverride, float volumeScale,
                               float maxRangeOverride) {
    const int idx = static_cast<int>(WeaponSound::Footstep);
    ++playCounts_[idx];

    const double now = GetTime();
    float volume = 0.0f;
    float pan = 0.5f;  // 0.5 = center, 1.0 = left, 0.0 = right in raylib

    if (isPlayer) {
        volume = std::clamp(baseVolumeFor(WeaponSound::Footstep, true) * volumeScale,
                            0.0f, 1.0f);
    } else {
        const Vector3 toSrc = Vector3Subtract(sourcePos, listenerPos_);
        const float dist = Vector3Length(toSrc);
        const float maxRange =
            (maxRangeOverride > 1.0f) ? maxRangeOverride
                                      : maxAudibleRangeFor(WeaponSound::Footstep);
        if (dist >= maxRange) return;

        // Near-field full presence out to 12u, then smooth inverse-distance rolloff
        // to 0 at maxRange so robots walking nearby are clearly audible and directional.
        constexpr float kNearFullDist = 12.0f;
        float atten = 1.0f;
        if (dist > kNearFullDist) {
            const float effDist = dist - kNearFullDist;
            const float effSpan = std::max(1.0f, maxRange - kNearFullDist);
            const float t = effDist / effSpan;
            atten = (1.0f / (1.0f + 0.010f * effDist)) * (1.0f - t * t);
        }
        volume = std::clamp(0.90f * volumeScale * std::clamp(atten, 0.0f, 1.0f),
                            0.0f, 1.0f);
        if (volume < 0.025f) return;

        // Prevent simultaneous clipping from dozens of steps without letting
        // player footsteps or distant bots suppress a closer/louder nearby robot.
        constexpr double kAiFootstepMinInterval = 0.025;
        if ((now - lastAiFootstepTime_ < kAiFootstepMinInterval) &&
            volume <= lastAiFootstepVol_ * 1.15f) {
            return;
        }
        lastAiFootstepTime_ = now;
        lastAiFootstepVol_ = volume;

        if (dist > 0.75f) {
            const float rightDot =
                std::clamp(Vector3DotProduct(toSrc, listenerRight_) / dist, -1.0f, 1.0f);
            // raylib pan: 0.5 center, 0.0 right, 1.0 left.
            pan = std::clamp(0.5f - rightDot * 0.44f, 0.06f, 0.94f);
        }
    }

    ++audibleFootstepCount_;
    lastFootstepVolume_ = volume;
    lastFootstepPan_ = pan;

    if (muted_ || !IsAudioDeviceReady()) return;
    SoundBank& bank = banks_[idx];
    if (!bank.loaded) return;

    // Subtle organic pitch jitter so repeated steps sound natural.
    const float jitter =
        static_cast<float>(GetRandomValue(-35, 35)) * 0.001f;  // +-3.5%
    const float pitch = (pitchOverride > 0.05f ? pitchOverride : 1.0f) + jitter;

    // Prefer a free voice so active footsteps play through their full clip length.
    int chosen = bank.nextVoice;
    for (int i = 0; i < kVoicesPerSound; ++i) {
        const int cand = (bank.nextVoice + i) % kVoicesPerSound;
        if (!IsSoundPlaying(bank.voices[cand])) {
            chosen = cand;
            break;
        }
    }
    bank.nextVoice = (chosen + 1) % kVoicesPerSound;

    Sound& voice = bank.voices[chosen];
    SetSoundVolume(voice, volume);
    SetSoundPan(voice, pan);
    SetSoundPitch(voice, std::clamp(pitch, 0.4f, 2.0f));
    PlaySound(voice);
}

void SoundSystem::playWeapon(WeaponSound kind, const Vector3& sourcePos,
                             bool isPlayer, float pitchOverride) {
    if (kind == WeaponSound::Footstep) {
        playFootstep(sourcePos, isPlayer, pitchOverride > 0.05f ? pitchOverride : 1.0f);
        return;
    }
    const int idx = static_cast<int>(kind);
    if (idx < 0 || idx >= kSoundKindCount) return;

    ++playCounts_[idx];

    if (muted_ || !IsAudioDeviceReady()) return;
    SoundBank& bank = banks_[idx];
    if (!bank.loaded) return;

    const double now = GetTime();
    // Pace rapid-fire triggers so 100/s gatling bolts & impacts produce a crisp
    // rapid staccato stream without overflowing the audio mixer.
    const double minInterval = minIntervalFor(kind);
    if (!isPlayer && (now - lastPlayTime_[idx] < minInterval)) {
        return;
    }
    if (kind == WeaponSound::Gatling && (now - lastPlayTime_[idx] < kGatlingMinInterval)) {
        return;
    }

    float volume = baseVolumeFor(kind, isPlayer);
    float pan = 0.5f;  // 0.5 = center, 1.0 = left, 0.0 = right in raylib
    if (!isPlayer) {
        const Vector3 toSrc = Vector3Subtract(sourcePos, listenerPos_);
        const float dist = Vector3Length(toSrc);
        const float maxRange = maxAudibleRangeFor(kind);
        if (dist >= maxRange) return;

        // Smooth inverse-distance rolloff with clean fade to 0 at maxRange.
        const float t = dist / maxRange;
        const float atten = (1.0f / (1.0f + 0.022f * dist)) * (1.0f - t * t);
        volume *= std::clamp(atten, 0.0f, 1.0f);
        if (volume < 0.02f) return;

        if (dist > 1.0f) {
            const float rightDot =
                std::clamp(Vector3DotProduct(toSrc, listenerRight_) / dist, -1.0f, 1.0f);
            // raylib pan: 0.5 center, 0.0 right, 1.0 left.
            pan = std::clamp(0.5f - rightDot * 0.42f, 0.08f, 0.92f);
        }
    }

    lastPlayTime_[idx] = now;

    // Subtle organic pitch jitter so repeated shots sound crisp & non-robotic.
    const float jitter =
        static_cast<float>(GetRandomValue(-35, 35)) * 0.001f;  // +-3.5%
    const float pitch = (pitchOverride > 0.05f ? pitchOverride : 1.0f) + jitter;

    Sound& voice = bank.voices[bank.nextVoice];
    bank.nextVoice = (bank.nextVoice + 1) % kVoicesPerSound;
    SetSoundVolume(voice, volume);
    SetSoundPan(voice, pan);
    SetSoundPitch(voice, std::clamp(pitch, 0.4f, 2.0f));
    PlaySound(voice);
}
