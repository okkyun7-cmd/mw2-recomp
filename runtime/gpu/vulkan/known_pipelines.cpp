// The lists of known_pipelines.h, a title each: what tools/known_pipelines.py
// wrote from the logs of runs of the title on the device named in the list.
// Each line of a list is two program names (hashes of microcode) and six
// numbers of state; a list's heading says which runs it is of.
#include "known_pipelines.h"

#include <iterator>

namespace
{
    constexpr vk::known::Pipeline kList[] = {
#if defined(BO1_TITLE) && defined(BO1_TITLE_MP)
#include "known_bo1mp.inc"
#elif defined(BO1_TITLE)
#include "known_bo1.inc"
#elif defined(COD4_TITLE) && defined(COD4_TITLE_MP)
#include "known_cod4mp.inc"
#elif defined(COD4_TITLE)
#include "known_cod4.inc"
#elif defined(MW3_TITLE) && defined(MW3_TITLE_MP) && !defined(AW_TITLE) && !defined(BO3_TITLE) && \
    !defined(GHOSTS_TITLE) && !defined(WAW_TITLE)
#include "known_mw3mp.inc"
#endif
        // The array's end, not a pipeline: a title without a list has it alone.
        {},
    };
}

std::span<const vk::known::Pipeline> vk::known::List() { return { kList, std::size(kList) - 1 }; }

vk::known::Title vk::known::ThisTitle()
{
#if defined(BO1_TITLE) && defined(BO1_TITLE_MP)
    return Title::BlackOpsMultiplayer;
#elif defined(BO1_TITLE)
    return Title::BlackOps;
#elif defined(COD4_TITLE) && defined(COD4_TITLE_MP)
    return Title::CallOfDuty4Multiplayer;
#elif defined(COD4_TITLE)
    return Title::CallOfDuty4;
#elif defined(MW3_TITLE) && defined(MW3_TITLE_MP) && !defined(AW_TITLE) && !defined(BO3_TITLE) && \
    !defined(GHOSTS_TITLE) && !defined(WAW_TITLE)
    return Title::ModernWarfare3Multiplayer;
#else
    return Title::None;
#endif
}
