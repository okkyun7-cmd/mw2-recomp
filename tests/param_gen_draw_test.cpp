// A pixel program's generated parameter, drawn (shader::Translate's
// `paramGen`; tests/param_gen_test.cpp has what the module and its record are
// made of). The translated module is put before a Vulkan driver, a triangle
// is drawn over a small float target and every pixel read back:
//
//   * x and y are the pixel's column and row, times the record's two floats
//     (bindings::kRecordParamGen), whole pixels at the title's size and the
//     title's pixel and how far into it under a scale or with the scene
//     drawn smaller;
//   * x is negative on a polygon's back face and nowhere else. Which face is
//     the back is the console's rule, said here in the console's terms and
//     not in Vulkan's: PA_SU_SC_MODE_CNTL bit 2 clear, the front is the face
//     whose corners run counter-clockwise on the surface (rows counted
//     downwards); set, clockwise (Xenia, registers.h: "0 - front is CCW, 1 -
//     front is CW"; "Sign bit of X - is front face [...] non-negative for
//     front face, negative for back face"). The winding is set as the
//     renderer sets it (FacesFor, renderer_pipelines.cpp: culling off, as a
//     two-sided draw has it), at the draw where the device has it so and
//     built into the pipeline (the renderer's legacy mode), and the triangle
//     is drawn both ways round
//     under a viewport of negative height, which is what a title's clip
//     space with y upwards becomes (ViewportOf, renderer_draw.cpp), and
//     under one of positive height: the face must follow the winding on the
//     surface in both;
//   * y is negative on a point, z on a line, and a rectangle list has no
//     back face whichever way it is wound;
//   * a column or a row of nought carries its sign too (the first column of
//     a back face is -0);
//   * the program built without the parameter reads its interpolator, and
//     one built with it and drawn by a record without the words (a stand-in
//     for a draw whose own pipeline is not built yet) finds nought, as every
//     program did before there was a parameter;
//
// in each form a device is given that this one can run (a record a subgroup
// or a pixel, the constants in the arena or a uniform block, the arena as
// words or as texels: a Mali's is a record a pixel, uniform, texels).
//
// It needs a Vulkan device the renderer would take (Mesa's lavapipe will
// do: VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json), and is skipped
// where there is none. The pixel shader is written here, not a title's: r2
// to the colour. The vertex stage is made here too, with the translator's
// own SPIR-V writer.
#include "bindings.h"
#include "pipeline.h"
#include "platform.h"
#include "shader_translator.h"
#include "spirv.h"
#include "gpu/registers.h"

#include <vulkan/vulkan.h>

#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace bindings = vk::bindings;

// pipeline.cpp sizes a phone's compile threads by its cores (platform.cpp):
// none to count here.
uint32_t platform::CoreCount(ThreadAffinityRole) { return 0; }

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

    constexpr int kSkipped = 77;
    constexpr uint32_t kWidth = 48, kHeight = 32;
    // Where the draw's record is in the arena, in dwords: at a vec4, as the
    // renderer's are.
    constexpr uint32_t kRecordAt = 64;
    constexpr uint32_t kArenaBytes = 1u << 16;
    constexpr VkFormat kColour = VK_FORMAT_R32G32B32A32_SFLOAT;
    constexpr uint32_t kSign = 0x80000000u;

    // alloc colours; exec_end 1, 1 (an ALU); max export0.xyzw, r2, r2.
    const uint32_t kProgram[6] = {
        0x00000000, 0x1001C400, 0x20000000,
        0xC80F8000, 0x00000000, 0xE2020200,
    };
    constexpr uint32_t kTemporary = 2;

    // The triangle, in clip space: it covers the target under either viewport.
    const float kCorners[3][2] = { { -1.0f, -1.0f }, { 3.0f, -1.0f }, { -1.0f, 3.0f } };

    // The vertex stage: the triangle's corners in order as vertices 0 to 2
    // and in the other order as 3 to 5, sixteen interpolators that are never
    // nought (what the parameter takes the place of), and where the draw's
    // record is, flat (bindings::kRecordLocation): the first instance.
    std::vector<uint32_t> VertexModule()
    {
        using namespace spirv;
        Module m;
        const Id voidType = m.Void(), boolType = m.Bool(), intType = m.Int(), uintType = m.Int(false);
        const Id floatType = m.Float(), float4 = m.Float4();
        std::vector<Id> interface;
        const auto variable = [&](StorageClass storage, Id type) {
            const Id id = m.Allocate();
            Module::Emit(m.Declarations(), Op::Variable, { m.Pointer(storage, type), id, uint32_t(storage) });
            interface.push_back(id);
            return id;
        };
        const auto decorate = [&](Id id, Decoration decoration, uint32_t value) {
            Module::Emit(m.Decorations(), Op::Decorate, { id, uint32_t(decoration), value });
        };
        const Id position = variable(StorageClass::Output, float4);
        decorate(position, Decoration::BuiltIn, uint32_t(BuiltIn::Position));
        const Id vertexIndex = variable(StorageClass::Input, intType);
        decorate(vertexIndex, Decoration::BuiltIn, uint32_t(BuiltIn::VertexIndex));
        const Id instanceIndex = variable(StorageClass::Input, intType);
        decorate(instanceIndex, Decoration::BuiltIn, uint32_t(BuiltIn::InstanceIndex));
        const Id record = variable(StorageClass::Output, uintType);
        decorate(record, Decoration::Location, bindings::kRecordLocation);
        Module::Emit(m.Decorations(), Op::Decorate, { record, uint32_t(Decoration::Flat) });
        Id interpolators[16];
        for (uint32_t i = 0; i < 16; i++)
        {
            interpolators[i] = variable(StorageClass::Output, float4);
            decorate(interpolators[i], Decoration::Location, i);
        }

        const Id functionType = m.Allocate(), function = m.Allocate();
        Module::Emit(m.Declarations(), Op::TypeFunction, { functionType, voidType });
        std::vector<uint32_t>& code = m.Code();
        const auto emit = [&](Op op, Id type, std::initializer_list<uint32_t> operands) {
            const Id id = m.Allocate();
            std::vector<uint32_t> all{ type, id };
            all.insert(all.end(), operands.begin(), operands.end());
            code.push_back(Head(op, uint32_t(all.size()) + 1));
            code.insert(code.end(), all.begin(), all.end());
            return id;
        };
        Module::Emit(code, Op::Function, { voidType, function, 0, functionType });
        Module::Emit(code, Op::Label, { m.Allocate() });
        const Id index = emit(Op::Load, intType, { vertexIndex });
        // 0, 1, 2 for the first three and 2, 1, 0 for the next.
        const Id corner = emit(Op::Select, intType,
                               { emit(Op::SGreaterThanEqual, boolType, { index, m.ConstantS(3) }),
                                 emit(Op::ISub, intType, { m.ConstantS(5), index }), index });
        const Id x = emit(Op::Select, floatType, { emit(Op::IEqual, boolType, { corner, m.ConstantS(1) }),
                                                   m.ConstantF(kCorners[1][0]), m.ConstantF(kCorners[0][0]) });
        const Id y = emit(Op::Select, floatType, { emit(Op::IEqual, boolType, { corner, m.ConstantS(2) }),
                                                   m.ConstantF(kCorners[2][1]), m.ConstantF(kCorners[0][1]) });
        Module::Emit(code, Op::Store,
                     { position, emit(Op::CompositeConstruct, float4, { x, y, m.ConstantF(0.5f), m.ConstantF(1.0f) }) });
        Module::Emit(code, Op::Store, { record, emit(Op::Bitcast, uintType, { emit(Op::Load, intType, { instanceIndex }) }) });
        const Id seven = m.ConstantF(7.0f);
        const Id sevens = emit(Op::CompositeConstruct, float4, { seven, seven, seven, seven });
        for (const Id interpolator : interpolators) Module::Emit(code, Op::Store, { interpolator, sevens });
        Module::Emit(code, Op::Return, {});
        Module::Emit(code, Op::FunctionEnd, {});
        constexpr uint32_t kExecutionModelVertex = 0;
        m.EntryPoint(kExecutionModelVertex, function, "main", interface);
        return m.Finish();
    }

    struct Form
    {
        const char* name;
        shader::PixelRecord record;
        shader::PixelConstants constants;
        shader::PixelArena arena;
    };

    // The device's objects, made once.
    struct Bench
    {
        VkDevice device = VK_NULL_HANDLE;
        VkPhysicalDevice physical = VK_NULL_HANDLE;
        VkQueue queue = VK_NULL_HANDLE;
        VkPhysicalDeviceMemoryProperties memory{};
        VkRenderPass pass = VK_NULL_HANDLE;
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        VkBuffer arena = VK_NULL_HANDLE, readBack = VK_NULL_HANDLE;
        VkBufferView floats = VK_NULL_HANDLE, words = VK_NULL_HANDLE;
        uint32_t* arenaWords = nullptr;
        const uint32_t* pixels = nullptr;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkCommandPool commands = VK_NULL_HANDLE;
        VkCommandBuffer command = VK_NULL_HANDLE;
        VkShaderModule vertex = VK_NULL_HANDLE;
        std::vector<VkDeviceMemory> allocations;
        std::vector<VkPipeline> pipelines;
        std::vector<VkShaderModule> modules;
        bool uniform = false, texels = false, dynamicFaces = false;
        PFN_vkCmdSetCullModeEXT setCullMode = nullptr;
        PFN_vkCmdSetFrontFaceEXT setFrontFace = nullptr;
        std::string failure;

        bool Ok(VkResult result, const char* what)
        {
            if (result == VK_SUCCESS) return true;
            if (failure.empty()) failure = std::string(what) + " failed (" + std::to_string(int(result)) + ")";
            return false;
        }

        VkDeviceMemory Allocate(const VkMemoryRequirements& needs, VkMemoryPropertyFlags wanted)
        {
            for (uint32_t type = 0; type < memory.memoryTypeCount; type++)
            {
                if (!(needs.memoryTypeBits >> type & 1) ||
                    (memory.memoryTypes[type].propertyFlags & wanted) != wanted)
                    continue;
                VkMemoryAllocateInfo info{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
                info.allocationSize = needs.size;
                info.memoryTypeIndex = type;
                VkDeviceMemory made = VK_NULL_HANDLE;
                if (!Ok(vkAllocateMemory(device, &info, nullptr, &made), "vkAllocateMemory")) return VK_NULL_HANDLE;
                allocations.push_back(made);
                return made;
            }
            if (failure.empty()) failure = "no memory of the kind asked for";
            return VK_NULL_HANDLE;
        }

        // A buffer the host reads and writes, mapped for good.
        bool HostBuffer(VkDeviceSize bytes, VkBufferUsageFlags usage, VkBuffer& buffer, void*& mapped)
        {
            VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
            info.size = bytes;
            info.usage = usage;
            if (!Ok(vkCreateBuffer(device, &info, nullptr, &buffer), "vkCreateBuffer")) return false;
            VkMemoryRequirements needs{};
            vkGetBufferMemoryRequirements(device, buffer, &needs);
            const VkDeviceMemory held = Allocate(needs, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            return held && Ok(vkBindBufferMemory(device, buffer, held, 0), "vkBindBufferMemory") &&
                   Ok(vkMapMemory(device, held, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory");
        }

        bool Make()
        {
            device = static_cast<VkDevice>(vk::pipeline::Device());
            physical = static_cast<VkPhysicalDevice>(vk::pipeline::PhysicalDevice());
            queue = static_cast<VkQueue>(vk::pipeline::Queue());
            vkGetPhysicalDeviceMemoryProperties(physical, &memory);
            uniform = vk::pipeline::UniformPixelConstants();
            texels = vk::pipeline::PixelTexels();

            // Culling and winding per draw, as the renderer sets them
            // (shader_build.cpp, kDynamicStates), where the device has them so.
            const auto command = [&](const char* extension, const char* core) {
                PFN_vkVoidFunction found = vkGetDeviceProcAddr(device, extension);
                return found ? found : vkGetDeviceProcAddr(device, core);
            };
            setCullMode = PFN_vkCmdSetCullModeEXT(command("vkCmdSetCullModeEXT", "vkCmdSetCullMode"));
            setFrontFace = PFN_vkCmdSetFrontFaceEXT(command("vkCmdSetFrontFaceEXT", "vkCmdSetFrontFace"));
            dynamicFaces = vk::pipeline::HasExtendedDynamicState() && setCullMode && setFrontFace;

            VkAttachmentDescription attachment{};
            attachment.format = kColour;
            attachment.samples = VK_SAMPLE_COUNT_1_BIT;
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            attachment.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            const VkAttachmentReference reference{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
            VkSubpassDescription subpass{};
            subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            subpass.colorAttachmentCount = 1;
            subpass.pColorAttachments = &reference;
            VkRenderPassCreateInfo passInfo{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
            passInfo.attachmentCount = 1;
            passInfo.pAttachments = &attachment;
            passInfo.subpassCount = 1;
            passInfo.pSubpasses = &subpass;
            if (!Ok(vkCreateRenderPass(device, &passInfo, nullptr, &pass), "vkCreateRenderPass")) return false;

            VkImageCreateInfo imageInfo{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
            imageInfo.imageType = VK_IMAGE_TYPE_2D;
            imageInfo.format = kColour;
            imageInfo.extent = { kWidth, kHeight, 1 };
            imageInfo.mipLevels = 1;
            imageInfo.arrayLayers = 1;
            imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
            imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
            imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            if (!Ok(vkCreateImage(device, &imageInfo, nullptr, &image), "vkCreateImage")) return false;
            VkMemoryRequirements needs{};
            vkGetImageMemoryRequirements(device, image, &needs);
            const VkDeviceMemory held = Allocate(needs, 0);
            if (!held || !Ok(vkBindImageMemory(device, image, held, 0), "vkBindImageMemory")) return false;
            VkImageViewCreateInfo viewInfo{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
            viewInfo.image = image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = kColour;
            viewInfo.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            if (!Ok(vkCreateImageView(device, &viewInfo, nullptr, &view), "vkCreateImageView")) return false;
            VkFramebufferCreateInfo framebufferInfo{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
            framebufferInfo.renderPass = pass;
            framebufferInfo.attachmentCount = 1;
            framebufferInfo.pAttachments = &view;
            framebufferInfo.width = kWidth;
            framebufferInfo.height = kHeight;
            framebufferInfo.layers = 1;
            if (!Ok(vkCreateFramebuffer(device, &framebufferInfo, nullptr, &framebuffer), "vkCreateFramebuffer"))
                return false;

            // The arena: every binding of set 2 is this one buffer (bindings.h).
            void* mapped = nullptr;
            if (!HostBuffer(kArenaBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                                             VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT, arena, mapped))
                return false;
            arenaWords = static_cast<uint32_t*>(mapped);
            std::memset(arenaWords, 0, kArenaBytes);
            if (!HostBuffer(VkDeviceSize(kWidth) * kHeight * 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT, readBack, mapped))
                return false;
            pixels = static_cast<const uint32_t*>(mapped);

            VkDescriptorPoolSize sizes[3] = { { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 },
                                              { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1 },
                                              { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 2 } };
            VkDescriptorPoolCreateInfo poolInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
            poolInfo.maxSets = 1;
            poolInfo.poolSizeCount = 3;
            poolInfo.pPoolSizes = sizes;
            if (!Ok(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool), "vkCreateDescriptorPool")) return false;
            const VkDescriptorSetLayout layout =
                static_cast<VkDescriptorSetLayout>(vk::pipeline::SetLayout(bindings::kArenaSet));
            VkDescriptorSetAllocateInfo setInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
            setInfo.descriptorPool = pool;
            setInfo.descriptorSetCount = 1;
            setInfo.pSetLayouts = &layout;
            if (!Ok(vkAllocateDescriptorSets(device, &setInfo, &set), "vkAllocateDescriptorSets")) return false;

            const VkDescriptorBufferInfo whole{ arena, 0, VK_WHOLE_SIZE };
            const VkDescriptorBufferInfo constants{ arena, 0, bindings::kFloatConstants * 16 };
            std::vector<VkWriteDescriptorSet> writes;
            const auto write = [&](uint32_t binding, VkDescriptorType type) -> VkWriteDescriptorSet& {
                VkWriteDescriptorSet w{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
                w.dstSet = set;
                w.dstBinding = binding;
                w.descriptorCount = 1;
                w.descriptorType = type;
                writes.push_back(w);
                return writes.back();
            };
            writes.reserve(5);
            write(bindings::kArenaBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER).pBufferInfo = &whole;
            write(bindings::kArenaFloats, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER).pBufferInfo = &whole;
            if (uniform) write(bindings::kPixelConstants, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC).pBufferInfo = &constants;
            if (texels)
            {
                VkBufferViewCreateInfo viewOf{ VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO };
                viewOf.buffer = arena;
                viewOf.range = VK_WHOLE_SIZE;
                viewOf.format = VK_FORMAT_R32G32B32A32_SFLOAT;
                if (!Ok(vkCreateBufferView(device, &viewOf, nullptr, &floats), "vkCreateBufferView")) return false;
                viewOf.format = VK_FORMAT_R32G32B32A32_UINT;
                if (!Ok(vkCreateBufferView(device, &viewOf, nullptr, &words), "vkCreateBufferView")) return false;
                write(bindings::kArenaTexels, VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER).pTexelBufferView = &floats;
                write(bindings::kArenaTexelWords, VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER).pTexelBufferView = &words;
            }
            vkUpdateDescriptorSets(device, uint32_t(writes.size()), writes.data(), 0, nullptr);

            VkCommandPoolCreateInfo commandsInfo{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
            commandsInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
            commandsInfo.queueFamilyIndex = vk::pipeline::QueueFamily();
            if (!Ok(vkCreateCommandPool(device, &commandsInfo, nullptr, &commands), "vkCreateCommandPool")) return false;
            VkCommandBufferAllocateInfo commandInfo{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
            commandInfo.commandPool = commands;
            commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            commandInfo.commandBufferCount = 1;
            if (!Ok(vkAllocateCommandBuffers(device, &commandInfo, &this->command), "vkAllocateCommandBuffers"))
                return false;

            return Module(VertexModule(), vertex);
        }

        bool Module(const std::vector<uint32_t>& spirv, VkShaderModule& module)
        {
            VkShaderModuleCreateInfo info{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
            info.codeSize = spirv.size() * 4;
            info.pCode = spirv.data();
            if (!Ok(vkCreateShaderModule(device, &info, nullptr, &module), "vkCreateShaderModule")) return false;
            modules.push_back(module);
            return true;
        }

        // The pipeline of a translated pixel module: the renderer's layout,
        // no culling, and the winding set per draw (`perDraw`, as the
        // renderer has it where the device does) or `front` built in (its
        // legacy mode).
        VkPipeline Pipeline(const std::vector<uint32_t>& pixel, VkFrontFace front, bool perDraw)
        {
            VkShaderModule module = VK_NULL_HANDLE;
            if (!Module(pixel, module)) return VK_NULL_HANDLE;
            VkPipelineShaderStageCreateInfo stages[2]{};
            stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
            stages[0].module = vertex;
            stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
            stages[1].module = module;
            stages[0].pName = stages[1].pName = "main";
            VkPipelineVertexInputStateCreateInfo input{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
            VkPipelineInputAssemblyStateCreateInfo assembly{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
            assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo viewport{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
            viewport.viewportCount = 1;
            viewport.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo raster{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
            raster.polygonMode = VK_POLYGON_MODE_FILL;
            raster.cullMode = VK_CULL_MODE_NONE;
            raster.frontFace = front;
            raster.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo multisample{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
            multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState attachment{};
            attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            VkPipelineColorBlendStateCreateInfo blend{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
            blend.attachmentCount = 1;
            blend.pAttachments = &attachment;
            const VkDynamicState states[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                                              VK_DYNAMIC_STATE_CULL_MODE_EXT, VK_DYNAMIC_STATE_FRONT_FACE_EXT };
            VkPipelineDynamicStateCreateInfo dynamic{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
            dynamic.dynamicStateCount = perDraw ? 4 : 2;
            dynamic.pDynamicStates = states;
            VkGraphicsPipelineCreateInfo info{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
            info.stageCount = 2;
            info.pStages = stages;
            info.pVertexInputState = &input;
            info.pInputAssemblyState = &assembly;
            info.pViewportState = &viewport;
            info.pRasterizationState = &raster;
            info.pMultisampleState = &multisample;
            info.pColorBlendState = &blend;
            info.pDynamicState = &dynamic;
            info.layout = static_cast<VkPipelineLayout>(vk::pipeline::Layout());
            info.renderPass = pass;
            VkPipeline made = VK_NULL_HANDLE;
            if (!Ok(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &made),
                    "vkCreateGraphicsPipelines"))
                return VK_NULL_HANDLE;
            pipelines.push_back(made);
            return made;
        }

        // One draw of the triangle, `firstVertex` saying which way round, and
        // the target read back into `pixels`. `perDraw`: the pipeline leaves
        // the winding to the draw.
        bool Draw(VkPipeline pipeline, const VkViewport& viewport, VkFrontFace front, uint32_t firstVertex,
                  bool perDraw)
        {
            if (!Ok(vkResetCommandBuffer(command, 0), "vkResetCommandBuffer")) return false;
            VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
            if (!Ok(vkBeginCommandBuffer(command, &begin), "vkBeginCommandBuffer")) return false;
            // What nothing has drawn is told from every value a draw can leave.
            VkClearValue clear{};
            for (float& channel : clear.color.float32) channel = -1.0f;
            VkRenderPassBeginInfo passInfo{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
            passInfo.renderPass = pass;
            passInfo.framebuffer = framebuffer;
            passInfo.renderArea = { { 0, 0 }, { kWidth, kHeight } };
            passInfo.clearValueCount = 1;
            passInfo.pClearValues = &clear;
            vkCmdBeginRenderPass(command, &passInfo, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            const uint32_t offset = 0;
            vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    static_cast<VkPipelineLayout>(vk::pipeline::Layout()), bindings::kArenaSet, 1,
                                    &set, uniform ? 1 : 0, &offset);
            vkCmdSetViewport(command, 0, 1, &viewport);
            const VkRect2D scissor{ { 0, 0 }, { kWidth, kHeight } };
            vkCmdSetScissor(command, 0, 1, &scissor);
            if (perDraw)
            {
                setCullMode(command, VK_CULL_MODE_NONE);
                setFrontFace(command, front);
            }
            vkCmdDraw(command, 3, 1, firstVertex, kRecordAt);
            vkCmdEndRenderPass(command);
            VkBufferImageCopy region{};
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.imageExtent = { kWidth, kHeight, 1 };
            vkCmdCopyImageToBuffer(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readBack, 1, &region);
            if (!Ok(vkEndCommandBuffer(command), "vkEndCommandBuffer")) return false;
            VkSubmitInfo submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &command;
            return Ok(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit") &&
                   Ok(vkQueueWaitIdle(queue), "vkQueueWaitIdle");
        }

        void Destroy()
        {
            if (!device) return;
            vkDeviceWaitIdle(device);
            for (const VkPipeline pipeline : pipelines) vkDestroyPipeline(device, pipeline, nullptr);
            for (const VkShaderModule module : modules) vkDestroyShaderModule(device, module, nullptr);
            if (commands) vkDestroyCommandPool(device, commands, nullptr);
            if (pool) vkDestroyDescriptorPool(device, pool, nullptr);
            if (floats) vkDestroyBufferView(device, floats, nullptr);
            if (words) vkDestroyBufferView(device, words, nullptr);
            if (arena) vkDestroyBuffer(device, arena, nullptr);
            if (readBack) vkDestroyBuffer(device, readBack, nullptr);
            if (framebuffer) vkDestroyFramebuffer(device, framebuffer, nullptr);
            if (view) vkDestroyImageView(device, view, nullptr);
            if (image) vkDestroyImage(device, image, nullptr);
            if (pass) vkDestroyRenderPass(device, pass, nullptr);
            for (const VkDeviceMemory held : allocations) vkFreeMemory(device, held, nullptr);
        }
    };

    // The draw's record (bindings.h): no constants, the generated parameter's
    // three words, and an alpha test that passes everything into a target
    // that is not the gamma form, unscaled.
    void WriteRecord(Bench& bench, bindings::ParamGenPixel pixel, uint32_t flags)
    {
        uint32_t* record = bench.arenaWords + kRecordAt;
        std::memset(record, 0, bindings::kRecordTextures * 4);
        record[bindings::kRecordParamGen] = std::bit_cast<uint32_t>(pixel.x);
        record[bindings::kRecordParamGen + 1] = std::bit_cast<uint32_t>(pixel.y);
        record[bindings::kRecordParamGen + 2] = flags;
        record[bindings::kRecordPixel] = 7;                                    // always
        record[bindings::kRecordPixel + 2] = std::bit_cast<uint32_t>(1.0f);    // the colour's scale
    }

    // Whether the triangle's corners, in the order drawn, run clockwise on
    // the surface, rows counted downwards: the sign of twice its area there.
    bool Clockwise(const VkViewport& viewport, uint32_t firstVertex)
    {
        double twice = 0.0;
        for (uint32_t i = 0; i < 3; i++)
        {
            const auto at = [&](uint32_t vertex) {
                const float* corner = kCorners[firstVertex ? 2 - vertex : vertex];
                struct { double x, y; } place{ double(viewport.x) + (double(corner[0]) + 1.0) * 0.5 * double(viewport.width),
                                               double(viewport.y) + (double(corner[1]) + 1.0) * 0.5 * double(viewport.height) };
                return place;
            };
            const auto a = at(i), b = at((i + 1) % 3);
            twice += a.x * b.y - b.x * a.y;
        }
        return twice > 0.0;
    }

    const char* PrimitiveName(uint32_t primitive)
    {
        const char* name = gpu::PrimitiveName(primitive);
        return name ? name : "primitive";
    }
}

int main()
{
    // The layout with every binding a form reads: the pixel constants'
    // uniform block and the arena's texel views (pipeline.cpp), whatever
    // this device would be given by itself.
    setenv("MW2_PIXEL_UNIFORMS", "1", 1);
    setenv("MW2_PIXEL_TEXELS", "1", 1);
    if (!vk::pipeline::Initialise())
    {
        std::printf("generated parameter, drawn: skipped, no Vulkan device the renderer takes\n");
        return kSkipped;
    }
    Bench bench;
    int result = 0;
    {
        VkFormatProperties format{};
        vkGetPhysicalDeviceFormatProperties(static_cast<VkPhysicalDevice>(vk::pipeline::PhysicalDevice()), kColour,
                                            &format);
        if (!(format.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT))
        {
            std::printf("generated parameter, drawn: skipped, %s draws into no float target\n",
                        vk::pipeline::DeviceName());
            vk::pipeline::Shutdown();
            return kSkipped;
        }
    }
    if (!bench.Make())
    {
        std::printf("FAILED: the bench could not be made on %s: %s\n", vk::pipeline::DeviceName(), bench.failure.c_str());
        bench.Destroy();
        vk::pipeline::Shutdown();
        return 1;
    }

    const bool subgroups = vk::pipeline::SubgroupPixelRecords();
    const Form forms[] = {
        { "a record a subgroup, constants in the arena", shader::PixelRecord::Subgroup, shader::PixelConstants::Arena,
          shader::PixelArena::Storage },
        { "a record a subgroup, constants uniform", shader::PixelRecord::Subgroup, shader::PixelConstants::Uniform,
          shader::PixelArena::Storage },
        { "a record a pixel, constants uniform", shader::PixelRecord::Pixel, shader::PixelConstants::Uniform,
          shader::PixelArena::Storage },
        { "a record a subgroup, the arena as texels (Turnip's)", shader::PixelRecord::Subgroup,
          shader::PixelConstants::Uniform, shader::PixelArena::Texels },
        { "a record a pixel, the arena as texels (a Mali's)", shader::PixelRecord::Pixel, shader::PixelConstants::Uniform,
          shader::PixelArena::Texels },
    };
    // The surface's two viewports: a title's clip space with y upwards
    // (ViewportOf: y = offset - scale, height = 2 * scale, the scale
    // negative) and one with y downwards.
    const VkViewport upwards{ 0.0f, float(kHeight), float(kWidth), -float(kHeight), 0.0f, 1.0f };
    const VkViewport downwards{ 0.0f, 0.0f, float(kWidth), float(kHeight), 0.0f, 1.0f };
    constexpr uint32_t kTriangleList = 0x04, kRectangleList = 0x08, kLineList = 0x02, kPointList = 0x01;
    constexpr bindings::ParamGenPixel kWhole{ 1.0f, 1.0f };
    uint32_t formsDrawn = 0, draws = 0;

    for (const Form& form : forms)
    {
        const std::string name = form.name;
        if ((form.record == shader::PixelRecord::Subgroup && !subgroups) ||
            (form.constants == shader::PixelConstants::Uniform && !bench.uniform) ||
            (form.arena == shader::PixelArena::Texels && !bench.texels))
        {
            std::printf("not drawn on this device: %s\n", form.name);
            continue;
        }
        const auto translate = [&](uint32_t paramGen) {
            return shader::Translate(shader::Type::Pixel, kProgram, std::size(kProgram), false, form.record,
                                     form.constants, shader::VertexOrder::Guest, shader::VertexArena::Storage,
                                     form.arena, 0, false, false, false, vk::pipeline::ImageCount(), false, paramGen);
        };
        const shader::Translation with = translate(kTemporary), without = translate(shader::kNoParamGen);
        Check(with.ok && without.ok, name + ": the program translates with and without");
        if (!with.ok || !without.ok) continue;
        // The winding built into the pipeline, one for each (the renderer's
        // legacy mode), and set per draw where the device has it so; that
        // pipeline's own winding is then the one no draw here leaves it at.
        const VkPipeline builtIn[2] = { bench.Pipeline(with.spirv, VK_FRONT_FACE_COUNTER_CLOCKWISE, false),
                                        bench.Pipeline(with.spirv, VK_FRONT_FACE_CLOCKWISE, false) };
        const VkPipeline perDraw =
            bench.dynamicFaces ? bench.Pipeline(with.spirv, VK_FRONT_FACE_COUNTER_CLOCKWISE, true) : VK_NULL_HANDLE;
        const VkPipeline plain = bench.Pipeline(without.spirv, VK_FRONT_FACE_COUNTER_CLOCKWISE, false);
        const bool made = builtIn[0] && builtIn[1] && plain && (perDraw || !bench.dynamicFaces);
        Check(made, name + ": the driver takes the modules: " + bench.failure);
        if (!made) continue;
        formsDrawn++;

        // One draw, and every pixel against what the console's rule gives.
        // `set`: the winding is set at the draw, not built into the pipeline.
        const auto draw = [&](const VkViewport& viewport, uint32_t modeCntl, uint32_t firstVertex, uint32_t primitive,
                              bindings::ParamGenPixel pixel, bool set, const char* what) {
            const bool frontIsClockwise = gpu::ModeCntl{ modeCntl }.FrontIsClockwise();
            // FacesFor's (renderer_pipelines.cpp).
            const VkFrontFace front = frontIsClockwise ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
            const uint32_t flags = bindings::ParamGenFlags(primitive);
            WriteRecord(bench, pixel, flags);
            draws++;
            if (!bench.Draw(set ? perDraw : builtIn[front == VK_FRONT_FACE_CLOCKWISE], viewport, front, firstVertex, set))
            {
                Check(false, name + ": the draw was made: " + bench.failure);
                return;
            }
            const bool back = (flags & bindings::kParamGenPolygonal) &&
                              Clockwise(viewport, firstVertex) != frontIsClockwise;
            uint32_t wrong = 0;
            std::string first;
            for (uint32_t row = 0; row < kHeight; row++)
                for (uint32_t column = 0; column < kWidth; column++)
                {
                    const uint32_t* got = bench.pixels + (size_t(row) * kWidth + column) * 4;
                    const uint32_t expected[4] = {
                        std::bit_cast<uint32_t>(float(column) * pixel.x) | (back ? kSign : 0),
                        std::bit_cast<uint32_t>(float(row) * pixel.y) | (flags & bindings::kParamGenPoint ? kSign : 0),
                        flags & bindings::kParamGenLine ? kSign : 0,
                        0,
                    };
                    if (!std::memcmp(got, expected, sizeof expected)) continue;
                    if (!wrong++)
                    {
                        char text[256];
                        std::snprintf(text, sizeof text,
                                      "column %u row %u is %08X %08X %08X %08X (%g, %g), not %08X %08X %08X %08X",
                                      column, row, got[0], got[1], got[2], got[3],
                                      double(std::bit_cast<float>(got[0])), double(std::bit_cast<float>(got[1])),
                                      expected[0], expected[1], expected[2], expected[3]);
                        first = text;
                    }
                }
            char told[288];
            std::snprintf(told, sizeof told, ": %s, %s wound %s under a viewport of %s height, the front %s (%s): %u of"
                                             " %u pixels wrong, the first: ",
                          what, PrimitiveName(primitive), firstVertex ? "the other way" : "one way",
                          viewport.height < 0 ? "negative" : "positive",
                          frontIsClockwise ? "clockwise" : "counter-clockwise",
                          set ? "set at the draw" : "built into the pipeline", wrong, kWidth * kHeight);
            Check(!wrong, name + told + first);
        };

        // The face: both viewports, both of the register's windings, both
        // ways round, with the winding set at the draw and built in.
        const bool sets = perDraw != VK_NULL_HANDLE;
        for (const bool set : { true, false })
        {
            if (set && !sets) continue;
            for (const VkViewport* viewport : { &upwards, &downwards })
                for (uint32_t modeCntl : { 0x0u, 0x4u })
                    for (uint32_t firstVertex : { 0u, 3u })
                    {
                        draw(*viewport, modeCntl, firstVertex, kTriangleList, kWhole, set, "the face's sign");
                        // No face but a polygon's: a rectangle list is never a back.
                        draw(*viewport, modeCntl, firstVertex, kRectangleList, kWhole, set, "no face");
                    }
        }
        // Nor a line or a point, which say what they are in z and in y.
        draw(upwards, 0x0, 0, kLineList, kWhole, sets, "a line's sign in z");
        draw(upwards, 0x0, 3, kLineList, kWhole, sets, "a line's sign in z");
        draw(upwards, 0x4, 0, kPointList, kWhole, sets, "a point's sign in y");
        draw(upwards, 0x4, 3, kPointList, kWhole, sets, "a point's sign in y");
        // The place: under a scale of two and of three, for the scene drawn
        // smaller (768 by 450 of 1024 by 600) and both together, and
        // narrower only and lower only, which tell the columns' factor from
        // the rows'; on a front and on a back face.
        for (const bindings::ParamGenPixel pixel : { bindings::ParamGenPixelFor(2, 1024, 600, 0, 0),
                                                     bindings::ParamGenPixelFor(3, 1024, 600, 0, 0),
                                                     bindings::ParamGenPixelFor(1, 1024, 600, 768, 450),
                                                     bindings::ParamGenPixelFor(2, 1024, 600, 768, 450),
                                                     bindings::ParamGenPixelFor(1, 1024, 600, 512, 600),
                                                     bindings::ParamGenPixelFor(1, 1024, 600, 1024, 400) })
            for (uint32_t firstVertex : { 0u, 3u })
                draw(upwards, 0x4, firstVertex, kTriangleList, pixel, sets, "the place in the title's pixels");

        // A record without the words (a stand-in's draw): nought, and no sign.
        {
            WriteRecord(bench, { 0.0f, 0.0f }, 0);
            draws++;
            bool nought = bench.Draw(builtIn[0], upwards, VK_FRONT_FACE_COUNTER_CLOCKWISE, 0, false);
            for (uint32_t word = 0; nought && word < kWidth * kHeight * 4; word++) nought = bench.pixels[word] == 0;
            Check(nought, name + ": a record without the parameter's words gives nought, as before there was one");
        }
        // And the program built without it reads its interpolator.
        {
            WriteRecord(bench, kWhole, bindings::kParamGenPolygonal);
            draws++;
            bool sevens = bench.Draw(plain, upwards, VK_FRONT_FACE_COUNTER_CLOCKWISE, 0, false);
            for (uint32_t word = 0; sevens && word < kWidth * kHeight * 4; word++)
                sevens = bench.pixels[word] == std::bit_cast<uint32_t>(7.0f);
            Check(sevens, name + ": the program without the parameter reads its interpolator");
        }
    }
    Check(formsDrawn != 0, "a form was drawn");

    if (g_failures) std::printf("%d failures of %d checks on %s\n", g_failures, g_checks, vk::pipeline::DeviceName());
    else
        std::printf("generated parameter, drawn: all %d checks passed on %s (%u forms, %u draws, winding built into"
                    " the pipeline%s)\n",
                    g_checks, vk::pipeline::DeviceName(), formsDrawn, draws,
                    bench.dynamicFaces ? " and set per draw" : " only: the device has it no other way");
    result = g_failures ? 1 : 0;
    bench.Destroy();
    vk::pipeline::Shutdown();
    return result;
}
