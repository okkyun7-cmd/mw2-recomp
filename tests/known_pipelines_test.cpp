// The pipelines a level is known to be drawn with (runtime/gpu/vulkan/known_pipelines.h): how a program the title
// has just loaded is told to be one a list names, under each of the names a draw may ask for it by, and what the
// lists the app carries hold.
#include "known_pipelines.h"

#include <cstdio>
#include <iterator>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace
{
    int g_failures = 0;

    void Check(bool ok, const std::string& what)
    {
        if (ok) return;
        g_failures++;
        std::printf("FAILED: %s\n", what.c_str());
    }

    using vk::known::Names;
    using vk::known::Pipeline;
    using vk::known::Variant;
    using vk::known::VariantOf;

    std::set<uint64_t> Of(const Names& names, bool pixel, uint64_t hash)
    {
        std::set<uint64_t> found;
        names.Of(pixel, hash, [&](uint64_t name) { found.insert(name); });
        return found;
    }

    // The lists as the app is built with them, a title each.
    constexpr Pipeline kBlackOps[] = {
#include "known_bo1.inc"
        {},
    };
    constexpr Pipeline kBlackOpsMultiplayer[] = {
#include "known_bo1mp.inc"
        {},
    };
    constexpr Pipeline kCallOfDuty4Multiplayer[] = {
#include "known_cod4mp.inc"
        {},
    };
    constexpr Pipeline kCallOfDuty4[] = {
#include "known_cod4.inc"
        {},
    };
    constexpr Pipeline kModernWarfare3Multiplayer[] = {
#include "known_mw3mp.inc"
        {},
    };

    // A list as the app may carry it: no pipeline twice, none without a program, one colour target's mask, a
    // sample count, one depth format (a list is one device's: StartKnown takes or leaves it by that format), and
    // not empty, which a list written from logs that built nothing would be.
    void CheckList(const char* title, std::span<const Pipeline> list)
    {
        std::set<std::tuple<uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>> seen;
        uint32_t depth = 0;
        Check(!list.empty(), std::string(title) + ": the list is empty");
        for (const Pipeline& p : list)
        {
            Check(seen.emplace(p.vertexShader, p.pixelShader, p.colourFormat, p.depthFormat, p.topology, p.blendControl,
                               p.colourMask, p.samples).second,
                  std::string(title) + ": a pipeline is in the list twice");
            Check(p.vertexShader && p.pixelShader, std::string(title) + ": a pipeline without a program");
            Check(p.colourMask <= 0xF, std::string(title) + ": a colour mask of more than one target");
            Check(p.samples >= 1 && p.samples <= 8, std::string(title) + ": a sample count that is none");
            if (p.depthFormat)
            {
                Check(!depth || depth == p.depthFormat, std::string(title) + ": two depth formats in one list");
                depth = p.depthFormat;
            }
        }
    }
}

int main()
{
    constexpr uint64_t kVertex = 0x1111'2222'3333'4444ull, kClamped = 0x5555'6666'7777'8888ull;
    constexpr uint64_t kPixel = 0x9999'AAAA'BBBB'CCCCull, kUntested = 0x0123'4567'89AB'CDEFull;
    constexpr uint64_t kOther = 0xFEDC'BA98'7654'3210ull;
    // A second program whose hash is within 32 bits of kPixel's: its name reads as kPixel's with slots.
    constexpr uint64_t kNear = kPixel + 0x1234'5678ull;

    const uint64_t readBack = vk::bindings::ReadBackProgram(kPixel, 0x5);
    // The name a draw asks for with the alpha test off by the program built without it (MW2_UNTESTED_PROGRAMS):
    // no list has such names, and one that did would have nothing built ahead under them.
    const uint64_t untested = vk::bindings::UntestedProgram(kUntested);
    const uint64_t clamped = vk::bindings::UnclippedProgram(kClamped);
    const Pipeline list[] = {
        { kVertex, kPixel, 37, 129, 3, 0x00010001, 0xF, 1 },
        { kVertex, readBack, 37, 129, 3, 0x00010001, 0xF, 1 },
        { clamped, untested, 37, 129, 3, 0x00010001, 0xF, 1 },
        { kVertex, kNear, 37, 129, 3, 0x00010001, 0x0, 1 },
    };
    const Names names{ std::span<const Pipeline>(list) };

    // A vertex program: its own name, or the one with its depth clamped, whichever the list has.
    Check(Of(names, false, kVertex) == std::set<uint64_t>{ kVertex }, "a vertex program is found by its hash");
    Check(Of(names, false, kClamped) == std::set<uint64_t>{ clamped }, "a vertex program is found by its clamped name");
    Check(Of(names, false, kOther).empty(), "a vertex program the list does not name is not found");
    Check(Of(names, false, kPixel).empty(), "a pixel program's name is not a vertex program's");

    // A pixel program: every form the list has it in.
    Check(Of(names, true, kPixel) == std::set<uint64_t>{ kPixel, readBack, kNear },
          "a pixel program is found by its hash and by its names with slots to read back in");
    Check(Of(names, true, kUntested).empty(), "a pixel program is not found by a name without the alpha test");
    Check(Of(names, true, kOther).empty(), "a pixel program the list does not name is not found");
    Check(Of(names, true, kVertex).empty(), "a vertex program's name is not a pixel program's");
    Check(Of(names, true, kPixel - 1) == std::set<uint64_t>{ kPixel, readBack, kNear } &&
          Of(names, true, kPixel + 1) == std::set<uint64_t>{ readBack, kNear },
          "the names offered are those from the hash up, a count of 32 bits");
    Check(Of(names, true, kNear) == std::set<uint64_t>{ kNear }, "the nearer program is found by its own hash too");
    Check(Of(Names{}, true, kPixel).empty() && Of(Names{}, false, kVertex).empty(), "an empty list names nothing");

    // What each name says of the program, as a draw's name does (ShaderFor).
    const auto same = [](const Variant& v, bool named, uint32_t slots, bool unclipped) {
        return v.named == named && v.readBack == slots && v.unclipped == unclipped;
    };
    Check(same(VariantOf(true, kPixel, kPixel), true, 0, false), "a pixel program as loaded");
    Check(same(VariantOf(true, readBack, kPixel), true, 0x5, false), "a pixel program read back in slots 0 and 2");
    Check(same(VariantOf(false, kVertex, kVertex), true, 0, false), "a vertex program as loaded");
    Check(same(VariantOf(false, clamped, kClamped), true, 0, true), "a vertex program with its depth clamped");
    Check(!VariantOf(true, kPixel, kOther).named && !VariantOf(false, kVertex, kOther).named &&
          !VariantOf(false, clamped, kVertex).named && !VariantOf(true, untested, kPixel).named,
          "a name of another program's is not this one's");
    Check(same(VariantOf(true, untested, kUntested), false, 0, false) &&
          same(VariantOf(true, vk::bindings::UntestedProgram(vk::bindings::ReadBackProgram(kUntested, 0x3)), kUntested),
               false, 0, false),
          "a name of the program built without the alpha test is none a list's pipeline is built ahead under");
    // The one case the hash does not settle: the builder tells it by the slots the program samples.
    Check(same(VariantOf(true, kNear, kPixel), true, 0x1234'5678u, false),
          "a program within 32 bits reads as this one with slots: what is built for it has to say they are its own");

    CheckList("Black Ops", { kBlackOps, std::size(kBlackOps) - 1 });
    CheckList("Black Ops' multiplayer", { kBlackOpsMultiplayer, std::size(kBlackOpsMultiplayer) - 1 });
    CheckList("Call of Duty 4's multiplayer", { kCallOfDuty4Multiplayer, std::size(kCallOfDuty4Multiplayer) - 1 });
    CheckList("Call of Duty 4", { kCallOfDuty4, std::size(kCallOfDuty4) - 1 });
    CheckList("Modern Warfare 3's multiplayer",
              { kModernWarfare3Multiplayer, std::size(kModernWarfare3Multiplayer) - 1 });

    if (g_failures) return 1;
    std::printf("known pipelines: %zu of Black Ops, %zu of its multiplayer, %zu of Call of Duty 4's multiplayer,"
                " %zu of its campaign, %zu of Modern Warfare 3's multiplayer\n",
                std::size(kBlackOps) - 1, std::size(kBlackOpsMultiplayer) - 1, std::size(kCallOfDuty4Multiplayer) - 1,
                std::size(kCallOfDuty4) - 1, std::size(kModernWarfare3Multiplayer) - 1);
    return 0;
}
