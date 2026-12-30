#pragma once

#include <string>

#include "common.hpp"
#include "core/MatchConfig.hpp"

enum class IntroCutsceneAction {
    None,
    Finished,
};

/**
 * New-Game intro cutscene sequence:
 *   1. Scene phase: displays the detailed SR1/SR2 basement factory artwork
 *      showing the hooded figure at the terminal overlooking the chosen mech,
 *      with a bottom dialogue box reading "It is finally time......."
 *   2. Upload phase: cuts to a black terminal screen showing
 *      "upload in progress", a percentage bar reaching 100% in exactly 6.0s
 *      real-time, and "time taken:" accelerating smoothly from hours -> days
 *      -> 10.2 years.
 *   3. Signals Finished so main() launches the match in first-person mode.
 */
class IntroCutscene {
public:
    enum class Phase {
        Scene,
        Uploading,
        Done,
    };

    static constexpr float kUploadDurationSec = 6.0f;
    static constexpr float kSceneAutoAdvanceSec = 5.0f;
    static constexpr float kSceneMinSkipSec = 1.1f;
    static constexpr float kUploadDoneHoldSec = 0.45f;
    static constexpr float kGameplayAlertHoldSec = 2.2f;
    static constexpr float kMemoryCorruptionThreshold = 0.50f;
    static constexpr float kMainPowerStartThreshold = 0.95f;
    static constexpr double kFinalYears = 10.2;
    static constexpr double kHoursPerYear = 365.25 * 24.0;
    static constexpr double kFinalHours = kFinalYears * kHoursPerYear;

    IntroCutscene() = default;
    ~IntroCutscene();

    IntroCutscene(const IntroCutscene&) = delete;
    IntroCutscene& operator=(const IntroCutscene&) = delete;

    void start(StarterMech mech);
    void unload();

    /** Override post-100% PROXIMITY ALERT / POWER SURGE INITIATING display time. */
    void setPostUploadHoldSec(float seconds) {
        doneHoldDurationSec_ = seconds > 0.05f ? seconds : kUploadDoneHoldSec;
    }

    IntroCutsceneAction update(float dt, bool matchReady = true);
    void draw() const;

    // Helpers exposed for automated smoke verification.
    [[nodiscard]] Phase phase() const { return phase_; }
    [[nodiscard]] float uploadProgress() const;
    /** Secondary "MAIN POWER INITIALISING" bar progress (0..1, starts at 95% upload, finishes at 100%). */
    [[nodiscard]] float mainPowerProgress() const;
    /** True from 50% upload onward while the flashing "MEMORY CORRUPTION DETECTED" warning shows. */
    [[nodiscard]] bool memoryCorruptionWarningActive() const;
    /** True from 95% upload until completion while the second loading bar is visible. */
    [[nodiscard]] bool mainPowerInitActive() const;
    /** True once both loading bars finish (100%): bars disappear, PROXIMITY ALERT + POWER SURGE INITIATING show. */
    [[nodiscard]] bool proximityAlertActive() const;
    [[nodiscard]] double simulatedHours() const;
    [[nodiscard]] std::string formattedTimeTaken() const;
    [[nodiscard]] bool hasArtworkTexture() const { return artwork_.id != 0; }
    [[nodiscard]] bool isWaitingForLoad() const { return waitingForLoad_; }
    void advanceToUpload();

    [[nodiscard]] static double simulatedHoursForProgress(float progress);
    [[nodiscard]] static std::string formatElapsedHours(double hours, float progress);

private:
    static Texture2D loadArtworkTexture(StarterMech mech);

    StarterMech mech_ = StarterMech::SR2;
    Phase phase_ = Phase::Scene;
    float sceneElapsed_ = 0.0f;
    float uploadElapsed_ = 0.0f;
    float doneHoldElapsed_ = 0.0f;
    float doneHoldDurationSec_ = kUploadDoneHoldSec;
    bool waitingForLoad_ = false;
    Texture2D artwork_{};
};
