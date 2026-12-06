#pragma once
// The recorded pipelines a pixel program with the generated parameter takes
// the place of: the rule alone, with no device in it
// (tests/superseded_records_test.cpp); renderer_pipelines.cpp applies it
// (Supersede, PrewarmFromCache, the warm-up's BuildTaken).
//
// A run's list of pipelines (State::recorded) is written to the shader cache
// and built again at the next start, before a draw needs them. A pixel
// program drawn with the generated parameter goes by another name
// (bindings::ParamGenProgram), and a title asks for the parameter with the
// program, in every draw of it: so the pipelines a run from before the
// parameter recorded under the program's own name are drawn by nothing once
// there is one. Left in the list they were built at every start for ever --
// 357 of the 573 a Black Ops III campaign had recorded, 376 of its
// multiplayer's 553 -- because every record loaded is written back.
//
// The cache cannot say which they are: a record holds no SQ_PROGRAM_CNTL
// and no SQ_CONTEXT_MISC, and what a program reads does not tell the
// parameter from an interpolator (the one a vertex program leaves unwritten
// names it in 2 of those 357). The run can, exactly: when the program with
// the parameter is first built -- at the draw that asks for it, or at a
// start from the cache a run that drew it wrote -- the name the same
// microcode has without it is that name changed back, since the change is
// its own inverse. From then on the records under it are superseded: they
// leave the list, so they are not written back; a start's list is given
// without them; the warm-up passes by the ones it has not reached; and each
// is asked of the warm-up under the name that took its place, the same
// states, which the title is about to draw.
//
// A title that never asks builds no such program, so nothing of its list is
// touched, and neither is anything with the parameter switched off
// (MW2_NO_PARAM_GEN=1), whose draws are the old names'.
//
// The shaders the superseded records named leave the cache file too
// (Unwritten): the program under the old name (a draw looks it up first and
// translates it again when it is not there, once a start, for the programs
// it draws) and the vertex programs only those records used. A Black Ops III
// phone's cache held 884 shaders for 492 pipelines after an update, 322 of
// them such, and reading them was about 150 ms before the first frame of
// every start. A shader a remaining record names stays, whatever name that
// record has it under; so does every shader no superseded record concerns,
// the warm-up's before any pipeline exists among them.
//
// What the draw read from that program's translation, and so what is kept
// in its place (Notes): a draw of a program under its old name asks the
// module for nothing but which interpolators it reads (ParamGenOf: the
// temporary the title names is the parameter where the program reads it).
// A small note per old name, `name -> interpolatorMask`, follows the
// records in the cache file, written only when there is one, so a start from
// that cache goes from the old name straight to the new without translating
// the old (renderer_draw.cpp, PixelFromNote). A file without notes (every
// one written before this) is read as it was, and a title that never asks
// writes no note and the bytes it always did. Where the note does not answer
// (a draw that does not ask for the parameter this time, a program with a
// read-back) the old name is translated as it was.
//
// What this does not make cheap: the pipelines built under the new names are
// new to the driver. The new module is another module, so its cache has no
// entry for them: after the update a Black Ops III multiplayer start built 333
// pipelines under new names, 329 of them real compiles on Turnip, 28.7 s
// added up over the worker threads (86 ms each, 358 ms the longest), once.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vk::superseded
{
    // The pixel programs' names whose pipelines nothing draws any more.
    using Names = std::unordered_set<uint64_t>;

    // `pixel` is superseded from now on: its records leave `recorded`, the
    // rest in the order they were in, and are handed back in `dropped`.
    // `Recorded` is State's record of a pipeline (its `pixelShader`).
    template <class Recorded>
    void Supersede(Names& names, std::vector<Recorded>& recorded, uint64_t pixel, std::vector<Recorded>& dropped)
    {
        names.insert(pixel);
        dropped.clear();
        const auto kept = std::stable_partition(recorded.begin(), recorded.end(),
                                                [pixel](const Recorded& record) { return record.pixelShader != pixel; });
        dropped.assign(kept, recorded.end());
        recorded.erase(kept, recorded.end());
    }

    // The vertex programs of records that left, to be written only if a
    // remaining record names them (Unwritten).
    template <class Recorded>
    void NoteVertices(Names& vertices, const std::vector<Recorded>& dropped)
    {
        for (const Recorded& record : dropped) vertices.insert(record.vertexShader);
    }

    // A list read from the cache without the superseded records, the rest in
    // their order; how many were left out, their vertex programs noted.
    template <class Recorded>
    size_t Drop(const Names& names, std::vector<Recorded>& wanted, Names& vertices)
    {
        if (names.empty()) return 0;
        return size_t(std::erase_if(wanted, [&](const Recorded& record) {
            if (!names.contains(record.pixelShader)) return false;
            vertices.insert(record.vertexShader);
            return true;
        }));
    }

    // The shaders the cache is written without: the superseded programs and
    // the vertex programs of the records that left, but not one that a record
    // still in `recorded` names, as its vertex or its pixel program. Empty
    // when nothing was superseded, so the file is as it always was.
    template <class Recorded>
    Names Unwritten(const Names& names, const Names& vertices, const std::vector<Recorded>& recorded)
    {
        Names out = names;
        out.insert(vertices.begin(), vertices.end());
        if (out.empty()) return out;
        for (const Recorded& record : recorded)
        {
            out.erase(record.vertexShader);
            out.erase(record.pixelShader);
        }
        return out;
    }

    // `name -> interpolatorMask` of the superseded pixel programs.
    using Notes = std::unordered_map<uint64_t, uint32_t>;

    // The notes to write: those loaded, and one for each superseded name
    // whose module is there to read the mask from (`maskOf(name, mask)`),
    // in the order of the names, so that the same list gives the same bytes.
    template <class MaskOf>
    std::vector<std::pair<uint64_t, uint32_t>> NotesToWrite(const Names& names, const Notes& loaded, MaskOf maskOf)
    {
        std::vector<std::pair<uint64_t, uint32_t>> out(loaded.begin(), loaded.end());
        for (const uint64_t name : names)
        {
            uint32_t mask = 0;
            if (!loaded.contains(name) && maskOf(name, mask)) out.emplace_back(name, mask);
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    inline constexpr uint32_t kNotesMagic = 0x45544F4E;   // "NOTE"

    // After the cache's records: the magic, the count, then name and mask
    // for each. Nothing at all when there is none.
    inline std::vector<uint8_t> EncodeNotes(const std::vector<std::pair<uint64_t, uint32_t>>& notes)
    {
        std::vector<uint8_t> out;
        if (notes.empty()) return out;
        const uint32_t head[2] = { kNotesMagic, uint32_t(notes.size()) };
        out.resize(sizeof head + notes.size() * 12);
        std::memcpy(out.data(), head, sizeof head);
        uint8_t* at = out.data() + sizeof head;
        for (const auto& [name, mask] : notes)
        {
            std::memcpy(at, &name, 8);
            std::memcpy(at + 8, &mask, 4);
            at += 12;
        }
        return out;
    }

    // What follows the records: nothing, or notes; anything else is not
    // notes and is ignored, as a build before them ignored all of it.
    inline void DecodeNotes(const uint8_t* bytes, size_t size, Notes& out)
    {
        uint32_t head[2]{};
        if (size < sizeof head) return;
        std::memcpy(head, bytes, sizeof head);
        if (head[0] != kNotesMagic || head[1] > 50000 || size - sizeof head < size_t(head[1]) * 12) return;
        const uint8_t* at = bytes + sizeof head;
        for (uint32_t i = 0; i < head[1]; i++, at += 12)
        {
            uint64_t name;
            uint32_t mask;
            std::memcpy(&name, at, 8);
            std::memcpy(&mask, at + 8, 4);
            out[name] = mask;
        }
    }

    // The record under the name that took its place.
    template <class Recorded>
    constexpr Recorded Renamed(Recorded record, uint64_t by)
    {
        record.pixelShader = by;
        return record;
    }
}
