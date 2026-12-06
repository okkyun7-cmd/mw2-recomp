#pragma once
// The pipelines a level is known to be drawn with, compiled before it is.
//
// A pipeline is a pair of programs and the state they are drawn with, and the
// state is nowhere in what a title loads: a run's own draws are the only
// place it is (renderer_pipelines.cpp). So the first time a level is played
// each of its pipelines is compiled when a draw first asks for it -- a tenth
// to a third of a second each on a Mali, three to four hundred of them in a
// level of Black Ops, one at a time and most of them as play begins: its
// surfaces come in one by one, the renderer's thread stands still for the
// ones it may not skip, and a processor core compiles through the first half
// minute of play.
//
// The app carries the list of a level's pipelines as runs of it built them
// (known_<title>.inc, written by tools/known_pipelines.py from those runs'
// logs: the names of the programs and the state they were drawn with,
// nothing of the title's own). The title's loader hands over each program as
// it makes it (shader_preload.cpp), minutes or seconds before the first draw
// with it; a pipeline of the list is built by the warm-up's threads once both
// of its programs are there, as a later visit's recorded ones are, behind the
// loading screen.
//
// What a list is keyed by, and what a wrong list costs. A list is a build's
// title's (known_pipelines.cpp), and an entry is the key a draw looks its
// pipeline up by: two program names, the two attachment formats, the
// topology, the blend control, the colour mask and the sample count. A name
// is the hash of a program's microcode (and of which form of it is built:
// with its depth clamped, with the console's gamma curve undone in some
// slots), so it names that program in whatever executable holds it and no
// other program. An entry therefore does one of two things. Its key is one a
// draw asks for: the pipeline built for it is the one the draw would have
// had built, by the same routine from the same key, only sooner. Or no draw
// asks for it -- another level, a title update with other programs, a device
// that draws into other formats or asks for other forms of a program -- and
// then it is never looked up: its programs are never both handed over and
// nothing is built, or it is built and costs its compile and its memory.
// Never a pipeline other than the one a draw asks for, and never one less:
// what a level needs beyond its list is compiled at the draw, as before.
//
// So a list can only be late or wasteful, and which it is depends on the
// device: it is used where its formats are the device's, the device makes
// whole pipelines by dynamic rendering, and either the device is of the
// class the list was made and measured on or MW2_KNOWN_PIPELINES=1 says so
// (renderer.cpp, StartKnown in renderer_pipelines.cpp; docs/switches.md).
// Not with the programs built without the alpha test (MW2_UNTESTED_PROGRAMS),
// which draws ask for under names no list here has.
//
// A list is made again, or added to, from the logs of runs of the renderer it
// is for, with the app's defaults, on such a device (the list's own name
// first among the sources keeps what it has):
//   python tools/known_pipelines.py known_<title>.inc known_<title>.inc <a run>/game.log ...
// and the run's last lines say how much of its list a run used
// (`renderer: MW2_KNOWN_PIPELINES: ...`).
//
// This header is the list, how a program just loaded is told to be one it
// names, and what is done with the programs it does not. No device in it
// (tests/known_pipelines_test.cpp).
#include "bindings.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace vk::known
{
    // A pipeline's key as a run's log has it (`building pipeline`), which is
    // renderer_state.h's Recorded without the registers a pipeline of
    // dynamic rendering does not hold.
    struct Pipeline
    {
        uint64_t vertexShader, pixelShader;
        uint32_t colourFormat, depthFormat, topology, blendControl, colourMask, samples;
    };

    // The titles the app carries a list for.
    enum class Title { None, BlackOps, BlackOpsMultiplayer, CallOfDuty4, CallOfDuty4Multiplayer, ModernWarfare3Multiplayer };

    // This build's title's list: empty where it has none (known_pipelines.cpp).
    std::span<const Pipeline> List();

    // The title this build's list is of (None: it has none; known_pipelines.cpp).
    Title ThisTitle();

    // What a name says of the program whose microcode hashes to `program`, as
    // the draws name the programs they are made with (ShaderFor): the
    // program as loaded; a pixel program built to undo the console's gamma
    // curve in some slots; a vertex program with its depth clamped. `named`
    // false: not a name of it, or a name of a form no list here has (a pixel
    // program built without the alpha test).
    struct Variant
    {
        bool named = false;
        uint32_t readBack = 0;
        bool unclipped = false;
    };
    constexpr Variant VariantOf(bool pixel, uint64_t name, uint64_t program)
    {
        Variant variant;
        if (!pixel)
        {
            variant.unclipped = name == bindings::UnclippedProgram(program);
            variant.named = variant.unclipped || name == program;
            return variant;
        }
        variant.named = bindings::ReadBackSlots(name, program, variant.readBack);
        if (!variant.named) variant.readBack = 0;
        return variant;
    }

    // The names a list has for a program, found by the hash of its microcode.
    class Names
    {
    public:
        Names() = default;
        explicit Names(std::span<const Pipeline> list)
        {
            for (const Pipeline& pipeline : list)
            {
                m_vertex.push_back(pipeline.vertexShader);
                m_pixel.push_back(pipeline.pixelShader);
            }
            for (std::vector<uint64_t>* names : { &m_vertex, &m_pixel })
            {
                std::sort(names->begin(), names->end());
                names->erase(std::unique(names->begin(), names->end()), names->end());
            }
        }

        // `each(name)` for every name in the list that VariantOf takes for
        // one of the program hashing to `hash`; how many it offered, none
        // where the list does not name the program. A pixel program's name
        // with slots to read back in is its hash and a count of 32 bits, so
        // a name within that of the hash is offered too, which another
        // program's is once in billions: whoever builds it looks at what the
        // slots come to in the program (Translation::readBack).
        template <class Each> size_t Of(bool pixel, uint64_t hash, Each&& each) const
        {
            size_t offered = 0;
            if (!pixel)
            {
                for (const uint64_t name : { hash, bindings::UnclippedProgram(hash) })
                    if (std::binary_search(m_vertex.begin(), m_vertex.end(), name))
                    {
                        each(name);
                        offered++;
                    }
                return offered;
            }
            for (auto at = std::lower_bound(m_pixel.begin(), m_pixel.end(), hash);
                 at != m_pixel.end() && *at - hash <= UINT32_MAX; ++at)
            {
                each(*at);
                offered++;
            }
            return offered;
        }

    private:
        // Sorted, each name once.
        std::vector<uint64_t> m_vertex, m_pixel;
    };

    // Whether a program the title's loader has just handed over is the
    // renderer's shader workers' too (PrepareShader), in a title whose every
    // program went to them before it had a list (T_SHADERS_ELSE_PREPARED,
    // shader_preload.cpp). `listDecides`: a list is in use, and the renderer
    // has said so; where none is, or the renderer is not up to say, every
    // program goes, as it did. Where a list decides, the programs it names
    // are built by the warm-up with the pipelines of the list they are in,
    // and a worker compiling them as well would do the work twice. **A
    // program it does not name is the workers' as it was**: a list is one
    // level's, and another level of the title loads programs it has no
    // name for, which nothing else would compile before the draw that waits
    // for each of them.
    constexpr bool ToWorkers(bool listDecides, bool named) { return !listDecides || !named; }

    // Whether a title's list is used where MW2_KNOWN_PIPELINES is unset: what a list pays and costs is a title's, so the title decides as well as the device.
    // Every list the app carries is on by default; Black Ops' multiplayer, whose list a single first-gate run suspected of costing frame rate, was measured
    // again against itself with the list off (CHANGELOG.md has the figures) and keeps it. A title whose list did not pay would be false here, and
    // `MW2_KNOWN_PIPELINES=1` would still try it.
    constexpr bool TitleDefault(Title title) { return title != Title::None; }

    // The rule renderer.cpp applies where the switch is unset: a list is in use on a Mali of one or two shader cores (the class the lists were made and
    // measured on) and in a title whose list pays there.
    constexpr bool OnByDefault(bool arm, bool smallMali, Title title) { return arm && smallMali && TitleDefault(title); }
}
