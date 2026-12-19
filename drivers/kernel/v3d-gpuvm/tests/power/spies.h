// Userspace ordering spies only. No kernel headers, clocks, devices or I/O.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#define ETIMEDOUT 110
#define V3D_GEN_71 71
#define V3D_GEN_41 41
#define V3D_MAX_QUEUES 6
#define CONFIG_PM 1
#define IS_ENABLED(x) (x)
enum v3d_queue { BIN, RENDER, TFU, CSD, CLEAN, CPU };
enum drm_gpu_sched_stat { DRM_GPU_SCHED_STAT_RESET=1 };
struct drm_sched_job {int unused;};
struct v3d_job {int unused;};
struct device {int unused;};
struct drm_device {int unused;};
struct platform_device {struct device dev;};
struct v3d_dev {struct drm_device drm; int ver,cores,rev,va_width,reset;};
static struct v3d_dev gpu={.ver=71,.reset=1};
static struct platform_device platform;
static const char *fault, *extra;
static int hit(const char *s){return !strcmp(s,fault)||!strcmp(s,extra);}
static void spy(const char *s){printf(" %s",s);}
static int attempt(const char *s,int code){
 spy(s);
 if(hit(s)){spy("FAIL");return code;}
 return 0;
}
static int wait_spy(const char *expr){
#define MATCH(token,name) if(strstr(expr,#token))return attempt(name,-ETIMEDOUT)
 MATCH(V3D_MMUC_CONTROL_FLUSHING,"mmuc");
 MATCH(V3D_MMU_CTL_TLB_CLEARING,"tlb");
 MATCH(V3D_SMS_ISOLATING_FOR_RESET,"sms_reset");
 MATCH(V3D_SMS_POWER_OFF_STATE,"sms_down");
 MATCH(V3D_SMS_IDLE,"sms_up");
 MATCH(V3D_GMP_STATUS_RD_COUNT_MASK,"gmp");
 MATCH(V3D_L2TCACTL_TMUWCF,"tmu");
 MATCH(V3D_L2TCACTL_L2TFLS,"l2");
 abort();
}
#define wait_for(expr,ms) wait_spy(#expr)
#define guard(x) ignore
#define ignore(x) ((void)0)
#define wmb() spy("barrier")
#define V3D_WRITE(reg,value) spy(#reg)
#define V3D_READ(reg) 0
#define V3D_CORE_WRITE(...) ((void)0)
#define V3D_GCA_WRITE(...) abort()
#define V3D_SMS_WRITE(...) ((void)0)
#define V3D_GET_FIELD(value,field) fake_##field
#define fake_V3D_HUB_IDENT1_TVER 7
#define fake_V3D_HUB_IDENT1_REV 1
#define fake_V3D_HUB_IDENT1_NCORES 1
#define fake_V3D_HUB_IDENT3_IPREV 0
#define fake_V3D_MMU_PA_WIDTH 6
#define fake_V3D_MMU_VA_WIDTH 2
#define dev_get_drvdata(d) (&gpu.drm)
#define platform_get_drvdata(d) (&gpu.drm)
#define to_v3d_dev(d) (&gpu)
#define drm_err(...) spy("drm_log")
#define dev_err(...) spy("dev_log")
#define dev_warn(...) abort()
#define trace_v3d_reset_begin(d) spy("reset_begin")
#define trace_v3d_reset_end(d) spy("reset_end")
#define trace_v3d_cache_clean_begin(d) spy("cache")
#define trace_v3d_cache_clean_end(d) ((void)0)
#define clk_prepare_enable(c) attempt("clock_on",-5)
#define clk_disable_unprepare(c) spy("clock_off")
#define v3d_init_hw_state(v) spy("hw_init")
#define reset_control_reset(x) attempt("reset_control",-5)
#define v3d_reset_by_bridge(v) abort()
#define v3d_irq_enable(v) spy(gpu.cores?"irq_on":"irq_cores_zero")
#define v3d_irq_disable(v) spy("irq_disable")
#define v3d_irq_reset(v) spy("irq_reset")
#define v3d_perfmon_resume(v) spy("perf_on")
#define v3d_perfmon_suspend(v) spy("perf_suspend")
#define v3d_perfmon_stop(...) spy("perf_stop")
#define to_v3d_job(x) ((struct v3d_job*)0)
#define drm_sched_stop(...) spy("stop")
#define drm_sched_increase_karma(x) spy("karma")
#define drm_sched_resubmit_jobs(x) spy("resubmit")
#define drm_sched_start(...) spy("start")
#define atomic_inc(x) ((void)0)
#define v3d_sched_fini(v) spy("sched_fini")
#define v3d_stats_put(x) ((void)0)
#define dma_fence_put(x) ((void)0)
#define drm_mm_clean(m) (!hit("dirty"))
#define v3d_gpuvm_fini(v) spy("vm_put")
#define drm_mm_takedown(m) spy("mm_fini")
#define dma_free_coherent(...) spy("free_pt")
#define dma_free_wc(...) spy("free_scratch")
#define devm_pm_runtime_enable(d) attempt("pm_enable",-5)
#define pm_runtime_resume_and_get(d) v3d_power_resume(d)
#define pm_runtime_suspend(d) (hit("busy")?attempt("busy",-16):v3d_power_suspend(d))
#define pm_runtime_put_sync_suspend(d) pm_runtime_suspend(d)
#define pm_runtime_set_autosuspend_delay(...) ((void)0)
#define pm_runtime_use_autosuspend(d) ((void)0)
#define pm_runtime_mark_last_busy(d) ((void)0)
#define pm_runtime_put_autosuspend(d) spy("autosuspend")
#define DMA_BIT_MASK(x) 0
#define dma_set_mask_and_coherent(...) attempt("dma_mask",-5)
#define dma_set_max_seg_size(...) ((void)0)
#define v3d_sysfs_init(d) attempt("sysfs",-12)
#define v3d_sysfs_destroy(d) spy("sysfs_drop")
#define drm_dev_register(...) attempt("publish",-19)
#define drm_dev_unregister(d) spy("unregister")
#define drm_dev_unplug(d) spy("unplug")
static bool warned;
#define WARN_ON(cond) do { if(!warned && hit("active") && strstr(#cond,"active_job")) {warned=true;spy("active_warn");} } while(0)
