// Which names the renderer asks a device for its dynamic rendering and dynamic
// state commands by, and what the driver self-test says of a driver that is
// not given them (runtime/gpu/vulkan/device_commands.h).
//
// Discord C0322: a Redmi Note 8 (Adreno 610, Android 10) on the app's Turnip,
// Vulkan 1.3.368. The self-test passed the driver and the renderer refused it:
// "the device did not give dynamic rendering or dynamic state commands". The
// instance had been made for Vulkan 1.1 (Android 10's loader answers
// vkEnumerateInstanceVersion with 1.1 whatever the driver is), Mesa returns a
// core command name (vkCmdBeginRendering) only to an instance made for the
// version that made it core, and returns the extension's name
// (vkCmdBeginRenderingKHR) only for an extension the device enabled, which
// Mesa built for Android 10 does not even list for VK_KHR_dynamic_rendering.
// The fake drivers below follow that rule.
#include "device_commands.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    using namespace vk::device_commands;

    int g_failures = 0;

    void Check(bool ok, const std::string& what)
    {
        if (ok) return;
        g_failures++;
        std::printf("FAILED: %s\n", what.c_str());
    }

    // An address that is told apart from the others by its number.
    Function Address(uint32_t n) { return reinterpret_cast<Function>(uintptr_t(n) + 1); }

    // A vkGetDeviceProcAddr on a table of names: the addresses, and every name it was asked.
    struct Table
    {
        std::vector<std::pair<std::string, Function>> names;
        std::vector<std::string> asked;

        void Add(const char* name) { names.emplace_back(name, Address(uint32_t(names.size()))); }
        void AddCore() { for (const Command& c : kCommands) Add(c.core); }
        void AddExtension() { for (const Command& c : kCommands) Add(c.extension); }

        Function operator()(const char* name)
        {
            asked.push_back(name);
            for (const auto& n : names)
                if (n.first == name) return n.second;
            return nullptr;
        }
        Function AddressOf(const char* name) const
        {
            for (const auto& n : names)
                if (n.first == name) return n.second;
            return nullptr;
        }
        bool Asked(const char* name) const
        {
            for (const std::string& a : asked)
                if (a == name) return true;
            return false;
        }
    };

    // Mesa's vk_device_get_proc_addr (vk_device_entrypoint_is_enabled): a core name for an instance made for
    // 1.3 or later, an extension's name for a device created with the extension. Nothing else.
    struct MesaDevice
    {
        uint32_t instanceVersion;
        bool dynamicRenderingExtension, dynamicStateExtension;

        Function operator()(const char* name) const
        {
            for (uint32_t id = 0; id < kCount; id++)
            {
                const Command& c = kCommands[id];
                if (std::strcmp(name, c.core) == 0)
                    return AtLeast(instanceVersion, 1, 3) ? Address(id) : nullptr;
                if (std::strcmp(name, c.extension) == 0)
                    return (c.rendering ? dynamicRenderingExtension : dynamicStateExtension) ? Address(id + 100) : nullptr;
            }
            return nullptr;
        }
    };

    Route MakeRoute(uint32_t instance, uint32_t device, bool rendering, bool state)
    {
        Route route;
        route.instanceVersion = instance;
        route.deviceVersion = device;
        route.dynamicRenderingExtension = rendering;
        route.dynamicStateExtension = state;
        return route;
    }

    std::string Read(const std::string& path)
    {
        std::ifstream file(path, std::ios::binary);
        std::ostringstream text;
        text << file.rdbuf();
        return text.str();
    }

    bool Contains(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
}

int main()
{
    constexpr uint32_t v10 = Version(1, 0), v11 = Version(1, 1), v12 = Version(1, 2), v13 = Version(1, 3);

    // ---- the version an instance asks for ---------------------------------------------------------------
    Check(AskedInstanceVersion(0) == v10, "a loader without vkEnumerateInstanceVersion is asked for 1.0");
    Check(AskedInstanceVersion(v10) == v10, "a loader that says 1.0 is asked for 1.0");
    Check(AskedInstanceVersion(v11) == v13, "Android 10's loader says 1.1 above a 1.3 Turnip: 1.3 is asked");
    Check(AskedInstanceVersion(v12) == v13, "a loader that says 1.2 is asked for 1.3");
    Check(AskedInstanceVersion(Version(1, 4)) == v13, "never above 1.3");
    Check(RetryInstanceVersion(v13, v11) == v11, "a driver that refused 1.3 is asked for what the loader said");
    Check(RetryInstanceVersion(v13, 0) == v10, "and 1.0 where it said nothing");
    Check(EffectiveVersion(v11, v13) == v11 && EffectiveVersion(v13, v11) == v11 && EffectiveVersion(v13, v13) == v13,
          "a device works at the lower of its instance's version and its own");
    Check(AtLeast(Version(1, 3) | 0x16F, 1, 3) && !AtLeast(v12 | 0xFFF, 1, 3), "the patch number does not count");

    // ---- 1.3 core names only -----------------------------------------------------------------------------
    {
        Table driver;
        driver.AddCore();
        const Route route = MakeRoute(v13, v13, false, false);
        const Resolved found = Resolve(driver, route);
        Check(found.Complete(), "a 1.3 device with core names only gives every command");
        for (uint32_t id = 0; id < kCount; id++)
            Check(found.address[id] == driver.AddressOf(kCommands[id].core), "the core name is the one taken");
        for (const Command& c : kCommands)
            Check(!driver.Asked(c.extension), std::string("an extension not enabled is not asked for: ") + c.extension);
        Check(Refusal(driver, route, false).empty(), "the renderer accepts it");
    }

    // ---- extension names only ----------------------------------------------------------------------------
    {
        Table driver;
        driver.AddExtension();
        const Route route = MakeRoute(v11, v11, true, true);
        const Resolved found = Resolve(driver, route);
        Check(found.Complete(), "a 1.1 device with both extensions gives every command by the extensions' names");
        for (const Command& c : kCommands)
            Check(!driver.Asked(c.core), std::string("a core name is not asked of a 1.1 device: ") + c.core);
        Check(Refusal(driver, route, false).empty(), "the renderer accepts it");
        // The same table on a device that has the dynamic state extension alone: the rendering commands are not given.
        Table half;
        half.AddExtension();
        const Resolved partial = Resolve(half, MakeRoute(v11, v11, false, true));
        Check(!partial.Complete() && Contains(partial.missing, "vkCmdBeginRendering") &&
                  Contains(partial.missing, "vkCmdEndRendering") && !Contains(partial.missing, "vkCmdSetCullMode"),
              "without the rendering extension the two rendering commands are the ones missing");
        Check(!half.Asked("vkCmdBeginRenderingKHR"), "an extension the device was not made with is not asked for");
    }

    // ---- both ---------------------------------------------------------------------------------------------
    {
        Table driver;
        driver.AddExtension();
        driver.AddCore();
        const Route route = MakeRoute(v13, v13, true, true);
        const Resolved found = Resolve(driver, route);
        Check(found.Complete(), "a device with both names gives every command");
        for (uint32_t id = 0; id < kCount; id++)
            Check(found.address[id] == driver.AddressOf(kCommands[id].extension),
                  "the extension's name is asked first where the device was made with it");
        // The extension on, Vulkan 1.1: only the extension's names serve, though the table has the others.
        Table older;
        older.AddCore();
        older.AddExtension();
        const Resolved low = Resolve(older, MakeRoute(v11, v13, true, true));
        Check(low.Complete(), "extension names serve a device whose instance is 1.1");
        for (const Command& c : kCommands)
            Check(!older.Asked(c.core), "a device working at 1.1 is not asked for a core name");
    }

    // ---- neither ------------------------------------------------------------------------------------------
    {
        Table driver;
        const Route route = MakeRoute(v13, v13, true, true);
        const Resolved found = Resolve(driver, route);
        Check(!found.Complete(), "an empty driver gives nothing");
        for (const Command& c : kCommands)
            Check(Contains(found.missing, c.core) && Contains(found.missing, c.extension),
                  std::string("every command is named by both its names: ") + c.core);
        const std::string refusal = Refusal(driver, route, false);
        Check(!refusal.empty() && Contains(refusal, "vkCmdBeginRenderingKHR/vkCmdBeginRendering") &&
                  Contains(refusal, "vkCmdSetStencilOpEXT/vkCmdSetStencilOp"),
              "the refusal names which commands were missing: " + refusal);
        Check(Refusal(driver, route, true).empty(), "a device on render passes needs none of them");
    }

    // ---- one command short ----------------------------------------------------------------------------------
    {
        Table driver;
        for (const Command& c : kCommands)
            if (std::strcmp(c.core, "vkCmdSetStencilOp") != 0) driver.Add(c.core);
        const Route route = MakeRoute(v13, v13, false, false);
        const std::string refusal = Refusal(driver, route, false);
        Check(Contains(refusal, "vkCmdSetStencilOp") && !Contains(refusal, "vkCmdSetCullMode") &&
                  !Contains(refusal, "vkCmdBeginRendering"),
              "only the missing command is named: " + refusal);
        Check(Contains(refusal, "asked for Vulkan 1.3") && Contains(refusal, "VK_KHR_dynamic_rendering not enabled"),
              "and how the device was made: " + refusal);
    }

    // ---- C0322: Mesa's rule, Android 10's loader, a 1.3 Turnip --------------------------------------------------
    {
        // What the app did: asked for what the loader said (1.1). Android-strict Mesa lists VK_EXT_extended_dynamic_state
        // (EXT extensions all pass) and not VK_KHR_dynamic_rendering (Android 13): the log's "dynamic rendering yes
        // (extension no), extended dynamic state yes (extension yes)".
        const MesaDevice before{ v11, false, true };
        const Route was = MakeRoute(v11, v13, false, true);
        const Resolved refused = Resolve(before, was);
        Check(!refused.Complete(), "C0322 as it was: a 1.3 device under a 1.1 instance is not given dynamic rendering");
        Check(refused.missing == "vkCmdBeginRendering, vkCmdEndRendering",
              "the two commands of dynamic rendering are the ones missing, the seven state commands came by the "
              "extension's names: " + refused.missing);
        Check(!was.Core13(), "which is a device that works at 1.1, so it is not given 1.3's feature structures");
        const std::string was_refusal = Refusal(before, was, false);
        Check(Contains(was_refusal, "asked for Vulkan 1.1") && Contains(was_refusal, "device reports 1.3") &&
                  Contains(was_refusal, "VK_KHR_dynamic_rendering not enabled") &&
                  Contains(was_refusal, "VK_EXT_extended_dynamic_state enabled"),
              "the refusal says how the device was made: " + was_refusal);

        // What it does now: asks for 1.3.
        const MesaDevice after{ AskedInstanceVersion(v11), false, true };
        const Route is = MakeRoute(AskedInstanceVersion(v11), v13, false, true);
        Check(is.Core13(), "asked for 1.3 the device works at 1.3");
        const Resolved given = Resolve(after, is);
        Check(given.Complete(), "C0322 as it is: every command is given");
        Check(given.address[kBeginRendering] == Address(kBeginRendering) &&
                  given.address[kSetCullMode] == Address(kSetCullMode + 100),
              "dynamic rendering by its core names, the state commands by the extension's (both enabled and core)");
        Check(Refusal(after, is, false).empty(), "the renderer and the self-test accept it");

        // The same instance version with the extension enabled (Mesa not built for Android).
        const MesaDevice withExtension{ v11, true, true };
        Check(Resolve(withExtension, MakeRoute(v11, v13, true, true)).Complete(),
              "or by the extensions' names, where the device was made with them");
        Check(!Resolve(withExtension, MakeRoute(v11, v13, false, false)).Complete(),
              "a route that does not say the extension is enabled does not ask for its names");
    }

    // ---- the self-test and the renderer ask the same list ---------------------------------------------------
    {
        // Both call the one function; a device is accepted by one only if the other accepts it.
        for (int variant = 0; variant < 6; variant++)
        {
            const uint32_t instance = variant < 3 ? v11 : v13;
            const bool extension = variant % 3 == 1, both = variant % 3 == 2;
            const MesaDevice driver{ instance, extension || both, extension || both };
            const Route route = MakeRoute(instance, v13, extension || both, extension || both);
            const std::string renderer = Refusal(driver, route, false);
            const std::string selftest = Refusal(driver, route, false);
            Check(renderer == selftest, "the renderer and the self-test agree");
            Check(renderer.empty() == Resolve(driver, route).Complete(), "a refusal is a missing command");
        }

        // The source says so too: nothing but the shared header names these commands, and the renderer and the
        // self-test both go through Refusal.
        const std::string dir = MW2_VULKAN_SOURCES;
        const std::string renderer = Read(dir + "/renderer.cpp");
        const std::string selftest = Read(dir + "/selftest.cpp");
        Check(Contains(renderer, "Refusal("), "renderer.cpp asks device_commands::Refusal");
        Check(Contains(selftest, "Refusal("), "selftest.cpp asks device_commands::Refusal");
        std::set<std::string> literals;
        for (const Command& c : kCommands)
        {
            literals.insert(std::string("\"") + c.core);
            literals.insert(std::string("\"") + c.extension);
        }
        for (const char* file : { "renderer.cpp", "selftest.cpp", "backdrop.cpp", "sharpen.cpp", "display_table.cpp",
                                  "pipeline.cpp", "presenter.cpp", "renderer_draw.cpp", "renderer_targets.cpp" })
        {
            const std::string text = Read(dir + "/" + file);
            Check(!text.empty(), std::string("read ") + file);
            for (const std::string& literal : literals)
                Check(!Contains(text, (literal + "\"").c_str()),
                      std::string(file) + " asks the driver for " + literal.substr(1) + " by name itself");
        }
    }

    if (g_failures) std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
