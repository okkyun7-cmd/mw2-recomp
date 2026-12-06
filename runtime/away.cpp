#include "away.h"
#include "console.h"
#include "diagnostics.h"
#include "env.h"
#include "log.h"
#include "stutters.h"
#include "title_pulse.h"

#include <cstdlib>
#include <utility>
#include <vector>

namespace
{
    // What leaving the match is: the command a player's Leave game ends in,
    // through the title's own console (console.cpp pumps it on the title's
    // next input poll, which a game that is kept makes).
    void LeaveTheMatch()
    {
        LOGI("away: the time the others are kept is over: the game leaves the match");
        console::RunNow("disconnect");
    }

    // The player came back before the title took that command up (it was loading
    // a level or playing a movie, and polled no input): it is for the spell that
    // is over, and goes with it.
    void CancelTheLeave()
    {
        if (const unsigned n = console::Cancel("disconnect"))
            LOGI("away: back before the title took up the leave: %u `disconnect` taken back", n);
    }
}

void away::Set(bool paused, bool hidden)
{
    stutters::Away(paused);
    title_pulse::Away(paused);
    Enter(paused, hidden, detail::SteadyNs());
}

void away::Configure()
{
    detail::leaveAction.store(&LeaveTheMatch, std::memory_order_relaxed);
    detail::cancelAction.store(&CancelTheLeave, std::memory_order_relaxed);
    const uint64_t keep = env::Number("MW2_AWAY_KEEP", uint64_t(kKeepSeconds));
    detail::keepSeconds.store(double(keep), std::memory_order_relaxed);
    if (keep != uint64_t(kKeepSeconds))
        LOGI("away: the others are kept %llu s after the screen is lost, not %.0f (MW2_AWAY_KEEP)",
             (unsigned long long)keep, kKeepSeconds);
}

void away::StartSchedule()
{
#ifndef MW2_ANDROID
    const char* text = diag::Text("MW2_PAUSE_AT");
    if (!text || !*text) return;
    std::vector<std::pair<double, double>> spans;
    for (const char* p = text; *p;)
    {
        char* end = nullptr;
        const double from = std::strtod(p, &end);
        if (end == p || *end != ':') break;
        p = end + 1;
        const double to = std::strtod(p, &end);
        if (end == p || to <= from) break;
        spans.emplace_back(from, to);
        p = *end == ',' ? end + 1 : end;
    }
    if (spans.empty())
    {
        LOGW("away: MW2_PAUSE_AT=%s is not <s>:<s>[,<s>:<s>...]; no pause", text);
        return;
    }
    LOGI("away: MW2_PAUSE_AT: %zu pause(s), the first at %.1f s", spans.size(), spans.front().first);
    std::thread([spans = std::move(spans)] {
        const auto start = std::chrono::steady_clock::now();
        const auto at = [&](double s) {
            std::this_thread::sleep_until(start + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                                                      std::chrono::duration<double>(s)));
        };
        for (const auto& [from, to] : spans)
        {
            at(from);
            // As a screen that went off: the others are kept for MW2_AWAY_KEEP.
            Set(true, true);
            if (OnlineWithOthers())
                LOGI("away: paused; other players are in this game, so it goes on at ten frames a second, undrawn");
            else
                LOGI("away: paused");
            at(to);
            Set(false, false);
            LOGI("away: resumed");
        }
    }).detach();
#endif
}
