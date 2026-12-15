#include "world/LightingSystem.hpp"

#include <cmath>
#include <algorithm>

namespace {
float rand01() {
    return static_cast<float>(GetRandomValue(0, 10000)) / 10000.0f;
}

float randRange(float min, float max) {
    return min + rand01() * (max - min);
}
}  // namespace

LightingSystem::LightingSystem() {
    pointLights_.reserve(kMaxPointLights);
}

LightingSystem::~LightingSystem() = default;

void LightingSystem::init() {
    // Get default shader ID and locations
    defaultShader_.id = rlGetShaderIdDefault();
    defaultShader_.locs = rlGetShaderLocsDefault();

    // Configure basic lighting using default shader uniforms
    // Note: Default shader doesn't support dynamic light direction via uniform.
    // It uses a fixed light direction or vertex lighting.
    setAmbient(ambientColor_, ambientIntensity_);

    ready_ = true;
    TraceLog(LOG_INFO, "LIGHTING: Using default shader with basic lighting (driver compatibility mode)");
}

void LightingSystem::beginLighting(const Camera3D& camera) const {
    if (!ready_) return;

    // Default shader is always active unless a custom shader is enabled.
    // Set view position for specular highlights.
    float viewPos[3] = {camera.position.x, camera.position.y, camera.position.z};
    SetShaderValue(defaultShader_, defaultShader_.locs[SHADER_LOC_VECTOR_VIEW], viewPos, SHADER_UNIFORM_VEC3);
}

void LightingSystem::endLighting() const {
    // Default shader remains active; nothing to do.
}

void LightingSystem::drawSky() const {
    // Simple black sky with subtle gradient - drawn via ClearBackground in main
}

void LightingSystem::registerPointLight(const Vector3& position, const Vector3& color,
                                        float intensity, float radius) {
    if (pointLights_.size() >= kMaxPointLights) return;

    PointLight pl;
    pl.position = position;
    pl.color = color;
    pl.intensity = intensity;
    pl.radius = radius;
    pl.flickerPhase = rand01() * 2.0f * PI;
    pl.flickerSpeed = randRange(0.5f, 2.0f);
    pointLights_.push_back(pl);
}

void LightingSystem::update(float dt) {
    time_ += dt;

    // Update point light flicker (for future use with custom shader)
    for (auto& pl : pointLights_) {
        pl.flickerPhase += pl.flickerSpeed * dt;
        pl.flickerPhase = std::fmod(pl.flickerPhase, 2.0f * PI);
        pl.flickerPhase = 0.7f + 0.3f * (0.5f * std::sin(pl.flickerPhase) +
                                          0.3f * std::sin(pl.flickerPhase * 2.3f) +
                                          0.2f * std::sin(pl.flickerPhase * 5.7f));
    }
}

void LightingSystem::setDirLight(const Vector3& direction, const Vector3& color, float intensity) {
    dirLightDir_ = Vector3Normalize(direction);
    dirLightColor_ = color;
    dirLightIntensity_ = intensity;
    // Note: Default shader doesn't support dynamic light direction via uniform.
    // Light direction is fixed in the default shader vertex shader.
}

void LightingSystem::setAmbient(const Vector3& color, float intensity) {
    ambientColor_ = color;
    ambientIntensity_ = intensity;
    if (ready_) {
        float ambient[3] = {color.x * intensity, color.y * intensity, color.z * intensity};
        SetShaderValue(defaultShader_, defaultShader_.locs[SHADER_LOC_COLOR_AMBIENT], ambient, SHADER_UNIFORM_VEC3);
    }
}