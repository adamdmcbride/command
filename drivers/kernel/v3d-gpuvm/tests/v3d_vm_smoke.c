/* Linux userspace, build against matching exported DRM UAPI. No libdrm.
 * cc -std=c11 -Wall -Wextra -Werror -I"$UAPI/include" -pthread -DDRM_V3D_GPUVM=1 v3d_vm_smoke.c -o v3d_vm_smoke
 * No argument = refuse. Explicit render node only. No command submission.
 */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <drm/v3d_drm.h>
#ifndef DRM_V3D_GPUVM
#define DRM_V3D_GPUVM 0
#endif
#ifndef V3D_SMOKE_MOCK
#define V3D_SMOKE_MOCK 0
#endif
#ifndef V3D_FULL_RANGE_MOCK
#define V3D_FULL_RANGE_MOCK 0
#endif
#if V3D_FULL_RANGE_MOCK
#error v3 is bounded to a 16 MiB mock
#endif
#if V3D_SMOKE_MOCK
#define EXPECT_DRIVER "v3d-mock"
#define MOCK_DESC "QEMU V3D GPUVM UAPI test"
#else
#define EXPECT_DRIVER "v3d"
#endif
#if DRM_V3D_GPUVM
_Static_assert(DRM_V3D_PARAM_SUPPORTS_VM_BIND == 0x434d0001, "wrong capability");
_Static_assert(DRM_V3D_VM_BIND == 0x0e, "wrong command");
_Static_assert(DRM_V3D_CREATE_BO_DEFER_BIND == (1u << 0), "wrong defer flag");
_Static_assert(sizeof(struct drm_v3d_vm_bind)==16 &&
               offsetof(struct drm_v3d_vm_bind,handle)==0 &&
               offsetof(struct drm_v3d_vm_bind,flags)==4 &&
               offsetof(struct drm_v3d_vm_bind,offset)==8, "wrong bind layout");
_Static_assert(DRM_IOCTL_V3D_VM_BIND ==
               DRM_IOWR(DRM_COMMAND_BASE+0x0e,struct drm_v3d_vm_bind), "wrong ioctl");
#endif
_Static_assert(sizeof(off_t)>=8 && sizeof(struct drm_v3d_create_bo)==16 &&
               sizeof(struct drm_v3d_get_bo_offset)==8, "legacy ABI");
enum { BYTES=65536, ROUNDS=32 };
static int round_id;
static const char *phase="identity";
static void fail(const char *op, int e) {
    fprintf(stderr,"FAIL round=%d phase=%s %s errno=%d %s\n",
            round_id,phase,op,e,e?strerror(e):"contract mismatch");
    exit(EXIT_FAILURE);
}
#define REQUIRE(x) do { if (!(x)) fail(#x,0); } while (0)
static void check_io(int fd,unsigned long request,void *arg,int expected,const char *name) {
    int rc=ioctl(fd,request,arg);
    int e=rc<0?errno:0;
    if (rc!=(expected?-1:0) || e!=expected) {
        fprintf(stderr,"request=%s expected_errno=%d actual_rc=%d\n",name,expected,rc);
        fail(name,e);
    }
}
#define IO(fd,cmd,arg,e) check_io(fd,DRM_IOCTL_##cmd,&(arg),e,#cmd)
static int open_v3d(const char *path) {
    int fd=open(path,O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0) fail("open",errno);
    struct stat st;
    if(fstat(fd,&st)) fail("fstat",errno);
    REQUIRE(S_ISCHR(st.st_mode));
    char name[32]={0};
    struct drm_version ver={.name=name,.name_len=sizeof(name)-1};
#if V3D_SMOKE_MOCK
    char desc[80]={0};
    ver.desc=desc; ver.desc_len=sizeof(desc)-1;
#endif
    IO(fd,VERSION,ver,0);
#if V3D_SMOKE_MOCK
    REQUIRE(ver.version_major==3 && ver.version_minor==0);
    REQUIRE(ver.desc_len==sizeof(MOCK_DESC)-1 && !strcmp(desc,MOCK_DESC));
#endif
    REQUIRE(ver.name_len==sizeof(EXPECT_DRIVER)-1 && !strcmp(name,EXPECT_DRIVER));
#if DRM_V3D_GPUVM
    phase="capability";
    struct drm_v3d_get_param param={.param=DRM_V3D_PARAM_SUPPORTS_VM_BIND};
    IO(fd,V3D_GET_PARAM,param,0);
    REQUIRE(param.value==1);
#endif
    return fd;
}
#if V3D_SMOKE_MOCK && DRM_V3D_GPUVM
/* Only 03's private QEMU mock implements this page-table comparison. */
struct mock_check { __u32 handle,va,offset,size; };
#define DRM_IOCTL_V3D_MOCK_CHECK DRM_IOW(DRM_COMMAND_BASE+0x3f,struct mock_check)
static void pages(int fd,uint32_t h,uint32_t va) {
    struct mock_check m={.handle=h,.va=va,.size=BYTES};
    IO(fd,V3D_MOCK_CHECK,m,0);
}
#else
#define pages(fd,h,va) ((void)0)
#endif
static void finish(int fd) {
    if(close(fd)) fail("close",errno);
}
static void release(int fd,uint32_t handle) {
    struct drm_gem_close c={.handle=handle};
    IO(fd,GEM_CLOSE,c,0);
    struct drm_v3d_get_bo_offset q={.handle=handle};
    IO(fd,V3D_GET_BO_OFFSET,q,ENOENT);
}
static uint32_t get_va(int fd,uint32_t handle,int e) {
    struct drm_v3d_get_bo_offset q={.handle=handle};
    IO(fd,V3D_GET_BO_OFFSET,q,e);
    if(!e) REQUIRE(q.offset && !(q.offset&4095u));
    return q.offset;
}
static volatile uint8_t *mapping(int fd,uint32_t h) {
    struct drm_v3d_mmap_bo m={.handle=h};
    IO(fd,V3D_MMAP_BO,m,0);
    REQUIRE(m.offset<=INT64_MAX);
    void *p=mmap(NULL,BYTES,PROT_READ|PROT_WRITE,MAP_SHARED,fd,(off_t)m.offset);
    if(p==MAP_FAILED) fail("mmap",errno);
    return p;
}
static void drop(volatile uint8_t *p) {
    if(munmap((void *)p,BYTES)) fail("munmap",errno);
}
static void bytes(volatile uint8_t *p,unsigned seed,int write_data) {
    for(unsigned i=0;i<BYTES;i++) {
        uint8_t b=(uint8_t)((i*37u)^(i>>8)^(seed*73u));
        if(write_data) p[i]=b;
        if(p[i]!=b) {fprintf(stderr,"byte=%u\n",i);fail("CPU bytes",0);}
    }
}
static struct drm_v3d_create_bo create(int fd,uint32_t flags) {
    struct drm_v3d_create_bo c={.size=BYTES,.flags=flags};
    IO(fd,V3D_CREATE_BO,c,0);
    REQUIRE(c.handle!=0);
    return c;
}
#if DRM_V3D_GPUVM
static uint64_t bind_vm(int fd,uint32_t h,uint32_t flags,uint64_t offset,int e) {
    struct drm_v3d_vm_bind b={.handle=h,.flags=flags,.offset=offset};
    IO(fd,V3D_VM_BIND,b,e);
    if(!e) REQUIRE(b.offset && b.offset<=UINT32_MAX && !(b.offset&4095u));
    return b.offset;
}
static void deferred(int fd,uint32_t legacy_va,unsigned seed) {
    phase="deferred";
    (void)bind_vm(fd,0,0,0,ENOENT);
    struct drm_v3d_create_bo bad={.size=BYTES,.flags=DRM_V3D_CREATE_BO_DEFER_BIND|2u};
    IO(fd,V3D_CREATE_BO,bad,EINVAL);
    struct drm_v3d_create_bo c=create(fd,DRM_V3D_CREATE_BO_DEFER_BIND);
    REQUIRE(c.offset==0);
    (void)get_va(fd,c.handle,ENXIO);
    volatile uint8_t *p=mapping(fd,c.handle);
    bytes(p,seed,1);
    (void)bind_vm(fd,c.handle,1,0,EINVAL);
    (void)get_va(fd,c.handle,ENXIO);
    (void)bind_vm(fd,c.handle,0,4096,EINVAL);
    (void)get_va(fd,c.handle,ENXIO);
    bytes(p,seed,0);
    if(round_id%4==0) { release(fd,c.handle); bytes(p,seed,0); drop(p); return; }
    if(round_id%4==1) { drop(p); p=NULL; }
    phase="bind";
    uint64_t va=bind_vm(fd,c.handle,0,0,0);
    REQUIRE(va+BYTES<=legacy_va || (uint64_t)legacy_va+BYTES<=va);
    REQUIRE(va==get_va(fd,c.handle,0));
    pages(fd,c.handle,(uint32_t)va);
    if(p) bytes(p,seed,0);
    volatile uint8_t *q=mapping(fd,c.handle);
    bytes(q,seed,0);
    bytes(q,seed+1,1);
    (void)bind_vm(fd,c.handle,0,0,EALREADY);
    REQUIRE(va==get_va(fd,c.handle,0));
    pages(fd,c.handle,(uint32_t)va);
    bytes(q,seed+1,0);
    if(p) {bytes(p,seed+1,0);drop(p);}
    if(round_id%4==2) {release(fd,c.handle);bytes(q,seed+1,0);drop(q);}
    else {drop(q);release(fd,c.handle);}
    (void)bind_vm(fd,c.handle,0,0,ENOENT);
    pages(fd,0,(uint32_t)va);
}
#endif
#if DRM_V3D_GPUVM
#include <pthread.h>
enum { WORKERS=4, RACES=8 };
struct competitor {
    int fd, rc, error;
    struct drm_v3d_vm_bind arg;
    pthread_barrier_t *start;
};
static void sync_threads(pthread_barrier_t *barrier) {
    int e=pthread_barrier_wait(barrier);
    if(e!=0 && e!=PTHREAD_BARRIER_SERIAL_THREAD) _Exit(2);
}
static void *attempt(void *data) {
    struct competitor *c=data;
    sync_threads(c->start);
    c->rc=ioctl(c->fd,DRM_IOCTL_V3D_VM_BIND,&c->arg);
    c->error=c->rc<0?errno:0;
    return NULL;
}
static void concurrent(int fd,uint32_t sentinel) {
    phase="concurrent one-shot";
    struct drm_v3d_create_bo c=create(fd,DRM_V3D_CREATE_BO_DEFER_BIND);
    REQUIRE(!c.offset);
    volatile uint8_t *p=mapping(fd,c.handle);
    bytes(p,109,1);
    (void)get_va(fd,c.handle,ENXIO);
    pthread_barrier_t start;
    pthread_t workers[WORKERS];
    struct competitor attempts[WORKERS]={0};
    REQUIRE(!pthread_barrier_init(&start,NULL,WORKERS+1));
    for(int i=0;i<WORKERS;i++) {
        attempts[i].fd=fd;
        attempts[i].arg.handle=c.handle;
        attempts[i].start=&start;
        REQUIRE(!pthread_create(&workers[i],NULL,attempt,&attempts[i]));
    }
    sync_threads(&start);
    unsigned winners=0;
    uint64_t va=0;
    for(int i=0;i<WORKERS;i++) {
        REQUIRE(!pthread_join(workers[i],NULL));
        if(attempts[i].rc==0) {
            winners++;
            va=attempts[i].arg.offset;
        } else if(attempts[i].rc!=-1 || attempts[i].error!=EALREADY)
            fail("contending bind",attempts[i].error);
    }
    REQUIRE(!pthread_barrier_destroy(&start));
    REQUIRE(winners==1 && va==get_va(fd,c.handle,0));
    REQUIRE(va+BYTES<=sentinel || (uint64_t)sentinel+BYTES<=va);
    pages(fd,c.handle,(uint32_t)va);
    bytes(p,109,0);
    drop(p);
    release(fd,c.handle);
    pages(fd,0,(uint32_t)va);
}
#endif
#if DRM_V3D_GPUVM && V3D_SMOKE_MOCK
struct mock_control { __u32 handle,op; };
#define DRM_IOCTL_V3D_MOCK_CONTROL DRM_IOW(DRM_COMMAND_BASE+0x3e,struct mock_control)
static void control(int fd,uint32_t handle,uint32_t op) {
    struct mock_control m={.handle=handle,.op=op};
    IO(fd,V3D_MOCK_CONTROL,m,0);
}
static void failures(int fd,uint32_t sentinel) {
    phase="mock PM baseline";
    control(fd,0,3);
    phase="VA exhaustion";
    REQUIRE(sysconf(_SC_PAGESIZE)==4096);
    struct drm_v3d_create_bo huge={
        .flags=DRM_V3D_CREATE_BO_DEFER_BIND,
        .size=0x01000000u
    };
    REQUIRE(sentinel!=0);
    IO(fd,V3D_CREATE_BO,huge,0);
    REQUIRE(huge.handle!=0 && !huge.offset);
    (void)get_va(fd,huge.handle,ENXIO);
    control(fd,huge.handle,2);
    (void)bind_vm(fd,huge.handle,0,0,ENOSPC);
    (void)get_va(fd,huge.handle,ENXIO);
    control(fd,huge.handle,2);
    release(fd,huge.handle);
    control(fd,0,3);
    phase="injected pin failure";
    struct drm_v3d_create_bo c=create(fd,DRM_V3D_CREATE_BO_DEFER_BIND);
    REQUIRE(!c.offset);
    control(fd,c.handle,2);
    control(fd,c.handle,1);
    (void)bind_vm(fd,c.handle,0,0,ENOMEM);
    (void)get_va(fd,c.handle,ENXIO);
    control(fd,c.handle,2);
    control(fd,0,3);
    phase="retry after pin failure";
    uint64_t va=bind_vm(fd,c.handle,0,0,0);
    REQUIRE(va+BYTES<=sentinel || (uint64_t)sentinel+BYTES<=va);
    REQUIRE(va==get_va(fd,c.handle,0));
    pages(fd,c.handle,(uint32_t)va);
    control(fd,0,3);
    volatile uint8_t *p=mapping(fd,c.handle);
    bytes(p,210,1);
    drop(p);
    release(fd,c.handle);
    pages(fd,0,(uint32_t)va);
    control(fd,0,3);
}
#endif
#if DRM_V3D_GPUVM && V3D_SMOKE_MOCK
/* All observations below are serialized in the private single-client mock. */
static void present_without_handle(int fd,uint32_t va) {
    /* The hole probe returns EIO if even one PTE survives. Identity of the
     * complete interval is checked while the last GEM handle still exists. */
    struct mock_check m={.handle=0,.va=va,.size=BYTES};
    IO(fd,V3D_MOCK_CHECK,m,EIO);
}
static void stable_mapping(int fd,uint32_t h,uint32_t va) {
    REQUIRE(get_va(fd,h,0)==va);
    pages(fd,h,va);
    (void)bind_vm(fd,h,0,0,EALREADY);
    REQUIRE(get_va(fd,h,0)==va);
    pages(fd,h,va);
}
static void no_export(int fd,uint32_t h) {
    struct drm_prime_handle req={.handle=h,.flags=DRM_CLOEXEC|DRM_RDWR,.fd=-1};
    IO(fd,PRIME_HANDLE_TO_FD,req,EOPNOTSUPP);
}
static void lifetime(int fd,const char *node) {
    phase="legacy PRIME second file";
    int other=open_v3d(node);
    phase="legacy PRIME alias";
    struct drm_v3d_create_bo c=create(fd,0);
    uint32_t va=c.offset;
    stable_mapping(fd,c.handle,va);
    volatile uint8_t *a=mapping(fd,c.handle);
    bytes(a,30,1);
    struct drm_prime_handle out={.handle=c.handle,.flags=DRM_CLOEXEC|DRM_RDWR,.fd=-1};
    IO(fd,PRIME_HANDLE_TO_FD,out,0);
    REQUIRE(out.fd>=0);
    struct drm_prime_handle in={.fd=out.fd};
    IO(other,PRIME_FD_TO_HANDLE,in,0);
    REQUIRE(in.handle!=0); /* file-local numbers may coincide */
    finish(out.fd);
    stable_mapping(other,in.handle,va);
    volatile uint8_t *b=mapping(other,in.handle);
    bytes(b,30,0);
    release(fd,c.handle);
    stable_mapping(other,in.handle,va);
    bytes(b,31,1);bytes(a,31,0);
    release(other,in.handle);
    finish(other);
    present_without_handle(fd,va);
    bytes(a,32,1);bytes(b,32,0);
    drop(a);
    present_without_handle(fd,va);
    bytes(b,32,0);
    drop(b);
    pages(fd,0,va);

    phase="deferred pin failure followed by two surviving VMAs";
    c=create(fd,DRM_V3D_CREATE_BO_DEFER_BIND);
    REQUIRE(c.offset==0);
    no_export(fd,c.handle);
    control(fd,c.handle,1);
    (void)bind_vm(fd,c.handle,0,0,ENOMEM);
    control(fd,c.handle,2);
    (void)get_va(fd,c.handle,ENXIO);
    a=mapping(fd,c.handle);
    bytes(a,33,1);
    va=(uint32_t)bind_vm(fd,c.handle,0,0,0);
    stable_mapping(fd,c.handle,va);
    no_export(fd,c.handle);
    b=mapping(fd,c.handle);
    bytes(b,33,0);
    release(fd,c.handle);
    (void)bind_vm(fd,c.handle,0,0,ENOENT);
    present_without_handle(fd,va);
    bytes(b,34,1);bytes(a,34,0);
    drop(b);
    present_without_handle(fd,va);
    bytes(a,34,0);
    drop(a);
    pages(fd,0,va);
    control(fd,0,3);
}
#endif
#if DRM_V3D_GPUVM && V3D_SMOKE_MOCK
enum { PRISTINE=2, IDLE=3, FAIL_FLUSH=4, QUARANTINED=5, EMPTY=6, FAIL_PM=7 };
static uint32_t fresh(int fd) {
    struct drm_v3d_create_bo obj=create(fd,DRM_V3D_CREATE_BO_DEFER_BIND);
    REQUIRE(!obj.offset);
    (void)get_va(fd,obj.handle,ENXIO);
    control(fd,obj.handle,PRISTINE);
    return obj.handle;
}
static uint32_t recover(int fd,uint32_t h,uint32_t sentinel) {
    uint32_t va=(uint32_t)bind_vm(fd,h,0,0,0);
    REQUIRE((uint64_t)va+BYTES<=sentinel || (uint64_t)sentinel+BYTES<=va);
    control(fd,0,EMPTY);
    stable_mapping(fd,h,va);
    control(fd,0,IDLE);
    return va;
}
static void quarantine(int fd,uint32_t sentinel) {
    phase="timeout on final close";
    control(fd,0,EMPTY);
    uint32_t a=fresh(fd);
    uint32_t va=recover(fd,a,sentinel);
    control(fd,0,FAIL_FLUSH);
    release(fd,a);
    control(fd,0,QUARANTINED);
    pages(fd,0,va);
    control(fd,0,IDLE);

    phase="timeout draining before bind";
    uint32_t b=fresh(fd);
    control(fd,0,FAIL_FLUSH);
    (void)bind_vm(fd,b,0,0,ETIMEDOUT);
    control(fd,0,QUARANTINED);
    pages(fd,0,va);
    control(fd,b,PRISTINE);
    (void)get_va(fd,b,ENXIO);
    control(fd,0,IDLE);

    phase="successful drain and retry on same handle";
    uint32_t vb=recover(fd,b,sentinel);
    phase="PM get error at final close";
    control(fd,0,FAIL_PM);
    release(fd,b);
    control(fd,0,QUARANTINED);
    pages(fd,0,vb);
    control(fd,0,IDLE);
    phase="recover from PM failure";
    uint32_t c=fresh(fd);
    uint32_t vc=recover(fd,c,sentinel);
    release(fd,c);
    pages(fd,0,vc);
    control(fd,0,EMPTY);
    control(fd,0,IDLE);

    phase="insert timeout holds allocation unpublished";
    uint32_t d=fresh(fd);
    control(fd,0,FAIL_FLUSH);
    (void)bind_vm(fd,d,0,0,ETIMEDOUT);
    (void)get_va(fd,d,ENXIO);
    (void)bind_vm(fd,d,0,0,EIO);
    (void)get_va(fd,d,ENXIO);
    control(fd,0,EMPTY);
    control(fd,0,IDLE);
    phase="failed insert final close quarantine";
    control(fd,0,FAIL_FLUSH);
    release(fd,d);
    control(fd,0,QUARANTINED);
    control(fd,0,IDLE);
    phase="drain after failed insert";
    uint32_t e=fresh(fd);
    uint32_t ve=recover(fd,e,sentinel);
    release(fd,e);
    pages(fd,0,ve);
    control(fd,0,EMPTY);
    control(fd,0,IDLE);
}
#endif
#if DRM_V3D_GPUVM && V3D_SMOKE_MOCK
static void disjoint(uint32_t a,uint32_t b) {
    REQUIRE(a && b && ((uint64_t)a+BYTES<=b || (uint64_t)b+BYTES<=a));
}
static void two_retired(int fd,uint32_t va,uint32_t vb) {
    control(fd,0,8); /* both ranges, GPUVAs, SG tables held, PTEs cleared */
    pages(fd,0,va);
    pages(fd,0,vb);
}
static void multi_retire(int fd,uint32_t sentinel) {
    phase="retire two distinct ranges";
    control(fd,0,EMPTY);
    uint32_t a=fresh(fd),b=fresh(fd);
    REQUIRE(a!=b);
    uint32_t va=recover(fd,a,sentinel);
    uint32_t vb=recover(fd,b,sentinel);
    disjoint(va,vb);
    control(fd,0,FAIL_FLUSH);
    release(fd,a);
    control(fd,0,QUARANTINED);
    pages(fd,0,va);
    stable_mapping(fd,b,vb);
    control(fd,0,FAIL_FLUSH);
    release(fd,b);
    two_retired(fd,va,vb);
    control(fd,0,IDLE);

    /* Legacy allocation competes for VA but does not drain the list.
     * Keep its handle and mapping live across both drain attempts. */
    phase="competing mapping while two addresses are unavailable";
    struct drm_v3d_create_bo guard=create(fd,0);
    disjoint(guard.offset,va);
    disjoint(guard.offset,vb);
    disjoint(guard.offset,sentinel);
    stable_mapping(fd,guard.handle,guard.offset);
    volatile uint8_t *p=mapping(fd,guard.handle);
    bytes(p,87,1);
    two_retired(fd,va,vb);

    phase="failed drain holds both reservations";
    uint32_t c=fresh(fd);
    control(fd,0,FAIL_FLUSH);
    (void)bind_vm(fd,c,0,0,ETIMEDOUT);
    two_retired(fd,va,vb);
    control(fd,c,PRISTINE);
    (void)get_va(fd,c,ENXIO);
    stable_mapping(fd,guard.handle,guard.offset);
    bytes(p,87,0);
    control(fd,0,IDLE);

    phase="successful drain releases both before allocating";
    uint32_t vc=recover(fd,c,sentinel);
    /* The newly bound c may legally reuse either range after the flush. */
    disjoint(vc,guard.offset);
    stable_mapping(fd,guard.handle,guard.offset);
    bytes(p,87,0);
    control(fd,0,EMPTY);
    release(fd,c);
    pages(fd,0,vc);
    pages(fd,0,va);
    pages(fd,0,vb);
    control(fd,0,EMPTY);
    drop(p);
    release(fd,guard.handle);
    pages(fd,0,guard.offset);
    control(fd,0,IDLE);
}
#endif
#if DRM_V3D_GPUVM && V3D_SMOKE_MOCK
static void check_idle(int fd,uint32_t h,int expected) {
    struct mock_control m={.handle=h,.op=9};
    IO(fd,V3D_MOCK_CONTROL,m,expected);
}
/* No legacy sentinel here. A busy result must be due to this BO alone. */
static void check_wait(int fd,int retry) {
    phase=retry?"zero wait after pin retry":"zero wait healthy";
    check_idle(fd,0,0);
    uint32_t h=fresh(fd);
    if(retry) {
        control(fd,h,1);
        (void)bind_vm(fd,h,0,0,ENOMEM);
        control(fd,h,PRISTINE);
        (void)get_va(fd,h,ENXIO);
        check_idle(fd,0,0);
    }
    uint32_t va=(uint32_t)bind_vm(fd,h,0,0,0);
    stable_mapping(fd,h,va);
    check_idle(fd,h,EINVAL);
    check_idle(fd,0,EBUSY);
    struct drm_v3d_wait_bo w={.handle=h,.timeout_ns=0};
    IO(fd,V3D_WAIT_BO,w,0);
    REQUIRE(w.timeout_ns==0);
    pages(fd,h,va);
    check_idle(fd,0,EBUSY);
    release(fd,h);
    pages(fd,0,va);
    control(fd,0,EMPTY);
    control(fd,0,IDLE);
    check_idle(fd,0,0);
}
#endif
int main(int argc,char **argv) {
    const char prefix[]="/dev/dri/renderD";
    if(argc!=2 || strncmp(argv[1],prefix,sizeof(prefix)-1) ||
       strlen(argv[1]+sizeof(prefix)-1)!=3 ||
       strspn(argv[1]+sizeof(prefix)-1,"0123456789")!=3) {
        fprintf(stderr,"usage: v3d_vm_smoke /dev/dri/renderDNNN\n");return 64;
    }
    for(round_id=0;round_id<ROUNDS;round_id++) {
        phase="identity";
        int fd=open_v3d(argv[1]);
        phase="legacy";
        struct drm_v3d_create_bo bad={.size=BYTES,.flags=0x80000000u};
        IO(fd,V3D_CREATE_BO,bad,EINVAL);
        struct drm_v3d_create_bo c=create(fd,0);
        REQUIRE(c.offset && c.offset==get_va(fd,c.handle,0));
        struct drm_v3d_mmap_bo invalid={.handle=c.handle,.flags=1};
        IO(fd,V3D_MMAP_BO,invalid,EINVAL);
        volatile uint8_t *legacy=mapping(fd,c.handle);
        bytes(legacy,round_id,1);
        pages(fd,c.handle,c.offset);
#if DRM_V3D_GPUVM
        (void)bind_vm(fd,c.handle,0,0,EALREADY);
#if V3D_SMOKE_MOCK
        if(round_id==0) {
            failures(fd,c.offset);
            quarantine(fd,c.offset);
            multi_retire(fd,c.offset);
            lifetime(fd,argv[1]);
            control(fd,0,EMPTY);
            pages(fd,c.handle,c.offset);
        }
#endif
        if(round_id<RACES) concurrent(fd,c.offset);
        deferred(fd,c.offset,(unsigned)round_id+41u);
        REQUIRE(c.offset==get_va(fd,c.handle,0));
#endif
        phase="legacy release";
        bytes(legacy,round_id,0);
        if(round_id%2) {release(fd,c.handle);bytes(legacy,round_id,0);drop(legacy);}
        else {drop(legacy);release(fd,c.handle);}
        pages(fd,0,c.offset);
#if DRM_V3D_GPUVM && V3D_SMOKE_MOCK
        phase="all round objects released";
        check_idle(fd,0,0);
        if(round_id==ROUNDS-1) {
            check_wait(fd,0);
            check_wait(fd,1);
        }
#endif
        finish(fd);
    }
    printf("PASS " EXPECT_DRIVER " mock_checks=%d legacy=32 gpuvm=%d baseline_deferred=%d "
           "races=%d contenders=%d enospc=%d enomem_retry=%d pm=%d bytes=65536"
#if DRM_V3D_GPUVM && V3D_SMOKE_MOCK
           " v3=1 close_timeout=1 drain_retry=1 pm_retry=1 insert_retry=1 prime_alias=1 vma_retention=1 multi_retire=1 quiescent=1"
#endif
           "\n",
           !!(DRM_V3D_GPUVM && V3D_SMOKE_MOCK),!!DRM_V3D_GPUVM,
           DRM_V3D_GPUVM?32:0,DRM_V3D_GPUVM?8:0,DRM_V3D_GPUVM?4:0,
           DRM_V3D_GPUVM && V3D_SMOKE_MOCK?24:0,
           !!(DRM_V3D_GPUVM && V3D_SMOKE_MOCK),!!(DRM_V3D_GPUVM && V3D_SMOKE_MOCK));
    return 0;
}
