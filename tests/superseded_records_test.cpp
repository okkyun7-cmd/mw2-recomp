// The recorded pipelines a pixel program with the generated parameter takes
// the place of (runtime/gpu/vulkan/superseded_records.h):
//
//   * a cache as the code before the parameter wrote it, with a program the
//     title asks the parameter for: the first start is given the list as it
//     was (nothing is read out of the cache); when the program is first
//     drawn with the parameter its records under the old name leave the
//     list and are asked of the warm-up under the new one; the cache written
//     at the end has the new name's records and none under the old, the next
//     start's warm-up is given only those, and that run writes the same
//     bytes again;
//   * a cache that holds both names (a build with the parameter and without
//     this rule) is given without the old name's records from its first
//     load;
//   * a title that never asks, and any title with the parameter switched
//     off (MW2_NO_PARAM_GEN=1), writes its cache back byte for byte;
//   * the program without the alpha test is superseded by its own
//     counterpart and by no other.
//
// The renderer is not run here. This is its list alone, driven in the order
// renderer_pipelines.cpp drives it -- PrewarmFromCache (the shaders, then
// the list), ShaderFor (a program made as a draw asks for it, Supersede
// where it is one with the parameter), PipelineWhenReady (a draw's pipeline
// recorded once), WriteShaderCache -- with the cache's bytes laid out as
// that file writes them. What ties the renderer to the rule is read, and
// compiled in a title's build.
#include "bindings.h"
#include "superseded_records.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace bindings = vk::bindings;

namespace
{
    int g_failures = 0;
    int g_checks = 0;

    void Check(bool ok, const std::string& what)
    {
        g_checks++;
        if (ok) return;
        g_failures++;
        std::printf("FAILED: %s\n", what.c_str());
    }

    // renderer_state.h's Recorded, field for field: a record of the cache.
    struct Recorded
    {
        uint64_t vertexShader = 0, pixelShader = 0;
        uint32_t colourFormat = 0, depthFormat = 0;
        uint32_t topology = 0, depthControl = 0, blendControl = 0;
        uint32_t colourMask = 0, modeCntl = 0;
        uint32_t samples = 1;
        bool operator==(const Recorded&) const = default;
    };
    static_assert(sizeof(Recorded) == 48, "a record of the cache is 48 bytes");

    struct Program
    {
        uint64_t name = 0;
        bool pixel = false;
        std::vector<uint32_t> code;
    };

    constexpr uint32_t kMagic = 0x32574D53, kVersion = 5;
    constexpr uint32_t kNotAsked = UINT32_MAX;
    constexpr uint32_t kTemporaryReg = 2;

    // A name for microcode, standing in for the renderer's hash of it.
    uint64_t Hash(const std::vector<uint32_t>& code)
    {
        uint64_t hash = 0xCBF29CE484222325ull;
        for (uint32_t word : code) hash = (hash ^ word) * 0x100000001B3ull;
        return hash;
    }

    void Put(std::vector<uint8_t>& out, const void* data, size_t bytes)
    {
        if (!bytes) return;
        const uint8_t* from = static_cast<const uint8_t*>(data);
        out.insert(out.end(), from, from + bytes);
    }

    // WriteShaderCache's bytes: the header, each shader's name, kind and
    // microcode, the records.
    std::vector<uint8_t> Written(const std::vector<Program>& shaders, const std::vector<Recorded>& recorded,
                                 const std::vector<uint8_t>& notes = {})
    {
        std::vector<uint8_t> out;
        const uint32_t header[4] = { kMagic, kVersion, uint32_t(shaders.size()), uint32_t(recorded.size()) };
        Put(out, header, sizeof header);
        for (const Program& shader : shaders)
        {
            const uint32_t entry[2] = { uint32_t(shader.pixel), uint32_t(shader.code.size()) };
            Put(out, &shader.name, sizeof shader.name);
            Put(out, entry, sizeof entry);
            Put(out, shader.code.data(), shader.code.size() * 4);
        }
        Put(out, recorded.data(), recorded.size() * sizeof(Recorded));
        Put(out, notes.data(), notes.size());
        return out;
    }

    bool Read(const std::vector<uint8_t>& bytes, std::vector<Program>& shaders, std::vector<Recorded>& recorded,
              vk::superseded::Notes* notes = nullptr)
    {
        size_t at = 0;
        const auto take = [&](void* to, size_t count) {
            if (bytes.size() - at < count) return false;
            if (count) std::memcpy(to, bytes.data() + at, count);
            at += count;
            return true;
        };
        uint32_t header[4]{};
        if (!take(header, sizeof header) || header[0] != kMagic || header[1] != kVersion) return false;
        shaders.assign(header[2], {});
        for (Program& shader : shaders)
        {
            uint32_t entry[2]{};
            if (!take(&shader.name, sizeof shader.name) || !take(entry, sizeof entry)) return false;
            shader.pixel = entry[0] != 0;
            shader.code.assign(entry[1], 0);
            if (!take(shader.code.data(), size_t(entry[1]) * 4)) return false;
        }
        recorded.assign(header[3], {});
        if (!take(recorded.data(), recorded.size() * sizeof(Recorded))) return false;
        if (at < bytes.size() && notes) vk::superseded::DecodeNotes(bytes.data() + at, bytes.size() - at, *notes);
        return true;
    }

    size_t Count(const std::vector<Recorded>& records, uint64_t pixel)
    {
        size_t count = 0;
        for (const Recorded& record : records) count += record.pixelShader == pixel;
        return count;
    }

    // A run of the renderer as far as its list of pipelines goes.
    struct Run
    {
        bool paramGen = true;                   // false: MW2_NO_PARAM_GEN=1, and the code before the parameter
        std::vector<Program> shaders;           // State::shaders, in the order they were made
        std::vector<Recorded> recorded;         // State::recorded
        vk::superseded::Names superseded;
        vk::superseded::Names vertices;         // g_supersededVertices
        vk::superseded::Notes notes;            // g_supersededNotes
        size_t oldTranslations = 0;             // old-name modules made at a draw that asks for the parameter
        std::vector<Recorded> prewarmed;        // what the start's warm-up is given
        std::vector<Recorded> asked;            // what Supersede asks of the warm-up besides

        bool Has(uint64_t name) const
        {
            for (const Program& shader : shaders)
                if (shader.name == name) return true;
            return false;
        }

        // ShaderFor: the shader `name` of this microcode is made. One that
        // is the microcode's name with the parameter in a temporary, with
        // or without the alpha test, supersedes that name without it.
        void Make(uint64_t name, bool pixel, const std::vector<uint32_t>& code)
        {
            if (Has(name)) return;
            shaders.push_back({ name, pixel, code });
            if (!pixel || !paramGen) return;
            const uint64_t program = Hash(code);
            for (uint32_t reg = 0; reg < 16; reg++)
            {
                const uint64_t without = bindings::ParamGenProgram(name, reg);
                if (without != program && without != bindings::UntestedProgram(program)) continue;
                std::vector<Recorded> dropped;
                vk::superseded::Supersede(superseded, recorded, without, dropped);
                vk::superseded::NoteVertices(vertices, dropped);
                for (const Recorded& record : dropped) asked.push_back(vk::superseded::Renamed(record, name));
                return;
            }
        }

        // PrewarmFromCache: every shader of the file, then its list.
        bool Load(const std::vector<uint8_t>& bytes)
        {
            std::vector<Program> cached;
            std::vector<Recorded> wanted;
            if (!Read(bytes, cached, wanted, &notes)) return false;
            for (const Program& shader : cached) Make(shader.name, shader.pixel, shader.code);
            vk::superseded::Drop(superseded, wanted, vertices);
            recorded.insert(recorded.end(), wanted.begin(), wanted.end());
            prewarmed = wanted;
            return true;
        }

        // A draw (DrawInSlot): the program as the title loads it, the one
        // with the parameter in `reg` where the title asks for it, the one
        // without the alpha test where the test is off; and its pipeline
        // recorded once (PipelineWhenReady).
        void Draw(uint64_t vertex, const std::vector<uint32_t>& pixelCode, uint32_t reg, uint32_t blend,
                  bool untested = false)
        {
            uint64_t name = Hash(pixelCode);
            // PixelFromNote: a note answers for a program that asks for it.
            const auto note = notes.find(name);
            const bool noted = note != notes.end() && reg != kNotAsked && paramGen && (note->second >> reg & 1);
            if (!noted)
            {
                if (reg != kNotAsked && paramGen && !Has(name)) oldTranslations++;
                Make(name, true, pixelCode);
            }
            if (reg != kNotAsked && paramGen)
            {
                name = bindings::ParamGenProgram(name, reg);
                Make(name, true, pixelCode);
            }
            if (untested)
            {
                name = bindings::UntestedProgram(name);
                Make(name, true, pixelCode);
            }
            Recorded record;
            record.vertexShader = vertex;
            record.pixelShader = name;
            record.blendControl = blend;
            for (const Recorded& known : recorded)
                if (known == record) return;
            recorded.push_back(record);
        }

        // WriteShaderCache: the shaders no remaining record needs, and that
        // a superseded record concerned, are not written.
        std::vector<uint8_t> Save() const
        {
            const vk::superseded::Names unwritten = vk::superseded::Unwritten(superseded, vertices, recorded);
            std::vector<Program> kept;
            for (const Program& shader : shaders)
                if (!unwritten.contains(shader.name)) kept.push_back(shader);
            const auto notesOut = vk::superseded::NotesToWrite(
                superseded, notes, [this](uint64_t name, uint32_t& mask) {
                    for (const Program& shader : shaders)
                        if (shader.name == name) { mask = MaskOf(shader.code); return true; }
                    return false;
                });
            return Written(kept, recorded, vk::superseded::EncodeNotes(notesOut));
        }

        // What the draw reads of a program's translation: the sprite reads
        // the interpolator the title names for the parameter, the others r0.
        static uint32_t MaskOf(const std::vector<uint32_t>& code) { return code[0] == 10 ? 1u << kTemporaryReg | 1u : 1u; }

        // The names of the shaders in the bytes Save gives.
        static std::vector<uint64_t> Names(const std::vector<uint8_t>& bytes)
        {
            std::vector<Program> list;
            std::vector<Recorded> records;
            std::vector<uint64_t> out;
            if (Read(bytes, list, records))
                for (const Program& shader : list) out.push_back(shader.name);
            return out;
        }
    };
}

int main()
{
    const std::vector<uint32_t> vertexCode{ 1, 2, 3 }, sprite{ 10, 11, 12, 13 }, plain{ 20, 21 }, other{ 30 };
    const uint64_t vertex = Hash(vertexCode), spriteName = Hash(sprite), plainName = Hash(plain);
    constexpr uint32_t kTemporary = 2;
    const uint64_t withParameter = bindings::ParamGenProgram(spriteName, kTemporary);

    // The name without the parameter is the name with it, changed again:
    // known exactly where the program with the parameter is built.
    for (uint32_t reg = 0; reg < 16; reg++)
    {
        const uint64_t with = bindings::ParamGenProgram(spriteName, reg);
        Check(with != spriteName && bindings::ParamGenProgram(with, reg) == spriteName,
              "the name with the parameter in r" + std::to_string(reg) + " changed again is the name without");
        Check(with != bindings::UntestedProgram(spriteName), "and is not the program's without the alpha test");
        for (uint32_t another = 0; another < reg; another++)
            Check(with != bindings::ParamGenProgram(spriteName, another), "a name for each temporary");
    }

    // A cache as the code before the parameter wrote it: the sprite program
    // drawn under its own name with two blends, and a program the title
    // never asks the parameter for.
    Run before;
    before.paramGen = false;
    before.Make(vertex, false, vertexCode);
    before.Draw(vertex, sprite, kTemporary, 1);
    before.Draw(vertex, sprite, kTemporary, 2);
    before.Draw(vertex, plain, kNotAsked, 1);
    const std::vector<uint8_t> old = before.Save();
    Check(Count(before.recorded, spriteName) == 2 && before.recorded.size() == 3 && !before.Has(withParameter),
          "the code before the parameter records the program under its own name");

    // The first start after: the list as it was, and the old name's records
    // gone the moment the program with the parameter is built.
    Run first;
    Check(first.Load(old), "the cache written before the parameter loads");
    Check(first.prewarmed.size() == 3 && Count(first.prewarmed, spriteName) == 2 && first.superseded.empty(),
          "the first start's warm-up is given the list as it was: nothing is read out of the cache");
    first.Draw(vertex, plain, kNotAsked, 1);
    Check(first.asked.empty() && Count(first.recorded, spriteName) == 2,
          "nothing is dropped before the program is drawn with the parameter");
    first.Draw(vertex, sprite, kTemporary, 1);
    Check(Count(first.recorded, spriteName) == 0, "its records under the old name leave the list at that draw");
    Check(first.asked.size() == 2 && Count(first.asked, withParameter) == 2 &&
              first.asked[0].vertexShader == vertex && first.asked[0].blendControl == 1 &&
              first.asked[1].blendControl == 2,
          "and both are asked of the warm-up under the new name, with the states they had");
    Check(Count(first.recorded, withParameter) == 1 && Count(first.recorded, plainName) == 1,
          "the draw's own pipeline is recorded under the new name, the other program's is where it was");
    first.Draw(vertex, sprite, kTemporary, 2);
    const std::vector<uint8_t> written = first.Save();
    {
        std::vector<Program> shaders;
        std::vector<Recorded> records;
        Check(Read(written, shaders, records), "the cache written at the end reads back");
        Check(records.size() == 3 && Count(records, spriteName) == 0 && Count(records, withParameter) == 2 &&
                  Count(records, plainName) == 1,
              "the cache written at the end has the new name's records and none under the old");
        bool own = false, with = false;
        for (const Program& shader : shaders)
        {
            own |= shader.name == spriteName;
            with |= shader.name == withParameter;
        }
        Check(!own && with, "the program under the old name is not written: no record names it");
    }

    // The shaders only the superseded records named leave the file; the
    // ones a remaining record names stay, whatever name it has them under.
    {
        // The old name's own vertex program, used by nothing else, and the
        // warm-up's: a shader made before any pipeline exists, with no
        // record, under no superseded name.
        const std::vector<uint32_t> oldVertexCode{ 7, 8 }, warmCode{ 40, 41, 42 };
        const uint64_t oldVertex = Hash(oldVertexCode), warm = Hash(warmCode);
        Run before2;
        before2.paramGen = false;
        before2.Make(vertex, false, vertexCode);
        before2.Make(oldVertex, false, oldVertexCode);
        before2.Make(warm, false, warmCode);
        before2.Draw(vertex, sprite, kTemporary, 1);
        before2.Draw(oldVertex, sprite, kTemporary, 2);
        before2.Draw(vertex, plain, kNotAsked, 1);
        const std::vector<uint8_t> cache = before2.Save();
        Check(Run::Names(cache).size() == 5 && Run::Names(cache)[0] == vertex,
              "a cache as before the parameter holds every shader: the old program, the plain one, three vertex programs: five");

        Run now;
        Check(now.Load(cache), "the cache with the old program's own vertex program loads");
        now.Draw(vertex, sprite, kTemporary, 1);
        now.Draw(vertex, plain, kNotAsked, 1);
        const std::vector<uint8_t> after = now.Save();
        const std::vector<uint64_t> names = Run::Names(after);
        const auto has = [&names](uint64_t name) { return std::find(names.begin(), names.end(), name) != names.end(); };
        Check(!has(spriteName) && !has(oldVertex),
              "after the save the old program and the vertex program only its records used are not in the file");
        Check(has(withParameter) && has(vertex) && has(warm) && has(plainName),
              "the new program, the vertex program a remaining record names, the warm-up's shader and the other title program stay");
        Check(names.size() == 4, "and nothing else: four shaders of five");
        {
            std::vector<Program> list;
            std::vector<Recorded> records;
            Check(Read(after, list, records) && list.size() == 4 && records.size() == 2,
                  "the header counts what is written: four shaders, two records");
        }
        Run next;
        Check(next.Load(after) && next.shaders.size() == 4 && !next.Has(spriteName) && !next.Has(oldVertex),
              "the next load lists those four and no more");
        next.Draw(vertex, sprite, kTemporary, 1);
        next.Draw(vertex, plain, kNotAsked, 1);
        next.Draw(vertex, sprite, kTemporary, 1, false);
        Check(next.Save() == after, "and, the program looked up again at its draw, writes the same bytes");
        Check(next.oldTranslations == 0 && !next.Has(spriteName),
              "a draw of the superseded program after a save and a load translates the old name zero times");
        {
            std::vector<Program> list;
            std::vector<Recorded> records;
            vk::superseded::Notes notes;
            Check(Read(after, list, records, &notes) && notes.size() == 1 && notes.contains(spriteName) &&
                      notes[spriteName] == Run::MaskOf(sprite),
                  "the file holds one note, the old name and the interpolators it read, and no old-name module");
        }
        // Without notes (e73601a3's writer: the old modules in the file) the
        // draw finds the module as before, and the next file has the note.
        {
            Run old;
            Check(old.Load(cache), "a cache with the old modules and no notes loads");
            old.Draw(vertex, sprite, kTemporary, 1);
            Check(old.oldTranslations == 0 && old.notes.empty(), "no note: the module in the file answers, as before");
            Check(Run::Names(old.Save()) == names && Run::Names(old.Save()).size() == 4,
                  "and what it writes has no old module and the note");
            // d31a552b's writer: no old module, no note: translated at the draw, once.
            Run bare;
            Check(bare.Load(Written({ { vertex, false, vertexCode }, { withParameter, true, sprite },
                                      { plainName, true, plain } }, { }))
                      && bare.notes.empty(), "a cache without the old module and without a note loads");
            bare.Draw(vertex, sprite, kTemporary, 1);
            Check(bare.oldTranslations == 1, "no note and no module: the old name is translated at the draw, as before");
            Run again;
            Check(again.Load(bare.Save()), "and what that writes loads");
            again.Draw(vertex, sprite, kTemporary, 1);
            Check(again.oldTranslations == 0, "and is not translated again at the start after");
        }

        // The vertex program named under two names: one superseded, one not.
        Run shared;
        shared.paramGen = false;
        shared.Make(vertex, false, vertexCode);
        shared.Draw(vertex, sprite, kTemporary, 1);
        shared.Draw(vertex, plain, kNotAsked, 1);
        Run shared2;
        Check(shared2.Load(shared.Save()), "a cache whose vertex program serves both a superseded and a kept record loads");
        shared2.Draw(vertex, sprite, kTemporary, 1);
        const std::vector<uint64_t> kept = Run::Names(shared2.Save());
        Check(std::find(kept.begin(), kept.end(), vertex) != kept.end(), "that vertex program is written");
    }

    // The second start: only what is drawn, and the same bytes written again.
    Run second;
    Check(second.Load(written), "the cache the first run wrote loads");
    Check(second.prewarmed.size() == 3 && Count(second.prewarmed, spriteName) == 0 &&
              Count(second.prewarmed, withParameter) == 2 && second.asked.empty(),
          "the next start's warm-up is given the new name's pipelines and none of the old");
    second.Draw(vertex, sprite, kTemporary, 1);
    second.Draw(vertex, sprite, kTemporary, 2);
    second.Draw(vertex, plain, kNotAsked, 1);
    Check(second.Save() == written, "and that run writes the same cache, byte for byte");

    // A cache with both names, as a build with the parameter and without
    // this rule left it: given without the old name's records at once.
    {
        Recorded stale, drawn, others;
        stale.vertexShader = drawn.vertexShader = others.vertexShader = vertex;
        stale.pixelShader = spriteName;
        drawn.pixelShader = withParameter;
        others.pixelShader = plainName;
        const std::vector<uint8_t> both = Written({ { vertex, false, vertexCode }, { spriteName, true, sprite },
                                                    { withParameter, true, sprite }, { plainName, true, plain } },
                                                  { stale, drawn, others });
        Run third;
        Check(third.Load(both), "a cache with both names loads");
        Check(third.prewarmed.size() == 2 && Count(third.prewarmed, spriteName) == 0 &&
                  Count(third.prewarmed, withParameter) == 1,
              "a cache with both names is given without the old name's records");
        std::vector<Program> shaders;
        std::vector<Recorded> records;
        Check(Read(third.Save(), shaders, records) && Count(records, spriteName) == 0 && records.size() == 2,
              "and written without them");

        // With the parameter switched off the old names are the ones drawn.
        Run off;
        off.paramGen = false;
        Check(off.Load(both) && off.prewarmed.size() == 3 && off.superseded.empty() && off.Save() == both,
              "MW2_NO_PARAM_GEN=1: nothing is dropped from a cache with both names, and it is written back as it was");
    }
    {
        Run off;
        off.paramGen = false;
        Check(off.Load(old), "the old cache loads with the parameter switched off");
        off.Draw(vertex, sprite, kTemporary, 1);
        off.Draw(vertex, plain, kNotAsked, 1);
        Check(off.Save() == old && off.asked.empty(), "MW2_NO_PARAM_GEN=1: the old cache is written back byte for byte");
    }

    // A title that never asks: the cache it wrote before is written back
    // byte for byte, whatever it draws of it.
    {
        Run earlier;
        earlier.paramGen = false;
        earlier.Make(vertex, false, vertexCode);
        earlier.Draw(vertex, plain, kNotAsked, 1);
        earlier.Draw(vertex, other, kNotAsked, 3);
        earlier.Draw(vertex, other, kNotAsked, 4, true);
        const std::vector<uint8_t> never = earlier.Save();
        Run now;
        Check(now.Load(never), "a cache of a title that never asks loads");
        now.Draw(vertex, other, kNotAsked, 4, true);
        now.Draw(vertex, plain, kNotAsked, 1);
        Check(now.prewarmed.size() == 3 && now.superseded.empty() && now.asked.empty(),
              "a title that never asks: every record is given to the warm-up");
        Check(now.Save() == never, "a title that never asks: the cache written is byte for byte the one it had");
    }

    // The program without the alpha test: superseded by its own counterpart
    // and by no other.
    {
        Run earlier;
        earlier.paramGen = false;
        earlier.Make(vertex, false, vertexCode);
        earlier.Draw(vertex, sprite, kTemporary, 1);
        earlier.Draw(vertex, sprite, kTemporary, 1, true);
        const uint64_t untested = bindings::UntestedProgram(spriteName);
        Run now;
        Check(now.Load(earlier.Save()) && Count(now.recorded, untested) == 1, "a cache with the untested program loads");
        now.Draw(vertex, sprite, kTemporary, 1);
        Check(Count(now.recorded, spriteName) == 0 && Count(now.recorded, untested) == 1,
              "the program with the test supersedes its own records and not the untested one's");
        now.Draw(vertex, sprite, kTemporary, 1, true);
        Check(Count(now.recorded, untested) == 0 &&
                  Count(now.recorded, bindings::UntestedProgram(withParameter)) == 1,
              "the untested program with the parameter supersedes the untested one without");
    }

    // The rule alone: the rest keep their order, a second time drops nothing.
    {
        std::vector<Recorded> list(5);
        for (uint32_t i = 0; i < 5; i++)
        {
            list[i].pixelShader = i % 2 ? 7u : 100u + i;
            list[i].blendControl = i;
        }
        vk::superseded::Names names, vertices;
        std::vector<Recorded> dropped;
        vk::superseded::Supersede(names, list, 7, dropped);
        Check(list.size() == 3 && list[0].blendControl == 0 && list[1].blendControl == 2 && list[2].blendControl == 4 &&
                  dropped.size() == 2 && dropped[0].blendControl == 1 && dropped[1].blendControl == 3,
              "the superseded records are handed back and the rest keep their order");
        vk::superseded::Supersede(names, list, 7, dropped);
        Check(dropped.empty() && list.size() == 3 && names.size() == 1, "superseded a second time: nothing more");
        std::vector<Recorded> wanted(4);
        wanted[1].pixelShader = wanted[3].pixelShader = 7;
        wanted[0].blendControl = 1;
        wanted[2].blendControl = 2;
        Check(vk::superseded::Drop(names, wanted, vertices) == 2 && wanted.size() == 2 && wanted[0].blendControl == 1 &&
                  wanted[1].blendControl == 2,
              "a list read from the cache is given without them, in its order");
        Check(vk::superseded::Drop(vk::superseded::Names{}, wanted, vertices) == 0 && wanted.size() == 2,
              "no name superseded: the list is as it was");
    }

    if (g_failures) std::printf("%d failures of %d checks\n", g_failures, g_checks);
    else std::printf("superseded records: all %d checks passed\n", g_checks);
    return g_failures ? 1 : 0;
}
