// MW2_DEBUG_LOSE_DEVICE=<seconds> (runtime/gpu/vulkan/lose_device.h): the key
// that loses the Vulkan device on purpose, to see on a phone what a lost device
// leaves and says. It has to be off unless it is set to a number, and a number
// has to mean what it says:
//
//   * unset, empty, or anything that is not digits with at most one point
//     (a sign, a unit, an exponent, a space, hexadecimal, nan) is "off", so a
//     key that is misspelt can never lose the device at the start of a run;
//   * "0" is a real value (the first moment the renderer is ready), not "off";
//   * the loss has not begun before its second, has at it, and stays begun.
#include "gpu/vulkan/lose_device.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace
{
    int g_failures = 0;
    int g_checks = 0;

    void Check(bool ok, const std::string& what)
    {
        g_checks++;
        if (ok) return;
        g_failures++;
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    }

    void Is(const char* text, double seconds)
    {
        const double got = vk::lose_device::ParseSeconds(text);
        Check(std::fabs(got - seconds) < 1e-9, std::string("\"") + text + "\" is " + std::to_string(seconds) +
                                                   " seconds, not " + std::to_string(got));
    }

    void IsOff(const char* text)
    {
        Check(vk::lose_device::ParseSeconds(text) < 0.0, std::string("\"") + (text ? text : "(unset)") + "\" is off");
    }
}

int main()
{
    // Off.
    IsOff(nullptr);
    IsOff("");
    for (const char* text : { "-1", "+3", "5s", "5 s", "1e3", "1E3", " 5", "5 ", "0x10", "nan", "inf", "infinity", ".",
                              "..", "1.2.3", "abc", "5,5", "true", "yes", "--5", "5-", "\xd9\xa3" })
        IsOff(text);

    // A number of seconds.
    Is("0", 0.0);
    Is("00", 0.0);
    Is("0.0", 0.0);
    Is("1", 1.0);
    Is("20", 20.0);
    Is("007", 7.0);
    Is("7.5", 7.5);
    Is(".5", 0.5);
    Is("5.", 5.0);
    Is("12.25", 12.25);
    Is("3600", 3600.0);

    // 0 is a value, off is not.
    Check(vk::lose_device::Begun(vk::lose_device::ParseSeconds("0"), 0.0), "0 begins the moment the renderer is ready");
    Check(!vk::lose_device::Begun(vk::lose_device::ParseSeconds(nullptr), 0.0), "unset never begins");
    Check(!vk::lose_device::Begun(vk::lose_device::ParseSeconds(nullptr), 1e9), "unset never begins, however long the run");
    Check(!vk::lose_device::Begun(vk::lose_device::ParseSeconds("5s"), 1e9), "a misspelt value never begins");
    Check(!vk::lose_device::Begun(-1.0, 0.0), "off, at the start");

    // Not before its second, at it, and after.
    const double at = vk::lose_device::ParseSeconds("20");
    Check(!vk::lose_device::Begun(at, 0.0), "20 has not begun at 0");
    Check(!vk::lose_device::Begun(at, 19.999), "20 has not begun at 19.999");
    Check(vk::lose_device::Begun(at, 20.0), "20 has begun at 20");
    Check(vk::lose_device::Begun(at, 20.001), "20 has begun at 20.001");
    Check(vk::lose_device::Begun(at, 86400.0), "20 has begun a day on");
    for (double elapsed = 0.0; elapsed < 40.0; elapsed += 0.25)
        Check(vk::lose_device::Begun(at, elapsed) == (elapsed >= 20.0), "begun exactly from 20, at " + std::to_string(elapsed));

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
