#pragma once
// What the player set in the launcher (launcher/settings.cpp) or wrote by
// hand, kept in the file .env as a line each of NAME=value. Any MW2_ switch
// can be there (docs/switches.md).
#include <filesystem>
#include <string>

namespace settings
{
    // Puts the file's switches in the environment, where the rest of the
    // runtime reads them. One already set there is left as it is, so a
    // switch given on the command line still decides. Called once, before
    // anything reads a switch. Returns what it set, for the log, with the
    // value of any *PASSWORD* switch hidden.
    std::string Load(const std::filesystem::path& file);

    // The graphics driver's own variables (Mesa's FD_DEV_FEATURES, TU_DEBUG,
    // IR3_SHADER_DEBUG, MESA_*, and a community PanVK's PANVK_*, PAN_* and
    // BIFROST_*) from a file of NAME=value lines, set the way Load sets a
    // switch and returning what it set. Only names that start with one of
    // kDriverVariablePrefixes are taken; the file's other lines are left
    // alone, as are blank values, comments (#) and a variable the
    // environment already has. The Android app reads the game folder's .env
    // with this: a player cannot start the process with variables of its own.
    std::string LoadDriverVariables(const std::filesystem::path& file);

    // The one list of what a driver's variable may start with: what
    // LoadDriverVariables takes from the .env, and what the log and the
    // report say the driver was opened with (android/driver.cpp).
    inline constexpr const char* kDriverVariablePrefixes[] = { "FD_", "TU_", "IR3_", "MESA_", "PANVK_", "PAN_", "BIFROST_" };

    // Whether a name is one of those LoadDriverVariables takes.
    bool IsDriverVariable(const std::string& name);

    // The diagnostic and experiment switches a release build of the Android
    // app takes from the game folder's .env: traces, dumps, timings and
    // counters (MW2_TRACE_*, MW2_DUMP_*, MW2_TIME_*, MW2_COUNT_*, MW2_DEBUG_*,
    // MW2_STUTTERS, MW2_REPORT, ...) and the renderer's experiments a player
    // is asked to try (MW2_PIXEL_*, MW2_VERTEX_TEXELS, ...). Not the app's
    // own settings (MW2_SHADOWS, MW2_FPS_LIMIT, ...), so a .env copied from a
    // PC build cannot override what the player chose.
    bool IsDiagnosticSwitch(const std::string& name);

    // Those lines of the file, set as LoadDriverVariables sets a variable and
    // returning what it set. A switch the process already has keeps its value,
    // which is how the app's own settings (set before the run starts, an
    // empty one included) win over the file. Remembered for the report.
    std::string LoadDiagnosticSwitches(const std::filesystem::path& file);

    // What LoadDiagnosticSwitches last set, "NAME=value NAME=value", or "".
    const std::string& DiagnosticSwitchesLoaded();
}
