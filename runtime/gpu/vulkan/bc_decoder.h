#pragma once

#include "gpu/texture.h"
#include <cstdint>

namespace vk::bc
{
    // Whether this Xenos texture format is a Block-Compressed format (BC1..BC5).
    bool IsBCFormat(uint32_t xenosFormat);

    // How much of the Snapdragon workaround applies where the driver's own BC
    // sampling is left enabled (pipeline.cpp turns it off on Qualcomm's
    // driver, because its compressed-sampling path renders
    // BC1-with-1-bit-alpha surfaces black or missing for a frame at a time,
    // and leaves it on under Turnip). MW2_ADRENO_BC says otherwise:
    //   hw    -- keep the driver's BC sampling, as MW2_FORCE_BC_HW=1 does
    //   dxt1  -- keep it, and decode only the BC1 family in software
    //   sw    -- every BC format in software, Turnip's too
    // Unset is `sw` on Qualcomm's driver and `hw` on Turnip.
    enum class AdrenoBC { kAll, kHardware, kDxt1Only };
    AdrenoBC AdrenoMode();

    // Decompress a BC texture into uncompressed formats (RGBA8, R8, RG8).
    // Returns true on success and updates outVulkanFormat to the uncompressed VkFormat.
    bool Decompress(const gpu::TextureData& src, uint32_t xenosFormat,
                    gpu::TextureData& dst, int& outVulkanFormat);

    // Whole blocks are decoded a row of them at a time, sixteen bytes at
    // once, where this build's processor has the instruction for it (ARM64;
    // x86-64 with SSSE3): RowsAvailable says whether it has. The bytes are
    // the ones a block at a time gives, which tests/bc_decoder_test.cpp holds
    // the two to, so it is on wherever it is there; MW2_BC_ROWS=0 keeps to a
    // block at a time. SetRows is the test's, which decodes everything both
    // ways: it says which way from then on, whatever the environment says.
    bool RowsAvailable();
    void SetRows(bool on);
}
