/**
 * Geom — the handful of geometric primitives the game needs.
 *
 * The JS original leaned on THREE.Raycaster (triangle-precise raycasts) and
 * hand-rolled circle/AABB push-out in Arena.collide. The C++ port uses box
 * math directly: every piece of level geometry is an axis-aligned box, and
 * the robots are approximated by world-space boxes too, so slab tests replace
 * triangle raycasts entirely — faster and allocation-free.
 */

#pragma once

#include "common.hpp"

namespace geom {

/**
 * Ray vs axis-aligned box (slab method).
 * @param origin ray start
 * @param dir ray direction (need not be normalized; maxDist is in the same
 *        parameterization, i.e. t multiplies dir)
 * @param min box corner (low)
 * @param max box corner (high)
 * @param maxDist maximum hit distance along dir
 * @returns distance along dir to the entry point (0 if the origin is inside),
 *          or -1.0f on miss
 */
float rayAabb(const Vector3& origin, const Vector3& dir, const Vector3& min, const Vector3& max,
              float maxDist);

/**
 * Convenience overload taking a raylib BoundingBox.
 */
float rayAabb(const Vector3& origin, const Vector3& dir, const BoundingBox& box, float maxDist);

/**
 * Ray vs oriented box: transforms the ray into box-local space (yaw around Y,
 * then optional roll around Z, then optional pitch around X) and slab-tests
 * the axis-aligned local box.
 * @param center box center (world)
 * @param half half-extents (local)
 * @param yaw rotation around Y (radians)
 * @param pitch rotation around X applied after yaw (radians)
 * @param maxDist maximum hit distance along dir
 * @param roll rotation around Z applied between yaw and pitch (radians);
 *        used for body swagger roll and lateral leg abduction. Defaults to 0
 *        so existing callers keep the plain yaw+pitch behavior.
 * @returns distance along dir to the hit, or -1.0f on miss
 */
float rayObb(const Vector3& origin, const Vector3& dir, const Vector3& center,
             const Vector3& half, float yaw, float pitch, float maxDist, float roll = 0.0f);

/**
 * Axis-aligned box from a center point and half-extents.
 */
BoundingBox aabbFrom(const Vector3& center, const Vector3& half);

/**
 * Resolve a circle body (on the XZ plane, i.e. Arena.collide) against an
 * axis-aligned box footprint: pushes the position out along the axis of
 * least penetration. Only x/z are touched; y is never modified.
 * @param position robot position (mutated in place)
 * @param radius body radius
 * @param boxMin box corner (low); the y range is ignored
 * @param boxMax box corner (high); the y range is ignored
 * @returns true if the box overlapped the circle (and a pushout happened)
 */
bool pushOutCircleXz(Vector3& position, float radius, const Vector3& boxMin, const Vector3& boxMax);

/**
 * Resolve a circle body (on the XZ plane) against an oriented box footprint
 * (local box x/z half-extents `half`, rotated by `yaw` using the same
 * local->world convention as rayObb/drawCube). Pushes out along the local
 * axis of least penetration. Only x/z are touched.
 * @returns true if the footprint (expanded by radius) overlapped the point.
 */
bool pushOutCircleObbXz(Vector3& position, float radius, const Vector3& center,
                        const Vector3& half, float yaw);

/**
 * True when the XZ point is within `margin` of an oriented box footprint
 * (local half-extents `half`, rotated by `yaw`).
 */
bool pointNearObbXz(const Vector3& point, float margin, const Vector3& center,
                    const Vector3& half, float yaw);

/** Rotate an XZ offset from world into a box's local frame for `yaw`. */
Vector3 worldToLocalXz(float dx, float dz, float yaw);

/** Rotate an XZ offset from a box's local frame into world for `yaw`. */
Vector3 localToWorldXz(float lx, float lz, float yaw);

/**
 * View frustum for render culling (Gribb-Hartmann plane extraction).
 * Each plane stores its inward-facing normal in xyz and the offset in w:
 * a point is inside when dot(n, p) + w >= 0.
 */
struct Frustum {
    Vector4 planes[6]{};

    /** Extract the six culling planes from an arbitrary view-projection matrix (P * V). */
    [[nodiscard]] static Frustum fromViewProj(const Matrix& vp);

    /** Extract the six culling planes from a camera's view-projection. */
    [[nodiscard]] static Frustum fromCamera(const Camera3D& camera, float aspect = 0.0f);

    /** True when a sphere is at least partially inside the frustum. */
    [[nodiscard]] bool intersectsSphere(const Vector3& center, float radius) const;
};

}  // namespace geom
