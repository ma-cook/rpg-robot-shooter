/**
 * SmokeTests — isolated automated regression & visual verification suites
 * invoked via `--smoke-combat`.
 */

#pragma once

/** Run all deterministic combat, world, RPG, and Military Base smoke tests. */
bool runCombatSmokeTests();

/** Run New Game AI shield-break panic state smoke tests. */
bool runAiPanicSmokeTests();
