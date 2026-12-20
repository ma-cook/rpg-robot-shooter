#include "world/LightingSystem.hpp"

#include "rlgl.h"

#include <algorithm>
#include <array>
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
    surfaceTextures_.shutdown();
    UnloadShader(shader_);
}

void LightingSystem::init() {
    shader_ = LoadShader("src/shaders/lighting.vs", "src/shaders/lighting.fs");
    if (shader_.id == 0) {
        TraceLog(LOG_ERROR, "LIGHTING: Failed to load PBR shaders");
        return;
    }

    surfaceTextures_.init();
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
        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].spotDirection", i);
        lightLocs_[i][6] = GetShaderLocation(shader_, buffer);
        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].spotCosInner", i);
        lightLocs_[i][7] = GetShaderLocation(shader_, buffer);
        std::snprintf(buffer, sizeof(buffer), "pointLights[%d].spotCosOuter", i);
        lightLocs_[i][8] = GetShaderLocation(shader_, buffer);
    }
    viewPosLoc_ = GetShaderLocation(shader_, "viewPos");
    numLightsLoc_ = GetShaderLocation(shader_, "numPointLights");
    useVertexColorLoc_ = GetShaderLocation(shader_, "useVertexColor");
    ambientLoc_ = GetShaderLocation(shader_, "ambientColor");
    ambientIntensityLoc_ = GetShaderLocation(shader_, "ambientIntensity");
    metallicLoc_ = GetShaderLocation(shader_, "metallic");
    roughnessLoc_ = GetShaderLocation(shader_, "roughness");
    aoLoc_ = GetShaderLocation(shader_, "ao");
    diffuseMapLoc_ = GetShaderLocation(shader_, "texture0");
    if (diffuseMapLoc_ != -1) shader_.locs[SHADER_LOC_MAP_DIFFUSE] = diffuseMapLoc_;
}

void LightingSystem::beginLighting(const Camera3D& camera) const {
    if (!ready_) return;

    lastCameraPos_ = camera.position;
    cubesDrawn_ = 0;
    lastFlushedSurfaceGroups_ = 0;
    lastFlushedConcreteCubes_ = 0;
    lastFlushedMetalCubes_ = 0;
    pendingCubes_.clear();

    rlEnableShader(shader_.id);

    if (diffuseMapLoc_ != -1) {
        const int textureUnit = 0;
        SetShaderValue(shader_, diffuseMapLoc_, &textureUnit, SHADER_UNIFORM_INT);
    }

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

        const float spotDir[3] = {light.spotDirection.x, light.spotDirection.y,
                                  light.spotDirection.z};
        SetShaderValue(shader_, locs[6], spotDir, SHADER_UNIFORM_VEC3);
        SetShaderValue(shader_, locs[7], &light.spotCosInner, SHADER_UNIFORM_FLOAT);
        SetShaderValue(shader_, locs[8], &light.spotCosOuter, SHADER_UNIFORM_FLOAT);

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

    flushWorldDraws();
    rlDrawRenderBatchActive();
    rlActiveTextureSlot(0);
    rlSetTexture(rlGetTextureIdDefault());
    const int useVertexColor = 0;
    SetShaderValue(shader_, useVertexColorLoc_, &useVertexColor, SHADER_UNIFORM_INT);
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
                                       uint32_t flickerSeed, bool managed, float lifetime) {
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
      light.lifetime = std::max(0.0f, lifetime);
      light.active = true;
    light.id = nextLightId_++;
    light.managed = managed;

    pointLights_.push_back(light);
    return light.id;
}

int LightingSystem::registerSpotLight(const Vector3& position, const Vector3& direction,
                                      const Vector3& color, float intensity, float radius,
                                      float cosInner, float cosOuter, bool managed) {
    const int id = registerPointLight(position, color, intensity, radius,
                                      /*flickers=*/false, /*flickerSeed=*/0, managed);
    if (id < 0) return id;
    for (auto& light : pointLights_) {
        if (light.id == id) {
            light.spotDirection = Vector3Normalize(direction);
            light.spotCosInner = cosInner;
            light.spotCosOuter = cosOuter;
            break;
        }
    }
    return id;
}

bool LightingSystem::moveSpotLight(int lightId, const Vector3& position,
                                   const Vector3& direction) {
    for (auto& light : pointLights_) {
        if (light.id != lightId) continue;
        if (!light.active) return false;
        light.position = position;
        light.spotDirection = Vector3Normalize(direction);
        return true;
    }
    return false;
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
                              float roll, SurfaceKind surface, float taper) const {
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
    color.a = alpha;

    PendingCube cube;
    cube.center = center;
    cube.size = size;
    cube.color = color;
    cube.yaw = yaw;
    cube.pitch = pitch;
    cube.roll = roll;
    cube.surface = surface;
    cube.taper = std::clamp(taper, 0.05f, 1.0f);
    pendingCubes_.push_back(cube);
}

void LightingSystem::writeCubeVertices(const Vector3& center, const Vector3& size,
                                       float yaw, float pitch, float roll,
                                       float tileSize, float taper,
                                       Vector3 outPos[kCubeVertexCount],
                                       Vector3 outNormal[kCubeVertexCount],
                                       Vector2 outUv[kCubeVertexCount]) {
    const float cosYaw = std::cos(yaw);
    const float sinYaw = std::sin(yaw);
    const float cosPitch = std::cos(pitch);
    const float sinPitch = std::sin(pitch);
    const float cosRoll = std::cos(roll);
    const float sinRoll = std::sin(roll);
    const Vector3 half = Vector3Scale(size, 0.5f);

    // local->world orientation yaw(Y) * roll(Z) * pitch(X) - the inverse of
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
    int vertexIndex = 0;
    const auto emitFace = [&](float nx, float ny, float nz,
                              const std::array<Vector3, 4>& localCorners) {
        const Vector3 n = rotate(Vector3{nx, ny, nz});
        for (const Vector3& local : localCorners) {
            const float vy = local.y * half.y;
            const float scaledX = local.x * half.x * (vy > 0.0f ? taper : 1.0f);
            const float scaledZ = local.z * half.z * (vy > 0.0f ? taper : 1.0f);
            const Vector3 rotated = rotate(Vector3{scaledX, vy, scaledZ});
            const Vector3 point{center.x + rotated.x, center.y + rotated.y,
                                center.z + rotated.z};
            float u = 0.0f;
            float v = 0.0f;
            if (nx != 0.0f) {
                u = (center.z + local.z * half.z) / tileSize;
                v = (center.y + local.y * half.y) / tileSize;
            } else if (ny != 0.0f) {
                u = (center.x + local.x * half.x) / tileSize;
                v = (center.z + local.z * half.z) / tileSize;
            } else {
                u = (center.x + local.x * half.x) / tileSize;
                v = (center.y + local.y * half.y) / tileSize;
            }
            outNormal[vertexIndex] = n;
            outUv[vertexIndex] = Vector2{u, v};
            outPos[vertexIndex] = point;
            ++vertexIndex;
        }
    };

    emitFace(0.0f, 0.0f, 1.0f,
             {Vector3{-1, -1, 1}, Vector3{1, -1, 1}, Vector3{1, 1, 1},
              Vector3{-1, 1, 1}});
    emitFace(0.0f, 0.0f, -1.0f,
             {Vector3{1, -1, -1}, Vector3{-1, -1, -1}, Vector3{-1, 1, -1},
              Vector3{1, 1, -1}});
    emitFace(1.0f, 0.0f, 0.0f,
             {Vector3{1, -1, 1}, Vector3{1, -1, -1}, Vector3{1, 1, -1},
              Vector3{1, 1, 1}});
    emitFace(-1.0f, 0.0f, 0.0f,
             {Vector3{-1, -1, -1}, Vector3{-1, -1, 1}, Vector3{-1, 1, 1},
              Vector3{-1, 1, -1}});
    emitFace(0.0f, 1.0f, 0.0f,
             {Vector3{-1, 1, 1}, Vector3{1, 1, 1}, Vector3{1, 1, -1},
              Vector3{-1, 1, -1}});
    emitFace(0.0f, -1.0f, 0.0f,
             {Vector3{-1, -1, -1}, Vector3{1, -1, -1}, Vector3{-1, -1, 1},
              Vector3{1, -1, 1}});
}

void LightingSystem::emitCube(const PendingCube& cube) const {
    const float tileSize = cube.surface == SurfaceKind::Concrete ? 2.0f
                           : cube.surface == SurfaceKind::Metal ? 1.5f
                                                                : 1.0f;
    Vector3 pos[kCubeVertexCount];
    Vector3 normal[kCubeVertexCount];
    Vector2 uv[kCubeVertexCount];
    writeCubeVertices(cube.center, cube.size, cube.yaw, cube.pitch, cube.roll,
                      tileSize, cube.taper, pos, normal, uv);

    rlColor4ub(cube.color.r, cube.color.g, cube.color.b, cube.color.a);
    rlBegin(RL_QUADS);
    for (int i = 0; i < kCubeVertexCount; ++i) {
        rlNormal3f(normal[i].x, normal[i].y, normal[i].z);
        rlTexCoord2f(uv[i].x, uv[i].y);
        rlVertex3f(pos[i].x, pos[i].y, pos[i].z);
    }
    rlEnd();
}

void LightingSystem::ensureStaticMaterials() const {
    if (staticMaterialsReady_) return;
    for (int i = 0; i < 3; ++i) {
        staticMaterials_[i] = LoadMaterialDefault();
        staticMaterials_[i].shader = shader_;
        staticMaterials_[i].maps[MATERIAL_MAP_DIFFUSE].texture =
            surfaceTextures_.textureFor(static_cast<SurfaceKind>(i));
    }
    staticMaterialsReady_ = true;
}

void LightingSystem::drawStaticCubeMesh(const Mesh& mesh, SurfaceKind surface) const {
    if (!ready_ || mesh.vertexCount == 0) return;
    ensureStaticMaterials();

    // Same per-surface PBR values the batched world pass sets per group.
    float metallic = 0.0f;
    float roughness = 0.9f;
    if (surface == SurfaceKind::Concrete) {
        roughness = 0.94f;
    } else if (surface == SurfaceKind::Metal) {
        metallic = 0.62f;
        roughness = 0.45f;
    }
    setMaterial(metallic, roughness, 1.0f);
    DrawMesh(mesh, staticMaterials_[static_cast<int>(surface)], MatrixIdentity());
}

StaticCubeMeshCache::~StaticCubeMeshCache() {
    for (Mesh& mesh : meshes) {
        if (mesh.vertexCount > 0) UnloadMesh(mesh);
    }
}
void LightingSystem::flushWorldDraws() const {
    const SurfaceKind order[] = {SurfaceKind::Concrete, SurfaceKind::Metal,
                                 SurfaceKind::Default};
    int surfaceGroups = 0;
    int concreteCubes = 0;
    int metalCubes = 0;
    for (const SurfaceKind surface : order) {
        int cubeCount = 0;
        for (const PendingCube& cube : pendingCubes_) {
            if (cube.surface == surface) ++cubeCount;
        }
        if (cubeCount == 0) continue;
        ++surfaceGroups;
        if (surface == SurfaceKind::Concrete) concreteCubes = cubeCount;
        if (surface == SurfaceKind::Metal) metalCubes = cubeCount;

        float metallic = 0.0f;
        float roughness = 0.9f;
        if (surface == SurfaceKind::Concrete) {
            roughness = 0.94f;
        } else if (surface == SurfaceKind::Metal) {
            metallic = 0.62f;
            roughness = 0.45f;
        }
        if (metallicLoc_ != -1) {
            SetShaderValue(shader_, metallicLoc_, &metallic, SHADER_UNIFORM_FLOAT);
        }
        if (roughnessLoc_ != -1) {
            SetShaderValue(shader_, roughnessLoc_, &roughness, SHADER_UNIFORM_FLOAT);
        }
        float ao = 1.0f;
        if (aoLoc_ != -1) SetShaderValue(shader_, aoLoc_, &ao, SHADER_UNIFORM_FLOAT);

        const Texture2D& texture = surfaceTextures_.textureFor(surface);
        const unsigned int textureId =
            texture.id != 0 ? texture.id : rlGetTextureIdDefault();
        rlActiveTextureSlot(0);
        rlSetTexture(textureId);

        for (const PendingCube& cube : pendingCubes_) {
            if (cube.surface == surface) emitCube(cube);
        }
        rlDrawRenderBatchActive();
    }

    lastFlushedSurfaceGroups_ = surfaceGroups;
    lastFlushedConcreteCubes_ = concreteCubes;
    lastFlushedMetalCubes_ = metalCubes;
    pendingCubes_.clear();
    rlActiveTextureSlot(0);
    rlSetTexture(rlGetTextureIdDefault());
    setMaterial(0.0f, 0.9f, 1.0f);
}

void LightingSystem::setMaterial(float metallic, float roughness, float ao) const {
    if (!ready_) return;

    if (metallicLoc_ != -1) {
        SetShaderValue(shader_, metallicLoc_, &metallic, SHADER_UNIFORM_FLOAT);
    }
    if (roughnessLoc_ != -1) {
        SetShaderValue(shader_, roughnessLoc_, &roughness, SHADER_UNIFORM_FLOAT);
    }
    if (aoLoc_ != -1) SetShaderValue(shader_, aoLoc_, &ao, SHADER_UNIFORM_FLOAT);
}
