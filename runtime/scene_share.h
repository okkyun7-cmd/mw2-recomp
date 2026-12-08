// The shares of its width the 3D scene is drawn at (MW2_SCENE_DYNAMIC,
// MW2_SCENE_SHARE, MW2_SCENE_FLOOR, MW2_SCENE_CEILING;
// gpu/vulkan/renderer_scene.cpp steps through them) and which of them a run
// may use. Nothing of Vulkan in it, so the table and the rules are checked
// without a phone (tests/scene_share_test.cpp).
#pragma once

#include <cmath>
#include <cstdint>
#include <iterator>

namespace scene_share
{
    // The shares of the scene's width and height it is drawn at, whole first.
    // The last two of the usual seven are for a chip nobody here has measured,
    // which starts at the console's scene whatever it is: at 58% that scene is
    // the 582x336 an Adreno 650's own smaller one comes down to. The three
    // after those are for a chip still far behind at 58%, and for the
    // Android app's Resolution scale on a Mali, which asks for any of them down
    // to 35% (the slider's own end): 50% is the 512x300 the smallest scene a
    // title is given is.
    inline constexpr float kShares[] = { 1.0f, 0.92f, 0.84f, 0.76f, 0.70f, 0.64f, 0.58f, 0.50f, 0.42f, 0.35f };
    inline constexpr uint32_t kLevels = uint32_t(std::size(kShares));
    inline constexpr uint32_t kUsualLevels = 7;

    // A share as a whole percent (0.58f is not 58 by multiplying).
    inline uint32_t Percent(uint32_t level)
    {
        return uint32_t(std::lround(kShares[level] * 100.0f));
    }

    // The step a percent asks for: the smallest share that is at least it
    // (45 is the 50% step, 36 the 42% one), and the whole scene for 100 and
    // more.
    inline uint32_t LevelFor(uint32_t percent)
    {
        uint32_t level = kLevels - 1;
        while (level && Percent(level) < percent) level--;
        return level;
    }

    // The part of a scene's width or height a step draws (level 0 the whole),
    // a whole number of 2 pixels, as the title's own sizes are.
    inline uint32_t Part(uint32_t whole, uint32_t level)
    {
        return level ? uint32_t(std::lround(float(whole) * kShares[level] / 2.0f)) * 2 : whole;
    }

    // What a resolve rounds the end of a rectangle up to: a tile of EDRAM,
    // 80 samples across and 16 rows at most.
    inline constexpr uint32_t kTileColumns = 80, kTileRows = 16;

    // A span of columns or rows of a resolve's rectangle, [at, at + size) in
    // the title's pixels, as the span of the part the scene was drawn in that
    // is stretched over it: its first pixel and the one after its last, in
    // the part's own pixels (a surface's viewport and scissor are taken to
    // the part by the same share, `drawn` / `scene`). `scene` is the scene's
    // width or height, `drawn` the part's.
    //
    // A span that reaches the scene's edge, within the tile a resolve rounds
    // up to, stops a pixel short of the part's: the filter reads a pixel
    // past where it is told to, and what lies past the part is an older
    // frame's. One that runs on past it is of a surface taller than the
    // scene that has its pitch (the sun's shadow map: 1024 rows against the
    // scene's 600), and the part of that is the share of its rows and no
    // more: the scene's last row is not its edge.
    struct Span
    {
        int32_t from, to;
    };
    inline Span PartSpan(uint32_t at, uint32_t size, uint32_t scene, uint32_t drawn, float share, uint32_t tile)
    {
        const uint32_t end = at + size;
        Span span{ int32_t(std::floor(float(at) * share)), 0 };
        if (end < scene) span.to = int32_t(std::ceil(float(end) * share));
        else if (end < scene + tile) span.to = int32_t(drawn) - 1;
        else span.to = int32_t(std::floor(float(end) * share));
        if (span.to < span.from + 1) span.to = span.from + 1;
        return span;
    }

    // The steps a run goes through. `top` is where the scene starts and the
    // most it is drawn at; `levels` how many steps there are from the whole
    // scene, so the last is `levels - 1`.
    struct Steps
    {
        uint32_t top = 0, levels = kUsualLevels;
    };

    // The smallest share a run's scene steps down to where MW2_SCENE_FLOOR
    // does not say: 58% on every chip, 42% on a Mali under the console's frame
    // (a small chip's frame, render::kSmallFrame, is smaller to begin with),
    // and 50% on an Adreno 6xx gen1 (adreno_class.h), a quarter of a Snapdragon
    // 865's graphics chip. Under the usual shares only the 58% is the floor the
    // run's rate is held from (adaptive.cpp); what is below it is for a chip that
    // is still half a frame and more behind (SceneFrame).
    inline uint64_t DefaultFloor(bool adrenoGen1, bool arm, bool smallFrame)
    {
        if (adrenoGen1) return 50;
        return arm && !smallFrame ? 42 : 58;
    }

    // `floor`: the smallest share the scene steps down to (MW2_SCENE_FLOOR,
    // or what the chip gives it); `ceiling`: the most it is drawn at, 0 for
    // none (MW2_SCENE_CEILING). A ceiling below the floor takes the floor
    // down to it: the scene is then held at the share that was asked for, and
    // not drawn smaller under load than the player chose.
    inline Steps Plan(uint64_t floor, uint32_t ceiling)
    {
        Steps steps;
        steps.levels = 1;
        while (steps.levels < kLevels && uint64_t(Percent(steps.levels)) >= floor) steps.levels++;
        if (ceiling && ceiling < 100)
        {
            steps.top = LevelFor(ceiling);
            if (steps.levels < steps.top + 1) steps.levels = steps.top + 1;
        }
        return steps;
    }
}
