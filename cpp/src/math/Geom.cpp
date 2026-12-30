#include "math/Geom.hpp"

#include "rlgl.h"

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
    // yaw(y) * roll(z) * pitch(x), so the inverse peels them off in reverse.
    const float rx = origin.x - center.x;
    const float ry = origin.y - center.y;
    const float rz = origin.z - center.z;

    // Fast path for yaw-only boxes (the vast majority of standing building
    // pieces, torsos, and heads): avoids 6 quaternion conversions per test.
    const float cy = std::cos(yaw);
    const float sy = std::sin(yaw);
    float lx = rx * cy - rz * sy;
    float ly = ry;
    float lz = rx * sy + rz * cy;
    float dx = dir.x * cy - dir.z * sy;
    float dy = dir.y;
    float dz = dir.x * sy + dir.z * cy;

    if (roll != 0.0f) {
        const float cr = std::cos(roll);
        const float sr = std::sin(roll);
        const float nx = lx * cr + ly * sr;
        const float ny = -lx * sr + ly * cr;
        lx = nx;
        ly = ny;
        const float ndx = dx * cr + dy * sr;
        const float ndy = -dx * sr + dy * cr;
        dx = ndx;
        dy = ndy;
    }
    if (pitch != 0.0f) {
        const float cp = std::cos(pitch);
        const float sp = std::sin(pitch);
        const float ny = ly * cp + lz * sp;
        const float nz = -ly * sp + lz * cp;
        ly = ny;
        lz = nz;
        const float ndy = dy * cp + dz * sp;
        const float ndz = -dy * sp + dz * cp;
        dy = ndy;
        dz = ndz;
    }
    return rayAabb(Vector3{lx, ly, lz}, Vector3{dx, dy, dz},
                   Vector3{-half.x, -half.y, -half.z},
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

Vector3 worldToLocalXz(float dx, float dz, float yaw) {
    // local->world: x' = lx*cos + lz*sin, z' = -lx*sin + lz*cos (yaw about Y,
    // matching LightingSystem::drawCube and rayObb). Inverse:
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    return Vector3{dx * c - dz * s, 0.0f, dx * s + dz * c};
}

Vector3 localToWorldXz(float lx, float lz, float yaw) {
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    return Vector3{lx * c + lz * s, 0.0f, -lx * s + lz * c};
}

bool pointNearObbXz(const Vector3& point, float margin, const Vector3& center,
                    const Vector3& half, float yaw) {
    const Vector3 local = worldToLocalXz(point.x - center.x, point.z - center.z, yaw);
    return std::fabs(local.x) <= half.x + margin &&
           std::fabs(local.z) <= half.z + margin;
}

bool pushOutCircleObbXz(Vector3& position, float radius, const Vector3& center,
                        const Vector3& half, float yaw) {
    const Vector3 local = worldToLocalXz(position.x - center.x, position.z - center.z, yaw);
    const float hx = half.x + radius;
    const float hz = half.z + radius;
    if (std::fabs(local.x) > hx || std::fabs(local.z) > hz) return false;

    const float penX = hx - std::fabs(local.x);
    const float penZ = hz - std::fabs(local.z);
    float lx = local.x;
    float lz = local.z;
    if (penX < penZ) {
        lx += lx >= 0.0f ? penX : -penX;
    } else {
        lz += lz >= 0.0f ? penZ : -penZ;
    }
    const Vector3 world = localToWorldXz(lx, lz, yaw);
    position.x = center.x + world.x;
    position.z = center.z + world.z;
    return true;
}

}  // namespace geom

// --- Frustum --------------------------------------------------------------------

namespace geom {

Frustum Frustum::fromViewProj(const Matrix& vp) {
    // Gribb-Hartmann: the six clip planes are each matrix row combined with
    // the w row (rows 3 +/- rowN), normalized to unit inward normals.
    // raylib stores matrices column-major: m0..m3 are the first column, so
    // row i is (m[i], m[4+i], m[8+i], m[12+i]).
    const float rows[4][4] = {
        {vp.m0, vp.m4, vp.m8, vp.m12},
        {vp.m1, vp.m5, vp.m9, vp.m13},
        {vp.m2, vp.m6, vp.m10, vp.m14},
        {vp.m3, vp.m7, vp.m11, vp.m15},
    };
    const int rowForPlane[6] = {0, 0, 1, 1, 2, 2};
    const float planeSign[6] = {1.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f};

    Frustum frustum;
    for (int p = 0; p < 6; ++p) {
        const float sign = planeSign[p];
        const float* r = rows[rowForPlane[p]];
        Vector4 plane{rows[3][0] + sign * r[0], rows[3][1] + sign * r[1],
                      rows[3][2] + sign * r[2], rows[3][3] + sign * r[3]};
        const float len = std::sqrt(plane.x * plane.x + plane.y * plane.y +
                                    plane.z * plane.z);
        if (len > 1e-8f) {
            plane.x /= len;
            plane.y /= len;
            plane.z /= len;
            plane.w /= len;
        }
        frustum.planes[p] = plane;
    }
    return frustum;
}

Frustum Frustum::fromCamera(const Camera3D& camera, float aspect) {
    const Matrix view = GetCameraMatrix(camera);
    if (aspect <= 0.0f) {
        aspect = static_cast<float>(std::max(1, GetScreenWidth())) /
                 static_cast<float>(std::max(1, GetScreenHeight()));
    }
    const Matrix projection = MatrixPerspective(
        camera.fovy * DEG2RAD, aspect,
        static_cast<float>(rlGetCullDistanceNear()),
        static_cast<float>(rlGetCullDistanceFar()));
    // raymath's MatrixMultiply(a, b) applies `a` after `b` (column-vector
    // terms), so this yields the view-projection product P * V.
    return fromViewProj(MatrixMultiply(view, projection));
}

bool Frustum::intersectsSphere(const Vector3& center, float radius) const {
    for (const Vector4& plane : planes) {
        const float distance = plane.x * center.x + plane.y * center.y +
                               plane.z * center.z + plane.w;
        if (distance < -radius) return false;
    }
    return true;
}

}  // namespace geom
