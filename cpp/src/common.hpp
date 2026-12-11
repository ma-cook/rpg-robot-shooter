/**
 * common.hpp — shared includes for the C++ port.
 *
 * Brings in raylib (window/input/2D/3D drawing), raymath (Vector3/Matrix math)
 * and the small set of standard headers the game systems use.
 */

#pragma once

#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

/** Convert a 0xRRGGBB (or 0xAARRGGBB with alpha in the low byte) hex color. */
constexpr Color ColorHex(unsigned int rgb, unsigned char alpha = 255) {
    return Color{
        static_cast<unsigned char>((rgb >> 16) & 0xFF),
        static_cast<unsigned char>((rgb >> 8) & 0xFF),
        static_cast<unsigned char>(rgb & 0xFF),
        alpha,
    };
}
