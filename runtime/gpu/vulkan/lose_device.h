// MW2_DEBUG_LOSE_DEVICE=<seconds>: a lost Vulkan device on demand, to see on a
// device what a run that loses it leaves and says (the launcher's message and
// the driver's record, android.md "A game that loses the graphics chip"). A
// real loss cannot be had when it is wanted: a driver does it when it does.
//
// From that many seconds after the renderer is ready, every Vulkan result the
// renderer checks (vk::pipeline::Failed) is VK_ERROR_DEVICE_LOST whatever the
// driver said, as a real driver's answers are after a loss, so the run takes
// its real way out: the log's line, device-lost.txt on Android, the end of the
// run. Unset, empty or not a number of seconds: nothing is simulated.
#pragma once

#include <cstdlib>

namespace vk::lose_device
{
    // The seconds `value` names, or -1 where it names none: unset, empty, or
    // anything but digits with at most one point ("20", "7.5", ".5", "0"). A
    // sign, an exponent, a space or a unit ("5s") is no number here, so a key
    // that is misspelt does not lose the device at second 0.
    inline double ParseSeconds(const char* value)
    {
        if (!value || !*value) return -1.0;
        int digits = 0, points = 0;
        for (const char* at = value; *at; ++at)
        {
            if (*at == '.') points++;
            else if (*at >= '0' && *at <= '9') digits++;
            else return -1.0;
        }
        if (digits == 0 || points > 1) return -1.0;
        return std::strtod(value, nullptr);
    }

    // Whether the loss has begun `elapsed` seconds into the run, for the `at`
    // that ParseSeconds gave (-1: never).
    inline bool Begun(double at, double elapsed) { return at >= 0.0 && elapsed >= at; }
}
