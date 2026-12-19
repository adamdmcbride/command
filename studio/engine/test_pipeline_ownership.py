"""Run the overlay's RD update method against a deterministic task-pool model."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

STUB = r"""
#include <cassert>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
using Error = int;
constexpr Error OK = 0;
#define ERR_FAIL_COND(c) assert(!(c))
#define CRASH_COND_MSG(c, m) assert(!(c))
#define WARN_PRINT(x) ((void)0)
#define GLOBAL_GET(x) 3

// 13c17c4d7 core/object/worker_thread_pool.cpp:393-419. A completed
// task with no waiters is removed on the first wait. No second consumer.
struct WorkerThreadPool {
    using TaskID = int;
    static constexpr int INVALID_TASK_ID = -1;
    static WorkerThreadPool *get_singleton() {
        static WorkerThreadPool pool;
        return &pool;
    }
    bool complete = true, present = true;
    int scheduled = 0, reaped = 0;
    std::function<void()> before_wait, after_wait;
    bool is_task_completed(int id) {
        if (id >= 6) return false;
        assert(id == 5 && present);
        return complete;
    }
    Error wait_for_task_completion(int id) {
        if (before_wait) before_wait();
        assert(id == 5 && present && complete);
        present = false;
        ++reaped;
        if (after_wait) after_wait();
        return OK;
    }
    int add_native_task(void (*)(void *), void *, bool, const char *) {
        return 6 + scheduled++;
    }
};
struct Driver {
    size_t pipeline_cache_query_size() { return 5 * 1024 * 1024; }
};
struct RenderingDevice {
    std::recursive_mutex mutex;
    Driver storage, *driver = &storage;
    bool pipeline_cache_enabled = true, pipeline_cache_full = false;
    size_t pipeline_cache_size = 1024, pipeline_cache_max_size = 16 * 1024 * 1024;
    int pipeline_cache_save_task = 5, saves = 0;
    void update_pipeline_cache(bool);
    static void _save_pipeline_cache(void *p) {
        auto *rd = static_cast<RenderingDevice *>(p);
        assert(rd->pipeline_cache_save_task == -1);
        ++rd->saves;
    }
    struct Lock : std::unique_lock<std::recursive_mutex> {
        using std::unique_lock<std::recursive_mutex>::unique_lock;
        void temp_unlock() { unlock(); }
        void temp_relock() { lock(); }
    };
};
#define _THREAD_SAFE_METHOD_ Lock _thread_safe_method_(mutex);
"""
CASES = r"""
int main() {
    auto &pool = *WorkerThreadPool::get_singleton();
    for (bool after : {false, true}) {
        pool = {};
        RenderingDevice rd;
        bool attempted = false;
        // Force a second creator just before removal or before the wait returns.
        (after ? pool.after_wait : pool.before_wait) = [&] {
            if (attempted) return;
            attempted = true;
            std::thread other([&] {
                if (rd.mutex.try_lock()) {
                    rd.update_pipeline_cache(false);
                    rd.mutex.unlock();
                }
            });
            other.join();
        };
        rd.update_pipeline_cache(false);
        rd.update_pipeline_cache(false);
        assert(attempted && pool.reaped == 1 && pool.scheduled == 1);
        assert(rd.pipeline_cache_save_task == 6 && rd.saves == 0);
    }
    for (bool retry : {false, true}) {
        pool = {};
        pool.complete = false;
        RenderingDevice rd;
        rd.update_pipeline_cache(false);
        assert(pool.present && pool.scheduled == 0 && rd.pipeline_cache_save_task == 5);
        pool.before_wait = [&] {
            // The pending writer needs this same mutex to publish and finish.
            std::thread writer([&] {
                std::lock_guard<std::recursive_mutex> lock(rd.mutex);
                rd.pipeline_cache_size = retry ? SIZE_MAX : rd.driver->pipeline_cache_query_size();
                pool.complete = true;
            });
            writer.join();
            std::thread creator([&] { rd.update_pipeline_cache(false); });
            creator.join();
        };
        rd.update_pipeline_cache(true);
        rd.update_pipeline_cache(false);
        assert(pool.reaped == 1 && pool.scheduled == 0 && rd.pipeline_cache_save_task == -1);
        assert(rd.saves == int(retry));
    }
}
"""


class CacheOwnership(unittest.TestCase):
    def test_handoff(self):
        patch = Path(__file__).with_name("pipeline_cache.patch").read_text()
        added = "\n".join(line[1:] for line in patch.splitlines()
                          if line.startswith("+") and not line.startswith("+++"))
        start = added.index("void RenderingDevice::update_pipeline_cache")
        end = added.index("void RenderingDevice::_save_pipeline_cache", start)
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "ownership.cpp"
            exe = Path(tmp) / ("ownership.exe" if os.name == "nt" else "ownership")
            src.write_text(STUB + added[start:end] + CASES)
            flags = ["-static"] if os.name == "nt" else []
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-pthread", *flags,
                            str(src), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
