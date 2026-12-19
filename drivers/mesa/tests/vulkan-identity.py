"""Read the V3DV identity and loaded ICD from the process that queried the Pi."""
import ctypes as C
import json
import os
import struct
from pathlib import Path

def verify_identity(paths, devices, prefix, version):
    if not version or not prefix.startswith("/") or prefix == "/" or ".." in Path(prefix).parts:
        raise ValueError("invalid Mesa selector")
    if len(paths) != 1:
        raise ValueError("expected one mapped V3DV library")
    path = Path(paths[0])
    if path.name != "libvulkan_broadcom.so" or ".." in path.parts or Path(prefix) not in path.parents:
        raise ValueError(f"unexpected V3DV mapping {path}")
    for device in devices:
        info = device["driverInfo"].split()
        if (device["name"].startswith("V3D ") and device["vendor"] == "0x14e4"
                and device["driverID"] == 19 and device["driverName"] == "V3DV Mesa"
                and info[:2] == ["Mesa", version]):
            return
    raise ValueError("expected Mesa V3DV identity")


if not __debug__:
    raise RuntimeError("Vulkan probe requires Python assertions")
vk = C.CDLL("libvulkan.so.1")
u32 = C.c_uint32
vp = C.c_void_p


class ApplicationInfo(C.Structure):
    _fields_ = [("sType", u32), ("pNext", vp), ("name", C.c_char_p),
                ("version", u32), ("engine", C.c_char_p), ("engineVersion", u32),
                ("apiVersion", u32)]


class CreateInfo(C.Structure):
    _fields_ = [("sType", u32), ("pNext", vp), ("flags", u32),
                ("app", C.POINTER(ApplicationInfo)), ("layerCount", u32),
                ("layers", vp), ("extensionCount", u32), ("extensions", vp)]


class DriverProperties(C.Structure):
    _fields_ = [("sType", u32), ("pNext", vp), ("driverID", u32),
                ("driverName", C.c_char * 256), ("driverInfo", C.c_char * 256),
                ("conformanceVersion", C.c_ubyte * 4)]


class Properties2(C.Structure):
    # VkPhysicalDeviceProperties begins with five uint32 fields and the device name.
    # Leave room and native alignment for the trailing limits and sparse properties.
    _fields_ = [("sType", u32), ("pNext", vp), ("properties", C.c_uint64 * 512)]


def bind(name, args, result):
    fn = getattr(vk, name)
    fn.argtypes, fn.restype = args, result
    return fn


def describe(device):
    driver = DriverProperties(sType=1000196000)
    props = Properties2(sType=1000059001, pNext=C.cast(C.pointer(driver), vp))
    properties(device, C.byref(props))
    raw = bytes(props.properties)
    api, _, vendor, device_id, kind = struct.unpack_from("=IIIII", raw)
    return {"name": raw[20:276].split(b"\x00", 1)[0].decode(),
            "vendor": hex(vendor), "device": hex(device_id), "type": kind,
            "api": f"{api >> 22}.{(api >> 12) & 1023}.{api & 4095}",
            "driverID": driver.driverID, "driverName": driver.driverName.decode(),
            "driverInfo": driver.driverInfo.decode()}


create = bind("vkCreateInstance", [C.POINTER(CreateInfo), vp, C.POINTER(vp)], C.c_int32)
enumerate_devices = bind("vkEnumeratePhysicalDevices", [vp, C.POINTER(u32), C.POINTER(vp)], C.c_int32)
properties = bind("vkGetPhysicalDeviceProperties2", [vp, C.POINTER(Properties2)], None)
destroy = bind("vkDestroyInstance", [vp, vp], None)
app = ApplicationInfo(sType=0, name=b"Command graphics check", apiVersion=(1 << 22) | (2 << 12))
instance = vp()
assert create(C.byref(CreateInfo(sType=1, app=C.pointer(app))), None, C.byref(instance)) == 0
try:
    total = u32()
    assert enumerate_devices(instance, C.byref(total), None) == 0 and total.value
    devices = (vp * total.value)()
    assert enumerate_devices(instance, C.byref(total), devices) == 0
    out = [describe(device) for device in devices]
    paths = sorted({line.split()[-1] for line in Path("/proc/self/maps").read_text().splitlines()
                    if "libvulkan_broadcom.so" in line})
    prefix = os.environ.get("COMMAND_MESA_VERIFY_PREFIX", "/opt/command-os/mesa/")
    version = os.environ.get("COMMAND_MESA_VERIFY_VERSION", "26.3.2")
    verify_identity(paths, out, prefix, version)
finally:
    destroy(instance, None)

# A successful receipt requires both teardown and a zero process exit.
print(json.dumps({"devices": out, "loaded_vulkan_drivers": paths}, indent=2), flush=True)
