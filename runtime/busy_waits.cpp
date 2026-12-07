// This run's answers to the title's busy waits (busy_waits.h).
#include "busy_waits.h"
#include "away.h"
#include "env.h"
#include "log.h"
#include "title.h"
#ifdef MW2_ANDROID
#include "android/android.h"
#endif

#include <cstdio>

namespace
{
    uint32_t MaliCores()
    {
#ifdef MW2_ANDROID
        return android::perf::MaliCores();
#else
        return 0;
#endif
    }

    // What the waits are in front, and what they are while the game is away.
    struct Choices
    {
        waits::Set front, away;
    };

    const char* PollWords(uint32_t pollYield)
    {
        return pollYield == 2 ? "yields so" : pollYield ? "yields" : "returns at once";
    }

    const Choices& TheChoices()
    {
        static const Choices choices = [] {
            const bool small = waits::SmallDevice();
            const waits::Asked asked{ env::Text("MW2_YIELD_SLEEP_US"), env::Text("MW2_POLL_YIELD"), env::Text("MW2_SLEEP0_YIELD"),
                                      env::Text("MW2_JQ_WAIT_US") };
            const waits::Title title{ { T_SMALL_YIELD_SLEEP_US, T_SMALL_POLL_YIELD, T_SLEEP0_YIELDS != 0, T_SMALL_JQ_WAIT_US },
                                      { T_YIELD_SLEEP_US, T_POLL_YIELD, T_SLEEP0_YIELDS != 0, T_JQ_WAIT_US } };
            Choices made{ waits::Choose(asked, title, small, false), waits::Choose(asked, title, small, true) };
            // Said where the title has waits of this kind or a switch names
            // one: what this run does with them, and on what ground.
            const bool smallOnly = T_SMALL_YIELD_SLEEP_US != T_YIELD_SLEEP_US || T_SMALL_POLL_YIELD != T_POLL_YIELD ||
                                   T_SMALL_JQ_WAIT_US != T_JQ_WAIT_US;
            const bool askedAny = asked.yieldSleepUs || asked.pollYield || asked.sleep0 || asked.jqWaitUs;
            if (smallOnly || askedAny || made.front.yieldSleepUs || made.front.pollYield || made.front.jqWaitUs)
            {
                char ground[200];
                if (smallOnly && small)
                    std::snprintf(ground, sizeof ground,
                                  "a Mali of %u shader core%s, the class of device this title's waits were measured on",
                                  MaliCores(), MaliCores() == 1 ? "" : "s");
                else if (smallOnly)
                    std::snprintf(ground, sizeof ground,
                                  "not a Mali of one or two shader cores, the one class of device this title's waits"
                                  " were measured on: left as on every other device");
                else
                    std::snprintf(ground, sizeof ground, "the title's own on every device");
                LOGI("waits: a thread that yields again within 50 us sleeps %u us (0: yields), a wait for no time that"
                     " finds nothing %s, a Sleep(0) %s, a job worker going round batches it can do nothing for sleeps"
                     " %u us a lap (0: never): %s%s; MW2_YIELD_SLEEP_US, MW2_POLL_YIELD, MW2_SLEEP0_YIELD and"
                     " MW2_JQ_WAIT_US say otherwise",
                     made.front.yieldSleepUs, PollWords(made.front.pollYield),
                     made.front.sleep0 ? "yields so" : "yields", made.front.jqWaitUs, ground,
                     askedAny ? ", and the switches given" : "");
            }
            // The state the game is in when nobody sees it (away.h): said where it is not the one above.
            if (made.away.yieldSleepUs != made.front.yieldSleepUs || made.away.pollYield != made.front.pollYield ||
                made.away.sleep0 != made.front.sleep0 || made.away.jqWaitUs != made.front.jqWaitUs)
                LOGI("waits: while the game is away (the screen off or another app in front, kept going for the others) nobody"
                     " sees it, and on every device a thread that yields again within 50 us sleeps %u us, a wait for no time"
                     " that finds nothing %s, a Sleep(0) %s, a job worker going round batches it can do nothing for sleeps"
                     " %u us a lap; the same switches decide there",
                     made.away.yieldSleepUs, PollWords(made.away.pollYield), made.away.sleep0 ? "yields so" : "yields",
                     made.away.jqWaitUs);
            return made;
        }();
        return choices;
    }

    // The set for the state of the pause gate now.
    const waits::Set& Now()
    {
        const Choices& choices = TheChoices();
        return away::Paused() ? choices.away : choices.front;
    }
}

bool waits::SmallDevice()
{
    static const bool small = [] {
        const uint32_t cores = MaliCores();
        return cores == 1 || cores == 2;
    }();
    return small;
}

uint32_t waits::YieldSleepUs() { return Now().yieldSleepUs; }
uint32_t waits::PollYield() { return Now().pollYield; }
bool waits::Sleep0Yields() { return Now().sleep0; }
uint32_t waits::JqWaitUs() { return Now().jqWaitUs; }
