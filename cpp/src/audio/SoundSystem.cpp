#include "audio/SoundSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

bool resolveSoundPath(const char* filename, char* outPath, size_t outSize) {
    static constexpr const char* kPrefixes[] = {
        "assets/sounds/",
        "../assets/sounds/",
        "cpp/assets/sounds/",
    };
    for (const char* prefix : kPrefixes) {
        std::snprintf(outPath, outSize, "%s%s", prefix, filename);
        if (FileExists(outPath)) return true;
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

}  // namespace

SoundSystem::~SoundSystem() { shutdown(); }

void SoundSystem::init() {
    if (ready_) return;
    shutdown();
    lastPlayTime_.fill(-10.0);

    const bool deviceReady = IsAudioDeviceReady();

    auto loadBankFromWave = [&](WeaponSound kind, const Wave& wave) {
        const int idx = static_cast<int>(kind);
        frameCounts_[idx] = wave.frameCount;
        if (!deviceReady || wave.frameCount == 0 || wave.data == nullptr) return;

        SoundBank& bank = banks_[idx];
        bank.base = LoadSoundFromWave(wave);
        if (bank.base.frameCount == 0) return;
        for (int v = 0; v < kVoicesPerSound; ++v) {
            bank.voices[v] = LoadSoundAlias(bank.base);
        }
        bank.nextVoice = 0;
        bank.loaded = true;
    };

    char path[256];

    // 1. handgun.ogg -> Handgun + half-length Gatling clip
    if (resolveSoundPath("handgun.ogg", path, sizeof(path))) {
        Wave handgunWave = LoadWave(path);
        if (handgunWave.frameCount > 0 && handgunWave.data != nullptr) {
            loadBankFromWave(WeaponSound::Handgun, handgunWave);

            // Gatling gun uses handgun.ogg cropped to exactly half its length!
            Wave gatlingWave = WaveCopy(handgunWave);
            const int halfFrames =
                std::max(1, static_cast<int>(gatlingWave.frameCount / 2u));
            WaveCrop(&gatlingWave, 0, halfFrames);
            applyTailFadeOut(gatlingWave);
            loadBankFromWave(WeaponSound::Gatling, gatlingWave);
            UnloadWave(gatlingWave);
            UnloadWave(handgunWave);
        }
    }

    auto loadSoundFile = [&](WeaponSound kind, const char* filename) {
        if (!resolveSoundPath(filename, path, sizeof(path))) return;
        Wave wave = LoadWave(path);
        if (wave.frameCount > 0 && wave.data != nullptr) {
            loadBankFromWave(kind, wave);
            UnloadWave(wave);
        }
    };

    // 2. Remaining single-file weapon, impact, explosion & destruction clips
    loadSoundFile(WeaponSound::Rifle,                "rifle.ogg");
    loadSoundFile(WeaponSound::Rocket,               "rocket.ogg");
    loadSoundFile(WeaponSound::ArtilleryCannon,      "artillery_cannon.ogg");
    loadSoundFile(WeaponSound::RocketExplosion,      "rocket_explosion.ogg");
    loadSoundFile(WeaponSound::ArtilleryExplosion,   "artillery_shell_explosion.ogg");
    loadSoundFile(WeaponSound::HandgunShieldHit,     "handgun_shield_hits.ogg");
    loadSoundFile(WeaponSound::RifleShieldHit,       "rifle_shield_hits.ogg");
    loadSoundFile(WeaponSound::HandgunRobotHit,      "handgun_robot_hits.ogg");
    loadSoundFile(WeaponSound::RifleRobotHit,        "rifle_robot_hits.ogg");
    loadSoundFile(WeaponSound::SmallRobotDestroyed,  "small_robot_destroyed.ogg");
    loadSoundFile(WeaponSound::MediumRobotDestroyed, "medium_robot_destroyed.ogg");
    loadSoundFile(WeaponSound::LargeRobotDestroyed,  "Large_robot_destroyed.ogg");
    loadSoundFile(WeaponSound::TitanRobotDestroyed,  "titan_robot_destroyed.ogg");

    ready_ = true;
    for (int i = 0; i < kSoundKindCount; ++i) {
        if (frameCounts_[i] == 0u) {
            ready_ = false;
            break;
        }
    }

    if (ready_) {
        TraceLog(LOG_INFO,
                 "AUDIO: all %d SFX banks ready (device=%d handgun=%u gatling=%u rifle=%u rocket=%u artillery=%u)",
                 kSoundKindCount,
                 deviceReady ? 1 : 0,
                 frameCounts_[static_cast<int>(WeaponSound::Handgun)],
                 frameCounts_[static_cast<int>(WeaponSound::Gatling)],
                 frameCounts_[static_cast<int>(WeaponSound::Rifle)],
                 frameCounts_[static_cast<int>(WeaponSound::Rocket)],
                 frameCounts_[static_cast<int>(WeaponSound::ArtilleryCannon)]);
    } else {
        TraceLog(LOG_WARNING, "AUDIO: one or more .ogg sound clips failed to load");
    }
}

void SoundSystem::shutdown() {
    for (SoundBank& bank : banks_) {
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
        bank.nextVoice = 0;
    }
    frameCounts_.fill(0u);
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

void SoundSystem::playWeapon(WeaponSound kind, const Vector3& sourcePos,
                             bool isPlayer, float pitchOverride) {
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
