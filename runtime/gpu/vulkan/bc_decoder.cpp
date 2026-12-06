#include "bc_decoder.h"
#include <vulkan/vulkan.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <vector>

#include "../../env.h"
#include "../../log.h"

// Sixteen bytes at a time, where the processor looks sixteen bytes up in a
// table of sixteen in one instruction: an ARM64's (every Android phone this
// runs on) and an x86-64's with SSSE3, which a build without it in its flags
// asks the processor for at run time -- so the desktop's test of the decoder
// (tests/bc_decoder_test.cpp) goes through the same rows the phone's does.
// Elsewhere, and under a compiler that has neither form, the decoder is the
// one below alone.
#if defined(__aarch64__)
#include <arm_neon.h>
#define MW2_BC_ROWS 1
#define MW2_BC_TARGET
namespace
{
    using Bytes16 = uint8x16_t;
    inline Bytes16 Load(const uint8_t* from) { return vld1q_u8(from); }
    inline void Store(uint8_t* to, Bytes16 bytes) { vst1q_u8(to, bytes); }
    inline Bytes16 Pair(uint64_t low, uint64_t high) { return vcombine_u8(vcreate_u8(low), vcreate_u8(high)); }
    // Each byte of `at` is a place in `table`, or 0x80 for nought.
    inline Bytes16 Lookup(Bytes16 table, Bytes16 at) { return vqtbl1q_u8(table, at); }
    inline Bytes16 Either(Bytes16 a, Bytes16 b) { return vorrq_u8(a, b); }
    inline Bytes16 ZipLow(Bytes16 a, Bytes16 b) { return vzip1q_u8(a, b); }
    inline Bytes16 ZipHigh(Bytes16 a, Bytes16 b) { return vzip2q_u8(a, b); }
    inline uint64_t Low64(Bytes16 bytes) { return vgetq_lane_u64(vreinterpretq_u64_u8(bytes), 0); }
    inline uint64_t High64(Bytes16 bytes) { return vgetq_lane_u64(vreinterpretq_u64_u8(bytes), 1); }
    // Eight sixteen-bit numbers: each `number`, the eight at `from`, their
    // products and sums a number at a time, the upper half of each one's
    // product with `by`, and their lower bytes as the first eight of sixteen
    // (the other eight nought).
    using Words8 = uint16x8_t;
    inline Words8 Each(uint32_t number) { return vdupq_n_u16(uint16_t(number)); }
    inline Words8 LoadWords(const uint16_t* from) { return vld1q_u16(from); }
    inline Words8 Times(Words8 a, Words8 b) { return vmulq_u16(a, b); }
    inline Words8 Plus(Words8 a, Words8 b) { return vaddq_u16(a, b); }
    inline Words8 UpperOfProduct(Words8 a, uint32_t by)
    {
        const uint16x4_t k = vdup_n_u16(uint16_t(by));
        return vcombine_u16(vshrn_n_u32(vmull_u16(vget_low_u16(a), k), 16),
                            vshrn_n_u32(vmull_u16(vget_high_u16(a), k), 16));
    }
    inline Bytes16 LowerBytes(Words8 a) { return vcombine_u8(vmovn_u16(a), vdup_n_u8(0)); }
    // The eight bytes of `bytes` as eight numbers, the first four of eight
    // twice and the last four twice, and sixteen bytes that are `low`'s
    // eight and then `high`'s first eight.
    inline Words8 Widen(uint64_t bytes) { return vmovl_u8(vcreate_u8(bytes)); }
    inline Words8 LowTwice(Words8 a) { return vcombine_u16(vget_low_u16(a), vget_low_u16(a)); }
    inline Words8 HighTwice(Words8 a) { return vcombine_u16(vget_high_u16(a), vget_high_u16(a)); }
    inline Bytes16 Then(uint64_t low, Bytes16 high) { return vcombine_u8(vcreate_u8(low), vget_low_u8(high)); }
    inline bool RowsHere() { return true; }
}
#elif defined(__x86_64__) && defined(__GNUC__)
#include <tmmintrin.h>
#define MW2_BC_ROWS 1
#define MW2_BC_TARGET __attribute__((target("ssse3")))
namespace
{
    using Bytes16 = __m128i;
    MW2_BC_TARGET inline Bytes16 Load(const uint8_t* from) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(from)); }
    MW2_BC_TARGET inline void Store(uint8_t* to, Bytes16 bytes) { _mm_storeu_si128(reinterpret_cast<__m128i*>(to), bytes); }
    MW2_BC_TARGET inline Bytes16 Pair(uint64_t low, uint64_t high) { return _mm_set_epi64x(int64_t(high), int64_t(low)); }
    MW2_BC_TARGET inline Bytes16 Lookup(Bytes16 table, Bytes16 at) { return _mm_shuffle_epi8(table, at); }
    MW2_BC_TARGET inline Bytes16 Either(Bytes16 a, Bytes16 b) { return _mm_or_si128(a, b); }
    MW2_BC_TARGET inline Bytes16 ZipLow(Bytes16 a, Bytes16 b) { return _mm_unpacklo_epi8(a, b); }
    MW2_BC_TARGET inline Bytes16 ZipHigh(Bytes16 a, Bytes16 b) { return _mm_unpackhi_epi8(a, b); }
    MW2_BC_TARGET inline uint64_t Low64(Bytes16 bytes) { return uint64_t(_mm_cvtsi128_si64(bytes)); }
    MW2_BC_TARGET inline uint64_t High64(Bytes16 bytes) { return uint64_t(_mm_cvtsi128_si64(_mm_unpackhi_epi64(bytes, bytes))); }
    using Words8 = __m128i;
    MW2_BC_TARGET inline Words8 Each(uint32_t number) { return _mm_set1_epi16(short(number)); }
    MW2_BC_TARGET inline Words8 LoadWords(const uint16_t* from) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(from)); }
    MW2_BC_TARGET inline Words8 Times(Words8 a, Words8 b) { return _mm_mullo_epi16(a, b); }
    MW2_BC_TARGET inline Words8 Plus(Words8 a, Words8 b) { return _mm_add_epi16(a, b); }
    MW2_BC_TARGET inline Words8 UpperOfProduct(Words8 a, uint32_t by) { return _mm_mulhi_epu16(a, _mm_set1_epi16(short(by))); }
    MW2_BC_TARGET inline Bytes16 LowerBytes(Words8 a) { return _mm_packus_epi16(a, _mm_setzero_si128()); }
    MW2_BC_TARGET inline Words8 Widen(uint64_t bytes) { return _mm_unpacklo_epi8(_mm_cvtsi64_si128(int64_t(bytes)), _mm_setzero_si128()); }
    MW2_BC_TARGET inline Words8 LowTwice(Words8 a) { return _mm_unpacklo_epi64(a, a); }
    MW2_BC_TARGET inline Words8 HighTwice(Words8 a) { return _mm_unpackhi_epi64(a, a); }
    MW2_BC_TARGET inline Bytes16 Then(uint64_t low, Bytes16 high) { return _mm_unpacklo_epi64(_mm_cvtsi64_si128(int64_t(low)), high); }
    inline bool RowsHere()
    {
        static const bool here = __builtin_cpu_supports("ssse3");
        return here;
    }
}
#endif

namespace
{
    // Whether the rows are used where the processor has them: unset, yes;
    // MW2_BC_ROWS=0, a block at a time as before (the same bytes); -1 until
    // the first decode asks.
    std::atomic<int> g_rows{ -1 };
}

bool vk::bc::RowsAvailable()
{
#ifdef MW2_BC_ROWS
    return RowsHere();
#else
    return false;
#endif
}

void vk::bc::SetRows(bool on) { g_rows.store(on ? 1 : 0, std::memory_order_relaxed); }

namespace vk::bc
{
    bool IsBCFormat(uint32_t xenosFormat)
    {
        switch (xenosFormat)
        {
        case 18: case 51: // BC1 (DXT1)
        case 19: case 52: // BC2 (DXT2_3)
        case 20: case 53: // BC3 (DXT4_5)
        case 49:          // BC5 (DXN)
        case 59:          // BC4 (DXT5A)
            return true;
        default:
            return false;
        }
    }

    // Cached, because the environment does not change under a run.
    AdrenoBC AdrenoMode()
    {
        static const AdrenoBC mode = []
        {
            const char* value = env::Text("MW2_ADRENO_BC");
            if (!value || !std::strcmp(value, "sw")) return AdrenoBC::kAll;
            if (!std::strcmp(value, "hw")) return AdrenoBC::kHardware;
            if (!std::strcmp(value, "dxt1") || !std::strcmp(value, "narrow")) return AdrenoBC::kDxt1Only;
            LOGW("vulkan: MW2_ADRENO_BC=%s is none of sw, hw and dxt1; the whole workaround applies", value);
            return AdrenoBC::kAll;
        }();
        return mode;
    }

    namespace
    {
        // Fast RGB565 to RGBA8 unpack (zero divisions, exact bit-expansion).
        inline uint32_t Rgb565ToRgba8(uint16_t c)
        {
            const uint32_t r = (c >> 11) & 0x1F;
            const uint32_t g = (c >> 5) & 0x3F;
            const uint32_t b = c & 0x1F;
            const uint32_t r8 = (r << 3) | (r >> 2);
            const uint32_t g8 = (g << 2) | (g >> 4);
            const uint32_t b8 = (b << 3) | (b >> 2);
            return r8 | (g8 << 8) | (b8 << 16) | 0xFF000000u;
        }

        inline void DecodeBC1Palette(const uint8_t* block, uint32_t colors[4], bool forceFourColor = false)
        {
            const uint16_t c0 = block[0] | (uint16_t(block[1]) << 8);
            const uint16_t c1 = block[2] | (uint16_t(block[3]) << 8);

            colors[0] = Rgb565ToRgba8(c0);
            colors[1] = Rgb565ToRgba8(c1);

            const uint32_t r0 = colors[0] & 0xFF;
            const uint32_t g0 = (colors[0] >> 8) & 0xFF;
            const uint32_t b0 = (colors[0] >> 16) & 0xFF;

            const uint32_t r1 = colors[1] & 0xFF;
            const uint32_t g1 = (colors[1] >> 8) & 0xFF;
            const uint32_t b1 = (colors[1] >> 16) & 0xFF;

            if (c0 > c1 || forceFourColor)
            {
                const uint32_t r2 = (2 * r0 + r1) / 3;
                const uint32_t g2 = (2 * g0 + g1) / 3;
                const uint32_t b2 = (2 * b0 + b1) / 3;
                colors[2] = r2 | (g2 << 8) | (b2 << 16) | 0xFF000000u;

                const uint32_t r3 = (r0 + 2 * r1) / 3;
                const uint32_t g3 = (g0 + 2 * g1) / 3;
                const uint32_t b3 = (b0 + 2 * b1) / 3;
                colors[3] = r3 | (g3 << 8) | (b3 << 16) | 0xFF000000u;
            }
            else
            {
                const uint32_t r2 = (r0 + r1) / 2;
                const uint32_t g2 = (g0 + g1) / 2;
                const uint32_t b2 = (b0 + b1) / 2;
                colors[2] = r2 | (g2 << 8) | (b2 << 16) | 0xFF000000u;
                colors[3] = 0x00000000u; // Transparent black
            }
        }

        inline void DecodeBC3AlphaTable(const uint8_t* block, uint8_t alphas[8], uint64_t& bits)
        {
            alphas[0] = block[0];
            alphas[1] = block[1];
            bits = uint64_t(block[2]) |
                   (uint64_t(block[3]) << 8) |
                   (uint64_t(block[4]) << 16) |
                   (uint64_t(block[5]) << 24) |
                   (uint64_t(block[6]) << 32) |
                   (uint64_t(block[7]) << 40);

            const uint32_t a0 = alphas[0];
            const uint32_t a1 = alphas[1];
            if (a0 > a1)
            {
                alphas[2] = uint8_t((6 * a0 + 1 * a1) / 7);
                alphas[3] = uint8_t((5 * a0 + 2 * a1) / 7);
                alphas[4] = uint8_t((4 * a0 + 3 * a1) / 7);
                alphas[5] = uint8_t((3 * a0 + 4 * a1) / 7);
                alphas[6] = uint8_t((2 * a0 + 5 * a1) / 7);
                alphas[7] = uint8_t((1 * a0 + 6 * a1) / 7);
            }
            else
            {
                alphas[2] = uint8_t((4 * a0 + 1 * a1) / 5);
                alphas[3] = uint8_t((3 * a0 + 2 * a1) / 5);
                alphas[4] = uint8_t((4 * a0 + 3 * a1) / 5); // note: 4/5 or 2/5 -> (2 * a0 + 3 * a1) / 5
                alphas[4] = uint8_t((2 * a0 + 3 * a1) / 5);
                alphas[5] = uint8_t((1 * a0 + 4 * a1) / 5);
                alphas[6] = 0;
                alphas[7] = 255;
            }
        }

#ifdef MW2_BC_ROWS
        // What the rows below look up, made once.
        struct RowTables
        {
            // For a row's four two-bit colour indices in a byte: where each of
            // the row's sixteen bytes is in the block's four colours.
            alignas(16) uint8_t colourRow[256][16];
            // For two three-bit alpha indices in six bits: the two pixels'
            // alpha bytes' places in the block's eight alphas, and nought
            // (0x80) for their colour bytes.
            uint64_t alphaPair[64];
            // For two four-bit alphas in a byte (BC2): the two pixels, nought
            // but the alpha bytes, each nibble repeated into a byte.
            uint64_t nibblePair[256];
            // For four three-bit indices in twelve bits: one a byte.
            uint32_t four[4096];

            RowTables()
            {
                for (uint32_t row = 0; row < 256; row++)
                    for (uint32_t pixel = 0; pixel < 4; pixel++)
                        for (uint32_t byte = 0; byte < 4; byte++)
                            colourRow[row][pixel * 4 + byte] = uint8_t(((row >> (2 * pixel)) & 3) * 4 + byte);
                for (uint64_t pair = 0; pair < 64; pair++)
                    alphaPair[pair] = 0x0080'8080'0080'8080ull | ((pair & 7) << 24) | ((pair >> 3) << 56);
                for (uint64_t pair = 0; pair < 256; pair++)
                    nibblePair[pair] = (((pair & 15) * 17) << 24) | (((pair >> 4) * 17) << 56);
                for (uint32_t indices = 0; indices < 4096; indices++)
                    four[indices] = (indices & 7) | (((indices >> 3) & 7) << 8) | (((indices >> 6) & 7) << 16) |
                                    (((indices >> 9) & 7) << 24);
            }
        };

        // The sixteen indices of an alpha block, one a byte.
        MW2_BC_TARGET inline Bytes16 AlphaIndices(const RowTables& t, uint64_t bits)
        {
            return Pair(t.four[bits & 4095] | (uint64_t(t.four[(bits >> 12) & 4095]) << 32),
                        t.four[(bits >> 24) & 4095] | (uint64_t(t.four[(bits >> 36) & 4095]) << 32));
        }

        // An alpha block's eight values (DecodeBC3AlphaTable's) as the first
        // eight of sixteen bytes, with no branch on which of its two forms
        // the block is and nothing stored between: each value is its two
        // ends by the form's weights, over seven or five. The division is
        // the upper half of a product: by 9363 / 65536 for seven and
        // 13108 / 65536 for five, each a little over the quotient -- by
        // under a fiftieth at the largest sum there is, 7 x 255, where a
        // remainder leaves a seventh at the least before the next whole
        // number -- so it is the same number DecodeBC3AlphaTable divides out.
        MW2_BC_TARGET inline Bytes16 AlphaEight(uint32_t first, uint32_t second)
        {
            alignas(16) static const uint16_t kWeights[2][2][8] = {
                { { 7, 0, 6, 5, 4, 3, 2, 1 }, { 0, 7, 1, 2, 3, 4, 5, 6 } },
                { { 5, 0, 4, 3, 2, 1, 0, 0 }, { 0, 5, 1, 2, 3, 4, 0, 0 } } };
            static const uint32_t kOver[2] = { 9363, 13108 };
            // The second form's last two are nought and 255.
            alignas(16) static const uint8_t kLast[2][16] = { {}, { 0, 0, 0, 0, 0, 0, 0, 255 } };
            const uint32_t form = first > second ? 0 : 1;
            const Words8 sums = Plus(Times(Each(first), LoadWords(kWeights[form][0])),
                                     Times(Each(second), LoadWords(kWeights[form][1])));
            return Either(LowerBytes(UpperOfProduct(sums, kOver[form])), Load(kLast[form]));
        }

        // The 48 bits of an alpha block's indices.
        inline uint64_t AlphaBits(const uint8_t* block)
        {
            uint64_t eight;
            std::memcpy(&eight, block, sizeof eight);
            return eight >> 16;
        }

        // A colour block's four colours (DecodeBC1Palette's) as sixteen
        // bytes, likewise: the two ends, each an alpha byte of `alpha`'s, and
        // the two made of them -- two thirds of one and a third of the other
        // each way, or, in the form with three colours (the first end not
        // above the second, where `alwaysFour` does not say otherwise), their
        // mean and nought. Over three by 21846 / 65536, under a hundredth
        // over the quotient at 3 x 255 where a remainder leaves a third; over
        // two by a half exactly. An alpha of 255 comes out 255 by the same
        // sums and nought with the fourth colour of the form with three.
        MW2_BC_TARGET inline Bytes16 ColourFour(const uint8_t* block, bool alwaysFour, uint32_t alpha)
        {
            alignas(16) static const uint16_t kWeights[2][2][8] = {
                { { 2, 2, 2, 2, 1, 1, 1, 1 }, { 1, 1, 1, 1, 2, 2, 2, 2 } },
                { { 1, 1, 1, 1, 0, 0, 0, 0 }, { 1, 1, 1, 1, 0, 0, 0, 0 } } };
            static const uint32_t kOver[2] = { 21846, 32768 };
            const uint16_t c0 = uint16_t(block[0] | (uint16_t(block[1]) << 8));
            const uint16_t c1 = uint16_t(block[2] | (uint16_t(block[3]) << 8));
            const uint32_t form = c0 > c1 || alwaysFour ? 0 : 1;
            const uint32_t keep = 0x00FFFFFFu | (alpha << 24);
            const uint64_t ends = (Rgb565ToRgba8(c0) & keep) | (uint64_t(Rgb565ToRgba8(c1) & keep) << 32);
            const Words8 wide = Widen(ends);
            const Words8 sums = Plus(Times(LowTwice(wide), LoadWords(kWeights[form][0])),
                                     Times(HighTwice(wide), LoadWords(kWeights[form][1])));
            return Then(ends, LowerBytes(UpperOfProduct(sums, kOver[form])));
        }

        // `count` whole blocks side by side, `blockBytes` apart from `block`,
        // into the four rows of pixels from `out`, `stride` bytes apart: the
        // same bytes as the loops of Decompress write, which keep the blocks
        // at an image's edge that are not whole. A block's colours and alphas
        // are made as there (DecodeBC1Palette, DecodeBC3AlphaTable); what
        // differs is that a row's four pixels are looked up in them at once,
        // by a table for the row's indices, where there each pixel was
        // shifted out, masked, looked up and stored on its own -- a third of
        // the renderer's thread in Black Ops' streaming on a phone whose
        // chip samples no block compression (a K56: 1,661 of its 5,173
        // samples in 8 s).
        MW2_BC_TARGET void DecodeRows(const RowTables& t, uint32_t xenosFormat, const uint8_t* block, size_t blockBytes,
                                      uint32_t count, uint8_t* out, size_t stride)
        {
            switch (xenosFormat)
            {
            case 18: case 51: // BC1
                for (; count; count--, block += blockBytes, out += 16)
                {
                    const Bytes16 palette = ColourFour(block, false, 255);
                    Store(out, Lookup(palette, Load(t.colourRow[block[4]])));
                    Store(out + stride, Lookup(palette, Load(t.colourRow[block[5]])));
                    Store(out + 2 * stride, Lookup(palette, Load(t.colourRow[block[6]])));
                    Store(out + 3 * stride, Lookup(palette, Load(t.colourRow[block[7]])));
                }
                break;
            case 19: case 52: // BC2
                for (; count; count--, block += blockBytes, out += 16)
                {
                    const Bytes16 palette = ColourFour(block + 8, true, 0);
                    for (uint32_t row = 0; row < 4; row++)
                        Store(out + row * stride,
                              Either(Lookup(palette, Load(t.colourRow[block[12 + row]])),
                                     Pair(t.nibblePair[block[2 * row]], t.nibblePair[block[2 * row + 1]])));
                }
                break;
            case 20: case 53: // BC3
                for (; count; count--, block += blockBytes, out += 16)
                {
                    const Bytes16 alpha = AlphaEight(block[0], block[1]);
                    const uint64_t alphaBits = AlphaBits(block);
                    const Bytes16 palette = ColourFour(block + 8, true, 0);
                    for (uint32_t row = 0; row < 4; row++)
                    {
                        const uint32_t twelve = uint32_t(alphaBits >> (12 * row)) & 4095;
                        Store(out + row * stride,
                              Either(Lookup(palette, Load(t.colourRow[block[12 + row]])),
                                     Lookup(alpha, Pair(t.alphaPair[twelve & 63], t.alphaPair[twelve >> 6]))));
                    }
                }
                break;
            case 59: // BC4, a byte a pixel
                for (; count; count--, block += blockBytes, out += 4)
                {
                    const Bytes16 pixels = Lookup(AlphaEight(block[0], block[1]), AlphaIndices(t, AlphaBits(block)));
                    const uint64_t low = Low64(pixels), high = High64(pixels);
                    const uint32_t rows[4] = { uint32_t(low), uint32_t(low >> 32), uint32_t(high), uint32_t(high >> 32) };
                    for (uint32_t row = 0; row < 4; row++) std::memcpy(out + row * stride, &rows[row], 4);
                }
                break;
            case 49: // BC5, two bytes a pixel
                for (; count; count--, block += blockBytes, out += 8)
                {
                    const Bytes16 red = Lookup(AlphaEight(block[0], block[1]), AlphaIndices(t, AlphaBits(block)));
                    const Bytes16 green =
                        Lookup(AlphaEight(block[8], block[9]), AlphaIndices(t, AlphaBits(block + 8)));
                    const Bytes16 upper = ZipLow(red, green), lower = ZipHigh(red, green);
                    const uint64_t rows[4] = { Low64(upper), High64(upper), Low64(lower), High64(lower) };
                    for (uint32_t row = 0; row < 4; row++) std::memcpy(out + row * stride, &rows[row], 8);
                }
                break;
            default:
                break;
            }
        }
#endif
    }

    bool Decompress(const gpu::TextureData& src, uint32_t xenosFormat,
                    gpu::TextureData& dst, int& outVulkanFormat)
    {
        if (!IsBCFormat(xenosFormat)) return false;

        int rowsAsked = g_rows.load(std::memory_order_relaxed);
        if (rowsAsked < 0)
        {
            rowsAsked = !env::Text("MW2_BC_ROWS") || env::Flag("MW2_BC_ROWS");
            int unasked = -1;
            if (g_rows.compare_exchange_strong(unasked, rowsAsked, std::memory_order_relaxed))
                LOGI("textures: block-compressed textures are decoded in software %s",
                     !RowsAvailable() ? "a block at a time (this processor has no rows of sixteen bytes)"
                     : rowsAsked ? "a row of whole blocks at a time, sixteen bytes at once; MW2_BC_ROWS=0 for a"
                                   " block at a time"
                     : "a block at a time (MW2_BC_ROWS=0)");
            else rowsAsked = unasked;
        }
        const bool rows = rowsAsked != 0 && RowsAvailable();
        static_cast<void>(rows);

        uint32_t bpp = 4;
        switch (xenosFormat)
        {
        case 18: case 51: // BC1
        case 19: case 52: // BC2
        case 20: case 53: // BC3
            outVulkanFormat = VK_FORMAT_R8G8B8A8_UNORM;
            bpp = 4;
            break;
        case 49:          // BC5
            outVulkanFormat = VK_FORMAT_R8G8_UNORM;
            bpp = 2;
            break;
        case 59:          // BC4
            outVulkanFormat = VK_FORMAT_R8_UNORM;
            bpp = 1;
            break;
        default:
            return false;
        }

        dst.ok = true;
        dst.error = nullptr;
        dst.width = src.width;
        dst.height = src.height;
        dst.blocksWide = src.width;
        dst.blocksHigh = src.height;
        dst.bytesPerBlock = bpp;
        dst.layers = src.layers;
        dst.volume = src.volume;
        dst.expanded = true;
        dst.minLevel = src.minLevel;
        dst.levels = src.levels;

        if (dst.levels.empty() && dst.width > 0 && dst.height > 0)
        {
            gpu::TextureData::Level lvl{};
            lvl.width = dst.width;
            lvl.height = dst.height;
            lvl.blocksWide = src.blocksWide ? src.blocksWide : (dst.width + 3) / 4;
            lvl.blocksHigh = src.blocksHigh ? src.blocksHigh : (dst.height + 3) / 4;
            lvl.offset = 0;
            lvl.size = src.bytes.size();
            dst.levels.push_back(lvl);
        }

        if (src.bytesPerBlock == 0 || bpp == 0)
        {
            dst.ok = false;
            dst.error = "invalid block size in texture decoding";
            return false;
        }

        // Calculate total size up front to avoid reallocations.
        size_t totalBufferSize = 0;
        for (const gpu::TextureData::Level& level : dst.levels)
        {
            if (level.width == 0 || level.height == 0) continue;
            const uint32_t numSlices = src.volume ? (level.depth ? level.depth : 1) : (level.layers ? level.layers : 1);
            if (numSlices == 0) continue;
            totalBufferSize = (totalBufferSize + 15) & ~size_t(15);
            totalBufferSize += size_t(level.width) * level.height * numSlices * bpp;
        }

        // Written straight into the caller's bytes, sized in place: handing the
        // same object back reuses the buffer, so a restage of a texture whose
        // size has not changed pays neither the allocation nor the zero fill of
        // the whole image. Measured on a 2048x2048 DXT1 decode, that is 5.64 ms
        // down to 3.39 ms, for the same bytes. Every byte of every level is
        // written below; the gaps between levels are padding nothing reads.
        dst.bytes.resize(totalBufferSize, 0);

        size_t currentOffset = 0;

        for (gpu::TextureData::Level& level : dst.levels)
        {
            if (level.width == 0 || level.height == 0)
            {
                dst.ok = false;
                dst.error = "invalid zero dimension in texture level";
                return false;
            }

            const uint32_t numSlices = src.volume ? (level.depth ? level.depth : 1) : (level.layers ? level.layers : 1);
            if (numSlices == 0)
            {
                dst.ok = false;
                dst.error = "invalid zero slices in texture level";
                return false;
            }

            const uint64_t totalBlocks = uint64_t(numSlices) * level.blocksHigh * level.blocksWide;
            const uint64_t requiredBytes = totalBlocks * src.bytesPerBlock;
            if (level.offset > src.bytes.size() || requiredBytes > (src.bytes.size() - level.offset))
            {
                dst.ok = false;
                dst.error = "incomplete compressed texture data";
                return false;
            }

            const uint64_t totalPixels = uint64_t(level.width) * level.height * numSlices;
            const uint64_t levelSize64 = totalPixels * bpp;
            if (levelSize64 > 0x40000000ULL)
            {
                dst.ok = false;
                dst.error = "texture dimensions exceed maximum supported size";
                return false;
            }

            const size_t at = (currentOffset + 15) & ~size_t(15);
            const size_t levelSize = size_t(levelSize64);
            currentOffset = at + levelSize;

            for (uint32_t layer = 0; layer < numSlices; layer++)
            {
                const size_t sliceOffset = at + size_t(layer) * level.width * level.height * bpp;
                uint8_t* dstLayer = dst.bytes.data() + sliceOffset;

                for (uint32_t by = 0; by < level.blocksHigh; by++)
                {
                    const uint32_t yBase = by << 2;
                    const bool fullRows = (yBase + 4 <= level.height);

                    // The row's whole blocks sixteen bytes at a time where the
                    // processor has the instruction (DecodeRows); the loop below
                    // then has the one at the edge that is not whole, or all.
                    // No more of them than the level's row holds, which is all
                    // the loop below reads either.
                    uint32_t first = 0;
#ifdef MW2_BC_ROWS
                    if (rows && fullRows && level.width >= 4)
                    {
                        static const RowTables tables;
                        first = std::min(level.width / 4, level.blocksWide);
                        DecodeRows(tables, xenosFormat,
                                   src.bytes.data() + level.offset +
                                       (size_t(layer) * level.blocksHigh + by) * level.blocksWide * src.bytesPerBlock,
                                   src.bytesPerBlock, first, dstLayer + size_t(yBase) * level.width * bpp,
                                   size_t(level.width) * bpp);
                    }
#endif
                    for (uint32_t bx = first; bx < level.blocksWide; bx++)
                    {
                        const uint32_t xBase = bx << 2;
                        const bool fullBlock = fullRows && (xBase + 4 <= level.width);

                        const size_t blockIdx = (size_t(layer) * level.blocksHigh + by) * level.blocksWide + bx;
                        const size_t blockOffset = level.offset + blockIdx * src.bytesPerBlock;
                        const uint8_t* block = src.bytes.data() + blockOffset;

                        if (xenosFormat == 18 || xenosFormat == 51) // BC1
                        {
                            uint32_t colors[4];
                            DecodeBC1Palette(block, colors, false);
                            const uint32_t bits = block[4] | (uint32_t(block[5]) << 8) |
                                                  (uint32_t(block[6]) << 16) | (uint32_t(block[7]) << 24);

                            if (fullBlock)
                            {
                                uint32_t* out = reinterpret_cast<uint32_t*>(dstLayer) + yBase * level.width + xBase;
                                const size_t stride = level.width;

                                out[0]          = colors[(bits >> 0) & 3];
                                out[1]          = colors[(bits >> 2) & 3];
                                out[2]          = colors[(bits >> 4) & 3];
                                out[3]          = colors[(bits >> 6) & 3];

                                out[stride + 0] = colors[(bits >> 8) & 3];
                                out[stride + 1] = colors[(bits >> 10) & 3];
                                out[stride + 2] = colors[(bits >> 12) & 3];
                                out[stride + 3] = colors[(bits >> 14) & 3];

                                out[stride * 2 + 0] = colors[(bits >> 16) & 3];
                                out[stride * 2 + 1] = colors[(bits >> 18) & 3];
                                out[stride * 2 + 2] = colors[(bits >> 20) & 3];
                                out[stride * 2 + 3] = colors[(bits >> 22) & 3];

                                out[stride * 3 + 0] = colors[(bits >> 24) & 3];
                                out[stride * 3 + 1] = colors[(bits >> 26) & 3];
                                out[stride * 3 + 2] = colors[(bits >> 28) & 3];
                                out[stride * 3 + 3] = colors[(bits >> 30) & 3];
                            }
                            else
                            {
                                for (int i = 0; i < 16; i++)
                                {
                                    const uint32_t x = xBase + (i & 3);
                                    const uint32_t y = yBase + (i >> 2);
                                    if (x < level.width && y < level.height)
                                    {
                                        uint32_t* out = reinterpret_cast<uint32_t*>(dstLayer) + y * level.width + x;
                                        *out = colors[(bits >> (2 * i)) & 3];
                                    }
                                }
                            }
                        }
                        else if (xenosFormat == 19 || xenosFormat == 52) // BC2
                        {
                            uint32_t colors[4];
                            DecodeBC1Palette(block + 8, colors, true);
                            const uint32_t bits = block[12] | (uint32_t(block[13]) << 8) |
                                                  (uint32_t(block[14]) << 16) | (uint32_t(block[15]) << 24);
                            // The four colours without an alpha byte, made once for the
                            // block: writing the block's own alpha over them pixel by
                            // pixel is what each pixel's mask was for.
                            for (int i = 0; i < 4; i++) colors[i] &= 0x00FFFFFFu;

                            // A row at a time, the way the BC1 path above does it:
                            // every index in a row is at a known shift of a word
                            // already loaded, and the sixteen-bit alphas of the
                            // row are the two bytes at 2*r. Walking all sixteen
                            // pixels with a computed x, y and shift instead is
                            // what this cost (a 2048x2048 decode: 10.1 ms before,
                            // 4.7 after; tools/bc_bench.cpp times it, and
                            // tests/bc_decoder_test.cpp holds the output).
                            if (fullBlock)
                            {
                                uint32_t* out = reinterpret_cast<uint32_t*>(dstLayer) + yBase * level.width + xBase;
                                const size_t stride = level.width;

                                for (int r = 0; r < 4; r++)
                                {
                                    const uint32_t c = bits >> (8 * r);
                                    const uint32_t low = block[2 * r], high = block[2 * r + 1];
                                    uint32_t* row = out + r * stride;

                                    // n*17<<24 is n*0x11000000: the four-bit alpha
                                    // repeated into a byte, in the top byte.
                                    row[0] = colors[(c >> 0) & 3] | (low & 0xF) * 0x11000000u;
                                    row[1] = colors[(c >> 2) & 3] | (low >> 4) * 0x11000000u;
                                    row[2] = colors[(c >> 4) & 3] | (high & 0xF) * 0x11000000u;
                                    row[3] = colors[(c >> 6) & 3] | (high >> 4) * 0x11000000u;
                                }
                            }
                            else
                            {
                                for (int i = 0; i < 16; i++)
                                {
                                    const uint32_t x = xBase + (i & 3);
                                    const uint32_t y = yBase + (i >> 2);
                                    if (x < level.width && y < level.height)
                                    {
                                        const uint8_t nibble = (block[i / 2] >> ((i & 1) * 4)) & 0xF;
                                        const uint32_t alpha8 = uint32_t(nibble) * 17;
                                        const uint32_t color = (colors[(bits >> (2 * i)) & 3] & 0x00FFFFFFu) | (alpha8 << 24);
                                        uint32_t* out = reinterpret_cast<uint32_t*>(dstLayer) + y * level.width + x;
                                        *out = color;
                                    }
                                }
                            }
                        }
                        else if (xenosFormat == 20 || xenosFormat == 53) // BC3
                        {
                            uint8_t alphas[8];
                            uint64_t alphaBits = 0;
                            DecodeBC3AlphaTable(block, alphas, alphaBits);

                            uint32_t colors[4];
                            DecodeBC1Palette(block + 8, colors, true);
                            const uint32_t colorBits = block[12] | (uint32_t(block[13]) << 8) |
                                                       (uint32_t(block[14]) << 16) | (uint32_t(block[15]) << 24);
                            // The colours without their alpha byte, and the eight
                            // alphas already in theirs: both are the same for
                            // every pixel of the block, and this is where a BC3
                            // block's extra cost over a BC1 one lives.
                            for (int i = 0; i < 4; i++) colors[i] &= 0x00FFFFFFu;
                            uint32_t lifted[8];
                            for (int i = 0; i < 8; i++) lifted[i] = uint32_t(alphas[i]) << 24;

                            if (fullBlock)
                            {
                                uint32_t* out = reinterpret_cast<uint32_t*>(dstLayer) + yBase * level.width + xBase;
                                const size_t stride = level.width;

                                // Row at a time, and each row's twelve alpha bits
                                // and eight colour bits shifted out once rather
                                // than per pixel (the nested loops this replaces
                                // cost 7.1 ms against 6.4 for a 2048x2048
                                // decode: most of a BC3 block is the block's own
                                // alphas, which no arrangement of this avoids;
                                // tools/bc_bench.cpp).
                                for (int r = 0; r < 4; r++)
                                {
                                    const uint64_t a = alphaBits >> (12 * r);
                                    const uint32_t c = colorBits >> (8 * r);
                                    uint32_t* row = out + r * stride;

                                    row[0] = colors[(c >> 0) & 3] | lifted[(a >> 0) & 7];
                                    row[1] = colors[(c >> 2) & 3] | lifted[(a >> 3) & 7];
                                    row[2] = colors[(c >> 4) & 3] | lifted[(a >> 6) & 7];
                                    row[3] = colors[(c >> 6) & 3] | lifted[(a >> 9) & 7];
                                }
                            }
                            else
                            {
                                for (int i = 0; i < 16; i++)
                                {
                                    const uint32_t x = xBase + (i & 3);
                                    const uint32_t y = yBase + (i >> 2);
                                    if (x < level.width && y < level.height)
                                    {
                                        const uint32_t a = alphas[(alphaBits >> (3 * i)) & 7];
                                        const uint32_t col = (colors[(colorBits >> (2 * i)) & 3] & 0x00FFFFFFu) | (a << 24);
                                        uint32_t* out = reinterpret_cast<uint32_t*>(dstLayer) + y * level.width + x;
                                        *out = col;
                                    }
                                }
                            }
                        }
                        else if (xenosFormat == 59) // BC4 (DXT5A) -> R8
                        {
                            uint8_t rVals[8];
                            uint64_t rBits = 0;
                            DecodeBC3AlphaTable(block, rVals, rBits);

                            if (fullBlock)
                            {
                                uint8_t* out = dstLayer + yBase * level.width + xBase;
                                const size_t stride = level.width;
                                for (int r = 0; r < 4; r++)
                                {
                                    const int idx = r * 4;
                                    out[r * stride + 0] = rVals[(rBits >> (3 * (idx + 0))) & 7];
                                    out[r * stride + 1] = rVals[(rBits >> (3 * (idx + 1))) & 7];
                                    out[r * stride + 2] = rVals[(rBits >> (3 * (idx + 2))) & 7];
                                    out[r * stride + 3] = rVals[(rBits >> (3 * (idx + 3))) & 7];
                                }
                            }
                            else
                            {
                                for (int i = 0; i < 16; i++)
                                {
                                    const uint32_t x = xBase + (i & 3);
                                    const uint32_t y = yBase + (i >> 2);
                                    if (x < level.width && y < level.height)
                                        dstLayer[y * level.width + x] = rVals[(rBits >> (3 * i)) & 7];
                                }
                            }
                        }
                        else if (xenosFormat == 49) // BC5 (DXN) -> RG8
                        {
                            uint8_t rVals[8];
                            uint64_t rBits = 0;
                            DecodeBC3AlphaTable(block, rVals, rBits);

                            uint8_t gVals[8];
                            uint64_t gBits = 0;
                            DecodeBC3AlphaTable(block + 8, gVals, gBits);

                            if (fullBlock)
                            {
                                uint16_t* out = reinterpret_cast<uint16_t*>(dstLayer) + yBase * level.width + xBase;
                                const size_t stride = level.width;
                                // Both channels' twelve bits per row, shifted once
                                // (a 2048x2048 decode: 6.7 ms before, 6.4 after).
                                for (int r = 0; r < 4; r++)
                                {
                                    const uint64_t r3 = rBits >> (12 * r), g3 = gBits >> (12 * r);
                                    uint16_t* row = out + r * stride;

                                    row[0] = uint16_t(rVals[(r3 >> 0) & 7]) | (uint16_t(gVals[(g3 >> 0) & 7]) << 8);
                                    row[1] = uint16_t(rVals[(r3 >> 3) & 7]) | (uint16_t(gVals[(g3 >> 3) & 7]) << 8);
                                    row[2] = uint16_t(rVals[(r3 >> 6) & 7]) | (uint16_t(gVals[(g3 >> 6) & 7]) << 8);
                                    row[3] = uint16_t(rVals[(r3 >> 9) & 7]) | (uint16_t(gVals[(g3 >> 9) & 7]) << 8);
                                }
                            }
                            else
                            {
                                for (int i = 0; i < 16; i++)
                                {
                                    const uint32_t x = xBase + (i & 3);
                                    const uint32_t y = yBase + (i >> 2);
                                    if (x < level.width && y < level.height)
                                    {
                                        const uint8_t rCh = rVals[(rBits >> (3 * i)) & 7];
                                        const uint8_t gCh = gVals[(gBits >> (3 * i)) & 7];
                                        uint16_t* out = reinterpret_cast<uint16_t*>(dstLayer) + y * level.width + x;
                                        *out = uint16_t(rCh) | (uint16_t(gCh) << 8);
                                    }
                                }
                            }
                        }
                    }
                }
            }

            level.offset = at;
            level.size = levelSize;
            level.blocksWide = level.width;
            level.blocksHigh = level.height;
            level.depth = src.volume ? numSlices : 1;
            level.layers = src.volume ? numSlices : src.layers;
        }

        return true;
    }
}
