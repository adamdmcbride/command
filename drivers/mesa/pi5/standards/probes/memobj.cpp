// GL_EXT_memory_object(_fd) interop probe: v3dv exports memory (opaque fd),
// the GL ES context imports it (v3d resource_from_memobj).
//   1. buffer: Vulkan writes a pattern through a host mapping, GL copies it
//      into its own buffer and maps that.
//   2. images (several sizes and mip counts, optimal tiling): Vulkan uploads
//      a pattern per level, GL reads every level through an FBO.
//   3. GL clears level 0, Vulkan copies it back and checks.
// Prints one RESULT line. Build: g++ -O1 memobj.cpp -o memobj -lvulkan -lEGL -lGLESv2
#include <vulkan/vulkan.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <algorithm>
#include <unistd.h>

#define VK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { printf("FAIL %s = %d\n", #x, r_); exit(2); } } while (0)

static VkDevice dev; static VkPhysicalDevice pd; static VkQueue q; static VkCommandPool pool;
static PFN_vkGetMemoryFdKHR getFd;
static PFNGLCREATEMEMORYOBJECTSEXTPROC glCreateMemoryObjects;
static PFNGLIMPORTMEMORYFDEXTPROC glImportMemoryFd;
static PFNGLTEXSTORAGEMEM2DEXTPROC glTexStorageMem2D;
static PFNGLBUFFERSTORAGEMEMEXTPROC glBufferStorageMem;
static PFNGLMEMORYOBJECTPARAMETERIVEXTPROC glMemoryObjectParameteriv;

static uint32_t memtype(uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    printf("FAIL no memory type\n"); exit(2);
}

static VkDeviceMemory alloc(VkMemoryRequirements req, VkMemoryPropertyFlags want, bool exportable,
                            VkImage dimg = VK_NULL_HANDLE, VkBuffer dbuf = VK_NULL_HANDLE) {
    VkExportMemoryAllocateInfo ex{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO};
    ex.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
    VkMemoryDedicatedAllocateInfo ded{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
    ded.image = dimg; ded.buffer = dbuf;
    if (dimg || dbuf) ex.pNext = &ded;
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.pNext = exportable ? &ex : nullptr;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = memtype(req.memoryTypeBits, want);
    VkDeviceMemory m; VK(vkAllocateMemory(dev, &ai, nullptr, &m)); return m;
}

static int export_fd(VkDeviceMemory m) {
    VkMemoryGetFdInfoKHR gi{VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR};
    gi.memory = m; gi.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
    int fd = -1; VK(getFd(dev, &gi, &fd)); return fd;
}

static VkCommandBuffer begin() {
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
    VkCommandBuffer cb; VK(vkAllocateCommandBuffers(dev, &ai, &cb));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(vkBeginCommandBuffer(cb, &bi)); return cb;
}
static void submit(VkCommandBuffer cb) {
    VK(vkEndCommandBuffer(cb));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
    VK(vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE)); VK(vkQueueWaitIdle(q));
    vkFreeCommandBuffers(dev, pool, 1, &cb);
}
static void barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to, uint32_t levels) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = from; b.newLayout = to; b.image = img;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0,
                         0, nullptr, 0, nullptr, 1, &b);
}

static uint32_t pat(uint32_t x, uint32_t y, uint32_t l) { return (x * 2654435761u) ^ (y * 40503u) ^ (l << 24) ^ 0x10203u; }

struct HostBuf { VkBuffer b; VkDeviceMemory m; void *p; };
static HostBuf hostbuf(VkDeviceSize size) {
    HostBuf h{};
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = size; ci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VK(vkCreateBuffer(dev, &ci, nullptr, &h.b));
    VkMemoryRequirements req; vkGetBufferMemoryRequirements(dev, h.b, &req);
    h.m = alloc(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, false);
    VK(vkBindBufferMemory(dev, h.b, h.m, 0)); VK(vkMapMemory(dev, h.m, 0, size, 0, &h.p));
    return h;
}
static void freehost(HostBuf &h) { vkUnmapMemory(dev, h.m); vkDestroyBuffer(dev, h.b, nullptr); vkFreeMemory(dev, h.m, nullptr); }

static int test_buffer() {
    const uint32_t n = 1 << 16;
    VkExternalMemoryBufferCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO};
    ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.pNext = &ext; ci.size = n * 4; ci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer b; VK(vkCreateBuffer(dev, &ci, nullptr, &b));
    VkMemoryRequirements req; vkGetBufferMemoryRequirements(dev, b, &req);
    VkDeviceMemory m = alloc(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, true);
    VK(vkBindBufferMemory(dev, b, m, 0));
    uint32_t *p; VK(vkMapMemory(dev, m, 0, n * 4, 0, (void **)&p));
    for (uint32_t i = 0; i < n; i++) p[i] = pat(i, 7, 0);
    vkUnmapMemory(dev, m);
    int fd = export_fd(m);
    GLuint mo; glCreateMemoryObjects(1, &mo);
    glImportMemoryFd(mo, req.size, GL_HANDLE_TYPE_OPAQUE_FD_EXT, fd);
    GLuint bufs[2]; glGenBuffers(2, bufs);
    glBindBuffer(GL_COPY_READ_BUFFER, bufs[0]);
    glBufferStorageMem(GL_COPY_READ_BUFFER, n * 4, mo, 0);
    glBindBuffer(GL_COPY_WRITE_BUFFER, bufs[1]);
    glBufferData(GL_COPY_WRITE_BUFFER, n * 4, nullptr, GL_STREAM_READ);
    glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, 0, n * 4);
    const uint32_t *g = (const uint32_t *)glMapBufferRange(GL_COPY_WRITE_BUFFER, 0, n * 4, GL_MAP_READ_BIT);
    int bad = g ? 0 : n;
    for (uint32_t i = 0; g && i < n; i++) bad += g[i] != pat(i, 7, 0);
    if (g) glUnmapBuffer(GL_COPY_WRITE_BUFFER);
    GLenum e = glGetError();
    printf("BUFFER n=%u bad=%d glerr=0x%x\n", n, bad, e);
    glDeleteBuffers(2, bufs);
    vkDestroyBuffer(dev, b, nullptr); vkFreeMemory(dev, m, nullptr);
    return bad || e;
}

static int test_image(uint32_t w, uint32_t h, uint32_t levels, bool dedicated) {
    VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.pNext = &ext; ci.imageType = VK_IMAGE_TYPE_2D; ci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ci.extent = {w, h, 1}; ci.mipLevels = levels; ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VkImage img; VK(vkCreateImage(dev, &ci, nullptr, &img));
    VkMemoryRequirements req; vkGetImageMemoryRequirements(dev, img, &req);
    VkDeviceMemory m = alloc(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, true, dedicated ? img : VK_NULL_HANDLE);
    VK(vkBindImageMemory(dev, img, m, 0));

    VkDeviceSize total = 0;
    for (uint32_t l = 0; l < levels; l++) total += 4ull * std::max(1u, w >> l) * std::max(1u, h >> l);
    HostBuf st = hostbuf(total);
    std::vector<VkBufferImageCopy> regions;
    VkDeviceSize off = 0;
    for (uint32_t l = 0; l < levels; l++) {
        uint32_t lw = std::max(1u, w >> l), lh = std::max(1u, h >> l);
        uint32_t *p = (uint32_t *)((char *)st.p + off);
        for (uint32_t y = 0; y < lh; y++) for (uint32_t x = 0; x < lw; x++) p[y * lw + x] = pat(x, y, l);
        VkBufferImageCopy r{}; r.bufferOffset = off; r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1};
        r.imageExtent = {lw, lh, 1}; regions.push_back(r); off += 4ull * lw * lh;
    }
    VkCommandBuffer cb = begin();
    barrier(cb, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels);
    vkCmdCopyBufferToImage(cb, st.b, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, regions.size(), regions.data());
    barrier(cb, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, levels);
    submit(cb);

    int fd = export_fd(m);
    GLuint mo; glCreateMemoryObjects(1, &mo);
    GLint ded = dedicated; glMemoryObjectParameteriv(mo, GL_DEDICATED_MEMORY_OBJECT_EXT, &ded);
    glImportMemoryFd(mo, req.size, GL_HANDLE_TYPE_OPAQUE_FD_EXT, fd);
    GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_TILING_EXT, GL_OPTIMAL_TILING_EXT);
    glTexStorageMem2D(GL_TEXTURE_2D, levels, GL_RGBA8, w, h, mo, 0);
    GLuint fb; glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb);
    int bad = 0, first = -1;
    for (uint32_t l = 0; l < levels; l++) {
        uint32_t lw = std::max(1u, w >> l), lh = std::max(1u, h >> l);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, l);
        std::vector<uint32_t> px(lw * lh, 0);
        glReadPixels(0, 0, lw, lh, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        for (uint32_t y = 0; y < lh; y++) for (uint32_t x = 0; x < lw; x++)
            if (px[y * lw + x] != pat(x, y, l)) { bad++; if (first < 0) first = l; }
    }
    // GL writes level 0; Vulkan reads it back.
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glClearColor(1.0f, 0.0f, 1.0f, 0.0f); glClear(GL_COLOR_BUFFER_BIT); glFinish();
    memset(st.p, 0, total);
    cb = begin();
    VkBufferImageCopy r = regions[0];
    vkCmdCopyImageToBuffer(cb, img, VK_IMAGE_LAYOUT_GENERAL, st.b, 1, &r);
    submit(cb);
    int back = 0; const uint32_t *p = (const uint32_t *)st.p;
    for (uint32_t i = 0; i < w * h; i++) back += p[i] != 0x00ff00ffu;
    GLenum e = glGetError();
    printf("IMAGE %ux%u levels=%u dedicated=%d size=%llu gl_read_bad=%d first_bad_level=%d vk_read_bad=%d glerr=0x%x\n",
           w, h, levels, dedicated, (unsigned long long)req.size, bad, first, back, e);
    glDeleteFramebuffers(1, &fb); glDeleteTextures(1, &tex);
    freehost(st); vkDestroyImage(dev, img, nullptr); vkFreeMemory(dev, m, nullptr);
    return bad || back || e;
}

int main() {
    // Vulkan
    const char *iext[] = {VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME};
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ic.pApplicationInfo = &app;
    ic.enabledExtensionCount = 2; ic.ppEnabledExtensionNames = iext;
    VkInstance inst; VK(vkCreateInstance(&ic, nullptr, &inst));
    uint32_t n = 1; VK(vkEnumeratePhysicalDevices(inst, &n, &pd) == VK_INCOMPLETE ? VK_SUCCESS : VK_SUCCESS);
    VkPhysicalDeviceIDProperties idp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2}; p2.pNext = &idp;
    vkGetPhysicalDeviceProperties2(pd, &p2);
    float prio = 1; VkDeviceQueueCreateInfo qc{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qc.queueCount = 1; qc.pQueuePriorities = &prio;
    const char *dext[] = {VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME, VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME};
    VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; dc.queueCreateInfoCount = 1; dc.pQueueCreateInfos = &qc;
    dc.enabledExtensionCount = 2; dc.ppEnabledExtensionNames = dext;
    VK(vkCreateDevice(pd, &dc, nullptr, &dev)); vkGetDeviceQueue(dev, 0, 0, &q);
    VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pc.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; VK(vkCreateCommandPool(dev, &pc, nullptr, &pool));
    getFd = (PFN_vkGetMemoryFdKHR)vkGetDeviceProcAddr(dev, "vkGetMemoryFdKHR");

    // GL ES 3.2, surfaceless
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (!eglInitialize(d, nullptr, nullptr)) { printf("FAIL eglInitialize\n"); return 2; }
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
    EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
    if (!c || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { printf("FAIL context\n"); return 2; }
    const char *ext = (const char *)glGetString(GL_EXTENSIONS);
    bool has = strstr(ext, "GL_EXT_memory_object_fd") && strstr(ext, "GL_EXT_memory_object ");
    // UUIDs must match for the import to be legal.
    PFNGLGETUNSIGNEDBYTEVEXTPROC getUb = (PFNGLGETUNSIGNEDBYTEVEXTPROC)eglGetProcAddress("glGetUnsignedBytevEXT");
    PFNGLGETUNSIGNEDBYTEI_VEXTPROC getUbi = (PFNGLGETUNSIGNEDBYTEI_VEXTPROC)eglGetProcAddress("glGetUnsignedBytei_vEXT");
    unsigned char du[GL_UUID_SIZE_EXT] = {}, dv[GL_UUID_SIZE_EXT] = {};
    if (getUb) getUb(GL_DRIVER_UUID_EXT, du);
    if (getUbi) getUbi(GL_DEVICE_UUID_EXT, 0, dv);
    bool uuid = !memcmp(du, idp.driverUUID, 16) && !memcmp(dv, idp.deviceUUID, 16);
    printf("EXT memory_object_fd=%d driver_uuid_match=%d device_uuid_match=%d renderer=%s\n", has,
           !memcmp(du, idp.driverUUID, 16), !memcmp(dv, idp.deviceUUID, 16), glGetString(GL_RENDERER));
    if (!has) { printf("RESULT memobj fail=1 (extension missing)\n"); return 1; }
    glCreateMemoryObjects = (PFNGLCREATEMEMORYOBJECTSEXTPROC)eglGetProcAddress("glCreateMemoryObjectsEXT");
    glImportMemoryFd = (PFNGLIMPORTMEMORYFDEXTPROC)eglGetProcAddress("glImportMemoryFdEXT");
    glTexStorageMem2D = (PFNGLTEXSTORAGEMEM2DEXTPROC)eglGetProcAddress("glTexStorageMem2DEXT");
    glBufferStorageMem = (PFNGLBUFFERSTORAGEMEMEXTPROC)eglGetProcAddress("glBufferStorageMemEXT");
    glMemoryObjectParameteriv = (PFNGLMEMORYOBJECTPARAMETERIVEXTPROC)eglGetProcAddress("glMemoryObjectParameterivEXT");

    int fail = test_buffer();
    const uint32_t sizes[][3] = {{64, 64, 1}, {256, 256, 9}, {100, 37, 7}, {8, 8, 4}, {1000, 3, 1}, {33, 129, 8}};
    for (auto &s : sizes) for (int ded = 0; ded < 2; ded++) fail += test_image(s[0], s[1], s[2], ded);
    printf("RESULT memobj fail=%d uuid=%d\n", fail, uuid);
    return fail ? 1 : 0;
}
