// This run's answers to the title's busy waits (busy_waits.h).
#include "busy_waits.h"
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

    struct Choice
    {
        uint32_t yieldSleepUs = 0, pollYield = 0, jqWaitUs = 0;
        bool sleep0 = false;
    };

    const Choice& TheChoice()
    {
        static const Choice choice = [] {
            const bool small = waits::SmallDevice();
            const char* const yieldAsked = env::Text("MW2_YIELD_SLEEP_US");
            const char* const pollAsked = env::Text("MW2_POLL_YIELD");
            const char* const sleep0Asked = env::Text("MW2_SLEEP0_YIELD");
            const char* const jqAsked = env::Text("MW2_JQ_WAIT_US");
            Choice made;
            made.yieldSleepUs = uint32_t(waits::Pick(yieldAsked, small, T_SMALL_YIELD_SLEEP_US, T_YIELD_SLEEP_US));
            made.pollYield = uint32_t(waits::Pick(pollAsked, small, T_SMALL_POLL_YIELD, T_POLL_YIELD));
            made.sleep0 = waits::Pick(sleep0Asked, small, T_SLEEP0_YIELDS, T_SLEEP0_YIELDS) != 0;
            made.jqWaitUs = uint32_t(waits::Pick(jqAsked, small, T_SMALL_JQ_WAIT_US, T_JQ_WAIT_US));
            // Said where the title has waits of this kind or a switch names
            // one: what this run does with them, and on what ground.
            const bool smallOnly = T_SMALL_YIELD_SLEEP_US != T_YIELD_SLEEP_US || T_SMALL_POLL_YIELD != T_POLL_YIELD ||
                                   T_SMALL_JQ_WAIT_US != T_JQ_WAIT_US;
            const bool asked = yieldAsked || pollAsked || sleep0Asked || jqAsked;
            if (smallOnly || asked || made.yieldSleepUs || made.pollYield || made.jqWaitUs)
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
                     made.yieldSleepUs,
                     made.pollYield == 2 ? "yields so" : made.pollYield ? "yields" : "returns at once",
                     made.sleep0 ? "yields so" : "yields", made.jqWaitUs, ground,
                     asked ? ", and the switches given" : "");
            }
            return made;
        }();
        return choice;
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

uint32_t waits::YieldSleepUs() { return TheChoice().yieldSleepUs; }
uint32_t waits::PollYield() { return TheChoice().pollYield; }
bool waits::Sleep0Yields() { return TheChoice().sleep0; }
uint32_t waits::JqWaitUs() { return TheChoice().jqWaitUs; }
