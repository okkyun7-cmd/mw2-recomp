// Korean localization runtime hooks for Modern Warfare 2 campaign (disc version).
//
// Reads <game>/mw2_korean.bin (extracted from the .korean section at
// 0x83F0F000..0x83FBB630) into guest memory, relocates its string and glyph
// pointers, and intercepts localized string lookups, CP949 2-byte character
// decoding, raw text draw/width calls, movie subtitle table lookups, and font
// asset registration. When mw2_korean.bin is absent, every hook is a pass-through.
#include <ppc_recomp_shared.h>
#include "title.h"
#include "guest.h"
#include "log.h"
#include "install/install.h"
#include "kernel/kernel.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(T_MW2_KOREAN)

namespace
{
    constexpr uint32_t kOrigBase = 0x83F0F000u;

    std::once_flag g_initOnce;
    bool g_loaded = false;
    uint32_t g_guestBase = 0;
    uint32_t g_glyphCount = 0;
    uint32_t g_glyphTables[2]{};
    std::unordered_map<std::string, uint32_t> g_locMap;
    std::unordered_map<std::string, uint32_t> g_rawMap;
    std::unordered_set<uint16_t> g_extraCp949;

    uint32_t ReadBe32(const std::vector<uint8_t>& buf, size_t off)
    {
        return (uint32_t(buf[off]) << 24) | (uint32_t(buf[off + 1]) << 16) |
               (uint32_t(buf[off + 2]) << 8) | uint32_t(buf[off + 3]);
    }

    uint16_t ReadBe16(const std::vector<uint8_t>& buf, size_t off)
    {
        return uint16_t((uint16_t(buf[off]) << 8) | uint16_t(buf[off + 1]));
    }

    bool ValidOrigVa(uint32_t va, size_t totalSize)
    {
        return va >= kOrigBase && (va - kOrigBase) < totalSize;
    }

    uint32_t Reloc(uint32_t origVa)
    {
        return g_guestBase + (origVa - kOrigBase);
    }

    void EnsureLoaded(uint8_t* base)
    {
        std::call_once(g_initOnce, [base]() {
            const std::filesystem::path path = install::GameFolder() / "mw2_korean.bin";
            std::ifstream in(path, std::ios::binary);
            if (!in)
            {
                LOGI("mw2_korean: %s not found; Korean hooks inactive", path.string().c_str());
                return;
            }
            std::vector<uint8_t> raw((std::istreambuf_iterator<char>(in)), {});
            if (raw.size() < 48)
            {
                LOGW("mw2_korean: %s too small (%zu bytes)", path.string().c_str(), raw.size());
                return;
            }

            const uint32_t locCount = ReadBe32(raw, 0x00);
            const uint32_t locTable = ReadBe32(raw, 0x04);
            const uint32_t rawCount = ReadBe32(raw, 0x08);
            const uint32_t rawTable = ReadBe32(raw, 0x0C);
            const uint32_t glyphCount = ReadBe32(raw, 0x10);
            const uint32_t origGlyph0 = ReadBe32(raw, 0x14);
            const uint32_t origGlyph1 = ReadBe32(raw, 0x18);
            const uint32_t extraCount = ReadBe32(raw, 0x1C);
            const uint32_t extraTable = ReadBe32(raw, 0x20);

            if (!ValidOrigVa(locTable, raw.size()) || !ValidOrigVa(rawTable, raw.size()) ||
                !ValidOrigVa(origGlyph0, raw.size()) || !ValidOrigVa(origGlyph1, raw.size()) ||
                !ValidOrigVa(extraTable, raw.size()))
            {
                LOGW("mw2_korean: invalid table pointers in header");
                return;
            }

            const uint32_t guestMem = kernel::AllocateGuest(uint32_t(raw.size()), 0x1000);
            if (!guestMem)
            {
                LOGE("mw2_korean: failed to allocate %zu bytes in guest memory", raw.size());
                return;
            }
            std::memcpy(base + guestMem, raw.data(), raw.size());
            g_guestBase = guestMem;
            g_glyphCount = glyphCount;
            g_glyphTables[0] = Reloc(origGlyph0);
            g_glyphTables[1] = Reloc(origGlyph1);

            g_locMap.reserve(locCount);
            const size_t locOff = locTable - kOrigBase;
            for (uint32_t i = 0; i < locCount && locOff + size_t(i + 1) * 8 <= raw.size(); i++)
            {
                const uint32_t kVa = ReadBe32(raw, locOff + size_t(i) * 8);
                const uint32_t vVa = ReadBe32(raw, locOff + size_t(i) * 8 + 4);
                if (ValidOrigVa(kVa, raw.size()) && ValidOrigVa(vVa, raw.size()))
                {
                    const char* kStr = reinterpret_cast<const char*>(base + Reloc(kVa));
                    g_locMap.emplace(kStr, Reloc(vVa));
                }
            }

            g_rawMap.reserve(rawCount);
            const size_t rawOff = rawTable - kOrigBase;
            for (uint32_t i = 0; i < rawCount && rawOff + size_t(i + 1) * 8 <= raw.size(); i++)
            {
                const uint32_t sVa = ReadBe32(raw, rawOff + size_t(i) * 8);
                const uint32_t dVa = ReadBe32(raw, rawOff + size_t(i) * 8 + 4);
                if (ValidOrigVa(sVa, raw.size()) && ValidOrigVa(dVa, raw.size()))
                {
                    const char* sStr = reinterpret_cast<const char*>(base + Reloc(sVa));
                    g_rawMap.emplace(sStr, Reloc(dVa));
                }
            }

            g_extraCp949.reserve(extraCount);
            const size_t extraOff = extraTable - kOrigBase;
            for (uint32_t i = 0; i < extraCount && extraOff + size_t(i + 1) * 2 <= raw.size(); i++)
                g_extraCp949.insert(ReadBe16(raw, extraOff + size_t(i) * 2));

            g_loaded = true;
            LOGI("mw2_korean: loaded %zu loc, %zu raw, %u glyphs (%zu CP949 codes) at guest 0x%08X",
                 g_locMap.size(), g_rawMap.size(), g_glyphCount, g_extraCp949.size(), g_guestBase);
        });
    }

    uint32_t LookupRaw(uint8_t* base, uint32_t guestStr)
    {
        if (!g_loaded || !guestStr) return 0;
        const char* text = reinterpret_cast<const char*>(base + guestStr);
        if (!text[0]) return 0;
        const auto it = g_rawMap.find(text);
        return it != g_rawMap.end() ? it->second : 0;
    }

    void PatchFontAsset(uint8_t* base, uint32_t font)
    {
        if (!g_loaded || !font) return;
        const uint32_t glyphCount = PPC_LOAD_U32(font + 8);
        if (glyphCount < 200u) return;
        const uint32_t height = PPC_LOAD_U32(font + 4);
        if ((height | 8u) != 0x18u) return;
        const int idx = (height == 16u) ? 0 : 1;
        PPC_STORE_U32(font + 20, g_glyphTables[idx]);
        PPC_STORE_U32(font + 8, g_glyphCount);
    }
}

GUEST_HOOK(T_MW2_DB_FindXAssetHeader)
{
    EnsureLoaded(base);
    const uint32_t assetType = ctx.r3.u32;
    GUEST_ORIG(T_MW2_DB_FindXAssetHeader)(ctx, base);
    if (assetType == 22u && ctx.r3.u32)
        PatchFontAsset(base, ctx.r3.u32);
}

GUEST_HOOK(T_SEH_StringEd_GetString_A)
{
    EnsureLoaded(base);
    if (g_loaded && ctx.r3.u32)
    {
        const char* key = reinterpret_cast<const char*>(base + ctx.r3.u32);
        const auto it = g_locMap.find(key);
        if (it != g_locMap.end())
        {
            ctx.r3.u64 = it->second;
            return;
        }
    }
    GUEST_ORIG(T_SEH_StringEd_GetString_A)(ctx, base);
}

GUEST_HOOK(T_SEH_StringEd_GetString_B)
{
    EnsureLoaded(base);
    if (g_loaded && ctx.r3.u32)
    {
        const char* key = reinterpret_cast<const char*>(base + ctx.r3.u32);
        const auto it = g_locMap.find(key);
        if (it != g_locMap.end())
        {
            ctx.r3.u64 = it->second;
            return;
        }
    }
    GUEST_ORIG(T_SEH_StringEd_GetString_B)(ctx, base);
}

GUEST_HOOK(T_SEH_DecodeLetter)
{
    EnsureLoaded(base);
    if (g_loaded)
    {
        const uint8_t b0 = ctx.r3.u8;
        const uint8_t b1 = ctx.r4.u8;
        if (b0 >= 0x80u)
        {
            const uint16_t code = uint16_t((uint16_t(b0) << 8) | uint16_t(b1));
            if (g_extraCp949.count(code) != 0)
            {
                if (ctx.r5.u32) PPC_STORE_U32(ctx.r5.u32, 2u);
                if (ctx.r6.u32) PPC_STORE_U32(ctx.r6.u32, 0u);
                ctx.r3.u64 = code;
                return;
            }
        }
    }
    GUEST_ORIG(T_SEH_DecodeLetter)(ctx, base);
}

GUEST_HOOK(T_R_AddCmdDrawText)
{
    EnsureLoaded(base);
    if (const uint32_t repl = LookupRaw(base, ctx.r3.u32))
        ctx.r3.u64 = repl;
    GUEST_ORIG(T_R_AddCmdDrawText)(ctx, base);
}

GUEST_HOOK(T_R_TextWidth)
{
    EnsureLoaded(base);
    if (const uint32_t repl = LookupRaw(base, ctx.r3.u32))
        ctx.r3.u64 = repl;
    GUEST_ORIG(T_R_TextWidth)(ctx, base);
}

GUEST_HOOK(T_StringTable_GetColumnValueForRow)
{
    EnsureLoaded(base);
    GUEST_ORIG(T_StringTable_GetColumnValueForRow)(ctx, base);
    if (const uint32_t repl = LookupRaw(base, ctx.r3.u32))
        ctx.r3.u64 = repl;
}

#endif
