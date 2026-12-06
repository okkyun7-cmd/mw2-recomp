// The shares of its width the 3D scene is drawn at and the steps a run goes
// through (runtime/scene_share.h): what MW2_SCENE_SHARE, MW2_SCENE_FLOOR and
// MW2_SCENE_CEILING ask for, which the Android app's Resolution scale gives on
// a Mali (docs/switches.md). The renderer's stepper reads the same table.
#include "scene_share.h"

#include <cstdio>
#include <string>

namespace
{
    int g_failures = 0;

    void Check(bool ok, const std::string& what)
    {
        if (ok) return;
        g_failures++;
        std::printf("FAILED: %s\n", what.c_str());
    }

    void Steps(uint64_t floor, uint32_t ceiling, uint32_t top, uint32_t levels, const char* what)
    {
        const scene_share::Steps got = scene_share::Plan(floor, ceiling);
        Check(got.top == top && got.levels == levels,
              std::string(what) + ": floor " + std::to_string(floor) + ", ceiling " + std::to_string(ceiling) +
                  " gave top " + std::to_string(got.top) + " of " + std::to_string(got.levels) + ", wanted " +
                  std::to_string(top) + " of " + std::to_string(levels));
    }
}

int main()
{
    // The table, as whole percents: no step is 1 short of its name.
    const uint32_t wanted[] = { 100, 92, 84, 76, 70, 64, 58, 50, 42, 35 };
    Check(scene_share::kLevels == std::size(wanted), "ten steps, the slider's own end the last");
    for (uint32_t level = 0; level < scene_share::kLevels && level < std::size(wanted); level++)
        Check(scene_share::Percent(level) == wanted[level], "step " + std::to_string(level) + " is " +
                                                                std::to_string(wanted[level]) + "%");
    for (uint32_t level = 1; level < scene_share::kLevels; level++)
        Check(scene_share::kShares[level] < scene_share::kShares[level - 1], "the steps shrink");
    Check(scene_share::kUsualLevels == 7 && scene_share::Percent(scene_share::kUsualLevels - 1) == 58,
          "the usual steps end at 58%");

    // What a percent asks for: the smallest step that is at least it.
    Check(scene_share::LevelFor(100) == 0, "100% is the whole scene");
    Check(scene_share::LevelFor(120) == 0, "more than 100% is the whole scene");
    Check(scene_share::LevelFor(99) == 0, "99% is the whole scene, the step above it");
    Check(scene_share::LevelFor(92) == 1, "92% is its own step");
    Check(scene_share::LevelFor(91) == 1, "91% is the 92% step");
    Check(scene_share::LevelFor(70) == 4, "70% is its own step (the Always smaller of the app)");
    Check(scene_share::LevelFor(58) == 6, "58% is its own step: 0.58f is not 57");
    Check(scene_share::LevelFor(51) == 6, "51% is the 58% step");
    Check(scene_share::Percent(scene_share::LevelFor(45)) == 50, "45% is the 50% step");
    Check(scene_share::Percent(scene_share::LevelFor(43)) == 50, "43% is the 50% step");
    Check(scene_share::Percent(scene_share::LevelFor(42)) == 42, "42% is its own step");
    Check(scene_share::Percent(scene_share::LevelFor(36)) == 42, "36% is the 42% step");
    Check(scene_share::Percent(scene_share::LevelFor(35)) == 35, "35% is the last step");
    Check(scene_share::LevelFor(1) == scene_share::kLevels - 1, "less than 35% is the last step");
    Check(scene_share::LevelFor(0) == scene_share::kLevels - 1, "0 is the last step");

    // A run's steps. A chip that is not a Mali (floor 58) and a Mali of the
    // small kind under its 960x540 frame (58 too), as shipped: whole down to 58.
    Steps(58, 0, 0, 7, "no ceiling, floor 58");
    Steps(58, 100, 0, 7, "ceiling 100 is no ceiling");
    // A Mali under the console's frame (floor 42).
    Steps(42, 0, 0, 9, "no ceiling, floor 42");
    Steps(42, 100, 0, 9, "ceiling 100, floor 42");
    // The slider's values on a K56 (floor 58): the scene starts at the
    // ceiling and steps down to the floor, and a ceiling at or below the
    // floor holds it there.
    Steps(58, 92, 1, 7, "92% on a floor of 58");
    Steps(58, 70, 4, 7, "70% on a floor of 58");
    Steps(58, 64, 5, 7, "64% on a floor of 58");
    Steps(58, 58, 6, 7, "58% on a floor of 58: held at 58");
    Steps(58, 50, 7, 8, "50% below a floor of 58: held at 50");
    Steps(58, 42, 8, 9, "42% below a floor of 58: held at 42");
    Steps(58, 35, 9, 10, "35% below a floor of 58: held at 35");
    Steps(58, 40, 8, 9, "40% is held at the 42% step");
    // A Mali under the console's frame (floor 42).
    Steps(42, 70, 4, 9, "70% on a floor of 42");
    Steps(42, 42, 8, 9, "42% on a floor of 42: held");
    Steps(42, 35, 9, 10, "35% on a floor of 42: held at 35");
    // MW2_SCENE_FLOOR down to the last step.
    Steps(35, 0, 0, 10, "floor 35");
    Steps(35, 60, 5, 10, "floor 35, ceiling 60 (64%)");
    // Whatever the floor, the last step is never past the table.
    Steps(0, 0, 0, scene_share::kLevels, "floor 0");
    Steps(200, 0, 0, 1, "a floor above the whole scene");
    Steps(200, 70, 4, 5, "a floor above the whole scene, ceiling 70");

    // The sizes the steps draw, a whole number of 2 pixels: the K56's 768x432
    // scene under a small chip's frame (docs/android.md: 446x250 is the 58%
    // its dynamic scene sat at, and 322x182 the 42% that gave 30.0 frames a
    // second against 28.4) and the console's 1024x600.
    const struct { uint32_t level, width, height, consoleWidth, consoleHeight; } sizes[] = {
        { 0, 768, 432, 1024, 600 }, { 4, 538, 302, 716, 420 }, { 6, 446, 250, 594, 348 },
        { 7, 384, 216, 512, 300 }, { 8, 322, 182, 430, 252 }, { 9, 268, 152, 358, 210 },
    };
    for (const auto& size : sizes)
    {
        Check(scene_share::Part(768, size.level) == size.width && scene_share::Part(432, size.level) == size.height,
              "the 768x432 scene at " + std::to_string(scene_share::Percent(size.level)) + "% is " +
                  std::to_string(scene_share::Part(768, size.level)) + "x" +
                  std::to_string(scene_share::Part(432, size.level)));
        Check(scene_share::Part(1024, size.level) == size.consoleWidth &&
                  scene_share::Part(600, size.level) == size.consoleHeight,
              "the 1024x600 scene at " + std::to_string(scene_share::Percent(size.level)) + "% is " +
                  std::to_string(scene_share::Part(1024, size.level)) + "x" +
                  std::to_string(scene_share::Part(600, size.level)));
    }

    if (g_failures) std::printf("%d failures\n", g_failures);
    else std::printf("scene share: all checks passed\n");
    return g_failures ? 1 : 0;
}
