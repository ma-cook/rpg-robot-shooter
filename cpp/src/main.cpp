#include <chrono>
#include <cstdlib>
#include <future>

#include "game/GameSession.hpp"
#include "tests/SmokeTests.hpp"
#include "ui/IntroCutscene.hpp"
#include "ui/MechSelectMenu.hpp"
#include "ui/StartupLoadingScreen.hpp"

namespace {
void releaseAllProcessCaches() {
    SoundSystem::releaseProcessCache();
    Game::releaseProcessCache();
    CityChunkRenderer::releaseProcessCache();
    BillboardSystem::releaseProcessCache();
    HUD::releaseProcessCache();
    MechLoadout::releaseProcessCache();
    RobotRig::releaseProcessCache();
    LightingSystem::releaseProcessCache();
}
}  // namespace

int main(int argc, char** argv) {
    std::optional<MatchConfig> smokeConfig;
    bool aiDebugArg = false;
    bool combatSmokeArg = false;
    bool panicSmokeArg = false;
    bool jumpSmokeArg = false;
    bool aimSmokeArg = false;
    bool dashSmokeArg = false;
    bool citySmokeArg = false;
    bool survivalSmokeArg = false;
    bool captureIntroArg = false;
    bool smokeStartupArg = false;
    bool profileArg = false;
    bool profileLoadArg = false;
    float renderScaleSetting = 0.85f;
    bool autoRenderScaleSetting = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--smoke") == 0) {
            smokeConfig = MatchConfig::duel();
        } else if (std::strcmp(argv[i], "--smoke-team") == 0) {
            smokeConfig = MatchConfig::team(3, 3);
        } else if (std::strcmp(argv[i], "--smoke-ffa") == 0) {
            smokeConfig = MatchConfig::ffa(kMaxAiRobots);
        } else if (std::strcmp(argv[i], "--smoke-combat") == 0) {
            combatSmokeArg = true;
        } else if (std::strcmp(argv[i], "--smoke-panic") == 0) {
            panicSmokeArg = true;
        } else if (std::strcmp(argv[i], "--smoke-jump") == 0) {
            smokeConfig = MatchConfig::duel();
            jumpSmokeArg = true;
        } else if (std::strcmp(argv[i], "--smoke-aim") == 0) {
            smokeConfig = MatchConfig::duel();
            aimSmokeArg = true;
        } else if (std::strcmp(argv[i], "--smoke-dash") == 0) {
            smokeConfig = MatchConfig::duel();
            dashSmokeArg = true;
        } else if (std::strcmp(argv[i], "--smoke-city") == 0) {
            smokeConfig = MatchConfig::duel();
            citySmokeArg = true;
        } else if (std::strcmp(argv[i], "--smoke-survival") == 0) {
            smokeConfig = MatchConfig::survival();
            survivalSmokeArg = true;
        } else if (std::strcmp(argv[i], "--capture-intro-cutscenes") == 0) {
            captureIntroArg = true;
        } else if (std::strcmp(argv[i], "--smoke-startup") == 0) {
            smokeStartupArg = true;
        } else if (std::strcmp(argv[i], "--ai-debug") == 0) {
            aiDebugArg = true;
        } else if (std::strcmp(argv[i], "--profile") == 0) {
            profileArg = true;
        } else if (std::strcmp(argv[i], "--profile-load") == 0) {
            profileLoadArg = true;
        } else if (std::strcmp(argv[i], "--render-scale") == 0 && i + 1 < argc) {
            float parsed = std::strtof(argv[++i], nullptr);
            if (parsed > 1.0f) parsed *= 0.01f;  // allow e.g. 75 or 0.75
            if (parsed >= 0.50f && parsed <= 1.0f) {
                renderScaleSetting = parsed;
                autoRenderScaleSetting = false;
            }
        }
    }

    SetConfigFlags(FLAG_FULLSCREEN_MODE);
    InitWindow(kWindowWidth, kWindowHeight, "FPS Robot Duel");
    InitAudioDevice();
    // Disable raylib's default ESC-to-close so ESC opens our in-game Main Menu
    // (Save / Load / Quit) and closes sub-menus cleanly.
    SetExitKey(KEY_NULL);
    // Raise near clip from 0.01 -> 0.15 (15x better 24-bit depth precision at
    // distance, eliminating visor/facade z-fighting) and extend far clip past
    // kVisorGlowRange (1200u).
    rlSetClipPlanes(0.15, 1400.0);
    SetTargetFPS(34);

    // Immediately start pure-CPU background prewarm for procedural/CC0 surface
    // textures and .ogg audio clips while the Main Menu / Mech Select renders!
    if (!profileLoadArg) {
        SurfaceTextures::startBackgroundPrewarm();
        SoundSystem::startBackgroundPrewarm();
    }

    if (panicSmokeArg) {
        const bool passed = runAiPanicSmokeTests();
        releaseAllProcessCaches();
        CloseAudioDevice();
        CloseWindow();
        return passed ? 0 : 1;
    }

    if (combatSmokeArg) {
        const bool passed = runCombatSmokeTests() && runAiPanicSmokeTests();
        releaseAllProcessCaches();
        CloseAudioDevice();
        CloseWindow();
        return passed ? 0 : 1;
    }

    if (profileLoadArg) {
        const auto runOneProfile = [](const char* label) {
            const MatchConfig cfg = MatchConfig::survival();
            const double tTotal0 = GetTime();
            const double tLayout0 = GetTime();
            CityLayout layout = Game::makeLayoutForConfig(cfg);
            const double msLayout = (GetTime() - tLayout0) * 1000.0;

            double stageMs[Game::kLoadStageDone]{};
            Game g(cfg, std::move(layout), /*deferredLoad=*/true);
            g.smokeMode = true;
            while (!g.isLoadComplete()) {
                const int st = g.loadStage_;
                const double ts0 = GetTime();
                while (g.loadStage_ == st && !g.isLoadComplete()) {
                    (void)g.stepDeferredLoad(0.0);
                }
                stageMs[st] += (GetTime() - ts0) * 1000.0;
            }
            const double msPreDraw = (GetTime() - tTotal0) * 1000.0;
            const double tDraw0 = GetTime();
            g.draw();
            const double msFirstDraw = (GetTime() - tDraw0) * 1000.0;
            const double tDraw1 = GetTime();
            g.draw();
            const double msSecondDraw = (GetTime() - tDraw1) * 1000.0;
            const double msTotal = (GetTime() - tTotal0) * 1000.0;
            TraceLog(LOG_INFO,
                     "LOAD_PROFILE[%s] total=%.1fms preDraw=%.1fms layout=%.1fms draw1=%.1fms draw2=%.1fms",
                     label, msTotal, msPreDraw, msLayout, msFirstDraw, msSecondDraw);
            TraceLog(LOG_INFO,
                     "LOAD_STAGES[%s] st0=%.1f st1=%.1f st2=%.1f st3=%.1f st4=%.1f st5=%.1f st6=%.1f st7=%.1f st8=%.1f st9=%.1f st10=%.1f st11=%.1f",
                     label, stageMs[0], stageMs[1], stageMs[2], stageMs[3], stageMs[4],
                     stageMs[5], stageMs[6], stageMs[7], stageMs[8], stageMs[9],
                     stageMs[10], stageMs[11]);
        };
        runOneProfile("cold");
        runOneProfile("warm");
        {
            const double t0 = GetTime();
            Game syncG(MatchConfig::survival());
            syncG.smokeMode = true;
            const double msPre = (GetTime() - t0) * 1000.0;
            syncG.draw();
            const double msTotal = (GetTime() - t0) * 1000.0;
            TraceLog(LOG_INFO, "LOAD_PROFILE[sync-warm] total=%.1fms preDraw=%.1fms draw1=%.1fms",
                     msTotal, msPre, msTotal - msPre);
        }
        releaseAllProcessCaches();
        CloseAudioDevice();
        CloseWindow();
        return 0;
    }

    if (captureIntroArg) {
        // Render authentic in-game 3D cutscene stills (SR1 & SR2) inside the actual
        // dark underground Basement Small Robot Factory using the real engine shader,
        // lighting, basement geometry, and RobotRig models.
        CityLayout layout;
        layout.arenaSize = 1200.0f;
        layout.basement = makeCentralBasementSpec();
        LightingSystem ls;
        ls.init();
        Arena arena(layout.arenaSize);
        arena.configureLayout(layout);
        arena.init(&ls);

        const float fy = layout.basement.floorY;  // -24.0f
        const Vector3 robotPos{0.0f, fy, 174.6f};
        const Vector3 deskPos{0.0f, fy, 165.4f};

        // Dark moody in-game basement lighting matching actual gameplay atmosphere:
        //   1. Dim cold overhead gantry bay light above the towering mech
        //   2. Cyan rim glow from the 3 rear fabrication reactor tubes
        //   3. Subtle green-cyan terminal monitor light on the tiny hooded figure & desk
        //   4. Faint low cool bounce on the robot's lower armor/weapons
        //   5. Soft dim back-rim on the tiny hooded figure's hood & cloak shoulders
        ls.registerPointLight(Vector3{0.0f, fy + 12.6f, 173.0f},
                              Vector3{0.55f, 0.72f, 0.88f}, 1.30f, 26.0f, false, 0, true);
        ls.registerPointLight(Vector3{0.0f, fy + 6.4f, 182.8f},
                              Vector3{0.22f, 0.76f, 0.94f}, 1.50f, 20.0f, false, 0, true);
        ls.registerPointLight(Vector3{deskPos.x, fy + 1.40f, deskPos.z + 0.15f},
                              Vector3{0.24f, 0.90f, 0.66f}, 0.90f, 7.0f, false, 0, true);
        ls.registerPointLight(Vector3{-3.4f, fy + 2.6f, 169.8f},
                              Vector3{0.42f, 0.54f, 0.68f}, 0.55f, 14.0f, false, 0, true);
        ls.registerPointLight(Vector3{1.15f, fy + 2.35f, 163.3f},
                              Vector3{0.40f, 0.50f, 0.66f}, 0.50f, 6.2f, false, 0, true);

        const auto drawHoodedOperatorAndDesk = [&]() {
            const Color deskSteel = ColorHex(0x28303b);
            const Color deskTrim  = ColorHex(0x414f62);
            const Color chairCol  = ColorHex(0x1b212a);
            const Color cloakDark = ColorHex(0x232a34);
            const Color cloakMid  = ColorHex(0x313a48);
            const Color hoodEdge  = ColorHex(0x3f4a5c);
            const Color screenBg  = ColorHex(0x071210);
            const Color screenGlow = Color{58, 228, 164, 255};
            const Color cyanGlow   = Color{62, 212, 245, 255};

            const float dx = deskPos.x;
            const float dz = deskPos.z;

            // Heavy dark floor umbilical cables running from the desk straight to the robot's cradle
            for (const float cxOff : {-0.26f, 0.0f, 0.24f}) {
                ls.drawCube(Vector3{dx + cxOff, fy + 0.06f, dz + 4.3f},
                            Vector3{0.10f, 0.08f, 8.2f}, ColorHex(0x161a20), 0.0f,
                            false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            }
            ls.drawCube(Vector3{dx, fy + 0.11f, dz + 4.3f},
                        Vector3{0.04f, 0.04f, 8.0f}, cyanGlow, 0.0f,
                        true, 1.25f, 0.0f, 0.0f, SurfaceKind::Default);

            // Industrial metal computer desk (human scale: ~0.78u tall, 2.25u wide)
            ls.drawCube(Vector3{dx, fy + 0.76f, dz + 0.22f}, Vector3{2.25f, 0.09f, 0.96f},
                        deskTrim, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            for (const float lx : {-1.02f, 1.02f}) {
                ls.drawCube(Vector3{dx + lx, fy + 0.38f, dz + 0.22f},
                            Vector3{0.10f, 0.76f, 0.86f}, deskSteel, 0.0f,
                            false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            }
            // Modesty back panel + side CPU tower under desk
            ls.drawCube(Vector3{dx, fy + 0.44f, dz + 0.64f}, Vector3{2.05f, 0.62f, 0.08f},
                        deskSteel, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            ls.drawCube(Vector3{dx + 0.76f, fy + 0.30f, dz + 0.24f}, Vector3{0.34f, 0.56f, 0.58f},
                        chairCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);

            // Primary widescreen computer monitor + crisp terminal code/progress lines
            ls.drawCube(Vector3{dx, fy + 0.90f, dz + 0.48f}, Vector3{0.18f, 0.22f, 0.14f},
                        chairCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            ls.drawCube(Vector3{dx, fy + 1.24f, dz + 0.46f}, Vector3{1.06f, 0.60f, 0.08f},
                        chairCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            ls.drawCube(Vector3{dx, fy + 1.24f, dz + 0.415f}, Vector3{0.98f, 0.52f, 0.02f},
                        screenBg, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Default);
            ls.drawCube(Vector3{dx - 0.14f, fy + 1.40f, dz + 0.40f}, Vector3{0.56f, 0.026f, 0.015f},
                        screenGlow, 0.0f, true, 1.6f, 0.0f, 0.0f, SurfaceKind::Default);
            ls.drawCube(Vector3{dx - 0.06f, fy + 1.32f, dz + 0.40f}, Vector3{0.72f, 0.022f, 0.015f},
                        cyanGlow, 0.0f, true, 1.35f, 0.0f, 0.0f, SurfaceKind::Default);
            ls.drawCube(Vector3{dx - 0.18f, fy + 1.24f, dz + 0.40f}, Vector3{0.46f, 0.022f, 0.015f},
                        screenGlow, 0.0f, true, 1.45f, 0.0f, 0.0f, SurfaceKind::Default);
            ls.drawCube(Vector3{dx - 0.08f, fy + 1.15f, dz + 0.40f}, Vector3{0.64f, 0.022f, 0.015f},
                        cyanGlow, 0.0f, true, 1.3f, 0.0f, 0.0f, SurfaceKind::Default);
            ls.drawCube(Vector3{dx - 0.02f, fy + 1.06f, dz + 0.40f}, Vector3{0.78f, 0.036f, 0.015f},
                        screenGlow, 0.0f, true, 1.5f, 0.0f, 0.0f, SurfaceKind::Default);

            // Angled side diagnostic monitor (dark screen with crisp cyan readout bars)
            ls.drawCube(Vector3{dx - 0.78f, fy + 1.18f, dz + 0.34f}, Vector3{0.58f, 0.44f, 0.07f},
                        chairCol, 0.32f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            ls.drawCube(Vector3{dx - 0.76f, fy + 1.18f, dz + 0.305f}, Vector3{0.50f, 0.36f, 0.02f},
                        screenBg, 0.32f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Default);
            ls.drawCube(Vector3{dx - 0.75f, fy + 1.26f, dz + 0.292f}, Vector3{0.34f, 0.028f, 0.012f},
                        cyanGlow, 0.32f, true, 1.35f, 0.0f, 0.0f, SurfaceKind::Default);
            ls.drawCube(Vector3{dx - 0.75f, fy + 1.18f, dz + 0.292f}, Vector3{0.26f, 0.024f, 0.012f},
                        screenGlow, 0.32f, true, 1.25f, 0.0f, 0.0f, SurfaceKind::Default);
            ls.drawCube(Vector3{dx - 0.75f, fy + 1.10f, dz + 0.292f}, Vector3{0.38f, 0.024f, 0.012f},
                        cyanGlow, 0.32f, true, 1.15f, 0.0f, 0.0f, SurfaceKind::Default);

            // Keyboard with subtle green-cyan backlit deck
            ls.drawCube(Vector3{dx, fy + 0.82f, dz + 0.05f}, Vector3{0.66f, 0.04f, 0.24f},
                        chairCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            ls.drawCube(Vector3{dx, fy + 0.845f, dz + 0.05f}, Vector3{0.58f, 0.015f, 0.17f},
                        screenGlow, 0.0f, true, 0.90f, 0.0f, 0.0f, SurfaceKind::Default);

            // Low-poly office chair beneath the tiny hooded figure (z = dz - 0.48)
            const float czOp = dz - 0.48f;
            ls.drawCube(Vector3{dx, fy + 0.22f, czOp}, Vector3{0.10f, 0.44f, 0.10f},
                        chairCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            ls.drawCube(Vector3{dx, fy + 0.05f, czOp}, Vector3{0.56f, 0.06f, 0.56f},
                        chairCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            ls.drawCube(Vector3{dx, fy + 0.46f, czOp + 0.04f}, Vector3{0.52f, 0.08f, 0.48f},
                        chairCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            ls.drawCube(Vector3{dx, fy + 0.76f, czOp - 0.20f}, Vector3{0.46f, 0.52f, 0.07f},
                        chairCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);

            // Tiny seated hooded figure seen from behind (total seated height ~1.40u vs 5.9u robot!)
            ls.drawCube(Vector3{dx, fy + 0.56f, czOp + 0.08f}, Vector3{0.46f, 0.26f, 0.42f},
                        cloakDark, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Concrete);
            for (const float legS : {-0.12f, 0.12f}) {
                ls.drawCube(Vector3{dx + legS, fy + 0.24f, czOp + 0.26f},
                            Vector3{0.14f, 0.46f, 0.16f}, cloakDark, 0.0f,
                            false, 1.0f, 0.0f, 0.0f, SurfaceKind::Concrete);
            }
            // Slightly hunched cloaked torso & draped shoulders
            ls.drawCube(Vector3{dx, fy + 0.88f, czOp + 0.06f}, Vector3{0.48f, 0.46f, 0.28f},
                        cloakMid, 0.0f, false, 1.0f, 0.12f, 0.0f, SurfaceKind::Concrete, 0.84f);
            ls.drawCube(Vector3{dx, fy + 1.06f, czOp + 0.10f}, Vector3{0.58f, 0.16f, 0.30f},
                        hoodEdge, 0.0f, false, 1.0f, 0.14f, 0.0f, SurfaceKind::Concrete, 0.78f);
            // Sleeved arms reaching forward onto the desk keyboard
            for (const float armS : {-0.26f, 0.26f}) {
                ls.drawCube(Vector3{dx + armS, fy + 0.94f, czOp + 0.24f},
                            Vector3{0.13f, 0.14f, 0.34f}, cloakDark, -armS * 0.45f,
                            false, 1.0f, 0.28f, 0.0f, SurfaceKind::Concrete);
                ls.drawCube(Vector3{dx + armS * 0.72f, fy + 0.85f, dz + 0.00f},
                            Vector3{0.11f, 0.10f, 0.24f}, cloakMid, -armS * 0.7f,
                            false, 1.0f, 0.05f, 0.0f, SurfaceKind::Concrete);
            }
            // Pointed draped hood covering head from behind
            ls.drawCube(Vector3{dx, fy + 1.24f, czOp + 0.14f}, Vector3{0.34f, 0.30f, 0.32f},
                        hoodEdge, 0.0f, false, 1.0f, 0.08f, 0.0f, SurfaceKind::Concrete, 0.72f);
            ls.drawCube(Vector3{dx, fy + 1.35f, czOp + 0.08f}, Vector3{0.24f, 0.12f, 0.26f},
                        cloakMid, 0.0f, false, 1.0f, -0.22f, 0.0f, SurfaceKind::Concrete, 0.55f);
            ls.drawCube(Vector3{dx, fy + 1.15f, czOp - 0.01f}, Vector3{0.30f, 0.20f, 0.12f},
                        cloakDark, 0.0f, false, 1.0f, 0.26f, 0.0f, SurfaceKind::Concrete, 0.62f);
        };

        const auto captureForMech = [&](RobotClass cls, const char* outPath) {
            RobotRig rig(cls == RobotClass::ScoutSR1 ? scoutSR1Build() : standardBuild());
            if (cls == RobotClass::Standard) {
                rig.setShoulderRockets(true, false);  // Player SR2 right-shoulder rocket pod
            }
            rig.setShader(ls.getShader());
            rig.setMetalTexture(ls.robotMetalTexture(), &ls.robotMetalNormalTexture());
            rig.setWeaponTexture(ls.weaponMetalTexture(), &ls.weaponMetalNormalTexture());
            rig.setVisorColor(kAllyVisorColor);
            rig.position = robotPos;
            rig.yaw = PI;
            rig.pelvisYaw = PI;
            rig.shoulderRocketLoaded = true;
            rig.visible = true;
            rig.hideFace = false;
            rig.aimArmsAt(Vector3{0.0f, fy + 1.8f, 160.0f}, 0.0f);

            Camera3D cam{};
            // Low-angle framing behind & slightly over the tiny seated hooded figure
            // so the full tiny operator + computer desk sit cleanly above the bottom
            // dialogue box while the massive SR1/SR2 robot towers imposing ahead!
            cam.position = Vector3{1.10f, fy + 2.02f, 161.35f};
            cam.target = Vector3{-0.05f, fy + 2.55f, 174.6f};
            cam.up = Vector3{0.0f, 1.0f, 0.0f};
            cam.fovy = 50.0f;
            cam.projection = CAMERA_PERSPECTIVE;
            const float aspect =
                static_cast<float>(GetScreenWidth()) /
                std::max(1.0f, static_cast<float>(GetScreenHeight()));

            for (int f = 0; f < 3; ++f) {
                ls.update(0.016f);
                const geom::Frustum frustum = geom::Frustum::fromCamera(cam, aspect);
                BeginDrawing();
                ClearBackground(kSkyColor);
                BeginMode3D(cam);
                ls.beginLighting(cam, &frustum, GetScreenWidth(), GetScreenHeight());
                arena.draw(&ls, &cam.position, &frustum);
                drawHoodedOperatorAndDesk();
                ls.endWorldPass();
                ls.bindRobotMetalMaterial(kRobotSurfaceMetallic, kRobotSurfaceRoughness,
                                          1.0f, 0.56f);
                rig.draw();
                EndMode3D();
                EndDrawing();
            }
            Image img = LoadImageFromScreen();
            ExportImage(img, outPath);
            UnloadImage(img);
        };

        captureForMech(RobotClass::ScoutSR1, "assets/cutscenes/intro_sr1.png");
        captureForMech(RobotClass::Standard, "assets/cutscenes/intro_sr2.png");

        // Also capture crisp 560x800 portrait renders of the actual in-game SR1 & SR2
        // robots (both stock pistol loadouts and 2H Rifle loadouts) for MechSelectMenu
        // and the [U] MechLoadout menu!
        {
            LightingSystem pLs;
            pLs.init();
            const Vector3 stagePos{0.0f, 0.0f, 0.0f};
            // Clean 3-point dark hangar studio lighting so the shiny dark metallic
            // armor, weapons, visor, and shoulder rocket pop clearly in UI cards.
            pLs.registerPointLight(Vector3{3.6f, 6.4f, 6.2f},
                                   Vector3{0.82f, 0.90f, 1.00f}, 2.15f, 24.0f, false, 0, true);
            pLs.registerPointLight(Vector3{-4.4f, 5.0f, -3.6f},
                                   Vector3{0.34f, 0.80f, 1.00f}, 2.35f, 22.0f, false, 0, true);
            pLs.registerPointLight(Vector3{-3.8f, 2.2f, 5.4f},
                                   Vector3{0.58f, 0.66f, 0.78f}, 1.05f, 18.0f, false, 0, true);

            constexpr int kPortW = 560;
            constexpr int kPortH = 800;
            RenderTexture2D rt = LoadRenderTexture(kPortW, kPortH);
            const float portAspect = static_cast<float>(kPortW) / static_cast<float>(kPortH);

            const auto capturePortrait = [&](RobotClass cls, bool withRifle, const char* outPath) {
                RobotRig rig(cls == RobotClass::ScoutSR1 ? scoutSR1Build() : standardBuild());
                if (cls == RobotClass::ScoutSR1) {
                    rig.setShoulderRockets(false, true);
                    if (withRifle) rig.setEquippedHandWeapons(false, false, true);
                } else {
                    rig.setShoulderRockets(true, false);
                    if (withRifle) rig.setEquippedHandWeapons(false, false, true);
                }
                rig.setShader(pLs.getShader());
                rig.setMetalTexture(pLs.robotMetalTexture(), &pLs.robotMetalNormalTexture());
                rig.setWeaponTexture(pLs.weaponMetalTexture(), &pLs.weaponMetalNormalTexture());
                rig.setVisorColor(kAllyVisorColor);
                rig.position = stagePos;
                // Slight heroic 18-degree turn so weapons, shoulder rocket, wings & depth read clearly.
                const float heroYaw = (cls == RobotClass::ScoutSR1) ? -0.32f : 0.30f;
                rig.yaw = heroYaw;
                rig.pelvisYaw = heroYaw;
                rig.shoulderRocketLoaded = true;
                rig.visible = true;
                rig.hideFace = false;
                rig.aimArmsAt(Vector3{std::sin(heroYaw) * 16.0f, 2.9f, std::cos(heroYaw) * 16.0f},
                              withRifle ? 0.12f : 0.0f);

                Camera3D pCam{};
                pCam.position = Vector3{0.0f, 3.65f, 12.8f};
                pCam.target = Vector3{0.0f, 3.15f, 0.0f};
                pCam.up = Vector3{0.0f, 1.0f, 0.0f};
                pCam.fovy = 38.0f;
                pCam.projection = CAMERA_PERSPECTIVE;
                const geom::Frustum pFrust = geom::Frustum::fromCamera(pCam, portAspect);

                for (int f = 0; f < 2; ++f) {
                    pLs.update(0.016f);
                    BeginTextureMode(rt);
                    ClearBackground(Color{11, 16, 25, 255});
                    BeginMode3D(pCam);
                    pLs.beginLighting(pCam, &pFrust, kPortW, kPortH);
                    // Subtle dark metallic hangar pedestal pad + glowing ring accent under feet
                    pLs.drawCube(Vector3{0.0f, -0.14f, 0.0f}, Vector3{5.8f, 0.28f, 5.8f},
                                 ColorHex(0x202a38), 0.0f, false, 1.0f, 0.0f, 0.0f,
                                 SurfaceKind::Metal, 0.90f);
                    pLs.drawCube(Vector3{0.0f, 0.01f, 0.0f}, Vector3{4.6f, 0.04f, 4.6f},
                                 (cls == RobotClass::ScoutSR1) ? Color{244, 178, 64, 255}
                                                               : Color{84, 188, 255, 255},
                                 0.0f, true, 1.1f, 0.0f, 0.0f, SurfaceKind::Default);
                    pLs.drawCube(Vector3{0.0f, 0.02f, 0.0f}, Vector3{4.25f, 0.05f, 4.25f},
                                 ColorHex(0x161e2a), 0.0f, false, 1.0f, 0.0f, 0.0f,
                                 SurfaceKind::Metal);
                    pLs.endWorldPass();
                    pLs.bindRobotMetalMaterial(kRobotSurfaceMetallic, kRobotSurfaceRoughness,
                                               1.0f, 0.56f);
                    rig.draw();
                    EndMode3D();
                    EndTextureMode();
                }

                Image img = LoadImageFromTexture(rt.texture);
                ImageFlipVertical(&img);
                ExportImage(img, outPath);
                UnloadImage(img);
            };

            capturePortrait(RobotClass::ScoutSR1, false, "assets/ui/mech_sr1.png");
            capturePortrait(RobotClass::Standard, false, "assets/ui/mech_sr2.png");
            capturePortrait(RobotClass::ScoutSR1, true,  "assets/ui/mech_sr1_rifle.png");
            capturePortrait(RobotClass::Standard, true,  "assets/ui/mech_sr2_rifle.png");
            UnloadRenderTexture(rt);
        }

        releaseAllProcessCaches();
        CloseAudioDevice();
        CloseWindow();
        return 0;
    }

    enum class Screen {
        StartupLoading,
        Main,
        MechSelect,
        IntroCutscene,
        Skirmish,
        Game,
    };

    Screen screen = Screen::StartupLoading;
    StartupLoadingScreen startupLoading;
    startupLoading.start();
    MainMenu menu;
    MechSelectMenu mechSelectMenu;
    IntroCutscene introCutscene;
    SkirmishMenu skirmishMenu;
    PauseMenu pauseMenu;
    pauseMenu.setRenderScale(renderScaleSetting, autoRenderScaleSetting);
    MatchConfig activeConfig = MatchConfig::survival();
    std::optional<Game> game;
    std::future<CityLayout> pendingLayoutFuture;
    bool pendingLayoutActive = false;
    int cutsceneFramesDrawn = 0;
    bool shouldQuit = false;
    const bool smoke = smokeConfig.has_value();
    const int smokeStartFrames =
        survivalSmokeArg ? 360
                         : (smoke && !smokeConfig->isDuel() ? kSkirmishSmokeFrames
                                                            : kSmokeFrames);
    int smokeFrames = smokeStartFrames;
    float jumpSmokePeak = 0.0f;
    float jumpjetSmokePeak = 0.0f;
    // --smoke-dash capture metrics (per script phase).
    float dashGroundStartX = 0.0f;
    float dashGroundEndX = 0.0f;
    float dashAirStartX = 0.0f;
    float dashAirEndX = 0.0f;
    float dashGroundBlend = 0.0f;
    float dashSmokeFuel = PlayerRobot::kDashFuelMax;
    // --smoke-aim gait/swagger capture metrics (per script phase).
    float aimHipMaxSway = 0.0f;
    float aimHipMaxRoll = 0.0f;
    float aimStepMaxAbduct = 0.0f;
    float aimStepMaxRoll = 0.0f;
    float aimCrouchMaxAbduct = 0.0f;
    float aimIdleMaxSway = 0.0f;
    int cityShotsTaken = 0;
    // --smoke-survival render/AI LOD capture (taken 0.5s in, robots ~500u out).
    int survivalRigBoxesEarly = -1;
    int survivalDormantEarly = -1;

    if (smoke) {
        activeConfig = *smokeConfig;
        game.emplace(activeConfig);
        game->smokeMode = true;
        game->aiDebug = aiDebugArg;
        game->profileEnabled_ = profileArg;
        game->setRenderScale3D(renderScaleSetting, false);
        screen = Screen::Game;
    }

    const auto loadGameFromSlot = [&](int slotIndex) -> bool {
        GameSaveData data;
        if (!SaveSystem::loadFromSlot(slotIndex, data)) return false;
        activeConfig = data.config;
        game.emplace(activeConfig);
        game->aiDebug = aiDebugArg;
        game->profileEnabled_ = profileArg;
        game->setRenderScale3D(renderScaleSetting, autoRenderScaleSetting);
        game->applySaveData(data);
        pauseMenu.close();
        screen = Screen::Game;
        return true;
    };

    if (smokeStartupArg) {
        bool shotTaken = false;
        int frames = 0;
        while (!WindowShouldClose() && !startupLoading.isDone() && frames < 600) {
            const bool done = startupLoading.update(kSmokeDelta);
            BeginDrawing();
            ClearBackground(kSkyColor);
            startupLoading.draw();
            EndDrawing();
            ++frames;
            if (!shotTaken && frames == 22) {
                TakeScreenshot("smoke-startup-spinner.png");
                shotTaken = true;
            }
            if (done) break;
        }
        const bool ok = startupLoading.isDone() && shotTaken &&
                        SurfaceTextures::isBackgroundPrewarmReady() &&
                        SoundSystem::isBackgroundPrewarmReady();
        TraceLog(LOG_INFO, "startup-spinner-smoke: frames=%d progress=%.2f shot=%d ok=%d",
                 frames, startupLoading.progress(), shotTaken ? 1 : 0, ok ? 1 : 0);
        releaseAllProcessCaches();
        CloseAudioDevice();
        CloseWindow();
        return ok ? 0 : 1;
    }

    while (!WindowShouldClose() && !shouldQuit) {
        if (!smoke && (IsKeyPressed(KEY_F11) ||
                       (IsKeyPressed(KEY_ENTER) &&
                        (IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT))))) {
            ToggleFullscreen();
        }
        if (screen == Screen::StartupLoading) {
            const bool ready = startupLoading.update(std::min(GetFrameTime(), kMaxFrameDelta));
            BeginDrawing();
            ClearBackground(kSkyColor);
            if (ready) {
                menu.draw();
            } else {
                startupLoading.draw();
            }
            EndDrawing();
            if (ready) {
                screen = Screen::Main;
            }
            continue;
        }
        if (screen == Screen::Main) {
            InputManager::updateMenuGamepadCursor(GetFrameTime());
            if (pauseMenu.isOpen()) {
                const PauseMenuResult res = pauseMenu.update();
                if (res.kind == PauseMenuResultKind::LoadSlot) {
                    if (!loadGameFromSlot(res.slotIndex)) {
                        pauseMenu.setStatusMessage("FAILED TO LOAD SLOT");
                    }
                    continue;
                }
                if (res.kind == PauseMenuResultKind::BackToMainMenu) {
                    pauseMenu.close();
                }
            } else {
                const MainMenuAction action = menu.update();
                if (action == MainMenuAction::NewGame) {
                    mechSelectMenu.open(StarterMech::SR2);
                    pauseMenu.close();
                    screen = Screen::MechSelect;
                    // Draw immediately so raylib polls fresh input before
                    // MechSelectMenu::update() runs (prevents New Game click
                    // release from carrying over and skipping SR1/SR2 choice).
                    BeginDrawing();
                    ClearBackground(kSkyColor);
                    mechSelectMenu.draw();
                    EndDrawing();
                    continue;
                }
                if (action == MainMenuAction::LoadGame) {
                    pauseMenu.openLoadOnly();
                    continue;
                }
                if (action == MainMenuAction::Skirmish) {
                    screen = Screen::Skirmish;
                    BeginDrawing();
                    ClearBackground(kSkyColor);
                    skirmishMenu.draw();
                    EndDrawing();
                    continue;
                }
                if (action == MainMenuAction::Quit) {
                    shouldQuit = true;
                    continue;
                }
            }

            BeginDrawing();
            ClearBackground(kSkyColor);
            menu.draw();
            if (pauseMenu.isOpen()) pauseMenu.draw();
            EndDrawing();
            continue;
        }

        if (screen == Screen::MechSelect) {
            InputManager::updateMenuGamepadCursor(GetFrameTime());
            const MechSelectAction action = mechSelectMenu.update();
            if (action == MechSelectAction::Start) {
                activeConfig = mechSelectMenu.config();
                pauseMenu.close();
                if (pendingLayoutActive && pendingLayoutFuture.valid()) {
                    pendingLayoutFuture.wait();
                }
                game.reset();
                // Generate the Survival city layout asynchronously on a worker
                // thread while the intro cutscene plays as a seamless loading screen!
                const MatchConfig layoutCfg = activeConfig;
                pendingLayoutFuture = std::async(std::launch::async, [layoutCfg]() {
                    return Game::makeLayoutForConfig(layoutCfg);
                });
                pendingLayoutActive = true;
                cutsceneFramesDrawn = 0;
                introCutscene.start(activeConfig.starterMech);
                introCutscene.setPostUploadHoldSec(IntroCutscene::kGameplayAlertHoldSec);
                screen = Screen::IntroCutscene;
                BeginDrawing();
                introCutscene.draw();
                EndDrawing();
                ++cutsceneFramesDrawn;
                continue;
            }
            if (action == MechSelectAction::Back) {
                menu = MainMenu{};
                screen = Screen::Main;
                BeginDrawing();
                ClearBackground(kSkyColor);
                menu.draw();
                EndDrawing();
                continue;
            }

            BeginDrawing();
            ClearBackground(kSkyColor);
            mechSelectMenu.draw();
            EndDrawing();
            continue;
        }

        if (screen == Screen::IntroCutscene) {
            // 1. Advance background match loading across cutscene frames so the
            //    world, lighting, audio, bases, factories, and 45 AI robots are
            //    already loaded by the time the upload hits 100% (10.2 years).
            if (cutsceneFramesDrawn >= 2) {
                if (pendingLayoutActive && pendingLayoutFuture.valid() &&
                    pendingLayoutFuture.wait_for(std::chrono::seconds(0)) ==
                        std::future_status::ready) {
                    CityLayout readyLayout = pendingLayoutFuture.get();
                    pendingLayoutActive = false;
                    game.emplace(activeConfig, std::move(readyLayout),
                                 /*deferredLoad=*/true);
                } else if (game && !game->isLoadComplete()) {
                    const double stepBudget =
                        introCutscene.isWaitingForLoad() ? 0.030 : 0.008;
                    (void)game->stepDeferredLoad(stepBudget);
                }
            }

            const bool matchReady =
                !pendingLayoutActive && game.has_value() && game->isLoadComplete();
            const IntroCutsceneAction cutAction =
                introCutscene.update(std::min(GetFrameTime(), kMaxFrameDelta), matchReady);
            if (cutAction == IntroCutsceneAction::Finished) {
                // Safety catch-up in case anything remained unfinalized.
                if (pendingLayoutActive && pendingLayoutFuture.valid()) {
                    CityLayout readyLayout = pendingLayoutFuture.get();
                    pendingLayoutActive = false;
                    game.emplace(activeConfig, std::move(readyLayout),
                                 /*deferredLoad=*/false);
                } else if (!game) {
                    game.emplace(activeConfig);
                } else if (!game->isLoadComplete()) {
                    while (!game->stepDeferredLoad(1.0)) {}
                }
                introCutscene.unload();
                game->aiDebug = aiDebugArg;
                game->profileEnabled_ = profileArg;
                game->setRenderScale3D(renderScaleSetting, autoRenderScaleSetting);
                // Awaken inside the robot in first-person mode upon upload completion
                // and immediately initiate the opening power surge & basement door breach!
                game->cameraController.firstPerson = true;
                game->player.rig.hideFace = true;
                game->cameraController.syncTransformAndAim();
                game->beginOpeningBreachSequence();
                pauseMenu.close();
                screen = Screen::Game;
                continue;
            }

            BeginDrawing();
            introCutscene.draw();
            EndDrawing();
            ++cutsceneFramesDrawn;
            continue;
        }

        if (screen == Screen::Skirmish) {
            InputManager::updateMenuGamepadCursor(GetFrameTime());
            const SkirmishAction action = skirmishMenu.update();
            if (action == SkirmishAction::Start) {
                activeConfig = skirmishMenu.config();
                game.emplace(activeConfig);
                game->aiDebug = aiDebugArg;
                game->profileEnabled_ = profileArg;
                game->setRenderScale3D(renderScaleSetting, autoRenderScaleSetting);
                screen = Screen::Game;
                continue;
            }
            if (action == SkirmishAction::Back) {
                menu = MainMenu{};
                screen = Screen::Main;
                continue;
            }

            BeginDrawing();
            ClearBackground(kSkyColor);
            skirmishMenu.draw();
            EndDrawing();
            continue;
        }

        if (!game) {
            screen = Screen::Main;
            continue;
        }

        // In-game ESC or Xbox Start opens the Pause / Main Menu (Resume, Save, Load, Quit).
        if (!smoke && !game->gameOver) {
            if (pauseMenu.isOpen()) {
                InputManager::updateMenuGamepadCursor(GetFrameTime());
                const PauseMenuResult res = pauseMenu.update();
                if (res.kind == PauseMenuResultKind::CycleRenderScale) {
                    renderScaleSetting = game->cycleRenderScale3D(/*showToast=*/false);
                    autoRenderScaleSetting = game->autoRenderScale();
                    pauseMenu.setRenderScale(renderScaleSetting, autoRenderScaleSetting);
                } else if (res.kind == PauseMenuResultKind::SaveSlot) {
                    const GameSaveData snap = game->captureSaveData();
                    if (SaveSystem::saveToSlot(res.slotIndex, snap)) {
                        pauseMenu.refreshSlots();
                        pauseMenu.setStatusMessage(
                            TextFormat("SAVED TO SLOT %02d", res.slotIndex + 1));
                    } else {
                        pauseMenu.setStatusMessage("SAVE FAILED");
                    }
                } else if (res.kind == PauseMenuResultKind::LoadSlot) {
                    if (!loadGameFromSlot(res.slotIndex)) {
                        pauseMenu.setStatusMessage("FAILED TO LOAD SLOT");
                    }
                    continue;
                } else if (res.kind == PauseMenuResultKind::QuitGame) {
                    shouldQuit = true;
                    continue;
                }
                game->draw(&pauseMenu);
                continue;
            }
            if (InputManager::uiMenuPressed() && !game->repairBays.isModalOpen() &&
                !game->allyFactory.isAnyModalOpen() && !game->isSkirmishAllyMenuOpen() &&
                !game->basementJournal.isModalOpen() &&
                !game->basementStorage.isModalOpen()) {
                if (game->inventory.isContextMenuOpen()) {
                    game->inventory.closeContextMenu();
                } else if (game->mechLoadout.isFactoryTerminalOpen()) {
                    if (game->mechLoadout.isFactoryWarningOpen()) {
                        game->mechLoadout.cancelFactoryWarning();
                    } else if (game->mechLoadout.requestCloseFactoryTerminal()) {
                        game->inventory.setOpen(false);
                    }
                } else if (game->mechLoadout.isOpen()) {
                    game->mechLoadout.setOpen(false);
                    game->inventory.setOpen(false);
                } else if (game->inventory.isOpen()) {
                    game->inventory.setOpen(false);
                } else if (game->worldMap.isOpen()) {
                    game->worldMap.setOpen(false);
                } else {
                    game->input.releasePointerLock();
                    game->soundSystem.stopAllThrusters();
                    pauseMenu.setRenderScale(game->renderScale3D_, game->autoRenderScale());
                    pauseMenu.openPauseMenu();
                    game->draw(&pauseMenu);
                    continue;
                }
            }
        }

        if (!smoke && IsKeyPressed(KEY_F8)) {
            renderScaleSetting = game->cycleRenderScale3D(/*showToast=*/true);
            autoRenderScaleSetting = game->autoRenderScale();
            pauseMenu.setRenderScale(renderScaleSetting, autoRenderScaleSetting);
        }
        if (IsKeyPressed(KEY_F3)) game->aiDebug = !game->aiDebug;

        int smokeElapsed = 0;
        if (smoke) {
            smokeElapsed = smokeStartFrames - smokeFrames;
            if (!jumpSmokeArg && !dashSmokeArg && !aimSmokeArg && !survivalSmokeArg &&
                !game->config.isTeamMode() && !game->config.isFfa()) {
                // Chase the primary AI until well inside the 75-unit detection
                // envelope: a moving player lights up the wandering AI's
                // movement sensor, so closing the gap forces the engagement.
                if (const AIRobot* primary = game->primaryAi()) {
                    const Vector3 toAi =
                        Vector3Subtract(primary->position, game->player.position);
                    const float distance =
                        Vector3Length(Vector3{toAi.x, 0.0f, toAi.z});
                    const bool walking =
                        smokeElapsed < kSmokeFrames - 300 &&
                        distance > kSensorRange * 0.5f;
                    if (walking) {
                        game->cameraController.yaw = std::atan2(toAi.x, toAi.z);
                    }
                    game->input.setMoveState(walking, false, false, false);
                }
            }
            if (jumpSmokeArg) {
                game->cameraController.firstPerson = false;
                const bool crouchEarlier = smokeElapsed >= 20 && smokeElapsed < 56;
                game->input.setCrouchState(crouchEarlier);
                game->input.setMoveState(crouchEarlier, false, false, false);
                const bool jumpEdge = smokeElapsed == 60 || smokeElapsed == 82;
                const bool jumpHeld = smokeElapsed >= 60 && smokeElapsed < 150;
                game->input.setJumpState(jumpEdge, jumpHeld);
            }
            if (dashSmokeArg) {
                // Script: walk west, Ctrl-dash east-to-west along the clear
                // southern corridor, wait out the 3 s dash cooldown, then jump,
                // ignite the jets and dash again mid-air for the air pose
                // capture. Facing west (-X) keeps the path clear of the
                // building rows and the raised highway (x = 44..56).
                game->cameraController.firstPerson = false;
                game->cameraController.yaw = -PI * 0.5f;
                game->input.setMoveState(true, false, false, false);
                const bool dashEdge = (smokeElapsed == 40 || smokeElapsed == 315);
                const bool dashHeld = (smokeElapsed >= 40 && smokeElapsed < 82) ||
                                      (smokeElapsed >= 315 && smokeElapsed < 357);
                game->input.setDashState(dashEdge, dashHeld);
                game->input.setJumpState(smokeElapsed == 285 || smokeElapsed == 305,
                                         smokeElapsed >= 285 && smokeElapsed < 390);
                if (smokeElapsed == 40) dashGroundStartX = game->player.position.x;
                if (smokeElapsed == 100) dashGroundEndX = game->player.position.x;
                if (smokeElapsed == 315) dashAirStartX = game->player.position.x;
                if (smokeElapsed == 375) dashAirEndX = game->player.position.x;
                if (smokeElapsed >= 40 && smokeElapsed < 100) {
                    dashGroundBlend = std::max(dashGroundBlend,
                                               game->player.rig.dashBlend);
                }
                if (smokeElapsed == 335) dashSmokeFuel = game->player.dashFuel();
            }
            if (citySmokeArg) {
                // Script: hold the player at a scripted aerial first-person
                // vantage per phase (re-pinned every frame so it stays aloft).
                const int phase =
                    std::min(smokeElapsed / kCityShotPhaseFrames, kCityShotCount - 1);
                const CityShot& shot = kCityShots[phase];
                game->cameraController.firstPerson = true;
                game->cameraController.yaw = shot.yaw;
                game->cameraController.pitch = shot.pitch;
                const Vector3 eyeBase{shot.position.x, shot.height, shot.position.z};
                game->player.position = eyeBase;
                game->player.rig.position = eyeBase;
                game->player.rig.yaw = shot.yaw;
                game->player.rig.pelvisYaw = shot.yaw;
                game->player.yaw = shot.yaw;
            }
            if (aimSmokeArg) {
                // Script: hip-fire swagger walk (first person, reticle sway),
                // aim side-step strafe (third person), crouch+aim side-step
                // strafe (third person), then idle aim (first person).
                if (smokeElapsed < 90) {
                    game->cameraController.firstPerson = true;
                    game->input.setAimState(false);
                    game->input.setCrouchState(false);
                    game->input.setMoveState(true, false, false, false);
                } else if (smokeElapsed < 180) {
                    game->cameraController.firstPerson = false;
                    game->input.setAimState(true);
                    game->input.setCrouchState(false);
                    game->input.setMoveState(false, false, false, true);
                } else if (smokeElapsed < 270) {
                    game->cameraController.firstPerson = false;
                    game->input.setAimState(true);
                    game->input.setCrouchState(true);
                    game->input.setMoveState(false, false, false, true);
                } else {
                    game->cameraController.firstPerson = true;
                    game->input.setAimState(true);
                    game->input.setCrouchState(false);
                    game->input.setMoveState(false, false, false, false);
                }
            }
        }

        if (!game->gameOver) {
            game->frame(smoke ? kSmokeDelta
                              : std::min(GetFrameTime(), kMaxFrameDelta));
        }
        game->draw();
        if (smoke && survivalSmokeArg && smokeElapsed == 30) {
            survivalRigBoxesEarly = game->lastFrameRigBoxes_;
            survivalDormantEarly = static_cast<int>(std::count_if(
                game->aiRobots.begin(), game->aiRobots.end(),
                [](const std::unique_ptr<AIRobot>& r) { return r->lod() == AiLod::Dormant; }));
        }

        if (smoke) {
            if (jumpSmokeArg) {
                if (smokeElapsed <= 82) {
                    jumpSmokePeak = std::max(jumpSmokePeak, game->player.position.y);
                }
                if (smokeElapsed >= 82) {
                    jumpjetSmokePeak = std::max(jumpjetSmokePeak, game->player.position.y);
                }
                if (smokeElapsed == 45) TakeScreenshot("smoke-crouch.png");
                if (smokeElapsed == 78) TakeScreenshot("smoke-jump.png");
                if (smokeElapsed == 125) TakeScreenshot("smoke-jumpjet.png");
            }
            if (dashSmokeArg) {
                if (smokeElapsed == 70) TakeScreenshot("smoke-dash.png");
                if (smokeElapsed == 335) TakeScreenshot("smoke-dash-air.png");
            }
            if (citySmokeArg) {
                const int phase =
                    std::min(smokeElapsed / kCityShotPhaseFrames, kCityShotCount - 1);
                if (smokeElapsed < kCityShotCount * kCityShotPhaseFrames &&
                    smokeElapsed % kCityShotPhaseFrames == 6) {
                    TakeScreenshot(kCityShots[phase].file);
                    ++cityShotsTaken;
                }
            }
            if (aimSmokeArg) {
                if (smokeElapsed == 60) TakeScreenshot("smoke-aim-hip.png");
                if (smokeElapsed == 160) TakeScreenshot("smoke-aim-step.png");
                if (smokeElapsed == 250) TakeScreenshot("smoke-aim-crouch.png");
                if (smokeElapsed == 320) TakeScreenshot("smoke-aim-fp-aim.png");
                const float swayPx = std::max(
                    std::abs(game->cameraController.aimSwayPixels.x),
                    std::abs(game->cameraController.aimSwayPixels.y));
                const float legZ = std::abs(game->player.rig.legLeftZ) +
                                   std::abs(game->player.rig.legRightZ);
                const float rollAbs = std::abs(game->player.rig.swaggerRoll);
                if (smokeElapsed < 90) {
                    aimHipMaxSway = std::max(aimHipMaxSway, swayPx);
                    aimHipMaxRoll = std::max(aimHipMaxRoll, rollAbs);
                } else if (smokeElapsed < 180) {
                    aimStepMaxAbduct = std::max(aimStepMaxAbduct, legZ);
                    if (smokeElapsed >= 120) {
                        aimStepMaxRoll = std::max(aimStepMaxRoll, rollAbs);
                    }
                } else if (smokeElapsed < 270) {
                    aimCrouchMaxAbduct = std::max(aimCrouchMaxAbduct, legZ);
                } else {
                    aimIdleMaxSway = std::max(aimIdleMaxSway, swayPx);
                }
            }
            if (smokeFrames == smokeStartFrames - kSmokeFriendlyFireDelay &&
                game->config.isTeamMode() && !game->gameOver) {
                if (AIRobot* ally = game->firstLivingAlly()) {
                    // Torso band center — y+2.0 is knee height on a giant.
                    const Vector3 aim = Vector3Add(
                        ally->position,
                        Vector3{0.0f, ally->rig.build().torsoBottomY + 0.5f, 0.0f});
                    game->firePlayerVolley(&aim);
                }
            }
            if (smokeFrames == smokeStartFrames - kSmokeFriendlyFireDelay -
                                   kSmokeSpectatorDeathDelay &&
                game->config.isTeamMode() && !game->gameOver && game->playerAlive() &&
                game->firstLivingAlly() != nullptr) {
                game->damageSystem.applyDamage(game->player, 1.0e6f,
                                               game->player.position, RobotPart::Torso);
                TraceLog(LOG_INFO, "smoke: forced player death for spectator test");
            }

            game->cameraController.firstPerson =
                (smokeFrames == kShotFpFrame + 1 || smokeFrames == kShotFpFrame + 2 ||
                 smokeFrames == kShotFpFrame + 3);
            if (smokeFrames == kShotFpFireFrame && !game->gameOver) {
                game->firePlayerVolley();
            }
            if (smokeFrames == kShotBeamFrame + 4 && !game->gameOver) {
                if (const AIRobot* target = game->primaryAi()) {
                    const Vector3 aim = Vector3Add(
                        target->rig.position,
                        Vector3{0.0f, target->rig.build().torsoBottomY + 0.5f, 0.0f});
                    game->firePlayerVolley(&aim);
                    TraceLog(LOG_INFO,
                             "smoke: forced shot, bolts=%d aim=(%.1f,%.1f,%.1f)",
                             game->laserSystem.boltCount(), aim.x, aim.y, aim.z);
                }
            }
            if (game->smokeAiBeamFrames_ > 0 && --game->smokeAiBeamFrames_ == 0) {
                TakeScreenshot("smoke-ai-beam.png");
                game->smokeAiBeamDone_ = true;
            }
            if (smokeFrames == kShotFpFrame) TakeScreenshot("smoke-fp.png");
            if (smokeFrames == kShotEarlyFrame) TakeScreenshot("smoke-early.png");
            if (smokeFrames == kShotBeamFrame) TakeScreenshot("smoke-beam.png");
            if (citySmokeArg &&
                smokeElapsed >= kCityShotCount * kCityShotPhaseFrames) {
                break;
            }
            if (--smokeFrames <= 0) break;
            continue;
        }

        const HudGameOverAction action = game->hud.consumeGameOverAction();
        if (action == HudGameOverAction::Respawn) {
            game->respawnPlayer();
        } else if (action == HudGameOverAction::Restart) {
            game.emplace(activeConfig);
            game->aiDebug = aiDebugArg;
            game->profileEnabled_ = profileArg;
            game->setRenderScale3D(renderScaleSetting);
        } else if (action == HudGameOverAction::MainMenu) {
            game.reset();
            menu = MainMenu{};
            screen = Screen::Main;
        }
    }

    if (smoke && game) {
        bool anyMoved = false;
        for (size_t i = 0; i < game->aiRobots.size(); ++i) {
            if (Vector3Distance(game->aiRobots[i]->position,
                                game->aiSpawns[i]) > 1.0f) {
                anyMoved = true;
                break;
            }
        }

        const AIRobot* primary = game->primaryAi();
        const bool primaryMoved =
            primary != nullptr && !game->aiSpawns.empty() &&
            Vector3Distance(primary->position, game->aiSpawns.front()) > 1.0f;
        const int aiCount = static_cast<int>(game->aiRobots.size());
        const int aliveAllies =
            (game->playerAlive() ? 1 : 0) + game->aliveAiCount(kPlayerTeam);
        const int aliveEnemies = game->aliveAiCount(kEnemyTeam);
        const float playerHealth = game->damageSystem.getHealth(game->player);
        const float playerShield = game->damageSystem.getShield(game->player);
        const float primaryShield =
            primary != nullptr ? game->damageSystem.getShield(*primary) : 0.0f;
        const float primaryDistance =
            primary != nullptr
                ? distanceXz(primary->position, game->player.position)
                : 0.0f;

        const bool surfaceTextures = surfaceTexturesValid(game->lighting, game->player.rig);
        bool robotTexturesBound = surfaceTextures;
        for (const auto& robot : game->aiRobots) {
            robotTexturesBound =
                robotTexturesBound &&
                robot->rig.usesMetalTexture(game->lighting.robotMetalTexture());
        }

        bool passed = false;
        if (jumpSmokeArg) {
            passed = jumpSmokePeak > 1.30f && jumpSmokePeak < 1.60f &&
                     jumpjetSmokePeak > 3.0f;
        } else if (dashSmokeArg) {
            const float groundDash = std::abs(dashGroundEndX - dashGroundStartX);
            const float airDash = std::abs(dashAirEndX - dashAirStartX);
            passed = groundDash > 19.0f && groundDash < 27.0f &&
                     dashGroundBlend > 0.9f && airDash > 19.0f && airDash < 27.0f &&
                     std::abs(dashSmokeFuel -
                              (PlayerRobot::kDashFuelMax - PlayerRobot::kDashFuelCost)) < 0.08f;
        } else if (citySmokeArg) {
            passed = cityShotsTaken == kCityShotCount;
        } else if (aimSmokeArg) {
            passed = aimHipMaxSway > 3.0f && aimHipMaxRoll > 0.015f &&
                     aimStepMaxAbduct > 0.1f && aimStepMaxRoll < 0.001f &&
                     aimCrouchMaxAbduct > 0.05f && aimIdleMaxSway < 0.5f;
        } else if (game->config.isDuel()) {
            passed = primaryMoved && game->smokePlayerDamaged_;
        } else if (game->config.isTeamMode()) {
            passed = anyMoved && game->smokeFriendlyFire_ && game->smokeSpectatorEntered_;
        } else if (game->config.isSurvival()) {
            bool noHighwayOverlap = true;
            for (const BuildingSpec& spec : game->cityLayout.buildings) {
                if (buildingOverlapsHighway(spec, game->cityLayout.highway, 2.0f)) {
                    noHighwayOverlap = false;
                    break;
                }
            }
            const CentralTowerSpec& ct = game->centralTower.spec();
            const bool landmarkOk =
                game->centralTower.enabled() &&
                ct.floors == 6 &&
                std::abs(ct.floorHeight - WeaponsFactorySystem::kFloorHeight) < 1e-3f &&
                game->centralTower.groundRoomCount() == 3 &&
                game->centralTower.secondFloorRoomCount() == 2;
            bool validSpawns = game->aiRobots.size() == kMaxSurvivalAiRobots &&
                               game->aiSpawns.size() == kMaxSurvivalAiRobots &&
                               std::abs(game->arena.size() - 1200.0f) < 1e-3f &&
                               game->buildings.size() >= 300 &&
                               noHighwayOverlap && landmarkOk &&
                               game->cityLayout.grass.empty();
            for (size_t i = 0; validSpawns && i < game->aiSpawns.size(); ++i) {
                validSpawns = game->tacticalMap.isWalkable(game->aiSpawns[i]) &&
                              distanceXz(game->aiSpawns[i], game->playerSpawn) > 100.0f;
                for (size_t j = 0; validSpawns && j < i; ++j) {
                    validSpawns = distanceXz(game->aiSpawns[i], game->aiSpawns[j]) > 20.0f;
                }
            }
            // The elevated ring must stay reachable on the big map: a nav path
            // has to exist from a ramp base up to its deck merge point (this
            // catches ramp/deck geometry drift on the scaled highway).
            bool rampClimb = false;
            for (const Highway::RampSurface& ramp : game->highway.ramps()) {
                if (ramp.piece == nullptr || ramp.piece->health <= 0.0f) continue;
                const auto base = game->tacticalMap.snapToWalkable(
                    Vector3{ramp.p0.x, 0.0f, ramp.p0.z});
                const auto top = game->tacticalMap.snapToWalkableElevated(
                    Vector3{ramp.p1.x, ramp.h1, ramp.p1.z});
                if (!base || !top) continue;
                std::vector<Vector3> path;
                if (game->tacticalMap.findPath(*base, *top, path) && !path.empty()) {
                    rampClimb = true;
                    break;
                }
            }
            // Spatial LOD sanity: with every robot spawned 470-540u out, the
            // far tier must engage - most robots dormant (slow think,
            // sensor-only) and nothing drawn: past the fog end even the
            // frustum-visible stand-in cubes are culled.
            const bool lodEngaged =
                survivalRigBoxesEarly == 0 && survivalDormantEarly > 10;
            // Street props: all four district groups carry a healthy piece
            // count (paths, markings, rocks, trees, craters, wrecks) and the
            // AI robots wear the red visor paint.
            size_t propPieces = 0;
            for (const Building& props : game->propsBuildings) {
                propPieces += props.pieces.size();
            }
            int titanCount = 0;
            int largeCount = 0;
            int mr1Count = 0;
            int heavyCount = 0;
            int mr3Count = 0;
            int sr3Count = 0;
            int sr2Count = 0;
            int sr1Count = 0;
            for (const auto& bot : game->aiRobots) {
                switch (bot->build().robotClass) {
                    case RobotClass::Titan:     ++titanCount; break;
                    case RobotClass::Large:     ++largeCount; break;
                    case RobotClass::MediumMR1: ++mr1Count; break;
                    case RobotClass::Heavy:     ++heavyCount; break;
                    case RobotClass::MediumMR3: ++mr3Count; break;
                    case RobotClass::SmallSR3:  ++sr3Count; break;
                    case RobotClass::Standard:  ++sr2Count; break;
                    case RobotClass::ScoutSR1:  ++sr1Count; break;
                }
            }
            const bool classMixOk = titanCount == 1 && largeCount == 4 &&
                                    mr1Count == 1 && mr3Count == 1 && sr3Count == 3 &&
                                    sr1Count == 5 && heavyCount > 0 && sr2Count > 0;
            const bool propsPlaced =
                game->propsBuildings.size() >= 4 && propPieces > 400 &&
                game->aiRobots.front()->rig.build().colors.accent != 0x4da3ff;
            TraceLog(LOG_INFO,
                     "survival-smoke-detail: validSpawns=%d rampClimb=%d anyMoved=%d "
                     "lodEngaged=%d propsPlaced=%d (propsBlds=%zu pieces=%zu) classMixOk=%d",
                     validSpawns ? 1 : 0, rampClimb ? 1 : 0, anyMoved ? 1 : 0,
                     lodEngaged ? 1 : 0, propsPlaced ? 1 : 0,
                     game->propsBuildings.size(), propPieces, classMixOk ? 1 : 0);
            passed = validSpawns && rampClimb && anyMoved && lodEngaged &&
                     propsPlaced && classMixOk;
        } else {
            passed = anyMoved;
        }
        passed = passed && robotTexturesBound;
        TraceLog(LOG_INFO, "smoke: surfaceTextures=%d robotTexturesBound=%d",
                 surfaceTextures, robotTexturesBound);

    TraceLog(LOG_INFO,
                 "smoke: mode=%d ai=%d anyMoved=%d friendlyFire=%d spectator=%d "
                 "gameOver=%d playerHurt=%d playerHealth=%.0f playerShield=%.0f "
                 "primaryShield=%.0f primaryDist=%.1f allies=%d enemies=%d",
                 static_cast<int>(game->config.mode), aiCount, anyMoved,
                 game->smokeFriendlyFire_, game->smokeSpectatorEntered_,
                 game->gameOver, game->smokePlayerDamaged_, playerHealth,
                 playerShield, primaryShield, primaryDistance, aliveAllies,
              aliveEnemies);
        if (survivalSmokeArg) {
            TraceLog(LOG_INFO,
                     "survival-smoke: arena=%.0f buildings=%zu ai=%zu spawns=%d "
                     "rigBoxes=%d dormant=%d passed=%d",
                     game->arena.size(), game->buildings.size(), game->aiRobots.size(),
                     game->aiSpawns.size(), survivalRigBoxesEarly,
                     survivalDormantEarly, passed ? 1 : 0);
        }
        if (primary != nullptr) {
            TraceLog(LOG_INFO, "smoke: primaryAiState=%s",
                     aiStateName(primary->debugInfo().state));
        }
        if (jumpSmokeArg) {
            TraceLog(LOG_INFO, "jump-smoke-visual: jumpPeak=%.2f jumpjetPeak=%.2f",
                     jumpSmokePeak, jumpjetSmokePeak);
        }
        if (dashSmokeArg) {
            TraceLog(LOG_INFO,
                     "dash-smoke-visual: groundDash=%.2f groundBlend=%.3f airDash=%.2f "
                     "fuel=%.2f",
                     std::abs(dashGroundEndX - dashGroundStartX), dashGroundBlend,
                     std::abs(dashAirEndX - dashAirStartX), dashSmokeFuel);
        }
        if (citySmokeArg) {
            TraceLog(LOG_INFO, "city-smoke-visual: shots=%d", cityShotsTaken);
        }
        if (aimSmokeArg) {
            TraceLog(LOG_INFO,
                     "aim-smoke-visual: hipSwayPx=%.2f hipRoll=%.4f stepAbduct=%.3f "
                     "stepRoll=%.4f crouchAbduct=%.3f idleSwayPx=%.2f",
                     aimHipMaxSway, aimHipMaxRoll, aimStepMaxAbduct, aimStepMaxRoll,
                     aimCrouchMaxAbduct, aimIdleMaxSway);
        }
        game.reset();  // release GPU & audio resources while contexts are still live
        releaseAllProcessCaches();
        CloseAudioDevice();
        CloseWindow();
        return passed ? 0 : 1;
    }

    if (pendingLayoutActive && pendingLayoutFuture.valid()) {
        pendingLayoutFuture.wait();
    }
    game.reset();
    releaseAllProcessCaches();
    CloseAudioDevice();
    CloseWindow();
    return 0;
}
