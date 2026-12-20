# FPS Robot Duel (C++)

A first-person robot arena shooter — native C++ build with [raylib](https://www.raylib.com). New Game is a 1200x1200 survival city with 30 hostile AI robots; Skirmish keeps the 600x600 city with FFA and team matches for up to seven AI robots.

This is a native C++ port of the original Electron + Three.js version: same core systems, one standalone executable. AI robots use tactical state machines with navigation, line-of-sight perception, cover/peek behavior, flanking and anticipatory evasion.

## Prerequisites (Windows)

- **[zig](https://ziglang.org)** on PATH (`zig version` ≥ 0.14) — used as the C++ compiler/linker (`zig c++`)
- **PowerShell 7+** to run the build script

No compiler install needed otherwise: raylib 5.5's prebuilt MinGW-w64 static library is fetched automatically on the first build.

## Getting Started

```powershell
cd cpp
./build.ps1 -Run     # build (incremental) and launch the game
```

First run downloads raylib (~1.6 MB) into `cpp/third_party/raylib/`. Subsequent builds compile only changed files (a changed header rebuilds all objects).

Other flags:

```powershell
./build.ps1 -Clean   # wipe build/ and rebuild from scratch
./build/robot-duel.exe --smoke       # 1v1 self-play verification (exit 0 = pass)
./build/robot-duel.exe --smoke-team  # team friendly-fire + spectator verification
./build/robot-duel.exe --smoke-ffa   # 7-AI free-for-all verification
./build/robot-duel.exe --smoke-survival # 30-AI, 1200x1200 world verification
./build/robot-duel.exe --smoke-combat # building blocking, dash/ram, decay/rubble + flicker checks
./build/robot-duel.exe --smoke-jump  # jump/jumpjet physics + visual capture
./build/robot-duel.exe --smoke-aim   # hip/shoulder-aim gait + visual capture
./build/robot-duel.exe --smoke-dash  # dash/air-dash pose + cooldown checks and capture
./build/robot-duel.exe --smoke-city  # decayed skyline aerial showcase captures
./build/robot-duel.exe --ai-debug    # start with the AI diagnostics overlay on
```

The smoke runs also write `smoke-fp.png`, `smoke-early.png`, `smoke-beam.png` and `smoke-ai-beam.png` to the working directory (raylib strips directories from screenshot names). The jump run writes `smoke-crouch.png` (crouch-walk), `smoke-jump.png` (apex of the ballistic jump) and `smoke-jumpjet.png` (mid-air jet burn). The dash run writes `smoke-dash.png` (mid-dash lunge) and `smoke-dash-air.png` (airborne dash); the aim run writes `smoke-aim-hip.png`, `smoke-aim-step.png`, `smoke-aim-crouch.png` and `smoke-aim-fp-aim.png`. The city run writes `smoke-city-ruin.png` (total-ruin mound in a plaza), `smoke-city-shapes.png` (mixed octagon/half-square/quadrilateral rooftops), `smoke-city-highway.png` (the oval highway over the outer streets) and `smoke-city-overview.png` (aerial view of the whole 600x600 city). Team and FFA runs use a longer simulated window.

A portable `CMakeLists.txt` is also included for toolchains with a full C++20 compiler + raylib (point `RAYLIB_ROOT` at a raylib distribution with `include/` and `lib/`).

## Controls

| Input | Action |
| --- | --- |
| `W` / `A` / `S` / `D` | Move |
| `Space` | Jump; press again in mid-air to ignite the jumpjets (hold to thrust) |
| `C` | Hold to crouch on the ground; crouch-walk at 1/4 speed |
| `Ctrl` | Dash along the held movement direction: 2.5x speed for 1s (ground or air), then a 3s cooldown |
| Mouse | Aim (turn robot) |
| `Shift` | Raise arms from hip-fire to shoulder aim |
| Left Click | Hold to fire lasers (0.2s between volleys, 2 energy per bolt) |
| Right Click | Launch the shoulder rocket (3s cooldown) |
| `V` | Toggle first-person / third-person camera |
| `F3` | Toggle the AI state/path/cover debug overlay |
| Click on window | Acquire mouse lock (needed for mouse aim) |
| `Esc` | Release the mouse / return from Skirmish setup |

## Architecture

```
cpp/src/
  main.cpp                 game shell: menu -> skirmish setup -> match config ->
                           subsystem wiring -> frame loop, shared tactical map,
                           city generation, smoke/debug modes
  core/
    DamageSystem.*         entity registry (robots, building pieces, debris;
                           O(1) alive lookups), part-aware damage routing,
                           shield absorption/recharge
    Input.*                WASD, Space jump/jets, C crouch, Ctrl dash edge,
                           mouse deltas, cursor lock (pointer lock ≈ disabled
                           cursor)
    LaserShot.hpp          payload passed to LaserSystem::fire (per-arm fire flags)
    MatchConfig.hpp        survival/duel/FFA/team modes, AI counts, team assignment
  math/Geom.*              ray/AABB + ray/OBB slab tests, circle/AABB + circle/OBB
                           push-out, footprint proximity helpers
  robot/RobotFactory.*     articulated box rig: split torso (pelvis twist),
                           elbow/knee joints, walk gait, hip-fire/shoulder aim,
                           first-person viewmodel, sectional hit boxes
  player/
    PlayerRobot.*          movement (pelvis faces the move direction), walk
                           cycle, jump/jumpjet physics, crouch, dash + ram
                           damage, sectional health (read directly by the AI)
    CameraController.*     FPS/third-person camera + center-screen aim raycast;
                           standing building pieces block the crosshair
  ai/
    AiTypes.hpp            state enum, self/hostile snapshots, intents, debug data
    AIRobot.*              physical AI: collision, aim/yaw, walk, team-aware fire
    AiTactics.*            game-thread tactical state machine, hostile selection
    TacticalMap.*          shared two-layer A* navigation (1.5m cells in
                           600x600 Skirmish, 3m cells in 1200x1200 Survival;
                           ground layer + elevated highway layer rasterized
                           from deck/ramp surfaces), static LOS (incl. ground
                           rubble and the highway), cover/peek candidates
                           from building footprint edges
  weapons/LaserSystem.*    hitscan-resolved laser bolts vs entities (AABB
                           broadphase) + arena, 5 dmg, routed into the struck
                           body section; 150-unit beam range and a shared
                           robot energy pool (2/bolt, 7/s regen)
  weapons/RocketSystem.*   player shoulder rocket: right-click launch, 60 u/s
                           cruise for 75 units then drag + gravity fall,
                           30 direct / 10 splash in 7 units, 3s cooldown
  world/
    CityLayout.*           deterministic 600x600 city description shared by
                           arena/buildings/highway/spawns: 4 inner + 4 outer
                           6x2 building blocks, 4 single low-rise lots, mixed
                           footprint shapes, road network, grass patches and
                           the oval highway spec (destroyed segments + ramps)
    Arena.*                600x600 ground, roads, grass, boundary walls; batched
                           lit draw + uniform-grid collide() with oriented
                           footprints (ground pieces + 3D side contact for
                           FloorPanel slabs and upright facade pieces; reports
                           the contacted piece for ram damage),
                           floorGroundHeight()/floorUndersideAbove() slab
                           queries and isBlockedXZ()/isBlockedXZAt()
    BuildingFactory.*      extruded-footprint buildings (square / octagon /
                           half-square / half-octagon / quadrilateral, any yaw)
                           with foundations, stairs, pillars, floor/wall/window/
                           door pieces, cladding, roof details and emissive
                           fixtures; decay presets (Weathered / TopFloorLost /
                           TopHalfLost / TotalRuin) cut floors, wear facades
                           and add destructible rubble mounds
    Highway.*              oval raised highway: 96-chord deck + rails on the
                           ring, 4 diagonal T-junction ramps, 4 destroyed
                           sections (ground rubble piles + pillar stubs), all
                           pieces destructible/collapsible; analytic deck/ramp
                           ground-height and deck-ceiling queries
    DebrisSystem.*         tumbling rubble, gravity/bounce, robot-contact despawn
    LightingSystem.*       batched PBR point-light pass with near-black ambient,
                           64-light shader budget and lit material meshes;
                           per-material concrete/metal/default world batches
                           with world-scaled UVs; deterministic occasional-
                           flicker light multiplier
    SurfaceTextures.*      deterministic 256x256 runtime-generated grayscale
                           concrete, pillar-steel and robot-steel textures plus
                           a white fallback (no image assets)
    StreetLightSystem.*    physical pole/arm/housing/lens lamps along the road
                           network; registers 60 warm point lights (kerb offset
                           follows each road's width), half of them flickering
                           occasionally (lens glow follows the light)
  shaders/                 lighting.vs/fs for the PBR point-light pass
  ui/                      MainMenu, SkirmishMenu, HUD (team/FFA status, target
                           diagrams, shield readouts, jumpjet fuel,
                           spectator/winner overlays), Reticle overlays
```

### Match modes

**New Game** starts a survival match against 30 hostile AIs in a 1200x1200 city
with about 400 buildings. **Skirmish** retains the 600x600 city and opens a
setup screen with two modes:

- **FFA**: 1-7 AI robots, each on their own team. The human's death ends the
  match in defeat.
- **Team**: the human plus 0-6 allied AIs against 1-7 enemy AIs, with at most
  7 AIs total. If the human dies while an ally is alive, the camera switches to
  spectator mode and follows the next surviving ally until the team wins, loses,
  or draws.

The skirmish AI cap remains seven; the survival match uses a separate 30-hostile
configuration. Shared collision, navigation, perception, raycast and rendering
optimizations apply to both modes.

Friendly fire is enabled in every mode. Player and allied bolts are blue;
hostile bolts are red. AI target selection ignores teammates; before firing,
each AI checks the authoritative muzzle traces and suppresses any volley that
would hit a living ally, then repositions. Player shots can still damage
teammates.

Intact building pieces - walls, pillars, window glass and doors - stop laser
bolts and take the damage. Destroying a piece leaves a real opening: the next
bolt passes through the gap. Robots also damage the pieces they push into:
walking grinds them down at a rate scaled by movement speed (~36 dps at walk
speed), while a dashing robot obliterates the contacted piece on the first
contact frame — either way a moving robot can open its own firing gap.
Standing still against a piece deals no damage. Upright facade pieces (walls,
window glass, window/door frames, doors, cladding and roof parapets) are
vertical side obstacles over their own height: ground-floor walls block the
robot until rammed/dashed apart, exposed cladding behind a destroyed wall must
also be broken, roof parapets block roof-level robots, and upper-floor facades
only block bodies overlapping their storey. Building
floors are walkable slabs for both the player and AI: robots stand and land on a standing
`FloorPanel` top without pushing or damaging it, can walk across it or fall
off an edge, and can side-ram or dash a slab edge like any other piece.
Jumping or jumpjetting upward into a slab underside from below breaks the slab
immediately (lethal damage through `DamageSystem`, so debris/collapse
listeners fire) and the robot keeps rising through the opening. Fallen rubble
keeps the crumble-when-stepped rule, and AI navigation does not route onto
building floors yet.

### The city & oval highway

The Skirmish arena is a 600x600 walled square described entirely by `makeCityLayout()`
(`CityLayout.*`) so buildings, roads, grass, spawns, navigation and the highway
all agree:

- **Buildings**: 4 inner blocks (6x2 pitch-24 grids centered at `(±82, ±34)`)
  and 4 outer blocks at `(±175, ±230)` — 96 mid/high-rise buildings — plus 4
  single 2-3 floor low-rise lots near the outer lanes, for 100 buildings.
  Footprints mix squares, octagons, half-square/half-octagon composites and
  quadrilateral variants (yaws in 90° steps), extruded into destructible
  foundations/stairs/pillars/floors/facades.
- **Roads**: a central cross avenue (16 wide), team-spawn avenues at `z=±110`,
  an inner ring around the inner blocks, streets through the outer blocks, and
  a perimeter ring inside the walls. Grass patches fill the leftovers.
- **Spawns**: duels start on the central-avenue intersections at `(0, ±70)`;
  team spawns line the `z=±110` avenues; FFA uses an 8-point ring.
- **Oval highway**: a 96-chord elliptical ring (radii 252/160) at deck-top
  9.6 — the height of a 3-storey building — built from destructible pieces
  (deck, guardrails, pillars). Four diagonal T-junction ramps (two outer
  on/off on the NE/SW arcs, two inner on/off on the NW/SE arcs) rise beside
  the deck from ground level, so robots can drive the whole ring. Four
  destroyed sections (~20% of the ring, one per cardinal point) are missing
  deck and rails, leaving ground rubble piles and broken pillar stubs; every
  piece is shootable/rammable and destroying >40% of the standing pillars
  collapses the whole elevated structure (see Collapse below).
- **Navigation**: the AI runs a two-layer 1.5 m grid — ground plus an elevated
  layer rasterized from the standing deck/ramp surfaces, connected at ramp
  bases — so AI robots path up the ramps and fight from the ring.

New Game uses `makeSurvivalCityLayout()`: four translated city districts on a
1200x1200 arena, retaining the existing building density at 400 buildings. It
uses the same destructible building, collision, raycast and AI systems; only
the world configuration and survival match roster differ. Thirty hostile
robots spawn around the perimeter as sentries: each wanders only within a
150-unit radius of its own spawn until it sees or hears the player. The
navigation cell size scales to 3 m to hold the grid near 400x400 cells;
physical collision continues to use the normal fine-resolution spatial grid.

### Decayed city & flickering lights

The skyline is generated with five deterministic decay presets
(`BuildingDecay` in `BuildingFactory.hpp`):

- **Weathered** (72 buildings): full height, but facades lose window units,
  glass panes, wall panels, cladding, doors, fixtures and parts of the parapet
  (per-floor metric loss is capped so the surviving structure stays far below
  the 40% collapse threshold), plus small debris piles at the base.
- **TopFloorLost** (12): the top storey is gone; broken pillar stubs ring the
  slab and the fallen storey is piled as tumbling wreckage on the surviving
  roof, along with base debris piles.
- **TopHalfLost** (12): the upper half of the floors is gone, with a larger roof
  rubble pile and bigger base piles.
- **TotalRuin** (4, one per inner block at the block pattern index 0 — the
  nearest sits ahead-left of the duel spawn at `(-22, -46)`): everything above
  the foundation is gone — only pillar stumps, the foundation slab, a broad
  rubble mound and ground-level debris skirts remain.

Rubble pieces are `PieceType::Rubble` (25 HP): they block movement and AI nav,
stop laser bolts and line-of-sight, and crumble (spawning debris chunks) when
shot, rammed or dashed into. Roof rubble belongs to the top remaining storey
(`floorIndex = floors`), so collapsing that floor drops the pile too. The
default `createBuilding(..., BuildingDecay::None)` keeps the intact layout for
the collapse smoke tests.

Half of the scene's lights flicker occasionally. `LightingSystem::flickerLevel`
is a pure deterministic function of `(seed, time)`: lights stay steady most of
the time, with a short 0.25–1.35 s erratic burst (dim/off and bright steps at
~24 Hz) every 6–14 s. Exactly half of the 60 street lamps and (per building)
half of the wall/roof `LightFixture` pieces are flagged; the point-light shader
multiplier and the emissive lens/fixture glow use the same level, so a failing
lamp dims its lens in step with its light pool.

### Sectional robot health

Every robot tracks six independent health pools (`RobotPart` in `common.hpp`):
**torso** (player and AI 100), **head** 30, **each arm** 40, **each leg** 50.
Lasers deal 5 damage to whichever section they hit:

- **Torso or head destroyed** → the robot is destroyed; the duel ends, while
  skirmish matches continue as long as a teammate remains.
- **Arm destroyed** → the arm shatters into debris chunks, stops being drawn
  and can no longer fire.
- **Leg destroyed** → the leg freezes in a neutral pose and the robot's speed
  halves (one leg 50%, both legs = immobilized; the AI controller reads its
  `speedScale()` directly each frame).

The HUD shows the player as a blocky diagram (bottom-right) plus a target
diagram (top-right) for the AI most recently hit by the player's beams, tinted
green/orange/red/black per section with HP numbers and a shield readout above
it. Ally targets are labeled separately, and team/FFA modes add live
ally/enemy counts at the top center.

### Shields

Every robot carries a robot-wide shield in front of its sectional health: the
player and each AI have **100** shield points. Each laser hit drains the
shield first; any damage left over after the shield breaks carries into the
body section it struck. After **10 seconds without damage**, the shield
recharges at **10 points per second** (10s to refill either robot). Whenever a
shield absorbs damage, the robot's existing piece geometry
flashes with a see-through green translucent overlay (not a surrounding
sphere); overflow hits flash both the shield and the struck section. Buildings
and debris are unshielded.

### Laser energy

Every robot also carries a laser energy pool: **max 50**, regenerating at
**7 per second** with no delay. Each laser bolt fired spends **2 energy** — a
full two-arm volley costs 4 — and a volley fires only the arms it can pay
for (3 energy = one bolt; fewer than 2 = a dry click that spends nothing).
Beams resolve and their bolts fly for at most **150 units**: a bolt that
reaches that range without a hit simply vanishes. The HUD shows the pool as a
cyan `NRG` bar under the shield readout.

### Shoulder rocket

The player carries a shoulder-mounted rocket pod (the AIs do not): a
**right-click** launches a rocket from the pod above the right shoulder along
the crosshair ray. The rocket cruises straight at 60 u/s for **75 units**
(motor burn), then burns out — drag bleeds its momentum while gravity pulls it
down, so it arcs into the ground. Striking a robot, building piece, boundary
wall or the ground detonates it: the directly struck entity takes **30
damage** at the impact point (routed into the struck body section; shields
absorb first), and every *other* damageable within **7 units** of the blast
takes **10** splash damage — the shooter is immune to their own splash. The
pod recharges over **3 seconds** (shown as the `RKT` bar), so it cannot be
spammed. Rocket blasts that destroy building pieces trigger the usual debris
and collapse listeners.

### Jump jets

`Space` is a two-stage movement input. Tapping it on the ground launches a
ballistic jump (1.45-unit apex, 22 u/s² gravity) with a brief launch crouch
pose from that ground press only. Pressing it again while airborne ignites the
jumpjets with no crouch motion; holding `Space` sustains the burn (34 u/s²
thrust against gravity, capped at 8 u/s rise) and releasing stops it. One tank
provides 5 seconds of thrust; after 20 seconds without jetting, fuel refills at
0.25/s (20 seconds to full). The HUD shows the remaining fuel as an orange
`JET` bar that dims while the refill delay runs. Airborne movement still uses
`WASD` for steering.

Holding `C` on the ground keeps the robot crouched; walking while crouched
moves at one quarter of the normal speed (stacked with the leg-damage
multiplier). Crouch is suppressed while airborne, and holding `C` still allows
Space to jump; the crouch resumes on landing if `C` is still held. Releasing
`C` blends back to standing. The AI robots can crouch, jump, jet and dash too, and use them tactically (see Tactical AI).

Leg damage applies to jumping: destroying one leg halves the jump apex and
disables the jumpjets; destroying both legs removes jumping entirely. The
rig layers crouch, air-tuck and landing poses on top of the walk cycle, and
orange flames are drawn under both feet while the jets fire.

### Dash

Hold a movement direction and press `Ctrl` to dash: the robot locks onto that
direction and moves at 2.5x its base speed (30 u/s, still scaled by leg damage)
for one second, on the ground or in mid-air. Steering is ignored until the
dash ends, and Space jumps are suppressed for its duration. A dash spends its
only charge; the charge refills over three seconds once the dash ends, so
consecutive dashes are separated by a 3-second cooldown. A destroyed leg or a
cooling charge blocks the dash. The rig blends into a static crouched lunge —
front leg planted forward with a bent knee, back leg trailing toe-down — while
the pelvis faces the dash direction. The HUD shows the charge as a teal `DASH`
bar that refills during the cooldown. Dashing into building pieces obliterates
them on the first contact frame (see above), so a single dash opens a firing
gap.

### Tactical AI

`AiTactics` runs on a staggered 10 Hz schedule with read-only snapshots of every robot.
It ignores teammates and never reads a hostile through walls: exact target
position/aim is used only while `TacticalMap` reports a clear line of sight;
otherwise the AI navigates to the last-known position. Before any sighting or
gunshot exists it heads for the nearest hostile spawn area, then sweeps around
that point. Every detection channel reaches exactly 75 units: direct line of
sight, the through-wall movement sensor (moving hostiles only - standing
still keeps you hidden), and hostile gunfire audible across the same
distance, which updates the last-known position so hiding after shooting
still draws an investigation. The player's minimap sensor frame shows the
same range. The current target is kept while it remains alive and visible,
with closer hostiles preferred.

- **States**: `Search`, `Advance`, `Engage`, `TakeCover`, `Peek`, `Flank`,
  `Reposition`, `Recharge`.
- **Navigation**: a two-layer A* grid (ground + elevated highway/ramp surfaces)
  with diagonal corner-cutting prevention and line-of-sight path smoothing. The
  600x600 city uses 1.5 m cells; the 1200x1200 world uses 3 m cells to keep the
  grid near 400x400 cells. A* work buffers are reused, and the grid rebuilds
  only when a navigation-affecting structure changes.
- **Cover**: candidates are generated around each building perimeter, filtered
  by walkability, durability and a blocked target line of sight. At cover the AI
  alternates exposed `Peek` windows with hiding; it only fires from cover when
  it actually has a sightline.
- **Flanking**: chooses a reachable point 60–120° off the target's aim
  direction, preferring building cover with a firing line.
- **Ally line of fire**: a teammate between the AI and its target triggers
  `Reposition`. The AI moves to a reachable side-step/backstep with a clear
  line and stays silent while blocked. A final exact muzzle-ray check rejects
  any volley that would strike a living ally, including cases the coarse
  center-line test misses, and feeds that block back into `Reposition`.
- **Evasion**: anticipatory strafing when the target's aim ray is already on
  the AI (shots are hitscan-resolved, so dodging after the trigger pull would
  be pointless).
- **Shields**: low shield/health triggers `TakeCover`; if no usable cover
  exists it retreats in `Recharge` until the shield recovers, then re-engages.
- **Debug**: press `F3` (or run `--ai-debug`) to show the focused AI's team,
  state, path nodes, last-known position, cover/peek/flank points, whether its
  current target is visible and whether its firing line is blocked by an ally.

Each AI's physical body (`AIRobot`) still owns collision (including ram
damage to building pieces), yaw/aim smoothing, walk animation, sectional
health, shields, team ID and the fire callbacks.
Tactical decisions are staggered at 10 Hz while movement and collision remain
full-rate. There is no AI worker thread or shared-memory bridge. Static world
raycasts use the arena spatial grid for AI LOS, camera aim and weapons, and
off-frustum robot rigs are skipped during rendering.

## Porting notes (differences from the JS original)

- **Hit detection**: lasers/aim raycasts test axis-aligned/oriented boxes (robots = torso, head and articulated limb segments) instead of per-triangle mesh raycasts — faster, negligibly different gameplay.
- **First-person viewmodel**: the player rig stays hidden in first person, but the camera-space arm/weapon chain is drawn just in front of the camera and its muzzles are used as bolt origins.
- **Pointer lock** = raylib's disabled cursor; `Esc` releases it (the browser did this automatically).
- **Player fire**: hold left click to keep firing volleys at a fixed 0.2s cooldown (the JS fired one volley per click).
- **Bolts**: each hit is still resolved instantly by the muzzle raycast (damage, AI line-of-fire and smoke tests are unchanged), but the visual is a short glowing bolt that flies from the exact muzzle tip along the resolved ray at 100 u/s — glow + core cylinders with a comet flare at the head — and bursts into a small impact flash where the ray was clipped. A brief muzzle flash marks the barrel the instant each bolt leaves. The earlier static beams hung in the air for 0.22s and trailed behind robots moving at 12 u/s.
- **Lighting (new)**: the C++ build adds a batched PBR point-light pass with near-black ambient fill. Physical street lamps along the road network provide the warm light pools (44 active lights out of a 64-light shader budget); half of the lamps and half of each building's wall/roof fixtures occasionally flicker via a deterministic `(seed, time)` burst pattern, with lens/fixture emissive glow pitched to the same level. Building windows stay emissive geometry without facade point lights. Lit world cubes are submitted through raylib's batch with per-vertex colors, while robots/debris use the same shader with material colors. There are no shadow maps or starfield in this pass. The JS version used simpler Three.js lights. Drivers without the required shader support automatically fall back to raylib's default shader.
- **Surface detail textures (new)**: `SurfaceTextures` generates deterministic 256x256 grayscale detail textures at startup (no image assets) and uploads mipmapped/repeating copies. Cool-gray mottling, aggregate, pores, stains and sparse hairlines cover exactly `WallPanel`, `Foundation`, `FloorPanel` and `RoofEdge`; weathered structural steel covers `Pillar`; finer machined brushed steel covers robot body/accent materials (`FoundationStep`, frames, cladding and other pieces stay untextured). The lighting shader multiplies sampled detail into albedo before PBR lighting; emissive early-out stays before sampling. World cubes get world-scaled face UVs (2.0 concrete, 1.5 metal) and are flushed in concrete/metal/default groups with distinct metallic/roughness settings, then the default texture/material is restored. Robots share the lighting system's metal texture and restore raylib default shader/texture IDs before unloading so shared resources are never released by a rig. Robot PBR defaults use moderate metallic/roughness (0.35/0.52) to keep team colors readable in the dark city while retaining metallic sheen; damage flash, scorch and shield overlay still multiply correctly.
- `BuildingCollapse.js` (StructuralController) was dead code in the JS version and was not ported.
- **Damage pacing changed**: the C++ port originally preserved a JS quirk where the player took double damage per shot (`PlayerRobot::takeDamage` decremented health a second time). Sectional robot health reworked the damage path, and the quirk was removed; laser damage is now 5 per shot in the struck section (half the earlier 10).
- **Shields (new)**: shields are not in the JS version. Every robot starts with a 100-point robot-wide shield that absorbs laser damage before sectional health, overflows into the struck section, and recharges after 10s without damage at 10 points/s for every robot.
- **Jump jets (new)**: the player can jump and boost with a two-stage `Space` input, hold `C` to crouch-walk at 1/4 speed, with fuel/regen limits, leg-damage scaling, dedicated crouch/air/jet rig poses and under-foot flame effects. The launch crouch only plays for a ground Space press; mid-air Space (jumpjet ignition) never crouches. The AI robots run the same jump/crouch mobility through their own physical controller and use it tactically.
- **Dash & ramming (new)**: `Ctrl` plus a movement key dashes at 2.5x speed for 1s on a single charge that refills over a 3s cooldown after the dash ends, grounded or airborne, with a static crouched-lunge rig pose and a HUD cooldown bar. Both the player and the AI dash and deal ram damage to standing building pieces on contact: walking grinds pieces down at a speed-scaled rate (`kRamDamagePerSpeedSecond`), while a dash obliterates the contacted piece on the first contact frame — an intentionally moving robot can open its own firing gaps.
- **AI architecture (new)**: the original worker/`SharedArrayBuffer` loop was replaced by a game-thread tactical AI. The old 64-byte snapshot had no room for velocity, cover, aim or shield state, and the worker could not query arena geometry. Navigation and LOS now need to be authoritative against the live destructible map, so the AI runs in the same update as collision and damage. No locks, no worker thread, no shared state.
- **City redesign (new)**: the 300x300 ten-building city became a 600x600 city
  (4x area) of ~100 buildings with mixed extruded footprints (square, octagon,
  half-square/half-octagon, quadrilateral; 90° yaws), generated by a shared
  deterministic `CityLayout`. The straight raised highway became a 96-chord
  oval ring with four diagonal T-junction ramps and four destroyed sections
  (rubble piles + pillar stubs). Supporting rework: oriented-footprint
  collision behind a uniform spatial grid in `Arena`, a two-layer navigation
  grid (ground + elevated highway rasterized from deck/ramp surfaces with
  rails excluded and ramp bases extended so diagonal lattice crossings always
  exist), O(1) damage-registry lookups, conservative-AABB broadphase in the
  laser raycasts (beam range 200 -> 600 for the larger map), road-width-aware
  streetlamp placement (60 of the 64 shader light budget), cover points
  sampled from actual building footprint edges, and building/LOS broadphase
  against precomputed bounds.
- **Render LOD (new)**: view-frustum culling, building detail tiers by camera distance (Near <60u draws every piece, Mid 60-120u drops small decorations, Far 120-200u keeps structural pieces only), and a silhouette tier beyond 200u that draws one precomputed bounds box only while a building is intact and not pre-decayed. Losing any facade piece at runtime (glass, window/door frames, cladding, walls) drops the box and renders full Near-tier geometry so destroyed pieces are visibly missing; pre-decayed layouts and collapses fall back to Far-tier pieces so missing structural pieces and rubble show as gaps at long range. Window and door frames are hollow (four border bars for both drawing and ray hits) so breaking the glass or door (and any exposed cladding behind it) opens a real see-through hole. The oval highway never uses the silhouette box because its bounds span the whole city. Street-lamp point lights use a distance-based pool (nearest lamps within the shader budget) with farthest-first eviction for dynamic lights.
- **Walkable building floors (new)**: every `FloorPanel` registers in `Arena` as an elevated slab (instead of only the ground-floor panel acting as a ground obstacle). Robots take the higher of the highway surface and `floorGroundHeight()` for support/landing, use a vertical-overlap side pass in `collide()` for ram/dash contacts, and call `floorUndersideAbove()` while rising: a solid jump/jumpjet into a slab underside breaks it at once and does not clamp the climb. Standing, landing and walking on tops never damages slabs; fallen rubble keeps the crumble-on-step rule and AI pathing does not route onto floors.
- **Ram-destructible facades (new)**: `WallPanel`, `WindowGlass`, `WindowFrame`, `DoorFrame`, `Door`, `Cladding` and `RoofEdge` pieces register in `Arena` as upright side obstacles over their own vertical span (thin pieces bypass the ground-footprint sliver filter). A ground robot is held outside a wall and grinds it when walking; glass on the outside of a window breaks before the frame behind it, exposed cladding behind a destroyed wall is a second breakable layer (so no ghost wall sheet remains), and a dash obliterates each contacted facade layer in sequence and passes through the opening — destroyed pieces have `health <= 0`, so `Building::draw` stops rendering them and the hole is visible. Roof parapets block roof-level bodies and can be rammed/dashed apart; upper-floor facades only block bodies overlapping that storey, and ground navigation (`isBlockedXZ`/`TacticalMap::countGroundBlockers`) counts only standing ground-span facades and cladding so paths refresh when they die or collapse.
- **AI smoke coverage**: smoke runs ignore live input and use a fixed 60 Hz step. The duel verifies AI movement and player shield/body damage; team mode also verifies friendly fire and spectator takeover; FFA verifies multi-AI movement and match flow; `--smoke-combat` deterministically covers intact-glass blocking, destroyed-piece openings, AI ally-line repositioning, the exact friendly-fire guard, the dash/ram checks (2.5x speed, 1s duration, 3s cooldown, air dash, jump suppression, destroyed-leg lockout, walk/dash ram damage, and laser pass-through of a rammed gap), walkable floors (landing, walking and jumping on slab tops, walking off edges, side ram, dash smash, jump-through + jumpjet pass-through, real 2-floor roof landing), ram-destructible facades (walking wall grind + block, dash break + nav unblock, glass-before-frame destruction, layered wall-plus-cladding dash and cladding walk-through, upper-floor clearance for ground bodies/nav, real-building wall ram), the decay presets/rubble placement (roof piles, base piles, total ruin, per-floor wear caps), the 100-building city layout distribution, the oval highway (piece counts, destroyed-gap surface queries, ramp geometry, 12-of-28-pillar collapse) and an AI climbing a ramp to chase an elevated player, flicker pattern/selection (half of the street lamps and per-building fixtures, deterministic burst levels), render LOD (frustum culling, tier classification, damage-triggered full-detail fallback for glass/walls, hollow frame ray tests, collapse/decay Far fallbacks, highway Far geometry, light pool and eviction), and runtime surface texture readiness/dimensions, robot texture binding and concrete/metal batch coverage (every smoke mode also asserts generated surface textures are valid and bound to robot rigs); `--smoke-dash` captures the ground and airborne lunge poses; `--smoke-city` captures the decayed skyline and oval highway from four vantages.
- **Speeds**: player and AI both move at 12 u/s (AI was 9.75 before stat equalization; both are +50% over the JS values of 8 / 6.5).
