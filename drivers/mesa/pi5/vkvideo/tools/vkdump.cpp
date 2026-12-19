/* vkdump: vulkaninfo-style JSON dump of one Vulkan ICD, loaded directly (no loader).
 *   vkdump /path/libvulkan_broadcom.so [--device]   > dump.json
 * Every struct that extends VkPhysicalDeviceFeatures2/Properties2 whose version or extension the
 * device reports is chained and printed (generated from vk.xml by gen_vkdump.py).  With --device it
 * also creates a VkDevice that enables every reported feature and every extension, and prints the
 * result, which shows features that are reported but refused. */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void jopen(void) { putchar('{'); }
static void jclose(void) { putchar('}'); }
static void jaopen(void) { putchar('['); }
static void jaclose(void) { putchar(']'); }
static void jsep(int *first) { if (!*first) putchar(','); *first = 0; }
static void jkey(int *first, const char *k) { jsep(first); printf("\"%s\":", k); }
static void jstr(const char *s) {
   putchar('"');
   for (; *s; s++) { if (*s == '"' || *s == '\\') putchar('\\'); if ((unsigned char)*s >= 32) putchar(*s); }
   putchar('"');
}
static void jhex(const uint8_t *p, size_t n) { putchar('"'); for (size_t i = 0; i < n; i++) printf("%02x", p[i]); putchar('"'); }
static void jb(int z, long long i, unsigned long long u, double d) { (void)z; (void)i; (void)d; fputs(u ? "true" : "false", stdout); }
static void ju(int z, long long i, unsigned long long u, double d) { (void)z; (void)i; (void)d; printf("%llu", u); }
static void ji(int z, long long i, unsigned long long u, double d) { (void)z; (void)u; (void)d; printf("%lld", i); }
static void jf(int z, long long i, unsigned long long u, double d) { (void)z; (void)i; (void)u; printf("%.9g", d); }
static void jc(int z, long long i, unsigned long long u, double d) { (void)z; (void)u; (void)d; printf("%lld", i); }

#include "vkdump_gen.h"

static PFN_vkGetInstanceProcAddr gipa;
static VkInstance inst;
#define P(name) PFN_##name name = (PFN_##name)gipa(inst, #name)

static VkExtensionProperties *dexts; static uint32_t ndexts;
static int has_ext(const char *n) { for (uint32_t i = 0; i < ndexts; i++) if (!strcmp(dexts[i].extensionName, n)) return 1; return 0; }
static int wanted(const struct ext_struct *e, uint32_t api) {
   if (e->ver && api >= e->ver) return 1;
   for (int i = 0; e->ext[i]; i++) if (has_ext(e->ext[i])) return 1;
   return 0;
}
/* Chain every wanted struct of one table; returns the head and the list of nodes. */
static void *chain(const struct ext_struct *t, uint32_t api, void **nodes, int *n) {
   VkBaseOutStructure *head = NULL; *n = 0;
   for (int i = 0; t[i].name; i++) {
      nodes[i] = NULL;
      if (!wanted(&t[i], api)) continue;
      VkBaseOutStructure *s = (VkBaseOutStructure *)calloc(1, t[i].size + 64);
      s->sType = t[i].sType; s->pNext = head; head = s; nodes[i] = s; (*n)++;
   }
   return head;
}
static void dump_table(const struct ext_struct *t, void **nodes, int *first) {
   for (int i = 0; t[i].name; i++) if (nodes[i]) { jkey(first, t[i].name); t[i].dump(nodes[i]); }
}

int main(int argc, char **argv) {
   if (argc < 2) { fprintf(stderr, "usage: vkdump ICD.so [--device]\n"); return 2; }
   int do_device = argc > 2 && !strcmp(argv[2], "--device");
   void *h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
   if (!h) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 1; }
   VkResult (*neg)(uint32_t *) = (VkResult (*)(uint32_t *))dlsym(h, "vk_icdNegotiateLoaderICDInterfaceVersion");
   uint32_t iv = 5; if (neg) neg(&iv);
   gipa = (PFN_vkGetInstanceProcAddr)dlsym(h, "vk_icdGetInstanceProcAddr");
   if (!gipa) { fprintf(stderr, "no vk_icdGetInstanceProcAddr\n"); return 1; }
   PFN_vkEnumerateInstanceVersion eiv = (PFN_vkEnumerateInstanceVersion)gipa(NULL, "vkEnumerateInstanceVersion");
   PFN_vkEnumerateInstanceExtensionProperties eie = (PFN_vkEnumerateInstanceExtensionProperties)gipa(NULL, "vkEnumerateInstanceExtensionProperties");
   PFN_vkCreateInstance ci = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
   uint32_t ivers = 0; eiv(&ivers);
   uint32_t nie = 0; eie(NULL, &nie, NULL);
   VkExtensionProperties *ie = (VkExtensionProperties *)calloc(nie + 1, sizeof(*ie)); eie(NULL, &nie, ie);
   VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "vkdump", .apiVersion = VK_API_VERSION_1_4 };
   const char *ienable[64]; uint32_t nien = 0;
   for (uint32_t i = 0; i < nie && nien < 64; i++)
      if (!strstr(ie[i].extensionName, "debug_report") && !strstr(ie[i].extensionName, "headless")) ienable[nien++] = ie[i].extensionName;
   VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app,
                                .enabledExtensionCount = nien, .ppEnabledExtensionNames = ienable };
   VkResult r = ci(&ici, NULL, &inst);
   if (r) { fprintf(stderr, "vkCreateInstance %d\n", r); return 1; }
   P(vkEnumeratePhysicalDevices); P(vkGetPhysicalDeviceProperties2); P(vkGetPhysicalDeviceFeatures2);
   P(vkEnumerateDeviceExtensionProperties); P(vkGetPhysicalDeviceFormatProperties2);
   P(vkGetPhysicalDeviceQueueFamilyProperties2); P(vkGetPhysicalDeviceMemoryProperties2);
   P(vkCreateDevice); P(vkDestroyDevice);
   uint32_t npd = 0; vkEnumeratePhysicalDevices(inst, &npd, NULL);
   if (!npd) { fprintf(stderr, "no physical device\n"); return 1; }
   VkPhysicalDevice pd[8]; if (npd > 8) npd = 8; vkEnumeratePhysicalDevices(inst, &npd, pd);
   vkEnumerateDeviceExtensionProperties(pd[0], NULL, &ndexts, NULL);
   dexts = (VkExtensionProperties *)calloc(ndexts + 1, sizeof(*dexts)); vkEnumerateDeviceExtensionProperties(pd[0], NULL, &ndexts, dexts);

   VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
   vkGetPhysicalDeviceProperties2(pd[0], &p2);
   uint32_t api = p2.properties.apiVersion;
   static void *pnodes[1024], *fnodes[1024];
   int np, nf, nq;
   p2.pNext = chain(ext_VkPhysicalDeviceProperties2, api, pnodes, &np);
   vkGetPhysicalDeviceProperties2(pd[0], &p2);
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
   f2.pNext = chain(ext_VkPhysicalDeviceFeatures2, api, fnodes, &nf);
   vkGetPhysicalDeviceFeatures2(pd[0], &f2);

   int first = 1; jopen();
   jkey(&first, "physicalDeviceCount"); printf("%u", npd);
   jkey(&first, "instanceVersion"); printf("%u", ivers);
   jkey(&first, "apiVersion"); printf("%u", api);
   jkey(&first, "apiVersionString"); printf("\"%u.%u.%u\"", VK_API_VERSION_MAJOR(api), VK_API_VERSION_MINOR(api), VK_API_VERSION_PATCH(api));
   jkey(&first, "instanceExtensions"); { int f = 1; jopen(); for (uint32_t i = 0; i < nie; i++) { jkey(&f, ie[i].extensionName); printf("%u", ie[i].specVersion); } jclose(); }
   jkey(&first, "deviceExtensions"); { int f = 1; jopen(); for (uint32_t i = 0; i < ndexts; i++) { jkey(&f, dexts[i].extensionName); printf("%u", dexts[i].specVersion); } jclose(); }
   jkey(&first, "properties"); { int f = 1; jopen(); jkey(&f, "VkPhysicalDeviceProperties"); dump_VkPhysicalDeviceProperties(&p2.properties); dump_table(ext_VkPhysicalDeviceProperties2, pnodes, &f); jclose(); }
   jkey(&first, "features"); { int f = 1; jopen(); jkey(&f, "VkPhysicalDeviceFeatures"); dump_VkPhysicalDeviceFeatures(&f2.features); dump_table(ext_VkPhysicalDeviceFeatures2, fnodes, &f); jclose(); }

   /* queue families */
   uint32_t nqf = 0; vkGetPhysicalDeviceQueueFamilyProperties2(pd[0], &nqf, NULL);
   jkey(&first, "queueFamilies"); { int f = 1; jaopen();
   if (nqf > 16) nqf = 16;
   VkQueueFamilyProperties2 qa[16]; static void *qn[16][64];
   for (uint32_t k = 0; k < nqf; k++) { memset(&qa[k], 0, sizeof(qa[k])); qa[k].sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2; qa[k].pNext = chain(ext_VkQueueFamilyProperties2, api, qn[k], &nq); }
   vkGetPhysicalDeviceQueueFamilyProperties2(pd[0], &nqf, qa);
   for (uint32_t q = 0; q < nqf; q++) {
      jsep(&f); int f3 = 1; jopen(); jkey(&f3, "VkQueueFamilyProperties"); dump_VkQueueFamilyProperties(&qa[q].queueFamilyProperties);
      dump_table(ext_VkQueueFamilyProperties2, qn[q], &f3); jclose();
   }
   jaclose(); }

   /* memory */
   VkPhysicalDeviceMemoryProperties2 mp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2 };
   vkGetPhysicalDeviceMemoryProperties2(pd[0], &mp);
   jkey(&first, "memoryTypes"); { int f = 1; jaopen(); for (uint32_t i = 0; i < mp.memoryProperties.memoryTypeCount; i++) { jsep(&f); dump_VkMemoryType(&mp.memoryProperties.memoryTypes[i]); } jaclose(); }
   jkey(&first, "memoryHeaps"); { int f = 1; jaopen(); for (uint32_t i = 0; i < mp.memoryProperties.memoryHeapCount; i++) { jsep(&f); dump_VkMemoryHeap(&mp.memoryProperties.memoryHeaps[i]); } jaclose(); }

   /* formats */
   jkey(&first, "formats"); { int f = 1; jopen();
   for (int i = 0; all_formats[i].name; i++) {
      if (all_formats[i].ext && !has_ext(all_formats[i].ext)) continue;
      VkFormatProperties3 f3 = { .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3 };
      VkFormatProperties2 fp = { .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, .pNext = &f3 };
      vkGetPhysicalDeviceFormatProperties2(pd[0], all_formats[i].f, &fp);
      if (!f3.linearTilingFeatures && !f3.optimalTilingFeatures && !f3.bufferFeatures) continue;
      jkey(&f, all_formats[i].name);
      printf("{\"linearTilingFeatures\":%llu,\"optimalTilingFeatures\":%llu,\"bufferFeatures\":%llu}",
             (unsigned long long)f3.linearTilingFeatures, (unsigned long long)f3.optimalTilingFeatures, (unsigned long long)f3.bufferFeatures);
   }
   jclose(); }

   if (do_device) {
      /* enable everything that is reported, on one queue of family 0 */
      const char *en[512]; uint32_t ne = 0;
      for (uint32_t i = 0; i < ndexts && ne < 512; i++) en[ne++] = dexts[i].extensionName;
      float prio = 1.0f;
      VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = 0, .queueCount = 1, .pQueuePriorities = &prio };
      /* features2 chain as reported, minus structs the spec forbids together with Vulkan1xFeatures */
      VkPhysicalDeviceFeatures2 e2 = f2; VkBaseOutStructure *prev = (VkBaseOutStructure *)&e2;
      int have11 = 0, have12 = 0, have13 = 0, have14 = 0;
      for (VkBaseOutStructure *s = (VkBaseOutStructure *)e2.pNext; s; s = s->pNext) {
         have11 |= s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
         have12 |= s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
         have13 |= s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
         have14 |= s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES;
      }
      /* drop the per-extension structs promoted into a Vulkan1x struct that is present */
      for (VkBaseOutStructure *s = (VkBaseOutStructure *)e2.pNext; s; s = s->pNext) {
         int drop = 0;
         for (int i = 0; ext_VkPhysicalDeviceFeatures2[i].name; i++) {
            if (ext_VkPhysicalDeviceFeatures2[i].sType != s->sType) continue;
            unsigned v = ext_VkPhysicalDeviceFeatures2[i].ver;
            const char *n = ext_VkPhysicalDeviceFeatures2[i].name;
            if (strstr(n, "Vulkan1")) break;
            drop = (v == VK_API_VERSION_1_1 && have11) || (v == VK_API_VERSION_1_2 && have12) ||
                   (v == VK_API_VERSION_1_3 && have13) || (v == VK_API_VERSION_1_4 && have14);
         }
         if (drop) prev->pNext = s->pNext; else prev = s;
      }
      VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &e2, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
                                 .enabledExtensionCount = ne, .ppEnabledExtensionNames = en };
      VkDevice dev = VK_NULL_HANDLE;
      r = vkCreateDevice(pd[0], &dci, NULL, &dev);
      jkey(&first, "createDeviceAllFeatures"); printf("%d", r);
      if (!r) vkDestroyDevice(dev, NULL);
   }
   jclose(); putchar('\n');
   (void)np; (void)nf;
   return 0;
}
