#include "world/StreetLightSystem.hpp"

#include "world/Arena.hpp"
#include "world/LightingSystem.hpp"

#include <cmath>
#include <algorithm>

namespace {
float rand01() {
    return static_cast<float>(GetRandomValue(0, 10000)) / 10000.0f;
}
}  // namespace

StreetLightSystem::StreetLightSystem(LightingSystem* lighting)
    : lighting_(lighting) {
}

StreetLightSystem::~StreetLightSystem() {
    // Unregister all lights
    for (int id : lightIds_) {
        if (lighting_) lighting_->unregisterPointLight(id);
    }
    if (poleMesh_.vertexCount > 0) UnloadMesh(poleMesh_);
    if (fixtureMesh_.vertexCount > 0) UnloadMesh(fixtureMesh_);
    UnloadMaterial(poleMaterial_);
    UnloadMaterial(fixtureMaterial_);
}

void StreetLightSystem::init(const std::vector<Arena::RoadSegment>& roads) {
    createPoleMesh();
    generateLights(roads);
    ready_ = true;
    TraceLog(LOG_INFO, "STREETLIGHTS: Generated %zu street lights", lights_.size());
}

void StreetLightSystem::createPoleMesh() {
    // Create a simple pole: thin cylinder for pole + box for light fixture
    poleMesh_ = GenMeshCylinder(0.15f, 6.0f, 8);
    // Center the pole at its base
    for (int i = 0; i < poleMesh_.vertexCount; i++) {
        poleMesh_.vertices[i * 3 + 1] += 3.0f;  // Move up so base is at y=0
    }
    if (poleMesh_.vboId != nullptr) {
        UpdateMeshBuffer(poleMesh_, 0, poleMesh_.vertices,
                         poleMesh_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }
    
    // Light fixture mesh (small box at top)
    fixtureMesh_ = GenMeshCube(0.4f, 0.3f, 0.4f);
    
    poleMaterial_ = LoadMaterialDefault();
    poleMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0x3a3a3a);  // Dark grey pole
    
    fixtureMaterial_ = LoadMaterialDefault();
    fixtureMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0x2a2a2a);  // Darker fixture
}

void StreetLightSystem::generateLights(const std::vector<Arena::RoadSegment>& roads) {
    const float spacing = 40.0f;  // Much wider spacing - fewer lights
    const float poleHeight = 6.0f;
    const float lightHeight = poleHeight + 0.5f;
    
    for (const auto& road : roads) {
        float length = road.half.x * 2.0f;
        if (length < spacing) continue;
        
        int numLights = static_cast<int>(length / spacing);
        if (numLights < 1) numLights = 1;
        
        float startOffset = -(length * 0.5f) + spacing * 0.5f;
        float cosYaw = cosf(road.yaw);
        float sinYaw = sinf(road.yaw);
        
        for (int i = 0; i < numLights; i++) {
            float localX = startOffset + i * spacing;
            
            // Place on ONE side of the road only (alternating)
            int side = (i % 2 == 0) ? -1 : 1;
            
            float localXOffset = (rand01() - 0.5f) * 0.5f;
            float offsetZ = (rand01() - 0.5f) * 0.5f;
            
            float worldX = road.center.x + (localX + localXOffset) * cosf(road.yaw) - offsetZ * sinf(road.yaw);
            float worldZ = road.center.z + (localX + localXOffset) * sinf(road.yaw) + offsetZ * cosf(road.yaw);
            
            float sideOffset = 6.0f;
            float lightX = worldX + side * sideOffset * (-sinf(road.yaw));
            float lightZ = worldZ + side * sideOffset * cosf(road.yaw);
            
            Vector3 lightPos = {lightX, 5.5f, lightZ};
            
            StreetLight light;
            light.position = lightPos;
            light.flickerPhase = rand01() * 2.0f * PI;
            light.flickerSpeed = 0.2f + rand01() * 0.3f;
            
            // Register with lighting system - lower intensity, smaller radius
            int lightId = lighting_->registerPointLight(
                light.position,
                Vector3{1.0f, 0.85f, 0.5f},  // Warmer, dimmer
                0.6f,   // Lower intensity
                8.0f,   // Smaller radius
                0.15f + rand01() * 0.2f,  // Slower flicker
                0.08f   // Subtle flicker
            );
            
            if (lightId >= 0) {
                StreetLight light;
                light.position = {lightX, 5.5f, lightZ};
                light.lightId = lightId;
                light.flickerPhase = rand01() * 2.0f * PI;
                light.flickerSpeed = 0.2f + rand01() * 0.3f;
                lights_.push_back(light);
                lightIds_.push_back(lightId);
            }
        }
    }
    
    // NO corner lights at intersections - reduces count significantly
}

void StreetLightSystem::update(float dt) {
    // Flicker is handled in LightingSystem::update() via light.flickerPhase
    // LightingSystem handles cleanup of inactive lights
}

void StreetLightSystem::draw(const LightingSystem* lighting) const {
    if (!ready_) return;
    
    for (const auto& light : lights_) {
        // Draw pole
        Matrix transform = MatrixMultiply(MatrixTranslate(light.position.x, 0.0f, light.position.z),
                                          MatrixScale(1.0f, 1.0f, 1.0f));
        DrawMesh(poleMesh_, poleMaterial_, transform);
        
        // Draw fixture at top of pole
        Matrix fixtureTransform = MatrixMultiply(
            MatrixTranslate(light.position.x, light.position.y, light.position.z),
            MatrixScale(1.0f, 1.0f, 1.0f)
        );
        DrawMesh(fixtureMesh_, fixtureMaterial_, fixtureTransform);
    }
}