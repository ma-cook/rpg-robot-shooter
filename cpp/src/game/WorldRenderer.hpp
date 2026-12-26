/**
 * WorldRenderer — dedicated 3D/2D frame renderer for an active Game session.
 *
 * Rendering architecture for locked 60 FPS at 1920x1080:
 *   1. Spatial-grid building query + front-to-back sorting of opaque buildings
 *      within fog range (hardware Early-Z rejects occluded back walls).
 *   2. Surface-grouped static mesh flushing (<= 7 PBR/normal-map state binds
 *      across all cached buildings, props, highway, military base, and lamps).
 *   3. Ground-last Early-Z pass: Arena ground/roads/sidewalks draw AFTER
 *      foreground buildings/structures so occluded ground pixels skip PBR.
 *   4. Squared-distance robot LOD & fog culling, additive effects, and 2D HUD.
 */

#pragma once

struct Game;
class PauseMenu;

namespace worldRenderer {

/** Render one complete 3D + effects + 2D HUD/overlay frame for `game`. */
void drawFrame(Game& game, const PauseMenu* overlayMenu = nullptr);

}  // namespace worldRenderer
