#include "math/Geom.hpp"

namespace geom {

float rayAabb(const Vector3& origin, const Vector3& dir, const Vector3& min, const Vector3& max,
              float maxDist) {
    const float components[3] = {origin.x, origin.y, origin.z};
    const float dirs[3] = {dir.x, dir.y, dir.z};
    const float mins[3] = {min.x, min.y, min.z};
    const float maxs[3] = {max.x, max.y, max.z};

    float tMin = 0.0f;
    float tMax = maxDist;
    constexpr float kEps = 1e-8f;

    for (int i = 0; i < 3; i++) {
        if (std::fabs(dirs[i]) < kEps) {
            // Ray parallel to the slab pair: inside means the slab can hit.
            if (components[i] < mins[i] || components[i] > maxs[i]) return -1.0f;
        } else {
            const float inv = 1.0f / dirs[i];
            float t1 = (mins[i] - components[i]) * inv;
            float t2 = (maxs[i] - components[i]) * inv;
            if (t1 > t2) {
                const float tmp = t1;
                t1 = t2;
                t2 = tmp;
            }
            if (t1 > tMin) tMin = t1;
            if (t2 < tMax) tMax = t2;
            if (tMin > tMax) return -1.0f;
        }
    }
    return tMin;
}

float rayAabb(const Vector3& origin, const Vector3& dir, const BoundingBox& box, float maxDist) {
    return rayAabb(origin, dir, box.min, box.max, maxDist);
}

float rayObb(const Vector3& origin, const Vector3& dir, const Vector3& center, const Vector3& half,
             float yaw, float pitch, float maxDist, float roll) {
    // World -> local: translate, rotate -yaw around Y, rotate -roll around Z,
    // rotate -pitch around X. The box's local->world orientation is
    // yaw(y) * roll(z) * pitch(x), so the inverse peels them off in reverse
    // (roll between yaw and pitch keeps leg abduction + swagger roll exact).
    const Vector3 rel = Vector3Subtract(origin, center);
    const Vector3 relDeYaw = Vector3RotateByAxisAngle(rel, Vector3{0, 1, 0}, -yaw);
    const Vector3 dirDeYaw = Vector3RotateByAxisAngle(dir, Vector3{0, 1, 0}, -yaw);
    const Vector3 localOrigin = Vector3RotateByAxisAngle(
        Vector3RotateByAxisAngle(relDeYaw, Vector3{0, 0, 1}, -roll), Vector3{1, 0, 0}, -pitch);
    const Vector3 localDir = Vector3RotateByAxisAngle(
        Vector3RotateByAxisAngle(dirDeYaw, Vector3{0, 0, 1}, -roll), Vector3{1, 0, 0}, -pitch);
    return rayAabb(localOrigin, localDir, Vector3{-half.x, -half.y, -half.z},
                   Vector3{half.x, half.y, half.z}, maxDist);
}

BoundingBox aabbFrom(const Vector3& center, const Vector3& half) {
    return BoundingBox{Vector3Subtract(center, half), Vector3Add(center, half)};
}

bool pushOutCircleXz(Vector3& position, float radius, const Vector3& boxMin, const Vector3& boxMax) {
    // Expand the box footprint by the body radius; if the (x,z) point is
    // inside, push out along whichever axis penetrates least.
    const float dx = boxMax.x + radius - position.x;
    if (dx <= 0.0f) return false;
    const float dxNeg = position.x - (boxMin.x - radius);
    if (dxNeg <= 0.0f) return false;
    const float dz = boxMax.z + radius - position.z;
    if (dz <= 0.0f) return false;
    const float dzNeg = position.z - (boxMin.z - radius);
    if (dzNeg <= 0.0f) return false;

    const float penX = std::min(dx, dxNeg);
    const float penZ = std::min(dz, dzNeg);
    if (penX < penZ) {
        position.x += position.x > (boxMin.x + boxMax.x) * 0.5f ? penX : -penX;
    } else {
        position.z += position.z > (boxMin.z + boxMax.z) * 0.5f ? penZ : -penZ;
    }
    return true;
}

}  // namespace geom
