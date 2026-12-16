#include "world/LightingSystem.hpp"

#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
float rand01() {
    return static_cast<float>(GetRandomValue(0, 10000)) / 10000.0f;
}
}  // namespace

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

    // Physically based defaults shared by geometry that does not override them.
    setMaterial(0.0f, 0.9f, 1.0f);

    const float ambient[3] = {
        ambientColor_.x, ambientColor_.y, ambientColor_.z,
    };
    SetShaderValue(shader_, GetShaderLocation(shader_, "ambientColor"), ambient,
                   SHADER_UNIFORM_VEC3);
    SetShaderValue(shader_, GetShaderLocation(shader_, "ambientIntensity"),
                   &ambientIntensity_, SHADER_UNIFORM_FLOAT);

    TraceLog(LOG_INFO,
             "LIGHTING: PBR point-light system initialized (max %d lights, dark ambient)",
             kMaxPointLights);
}

void LightingSystem::beginLighting(const Camera3D& camera) const {
    if (!ready_) return;

    rlEnableShader(shader_.id);

    const float viewPos[3] = {camera.position.x, camera.position.y, camera.position.z};
    SetShaderValue(shader_, GetShaderLocation(shader_, "viewPos"), viewPos,
                   SHADER_UNIFORM_VEC3);

    int uniformIndex = 0;
    for (const auto& light : pointLights_) {
        if (!light.active || uniformIndex >= kMaxPointLights) continue;

        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].position", uniformIndex);
        const float pos[3] = {light.position.x, light.position.y, light.position.z};
        SetShaderValue(shader_, GetShaderLocation(shader_, buffer), pos,
                       SHADER_UNIFORM_VEC3);

        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].color", uniformIndex);
        const float col[3] = {light.color.x, light.color.y, light.color.z};
        SetShaderValue(shader_, GetShaderLocation(shader_, buffer), col,
                       SHADER_UNIFORM_VEC3);

        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].intensity", uniformIndex);
        SetShaderValue(shader_, GetShaderLocation(shader_, buffer), &light.intensity,
                       SHADER_UNIFORM_FLOAT);

        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].radius", uniformIndex);
        SetShaderValue(shader_, GetShaderLocation(shader_, buffer), &light.radius,
                       SHADER_UNIFORM_FLOAT);

        const float flicker = 1.0f + light.flickerAmount * std::sin(light.flickerPhase);
        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].flicker", uniformIndex);
        SetShaderValue(shader_, GetShaderLocation(shader_, buffer), &flicker,
                       SHADER_UNIFORM_FLOAT);

        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].active", uniformIndex);
        const int active = 1;
        SetShaderValue(shader_, GetShaderLocation(shader_, buffer), &active,
                       SHADER_UNIFORM_INT);

        ++uniformIndex;
    }

    SetShaderValue(shader_, GetShaderLocation(shader_, "numPointLights"), &uniformIndex,
                   SHADER_UNIFORM_INT);
    const int useVertexColor = 1;
    SetShaderValue(shader_, GetShaderLocation(shader_, "useVertexColor"), &useVertexColor,
                   SHADER_UNIFORM_INT);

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
                                       float intensity, float radius,
                                       float flickerSpeed, float flickerAmount) {
    if (pointLights_.size() >= kMaxPointLights) {
        return -1;
    }

    PointLight light;
    light.position = position;
    light.color = color;
    light.intensity = intensity;
    light.radius = radius;
    light.flickerPhase = rand01() * 2.0f * PI;
    light.flickerSpeed = flickerSpeed;
    light.flickerAmount = flickerAmount;
    light.lifetime = 0.0f;
    light.active = true;
    light.id = nextLightId_++;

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
    for (auto& light : pointLights_) {
        if (!light.active) continue;

        light.flickerPhase += light.flickerSpeed * dt;
        light.flickerPhase = std::fmod(light.flickerPhase, 2.0f * PI);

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

void LightingSystem::drawCube(const Vector3& center, const Vector3& size, Color color,
                              float yaw, bool emissive, float emissiveIntensity, float pitch,
                              float roll) const {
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
