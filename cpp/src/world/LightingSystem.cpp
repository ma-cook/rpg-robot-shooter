#include "world/LightingSystem.hpp"

#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352d;
    x ^= x >> 15;
    x *= 0x846ca68b;
    x ^= x >> 16;
    return x;
}

float hash01(uint32_t seed) {
    return static_cast<float>(hash32(seed) & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
}
}  // namespace

float LightingSystem::flickerLevel(uint32_t seed, float time) {
    // One quiet cycle per 6-14 s; a single short burst of erratic steps starts
    // at a per-light random offset inside each cycle.
    const float period = 6.0f + hash01(seed ^ 0x51f15e5du) * 8.0f;
    const float t = time + hash01(seed ^ 0x9e3779b9u) * period;
    const float cycle = std::floor(t / period);
    const float local = t - cycle * period;
    const uint32_t cycleSeed =
        hash32(seed ^ static_cast<uint32_t>(cycle) * 0x9e3779b1u);
    const float start = hash01(cycleSeed) * (period - 2.0f);
    const float duration = 0.25f + hash01(cycleSeed ^ 0xa5a5a5a5u) * 1.1f;
    if (local < start || local >= start + duration) return 1.0f;

    // ~24 steps/s: mostly dark dips with occasional bright flashes.
    const uint32_t step =
        static_cast<uint32_t>(std::floor((local - start) * 24.0f));
    const float r = hash01(hash32(cycleSeed ^ (step * 0x85ebca6bu)));
    return r < 0.55f ? 0.06f + 0.28f * r : 0.85f + 0.4f * r;
}

LightingSystem::LightingSystem() {
    pointLights_.reserve(kMaxPointLights);
}

LightingSystem::~LightingSystem() {
    UnloadShader(shader_);
}

void LightingSystem::init() {
    shader_ = LoadShader("src/shaders/lighting.vs", "src/shaders/lighting.fs");
    if (shader_.id == 0) {
        TraceLog(LOG_ERROR, "LIGHTING: Failed to load PBR shaders");
        return;
    }

    ready_ = true;
    cacheUniformLocations();

    // Physically based defaults shared by geometry that does not override them.
    setMaterial(0.0f, 0.9f, 1.0f);

    SetShaderValue(shader_, ambientLoc_ != -1 ? ambientLoc_
                                              : GetShaderLocation(shader_, "ambientColor"),
                   &ambientColor_.x, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader_, ambientIntensityLoc_, &ambientIntensity_,
                   SHADER_UNIFORM_FLOAT);

    TraceLog(LOG_INFO,
             "LIGHTING: PBR point-light system initialized (max %d lights, dark ambient)",
             kMaxPointLights);
}

void LightingSystem::cacheUniformLocations() {
    for (int i = 0; i < kMaxPointLights; ++i) {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].position", i);
        lightLocs_[i][0] = GetShaderLocation(shader_, buffer);
        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].color", i);
        lightLocs_[i][1] = GetShaderLocation(shader_, buffer);
        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].intensity", i);
        lightLocs_[i][2] = GetShaderLocation(shader_, buffer);
        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].radius", i);
        lightLocs_[i][3] = GetShaderLocation(shader_, buffer);
        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].flicker", i);
        lightLocs_[i][4] = GetShaderLocation(shader_, buffer);
        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].active", i);
        lightLocs_[i][5] = GetShaderLocation(shader_, buffer);
    }
    viewPosLoc_ = GetShaderLocation(shader_, "viewPos");
    numLightsLoc_ = GetShaderLocation(shader_, "numPointLights");
    useVertexColorLoc_ = GetShaderLocation(shader_, "useVertexColor");
    ambientLoc_ = GetShaderLocation(shader_, "ambientColor");
    ambientIntensityLoc_ = GetShaderLocation(shader_, "ambientIntensity");
}

void LightingSystem::beginLighting(const Camera3D& camera) const {
    if (!ready_) return;

    lastCameraPos_ = camera.position;
    cubesDrawn_ = 0;

    rlEnableShader(shader_.id);

    const float viewPos[3] = {camera.position.x, camera.position.y, camera.position.z};
    SetShaderValue(shader_, viewPosLoc_, viewPos, SHADER_UNIFORM_VEC3);

    int uniformIndex = 0;
    for (const auto& light : pointLights_) {
        if (!light.active || uniformIndex >= kMaxPointLights) continue;

        const int* locs = lightLocs_[uniformIndex];
        const float pos[3] = {light.position.x, light.position.y, light.position.z};
        SetShaderValue(shader_, locs[0], pos, SHADER_UNIFORM_VEC3);

        const float col[3] = {light.color.x, light.color.y, light.color.z};
        SetShaderValue(shader_, locs[1], col, SHADER_UNIFORM_VEC3);

        SetShaderValue(shader_, locs[2], &light.intensity, SHADER_UNIFORM_FLOAT);
        SetShaderValue(shader_, locs[3], &light.radius, SHADER_UNIFORM_FLOAT);

        const float flicker =
            light.flickers ? flickerLevel(light.flickerSeed, time_) : 1.0f;
        SetShaderValue(shader_, locs[4], &flicker, SHADER_UNIFORM_FLOAT);

        const int active = 1;
        SetShaderValue(shader_, locs[5], &active, SHADER_UNIFORM_INT);

        ++uniformIndex;
    }

    SetShaderValue(shader_, numLightsLoc_, &uniformIndex, SHADER_UNIFORM_INT);
    const int useVertexColor = 1;
    SetShaderValue(shader_, useVertexColorLoc_, &useVertexColor, SHADER_UNIFORM_INT);

    // Route all following immediate-mode primitives through the batch using
    // this shader instead of issuing one draw call per cube.
    rlSetShader(shader_.id, shader_.locs);
}

void LightingSystem::endWorldPass() const {
    if (!ready_) return;

    rlDrawRenderBatchActive();
    const int useVertexColor = 0;
    SetShaderValue(shader_, GetShaderLocation(shader_, "useVertexColor"), &useVertexColor,
                   SHADER_UNIFORM_INT);
}

void LightingSystem::endLighting() const {
    if (!ready_) return;
    rlSetShader(rlGetShaderIdDefault(), rlGetShaderLocsDefault());
}

void LightingSystem::drawSky() const {
    // Sky is drawn via ClearBackground in main.
}

int LightingSystem::registerPointLight(const Vector3& position, const Vector3& color,
                                       float intensity, float radius, bool flickers,
                                       uint32_t flickerSeed, bool managed) {
    if (pointLights_.size() >= kMaxPointLights) {
        // Pool full: evict the dynamic light farthest from the camera so new
        // flashes always land. Lamp-managed lights are never evicted here.
        int evictIndex = -1;
        float evictDistance = -1.0f;
        for (size_t i = 0; i < pointLights_.size(); ++i) {
            const PointLight& light = pointLights_[i];
            if (light.managed) continue;
            const float dx = light.position.x - lastCameraPos_.x;
            const float dy = light.position.y - lastCameraPos_.y;
            const float dz = light.position.z - lastCameraPos_.z;
            const float distance = dx * dx + dy * dy + dz * dz;
            if (distance > evictDistance) {
                evictDistance = distance;
                evictIndex = static_cast<int>(i);
            }
        }
        if (evictIndex < 0) return -1;
        pointLights_.erase(pointLights_.begin() + evictIndex);
    }

    PointLight light;
    light.position = position;
    light.color = color;
    light.intensity = intensity;
    light.radius = radius;
    light.flickers = flickers;
    light.flickerSeed = flickerSeed;
    light.lifetime = 0.0f;
    light.active = true;
    light.id = nextLightId_++;
    light.managed = managed;

    pointLights_.push_back(light);
    return light.id;
}

void LightingSystem::unregisterPointLight(int lightId) {
    for (auto& light : pointLights_) {
        if (light.id == lightId) {
            light.active = false;
            light.lifetime = 0.0f;
            return;
        }
    }
}

void LightingSystem::update(float dt) {
    time_ += dt;

    for (auto& light : pointLights_) {
        if (!light.active) continue;

        if (light.lifetime > 0.0f) {
            light.lifetime -= dt;
            if (light.lifetime <= 0.0f) light.active = false;
        }
    }

    pointLights_.erase(
        std::remove_if(pointLights_.begin(), pointLights_.end(),
                       [](const PointLight& light) { return !light.active; }),
        pointLights_.end());
}

int LightingSystem::activeLightCount() const {
    int count = 0;
    for (const PointLight& light : pointLights_) {
        if (light.active) ++count;
    }
    return count;
}

int LightingSystem::dynamicLightCount() const {
    int count = 0;
    for (const PointLight& light : pointLights_) {
        if (light.active && !light.managed) ++count;
    }
    return count;
}

void LightingSystem::drawCube(const Vector3& center, const Vector3& size, Color color,
                              float yaw, bool emissive, float emissiveIntensity, float pitch,
                              float roll) const {
    ++cubesDrawn_;
    if (!ready_) {
        DrawCube(center, size.x, size.y, size.z, color);
        return;
    }

    unsigned char alpha = color.a;
    if (emissive) {
        const float scale = std::max(0.0f, emissiveIntensity);
        const auto channel = [scale](unsigned char value) {
            return static_cast<unsigned char>(
                std::min(255.0f, static_cast<float>(value) * scale));
        };
        color.r = channel(color.r);
        color.g = channel(color.g);
        color.b = channel(color.b);
        alpha = 0;  // shader marker for unlit emissive geometry
    }

    const float cosYaw = std::cos(yaw);
    const float sinYaw = std::sin(yaw);
    const float cosPitch = std::cos(pitch);
    const float sinPitch = std::sin(pitch);
    const float cosRoll = std::cos(roll);
    const float sinRoll = std::sin(roll);
    const Vector3 half = Vector3Scale(size, 0.5f);

    // local->world orientation yaw(Y) * roll(Z) * pitch(X) — the inverse of
    // geom::rayObb's world->local order. With pitch/roll = 0 this reduces to
    // the original yaw-only rotation.
    const auto rotate = [&](const Vector3& local) {
        float x = local.x;
        float y = local.y * cosPitch - local.z * sinPitch;  // pitch about X
        float z = local.y * sinPitch + local.z * cosPitch;
        const float rolledX = x * cosRoll - y * sinRoll;    // roll about Z
        const float rolledY = x * sinRoll + y * cosRoll;
        x = rolledX;
        y = rolledY;
        return Vector3{x * cosYaw + z * sinYaw, y, -x * sinYaw + z * cosYaw};  // yaw about Y
    };
    const auto point = [&](float x, float y, float z) {
        const Vector3 rotated = rotate(Vector3{x * half.x, y * half.y, z * half.z});
        return Vector3{center.x + rotated.x, center.y + rotated.y, center.z + rotated.z};
    };
    const auto emitFace = [&](float nx, float ny, float nz, const Vector3& a,
                              const Vector3& b, const Vector3& c, const Vector3& d) {
        const Vector3 n = rotate(Vector3{nx, ny, nz});
        const Vector3 corners[4] = {a, b, c, d};
        for (const Vector3& corner : corners) {
            rlNormal3f(n.x, n.y, n.z);
            rlTexCoord2f(0.0f, 0.0f);
            rlVertex3f(corner.x, corner.y, corner.z);
        }
    };

    rlColor4ub(color.r, color.g, color.b, alpha);
    rlBegin(RL_QUADS);
    emitFace(0.0f, 0.0f, 1.0f, point(-1, -1, 1), point(1, -1, 1),
             point(1, 1, 1), point(-1, 1, 1));
    emitFace(0.0f, 0.0f, -1.0f, point(1, -1, -1), point(-1, -1, -1),
             point(-1, 1, -1), point(1, 1, -1));
    emitFace(1.0f, 0.0f, 0.0f, point(1, -1, 1), point(1, -1, -1),
             point(1, 1, -1), point(1, 1, 1));
    emitFace(-1.0f, 0.0f, 0.0f, point(-1, -1, -1), point(-1, -1, 1),
             point(-1, 1, 1), point(-1, 1, -1));
    emitFace(0.0f, 1.0f, 0.0f, point(-1, 1, 1), point(1, 1, 1),
             point(1, 1, -1), point(-1, 1, -1));
    emitFace(0.0f, -1.0f, 0.0f, point(-1, -1, -1), point(1, -1, -1),
             point(1, -1, 1), point(-1, -1, 1));
    rlEnd();
}

void LightingSystem::setMaterial(float metallic, float roughness, float ao) const {
    if (!ready_) return;

    SetShaderValue(shader_, GetShaderLocation(shader_, "metallic"), &metallic,
                   SHADER_UNIFORM_FLOAT);
    SetShaderValue(shader_, GetShaderLocation(shader_, "roughness"), &roughness,
                   SHADER_UNIFORM_FLOAT);
    SetShaderValue(shader_, GetShaderLocation(shader_, "ao"), &ao, SHADER_UNIFORM_FLOAT);
}
