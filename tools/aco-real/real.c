/* SPDX-License-Identifier: MIT
 * real DRIVER.so SPIRV_DIR OUT_DIR < NAMES: compile each shader, in a process of its own, and write the
 * driver's result to OUT_DIR. Prints "NAME ok|failed|signal N|time MILLISECONDS PEAK_BYTES" for each.
 * With STEPS=1 a line is one process: "A B,C" compiles A and B at the same time, then C. The pipelines stay,
 * and what heap_line() of a preloaded library says is printed after each step.
 * The resources are laid out like dxil-spirv --bindless expects them, which is close to what vkd3d-proton does:
 * one large array for each kind, with any type of resource in it. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <vulkan/vulkan.h>

#define I(n) ((PFN_##n)gipa(inst, #n))
#define OK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { fprintf(stderr, "%s: line %d: %s = %d\n", name, __LINE__, #x, r_); _exit(3); } } while (0)
#define LEN(a) (sizeof(a) / sizeof((a)[0]))

static PFN_vkGetInstanceProcAddr gipa;
static VkInstance inst;
static VkDevice dev;
static rlim_t seconds = 300;
static __thread const char *name = "setup";
enum { SETS = 16, SAMPLERS = 2, SPARE_KB = 1500 * 1024 };
static VkDescriptorSetLayout sets[SETS];
static VkPipelineLayout layout;
static const VkPushConstantRange push = {VK_SHADER_STAGE_ALL, 0, 128};

static void *read_file(const char *path, size_t *n)
{
   FILE *f = fopen(path, "rb");
   if (!f) { perror(path); _exit(4); }
   fseek(f, 0, SEEK_END); *n = ftell(f); rewind(f);
   void *p = malloc(*n);
   if (fread(p, 1, *n, f) != *n) _exit(4);
   fclose(f);
   return p;
}

/* Not into the last memory of the computer: wait up to a minute for some, then give up as a whole. */
static void wait_for_memory(void)
{
   for (int i = 0; i < 60; i++) {
      char line[256];
      unsigned long kb = 0;
      FILE *f = fopen("/proc/meminfo", "r");
      while (f && fgets(line, sizeof(line), f))
         if (sscanf(line, "MemAvailable: %lu", &kb) == 1) break;
      if (f) fclose(f);
      if (kb >= SPARE_KB) return;
      sleep(1);
   }
   fprintf(stderr, "too little free memory, stopped\n");
   exit(5);
}

static void make(const char *dir, const char *out, int alone)
{
   char path[4096];
   size_t n, size = 0;
   snprintf(path, sizeof(path), "%s/%s.spv", dir, name);
   uint32_t *code = read_file(path, &n);
   int model = -1;
   const char *entry = NULL;
   for (size_t at = 5; at < n / 4 && model < 0; at += code[at] >> 16 ? code[at] >> 16 : 1)
      if ((code[at] & 0xffff) == 15) { model = code[at + 1]; entry = (const char *)&code[at + 3]; }

   void (*start)(void) = (void (*)(void))dlsym(RTLD_DEFAULT, "meter_start");
   size_t (*peak)(void) = (size_t (*)(void))dlsym(RTLD_DEFAULT, "meter_peak");
   struct timespec a, b;
   void *data;
   if (start && alone) start();
   clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a);
   if (model == 5) {
      VkPipelineCacheCreateInfo pci = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
      VkPipelineCache cache;
      OK(I(vkCreatePipelineCache)(dev, &pci, NULL, &cache));
      VkShaderModuleCreateInfo mi = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n, .pCode = code};
      VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout,
         .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .pName = entry}};
      OK(I(vkCreateShaderModule)(dev, &mi, NULL, &ci.stage.module));
      VkPipeline pipe;
      OK(I(vkCreateComputePipelines)(dev, cache, 1, &ci, NULL, &pipe));
      clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
      OK(I(vkGetPipelineCacheData)(dev, cache, &size, NULL));
      data = calloc(1, size);
      OK(I(vkGetPipelineCacheData)(dev, cache, &size, data));
      I(vkDestroyPipelineCache)(dev, cache, NULL);
      I(vkDestroyShaderModule)(dev, ci.stage.module, NULL);
   } else if (model == 0 || model == 4) {
      VkShaderCreateInfoEXT ci = {VK_STRUCTURE_TYPE_SHADER_CREATE_INFO_EXT, .codeType = VK_SHADER_CODE_TYPE_SPIRV_EXT,
         .stage = model ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT, .nextStage = model ? 0 : VK_SHADER_STAGE_FRAGMENT_BIT,
         .codeSize = n, .pCode = code, .pName = entry, .setLayoutCount = SETS, .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
      VkShaderEXT shader;
      OK(I(vkCreateShadersEXT)(dev, 1, &ci, NULL, &shader));
      clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
      OK(I(vkGetShaderBinaryDataEXT)(dev, shader, &size, NULL));
      data = calloc(1, size);
      OK(I(vkGetShaderBinaryDataEXT)(dev, shader, &size, data));
   } else {
      fprintf(stderr, "%s: another stage, %d\n", name, model);
      _exit(3);
   }
   snprintf(path, sizeof(path), "%s/%s.bin", out, name);
   FILE *f = fopen(path, "wb");
   if (!f || fwrite(data, 1, size, f) != size || fclose(f)) { perror(path); _exit(4); }
   char line[512];
   int len = snprintf(line, sizeof(line), "%s ok %.1f %zu\n", name, (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6, peak ? peak() : 0);
   if (write(1, line, len) != len) _exit(4);
   int (*walks)(char *, size_t) = (int (*)(char *, size_t))dlsym(RTLD_DEFAULT, "meter_walks");
   char text[2048];
   if (alone && walks && walks(text, sizeof(text)) > 0) dprintf(2, "%s %s\n", name, text);
   if (alone) _exit(0); /* without the driver's clean-up, for the next one is a new process */
   free(data); free(code);
}

struct job { pthread_t thread; const char *name, *dir, *out; };
static void *one_job(void *p) { struct job *j = p; name = j->name; make(j->dir, j->out, 0); return NULL; }

static void steps(char *line, const char *dir, const char *out)
{
   int (*report)(char *, size_t) = (int (*)(char *, size_t))dlsym(RTLD_DEFAULT, "heap_line");
   char *next, *word, text[512];
   for (int step = 1; line; line = next, step++) {
      if ((next = strchr(line, ','))) *next++ = 0;
      struct job jobs[16];
      int n = 0;
      for (word = strtok(line, " "); word && n < 16; word = strtok(NULL, " "), n++) {
         jobs[n] = (struct job){0, word, dir, out};
         if (pthread_create(&jobs[n].thread, NULL, one_job, &jobs[n])) _exit(4);
      }
      for (int i = 0; i < n; i++) pthread_join(jobs[i].thread, NULL);
      if (report && report(text, sizeof(text)) > 0) dprintf(1, "step %d of %d: %s\n", step, n, text);
   }
   _exit(0);
}

int main(int argc, char **argv)
{
   if (argc != 4) return 2;
   prctl(PR_SET_PDEATHSIG, SIGKILL);
   const char *mb = getenv("REAL_LIMIT_MB");
   const rlim_t limit = (mb ? strtoul(mb, NULL, 10) : 2048) << 20;
   if (getenv("REAL_SECONDS")) seconds = strtoul(getenv("REAL_SECONDS"), NULL, 10);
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

   /* All that the driver has of what DXIL needs, switched on as vkd3d-proton does. */
#define F(var, type, s, next) type var = {s, next}
   F(so, VkPhysicalDeviceShaderObjectFeaturesEXT, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_OBJECT_FEATURES_EXT, NULL);
   F(mu, VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_EXT, &so);
   F(rb, VkPhysicalDeviceRobustness2FeaturesEXT, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT, &mu);
   F(as, VkPhysicalDeviceAccelerationStructureFeaturesKHR, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &rb);
   F(rq, VkPhysicalDeviceRayQueryFeaturesKHR, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, &as);
   F(ia, VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_IMAGE_ATOMIC_INT64_FEATURES_EXT, &rq);
   F(il, VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT, &ia);
   F(ba, VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR, &il);
   F(cd, VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR, &ba);
   F(cl, VkPhysicalDeviceShaderClockFeaturesKHR, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_CLOCK_FEATURES_KHR, &cd);
   F(v13, VkPhysicalDeviceVulkan13Features, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, &cl);
   F(v12, VkPhysicalDeviceVulkan12Features, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &v13);
   F(v11, VkPhysicalDeviceVulkan11Features, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &v12);
   VkPhysicalDeviceFeatures2 feat = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v11};
   I(vkGetPhysicalDeviceFeatures2)(phys, &feat);
   static const char *const wanted[] = {"VK_EXT_shader_object", "VK_EXT_mutable_descriptor_type", "VK_EXT_robustness2",
      "VK_KHR_acceleration_structure", "VK_KHR_deferred_host_operations", "VK_KHR_ray_query", "VK_EXT_shader_image_atomic_int64",
      "VK_EXT_fragment_shader_interlock", "VK_KHR_fragment_shader_barycentric", "VK_KHR_compute_shader_derivatives", "VK_KHR_shader_clock",
      "VK_EXT_shader_viewport_index_layer", "VK_KHR_shader_draw_parameters"};
   const char *use[LEN(wanted)];
   uint32_t n = 0, used = 0;
   I(vkEnumerateDeviceExtensionProperties)(phys, NULL, &n, NULL);
   VkExtensionProperties *ext = calloc(n, sizeof(*ext));
   I(vkEnumerateDeviceExtensionProperties)(phys, NULL, &n, ext);
   for (size_t w = 0; w < LEN(wanted); w++)
      for (uint32_t i = 0; i < n; i++)
         if (!strcmp(ext[i].extensionName, wanted[w])) { use[used++] = wanted[w]; break; }
   if (!so.shaderObject || !mu.mutableDescriptorType) { fprintf(stderr, "the driver lacks what this needs\n"); return 1; }

   float prio = 1;
   VkDeviceQueueCreateInfo q = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &prio};
   VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &feat, .queueCreateInfoCount = 1, .pQueueCreateInfos = &q,
                             .enabledExtensionCount = used, .ppEnabledExtensionNames = use};
   OK(I(vkCreateDevice)(phys, &dci, NULL, &dev));

   static const VkDescriptorType any[] = {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
      VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
   for (int i = 0; i < SETS; i++) {
      VkMutableDescriptorTypeListEXT list = {LEN(any), any};
      VkMutableDescriptorTypeCreateInfoEXT mi = {VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT, NULL, 1, &list};
      VkDescriptorBindingFlags bf = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT;
      VkDescriptorSetLayoutBindingFlagsCreateInfo fi = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, i == SAMPLERS ? NULL : &mi, 1, &bf};
      VkDescriptorSetLayoutBinding b = {0, i == SAMPLERS ? VK_DESCRIPTOR_TYPE_SAMPLER : VK_DESCRIPTOR_TYPE_MUTABLE_EXT, i == SAMPLERS ? 2048 : 1000000, VK_SHADER_STAGE_ALL};
      VkDescriptorSetLayoutCreateInfo sci = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, &fi, VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, 1, &b};
      OK(I(vkCreateDescriptorSetLayout)(dev, &sci, NULL, &sets[i]));
   }
   VkPipelineLayoutCreateInfo lci = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = SETS, .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
   OK(I(vkCreatePipelineLayout)(dev, &lci, NULL, &layout));
   fprintf(stderr, "device %s, %u of %zu extensions\n", props.deviceName, used, LEN(wanted));

   static char line[1 << 16];
   int made = 0;
   setvbuf(stdout, NULL, _IOLBF, 0);
   while (fgets(line, sizeof(line), stdin)) {
      line[strcspn(line, "\n")] = 0;
      name = line;
      wait_for_memory();
      pid_t pid = fork();
      if (pid < 0) { perror("fork"); return 1; }
      if (!pid) {
         struct rlimit most = {limit, limit}, none = {0, 0}, cpu = {getenv("STEPS") ? 4 * seconds : seconds, 4 * seconds + 1};
         prctl(PR_SET_PDEATHSIG, SIGKILL);
         setrlimit(RLIMIT_DATA, &most);
         setrlimit(RLIMIT_CORE, &none);
         setrlimit(RLIMIT_CPU, &cpu);
         alarm(4 * seconds);
         if (getenv("STEPS")) steps(line, argv[2], argv[3]);
         make(argv[2], argv[3], 1);
      }
      int status;
      waitpid(pid, &status, 0);
      if (WIFSIGNALED(status)) printf("%s %s %d\n", name, WTERMSIG(status) == SIGALRM || WTERMSIG(status) == SIGXCPU ? "time" : "signal", WTERMSIG(status));
      else if (WEXITSTATUS(status)) printf("%s failed %d\n", name, WEXITSTATUS(status));
      else made++;
   }
   fprintf(stderr, "made %d\n", made);
   return 0;
}
