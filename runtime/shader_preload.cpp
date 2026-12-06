// Every shader the title loads, handed to the renderer to compile before it is
// drawn with (renderer_libraries.cpp).
//
// MW2 streams its shaders out of the fastfiles with everything else a level
// needs: the loader thread inflates each material's programs into physical
// memory and makes a D3D shader object over each one. The console's GPU runs
// that microcode as it stands, so the shader is ready from then on; here it
// has to be translated and compiled, and done at the first draw instead it was
// a stutter wherever something new came on screen.
//
// D3D's shader object is made in place by one routine per stage, given the
// object and the program -- the physical block the loader read the shader
// into. The object holds the shader's header (magic 0x102A11xx): at +40 in a
// pixel shader's, at +872 in a vertex shader's, where the vertex fetch tables
// come first. The header's seventh word is the offset, from the header, of a
// table whose first two words are where the microcode starts in the program
// (0, 64 or 128 bytes in) and how many bytes it is. That is exactly what D3D
// later points the command stream's IM_LOAD at.
//
// A vertex shader is not drawn as it is made. Its fetches name no format: the
// title binds each one to a vertex declaration while it loads the material
// pass (IDirect3DVertexShader9::Bind), and D3D rewrites the fetches in place
// -- fetch constant, format, stride and offset. Two more D3D paths do the same
// (the image pool's memory move is bound by one, and one patches a copy it
// writes into a command buffer), all through one routine.
// Every vertex shader the stream loads is a patched one, so a vertex shader is
// handed over once that routine has patched it, and not as it is made: the
// shader as made is never drawn, and compiling it was work for nothing.
#include <ppc_recomp_shared.h>
#include "title.h"
#include "guest.h"
#include "log.h"
#include "diagnostics.h"
#include "gpu/vulkan/renderer.h"
#ifdef T_SHADERS_KNOWN
#include "gpu/vulkan/known_pipelines.h"
#endif

#include <atomic>
#include <vector>
#include <cstdio>
#include <cstring>
#include <iterator>

#if defined(T_D3D_InitPixelShader) || defined(T_DB_LoadPixelShader)
namespace
{
    uint32_t Word(uint32_t at)
    {
        return __builtin_bswap32(*reinterpret_cast<const uint32_t*>(guest::Base() + at));
    }

    std::atomic<uint32_t> g_unreadable{ 0 };

#ifdef T_SHADERS_KNOWN
    // The programs handed over already, by what their bytes mix to: a slot
    // holds the last one that fell into it. D3D patches a vertex shader
    // wherever one is bound -- at a draw too, into a command buffer -- so
    // the same bytes come here again and again; a program that another has
    // put out of its slot is handed over once more, which costs its hash.
    std::atomic<uint64_t> g_seen[16384]{};
    bool Seen(bool pixel, uint32_t microcode, uint32_t bytes)
    {
        const uint8_t* const at = guest::Base() + microcode;
        uint64_t mixed = (pixel ? 0x9E3779B97F4A7C15ull : 0xC2B2AE3D27D4EB4Full) ^ bytes;
        for (uint32_t i = 0; i + 4 <= bytes; i += 4)
        {
            uint32_t word;
            std::memcpy(&word, at + i, 4);
            mixed = (mixed ^ word) * 0xFF51AFD7ED558CCDull;
            mixed ^= mixed >> 29;
        }
        if (!mixed) mixed = 1;
        std::atomic<uint64_t>& slot = g_seen[mixed & (std::size(g_seen) - 1)];
        if (slot.load(std::memory_order_relaxed) == mixed) return true;
        slot.store(mixed, std::memory_order_relaxed);
        return false;
    }
#endif

    // `microcode` is where the code is, when not at its place in `program`:
    // a patched copy D3D wrote into a command buffer.
    void Hand(bool pixel, uint32_t object, uint32_t program, uint32_t microcode = 0)
    {
#ifdef T_SHADERS_KNOWN
        // For the pipelines the app has a list of (known_pipelines.h): a
        // level of these titles loads thousands of programs, and draws with
        // a few hundred. Where nobody has a use for a program -- no list is
        // in use on this device, and the title's programs did not go to the
        // workers before it had one -- nothing of the shader is read, and
        // the hook is the original and a load of one flag: D3D patches a
        // vertex shader wherever one is bound, which a title does at its
        // draws.
        static const bool looked = diag::Text("MW2_DUMP_SHADERS") || diag::Flag("MW2_TRACE_SHADER_LOADS");
        const bool wanted = vk::renderer::LoadsWanted(pixel);
#ifdef T_SHADERS_ELSE_PREPARED
        // A title whose every program went to the workers before it had a
        // list: each still does, at every hand-over as it did, unless the
        // renderer has said that a list is in use -- so not on a device
        // that is given none, not under MW2_KNOWN_PIPELINES=0, and not
        // before the renderer is up -- and the list names it
        // (vk::known::ToWorkers below).
        constexpr bool otherwise = true;
        const bool prepared = !(wanted && vk::renderer::LoadsDecided());
#else
        constexpr bool otherwise = false;
        constexpr bool prepared = false;
#endif
        if (!wanted && !prepared && !looked) return;
#endif
        const uint32_t header = object + (pixel ? 40 : 872);
        const uint32_t magic = Word(header);
        // The magic before anything the header points at is read: an object
        // that is not a shader's has no table where its seventh word says.
        const bool shader = (magic & 0xFFFFFF00) == 0x102A1100;
        const uint32_t table = shader ? header + Word(header + 24) : 0;
        const uint32_t offset = shader ? Word(table) : 0, bytes = shader ? Word(table + 4) : 0;
        if (!shader || (!program && !microcode) || !bytes || (bytes & 3) ||
            bytes > (256u << 10) || offset > 4096)
        {
            if (g_unreadable.fetch_add(1) < 4)
                LOGW("shaders: a %s shader object at %08X has no header this can read"
                     " (%08X, microcode %u bytes at +%u); it is compiled at its first draw",
                     pixel ? "pixel" : "vertex", object, magic, bytes, offset);
            return;
        }
        // The command stream hands the renderer the microcode as native dwords.
        const bool bound = microcode != 0;
        if (!microcode) microcode = program + offset;
#ifdef T_SHADERS_KNOWN
        // The same bytes again, where a list decides: what it names it has,
        // and the workers have what it does not (PrepareShader takes a
        // program once).
        if (!prepared && !looked && Seen(pixel, microcode, bytes)) return;
#endif
        std::vector<uint32_t> code(bytes / 4);
        for (size_t i = 0; i < code.size(); i++) code[i] = Word(microcode + uint32_t(i) * 4);
#ifdef T_SHADERS_KNOWN
        // Kept for the list's pipelines where the list names it. A program
        // it does not name -- a level the list was not made from has
        // thousands of them -- goes to the workers as it did before the
        // title had a list, and as it does where there is none: nothing
        // else would build it ahead of the first draw with it.
        const bool named = wanted && vk::renderer::LoadedShader(pixel, code.data(), code.size());
        if (otherwise && vk::known::ToWorkers(!prepared, named))
            vk::renderer::PrepareShader(pixel, code.data(), code.size());
#else
        vk::renderer::PrepareShader(pixel, code.data(), code.size());
#endif
        // MW2_DUMP_SHADERS: the shaders a level loads, not only the ones a
        // run happens to draw with (the command processor writes those).
        if constexpr (diag::kOn)
        {
            static const char* dir = diag::Text("MW2_DUMP_SHADERS");
            if (dir)
            {
                char path[512];
                std::snprintf(path, sizeof path, "%s/%s_%016llx.ucode", dir, pixel ? "pixel" : "vertex",
                              (unsigned long long)vk::renderer::ShaderHash(code.data(), code.size()));
                if (std::FILE* f = std::fopen(path, "wb"))
                {
                    std::fwrite(guest::Base() + microcode, 1, bytes, f);
                    std::fclose(f);
                }
            }
        }
        static const bool traced = diag::Flag("MW2_TRACE_SHADER_LOADS");
        if (traced)
            LOGI("shaders: %s shader %s at %08X, %016llX", pixel ? "pixel" : "vertex",
                 bound ? "bound" : "made", microcode,
                 (unsigned long long)vk::renderer::ShaderHash(code.data(), code.size()));
    }
}

#ifdef T_D3D_InitPixelShader
GUEST_HOOK(T_D3D_InitPixelShader)
{
    const uint32_t object = ctx.r3.u32, program = ctx.r4.u32;
    GUEST_ORIG(T_D3D_InitPixelShader)(ctx, base);
    Hand(true, object, program);
}
#endif

#ifdef T_DB_LoadPixelShader
// Call of Duty 4's multiplayer makes the object in its zone loader's own
// routine, which has D3D's lines in it: the record the loader is on has the
// object at +4 and the program at +8, and no object where the program's
// size (the half word at +14) is nought.
GUEST_HOOK(T_DB_LoadPixelShader)
{
    GUEST_ORIG(T_DB_LoadPixelShader)(ctx, base);
    const uint32_t record = Word(T_DB_PixelShaderRecord);
    if (record && (Word(record + 12) & 0xFFFF)) Hand(true, Word(record + 4), Word(record + 8));
}
#endif

#ifdef T_D3D_PatchVertexFetches
// (shader, where its microcode is, declaration, stream strides, ...): the
// microcode is the shader's own, or a copy in a command buffer.
GUEST_HOOK(T_D3D_PatchVertexFetches)
{
    const uint32_t object = ctx.r3.u32, microcode = ctx.r4.u32;
    GUEST_ORIG(T_D3D_PatchVertexFetches)(ctx, base);
    Hand(false, object, 0, microcode);
}
#endif
#endif
