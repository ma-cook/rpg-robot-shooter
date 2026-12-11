#include "ui/Reticle.hpp"

namespace {
/** Color scheme (default cyan, red on enemy hit) — JS rgba values. */
constexpr Color kDefaultColor{140, 235, 255, 229};  // rgba(140, 235, 255, 0.9)
constexpr Color kHitColor{255, 64, 64, 242};        // rgba(255, 64, 64, 0.95)
}  // namespace

void Reticle::update(bool hitEnemy) { hitEnemy_ = hitEnemy; }

void Reticle::setFirstPerson(bool isFirstPerson) { firstPerson_ = isFirstPerson; }

void Reticle::draw() const {
    if (!firstPerson_) return;

    const Color color = hitEnemy_ ? kHitColor : kDefaultColor;
    const Vector2 center{static_cast<float>(GetScreenWidth()) * 0.5f,
                         static_cast<float>(GetScreenHeight()) * 0.5f};

    // Center dot (2x2, rounded in the JS with border-radius; a circle here).
    DrawCircleV(center, 1.2f, color);

    // Four ticks: [width, height, centerXOffset, centerYOffset] around the
    // center — up, down, left, right (JS offsets preserved).
    DrawRectangleV(Vector2{center.x - 1.0f, center.y - 16.0f}, Vector2{2.0f, 10.0f}, color);
    DrawRectangleV(Vector2{center.x - 1.0f, center.y + 6.0f}, Vector2{2.0f, 10.0f}, color);
    DrawRectangleV(Vector2{center.x - 16.0f, center.y - 1.0f}, Vector2{10.0f, 2.0f}, color);
    DrawRectangleV(Vector2{center.x + 6.0f, center.y - 1.0f}, Vector2{10.0f, 2.0f}, color);
}
