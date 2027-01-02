#include "world/LightingSystem.hpp"

#include "math/Geom.hpp"
#include "rlgl.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

// GL entry points: opengl32 is linked and the GL context exists by the time
// init() runs. Declared directly because the prebuilt raylib distribution
// ships no GL loader header. opengl32.dll on Windows exports only GL 1.1
// (glGetIntegerv); the core GL 3.3 functions the light uniform block needs
// resolve through wglGetProcAddress once the context is current.
extern "C" __declspec(dllimport) void __stdcall glGetIntegerv(unsigned int pname,
                                                              int* params);
extern "C" __declspec(dllimport) void __stdcall glColorMask(unsigned char r,
                                                            unsigned char g,
                                                            unsigned char b,
                                                            unsigned char a);
extern "C" __declspec(dllimport) void __stdcall glDepthFunc(unsigned int func);
extern "C" __declspec(dllimport) void __stdcall glDepthMask(unsigned char flag);
extern "C" __declspec(dllimport) void __stdcall glViewport(int x, int y, int width, int height);
extern "C" __declspec(dllimport) void __stdcall glScissor(int x, int y, int width, int height);
extern "C" __declspec(dllimport) void __stdcall glClear(unsigned int mask);
extern "C" __declspec(dllimport) void __stdcall glEnable(unsigned int cap);
extern "C" __declspec(dllimport) void __stdcall glDisable(unsigned int cap);
extern "C" __declspec(dllimport) void __stdcall glPolygonOffset(float factor, float units);
extern "C" __declspec(dllimport) void __stdcall glGenTextures(int n, unsigned int* textures);
extern "C" __declspec(dllimport) void __stdcall glDeleteTextures(int n, const unsigned int* textures);
extern "C" __declspec(dllimport) void __stdcall glBindTexture(unsigned int target, unsigned int texture);
extern "C" __declspec(dllimport) void __stdcall glTexImage2D(unsigned int target, int level,
                                                             int internalformat, int width, int height,
                                                             int border, unsigned int format,
                                                             unsigned int type, const void* pixels);
extern "C" __declspec(dllimport) void __stdcall glTexParameteri(unsigned int target, unsigned int pname,
                                                                int param);
extern "C" __declspec(dllimport) void __stdcall glDrawBuffer(unsigned int mode);
extern "C" __declspec(dllimport) void __stdcall glReadBuffer(unsigned int mode);
extern "C" __declspec(dllimport) void __stdcall glDrawArrays(unsigned int mode, int first, int count);
extern "C" __declspec(dllimport) void* __stdcall wglGetProcAddress(
    const char* name);

namespace {
// Subset of GL constants used here (see gl.h / glext.h for the full set).
constexpr unsigned int kGlUniformBuffer = 0x8A11u;
constexpr unsigned int kGlArrayBuffer = 0x8892u;
constexpr unsigned int kGlStreamDraw = 0x88E0u;
constexpr unsigned int kGlMaxUniformBlockSize = 0x8A30u;
constexpr unsigned int kGlUniformBlockDataSize = 0x8A40u;
constexpr unsigned int kGlInvalidIndex = 0xFFFFFFFFu;
constexpr unsigned int kGlLess = 0x0201u;
constexpr unsigned int kGlLequal = 0x0203u;
constexpr unsigned int kGlDepthBufferBit = 0x00000100u;
constexpr unsigned int kGlDepthTest = 0x0B71u;
constexpr unsigned int kGlScissorTest = 0x0C11u;
constexpr unsigned int kGlPolygonOffsetFill = 0x8037u;
constexpr unsigned int kGlTexture2D = 0x0DE1u;
constexpr unsigned int kGlDepthComponent = 0x1902u;
constexpr unsigned int kGlDepthComponent24 = 0x81A6u;
constexpr unsigned int kGlUnsignedInt = 0x1405u;
constexpr unsigned int kGlFloat = 0x1406u;
constexpr unsigned int kGlTriangles = 0x0004u;
constexpr unsigned int kGlTextureMinFilter = 0x2801u;
constexpr unsigned int kGlTextureMagFilter = 0x2800u;
constexpr unsigned int kGlTextureWrapS = 0x2802u;
constexpr unsigned int kGlTextureWrapT = 0x2803u;
constexpr unsigned int kGlTextureCompareMode = 0x884Cu;
constexpr unsigned int kGlTextureCompareFunc = 0x884Du;
constexpr int kGlCompareRefToTexture = 0x884E;
constexpr int kGlNearest = 0x2600;
constexpr int kGlLinear = 0x2601;
constexpr int kGlClampToEdge = 0x812F;
constexpr unsigned int kGlUnsignedShort = 0x1403u;
constexpr unsigned int kGlNone = 0u;
constexpr unsigned int kGlFramebuffer = 0x8D40u;
constexpr unsigned int kGlDepthAttachment = 0x8D00u;
constexpr unsigned int kGlFramebufferComplete = 0x8CD5u;
/** std140 record size: 4 parallel vec4 arrays, 16 floats = 64 bytes/light. */
constexpr int kLightStrideFloats = 16;

// Lightweight depth-only Z-prepass shader sharing exact `invariant gl_Position`
// with lighting.vs so the hardware Early-Z pass produces bit-identical depth.
const char* const kDepthOnlyVs = R"(#version 330
invariant gl_Position;
layout(location = 0) in vec3 vertexPosition;
uniform mat4 matModel;
uniform mat4 matView;
uniform mat4 matProjection;
void main() {
    vec4 worldPos = matModel * vec4(vertexPosition, 1.0);
    gl_Position = matProjection * matView * worldPos;
}
)";
const char* const kDepthOnlyFs = R"(#version 330
void main() {}
)";

// Function pointer types for the resolved core GL 3.3 entry points.
using PFN_glGenBuffers = void (__stdcall*)(int n, unsigned int* buffers);
using PFN_glDeleteBuffers = void (__stdcall*)(int n,
                                              const unsigned int* buffers);
using PFN_glBindBuffer = void (__stdcall*)(unsigned int target,
                                           unsigned int buffer);
using PFN_glBufferData = void (__stdcall*)(unsigned int target, ptrdiff_t size,
                                           const void* data, unsigned int usage);
using PFN_glBufferSubData = void (__stdcall*)(unsigned int target,
                                              ptrdiff_t offset, ptrdiff_t size,
                                              const void* data);
using PFN_glGetUniformBlockIndex = unsigned int (__stdcall*)(
    unsigned int program, const char* uniformBlockName);
using PFN_glGetActiveUniformBlockiv = void (__stdcall*)(
    unsigned int program, unsigned int uniformBlockIndex, unsigned int pname,
    int* params);
using PFN_glUniformBlockBinding = void (__stdcall*)(
    unsigned int program, unsigned int uniformBlockIndex,
    unsigned int uniformBlockBinding);
using PFN_glBindBufferBase = void (__stdcall*)(unsigned int target,
                                               unsigned int index,
                                               unsigned int buffer);
using PFN_glGenFramebuffers = void (__stdcall*)(int n, unsigned int* ids);
using PFN_glDeleteFramebuffers = void (__stdcall*)(int n, const unsigned int* ids);
using PFN_glBindFramebuffer = void (__stdcall*)(unsigned int target, unsigned int fb);
using PFN_glFramebufferTexture2D = void (__stdcall*)(unsigned int target,
                                                     unsigned int attachment,
                                                     unsigned int textarget,
                                                     unsigned int texture, int level);
using PFN_glCheckFramebufferStatus = unsigned int (__stdcall*)(unsigned int target);
using PFN_glGenVertexArrays = void (__stdcall*)(int n, unsigned int* arrays);
using PFN_glDeleteVertexArrays = void (__stdcall*)(int n, const unsigned int* arrays);
using PFN_glBindVertexArray = void (__stdcall*)(unsigned int array);
using PFN_glEnableVertexAttribArray = void (__stdcall*)(unsigned int index);
using PFN_glDisableVertexAttribArray = void (__stdcall*)(unsigned int index);
using PFN_glVertexAttribPointer = void (__stdcall*)(unsigned int index, int size,
                                                    unsigned int type,
                                                    unsigned char normalized,
                                                    int stride, const void* pointer);
using PFN_glVertexAttribDivisor = void (__stdcall*)(unsigned int index,
                                                    unsigned int divisor);
using PFN_glDrawArraysInstanced = void (__stdcall*)(unsigned int mode, int first,
                                                    int count, int instancecount);
using PFN_glDrawElementsInstanced = void (__stdcall*)(unsigned int mode, int count,
                                                      unsigned int type,
                                                      const void* indices,
                                                      int instancecount);

PFN_glGenBuffers pglGenBuffers = nullptr;
PFN_glDeleteBuffers pglDeleteBuffers = nullptr;
PFN_glBindBuffer pglBindBuffer = nullptr;
PFN_glBufferData pglBufferData = nullptr;
PFN_glBufferSubData pglBufferSubData = nullptr;
PFN_glGetUniformBlockIndex pglGetUniformBlockIndex = nullptr;
PFN_glGetActiveUniformBlockiv pglGetActiveUniformBlockiv = nullptr;
PFN_glUniformBlockBinding pglUniformBlockBinding = nullptr;
PFN_glBindBufferBase pglBindBufferBase = nullptr;
PFN_glGenFramebuffers pglGenFramebuffers = nullptr;
PFN_glDeleteFramebuffers pglDeleteFramebuffers = nullptr;
PFN_glBindFramebuffer pglBindFramebuffer = nullptr;
PFN_glFramebufferTexture2D pglFramebufferTexture2D = nullptr;
PFN_glCheckFramebufferStatus pglCheckFramebufferStatus = nullptr;
PFN_glGenVertexArrays pglGenVertexArrays = nullptr;
PFN_glDeleteVertexArrays pglDeleteVertexArrays = nullptr;
PFN_glBindVertexArray pglBindVertexArray = nullptr;
PFN_glEnableVertexAttribArray pglEnableVertexAttribArray = nullptr;
PFN_glDisableVertexAttribArray pglDisableVertexAttribArray = nullptr;
PFN_glVertexAttribPointer pglVertexAttribPointer = nullptr;
PFN_glVertexAttribDivisor pglVertexAttribDivisor = nullptr;
PFN_glDrawArraysInstanced pglDrawArraysInstanced = nullptr;
PFN_glDrawElementsInstanced pglDrawElementsInstanced = nullptr;

/** Resolve the core GL 3.3 entry points once (init() runs with the context
 *  current; wglGetProcAddress pointers remain valid for the process). */
void resolveLightGlProcs() {
    if (pglGenBuffers != nullptr) return;
    pglGenBuffers = reinterpret_cast<PFN_glGenBuffers>(
        wglGetProcAddress("glGenBuffers"));
    pglDeleteBuffers = reinterpret_cast<PFN_glDeleteBuffers>(
        wglGetProcAddress("glDeleteBuffers"));
    pglBindBuffer = reinterpret_cast<PFN_glBindBuffer>(
        wglGetProcAddress("glBindBuffer"));
    pglBufferData = reinterpret_cast<PFN_glBufferData>(
        wglGetProcAddress("glBufferData"));
    pglBufferSubData = reinterpret_cast<PFN_glBufferSubData>(
        wglGetProcAddress("glBufferSubData"));
    pglGetUniformBlockIndex = reinterpret_cast<PFN_glGetUniformBlockIndex>(
        wglGetProcAddress("glGetUniformBlockIndex"));
    pglGetActiveUniformBlockiv = reinterpret_cast<PFN_glGetActiveUniformBlockiv>(
        wglGetProcAddress("glGetActiveUniformBlockiv"));
    pglUniformBlockBinding = reinterpret_cast<PFN_glUniformBlockBinding>(
        wglGetProcAddress("glUniformBlockBinding"));
    pglBindBufferBase = reinterpret_cast<PFN_glBindBufferBase>(
        wglGetProcAddress("glBindBufferBase"));
    pglGenFramebuffers = reinterpret_cast<PFN_glGenFramebuffers>(
        wglGetProcAddress("glGenFramebuffers"));
    pglDeleteFramebuffers = reinterpret_cast<PFN_glDeleteFramebuffers>(
        wglGetProcAddress("glDeleteFramebuffers"));
    pglBindFramebuffer = reinterpret_cast<PFN_glBindFramebuffer>(
        wglGetProcAddress("glBindFramebuffer"));
    pglFramebufferTexture2D = reinterpret_cast<PFN_glFramebufferTexture2D>(
        wglGetProcAddress("glFramebufferTexture2D"));
    pglCheckFramebufferStatus = reinterpret_cast<PFN_glCheckFramebufferStatus>(
        wglGetProcAddress("glCheckFramebufferStatus"));
    pglGenVertexArrays = reinterpret_cast<PFN_glGenVertexArrays>(
        wglGetProcAddress("glGenVertexArrays"));
    pglDeleteVertexArrays = reinterpret_cast<PFN_glDeleteVertexArrays>(
        wglGetProcAddress("glDeleteVertexArrays"));
    pglBindVertexArray = reinterpret_cast<PFN_glBindVertexArray>(
        wglGetProcAddress("glBindVertexArray"));
    pglEnableVertexAttribArray = reinterpret_cast<PFN_glEnableVertexAttribArray>(
        wglGetProcAddress("glEnableVertexAttribArray"));
    pglDisableVertexAttribArray = reinterpret_cast<PFN_glDisableVertexAttribArray>(
        wglGetProcAddress("glDisableVertexAttribArray"));
    pglVertexAttribPointer = reinterpret_cast<PFN_glVertexAttribPointer>(
        wglGetProcAddress("glVertexAttribPointer"));
    pglVertexAttribDivisor = reinterpret_cast<PFN_glVertexAttribDivisor>(
        wglGetProcAddress("glVertexAttribDivisor"));
    pglDrawArraysInstanced = reinterpret_cast<PFN_glDrawArraysInstanced>(
        wglGetProcAddress("glDrawArraysInstanced"));
    pglDrawElementsInstanced = reinterpret_cast<PFN_glDrawElementsInstanced>(
        wglGetProcAddress("glDrawElementsInstanced"));
}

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
    pointLights_.reserve(kMaxPointLightsHard);
}

LightingSystem::~LightingSystem() {
    if (orbAssetsReady_) {
        // UnloadMaterial frees the shared gradient texture bound in its maps;
        // the quad meshes are owned directly. Detach the shared lighting
        // shader first so raylib's UnloadMaterial cannot free it out from
        // under the UnloadShader below.
        orbMaterial_.shader.id = rlGetShaderIdDefault();
        UnloadMaterial(orbMaterial_);
        UnloadMesh(orbCoreMesh_);
        UnloadMesh(orbHaloMesh_);
        UnloadMesh(visorRedMesh_);
        UnloadMesh(visorBlueMesh_);
    }
    if (coneAssetsReady_) {
        UnloadMaterial(coneMaterial_);
        UnloadMesh(coneMesh_);
    }
    if (skyAssetsReady_) {
        starMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = rlGetTextureIdDefault();
        moonMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = rlGetTextureIdDefault();
        UnloadMaterial(skyDomeMaterial_);
        UnloadMaterial(starMaterial_);
        UnloadMaterial(moonMaterial_);
        UnloadMesh(skyDomeMesh_);
        UnloadMesh(starSteadyMesh_);
        UnloadMesh(starTwinkleMesh_);
        UnloadMesh(moonMesh_);
    }
    if (lightUbo_ != 0) {
        pglDeleteBuffers(1, &lightUbo_);
        lightUbo_ = 0;
    }
    if (tileUbo_ != 0) {
        pglDeleteBuffers(1, &tileUbo_);
        tileUbo_ = 0;
    }
    if (spotShadowUbo_ != 0) {
        pglDeleteBuffers(1, &spotShadowUbo_);
        spotShadowUbo_ = 0;
    }
    if (shadowDynVbo_ != 0) {
        pglDeleteBuffers(1, &shadowDynVbo_);
        shadowDynVbo_ = 0;
    }
    if (instancedVbo_ != 0) {
        pglDeleteBuffers(1, &instancedVbo_);
        instancedVbo_ = 0;
    }
    if (shadowDynVao_ != 0 && pglDeleteVertexArrays != nullptr) {
        pglDeleteVertexArrays(1, &shadowDynVao_);
        shadowDynVao_ = 0;
    }
    if (spotShadowFbo_ != 0 && pglDeleteFramebuffers != nullptr) {
        pglDeleteFramebuffers(1, &spotShadowFbo_);
        spotShadowFbo_ = 0;
    }
    if (spotShadowTex_ != 0) {
        glDeleteTextures(1, &spotShadowTex_);
        spotShadowTex_ = 0;
    }
    surfaceTextures_.shutdown();
    // Compiled shaders stay cached process-wide across matches (freed cleanly in
    // LightingSystem::releaseProcessCache() before CloseWindow()).
    depthOnlyShader_ = Shader{};
    instancedShader_ = Shader{};
    shader_ = Shader{};
}

namespace {
struct CachedLightingShaders {
    Shader mainShader{};
    Shader depthOnlyShader{};
    Shader instancedShader{};
    int lightCapacity = 0;
    int blockSize = 16384;
    bool valid = false;
};
CachedLightingShaders gCachedLightingShaders{};
}  // namespace

void LightingSystem::releaseProcessCache() {
    flushAllDeferredMeshUnloads();
    SurfaceTextures::releaseProcessCache();
    if (gCachedLightingShaders.depthOnlyShader.id != 0) {
        UnloadShader(gCachedLightingShaders.depthOnlyShader);
        gCachedLightingShaders.depthOnlyShader = Shader{};
    }
    if (gCachedLightingShaders.instancedShader.id != 0) {
        UnloadShader(gCachedLightingShaders.instancedShader);
        gCachedLightingShaders.instancedShader = Shader{};
    }
    if (gCachedLightingShaders.mainShader.id != 0) {
        UnloadShader(gCachedLightingShaders.mainShader);
        gCachedLightingShaders.mainShader = Shader{};
    }
    gCachedLightingShaders.lightCapacity = 0;
    gCachedLightingShaders.valid = false;
}

void LightingSystem::init() {
    // The GL context is current here (created by InitWindow in main), so the
    // core GL 3.3 entry points resolve now and stay valid for the process.
    resolveLightGlProcs();

    // The shader paths are working-directory sensitive: launching the
    // executable from build/ (double-click, VS default) used to miss
    // src/shaders entirely, and raylib then silently falls back to its
    // default shader - which renders the whole map fullbright and breaks
    // every material draw (the first-person viewmodel arms among them).
    // Probe a few candidates so any launch directory finds the real files.
    const char* vsCandidates[] = {"src/shaders/lighting.vs",
                                  "shaders/lighting.vs",
                                  "../src/shaders/lighting.vs",
                                  "cpp/src/shaders/lighting.vs"};
    const char* fsCandidates[] = {"src/shaders/lighting.fs",
                                  "shaders/lighting.fs",
                                  "../src/shaders/lighting.fs",
                                  "cpp/src/shaders/lighting.fs"};
    const char* vsPath = vsCandidates[0];
    const char* fsPath = fsCandidates[0];
    for (const char* candidate : vsCandidates) {
        if (FileExists(candidate)) {
            vsPath = candidate;
            break;
        }
    }
    for (const char* candidate : fsCandidates) {
        if (FileExists(candidate)) {
            fsPath = candidate;
            break;
        }
    }

    // GPU uniform-block budget: capacity = how many 64-byte std140 light
    // records fit in the largest uniform block the driver allows. Uniform
    // blocks bypass the fragment-uniform component ceiling that capped the
    // old packed uniform arrays at 256 lights (glGetIntegerv is declared at
    // file scope; opengl32 is linked and the context exists by the time init
    // runs).
    constexpr int kLightBytes = kLightStrideFloats * static_cast<int>(sizeof(float));
    int blockSize = 16384;  // GL 3.3 spec minimum
    if (gCachedLightingShaders.valid && gCachedLightingShaders.mainShader.id != 0) {
        shader_ = gCachedLightingShaders.mainShader;
        lightCapacity_ = gCachedLightingShaders.lightCapacity;
        blockSize = gCachedLightingShaders.blockSize;
    } else {
        glGetIntegerv(kGlMaxUniformBlockSize, &blockSize);
        if (blockSize <= 0) blockSize = 16384;

        // Compile at the largest capacity the block allows, halving on failure.
        int capacity = std::clamp(std::max(blockSize / kLightBytes, 64), kMinPointLights,
                                  kMaxPointLightsHard);
        Shader candidate{};
        bool adopted = false;
        while (capacity >= kMinPointLights) {
            candidate = buildLightingShader(vsPath, fsPath, capacity);
            if (candidate.id != 0) {
                adopted = true;
                break;
            }
            TraceLog(LOG_WARNING,
                     "LIGHTING: shader failed at %d lights; retrying smaller", capacity);
            capacity /= 2;
        }
        if (!adopted) {
            TraceLog(LOG_ERROR,
                     "LIGHTING: no working light capacity (%d..%d) - keeping last attempt",
                     kMinPointLights, capacity);
        }
        shader_ = candidate;
        lightCapacity_ = std::max(kMinPointLights, capacity);
        if (shader_.id != 0) {
            gCachedLightingShaders.mainShader = shader_;
            gCachedLightingShaders.lightCapacity = lightCapacity_;
            gCachedLightingShaders.blockSize = blockSize;
            gCachedLightingShaders.valid = true;
        }
    }

    surfaceTextures_.init();
    ready_ = shader_.id != 0;
    if (!ready_) return;
    cacheUniformLocations();

    // Bind the light block to binding point 0 and create the backing buffer,
    // sized for the full compiled capacity; each frame uploads only the
    // active prefix. glBindBufferBase also leaves the buffer on the generic
    // target, so beginLighting's glBufferSubData hits it directly.
    const unsigned int blockIndex = pglGetUniformBlockIndex(shader_.id, "LightBlock");
    pglUniformBlockBinding(shader_.id, blockIndex, kLightBlockBinding);
    pglGenBuffers(1, &lightUbo_);
    pglBindBuffer(kGlUniformBuffer, lightUbo_);
    pglBufferData(kGlUniformBuffer,
                  static_cast<ptrdiff_t>(lightCapacity_) * kLightBytes, nullptr,
                  kGlStreamDraw);
    pglBindBuffer(kGlUniformBuffer, 0);
    pglBindBufferBase(kGlUniformBuffer, kLightBlockBinding, lightUbo_);
    uploadScratch_.resize(static_cast<size_t>(lightCapacity_) * kLightStrideFloats);

    // Optional screen-space tiled light culling UBO (12x8 tiles x 32 slots =
    // 12672 bytes). Falls back gracefully to full-list loop if unavailable.
    const unsigned int tileBlockIndex =
        pglGetUniformBlockIndex(shader_.id, "LightTileBlock");
    constexpr int kTileInts = kTileCount + kTileCount * kMaxLightsPerTile;
    constexpr int kTileBytes = kTileInts * static_cast<int>(sizeof(int));
    if (tileBlockIndex != kGlInvalidIndex) {
        int reportedTileBytes = 0;
        pglGetActiveUniformBlockiv(shader_.id, tileBlockIndex,
                                  kGlUniformBlockDataSize, &reportedTileBytes);
        if (reportedTileBytes == kTileBytes) {
            pglUniformBlockBinding(shader_.id, tileBlockIndex, kTileBlockBinding);
            pglGenBuffers(1, &tileUbo_);
            pglBindBuffer(kGlUniformBuffer, tileUbo_);
            pglBufferData(kGlUniformBuffer, kTileBytes, nullptr, kGlStreamDraw);
            pglBindBuffer(kGlUniformBuffer, 0);
            pglBindBufferBase(kGlUniformBuffer, kTileBlockBinding, tileUbo_);
            tileUploadScratch_.assign(static_cast<size_t>(kTileInts), 0);
            tiledLightingReady_ = true;
        }
    }

    // Physically based defaults shared by geometry that does not override them.
    setMaterial(0.0f, 0.9f, 1.0f);

    SetShaderValue(shader_, ambientLoc_ != -1 ? ambientLoc_
                                              : GetShaderLocation(shader_, "ambientColor"),
                   &ambientColor_.x, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader_, ambientIntensityLoc_, &ambientIntensity_,
                   SHADER_UNIFORM_FLOAT);

    // Fog is static: black (the sky color), clear at kFogStart and fully
    // opaque at kFogEnd. Set once; every pass shares this shader program.
    const float fogColor[3] = {0.0f, 0.0f, 0.0f};
    SetShaderValue(shader_, fogColorLoc_, fogColor, SHADER_UNIFORM_VEC3);
    SetShaderValue(shader_, fogStartLoc_, &kFogStart, SHADER_UNIFORM_FLOAT);
    SetShaderValue(shader_, fogEndLoc_, &kFogEnd, SHADER_UNIFORM_FLOAT);
    // Static sampler texture-unit bindings (constant 0 and 1 across all frames).
    if (diffuseMapLoc_ != -1) {
        const int textureUnit = 0;
        SetShaderValue(shader_, diffuseMapLoc_, &textureUnit, SHADER_UNIFORM_INT);
    }
    if (normalMapLoc_ != -1) {
        const int normalUnit = 1;
        SetShaderValue(shader_, normalMapLoc_, &normalUnit, SHADER_UNIFORM_INT);
    }

    // Hardware Depth-Only Z-Prepass shader (cached process-wide across matches).
    if (gCachedLightingShaders.depthOnlyShader.id != 0) {
        depthOnlyShader_ = gCachedLightingShaders.depthOnlyShader;
    } else {
        depthOnlyShader_ = LoadShaderFromMemory(kDepthOnlyVs, kDepthOnlyFs);
        if (depthOnlyShader_.id != 0) {
            gCachedLightingShaders.depthOnlyShader = depthOnlyShader_;
        }
    }
    if (depthOnlyShader_.id != 0) {
        depthMatModelLoc_ = GetShaderLocation(depthOnlyShader_, "matModel");
        depthMatViewLoc_ = GetShaderLocation(depthOnlyShader_, "matView");
        depthMatProjLoc_ = GetShaderLocation(depthOnlyShader_, "matProjection");
        depthOnlyReady_ = (depthMatModelLoc_ != -1 && depthMatViewLoc_ != -1 &&
                           depthMatProjLoc_ != -1 && matModelLoc_ != -1 &&
                           matViewLoc_ != -1 && matProjLoc_ != -1);
    }

    // Real-time 1024x1024 depth shadow atlas (3x3 tiles of 340x340) + std140 UBO
    // for blocking robot cone spotlights against buildings, walls, and pillars.
    constexpr int kSpotShadowFloats = kMaxSpotShadows * 16 + kMaxSpotShadows * 4;
    constexpr int kSpotShadowBytes = kSpotShadowFloats * static_cast<int>(sizeof(float));
    if (depthOnlyReady_ && pglGenFramebuffers != nullptr &&
        pglBindFramebuffer != nullptr && pglFramebufferTexture2D != nullptr &&
        pglCheckFramebufferStatus != nullptr) {
        const unsigned int shadowBlockIdx =
            pglGetUniformBlockIndex(shader_.id, "SpotShadowBlock");
        int reportedShadowBytes = 0;
        if (shadowBlockIdx != kGlInvalidIndex) {
            pglGetActiveUniformBlockiv(shader_.id, shadowBlockIdx,
                                      kGlUniformBlockDataSize, &reportedShadowBytes);
        }
        if (shadowBlockIdx != kGlInvalidIndex && reportedShadowBytes == kSpotShadowBytes) {
            glGenTextures(1, &spotShadowTex_);
            glBindTexture(kGlTexture2D, spotShadowTex_);
            glTexImage2D(kGlTexture2D, 0, static_cast<int>(kGlDepthComponent24),
                         kSpotShadowAtlasSize, kSpotShadowAtlasSize, 0,
                         kGlDepthComponent, kGlUnsignedInt, nullptr);
            // Hardware 2x2 PCF comparison sampling (sampler2DShadow in lighting.fs).
            glTexParameteri(kGlTexture2D, kGlTextureMinFilter, kGlLinear);
            glTexParameteri(kGlTexture2D, kGlTextureMagFilter, kGlLinear);
            glTexParameteri(kGlTexture2D, kGlTextureCompareMode, kGlCompareRefToTexture);
            glTexParameteri(kGlTexture2D, kGlTextureCompareFunc, static_cast<int>(kGlLequal));
            glTexParameteri(kGlTexture2D, kGlTextureWrapS, kGlClampToEdge);
            glTexParameteri(kGlTexture2D, kGlTextureWrapT, kGlClampToEdge);
            glBindTexture(kGlTexture2D, 0);

            pglGenFramebuffers(1, &spotShadowFbo_);
            pglBindFramebuffer(kGlFramebuffer, spotShadowFbo_);
            pglFramebufferTexture2D(kGlFramebuffer, kGlDepthAttachment, kGlTexture2D,
                                    spotShadowTex_, 0);
            glDrawBuffer(kGlNone);
            glReadBuffer(kGlNone);
            const unsigned int fbStatus = pglCheckFramebufferStatus(kGlFramebuffer);
            pglBindFramebuffer(kGlFramebuffer, 0);

            if (fbStatus == kGlFramebufferComplete) {
                pglUniformBlockBinding(shader_.id, shadowBlockIdx, kSpotShadowBlockBinding);
                pglGenBuffers(1, &spotShadowUbo_);
                pglBindBuffer(kGlUniformBuffer, spotShadowUbo_);
                pglBufferData(kGlUniformBuffer, kSpotShadowBytes, nullptr, kGlStreamDraw);
                pglBindBuffer(kGlUniformBuffer, 0);
                pglBindBufferBase(kGlUniformBuffer, kSpotShadowBlockBinding, spotShadowUbo_);
                spotShadowUploadScratch_.assign(static_cast<size_t>(kSpotShadowFloats), 0.0f);

                if (pglGenVertexArrays != nullptr && pglBindVertexArray != nullptr &&
                    pglEnableVertexAttribArray != nullptr && pglVertexAttribPointer != nullptr) {
                    pglGenVertexArrays(1, &shadowDynVao_);
                    pglGenBuffers(1, &shadowDynVbo_);
                    pglBindVertexArray(shadowDynVao_);
                    pglBindBuffer(kGlArrayBuffer, shadowDynVbo_);
                    pglEnableVertexAttribArray(0);
                    pglVertexAttribPointer(0, 3, kGlFloat, 0,
                                           static_cast<int>(3 * sizeof(float)), nullptr);
                    pglBindVertexArray(0);
                    pglBindBuffer(kGlArrayBuffer, 0);
                }

                if (spotShadowMapLoc_ != -1) {
                    const int shadowUnit = 2;
                    SetShaderValue(shader_, spotShadowMapLoc_, &shadowUnit, SHADER_UNIFORM_INT);
                }
                if (spotShadowTexelLoc_ != -1) {
                    const float texel[2] = {
                        1.0f / static_cast<float>(kSpotShadowAtlasSize),
                        1.0f / static_cast<float>(kSpotShadowAtlasSize)};
                    SetShaderValue(shader_, spotShadowTexelLoc_, texel, SHADER_UNIFORM_VEC2);
                }
                if (useSpotShadowsLoc_ != -1) {
                    const int off = 0;
                    SetShaderValue(shader_, useSpotShadowsLoc_, &off, SHADER_UNIFORM_INT);
                }
                spotShadowReady_ = true;
            } else {
                pglDeleteFramebuffers(1, &spotShadowFbo_);
                spotShadowFbo_ = 0;
                glDeleteTextures(1, &spotShadowTex_);
                spotShadowTex_ = 0;
            }
        }
    }

    // Optional GPU-instanced variant sharing lighting.fs + LightBlock/TileBlock
    // for drawing hundreds of sculpted low-poly street props in <= 6 draw calls.
    const char* instVsCandidates[] = {"src/shaders/lighting_instanced.vs",
                                      "shaders/lighting_instanced.vs",
                                      "../src/shaders/lighting_instanced.vs",
                                      "cpp/src/shaders/lighting_instanced.vs"};
    const char* instVsPath = nullptr;
    for (const char* candidate : instVsCandidates) {
        if (FileExists(candidate)) {
            instVsPath = candidate;
            break;
        }
    }
    if (gCachedLightingShaders.instancedShader.id != 0) {
        instancedShader_ = gCachedLightingShaders.instancedShader;
    } else if (instVsPath != nullptr) {
        instancedShader_ = buildLightingShader(instVsPath, fsPath, lightCapacity_);
        if (instancedShader_.id != 0) {
            gCachedLightingShaders.instancedShader = instancedShader_;
        }
    }
    if (instancedShader_.id != 0) {
        {
            const int instTransformLoc =
                GetShaderLocationAttrib(instancedShader_, "instanceTransform");
            if (instTransformLoc != -1) {
                instTransformLoc_ = instTransformLoc;
                instancedShader_.locs[SHADER_LOC_MATRIX_MODEL] = instTransformLoc;
                instMatViewLoc_ = GetShaderLocation(instancedShader_, "matView");
                instMatProjLoc_ = GetShaderLocation(instancedShader_, "matProjection");
                instColDiffuseLoc_ = GetShaderLocation(instancedShader_, "colDiffuse");
                instancedShader_.locs[SHADER_LOC_MATRIX_VIEW] = instMatViewLoc_;
                instancedShader_.locs[SHADER_LOC_MATRIX_PROJECTION] = instMatProjLoc_;
                if (instancedVbo_ == 0 && pglGenBuffers != nullptr) {
                    pglGenBuffers(1, &instancedVbo_);
                }
                instViewPosLoc_ = GetShaderLocation(instancedShader_, "viewPos");
                instNumLightsLoc_ = GetShaderLocation(instancedShader_, "numPointLights");
                instUseVertexColorLoc_ = GetShaderLocation(instancedShader_, "useVertexColor");
                instMetallicLoc_ = GetShaderLocation(instancedShader_, "metallic");
                instRoughnessLoc_ = GetShaderLocation(instancedShader_, "roughness");
                instAoLoc_ = GetShaderLocation(instancedShader_, "ao");
                instDiffuseMapLoc_ = GetShaderLocation(instancedShader_, "texture0");
                if (instDiffuseMapLoc_ != -1) {
                    instancedShader_.locs[SHADER_LOC_MAP_DIFFUSE] = instDiffuseMapLoc_;
                }
                instNormalMapLoc_ = GetShaderLocation(instancedShader_, "normalMap");
                instUseNormalMapLoc_ = GetShaderLocation(instancedShader_, "useNormalMap");
                instNormalStrengthLoc_ = GetShaderLocation(instancedShader_, "normalStrength");
                instInvScreenSizeLoc_ = GetShaderLocation(instancedShader_, "invScreenSize");
                instUseTiledLightsLoc_ = GetShaderLocation(instancedShader_, "useTiledLights");
                instSpotShadowMapLoc_ = GetShaderLocation(instancedShader_, "spotShadowAtlas");
                instUseSpotShadowsLoc_ = GetShaderLocation(instancedShader_, "useSpotShadows");
                instSpotShadowTexelLoc_ = GetShaderLocation(instancedShader_, "spotShadowTexelSize");

                // Bind LightBlock (0), LightTileBlock (1), and SpotShadowBlock (2).
                const unsigned int iLightIdx =
                    pglGetUniformBlockIndex(instancedShader_.id, "LightBlock");
                if (iLightIdx != kGlInvalidIndex) {
                    pglUniformBlockBinding(instancedShader_.id, iLightIdx, kLightBlockBinding);
                }
                if (tiledLightingReady_) {
                    const unsigned int iTileIdx =
                        pglGetUniformBlockIndex(instancedShader_.id, "LightTileBlock");
                    if (iTileIdx != kGlInvalidIndex) {
                        pglUniformBlockBinding(instancedShader_.id, iTileIdx, kTileBlockBinding);
                    }
                }
                if (spotShadowReady_) {
                    const unsigned int iShadIdx =
                        pglGetUniformBlockIndex(instancedShader_.id, "SpotShadowBlock");
                    if (iShadIdx != kGlInvalidIndex) {
                        pglUniformBlockBinding(instancedShader_.id, iShadIdx, kSpotShadowBlockBinding);
                    }
                }
                // Static uniforms (ambient, fog, texture slots, vertex color mode)
                const int tex0 = 0;
                const int tex1 = 1;
                const int tex2 = 2;
                const int vCol = 1;
                if (instDiffuseMapLoc_ != -1) {
                    SetShaderValue(instancedShader_, instDiffuseMapLoc_, &tex0, SHADER_UNIFORM_INT);
                }
                if (instNormalMapLoc_ != -1) {
                    SetShaderValue(instancedShader_, instNormalMapLoc_, &tex1, SHADER_UNIFORM_INT);
                }
                if (instSpotShadowMapLoc_ != -1) {
                    SetShaderValue(instancedShader_, instSpotShadowMapLoc_, &tex2, SHADER_UNIFORM_INT);
                }
                if (instSpotShadowTexelLoc_ != -1) {
                    const float texel[2] = {
                        1.0f / static_cast<float>(kSpotShadowAtlasSize),
                        1.0f / static_cast<float>(kSpotShadowAtlasSize)};
                    SetShaderValue(instancedShader_, instSpotShadowTexelLoc_, texel, SHADER_UNIFORM_VEC2);
                }
                if (instUseSpotShadowsLoc_ != -1) {
                    const int off = 0;
                    SetShaderValue(instancedShader_, instUseSpotShadowsLoc_, &off, SHADER_UNIFORM_INT);
                }
                if (instUseVertexColorLoc_ != -1) {
                    SetShaderValue(instancedShader_, instUseVertexColorLoc_, &vCol, SHADER_UNIFORM_INT);
                }
                const int iAmb = GetShaderLocation(instancedShader_, "ambientColor");
                const int iAmbI = GetShaderLocation(instancedShader_, "ambientIntensity");
                const int iFogC = GetShaderLocation(instancedShader_, "fogColor");
                const int iFogS = GetShaderLocation(instancedShader_, "fogStart");
                const int iFogE = GetShaderLocation(instancedShader_, "fogEnd");
                if (iAmb != -1) SetShaderValue(instancedShader_, iAmb, &ambientColor_.x, SHADER_UNIFORM_VEC3);
                if (iAmbI != -1) SetShaderValue(instancedShader_, iAmbI, &ambientIntensity_, SHADER_UNIFORM_FLOAT);
                if (iFogC != -1) SetShaderValue(instancedShader_, iFogC, fogColor, SHADER_UNIFORM_VEC3);
                if (iFogS != -1) SetShaderValue(instancedShader_, iFogS, &kFogStart, SHADER_UNIFORM_FLOAT);
                if (iFogE != -1) SetShaderValue(instancedShader_, iFogE, &kFogEnd, SHADER_UNIFORM_FLOAT);
                instancedReady_ = true;
            }
        }
    }

    TraceLog(LOG_INFO,
             "LIGHTING: PBR point-light system initialized, capacity %d lights "
             "(uniform block %d bytes, tiled=%d, zprepass=%d, spotShadow=%d, instanced=%d, dark ambient)",
             lightCapacity_, blockSize, tiledLightingReady_ ? 1 : 0,
             depthOnlyReady_ ? 1 : 0, spotShadowReady_ ? 1 : 0, instancedReady_ ? 1 : 0);
}

Shader LightingSystem::buildLightingShader(const char* vsPath, const char* fsPath,
                                           int capacity) const {
    char* vsText = LoadFileText(vsPath);
    char* fsText = LoadFileText(fsPath);
    if (vsText == nullptr || fsText == nullptr) {
        TraceLog(LOG_ERROR, "LIGHTING: shader source missing (%s / %s)", vsPath, fsPath);
        if (vsText != nullptr) UnloadFileText(vsText);
        if (fsText != nullptr) UnloadFileText(fsText);
        return Shader{};
    }

    // Rewrite the MAX_POINT_LIGHTS define to the requested capacity.
    const char* marker = "#define MAX_POINT_LIGHTS";
    const char* found = std::strstr(fsText, marker);
    if (found == nullptr) {
        TraceLog(LOG_ERROR, "LIGHTING: %s has no MAX_POINT_LIGHTS define", fsPath);
        UnloadFileText(vsText);
        UnloadFileText(fsText);
        return Shader{};
    }
    const char* lineEnd = std::strchr(found, '\n');
    if (lineEnd == nullptr) lineEnd = found + std::strlen(found);
    const size_t prefixLen = static_cast<size_t>(found - fsText);
    const size_t suffixLen = static_cast<size_t>(std::strlen(lineEnd));
    char* built = static_cast<char*>(RL_MALLOC(prefixLen + 64 + suffixLen + 1));
    std::memcpy(built, fsText, prefixLen);
    const int written =
        std::snprintf(built + prefixLen, 64, "#define MAX_POINT_LIGHTS %d", capacity);
    std::memcpy(built + prefixLen + written, lineEnd, suffixLen + 1);

    Shader shader = LoadShaderFromMemory(vsText, built);

    // Validate: a broken program OR raylib's silent default-shader fallback
    // must both fail here, so the caller retries smaller instead of
    // rendering the map fullbright. The light block must resolve at exactly
    // the compiled capacity's std140 size (4 x vec4 per record).
    bool valid = shader.id != 0 &&
                 GetShaderLocation(shader, "viewPos") != -1 &&
                 GetShaderLocation(shader, "numPointLights") != -1;
    if (valid) {
        const unsigned int blockIndex =
            pglGetUniformBlockIndex(shader.id, "LightBlock");
        if (blockIndex == kGlInvalidIndex) {
            valid = false;
        } else {
            int blockSize = 0;
            pglGetActiveUniformBlockiv(shader.id, blockIndex,
                                      kGlUniformBlockDataSize, &blockSize);
            valid = blockSize ==
                    capacity * kLightStrideFloats * static_cast<int>(sizeof(float));
            if (valid) {
                pglUniformBlockBinding(shader.id, blockIndex, kLightBlockBinding);
            }
        }
    }
    if (!valid) {
        if (shader.id != 0) UnloadShader(shader);
        shader = Shader{};
    }

    RL_FREE(built);
    UnloadFileText(vsText);
    UnloadFileText(fsText);
    return shader;
}

void LightingSystem::cacheUniformLocations() {
    viewPosLoc_ = GetShaderLocation(shader_, "viewPos");
    numLightsLoc_ = GetShaderLocation(shader_, "numPointLights");
    useVertexColorLoc_ = GetShaderLocation(shader_, "useVertexColor");
    matModelLoc_ = GetShaderLocation(shader_, "matModel");
    matViewLoc_ = GetShaderLocation(shader_, "matView");
    matProjLoc_ = GetShaderLocation(shader_, "matProjection");
    colDiffuseLoc_ = GetShaderLocation(shader_, "colDiffuse");
    ambientLoc_ = GetShaderLocation(shader_, "ambientColor");
    ambientIntensityLoc_ = GetShaderLocation(shader_, "ambientIntensity");
    metallicLoc_ = GetShaderLocation(shader_, "metallic");
    roughnessLoc_ = GetShaderLocation(shader_, "roughness");
    aoLoc_ = GetShaderLocation(shader_, "ao");
    diffuseMapLoc_ = GetShaderLocation(shader_, "texture0");
    if (diffuseMapLoc_ != -1) shader_.locs[SHADER_LOC_MAP_DIFFUSE] = diffuseMapLoc_;
    normalMapLoc_ = GetShaderLocation(shader_, "normalMap");
    useNormalMapLoc_ = GetShaderLocation(shader_, "useNormalMap");
    normalStrengthLoc_ = GetShaderLocation(shader_, "normalStrength");
    fogColorLoc_ = GetShaderLocation(shader_, "fogColor");
    fogStartLoc_ = GetShaderLocation(shader_, "fogStart");
    fogEndLoc_ = GetShaderLocation(shader_, "fogEnd");
    invScreenSizeLoc_ = GetShaderLocation(shader_, "invScreenSize");
    useTiledLightsLoc_ = GetShaderLocation(shader_, "useTiledLights");
    spotShadowMapLoc_ = GetShaderLocation(shader_, "spotShadowAtlas");
    useSpotShadowsLoc_ = GetShaderLocation(shader_, "useSpotShadows");
    spotShadowTexelLoc_ = GetShaderLocation(shader_, "spotShadowTexelSize");
}

int LightingSystem::beginShadowAtlasPass(const Camera3D& camera,
                                         const geom::Frustum* camFrustum,
                                         bool skipOutdoorLights,
                                         uint64_t worldRevision,
                                         const DirtyBounds* dirtyBounds,
                                         int dirtyBoundsCount,
                                         bool forceAllDirty) const {
    activeSpotShadowCount_ = 0;
    lastRenderedShadowSlots_ = 0;
    shadowPassActive_ = false;
    activeShadowSlotRadius_ = kFogEnd;
    for (int s = 0; s < kMaxSpotShadows; ++s) {
        spotShadowNeedsRender_[s] = false;
        spotShadowSlots_[s].lightId = -1;
    }
    if (!ready_ || !spotShadowReady_ || spotShadowFbo_ == 0 || !depthOnlyReady_) return 0;

    ++shadowFrameCounter_;
    const bool revChanged = (worldRevision != lastShadowWorldRevision_);
    lastShadowWorldRevision_ = worldRevision;
    // Mark only affected tiles dirty (KEEP valid = true so cached shadow maps
    // stay usable while AI slots refresh smoothly within the 2-tile/frame cap
    // instead of triggering a 9-tile synchronous frame spike!).
    if (forceAllDirty || (revChanged && dirtyBounds == nullptr && dirtyBoundsCount == 0)) {
        for (int s = 0; s < kMaxSpotShadows; ++s) {
            if (cachedShadowTiles_[s].valid) cachedShadowTiles_[s].dirty = true;
        }
    } else if (dirtyBounds != nullptr && dirtyBoundsCount > 0) {
        for (int s = 0; s < kMaxSpotShadows; ++s) {
            if (!cachedShadowTiles_[s].valid) continue;
            const CachedShadowTile& tile = cachedShadowTiles_[s];
            const Vector3 coneC = Vector3Add(
                tile.origin, Vector3Scale(tile.direction, tile.radius * 0.5f));
            const float coneR = tile.radius * 0.58f + 4.0f;
            for (int d = 0; d < dirtyBoundsCount; ++d) {
                const DirtyBounds& db = dirtyBounds[d];
                const Vector3 clamped{
                    std::clamp(coneC.x, db.min.x, db.max.x),
                    std::clamp(coneC.y, db.min.y, db.max.y),
                    std::clamp(coneC.z, db.min.z, db.max.z)};
                if (Vector3DistanceSqr(coneC, clamped) <= coneR * coneR) {
                    cachedShadowTiles_[s].dirty = true;
                    break;
                }
            }
        }
    }

    const float aspect =
        static_cast<float>(std::max(1, GetScreenWidth())) /
        static_cast<float>(std::max(1, GetScreenHeight()));
    const geom::Frustum localFrustum =
        camFrustum != nullptr ? *camFrustum : geom::Frustum::fromCamera(camera, aspect);
    const geom::Frustum& frustum = camFrustum != nullptr ? *camFrustum : localFrustum;

    struct ShadowCandidate {
        const PointLight* light = nullptr;
        float distToCam = 0.0f;
        float sortKey = 0.0f;
    };
    ShadowCandidate cands[kMaxPointLightsHard];
    int candCount = 0;
    for (const PointLight& light : pointLights_) {
        if (!light.active || !light.castsShadow) continue;
        if (light.spotCosOuter <= 0.2f || light.radius <= 1.0f) continue;
        if (skipOutdoorLights && !light.reserved && light.position.y > 0.5f) continue;
        const Vector3 cullCenter = Vector3Add(
            light.position, Vector3Scale(light.spotDirection, light.radius * 0.5f));
        const float cullRadius = light.radius * 0.58f + 2.0f;
        const float maxReach = kFogEnd + cullRadius;
        if (Vector3DistanceSqr(camera.position, cullCenter) > maxReach * maxReach) continue;
        if (!frustum.intersectsSphere(cullCenter, cullRadius)) continue;
        const float dist = Vector3Distance(camera.position, light.position);
        const float key = (light.reserved ? -2000.0f : 0.0f) + dist;
        if (candCount < kMaxPointLightsHard) {
            cands[candCount++] = ShadowCandidate{&light, dist, key};
        }
    }
    if (candCount == 0) return 0;

    std::sort(cands, cands + candCount,
              [](const ShadowCandidate& a, const ShadowCandidate& b) {
                  return a.sortKey < b.sortKey;
              });
    const int count = std::min(candCount, kMaxSpotShadows);

    // Persistent tile assignment: keep each active light in its existing atlas
    // tile whenever possible so stationary lights reuse their cached depth map
    // with zero re-rendering, and assign newly visible lights to free tiles.
    const ShadowCandidate* slotAssigned[kMaxSpotShadows]{};
    bool candAssigned[kMaxSpotShadows]{};
    for (int c = 0; c < count; ++c) {
        const int lid = cands[c].light->id;
        for (int s = 0; s < kMaxSpotShadows; ++s) {
            if (slotAssigned[s] == nullptr && cachedShadowTiles_[s].valid &&
                cachedShadowTiles_[s].lightId == lid) {
                slotAssigned[s] = &cands[c];
                candAssigned[c] = true;
                break;
            }
        }
    }
    for (int c = 0; c < count; ++c) {
        if (candAssigned[c]) continue;
        for (int s = 0; s < kMaxSpotShadows; ++s) {
            if (slotAssigned[s] == nullptr) {
                slotAssigned[s] = &cands[c];
                candAssigned[c] = true;
                break;
            }
        }
    }

    constexpr int kGrid = 3;
    const float invAtlas = 1.0f / static_cast<float>(kSpotShadowAtlasSize);
    const float tileUv = static_cast<float>(kSpotShadowTileSize) * invAtlas;
    float* vpOut = spotShadowUploadScratch_.data();
    float* rectOut = vpOut + kMaxSpotShadows * 16;

    // Identify which slots MUST refresh immediately (new/invalid tile, or
    // player/close spotlight <= 24u that moved/rotated) vs staggered AI slots
    // (capped at 2 AI tile re-renders per frame, stalest/closest first).
    struct StaggerCandidate {
        int slot = -1;
        uint64_t age = 0u;
        float dist = 0.0f;
    };
    StaggerCandidate aiDirty[kMaxSpotShadows]{};
    int aiDirtyCount = 0;
    int maxUsedSlot = -1;

    for (int s = 0; s < kMaxSpotShadows; ++s) {
        if (slotAssigned[s] == nullptr) {
            cachedShadowTiles_[s].valid = false;
            cachedShadowTiles_[s].lightId = -1;
            continue;
        }
        maxUsedSlot = s;
        const ShadowCandidate& sc = *slotAssigned[s];
        const PointLight& light = *sc.light;
        const Vector3 dir = Vector3Normalize(light.spotDirection);
        const CachedShadowTile& prev = cachedShadowTiles_[s];
        const bool sameLight = prev.valid && prev.lightId == light.id;
        const float posDeltaSq =
            sameLight ? Vector3DistanceSqr(light.position, prev.origin) : 1e9f;
        const float dirDot =
            sameLight ? Vector3DotProduct(dir, prev.direction) : -1.0f;
        const float radDelta =
            sameLight ? std::fabs(light.radius - prev.radius) : 1e9f;
        const uint64_t age =
            sameLight ? (shadowFrameCounter_ - prev.lastRenderFrame) : 999u;

        // Player / very close headlights refresh at full 60 Hz whenever moved/aimed/dirty.
        const bool isHighPriority = (sc.distToCam <= 24.0f);
        bool renderNow = false;
        if (!sameLight || radDelta > 0.25f) {
            renderNow = true;
        } else if (isHighPriority) {
            renderNow = prev.dirty || (posDeltaSq > 0.04f * 0.04f) || (dirDot < 0.99985f);
        } else {
            const bool aiMoved =
                prev.dirty || (posDeltaSq > 0.35f * 0.35f) || (dirDot < 0.9965f) || (age >= 10u);
            if (aiMoved) {
                aiDirty[aiDirtyCount++] =
                    StaggerCandidate{s, prev.dirty ? (age + 32u) : age, sc.distToCam};
            }
        }
        spotShadowNeedsRender_[s] = renderNow;
    }

    // Stagger distant AI shadow refreshes to at most 2 tiles per frame (stalest
    // & closest first) so heavy multi-robot brawls never run 9 shadow passes/frame.
    if (aiDirtyCount > 0) {
        std::sort(aiDirty, aiDirty + aiDirtyCount,
                  [](const StaggerCandidate& a, const StaggerCandidate& b) {
                      if (a.age != b.age) return a.age > b.age;
                      return a.dist < b.dist;
                  });
        constexpr int kMaxStaggeredAiPerFrame = 2;
        const int allow = std::min(aiDirtyCount, kMaxStaggeredAiPerFrame);
        for (int i = 0; i < allow; ++i) {
            spotShadowNeedsRender_[aiDirty[i].slot] = true;
        }
    }

    int anyToRender = 0;
    for (int s = 0; s <= maxUsedSlot; ++s) {
        if (slotAssigned[s] == nullptr) continue;
        const PointLight& light = *slotAssigned[s]->light;
        const bool willRender = spotShadowNeedsRender_[s];
        // Use the light's CURRENT pose if rendering this frame, or its CACHED
        // pose if reusing its depth tile so shadow projection matches the tile!
        const Vector3 usePos = willRender ? light.position : cachedShadowTiles_[s].origin;
        const Vector3 useDir =
            willRender ? Vector3Normalize(light.spotDirection) : cachedShadowTiles_[s].direction;
        const float useRad = willRender ? light.radius : cachedShadowTiles_[s].radius;

        const Vector3 up = std::fabs(useDir.y) > 0.96f ? Vector3{1.0f, 0.0f, 0.0f}
                                                       : Vector3{0.0f, 1.0f, 0.0f};
        const float halfAngle = std::acos(std::clamp(light.spotCosOuter, 0.2f, 0.998f));
        const float fovY = std::clamp(halfAngle * 2.0f + 0.07f, 0.25f, 2.35f);
        const float zNear = 0.65f;
        const float zFar = std::max(4.0f, useRad + 1.0f);
        const Matrix view = MatrixLookAt(usePos, Vector3Add(usePos, useDir), up);
        const Matrix proj = MatrixPerspective(fovY, 1.0f, zNear, zFar);
        const Matrix vp = MatrixMultiply(view, proj);

        spotShadowView_[s] = view;
        spotShadowProj_[s] = proj;
        SpotShadowSlotInfo& info = spotShadowSlots_[s];
        info.lightId = light.id;
        info.origin = usePos;
        info.direction = useDir;
        info.radius = useRad;
        info.frustum = geom::Frustum::fromViewProj(vp);

        if (willRender) {
            cachedShadowTiles_[s] = CachedShadowTile{
                light.id, usePos, useDir, useRad, shadowFrameCounter_, true, false};
            ++anyToRender;
        }

        const float16 colMajor = MatrixToFloatV(vp);
        std::memcpy(vpOut + static_cast<size_t>(s) * 16u, colMajor.v, 16u * sizeof(float));

        const int col = s % kGrid;
        const int row = s / kGrid;
        rectOut[s * 4 + 0] = static_cast<float>(col * kSpotShadowTileSize) * invAtlas;
        rectOut[s * 4 + 1] = static_cast<float>(row * kSpotShadowTileSize) * invAtlas;
        rectOut[s * 4 + 2] = tileUv;
        rectOut[s * 4 + 3] = tileUv;
    }

    activeSpotShadowCount_ = maxUsedSlot + 1;
    lastRenderedShadowSlots_ = anyToRender;
    if (anyToRender == 0) {
        // Every active shadow tile is already up-to-date: skip binding the FBO completely!
        return activeSpotShadowCount_;
    }

    shadowPassActive_ = true;
    shadowStaticMeshes_.clear();
    pendingShadowCubes_.clear();

    rlDrawRenderBatchActive();
    pglBindFramebuffer(kGlFramebuffer, spotShadowFbo_);
    glColorMask(0, 0, 0, 0);
    glEnable(kGlDepthTest);
    glEnable(kGlScissorTest);
    glDepthMask(1);
    glDepthFunc(kGlLess);
    glEnable(kGlPolygonOffsetFill);
    glPolygonOffset(1.8f, 3.5f);
    rlEnableShader(depthOnlyShader_.id);
    rlSetUniformMatrix(depthMatModelLoc_, MatrixIdentity());
    return activeSpotShadowCount_;
}

void LightingSystem::beginShadowSlot(int slotIndex) const {
    if (!shadowPassActive_ || slotIndex < 0 || slotIndex >= activeSpotShadowCount_) return;
    activeShadowSlotRadius_ = spotShadowSlots_[slotIndex].radius;
    constexpr int kGrid = 3;
    const int col = slotIndex % kGrid;
    const int row = slotIndex / kGrid;
    const int vx = col * kSpotShadowTileSize;
    const int vy = row * kSpotShadowTileSize;
    glViewport(vx, vy, kSpotShadowTileSize, kSpotShadowTileSize);
    glScissor(vx, vy, kSpotShadowTileSize, kSpotShadowTileSize);
    glClear(kGlDepthBufferBit);
    rlEnableShader(depthOnlyShader_.id);
    rlSetUniformMatrix(depthMatModelLoc_, MatrixIdentity());
    rlSetUniformMatrix(depthMatViewLoc_, spotShadowView_[slotIndex]);
    rlSetUniformMatrix(depthMatProjLoc_, spotShadowProj_[slotIndex]);
    shadowStaticMeshes_.clear();
    pendingShadowCubes_.clear();
}

void LightingSystem::flushShadowSlotMeshes() const {
    if (!shadowPassActive_) return;
    // 1. Direct-VAO static meshes (city chunks, buildings, facilities, arena/basement).
    for (const Mesh* mesh : shadowStaticMeshes_) {
        if (mesh == nullptr || mesh->vaoId == 0) continue;
        rlEnableVertexArray(mesh->vaoId);
        if (mesh->indices != nullptr) {
            rlDrawVertexArrayElements(0, mesh->triangleCount * 3, nullptr);
        } else {
            rlDrawVertexArray(0, mesh->vertexCount);
        }
    }
    rlDisableVertexArray();
    shadowStaticMeshes_.clear();

    // 2. Dynamic non-emissive cubes (moving blast doors, unbaked/breaking buildings, robots).
    if (!pendingShadowCubes_.empty() && shadowDynVao_ != 0 && shadowDynVbo_ != 0) {
        shadowDynVertsScratch_.clear();
        shadowDynVertsScratch_.reserve(pendingShadowCubes_.size() * 36u * 3u);
        Vector3 pos[kCubeVertexCount];
        Vector3 nrm[kCubeVertexCount];
        Vector2 uv[kCubeVertexCount];
        for (const PendingCube& cube : pendingShadowCubes_) {
            writeCubeVertices(cube.center, cube.size, cube.yaw, cube.pitch, cube.roll,
                              1.0f, cube.taper, pos, nrm, uv);
            for (int f = 0; f < 6; ++f) {
                const int base = f * 4;
                const Vector3& v0 = pos[base + 0];
                const Vector3& v1 = pos[base + 1];
                const Vector3& v2 = pos[base + 2];
                const Vector3& v3 = pos[base + 3];
                const Vector3 tris[6] = {v0, v1, v2, v0, v2, v3};
                for (const Vector3& v : tris) {
                    shadowDynVertsScratch_.push_back(v.x);
                    shadowDynVertsScratch_.push_back(v.y);
                    shadowDynVertsScratch_.push_back(v.z);
                }
            }
        }
        const int vertCount = static_cast<int>(shadowDynVertsScratch_.size() / 3u);
        if (vertCount > 0) {
            const ptrdiff_t bytes =
                static_cast<ptrdiff_t>(shadowDynVertsScratch_.size() * sizeof(float));
            pglBindVertexArray(shadowDynVao_);
            pglBindBuffer(kGlArrayBuffer, shadowDynVbo_);
            // Buffer orphaning prevents implicit CPU-GPU sync stalls across shadow slots.
            pglBufferData(kGlArrayBuffer, bytes, nullptr, kGlStreamDraw);
            pglBufferSubData(kGlArrayBuffer, 0, bytes, shadowDynVertsScratch_.data());
            glDrawArrays(kGlTriangles, 0, vertCount);
            pglBindVertexArray(0);
            pglBindBuffer(kGlArrayBuffer, 0);
        }
    }
    pendingShadowCubes_.clear();
}

void LightingSystem::endShadowAtlasPass(int restoreViewportW, int restoreViewportH) const {
    if (!shadowPassActive_) return;
    shadowPassActive_ = false;
    shadowStaticMeshes_.clear();
    pendingShadowCubes_.clear();
    glDisable(kGlScissorTest);
    glDisable(kGlPolygonOffsetFill);
    glColorMask(1, 1, 1, 1);
    glDepthMask(1);
    glDepthFunc(kGlLess);
    pglBindFramebuffer(kGlFramebuffer, 0);
    glViewport(0, 0, std::max(1, restoreViewportW), std::max(1, restoreViewportH));
    rlDisableVertexArray();
    rlSetShader(rlGetShaderIdDefault(), rlGetShaderLocsDefault());
}

void LightingSystem::beginLighting(const Camera3D& camera,
                                   const geom::Frustum* externalFrustum,
                                   int viewportWidth,
                                   int viewportHeight,
                                   bool skipOutdoorLights) const {
    if (!ready_) return;

    lastCameraPos_ = camera.position;
    cubesDrawn_ = 0;
    lastFlushedSurfaceGroups_ = 0;
    lastFlushedConcreteCubes_ = 0;
    lastFlushedMetalCubes_ = 0;
    for (auto& bucket : pendingBySurface_) bucket.clear();
    for (auto& q : queuedStaticMeshesNear_) q.clear();
    for (auto& q : queuedStaticMeshesFar_) q.clear();
    queuedLightOrbs_.clear();
    queuedVisorOrbs_.clear();

    rlEnableShader(shader_.id);

    if (useNormalMapLoc_ != -1) {
        const int off = 0;
        SetShaderValue(shader_, useNormalMapLoc_, &off, SHADER_UNIFORM_INT);
    }

    const float viewPos[3] = {camera.position.x, camera.position.y, camera.position.z};
    SetShaderValue(shader_, viewPosLoc_, viewPos, SHADER_UNIFORM_VEC3);

    const float screenW =
        static_cast<float>(std::max(1, viewportWidth > 0 ? viewportWidth : GetScreenWidth()));
    const float screenH =
        static_cast<float>(std::max(1, viewportHeight > 0 ? viewportHeight : GetScreenHeight()));
    const float aspect = screenW / screenH;
    const geom::Frustum localFrustum =
        externalFrustum != nullptr ? *externalFrustum : geom::Frustum::fromCamera(camera, aspect);
    const geom::Frustum& frustum = externalFrustum != nullptr ? *externalFrustum : localFrustum;
    const Matrix viewMat = GetCameraMatrix(camera);
    const float tanHalfY = std::tan(camera.fovy * DEG2RAD * 0.5f);
    const float tanHalfX = tanHalfY * aspect;
    const float nearPlane = static_cast<float>(rlGetCullDistanceNear());

    const bool doTileCull = tiledLightingReady_ && tileUbo_ != 0 &&
                            invScreenSizeLoc_ != -1 && useTiledLightsLoc_ != -1;
    int* tileCounts = doTileCull ? tileUploadScratch_.data() : nullptr;
    int* tileIndices = doTileCull ? (tileUploadScratch_.data() + kTileCount) : nullptr;
    if (doTileCull) {
        std::memset(tileCounts, 0, static_cast<size_t>(kTileCount) * sizeof(int));
    }

    int uniformIndex = 0;
    lastMaxLightsPerTile_ = 0;
    float* scratch = uploadScratch_.data();

    const auto toView = [&](const Vector3& wp) -> Vector3 {
        return Vector3{
            viewMat.m0 * wp.x + viewMat.m4 * wp.y + viewMat.m8 * wp.z + viewMat.m12,
            viewMat.m1 * wp.x + viewMat.m5 * wp.y + viewMat.m9 * wp.z + viewMat.m13,
            viewMat.m2 * wp.x + viewMat.m6 * wp.y + viewMat.m10 * wp.z + viewMat.m14,
        };
    };

    const auto addEntryToTiles = [&](int packedEntry, int tx0, int tx1, int ty0, int ty1,
                                     int tileLimit) {
        const uint32_t depthBits = static_cast<uint32_t>(packedEntry) & 0xFFFFF000u;
        for (int ty = ty0; ty <= ty1; ++ty) {
            const int rowBase = ty * kTileCols;
            for (int tx = tx0; tx <= tx1; ++tx) {
                const int tile = rowBase + tx;
                const uint32_t cur = static_cast<uint32_t>(tileCounts[tile]);
                const int c = static_cast<int>(cur & 0xFFu);
                // Hard cap at tileLimit (never write -1 overflow fallback,
                // because lights are already sorted highest-priority/nearest first!).
                if (c >= tileLimit) continue;
                tileIndices[tile * kMaxLightsPerTile + c] = packedEntry;
                const int nextC = c + 1;
                // Pack 20-bit union depthMask into unused upper bits 12..31 of
                // tileCounts so lighting.fs rejects depth-mismatched dark pixels
                // BEFORE sampling texture0 or normalMap!
                tileCounts[tile] = static_cast<int>(
                    (cur & 0xFFFFF000u) | depthBits | static_cast<uint32_t>(nextC));
                if (nextC > lastMaxLightsPerTile_) lastMaxLightsPerTile_ = nextC;
            }
        }
    };

    const auto quadraticSlice = [](float dist) -> int {
        const float u = std::clamp(dist / kFogEnd, 0.0f, 1.0f);
        return std::clamp(static_cast<int>(std::floor(std::sqrt(u) * 20.0f)), 0, 19);
    };

    const auto binOmniToTiles = [&](int lightSlot, const Vector3& sphereCenter,
                                    float sphereRadius, int tileLimit) {
        if (!doTileCull) return;
        const Vector3 vp = toView(sphereCenter);
        const float depth = -vp.z;
        const float camDist = std::sqrt(vp.x * vp.x + vp.y * vp.y + vp.z * vp.z);
        const float rMin = std::max(0.0f, camDist - sphereRadius);
        const float rMax = camDist + sphereRadius;
        if (rMin >= kFogEnd) return;
        const int s0 = quadraticSlice(rMin);
        const int s1 = quadraticSlice(rMax);
        uint32_t depthMask = 0u;
        for (int s = s0; s <= s1; ++s) depthMask |= (1u << static_cast<unsigned>(s));
        const int packedEntry = static_cast<int>(
            (static_cast<uint32_t>(lightSlot) & 0xFFFu) | (depthMask << 12u));

        int tx0 = 0, tx1 = kTileCols - 1;
        int ty0 = 0, ty1 = kTileRows - 1;
        if (depth - sphereRadius > nearPlane) {
            const float zMin = depth - sphereRadius;
            const float zMax = depth + sphereRadius;
            const float xMin = vp.x - sphereRadius;
            const float xMax = vp.x + sphereRadius;
            const float yMin = vp.y - sphereRadius;
            const float yMax = vp.y + sphereRadius;
            const float ndcMinX = xMin / ((xMin < 0.0f ? zMin : zMax) * tanHalfX);
            const float ndcMaxX = xMax / ((xMax > 0.0f ? zMin : zMax) * tanHalfX);
            const float ndcMinY = yMin / ((yMin < 0.0f ? zMin : zMax) * tanHalfY);
            const float ndcMaxY = yMax / ((yMax > 0.0f ? zMin : zMax) * tanHalfY);
            if (ndcMaxX < -1.0f || ndcMinX > 1.0f || ndcMaxY < -1.0f || ndcMinY > 1.0f) {
                return;
            }
            tx0 = std::clamp(static_cast<int>(std::floor((ndcMinX * 0.5f + 0.5f) * kTileCols)),
                             0, kTileCols - 1);
            tx1 = std::clamp(static_cast<int>(std::floor((ndcMaxX * 0.5f + 0.5f) * kTileCols)),
                             0, kTileCols - 1);
            ty0 = std::clamp(static_cast<int>(std::floor((ndcMinY * 0.5f + 0.5f) * kTileRows)),
                             0, kTileRows - 1);
            ty1 = std::clamp(static_cast<int>(std::floor((ndcMaxY * 0.5f + 0.5f) * kTileRows)),
                             0, kTileRows - 1);
        } else {
            // Near-plane-crossing sphere: clip view-space AABB against z = -nearPlane
            // so nearby/behind-camera omni lights only mark tiles they actually overlap!
            if (depth + sphereRadius <= nearPlane) return;
            const float x0 = vp.x - sphereRadius, x1 = vp.x + sphereRadius;
            const float y0 = vp.y - sphereRadius, y1 = vp.y + sphereRadius;
            const float zBack = vp.z - sphereRadius;
            if (zBack >= -nearPlane) return;
            const float zNearD = nearPlane;
            const float zFarD = -zBack;
            const float ndcMinX = x0 / ((x0 < 0.0f ? zNearD : zFarD) * tanHalfX);
            const float ndcMaxX = x1 / ((x1 > 0.0f ? zNearD : zFarD) * tanHalfX);
            const float ndcMinY = y0 / ((y0 < 0.0f ? zNearD : zFarD) * tanHalfY);
            const float ndcMaxY = y1 / ((y1 > 0.0f ? zNearD : zFarD) * tanHalfY);
            if (ndcMaxX < -1.0f || ndcMinX > 1.0f || ndcMaxY < -1.0f || ndcMinY > 1.0f) {
                return;
            }
            tx0 = std::clamp(static_cast<int>(std::floor((ndcMinX * 0.5f + 0.5f) * kTileCols)),
                             0, kTileCols - 1);
            tx1 = std::clamp(static_cast<int>(std::floor((ndcMaxX * 0.5f + 0.5f) * kTileCols)),
                             0, kTileCols - 1);
            ty0 = std::clamp(static_cast<int>(std::floor((ndcMinY * 0.5f + 0.5f) * kTileRows)),
                             0, kTileRows - 1);
            ty1 = std::clamp(static_cast<int>(std::floor((ndcMaxY * 0.5f + 0.5f) * kTileRows)),
                             0, kTileRows - 1);
        }
        addEntryToTiles(packedEntry, tx0, tx1, ty0, ty1, tileLimit);
    };

    const auto binSpotToTiles = [&](int lightSlot, const PointLight& light, int tileLimit) {
        if (!doTileCull) return;
        // Very wide cones (e.g. 87-degree FP arm fill cone) use tight sphere binning.
        if (light.spotCosOuter <= 0.15f) {
            binOmniToTiles(lightSlot, light.position, light.radius, tileLimit);
            return;
        }
        // Build the 5-vertex pyramid that strictly encloses the circular cone
        // (apex + 4 far-cap corners at distance R, half-width R * tan(outer)).
        const Vector3 D = light.spotDirection;
        const Vector3 ref = std::fabs(D.y) < 0.9f ? Vector3{0.0f, 1.0f, 0.0f}
                                                  : Vector3{1.0f, 0.0f, 0.0f};
        const Vector3 U = Vector3Normalize(Vector3CrossProduct(D, ref));
        const Vector3 V = Vector3CrossProduct(D, U);
        const float cosO = std::clamp(light.spotCosOuter, 0.15f, 0.999f);
        const float tanO = std::sqrt(std::max(0.0f, 1.0f - cosO * cosO)) / cosO;
        const float h = light.radius * tanO;
        const Vector3 cap = Vector3Add(light.position, Vector3Scale(D, light.radius));
        const Vector3 uh = Vector3Scale(U, h);
        const Vector3 vh = Vector3Scale(V, h);

        const Vector3 worldPts[5] = {
            light.position,
            Vector3Add(cap, Vector3Add(uh, vh)),
            Vector3Add(cap, Vector3Subtract(uh, vh)),
            Vector3Subtract(cap, Vector3Add(uh, vh)),
            Vector3Subtract(cap, Vector3Subtract(uh, vh)),
        };

        // Exact conservative radial depth range [rMin, rMax] from camera.
        const Vector3 camToApex = Vector3Subtract(camera.position, light.position);
        const float along = std::clamp(Vector3DotProduct(camToApex, D), 0.0f, light.radius);
        const Vector3 closestAxis = Vector3Add(light.position, Vector3Scale(D, along));
        const float rMin = std::max(0.0f, Vector3Distance(camera.position, closestAxis) - along * tanO);
        if (rMin >= kFogEnd) return;

        Vector3 viewPts[5];
        float rMax = 0.0f;
        for (int k = 0; k < 5; ++k) {
            viewPts[k] = toView(worldPts[k]);
            const float d = std::sqrt(viewPts[k].x * viewPts[k].x +
                                      viewPts[k].y * viewPts[k].y +
                                      viewPts[k].z * viewPts[k].z);
            if (d > rMax) rMax = d;
        }
        const int s0 = quadraticSlice(rMin);
        const int s1 = quadraticSlice(rMax);
        uint32_t depthMask = 0u;
        for (int s = s0; s <= s1; ++s) depthMask |= (1u << static_cast<unsigned>(s));
        const int packedEntry = static_cast<int>(
            (static_cast<uint32_t>(lightSlot) & 0xFFFu) | (depthMask << 12u));

        // Project all 8 edges of the 5-vertex pyramid clipped against z = -nearPlane.
        static constexpr int kEdges[8][2] = {
            {0, 1}, {0, 2}, {0, 3}, {0, 4}, {1, 2}, {2, 3}, {3, 4}, {4, 1}};
        float minNdcX = 1e9f, maxNdcX = -1e9f;
        float minNdcY = 1e9f, maxNdcY = -1e9f;
        bool anyInFront = false;
        const auto includeViewPt = [&](const Vector3& p) {
            const float invZ = 1.0f / std::max(nearPlane, -p.z);
            const float nx = p.x * invZ / tanHalfX;
            const float ny = p.y * invZ / tanHalfY;
            if (nx < minNdcX) minNdcX = nx;
            if (nx > maxNdcX) maxNdcX = nx;
            if (ny < minNdcY) minNdcY = ny;
            if (ny > maxNdcY) maxNdcY = ny;
            anyInFront = true;
        };
        for (int e = 0; e < 8; ++e) {
            const Vector3& a = viewPts[kEdges[e][0]];
            const Vector3& b = viewPts[kEdges[e][1]];
            const float da = -a.z - nearPlane;
            const float db = -b.z - nearPlane;
            if (da < 0.0f && db < 0.0f) continue;
            if (da >= 0.0f && db >= 0.0f) {
                includeViewPt(a);
                includeViewPt(b);
            } else {
                const float t = da / (da - db);
                const Vector3 clipped{a.x + (b.x - a.x) * t,
                                      a.y + (b.y - a.y) * t,
                                      -nearPlane};
                includeViewPt(da >= 0.0f ? a : b);
                includeViewPt(clipped);
            }
        }
        if (!anyInFront || maxNdcX < -1.0f || minNdcX > 1.0f ||
            maxNdcY < -1.0f || minNdcY > 1.0f) {
            return;
        }
        const int tx0 = std::clamp(
            static_cast<int>(std::floor((minNdcX * 0.5f + 0.5f) * kTileCols)),
            0, kTileCols - 1);
        const int tx1 = std::clamp(
            static_cast<int>(std::floor((maxNdcX * 0.5f + 0.5f) * kTileCols)),
            0, kTileCols - 1);
        const int ty0 = std::clamp(
            static_cast<int>(std::floor((minNdcY * 0.5f + 0.5f) * kTileRows)),
            0, kTileRows - 1);
        const int ty1 = std::clamp(
            static_cast<int>(std::floor((maxNdcY * 0.5f + 0.5f) * kTileRows)),
            0, kTileRows - 1);
        addEntryToTiles(packedEntry, tx0, tx1, ty0, ty1, tileLimit);
    };

    // Collect frustum-visible active lights within fog reach and sort
    // highest-priority / nearest first so densely lit tiles keep the most
    // visually important lights while capping distant background lights.
    rankedLightsScratch_.clear();
    rankedLightsScratch_.reserve(pointLights_.size());
    for (const auto& light : pointLights_) {
        if (!light.active) continue;
        // When deep underground inside the sealed basement, skip surface lights
        // above ground (y > 0.5f) so they don't fill screen tiles through concrete!
        if (skipOutdoorLights && !light.reserved && light.position.y > 0.5f) continue;
        const bool isSpot = light.spotCosOuter > -1.5f;
        Vector3 cullCenter = light.position;
        float cullRadius = light.radius + 2.0f;
        if (isSpot) {
            cullCenter = Vector3Add(
                light.position, Vector3Scale(light.spotDirection, light.radius * 0.5f));
            cullRadius = light.radius * 0.58f + 2.0f;
        }
        // Sqrt-free fog-range pre-reject before frustum plane tests.
        const float maxReach = kFogEnd + cullRadius;
        const float centerDistSq = Vector3DistanceSqr(camera.position, cullCenter);
        if (centerDistSq > maxReach * maxReach) continue;
        if (!frustum.intersectsSphere(cullCenter, cullRadius)) continue;
        const float dist = Vector3Distance(camera.position, light.position);
        const float effDist = std::max(0.0f, dist - light.radius);
        // Reserved robot spotlights ALWAYS sort strictly ahead of omni/ceiling
        // lights so player & nearby robot headlights can never be crowded out
        // of the 12-light-per-tile budget in basements or deep craters.
        const float key = light.reserved
                              ? ((isSpot ? -2000.0f : -1500.0f) + (isSpot ? dist : effDist))
                              : effDist;
        rankedLightsScratch_.push_back(
            RankedLightRef{&light, cullCenter, cullRadius, key, isSpot});
    }
    std::sort(rankedLightsScratch_.begin(), rankedLightsScratch_.end(),
              [](const RankedLightRef& a, const RankedLightRef& b) {
                  return a.sortKey < b.sortKey;
              });

    for (const RankedLightRef& ref : rankedLightsScratch_) {
        if (uniformIndex >= lightCapacity_) break;
        const PointLight& light = *ref.light;
        float* rec = scratch + static_cast<size_t>(uniformIndex) * kLightStrideFloats;
        rec[0] = light.position.x;
        rec[1] = light.position.y;
        rec[2] = light.position.z;
        rec[3] = light.radius;

        rec[4] = light.color.x;
        rec[5] = light.color.y;
        rec[6] = light.color.z;
        rec[7] = light.intensity;

        float flicker =
            light.flickers ? flickerLevel(light.flickerSeed, time_) : 1.0f;
        if (ref.isSpot && spotShadowReady_ && activeSpotShadowCount_ > 0) {
            for (int s = 0; s < activeSpotShadowCount_; ++s) {
                if (spotShadowSlots_[s].lightId == light.id) {
                    flicker = 10.0f + static_cast<float>(s);
                    break;
                }
            }
        }
        rec[8] = light.spotDirection.x;
        rec[9] = light.spotDirection.y;
        rec[10] = light.spotDirection.z;
        rec[11] = flicker;

        rec[12] = light.spotCosInner;
        rec[13] = light.spotCosOuter;
        rec[14] = light.radius > 1e-4f ? 1.0f / light.radius : 0.0f;
        rec[15] = light.radius * light.radius;
        // Reserved & nearby lights get the full 12-slot tile budget; distant
        // non-reserved lights cap at 6 per tile to keep GPU fragment loops fast.
        const int tileLimit = (light.reserved || ref.sortKey < 95.0f)
                                  ? kMaxLightsPerTile
                                  : 6;
        if (ref.isSpot) {
            binSpotToTiles(uniformIndex, light, tileLimit);
        } else {
            binOmniToTiles(uniformIndex, light.position, light.radius, tileLimit);
        }
        ++uniformIndex;
    }
    uploadedLights_ = uniformIndex;

    SetShaderValue(shader_, numLightsLoc_, &uniformIndex, SHADER_UNIFORM_INT);
    if (uniformIndex > 0) {
        const ptrdiff_t fullLightBytes =
            static_cast<ptrdiff_t>(lightCapacity_) * kLightStrideFloats *
            static_cast<ptrdiff_t>(sizeof(float));
        const ptrdiff_t activeLightBytes =
            static_cast<ptrdiff_t>(uniformIndex) * kLightStrideFloats *
            static_cast<ptrdiff_t>(sizeof(float));
        pglBindBuffer(kGlUniformBuffer, lightUbo_);
        // Buffer orphaning prevents implicit CPU-GPU sync stalls while the GPU
        // is still reading the previous frame's LightBlock.
        pglBufferData(kGlUniformBuffer, fullLightBytes, nullptr, kGlStreamDraw);
        pglBufferSubData(kGlUniformBuffer, 0, activeLightBytes, scratch);
    }
    if (doTileCull) {
        const float invScreen[2] = {1.0f / screenW, 1.0f / screenH};
        const int tiledFlag = uniformIndex > 0 ? 1 : 0;
        SetShaderValue(shader_, invScreenSizeLoc_, invScreen, SHADER_UNIFORM_VEC2);
        SetShaderValue(shader_, useTiledLightsLoc_, &tiledFlag, SHADER_UNIFORM_INT);
        if (tiledFlag != 0) {
            const ptrdiff_t tileBytes =
                static_cast<ptrdiff_t>(tileUploadScratch_.size() * sizeof(int));
            pglBindBuffer(kGlUniformBuffer, tileUbo_);
            pglBufferData(kGlUniformBuffer, tileBytes, nullptr, kGlStreamDraw);
            pglBufferSubData(kGlUniformBuffer, 0, tileBytes, tileUploadScratch_.data());
        }
    } else if (useTiledLightsLoc_ != -1) {
        const int tiledFlag = 0;
        SetShaderValue(shader_, useTiledLightsLoc_, &tiledFlag, SHADER_UNIFORM_INT);
    }
    const int spotShadowFlag = (spotShadowReady_ && activeSpotShadowCount_ > 0) ? 1 : 0;
    if (useSpotShadowsLoc_ != -1) {
        SetShaderValue(shader_, useSpotShadowsLoc_, &spotShadowFlag, SHADER_UNIFORM_INT);
    }
    if (spotShadowFlag != 0) {
        const ptrdiff_t shadBytes =
            static_cast<ptrdiff_t>(spotShadowUploadScratch_.size() * sizeof(float));
        pglBindBuffer(kGlUniformBuffer, spotShadowUbo_);
        pglBufferData(kGlUniformBuffer, shadBytes, nullptr, kGlStreamDraw);
        pglBufferSubData(kGlUniformBuffer, 0, shadBytes, spotShadowUploadScratch_.data());
        rlActiveTextureSlot(2);
        rlEnableTexture(spotShadowTex_);
        rlActiveTextureSlot(0);
    } else {
        rlActiveTextureSlot(2);
        rlDisableTexture();
        rlActiveTextureSlot(0);
    }
    const int useVertexColor = 1;
    SetShaderValue(shader_, useVertexColorLoc_, &useVertexColor, SHADER_UNIFORM_INT);

    // Mirror per-frame camera/light counts into the instanced PBR shader so
    // instanced street props share the exact same LightBlock, LightTileBlock & SpotShadowBlock.
    if (instancedReady_) {
        if (instViewPosLoc_ != -1) {
            SetShaderValue(instancedShader_, instViewPosLoc_, viewPos, SHADER_UNIFORM_VEC3);
        }
        if (instNumLightsLoc_ != -1) {
            SetShaderValue(instancedShader_, instNumLightsLoc_, &uniformIndex, SHADER_UNIFORM_INT);
        }
        if (instUseSpotShadowsLoc_ != -1) {
            SetShaderValue(instancedShader_, instUseSpotShadowsLoc_, &spotShadowFlag, SHADER_UNIFORM_INT);
        }
        if (doTileCull && instInvScreenSizeLoc_ != -1 && instUseTiledLightsLoc_ != -1) {
            const float invScreen[2] = {1.0f / screenW, 1.0f / screenH};
            const int tiledFlag = uniformIndex > 0 ? 1 : 0;
            SetShaderValue(instancedShader_, instInvScreenSizeLoc_, invScreen, SHADER_UNIFORM_VEC2);
            SetShaderValue(instancedShader_, instUseTiledLightsLoc_, &tiledFlag, SHADER_UNIFORM_INT);
        } else if (instUseTiledLightsLoc_ != -1) {
            const int tiledFlag = 0;
            SetShaderValue(instancedShader_, instUseTiledLightsLoc_, &tiledFlag, SHADER_UNIFORM_INT);
        }
    }

    // Route all following immediate-mode primitives through the batch using
    // this shader instead of issuing one draw call per cube.
    rlSetShader(shader_.id, shader_.locs);
}

void LightingSystem::flushOpaqueWorldPass() const {
    if (!ready_) return;
    flushStaticCubeMeshes();
    flushWorldDraws();
    rlDrawRenderBatchActive();
}

void LightingSystem::endWorldPass() const {
    if (!ready_) return;

    flushStaticCubeMeshes();
    flushWorldDraws();
    flushQueuedOrbs();
    rlDrawRenderBatchActive();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlSetTexture(rlGetTextureIdDefault());
    if (useNormalMapLoc_ != -1) {
        const int off = 0;
        SetShaderValue(shader_, useNormalMapLoc_, &off, SHADER_UNIFORM_INT);
    }
    const int useVertexColor = 0;
    SetShaderValue(shader_, useVertexColorLoc_, &useVertexColor, SHADER_UNIFORM_INT);
}

void LightingSystem::endLighting() const {
    if (!ready_) return;
    rlActiveTextureSlot(2);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlSetShader(rlGetShaderIdDefault(), rlGetShaderLocsDefault());
}

void LightingSystem::drawSky() const {
    // Legacy no-op overload; call drawSky(camera) inside BeginMode3D().
}

void LightingSystem::ensureSkyAssets() const {
    if (skyAssetsReady_) return;
    ensureOrbAssets();

    // 1. Deep midnight sky dome hemisphere + faint Milky Way band (radius 850u,
    //    drawn AFTER opaque world geometry with depth test ON & depth mask OFF
    //    so hardware Early-Z skips shading sky/star pixels behind buildings!).
    constexpr int kRings = 16;
    constexpr int kSegs = 32;
    constexpr float kSkyRadius = 850.0f;
    constexpr float kSkySizeScale = kSkyRadius / 220.0f;
    const Vector3 mwNormal = Vector3Normalize(Vector3{0.58f, 0.34f, -0.74f});

    std::vector<float> dPos;
    std::vector<float> dNrm;
    std::vector<float> dUv;
    std::vector<unsigned char> dCol;
    std::vector<unsigned short> dIdx;
    dPos.reserve(static_cast<size_t>((kRings + 1) * (kSegs + 1) * 3));
    dNrm.reserve(static_cast<size_t>((kRings + 1) * (kSegs + 1) * 3));
    dUv.reserve(static_cast<size_t>((kRings + 1) * (kSegs + 1) * 2));
    dCol.reserve(static_cast<size_t>((kRings + 1) * (kSegs + 1) * 4));

    for (int r = 0; r <= kRings; ++r) {
        const float v = static_cast<float>(r) / static_cast<float>(kRings);
        // Span from slightly below horizon (-0.12 rad) to zenith (+PI/2).
        const float elev = -0.12f + v * (PI * 0.5f + 0.12f);
        const float y = std::sin(elev);
        const float ringR = std::cos(elev);
        const float aboveHorizon = std::clamp((elev - 0.03f) / 0.32f, 0.0f, 1.0f);
        const float zenithT = std::clamp(elev / (PI * 0.5f), 0.0f, 1.0f);

        for (int s = 0; s <= kSegs; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(kSegs);
            const float az = u * 2.0f * PI;
            const Vector3 dir{ringR * std::sin(az), y, ringR * std::cos(az)};

            // Subtle deep midnight navy band rising above the pitch-black horizon,
            // cooling to an ultra-deep obsidian-indigo zenith.
            const float horizonGlow =
                aboveHorizon * std::exp(-std::max(0.0f, elev - 0.10f) * 2.6f);
            float cr = (4.0f + 7.0f * horizonGlow + 2.0f * (1.0f - zenithT)) * aboveHorizon;
            float cg = (7.0f + 12.0f * horizonGlow + 4.0f * (1.0f - zenithT)) * aboveHorizon;
            float cb = (18.0f + 22.0f * horizonGlow + 10.0f * (1.0f - zenithT)) * aboveHorizon;

            // Faint galactic Milky Way dust ribbon arching across the night sky.
            if (elev > 0.08f) {
                const float planeDist = std::fabs(Vector3DotProduct(dir, mwNormal));
                const float band = std::exp(-planeDist * planeDist * 18.0f);
                const float wisp =
                    0.65f + 0.35f * std::sin(dir.x * 7.5f + dir.z * 5.2f) *
                                        std::cos(dir.y * 6.3f - dir.x * 4.1f);
                const float mw = band * wisp * aboveHorizon;
                cr += mw * 9.0f;
                cg += mw * 13.0f;
                cb += mw * 24.0f;
            }

            dPos.push_back(dir.x * kSkyRadius);
            dPos.push_back(dir.y * kSkyRadius);
            dPos.push_back(dir.z * kSkyRadius);
            dNrm.push_back(-dir.x);
            dNrm.push_back(-dir.y);
            dNrm.push_back(-dir.z);
            dUv.push_back(u);
            dUv.push_back(v);
            dCol.push_back(static_cast<unsigned char>(std::clamp(cr, 0.0f, 255.0f)));
            dCol.push_back(static_cast<unsigned char>(std::clamp(cg, 0.0f, 255.0f)));
            dCol.push_back(static_cast<unsigned char>(std::clamp(cb, 0.0f, 255.0f)));
            dCol.push_back(255);
        }
    }
    for (int r = 0; r < kRings; ++r) {
        for (int s = 0; s < kSegs; ++s) {
            const unsigned short i0 = static_cast<unsigned short>(r * (kSegs + 1) + s);
            const unsigned short i1 = static_cast<unsigned short>(i0 + 1);
            const unsigned short i2 = static_cast<unsigned short>(i0 + (kSegs + 1));
            const unsigned short i3 = static_cast<unsigned short>(i2 + 1);
            dIdx.push_back(i0); dIdx.push_back(i2); dIdx.push_back(i1);
            dIdx.push_back(i1); dIdx.push_back(i2); dIdx.push_back(i3);
        }
    }

    auto uploadColoredMesh = [](const std::vector<float>& pos,
                                const std::vector<float>& nrm,
                                const std::vector<float>& uv,
                                const std::vector<unsigned char>& col,
                                const std::vector<unsigned short>& idx) -> Mesh {
        Mesh m{};
        m.vertexCount = static_cast<int>(pos.size() / 3);
        m.triangleCount = static_cast<int>(idx.size() / 3);
        if (m.vertexCount == 0 || m.triangleCount == 0) return m;
        m.vertices = static_cast<float*>(RL_MALLOC(pos.size() * sizeof(float)));
        m.normals = static_cast<float*>(RL_MALLOC(nrm.size() * sizeof(float)));
        m.texcoords = static_cast<float*>(RL_MALLOC(uv.size() * sizeof(float)));
        m.colors = static_cast<unsigned char*>(RL_MALLOC(col.size() * sizeof(unsigned char)));
        m.indices = static_cast<unsigned short*>(RL_MALLOC(idx.size() * sizeof(unsigned short)));
        std::memcpy(m.vertices, pos.data(), pos.size() * sizeof(float));
        std::memcpy(m.normals, nrm.data(), nrm.size() * sizeof(float));
        std::memcpy(m.texcoords, uv.data(), uv.size() * sizeof(float));
        std::memcpy(m.colors, col.data(), col.size() * sizeof(unsigned char));
        std::memcpy(m.indices, idx.data(), idx.size() * sizeof(unsigned short));
        UploadMesh(&m, false);
        return m;
    };

    skyDomeMesh_ = uploadColoredMesh(dPos, dNrm, dUv, dCol, dIdx);

    // 2. Procedural multi-magnitude starfield (~1,150 crisp tangent-plane star
    //    billboards baked into two static meshes: steady stars + gently
    //    twinkling hero/mid stars). Extra stars cluster along the Milky Way.
    struct StarBuf {
        std::vector<float> pos, nrm, uv;
        std::vector<unsigned char> col;
        std::vector<unsigned short> idx;
        void addQuad(const Vector3& dir, float radius, float halfSize,
                     unsigned char r, unsigned char g, unsigned char b) {
            const Vector3 n = Vector3Negate(dir);
            const Vector3 upRef = std::fabs(dir.y) > 0.95f ? Vector3{1.0f, 0.0f, 0.0f}
                                                           : Vector3{0.0f, 1.0f, 0.0f};
            const Vector3 t = Vector3Normalize(Vector3CrossProduct(upRef, n));
            const Vector3 bi = Vector3CrossProduct(n, t);
            const Vector3 c = Vector3Scale(dir, radius);
            const Vector3 tx = Vector3Scale(t, halfSize);
            const Vector3 by = Vector3Scale(bi, halfSize);
            const Vector3 p[4] = {
                Vector3Subtract(Vector3Subtract(c, tx), by),
                Vector3Subtract(Vector3Add(c, tx), by),
                Vector3Add(Vector3Add(c, tx), by),
                Vector3Add(Vector3Subtract(c, tx), by),
            };
            const float uvs[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
            const unsigned short base = static_cast<unsigned short>(pos.size() / 3);
            for (int k = 0; k < 4; ++k) {
                pos.push_back(p[k].x); pos.push_back(p[k].y); pos.push_back(p[k].z);
                nrm.push_back(n.x);    nrm.push_back(n.y);    nrm.push_back(n.z);
                uv.push_back(uvs[k][0]); uv.push_back(uvs[k][1]);
                col.push_back(r); col.push_back(g); col.push_back(b); col.push_back(255);
            }
            idx.push_back(base + 0); idx.push_back(base + 1); idx.push_back(base + 2);
            idx.push_back(base + 0); idx.push_back(base + 2); idx.push_back(base + 3);
        }
    };

    StarBuf steadyStars;
    StarBuf twinkleStars;
    constexpr float kStarRadius = 825.0f;
    constexpr int kTotalStars = 1150;
    for (int i = 0; i < kTotalStars; ++i) {
        const uint32_t s0 = hash32(static_cast<uint32_t>(i) * 2654435761u + 0x91e10da5u);
        const uint32_t s1 = hash32(s0 ^ 0x4f1bbcdcu);
        const uint32_t s2 = hash32(s1 ^ 0x9e3779b9u);
        const uint32_t s3 = hash32(s2 ^ 0x85ebca6bu);

        Vector3 dir{};
        if (i < 820) {
            // Uniform hemisphere distribution above elevation >= 4 deg.
            const float az = hash01(s0) * 2.0f * PI;
            const float sinElev = 0.07f + hash01(s1) * 0.93f;
            const float cosElev = std::sqrt(std::max(0.0f, 1.0f - sinElev * sinElev));
            dir = Vector3{cosElev * std::sin(az), sinElev, cosElev * std::cos(az)};
        } else {
            // Milky Way ribbon stars clustered tightly around the galactic band.
            const Vector3 uAxis = Vector3Normalize(Vector3CrossProduct(mwNormal, Vector3{0.0f, 1.0f, 0.0f}));
            const Vector3 vAxis = Vector3CrossProduct(mwNormal, uAxis);
            const float theta = hash01(s0) * 2.0f * PI;
            const float spread = (hash01(s1) + hash01(s2) - 1.0f) * 0.24f;
            dir = Vector3Normalize(Vector3Add(
                Vector3Add(Vector3Scale(uAxis, std::cos(theta)),
                           Vector3Scale(vAxis, std::sin(theta))),
                Vector3Scale(mwNormal, spread)));
            if (dir.y < 0.07f) dir.y = -dir.y + 0.09f;
            dir = Vector3Normalize(dir);
        }

        // Smooth atmospheric horizon extinction for stars low near rooftops.
        const float horizFade = std::clamp((dir.y - 0.06f) / 0.14f, 0.0f, 1.0f);
        if (horizFade <= 0.01f) continue;

        // Power-law star magnitude: lots of tiny dim stars, fewer bright hero stars.
        const float mag = hash01(s2);
        const bool hero = mag > 0.955f;
        const bool medium = mag > 0.80f;
        const float brightness =
            (hero ? 1.0f : (medium ? (0.58f + 0.34f * hash01(s3))
                                   : (0.24f + 0.34f * hash01(s3)))) * horizFade;
        const float halfSize =
            (hero ? (1.05f + 0.50f * hash01(s3 ^ 0x1234u))
                  : (medium ? (0.58f + 0.28f * hash01(s3 ^ 0x5678u))
                            : (0.34f + 0.22f * hash01(s3 ^ 0x9abcu)))) *
            kSkySizeScale;

        // Realistic stellar blackbody tints (blue-white, crisp white, pale gold, warm amber).
        const float tint = hash01(s3);
        float tr = 1.0f, tg = 1.0f, tb = 1.0f;
        if (tint < 0.28f) {
            tr = 0.72f; tg = 0.85f; tb = 1.00f;  // O/B/A blue-white
        } else if (tint < 0.72f) {
            tr = 0.96f; tg = 0.98f; tb = 1.00f;  // F/G crisp white
        } else if (tint < 0.90f) {
            tr = 1.00f; tg = 0.92f; tb = 0.76f;  // K pale yellow-white
        } else {
            tr = 1.00f; tg = 0.78f; tb = 0.56f;  // M warm amber-orange
        }
        const unsigned char r = static_cast<unsigned char>(std::clamp(tr * brightness * 255.0f, 0.0f, 255.0f));
        const unsigned char g = static_cast<unsigned char>(std::clamp(tg * brightness * 255.0f, 0.0f, 255.0f));
        const unsigned char b = static_cast<unsigned char>(std::clamp(tb * brightness * 255.0f, 0.0f, 255.0f));

        StarBuf& dst = (hero || (i % 3 == 0)) ? twinkleStars : steadyStars;
        dst.addQuad(dir, kStarRadius, halfSize, r, g, b);
    }

    starSteadyMesh_ = uploadColoredMesh(steadyStars.pos, steadyStars.nrm,
                                        steadyStars.uv, steadyStars.col, steadyStars.idx);
    starTwinkleMesh_ = uploadColoredMesh(twinkleStars.pos, twinkleStars.nrm,
                                         twinkleStars.uv, twinkleStars.col, twinkleStars.idx);

    // 3. Pale luminous night moon + subtle atmospheric corona high in the NNW sky.
    StarBuf moonBuf;
    const Vector3 moonDir = Vector3Normalize(Vector3{-0.38f, 0.54f, 0.75f});
    moonBuf.addQuad(moonDir, 804.0f, 24.0f * kSkySizeScale, 28, 42, 72);    // wide night-sky moon halo
    moonBuf.addQuad(moonDir, 802.0f, 11.5f * kSkySizeScale, 95, 118, 158);  // inner atmospheric glow
    moonBuf.addQuad(moonDir, 800.0f, 5.2f * kSkySizeScale, 232, 240, 255);  // bright pale moon disc
    moonMesh_ = uploadColoredMesh(moonBuf.pos, moonBuf.nrm, moonBuf.uv,
                                  moonBuf.col, moonBuf.idx);

    skyDomeMaterial_ = LoadMaterialDefault();
    skyDomeMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;

    starMaterial_ = LoadMaterialDefault();
    starMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = orbGlowTexture_;
    starMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;

    moonMaterial_ = LoadMaterialDefault();
    moonMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = orbGlowTexture_;
    moonMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;

    skyAssetsReady_ = true;
}

void LightingSystem::drawSky(const Camera3D& camera) const {
    ensureSkyAssets();
    if (!skyAssetsReady_) return;

    rlDrawRenderBatchActive();
    // Depth test stays ENABLED with depth mask OFF: since the sky dome sits at
    // radius 850u (well past kFogEnd 300u), hardware Early-Z automatically
    // skips shading all sky/star/moon pixels occluded by buildings & terrain!
    rlEnableDepthTest();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();

    const Matrix skyXf = MatrixTranslate(camera.position.x, camera.position.y,
                                         camera.position.z);

    // 1. Midnight sky gradient dome + subtle Milky Way band.
    DrawMesh(skyDomeMesh_, skyDomeMaterial_, skyXf);

    // 2. Additive multi-magnitude starfield + moon halo.
    BeginBlendMode(BLEND_ADDITIVE);
    starMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
    DrawMesh(starSteadyMesh_, starMaterial_, skyXf);

    const float twinkle = 0.76f + 0.24f * std::sin(time_ * 2.6f) * std::cos(time_ * 1.37f);
    const unsigned char tw = static_cast<unsigned char>(std::clamp(twinkle * 255.0f, 0.0f, 255.0f));
    starMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = Color{tw, tw, tw, 255};
    DrawMesh(starTwinkleMesh_, starMaterial_, skyXf);

    DrawMesh(moonMesh_, moonMaterial_, skyXf);
    EndBlendMode();

    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
    rlEnableDepthMask();
    rlEnableDepthTest();
}

void LightingSystem::setVertexColorMode(int mode) const {
    if (!ready_ || useVertexColorLoc_ == -1) return;
    SetShaderValue(shader_, useVertexColorLoc_, &mode, SHADER_UNIFORM_INT);
}

int LightingSystem::registerPointLight(const Vector3& position, const Vector3& color,
                                       float intensity, float radius, bool flickers,
                                       uint32_t flickerSeed, bool managed, float lifetime,
                                       bool reserved) {
    if (pointLights_.size() >= lightCapacity()) {
        // Pool full: evict the farthest combat flash first, so flashes always
        // land. Radius-activation lights (managed) come next for reserved
        // registrations (player headlight / viewmodel arm light can never be
        // starved); plain managed lights are never evicted here.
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
        if (evictIndex < 0 && reserved) {
            for (size_t i = 0; i < pointLights_.size(); ++i) {
                const PointLight& light = pointLights_[i];
                if (!light.managed || light.reserved) continue;
                const float dx = light.position.x - lastCameraPos_.x;
                const float dy = light.position.y - lastCameraPos_.y;
                const float dz = light.position.z - lastCameraPos_.z;
                const float distance = dx * dx + dy * dy + dz * dz;
                if (distance > evictDistance) {
                    evictDistance = distance;
                    evictIndex = static_cast<int>(i);
                }
            }
        }
        if (evictIndex < 0) return -1;
        const size_t evictPos = static_cast<size_t>(evictIndex);
        lightIndexById_.erase(pointLights_[evictPos].id);
        if (evictPos + 1 < pointLights_.size()) {
            pointLights_[evictPos] = pointLights_.back();
            lightIndexById_[pointLights_[evictPos].id] = evictPos;
        }
        pointLights_.pop_back();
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
    light.reserved = reserved;

    lightIndexById_[light.id] = pointLights_.size();
    pointLights_.push_back(light);
    return light.id;
}

int LightingSystem::registerSpotLight(const Vector3& position, const Vector3& direction,
                                      const Vector3& color, float intensity, float radius,
                                      float cosInner, float cosOuter, bool managed,
                                      bool reserved, bool castsShadow) {
    const int id = registerPointLight(position, color, intensity, radius,
                                      /*flickers=*/false, /*flickerSeed=*/0, managed,
                                      /*lifetime=*/0.0f, reserved);
    if (id < 0) return id;
    const auto it = lightIndexById_.find(id);
    if (it != lightIndexById_.end()) {
        PointLight& light = pointLights_[it->second];
        light.spotDirection = Vector3Normalize(direction);
        light.spotCosInner = cosInner;
        light.spotCosOuter = cosOuter;
        light.castsShadow = castsShadow;
    }
    return id;
}

bool LightingSystem::moveSpotLight(int lightId, const Vector3& position,
                                   const Vector3& direction) {
    const auto it = lightIndexById_.find(lightId);
    if (it == lightIndexById_.end()) return false;
    PointLight& light = pointLights_[it->second];
    if (!light.active) return false;
    light.position = position;
    light.spotDirection = Vector3Normalize(direction);
    return true;
}

bool LightingSystem::setPointLightIntensity(int lightId, float intensity) {
    const auto it = lightIndexById_.find(lightId);
    if (it == lightIndexById_.end()) return false;
    PointLight& light = pointLights_[it->second];
    if (!light.active) return false;
    light.intensity = std::max(0.0f, intensity);
    return true;
}

bool LightingSystem::updatePointLight(int lightId, const Vector3& position,
                                      const Vector3& color, float intensity,
                                      float radius) {
    const auto it = lightIndexById_.find(lightId);
    if (it == lightIndexById_.end()) return false;
    PointLight& light = pointLights_[it->second];
    if (!light.active) return false;
    light.position = position;
    light.color = color;
    light.intensity = std::max(0.0f, intensity);
    light.radius = std::max(0.1f, radius);
    return true;
}

void LightingSystem::unregisterPointLight(int lightId) {
    const auto it = lightIndexById_.find(lightId);
    if (it == lightIndexById_.end()) return;
    PointLight& light = pointLights_[it->second];
    light.active = false;
    light.lifetime = 0.0f;
}

void LightingSystem::update(float dt) {
    time_ += dt;

    for (size_t i = 0; i < pointLights_.size();) {
        PointLight& light = pointLights_[i];
        if (light.active && light.lifetime > 0.0f) {
            light.lifetime -= dt;
            if (light.lifetime <= 0.0f) light.active = false;
        }
        if (!light.active) {
            lightIndexById_.erase(light.id);
            if (i + 1 < pointLights_.size()) {
                pointLights_[i] = pointLights_.back();
                lightIndexById_[pointLights_[i].id] = i;
            }
            pointLights_.pop_back();
        } else {
            ++i;
        }
    }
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

int LightingSystem::managedLightCount() const {
    int count = 0;
    for (const PointLight& light : pointLights_) {
        if (light.active && light.managed) ++count;
    }
    return count;
}

int LightingSystem::managedLightBudget() const {
    // Hold back slots for combat flashes; on tiny pools the headroom shrinks
    // so the reserved player lights always fit. The active ceiling bounds the
    // fragment-loop cost: a dense district can hold hundreds of in-radius
    // fixtures. No active-count ceiling: the GPU-measured capacity is the
    // only limit, and scene light density is tuned to fit inside it.
    const int headroom = std::min(kFlashLightHeadroom, lightCapacity_ / 4);
    return std::max(0, lightCapacity_ - headroom);
}

void LightingSystem::drawCube(const Vector3& center, const Vector3& size, Color color,
                              float yaw, bool emissive, float emissiveIntensity, float pitch,
                              float roll, SurfaceKind surface, float taper) const {
    if (shadowPassActive_) {
        if (emissive) return;
        PendingCube cube;
        cube.center = center;
        cube.size = size;
        cube.color = color;
        cube.yaw = yaw;
        cube.pitch = pitch;
        cube.roll = roll;
        cube.surface = surface;
        cube.taper = std::clamp(taper, 0.05f, 1.0f);
        pendingShadowCubes_.push_back(cube);
        return;
    }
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
    pendingBySurface_[static_cast<int>(surface)].push_back(cube);
}

int LightingSystem::writeCubeVerticesMasked(const Vector3& center, const Vector3& size,
                                            float yaw, float pitch, float roll,
                                            float tileSize, float taper, uint8_t faceMask,
                                            Vector3 outPos[kCubeVertexCount],
                                            Vector3 outNormal[kCubeVertexCount],
                                            Vector2 outUv[kCubeVertexCount]) {
    if (faceMask == 0) return 0;
    const Vector3 half = Vector3Scale(size, 0.5f);
    const bool hasRotation = (yaw != 0.0f || pitch != 0.0f || roll != 0.0f);
    const float cosYaw = hasRotation ? std::cos(yaw) : 1.0f;
    const float sinYaw = hasRotation ? std::sin(yaw) : 0.0f;
    const float cosPitch = (pitch != 0.0f) ? std::cos(pitch) : 1.0f;
    const float sinPitch = (pitch != 0.0f) ? std::sin(pitch) : 0.0f;
    const float cosRoll = (roll != 0.0f) ? std::cos(roll) : 1.0f;
    const float sinRoll = (roll != 0.0f) ? std::sin(roll) : 0.0f;

    // local->world orientation yaw(Y) * roll(Z) * pitch(X) - the inverse of
    // geom::rayObb's world->local order. Fast path skips all rotations when
    // axis-aligned (most ground/wall/debris cubes).
    const auto rotate = [&](const Vector3& local) {
        if (!hasRotation) return local;
        float x = local.x;
        float y = local.y;
        float z = local.z;
        if (pitch != 0.0f) {
            const float ny = y * cosPitch - z * sinPitch;
            const float nz = y * sinPitch + z * cosPitch;
            y = ny;
            z = nz;
        }
        if (roll != 0.0f) {
            const float nx = x * cosRoll - y * sinRoll;
            const float ny = x * sinRoll + y * cosRoll;
            x = nx;
            y = ny;
        }
        return Vector3{x * cosYaw + z * sinYaw, y, -x * sinYaw + z * cosYaw};
    };
    int vertexIndex = 0;
    const auto emitFace = [&](uint8_t bit, float nx, float ny, float nz,
                              const std::array<Vector3, 4>& localCorners) {
        if ((faceMask & bit) == 0) return;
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

    emitFace(kFacePosZ, 0.0f, 0.0f, 1.0f,
             {Vector3{-1, -1, 1}, Vector3{1, -1, 1}, Vector3{1, 1, 1},
              Vector3{-1, 1, 1}});
    emitFace(kFaceNegZ, 0.0f, 0.0f, -1.0f,
             {Vector3{1, -1, -1}, Vector3{-1, -1, -1}, Vector3{-1, 1, -1},
              Vector3{1, 1, -1}});
    emitFace(kFacePosX, 1.0f, 0.0f, 0.0f,
             {Vector3{1, -1, 1}, Vector3{1, -1, -1}, Vector3{1, 1, -1},
              Vector3{1, 1, 1}});
    emitFace(kFaceNegX, -1.0f, 0.0f, 0.0f,
             {Vector3{-1, -1, -1}, Vector3{-1, -1, 1}, Vector3{-1, 1, 1},
              Vector3{-1, 1, -1}});
    emitFace(kFacePosY, 0.0f, 1.0f, 0.0f,
             {Vector3{-1, 1, 1}, Vector3{1, 1, 1}, Vector3{1, 1, -1},
              Vector3{-1, 1, -1}});
    emitFace(kFaceNegY, 0.0f, -1.0f, 0.0f,
             {Vector3{-1, -1, -1}, Vector3{1, -1, -1}, Vector3{1, -1, 1},
              Vector3{-1, -1, 1}});
    return vertexIndex;
}

void LightingSystem::writeCubeVertices(const Vector3& center, const Vector3& size,
                                       float yaw, float pitch, float roll,
                                       float tileSize, float taper,
                                       Vector3 outPos[kCubeVertexCount],
                                       Vector3 outNormal[kCubeVertexCount],
                                       Vector2 outUv[kCubeVertexCount]) {
    writeCubeVerticesMasked(center, size, yaw, pitch, roll, tileSize, taper,
                            kFaceAll, outPos, outNormal, outUv);
}

float LightingSystem::tileSizeFor(SurfaceKind surface) {
    switch (surface) {
        case SurfaceKind::Concrete:   return 4.0f;
        case SurfaceKind::Metal:      return 3.0f;
        case SurfaceKind::Brick:      return 3.5f;
        case SurfaceKind::Asphalt:    return 6.5f;
        case SurfaceKind::Sidewalk:   return 3.5f;
        case SurfaceKind::Sand:            return 9.0f;
        case SurfaceKind::FacadeTrim:      return 3.2f;
        case SurfaceKind::IndustrialFloor: return 8.0f;
        case SurfaceKind::IndustrialWall:  return 6.0f;
        case SurfaceKind::EmissivePanel:   return 1.35f;
        default:                           return 1.0f;
    }
}

void LightingSystem::bindSurfacePbrAndNormal(SurfaceKind surface) const {
    float metallic = 0.0f;
    float roughness = 0.90f;
    float normalStrength = 0.0f;
    switch (surface) {
        case SurfaceKind::Concrete:
            roughness = 0.90f;
            normalStrength = 0.85f;
            break;
        case SurfaceKind::Metal:
            metallic = 0.56f;
            roughness = 0.48f;
            normalStrength = 0.80f;
            break;
        case SurfaceKind::Brick:
            roughness = 0.92f;
            normalStrength = 0.95f;
            break;
        case SurfaceKind::Asphalt:
            roughness = 0.82f;
            normalStrength = 0.85f;
            break;
        case SurfaceKind::Sidewalk:
            roughness = 0.88f;
            normalStrength = 0.80f;
            break;
        case SurfaceKind::Sand:
            roughness = 0.96f;
            normalStrength = 0.45f;
            break;
        case SurfaceKind::FacadeTrim:
            metallic = 0.34f;
            roughness = 0.62f;
            normalStrength = 0.95f;
            break;
        case SurfaceKind::IndustrialFloor:
            metallic = 0.22f;
            roughness = 0.64f;
            normalStrength = 0.92f;
            break;
        case SurfaceKind::IndustrialWall:
            metallic = 0.38f;
            roughness = 0.56f;
            normalStrength = 0.95f;
            break;
        case SurfaceKind::EmissivePanel:
            metallic = 0.25f;
            roughness = 0.35f;
            normalStrength = 0.0f;
            break;
        default:
            break;
    }
    setMaterial(metallic, roughness, 1.0f);

    const bool hasNormal = normalStrength > 0.001f && surfaceTextures_.hasNormalMap(surface);
    if (useNormalMapLoc_ != -1) {
        const int flag = hasNormal ? 1 : 0;
        SetShaderValue(shader_, useNormalMapLoc_, &flag, SHADER_UNIFORM_INT);
    }
    if (normalStrengthLoc_ != -1) {
        SetShaderValue(shader_, normalStrengthLoc_, &normalStrength, SHADER_UNIFORM_FLOAT);
    }
    if (hasNormal) {
        rlActiveTextureSlot(1);
        rlEnableTexture(surfaceTextures_.normalFor(surface).id);
        rlActiveTextureSlot(0);
    } else {
        rlActiveTextureSlot(1);
        rlDisableTexture();
        rlActiveTextureSlot(0);
    }
}

void LightingSystem::emitCube(const PendingCube& cube) const {
    const float tileSize = tileSizeFor(cube.surface);
    Vector3 pos[kCubeVertexCount];
    Vector3 normal[kCubeVertexCount];
    Vector2 uv[kCubeVertexCount];
    writeCubeVertices(cube.center, cube.size, cube.yaw, cube.pitch, cube.roll,
                      tileSize, cube.taper, pos, normal, uv);

    // Caller wraps the surface bucket in a single rlBegin(RL_QUADS)/rlEnd()
    // bracket; check batch space before emitting 24 vertices.
    rlCheckRenderBatchLimit(kCubeVertexCount);
    rlColor4ub(cube.color.r, cube.color.g, cube.color.b, cube.color.a);
    for (int i = 0; i < kCubeVertexCount; ++i) {
        rlNormal3f(normal[i].x, normal[i].y, normal[i].z);
        rlTexCoord2f(uv[i].x, uv[i].y);
        rlVertex3f(pos[i].x, pos[i].y, pos[i].z);
    }
}

void LightingSystem::ensureStaticMaterials() const {
    if (staticMaterialsReady_) return;
    for (int i = 0; i < kSurfaceKindCount; ++i) {
        staticMaterials_[i] = LoadMaterialDefault();
        staticMaterials_[i].shader = shader_;
        staticMaterials_[i].maps[MATERIAL_MAP_DIFFUSE].texture =
            surfaceTextures_.textureFor(static_cast<SurfaceKind>(i));
    }
    staticMaterialsReady_ = true;
}

void LightingSystem::drawStaticCubeMesh(const Mesh& mesh, SurfaceKind surface) const {
    if (!ready_ || mesh.vertexCount == 0) return;
    if (shadowPassActive_) {
        shadowStaticMeshes_.push_back(&mesh);
        return;
    }
    ensureStaticMaterials();

    bindSurfacePbrAndNormal(surface);
    DrawMesh(mesh, staticMaterials_[static_cast<int>(surface)], MatrixIdentity());
}

void LightingSystem::queueStaticCubeMesh(const Mesh& mesh, SurfaceKind surface,
                                         bool farBand) const {
    if (!ready_ || mesh.vertexCount == 0) return;
    if (shadowPassActive_) {
        shadowStaticMeshes_.push_back(&mesh);
        return;
    }
    if (farBand) {
        queuedStaticMeshesFar_[static_cast<int>(surface)].push_back(&mesh);
    } else {
        queuedStaticMeshesNear_[static_cast<int>(surface)].push_back(&mesh);
    }
}

void LightingSystem::ensureInstancedMaterials() const {
    if (instancedMaterialsReady_ || !instancedReady_) return;
    for (int i = 0; i < kSurfaceKindCount; ++i) {
        instancedMaterials_[i] = LoadMaterialDefault();
        instancedMaterials_[i].shader = instancedShader_;
        instancedMaterials_[i].maps[MATERIAL_MAP_DIFFUSE].texture =
            surfaceTextures_.textureFor(static_cast<SurfaceKind>(i));
    }
    instancedMaterialsReady_ = true;
}

void LightingSystem::beginInstancedBatch() const {
    if (!ready_ || !instancedReady_ || instancedBatchActive_) return;
    ensureInstancedMaterials();
    rlDrawRenderBatchActive();
    rlEnableShader(instancedShader_.id);
    const Matrix matView = rlGetMatrixModelview();
    const Matrix matProj = rlGetMatrixProjection();
    if (instMatViewLoc_ != -1) rlSetUniformMatrix(instMatViewLoc_, matView);
    if (instMatProjLoc_ != -1) rlSetUniformMatrix(instMatProjLoc_, matProj);
    if (instColDiffuseLoc_ != -1) {
        const float white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        rlSetUniform(instColDiffuseLoc_, white, SHADER_UNIFORM_VEC4, 1);
    }
    if (instUseVertexColorLoc_ != -1) {
        const int on = 1;
        rlSetUniform(instUseVertexColorLoc_, &on, SHADER_UNIFORM_INT, 1);
    }
    instancedBatchActive_ = true;
    instancedLastSurface_ = -1;
}

void LightingSystem::endInstancedBatch() const {
    if (!instancedBatchActive_) return;
    instancedBatchActive_ = false;
    instancedLastSurface_ = -1;
    rlDisableVertexArray();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlSetShader(shader_.id, shader_.locs);
}

void LightingSystem::drawInstancedMesh(const Mesh& mesh, SurfaceKind surface,
                                       const Matrix* transforms, int count,
                                       Color tint, bool useMaterialColor) const {
    if (!ready_ || !instancedReady_ || mesh.vertexCount == 0 ||
        transforms == nullptr || count <= 0) {
        return;
    }
    ensureInstancedMaterials();

    const bool canDirectStream =
        (instancedVbo_ != 0 && instTransformLoc_ >= 0 && mesh.vaoId != 0 &&
         pglBindVertexArray != nullptr && pglBindBuffer != nullptr &&
         pglBufferData != nullptr && pglBufferSubData != nullptr &&
         pglEnableVertexAttribArray != nullptr && pglDisableVertexAttribArray != nullptr &&
         pglVertexAttribPointer != nullptr && pglVertexAttribDivisor != nullptr &&
         pglDrawArraysInstanced != nullptr && pglDrawElementsInstanced != nullptr);

    const bool ownBatch = !instancedBatchActive_;
    if (canDirectStream && ownBatch) {
        beginInstancedBatch();
    }

    const int surfIdx = static_cast<int>(surface);
    if (!canDirectStream || instancedLastSurface_ != surfIdx) {
        float metallic = 0.0f;
        float roughness = 0.90f;
        float normalStrength = 0.0f;
        switch (surface) {
            case SurfaceKind::Concrete:   roughness = 0.90f; normalStrength = 0.85f; break;
            case SurfaceKind::Metal:      metallic = 0.56f; roughness = 0.48f; normalStrength = 0.80f; break;
            case SurfaceKind::Brick:      roughness = 0.92f; normalStrength = 0.95f; break;
            case SurfaceKind::Asphalt:    roughness = 0.82f; normalStrength = 0.85f; break;
            case SurfaceKind::Sidewalk:   roughness = 0.88f; normalStrength = 0.80f; break;
            case SurfaceKind::Sand:       roughness = 0.96f; normalStrength = 0.45f; break;
            case SurfaceKind::FacadeTrim:      metallic = 0.34f; roughness = 0.62f; normalStrength = 0.95f; break;
            case SurfaceKind::IndustrialFloor: metallic = 0.22f; roughness = 0.64f; normalStrength = 0.92f; break;
            case SurfaceKind::IndustrialWall:  metallic = 0.38f; roughness = 0.56f; normalStrength = 0.95f; break;
            case SurfaceKind::EmissivePanel:   metallic = 0.25f; roughness = 0.35f; normalStrength = 0.0f; break;
            default: break;
        }
        const float ao = 1.0f;
        const bool hasNormal = normalStrength > 0.001f && surfaceTextures_.hasNormalMap(surface);
        if (canDirectStream) {
            if (instMetallicLoc_ != -1) rlSetUniform(instMetallicLoc_, &metallic, SHADER_UNIFORM_FLOAT, 1);
            if (instRoughnessLoc_ != -1) rlSetUniform(instRoughnessLoc_, &roughness, SHADER_UNIFORM_FLOAT, 1);
            if (instAoLoc_ != -1) rlSetUniform(instAoLoc_, &ao, SHADER_UNIFORM_FLOAT, 1);
            if (instUseNormalMapLoc_ != -1) {
                const int flag = hasNormal ? 1 : 0;
                rlSetUniform(instUseNormalMapLoc_, &flag, SHADER_UNIFORM_INT, 1);
            }
            if (instNormalStrengthLoc_ != -1) {
                rlSetUniform(instNormalStrengthLoc_, &normalStrength, SHADER_UNIFORM_FLOAT, 1);
            }
            rlActiveTextureSlot(0);
            rlEnableTexture(surfaceTextures_.textureFor(surface).id);
            instancedLastSurface_ = surfIdx;
        } else {
            if (instMetallicLoc_ != -1) SetShaderValue(instancedShader_, instMetallicLoc_, &metallic, SHADER_UNIFORM_FLOAT);
            if (instRoughnessLoc_ != -1) SetShaderValue(instancedShader_, instRoughnessLoc_, &roughness, SHADER_UNIFORM_FLOAT);
            if (instAoLoc_ != -1) SetShaderValue(instancedShader_, instAoLoc_, &ao, SHADER_UNIFORM_FLOAT);
            if (instUseNormalMapLoc_ != -1) {
                const int flag = hasNormal ? 1 : 0;
                SetShaderValue(instancedShader_, instUseNormalMapLoc_, &flag, SHADER_UNIFORM_INT);
            }
            if (instNormalStrengthLoc_ != -1) {
                SetShaderValue(instancedShader_, instNormalStrengthLoc_, &normalStrength, SHADER_UNIFORM_FLOAT);
            }
        }
        if (hasNormal) {
            rlActiveTextureSlot(1);
            rlEnableTexture(surfaceTextures_.normalFor(surface).id);
            rlActiveTextureSlot(0);
        } else {
            rlActiveTextureSlot(1);
            rlDisableTexture();
            rlActiveTextureSlot(0);
        }
    }

    if (canDirectStream) {
        if (useMaterialColor) {
            if (instUseVertexColorLoc_ != -1) {
                const int off = 0;
                rlSetUniform(instUseVertexColorLoc_, &off, SHADER_UNIFORM_INT, 1);
            }
            if (instColDiffuseLoc_ != -1) {
                const float col[4] = {
                    static_cast<float>(tint.r) / 255.0f,
                    static_cast<float>(tint.g) / 255.0f,
                    static_cast<float>(tint.b) / 255.0f,
                    static_cast<float>(tint.a) / 255.0f};
                rlSetUniform(instColDiffuseLoc_, col, SHADER_UNIFORM_VEC4, 1);
            }
        }

        // Pack column-major instance matrices into persistent scratch & stream via
        // buffer orphaning — zero glGenBuffers/glDeleteBuffers or heap churn!
        instUploadScratch_.resize(static_cast<size_t>(count) * 16u);
        for (int i = 0; i < count; ++i) {
            const float16 m16 = MatrixToFloatV(transforms[i]);
            std::memcpy(instUploadScratch_.data() + static_cast<size_t>(i) * 16u,
                        m16.v, 16u * sizeof(float));
        }
        const ptrdiff_t bytes =
            static_cast<ptrdiff_t>(instUploadScratch_.size() * sizeof(float));
        pglBindVertexArray(mesh.vaoId);
        pglBindBuffer(kGlArrayBuffer, instancedVbo_);
        pglBufferData(kGlArrayBuffer, bytes, nullptr, kGlStreamDraw);
        pglBufferSubData(kGlArrayBuffer, 0, bytes, instUploadScratch_.data());
        for (int col = 0; col < 4; ++col) {
            const unsigned int loc = static_cast<unsigned int>(instTransformLoc_ + col);
            pglEnableVertexAttribArray(loc);
            pglVertexAttribPointer(loc, 4, kGlFloat, 0,
                                   static_cast<int>(16 * sizeof(float)),
                                   reinterpret_cast<const void*>(
                                       static_cast<uintptr_t>(col * 4 * sizeof(float))));
            pglVertexAttribDivisor(loc, 1);
        }

        if (mesh.indices != nullptr) {
            pglDrawElementsInstanced(kGlTriangles, mesh.triangleCount * 3,
                                     kGlUnsignedShort, nullptr, count);
        } else {
            pglDrawArraysInstanced(kGlTriangles, 0, mesh.vertexCount, count);
        }

        for (int col = 0; col < 4; ++col) {
            const unsigned int loc = static_cast<unsigned int>(instTransformLoc_ + col);
            pglVertexAttribDivisor(loc, 0);
            pglDisableVertexAttribArray(loc);
        }
        pglBindBuffer(kGlArrayBuffer, 0);
        pglBindVertexArray(0);

        if (useMaterialColor) {
            if (instUseVertexColorLoc_ != -1) {
                const int on = 1;
                rlSetUniform(instUseVertexColorLoc_, &on, SHADER_UNIFORM_INT, 1);
            }
            if (instColDiffuseLoc_ != -1) {
                const float white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
                rlSetUniform(instColDiffuseLoc_, white, SHADER_UNIFORM_VEC4, 1);
            }
        }
        if (ownBatch) endInstancedBatch();
        return;
    }

    Material& mat = instancedMaterials_[surfIdx];
    if (useMaterialColor && instUseVertexColorLoc_ != -1) {
        const int off = 0;
        SetShaderValue(instancedShader_, instUseVertexColorLoc_, &off, SHADER_UNIFORM_INT);
        mat.maps[MATERIAL_MAP_DIFFUSE].color = tint;
    }

    DrawMeshInstanced(mesh, mat, transforms, count);

    if (useMaterialColor && instUseVertexColorLoc_ != -1) {
        const int on = 1;
        SetShaderValue(instancedShader_, instUseVertexColorLoc_, &on, SHADER_UNIFORM_INT);
        mat.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
    }

    // Restore standard world shader so subsequent batched cubes keep working.
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlSetShader(shader_.id, shader_.locs);
}

void LightingSystem::flushStaticCubeMeshes() const {
    if (!ready_) return;
    bool anyQueued = false;
    for (int s = 0; s < kSurfaceKindCount; ++s) {
        if (!queuedStaticMeshesNear_[s].empty() || !queuedStaticMeshesFar_[s].empty()) {
            anyQueued = true;
            break;
        }
    }
    if (!anyQueued) return;

    ensureStaticMaterials();
    rlDrawRenderBatchActive();

    const Matrix identity = MatrixIdentity();
    const Matrix matView = rlGetMatrixModelview();
    const Matrix matProj = rlGetMatrixProjection();
    const bool directPath =
        (matModelLoc_ != -1 && matViewLoc_ != -1 && matProjLoc_ != -1);

    const auto drawMeshRaw = [](const Mesh* mesh) {
        if (mesh->vaoId == 0) return;
        rlEnableVertexArray(mesh->vaoId);
        if (mesh->indices != nullptr) {
            rlDrawVertexArrayElements(0, mesh->triangleCount * 3, nullptr);
        } else {
            rlDrawVertexArray(0, mesh->vertexCount);
        }
    };

    // PASS 1: Hardware Depth-Only Z-Prepass across all queued Near + Far static
    // world VAOs (buildings, facilities, roads, basement, terrain). Zero color
    // writes, zero texture fetches, zero light loops — populates the hardware
    // Z-buffer at double/quadruple Z-only pixel rate so Pass 2 shades ONLY the
    // visible front-most pixel at every screen coordinate (1.0x overdraw)!
    const bool doZPrepass = depthOnlyReady_ && directPath;
    if (doZPrepass) {
        glColorMask(0, 0, 0, 0);
        glDepthMask(1);
        glDepthFunc(kGlLess);
        rlEnableShader(depthOnlyShader_.id);
        rlSetUniformMatrix(depthMatModelLoc_, identity);
        rlSetUniformMatrix(depthMatViewLoc_, matView);
        rlSetUniformMatrix(depthMatProjLoc_, matProj);
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            for (const Mesh* mesh : queuedStaticMeshesNear_[s]) drawMeshRaw(mesh);
        }
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            for (const Mesh* mesh : queuedStaticMeshesFar_[s]) drawMeshRaw(mesh);
        }
        rlDisableVertexArray();
        glColorMask(1, 1, 1, 1);
        glDepthFunc(kGlLequal);
        glDepthMask(0);
    }

    // PASS 2: Direct-VAO Zero-Overdraw PBR Shading Pass.
    // Binds shader + matrices ONCE, and binds diffuse/normal textures & PBR
    // uniforms ONCE per SurfaceKind (eliminating per-mesh DrawMesh state churn
    // and merging Near + Far surface binds now that Z is already populated).
    if (directPath) {
        rlEnableShader(shader_.id);
        rlSetUniformMatrix(matModelLoc_, identity);
        rlSetUniformMatrix(matViewLoc_, matView);
        rlSetUniformMatrix(matProjLoc_, matProj);
        if (colDiffuseLoc_ != -1) {
            const float white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            rlSetUniform(colDiffuseLoc_, white, SHADER_UNIFORM_VEC4, 1);
        }
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            auto& nearList = queuedStaticMeshesNear_[s];
            auto& farList = queuedStaticMeshesFar_[s];
            if (nearList.empty() && farList.empty()) continue;

            bindSurfacePbrAndNormal(static_cast<SurfaceKind>(s));
            const unsigned int texId =
                staticMaterials_[s].maps[MATERIAL_MAP_DIFFUSE].texture.id;
            rlActiveTextureSlot(0);
            rlEnableTexture(texId != 0 ? texId : rlGetTextureIdDefault());

            for (const Mesh* mesh : nearList) drawMeshRaw(mesh);
            for (const Mesh* mesh : farList) drawMeshRaw(mesh);

            ++lastFlushedSurfaceGroups_;
            const int totalMeshes =
                static_cast<int>(nearList.size() + farList.size());
            if (s == static_cast<int>(SurfaceKind::Concrete)) {
                lastFlushedConcreteCubes_ += totalMeshes;
            } else if (s == static_cast<int>(SurfaceKind::Metal)) {
                lastFlushedMetalCubes_ += totalMeshes;
            }
            nearList.clear();
            farList.clear();
        }
        rlDisableVertexArray();
        if (doZPrepass) {
            glDepthMask(1);
            glDepthFunc(kGlLess);
        }
        rlActiveTextureSlot(1);
        rlDisableTexture();
        rlActiveTextureSlot(0);
        rlEnableTexture(rlGetTextureIdDefault());
        rlSetShader(shader_.id, shader_.locs);
    } else {
        auto flushBand = [&](std::vector<const Mesh*> (&queues)[kSurfaceKindCount]) {
            for (int s = 0; s < kSurfaceKindCount; ++s) {
                auto& list = queues[s];
                if (list.empty()) continue;
                bindSurfacePbrAndNormal(static_cast<SurfaceKind>(s));
                Material& mat = staticMaterials_[s];
                for (const Mesh* mesh : list) {
                    DrawMesh(*mesh, mat, identity);
                }
                ++lastFlushedSurfaceGroups_;
                if (s == static_cast<int>(SurfaceKind::Concrete)) {
                    lastFlushedConcreteCubes_ += static_cast<int>(list.size());
                } else if (s == static_cast<int>(SurfaceKind::Metal)) {
                    lastFlushedMetalCubes_ += static_cast<int>(list.size());
                }
                list.clear();
            }
        };
        flushBand(queuedStaticMeshesNear_);
        flushBand(queuedStaticMeshesFar_);
    }
}

namespace {
std::vector<Mesh> gDeferredMeshUnloads;
int gFrameMeshBakes = 0;
}  // namespace

void deferUnloadMesh(Mesh& mesh) {
    if (mesh.vertexCount <= 0 && mesh.vaoId == 0 && mesh.vboId == nullptr) {
        mesh = Mesh{};
        return;
    }
    gDeferredMeshUnloads.push_back(mesh);
    mesh = Mesh{};
}

int flushDeferredMeshUnloads(int maxCount) {
    if (maxCount <= 0 || gDeferredMeshUnloads.empty()) return 0;
    int unloaded = 0;
    while (unloaded < maxCount && !gDeferredMeshUnloads.empty()) {
        Mesh m = gDeferredMeshUnloads.back();
        gDeferredMeshUnloads.pop_back();
        if (m.vertexCount > 0 || m.vaoId != 0 || m.vboId != nullptr) {
            UnloadMesh(m);
            ++unloaded;
        }
    }
    return unloaded;
}

void flushAllDeferredMeshUnloads() {
    while (!gDeferredMeshUnloads.empty()) {
        Mesh m = gDeferredMeshUnloads.back();
        gDeferredMeshUnloads.pop_back();
        if (m.vertexCount > 0 || m.vaoId != 0 || m.vboId != nullptr) {
            UnloadMesh(m);
        }
    }
}

size_t pendingDeferredMeshUnloadCount() {
    return gDeferredMeshUnloads.size();
}

void beginFrameMeshBakeBudget() {
    gFrameMeshBakes = 0;
}

bool tryConsumeFrameMeshBakeBudget(bool criticalDestruction) {
    const int limit = criticalDestruction ? 2 : 1;
    if (gFrameMeshBakes >= limit) return false;
    ++gFrameMeshBakes;
    return true;
}

int frameMeshBakesConsumed() {
    return gFrameMeshBakes;
}

void LightingSystem::prewarmEffectsAssets() const {
    if (!ready_) return;
    ensureStaticMaterials();
    ensureOrbAssets();
    ensureConeAssets();
    ensureSkyAssets();
}

StaticCubeMeshCache::~StaticCubeMeshCache() {
    for (Mesh& mesh : meshes) {
        if (mesh.vertexCount > 0 || mesh.vaoId != 0 || mesh.vboId != nullptr) {
            deferUnloadMesh(mesh);
        }
    }
}

namespace {
/** Basis-and-scale transform: local X/Y/Z axes map to x/y/z with the given
 *  scales, positioned at pos (raylib's row-major Matrix layout). */
Matrix BasisScaleMatrix(const Vector3& x, const Vector3& y, const Vector3& z,
                        const Vector3& pos, float sx, float sy, float sz) {
    return Matrix{x.x * sx, y.x * sy, z.x * sz, pos.x,
                  x.y * sx, y.y * sy, z.y * sz, pos.y,
                  x.z * sx, y.z * sy, z.z * sz, pos.z,
                  0.0f,     0.0f,     0.0f,     1.0f};
}

/** Unit quad in local XY facing +Z (half-extent 1), scaled by the matrix. */
Mesh MakeGlowQuadMesh(unsigned char r, unsigned char g, unsigned char b) {
    Mesh mesh{};
    mesh.vertexCount = 4;
    mesh.triangleCount = 2;
    mesh.vertices = static_cast<float*>(RL_MALLOC(4 * 3 * sizeof(float)));
    mesh.normals = static_cast<float*>(RL_MALLOC(4 * 3 * sizeof(float)));
    mesh.texcoords = static_cast<float*>(RL_MALLOC(4 * 2 * sizeof(float)));
    mesh.colors = static_cast<unsigned char*>(RL_MALLOC(4 * 4 * sizeof(unsigned char)));
    mesh.indices = static_cast<unsigned short*>(RL_MALLOC(6 * sizeof(unsigned short)));
    const float verts[4][3] = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}};
    const float uvs[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (int i = 0; i < 4; ++i) {
        mesh.vertices[i * 3 + 0] = verts[i][0];
        mesh.vertices[i * 3 + 1] = verts[i][1];
        mesh.vertices[i * 3 + 2] = verts[i][2];
        mesh.normals[i * 3 + 0] = 0.0f;
        mesh.normals[i * 3 + 1] = 0.0f;
        mesh.normals[i * 3 + 2] = 1.0f;
        mesh.texcoords[i * 2 + 0] = uvs[i][0];
        mesh.texcoords[i * 2 + 1] = uvs[i][1];
        mesh.colors[i * 4 + 0] = r;
        mesh.colors[i * 4 + 1] = g;
        mesh.colors[i * 4 + 2] = b;
        mesh.colors[i * 4 + 3] = 0;  // emissive marker (alpha 0)
    }
    mesh.indices[0] = 0;
    mesh.indices[1] = 1;
    mesh.indices[2] = 2;
    mesh.indices[3] = 0;
    mesh.indices[4] = 2;
    mesh.indices[5] = 3;
    UploadMesh(&mesh, false);
    return mesh;
}

}  // namespace

void LightingSystem::ensureOrbAssets() const {
    if (orbAssetsReady_) return;
    // One radial-gradient sprite: white-hot center falling smoothly to black.
    // With additive blending black contributes nothing, so a single grayscale
    // gradient serves both the tight lamp core and the wide soft halo. Two
    // quads (8 triangles) replace the old 2x sphere shells (~320 triangles).
    constexpr int kGlowSize = 64;
    Image img = GenImageColor(kGlowSize, kGlowSize, Color{0, 0, 0, 255});
    auto* pixels = static_cast<Color*>(img.data);
    const float half = kGlowSize * 0.5f;
    for (int y = 0; y < kGlowSize; ++y) {
        for (int x = 0; x < kGlowSize; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f - half) / half;
            const float dy = (static_cast<float>(y) + 0.5f - half) / half;
            const float d = std::sqrt(dx * dx + dy * dy);
            float v = std::max(0.0f, 1.0f - d);
            v = v * v * (3.0f - 2.0f * v);  // smooth falloff, hot center
            const unsigned char level =
                static_cast<unsigned char>(std::min(255.0f, v * 255.0f));
            pixels[y * kGlowSize + x] = Color{level, level, level, 255};
        }
    }
    orbGlowTexture_ = LoadTextureFromImage(img);
    UnloadImage(img);

    // Core: near-white hot lamp face. Halo: warm amber, well under half
    // brightness so the glow reads as a haze around a defined light.
    orbCoreMesh_ = MakeGlowQuadMesh(255, 244, 208);
    orbHaloMesh_ = MakeGlowQuadMesh(97, 78, 48);
    visorRedMesh_ = MakeGlowQuadMesh(255, 48, 42);
    visorBlueMesh_ = MakeGlowQuadMesh(82, 168, 255);

    orbMaterial_ = LoadMaterialDefault();
    orbMaterial_.shader = shader_;
    orbMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = orbGlowTexture_;
    orbAssetsReady_ = true;
}

void LightingSystem::drawLightOrb(const Vector3& position, float radius, bool oval,
                                  const Vector3& normal) const {
    if (!ready_) return;
    ensureOrbAssets();
    if (!orbAssetsReady_) return;

    // Wall-aligned basis: local X/Y span the surface, local Z is the outward
    // normal. The flat glow quads then hug the wall and depth testing hides
    // them from behind - the glow cannot bleed through to the other side.
    Vector3 n = normal;
    if (Vector3LengthSqr(n) < 1e-6f) {
        // No surface given: billboard toward the camera (legacy behavior).
        n = Vector3Normalize(Vector3Subtract(lastCameraPos_, position));
    }
    n = Vector3Normalize(n);
    const Vector3 t = std::fabs(n.y) > 0.99f
                          ? Vector3{1.0f, 0.0f, 0.0f}
                          : Vector3Normalize(Vector3CrossProduct(Vector3{0.0f, 1.0f, 0.0f}, n));
    const Vector3 b = Vector3CrossProduct(n, t);

    const float coreX = radius * (oval ? 1.25f : 1.0f);
    const float coreY = radius * (oval ? 0.62f : 1.0f);
    // Small outward offsets keep the quads clear of the wall surface (no
    // z-fighting); the halo sits a touch closer so the core draws over it.
    const Vector3 corePos = Vector3Add(position, Vector3Scale(n, 0.035f));
    const Vector3 haloPos = Vector3Add(position, Vector3Scale(n, 0.015f));
    const Matrix core =
        BasisScaleMatrix(t, b, n, corePos, coreX, coreY, radius * 0.5f);
    const Matrix halo = BasisScaleMatrix(t, b, n, haloPos, coreX * 2.2f, coreY * 2.2f,
                                         radius * 0.5f);
    // The caller owns the BLEND_ADDITIVE bracket: orb quads are issued in
    // runs (all fixture orbs of a frame), so one blend pair covers the whole
    // run instead of flipping render state per orb.
    DrawMesh(orbHaloMesh_, orbMaterial_, halo);
    DrawMesh(orbCoreMesh_, orbMaterial_, core);
}

void LightingSystem::drawVisorGlowOrb(const Vector3& position, float halfWidth,
                                      float halfHeight, bool friendly) const {
    if (!ready_) return;
    ensureOrbAssets();
    if (!orbAssetsReady_) return;

    // Billboard toward camera so distant visors never vanish edge-on and
    // always cover multiple screen pixels without rasterization flicker.
    Vector3 n = Vector3Subtract(lastCameraPos_, position);
    const float lenSq = Vector3LengthSqr(n);
    if (lenSq < 1e-6f) return;
    n = Vector3Scale(n, 1.0f / std::sqrt(lenSq));
    const Vector3 t = std::fabs(n.y) > 0.99f
                          ? Vector3{1.0f, 0.0f, 0.0f}
                          : Vector3Normalize(Vector3CrossProduct(Vector3{0.0f, 1.0f, 0.0f}, n));
    const Vector3 b = Vector3CrossProduct(n, t);

    const Matrix mat = BasisScaleMatrix(t, b, n, position, halfWidth, halfHeight, 1.0f);
    DrawMesh(friendly ? visorBlueMesh_ : visorRedMesh_, orbMaterial_, mat);
}

void LightingSystem::ensureConeAssets() const {
    if (coneAssetsReady_) return;

    // Smoothly fading open cone from z = 0 (narrow lens) to z = 1 (wide faded
    // tip). Vertex colors ramp smoothly from bright near the lens to pure
    // black at the far edge so additive blending produces a seamless beam
    // haze with no hard end cap.
    constexpr int kSlices = 14;
    constexpr int kRings = 4;  // 3 frustum bands along z
    const float ringZ[kRings] = {0.0f, 0.18f, 0.55f, 1.0f};
    const float ringR[kRings] = {0.04f, 0.22f, 0.58f, 1.0f};
    const float ringFade[kRings] = {1.0f, 0.58f, 0.18f, 0.0f};

    const int quadCount = kSlices * (kRings - 1);
    const int vertexCount = quadCount * 4;
    Mesh mesh{};
    mesh.vertexCount = vertexCount;
    mesh.triangleCount = quadCount * 2;
    mesh.vertices = static_cast<float*>(RL_MALLOC(static_cast<size_t>(vertexCount) * 3 * sizeof(float)));
    mesh.normals = static_cast<float*>(RL_MALLOC(static_cast<size_t>(vertexCount) * 3 * sizeof(float)));
    mesh.texcoords = static_cast<float*>(RL_MALLOC(static_cast<size_t>(vertexCount) * 2 * sizeof(float)));
    mesh.colors = static_cast<unsigned char*>(RL_MALLOC(static_cast<size_t>(vertexCount) * 4 * sizeof(unsigned char)));
    mesh.indices = static_cast<unsigned short*>(RL_MALLOC(static_cast<size_t>(quadCount) * 6 * sizeof(unsigned short)));

    int v = 0;
    int q = 0;
    for (int r = 0; r < kRings - 1; ++r) {
        const float z0 = ringZ[r];
        const float z1 = ringZ[r + 1];
        const float rad0 = ringR[r];
        const float rad1 = ringR[r + 1];
        const unsigned char c0 = static_cast<unsigned char>(std::clamp(ringFade[r] * 255.0f, 0.0f, 255.0f));
        const unsigned char c1 = static_cast<unsigned char>(std::clamp(ringFade[r + 1] * 255.0f, 0.0f, 255.0f));
        for (int s = 0; s < kSlices; ++s) {
            const float a0 = (2.0f * PI * static_cast<float>(s)) / static_cast<float>(kSlices);
            const float a1 = (2.0f * PI * static_cast<float>(s + 1)) / static_cast<float>(kSlices);
            const float ca0 = std::cos(a0), sa0 = std::sin(a0);
            const float ca1 = std::cos(a1), sa1 = std::sin(a1);
            const Vector3 pts[4] = {
                {ca0 * rad0, sa0 * rad0, z0},
                {ca1 * rad0, sa1 * rad0, z0},
                {ca1 * rad1, sa1 * rad1, z1},
                {ca0 * rad1, sa0 * rad1, z1},
            };
            const unsigned char fades[4] = {c0, c0, c1, c1};
            const unsigned short base = static_cast<unsigned short>(v);
            for (int k = 0; k < 4; ++k) {
                mesh.vertices[v * 3 + 0] = pts[k].x;
                mesh.vertices[v * 3 + 1] = pts[k].y;
                mesh.vertices[v * 3 + 2] = pts[k].z;
                mesh.normals[v * 3 + 0] = 0.0f;
                mesh.normals[v * 3 + 1] = 1.0f;
                mesh.normals[v * 3 + 2] = 0.0f;
                mesh.texcoords[v * 2 + 0] = 0.0f;
                mesh.texcoords[v * 2 + 1] = 0.0f;
                mesh.colors[v * 4 + 0] = fades[k];
                mesh.colors[v * 4 + 1] = fades[k];
                mesh.colors[v * 4 + 2] = fades[k];
                mesh.colors[v * 4 + 3] = 255;
                ++v;
            }
            mesh.indices[q * 6 + 0] = base;
            mesh.indices[q * 6 + 1] = static_cast<unsigned short>(base + 1);
            mesh.indices[q * 6 + 2] = static_cast<unsigned short>(base + 2);
            mesh.indices[q * 6 + 3] = base;
            mesh.indices[q * 6 + 4] = static_cast<unsigned short>(base + 2);
            mesh.indices[q * 6 + 5] = static_cast<unsigned short>(base + 3);
            ++q;
        }
    }
    UploadMesh(&mesh, false);
    coneMesh_ = mesh;
    coneMaterial_ = LoadMaterialDefault();
    coneAssetsReady_ = true;
}

void LightingSystem::drawVolumetricCone(const Vector3& origin, const Vector3& direction,
                                        float length, float endRadius, Color color,
                                        float opacity) const {
    ensureConeAssets();
    if (!coneAssetsReady_ || length <= 0.01f || opacity <= 0.001f) return;

    const float dirLenSq = Vector3LengthSqr(direction);
    if (dirLenSq < 1e-6f) return;
    const Vector3 zAxis = Vector3Scale(direction, 1.0f / std::sqrt(dirLenSq));
    const Vector3 refUp = std::fabs(zAxis.y) > 0.99f ? Vector3{1.0f, 0.0f, 0.0f}
                                                     : Vector3{0.0f, 1.0f, 0.0f};
    const Vector3 xAxis = Vector3Normalize(Vector3CrossProduct(refUp, zAxis));
    const Vector3 yAxis = Vector3CrossProduct(zAxis, xAxis);

    const float scale = std::clamp(opacity, 0.0f, 1.0f);
    coneMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = Color{
        static_cast<unsigned char>(std::clamp(static_cast<float>(color.r) * scale, 0.0f, 255.0f)),
        static_cast<unsigned char>(std::clamp(static_cast<float>(color.g) * scale, 0.0f, 255.0f)),
        static_cast<unsigned char>(std::clamp(static_cast<float>(color.b) * scale, 0.0f, 255.0f)),
        255};
    const Matrix mat =
        BasisScaleMatrix(xAxis, yAxis, zAxis, origin, endRadius, endRadius, length);
    DrawMesh(coneMesh_, coneMaterial_, mat);
}
void LightingSystem::queueLightOrb(const Vector3& position, float radius, bool oval,
                                   const Vector3& normal) const {
    if (!ready_ || shadowPassActive_) return;
    queuedLightOrbs_.push_back(QueuedLightOrb{position, radius, oval, normal});
}

void LightingSystem::queueVisorGlowOrb(const Vector3& position, float halfWidth,
                                       float halfHeight, bool friendly) const {
    if (!ready_ || shadowPassActive_) return;
    queuedVisorOrbs_.push_back(QueuedVisorOrb{position, halfWidth, halfHeight, friendly});
}

void LightingSystem::flushQueuedOrbs() const {
    if (queuedLightOrbs_.empty() && queuedVisorOrbs_.empty()) return;
    ensureOrbAssets();
    if (!orbAssetsReady_) {
        queuedLightOrbs_.clear();
        queuedVisorOrbs_.clear();
        return;
    }

    // Batch every building fixture orb and distant visor orb in the frame into
    // a single rlgl quad batch under ONE additive blend bracket instead of
    // issuing 2 DrawMesh calls per orb (~2000 draw calls on dense city maps).
    const auto emitOrbQuad = [&](const Vector3& pos, const Vector3& t, const Vector3& b,
                                 const Vector3& n, float hx, float hy,
                                 unsigned char r, unsigned char g, unsigned char bl) {
        rlCheckRenderBatchLimit(4);
        const Vector3 tx = Vector3Scale(t, hx);
        const Vector3 by = Vector3Scale(b, hy);
        const Vector3 p0 = Vector3Subtract(Vector3Subtract(pos, tx), by);
        const Vector3 p1 = Vector3Subtract(Vector3Add(pos, tx), by);
        const Vector3 p2 = Vector3Add(Vector3Add(pos, tx), by);
        const Vector3 p3 = Vector3Add(Vector3Subtract(pos, tx), by);
        rlColor4ub(r, g, bl, 0);  // alpha = 0 -> emissive shader path
        rlNormal3f(n.x, n.y, n.z);
        rlTexCoord2f(0.0f, 0.0f); rlVertex3f(p0.x, p0.y, p0.z);
        rlTexCoord2f(1.0f, 0.0f); rlVertex3f(p1.x, p1.y, p1.z);
        rlTexCoord2f(1.0f, 1.0f); rlVertex3f(p2.x, p2.y, p2.z);
        rlTexCoord2f(0.0f, 1.0f); rlVertex3f(p3.x, p3.y, p3.z);
    };

    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    rlActiveTextureSlot(0);
    rlSetTexture(orbGlowTexture_.id);
    rlBegin(RL_QUADS);
    constexpr float kOrbHaloMaxDistSq = 180.0f * 180.0f;
    for (const QueuedLightOrb& orb : queuedLightOrbs_) {
        Vector3 n = orb.normal;
        const float nLenSq = Vector3LengthSqr(n);
        if (nLenSq < 1e-6f) {
            n = Vector3Subtract(lastCameraPos_, orb.position);
        }
        const float lenSq = Vector3LengthSqr(n);
        if (lenSq < 1e-6f) continue;
        n = Vector3Scale(n, 1.0f / std::sqrt(lenSq));
        const Vector3 t = std::fabs(n.y) > 0.99f
                              ? Vector3{1.0f, 0.0f, 0.0f}
                              : Vector3Normalize(Vector3CrossProduct(Vector3{0.0f, 1.0f, 0.0f}, n));
        const Vector3 b = Vector3CrossProduct(n, t);
        const float coreX = orb.radius * (orb.oval ? 1.25f : 1.0f);
        const float coreY = orb.radius * (orb.oval ? 0.62f : 1.0f);
        const float camDistSq = Vector3DistanceSqr(lastCameraPos_, orb.position);
        if (camDistSq < kOrbHaloMaxDistSq) {
            const Vector3 haloPos = Vector3Add(orb.position, Vector3Scale(n, 0.015f));
            emitOrbQuad(haloPos, t, b, n, coreX * 2.2f, coreY * 2.2f, 97, 78, 48);
        }
        const Vector3 corePos = Vector3Add(orb.position, Vector3Scale(n, 0.035f));
        emitOrbQuad(corePos, t, b, n, coreX, coreY, 255, 244, 208);
    }
    for (const QueuedVisorOrb& visor : queuedVisorOrbs_) {
        Vector3 n = Vector3Subtract(lastCameraPos_, visor.position);
        const float lenSq = Vector3LengthSqr(n);
        if (lenSq < 1e-6f) continue;
        n = Vector3Scale(n, 1.0f / std::sqrt(lenSq));
        const Vector3 t = std::fabs(n.y) > 0.99f
                              ? Vector3{1.0f, 0.0f, 0.0f}
                              : Vector3Normalize(Vector3CrossProduct(Vector3{0.0f, 1.0f, 0.0f}, n));
        const Vector3 b = Vector3CrossProduct(n, t);
        if (visor.friendly) {
            emitOrbQuad(visor.position, t, b, n, visor.halfW, visor.halfH, 82, 168, 255);
        } else {
            emitOrbQuad(visor.position, t, b, n, visor.halfW, visor.halfH, 255, 48, 42);
        }
    }
    rlEnd();
    rlDrawRenderBatchActive();
    rlSetTexture(rlGetTextureIdDefault());
    rlEnableDepthMask();
    EndBlendMode();

    queuedLightOrbs_.clear();
    queuedVisorOrbs_.clear();
}

void LightingSystem::flushWorldDraws() const {
    const SurfaceKind order[] = {
        SurfaceKind::Concrete, SurfaceKind::Brick, SurfaceKind::Metal,
        SurfaceKind::FacadeTrim, SurfaceKind::IndustrialFloor,
        SurfaceKind::IndustrialWall, SurfaceKind::Asphalt, SurfaceKind::Sidewalk,
        SurfaceKind::Sand, SurfaceKind::EmissivePanel, SurfaceKind::Default};
    int surfaceGroups = 0;
    int concreteCubes = 0;
    int metalCubes = 0;
    for (const SurfaceKind surface : order) {
        auto& bucket = pendingBySurface_[static_cast<int>(surface)];
        const int cubeCount = static_cast<int>(bucket.size());
        if (cubeCount == 0) continue;
        ++surfaceGroups;
        if (surface == SurfaceKind::Concrete) concreteCubes = cubeCount;
        if (surface == SurfaceKind::Metal) metalCubes = cubeCount;

        bindSurfacePbrAndNormal(surface);

        const Texture2D& texture = surfaceTextures_.textureFor(surface);
        const unsigned int textureId =
            texture.id != 0 ? texture.id : rlGetTextureIdDefault();
        rlActiveTextureSlot(0);
        rlSetTexture(textureId);

        rlBegin(RL_QUADS);
        for (const PendingCube& cube : bucket) emitCube(cube);
        rlEnd();
        rlDrawRenderBatchActive();
        bucket.clear();
    }

    lastFlushedSurfaceGroups_ += surfaceGroups;
    lastFlushedConcreteCubes_ += concreteCubes;
    lastFlushedMetalCubes_ += metalCubes;
    if (useNormalMapLoc_ != -1) {
        const int off = 0;
        SetShaderValue(shader_, useNormalMapLoc_, &off, SHADER_UNIFORM_INT);
    }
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

void LightingSystem::bindRobotMetalMaterial(float metallic, float roughness, float ao,
                                            float normalStrength) const {
    if (!ready_) return;
    setMaterial(metallic, roughness, ao);
    const bool hasNormal = normalStrength > 0.001f && surfaceTextures_.hasRobotMetalNormal();
    if (useNormalMapLoc_ != -1) {
        const int flag = hasNormal ? 1 : 0;
        SetShaderValue(shader_, useNormalMapLoc_, &flag, SHADER_UNIFORM_INT);
    }
    if (normalStrengthLoc_ != -1) {
        SetShaderValue(shader_, normalStrengthLoc_, &normalStrength, SHADER_UNIFORM_FLOAT);
    }
    if (hasNormal) {
        rlActiveTextureSlot(1);
        rlEnableTexture(surfaceTextures_.robotMetalNormalTexture().id);
        rlActiveTextureSlot(0);
    } else {
        rlActiveTextureSlot(1);
        rlDisableTexture();
        rlActiveTextureSlot(0);
    }
}

void LightingSystem::clearNormalMap() const {
    if (!ready_) return;
    if (useNormalMapLoc_ != -1) {
        const int off = 0;
        SetShaderValue(shader_, useNormalMapLoc_, &off, SHADER_UNIFORM_INT);
    }
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
}

void LightingSystem::setAmbientFloor(float level) const {
    if (!ready_) return;
    const float color[3] = {level, level, level};
    SetShaderValue(shader_,
                   ambientLoc_ != -1 ? ambientLoc_
                                     : GetShaderLocation(shader_, "ambientColor"),
                   color, SHADER_UNIFORM_VEC3);
}
