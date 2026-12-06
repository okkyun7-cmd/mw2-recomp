// A pixel program's generated parameter (shader::Translate's `paramGen`,
// bindings::ParamGenProgram): where the title asks the console for it
// (SQ_PROGRAM_CNTL bit 18, the temporary in SQ_CONTEXT_MISC) the program
// finds the pixel's place on the title's surface in that temporary, and the
// primitive's kind in its signs. Without it the temporary was an
// interpolator no vertex program wrote, nought, and World at War's soft
// sprites faded against the depth of the surface's first texel.
//
// Checked here: the program built without it is the module it was, in every
// form a device is given; the one built with it reads gl_FragCoord and
// gl_FrontFacing, rounds the position down and takes it to the title's
// pixels by the record's words; the name such a program goes by; what the
// record's words are for each kind of primitive, under a resolution scale,
// for a target of another size and for the scene drawn smaller.
//
// The pixel shader is written here, not a title's: r2 to the colour.
#include "bindings.h"
#include "shader_translator.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace bindings = vk::bindings;

namespace
{
    int g_failures = 0;

    void Check(bool ok, const std::string& what)
    {
        if (ok) return;
        g_failures++;
        std::printf("FAILED: %s\n", what.c_str());
    }

    // alloc colours; exec_end 1, 1 (an ALU); max export0.xyzw, r2, r2.
    const uint32_t kProgram[6] = {
        0x00000000, 0x1001C400, 0x20000000,
        0xC80F8000, 0x00000000, 0xE2020200,
    };

    // How many instructions with opcode `op` a module has; for OpExtInst,
    // how many call instruction `extended` of its set.
    uint32_t Count(const std::vector<uint32_t>& spirv, uint32_t op, uint32_t extended = UINT32_MAX)
    {
        uint32_t count = 0;
        for (size_t at = 5; at < spirv.size() && (spirv[at] >> 16); at += spirv[at] >> 16)
            if ((spirv[at] & 0xFFFF) == op && (extended == UINT32_MAX || spirv[at + 4] == extended)) count++;
        return count;
    }

    // Whether a variable of the module is decorated as built-in `which`.
    bool HasBuiltIn(const std::vector<uint32_t>& spirv, uint32_t which)
    {
        constexpr uint32_t kOpDecorate = 71, kDecorationBuiltIn = 11;
        for (size_t at = 5; at < spirv.size() && (spirv[at] >> 16); at += spirv[at] >> 16)
            if ((spirv[at] & 0xFFFF) == kOpDecorate && (spirv[at] >> 16) == 4 && spirv[at + 2] == kDecorationBuiltIn &&
                spirv[at + 3] == which)
                return true;
        return false;
    }

    constexpr uint32_t kOpExtInst = 12, kOpLoad = 61, kFloor = 8, kFragCoord = 15, kFrontFacing = 17;

    bool Near(float a, float b) { return std::fabs(a - b) < 1e-6f; }
}

int main()
{
    struct Form { const char* name; shader::PixelRecord record; shader::PixelConstants constants; shader::PixelArena arena; };
    const Form forms[] = {
        { "a record a subgroup, constants in the arena", shader::PixelRecord::Subgroup, shader::PixelConstants::Arena,
          shader::PixelArena::Storage },
        { "a record a subgroup, constants uniform", shader::PixelRecord::Subgroup, shader::PixelConstants::Uniform,
          shader::PixelArena::Storage },
        { "a record a pixel, constants uniform (a Mali's)", shader::PixelRecord::Pixel, shader::PixelConstants::Uniform,
          shader::PixelArena::Storage },
        { "the arena as texels", shader::PixelRecord::Subgroup, shader::PixelConstants::Uniform,
          shader::PixelArena::Texels },
    };
    for (const Form& form : forms)
    {
        const auto translate = [&](uint32_t paramGen) {
            return shader::Translate(shader::Type::Pixel, kProgram, std::size(kProgram), false, form.record,
                                     form.constants, shader::VertexOrder::Guest, shader::VertexArena::Storage,
                                     form.arena, 0, false, false, false, bindings::kImageCount, false, paramGen);
        };
        const std::string name = form.name;
        const shader::Translation without = translate(shader::kNoParamGen), with = translate(2), other = translate(5);
        Check(without.ok && with.ok && other.ok, name + ": the program translates with and without");
        if (!without.ok || !with.ok || !other.ok) continue;
        const shader::Translation before =
            shader::Translate(shader::Type::Pixel, kProgram, std::size(kProgram), false, form.record, form.constants,
                              shader::VertexOrder::Guest, shader::VertexArena::Storage, form.arena);
        Check(without.spirv == before.spirv, name + ": without it the module is what it was without the option");
        Check(!HasBuiltIn(without.spirv, kFragCoord) && !HasBuiltIn(without.spirv, kFrontFacing) &&
                  Count(without.spirv, kOpExtInst, kFloor) == 0,
              name + ": without it the program reads no position and no face");
        Check(HasBuiltIn(with.spirv, kFragCoord) && HasBuiltIn(with.spirv, kFrontFacing),
              name + ": with it the program reads the pixel's position and the face");
        Check(Count(with.spirv, kOpExtInst, kFloor) == 2, name + ": the column and the row are rounded down");
        // r2 is no longer loaded from its interpolator: one load fewer of
        // that, and the position's, the face's and the record's more.
        Check(Count(with.spirv, kOpLoad) > Count(without.spirv, kOpLoad),
              name + ": the position, the face and the record's words are loaded");
        Check(with.interpolatorMask == without.interpolatorMask && with.colourMask == without.colourMask &&
                  with.textureMask == without.textureMask,
              name + ": the two read and write the same, so one vertex program serves both");
        // A temporary the program does not read still takes the parameter:
        // which draws need the program is the renderer's to say.
        Check(other.spirv != with.spirv && HasBuiltIn(other.spirv, kFragCoord),
              name + ": the temporary is part of the program");
        Check(translate(16).spirv == without.spirv, name + ": a temporary that is no interpolator is none");
    }

    // A vertex program has no generated parameter and is the same module either way.
    const shader::Translation vertex = shader::Translate(shader::Type::Vertex, kProgram, std::size(kProgram));
    const shader::Translation vertexWith =
        shader::Translate(shader::Type::Vertex, kProgram, std::size(kProgram), false, shader::PixelRecord::Subgroup,
                          shader::PixelConstants::Arena, shader::VertexOrder::Guest, shader::VertexArena::Storage,
                          shader::PixelArena::Storage, 0, false, false, false, bindings::kImageCount, false, 2);
    Check(vertex.ok == vertexWith.ok && vertex.spirv == vertexWith.spirv, "a vertex program is the same asked or not");

    // The name: its own inverse, one for each temporary, never the program's
    // own, never one of its read-back names nor the one without the alpha
    // test, and the name without the test of a program with the parameter
    // gives both back.
    for (uint64_t hash : { 0ull, 0x9E3779B97F4A7C15ull, 0xFFFFFFFFFFFFFFF0ull, 0x5047454E00000000ull })
        for (uint32_t slots : { 0u, 1u, 0x80000001u, 0xFFFFFFFFu })
        {
            const uint64_t plain = bindings::ReadBackProgram(hash, slots);
            for (uint32_t reg = 0; reg < 16; reg++)
            {
                const uint64_t name = bindings::ParamGenProgram(plain, reg);
                uint32_t back = 1234;
                Check(bindings::ParamGenProgram(name, reg) == plain, "the name with the parameter gives the name without it back");
                Check(!bindings::ReadBackSlots(name, hash, back), "a name with the parameter is not one without it");
                Check(!bindings::ReadBackSlots(bindings::UntestedProgram(name), hash, back),
                      "nor the name of the program without the alpha test");
                for (uint32_t another = 0; another < 16; another++)
                    if (another != reg)
                        Check(!bindings::ReadBackSlots(bindings::ParamGenProgram(name, another), hash, back),
                              "nor the name with the parameter in another temporary");
                back = 1234;
                Check(bindings::ReadBackSlots(bindings::ParamGenProgram(name, reg),
                                              hash, back) && back == slots,
                      "and gives the slots back");
                const uint64_t untested = bindings::UntestedProgram(name);
                back = 1234;
                Check(bindings::ReadBackSlots(bindings::UntestedProgram(bindings::ParamGenProgram(untested, reg)), hash, back) &&
                          back == slots,
                      "the one without the alpha test gives the temporary and the slots back");
            }
        }

    // What the primitive is (Xenia's draw_util.h): a polygon has faces, a
    // rectangle list has none, a point and a line say so.
    for (uint32_t polygon : { 0x04u, 0x05u, 0x06u, 0x07u, 0x0Du, 0x0Eu, 0x0Fu })
        Check(bindings::ParamGenFlags(polygon) == bindings::kParamGenPolygonal, "a triangle, a quad or a polygon has faces");
    for (uint32_t line : { 0x02u, 0x03u, 0x0Cu, 0x15u })
        Check(bindings::ParamGenFlags(line) == bindings::kParamGenLine, "a line is a line");
    Check(bindings::ParamGenFlags(0x01) == bindings::kParamGenPoint, "a point is a point");
    Check(bindings::ParamGenFlags(0x08) == 0 && bindings::ParamGenFlags(0) == 0, "a rectangle list has no face, and is no line or point");

    // A pixel of the image to the title's.
    {
        // The title's own size, the scene whole or the pass not the scene's.
        const bindings::ParamGenPixel plain = bindings::ParamGenPixelFor(1, 1024, 600, 0, 0);
        Check(plain.x == 1.0f && plain.y == 1.0f, "at the title's size a pixel is the title's");
        const bindings::ParamGenPixel whole = bindings::ParamGenPixelFor(1, 1024, 600, 1024, 600);
        Check(whole.x == 1.0f && whole.y == 1.0f, "the scene drawn whole is at the title's size");
        // The resolution scale: two and three of the image's pixels to one
        // of the title's each way, and pixel 5 of the image is inside the
        // title's pixel 2 (at twice) and 1 (at three times).
        const bindings::ParamGenPixel twice = bindings::ParamGenPixelFor(2, 1024, 600, 0, 0);
        const bindings::ParamGenPixel thrice = bindings::ParamGenPixelFor(3, 1024, 600, 0, 0);
        Check(twice.x == 0.5f && twice.y == 0.5f, "at twice the size a pixel is half of the title's");
        Check(std::floor(5.0f * twice.x) == 2.0f && std::floor(5.0f * thrice.x) == 1.0f &&
                  std::floor(1199.0f * twice.y) == 599.0f,
              "under a scale the position is the title's pixel and how far into it");
        // A half-resolution target of the title's (512 by 300 beside a
        // 1024 by 600 scene) is not the scene: its pixels are its own,
        // whatever part of the scene is drawn, and under a scale as any pass's.
        const bindings::ParamGenPixel half = bindings::ParamGenPixelFor(1, 1024, 600, 0, 0);
        const bindings::ParamGenPixel halfScaled = bindings::ParamGenPixelFor(2, 1024, 600, 0, 0);
        Check(half.x == 1.0f && half.y == 1.0f && halfScaled.x == 0.5f,
              "a target of another size than the scene's has its own pixels");
        // The scene drawn smaller (768 by 450 of 1024 by 600): the last
        // pixel drawn is inside the title's last.
        const bindings::ParamGenPixel smaller = bindings::ParamGenPixelFor(1, 1024, 600, 768, 450);
        Check(Near(smaller.x, 1024.0f / 768.0f) && Near(smaller.y, 600.0f / 450.0f),
              "the scene drawn smaller: the title's size over the part drawn");
        Check(std::floor(767.0f * smaller.x) == 1022.0f && std::floor(449.0f * smaller.y) == 598.0f &&
                  std::floor(0.0f * smaller.x) == 0.0f,
              "and its pixels cover the title's surface from the first to the last but one");
        // One way only.
        const bindings::ParamGenPixel across = bindings::ParamGenPixelFor(1, 1024, 600, 512, 600);
        Check(across.x == 2.0f && across.y == 1.0f, "narrower only: columns only");
        Check(bindings::ParamGenPixelFor(0, 1024, 600, 0, 0).x == 1.0f, "no scale is a scale of one");
    }

    if (g_failures) std::printf("%d failures\n", g_failures);
    else std::printf("generated parameter: all checks passed\n");
    return g_failures ? 1 : 0;
}
