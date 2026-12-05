#pragma once
// The recorded pipelines a pixel program with the generated parameter takes
// the place of: the rule alone, with no device in it
// (tests/superseded_records_test.cpp); renderer_pipelines.cpp applies it
// (Supersede, PrewarmFromCache, the warm-up's BuildTaken).
//
// A run's list of pipelines (State::recorded) is written to the shader cache
// and built again at the next start, before a draw needs them. A pixel
// program drawn with the generated parameter goes by another name
// (bindings::ParamGenProgram), and a title asks for the parameter with the
// program, in every draw of it: so the pipelines a run from before the
// parameter recorded under the program's own name are drawn by nothing once
// there is one. Left in the list they were built at every start for ever --
// 357 of the 573 a Black Ops III campaign had recorded, 376 of its
// multiplayer's 553 -- because every record loaded is written back.
//
// The cache cannot say which they are: a record holds no SQ_PROGRAM_CNTL
// and no SQ_CONTEXT_MISC, and what a program reads does not tell the
// parameter from an interpolator (the one a vertex program leaves unwritten
// names it in 2 of those 357). The run can, exactly: when the program with
// the parameter is first built -- at the draw that asks for it, or at a
// start from the cache a run that drew it wrote -- the name the same
// microcode has without it is that name changed back, since the change is
// its own inverse. From then on the records under it are superseded: they
// leave the list, so they are not written back; a start's list is given
// without them; the warm-up passes by the ones it has not reached; and each
// is asked of the warm-up under the name that took its place, the same
// states, which the title is about to draw.
//
// A title that never asks builds no such program, so nothing of its list is
// touched, and neither is anything with the parameter switched off
// (MW2_NO_PARAM_GEN=1), whose draws are the old names'.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace vk::superseded
{
    // The pixel programs' names whose pipelines nothing draws any more.
    using Names = std::unordered_set<uint64_t>;

    // `pixel` is superseded from now on: its records leave `recorded`, the
    // rest in the order they were in, and are handed back in `dropped`.
    // `Recorded` is State's record of a pipeline (its `pixelShader`).
    template <class Recorded>
    void Supersede(Names& names, std::vector<Recorded>& recorded, uint64_t pixel, std::vector<Recorded>& dropped)
    {
        names.insert(pixel);
        dropped.clear();
        const auto kept = std::stable_partition(recorded.begin(), recorded.end(),
                                                [pixel](const Recorded& record) { return record.pixelShader != pixel; });
        dropped.assign(kept, recorded.end());
        recorded.erase(kept, recorded.end());
    }

    // A list read from the cache without the superseded records, the rest in
    // their order; how many were left out.
    template <class Recorded>
    size_t Drop(const Names& names, std::vector<Recorded>& wanted)
    {
        if (names.empty()) return 0;
        return size_t(std::erase_if(wanted, [&names](const Recorded& record) {
            return names.contains(record.pixelShader);
        }));
    }

    // The record under the name that took its place.
    template <class Recorded>
    constexpr Recorded Renamed(Recorded record, uint64_t by)
    {
        record.pixelShader = by;
        return record;
    }
}
