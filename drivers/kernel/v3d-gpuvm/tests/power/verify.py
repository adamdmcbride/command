"""Replay pinned V3D power paths with userspace spies. No device access."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

# Pin all extracted bytes before compiling, including unchanged scheduler and PM.
PINS = {
    "v3d_mmu.c": (
        "8b9b6c0d1054050f7de1b75dd04e902a7b674ad7cdfe7e70bde86a1557800bb2",
        "dbb1ed986ee02fff43b0b7d95023a6a4d81eda406f99779b0fe89a292f798647",
    ),
    "v3d_gem.c": (
        "7faa41e22e25ed89b00685ac88c33ce3df9b508a07a7b0bdf2c24dab1923019d",
        "cbe2476e621bc4d04d82e5b20eb59d06803a5ced4e0907b2f3e16df0ac1a2234",
    ),
    "v3d_power.c": (
        "5b554fecaf6cb87f2c776f7771d55b396f48c2f89b2115043c128d1919c74d98",
        "5b554fecaf6cb87f2c776f7771d55b396f48c2f89b2115043c128d1919c74d98",
    ),
    "v3d_sched.c": (
        "7a03e349b5d3c0c65ae0ac8a4b00c99b461f64bc71f02534aeef1c43ca1c8c1b",
        "7a03e349b5d3c0c65ae0ac8a4b00c99b461f64bc71f02534aeef1c43ca1c8c1b",
    ),
    "v3d_drv.c": (
        "9d9d3315e86f77da4fe192a4923a9c3416718c7f36c9905aae78a6a3e1c2da94",
        "3952fb1d0f61efef4c31e7680efef53b6597851766af1bec00187b72fc87ac2b",
    ),
}


def func(text, name):
    start = text.index(name + '(')
    return text[start:text.index('\n}', start) + 2] + '\n'


def source(files):
    mm, gem, power, sched, drv = files
    src = Path(__file__).with_name('spies.h').read_text()
    src += func(mm, 'static int v3d_mmu_flush_all_locked')
    src += func(mm, 'int v3d_mmu_set_page_table')
    for fn in ('v3d_idle_axi', 'v3d_idle_gca', 'v3d_reset_v3d', 'v3d_reset_sms',
               'v3d_reset', 'v3d_clean_caches', 'v3d_gem_destroy'):
        src += 'void ' + func(gem, fn)
    src += power[power.index('static int\nv3d_resume_sms'):]
    src += 'static enum drm_gpu_sched_stat ' + func(sched, 'v3d_gpu_reset_for_timeout')
    src += """
static int probe(struct device *dev) {
    struct v3d_dev *v3d = &gpu;
    struct drm_device *drm = &gpu.drm;
    int ret, mmu_debug, mask, ident1, ident3;
"""
    start = drv.index('ret = devm_pm_runtime_enable(dev);')
    src += drv[start:drv.index('\n}', start) + 2] + '\n'
    src += func(drv, 'static void v3d_platform_drm_remove')
    src += r"""
int main(int argc, char **argv) {
    if (argc != 4) return 2;
    fault = argv[2];
    extra = argv[3];
    int rc = 0;
    gpu.cores = strcmp(argv[1], "probe") != 0;
    struct drm_sched_job job = {0};
    if (!strcmp(argv[1], "probe")) rc = probe(&platform.dev);
    else if (!strcmp(argv[1], "resume")) rc = v3d_power_resume(&platform.dev);
    else if (!strcmp(argv[1], "suspend")) rc = v3d_power_suspend(&platform.dev);
    else if (!strcmp(argv[1], "remove")) v3d_platform_drm_remove(&platform);
    else if (!strcmp(argv[1], "reset")) rc = v3d_gpu_reset_for_timeout(&gpu, &job, BIN);
    else abort();
    printf(" rc=%d\n", rc);
    return 0;
}
"""
    return src


def scenarios():
    yield from ("probe", "probe sysfs", "probe publish", "probe clock_on",
                "probe sms_up", "resume", "suspend", "suspend sms_down",
                "remove", "reset")
    for fault in ("mmuc", "tlb", "sms_reset"):
        for route in ("probe", "resume", "reset"):
            yield f"{route} {fault}"
    yield "reset reset_control"
    for fault in ("tmu", "l2", "gmp"):
        yield f"suspend {fault}"
    for fault in ("sms_down", "busy"):
        yield f"remove {fault}"
        yield f"probe publish {fault}"
    yield "remove busy active"
    yield "remove busy dirty"


def violation(route, fault, second, events):
    if fault in ("mmuc", "tlb", "sms_reset", "reset_control"):
        after = events[events.index("FAIL") + 1:]
        forbidden = {"irq_reset", "irq_on", "irq_cores_zero", "perf_on", "publish",
                     "resubmit", "start", "free_pt", "free_scratch"}
        return (forbidden | {"rc=0"}).intersection(after)
    if route == "suspend" and fault in ("tmu", "l2", "gmp"):
        return {"clock_off", "rc=0"}.intersection(events)
    if (route == "remove" and fault != "-") or (route == "probe" and second != "-"):
        after = events[len(events) - events[::-1].index("FAIL"):]
        return {"free_pt", "free_scratch"}.intersection(after)
    return set()


def read_sources(root, patched):
    for name, pins in PINS.items():
        path = Path(root) / "drivers/gpu/drm/v3d" / name
        data = path.read_bytes()
        if hashlib.sha256(data).hexdigest() != pins[patched]:
            raise ValueError(f"source mismatch in {path}")
        yield data.decode()


def replay(directory, variant, code):
    exe = directory / variant
    flags = ["-DCONFIG_DRM_V3D_GPUVM=1"] if variant == "on" else []
    env = dict(os.environ, TMPDIR=str(directory), CLANG_MODULE_CACHE_PATH=str(directory / "modules"))
    subprocess.run(["clang", "-std=c11", "-Wall", "-Werror", "-Wno-unused-variable",
                    "-Wno-unused-but-set-variable", "-Wno-unused-label", *flags,
                    "-x", "c", "-o", str(exe), "-"], input=code, text=True,
                   check=True, env=env, timeout=60)
    for case in scenarios():
        args = (case.split() + ["-", "-"])[:3]
        events = subprocess.check_output([exe, *args], text=True, timeout=5).split()
        yield case, " ".join([variant, *args, *events]) + "\n", violation(*args, events)


def main(args):
    if len(args) not in (2, 3) or (len(args) == 3 and args[2] != "--strict"):
        raise ValueError("usage: python3 -IB verify.py <r26-root> <v4-patched-root> [--strict]")
    base, patched = [source(list(read_sources(root, i))) for i, root in enumerate(args[:2])]
    # Lock the full event sequence, including order, return values and negative controls.
    traces = hashlib.sha256()
    reports = []
    with tempfile.TemporaryDirectory(prefix="v3d-power-") as tmp:
        for variant, code in (("r26", base), ("off", patched), ("on", patched)):
            held = []
            for case, trace, failures in replay(Path(tmp), variant, code):
                traces.update(trace.encode())
                if failures:
                    held.append(f"  HOLD {case} -> {', '.join(sorted(failures))}")
            if len(held) != 19:
                raise ValueError(f"{variant} containment verdict changed, review required")
            reports.append(f"{variant}   10 controls matched, {len(held)} holds")
            if variant == "on":
                reports.extend(held)
    if traces.hexdigest() != "c493f8d58afcd7c3abd00340e819118b9a14211341fbc9c7186b12b6f827476a":
        raise ValueError("unexpected V3D event sequence")
    print(*reports, sep="\n")
    print("MATCH 87 pinned offline traces. Physical qualification HOLD.")
    return 2 if len(args) == 3 else 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        sys.exit(str(error))
