"""Exercise the exact patched Vulkan method with deterministic incomplete/error results."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


STUB = r"""
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>
using namespace std;
using VkResult = int;
enum { OK = 0, VK_SUCCESS = 0, VK_INCOMPLETE = 5 };
#define GLOBAL_GET(x) 1
#define CLAMP clamp
#define MAX max
#define MIN min
#define ERR_FAIL_COND_V(c, v) if (c) return v
#define ERR_FAIL_COND_V_MSG(c, v, m) if (c) return v
#define WARN_PRINT(x) ((void)0)
template<class T> struct Vector : vector<T> {
    T *ptrw() { return this->data(); }
    const T *ptr() const { return this->data(); }
    int resize(size_t n) { vector<T>::resize(n); return OK; }
};
struct PipelineCacheHeader { uint32_t data_size; uint64_t data_hash; };
uint64_t hash_murmur3_buffer(const uint8_t *, size_t n) { return n + 17; }
struct RenderingDeviceDriverVulkan {
    struct {
        Vector<uint8_t> buffer;
        int vk_cache = 0;
        size_t current_size = 0;
    } pipelines_cache;
    int vk_device = 0, incomplete = 0, result = 0, calls = 0, queries = 0;
    size_t required = 32768, previous = 0, returned = 777;
    size_t pipeline_cache_query_size() { ++queries; return required; }
    int vkGetPipelineCacheData(int, int, size_t *size, uint8_t *) {
        assert(*size > previous && *size + sizeof(PipelineCacheHeader) <= 1048576);
        previous = *size;
        ++calls;
        *size = returned;
        return calls <= incomplete ? VK_INCOMPLETE : result;
    }
    Vector<uint8_t> pipeline_cache_serialize();
};
"""
CASES = r"""
int main() {
    for (int n = 0; n <= 3; ++n) {
        RenderingDeviceDriverVulkan driver;
        driver.incomplete = n;
        auto b = driver.pipeline_cache_serialize();
        assert(driver.calls == min(n + 1, 3) && driver.queries == driver.calls);
        if (n == 3) { assert(b.empty()); continue; }
        assert(b.size() == sizeof(PipelineCacheHeader) + 777);
        auto h = reinterpret_cast<const PipelineCacheHeader *>(b.ptr());
        assert(h->data_size == 777 && h->data_hash == 794);
    }
    RenderingDeviceDriverVulkan limit, too_big, error, invalid, empty;
    limit.required = 1048576 - sizeof(PipelineCacheHeader);
    limit.incomplete = 1;
    assert(limit.pipeline_cache_serialize().empty() && limit.calls == 1);
    too_big.required = 1048576;
    assert(too_big.pipeline_cache_serialize().empty() && !too_big.calls);
    error.result = -1;
    assert(error.pipeline_cache_serialize().empty() && error.calls == 1);
    invalid.returned = 1000000;
    assert(invalid.pipeline_cache_serialize().empty());
    empty.returned = 0;
    assert(empty.pipeline_cache_serialize().empty());
}
"""


class CacheRetry(unittest.TestCase):
    def test_retry(self):
        delta = Path(__file__).with_name("pipeline_cache.patch").read_text()
        first = delta.split("--- a/servers/")[0]
        method = "\n".join(line[1:] for line in first.splitlines() if line.startswith("+") and not line.startswith("+++"))
        self.assertIn("RenderingDeviceDriverVulkan::pipeline_cache_serialize()", method)
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "retry.cpp"
            exe = Path(tmp) / ("retry.exe" if os.name == "nt" else "retry")
            src.write_text(STUB + method + CASES)
            flags = ["-static"] if os.name == "nt" else []
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", *flags, str(src), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
