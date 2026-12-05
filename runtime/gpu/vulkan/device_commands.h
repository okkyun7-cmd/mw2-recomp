#pragma once
// The device commands the renderer cannot draw without when it draws with
// dynamic rendering and extended dynamic state, which name each is asked for
// by, and what the driver says when it is not given them: the rule alone, with
// no Vulkan header in it (tests/device_commands_test.cpp). renderer.cpp and
// the driver self-test (selftest.cpp) ask the same list the same way, so a
// driver the renderer would refuse is not one the test passes.
//
// Why a command can be missing on a device that says it has the feature. A
// device-level command has two names: the extension's (vkCmdBeginRenderingKHR,
// vkCmdSetCullModeEXT) and, from Vulkan 1.3, the core one (vkCmdBeginRendering,
// vkCmdSetCullMode). Which of them vkGetDeviceProcAddr returns is the
// driver's rule, and Mesa's (src/vulkan/runtime/vk_device.c,
// vk_dispatch_table_gen.py: vk_device_entrypoint_is_enabled) is:
//   - a core name only where the INSTANCE was created with an apiVersion at
//     least the version that made it core -- the physical device's own
//     version does not count;
//   - an extension's name only where the DEVICE was created with that
//     extension enabled.
// Neither route is open by itself for dynamic rendering on Android 10 with
// Turnip: Android's loader
// answers vkEnumerateInstanceVersion with 1.1 whatever the driver is
// (frameworks/native/vulkan/libvulkan/api.cpp, android10-release), so an
// instance made as high as it says is a 1.1 one, and Mesa built for Android
// (its default, android-strict) lists no KHR extension that Android's CTS
// allowed after the platform it was built for (vk_extensions.py,
// ALLOWED_ANDROID_VERSION: VK_KHR_dynamic_rendering from Android 13, the
// build here is for API 29), though every EXT one. A 1.3 device that
// reports dynamic rendering is then given neither vkCmdBeginRendering nor
// vkCmdEndRendering, while the seven state commands come by the names of
// VK_EXT_extended_dynamic_state (Discord C0322).
// So the instance asks for 1.3 where the loader has the command at all
// (AskedInstanceVersion): a device's functionality is the lower of the
// version asked and the device's own, which the specification says
// outright, and a driver of 1.1 or later must not refuse any apiVersion.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>

namespace vk::device_commands
{
    // The version numbers as VK_MAKE_API_VERSION(0, major, minor, 0) packs them.
    constexpr uint32_t Version(uint32_t major, uint32_t minor) { return (major << 22) | (minor << 12); }
    constexpr uint32_t Major(uint32_t version) { return (version >> 22) & 0x7F; }
    constexpr uint32_t Minor(uint32_t version) { return (version >> 12) & 0x3FF; }
    constexpr bool AtLeast(uint32_t version, uint32_t major, uint32_t minor)
    {
        return Major(version) > major || (Major(version) == major && Minor(version) >= minor);
    }

    // The apiVersion an instance is created asking for, given what
    // vkEnumerateInstanceVersion answered (0 where the loader has no such
    // command: a Vulkan 1.0 loader). Vulkan 1.3 where it answered at all: the
    // loader's answer is the INSTANCE's version, and Android's before 13 says
    // 1.1 above a 1.3 driver (see above); what a device may use is the lower
    // of this and its own version (EffectiveVersion), so asking high costs a
    // device nothing it has not got. A 1.0 loader is asked for 1.0: it was
    // required to refuse more.
    constexpr uint32_t AskedInstanceVersion(uint32_t enumerated)
    {
        return AtLeast(enumerated, 1, 1) ? Version(1, 3) : Version(1, 0);
    }

    // What to ask when vkCreateInstance refused AskedInstanceVersion
    // (VK_ERROR_INCOMPATIBLE_DRIVER, which a driver of 1.1 or later should
    // never give): the loader's own answer, as the app always did before.
    constexpr uint32_t RetryInstanceVersion(uint32_t asked, uint32_t enumerated)
    {
        return std::min(asked, AtLeast(enumerated, 1, 1) ? enumerated : Version(1, 0));
    }

    // The version a device works at: the lower of what its instance was
    // created asking for and what its physical device reports.
    constexpr uint32_t EffectiveVersion(uint32_t instanceAsked, uint32_t physical)
    {
        return std::min(instanceAsked, physical);
    }

    // What a device was created with, which is what decides the names that are
    // valid to ask it for. `extension` flags are the device extensions named
    // in vkCreateDevice's list (not merely offered).
    struct Route
    {
        uint32_t instanceVersion = Version(1, 0);   // the apiVersion the instance was created with
        uint32_t deviceVersion = Version(1, 0);     // VkPhysicalDeviceProperties::apiVersion
        bool dynamicRenderingExtension = false;     // VK_KHR_dynamic_rendering enabled
        bool dynamicStateExtension = false;         // VK_EXT_extended_dynamic_state enabled

        uint32_t Effective() const { return EffectiveVersion(instanceVersion, deviceVersion); }
        bool Core13() const { return AtLeast(Effective(), 1, 3); }
    };

    enum Id : uint32_t
    {
        kBeginRendering,
        kEndRendering,
        kSetCullMode,
        kSetFrontFace,
        kSetDepthTestEnable,
        kSetDepthWriteEnable,
        kSetDepthCompareOp,
        kSetStencilTestEnable,
        kSetStencilOp,
        kCount
    };

    struct Command
    {
        const char* extension;   // vkCmd...KHR / vkCmd...EXT
        const char* core;        // vkCmd..., from Vulkan 1.3
        bool rendering;          // VK_KHR_dynamic_rendering's, else VK_EXT_extended_dynamic_state's
    };

    // The renderer's `dispatch` (renderer_state.h) in this order.
    constexpr Command kCommands[kCount] = {
        { "vkCmdBeginRenderingKHR", "vkCmdBeginRendering", true },
        { "vkCmdEndRenderingKHR", "vkCmdEndRendering", true },
        { "vkCmdSetCullModeEXT", "vkCmdSetCullMode", false },
        { "vkCmdSetFrontFaceEXT", "vkCmdSetFrontFace", false },
        { "vkCmdSetDepthTestEnableEXT", "vkCmdSetDepthTestEnable", false },
        { "vkCmdSetDepthWriteEnableEXT", "vkCmdSetDepthWriteEnable", false },
        { "vkCmdSetDepthCompareOpEXT", "vkCmdSetDepthCompareOp", false },
        { "vkCmdSetStencilTestEnableEXT", "vkCmdSetStencilTestEnable", false },
        { "vkCmdSetStencilOpEXT", "vkCmdSetStencilOp", false },
    };

    // The names `id` may be asked for under `route`, in the order to ask:
    // the extension's where the device was created with it, then the core
    // name where the device works at Vulkan 1.3. A name the device was not
    // created for is never asked (a driver may hand one back all the same,
    // and calling it would be invalid). Returns how many.
    inline uint32_t Names(Id id, const Route& route, const char* (&names)[2])
    {
        const Command& command = kCommands[id];
        const bool extension = command.rendering ? route.dynamicRenderingExtension : route.dynamicStateExtension;
        uint32_t count = 0;
        if (extension) names[count++] = command.extension;
        if (route.Core13()) names[count++] = command.core;
        return count;
    }

    using Function = void (*)();

    struct Resolved
    {
        Function address[kCount] = {};
        // What was not given, by every name it was asked for, separated by
        // commas; empty where each command was.
        std::string missing;
        bool Complete() const { return missing.empty(); }
    };

    // Asks `lookup` (a vkGetDeviceProcAddr on the device: name in, address or
    // null out) for each command by the names the route allows.
    template <class Lookup>
    Resolved Resolve(Lookup&& lookup, const Route& route)
    {
        Resolved found;
        for (uint32_t id = 0; id < kCount; id++)
        {
            const char* names[2] = {};
            const uint32_t count = Names(Id(id), route, names);
            for (uint32_t i = 0; i < count && !found.address[id]; i++)
                found.address[id] = lookup(names[i]);
            if (found.address[id]) continue;
            if (!found.missing.empty()) found.missing += ", ";
            if (!count)
                found.missing += kCommands[id].core;
            else
            {
                found.missing += names[0];
                if (count > 1) { found.missing += "/"; found.missing += names[1]; }
            }
        }
        return found;
    }

    // One command alone, for the parts that draw with dynamic rendering only
    // (the backdrop, the sharpening pass, the display table).
    template <class Lookup>
    Function Find(Lookup&& lookup, const Route& route, Id id)
    {
        const char* names[2] = {};
        const uint32_t count = Names(id, route, names);
        for (uint32_t i = 0; i < count; i++)
            if (Function found = lookup(names[i])) return found;
        return nullptr;
    }

    // How the device was made, for the line that says why a command is missing.
    inline std::string Describe(const Route& route)
    {
        char text[240];
        std::snprintf(text, sizeof text,
                      "the instance asked for Vulkan %u.%u and the device reports %u.%u, so it works at %u.%u; "
                      "VK_KHR_dynamic_rendering %s, VK_EXT_extended_dynamic_state %s",
                      Major(route.instanceVersion), Minor(route.instanceVersion),
                      Major(route.deviceVersion), Minor(route.deviceVersion),
                      Major(route.Effective()), Minor(route.Effective()),
                      route.dynamicRenderingExtension ? "enabled" : "not enabled",
                      route.dynamicStateExtension ? "enabled" : "not enabled");
        return text;
    }

    // The renderer's verdict on a device and the driver self-test's, one
    // function so that the two cannot differ: empty where the renderer can
    // start on the device (a device that draws with render passes needs none
    // of these commands), else the text naming what the driver did not give.
    template <class Lookup>
    std::string Refusal(Lookup&& lookup, const Route& route, bool legacyMode, Resolved* resolved = nullptr)
    {
        Resolved found = Resolve(lookup, route);
        const bool refused = !legacyMode && !found.Complete();
        if (resolved) *resolved = found;
        if (!refused) return {};
        return "the driver gave no " + found.missing + ", which the renderer needs (" + Describe(route) + ")";
    }
}
