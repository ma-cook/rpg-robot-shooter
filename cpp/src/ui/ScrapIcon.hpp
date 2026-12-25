/**
 * ScrapIcon — crisp procedural 2D vector icon for Scrap Metal.
 *
 * Used across the Inventory panel and Repair Bay overlays instead of verbose
 * "Scrap Metal" text. Renders a layered sheared-steel armor plate + notched
 * girder bracket + hex rivets with warm oxidized bronze-steel highlights.
 */

#pragma once

#include <algorithm>
#include <cmath>

#include "common.hpp"

namespace ui {

inline void drawScrapMetalIcon(float x, float y, float size, Color tint = WHITE) {
    const float s = std::max(10.0f, size);
    const float tintAlpha = static_cast<float>(tint.a) / 255.0f;
    auto shade = [&](unsigned char r, unsigned char g, unsigned char b,
                     unsigned char a = 255) -> Color {
        return Color{
            static_cast<unsigned char>((static_cast<int>(r) * tint.r) / 255),
            static_cast<unsigned char>((static_cast<int>(g) * tint.g) / 255),
            static_cast<unsigned char>((static_cast<int>(b) * tint.b) / 255),
            static_cast<unsigned char>(std::clamp(a * tintAlpha, 0.0f, 255.0f)),
        };
    };

    const Color darkSteel = shade(82, 92, 108);
    const Color midSteel = shade(146, 158, 174);
    const Color warmBronze = shade(226, 168, 84);
    const Color rustShadow = shade(142, 92, 46);
    const Color brightRim = shade(248, 224, 170);
    const Color boltCore = shade(44, 52, 64);

    // 1. Rear angled steel girder / scrap strut peeking out behind the plate.
    const Vector2 g0{x + s * 0.10f, y + s * 0.24f};
    const Vector2 g1{x + s * 0.68f, y + s * 0.06f};
    const Vector2 g2{x + s * 0.78f, y + s * 0.26f};
    const Vector2 g3{x + s * 0.18f, y + s * 0.44f};
    DrawTriangle(g0, g3, g2, darkSteel);
    DrawTriangle(g0, g2, g1, midSteel);
    DrawLineEx(g0, g1, std::max(1.0f, s * 0.055f), brightRim);
    DrawLineEx(g1, g2, std::max(1.0f, s * 0.05f), midSteel);

    // 2. Main sheared bronze-steel scrap armor plate (beveled + jagged tear on right).
    const Vector2 pTL{x + s * 0.12f, y + s * 0.34f};
    const Vector2 pTopMid{x + s * 0.76f, y + s * 0.30f};
    const Vector2 pTearTop{x + s * 0.90f, y + s * 0.44f};
    const Vector2 pNotch{x + s * 0.78f, y + s * 0.56f};
    const Vector2 pTearBot{x + s * 0.92f, y + s * 0.72f};
    const Vector2 pBR{x + s * 0.76f, y + s * 0.88f};
    const Vector2 pBL{x + s * 0.14f, y + s * 0.88f};
    const Vector2 pMid{x + s * 0.48f, y + s * 0.60f};

    // Fill plate via fan around interior point pMid (CCW in screen coords).
    DrawTriangle(pMid, pTopMid, pTL, warmBronze);
    DrawTriangle(pMid, pTearTop, pTopMid, warmBronze);
    DrawTriangle(pMid, pNotch, pTearTop, rustShadow);
    DrawTriangle(pMid, pTearBot, pNotch, warmBronze);
    DrawTriangle(pMid, pBR, pTearBot, rustShadow);
    DrawTriangle(pMid, pBL, pBR, rustShadow);
    DrawTriangle(pMid, pTL, pBL, warmBronze);

    // Diagonal metallic highlight stripe across the upper-left face.
    const Vector2 h0{x + s * 0.22f, y + s * 0.42f};
    const Vector2 h1{x + s * 0.62f, y + s * 0.38f};
    const Vector2 h2{x + s * 0.44f, y + s * 0.58f};
    const Vector2 h3{x + s * 0.18f, y + s * 0.60f};
    DrawTriangle(h0, h3, h2, Fade(brightRim, 0.32f));
    DrawTriangle(h0, h2, h1, Fade(brightRim, 0.42f));

    // Inner reinforcement rib / weld seam.
    DrawLineEx(Vector2{x + s * 0.24f, y + s * 0.70f},
               Vector2{x + s * 0.72f, y + s * 0.68f},
               std::max(1.2f, s * 0.075f), darkSteel);
    DrawLineEx(Vector2{x + s * 0.24f, y + s * 0.68f},
               Vector2{x + s * 0.70f, y + s * 0.66f},
               std::max(1.0f, s * 0.045f), brightRim);

    // Crisp outer perimeter outline.
    const float rimW = std::max(1.1f, s * 0.06f);
    DrawLineEx(pTL, pTopMid, rimW, brightRim);
    DrawLineEx(pTopMid, pTearTop, rimW, brightRim);
    DrawLineEx(pTearTop, pNotch, rimW, warmBronze);
    DrawLineEx(pNotch, pTearBot, rimW, brightRim);
    DrawLineEx(pTearBot, pBR, rimW, rustShadow);
    DrawLineEx(pBR, pBL, rimW, rustShadow);
    DrawLineEx(pBL, pTL, rimW, brightRim);

    // 3. Three industrial hex rivets / bolts on the plate corners.
    const float boltR = std::max(1.1f, s * 0.058f);
    const Vector2 bolts[3] = {
        {x + s * 0.25f, y + s * 0.46f},
        {x + s * 0.26f, y + s * 0.78f},
        {x + s * 0.66f, y + s * 0.78f},
    };
    for (const Vector2& b : bolts) {
        DrawCircleV(b, boltR * 1.25f, boltCore);
        DrawCircleV(b, boltR * 0.72f, brightRim);
    }

    // 4. Tiny floating scrap nut/gear accent on bottom-right corner.
    const Vector2 gearC{x + s * 0.80f, y + s * 0.22f};
    DrawCircleV(gearC, std::max(1.4f, s * 0.09f), midSteel);
    DrawCircleV(gearC, std::max(0.8f, s * 0.042f), boltCore);
}

/** Crisp 2D vector icon for a Laser Pistol (1-handed sidearm). */
inline void drawPistolIcon(float x, float y, float size, Color tint = WHITE) {
    const float s = std::max(12.0f, size);
    const Color body = Color{
        static_cast<unsigned char>((175 * tint.r) / 255),
        static_cast<unsigned char>((194 * tint.g) / 255),
        static_cast<unsigned char>((214 * tint.b) / 255), tint.a};
    const Color dark = Color{
        static_cast<unsigned char>((62 * tint.r) / 255),
        static_cast<unsigned char>((74 * tint.g) / 255),
        static_cast<unsigned char>((90 * tint.b) / 255), tint.a};
    const Color accent = Color{
        static_cast<unsigned char>((102 * tint.r) / 255),
        static_cast<unsigned char>((218 * tint.g) / 255),
        static_cast<unsigned char>((255 * tint.b) / 255), tint.a};

    // Upper receiver & barrel pointing right.
    DrawRectangleRec(Rectangle{x + s * 0.14f, y + s * 0.26f, s * 0.68f, s * 0.22f}, body);
    DrawRectangleLinesEx(Rectangle{x + s * 0.14f, y + s * 0.26f, s * 0.68f, s * 0.22f}, 1.0f, accent);
    // Muzzle tip & energy core slit.
    DrawRectangleRec(Rectangle{x + s * 0.80f, y + s * 0.30f, s * 0.12f, s * 0.14f}, dark);
    DrawLineEx(Vector2{x + s * 0.24f, y + s * 0.37f},
               Vector2{x + s * 0.72f, y + s * 0.37f}, std::max(1.5f, s * 0.07f), accent);
    // Angled grip handle.
    DrawRectanglePro(Rectangle{x + s * 0.30f, y + s * 0.62f, s * 0.20f, s * 0.34f},
                     Vector2{s * 0.10f, s * 0.17f}, 14.0f, dark);
    DrawRectangleRec(Rectangle{x + s * 0.42f, y + s * 0.48f, s * 0.16f, s * 0.10f}, dark);
}

/** Crisp 2D vector icon for a Two-Handed Laser Rifle. */
inline void drawRifleIcon(float x, float y, float size, Color tint = WHITE) {
    const float s = std::max(12.0f, size);
    const Color body = Color{
        static_cast<unsigned char>((142 * tint.r) / 255),
        static_cast<unsigned char>((166 * tint.g) / 255),
        static_cast<unsigned char>((192 * tint.b) / 255), tint.a};
    const Color dark = Color{
        static_cast<unsigned char>((54 * tint.r) / 255),
        static_cast<unsigned char>((64 * tint.g) / 255),
        static_cast<unsigned char>((80 * tint.b) / 255), tint.a};
    const Color accent = Color{
        static_cast<unsigned char>((255 * tint.r) / 255),
        static_cast<unsigned char>((162 * tint.g) / 255),
        static_cast<unsigned char>((68 * tint.b) / 255), tint.a};

    // Stock + main railgun body + long twin barrel spanning diagonally/horizontally.
    DrawRectangleRec(Rectangle{x + s * 0.06f, y + s * 0.44f, s * 0.22f, s * 0.22f}, dark);
    DrawRectangleRec(Rectangle{x + s * 0.24f, y + s * 0.36f, s * 0.46f, s * 0.22f}, body);
    DrawRectangleLinesEx(Rectangle{x + s * 0.24f, y + s * 0.36f, s * 0.46f, s * 0.22f}, 1.0f, accent);
    // Long accelerator rail barrel & muzzle brake.
    DrawRectangleRec(Rectangle{x + s * 0.68f, y + s * 0.39f, s * 0.24f, s * 0.12f}, dark);
    DrawRectangleRec(Rectangle{x + s * 0.88f, y + s * 0.36f, s * 0.08f, s * 0.18f}, accent);
    // Top scope & glowing coil rail.
    DrawRectangleRec(Rectangle{x + s * 0.34f, y + s * 0.24f, s * 0.24f, s * 0.10f}, dark);
    DrawLineEx(Vector2{x + s * 0.28f, y + s * 0.46f},
               Vector2{x + s * 0.86f, y + s * 0.46f}, std::max(1.4f, s * 0.06f), accent);
    // Pistol grip + foregrip.
    DrawRectangleRec(Rectangle{x + s * 0.32f, y + s * 0.58f, s * 0.11f, s * 0.22f}, dark);
    DrawRectangleRec(Rectangle{x + s * 0.56f, y + s * 0.58f, s * 0.09f, s * 0.16f}, dark);
}

/** Crisp 2D vector icon for a Shoulder-Mounted Rocket Pod. */
inline void drawRocketPodIcon(float x, float y, float size, Color tint = WHITE) {
    const float s = std::max(12.0f, size);
    const Color body = Color{
        static_cast<unsigned char>((146 * tint.r) / 255),
        static_cast<unsigned char>((160 * tint.g) / 255),
        static_cast<unsigned char>((178 * tint.b) / 255), tint.a};
    const Color dark = Color{
        static_cast<unsigned char>((56 * tint.r) / 255),
        static_cast<unsigned char>((64 * tint.g) / 255),
        static_cast<unsigned char>((76 * tint.b) / 255), tint.a};
    const Color warhead = Color{
        static_cast<unsigned char>((248 * tint.r) / 255),
        static_cast<unsigned char>((112 * tint.g) / 255),
        static_cast<unsigned char>((64 * tint.b) / 255), tint.a};

    // Pod housing + rear exhaust cone.
    DrawRectangleRec(Rectangle{x + s * 0.16f, y + s * 0.28f, s * 0.52f, s * 0.38f}, body);
    DrawRectangleLinesEx(Rectangle{x + s * 0.16f, y + s * 0.28f, s * 0.52f, s * 0.38f}, 1.0f, warhead);
    DrawRectangleRec(Rectangle{x + s * 0.06f, y + s * 0.34f, s * 0.10f, s * 0.26f}, dark);
    // Forward launch nozzle & protruding rocket warhead nosecone.
    DrawRectangleRec(Rectangle{x + s * 0.68f, y + s * 0.32f, s * 0.12f, s * 0.30f}, dark);
    DrawTriangle(Vector2{x + s * 0.94f, y + s * 0.47f},
                 Vector2{x + s * 0.78f, y + s * 0.33f},
                 Vector2{x + s * 0.78f, y + s * 0.61f}, warhead);
    // Mounting pylon underneath.
    DrawRectangleRec(Rectangle{x + s * 0.34f, y + s * 0.66f, s * 0.18f, s * 0.20f}, dark);
}

}  // namespace ui
