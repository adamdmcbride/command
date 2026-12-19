// Optional diskless guest only. No Vulkan setup, submissions, or hardware.
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <time.h>
#include "v3d_drm.h"
#if defined(NDEBUG) || !defined(__aarch64__)
#error requires active assertions on aarch64
#endif
#define NODE "/dev/dri/renderD128"
#define DESC "QEMU V3D GPUVM UAPI test"
static int retry_queries;
static const char *os_get_option(const char *key) {
   if (!strcmp(key, "V3DV_COMMAND_VM_BIND_RETRY"))
      retry_queries++;
   return getenv(key);
}
#define mesa_loge(...) fprintf(stderr, __VA_ARGS__)
#define mesa_logi(...) ((void)0)
static int v3d_ioctl(int, unsigned long, void *);
#include "types.inc"

struct check {
   uint32_t handle, va, offset, size;
};
#define PAGES DRM_IOW(DRM_COMMAND_BASE + 0x3f, struct check)
static struct check retired;
static int probes, creates, binds, closes, enospc;
enum { PAGE = 4096, IDLE = 8 << 20, REQUEST = 9 << 20, LIMIT = 16 << 20 };
static uint32_t current, idle_handle, sentinel_handle;
static int waits, evicted;
static bool pressure;

static int v3d_ioctl(int fd, unsigned long op, void *p) {
   assert(op == DRM_IOCTL_V3D_GET_PARAM || op == DRM_IOCTL_V3D_CREATE_BO ||
          op == DRM_IOCTL_V3D_VM_BIND || op == DRM_IOCTL_GEM_CLOSE ||
          op == DRM_IOCTL_V3D_WAIT_BO);
   if (op == DRM_IOCTL_V3D_WAIT_BO) {
      const struct drm_v3d_wait_bo *w = p;
      assert(locked && pressure && creates == 14 && closes == 12 && !current);
      assert(!waits && w->handle == idle_handle && !w->timeout_ns && !w->pad);
   }
   int rc = ioctl(fd, op, p);
   int e = errno;
   if (op == DRM_IOCTL_V3D_WAIT_BO) {
      assert(rc == 0);
      waits++;
   } else if (op == DRM_IOCTL_V3D_GET_PARAM) {
      assert(!rc && ((struct drm_v3d_get_param *)p)->value == 1);
      probes++;
   } else if (op == DRM_IOCTL_V3D_CREATE_BO) {
      struct drm_v3d_create_bo *b = p;
      assert(!rc && b->handle && !current);
      assert(b->flags == (creates ? DRM_V3D_CREATE_BO_DEFER_BIND : 0));
      assert(!!b->offset == !creates);
      if (pressure) {
         assert(b->size == REQUEST && !locked && b->handle != sentinel_handle);
         if (creates == 13)
            assert(!waits && !evicted && b->handle != idle_handle);
         else
            assert(creates == 14 && waits == 1 && evicted == 1 && closes == 13);
      }
      current = b->handle;
      creates++;
   } else if (op == DRM_IOCTL_V3D_VM_BIND) {
      assert(((struct drm_v3d_vm_bind *)p)->handle == current);
      if (pressure)
         assert(creates == 14 ? rc == -1 && e == ENOSPC : !rc);
      binds++;
      if (rc) {
         assert(rc == -1 && e == ENOSPC);
         enospc++;
      }
   } else {
      uint32_t h = ((struct drm_gem_close *)p)->handle;
      assert(!rc && h);
      if (locked) {
         assert(pressure && waits == 1 && !evicted && h == idle_handle &&
                !current);
         assert(!ioctl(fd, PAGES, &retired));
         evicted++;
      } else if (pressure) {
         assert(h == current && creates == 14 && enospc == 2 && !waits);
      }
      struct drm_v3d_get_bo_offset q = {.handle = h};
      assert(ioctl(fd, DRM_IOCTL_V3D_GET_BO_OFFSET, &q) == -1 &&
             errno == ENOENT);
      closes++;
      current = 0;
   }
   errno = e;
   return rc;
}

#define list_is_empty(h) ((h)->next == (h))
#define bo_cache_free_all(d, l) abort()
#define v3dv_bo_unmap(d, b) abort()
#define list_first_entry(h, t, m) entry(t, (h)->next, m)
#define p_atomic_set(p, v) (*(p) = (v))
#define p_atomic_dec_zero(p) (--*(p) == 0)
#define reallocate_size_list(c, d, n) false
static void list_addtail(struct list_head *node, struct list_head *head) {
   node->prev = head->prev;
   node->next = head;
   head->prev->next = node;
   head->prev = node;
}
#undef vk_device_memory_report_emit
static int free_reports;
#define vk_device_memory_report_emit(d, r, alloc, imp, id, sz, t, obj, heap)   \
   do {                                                                        \
      (void)(obj);                                                             \
      if (!(alloc))                                                            \
         free_reports++;                                                       \
      else if ((r) == VK_SUCCESS)                                              \
         ok_reports++;                                                         \
      else                                                                     \
         fail_reports++;                                                       \
   } while (0)
static struct v3dv_bo *v3dv_device_lookup_bo(struct v3dv_device *d,
                                             uint32_t h) {
   assert(d->fd >= 0 && h == current);
   lookups++;
   for (unsigned i = 0; i < 3; i++)
      if (!slots[i].handle)
         return &slots[i];
   abort();
}
static void v3dv_bo_init(struct v3dv_bo *b, uint32_t h, uint32_t sz,
                         uint32_t va, const char *name, uint64_t id, int type,
                         uint64_t obj, bool priv) {
   assert(name && priv && h == current && va && id && type && obj);
   *b = (struct v3dv_bo){.handle = h,
                         .size = sz,
                         .offset = va,
                         .is_private = true,
                         .refcnt = 1,
                         .report_id = id,
                         .report_obj_handle = obj,
                         .name = name};
   current = 0;
}
#include "cache.inc"
#include "lifetime.inc"
#include "allocator.inc"

static int open_mock(void) {
   struct stat a, b;
   assert(!stat("/sys/class/drm/renderD128/device", &a));
   assert(!stat("/sys/devices/v3d-gpuvm-test", &b));
   assert(a.st_dev == b.st_dev && a.st_ino == b.st_ino);
   int fd = open(NODE, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
   assert(fd >= 0 && !fstat(fd, &a) && S_ISCHR(a.st_mode) &&
          a.st_rdev == makedev(226, 128));
   char name[32] = {0}, desc[80] = {0};
   struct drm_version v = {.name = name,
                           .name_len = sizeof(name) - 1,
                           .desc = desc,
                           .desc_len = sizeof(desc) - 1};
   assert(!ioctl(fd, DRM_IOCTL_VERSION, &v));
   assert(v.version_major == 3 && !v.version_minor && !v.version_patchlevel);
   assert(v.name_len == 8 && !strcmp(name, "v3d-mock"));
   assert(v.desc_len == sizeof(DESC) - 1 && !strcmp(desc, DESC));
   return fd;
}

static void round_trip(struct v3dv_device *d, int seed) {
   struct v3dv_bo *b = v3dv_bo_alloc(d, 4097, "guest", true, 1, 1);
   assert(b && b->size == 8192 && d->bo_count == 1 && d->bo_size == 8192);
   struct drm_v3d_get_bo_offset q = {.handle = b->handle};
   assert(!ioctl(d->fd, DRM_IOCTL_V3D_GET_BO_OFFSET, &q) &&
          q.offset == b->offset);
   struct check p = {b->handle, b->offset, 0, b->size};
   assert(!ioctl(d->fd, PAGES, &p));
   struct drm_v3d_mmap_bo m = {.handle = b->handle};
   assert(!ioctl(d->fd, DRM_IOCTL_V3D_MMAP_BO, &m));
   for (int pass = 0; pass < 2; pass++) {
      uint8_t *mem = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED,
                          d->fd, m.offset);
      assert(mem != MAP_FAILED);
      for (unsigned i = 0; i < b->size; i++) {
         uint8_t expected = (uint8_t)(seed + i);
         if (!pass)
            mem[i] = expected;
         else
            assert(mem[i] == expected);
      }
      assert(!munmap(mem, b->size));
   }
   assert(v3dv_bo_free(d, b, 0) && !d->bo_count && !d->bo_size);
   p.handle = 0;
   assert(!ioctl(d->fd, PAGES, &p));
}

struct control {
   uint32_t handle, op;
};
#define CONTROL DRM_IOW(DRM_COMMAND_BASE + 0x3e, struct control)
static void check_bo(int fd, const struct check *p) {
   struct drm_v3d_get_bo_offset q = {.handle = p->handle};
   assert(!ioctl(fd, DRM_IOCTL_V3D_GET_BO_OFFSET, &q) && q.offset == p->va);
   assert(!ioctl(fd, PAGES, p));
}
static void pressure_case(struct v3dv_device *d) {
   int fd = d->fd;
   struct v3dv_bo_cache *c = &d->bo_cache;
   struct v3dv_bo *live = v3dv_bo_alloc(d, PAGE, "sentinel", true, 1, 2);
   assert(live && live->size == PAGE);
   sentinel_handle = live->handle;
   struct check keep = {sentinel_handle, live->offset, 0, PAGE};
   check_bo(fd, &keep);
   struct control quiet = {0, 9};
   assert(ioctl(fd, CONTROL, &quiet) == -1 && errno == EBUSY);
   struct drm_v3d_mmap_bo m = {.handle = sentinel_handle};
   assert(!ioctl(fd, DRM_IOCTL_V3D_MMAP_BO, &m));
   volatile uint8_t *mem =
       mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, m.offset);
   assert(mem != MAP_FAILED);
   for (unsigned i = 0; i < PAGE; i++)
      mem[i] = (uint8_t)(i * 37 + 17);

   struct v3dv_bo *old = v3dv_bo_alloc(d, IDLE, "idle", true, 1, 3);
   assert(old && old != live && old->size == IDLE);
   idle_handle = old->handle;
   struct check idle = {idle_handle, old->offset, 0, IDLE};
   retired = (struct check){0, idle.va, 0, IDLE};
   check_bo(fd, &idle);
   static struct list_head sizes[IDLE / PAGE];
   c->size_list = sizes;
   c->size_list_size = IDLE / PAGE;
   for (unsigned i = 0; i < c->size_list_size; i++)
      sizes[i].prev = sizes[i].next = &sizes[i];
   c->max_cache_size = IDLE;
   assert(v3dv_bo_free(d, old, 0) && !old->refcnt && old->is_private);
   struct list_head *bucket = &sizes[IDLE / PAGE - 1];
   assert(c->time_list.next == &old->time_list &&
          bucket->next == &old->size_list);
   assert(c->cache_count == 1 && c->cache_size == IDLE && d->bo_count == 2);
   check_bo(fd, &idle);
   check_bo(fd, &keep);

   // 8+9 MiB exceeds the entire 16 MiB aperture. Both attempts are fresh.
   pressure = true;
   struct v3dv_bo *fresh = v3dv_bo_alloc(d, REQUEST, "retry", true, 1, 4);
   pressure = false;
   assert(fresh && fresh != live && fresh->size == REQUEST &&
          fresh->handle != sentinel_handle);
   struct check got = {fresh->handle, fresh->offset, 0, REQUEST};
   assert(got.va && got.va <= LIMIT - REQUEST && idle.va <= LIMIT - IDLE);
   assert(got.va < idle.va + IDLE && idle.va < got.va + REQUEST);
   assert(got.va >= keep.va + PAGE || keep.va >= got.va + REQUEST);
   assert(!locked && !c->cache_count && !c->cache_size);
   assert(list_is_empty(&c->time_list) && list_is_empty(bucket));
   assert(waits == 1 && evicted == 1 && enospc == 2 && retry_queries == 2);
   assert(creates == 15 && binds == 14 && closes == 13 && lookups == 13);
   assert(ok_reports == 13 && fail_reports == 1 && free_reports == 11);
   assert(d->bo_count == 2 && d->bo_size == PAGE + REQUEST);
   check_bo(fd, &got);
   check_bo(fd, &keep);
   for (unsigned i = 0; i < PAGE; i++)
      assert(mem[i] == (uint8_t)(i * 37 + 17));
   c->max_cache_size = 0;
   assert(v3dv_bo_free(d, fresh, 0));
   got.handle = 0;
   assert(!ioctl(fd, PAGES, &got));
   check_bo(fd, &keep);
   for (unsigned i = 0; i < PAGE; i++)
      assert(mem[i] == (uint8_t)(i * 37 + 17));
   assert(!munmap((void *)mem, PAGE));
   assert(v3dv_bo_free(d, live, 0));
   keep.handle = 0;
   assert(!ioctl(fd, PAGES, &keep));
   assert(closes == 15 && free_reports == 13 && !locked && !d->bo_count &&
          !d->bo_size);
   assert(!ioctl(fd, CONTROL, &quiet));
}

int main(int argc, char **argv) {
   assert(argc == 2 && !strcmp(argv[1], NODE) && sysconf(_SC_PAGESIZE) == 4096);
   struct phy phy = {.devinfo.ver = 71};
   struct v3dv_device d = {.fd = open_mock(), .pdevice = &phy};
   struct list_head *head = &d.bo_cache.time_list;
   head->prev = head->next = head;
   assert(!unsetenv("V3DV_COMMAND_VM_BIND"));
   assert(!setenv("V3DV_COMMAND_VM_BIND_RETRY", "1", 1));
   init(&d);
   assert(!d.command_defer_bind && !probes);
   round_trip(&d, 0);
   assert(!binds && closes == 1);
   assert(!setenv("V3DV_COMMAND_VM_BIND", "1", 1));
   init(&d);
   assert(d.command_defer_bind && probes == 1);
   for (int i = 1; i <= 8; i++)
      round_trip(&d, i);
   assert(!v3dv_bo_alloc(&d, 1u << 24, "pressure", true, 1, 1));
   assert(retry_queries == 1 && enospc == 1 && creates == 10 && binds == 9 &&
          closes == 10 && !current);
   assert(!d.bo_count && !d.bo_size && !locked && lookups == 9 &&
          fail_reports == 1);
   round_trip(&d, 9);
   assert(creates == 11 && binds == 10 && closes == 11 && lookups == 10 &&
          ok_reports == 10);
   pressure_case(&d);
   assert(!current && !d.bo_count && !d.bo_size && !close(d.fd));
   puts("PASS MESA_EVICT v3d-mock=3.0.0 legacy=1 deferred=8 enospc=2 "
        "recovery=1 wait=1 evicted=1 retry=1 sentinel=1 closes=15 quiet=1");
   return 0;
}
