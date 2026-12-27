#include "world/SurfaceTextures.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
constexpr int kTextureSize = 256;

uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352d;
    x ^= x >> 15;
    x *= 0x846ca68b;
    x ^= x >> 16;
    return x;
}

float hash01(uint32_t value) {
    return static_cast<float>(hash32(value) & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
}

float smoothStep(float edge0, float edge1, float value) {
    const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float lerp(float a, float b, float t) { return a + (b - a) * t; }

float periodicNoise(float x, float y, int repeatX, int repeatY, uint32_t seed) {
    const float cellX = x * static_cast<float>(repeatX);
    const float cellY = y * static_cast<float>(repeatY);
    const int ix = static_cast<int>(std::floor(cellX));
    const int iy = static_cast<int>(std::floor(cellY));
    const float tx = cellX - static_cast<float>(ix);
    const float ty = cellY - static_cast<float>(iy);
    const int x0 = ((ix % repeatX) + repeatX) % repeatX;
    const int y0 = ((iy % repeatY) + repeatY) % repeatY;
    const int x1 = (x0 + 1) % repeatX;
    const int y1 = (y0 + 1) % repeatY;

    const auto corner = [&](int cx, int cy) {
        return hash01(seed ^ (static_cast<uint32_t>(cx) * 0x9e3779b1u) ^
                      (static_cast<uint32_t>(cy) * 0x85ebca77u));
    };

    const float u = tx * tx * tx * (tx * (tx * 6.0f - 15.0f) + 10.0f);
    const float v = ty * ty * ty * (ty * (ty * 6.0f - 15.0f) + 10.0f);
    const float a = lerp(corner(x0, y0), corner(x1, y0), u);
    const float b = lerp(corner(x0, y1), corner(x1, y1), u);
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

Texture2D makeDetailTexture(const std::vector<float>& raw, float targetMean) {
    float sum = 0.0f;
    for (const float value : raw) sum += value;
    const float mean = raw.empty() ? 1.0f : sum / static_cast<float>(raw.size());
    const float scale = mean > 1e-5f ? targetMean / mean : 1.0f;

    Image image = GenImageColor(kTextureSize, kTextureSize, BLANK);
    auto* pixels = static_cast<Color*>(image.data);
    for (size_t i = 0; i < raw.size(); ++i) {
        const float value = std::clamp(raw[i] * scale, 0.0f, 1.0f);
        const auto channel = static_cast<unsigned char>(value * 255.0f + 0.5f);
        pixels[i] = Color{channel, channel, channel, 255};
    }

    Texture2D texture = LoadTextureFromImage(image);
    UnloadImage(image);
    if (texture.id != 0) {
        GenTextureMipmaps(&texture);
        SetTextureFilter(texture, TEXTURE_FILTER_TRILINEAR);
        SetTextureWrap(texture, TEXTURE_WRAP_REPEAT);
    }
    return texture;
}

Texture2D makeConcreteTexture() {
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
    return makeDetailTexture(values, 0.93f);
}

Texture2D makeMetalTexture(uint32_t seed, float brushStrength, float oxideAmount,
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
    return makeDetailTexture(values, targetMean);
}

Texture2D makeRobotMetalTexture() {
    constexpr uint32_t seed = 0x7a1c9e37u;
    std::vector<float> values(static_cast<size_t>(kTextureSize) * kTextureSize);
    for (int y = 0; y < kTextureSize; ++y) {
        for (int x = 0; x < kTextureSize; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kTextureSize);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kTextureSize);

            const float brushFine = periodicNoise(u, v, 48, 1, seed);
            const float brushBroad = periodicNoise(u, v, 16, 1, seed ^ 0x9e3779b9u);
            const float mottle = fbm(u, v, 4, 4, seed ^ 0x85ebca6bu);
            const float oxideNoise = fbm(u, v, 3, 3, seed ^ 0xc2b2ae35u);
            const float oxide = smoothStep(0.50f, 0.74f, oxideNoise);
            const float pits = periodicNoise(u, v, 90, 90, seed ^ 0x27d4eb2fu);
            const float pit = smoothStep(0.83f, 0.97f, pits);
            const float scratchNoise = periodicNoise(u, v, 180, 1, seed ^ 0x165667b1u);
            const float scratch = smoothStep(0.92f, 1.0f, scratchNoise);

            const float value = 0.82f + (brushFine - 0.5f) * 0.22f +
                                (brushBroad - 0.5f) * 0.18f + (mottle - 0.5f) * 0.28f -
                                oxide * 0.12f - pit * 0.04f - scratch * 0.06f;
            values[static_cast<size_t>(y) * kTextureSize + x] = std::clamp(value, 0.0f, 1.0f);
        }
    }
    return makeDetailTexture(values, 0.92f);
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
void makeFacadeTrimPair(Texture2D& diffOut, Texture2D& norOut) {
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

    // Build 512x512 diffuse texture with normalized mean brightness.
    {
        float sum = 0.0f;
        for (const float value : diff) sum += value;
        const float mean = sum / static_cast<float>(diff.size());
        const float scale = mean > 1e-5f ? 0.89f / mean : 1.0f;
        Image img = GenImageColor(N, N, BLANK);
        auto* pxDiff = static_cast<Color*>(img.data);
        for (size_t i = 0; i < diff.size(); ++i) {
            const auto ch = static_cast<unsigned char>(
                std::clamp(diff[i] * scale, 0.0f, 1.0f) * 255.0f + 0.5f);
            pxDiff[i] = Color{ch, ch, ch, 255};
        }
        diffOut = LoadTextureFromImage(img);
        UnloadImage(img);
        if (diffOut.id != 0) {
            GenTextureMipmaps(&diffOut);
            SetTextureFilter(diffOut, TEXTURE_FILTER_TRILINEAR);
            SetTextureWrap(diffOut, TEXTURE_WRAP_REPEAT);
        }
    }

    Image norImg = GenImageColor(N, N, Color{128, 128, 255, 255});
    auto* px = static_cast<Color*>(norImg.data);
    const auto hAt = [&](int x, int y) {
        const int wx = ((x % N) + N) % N;
        const int wy = ((y % N) + N) % N;
        return height[static_cast<size_t>(wy) * N + wx];
    };
    constexpr float kBumpScale = 4.4f;
    for (int y = 0; y < N; ++y) {
        for (int x = 0; x < N; ++x) {
            const float gx = (hAt(x + 1, y) - hAt(x - 1, y)) * kBumpScale;
            const float gy = (hAt(x, y + 1) - hAt(x, y - 1)) * kBumpScale;
            const float inv = 1.0f / std::sqrt(gx * gx + gy * gy + 1.0f);
            const float nx = -gx * inv;
            const float ny = -gy * inv;
            const float nz = inv;
            px[static_cast<size_t>(y) * N + x] = Color{
                static_cast<unsigned char>(std::clamp((nx * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f)),
                static_cast<unsigned char>(std::clamp((ny * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f)),
                static_cast<unsigned char>(std::clamp((nz * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f)),
                255};
        }
    }
    norOut = LoadTextureFromImage(norImg);
    UnloadImage(norImg);
    if (norOut.id != 0) {
        GenTextureMipmaps(&norOut);
        SetTextureFilter(norOut, TEXTURE_FILTER_TRILINEAR);
        SetTextureWrap(norOut, TEXTURE_WRAP_REPEAT);
    }
}

/**
 * Load a bundled CC0 seamless texture from disk (probing multiple launch
 * directories so running from cpp/, cpp/build/, or repo root all work).
 * Returns id 0 if unavailable so the caller can fall back to procedural art.
 */
Texture2D loadBundledTexture(const char* filename) {
    const char* prefixes[] = {
        "assets/textures/",
        "../assets/textures/",
        "cpp/assets/textures/",
    };
    char path[256];
    for (const char* prefix : prefixes) {
        std::snprintf(path, sizeof(path), "%s%s", prefix, filename);
        if (!FileExists(path)) continue;
        Image img = LoadImage(path);
        if (img.data == nullptr) continue;
        // Resize 1K sources to 512x512 for fast load & crisp mipmaps on older GPUs.
        if (img.width > 512 || img.height > 512) {
            ImageResize(&img, 512, 512);
        }
        Texture2D tex = LoadTextureFromImage(img);
        UnloadImage(img);
        if (tex.id != 0) {
            GenTextureMipmaps(&tex);
            SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
            SetTextureWrap(tex, TEXTURE_WRAP_REPEAT);
            return tex;
        }
    }
    return Texture2D{};
}
}  // namespace

SurfaceTextures::~SurfaceTextures() { shutdown(); }

void SurfaceTextures::init() {
    if (ready_) return;
    shutdown();

    diffuse_[static_cast<int>(SurfaceKind::Default)] = makeWhiteTexture();
    flatNormal_ = makeFlatNormalTexture();
    robotMetal_ = makeRobotMetalTexture();

    struct AssetSlot {
        SurfaceKind kind;
        const char* diffFile;
        const char* norFile;
    };
    const AssetSlot slots[] = {
        {SurfaceKind::Concrete, "concrete_diff.jpg", "concrete_nor.jpg"},
        {SurfaceKind::Metal, "metal_diff.jpg", "metal_nor.jpg"},
        {SurfaceKind::Brick, "brick_diff.jpg", "brick_nor.jpg"},
        {SurfaceKind::Asphalt, "asphalt_diff.jpg", "asphalt_nor.jpg"},
        {SurfaceKind::Sidewalk, "sidewalk_diff.jpg", "sidewalk_nor.jpg"},
        {SurfaceKind::Sand, "sand_diff.jpg", "sand_nor.jpg"},
    };

    int cc0Loaded = 0;
    for (const AssetSlot& slot : slots) {
        const int idx = static_cast<int>(slot.kind);
        diffuse_[idx] = loadBundledTexture(slot.diffFile);
        if (diffuse_[idx].id != 0) {
            ++cc0Loaded;
        } else {
            // Procedural fallback if bundled CC0 assets are missing.
            if (slot.kind == SurfaceKind::Metal) {
                diffuse_[idx] = makeMetalTexture(0x3f84d5b5u, 0.22f, 0.18f, 0.12f, 0.91f);
            } else {
                diffuse_[idx] = makeConcreteTexture();
            }
        }
        normal_[idx] = loadBundledTexture(slot.norFile);
    }

    // Architectural trim-sheet PBR pair (optional CC0 override or procedural).
    {
        const int idx = static_cast<int>(SurfaceKind::FacadeTrim);
        diffuse_[idx] = loadBundledTexture("facade_trim_diff.jpg");
        normal_[idx] = loadBundledTexture("facade_trim_nor.jpg");
        if (diffuse_[idx].id == 0 || normal_[idx].id == 0) {
            if (diffuse_[idx].id != 0) UnloadTexture(diffuse_[idx]);
            if (normal_[idx].id != 0) UnloadTexture(normal_[idx]);
            makeFacadeTrimPair(diffuse_[idx], normal_[idx]);
        }
    }

    ready_ = diffuse_[static_cast<int>(SurfaceKind::Default)].id != 0 &&
             diffuse_[static_cast<int>(SurfaceKind::Concrete)].id != 0 &&
             diffuse_[static_cast<int>(SurfaceKind::Metal)].id != 0 &&
             diffuse_[static_cast<int>(SurfaceKind::Brick)].id != 0 &&
             diffuse_[static_cast<int>(SurfaceKind::Asphalt)].id != 0 &&
             diffuse_[static_cast<int>(SurfaceKind::Sidewalk)].id != 0 &&
             diffuse_[static_cast<int>(SurfaceKind::Sand)].id != 0 &&
             diffuse_[static_cast<int>(SurfaceKind::FacadeTrim)].id != 0 &&
             robotMetal_.id != 0;
    if (ready_) {
        TraceLog(LOG_INFO,
                 "LIGHTING: surface textures ready (%d/6 CC0 PBR diffuse+normal pairs, robot metal %dx%d)",
                 cc0Loaded, kTextureSize, kTextureSize);
    } else {
        TraceLog(LOG_WARNING, "LIGHTING: failed to initialize one or more surface textures");
    }
}

void SurfaceTextures::shutdown() {
    const auto release = [](Texture2D& texture) {
        if (texture.id != 0) UnloadTexture(texture);
        texture = Texture2D{};
    };
    for (int i = 0; i < kSurfaceKindCount; ++i) {
        release(diffuse_[i]);
        release(normal_[i]);
    }
    release(robotMetal_);
    release(flatNormal_);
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
