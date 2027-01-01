#include "world/SurfaceTextures.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <future>
#include <mutex>
#include <vector>

namespace {
constexpr int kTextureSize = 256;

struct CpuRgbaImage {
    int width = 0;
    int height = 0;
    std::vector<Color> pixels;
    [[nodiscard]] bool valid() const {
        return width > 0 && height > 0 &&
               pixels.size() == static_cast<size_t>(width) * static_cast<size_t>(height);
    }
};

struct CpuTexturePair {
    CpuRgbaImage diff;
    CpuRgbaImage nor;
};

struct PreparedTextures {
    CpuTexturePair robotMetal;
    CpuTexturePair weaponMetal;
    CpuTexturePair facadeTrim;
    CpuTexturePair industrialFloor;
    CpuTexturePair industrialWall;
    CpuRgbaImage emissivePanel;
    std::array<Image, kSurfaceKindCount> bundledDiff{};
    std::array<Image, kSurfaceKindCount> bundledNor{};
    std::array<CpuRgbaImage, kSurfaceKindCount> fallbackDiff{};
};

struct SharedGpuTextureCache {
    Texture2D diffuse[kSurfaceKindCount]{};
    Texture2D normal[kSurfaceKindCount]{};
    Texture2D robotMetal{};
    Texture2D robotMetalNormal{};
    Texture2D weaponMetal{};
    Texture2D weaponMetalNormal{};
    Texture2D flatNormal{};
    int cc0Loaded = 0;
    bool uploaded = false;
};

std::mutex gPrewarmMutex;
std::future<PreparedTextures> gPrewarmFuture;
bool gPrewarmStarted = false;
SharedGpuTextureCache gSharedGpu{};

inline uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

inline float hash01(uint32_t value) {
    return static_cast<float>(hash32(value) & 0xFFFFFFu) * (1.0f / static_cast<float>(0xFFFFFFu));
}

inline float smoothStep(float edge0, float edge1, float value) {
    const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float lerp(float a, float b, float t) { return a + (b - a) * t; }

inline int fastWrap(int i, int repeat) {
    if ((repeat & (repeat - 1)) == 0) return i & (repeat - 1);
    const int m = i % repeat;
    return m < 0 ? (m + repeat) : m;
}

inline float periodicNoise(float x, float y, int repeatX, int repeatY, uint32_t seed) {
    const float cellX = x * static_cast<float>(repeatX);
    const float cellY = y * static_cast<float>(repeatY);
    const int ix = (cellX >= 0.0f) ? static_cast<int>(cellX) : static_cast<int>(std::floor(cellX));
    const int iy = (cellY >= 0.0f) ? static_cast<int>(cellY) : static_cast<int>(std::floor(cellY));
    const float tx = cellX - static_cast<float>(ix);
    const float ty = cellY - static_cast<float>(iy);
    const int x0 = fastWrap(ix, repeatX);
    const int y0 = fastWrap(iy, repeatY);
    const int x1 = (x0 + 1 == repeatX) ? 0 : (x0 + 1);
    const int y1 = (y0 + 1 == repeatY) ? 0 : (y0 + 1);

    const uint32_t sx0 = seed ^ (static_cast<uint32_t>(x0) * 0x9e3779b1u);
    const uint32_t sx1 = seed ^ (static_cast<uint32_t>(x1) * 0x9e3779b1u);
    const uint32_t sy0 = static_cast<uint32_t>(y0) * 0x85ebca77u;
    const uint32_t sy1 = static_cast<uint32_t>(y1) * 0x85ebca77u;

    const float u = tx * tx * tx * (tx * (tx * 6.0f - 15.0f) + 10.0f);
    const float v = ty * ty * ty * (ty * (ty * 6.0f - 15.0f) + 10.0f);
    const float a = lerp(hash01(sx0 ^ sy0), hash01(sx1 ^ sy0), u);
    const float b = lerp(hash01(sx0 ^ sy1), hash01(sx1 ^ sy1), u);
    return lerp(a, b, v);
}

float fbm(float x, float y, int baseRepeat, int octaves, uint32_t seed) {
    float total = 0.0f;
    float amplitude = 1.0f;
    float norm = 0.0f;
    int repeat = baseRepeat;
    for (int octave = 0; octave < octaves; ++octave) {
        total += periodicNoise(x, y, repeat, repeat, seed + static_cast<uint32_t>(octave) * 0x632be5abu) *
                 amplitude;
        norm += amplitude;
        amplitude *= 0.5f;
        repeat *= 2;
    }
    return total / norm;
}

Texture2D uploadCpuRgba(const CpuRgbaImage& src) {
    if (!src.valid()) return Texture2D{};
    Image img{};
    img.data = const_cast<Color*>(src.pixels.data());
    img.width = src.width;
    img.height = src.height;
    img.mipmaps = 1;
    img.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    Texture2D tex = LoadTextureFromImage(img);
    if (tex.id != 0) {
        GenTextureMipmaps(&tex);
        SetTextureFilter(tex, TEXTURE_FILTER_ANISOTROPIC_4X);
        SetTextureWrap(tex, TEXTURE_WRAP_REPEAT);
    }
    return tex;
}

CpuRgbaImage buildDetailCpu(const std::vector<float>& raw, float targetMean) {
    float sum = 0.0f;
    for (const float value : raw) sum += value;
    const float mean = raw.empty() ? 1.0f : sum / static_cast<float>(raw.size());
    const float scale = mean > 1e-5f ? targetMean / mean : 1.0f;

    CpuRgbaImage out;
    out.width = kTextureSize;
    out.height = kTextureSize;
    out.pixels.resize(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        const float value = std::clamp(raw[i] * scale, 0.0f, 1.0f);
        const auto channel = static_cast<unsigned char>(value * 255.0f + 0.5f);
        out.pixels[i] = Color{channel, channel, channel, 255};
    }
    return out;
}

CpuRgbaImage makeConcreteCpu() {
    std::vector<float> values(static_cast<size_t>(kTextureSize) * kTextureSize);
    for (int y = 0; y < kTextureSize; ++y) {
        for (int x = 0; x < kTextureSize; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kTextureSize);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kTextureSize);

            const float mottle = fbm(u, v, 3, 5, 0x1b873593u);
            const float broad = periodicNoise(u, v, 4, 4, 0x27d4eb2fu);
            const float fine = periodicNoise(u, v, 96, 96, 0x165667b1u);
            const float stain = periodicNoise(u, v, 12, 2, 0x9e3779b9u);
            const float pores = periodicNoise(u, v, 110, 110, 0x85ebca6bu);
            const float pore = smoothStep(0.84f, 0.97f, pores);
            const float ridge = fbm(u, v, 4, 4, 0xc2b2ae35u);
            const float crackLine = 1.0f - smoothStep(0.0f, 0.022f, std::abs(ridge - 0.5f));
            const float crackMask = smoothStep(0.54f, 0.70f, periodicNoise(u, v, 3, 3, 0x27d4eb2fu));

            const float value = 0.80f + (mottle - 0.5f) * 0.20f +
                                (broad - 0.5f) * 0.10f + (fine - 0.5f) * 0.05f -
                                (stain - 0.5f) * 0.07f - pore * 0.10f -
                                crackLine * crackMask * 0.09f;
            values[static_cast<size_t>(y) * kTextureSize + x] = std::clamp(value, 0.0f, 1.0f);
        }
    }
    return buildDetailCpu(values, 0.93f);
}

CpuRgbaImage makeMetalCpu(uint32_t seed, float brushStrength, float oxideAmount,
                          float pitAmount, float targetMean) {
    std::vector<float> values(static_cast<size_t>(kTextureSize) * kTextureSize);
    for (int y = 0; y < kTextureSize; ++y) {
        for (int x = 0; x < kTextureSize; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kTextureSize);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kTextureSize);

            const float brushFine = periodicNoise(u, v, 160, 6, seed);
            const float brushBroad = periodicNoise(u, v, 38, 2, seed ^ 0x9e3779b9u);
            const float mottle = fbm(u, v, 4, 4, seed ^ 0x85ebca6bu);
            const float oxideNoise = fbm(u, v, 3, 3, seed ^ 0xc2b2ae35u);
            const float oxide = smoothStep(0.52f, 0.74f, oxideNoise);
            const float pits = periodicNoise(u, v, 110, 110, seed ^ 0x27d4eb2fu);
            const float pit = smoothStep(0.83f, 0.97f, pits);
            const float scratchNoise = periodicNoise(u, v, 220, 5, seed ^ 0x165667b1u);
            const float scratch = smoothStep(0.92f, 1.0f, scratchNoise);

            const float value = 0.84f + (brushFine - 0.5f) * brushStrength +
                                (brushBroad - 0.5f) * 0.08f + (mottle - 0.5f) * 0.09f -
                                oxide * oxideAmount - pit * pitAmount - scratch * 0.08f;
            values[static_cast<size_t>(y) * kTextureSize + x] = std::clamp(value, 0.0f, 1.0f);
        }
    }
    return buildDetailCpu(values, targetMean);
}

/**
 * Pure-CPU helper: build a W x H grayscale diffuse + matching Sobel normal map
 * pair (clamped or wrap-around sampling) without touching OpenGL.
 */
CpuTexturePair buildCpuPair(int W, int H, const std::vector<float>& diff,
                            const std::vector<float>& height, float targetMean,
                            float bumpScale, bool wrapSampling) {
    CpuTexturePair out;
    out.diff.width = W;
    out.diff.height = H;
    out.diff.pixels.resize(static_cast<size_t>(W) * static_cast<size_t>(H));
    out.nor.width = W;
    out.nor.height = H;
    out.nor.pixels.resize(static_cast<size_t>(W) * static_cast<size_t>(H));

    float sum = 0.0f;
    for (const float value : diff) sum += value;
    const float mean = diff.empty() ? 1.0f : (sum / static_cast<float>(diff.size()));
    const float scale = mean > 1e-5f ? (targetMean / mean) : 1.0f;

    for (size_t i = 0; i < diff.size(); ++i) {
        const auto ch = static_cast<unsigned char>(
            std::clamp(diff[i] * scale, 0.0f, 1.0f) * 255.0f + 0.5f);
        out.diff.pixels[i] = Color{ch, ch, ch, 255};
    }

    const auto hAt = [&](int x, int y) {
        const int cx = wrapSampling ? fastWrap(x, W) : std::clamp(x, 0, W - 1);
        const int cy = wrapSampling ? fastWrap(y, H) : std::clamp(y, 0, H - 1);
        return height[static_cast<size_t>(cy) * static_cast<size_t>(W) + static_cast<size_t>(cx)];
    };
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const float gx = (hAt(x + 1, y) - hAt(x - 1, y)) * bumpScale;
            const float gy = (hAt(x, y + 1) - hAt(x, y - 1)) * bumpScale;
            const float inv = 1.0f / std::sqrt(gx * gx + gy * gy + 1.0f);
            const float nx = -gx * inv;
            const float ny = -gy * inv;
            const float nz = inv;
            out.nor.pixels[static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)] = Color{
                static_cast<unsigned char>(std::clamp((nx * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f)),
                static_cast<unsigned char>(std::clamp((ny * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f)),
                static_cast<unsigned char>(std::clamp((nz * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f)),
                255};
        }
    }
    return out;
}

/**
 * Procedural 1024x512 dual-region robot chassis PBR skin (diffuse + Sobel normal):
 *   - Left half  (x in [0..511],   u in [0.0..0.5]): Main Armor Metal — sleek
 *     satin-brushed CNC titanium armor plate with precision chamfered borders,
 *     recessed corner hex armor bolts, and subtle mid-plate panel seams.
 *   - Right half (x in [512..1023], u in [0.5..1.0]): Decorative & Accent Trim —
 *     high-contrast diagonal carbon-hex tech weave, ribbed radiator/vent louvers,
 *     machined decorative channels, and crisp beveled trim edges.
 */
CpuTexturePair buildRobotMetalCpu() {
    constexpr int W = 1024;
    constexpr int H = 512;
    constexpr int Half = 512;
    constexpr uint32_t seedMain = 0x7a1c9e37u;
    constexpr uint32_t seedTrim = 0x4b2f8d19u;
    std::vector<float> diff(static_cast<size_t>(W) * H, 0.92f);
    std::vector<float> height(static_cast<size_t>(W) * H, 0.55f);

    for (int y = 0; y < H; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(H);
        for (int x = 0; x < Half; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(Half);

            // --- LEFT HALF: Main Robot Armor Metal (Brushed Titanium Plate + Corner Bolts) ---
            const float brushFine = periodicNoise(u, v, 3, 180, seedMain);
            const float brushMid = periodicNoise(u, v, 6, 72, seedMain ^ 0x9e3779b9u);
            const float microSheen = periodicNoise(u, v, 24, 24, seedMain ^ 0x85ebca6bu);
            const float diagSweep =
                std::sin((u * 0.90f + v * 0.65f) * 3.14159265f) * 0.055f;
            const float scratch = smoothStep(0.955f, 1.0f,
                periodicNoise(u, v, 8, 220, seedMain ^ 0x165667b1u));

            const float edgeU = std::min(u, 1.0f - u);
            const float edgeV = std::min(v, 1.0f - v);
            const float edgeDist = std::min(edgeU, edgeV);

            const float bevelRamp = smoothStep(0.008f, 0.044f, edgeDist);
            const float seamGroove = 1.0f - smoothStep(0.004f, 0.014f, edgeDist);
            const float ridgeGlint =
                smoothStep(0.010f, 0.024f, edgeDist) *
                (1.0f - smoothStep(0.024f, 0.052f, edgeDist));

            // Subtle mid-plate armor seam + 4 recessed corner armor bolts/rivets.
            const float innerGroove =
                (edgeU > 0.08f) ? (1.0f - smoothStep(0.003f, 0.009f, std::fabs(v - 0.5f))) : 0.0f;
            float boltRing = 0.0f;
            float boltHead = 0.0f;
            for (const float bu : {0.095f, 0.905f}) {
                for (const float bv : {0.095f, 0.905f}) {
                    const float bd = std::hypot(u - bu, v - bv);
                    boltRing = std::max(boltRing,
                        smoothStep(0.016f, 0.024f, bd) * (1.0f - smoothStep(0.024f, 0.032f, bd)));
                    boltHead = std::max(boltHead, 1.0f - smoothStep(0.010f, 0.018f, bd));
                }
            }

            const float dMain = 0.91f + diagSweep +
                                (brushFine - 0.5f) * 0.065f +
                                (brushMid - 0.5f) * 0.045f +
                                (microSheen - 0.5f) * 0.025f +
                                ridgeGlint * 0.10f +
                                scratch * 0.045f +
                                boltHead * 0.075f -
                                boltRing * 0.14f -
                                seamGroove * 0.15f -
                                innerGroove * 0.065f;
            const float hMain = 0.52f + bevelRamp * 0.24f +
                                (brushFine - 0.5f) * 0.042f +
                                (brushMid - 0.5f) * 0.025f +
                                boltHead * 0.14f -
                                boltRing * 0.18f -
                                seamGroove * 0.16f -
                                innerGroove * 0.08f +
                                scratch * 0.022f;

            const size_t idxMain = static_cast<size_t>(y) * W + static_cast<size_t>(x);
            diff[idxMain] = std::clamp(dMain, 0.68f, 1.0f);
            height[idxMain] = std::clamp(hMain, 0.0f, 1.0f);

            // --- RIGHT HALF: Decorative & Accent Trim (Carbon-Weave + Ribbed Louvers) ---
            // Distinct interlocking 2x2 diagonal twill carbon-weave pattern +
            // ribbed horizontal technical louver bands along top/bottom trim edges.
            const float weaveU = u * 26.0f;
            const float weaveV = v * 26.0f;
            const int cellI = static_cast<int>(std::floor(weaveU));
            const int cellJ = static_cast<int>(std::floor(weaveV));
            const float fu = weaveU - std::floor(weaveU);
            const float fv = weaveV - std::floor(weaveV);
            const bool warpOver = (((cellI + cellJ) & 1) == 0);
            const float fiber = warpOver
                                    ? std::sin(fu * 3.14159265f) * (0.72f + 0.28f * std::sin(fv * 3.14159265f))
                                    : std::sin(fv * 3.14159265f) * (0.72f + 0.28f * std::sin(fu * 3.14159265f));
            const float weaveContrast = warpOver ? (0.80f + 0.24f * fiber) : (0.64f + 0.22f * fiber);

            // Ribbed technical vent/louver trim channels near upper & lower edges (v in [0.10..0.24] & [0.76..0.90]).
            const bool inRibBand = (edgeU > 0.07f) &&
                                   ((v > 0.10f && v < 0.24f) || (v > 0.76f && v < 0.90f));
            const float ribWave = std::sin(u * 48.0f * 3.14159265f);
            const float ribStep = smoothStep(-0.25f, 0.35f, ribWave);

            // Crisp twin decorative chevron inlay grooves framing the carbon panel.
            const float trimBorder =
                smoothStep(0.042f, 0.052f, edgeDist) * (1.0f - smoothStep(0.052f, 0.068f, edgeDist));
            const float grainTrim = periodicNoise(u, v, 96, 96, seedTrim);

            float dTrim = 0.86f * weaveContrast +
                          (grainTrim - 0.5f) * 0.045f +
                          ridgeGlint * 0.12f -
                          trimBorder * 0.18f -
                          seamGroove * 0.18f;
            float hTrim = 0.44f + bevelRamp * 0.22f +
                          (warpOver ? 0.14f : -0.06f) * fiber -
                          trimBorder * 0.20f -
                          seamGroove * 0.18f;

            if (inRibBand) {
                dTrim = 0.68f + 0.28f * ribStep + (grainTrim - 0.5f) * 0.03f;
                hTrim = 0.36f + 0.38f * ribStep;
            }

            const size_t idxTrim = static_cast<size_t>(y) * W + static_cast<size_t>(Half + x);
            diff[idxTrim] = std::clamp(dTrim, 0.56f, 1.0f);
            height[idxTrim] = std::clamp(hTrim, 0.0f, 1.0f);
        }
    }

    return buildCpuPair(W, H, diff, height, 0.94f, 4.2f, /*wrapSampling=*/false);
}

/**
 * Procedural 512x512 dedicated Tactical Weapon Alloy PBR skin (diffuse + Sobel
 * normal): completely distinct from robot armor & trim — combines crisp
 * 45-degree diamond cross-hatched grip knurling, machined fluted picatinny/
 * cooling rail serrations, precision milled steel receiver grain, recessed
 * cooling vents, and bright machined chamfers.
 */
CpuTexturePair buildWeaponMetalCpu() {
    constexpr int N = 512;
    constexpr uint32_t seed = 0x5c3a71e9u;
    std::vector<float> diff(static_cast<size_t>(N) * N, 0.90f);
    std::vector<float> height(static_cast<size_t>(N) * N, 0.52f);

    for (int y = 0; y < N; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(N);
        for (int x = 0; x < N; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(N);

            // Fine vertical CNC-milled blued-titanium gunmetal grain (perpendicular to robot armor!).
            const float millFine = periodicNoise(u, v, 190, 4, seed);
            const float millMid = periodicNoise(u, v, 64, 8, seed ^ 0x9e3779b9u);
            const float microPit = periodicNoise(u, v, 96, 96, seed ^ 0x85ebca6bu);

            const float edgeU = std::min(u, 1.0f - u);
            const float edgeV = std::min(v, 1.0f - v);
            const float edgeDist = std::min(edgeU, edgeV);
            const float bevelRamp = smoothStep(0.008f, 0.038f, edgeDist);
            const float seamGroove = 1.0f - smoothStep(0.004f, 0.012f, edgeDist);
            const float edgeGlint =
                smoothStep(0.010f, 0.022f, edgeDist) *
                (1.0f - smoothStep(0.022f, 0.044f, edgeDist));

            // 1. Tactical diamond cross-hatch grip knurling band (central grip zone v in [0.30..0.70]).
            const bool inKnurlBand = (v > 0.30f && v < 0.70f && edgeU > 0.06f);
            const float diagA = std::fabs(std::fmod((u + v) * 28.0f + 100.0f, 1.0f) - 0.5f) * 2.0f;
            const float diagB = std::fabs(std::fmod((u - v) * 28.0f + 100.0f, 1.0f) - 0.5f) * 2.0f;
            const float diamondPeak = std::min(diagA, diagB);  // sharp pyramid diamond studs
            const float knurlRidge = smoothStep(0.14f, 0.72f, diamondPeak);

            // 2. Machined fluted Picatinny / cooling-rail serration bands along upper & lower edges
            //    (v in [0.08..0.21] and [0.79..0.92]).
            const bool inRailBand = ((v > 0.08f && v < 0.21f) || (v > 0.79f && v < 0.92f)) &&
                                    edgeU > 0.05f;
            const float railTooth = smoothStep(0.32f, 0.58f,
                std::fmod(u * 18.0f, 1.0f)) *
                (1.0f - smoothStep(0.76f, 0.96f, std::fmod(u * 18.0f, 1.0f)));

            // 3. Recessed horizontal heat-vent channel separating rail from receiver body.
            const float channelDist = std::min(std::fabs(v - 0.255f), std::fabs(v - 0.745f));
            const float railChannel = (edgeU > 0.05f)
                                          ? (1.0f - smoothStep(0.008f, 0.018f, channelDist))
                                          : 0.0f;

            float d = 0.90f +
                      (millFine - 0.5f) * 0.08f +
                      (millMid - 0.5f) * 0.05f +
                      (microPit - 0.5f) * 0.03f +
                      edgeGlint * 0.12f -
                      seamGroove * 0.16f -
                      railChannel * 0.22f;
            float h = 0.52f + bevelRamp * 0.22f +
                      (millFine - 0.5f) * 0.04f -
                      seamGroove * 0.16f -
                      railChannel * 0.26f;

            if (inKnurlBand) {
                d = 0.72f + 0.26f * knurlRidge + (millFine - 0.5f) * 0.03f;
                h = 0.34f + 0.42f * knurlRidge;
            } else if (inRailBand) {
                d = 0.70f + 0.28f * railTooth + (millFine - 0.5f) * 0.04f;
                h = 0.32f + 0.46f * railTooth;
            }

            const size_t idx = static_cast<size_t>(y) * N + static_cast<size_t>(x);
            diff[idx] = std::clamp(d, 0.58f, 1.0f);
            height[idx] = std::clamp(h, 0.0f, 1.0f);
        }
    }

    return buildCpuPair(N, N, diff, height, 0.95f, 4.6f, /*wrapSampling=*/false);
}

Texture2D makeWhiteTexture() {
    Image image = GenImageColor(1, 1, WHITE);
    Texture2D texture = LoadTextureFromImage(image);
    UnloadImage(image);
    if (texture.id != 0) {
        SetTextureFilter(texture, TEXTURE_FILTER_POINT);
        SetTextureWrap(texture, TEXTURE_WRAP_REPEAT);
    }
    return texture;
}

Texture2D makeFlatNormalTexture() {
    Image image = GenImageColor(1, 1, Color{128, 128, 255, 255});
    Texture2D texture = LoadTextureFromImage(image);
    UnloadImage(image);
    if (texture.id != 0) {
        SetTextureFilter(texture, TEXTURE_FILTER_POINT);
        SetTextureWrap(texture, TEXTURE_WRAP_REPEAT);
    }
    return texture;
}

/**
 * Procedural 512x512 architectural wall-panel & facade trim-sheet (diffuse +
 * matching Sobel normal map): beveled precast coffer panels with subtle tonal
 * contrast, deep horizontal & vertical expansion grooves, mitered recessed
 * insets, bolted inspection hatch details, corner rivets, louvered air-intake
 * vents, and rain-drip weathering streaks.
 */
CpuTexturePair buildFacadeTrimCpu() {
    constexpr int N = 512;
    std::vector<float> height(static_cast<size_t>(N) * N, 0.5f);
    std::vector<float> diff(static_cast<size_t>(N) * N, 0.85f);

    for (int y = 0; y < N; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(N);
        // 3 horizontal architectural courses per tile:
        //   0: lower dado / base panel (0.00..0.33)
        //   1: main coffered precast wall bay (0.33..0.74)
        //   2: upper service frieze + louvered vent band (0.74..1.00)
        const int rowIdx = (v < 0.33f) ? 0 : ((v < 0.74f) ? 1 : 2);
        const float rowStart = (rowIdx == 0) ? 0.00f : ((rowIdx == 1) ? 0.33f : 0.74f);
        const float rowEnd = (rowIdx == 0) ? 0.33f : ((rowIdx == 1) ? 0.74f : 1.00f);
        const float bandV = (v - rowStart) / (rowEnd - rowStart);
        const bool horizSeam = (bandV < 0.038f || bandV > 0.962f);
        const bool isVentBand = (rowIdx == 2 && bandV > 0.24f && bandV < 0.78f);
        const float louver = isVentBand ? std::sin(v * 290.0f) : 0.0f;

        for (int x = 0; x < N; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(N);
            const int colIdx = (u < 0.5f) ? 0 : 1;
            const float colU = std::fmod(u * 2.0f, 1.0f);
            const bool vertSeam = (colU < 0.026f || colU > 0.974f);

            const float grime = fbm(u, v, 4, 5, 0x41B29Eu);
            const float streak = periodicNoise(u, v * 0.22f, 44, 4, 0x89F31u);
            const float fine = periodicNoise(u, v, 128, 128, 0x22C41u);

            // Subtle per-panel tone variation so adjacent panels never read as flat grey.
            const float panelTone =
                ((rowIdx * 3 + colIdx) % 2 == 0 ? 0.035f : -0.035f) +
                (rowIdx == 0 ? -0.055f : (rowIdx == 2 ? -0.03f : 0.02f));

            float h = 0.62f + (grime - 0.5f) * 0.14f + (fine - 0.5f) * 0.05f;
            float d = 0.88f + panelTone + (grime - 0.5f) * 0.17f + (fine - 0.5f) * 0.055f;

            // Beveled recessed architectural coffer inside each panel (rows 0 & 1).
            const float du = std::min(colU, 1.0f - colU);
            const float dv = std::min(bandV, 1.0f - bandV);
            if (rowIdx == 0 || rowIdx == 1) {
                const float insetEdge = std::min(du - 0.10f, dv - 0.14f);
                if (insetEdge > 0.0f) {
                    // Sloped chamfer transitioning smoothly into the recessed coffer face
                    const float bevel = smoothStep(0.0f, 0.035f, insetEdge);
                    h -= 0.18f * bevel;
                    d -= 0.075f * bevel;
                    // Secondary interior architectural reveal lines inside main bay
                    if (rowIdx == 1 && colIdx == 0) {
                        // Horizontal architectural ribbing inside left main bay
                        const float rib = std::sin(bandV * 44.0f);
                        h += rib * 0.045f * bevel;
                        d += rib * 0.035f * bevel;
                    } else if (rowIdx == 1 && colIdx == 1) {
                        // Bolted service hatch outline inside right main bay
                        const float hx = std::fabs(colU - 0.50f);
                        const float hy = std::fabs(bandV - 0.50f);
                        const bool hatchBorder =
                            (hx < 0.25f && hy < 0.28f) &&
                            (hx > 0.225f || hy > 0.25f);
                        if (hatchBorder) {
                            h -= 0.16f;
                            d -= 0.18f;
                        }
                    }
                } else if (du > 0.03f && dv > 0.04f) {
                    // Slightly raised outer border frame catches light around the coffer
                    h += 0.08f;
                    d += 0.045f;
                }
            }

            // Vertical weather drips hanging below horizontal seams & louvers.
            const float drip = (1.0f - smoothStep(0.03f, 0.48f, bandV)) *
                               smoothStep(0.50f, 0.80f, streak);
            d -= drip * 0.21f;

            // Deep recessed horizontal & vertical expansion panel seams.
            if (horizSeam || vertSeam) {
                h -= 0.42f;
                d -= 0.34f;
            }
            // Corner bolt rivets anchoring each panel near intersections.
            const float rdx = du - 0.068f;
            const float rdy = dv - 0.088f;
            if (rdx * rdx + rdy * rdy < 0.00032f) {
                h += 0.26f;
                d += 0.10f;
            }
            // Recessed louvered vent slats along top architectural frieze band.
            if (isVentBand && colU > 0.08f && colU < 0.92f) {
                const bool midBar = std::fabs(colU - 0.5f) < 0.022f;
                if (midBar) {
                    h = 0.64f;
                    d = 0.72f;
                } else {
                    h = 0.26f + louver * 0.22f;
                    d = 0.48f + louver * 0.15f;
                }
            }

            const size_t idx = static_cast<size_t>(y) * N + x;
            height[idx] = std::clamp(h, 0.0f, 1.0f);
            diff[idx] = std::clamp(d, 0.12f, 1.0f);
        }
    }

    return buildCpuPair(N, N, diff, height, 0.89f, 4.4f, /*wrapSampling=*/true);
}

/**
 * Procedural 512x512 industrial factory floor (tiles every 8 world units):
 * 2x2 power-troweled concrete slabs split by deep saw-cut control joints, a
 * bolted raised diamond-tread steel plate inset, a slotted steel trench-drain
 * grate, embedded aggregate speckle, trowel swirls, oil/coolant stains and
 * long tyre/foot scuff streaks so factory floors never read as flat slabs.
 */
CpuTexturePair buildIndustrialFloorCpu() {
    constexpr int N = 512;
    constexpr uint32_t seed = 0x5a17c0d3u;
    std::vector<float> diff(static_cast<size_t>(N) * N, 0.8f);
    std::vector<float> height(static_cast<size_t>(N) * N, 0.6f);

    for (int y = 0; y < N; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(N);
        for (int x = 0; x < N; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(N);
            const int qx = (u < 0.5f) ? 0 : 1;
            const int qy = (v < 0.5f) ? 0 : 1;
            const float lu = std::fmod(u * 2.0f, 1.0f);  // local coords inside slab
            const float lv = std::fmod(v * 2.0f, 1.0f);
            const float edgeU = std::min(lu, 1.0f - lu);
            const float edgeV = std::min(lv, 1.0f - lv);

            // Base troweled concrete: mottling, swirl marks, aggregate speckle.
            const float mottle = fbm(u, v, 4, 5, seed);
            const float swirl = periodicNoise(u, v, 24, 24, seed ^ 0x1234567u);
            const float speck = periodicNoise(u, v, 160, 160, seed ^ 0x9e3779b9u);
            const float speckDark = smoothStep(0.80f, 0.95f, speck);
            const float speckLight = 1.0f - smoothStep(0.05f, 0.18f, speck);
            // Per-slab tonal variation (different concrete pours).
            const float slabTone = ((qx + qy * 2) % 3 == 0) ? 0.03f
                                 : (((qx + qy * 2) % 3 == 1) ? -0.025f : 0.0f);
            float d = 0.80f + slabTone + (mottle - 0.5f) * 0.18f +
                      (swirl - 0.5f) * 0.05f - speckDark * 0.08f + speckLight * 0.05f;
            float h = 0.60f + (mottle - 0.5f) * 0.05f - speckDark * 0.04f;

            // Oil / coolant stains (soft dark blotches) and long scuff streaks.
            const float stainN = fbm(u, v, 3, 4, seed ^ 0xabcdef1u);
            const float stain = smoothStep(0.60f, 0.78f, stainN);
            d -= stain * 0.20f;
            const float scuffN = periodicNoise(u, v, 3, 90, seed ^ 0x777777u);
            d -= smoothStep(0.78f, 0.96f, scuffN) * 0.06f;

            if (qx == 0 && qy == 1) {
                // Bolted raised diamond-tread steel plate inset.
                const float inset = std::min(edgeU, edgeV);
                if (inset > 0.07f) {
                    const float frame = smoothStep(0.07f, 0.085f, inset);
                    h += 0.14f * frame;
                    d = 0.72f + (mottle - 0.5f) * 0.10f;
                    // Alternating diagonal lozenge lugs (classic tread plate).
                    const float cells = 22.0f;
                    const float cu = lu * cells;
                    const float cv = lv * cells;
                    const int ci = static_cast<int>(std::floor(cu));
                    const int cj = static_cast<int>(std::floor(cv));
                    const float fu = cu - static_cast<float>(ci) - 0.5f;
                    const float fv = cv - static_cast<float>(cj) - 0.5f;
                    const bool flip = ((ci + cj) & 1) != 0;
                    const float a = flip ? (fu + fv) : (fu - fv);
                    const float b = flip ? (fu - fv) : (fu + fv);
                    const float lug = 1.0f - smoothStep(0.05f, 0.12f, std::fabs(a)) *
                                             1.0f;
                    const float lugLen = 1.0f - smoothStep(0.26f, 0.36f, std::fabs(b));
                    const float lugMask = std::clamp(lug, 0.0f, 1.0f) * lugLen;
                    h += lugMask * 0.16f;
                    d += lugMask * 0.12f;
                    // Corner and mid-edge countersunk bolts.
                    const float bu = std::min(std::fabs(lu - 0.11f), std::fabs(lu - 0.89f));
                    const float bv = std::min(std::fabs(lv - 0.11f), std::fabs(lv - 0.89f));
                    const float bm = std::min(std::fabs(lu - 0.5f), 1.0f);
                    const bool boltA = (bu * bu + bv * bv) < 0.00022f;
                    const bool boltB = (bm * bm + bv * bv) < 0.00022f;
                    if (boltA || boltB) {
                        h += 0.10f;
                        d += 0.10f;
                    }
                } else if (inset > 0.055f) {
                    // Dark gap ring around the plate.
                    h -= 0.25f;
                    d -= 0.30f;
                }
            } else if (qx == 1 && qy == 0) {
                // Slotted steel trench-drain grate running across the slab.
                const float gv = std::fabs(lv - 0.5f);
                if (gv < 0.075f && edgeU > 0.04f) {
                    const bool rim = gv > 0.060f;
                    if (rim) {
                        h = 0.66f;
                        d = 0.66f;
                    } else {
                        const float slot = std::fmod(lu * 48.0f, 1.0f);
                        const bool bar = slot < 0.42f;
                        h = bar ? 0.58f : 0.12f;
                        d = bar ? 0.62f : 0.10f;
                    }
                } else if (gv < 0.095f && edgeU > 0.04f) {
                    // Grime collecting around the drain.
                    d -= 0.12f;
                }
            }

            // Deep saw-cut control joints between the 2x2 slabs.
            if (edgeU < 0.008f || edgeV < 0.008f) {
                h -= 0.40f;
                d -= 0.36f;
            } else if (edgeU < 0.016f || edgeV < 0.016f) {
                d -= 0.10f;  // dirt line along the joint edges
            }

            const size_t idx = static_cast<size_t>(y) * N + x;
            diff[idx] = std::clamp(d, 0.05f, 1.0f);
            height[idx] = std::clamp(h, 0.0f, 1.0f);
        }
    }
    return buildCpuPair(N, N, diff, height, 0.86f, 4.0f, /*wrapSampling=*/true);
}

/**
 * Procedural 512x512 industrial wall cladding (tiles every 6 world units):
 * three overlapping corrugated trapezoidal steel sheets per tile with raised
 * crest ribs, riveted vertical sheet laps, a riveted horizontal girt seam,
 * per-sheet tonal variation (replacement panels) and rust/grime streaks
 * weeping down below every seam.
 */
CpuTexturePair buildIndustrialWallCpu() {
    constexpr int N = 512;
    constexpr uint32_t seed = 0x3c6ef372u;
    std::vector<float> diff(static_cast<size_t>(N) * N, 0.8f);
    std::vector<float> height(static_cast<size_t>(N) * N, 0.5f);

    for (int y = 0; y < N; ++y) {
        // v increases with world height (UV v = worldY / tileSize).
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(N);
        for (int x = 0; x < N; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(N);
            const int sheet = static_cast<int>(u * 3.0f);
            const float su = std::fmod(u * 3.0f, 1.0f);
            const float edgeSheet = std::min(su, 1.0f - su);

            // Trapezoidal corrugation: 6 ribs per sheet with flat crests.
            const float rib = std::fmod(su * 6.0f, 1.0f);
            const float tri = 1.0f - std::fabs(rib - 0.5f) * 2.0f;  // 0 valley .. 1 crest
            const float trap = smoothStep(0.30f, 0.62f, tri);

            const float grime = fbm(u, v, 4, 5, seed);
            const float fine = periodicNoise(u, v, 128, 128, seed ^ 0x51ed27u);
            const float sheetTone = (sheet == 0) ? 0.03f : ((sheet == 1) ? -0.045f : 0.012f);

            float h = 0.30f + trap * 0.40f + (fine - 0.5f) * 0.02f;
            // Crest highlights, darker valleys (accumulated dirt).
            float d = 0.74f + sheetTone + trap * 0.12f + (grime - 0.5f) * 0.16f +
                      (fine - 0.5f) * 0.04f;

            // Horizontal riveted girt lap seams (2 per tile).
            const float seamV = std::fmod(v * 2.0f, 1.0f);
            const float seamDist = std::min(seamV, 1.0f - seamV);
            const bool onSeam = seamDist < 0.018f;
            if (onSeam) {
                h = 0.78f;
                d = 0.66f + sheetTone;
                // Rivets along the seam on every rib crest.
                const float du = std::fabs(rib - 0.5f) / 18.0f;  // rib units -> u
                const float dv = seamDist * 0.5f;                 // seam units -> v
                if (du * du + dv * dv < 0.000036f) {
                    h = 0.95f;
                    d = 0.86f;
                }
            } else if (seamDist < 0.026f) {
                h -= 0.12f;
                d -= 0.14f;  // shadow line under/over the lap
            }

            // Rust / grime streaks weeping down below each seam (v just below).
            const float belowSeam = (seamV > 0.5f) ? (1.0f - seamV) : -1.0f;  // distance below upper seam
            if (belowSeam > 0.0f) {
                const float streakN = periodicNoise(u, v * 0.15f, 60, 2, seed ^ 0x1f83d9abu);
                const float streak = smoothStep(0.55f, 0.85f, streakN) *
                                     (1.0f - smoothStep(0.02f, 0.40f, belowSeam));
                d -= streak * 0.22f;
            }

            // Vertical sheet laps with a rivet column.
            if (edgeSheet < 0.012f) {
                h = 0.82f;
                d = 0.62f;
                const float dv = (std::fmod(v * 8.0f, 1.0f) - 0.5f) / 8.0f;
                const float du = edgeSheet / 3.0f;
                if (du * du + dv * dv < 0.000036f) {
                    h = 0.96f;
                    d = 0.84f;
                }
            } else if (edgeSheet < 0.020f) {
                d -= 0.12f;
                h -= 0.10f;
            }

            // Occasional dents / oxidized patches.
            const float oxide = smoothStep(0.66f, 0.82f, fbm(u, v, 3, 3, seed ^ 0x2545f491u));
            d -= oxide * 0.16f;

            const size_t idx = static_cast<size_t>(y) * N + x;
            diff[idx] = std::clamp(d, 0.08f, 1.0f);
            height[idx] = std::clamp(h, 0.0f, 1.0f);
        }
    }
    return buildCpuPair(N, N, diff, height, 0.84f, 4.6f, /*wrapSampling=*/true);
}

/**
 * Procedural 512x512 industrial armored light-diffuser / louvered LED panel
 * texture (tileable in U and V). RGB carries the dark gunmetal bezel mullions,
 * micro-louver grille slats, recessed shadow bevels, frosted lens glass, and
 * glowing LED emitter cores; Alpha (< 252) encodes the shader incandescent
 * hot-core mask so emissive fixture strips pop with authentic depth and crisp
 * dark metallic dividers instead of reading as flat solid shader bars.
 */
CpuRgbaImage buildEmissivePanelCpu() {
    constexpr int N = 512;
    CpuRgbaImage out;
    out.width = N;
    out.height = N;
    out.pixels.resize(static_cast<size_t>(N) * N);
    constexpr uint32_t seed = 0x73e4c9a1u;

    for (int y = 0; y < N; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(N);
        for (int x = 0; x < N; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(N);

            // 2x2 armored modular light cells per tile (0.625u each at 1.25u tile).
            const int cx = static_cast<int>(std::floor(u * 2.0f));
            const int cy = static_cast<int>(std::floor(v * 2.0f));
            const float lu = std::fmod(u * 2.0f, 1.0f);
            const float lv = std::fmod(v * 2.0f, 1.0f);
            const float du = std::min(lu, 1.0f - lu);
            const float dv = std::min(lv, 1.0f - lv);
            const float edge = std::min(du, dv);

            // Deterministic per-cell luminance variance so adjacent light modules
            // feel subtly aged/industrial instead of flat uniform clones.
            const uint32_t cellSeed = seed ^ (static_cast<uint32_t>(cx * 17 + cy * 31) * 0x9e3779b1u);
            const float cellGain = 0.88f + 0.16f * hash01(cellSeed);

            // Subtle glass weathering & micro-speckle.
            const float grime = fbm(u, v, 6, 4, seed ^ 0x3b71a2u);
            const float fine = periodicNoise(u, v, 96, 96, seed ^ 0x62f19u);

            // Recessed armored steel frame mullions + corner clamp notches.
            const bool isOuterMullion = (edge < 0.068f);
            const bool isCornerClamp = (du < 0.135f && dv < 0.135f);
            const bool isInnerBevel = (edge < 0.115f);

            float lum = 0.0f;
            float hotCore = 0.0f;

            if (isOuterMullion || isCornerClamp) {
                // Dark gunmetal frame & riveted clamp brackets (tiny metallic glint).
                lum = 0.07f + 0.035f * fine;
                if (isCornerClamp && std::fabs(du - 0.095f) < 0.018f &&
                    std::fabs(dv - 0.095f) < 0.018f) {
                    lum = 0.16f;  // subtle bolt head catchlight
                }
                hotCore = 0.0f;
            } else {
                // Distance from module center for soft recessed vignette.
                const float dx = (lu - 0.5f) * 2.0f;
                const float dy = (lv - 0.5f) * 2.0f;
                const float rEdge = std::max(std::fabs(dx), std::fabs(dy));
                const float vignette = 1.0f - 0.42f * smoothStep(0.35f, 0.96f, rEdge);

                // Segmented 4-bar LED emitter core array inside each module (symmetric
                // enough to read crisply on both horizontal and vertical fixtures).
                const float barY = std::fmod(lv * 4.0f, 1.0f);
                const float barX = std::fmod(lu * 4.0f, 1.0f);
                const float slatDistY = std::min(barY, 1.0f - barY);
                const float slatDistX = std::min(barX, 1.0f - barX);

                // Horizontal armored anti-glare louver slats (strong dark ribs)
                // + lighter vertical diffuser lens flutes.
                const float louverMask = smoothStep(0.065f, 0.145f, slatDistY);
                const float fluteMask = 0.78f + 0.22f * smoothStep(0.04f, 0.18f, slatDistX);

                // Fine diagonal protective wire-mesh screen embedded in the glass.
                const float diagA = std::fmod((lu + lv) * 10.0f, 1.0f);
                const float diagB = std::fmod((lu - lv + 2.0f) * 10.0f, 1.0f);
                const float meshLine = std::min(std::min(diagA, 1.0f - diagA),
                                                std::min(diagB, 1.0f - diagB));
                const float wireMask = 0.84f + 0.16f * smoothStep(0.025f, 0.085f, meshLine);

                // Bright diode emitter centers running through each louvered bay.
                const float diodeCenterY = 1.0f - smoothStep(0.10f, 0.44f, std::fabs(barY - 0.5f));
                const float diodeCenterX = 1.0f - smoothStep(0.14f, 0.46f, std::fabs(barX - 0.5f));
                const float diodeSpot = diodeCenterY * (0.58f + 0.42f * diodeCenterX);

                // Combine frosted polycarbonate base + hot diode emitters + louvers.
                float glassLum = (0.44f + 0.56f * diodeSpot) * vignette * fluteMask * wireMask;
                // Darken louver ribs cleanly down to ~0.13 so industrial slats are unmistakable.
                lum = lerp(0.13f, glassLum, louverMask);

                // Recessed shadow right inside the steel frame bezel.
                if (isInnerBevel) {
                    const float bevelT = smoothStep(0.068f, 0.115f, edge);
                    lum *= lerp(0.28f, 1.0f, bevelT);
                }

                // Weathering & per-module variance.
                lum *= cellGain * (0.86f + 0.22f * grime + (fine - 0.5f) * 0.05f);
                hotCore = std::clamp(diodeSpot * louverMask * vignette * (isInnerBevel ? 0.2f : 1.0f),
                                     0.0f, 1.0f);
            }

            const unsigned char c = static_cast<unsigned char>(std::clamp(lum, 0.0f, 1.0f) * 255.0f + 0.5f);
            // Encode hot-core mask into alpha in [0..238] (< 252 triggers shader panel boost).
            const unsigned char a = static_cast<unsigned char>(std::clamp(hotCore, 0.0f, 1.0f) * 238.0f + 0.5f);
            out.pixels[static_cast<size_t>(y) * N + x] = Color{c, c, c, a};
        }
    }
    return out;
}

/**
 * Pure-CPU loader for a bundled CC0 seamless texture (resizing 1K sources to
 * 512x512 on worker threads so GPU upload on the main thread is instant).
 */
Image loadBundledImageCpu(const char* filename) {
    static constexpr const char* kPrefixes[] = {
        "assets/textures/",
        "../assets/textures/",
        "cpp/assets/textures/",
    };
    char path[256];
    for (const char* prefix : kPrefixes) {
        std::snprintf(path, sizeof(path), "%s%s", prefix, filename);
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) continue;
        Image img = LoadImage(path);
        if (img.data == nullptr) continue;
        if (img.width > 512 || img.height > 512) {
            ImageResize(&img, 512, 512);
        }
        return img;
    }
    return Image{};
}

Texture2D uploadRaylibImage(Image& img) {
    if (img.data == nullptr) return Texture2D{};
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    img = Image{};
    if (tex.id != 0) {
        GenTextureMipmaps(&tex);
        SetTextureFilter(tex, TEXTURE_FILTER_ANISOTROPIC_4X);
        SetTextureWrap(tex, TEXTURE_WRAP_REPEAT);
    }
    return tex;
}

void unloadPreparedImages(PreparedTextures& prep) {
    for (Image& img : prep.bundledDiff) {
        if (img.data != nullptr) UnloadImage(img);
        img = Image{};
    }
    for (Image& img : prep.bundledNor) {
        if (img.data != nullptr) UnloadImage(img);
        img = Image{};
    }
}

PreparedTextures prepareAllTexturesParallel() {
    struct AssetSlot {
        SurfaceKind kind;
        const char* diffFile;
        const char* norFile;
    };
    static constexpr AssetSlot kSlots[9] = {
        {SurfaceKind::Concrete,        "concrete_diff.jpg",         "concrete_nor.jpg"},
        {SurfaceKind::Metal,           "metal_diff.jpg",            "metal_nor.jpg"},
        {SurfaceKind::Brick,           "brick_diff.jpg",            "brick_nor.jpg"},
        {SurfaceKind::Asphalt,         "asphalt_diff.jpg",          "asphalt_nor.jpg"},
        {SurfaceKind::Sidewalk,        "sidewalk_diff.jpg",         "sidewalk_nor.jpg"},
        {SurfaceKind::Sand,            "sand_diff.jpg",             "sand_nor.jpg"},
        {SurfaceKind::FacadeTrim,      "facade_trim_diff.jpg",      "facade_trim_nor.jpg"},
        {SurfaceKind::IndustrialFloor, "industrial_floor_diff.jpg", "industrial_floor_nor.jpg"},
        {SurfaceKind::IndustrialWall,  "industrial_wall_diff.jpg",  "industrial_wall_nor.jpg"},
    };

    // Fan out heavy procedural generators and JPEG decodes/resizes across 4
    // parallel tasks to saturate all CPU cores cleanly.
    auto fRobot = std::async(std::launch::async, []() {
        return buildRobotMetalCpu();
    });
    auto fWeaponAndTrim = std::async(std::launch::async, []() {
        std::pair<CpuTexturePair, CpuTexturePair> res;
        res.first = buildWeaponMetalCpu();
        Image td = loadBundledImageCpu("facade_trim_diff.jpg");
        Image tn = loadBundledImageCpu("facade_trim_nor.jpg");
        if (td.data == nullptr || tn.data == nullptr) {
            if (td.data != nullptr) UnloadImage(td);
            if (tn.data != nullptr) UnloadImage(tn);
            res.second = buildFacadeTrimCpu();
        } else {
            UnloadImage(td);
            UnloadImage(tn);
        }
        return res;
    });
    auto fIndustrial = std::async(std::launch::async, []() {
        struct IndOut {
            CpuTexturePair floorPair;
            CpuTexturePair wallPair;
            CpuRgbaImage emissivePanel;
        };
        IndOut res;
        res.floorPair = buildIndustrialFloorCpu();
        res.wallPair = buildIndustrialWallCpu();
        res.emissivePanel = buildEmissivePanelCpu();
        return res;
    });
    auto fJpgBatchA = std::async(std::launch::async, []() {
        std::array<std::pair<Image, Image>, 3> imgs{};
        for (int i = 0; i < 3; ++i) {
            imgs[i].first = loadBundledImageCpu(kSlots[i].diffFile);
            imgs[i].second = loadBundledImageCpu(kSlots[i].norFile);
        }
        return imgs;
    });

    // Current thread handles JPG batch B (Asphalt, Sidewalk, Sand + optional overrides).
    PreparedTextures out;
    for (int i = 3; i < 9; ++i) {
        const int idx = static_cast<int>(kSlots[i].kind);
        out.bundledDiff[idx] = loadBundledImageCpu(kSlots[i].diffFile);
        out.bundledNor[idx] = loadBundledImageCpu(kSlots[i].norFile);
    }

    auto batchA = fJpgBatchA.get();
    for (int i = 0; i < 3; ++i) {
        const int idx = static_cast<int>(kSlots[i].kind);
        out.bundledDiff[idx] = batchA[i].first;
        out.bundledNor[idx] = batchA[i].second;
    }

    // Procedural fallback only if a bundled CC0 texture was missing on disk.
    for (int i = 0; i < 6; ++i) {
        const int idx = static_cast<int>(kSlots[i].kind);
        if (out.bundledDiff[idx].data == nullptr) {
            out.fallbackDiff[idx] = (kSlots[i].kind == SurfaceKind::Metal)
                ? makeMetalCpu(0x3f84d5b5u, 0.22f, 0.18f, 0.12f, 0.91f)
                : makeConcreteCpu();
        }
    }

    out.robotMetal = fRobot.get();
    auto wt = fWeaponAndTrim.get();
    out.weaponMetal = std::move(wt.first);
    out.facadeTrim = std::move(wt.second);
    auto ind = fIndustrial.get();
    out.industrialFloor = std::move(ind.floorPair);
    out.industrialWall = std::move(ind.wallPair);
    out.emissivePanel = std::move(ind.emissivePanel);
    return out;
}
}  // namespace

SurfaceTextures::~SurfaceTextures() { shutdown(); }

void SurfaceTextures::startBackgroundPrewarm() {
    std::lock_guard<std::mutex> lock(gPrewarmMutex);
    if (gSharedGpu.uploaded || gPrewarmStarted) return;
    gPrewarmStarted = true;
    gPrewarmFuture = std::async(std::launch::async, prepareAllTexturesParallel);
}

bool SurfaceTextures::isBackgroundPrewarmReady() {
    if (gSharedGpu.uploaded) return true;
    std::lock_guard<std::mutex> lock(gPrewarmMutex);
    if (!gPrewarmStarted || !gPrewarmFuture.valid()) return false;
    return gPrewarmFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

void SurfaceTextures::finishBackgroundPrewarmUpload() {
    if (gSharedGpu.uploaded) return;
    SurfaceTextures uploader;
    uploader.init();
}

void SurfaceTextures::releaseProcessCache() {
    {
        std::lock_guard<std::mutex> lock(gPrewarmMutex);
        if (gPrewarmStarted && gPrewarmFuture.valid()) {
            PreparedTextures unused = gPrewarmFuture.get();
            unloadPreparedImages(unused);
        }
        gPrewarmStarted = false;
    }
    const auto release = [](Texture2D& texture) {
        if (texture.id != 0) UnloadTexture(texture);
        texture = Texture2D{};
    };
    for (int i = 0; i < kSurfaceKindCount; ++i) {
        release(gSharedGpu.diffuse[i]);
        release(gSharedGpu.normal[i]);
    }
    release(gSharedGpu.robotMetal);
    release(gSharedGpu.robotMetalNormal);
    release(gSharedGpu.weaponMetal);
    release(gSharedGpu.weaponMetalNormal);
    release(gSharedGpu.flatNormal);
    gSharedGpu.cc0Loaded = 0;
    gSharedGpu.uploaded = false;
}

void SurfaceTextures::init() {
    if (ready_) return;

    if (!gSharedGpu.uploaded) {
        startBackgroundPrewarm();
        PreparedTextures prep;
        {
            std::lock_guard<std::mutex> lock(gPrewarmMutex);
            if (gPrewarmFuture.valid()) {
                prep = gPrewarmFuture.get();
            } else {
                prep = prepareAllTexturesParallel();
            }
            gPrewarmStarted = false;
        }

        gSharedGpu.diffuse[static_cast<int>(SurfaceKind::Default)] = makeWhiteTexture();
        gSharedGpu.flatNormal = makeFlatNormalTexture();
        gSharedGpu.robotMetal = uploadCpuRgba(prep.robotMetal.diff);
        gSharedGpu.robotMetalNormal = uploadCpuRgba(prep.robotMetal.nor);
        gSharedGpu.weaponMetal = uploadCpuRgba(prep.weaponMetal.diff);
        gSharedGpu.weaponMetalNormal = uploadCpuRgba(prep.weaponMetal.nor);

        int cc0Loaded = 0;
        static constexpr SurfaceKind kCc0Kinds[6] = {
            SurfaceKind::Concrete, SurfaceKind::Metal, SurfaceKind::Brick,
            SurfaceKind::Asphalt,  SurfaceKind::Sidewalk, SurfaceKind::Sand,
        };
        for (SurfaceKind kind : kCc0Kinds) {
            const int idx = static_cast<int>(kind);
            gSharedGpu.diffuse[idx] = uploadRaylibImage(prep.bundledDiff[idx]);
            if (gSharedGpu.diffuse[idx].id != 0) {
                ++cc0Loaded;
            } else if (prep.fallbackDiff[idx].valid()) {
                gSharedGpu.diffuse[idx] = uploadCpuRgba(prep.fallbackDiff[idx]);
            }
            gSharedGpu.normal[idx] = uploadRaylibImage(prep.bundledNor[idx]);
        }

        const auto uploadOverrideOrProc = [&](SurfaceKind kind, const CpuTexturePair& procPair) {
            const int idx = static_cast<int>(kind);
            if (prep.bundledDiff[idx].data != nullptr && prep.bundledNor[idx].data != nullptr) {
                gSharedGpu.diffuse[idx] = uploadRaylibImage(prep.bundledDiff[idx]);
                gSharedGpu.normal[idx] = uploadRaylibImage(prep.bundledNor[idx]);
            } else {
                if (prep.bundledDiff[idx].data != nullptr) UnloadImage(prep.bundledDiff[idx]);
                if (prep.bundledNor[idx].data != nullptr) UnloadImage(prep.bundledNor[idx]);
                prep.bundledDiff[idx] = Image{};
                prep.bundledNor[idx] = Image{};
                gSharedGpu.diffuse[idx] = uploadCpuRgba(procPair.diff);
                gSharedGpu.normal[idx] = uploadCpuRgba(procPair.nor);
            }
        };
        uploadOverrideOrProc(SurfaceKind::FacadeTrim, prep.facadeTrim);
        uploadOverrideOrProc(SurfaceKind::IndustrialFloor, prep.industrialFloor);
        uploadOverrideOrProc(SurfaceKind::IndustrialWall, prep.industrialWall);
        gSharedGpu.diffuse[static_cast<int>(SurfaceKind::EmissivePanel)] =
            uploadCpuRgba(prep.emissivePanel);
        unloadPreparedImages(prep);

        gSharedGpu.cc0Loaded = cc0Loaded;
        gSharedGpu.uploaded =
            gSharedGpu.diffuse[static_cast<int>(SurfaceKind::Default)].id != 0 &&
            gSharedGpu.diffuse[static_cast<int>(SurfaceKind::Concrete)].id != 0 &&
            gSharedGpu.diffuse[static_cast<int>(SurfaceKind::Metal)].id != 0 &&
            gSharedGpu.diffuse[static_cast<int>(SurfaceKind::Brick)].id != 0 &&
            gSharedGpu.diffuse[static_cast<int>(SurfaceKind::Asphalt)].id != 0 &&
            gSharedGpu.diffuse[static_cast<int>(SurfaceKind::Sidewalk)].id != 0 &&
            gSharedGpu.diffuse[static_cast<int>(SurfaceKind::Sand)].id != 0 &&
            gSharedGpu.diffuse[static_cast<int>(SurfaceKind::FacadeTrim)].id != 0 &&
            gSharedGpu.diffuse[static_cast<int>(SurfaceKind::IndustrialFloor)].id != 0 &&
            gSharedGpu.diffuse[static_cast<int>(SurfaceKind::IndustrialWall)].id != 0 &&
            gSharedGpu.diffuse[static_cast<int>(SurfaceKind::EmissivePanel)].id != 0 &&
            gSharedGpu.robotMetal.id != 0 && gSharedGpu.weaponMetal.id != 0;
        if (gSharedGpu.uploaded) {
            TraceLog(LOG_INFO,
                     "LIGHTING: surface textures ready (%d/6 CC0 PBR diffuse+normal pairs, robot dual-atlas %dx%d + weapon alloy %dx%d)",
                     gSharedGpu.cc0Loaded, gSharedGpu.robotMetal.width, gSharedGpu.robotMetal.height,
                     gSharedGpu.weaponMetal.width, gSharedGpu.weaponMetal.height);
        } else {
            TraceLog(LOG_WARNING, "LIGHTING: failed to initialize one or more surface textures");
        }
    }

    for (int i = 0; i < kSurfaceKindCount; ++i) {
        diffuse_[i] = gSharedGpu.diffuse[i];
        normal_[i] = gSharedGpu.normal[i];
    }
    robotMetal_ = gSharedGpu.robotMetal;
    robotMetalNormal_ = gSharedGpu.robotMetalNormal;
    weaponMetal_ = gSharedGpu.weaponMetal;
    weaponMetalNormal_ = gSharedGpu.weaponMetalNormal;
    flatNormal_ = gSharedGpu.flatNormal;
    ready_ = gSharedGpu.uploaded;
}

void SurfaceTextures::shutdown() {
    // Textures live in the process-wide shared GPU cache (freed via
    // releaseProcessCache() before CloseWindow) so restarts, save/load, and
    // skirmish matches skip redundant regeneration & JPEG decode.
    for (int i = 0; i < kSurfaceKindCount; ++i) {
        diffuse_[i] = Texture2D{};
        normal_[i] = Texture2D{};
    }
    robotMetal_ = Texture2D{};
    robotMetalNormal_ = Texture2D{};
    weaponMetal_ = Texture2D{};
    weaponMetalNormal_ = Texture2D{};
    flatNormal_ = Texture2D{};
    ready_ = false;
}

const Texture2D& SurfaceTextures::textureFor(SurfaceKind kind) const {
    const int idx = static_cast<int>(kind);
    if (idx >= 0 && idx < kSurfaceKindCount && diffuse_[idx].id != 0) {
        return diffuse_[idx];
    }
    return diffuse_[static_cast<int>(SurfaceKind::Default)];
}

const Texture2D& SurfaceTextures::normalFor(SurfaceKind kind) const {
    const int idx = static_cast<int>(kind);
    if (idx >= 0 && idx < kSurfaceKindCount && normal_[idx].id != 0) {
        return normal_[idx];
    }
    return flatNormal_;
}

bool SurfaceTextures::hasNormalMap(SurfaceKind kind) const {
    const int idx = static_cast<int>(kind);
    return idx >= 0 && idx < kSurfaceKindCount && normal_[idx].id != 0;
}
