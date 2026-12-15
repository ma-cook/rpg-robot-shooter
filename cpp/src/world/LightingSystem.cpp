#include "world/LightingSystem.hpp"

#include <algorithm>
#include <cmath>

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
    // Load PBR shaders
    shader_ = LoadShader("src/shaders/lighting.vs", "src/shaders/lighting.fs");
    
    if (shader_.id == 0) {
        TraceLog(LOG_ERROR, "LIGHTING: Failed to load PBR shaders");
        return;
    }
    
    // No global ambient or directional light - only point lights
    int ambientLoc = GetShaderLocation(shader_, "ambientColor");
    int ambientIntensityLoc = GetShaderLocation(shader_, "ambientIntensity");
    float ambientColor[3] = {0.0f, 0.0f, 0.0f};
    float ambientIntensity = 0.0f;
    SetShaderValue(shader_, ambientLoc, ambientColor, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader_, ambientIntensityLoc, &ambientIntensity, SHADER_UNIFORM_FLOAT);
    
    ready_ = true;
    TraceLog(LOG_INFO, "LIGHTING: PBR lighting system initialized with point light support (no global ambient)");
}

void LightingSystem::beginLighting(const Camera3D& camera) const {
    if (!ready_) return;
    
    rlEnableShader(shader_.id);
    
    // View/Projection matrices (raylib sets MVP automatically, but we need view for PBR)
    Matrix view = MatrixLookAt(camera.position, camera.target, camera.up);
    Matrix projection = MatrixPerspective(camera.fovy * DEG2RAD,
                                           (float)GetScreenWidth() / GetScreenHeight(),
                                           0.1f, 1000.0f);
    
    rlSetUniformMatrix(GetShaderLocation(shader_, "view"), view);
    rlSetUniformMatrix(GetShaderLocation(shader_, "projection"), projection);
    
    // View position for specular
    float viewPos[3] = {camera.position.x, camera.position.y, camera.position.z};
    SetShaderValue(shader_, GetShaderLocation(shader_, "viewPos"), viewPos, SHADER_UNIFORM_VEC3);
    
    // Update point light uniforms
    int numLights = 0;
    for (const auto& light : pointLights_) {
        if (light.active) numLights++;
    }
    SetShaderValue(shader_, GetShaderLocation(shader_, "numPointLights"), &numLights, SHADER_UNIFORM_INT);
    
    for (size_t i = 0; i < pointLights_.size(); i++) {
        const auto& light = pointLights_[i];
        if (!light.active) continue;
        
        char buffer[64];
        snprintf(buffer, sizeof(buffer), "pointLights[%zu].position", i);
        float pos[3] = {light.position.x, light.position.y, light.position.z};
        SetShaderValue(shader_, GetShaderLocation(shader_, buffer), pos, SHADER_UNIFORM_VEC3);
        
        snprintf(buffer, sizeof(buffer), "pointLights[%zu].color", i);
        float col[3] = {light.color.x, light.color.y, light.color.z};
        SetShaderValue(shader_, GetShaderLocation(shader_, buffer), col, SHADER_UNIFORM_VEC3);
        
        snprintf(buffer, sizeof(buffer), "pointLights[%zu].intensity", i);
        SetShaderValue(shader_, GetShaderLocation(shader_, buffer), &light.intensity, SHADER_UNIFORM_FLOAT);
        
        snprintf(buffer, sizeof(buffer), "pointLights[%zu].radius", i);
        SetShaderValue(shader_, GetShaderLocation(shader_, buffer), &light.radius, SHADER_UNIFORM_FLOAT);
        
        snprintf(buffer, sizeof(buffer), "pointLights[%zu].flicker", i);
        float flicker = 1.0f + light.flickerAmount * sinf(light.flickerPhase);
        SetShaderValue(shader_, GetShaderLocation(shader_, buffer), &flicker, SHADER_UNIFORM_FLOAT);
        
        snprintf(buffer, sizeof(buffer), "pointLights[%zu].active", i);
        int active = light.active ? 1 : 0;
        SetShaderValue(shader_, GetShaderLocation(shader_, buffer), &active, SHADER_UNIFORM_INT);
    }
}

void LightingSystem::endLighting() const {
    if (!ready_) return;
    rlDisableShader();
}

void LightingSystem::drawSky() const {
    // Sky is drawn via ClearBackground in main
}

int LightingSystem::registerPointLight(const Vector3& position, const Vector3& color,
                                       float intensity, float radius,
                                       float flickerSpeed, float flickerAmount) {
    if (pointLights_.size() >= kMaxPointLights) {
        TraceLog(LOG_WARNING, "LIGHTING: Max point lights (%d) reached", kMaxPointLights);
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
        
        // Update flicker
        light.flickerPhase += light.flickerSpeed * dt;
        light.flickerPhase = fmodf(light.flickerPhase, 2.0f * PI);
        
        // Handle timed lights (lasers)
        if (light.lifetime > 0.0f) {
            light.lifetime -= dt;
            if (light.lifetime <= 0.0f) {
                light.active = false;
            }
        }
    }
    
    // Remove inactive lights (keep vector compact)
    pointLights_.erase(
        std::remove_if(pointLights_.begin(), pointLights_.end(),
                       [](const PointLight& l) { return !l.active; }),
        pointLights_.end()
    );
}

void LightingSystem::setMaterial(const Vector3& albedo, float metallic, float roughness, float ao) const {
    if (!ready_) return;
    
    float alb[3] = {albedo.x, albedo.y, albedo.z};
    SetShaderValue(shader_, GetShaderLocation(shader_, "albedo"), alb, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader_, GetShaderLocation(shader_, "metallic"), &metallic, SHADER_UNIFORM_FLOAT);
    SetShaderValue(shader_, GetShaderLocation(shader_, "roughness"), &roughness, SHADER_UNIFORM_FLOAT);
    SetShaderValue(shader_, GetShaderLocation(shader_, "ao"), &ao, SHADER_UNIFORM_FLOAT);
    
    // Disable emissive
    int isEmissiveLoc = GetShaderLocation(shader_, "isEmissive");
    int zero = 0;
    SetShaderValue(shader_, isEmissiveLoc, &zero, SHADER_UNIFORM_INT);
}

void LightingSystem::setEmissive(bool enabled, const Vector3& color, float intensity) const {
    if (!ready_) return;
    
    int isEmissiveLoc = GetShaderLocation(shader_, "isEmissive");
    int val = enabled ? 1 : 0;
    SetShaderValue(shader_, isEmissiveLoc, &val, SHADER_UNIFORM_INT);
    
    if (enabled) {
        float col[3] = {color.x, color.y, color.z};
        SetShaderValue(shader_, GetShaderLocation(shader_, "emissiveColor"), col, SHADER_UNIFORM_VEC3);
        SetShaderValue(shader_, GetShaderLocation(shader_, "emissiveIntensity"), &intensity, SHADER_UNIFORM_FLOAT);
    }
}