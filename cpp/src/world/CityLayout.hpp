/**
 * CityLayout — deterministic description of the 600x600 city battlefield.
 *
 * Shared by the arena (roads/grass), main (building creation + spawns) and
 * the raised highway builder. Keeping the layout data in one place means
 * gameplay, navigation and smoke tests agree on where every block, road,
 * spawn and highway ramp sits.
 */

#pragma once

#include "common.hpp"
#include "world/BuildingFactory.hpp"

/** Ground road strip (same fields as Arena::RoadSegment). */
struct CityRoad {
    Vector3 center{};
    Vector3 half{};  // half extents on x/z; y is the thin slab half-height
    float yaw = 0.0f;
};

/** Grass patch drawn flat on the ground. */
struct CityGrassPatch {
    Vector3 center{};
    Vector3 half{};
};

/** One on/off ramp attached to the oval highway. */
struct HighwayRampSpec {
    /** Angle on the oval where the ramp merges with the deck (radians). */
    float angle = 0.0f;
    /** +1 = outer side of the oval, -1 = inner side. */
    int side = 1;
    float width = 7.5f;
    /** Lateral offset from the oval centerline at the ground base. */
    float startLateral = 12.75f;
    /**
     * Lateral offset at the deck merge. 9.75 puts the slab's inner edge
     * exactly on the deck edge (12.75 - 3 * smoothstep - 3.75 >= 6.0 for all
     * t), so the ramp rises BESIDE the deck — like the legacy straight
     * highway's T-junction ramps — and never underlaps it (an underlapping
     * ramp breaks the nav grid: its cells sit below the deck surface).
     */
    float mergeLateral = 9.75f;
    /** Arc length along the oval centerline from ground to deck. */
    float arcLength = 60.0f;
    int segments = 16;
};

/** Oval highway specification. */
struct HighwaySpec {
    Vector3 center{};
    float radiusX = 252.0f;
    float radiusZ = 160.0f;
    float deckWidth = 12.0f;
    float deckTop = 9.6f;
    float deckThickness = 1.0f;
    float railHeight = 0.8f;
    float railThickness = 0.7f;
    float pillarSize = 1.5f;
    int segmentCount = 96;
    /** Indices of destroyed deck segments (rubble gaps). */
    std::vector<int> destroyedSegments;
    std::vector<HighwayRampSpec> ramps;
};

/** Complete deterministic city description. */
struct CityLayout {
    static constexpr float kArenaSize = 600.0f;

    std::vector<BuildingSpec> buildings;
    std::vector<CityRoad> roads;
    std::vector<CityGrassPatch> grass;
    HighwaySpec highway;

    Vector3 duelPlayerSpawn{};
    Vector3 duelOpponentSpawn{};
    /** Second new-game opponent (heavy bird robot + smaller standard robot). */
    Vector3 duelOpponentSpawn2{};
    /** Up to 7 south-team positions (index 0 = player). */
    std::vector<Vector3> teamSouthSpawns;
    /** Up to 7 north-team positions (index 0 = first enemy). */
    std::vector<Vector3> teamNorthSpawns;
    /** 8 FFA ring positions (index 0 = player). */
    std::vector<Vector3> ffaSpawns;
};

/** Destroyed segment indices: four cardinal clusters totaling ~20% of the ring. */
std::vector<int> makeHighwayDestroyedSegments(int segmentCount);

/** Default oval highway: deck, rails, pillars and four diagonal ramps. */
HighwaySpec makeOvalHighwaySpec();

/** Build the full deterministic city layout. */
CityLayout makeCityLayout();
