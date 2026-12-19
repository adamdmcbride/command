/* Inert DRM and Mesa collaborators. The probe and allocator come from the
 * pinned sources. */
#include <errno.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <assert.h>
#include <string.h>
#define DRM_COMMAND_BASE 0x40u
#define DRM_IOWR(n, t) (0xc0006400u | (sizeof(t) << 16) | (n))
#define DRM_IOCTL_V3D_GET_PARAM 1
#define DRM_IOCTL_V3D_CREATE_BO 2
#define DRM_IOCTL_GEM_CLOSE 3
typedef uint32_t __u32;
typedef uint64_t __u64;
#include "wire.inc"
_Static_assert(DRM_V3D_PARAM_SUPPORTS_TFU_CCOL == 17, "no CCOL collision");
_Static_assert(DRM_V3D_PARAM_SUPPORTS_VM_BIND == 0x434d0001, "private cap");
_Static_assert(DRM_V3D_CREATE_BO_DEFER_BIND == 1u, "defer");
struct drm_gem_close {
   uint32_t handle, pad;
};
struct phy {
   bool is_shim;
   struct {
      int ver;
   } devinfo;
};
// Real two-list removal, bo_free and zero-timeout wait are in cache.inc.
struct list_head {
   struct list_head *prev, *next;
};
struct v3dv_bo_cache {
   int lock;
   unsigned cache_count, cache_size;
   struct list_head time_list, sizes;
};
static void list_del(struct list_head *p) {
   p->next->prev = p->prev;
   p->prev->next = p->next;
}
#define entry(t, p, m) ((t *)((char *)(p) - offsetof(t, m)))
#define list_for_each_entry_safe(t, v, h, m)                                   \
   for (t *v = (h)->next == (h) ? NULL : entry(t, (h)->next, m), *next = NULL; \
        v && (next = v->m.next == (h) ? NULL : entry(t, v->m.next, m), 1);     \
        v = next)
static int locked;
static void mtx_lock(int *p) {
   assert(!*p && !locked);
   *p = locked = 1;
}
static void mtx_unlock(int *p) {
   assert(*p && locked);
   *p = locked = 0;
}
#define p_atomic_read(p) (*(p))
#define MESA_TRACE_FUNC() ((void)0)
#define DRM_IOCTL_V3D_WAIT_BO 4
struct v3dv_device {
   struct v3dv_bo_cache bo_cache;
   struct phy *pdevice;
#include "device.inc"
   uint32_t bo_report_id, bo_count, bo_size;
};
static const char *req;
static uint64_t cap, va;
static int caperr, createfail, binderr, corrupt, closed, err, expected, probes,
    creates, binds, evicts;
static bool cached;
#define mesa_loge(...) (++err)
#define mesa_logi(...) ((void)0)
static const char *retry_opt;
static const char *os_get_option(const char *s) {
   if (!strcmp(s, "V3DV_COMMAND_VM_BIND_RETRY"))
      return retry_opt;
   assert(!strcmp(s, "V3DV_COMMAND_VM_BIND"));
   return req;
}
static int bind_errno, failures, fail_recreate, fail_close, polls, cache_closes,
    unmaps;
static uint32_t current;
static bool pressure_test;

#define list_is_empty(x) (!cached)
#define bo_cache_free_all(x, y) (cached = false, evicts++)

static int v3d_ioctl(int, unsigned long, void *);

_Static_assert(DRM_IOCTL_V3D_VM_BIND == 0xc010644e, "wire");
_Static_assert(sizeof(struct drm_v3d_vm_bind) == 16 &&
                   offsetof(struct drm_v3d_vm_bind, offset) == 8,
               "layout");
static int v3d_ioctl(int fd, unsigned long op, void *a) {
   assert(fd == 77 || (fd == 88 && op == DRM_IOCTL_V3D_GET_PARAM));
   if (op == DRM_IOCTL_V3D_GET_PARAM) {
      struct drm_v3d_get_param *p = a;
      assert(p->param == 0x434d0001 && !p->pad && !p->value);
      probes++;
      p->value = cap;
      return caperr;
   }
   if (op == DRM_IOCTL_V3D_CREATE_BO) {
      struct drm_v3d_create_bo *p = a;
      assert(p->flags == (unsigned)expected && !p->offset && !p->handle &&
             p->size == 8192);
      creates++;
      assert(!locked);
      current = p->handle = pressure_test ? 40 + creates : 41;
      if (fail_recreate && creates == 2) {
         errno = ENOMEM;
         return -1;
      }
      p->offset = (!expected || corrupt == 1) ? 4096 : 0;
      if (createfail > 0) {
         createfail--;
         return -1;
      }
      return 0;
   }
   if (op == DRM_IOCTL_V3D_WAIT_BO) {
      struct drm_v3d_wait_bo *w = a;
      assert(locked && !w->timeout_ns && !w->pad);
      polls++;
      if (w->handle == 102 || w->handle == 103) {
         errno = w->handle == 102 ? ETIME : EIO;
         return -1;
      }
      assert(w->handle == 101 || w->handle == 104);
      return 0;
   }
   if (op == DRM_IOCTL_GEM_CLOSE) {
      struct drm_gem_close *p = a;
      assert(!p->pad);
      errno = EIO; // Deliberately clobber the original errno on close.
      if (locked) {
         assert(p->handle == 101 || p->handle == 104);
         cache_closes++;
         return fail_close == (int)p->handle ? -1 : 0;
      }
      assert(p->handle == current);
      closed++;
      return fail_close == (int)p->handle ? -1 : 0;
   }
   assert(op == DRM_IOCTL_V3D_VM_BIND);
   struct drm_v3d_vm_bind *b = a;
   assert(b->handle == current && !b->flags && !b->offset);
   assert(!locked);
   binds++;
   if (binds <= failures) {
      errno = bind_errno;
      return -1;
   }
   b->offset = va;
   if (corrupt == 2)
      b->handle = 53;
   if (corrupt == 3)
      b->flags = 9;
   return binderr;
}
static void init(struct v3dv_device *device) {
#include "probe.inc"
}
#define VK_SUCCESS 0
#define VK_ERROR_OUT_OF_DEVICE_MEMORY -2
static int ok_reports, fail_reports, lookups;
#define vk_device_memory_report_emit(d, result, ...)                           \
   ((result) == 0 ? ok_reports++ : fail_reports++)
#define align(x, y) (((x) + ((y) - 1)) & ~((y) - 1))
#define p_atomic_inc_return(x) (++*(x))
#define bo_dump_stats(x) ((void)0)
static const bool dump_stats = false;
typedef int VkObjectType;

struct v3dv_bo {
   uint64_t report_id, report_obj_handle;
   int report_obj_type;
   uint32_t handle, size, offset;
   struct list_head time_list, size_list;
   bool is_private, is_import, is_self_import;
   int refcnt;
   void *map;
   const char *name;
};
static struct v3dv_bo slot;
static bool hit;
static struct v3dv_bo *bo_from_cache(struct v3dv_device *d, uint32_t size,
                                     const char *name) {
   assert(d->fd == 77 && size == 8192 && name);
   return hit ? &slot : NULL;
}
static struct v3dv_bo *v3dv_device_lookup_bo(struct v3dv_device *d,
                                             uint32_t h) {
   assert(h == current && d->fd == 77);
   lookups++;
   slot = (struct v3dv_bo){0};
   return &slot;
}
static void v3dv_bo_init(struct v3dv_bo *b, uint32_t h, uint32_t sz,
                         uint32_t offset, const char *name, uint64_t id, int t,
                         uint64_t obj, bool priv) {
   assert(h == current && name);
   assert(priv || id == 41);
   *b = (struct v3dv_bo){.report_id = id,
                         .report_obj_handle = obj,
                         .report_obj_type = t,
                         .handle = h,
                         .size = sz,
                         .offset = offset,
                         .is_private = priv};
}
static void v3dv_bo_unmap(struct v3dv_device *d, struct v3dv_bo *b) {
   assert(locked && d->fd == 77 && b->map);
   unmaps++;
}
#include "cache.inc"
#include "allocator.inc"
static struct v3dv_bo *allocate(struct v3dv_device *device, bool priv) {
   unsigned before = device->bo_count;
   struct v3dv_bo *bo = v3dv_bo_alloc(device, 4097, "test", priv, 6, 8);
   if (bo) {
      assert(bo == &slot && bo->size == 8192 &&
             bo->offset == (expected ? va : 4096));
      assert(device->bo_count == before + 1);
   } else {
      assert(device->bo_count == before && lookups == (int)before);
   }
   assert(device->bo_size == 8192 * device->bo_count);
   return bo;
}
#if !USE_V3D_SIMULATOR
static void append_node(struct list_head *h, struct list_head *v) {
   v->prev = h->prev;
   v->next = h;
   h->prev->next = v;
   h->prev = v;
}
static unsigned count_list(struct list_head *h) {
   unsigned n = 0;
   for (struct list_head *p = h->next; p != h; p = p->next) {
      assert(p->prev->next == p && p->next->prev == p && n < 8);
      n++;
   }
   assert(h->prev->next == h && h->next->prev == h);
   return n;
}
static void trial(const char *opt, int error, int times, int close_error,
                  bool recreate, bool busy_only, int expected_polls,
                  int removed, int attempts, bool success) {
   struct v3dv_device d = {.fd = 77, .command_defer_bind = true};
   struct v3dv_bo_cache *c = &d.bo_cache;
   struct v3dv_bo pool[8] = {0};
   c->time_list.next = c->time_list.prev = &c->time_list;
   c->sizes.next = c->sizes.prev = &c->sizes;
   for (int i = 0; i < 8; i++) {
      struct v3dv_bo *b = &pool[i];
      b->handle = 101 + i;
      b->size = 4096;
      b->is_private = i != 4;
      b->is_import = i == 5;
      b->is_self_import = i == 6;
      b->refcnt = i == 7 || (busy_only && (i == 0 || i == 3));
      if (i == 0)
         b->map = b;
      append_node(&c->time_list, &b->time_list);
      append_node(&c->sizes, &b->size_list);
   }
   d.bo_count = c->cache_count = 8;
   d.bo_size = c->cache_size = 8 * 4096;
   cached = true;
   pressure_test = true;
   retry_opt = opt;
   failures = times;
   bind_errno = error;
   fail_close = close_error;
   fail_recreate = recreate;
   binderr = creates = binds = evicts = closed = polls = cache_closes = unmaps =
       lookups = fail_reports = ok_reports = 0;
   // A malformed success must not turn stale errno into a pressure retry.
   corrupt = times ? 0 : 3;
   errno = ENOSPC;
   struct v3dv_bo *result = v3dv_bo_alloc(&d, 4097, "pressure", true, 6, 8);
   assert(!!result == success && !locked && !evicts);
   assert(creates == attempts && binds == attempts - recreate);
   assert(closed == binds - success && polls == expected_polls);
   assert(cache_closes == removed && unmaps == (removed > 0));
   assert(lookups == success && ok_reports == success &&
          fail_reports == !success);
   assert(c->cache_count == 8u - removed &&
          c->cache_size == c->cache_count * 4096);
   assert(d.bo_count == c->cache_count + success &&
          d.bo_size == c->cache_size + 8192 * success);
   assert(count_list(&c->time_list) == c->cache_count &&
          count_list(&c->sizes) == c->cache_count);
   for (unsigned i = 0; i < 8; i++) {
      bool gone = (removed && !i) || (removed == 2 && i == 3);
      assert(pool[i].handle == (gone ? 0 : 101 + i));
   }
   if (success)
      assert(result->handle == 42 && result->offset == va &&
             d.bo_report_id == 1);
}
static void pressure_cases(void) {
   trial(NULL, ENOMEM, 1, 0, false, false, 0, 0, 1, false);
   trial("yes", ENOSPC, 1, 0, false, false, 0, 0, 1, false);
   int errors[] = {EINVAL, EALREADY, EIO,   ENODEV,
                   ENOENT, EFAULT,   ETIME, EAGAIN};
   for (unsigned i = 0; i < sizeof(errors) / sizeof(errors[0]); i++)
      trial("1", errors[i], 1, 0, false, false, 0, 0, 1, false);
   trial("1", 0, 0, 0, false, false, 0, 0, 1, false);
   trial("1", ENOMEM, 1, 41, false, false, 0, 0, 1, false);
   trial("1", ENOMEM, 1, 101, false, false, 1, 1, 1, false);
   trial("1", ENOSPC, 1, 104, false, false, 4, 2, 1, false);
   trial("1", ENOMEM, 1, 0, false, true, 2, 0, 1, false);
   trial("1", ENOSPC, 1, 0, false, false, 4, 2, 2, true);
   trial("1", ENOMEM, 1, 0, false, false, 4, 2, 2, true);
   trial("1", ENOSPC, 2, 0, false, false, 4, 2, 2, false);
   trial("1", ENOMEM, 1, 0, true, false, 4, 2, 2, false);
   puts("PASS 19 pressure cases including locked idle poll, both lists, close "
        "failures, retry cap and publication");
}

#endif
int main(void) {
   struct phy p = {false, {71}};
   struct v3dv_device d = {.pdevice = &p, .fd = 77};
   cap = 1;
   init(&d);
   assert(!d.command_defer_bind && !probes);
   req = "yes";
   init(&d);
   assert(!d.command_defer_bind && !probes);
   req = "1";
   p.is_shim = true;
   init(&d);
   assert(!d.command_defer_bind && !probes);
   p.is_shim = false;
   p.devinfo.ver = 42;
   init(&d);
   assert(!d.command_defer_bind && !probes);
   p.devinfo.ver = 71;
   caperr = -1;
   init(&d);
   assert(!d.command_defer_bind);
   assert(allocate(&d, true) && !binds);
   caperr = 0;
   cap = 0;
   init(&d);
   assert(!d.command_defer_bind);
   cap = 2;
   init(&d);
   assert(!d.command_defer_bind);
   cap = 1;
   init(&d);
#if USE_V3D_SIMULATOR
   assert(!d.command_defer_bind && !probes);
   puts("PASS simulator stays legacy");
   return 0;
#else
   assert(d.command_defer_bind && probes == 4);
   struct v3dv_device d2 = {
       .pdevice = &p, .fd = 88, .command_defer_bind = true};
   cap = 0;
   init(&d2);
   assert(!d2.command_defer_bind && d.command_defer_bind && probes == 5);
   assert(allocate(&d, false) && !binds);
   expected = 1;
   va = 8192;
   assert(allocate(&d, true) && binds == 1 && !closed);
   // Cached private BO keeps its bound VA and receives a new report ID.
   uint64_t id = slot.report_id;
   hit = true;
   assert(v3dv_bo_alloc(&d, 4097, "cache", true, 6, 9) == &slot);
   assert(slot.report_id != id && slot.report_obj_handle == 9 &&
          slot.offset == va);
   assert(creates == 3 && binds == 1 && lookups == 3 && d.bo_count == 3 &&
          ok_reports == 4);
   hit = false;

   cached = true;
   createfail = 1;
   assert(allocate(&d, true) && binds == 2 && creates == 5 && evicts == 1);
   createfail = 1;
   assert(!allocate(&d, true) && binds == 2 && !closed);
   cached = true;
   binderr = -1;
   assert(!allocate(&d, true) && closed == 1 && evicts == 1 && creates == 7);
   binderr = 0;
   uint64_t bad[] = {0, 1, 4097, 0x100000000ull, 0xfffff000ull};
   for (int i = 0; i < 5; i++) {
      va = bad[i];
      assert(!allocate(&d, true) && closed == 2 + i);
   }
   va = 0xffffe000ull;
   assert(allocate(&d, true));
   for (corrupt = 1; corrupt <= 3; corrupt++)
      assert(!allocate(&d, true) && closed == 6 + corrupt);
   assert(fail_reports == 10 && evicts == 1 && probes == 5);
   printf("PASS two fds cap=5 create=%d bind=%d unpublished_close=%d OOM=%d "
          "cache_retries=%d\n",
          creates, binds, closed, fail_reports, evicts);
   pressure_cases();
   return 0;
#endif
}
