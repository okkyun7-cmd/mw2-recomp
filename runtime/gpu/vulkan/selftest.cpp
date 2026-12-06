// Whether a driver can run the renderer, asked before the game is.
//
// Players on chips nobody here has were left at a black screen by a driver
// that loaded and showed nothing. This is the short answer to "does this
// driver draw": in a process of its own (DriverSelfTest.kt -- a driver that
// crashes takes that process and nothing else), the driver is opened the
// way a run opens it, the device is made by the renderer's own
// vk::pipeline::CreateDevice, which refuses what the renderer cannot use,
// and one small frame is drawn off screen and read back:
//
//   - shaders built as the renderer's are: no vertex attributes, the draw's
//     record found through a draw table at its base vertex and its offset
//     passed on to the pixel stage, positions and the record read from a
//     storage buffer, the texture taken out of one 65,536-image set that is
//     updated after it is bound and indexed non-uniformly (bindings.h);
//   - a BC1 texture sampled by the driver, where the renderer would let it;
//   - the alpha test as a discard, the depth test, blending;
//   - a compute pipeline (the renderer has one, display_table.cpp);
//   - on Arm's own driver, where the renderer leaves the depth tests dynamic:
//     a cutout drawn after a pipeline bind, with the tests left as they were
//     and set again, and a second draw of the cutout's pipeline with nothing
//     sent since the first, the sets bound again, the culling set again or
//     the tests set again (the report's `bind=`). It fails nothing: it says
//     what the driver does with the state the renderer sends again there
//     (bind_state.h).
//
// Every pixel checked has one right answer. What is written to the report
// file, a line a step and flushed at once, is what the app reads: a process
// that died says how far it got.
#ifdef MW2_ANDROID

#include "../../android/android.h"
#include "bindings.h"
#include "pipeline.h"
#include "shader_build.h"
#include "util.h"
#include "../../log.h"

#include <unistd.h>
#include <sys/system_properties.h>

#include <cmath>
#include <chrono>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#if defined(MW2_HAVE_VULKAN) && defined(MW2_VULKAN_DYNAMIC)

namespace
{
#include "shaders/selftest_shaders.inc"

    constexpr uint32_t kSize = 64;
    // Where the two textures sit in the set: far apart, as the renderer's do.
    constexpr uint32_t kCompressedImage = 40000, kPlainImage = 3;
    // Where the compressed one sits in the smaller set (Variant::images): as far from the other.
    constexpr uint32_t kSmallerCompressedImage = 30000;
    static_assert(kSmallerCompressedImage < vk::bindings::kSmallerImageCount);
    constexpr uint32_t kNearest = 4000;
    constexpr uint32_t kComputeValues = 64;

    struct Report
    {
        std::FILE* file = nullptr;
        void Line(const char* format, ...) __attribute__((format(printf, 2, 3)))
        {
            char text[1280];
            va_list arguments;
            va_start(arguments, format);
            std::vsnprintf(text, sizeof text, format, arguments);
            va_end(arguments);
            LOGI("driver: self-test: %s", text);
            if (!file) return;
            std::fprintf(file, "%s\n", text);
            std::fflush(file);
            fsync(fileno(file));
        }
    };

    struct Test
    {
        Report report;
        VkInstance instance = VK_NULL_HANDLE;
        VkPhysicalDevice physical = VK_NULL_HANDLE;
        VkDevice device = VK_NULL_HANDLE;
        VkQueue queue = VK_NULL_HANDLE;
        uint32_t family = 0;
        // The apiVersion the instance was made with (MakeInstance), as the device is made under it.
        uint32_t instanceVersion = 0;
        VkPhysicalDeviceMemoryProperties memory{};
        std::string failure;
        // A textured draw of the frame came out wrong (Draw), and whether the variants are being drawn (DrawVariants).
        bool texturedWrong = false;
        bool quiet = false;
        // The first variant drawn right that the renderer can draw as (Variant::form), or "".
        std::string form;
        // Arm's own driver, not Mesa's for the same chips (PickDevice): where the depth tests after a
        // pipeline bind are asked about (Draw).
        bool armDriver = false;
        // What a cutout drawn after a pipeline bind left of its depth, with the tests left as they were
        // and set again, as the report has it (Draw); "" where it was not asked.
        std::string bind;

        bool Fail(const char* format, ...) __attribute__((format(printf, 2, 3)))
        {
            char text[1024];
            va_list arguments;
            va_start(arguments, format);
            std::vsnprintf(text, sizeof text, format, arguments);
            va_end(arguments);
            if (failure.empty()) failure = text;
            return false;
        }
        bool Ok(VkResult result, const char* what)
        {
            return result == VK_SUCCESS || Fail("%s failed (%d)", what, int(result));
        }
    };

    bool HasInstanceExtension(const char* name)
    {
        uint32_t count = 0;
        if (vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr) != VK_SUCCESS || !count) return false;
        std::vector<VkExtensionProperties> offered(count);
        if (vkEnumerateInstanceExtensionProperties(nullptr, &count, offered.data()) != VK_SUCCESS) return false;
        for (const auto& extension : offered)
            if (std::strcmp(extension.extensionName, name) == 0) return true;
        return false;
    }

    // The instance the presenter makes (presenter.cpp, CreateInstance): the
    // surface extensions named, and the version it asks for (device_commands.h:
    // 1.3 whatever the loader answers, which Android 10's says is 1.1).
    bool MakeInstance(Test& t)
    {
        VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
        app.pApplicationName = "mw2recomp";
        uint32_t enumerated = 0;
        if (vkEnumerateInstanceVersion && vkEnumerateInstanceVersion(&enumerated) != VK_SUCCESS) enumerated = 0;
        app.apiVersion = vk::device_commands::AskedInstanceVersion(enumerated);
        t.report.Line("instance=%u.%u asked, %u.%u from the loader", vk::device_commands::Major(app.apiVersion),
                      vk::device_commands::Minor(app.apiVersion), vk::device_commands::Major(enumerated),
                      vk::device_commands::Minor(enumerated));
        std::vector<const char*> extensions;
        for (const char* name : { VK_KHR_SURFACE_EXTENSION_NAME, "VK_KHR_android_surface" })
        {
            if (!HasInstanceExtension(name))
                return t.Fail("the driver has no %s: it cannot present to the screen", name);
            extensions.push_back(name);
        }
        if (app.apiVersion < VK_API_VERSION_1_1)
            for (const char* name : { VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME,
                                      VK_KHR_MAINTENANCE1_EXTENSION_NAME })
                if (HasInstanceExtension(name)) extensions.push_back(name);
        VkInstanceCreateInfo info{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
        info.pApplicationInfo = &app;
        info.enabledExtensionCount = uint32_t(extensions.size());
        info.ppEnabledExtensionNames = extensions.data();
        VkResult made = vkCreateInstance(&info, nullptr, &t.instance);
        if (made == VK_ERROR_INCOMPATIBLE_DRIVER &&
            vk::device_commands::RetryInstanceVersion(app.apiVersion, enumerated) < app.apiVersion)
        {
            app.apiVersion = vk::device_commands::RetryInstanceVersion(app.apiVersion, enumerated);
            made = vkCreateInstance(&info, nullptr, &t.instance);
        }
        if (!t.Ok(made, "vkCreateInstance")) return false;
        t.instanceVersion = app.apiVersion;
        vk::loader::LoadInstance(t.instance);
        return true;
    }

    bool PickDevice(Test& t)
    {
        uint32_t count = 0;
        vkEnumeratePhysicalDevices(t.instance, &count, nullptr);
        if (!count) return t.Fail("the driver offers no graphics device");
        std::vector<VkPhysicalDevice> devices(count);
        vkEnumeratePhysicalDevices(t.instance, &count, devices.data());
        for (VkPhysicalDevice candidate : devices)
        {
            const uint32_t family = vk::pipeline::GraphicsFamily(candidate);
            if (family == UINT32_MAX) continue;
            t.physical = candidate;
            t.family = family;
            break;
        }
        if (!t.physical) return t.Fail("the driver offers no device that can draw");

        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(t.physical, &properties);
        VkPhysicalDeviceDriverProperties driver{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
        if (vkGetPhysicalDeviceProperties2)
        {
            VkPhysicalDeviceProperties2 more{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
            more.pNext = &driver;
            vkGetPhysicalDeviceProperties2(t.physical, &more);
        }
        t.armDriver = properties.vendorID == 0x13B5 && driver.driverID == VK_DRIVER_ID_ARM_PROPRIETARY;
        t.report.Line("device=%s", properties.deviceName);
        t.report.Line("vendor=0x%04X", properties.vendorID);
        t.report.Line("deviceId=0x%08X", properties.deviceID);
        t.report.Line("driverVersion=0x%08X", properties.driverVersion);
        t.report.Line("driverName=%s", driver.driverName);
        t.report.Line("driverInfo=%s", driver.driverInfo);
        t.report.Line("api=%u.%u.%u", VK_VERSION_MAJOR(properties.apiVersion),
                      VK_VERSION_MINOR(properties.apiVersion), VK_VERSION_PATCH(properties.apiVersion));
        vkGetPhysicalDeviceMemoryProperties(t.physical, &t.memory);
        return true;
    }

    VkDeviceMemory Allocate(Test& t, const VkMemoryRequirements& needs, VkMemoryPropertyFlags want)
    {
        VkMemoryAllocateInfo info{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        info.allocationSize = needs.size;
        info.memoryTypeIndex = vk::util::FindMemory(t.memory, needs.memoryTypeBits, want);
        VkDeviceMemory memory = VK_NULL_HANDLE;
        if (info.memoryTypeIndex == UINT32_MAX) { t.Fail("no memory type for the test's images"); return VK_NULL_HANDLE; }
        t.Ok(vkAllocateMemory(t.device, &info, nullptr, &memory), "vkAllocateMemory");
        return memory;
    }

    struct Buffer
    {
        VkBuffer buffer = VK_NULL_HANDLE;
        void* mapped = nullptr;
    };

    Buffer MakeBuffer(Test& t, VkDeviceSize size, VkBufferUsageFlags usage)
    {
        Buffer made;
        VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        info.size = size;
        info.usage = usage;
        if (!t.Ok(vkCreateBuffer(t.device, &info, nullptr, &made.buffer), "vkCreateBuffer")) return made;
        VkMemoryRequirements needs{};
        vkGetBufferMemoryRequirements(t.device, made.buffer, &needs);
        // Every device has a type that is both (the specification's own promise).
        VkDeviceMemory memory = Allocate(t, needs, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                   VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (!memory) return made;
        if (!t.Ok(vkBindBufferMemory(t.device, made.buffer, memory, 0), "vkBindBufferMemory")) return made;
        t.Ok(vkMapMemory(t.device, memory, 0, VK_WHOLE_SIZE, 0, &made.mapped), "vkMapMemory");
        return made;
    }

    struct Image
    {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
    };

    Image MakeImage(Test& t, VkFormat format, uint32_t width, uint32_t height, VkImageUsageFlags usage,
                    VkImageAspectFlags aspect)
    {
        Image made;
        VkImageCreateInfo info{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = { width, height, 1 };
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (!t.Ok(vkCreateImage(t.device, &info, nullptr, &made.image), "vkCreateImage")) return made;
        VkMemoryRequirements needs{};
        vkGetImageMemoryRequirements(t.device, made.image, &needs);
        VkDeviceMemory memory = Allocate(t, needs, 0);
        if (!memory) return made;
        if (!t.Ok(vkBindImageMemory(t.device, made.image, memory, 0), "vkBindImageMemory")) return made;
        VkImageViewCreateInfo view{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        view.image = made.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = format;
        view.subresourceRange = { aspect, 0, 1, 0, 1 };
        t.Ok(vkCreateImageView(t.device, &view, nullptr, &made.view), "vkCreateImageView");
        return made;
    }

    template <size_t N>
    VkShaderModule Module(Test& t, const uint32_t (&words)[N])
    {
        VkShaderModuleCreateInfo info{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        info.codeSize = sizeof words;
        info.pCode = words;
        VkShaderModule module = VK_NULL_HANDLE;
        t.Ok(vkCreateShaderModule(t.device, &info, nullptr, &module), "vkCreateShaderModule");
        return module;
    }

    // vkGetDeviceProcAddr on `device`, as device_commands.h asks it.
    auto DeviceLookup(VkDevice device)
    {
        return [device](const char* name) {
            return reinterpret_cast<vk::device_commands::Function>(vkGetDeviceProcAddr(device, name));
        };
    }

    uint32_t Bits(float value)
    {
        uint32_t bits;
        std::memcpy(&bits, &value, sizeof bits);
        return bits;
    }

    // The commands that set what the renderer's pipelines leave dynamic (renderer.cpp, `dispatch`), by the
    // names the device was made for: the extension's, or Vulkan 1.3's own (device_commands.h).
    struct StateCommands
    {
        PFN_vkCmdSetCullModeEXT cullMode = nullptr;
        PFN_vkCmdSetFrontFaceEXT frontFace = nullptr;
        PFN_vkCmdSetDepthTestEnableEXT depthTest = nullptr;
        PFN_vkCmdSetDepthWriteEnableEXT depthWrite = nullptr;
        PFN_vkCmdSetDepthCompareOpEXT depthCompare = nullptr;
        PFN_vkCmdSetStencilTestEnableEXT stencilTest = nullptr;
        PFN_vkCmdSetStencilOpEXT stencilOp = nullptr;

        void Load(VkDevice device)
        {
            namespace dc = vk::device_commands;
            const dc::Resolved found = dc::Resolve(DeviceLookup(device), vk::pipeline::CommandRoute());
            cullMode = PFN_vkCmdSetCullModeEXT(found.address[dc::kSetCullMode]);
            frontFace = PFN_vkCmdSetFrontFaceEXT(found.address[dc::kSetFrontFace]);
            depthTest = PFN_vkCmdSetDepthTestEnableEXT(found.address[dc::kSetDepthTestEnable]);
            depthWrite = PFN_vkCmdSetDepthWriteEnableEXT(found.address[dc::kSetDepthWriteEnable]);
            depthCompare = PFN_vkCmdSetDepthCompareOpEXT(found.address[dc::kSetDepthCompareOp]);
            stencilTest = PFN_vkCmdSetStencilTestEnableEXT(found.address[dc::kSetStencilTestEnable]);
            stencilOp = PFN_vkCmdSetStencilOpEXT(found.address[dc::kSetStencilOp]);
        }
        bool Loaded() const
        {
            return cullMode && frontFace && depthTest && depthWrite && depthCompare && stencilTest && stencilOp;
        }

        // What a Mali's draw sets again after a bind (bind_state.h), in the renderer's order, as the
        // draws of the test need it: the nearer surface wins and is written, nothing is culled.
        void Set(VkCommandBuffer commands) const
        {
            vkCmdSetDepthBias(commands, 0.0f, 0.0f, 0.0f);
            cullMode(commands, VK_CULL_MODE_NONE);
            frontFace(commands, VK_FRONT_FACE_COUNTER_CLOCKWISE);
            depthTest(commands, VK_TRUE);
            depthWrite(commands, VK_TRUE);
            depthCompare(commands, VK_COMPARE_OP_LESS);
            stencilTest(commands, VK_FALSE);
            stencilOp(commands, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP,
                      VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS);
            vkCmdSetStencilCompareMask(commands, VK_STENCIL_FACE_FRONT_AND_BACK, 0xFF);
            vkCmdSetStencilWriteMask(commands, VK_STENCIL_FACE_FRONT_AND_BACK, 0xFF);
            vkCmdSetStencilReference(commands, VK_STENCIL_FACE_FRONT_AND_BACK, 0);
        }

        // The depth and stencil tests alone, as the renderer sends them (DrawOp::kDepthTests).
        void Tests(VkCommandBuffer commands) const
        {
            depthTest(commands, VK_TRUE);
            depthWrite(commands, VK_TRUE);
            depthCompare(commands, VK_COMPARE_OP_LESS);
            stencilTest(commands, VK_FALSE);
            stencilOp(commands, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP,
                      VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS);
        }
    };

    // One draw of the frame: a rectangle in clip space at a depth, with its
    // record (selftest.frag: image, mode, sampler, tint).
    struct Quad
    {
        float x0, y0, x1, y1, z;
        uint32_t image, mode, sampler;
        float tint[4];
        bool blended;
    };

    struct Expected
    {
        uint32_t x, y;
        uint8_t r, g, b;
        const char* what;
        bool textured;
    };

    // One way of drawing the frame. The first is the frame as the renderer draws it; the others change one
    // thing each, and are drawn only after a textured draw has come out wrong (DrawVariants), so that the
    // log from such a phone says which thing it was. Arm's Mali drivers r32p0 to r34p0 (Mali-G57, G77 and
    // G610 phones at r32p1) sample zero out of an array of 65,536 images and draw out of one of 32,768:
    // smaller-set (docs/android.md, Mali).
    struct Variant
    {
        const char* name;
        bool writeBeforeBind;  // the images' descriptors are written with the set, before it is bound, not after
        bool rebind;           // and the set is bound again after they are written
        bool uniformIndex;     // the images and samplers are indexed without nonuniformEXT
        uint32_t texels;       // 0: textures of 4x4 and 2x1; else the green one's width and height, and a cutout of that by a quarter
        bool plain;            // two plain combined image samplers in a set of their own, not the 65,536-image set
        uint32_t images;       // 0: the set's images are the renderer's bindings::kImageCount; else this many
        // The renderer draws this way where the frame failed and this way passed: the test then passes, says
        // "form=<name>", and the launcher gives the run MW2_DRIVER_FORM=<name> (vk::pipeline::ImageCount).
        bool form;
    };
    constexpr Variant kBase{ "base", false, false, false, 0, false, 0, false };
    constexpr Variant kVariants[] = {
        { "pre-bind", true, false, false, 0, false, 0, false },
        { "rebind", false, true, false, 0, false, 0, false },
        { "uniform-index", false, false, true, 0, false, 0, false },
        { "large-texture", false, false, false, 64, false, 0, false },
        { "plain-sampler", true, false, false, 0, true, 0, false },
        { "smaller-set", false, false, false, 0, false, vk::bindings::kSmallerImageCount, true },
    };

    // `setprop debug.mw2.selftest_variants 1` draws the variants whatever the frame did, to see them run
    // (docs/switches.md).
    bool VariantsForced()
    {
        char value[PROP_VALUE_MAX] = {};
        return __system_property_get("debug.mw2.selftest_variants", value) > 0 && value[0] == '1';
    }

    bool Draw(Test& t, const Variant& way)
    {
        const bool compressed = vk::pipeline::TextureCompressionBC() && !way.texels;
        // The set's images, and where the compressed texture is among them.
        const uint32_t imageCount = way.images ? way.images : vk::bindings::kImageCount;
        const uint32_t compressedImage = way.images ? kSmallerCompressedImage : kCompressedImage;
        if (!t.quiet) t.report.Line("bc1=%s", compressed ? "sampled by the driver" : "decoded by the runtime (not tested here)");
        // The depth tests after a pipeline bind: asked in the frame itself, not in its variants, of Arm's
        // own driver where the renderer leaves them dynamic.
        const bool probe = !t.quiet && t.armDriver && vk::pipeline::HasExtendedDynamicState() &&
                           !vk::pipeline::LegacyMode();

        // ---- the target and what is sampled --------------------------------
        Image colour = MakeImage(t, VK_FORMAT_R8G8B8A8_UNORM, kSize, kSize,
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                 VK_IMAGE_ASPECT_COLOR_BIT);
        // D16 is the one depth format every device must draw to.
        Image depth = MakeImage(t, VK_FORMAT_D16_UNORM, kSize, kSize,
                                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
        const VkImageUsageFlags sampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        // One block of solid green, as DXT1 or as the texels the runtime's decoder would hand over.
        // The frame's textures: 4x4 and 2x1 texels, or 64x64 and 64x16 in the variant that asks whether size matters.
        const uint32_t greenWidth = way.texels ? way.texels : 4, greenHeight = greenWidth;
        const uint32_t cutoutWidth = way.texels ? way.texels : 2, cutoutHeight = way.texels ? way.texels / 4 : 1;
        Image green = compressed
            ? MakeImage(t, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 4, 4, sampled, VK_IMAGE_ASPECT_COLOR_BIT)
            : MakeImage(t, VK_FORMAT_R8G8B8A8_UNORM, greenWidth, greenHeight, sampled, VK_IMAGE_ASPECT_COLOR_BIT);
        // Two halves: a transparent one the alpha test drops, an opaque blue one.
        Image cutout = MakeImage(t, VK_FORMAT_R8G8B8A8_UNORM, cutoutWidth, cutoutHeight, sampled, VK_IMAGE_ASPECT_COLOR_BIT);
        if (!t.failure.empty()) return false;

        Buffer upload = MakeBuffer(t, 32768, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        Buffer readback = MakeBuffer(t, kSize * kSize * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        Buffer arena = MakeBuffer(t, 4096 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        Buffer values = MakeBuffer(t, kComputeValues * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        if (!t.failure.empty()) return false;

        auto* bytes = static_cast<uint8_t*>(upload.mapped);
        constexpr uint32_t kGreenAt = 0, kCutoutAt = 16384;
        if (compressed)
        {
            // colour0 = colour1 = 0x07E0, every texel the first.
            const uint8_t block[8] = { 0xE0, 0x07, 0xE0, 0x07, 0, 0, 0, 0 };
            std::memcpy(bytes + kGreenAt, block, sizeof block);
        }
        else
        {
            for (uint32_t i = 0; i < greenWidth * greenHeight; i++)
            {
                const uint8_t texel[4] = { 0, 255, 0, 255 };
                std::memcpy(bytes + kGreenAt + i * 4, texel, 4);
            }
        }
        const uint8_t clear[4] = { 255, 255, 255, 0 }, blue[4] = { 0, 0, 255, 255 };
        for (uint32_t i = 0; i < cutoutWidth * cutoutHeight; i++)
            std::memcpy(bytes + kCutoutAt + i * 4, (i % cutoutWidth) < cutoutWidth / 2 ? clear : blue, 4);

        const Quad quads[] = {
            // Top left: red, then half-transparent white blended over its corner.
            { -1, -1, 0, 0, 0.5f, 0, 0, 0, { 1, 0, 0, 1 }, false },
            // Top right: the compressed texture.
            { 0, -1, 1, 0, 0.5f, compressedImage, 1, kNearest, { 1, 1, 1, 1 }, false },
            // Bottom left: the alpha test, its left half dropped.
            { -1, 0, 0, 1, 0.5f, kPlainImage, 2, kNearest, { 1, 1, 1, 1 }, false },
            // Bottom right: yellow in front, magenta behind it drawn after: the depth test keeps yellow.
            { 0, 0, 1, 1, 0.25f, 0, 0, 0, { 1, 1, 0, 1 }, false },
            { 0, 0, 1, 1, 0.75f, 0, 0, 0, { 1, 0, 1, 1 }, false },
            { -1, -1, -0.5f, -0.5f, 0.125f, 0, 0, 0, { 1, 1, 1, 0.5f }, true },
            // The depth tests after a pipeline bind, drawn after the frame where they are asked about. In
            // the red, right of the blended corner, two rows: in each a draw that leaves only its depth,
            // in front of the red, and then a cutout in front of that, its left half discarded and no
            // colour written. Cyan between the two depths is drawn over both rows last: it shows where
            // the cutout discarded and not where it did not. The first row is drawn as Vulkan allows,
            // the tests set once and the cutout's pipeline bound after them; the second with the tests
            // set again after each bind, as the renderer draws on a Mali (bind_state.h). A driver that
            // goes on drawing the cutout as it drew the draw before the bind, which drops no pixel,
            // leaves the cutout's depth where it discarded, and the red under both halves: Arm's own
            // drivers r38p0 to r44p0 by Arm's errata notice (3809538), and a title's fences and leaves
            // were filled in black for it (mw2-recomp #2).
            { -0.5f, -1, 0, -0.84375f, 0.4375f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -0.5f, -1, 0, -0.84375f, 0.25f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -0.5f, -0.84375f, 0, -0.6875f, 0.4375f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -0.5f, -0.84375f, 0, -0.6875f, 0.25f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -0.5f, -1, 0, -0.6875f, 0.375f, 0, 0, 0, { 0, 1, 1, 1 }, false },
            // A second draw of the cutout's pipeline, four rows more (two beside the first two, two under
            // the blended corner): in each the draw that leaves only its depth, then two cutouts side by
            // side, the pipeline bound and the state set before the first and, before the second:
            // nothing at all; the sets bound again; the culling set again; the tests set again. Cyan
            // over each pair of rows as above. The K56's r41p0 drew grass and reeds whole in their depth
            // for a frame where a run of a title's draws was cut in two with nothing sent between the
            // halves (the index stream's chunk ended there): bind_state.h, "every hardware draw".
            { -0.5f, -0.6875f, 0, -0.53125f, 0.4375f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -0.5f, -0.6875f, -0.25f, -0.53125f, 0.25f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -0.25f, -0.6875f, 0, -0.53125f, 0.25f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -0.5f, -0.53125f, 0, -0.375f, 0.4375f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -0.5f, -0.53125f, -0.25f, -0.375f, 0.25f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -0.25f, -0.53125f, 0, -0.375f, 0.25f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -0.5f, -0.6875f, 0, -0.375f, 0.375f, 0, 0, 0, { 0, 1, 1, 1 }, false },
            { -1, -0.5f, -0.5f, -0.34375f, 0.4375f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -1, -0.5f, -0.75f, -0.34375f, 0.25f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -0.75f, -0.5f, -0.5f, -0.34375f, 0.25f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -1, -0.34375f, -0.5f, -0.1875f, 0.4375f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -1, -0.34375f, -0.75f, -0.1875f, 0.25f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -0.75f, -0.34375f, -0.5f, -0.1875f, 0.25f, 0, 0, 0, { 0, 0, 0, 0 }, false },
            { -1, -0.5f, -0.5f, -0.1875f, 0.375f, 0, 0, 0, { 0, 1, 1, 1 }, false },
        };
        constexpr uint32_t kQuads = sizeof quads / sizeof quads[0];
        // The frame's own, the five of the depth tests after a bind, and the fourteen of a second draw.
        constexpr uint32_t kFrameQuads = 6;
        static_assert(kFrameQuads + 5 + 14 == kQuads);
        // The records first, eight words each, then six vertices of eight
        // words a quad, then the draw table (selftest.vert): an entry a quad,
        // the record's dword offset and where its vertices are, found at the
        // quad's draw's base vertex.
        auto* words = static_cast<uint32_t*>(arena.mapped);
        std::memset(words, 0, 4096 * 4);
        constexpr uint32_t kVertexWords = 256, kTableWords = 2048;
        static_assert(kQuads * 8 <= kVertexWords && kVertexWords + kQuads * 48 <= kTableWords &&
                          kTableWords + kQuads * 2 <= 4096,
                      "the records, then the vertices, then the draw table, in the arena");
        for (uint32_t q = 0; q < kQuads; q++)
        {
            const Quad& quad = quads[q];
            uint32_t* record = words + q * 8;
            const uint32_t at = kVertexWords + q * 48;
            words[kTableWords + q * 2] = q * 8;
            words[kTableWords + q * 2 + 1] = at;
            record[1] = quad.image;
            record[2] = quad.mode;
            record[3] = quad.sampler;
            for (int i = 0; i < 4; i++) record[4 + i] = Bits(quad.tint[i]);
            const float corners[6][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 0, 1 }, { 1, 0 }, { 1, 1 } };
            for (uint32_t v = 0; v < 6; v++)
            {
                uint32_t* vertex = words + at + v * 8;
                vertex[0] = Bits(quad.x0 + (quad.x1 - quad.x0) * corners[v][0]);
                vertex[1] = Bits(quad.y0 + (quad.y1 - quad.y0) * corners[v][1]);
                vertex[2] = Bits(quad.z);
                vertex[4] = Bits(corners[v][0]);
                vertex[5] = Bits(corners[v][1]);
            }
        }
        auto* numbers = static_cast<uint32_t*>(values.mapped);
        for (uint32_t i = 0; i < kComputeValues; i++) numbers[i] = i * 7;

        // ---- the sets --------------------------------------------------------
        VkDescriptorSetLayoutBinding arenaBinding{};
        arenaBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        arenaBinding.descriptorCount = 1;
        arenaBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT |
                                  VK_SHADER_STAGE_COMPUTE_BIT;
        VkDescriptorSetLayoutCreateInfo arenaInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        arenaInfo.bindingCount = 1;
        arenaInfo.pBindings = &arenaBinding;
        VkDescriptorSetLayout arenaLayout = VK_NULL_HANDLE;
        if (!t.Ok(vkCreateDescriptorSetLayout(t.device, &arenaInfo, nullptr, &arenaLayout),
                  "vkCreateDescriptorSetLayout")) return false;

        // The renderer's texture set, at its size and with its flags.
        VkDescriptorSetLayoutBinding textureBindings[2]{};
        textureBindings[0].binding = vk::bindings::kImages;
        textureBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        textureBindings[0].descriptorCount = imageCount;
        textureBindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        textureBindings[1].binding = vk::bindings::kSamplers;
        textureBindings[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        textureBindings[1].descriptorCount = vk::bindings::kSamplerCount;
        textureBindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        // Both as the renderer's own (pipeline.cpp).
        const VkDescriptorBindingFlags flags[2] = {
            VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
                VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT,
            VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
                VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT,
        };
        VkDescriptorSetLayoutBindingFlagsCreateInfo flagsInfo{
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO };
        flagsInfo.bindingCount = 2;
        flagsInfo.pBindingFlags = flags;
        VkDescriptorSetLayoutCreateInfo textureInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        textureInfo.pNext = &flagsInfo;
        textureInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
        textureInfo.bindingCount = 2;
        textureInfo.pBindings = textureBindings;
        VkDescriptorSetLayout textureLayout = VK_NULL_HANDLE;
        // The variant that asks whether the driver textures at all has two plain combined image samplers
        // in the place of the 65,536 images.
        VkDescriptorSetLayoutBinding plainBindings[2]{};
        for (uint32_t i = 0; i < 2; i++)
        {
            plainBindings[i].binding = i;
            plainBindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            plainBindings[i].descriptorCount = 1;
            plainBindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        VkDescriptorSetLayoutCreateInfo plainInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        plainInfo.bindingCount = 2;
        plainInfo.pBindings = plainBindings;
        if (!t.Ok(vkCreateDescriptorSetLayout(t.device, way.plain ? &plainInfo : &textureInfo, nullptr, &textureLayout),
                  "vkCreateDescriptorSetLayout (the texture set: 65,536 textures, updated after they are bound)")) return false;

        const VkDescriptorPoolSize sizes[] = {
            { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 },
            { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, imageCount },
            { VK_DESCRIPTOR_TYPE_SAMPLER, vk::bindings::kSamplerCount },
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 },
        };
        VkDescriptorPoolCreateInfo poolInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
        poolInfo.maxSets = 3;
        poolInfo.poolSizeCount = 4;
        poolInfo.pPoolSizes = sizes;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        if (!t.Ok(vkCreateDescriptorPool(t.device, &poolInfo, nullptr, &pool), "vkCreateDescriptorPool")) return false;
        const VkDescriptorSetLayout layouts[3] = { arenaLayout, textureLayout, arenaLayout };
        VkDescriptorSet sets[3]{};
        VkDescriptorSetAllocateInfo allocate{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        allocate.descriptorPool = pool;
        allocate.descriptorSetCount = 3;
        allocate.pSetLayouts = layouts;
        if (!t.Ok(vkAllocateDescriptorSets(t.device, &allocate, sets), "vkAllocateDescriptorSets")) return false;

        VkSamplerCreateInfo samplerInfo{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        samplerInfo.magFilter = samplerInfo.minFilter = VK_FILTER_NEAREST;
        samplerInfo.addressModeU = samplerInfo.addressModeV = samplerInfo.addressModeW =
            VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VkSampler sampler = VK_NULL_HANDLE;
        if (!t.Ok(vkCreateSampler(t.device, &samplerInfo, nullptr, &sampler), "vkCreateSampler")) return false;

        const VkDescriptorBufferInfo arenaView{ arena.buffer, 0, VK_WHOLE_SIZE };
        const VkDescriptorBufferInfo valuesView{ values.buffer, 0, VK_WHOLE_SIZE };
        const VkDescriptorImageInfo greenView{ VK_NULL_HANDLE, green.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        const VkDescriptorImageInfo cutoutView{ VK_NULL_HANDLE, cutout.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        const VkDescriptorImageInfo samplerView{ sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED };
        VkWriteDescriptorSet writes[5]{};
        for (auto& write : writes)
        {
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.descriptorCount = 1;
        }
        writes[0].dstSet = sets[0];
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[0].pBufferInfo = &arenaView;
        writes[1].dstSet = sets[2];
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[1].pBufferInfo = &valuesView;
        writes[2].dstSet = sets[1];
        writes[2].dstBinding = vk::bindings::kSamplers;
        writes[2].dstArrayElement = kNearest;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        writes[2].pImageInfo = &samplerView;
        // The two images are written after the set is bound, below.
        writes[3].dstSet = sets[1];
        writes[3].dstBinding = vk::bindings::kImages;
        writes[3].dstArrayElement = compressedImage;
        writes[3].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[3].pImageInfo = &greenView;
        writes[4] = writes[3];
        writes[4].dstArrayElement = kPlainImage;
        writes[4].pImageInfo = &cutoutView;
        // Before the set is bound: the arena, the values and the sampler; the two images as well in the variants
        // that write them early, and in the plain one, whose set holds nothing else.
        std::vector<VkWriteDescriptorSet> early{ writes[0], writes[1] };
        const VkDescriptorImageInfo greenPlain{ sampler, green.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        const VkDescriptorImageInfo cutoutPlain{ sampler, cutout.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        if (way.plain)
        {
            writes[3].dstBinding = 0;
            writes[3].dstArrayElement = 0;
            writes[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[3].pImageInfo = &greenPlain;
            writes[4].dstBinding = 1;
            writes[4].dstArrayElement = 0;
            writes[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[4].pImageInfo = &cutoutPlain;
            early.push_back(writes[3]);
            early.push_back(writes[4]);
        }
        else
        {
            early.push_back(writes[2]);
            if (way.writeBeforeBind)
            {
                early.push_back(writes[3]);
                early.push_back(writes[4]);
            }
        }
        vkUpdateDescriptorSets(t.device, uint32_t(early.size()), early.data(), 0, nullptr);

        // ---- the pass and its pipelines --------------------------------------
        VkAttachmentDescription attachments[2]{};
        attachments[0].format = VK_FORMAT_R8G8B8A8_UNORM;
        attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        attachments[0].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        attachments[1] = attachments[0];
        attachments[1].format = VK_FORMAT_D16_UNORM;
        attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        const VkAttachmentReference colourReference{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        const VkAttachmentReference depthReference{ 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colourReference;
        subpass.pDepthStencilAttachment = &depthReference;
        VkRenderPassCreateInfo passInfo{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
        passInfo.attachmentCount = 2;
        passInfo.pAttachments = attachments;
        passInfo.subpassCount = 1;
        passInfo.pSubpasses = &subpass;
        // The copy after the pass reads what the pass stored: without this the pass's implicit
        // dependency at its end waits for nothing, and a tiler (a Mali) copies the image before its
        // tiles are written, so every pixel read back is what the memory held before.
        VkSubpassDependency stored{};
        stored.srcSubpass = 0;
        stored.dstSubpass = VK_SUBPASS_EXTERNAL;
        stored.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        stored.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        stored.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        stored.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        passInfo.dependencyCount = 1;
        passInfo.pDependencies = &stored;
        VkRenderPass pass = VK_NULL_HANDLE;
        if (!t.Ok(vkCreateRenderPass(t.device, &passInfo, nullptr, &pass), "vkCreateRenderPass")) return false;
        const VkImageView views[2] = { colour.view, depth.view };
        VkFramebufferCreateInfo framebufferInfo{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        framebufferInfo.renderPass = pass;
        framebufferInfo.attachmentCount = 2;
        framebufferInfo.pAttachments = views;
        framebufferInfo.width = framebufferInfo.height = kSize;
        framebufferInfo.layers = 1;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        if (!t.Ok(vkCreateFramebuffer(t.device, &framebufferInfo, nullptr, &framebuffer), "vkCreateFramebuffer"))
            return false;

        VkPipelineLayoutCreateInfo layoutInfo{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        layoutInfo.setLayoutCount = 2;
        layoutInfo.pSetLayouts = layouts;
        VkPipelineLayout layout = VK_NULL_HANDLE, computeLayout = VK_NULL_HANDLE;
        if (!t.Ok(vkCreatePipelineLayout(t.device, &layoutInfo, nullptr, &layout), "vkCreatePipelineLayout"))
            return false;
        layoutInfo.setLayoutCount = 1;
        if (!t.Ok(vkCreatePipelineLayout(t.device, &layoutInfo, nullptr, &computeLayout), "vkCreatePipelineLayout"))
            return false;

        if (!t.quiet) t.report.Line("stage=shaders");
        const VkShaderModule vertex = Module(t, kSelfTestVertex);
        const VkShaderModule fragment = way.plain ? Module(t, kSelfTestFragmentPlain)
                                      : way.uniformIndex ? Module(t, kSelfTestFragmentUniform)
                                      : way.images ? Module(t, kSelfTestFragmentSmaller)
                                                         : Module(t, kSelfTestFragment);
        const VkShaderModule compute = Module(t, kSelfTestCompute);
        if (!t.failure.empty()) return false;

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertex;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragment;
        stages[0].pName = stages[1].pName = "main";
        VkPipelineVertexInputStateCreateInfo vertexInput{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
        VkPipelineInputAssemblyStateCreateInfo assembly{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        const VkViewport viewport{ 0, 0, float(kSize), float(kSize), 0, 1 };
        const VkRect2D scissor{ { 0, 0 }, { kSize, kSize } };
        VkPipelineViewportStateCreateInfo viewportState{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
        viewportState.viewportCount = 1;
        viewportState.pViewports = &viewport;
        viewportState.scissorCount = 1;
        viewportState.pScissors = &scissor;
        VkPipelineRasterizationStateCreateInfo raster{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo multisample{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depthState{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
        depthState.depthTestEnable = VK_TRUE;
        depthState.depthWriteEnable = VK_TRUE;
        depthState.depthCompareOp = VK_COMPARE_OP_LESS;
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo blendState{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
        blendState.attachmentCount = 1;
        blendState.pAttachments = &blend;
        VkGraphicsPipelineCreateInfo pipelineInfo{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
        pipelineInfo.stageCount = 2;
        pipelineInfo.pStages = stages;
        pipelineInfo.pVertexInputState = &vertexInput;
        pipelineInfo.pInputAssemblyState = &assembly;
        pipelineInfo.pViewportState = &viewportState;
        pipelineInfo.pRasterizationState = &raster;
        pipelineInfo.pMultisampleState = &multisample;
        pipelineInfo.pDepthStencilState = &depthState;
        pipelineInfo.pColorBlendState = &blendState;
        pipelineInfo.layout = layout;
        pipelineInfo.renderPass = pass;
        if (!t.quiet) t.report.Line("stage=pipelines");
        VkPipeline opaque = VK_NULL_HANDLE, blended = VK_NULL_HANDLE, computePipeline = VK_NULL_HANDLE;
        if (!t.Ok(vkCreateGraphicsPipelines(t.device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &opaque),
                  "vkCreateGraphicsPipelines")) return false;
        blend.blendEnable = VK_TRUE;
        blend.srcColorBlendFactor = blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blend.dstColorBlendFactor = blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.colorBlendOp = blend.alphaBlendOp = VK_BLEND_OP_ADD;
        depthState.depthWriteEnable = VK_FALSE;
        if (!t.Ok(vkCreateGraphicsPipelines(t.device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &blended),
                  "vkCreateGraphicsPipelines (blended)")) return false;
        // The two pipelines of the depth tests after a bind, made as the renderer's are: the tests, the
        // culling and the rest left dynamic (shader_build.h), and no colour channel written. A driver
        // that makes neither says so in the report and is not failed for it: the frame is the verdict.
        VkPipeline depthOnly = VK_NULL_HANDLE, cutoutOnly = VK_NULL_HANDLE;
        StateCommands state;
        if (probe) state.Load(t.device);
        if (probe && state.Loaded())
        {
            const auto module = [&t](const uint32_t* words, size_t bytes) {
                VkShaderModuleCreateInfo info{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
                info.codeSize = bytes;
                info.pCode = words;
                VkShaderModule made = VK_NULL_HANDLE;
                return vkCreateShaderModule(t.device, &info, nullptr, &made) == VK_SUCCESS ? made : VK_NULL_HANDLE;
            };
            VkPipelineShaderStageCreateInfo probeStages[2] = { stages[0], stages[1] };
            VkPipelineViewportStateCreateInfo dynamicViewport{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
            dynamicViewport.viewportCount = dynamicViewport.scissorCount = 1;
            const VkPipelineRasterizationStateCreateInfo dynamicRaster = vk::shaders::Rasterisation();
            const VkPipelineDepthStencilStateCreateInfo dynamicDepth{
                VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
            const VkPipelineColorBlendAttachmentState noColour{};
            VkPipelineColorBlendStateCreateInfo noColourState{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
            noColourState.attachmentCount = 1;
            noColourState.pAttachments = &noColour;
            VkPipelineDynamicStateCreateInfo dynamic{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
            dynamic.dynamicStateCount = vk::shaders::kDynamicStateCount;
            dynamic.pDynamicStates = vk::shaders::kDynamicStates;
            VkGraphicsPipelineCreateInfo info = pipelineInfo;
            info.pStages = probeStages;
            info.pViewportState = &dynamicViewport;
            info.pRasterizationState = &dynamicRaster;
            info.pDepthStencilState = &dynamicDepth;
            info.pColorBlendState = &noColourState;
            info.pDynamicState = &dynamic;
            probeStages[1].module = module(kSelfTestDepth, sizeof kSelfTestDepth);
            if (probeStages[1].module &&
                vkCreateGraphicsPipelines(t.device, VK_NULL_HANDLE, 1, &info, nullptr, &depthOnly) != VK_SUCCESS)
                depthOnly = VK_NULL_HANDLE;
            probeStages[1].module = module(kSelfTestCutout, sizeof kSelfTestCutout);
            if (probeStages[1].module &&
                vkCreateGraphicsPipelines(t.device, VK_NULL_HANDLE, 1, &info, nullptr, &cutoutOnly) != VK_SUCCESS)
                cutoutOnly = VK_NULL_HANDLE;
        }
        const bool probed = depthOnly && cutoutOnly;
        VkComputePipelineCreateInfo computeInfo{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        computeInfo.stage = stages[0];
        computeInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        computeInfo.stage.module = compute;
        computeInfo.layout = computeLayout;
        if (!t.Ok(vkCreateComputePipelines(t.device, VK_NULL_HANDLE, 1, &computeInfo, nullptr, &computePipeline),
                  "vkCreateComputePipelines")) return false;

        // ---- the frame ---------------------------------------------------------
        if (!t.quiet) t.report.Line("stage=draw");
        VkCommandPoolCreateInfo commandPoolInfo{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        commandPoolInfo.queueFamilyIndex = t.family;
        VkCommandPool commandPool = VK_NULL_HANDLE;
        if (!t.Ok(vkCreateCommandPool(t.device, &commandPoolInfo, nullptr, &commandPool), "vkCreateCommandPool"))
            return false;
        VkCommandBufferAllocateInfo commandInfo{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        commandInfo.commandPool = commandPool;
        commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        commandInfo.commandBufferCount = 1;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        if (!t.Ok(vkAllocateCommandBuffers(t.device, &commandInfo, &commands), "vkAllocateCommandBuffers"))
            return false;
        VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(commands, &begin);

        struct Upload { VkImage image; uint32_t at, width, height; };
        for (const Upload& one : { Upload{ green.image, kGreenAt, greenWidth, greenHeight },
                                   Upload{ cutout.image, kCutoutAt, cutoutWidth, cutoutHeight } })
        {
            vk::util::Barrier(commands, one.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                              VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy region{};
            region.bufferOffset = one.at;
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.imageExtent = { one.width, one.height, 1 };
            vkCmdCopyBufferToImage(commands, upload.buffer, one.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            vk::util::Barrier(commands, one.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                              VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                              VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        }

        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout, 0, 1, &sets[2], 0, nullptr);
        vkCmdDispatch(commands, kComputeValues / 16, 1, 1);

        VkClearValue clears[2]{};
        clears[0].color.float32[0] = 0.1f;
        clears[0].color.float32[1] = 0.2f;
        clears[0].color.float32[2] = 0.3f;
        clears[0].color.float32[3] = 1.0f;
        clears[1].depthStencil.depth = 1.0f;
        VkRenderPassBeginInfo passBegin{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        passBegin.renderPass = pass;
        passBegin.framebuffer = framebuffer;
        passBegin.renderArea = scissor;
        passBegin.clearValueCount = 2;
        passBegin.pClearValues = clears;
        vkCmdBeginRenderPass(commands, &passBegin, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 2, sets, 0, nullptr);
        // As the renderer does: a texture's place in the set is written with the set bound; the variants that
        // write it early do not, and one binds the set again after.
        if (!way.writeBeforeBind && !way.plain)
        {
            vkUpdateDescriptorSets(t.device, 2, writes + 3, 0, nullptr);
            if (way.rebind)
                vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 2, sets, 0, nullptr);
        }
        // The base vertex is where the quad's draw table entry is (selftest.vert).
        const auto draw = [&](uint32_t q) { vkCmdDraw(commands, 6, 1, kTableWords + q * 2, 0); };
        for (uint32_t q = 0; q < kFrameQuads; q++)
        {
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, quads[q].blended ? blended : opaque);
            draw(q);
        }
        if (probed)
        {
            // The first row, as a title's depth prepass goes where nothing is done about the driver: the
            // tests are set for the draw that leaves only its depth, and the cutout's pipeline is bound
            // after it with the state left as it is, which Vulkan keeps across the bind.
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, depthOnly);
            vkCmdSetViewport(commands, 0, 1, &viewport);
            vkCmdSetScissor(commands, 0, 1, &scissor);
            state.Set(commands);
            draw(kFrameQuads);
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, cutoutOnly);
            draw(kFrameQuads + 1);
            // The second row, as the renderer draws on a Mali: the state set again after each bind.
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, depthOnly);
            state.Set(commands);
            draw(kFrameQuads + 2);
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, cutoutOnly);
            state.Set(commands);
            draw(kFrameQuads + 3);
            // A second draw of the cutout's pipeline (the quads' comment): what is sent between the two.
            for (uint32_t row = 0; row < 4; row++)
            {
                const uint32_t first = kFrameQuads + 5 + row * 3 + (row >= 2 ? 1 : 0);
                vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, depthOnly);
                state.Set(commands);
                draw(first);
                vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, cutoutOnly);
                state.Set(commands);
                draw(first + 1);
                if (row == 1)
                    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 2, sets, 0, nullptr);
                else if (row == 2) state.cullMode(commands, VK_CULL_MODE_NONE);
                else if (row == 3) state.Tests(commands);
                draw(first + 2);
            }
            // Cyan between the two depths, with the frame's own pipeline, whose tests are part of it.
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, opaque);
            draw(kFrameQuads + 4);
            draw(kFrameQuads + 11);
            draw(kFrameQuads + 18);
        }
        vkCmdEndRenderPass(commands);

        VkBufferImageCopy out{};
        out.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        out.imageExtent = { kSize, kSize, 1 };
        vkCmdCopyImageToBuffer(commands, colour.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &out);
        // And the copy's and the compute shader's writes are made visible to the reads below.
        VkMemoryBarrier toHost{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
        toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &toHost, 0, nullptr, 0, nullptr);
        if (!t.Ok(vkEndCommandBuffer(commands), "vkEndCommandBuffer")) return false;

        VkFenceCreateInfo fenceInfo{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        VkFence fence = VK_NULL_HANDLE;
        if (!t.Ok(vkCreateFence(t.device, &fenceInfo, nullptr, &fence), "vkCreateFence")) return false;
        VkSubmitInfo submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commands;
        if (!t.Ok(vkQueueSubmit(t.queue, 1, &submit, fence), "vkQueueSubmit")) return false;
        const VkResult waited = vkWaitForFences(t.device, 1, &fence, VK_TRUE, 10'000'000'000ull);
        if (waited == VK_TIMEOUT) return t.Fail("the graphics chip did not finish the test frame in 10 s");
        if (!t.Ok(waited, "vkWaitForFences")) return false;

        // ---- what came back ------------------------------------------------------
        if (!t.quiet) t.report.Line("stage=compare");
        for (uint32_t i = 0; i < kComputeValues; i++)
            if (numbers[i] != i * 7 * 3 + i + 1)
                return t.Fail("the compute shader wrote %u at %u where %u belongs", numbers[i], i, i * 7 * 3 + i + 1);

        const Expected expected[] = {
            { 8, 8, 255, 128, 128, "white blended over red", false },
            { 24, 24, 255, 0, 0, "the red rectangle", false },
            { 48, 16, 0, 255, 0, compressed ? "the BC1 texture" : "the green texture", true },
            { 8, 48, 26, 51, 77, "the alpha test's dropped half (the clear colour)", false },
            { 24, 48, 0, 0, 255, "the alpha test's kept half", true },
            { 48, 48, 255, 255, 0, "the depth test (yellow in front of magenta)", false },
        };
        const auto* pixels = static_cast<const uint8_t*>(readback.mapped);
        std::string wrong;
        for (const Expected& e : expected)
        {
            const uint8_t* p = pixels + (e.y * kSize + e.x) * 4;
            const bool right = std::abs(int(p[0]) - e.r) <= 8 && std::abs(int(p[1]) - e.g) <= 8 &&
                               std::abs(int(p[2]) - e.b) <= 8;
            if (!right && e.textured) t.texturedWrong = true;
            if (!t.quiet)
                t.report.Line("pixel=%u,%u %02X%02X%02X want %02X%02X%02X %s: %s", e.x, e.y, p[0], p[1], p[2],
                              e.r, e.g, e.b, right ? "ok" : "WRONG", e.what);
            if (!right && wrong.size() < 380)
            {
                // Every pixel that is wrong, not the first only: the log of a
                // failed test has to say whether one draw failed or all of
                // them (a Mali-G68 at r38p1 reported the blend alone, and a
                // frame of all black would have read the same).
                char text[200];
                std::snprintf(text, sizeof text, "%s came out #%02X%02X%02X, not #%02X%02X%02X", e.what,
                              p[0], p[1], p[2], e.r, e.g, e.b);
                if (!wrong.empty()) wrong += "; ";
                wrong += text;
            }
        }
        // The depth tests after a pipeline bind, whatever the frame's verdict: none of these pixels is
        // the frame's, and they sample nothing. Behind a cutout's discarded half cyan is drawn and under
        // its other half the red stays ("kept"); red under both is the cutout's depth left where it
        // discarded ("lost"), and cyan under both a cutout that left no depth at all.
        if (probed)
        {
            const auto is = [](const uint8_t* p, int r, int g, int b) {
                return std::abs(int(p[0]) - r) <= 8 && std::abs(int(p[1]) - g) <= 8 && std::abs(int(p[2]) - b) <= 8;
            };
            // A row's cutout: where its discarded half and its other half are read.
            struct Asked { const char* what; uint32_t behind, under, y; };
            const Asked asked[] = {
                { "left as they were", 20, 28, 2 },
                { "set again", 20, 28, 7 },
                // A second draw of the pipeline: each row's first cutout, then its second.
                { "a first draw", 18, 22, 12 },
                { "a second draw straight after it", 26, 30, 12 },
                { "a first draw", 18, 22, 17 },
                { "a second after the sets bound again", 26, 30, 17 },
                { "a first draw", 2, 6, 18 },
                { "a second after the culling set again", 10, 14, 18 },
                { "a first draw", 2, 6, 23 },
                { "a second after the tests set again", 10, 14, 23 },
            };
            t.bind.clear();
            for (const Asked& one : asked)
            {
                const uint8_t* behind = pixels + (one.y * kSize + one.behind) * 4;
                const uint8_t* under = pixels + (one.y * kSize + one.under) * 4;
                const bool cyanBehind = is(behind, 0, 255, 255), cyanUnder = is(under, 0, 255, 255);
                const bool redBehind = is(behind, 255, 0, 0), redUnder = is(under, 255, 0, 0);
                const bool kept = cyanBehind && redUnder;
                // A row's first cutout is drawn as the second row's is: said only where it is not kept.
                if (kept && !std::strcmp(one.what, "a first draw")) continue;
                char text[112];
                std::snprintf(text, sizeof text, "%s%s: %s (#%02X%02X%02X, #%02X%02X%02X)", t.bind.empty() ? "" : "; ",
                              one.what, kept ? "kept" : redBehind && redUnder ? "lost"
                              : cyanBehind && cyanUnder ? "no depth" : "unclear",
                              behind[0], behind[1], behind[2], under[0], under[1], under[2]);
                t.bind += text;
            }
        }
        else if (probe) t.bind = "not drawn (the driver made no pipeline for it)";
        if (!wrong.empty()) return t.Fail("the test frame is wrong: %s", wrong.c_str());
        return true;
    }

    // The frame drawn other ways (Variant): a line of the report each, "variant=<name> ok" or
    // "variant=<name> FAILED (<what came out wrong>)", after the frame's own verdict ("base=") and
    // before the result. A process that dies in one has the variant's name as its last stage.
    void DrawVariants(Test& t)
    {
        const std::string frame = t.failure;
        if (!frame.empty()) t.report.Line("base=fail:%s", frame.c_str());
        t.quiet = true;
        for (const Variant& way : kVariants)
        {
            t.report.Line("stage=variant-%s", way.name);
            t.failure.clear();
            const bool drawn = Draw(t, way);
            if (drawn && t.failure.empty())
            {
                t.report.Line("variant=%s ok", way.name);
                if (way.form && t.form.empty()) t.form = way.name;
                continue;
            }
            // The first thing it got wrong, cut short: "the green texture came out #000000".
            std::string what = t.failure.empty() ? "it did not draw" : t.failure;
            const size_t colon = what.find(": ");
            if (colon != std::string::npos && what.compare(0, 14, "the test frame") == 0) what.erase(0, colon + 2);
            what = what.substr(0, what.find(';'));
            what = what.substr(0, what.find(", not"));
            t.report.Line("variant=%s FAILED (%s)", way.name, what.c_str());
        }
        t.quiet = false;
        t.failure = frame;
    }

    // The swapchain the presenter makes (presenter.cpp, MakeSwapchain), on a window the caller gave: its
    // surface, its formats, a swapchain of the images the presenter asks for, and one image taken from it.
    // A driver that draws the test frame and cannot do this shows nothing in a run, and PanVK 26.3.1 is such
    // a driver on a Mali-G57, G52, G76 and G77: vkCreateSwapchainKHR failed (-1000072003) after the frame
    // came out right, so the app offered it as one that works.
    bool MakeSwapchain(Test& t, ANativeWindow* window)
    {
        if (!vkCreateAndroidSurfaceKHR) return t.Fail("the driver has no VK_KHR_android_surface: it cannot present to the screen");
        VkAndroidSurfaceCreateInfoKHR surfaceInfo{ VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR };
        surfaceInfo.window = window;
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        if (vkCreateAndroidSurfaceKHR(t.instance, &surfaceInfo, nullptr, &surface) != VK_SUCCESS)
            return t.Fail("the driver would not make a surface for the screen (vkCreateAndroidSurfaceKHR failed)");
        VkBool32 presents = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(t.physical, t.family, surface, &presents);
        if (!presents) return t.Fail("the driver cannot present to the screen from the renderer's queue");
        VkSurfaceCapabilitiesKHR caps{};
        if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(t.physical, surface, &caps) != VK_SUCCESS)
            return t.Fail("the driver would not say what the screen's surface takes");
        uint32_t formatCount = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(t.physical, surface, &formatCount, nullptr);
        std::vector<VkSurfaceFormatKHR> formats(formatCount);
        if (formatCount) vkGetPhysicalDeviceSurfaceFormatsKHR(t.physical, surface, &formatCount, formats.data());
        if (formats.empty()) return t.Fail("the driver offers the screen's surface no format");
        VkSurfaceFormatKHR chosen = formats[0];
        for (const VkSurfaceFormatKHR& f : formats)
            if (f.format == VK_FORMAT_B8G8R8A8_UNORM) { chosen = f; break; }

        VkSwapchainCreateInfoKHR info{ VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
        info.surface = surface;
        info.minImageCount = std::max(caps.minImageCount, 3u);
        if (caps.maxImageCount && info.minImageCount > caps.maxImageCount) info.minImageCount = caps.maxImageCount;
        info.imageFormat = chosen.format;
        info.imageColorSpace = chosen.colorSpace;
        info.imageExtent = caps.currentExtent;
        if (info.imageExtent.width == UINT32_MAX || !info.imageExtent.width || !info.imageExtent.height)
            info.imageExtent = { 256, 256 };
        info.imageArrayLayers = 1;
        info.imageUsage = (VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) & caps.supportedUsageFlags;
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.preTransform = caps.currentTransform;
        info.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                                  ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                                  : (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR)
                                        ? VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR
                                        : VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
        info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        info.clipped = VK_TRUE;
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        const VkResult made = vkCreateSwapchainKHR(t.device, &info, nullptr, &swapchain);
        if (made != VK_SUCCESS)
            return t.Fail("the driver would not make a swapchain for the screen (vkCreateSwapchainKHR failed (%d))", int(made));
        // One image taken from it, as the presenter's first frame does: the driver has the window's buffers by now.
        VkFenceCreateInfo fenceInfo{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        VkFence fence = VK_NULL_HANDLE;
        bool ok = true;
        if (vkCreateFence(t.device, &fenceInfo, nullptr, &fence) == VK_SUCCESS)
        {
            uint32_t index = 0;
            const VkResult taken = vkAcquireNextImageKHR(t.device, swapchain, 1'000'000'000ull, VK_NULL_HANDLE, fence, &index);
            if (taken != VK_SUCCESS && taken != VK_SUBOPTIMAL_KHR)
                ok = t.Fail("the driver would not give an image of its swapchain (vkAcquireNextImageKHR failed (%d))", int(taken));
            else
                vkWaitForFences(t.device, 1, &fence, VK_TRUE, 1'000'000'000ull);
            vkDestroyFence(t.device, fence, nullptr);
        }
        vkDestroySwapchainKHR(t.device, swapchain, nullptr);
        vkDestroySurfaceKHR(t.instance, surface, nullptr);
        return ok;
    }
}

std::string android::driver::SelfTest(const char* reportPath, ANativeWindow* window)
{
    Test t;
    t.report.file = reportPath && *reportPath ? std::fopen(reportPath, "w") : nullptr;
    t.report.Line("stage=open");
    std::string error;
    bool ok = vk::loader::Opened() || vk::loader::Open(error);
    if (!ok) t.Fail("no Vulkan driver could be opened: %s", error.c_str());
    t.report.Line("driver=%s", Description().c_str());
    // The chosen driver would not load and the system's was opened in its
    // place: the test is of the chosen one, and it has failed.
    if (ok && CustomDriverFailed()) ok = t.Fail("the driver would not load");
    if (ok)
    {
        t.report.Line("stage=instance");
        ok = MakeInstance(t);
    }
    if (ok)
    {
        t.report.Line("stage=device");
        ok = PickDevice(t);
    }
    if (ok)
    {
        const char* extensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
        void* device = nullptr;
        void* queue = nullptr;
        if (!vk::pipeline::DeviceHasExtension(t.physical, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
            ok = t.Fail("the driver has no swapchain: it cannot present to the screen");
        else if (!vk::pipeline::CreateDevice(t.physical, t.family, t.instanceVersion, extensions, 1, &device, &queue))
        {
            const char* lacks = vk::pipeline::Refusal();
            ok = *lacks ? t.Fail("this graphics chip or its driver lacks %s, which the renderer needs", lacks)
                        : t.Fail("the driver would not make a device (vkCreateDevice failed)");
        }
        else
        {
            t.device = static_cast<VkDevice>(device);
            t.queue = static_cast<VkQueue>(queue);
            t.report.Line("summary=%s", vk::pipeline::DeviceSummary().c_str());
            // What the renderer asks the device for before it starts, asked the same way of the same list
            // (vk::device_commands::Refusal, renderer.cpp): a device it would refuse is not one that passes.
            const std::string refusal = vk::device_commands::Refusal(
                DeviceLookup(t.device), vk::pipeline::CommandRoute(), vk::pipeline::LegacyMode());
            t.report.Line("commands=%s", refusal.empty() ? "ok" : refusal.c_str());
            if (!refusal.empty()) ok = t.Fail("%s", refusal.c_str());
        }
    }
    if (ok) ok = Draw(t, kBase);
    // A textured draw came out wrong: the same frame drawn other ways says which feature it was (Variant).
    // Only then, so that a test that passes is as long as it was.
    if (t.device && ((!ok && t.texturedWrong) || VariantsForced())) DrawVariants(t);
    // The frame came out wrong and one way the renderer can draw came out right: the driver runs the
    // game that way, and the launcher says so to the run (DriverSelfTest.Result.form, MW2_DRIVER_FORM).
    if (!ok && t.texturedWrong && !t.form.empty())
    {
        t.report.Line("form=%s", t.form.c_str());
        ok = true;
        t.failure.clear();
    }
    // The depth tests after a pipeline bind (Draw): "left as they were" and "set again", each "kept" or
    // "lost" with what was read behind the cutout's discarded half (cyan when kept) and under its
    // other half (red). Said, not judged: the renderer sets them again on every Mali (bind_state.h).
    if (!t.bind.empty()) t.report.Line("bind=%s", t.bind.c_str());
    // The frame came out right: and can the driver show it? A swapchain on the caller's window, as the presenter
    // makes it. Not tried where the caller has no window (its own launcher process gave one). The drawing's
    // verdict is written first and the swapchain's on its own line, so a reader can keep the one and judge the
    // other by whose driver it is: the phone's own is not failed for a window the test made (DriverSelfTest.settle).
    if (ok && t.failure.empty() && t.device && window)
    {
        t.report.Line("drawing=pass");
        t.report.Line("stage=swapchain");
        const auto began = std::chrono::steady_clock::now();
        ok = MakeSwapchain(t, window);
        const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
        // What the stage added to the test, for whoever reads the report.
        t.report.Line("swapchain_ms=%lld", ms);
        if (ok && t.failure.empty()) t.report.Line("swapchain=pass");
        else t.report.Line("swapchain=fail:%s", t.failure.empty() ? "unknown" : t.failure.c_str());
    }
    // The last line, and the only one the verdict is read from. Nothing is
    // destroyed: the process ends with the test (DriverTestService).
    if (ok && t.failure.empty()) t.report.Line("result=pass");
    else t.report.Line("result=fail:%s", t.failure.empty() ? "unknown" : t.failure.c_str());
    if (t.report.file) std::fclose(t.report.file);
    return t.failure;
}

#else

std::string android::driver::SelfTest(const char*, ANativeWindow*) { return "this build has no Vulkan"; }

#endif
#endif  // MW2_ANDROID
