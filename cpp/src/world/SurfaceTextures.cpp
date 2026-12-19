#include "world/SurfaceTextures.hpp"

#include <algorithm>
#include <cmath>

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
}  // namespace

SurfaceTextures::~SurfaceTextures() { shutdown(); }

void SurfaceTextures::init() {
    if (ready_) return;
    shutdown();

    white_ = makeWhiteTexture();
    concrete_ = makeConcreteTexture();
    pillarMetal_ = makeMetalTexture(0x3f84d5b5u, 0.22f, 0.18f, 0.12f, 0.91f);
    robotMetal_ = makeRobotMetalTexture();

    ready_ = white_.id != 0 && concrete_.id != 0 && pillarMetal_.id != 0 &&
             robotMetal_.id != 0;
    if (ready_) {
        TraceLog(LOG_INFO,
                 "LIGHTING: surface textures generated (concrete, pillar metal, robot metal %dx%d)",
                 kTextureSize, kTextureSize);
    } else {
        TraceLog(LOG_WARNING, "LIGHTING: failed to generate one or more surface textures");
    }
}

void SurfaceTextures::shutdown() {
    const auto release = [](Texture2D& texture) {
        if (texture.id != 0) UnloadTexture(texture);
        texture = Texture2D{};
    };
    release(concrete_);
    release(pillarMetal_);
    release(robotMetal_);
    release(white_);
    ready_ = false;
}

const Texture2D& SurfaceTextures::textureFor(SurfaceKind kind) const {
    switch (kind) {
        case SurfaceKind::Concrete:
            return concrete_.id != 0 ? concrete_ : white_;
        case SurfaceKind::Metal:
            return pillarMetal_.id != 0 ? pillarMetal_ : white_;
        default:
            return white_;
    }
}
