/* SPDX-License-Identifier: MIT
 * compile DRIVER.so SPIRV_DIR OUT_DIR: build one pipeline for each shader and write what the driver
 * would put into its cache, the machine code included. Two builds of a driver with the same build id
 * must give the same files if they make the same code. */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vulkan/vulkan.h>

static PFN_vkGetInstanceProcAddr gipa;
static VkInstance inst;
static VkDevice dev;
#define I(n) ((PFN_##n)gipa(inst, #n))
#define OK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { fprintf(stderr, "%s:%d: %s = %d\n", name, __LINE__, #x, r_); exit(1); } } while (0)

static const char *name = "setup";

static VkShaderModule load(const char *dir, const char *file)
{
   char path[4096];
   snprintf(path, sizeof(path), "%s/%s", dir, file);
   FILE *f = fopen(path, "rb");
   if (!f) { perror(path); exit(1); }
   fseek(f, 0, SEEK_END);
   long n = ftell(f);
   rewind(f);
   uint32_t *code = malloc(n);
   if (fread(code, 1, n, f) != (size_t)n) exit(1);
   fclose(f);
   VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n, .pCode = code};
   VkShaderModule m;
   OK(I(vkCreateShaderModule)(dev, &ci, NULL, &m));
   free(code);
   return m;
}

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int main(int argc, char **argv)
{
   if (argc != 4) return 2;
   void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
   if (!lib) { fprintf(stderr, "%s\n", dlerror()); return 1; }
   gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vk_icdGetInstanceProcAddr");
   VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3};
   VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
   OK(((PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance"))(&ici, NULL, &inst));
   uint32_t one = 1;
   VkPhysicalDevice phys;
   OK(I(vkEnumeratePhysicalDevices)(inst, &one, &phys));
   VkPhysicalDeviceProperties props;
   I(vkGetPhysicalDeviceProperties)(phys, &props);

   uint32_t n = 0;
   int rt = 0;
   I(vkEnumerateDeviceExtensionProperties)(phys, NULL, &n, NULL);
   VkExtensionProperties *ext = calloc(n, sizeof(*ext));
   I(vkEnumerateDeviceExtensionProperties)(phys, NULL, &n, ext);
   for (uint32_t i = 0; i < n; i++) rt |= !strcmp(ext[i].extensionName, "VK_KHR_ray_tracing_pipeline");

   const char *names[] = {"VK_KHR_ray_tracing_pipeline", "VK_KHR_acceleration_structure", "VK_KHR_deferred_host_operations"};
   VkPhysicalDeviceRayTracingPipelineFeaturesKHR f_rt = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR, .rayTracingPipeline = VK_TRUE};
   VkPhysicalDeviceVulkan13Features f13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .pNext = rt ? &f_rt : NULL, .dynamicRendering = VK_TRUE,
                                           .shaderDemoteToHelperInvocation = VK_TRUE};
   VkPhysicalDeviceFeatures2 feat = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f13, .features.fragmentStoresAndAtomics = VK_TRUE};
   float prio = 1;
   VkDeviceQueueCreateInfo q = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &prio};
   VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &feat, .queueCreateInfoCount = 1, .pQueueCreateInfos = &q,
                             .enabledExtensionCount = rt ? 3 : 0, .ppEnabledExtensionNames = names};
   OK(I(vkCreateDevice)(phys, &dci, NULL, &dev));

   VkDescriptorSetLayoutBinding bind[2] = {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL}, {1, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_ALL}};
   VkDescriptorSetLayoutCreateInfo sci = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = rt ? 2 : 1, .pBindings = bind};
   VkDescriptorSetLayout set;
   OK(I(vkCreateDescriptorSetLayout)(dev, &sci, NULL, &set));
   VkPushConstantRange push = {VK_SHADER_STAGE_ALL, 0, 64};
   VkPipelineLayoutCreateInfo lci = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
   VkPipelineLayout layout;
   OK(I(vkCreatePipelineLayout)(dev, &lci, NULL, &layout));

   char *files[4096];
   int count = 0, made = 0;
   DIR *d = opendir(argv[2]);
   for (struct dirent *e; d && (e = readdir(d));)
      if (count < 4096 && strchr("cfr", e->d_name[0]) && strstr(e->d_name, ".spv")) files[count++] = strdup(e->d_name);
   qsort(files, count, sizeof(*files), by_name);
   VkShaderModule vert = load(argv[2], "quad.vert.spv"), miss = 0, hit = 0;
   if (rt) { miss = load(argv[2], "a.rmiss.spv"); hit = load(argv[2], "a.rchit.spv"); }

   void (*start)(void) = (void (*)(void))dlsym(RTLD_DEFAULT, "meter_start");
   void (*print)(const char *) = (void (*)(const char *))dlsym(RTLD_DEFAULT, "meter_print");
   for (int i = 0; i < count; i++) {
      name = files[i];
      if (name[0] == 'r' && !rt) continue;
      VkPipelineCacheCreateInfo pci = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
      VkPipelineCache cache;
      OK(I(vkCreatePipelineCache)(dev, &pci, NULL, &cache));
      VkShaderModule m = load(argv[2], name);
      VkPipeline pipe = 0;
      if (start) start();
      struct timespec t0, t1;
      clock_gettime(CLOCK_MONOTONIC, &t0);
#define STAGE(s, mod) {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = s, .module = mod, .pName = "main"}
      if (name[0] == 'c') {
         VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = STAGE(VK_SHADER_STAGE_COMPUTE_BIT, m), .layout = layout};
         OK(I(vkCreateComputePipelines)(dev, cache, 1, &ci, NULL, &pipe));
      } else if (name[0] == 'f') {
         VkPipelineShaderStageCreateInfo st[] = {STAGE(VK_SHADER_STAGE_VERTEX_BIT, vert), STAGE(VK_SHADER_STAGE_FRAGMENT_BIT, m)};
         VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
         VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
         VkViewport view = {0, 0, 64, 64, 0, 1};
         VkRect2D sc = {{0, 0}, {64, 64}};
         VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &view, .scissorCount = 1, .pScissors = &sc};
         VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1};
         VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1};
         VkPipelineColorBlendAttachmentState at = {.colorWriteMask = 15};
         VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &at};
         VkFormat fmt = VK_FORMAT_R16G16B16A16_SFLOAT;
         VkPipelineRenderingCreateInfo ri = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt};
         VkGraphicsPipelineCreateInfo ci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri, .stageCount = 2, .pStages = st, .pVertexInputState = &vi,
            .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cb, .layout = layout};
         OK(I(vkCreateGraphicsPipelines)(dev, cache, 1, &ci, NULL, &pipe));
      } else {
         VkPipelineShaderStageCreateInfo st[] = {STAGE(VK_SHADER_STAGE_RAYGEN_BIT_KHR, m), STAGE(VK_SHADER_STAGE_MISS_BIT_KHR, miss), STAGE(VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, hit)};
#define NO VK_SHADER_UNUSED_KHR
         VkRayTracingShaderGroupCreateInfoKHR g[] = {
            {VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR, NULL, VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR, 0, NO, NO, NO},
            {VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR, NULL, VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR, 1, NO, NO, NO},
            {VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR, NULL, VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR, NO, 2, NO, NO}};
         VkRayTracingPipelineCreateInfoKHR ci = {VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR, .stageCount = 3, .pStages = st, .groupCount = 3, .pGroups = g,
            .maxPipelineRayRecursionDepth = 2, .layout = layout};
         OK(I(vkCreateRayTracingPipelinesKHR)(dev, VK_NULL_HANDLE, cache, 1, &ci, NULL, &pipe));
      }
      clock_gettime(CLOCK_MONOTONIC, &t1);
      if (print) print(name);
      fprintf(stderr, "time %s %.1f\n", name, (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6);
      size_t size = 0;
      OK(I(vkGetPipelineCacheData)(dev, cache, &size, NULL));
      void *data = malloc(size);
      OK(I(vkGetPipelineCacheData)(dev, cache, &size, data));
      char path[4096];
      snprintf(path, sizeof(path), "%s/%s.bin", argv[3], name);
      FILE *f = fopen(path, "wb");
      if (!f || fwrite(data, 1, size, f) != size || fclose(f)) { perror(path); return 1; }
      free(data);
      I(vkDestroyPipeline)(dev, pipe, NULL);
      I(vkDestroyShaderModule)(dev, m, NULL);
      I(vkDestroyPipelineCache)(dev, cache, NULL);
      made++;
   }
   printf("%s: %d pipelines, ray tracing %s\n", props.deviceName, made, rt ? "yes" : "no");
   return made ? 0 : 1;
}
