#include "world/BillboardSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "rlgl.h"
#include "world/Arena.hpp"

namespace {

uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float rand01(uint32_t seed) {
    return static_cast<float>(hash32(seed) & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
}

float randRange(uint32_t seed, float lo, float hi) {
    return lo + rand01(seed) * (hi - lo);
}

// Process-wide cache for the match-invariant procedural 1024x512 billboard atlas.
Texture2D gBillboardAtlasTex{};
bool gBillboardAtlasReady = false;

}  // namespace

BillboardSystem::~BillboardSystem() {
    shutdown();
}

void BillboardSystem::releaseProcessCache() {
    if (gBillboardAtlasReady && gBillboardAtlasTex.id != 0) {
        if (IsWindowReady()) UnloadTexture(gBillboardAtlasTex);
    }
    gBillboardAtlasTex = Texture2D{};
    gBillboardAtlasReady = false;
}

void BillboardSystem::shutdown() {
    // Process-wide atlas remains resident across match restarts.
    atlasTexture_ = Texture2D{};
    atlasReady_ = false;
    for (FrameCell& fc : frameCells_) {
        if (fc.mesh.vertexCount > 0) UnloadMesh(fc.mesh);
    }
    frameCells_.clear();
    boards_.clear();
    frameBoxes_.clear();
    buildingCount_ = 0;
    roadsideCount_ = 0;
    flickeringCount_ = 0;
}

void BillboardSystem::buildAtlasTexture() {
    if (atlasReady_) return;
    if (gBillboardAtlasReady && gBillboardAtlasTex.id != 0) {
        atlasTexture_ = gBillboardAtlasTex;
        atlasReady_ = true;
        return;
    }

    // 1024x512 atlas: 4 columns x 2 rows = 8 distinct 256x256 retro-cyberpunk
    // backlit billboard panels rendered cleanly on CPU with bold geometric
    // icons, hazard framing, readable typography, and subtle LED scanlines.
    constexpr int kAtlasW = 1024;
    constexpr int kAtlasH = 512;
    constexpr int kTileW = 256;
    constexpr int kTileH = 256;

    Image img = GenImageColor(kAtlasW, kAtlasH, Color{10, 12, 16, 255});

    struct Theme {
        Color bgTop;
        Color bgBot;
        Color border;
        Color accent;
        Color textMain;
        const char* title;
        const char* sub;
        int motif;
    };
    const Theme themes[8] = {
        // 0: AEGIS MECHWORKS
        {Color{12, 28, 56, 255}, Color{6, 14, 30, 255}, Color{72, 175, 255, 255},
         Color{245, 198, 72, 255}, Color{230, 245, 255, 255}, "AEGIS MECH", "TITAN ARMOR", 0},
        // 1: VOLT-CORE REACTORS
        {Color{8, 36, 46, 255}, Color{4, 16, 24, 255}, Color{56, 242, 255, 255},
         Color{140, 255, 255, 255}, Color{220, 255, 255, 255}, "VOLT-CORE", "200% OUTPUT", 1},
        // 2: KINETIC ARMS
        {Color{48, 12, 14, 255}, Color{22, 6, 8, 255}, Color{255, 78, 58, 255},
         Color{255, 184, 58, 255}, Color{255, 232, 215, 255}, "KINETIC ARMS", "RIFLES / ROCKETS", 2},
        // 3: SECTOR REPAIR BAY
        {Color{38, 30, 10, 255}, Color{18, 14, 6, 255}, Color{255, 200, 42, 255},
         Color{255, 150, 32, 255}, Color{255, 244, 196, 255}, "REPAIR BAY", "SCRAP TO STEEL", 3},
        // 4: HEAVY FOUNDRY
        {Color{52, 20, 8, 255}, Color{24, 9, 4, 255}, Color{255, 128, 36, 255},
         Color{255, 210, 80, 255}, Color{255, 236, 210, 255}, "TITAN WORKS", "SECTOR 4 FOUNDRY", 4},
        // 5: SYNTH-FUEL
        {Color{10, 40, 36, 255}, Color{5, 20, 18, 255}, Color{62, 240, 188, 255},
         Color{255, 142, 48, 255}, Color{225, 255, 244, 255}, "SYNTH-FUEL", "JUMPJET BOOST", 5},
        // 6: OMNI SECURITY
        {Color{44, 8, 14, 255}, Color{16, 4, 8, 255}, Color{255, 48, 64, 255},
         Color{255, 255, 255, 255}, Color{255, 224, 224, 255}, "OMNI ALERT", "CURFEW ACTIVE", 6},
        // 7: SCRAP EXCHANGE
        {Color{38, 12, 46, 255}, Color{16, 6, 22, 255}, Color{236, 92, 255, 255},
         Color{255, 212, 68, 255}, Color{255, 235, 255, 255}, "SCRAP TRADE", "BUY / SELL ALLOY", 7},
    };

    for (int i = 0; i < 8; ++i) {
        const Theme& th = themes[i];
        const int ox = (i % 4) * kTileW;
        const int oy = (i / 4) * kTileH;

        // Vertical gradient background
        for (int gy = 4; gy < kTileH - 4; ++gy) {
            const float t = static_cast<float>(gy - 4) / static_cast<float>(kTileH - 8);
            const Color rowCol{
                static_cast<unsigned char>(th.bgTop.r + (th.bgBot.r - th.bgTop.r) * t),
                static_cast<unsigned char>(th.bgTop.g + (th.bgBot.g - th.bgTop.g) * t),
                static_cast<unsigned char>(th.bgTop.b + (th.bgBot.b - th.bgTop.b) * t),
                255};
            ImageDrawLine(&img, ox + 4, oy + gy, ox + kTileW - 5, oy + gy, rowCol);
        }
        // Outer neon glowing border + inner technical frame
        ImageDrawRectangleLines(&img, Rectangle{static_cast<float>(ox + 6),
                                                static_cast<float>(oy + 6),
                                                static_cast<float>(kTileW - 12),
                                                static_cast<float>(kTileH - 12)},
                                5, th.border);
        ImageDrawRectangleLines(&img, Rectangle{static_cast<float>(ox + 15),
                                                static_cast<float>(oy + 15),
                                                static_cast<float>(kTileW - 30),
                                                static_cast<float>(kTileH - 30)},
                                2, ColorAlpha(th.accent, 0.7f));

        // Top accent header bar & bottom hazard/status strip
        ImageDrawRectangle(&img, ox + 16, oy + 16, kTileW - 32, 22, ColorAlpha(th.border, 0.35f));
        for (int sx = 18; sx < kTileW - 24; sx += 18) {
            ImageDrawRectangle(&img, ox + sx, oy + kTileH - 32, 10, 12,
                               ((sx / 18) % 2 == 0) ? th.accent : Color{22, 24, 28, 255});
        }

        // Bold graphic emblem in center-left / center-top so signs read cleanly from 100u+
        const int cx = ox + kTileW / 2;
        const int cy = oy + 92;
        switch (th.motif) {
            case 0:  // Shield crest
                ImageDrawRectangle(&img, cx - 26, cy - 28, 52, 34, th.accent);
                ImageDrawRectangle(&img, cx - 18, cy + 6, 36, 14, th.accent);
                ImageDrawRectangle(&img, cx - 14, cy - 18, 28, 16, th.bgTop);
                break;
            case 1:  // Reactor ring + bolt
                ImageDrawCircle(&img, cx, cy, 32, th.border);
                ImageDrawCircle(&img, cx, cy, 20, th.bgTop);
                ImageDrawRectangle(&img, cx - 6, cy - 26, 12, 52, th.accent);
                break;
            case 2:  // Targeting reticle + weapon bar
                ImageDrawCircleLines(&img, cx, cy, 28, th.accent);
                ImageDrawLine(&img, cx - 38, cy, cx + 38, cy, th.border);
                ImageDrawLine(&img, cx, cy - 34, cx, cy + 34, th.border);
                ImageDrawRectangle(&img, cx - 44, cy - 7, 88, 14, th.accent);
                break;
            case 3:  // Mechanical gear
                ImageDrawCircle(&img, cx, cy, 28, th.accent);
                ImageDrawCircle(&img, cx, cy, 13, th.bgTop);
                ImageDrawRectangle(&img, cx - 36, cy - 6, 72, 12, th.accent);
                ImageDrawRectangle(&img, cx - 6, cy - 36, 12, 72, th.accent);
                break;
            case 4:  // Heavy furnace bars
                for (int b = -2; b <= 2; ++b) {
                    ImageDrawRectangle(&img, cx + b * 16 - 5, cy - 26, 10, 52,
                                       (b == 0) ? th.accent : th.border);
                }
                break;
            case 5:  // Fuel gauge bars
                for (int b = 0; b < 5; ++b) {
                    const int bh = 14 + b * 10;
                    ImageDrawRectangle(&img, cx - 46 + b * 20, cy + 26 - bh, 14, bh,
                                       b >= 3 ? th.accent : th.border);
                }
                break;
            case 6:  // Glowing red security visor bar
                ImageDrawRectangle(&img, cx - 54, cy - 18, 108, 36, Color{30, 8, 10, 255});
                ImageDrawRectangle(&img, cx - 46, cy - 8, 92, 16, th.border);
                ImageDrawRectangle(&img, cx - 22, cy - 4, 44, 8, th.accent);
                break;
            default:  // Salvage crates + arrows
                ImageDrawRectangle(&img, cx - 34, cy - 20, 30, 34, th.accent);
                ImageDrawRectangle(&img, cx + 4, cy - 10, 30, 24, th.border);
                break;
        }

        // Bold readable billboard text
        ImageDrawText(&img, th.title, ox + 26, oy + 144, 24, th.textMain);
        ImageDrawText(&img, th.sub, ox + 26, oy + 178, 16, th.accent);

        // Subtle CRT/LED horizontal scanlines for authentic cyberpunk neon glow
        for (int y = 4; y < kTileH - 4; y += 4) {
            ImageDrawLine(&img, ox + 4, oy + y, ox + kTileW - 5, oy + y,
                          Color{0, 0, 0, 42});
        }
    }

    atlasTexture_ = LoadTextureFromImage(img);
    UnloadImage(img);
    if (atlasTexture_.id != 0) {
        GenTextureMipmaps(&atlasTexture_);
        SetTextureFilter(atlasTexture_, TEXTURE_FILTER_TRILINEAR);
        SetTextureWrap(atlasTexture_, TEXTURE_WRAP_CLAMP);
        gBillboardAtlasTex = atlasTexture_;
        gBillboardAtlasReady = true;
        atlasReady_ = true;
    }
}

void BillboardSystem::bakeFrameMesh() {
    for (FrameCell& fc : frameCells_) {
        if (fc.mesh.vertexCount > 0) UnloadMesh(fc.mesh);
    }
    frameCells_.clear();
    if (frameBoxes_.empty()) return;

    struct CellAcc {
        std::vector<float> pos, nrm, uv;
        std::vector<unsigned char> col;
        std::vector<unsigned short> idx;
        Vector3 bMin{1e30f, 1e30f, 1e30f};
        Vector3 bMax{-1e30f, -1e30f, -1e30f};
        bool any = false;
    };
    constexpr float kCellSize = 300.0f;
    std::unordered_map<int64_t, CellAcc> cells;
    const auto cellKey = [](float x, float z) -> int64_t {
        const int cx = static_cast<int>(std::floor(x / kCellSize));
        const int cz = static_cast<int>(std::floor(z / kCellSize));
        return (static_cast<int64_t>(cx) << 32) ^
               static_cast<int64_t>(static_cast<uint32_t>(cz));
    };
    const float tileSize = LightingSystem::tileSizeFor(SurfaceKind::Metal);

    for (const FrameBox& fb : frameBoxes_) {
        CellAcc& c = cells[cellKey(fb.center.x, fb.center.z)];
        auto& pos = c.pos;
        auto& nrm = c.nrm;
        auto& uv = c.uv;
        auto& col = c.col;
        auto& idx = c.idx;
        const size_t curVerts = pos.size() / 3;
        if (curVerts + (fb.isPrism ? 48u : 24u) >= 65500u) continue;

        const auto growBounds = [&](const Vector3& pt) {
            c.bMin.x = std::min(c.bMin.x, pt.x);
            c.bMin.y = std::min(c.bMin.y, pt.y);
            c.bMin.z = std::min(c.bMin.z, pt.z);
            c.bMax.x = std::max(c.bMax.x, pt.x);
            c.bMax.y = std::max(c.bMax.y, pt.y);
            c.bMax.z = std::max(c.bMax.z, pt.z);
            c.any = true;
        };

        if (fb.isPrism) {
            const float rx = fb.size.x * 0.5f;
            const float rz = fb.size.z * 0.5f;
            const float y0 = fb.center.y - fb.size.y * 0.5f;
            const float y1 = fb.center.y + fb.size.y * 0.5f;
            constexpr int kSides = 8;
            Vector3 bPts[kSides], tPts[kSides], sNrm[kSides];
            for (int k = 0; k < kSides; ++k) {
                const float a = (2.0f * PI * static_cast<float>(k)) / static_cast<float>(kSides);
                const float ca = std::cos(a), sa = std::sin(a);
                bPts[k] = Vector3{fb.center.x + ca * rx, y0, fb.center.z + sa * rz};
                tPts[k] = Vector3{fb.center.x + ca * rx, y1, fb.center.z + sa * rz};
                sNrm[k] = Vector3{ca, 0.0f, sa};
            }
            const auto pushV = [&](const Vector3& p, const Vector3& n, float u, float v) {
                const float ao = 0.72f + 0.28f * std::clamp(p.y / 3.0f, 0.0f, 1.0f);
                pos.push_back(p.x); pos.push_back(p.y); pos.push_back(p.z);
                nrm.push_back(n.x); nrm.push_back(n.y); nrm.push_back(n.z);
                uv.push_back(u);    uv.push_back(v);
                col.push_back(static_cast<unsigned char>(std::clamp(fb.color.r * ao, 0.0f, 255.0f)));
                col.push_back(static_cast<unsigned char>(std::clamp(fb.color.g * ao, 0.0f, 255.0f)));
                col.push_back(static_cast<unsigned char>(std::clamp(fb.color.b * ao, 0.0f, 255.0f)));
                col.push_back(255);
                growBounds(p);
            };
            for (int k = 0; k < kSides; ++k) {
                const int kn = (k + 1) % kSides;
                const unsigned short base = static_cast<unsigned short>(pos.size() / 3);
                pushV(bPts[kn], sNrm[kn], static_cast<float>(k + 1) * 0.25f, y0 / tileSize);
                pushV(bPts[k],  sNrm[k],  static_cast<float>(k) * 0.25f,     y0 / tileSize);
                pushV(tPts[k],  sNrm[k],  static_cast<float>(k) * 0.25f,     y1 / tileSize);
                pushV(tPts[kn], sNrm[kn], static_cast<float>(k + 1) * 0.25f, y1 / tileSize);
                idx.push_back(base); idx.push_back(static_cast<unsigned short>(base + 1));
                idx.push_back(static_cast<unsigned short>(base + 2));
                idx.push_back(base); idx.push_back(static_cast<unsigned short>(base + 2));
                idx.push_back(static_cast<unsigned short>(base + 3));
            }
            continue;
        }

        Vector3 vp[LightingSystem::kCubeVertexCount];
        Vector3 vn[LightingSystem::kCubeVertexCount];
        Vector2 vt[LightingSystem::kCubeVertexCount];
        const int vCount = LightingSystem::writeCubeVerticesMasked(
            fb.center, fb.size, fb.yaw, 0.0f, 0.0f, tileSize, 1.0f,
            LightingSystem::kFaceAll, vp, vn, vt);
        const unsigned short base = static_cast<unsigned short>(pos.size() / 3);
        for (int i = 0; i < vCount; ++i) {
            const float ao = 0.76f + 0.24f * std::clamp(vp[i].y / 3.0f, 0.0f, 1.0f);
            pos.push_back(vp[i].x); pos.push_back(vp[i].y); pos.push_back(vp[i].z);
            nrm.push_back(vn[i].x); nrm.push_back(vn[i].y); nrm.push_back(vn[i].z);
            uv.push_back(vt[i].x);  uv.push_back(vt[i].y);
            col.push_back(static_cast<unsigned char>(std::clamp(fb.color.r * ao, 0.0f, 255.0f)));
            col.push_back(static_cast<unsigned char>(std::clamp(fb.color.g * ao, 0.0f, 255.0f)));
            col.push_back(static_cast<unsigned char>(std::clamp(fb.color.b * ao, 0.0f, 255.0f)));
            col.push_back(255);
            growBounds(vp[i]);
        }
        const int faceCount = vCount / 4;
        for (int f = 0; f < faceCount; ++f) {
            const unsigned short b = static_cast<unsigned short>(base + f * 4);
            idx.push_back(b); idx.push_back(static_cast<unsigned short>(b + 1));
            idx.push_back(static_cast<unsigned short>(b + 2));
            idx.push_back(b); idx.push_back(static_cast<unsigned short>(b + 2));
            idx.push_back(static_cast<unsigned short>(b + 3));
        }
    }

    frameCells_.reserve(cells.size());
    for (auto& kv : cells) {
        const CellAcc& c = kv.second;
        if (!c.any || c.pos.empty() || c.idx.empty()) continue;
        FrameCell fc;
        fc.boundsMin = c.bMin;
        fc.boundsMax = c.bMax;
        fc.boundsCenter = Vector3Scale(Vector3Add(c.bMin, c.bMax), 0.5f);
        fc.boundsRadius = Vector3Length(Vector3Scale(Vector3Subtract(c.bMax, c.bMin), 0.5f));
        fc.mesh.vertexCount = static_cast<int>(c.pos.size() / 3);
        fc.mesh.triangleCount = static_cast<int>(c.idx.size() / 3);
        fc.mesh.vertices = static_cast<float*>(RL_MALLOC(c.pos.size() * sizeof(float)));
        fc.mesh.normals = static_cast<float*>(RL_MALLOC(c.nrm.size() * sizeof(float)));
        fc.mesh.texcoords = static_cast<float*>(RL_MALLOC(c.uv.size() * sizeof(float)));
        fc.mesh.colors = static_cast<unsigned char*>(RL_MALLOC(c.col.size()));
        fc.mesh.indices = static_cast<unsigned short*>(RL_MALLOC(c.idx.size() * sizeof(unsigned short)));
        std::memcpy(fc.mesh.vertices, c.pos.data(), c.pos.size() * sizeof(float));
        std::memcpy(fc.mesh.normals, c.nrm.data(), c.nrm.size() * sizeof(float));
        std::memcpy(fc.mesh.texcoords, c.uv.data(), c.uv.size() * sizeof(float));
        std::memcpy(fc.mesh.colors, c.col.data(), c.col.size());
        std::memcpy(fc.mesh.indices, c.idx.data(), c.idx.size() * sizeof(unsigned short));
        UploadMesh(&fc.mesh, false);
        RL_FREE(fc.mesh.vertices);  fc.mesh.vertices = nullptr;
        RL_FREE(fc.mesh.normals);   fc.mesh.normals = nullptr;
        RL_FREE(fc.mesh.texcoords); fc.mesh.texcoords = nullptr;
        RL_FREE(fc.mesh.colors);    fc.mesh.colors = nullptr;
        frameCells_.push_back(fc);
    }
}

void BillboardSystem::configure(const CityLayout& layout, const Arena& arena,
                                const std::vector<Building>& buildings) {
    shutdown();
    buildAtlasTexture();

    const Color frameSteel = ColorHex(0x3a424c);
    const Color frameDark = ColorHex(0x282e36);

    // --- 1. Building-Mounted Facade & Rooftop Billboards ---------------------
    for (size_t i = 0; i < buildings.size(); ++i) {
        const Building& b = buildings[i];
        if (b.noLights) continue;
        if (b.floors < 3 || b.decay == BuildingDecay::TotalRuin) continue;
        if (b.localHalfX > 14.0f || b.localHalfZ > 14.0f) continue;  // skip central landmark

        const uint32_t seed = hash32(static_cast<uint32_t>(i * 2654435761u) ^ 0xB11B0Au);
        // Place billboards on ~22% of eligible buildings so the skyline pops
        // without turning every wall into noise.
        if (rand01(seed) > 0.22f) continue;

        const bool rooftop = rand01(seed ^ 0x11u) < 0.48f;
        const bool flickers = rand01(seed ^ 0x22u) < 0.45f;
        const int tileIdx = static_cast<int>(hash32(seed ^ 0x33u) % 8u);
        const int sideIdx = static_cast<int>(hash32(seed ^ 0x44u) % 4u);
        const float faceYaw = b.yaw + static_cast<float>(sideIdx) * (PI * 0.5f);
        const Vector3 outN{std::sin(faceYaw), 0.0f, std::cos(faceYaw)};
        const Vector3 rightV{std::cos(faceYaw), 0.0f, -std::sin(faceYaw)};

        const float wallExtent = (sideIdx % 2 == 0) ? b.localHalfZ : b.localHalfX;
        const float spanExtent = (sideIdx % 2 == 0) ? b.localHalfX : b.localHalfZ;
        const float halfW = std::clamp(spanExtent * 0.62f, 2.8f, 4.4f);
        const float halfH = halfW * 0.52f;
        const float roofY = 0.6f + static_cast<float>(b.floors) * b.floorHeight;

        Vector3 boardCenter{};
        if (rooftop) {
            // Rooftop billboard raised on twin steel lattice legs above the parapet
            const float standH = halfH + 1.4f;
            boardCenter = Vector3{
                b.origin.x + outN.x * (wallExtent * 0.72f),
                roofY + standH + 0.6f,
                b.origin.z + outN.z * (wallExtent * 0.72f)};
            for (const float lx : {-halfW * 0.68f, halfW * 0.68f}) {
                frameBoxes_.push_back(FrameBox{
                    Vector3{boardCenter.x + rightV.x * lx - outN.x * 0.24f,
                            roofY + standH * 0.5f,
                            boardCenter.z + rightV.z * lx - outN.z * 0.24f},
                    Vector3{0.26f, standH + 0.8f, 0.26f}, faceYaw, frameDark, true});
            }
        } else {
            // Upper-facade mounted billboard bolted proud of exterior wall
            const float mountY = std::max(5.5f, roofY - b.floorHeight * 1.15f);
            boardCenter = Vector3{
                b.origin.x + outN.x * (wallExtent + 0.58f),
                mountY,
                b.origin.z + outN.z * (wallExtent + 0.58f)};
        }

        // Steel backing housing + slim top light hood bar
        frameBoxes_.push_back(FrameBox{
            Vector3Subtract(boardCenter, Vector3Scale(outN, 0.20f)),
            Vector3{halfW * 2.08f, halfH * 2.12f, 0.34f},
            faceYaw, frameSteel, false});
        frameBoxes_.push_back(FrameBox{
            Vector3Add(boardCenter, Vector3{outN.x * 0.24f, halfH + 0.20f, outN.z * 0.24f}),
            Vector3{halfW * 2.02f, 0.16f, 0.62f},
            faceYaw, frameDark, false});

        BoardSign sign;
        sign.center = Vector3Add(boardCenter, Vector3Scale(outN, 0.02f));
        sign.right = rightV;
        sign.up = Vector3{0.0f, 1.0f, 0.0f};
        sign.normal = outN;
        sign.halfW = halfW;
        sign.halfH = halfH;
        sign.tileIndex = tileIdx;
        sign.flickers = flickers;
        sign.flickerSeed = hash32(seed ^ 0x5555u);
        sign.doubleSided = rooftop;
        boards_.push_back(sign);
        ++buildingCount_;
        if (flickers) ++flickeringCount_;
    }

    // --- 2. Freestanding Roadside Billboards Next to Roads -------------------
    const auto onRoad = [&](float x, float z, float margin) {
        for (const CityRoad& r : layout.roads) {
            const float dx = x - r.center.x;
            const float dz = z - r.center.z;
            const float c = std::cos(-r.yaw);
            const float s = std::sin(-r.yaw);
            const float lx = dx * c - dz * s;
            const float lz = dx * s + dz * c;
            if (std::fabs(lx) <= r.half.x + margin &&
                std::fabs(lz) <= r.half.z + margin) {
                return true;
            }
        }
        return false;
    };

    const auto blockedRoadside = [&](float x, float z) {
        const float halfMap = arena.size() * 0.5f - 18.0f;
        if (std::fabs(x) > halfMap || std::fabs(z) > halfMap) return true;
        if (x > 30.0f && x < 108.0f && z > -26.0f && z < 26.0f) return true;  // basement ramp
        if (std::fabs(x) < 38.0f && std::fabs(z) < 38.0f) return true;         // central landmark
        if (layout.militaryBase.enabled &&
            x > layout.militaryBase.center.x - layout.militaryBase.halfX - 8.0f &&
            x < layout.militaryBase.center.x + layout.militaryBase.halfX + 8.0f &&
            z > layout.militaryBase.center.z - layout.militaryBase.halfZ - 8.0f &&
            z < layout.militaryBase.center.z + layout.militaryBase.halfZ + 8.0f) {
            return true;
        }
        if (layout.weaponsFactory.enabled &&
            x > layout.weaponsFactory.center.x - layout.weaponsFactory.halfX - 8.0f &&
            x < layout.weaponsFactory.center.x + layout.weaponsFactory.halfX + 8.0f &&
            z > layout.weaponsFactory.center.z - layout.weaponsFactory.halfZ - 8.0f &&
            z < layout.weaponsFactory.center.z + layout.weaponsFactory.halfZ + 8.0f) {
            return true;
        }
        for (const Building& b : buildings) {
            if (x >= b.boundsMin.x - 4.0f && x <= b.boundsMax.x + 4.0f &&
                z >= b.boundsMin.z - 4.0f && z <= b.boundsMax.z + 4.0f) {
                return true;
            }
        }
        for (const BoardSign& existing : boards_) {
            const float dx = existing.center.x - x;
            const float dz = existing.center.z - z;
            if (dx * dx + dz * dz < 42.0f * 42.0f) return true;
        }
        return false;
    };

    for (size_t ri = 0; ri < layout.roads.size() && roadsideCount_ < 30; ++ri) {
        const CityRoad& road = layout.roads[ri];
        const bool alongX = road.half.x >= road.half.z;
        const float halfLen = alongX ? road.half.x : road.half.z;
        const float halfWid = alongX ? road.half.z : road.half.x;
        if (halfLen < 35.0f) continue;

        const float cosY = std::cos(road.yaw);
        const float sinY = std::sin(road.yaw);
        const Vector3 along = alongX ? Vector3{cosY, 0.0f, sinY} : Vector3{-sinY, 0.0f, cosY};
        const Vector3 lateral = alongX ? Vector3{-sinY, 0.0f, cosY} : Vector3{cosY, 0.0f, sinY};

        const int samples = std::min(4, static_cast<int>(halfLen / 42.0f) + 1);
        for (int s = 0; s < samples && roadsideCount_ < 30; ++s) {
            const uint32_t seed = hash32(static_cast<uint32_t>(ri * 131u + s * 59u) ^ 0x70AD0u);
            const float t = (static_cast<float>(s) + 0.5f) / static_cast<float>(samples) * 2.0f - 1.0f;
            const float alongOff = t * (halfLen - 16.0f);
            const float sideSign = ((ri + s) % 2 == 0) ? 1.0f : -1.0f;
            const float latOff = (halfWid + 4.2f) * sideSign;

            const float px = road.center.x + along.x * alongOff + lateral.x * latOff;
            const float pz = road.center.z + along.z * alongOff + lateral.z * latOff;
            if (onRoad(px, pz, 2.2f) || blockedRoadside(px, pz)) continue;

            // Angle slightly toward oncoming road traffic
            const Vector3 toRoad{-lateral.x * sideSign, 0.0f, -lateral.z * sideSign};
            const float baseYaw = std::atan2(toRoad.x, toRoad.z) + randRange(seed ^ 0x1u, -0.35f, 0.35f);
            const Vector3 outN{std::sin(baseYaw), 0.0f, std::cos(baseYaw)};
            const Vector3 rightV{std::cos(baseYaw), 0.0f, -std::sin(baseYaw)};

            const float halfW = 4.1f;
            const float halfH = 2.05f;
            const float postH = 6.2f;
            const float signY = postH + halfH;
            const Vector3 boardCenter{px, signY, pz};

            // Twin cylindrical steel support posts + concrete footings + backing frame
            for (const float lx : {-halfW * 0.62f, halfW * 0.62f}) {
                const float postX = px + rightV.x * lx;
                const float postZ = pz + rightV.z * lx;
                frameBoxes_.push_back(FrameBox{
                    Vector3{postX, postH * 0.5f + 0.4f, postZ},
                    Vector3{0.46f, postH + 0.8f, 0.46f}, baseYaw, frameDark, true});
                frameBoxes_.push_back(FrameBox{
                    Vector3{postX, 0.35f, postZ},
                    Vector3{1.05f, 0.7f, 1.05f}, baseYaw, frameSteel, false});
            }
            // Crossbeam & backing chassis
            frameBoxes_.push_back(FrameBox{
                Vector3{px, postH - 0.35f, pz},
                Vector3{halfW * 1.45f, 0.34f, 0.36f}, baseYaw, frameDark, false});
            frameBoxes_.push_back(FrameBox{
                boardCenter, Vector3{halfW * 2.06f, halfH * 2.10f, 0.42f},
                baseYaw, frameSteel, false});
            frameBoxes_.push_back(FrameBox{
                Vector3{px, signY + halfH + 0.22f, pz},
                Vector3{halfW * 2.0f, 0.16f, 0.95f}, baseYaw, frameDark, false});

            const bool flickers = rand01(seed ^ 0x2u) < 0.48f;
            BoardSign sign;
            sign.center = Vector3Add(boardCenter, Vector3Scale(outN, 0.24f));
            sign.right = rightV;
            sign.up = Vector3{0.0f, 1.0f, 0.0f};
            sign.normal = outN;
            sign.halfW = halfW;
            sign.halfH = halfH;
            sign.tileIndex = static_cast<int>(hash32(seed ^ 0x3u) % 8u);
            sign.flickers = flickers;
            sign.flickerSeed = hash32(seed ^ 0x6666u);
            sign.doubleSided = true;
            boards_.push_back(sign);
            ++roadsideCount_;
            if (flickers) ++flickeringCount_;
        }
    }

    bakeFrameMesh();
    TraceLog(LOG_INFO,
             "BILLBOARDS: placed %zu billboards (%d building, %d roadside, %d flickering)",
             boards_.size(), buildingCount_, roadsideCount_, flickeringCount_);
}

void BillboardSystem::queueFrames(const LightingSystem& lighting,
                                  const geom::Frustum* frustum,
                                  const Vector3* cameraPos) const {
    const float fogMax = LightingSystem::kFogEnd + 16.0f;
    const float fogSq = fogMax * fogMax;
    for (const FrameCell& fc : frameCells_) {
        if (fc.mesh.vertexCount == 0) continue;
        if (cameraPos != nullptr) {
            const Vector3 clamped{
                std::clamp(cameraPos->x, fc.boundsMin.x, fc.boundsMax.x),
                std::clamp(cameraPos->y, fc.boundsMin.y, fc.boundsMax.y),
                std::clamp(cameraPos->z, fc.boundsMin.z, fc.boundsMax.z),
            };
            if (Vector3DistanceSqr(*cameraPos, clamped) > fogSq) continue;
        }
        if (frustum != nullptr &&
            !frustum->intersectsSphere(fc.boundsCenter, fc.boundsRadius)) {
            continue;
        }
        lighting.queueStaticCubeMesh(fc.mesh, SurfaceKind::Metal);
    }
}

void BillboardSystem::drawFaces(const LightingSystem& lighting,
                                const geom::Frustum* frustum,
                                const Vector3& cameraPos,
                                float timeSec) const {
    if (!atlasReady_ || boards_.empty() || !lighting.isReady()) return;

    const float maxRange = LightingSystem::kFogEnd * 1.85f;
    const float maxRangeSq = maxRange * maxRange;
    bool startedBatch = false;

    for (const BoardSign& b : boards_) {
        const float distSq = Vector3DistanceSqr(cameraPos, b.center);
        if (distSq > maxRangeSq) continue;
        const float boundR = std::hypot(b.halfW, b.halfH) + 1.0f;
        if (frustum != nullptr && !frustum->intersectsSphere(b.center, boundR)) continue;

        if (!startedBatch) {
            rlDrawRenderBatchActive();
            lighting.clearNormalMap();
            rlActiveTextureSlot(0);
            rlSetTexture(atlasTexture_.id);
            rlCheckRenderBatchLimit(static_cast<int>(boards_.size()) * 8);
            rlBegin(RL_QUADS);
            startedBatch = true;
        }

        float brightness = 1.0f;
        if (b.flickers) {
            brightness = LightingSystem::flickerLevel(b.flickerSeed, timeSec);
            if (brightness < 0.6f) brightness *= 0.45f;
        }
        const unsigned char r = static_cast<unsigned char>(
            std::clamp(static_cast<float>(b.tint.r) * brightness, 0.0f, 255.0f));
        const unsigned char g = static_cast<unsigned char>(
            std::clamp(static_cast<float>(b.tint.g) * brightness, 0.0f, 255.0f));
        const unsigned char bl = static_cast<unsigned char>(
            std::clamp(static_cast<float>(b.tint.b) * brightness, 0.0f, 255.0f));

        const float u0 = static_cast<float>(b.tileIndex % 4) * 0.25f + 0.004f;
        const float u1 = u0 + 0.25f - 0.008f;
        const float v0 = static_cast<float>(b.tileIndex / 4) * 0.50f + 0.008f;
        const float v1 = v0 + 0.50f - 0.016f;

        const Vector3 rx = Vector3Scale(b.right, b.halfW);
        const Vector3 uy = Vector3Scale(b.up, b.halfH);

        const auto emitSide = [&](const Vector3& c, const Vector3& n, const Vector3& rVec) {
            rlCheckRenderBatchLimit(4);
            rlColor4ub(r, g, bl, 0);
            rlNormal3f(n.x, n.y, n.z);

            const Vector3 blP = Vector3Subtract(Vector3Subtract(c, rVec), uy);
            const Vector3 brP = Vector3Subtract(Vector3Add(c, rVec), uy);
            const Vector3 trP = Vector3Add(Vector3Add(c, rVec), uy);
            const Vector3 tlP = Vector3Add(Vector3Subtract(c, rVec), uy);

            rlTexCoord2f(u0, v1); rlVertex3f(blP.x, blP.y, blP.z);
            rlTexCoord2f(u1, v1); rlVertex3f(brP.x, brP.y, brP.z);
            rlTexCoord2f(u1, v0); rlVertex3f(trP.x, trP.y, trP.z);
            rlTexCoord2f(u0, v0); rlVertex3f(tlP.x, tlP.y, tlP.z);
        };

        emitSide(b.center, b.normal, rx);
        if (b.doubleSided) {
            const Vector3 backCenter = Vector3Subtract(b.center, Vector3Scale(b.normal, 0.48f));
            emitSide(backCenter, Vector3Negate(b.normal), Vector3Negate(rx));
        }
    }

    if (startedBatch) {
        rlEnd();
        rlDrawRenderBatchActive();
        rlActiveTextureSlot(0);
        rlSetTexture(rlGetTextureIdDefault());
    }
}
