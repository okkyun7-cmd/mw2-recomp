// What the Adreno 6xx gen1 class is, and what it alone is given (runtime/adreno_class.h):
// the chip names the kernel's kgsl driver gives, the shader budget the start compiles,
// the scene's floor, and the bytes the scheduler's utilization clamp is asked for
// with (runtime/android/uclamp.h). The phones of the class -- a Snapdragon 710 to 732G
// -- are not here, so the rule is checked over their names against the chips it has to
// leave as they were: an Adreno 650 (the Retroid Pocket Flip 2), a 740 (the AYN Thor)
// and a Mali (the K56). The Kotlin side reads the same names by the same rule
// (FrameRatesTest).
#include "adreno_class.h"
#include "android/uclamp.h"
#include "scene_share.h"

#include <cstdio>
#include <cstring>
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

    // One chip as a phone names it: the class or not, and the number read.
    struct Chip
    {
        const char* model;
        uint32_t number;
        bool gen1;
    };
}

int main()
{
    const Chip chips[] = {
        // The class: Mesa's "a6xx gen1", 615 (Snapdragon 670), 616 (710, 712), 618 (720G, 730, 732G,
        // 7c), 619 (480, 695, 750G; the 690's is a 619L).
        { "Adreno615", 615, true }, { "Adreno616", 616, true }, { "Adreno618", 618, true },
        { "Adreno619", 619, true }, { "Adreno619L", 619, true },
        // As the kernel writes a revision after the number, and as some builds space the word.
        { "Adreno618v2", 618, true }, { "Adreno616v1", 616, true }, { "Adreno 618", 618, true },
        { "Adreno 619L", 619, true }, { "adreno618", 618, true }, { "Adreno  616", 616, true },
        // Gen1 low, below the class: left as they were.
        { "Adreno605", 605, false }, { "Adreno608", 608, false }, { "Adreno610", 610, false },
        { "Adreno 610", 610, false }, { "Adreno612", 612, false }, { "Adreno613", 613, false },
        // Just outside it on both sides.
        { "Adreno614", 614, false }, { "Adreno620", 620, false }, { "Adreno 620", 620, false },
        // Above it: gen2 and later of the 6xx, the Flip 2's 650 among them.
        { "Adreno630", 630, false }, { "Adreno635", 635, false }, { "Adreno640", 640, false },
        { "Adreno642L", 642, false }, { "Adreno643", 643, false }, { "Adreno644", 644, false },
        { "Adreno650", 650, false }, { "Adreno650v3", 650, false }, { "Adreno660", 660, false },
        { "Adreno680", 680, false }, { "Adreno690", 690, false },
        // The 7xx and 8xx: the AYN Thor's 740 among them.
        { "Adreno702", 702, false }, { "Adreno730", 730, false }, { "Adreno735", 735, false },
        { "Adreno740", 740, false }, { "Adreno 740v1", 740, false }, { "Adreno750", 750, false },
        { "Adreno830", 830, false },
        // Older than the 6xx.
        { "Adreno512", 512, false }, { "Adreno540", 540, false },
        // Names that are not a chip number of the class however the digits fall.
        { "Adreno6180", 6180, false }, { "Adreno61", 61, false }, { "Adreno", 0, false }, { "Adreno ", 0, false },
        { "Adreno (TM) 618", 0, false }, { "Adreno6", 6, false },
        // Not an Adreno: a Mali's gpuinfo, a number that happens to be 618, an empty node.
        { "Mali-G57 1 cores r0p1 0x9091", 0, false }, { "Mali-G615 10 cores", 0, false },
        { "Mali-G610", 0, false }, { "618", 0, false }, { "Turnip Adreno (TM) 618", 0, false },
        { "", 0, false },
    };
    for (const Chip& chip : chips)
    {
        Check(adreno::Number(chip.model) == chip.number,
              std::string("\"") + chip.model + "\" names " + std::to_string(chip.number) + ", read " +
                  std::to_string(adreno::Number(chip.model)));
        Check(adreno::Gen1(chip.model) == chip.gen1,
              std::string("\"") + chip.model + "\" is " + (chip.gen1 ? "" : "not ") + "of the gen1 class");
    }
    Check(!adreno::Gen1(nullptr) && adreno::Number(nullptr) == 0, "no model names no class");

    // The shader budget the start compiles. The class is held to the conservative 15 / 250
    // whatever its memory (the Poco X3 NFC is a 6 or 8 GB phone with two fast cores); every
    // other chip is sized by memory and fast cores as it was.
    struct Tier
    {
        const char* what;
        uint32_t totalMB, fastCores;
        bool gen1;
        uint32_t maxSync, deadlineMs;
    };
    const Tier tiers[] = {
        { "Adreno 618, 8 GB, two fast cores", 7600, 2, true, 15, 250 },
        { "Adreno 618, 8 GB counted as 8000, four fast cores (the class has two: a made-up one)", 8000, 4, true, 15, 250 },
        { "Adreno 618, 12 GB", 11800, 2, true, 15, 250 },
        { "Adreno 618, 6 GB", 5600, 2, true, 15, 250 },
        { "Adreno 618 against the memory tiers: 6000 MB", 6000, 2, true, 15, 250 },
        // Not the class: the tiers as they were.
        { "Adreno 650 (the Flip 2: 7.88 GB, 1+3 fast cores)", 7880, 4, false, 25, 400 },
        { "Adreno 650 with 8 GB counted whole", 8000, 4, false, 40, 600 },
        { "Adreno 740 (the Thor: 11.7 GB, 1+4 fast cores)", 11700, 5, false, 40, 600 },
        { "Adreno 740 at 16 GB", 15800, 5, false, 40, 600 },
        { "a Mali with 8 GB and two fast cores", 7600, 2, false, 25, 400 },
        { "a Mali with 6 GB counted 5.7", 5700, 2, false, 15, 250 },
        { "a 4 GB chip", 3800, 2, false, 15, 250 },
        { "a 6 GB phone just over the line", 6000, 2, false, 25, 400 },
        { "an 8 GB phone with 2 fast cores", 8000, 2, false, 25, 400 },
    };
    for (const Tier& tier : tiers)
    {
        const adreno::Prewarm got = adreno::PrewarmTier(tier.totalMB, tier.fastCores, tier.gen1);
        Check(got.maxSync == tier.maxSync && got.deadlineMs == tier.deadlineMs,
              std::string(tier.what) + ": " + std::to_string(got.maxSync) + " pipelines / " +
                  std::to_string(got.deadlineMs) + " ms, wanted " + std::to_string(tier.maxSync) + " / " +
                  std::to_string(tier.deadlineMs));
    }

    // The scene's floor, by chip: 50 for the class, and for the rest what it was.
    const struct
    {
        const char* what;
        bool gen1, arm, smallFrame;
        uint64_t floor;
        uint32_t levels;   // of the scene_share table, from the whole scene down to the floor
    } floors[] = {
        { "Adreno 618", true, false, false, 50, 8 },
        { "Adreno 650", false, false, false, 58, 7 },
        { "Adreno 740", false, false, false, 58, 7 },
        { "a Mali under the console's frame", false, true, false, 42, 9 },
        { "a Mali under its small frame", false, true, true, 58, 7 },
        { "a chip nobody named", false, false, true, 58, 7 },
    };
    for (const auto& floor : floors)
    {
        const uint64_t got = scene_share::DefaultFloor(floor.gen1, floor.arm, floor.smallFrame);
        Check(got == floor.floor, std::string(floor.what) + ": floor " + std::to_string(got) + ", wanted " +
                                      std::to_string(floor.floor));
        const scene_share::Steps steps = scene_share::Plan(got, 0);
        Check(steps.levels == floor.levels && steps.top == 0,
              std::string(floor.what) + ": " + std::to_string(steps.levels) + " steps, wanted " +
                  std::to_string(floor.levels));
        // Under the usual shares the rate's rule still reads 58 as the floor: a step below it is for the
        // chip that is half a frame and more behind.
        Check(scene_share::Percent(scene_share::kUsualLevels - 1) == 58, "the usual shares end at 58%");
    }
    // The class's last step is the 50% one (512x300 of the console's 1024x600).
    Check(scene_share::Percent(scene_share::Plan(50, 0).levels - 1) == 50, "the class steps down to 50%");

    // The utilization clamp's bytes (struct sched_attr, SCHED_ATTR_SIZE_VER1): the size, the offsets
    // static_assert in the header; the flags keep the policy and the nice value the game thread was
    // given and change the clamp alone.
    using android::uclamp::Make;
    using android::uclamp::SchedAttr;
    const SchedAttr attr = Make(85, 100);
    Check(attr.size == 56 && sizeof(SchedAttr) == 56, "the structure is SCHED_ATTR_SIZE_VER1, 56 bytes");
    Check(attr.flags == (0x08 | 0x10 | 0x20 | 0x40), "keep policy, keep params, clamp min, clamp max: 0x78");
    Check((attr.flags & 0x20) && (attr.flags & 0x40), "both bounds are given");
    Check((attr.flags & 0x08) && (attr.flags & 0x10),
          "the policy and the nice value are kept: a structure of the clamp flags alone puts the thread back to nice 0");
    Check(attr.policy == 0 && attr.nice == 0 && attr.priority == 0, "nothing else is asked for");
    Check(attr.runtime == 0 && attr.deadline == 0 && attr.period == 0, "no deadline parameters");
    Check(attr.utilMin == 870 && attr.utilMax == 1024, "85% and 100% of 1024 are 870 and 1024");
    Check(Make(0, 0).utilMin == 0 && Make(0, 0).utilMax == 0, "0% is 0");
    Check(Make(100, 100).utilMin == 1024, "100% is 1024, the scale's top");
    Check(Make(500, 900).utilMin == 1024 && Make(500, 900).utilMax == 1024, "more than 100% is 100%");
    Check(Make(50, 75).utilMin == 512 && Make(50, 75).utilMax == 768, "50% and 75% are 512 and 768");
    // The bytes at the offsets the kernel reads them from.
    unsigned char bytes[sizeof(SchedAttr)];
    std::memcpy(bytes, &attr, sizeof bytes);
    uint32_t read32;
    std::memcpy(&read32, bytes + 48, 4);
    Check(read32 == 870, "sched_util_min is at byte 48");
    std::memcpy(&read32, bytes + 52, 4);
    Check(read32 == 1024, "sched_util_max is at byte 52");
    uint64_t read64;
    std::memcpy(&read64, bytes + 8, 8);
    Check(read64 == 0x78, "sched_flags is at byte 8");

    if (g_failures)
    {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("adreno class: all checks passed\n");
    return 0;
}
