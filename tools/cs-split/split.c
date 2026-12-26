/* SPDX-License-Identifier: MIT
 * split DRIVER.so SPIRV_DIR CASE [N]: record and submit one command buffer on the PC model of the PS5
 * driver. The exit code says whether the submission was accepted (0) or the device was lost (3). */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

static PFN_vkGetInstanceProcAddr gipa;
static VkInstance inst;
static VkDevice dev;
static VkPhysicalDevice phys;
static const char *dir;
#define I(n) ((PFN_##n)gipa(inst, #n))
#define OK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { fprintf(stderr, "%d: %s = %d\n", __LINE__, #x, r_); exit(1); } } while (0)

static VkShaderModule load(const char *file)
{
   char path[4096];
   snprintf(path, sizeof(path), "%s/%s.spv", dir, file);
   FILE *f = fopen(path, "rb");
   if (!f) { perror(path); exit(1); }
   static uint32_t code[65536];
   size_t n = fread(code, 1, sizeof(code), f);
   fclose(f);
   VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n, .pCode = code};
   VkShaderModule m;
   OK(I(vkCreateShaderModule)(dev, &ci, NULL, &m));
   return m;
}

static VkDeviceMemory memory(VkMemoryRequirements r)
{
   VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = r.size, .memoryTypeIndex = ffs(r.memoryTypeBits) - 1};
   VkDeviceMemory m;
   OK(I(vkAllocateMemory)(dev, &ai, NULL, &m));
   return m;
}

static VkBuffer buffer(VkDeviceSize size)
{
   VkBufferCreateInfo ci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
      .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
               VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
               VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT | VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT |
               VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_COUNTER_BUFFER_BIT_EXT};
   VkBuffer b;
   OK(I(vkCreateBuffer)(dev, &ci, NULL, &b));
   VkMemoryRequirements r;
   I(vkGetBufferMemoryRequirements)(dev, b, &r);
   OK(I(vkBindBufferMemory)(dev, b, memory(r), 0));
   return b;
}

static VkPipelineLayout layout;
static VkFormat fmt = VK_FORMAT_R8G8B8A8_UNORM;
static VkPipeline graphics(VkShaderModule v, VkShaderModule f, int variant)
{
   VkPipelineShaderStageCreateInfo st[] = {
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = v, .pName = "main"},
      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = f, .pName = "main"}};
   VkVertexInputBindingDescription vb = {0, variant ? 32 : 16, VK_VERTEX_INPUT_RATE_VERTEX};
   VkVertexInputAttributeDescription va = {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0};
   VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, .vertexBindingDescriptionCount = 1,
      .pVertexBindingDescriptions = &vb, .vertexAttributeDescriptionCount = 1, .pVertexAttributeDescriptions = &va};
   VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = variant ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, .primitiveRestartEnable = variant};
   VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1};
   VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1,
      .cullMode = variant ? VK_CULL_MODE_BACK_BIT : 0, .depthBiasEnable = variant, .depthBiasConstantFactor = 2};
   VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1};
   VkPipelineDepthStencilStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .depthTestEnable = 1,
      .depthWriteEnable = !variant, .depthCompareOp = variant ? VK_COMPARE_OP_GREATER : VK_COMPARE_OP_LESS};
   VkPipelineColorBlendAttachmentState at = {.blendEnable = variant, .srcColorBlendFactor = VK_BLEND_FACTOR_CONSTANT_COLOR,
      .dstColorBlendFactor = VK_BLEND_FACTOR_ONE, .colorWriteMask = variant ? 7 : 15};
   VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &at};
   VkDynamicState dy[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS, VK_DYNAMIC_STATE_FRONT_FACE};
   VkPipelineDynamicStateCreateInfo dyn = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 4, .pDynamicStates = dy};
   VkPipelineRenderingCreateInfo ri = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt,
      .depthAttachmentFormat = VK_FORMAT_D32_SFLOAT};
   VkGraphicsPipelineCreateInfo ci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri, .stageCount = 2, .pStages = st, .pVertexInputState = &vi,
      .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pDepthStencilState = &ds,
      .pColorBlendState = &cb, .pDynamicState = &dyn, .layout = layout};
   VkPipeline p;
   OK(I(vkCreateGraphicsPipelines)(dev, VK_NULL_HANDLE, 1, &ci, NULL, &p));
   return p;
}

static VkImageView view(VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, VkImage *image)
{
   VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = format, .extent = {1024, 1024, 1}, /* up to 512 x 512 are not compressed */
      .mipLevels = 1, .arrayLayers = 1, .samples = 1, .usage = usage};
   OK(I(vkCreateImage)(dev, &ci, NULL, image));
   VkMemoryRequirements r;
   I(vkGetImageMemoryRequirements)(dev, *image, &r);
   OK(I(vkBindImageMemory)(dev, *image, memory(r), 0));
   VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = *image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format,
      .subresourceRange = {aspect, 0, 1, 0, 1}};
   VkImageView v;
   OK(I(vkCreateImageView)(dev, &vi, NULL, &v));
   return v;
}

static VkCommandBuffer cb;
static VkQueryPool stamps;
static uint32_t stamp;
static void time_stamp(void) { I(vkCmdWriteTimestamp2)(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, stamps, stamp++); }

static void push(float x)
{
   const float v[8] = {x, 1, 2, 3, x * 2, 5, 6, 7};
   I(vkCmdPushConstants)(cb, layout, VK_SHADER_STAGE_ALL, 0, 32, v);
}

static void barrier(VkImage image, VkImageLayout from, VkImageLayout to)
{
   VkImageMemoryBarrier2 b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, .oldLayout = from, .newLayout = to, .image = image,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   VkDependencyInfo d = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &b};
   I(vkCmdPipelineBarrier2)(cb, &d);
}

int main(int argc, char **argv)
{
   if (argc < 4) return 2;
   void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
   if (!lib) { fprintf(stderr, "%s\n", dlerror()); return 1; }
   dir = argv[2];
   const char *which = argv[3];
   const uint32_t n = argc > 4 ? atoi(argv[4]) : 0;
   gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vk_icdGetInstanceProcAddr");
   VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3};
   VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
   OK(((PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance"))(&ici, NULL, &inst));
   uint32_t one = 1;
   OK(I(vkEnumeratePhysicalDevices)(inst, &one, &phys));
   const char *names[] = {"VK_EXT_transform_feedback", "VK_EXT_conditional_rendering"};
   VkPhysicalDeviceTransformFeedbackFeaturesEXT fx = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT, .transformFeedback = 1};
   VkPhysicalDeviceConditionalRenderingFeaturesEXT fc = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONDITIONAL_RENDERING_FEATURES_EXT, .pNext = &fx, .conditionalRendering = 1};
   VkPhysicalDeviceVulkan13Features f13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .pNext = &fc, .dynamicRendering = 1, .synchronization2 = 1};
   VkPhysicalDeviceFeatures2 feat = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f13, .features = {.occlusionQueryPrecise = 1, .sparseBinding = 1, .sparseResidencyBuffer = 1}};
   float prio = 1;
   VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &prio};
   VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &feat, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi,
      .enabledExtensionCount = 2, .ppEnabledExtensionNames = names};
   OK(I(vkCreateDevice)(phys, &dci, NULL, &dev));
   VkQueue queue;
   I(vkGetDeviceQueue)(dev, 0, 0, &queue);
   VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool pool;
   OK(I(vkCreateCommandPool)(dev, &pi, NULL, &pool));
   VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .commandBufferCount = 1};
   OK(I(vkAllocateCommandBuffers)(dev, &ca, &cb));
   const int joined = !strcmp(which, "joined"), heap = joined || !strcmp(which, "heap");
   if (!strcmp(which, "sparse")) {
      /* Fills of a new buffer, fills after a submission, a change, a take, and one of nothing. */
      VkBufferCreateInfo bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT | VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT,
         .size = 4 << 20, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
      VkBuffer sb;
      OK(I(vkCreateBuffer)(dev, &bci, NULL, &sb));
      VkMemoryRequirements r;
      I(vkGetBufferMemoryRequirements)(dev, sb, &r);
      VkDeviceMemory m = memory(r);
      r.size = 2 << 20;
      VkDeviceMemory zeros = memory(r);
      /* binds: 0 none, 1 memory, 2 the block of zeros. */
      const struct { uint32_t at, n; int binds; int submit; } step[] = {{0, 4, 1, 0}, {4, 4, 1, 1}, {6, 4, 1, 1}, {2, 2, 0, 1}, {2, 2, 0, 0}, {2, 1, 1, 0},
         {4, 2, 2, 0}, {4, 2, 1, 0}};
      for (int i = 0; i < 8; i++) {
         VkSemaphoreCreateInfo sci = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
         VkSemaphore s;
         OK(I(vkCreateSemaphore)(dev, &sci, NULL, &s));
         if (step[i].submit) {
            VkCommandBufferBeginInfo b = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            VkCommandBuffer c2;
            OK(I(vkAllocateCommandBuffers)(dev, &ca, &c2));
            OK(I(vkBeginCommandBuffer)(c2, &b));
            OK(I(vkEndCommandBuffer)(c2));
            VkSubmitInfo su = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &c2, .signalSemaphoreCount = 1, .pSignalSemaphores = &s};
            OK(I(vkQueueSubmit)(queue, 1, &su, VK_NULL_HANDLE));
         }
         const uint64_t tile = 65536;
         VkSparseMemoryBind b = {step[i].at * tile, step[i].n * tile, step[i].binds == 2 ? zeros : step[i].binds ? m : VK_NULL_HANDLE, step[i].at * tile};
         VkSparseBufferMemoryBindInfo bb = {sb, 1, &b};
         VkBindSparseInfo bs = {VK_STRUCTURE_TYPE_BIND_SPARSE_INFO, .waitSemaphoreCount = step[i].submit, .pWaitSemaphores = &s, .bufferBindCount = 1, .pBufferBinds = &bb};
         OK(I(vkQueueBindSparse)(queue, 1, &bs, VK_NULL_HANDLE));
         OK(I(vkQueueWaitIdle)(queue));
      }
      return 0;
   }
   VkQueryPoolCreateInfo qp = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = heap ? n : 256};
   OK(I(vkCreateQueryPool)(dev, &qp, NULL, &stamps));
   VkQueryPool occl;
   VkQueryPoolCreateInfo oq = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_OCCLUSION, .queryCount = 8};
   OK(I(vkCreateQueryPool)(dev, &oq, NULL, &occl));
   /* A compressed target of 16 bits keeps its clear color in registers. */
   const int clear = !strcmp(which, "clear"), second = !strcmp(which, "second");
   if (clear)
      fmt = VK_FORMAT_R8G8_UNORM;
   VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};

   if (heap) {
      /* A submission of nothing, which the log counts as such. */
      VkFenceCreateInfo nfi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
      VkFence nothing;
      OK(I(vkCreateFence)(dev, &nfi, NULL, &nothing));
      OK(I(vkQueueSubmit)(queue, 0, NULL, nothing));
      OK(I(vkBeginCommandBuffer)(cb, &bi));
      I(vkCmdResetQueryPool)(cb, stamps, 0, n);
      /* joined: in three secondaries, each too short for a split of its own if n is not large. */
      const uint32_t parts = joined ? 3 : 1;
      for (uint32_t p = 0; p < parts; p++) {
         VkCommandBuffer to = cb;
         if (joined) {
            ca.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
            OK(I(vkAllocateCommandBuffers)(dev, &ca, &to));
            VkCommandBufferInheritanceInfo inh = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};
            VkCommandBufferBeginInfo sbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .pInheritanceInfo = &inh};
            OK(I(vkBeginCommandBuffer)(to, &sbi));
         }
         for (uint32_t i = n / parts * p; i < (p + 1 < parts ? n / parts * (p + 1) : n); i++)
            I(vkCmdWriteTimestamp2)(to, VK_PIPELINE_STAGE_2_NONE, stamps, i);
         if (joined) {
            OK(I(vkEndCommandBuffer)(to));
            I(vkCmdExecuteCommands)(cb, 1, &to);
         }
      }
      goto submit;
   }

   VkDescriptorSetLayoutBinding bind[2] = {{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_ALL}, {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL}};
   VkDescriptorSetLayoutCreateInfo sci = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = bind};
   VkDescriptorSetLayout sl;
   OK(I(vkCreateDescriptorSetLayout)(dev, &sci, NULL, &sl));
   VkPushConstantRange range = {VK_SHADER_STAGE_ALL, 0, 32};
   VkPipelineLayoutCreateInfo lci = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &sl, .pushConstantRangeCount = 1, .pPushConstantRanges = &range};
   OK(I(vkCreatePipelineLayout)(dev, &lci, NULL, &layout));
   VkBuffer ub = buffer(4096), vb = buffer(65536), ib = buffer(65536), args = buffer(4096), xb = buffer(65536), pred = buffer(4096);
   VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2}};
   VkDescriptorPoolCreateInfo dpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 2, .poolSizeCount = 2, .pPoolSizes = ps};
   VkDescriptorPool dp;
   OK(I(vkCreateDescriptorPool)(dev, &dpi, NULL, &dp));
   VkDescriptorSetLayout sls[2] = {sl, sl};
   VkDescriptorSet sets[2];
   VkDescriptorSetAllocateInfo dai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp, .descriptorSetCount = 2, .pSetLayouts = sls};
   OK(I(vkAllocateDescriptorSets)(dev, &dai, sets));
   for (int s = 0; s < 2; s++) {
      VkDescriptorBufferInfo b0 = {ub, 256 * s, 256}, b1 = {xb, 1024 * s, 1024};
      VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, sets[s], 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, NULL, &b0},
                                   {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, sets[s], 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &b1}};
      I(vkUpdateDescriptorSets)(dev, 2, w, 0, NULL);
   }
   VkShaderModule v = load("vert"), vx = load("vertx"), fa = load("fraga"), fb = load("fragb"), cm = load("comp");
   VkPipeline a = graphics(v, fa, 0), b = graphics(v, fb, 1), x = graphics(vx, fa, 0), c;
   VkComputePipelineCreateInfo cpi = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout,
      .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = cm, .pName = "main"}};
   OK(I(vkCreateComputePipelines)(dev, VK_NULL_HANDLE, 1, &cpi, NULL, &c));
   VkImage color, depth;
   VkImageView cv = view(fmt, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, &color);
   VkImageView dv = view(VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, &depth);

   const int cond = clear || !strcmp(which, "cond"), xfb = !strcmp(which, "xfb"), query = !strcmp(which, "query");
   VkCommandBuffer sec;
   if (second) {
      /* Nothing but a time stamp, where a split may be. */
      VkCommandBuffer first = cb;
      ca.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
      OK(I(vkAllocateCommandBuffers)(dev, &ca, &sec));
      VkCommandBufferInheritanceInfo inh = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};
      VkCommandBufferBeginInfo sbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .pInheritanceInfo = &inh};
      cb = sec;
      OK(I(vkBeginCommandBuffer)(cb, &sbi));
      stamp = 200;
      time_stamp();
      OK(I(vkEndCommandBuffer)(cb));
      stamp = 0;
      cb = first;
   }
   OK(I(vkBeginCommandBuffer)(cb, &bi));
   I(vkCmdResetQueryPool)(cb, stamps, 0, 256);
   I(vkCmdResetQueryPool)(cb, occl, 0, 8);
   VkRenderingAttachmentInfo ra = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = cv, .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .clearValue.color.float32 = {0.3f, 0.6f, 0.1f, 0.9f}};
   VkRenderingAttachmentInfo rd = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = dv, .imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .clearValue.depthStencil = {0.5f, 0}};
   VkRenderingInfo ri = {VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {{0, 0}, {512, 512}}, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ra, .pDepthAttachment = &rd};
   VkConditionalRenderingBeginInfoEXT ci = {VK_STRUCTURE_TYPE_CONDITIONAL_RENDERING_BEGIN_INFO_EXT, .buffer = pred, .offset = 64, .flags = VK_CONDITIONAL_RENDERING_INVERTED_BIT_EXT};
   VkDeviceSize zero = 0, vo = 128;
   VkViewport vp = {0, 0, 300, 200, 0, 1};
   VkRect2D sc = {{8, 16}, {250, 150}};
   const float blend[4] = {0.1f, 0.2f, 0.3f, 0.4f};
   barrier(color, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

   if (second) {
      for (int pass = 0; pass < 2; pass++) {
         if (pass)
            I(vkCmdExecuteCommands)(cb, 1, &sec);
         I(vkCmdBeginRendering)(cb, &ri);
         I(vkCmdSetViewport)(cb, 0, 1, &vp);
         I(vkCmdSetScissor)(cb, 0, 1, &sc);
         I(vkCmdSetBlendConstants)(cb, blend);
         I(vkCmdSetFrontFace)(cb, VK_FRONT_FACE_CLOCKWISE);
         I(vkCmdBindDescriptorSets)(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &sets[0], 0, NULL);
         I(vkCmdBindVertexBuffers)(cb, 0, 1, &vb, &vo);
         I(vkCmdBindPipeline)(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, a);
         push(1);
         I(vkCmdDraw)(cb, 3, 1, 0, 0);
         I(vkCmdEndRendering)(cb);
      }
      goto submit;
   }

   for (int pass = 0; pass < 2; pass++) {
      I(vkCmdBeginRendering)(cb, &ri);
      I(vkCmdSetViewport)(cb, 0, 1, &vp);
      I(vkCmdSetScissor)(cb, 0, 1, &sc);
      I(vkCmdSetBlendConstants)(cb, blend);
      I(vkCmdSetFrontFace)(cb, VK_FRONT_FACE_CLOCKWISE);
      I(vkCmdBindDescriptorSets)(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &sets[pass], 0, NULL);
      I(vkCmdBindVertexBuffers)(cb, 0, 1, &vb, &vo);
      I(vkCmdBindIndexBuffer)(cb, ib, 32, pass ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
      if (xfb && !pass) {
         I(vkCmdBindPipeline)(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, x);
         push(9);
         VkDeviceSize xs = 4096;
         I(vkCmdBindTransformFeedbackBuffersEXT)(cb, 0, 1, &xb, &zero, &xs);
         I(vkCmdBeginTransformFeedbackEXT)(cb, 0, 0, NULL, NULL);
         I(vkCmdDraw)(cb, 3, 1, 0, 0);
         time_stamp();
         I(vkCmdDraw)(cb, 6, 1, 0, 0);
         I(vkCmdEndTransformFeedbackEXT)(cb, 0, 0, NULL, NULL);
      }
      if (cond) I(vkCmdBeginConditionalRenderingEXT)(cb, &ci);
      if (query) I(vkCmdBeginQuery)(cb, occl, pass, VK_QUERY_CONTROL_PRECISE_BIT);
      I(vkCmdBindPipeline)(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, a);
      push(1);
      time_stamp();
      I(vkCmdDraw)(cb, 3, 1, 0, 0);
      time_stamp();
      I(vkCmdDraw)(cb, 3, 1, 0, 0);
      I(vkCmdBindPipeline)(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, b);
      time_stamp();
      I(vkCmdDrawIndexed)(cb, 30, 4, 3, 7, 2);
      push(2);
      time_stamp();
      I(vkCmdDrawIndexed)(cb, 30, 4, 3, 7, 2);
      VkClearAttachment att = {VK_IMAGE_ASPECT_COLOR_BIT, 0, .clearValue.color.float32 = {1, 0, 0.5f, 1}};
      VkClearRect cr = {{{10, 10}, {40, 40}}, 0, 1};
      I(vkCmdClearAttachments)(cb, 1, &att, 1, &cr);
      time_stamp();
      I(vkCmdDrawIndexed)(cb, 12, 1, 0, 0, 0);
      I(vkCmdBindPipeline)(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, a);
      I(vkCmdDrawIndirect)(cb, args, 0, 1, 16);
      time_stamp();
      I(vkCmdDrawIndexedIndirect)(cb, args, 64, 3, 20);
      if (query) I(vkCmdEndQuery)(cb, occl, pass);
      if (cond && pass) I(vkCmdEndConditionalRenderingEXT)(cb);
      time_stamp();
      I(vkCmdDraw)(cb, 9, 2, 0, 0);
      I(vkCmdEndRendering)(cb);
      if (cond && !pass) I(vkCmdEndConditionalRenderingEXT)(cb);
      time_stamp();
      /* Outside: compute with the predicate, and the driver's own work on the image, with one of its own. */
      if (cond) I(vkCmdBeginConditionalRenderingEXT)(cb, &ci);
      I(vkCmdBindPipeline)(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c);
      I(vkCmdBindDescriptorSets)(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &sets[1 - pass], 0, NULL);
      I(vkCmdDispatch)(cb, 4, 1, 1);
      push(3);
      time_stamp();
      I(vkCmdDispatch)(cb, 5, 1, 1);
      I(vkCmdDispatchIndirect)(cb, args, 256);
      barrier(color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      I(vkCmdFillBuffer)(cb, xb, 32768, 32768, 7);
      I(vkCmdDispatch)(cb, 6, 1, 1);
      if (cond) I(vkCmdEndConditionalRenderingEXT)(cb);
      barrier(color, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
      I(vkCmdDispatch)(cb, 7, 1, 1);
   }

submit:
   OK(I(vkEndCommandBuffer)(cb));
   VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VkFence fence;
   OK(I(vkCreateFence)(dev, &fi, NULL, &fence));
   VkResult r = I(vkQueueSubmit)(queue, 1, &si, fence);
   if (r == VK_SUCCESS) r = I(vkWaitForFences)(dev, 1, &fence, VK_TRUE, ~0ull);
   if (r == VK_ERROR_DEVICE_LOST) return 3;
   OK(r);
   return 0;
}
