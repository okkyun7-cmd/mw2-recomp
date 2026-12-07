// The Adreno 6xx "gen1" class -- 615, 616, 618 and 619, the graphics chips of
// the Snapdragon 670/710/712/720G/730/732G/480/690/695/750G of 2019-21, about a
// quarter of a Snapdragon 865's (docs/drafts/older-hardware.md, section 6) --
// and what the app and the runtime give that class and no other chip. It is
// Mesa's own grouping (freedreno_devices.py: "a6xx gen1" is 615, 616, 618 and
// 619; 605 to 613 are "gen1 low", 620 and up gen2 and later), which a model
// the kernel names is read against here.
//
// Nothing of Android in it, so that the class, and what is given to it, are
// checked on the PC over a table of chip names and a phone each of the class and
// of the chips it must leave alone (tests/adreno_class_test.cpp). The Kotlin side
// (android/app/.../FrameRates.kt, adreno6xxGen1) reads the same text by the same
// rule and is checked over the same names (FrameRatesTest).
#pragma once

#include <cstdint>

namespace adreno
{
    // The chip number a kgsl model names, 0 where it names none. The kernel's
    // gpu_model node (/sys/class/kgsl/kgsl-3d0/gpu_model) says "Adreno650v3":
    // the word, the number and the revision. Some builds space the word from the
    // number ("Adreno 618"), and a revision letter may follow it ("Adreno619L",
    // "Adreno642L"): the number is the first run of digits after "Adreno", and
    // nothing else is read. A text that does not begin with "Adreno" (a Mali's
    // gpuinfo, an empty node) names no number.
    inline uint32_t Number(const char* model)
    {
        if (!model) return 0;
        const char word[] = "Adreno";
        const char* at = model;
        for (const char* letter = word; *letter; letter++, at++)
        {
            const char c = *at >= 'A' && *at <= 'Z' ? char(*at - 'A' + 'a') : *at;
            if (c != (*letter >= 'A' && *letter <= 'Z' ? char(*letter - 'A' + 'a') : *letter)) return 0;
        }
        while (*at == ' ') at++;
        uint32_t number = 0;
        for (; *at >= '0' && *at <= '9'; at++)
        {
            number = number * 10 + uint32_t(*at - '0');
            if (number > 99999) return 0;
        }
        return number;
    }

    // Whether the model is of the 6xx gen1 class: a 615 to a 619. 610 and 612
    // (gen1 low) are weaker still and are left as they were, as are 620 and
    // every 630, 640, 642L, 643, 644, 650 and 660 above them.
    inline bool Gen1(const char* model)
    {
        const uint32_t number = Number(model);
        return number >= 615 && number <= 619;
    }

    // The instant-boot shader budget (android::perf::PrewarmBudget): how many
    // recorded pipelines the start compiles before the first frame and for how
    // long. A strong phone compiles more up front and warms sooner; a weak one
    // keeps the conservative 15 pipelines / 250 ms. Sized by the device's memory
    // and fast cores, as it was, and for the gen1 class whatever its memory: an
    // 8 GB phone of that class has the memory and not the chip, and its two fast
    // cores took it to the second tier (25 / 400) before.
    struct Prewarm
    {
        uint32_t maxSync, deadlineMs;
    };
    inline Prewarm PrewarmTier(uint32_t totalMB, uint32_t fastCores, bool gen1)
    {
        if (gen1) return { 15, 250 };
        if (totalMB >= 8000 && fastCores >= 4) return { 40, 600 };
        if (totalMB >= 6000) return { 25, 400 };
        return { 15, 250 };
    }
}
