#include "away.h"
#include "console.h"
#include "diagnostics.h"
#include "env.h"
#include "guest.h"
#include "log.h"
#include "stutters.h"
#include "title.h"
#include "title_pulse.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

namespace
{
    // The server id an End Game was sent with (0: none was), for taking it back.
    std::atomic<uint32_t> g_endMatchId{ 0 };

    // The text of the title's End Game, as its pause menu sends it: the menu
    // response `endround` of no menu, to the server by the id the client holds.
    void EndMatchText(uint32_t serverId, char (&text)[48])
    {
        std::snprintf(text, sizeof text, "cmd mr %u -1 endround", serverId);
    }

    // What leaving the match is: the command a player's Leave game ends in,
    // through the title's own console (console.cpp pumps it on the title's
    // next input poll, which a game that is kept makes). A host of a System
    // Link match has no Leave game, only End Game, which ends the match for
    // everybody and then disconnects (away_policy.h's LeavingAs); a raw
    // `disconnect` of a host is a host that vanished, and the others' title
    // migrates the host to one of them and gives up on the playlist System
    // Link has none of.
    void LeaveTheMatch()
    {
        LOGI("away: the time the others are kept is over: the game leaves the match");
#ifdef T_DATA_ClServerId
        const uint32_t serverId = *GuestPtr<be32>(T_DATA_ClServerId);
        if (away::LeavingAs(true, away::SystemLinkMatch(), serverId != 0) == away::Leaving::EndMatch)
        {
            char text[48];
            EndMatchText(serverId, text);
            LOGI("away: this copy hosts the System Link match: it ends it as End Game does (`%s`), and the others are taken to the match summary",
                 text);
            g_endMatchId.store(serverId, std::memory_order_relaxed);
            away::LeaveTakes(away::kEndMatchSeconds);
            console::RunNow(text);
            return;
        }
#endif
        console::RunNow("disconnect");
    }

    // The player came back before the title took that command up (it was loading
    // a level or playing a movie, and polled no input): it is for the spell that
    // is over, and goes with it.
    void CancelTheLeave()
    {
        if (const unsigned n = console::Cancel("disconnect"))
            LOGI("away: back before the title took up the leave: %u `disconnect` taken back", n);
        if (const uint32_t serverId = g_endMatchId.exchange(0, std::memory_order_relaxed))
        {
            char text[48];
            EndMatchText(serverId, text);
            if (const unsigned n = console::Cancel(text))
                LOGI("away: back before the title took up the leave: %u End Game taken back", n);
        }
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
