// Velocity Engine Vulkan layer — observational diagnostics only.
// Does not alter swapchain settings, rendering behavior, or application memory.
// Chains safely with the loader and other layers via VK_LAYER_LINK_INFO.

#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <dlfcn.h>
#include <fstream>
#include <mutex>
#include <numeric>
#include <shared_mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#define VE_LAYER_EXPORT __attribute__((visibility("protected")))

extern "C" VE_LAYER_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(
    VkInstance instance, const char* pName);
extern "C" VE_LAYER_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(
    VkDevice device, const char* pName);
extern "C" VE_LAYER_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetPhysicalDeviceProcAddr(
    VkInstance instance, const char* pName);

// Forward declarations of trampolines.
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateInstance(
    const VkInstanceCreateInfo*, const VkAllocationCallbacks*, VkInstance*);
VKAPI_ATTR void VKAPI_CALL velocity_vkDestroyInstance(VkInstance, const VkAllocationCallbacks*);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateDevice(
    VkPhysicalDevice, const VkDeviceCreateInfo*, const VkAllocationCallbacks*, VkDevice*);
VKAPI_ATTR void VKAPI_CALL velocity_vkDestroyDevice(VkDevice, const VkAllocationCallbacks*);
VKAPI_ATTR void VKAPI_CALL velocity_vkGetDeviceQueue(
    VkDevice, uint32_t, uint32_t, VkQueue*);
VKAPI_ATTR void VKAPI_CALL velocity_vkGetDeviceQueue2(
    VkDevice, const VkDeviceQueueInfo2*, VkQueue*);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkQueueSubmit(
    VkQueue, uint32_t, const VkSubmitInfo*, VkFence);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkQueueSubmit2(
    VkQueue, uint32_t, const VkSubmitInfo2*, VkFence);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkQueuePresentKHR(
    VkQueue, const VkPresentInfoKHR*);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkAcquireNextImageKHR(
    VkDevice, VkSwapchainKHR, uint64_t, VkSemaphore, VkFence, uint32_t*);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkAcquireNextImage2KHR(
    VkDevice, const VkAcquireNextImageInfoKHR*, uint32_t*);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateSwapchainKHR(
    VkDevice, const VkSwapchainCreateInfoKHR*, const VkAllocationCallbacks*, VkSwapchainKHR*);
VKAPI_ATTR void VKAPI_CALL velocity_vkDestroySwapchainKHR(
    VkDevice, VkSwapchainKHR, const VkAllocationCallbacks*);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateSemaphore(
    VkDevice, const VkSemaphoreCreateInfo*, const VkAllocationCallbacks*, VkSemaphore*);
VKAPI_ATTR void VKAPI_CALL velocity_vkDestroySemaphore(
    VkDevice, VkSemaphore, const VkAllocationCallbacks*);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateFence(
    VkDevice, const VkFenceCreateInfo*, const VkAllocationCallbacks*, VkFence*);
VKAPI_ATTR void VKAPI_CALL velocity_vkDestroyFence(
    VkDevice, VkFence, const VkAllocationCallbacks*);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkWaitForFences(
    VkDevice, uint32_t, const VkFence*, VkBool32, uint64_t);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkGetFenceStatus(VkDevice, VkFence);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateGraphicsPipelines(
    VkDevice, VkPipelineCache, uint32_t, const VkGraphicsPipelineCreateInfo*,
    const VkAllocationCallbacks*, VkPipeline*);
VKAPI_ATTR void VKAPI_CALL velocity_vkDestroyPipeline(
    VkDevice, VkPipeline, const VkAllocationCallbacks*);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateShaderModule(
    VkDevice, const VkShaderModuleCreateInfo*, const VkAllocationCallbacks*, VkShaderModule*);
VKAPI_ATTR void VKAPI_CALL velocity_vkDestroyShaderModule(
    VkDevice, VkShaderModule, const VkAllocationCallbacks*);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkQueueWaitIdle(VkQueue);
VKAPI_ATTR VkResult VKAPI_CALL velocity_vkDeviceWaitIdle(VkDevice);

namespace {

constexpr size_t kMaxFrameIntervals = 4096;

struct Stats {
    std::atomic<uint64_t> instance_count{0};
    std::atomic<uint64_t> device_count{0};
    std::atomic<uint64_t> queue_count{0};
    std::atomic<uint64_t> submit_calls{0};
    std::atomic<uint64_t> submit_batches{0};
    std::atomic<uint64_t> present_calls{0};
    std::atomic<uint64_t> acquire_calls{0};
    std::atomic<uint64_t> swapchains_created{0};
    std::atomic<uint64_t> swapchains_destroyed{0};
    std::atomic<uint64_t> semaphores_created{0};
    std::atomic<uint64_t> semaphores_destroyed{0};
    std::atomic<uint64_t> fences_created{0};
    std::atomic<uint64_t> fences_destroyed{0};
    std::atomic<uint64_t> pipelines_created{0};
    std::atomic<uint64_t> pipelines_destroyed{0};
    std::atomic<uint64_t> shader_modules_created{0};
    std::atomic<uint64_t> shader_modules_destroyed{0};
    std::atomic<uint64_t> wait_calls{0};
    std::atomic<uint64_t> wait_time_ns{0};
    std::atomic<uint64_t> queue_wait_idle_calls{0};
    std::atomic<uint64_t> queue_wait_idle_ns{0};
    std::atomic<uint64_t> device_wait_idle_calls{0};
    std::atomic<uint64_t> device_wait_idle_ns{0};

    std::atomic<int64_t> last_present_ns{0};
    std::atomic<uint64_t> interval_counter{0};
    std::atomic<uint64_t> dropped_intervals{0};
    std::atomic<uint64_t> intervals[kMaxFrameIntervals];

    Stats() {
        for (auto& v : intervals) v.store(0, std::memory_order_relaxed);
    }
};

Stats& stats() {
    static Stats s;
    return s;
}

int64_t monotonic_ns() {
    struct timespec ts {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

void record_present_interval() {
    Stats& s = stats();
    int64_t now = monotonic_ns();
    int64_t prev = s.last_present_ns.exchange(now, std::memory_order_relaxed);
    if (prev != 0 && now > prev) {
        uint64_t idx = s.interval_counter.fetch_add(1, std::memory_order_relaxed);
        if (idx < kMaxFrameIntervals) {
            s.intervals[idx].store(static_cast<uint64_t>(now - prev), std::memory_order_relaxed);
        } else {
            ++s.dropped_intervals;
        }
    }
}

struct InstanceDispatch {
    PFN_vkGetInstanceProcAddr gipa = nullptr;
    PFN_GetPhysicalDeviceProcAddr gpdp = nullptr;
    PFN_vkDestroyInstance DestroyInstance = nullptr;
    PFN_vkCreateDevice CreateDevice = nullptr;
    PFN_vkEnumeratePhysicalDevices EnumeratePhysicalDevices = nullptr;
    PFN_vkGetPhysicalDeviceProperties GetPhysicalDeviceProperties = nullptr;
};

struct DeviceDispatch {
    PFN_vkGetDeviceProcAddr gdpa = nullptr;
    PFN_vkDestroyDevice DestroyDevice = nullptr;
    PFN_vkGetDeviceQueue GetDeviceQueue = nullptr;
    PFN_vkGetDeviceQueue2 GetDeviceQueue2 = nullptr;
    PFN_vkQueueSubmit QueueSubmit = nullptr;
    PFN_vkQueueSubmit2 QueueSubmit2 = nullptr;
    PFN_vkQueuePresentKHR QueuePresentKHR = nullptr;
    PFN_vkAcquireNextImageKHR AcquireNextImageKHR = nullptr;
    PFN_vkAcquireNextImage2KHR AcquireNextImage2KHR = nullptr;
    PFN_vkCreateSwapchainKHR CreateSwapchainKHR = nullptr;
    PFN_vkDestroySwapchainKHR DestroySwapchainKHR = nullptr;
    PFN_vkCreateSemaphore CreateSemaphore = nullptr;
    PFN_vkDestroySemaphore DestroySemaphore = nullptr;
    PFN_vkCreateFence CreateFence = nullptr;
    PFN_vkDestroyFence DestroyFence = nullptr;
    PFN_vkWaitForFences WaitForFences = nullptr;
    PFN_vkGetFenceStatus GetFenceStatus = nullptr;
    PFN_vkCreateGraphicsPipelines CreateGraphicsPipelines = nullptr;
    PFN_vkDestroyPipeline DestroyPipeline = nullptr;
    PFN_vkCreateShaderModule CreateShaderModule = nullptr;
    PFN_vkDestroyShaderModule DestroyShaderModule = nullptr;
    PFN_vkQueueWaitIdle QueueWaitIdle = nullptr;
    PFN_vkDeviceWaitIdle DeviceWaitIdle = nullptr;
};

struct QueueEntry {
    DeviceDispatch* dispatch = nullptr;
};

std::shared_mutex g_instance_mutex;
std::unordered_map<uintptr_t, InstanceDispatch*> g_instances;

std::shared_mutex g_device_mutex;
std::unordered_map<uintptr_t, DeviceDispatch*> g_devices;

std::shared_mutex g_queue_mutex;
std::unordered_map<uintptr_t, QueueEntry> g_queues;

InstanceDispatch* find_instance(VkInstance instance) {
    std::shared_lock lock(g_instance_mutex);
    auto it = g_instances.find(reinterpret_cast<uintptr_t>(instance));
    return it == g_instances.end() ? nullptr : it->second;
}

DeviceDispatch* find_device(VkDevice device) {
    std::shared_lock lock(g_device_mutex);
    auto it = g_devices.find(reinterpret_cast<uintptr_t>(device));
    return it == g_devices.end() ? nullptr : it->second;
}

DeviceDispatch* find_queue(VkQueue queue) {
    std::shared_lock lock(g_queue_mutex);
    auto it = g_queues.find(reinterpret_cast<uintptr_t>(queue));
    return it == g_queues.end() ? nullptr : it->second.dispatch;
}

PFN_vkGetInstanceProcAddr fallback_gipa() {
    static PFN_vkGetInstanceProcAddr fn = nullptr;
    static std::once_flag once;
    std::call_once(once, []() {
        void* sym = dlsym(RTLD_NEXT, "vkGetInstanceProcAddr");
        if (sym) {
            PFN_vkGetInstanceProcAddr f = nullptr;
            std::memcpy(&f, &sym, sizeof(f));
            fn = f;
        }
    });
    return fn;
}

void write_report() {
    Stats& s = stats();
    const char* out = std::getenv("VELOCITY_VK_OUTPUT");
    if (!out || *out == '\0') return;

    uint64_t count = s.interval_counter.load(std::memory_order_acquire);
    size_t available = count < kMaxFrameIntervals ? static_cast<size_t>(count) : kMaxFrameIntervals;
    std::vector<double> intervals_ms;
    intervals_ms.reserve(available);
    for (size_t i = 0; i < available; ++i) {
        intervals_ms.push_back(static_cast<double>(s.intervals[i].load(std::memory_order_relaxed)) / 1e6);
    }
    std::vector<double> raw_intervals = intervals_ms;
    double mean = 0.0, p50 = 0.0, p95 = 0.0, p99 = 0.0, p999 = 0.0;
    if (!intervals_ms.empty()) {
        std::sort(intervals_ms.begin(), intervals_ms.end());
        auto pct = [&](double p) {
            double rank = (p / 100.0) * static_cast<double>(intervals_ms.size() - 1);
            size_t lo = static_cast<size_t>(rank);
            size_t hi = static_cast<size_t>(rank + 0.999999);
            if (hi >= intervals_ms.size()) hi = intervals_ms.size() - 1;
            double frac = rank - static_cast<double>(lo);
            return intervals_ms[lo] * (1.0 - frac) + intervals_ms[hi] * frac;
        };
        mean = std::accumulate(intervals_ms.begin(), intervals_ms.end(), 0.0) /
               static_cast<double>(intervals_ms.size());
        p50 = pct(50.0);
        p95 = pct(95.0);
        p99 = pct(99.0);
        p999 = pct(99.9);
    }

    std::ofstream o(out);
    if (!o) return;
    o << "{\n"
      << "  \"layer\": \"VK_LAYER_VELOCITY_diagnostics\",\n"
      << "  \"instances_created\": " << s.instance_count.load() << ",\n"
      << "  \"devices_created\": " << s.device_count.load() << ",\n"
      << "  \"queues_registered\": " << s.queue_count.load() << ",\n"
      << "  \"submit_calls\": " << s.submit_calls.load() << ",\n"
      << "  \"submit_batches\": " << s.submit_batches.load() << ",\n"
      << "  \"present_calls\": " << s.present_calls.load() << ",\n"
      << "  \"acquire_calls\": " << s.acquire_calls.load() << ",\n"
      << "  \"swapchains_created\": " << s.swapchains_created.load() << ",\n"
      << "  \"swapchains_destroyed\": " << s.swapchains_destroyed.load() << ",\n"
      << "  \"semaphores_created\": " << s.semaphores_created.load() << ",\n"
      << "  \"semaphores_destroyed\": " << s.semaphores_destroyed.load() << ",\n"
      << "  \"fences_created\": " << s.fences_created.load() << ",\n"
      << "  \"fences_destroyed\": " << s.fences_destroyed.load() << ",\n"
      << "  \"pipelines_created\": " << s.pipelines_created.load() << ",\n"
      << "  \"pipelines_destroyed\": " << s.pipelines_destroyed.load() << ",\n"
      << "  \"shader_modules_created\": " << s.shader_modules_created.load() << ",\n"
      << "  \"shader_modules_destroyed\": " << s.shader_modules_destroyed.load() << ",\n"
      << "  \"fence_wait_calls\": " << s.wait_calls.load() << ",\n"
      << "  \"fence_wait_time_ns\": " << s.wait_time_ns.load() << ",\n"
      << "  \"queue_wait_idle_calls\": " << s.queue_wait_idle_calls.load() << ",\n"
      << "  \"queue_wait_idle_time_ns\": " << s.queue_wait_idle_ns.load() << ",\n"
      << "  \"device_wait_idle_calls\": " << s.device_wait_idle_calls.load() << ",\n"
      << "  \"device_wait_idle_time_ns\": " << s.device_wait_idle_ns.load() << ",\n"
      << "  \"present_interval_samples\": " << available << ",\n"
      << "  \"present_intervals_dropped\": " << s.dropped_intervals.load() << ",\n"
      << "  \"present_interval_stats\": {\"mean_ms\": " << mean
      << ", \"p50_ms\": " << p50 << ", \"p95_ms\": " << p95
      << ", \"p99_ms\": " << p99 << ", \"p99.9_ms\": " << p999 << "},\n"
      << "  \"present_intervals_ms\": [";
    for (size_t i = 0; i < raw_intervals.size(); ++i) {
        if (i) o << ", ";
        o << raw_intervals[i];
    }
    o << "],\n"
      << "  \"limitations\": \"Present intervals are CPU present-call timestamps; GPU execution and displayed-frame timing are not observed. Fence wait times are CPU-side wait durations.\"\n"
      << "}\n";
}

} // namespace

// ---- Layer interface negotiation -------------------------------------------
extern "C" VE_LAYER_EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(
    VkNegotiateLayerInterface* pVersionStruct) {
    if (pVersionStruct == nullptr || pVersionStruct->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    if (pVersionStruct->loaderLayerInterfaceVersion >= 2) {
        pVersionStruct->loaderLayerInterfaceVersion = 2;
    } else {
        pVersionStruct->loaderLayerInterfaceVersion = 1;
    }
    pVersionStruct->pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    pVersionStruct->pfnGetDeviceProcAddr = vkGetDeviceProcAddr;
    pVersionStruct->pfnGetPhysicalDeviceProcAddr = vkGetPhysicalDeviceProcAddr;
    return VK_SUCCESS;
}

extern "C" VE_LAYER_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(
    VkInstance instance, const char* pName) {
    if (pName == nullptr) return nullptr;
    if (std::strcmp(pName, "vkGetInstanceProcAddr") == 0) {
        return reinterpret_cast<PFN_vkVoidFunction>(vkGetInstanceProcAddr);
    }
    if (std::strcmp(pName, "vkGetDeviceProcAddr") == 0) {
        return reinterpret_cast<PFN_vkVoidFunction>(vkGetDeviceProcAddr);
    }
    if (std::strcmp(pName, "vkCreateInstance") == 0) {
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkCreateInstance);
    }
    if (std::strcmp(pName, "vkDestroyInstance") == 0) {
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkDestroyInstance);
    }
    if (std::strcmp(pName, "vkCreateDevice") == 0) {
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkCreateDevice);
    }

    InstanceDispatch* d = find_instance(instance);
    if (d == nullptr) {
        PFN_vkGetInstanceProcAddr gipa = fallback_gipa();
        if (gipa) return gipa(instance, pName);
        return nullptr;
    }
    return d->gipa(instance, pName);
}

extern "C" VE_LAYER_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetPhysicalDeviceProcAddr(
    VkInstance instance, const char* pName) {
    if (pName == nullptr) return nullptr;
    InstanceDispatch* d = find_instance(instance);
    if (d && d->gpdp) {
        return d->gpdp(instance, pName);
    }
    return nullptr;
}

extern "C" VE_LAYER_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(
    VkDevice device, const char* pName) {
    if (pName == nullptr) return nullptr;
    if (std::strcmp(pName, "vkGetDeviceProcAddr") == 0) {
        return reinterpret_cast<PFN_vkVoidFunction>(vkGetDeviceProcAddr);
    }
    if (std::strcmp(pName, "vkGetDeviceQueue") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkGetDeviceQueue);
    if (std::strcmp(pName, "vkGetDeviceQueue2") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkGetDeviceQueue2);
    if (std::strcmp(pName, "vkQueueSubmit") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkQueueSubmit);
    if (std::strcmp(pName, "vkQueueSubmit2") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkQueueSubmit2);
    if (std::strcmp(pName, "vkQueuePresentKHR") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkQueuePresentKHR);
    if (std::strcmp(pName, "vkAcquireNextImageKHR") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkAcquireNextImageKHR);
    if (std::strcmp(pName, "vkAcquireNextImage2KHR") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkAcquireNextImage2KHR);
    if (std::strcmp(pName, "vkCreateSwapchainKHR") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkCreateSwapchainKHR);
    if (std::strcmp(pName, "vkDestroySwapchainKHR") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkDestroySwapchainKHR);
    if (std::strcmp(pName, "vkCreateSemaphore") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkCreateSemaphore);
    if (std::strcmp(pName, "vkDestroySemaphore") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkDestroySemaphore);
    if (std::strcmp(pName, "vkCreateFence") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkCreateFence);
    if (std::strcmp(pName, "vkDestroyFence") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkDestroyFence);
    if (std::strcmp(pName, "vkWaitForFences") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkWaitForFences);
    if (std::strcmp(pName, "vkGetFenceStatus") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkGetFenceStatus);
    if (std::strcmp(pName, "vkCreateGraphicsPipelines") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkCreateGraphicsPipelines);
    if (std::strcmp(pName, "vkDestroyPipeline") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkDestroyPipeline);
    if (std::strcmp(pName, "vkCreateShaderModule") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkCreateShaderModule);
    if (std::strcmp(pName, "vkDestroyShaderModule") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkDestroyShaderModule);
    if (std::strcmp(pName, "vkQueueWaitIdle") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkQueueWaitIdle);
    if (std::strcmp(pName, "vkDeviceWaitIdle") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(velocity_vkDeviceWaitIdle);

    DeviceDispatch* d = find_device(device);
    if (d && d->gdpa) return d->gdpa(device, pName);
    return nullptr;
}

// ---- Instance lifecycle -----------------------------------------------------
namespace {

struct InstanceChainInfo {
    VkLayerInstanceCreateInfo* info = nullptr;
    VkLayerInstanceLink* link = nullptr;
};

InstanceChainInfo find_instance_chain(const void* pNext) {
    InstanceChainInfo out;
    const auto* node = static_cast<const VkBaseInStructure*>(pNext);
    while (node) {
        if (node->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO) {
            auto* info = const_cast<VkLayerInstanceCreateInfo*>(
                reinterpret_cast<const VkLayerInstanceCreateInfo*>(node));
            if (info->function == VK_LAYER_LINK_INFO && info->u.pLayerInfo) {
                out.info = info;
                out.link = info->u.pLayerInfo;
                return out;
            }
        }
        node = node->pNext;
    }
    return out;
}

struct DeviceChainInfo {
    VkLayerDeviceCreateInfo* info = nullptr;
    VkLayerDeviceLink* link = nullptr;
};

DeviceChainInfo find_device_chain(const void* pNext) {
    DeviceChainInfo out;
    const auto* node = static_cast<const VkBaseInStructure*>(pNext);
    while (node) {
        if (node->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO) {
            auto* info = const_cast<VkLayerDeviceCreateInfo*>(
                reinterpret_cast<const VkLayerDeviceCreateInfo*>(node));
            if (info->function == VK_LAYER_LINK_INFO && info->u.pLayerInfo) {
                out.info = info;
                out.link = info->u.pLayerInfo;
                return out;
            }
        }
        node = node->pNext;
    }
    return out;
}

DeviceDispatch* create_device_dispatch(VkDevice device, PFN_vkGetDeviceProcAddr gdpa) {
    auto* d = new DeviceDispatch();
    d->gdpa = gdpa;
    d->DestroyDevice = reinterpret_cast<PFN_vkDestroyDevice>(gdpa(device, "vkDestroyDevice"));
    d->GetDeviceQueue = reinterpret_cast<PFN_vkGetDeviceQueue>(gdpa(device, "vkGetDeviceQueue"));
    d->GetDeviceQueue2 = reinterpret_cast<PFN_vkGetDeviceQueue2>(gdpa(device, "vkGetDeviceQueue2"));
    d->QueueSubmit = reinterpret_cast<PFN_vkQueueSubmit>(gdpa(device, "vkQueueSubmit"));
    d->QueueSubmit2 = reinterpret_cast<PFN_vkQueueSubmit2>(gdpa(device, "vkQueueSubmit2"));
    d->QueuePresentKHR = reinterpret_cast<PFN_vkQueuePresentKHR>(gdpa(device, "vkQueuePresentKHR"));
    d->AcquireNextImageKHR = reinterpret_cast<PFN_vkAcquireNextImageKHR>(gdpa(device, "vkAcquireNextImageKHR"));
    d->AcquireNextImage2KHR = reinterpret_cast<PFN_vkAcquireNextImage2KHR>(gdpa(device, "vkAcquireNextImage2KHR"));
    d->CreateSwapchainKHR = reinterpret_cast<PFN_vkCreateSwapchainKHR>(gdpa(device, "vkCreateSwapchainKHR"));
    d->DestroySwapchainKHR = reinterpret_cast<PFN_vkDestroySwapchainKHR>(gdpa(device, "vkDestroySwapchainKHR"));
    d->CreateSemaphore = reinterpret_cast<PFN_vkCreateSemaphore>(gdpa(device, "vkCreateSemaphore"));
    d->DestroySemaphore = reinterpret_cast<PFN_vkDestroySemaphore>(gdpa(device, "vkDestroySemaphore"));
    d->CreateFence = reinterpret_cast<PFN_vkCreateFence>(gdpa(device, "vkCreateFence"));
    d->DestroyFence = reinterpret_cast<PFN_vkDestroyFence>(gdpa(device, "vkDestroyFence"));
    d->WaitForFences = reinterpret_cast<PFN_vkWaitForFences>(gdpa(device, "vkWaitForFences"));
    d->GetFenceStatus = reinterpret_cast<PFN_vkGetFenceStatus>(gdpa(device, "vkGetFenceStatus"));
    d->CreateGraphicsPipelines = reinterpret_cast<PFN_vkCreateGraphicsPipelines>(gdpa(device, "vkCreateGraphicsPipelines"));
    d->DestroyPipeline = reinterpret_cast<PFN_vkDestroyPipeline>(gdpa(device, "vkDestroyPipeline"));
    d->CreateShaderModule = reinterpret_cast<PFN_vkCreateShaderModule>(gdpa(device, "vkCreateShaderModule"));
    d->DestroyShaderModule = reinterpret_cast<PFN_vkDestroyShaderModule>(gdpa(device, "vkDestroyShaderModule"));
    d->QueueWaitIdle = reinterpret_cast<PFN_vkQueueWaitIdle>(gdpa(device, "vkQueueWaitIdle"));
    d->DeviceWaitIdle = reinterpret_cast<PFN_vkDeviceWaitIdle>(gdpa(device, "vkDeviceWaitIdle"));
    return d;
}

} // namespace

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateInstance(
    const VkInstanceCreateInfo* pCreateInfo, const VkAllocationCallbacks* pAllocator,
    VkInstance* pInstance) {
    if (pCreateInfo == nullptr || pInstance == nullptr) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    InstanceChainInfo chain = find_instance_chain(pCreateInfo->pNext);
    if (chain.info == nullptr) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    PFN_vkGetInstanceProcAddr next_gipa = chain.link->pfnNextGetInstanceProcAddr;
    PFN_GetPhysicalDeviceProcAddr next_gpdp = chain.link->pfnNextGetPhysicalDeviceProcAddr;
    // Advance the chain for the next layer.
    chain.info->u.pLayerInfo = chain.link->pNext;

    auto create_fn = reinterpret_cast<PFN_vkCreateInstance>(
        next_gipa(VK_NULL_HANDLE, "vkCreateInstance"));
    if (!create_fn) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult res = create_fn(pCreateInfo, pAllocator, pInstance);
    if (res != VK_SUCCESS) return res;

    auto* d = new InstanceDispatch();
    d->gipa = next_gipa;
    d->gpdp = next_gpdp;
    d->DestroyInstance = reinterpret_cast<PFN_vkDestroyInstance>(
        next_gipa(*pInstance, "vkDestroyInstance"));
    d->CreateDevice = reinterpret_cast<PFN_vkCreateDevice>(
        next_gipa(*pInstance, "vkCreateDevice"));
    d->EnumeratePhysicalDevices = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(
        next_gipa(*pInstance, "vkEnumeratePhysicalDevices"));
    d->GetPhysicalDeviceProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
        next_gipa(*pInstance, "vkGetPhysicalDeviceProperties"));
    {
        std::unique_lock lock(g_instance_mutex);
        g_instances[reinterpret_cast<uintptr_t>(*pInstance)] = d;
    }
    ++stats().instance_count;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL velocity_vkDestroyInstance(
    VkInstance instance, const VkAllocationCallbacks* pAllocator) {
    InstanceDispatch* d = nullptr;
    {
        std::unique_lock lock(g_instance_mutex);
        auto it = g_instances.find(reinterpret_cast<uintptr_t>(instance));
        if (it != g_instances.end()) {
            d = it->second;
            g_instances.erase(it);
        }
    }
    if (d && d->DestroyInstance) d->DestroyInstance(instance, pAllocator);
    delete d;
    bool empty = false;
    {
        std::shared_lock lock(g_instance_mutex);
        empty = g_instances.empty();
    }
    if (empty) write_report();
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateDevice(
    VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo* pCreateInfo,
    const VkAllocationCallbacks* pAllocator, VkDevice* pDevice) {
    if (pCreateInfo == nullptr || pDevice == nullptr) return VK_ERROR_INITIALIZATION_FAILED;
    DeviceChainInfo chain = find_device_chain(pCreateInfo->pNext);
    if (chain.info == nullptr) return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkGetInstanceProcAddr next_gipa = chain.link->pfnNextGetInstanceProcAddr;
    PFN_vkGetDeviceProcAddr next_gdpa = chain.link->pfnNextGetDeviceProcAddr;
    chain.info->u.pLayerInfo = chain.link->pNext;

    auto create_fn = reinterpret_cast<PFN_vkCreateDevice>(
        next_gipa(VK_NULL_HANDLE, "vkCreateDevice"));
    if (!create_fn) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult res = create_fn(physicalDevice, pCreateInfo, pAllocator, pDevice);
    if (res != VK_SUCCESS) return res;

    DeviceDispatch* d = create_device_dispatch(*pDevice, next_gdpa);
    {
        std::unique_lock lock(g_device_mutex);
        g_devices[reinterpret_cast<uintptr_t>(*pDevice)] = d;
    }
    ++stats().device_count;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL velocity_vkDestroyDevice(
    VkDevice device, const VkAllocationCallbacks* pAllocator) {
    DeviceDispatch* d = nullptr;
    {
        std::unique_lock lock(g_device_mutex);
        auto it = g_devices.find(reinterpret_cast<uintptr_t>(device));
        if (it != g_devices.end()) {
            d = it->second;
            g_devices.erase(it);
        }
    }
    if (d) {
        std::unique_lock qlock(g_queue_mutex);
        for (auto qit = g_queues.begin(); qit != g_queues.end();) {
            if (qit->second.dispatch == d) qit = g_queues.erase(qit);
            else ++qit;
        }
    }
    if (d && d->DestroyDevice) d->DestroyDevice(device, pAllocator);
    delete d;
}

// ---- Device-level hooks -----------------------------------------------------
VKAPI_ATTR void VKAPI_CALL velocity_vkGetDeviceQueue(
    VkDevice device, uint32_t queueFamilyIndex, uint32_t queueIndex, VkQueue* pQueue) {
    DeviceDispatch* d = find_device(device);
    if (!d || !d->GetDeviceQueue) return;
    d->GetDeviceQueue(device, queueFamilyIndex, queueIndex, pQueue);
    if (pQueue && *pQueue) {
        std::unique_lock lock(g_queue_mutex);
        g_queues[reinterpret_cast<uintptr_t>(*pQueue)] = QueueEntry{d};
        ++stats().queue_count;
    }
}

VKAPI_ATTR void VKAPI_CALL velocity_vkGetDeviceQueue2(
    VkDevice device, const VkDeviceQueueInfo2* pQueueInfo, VkQueue* pQueue) {
    DeviceDispatch* d = find_device(device);
    if (!d || !d->GetDeviceQueue2) return;
    d->GetDeviceQueue2(device, pQueueInfo, pQueue);
    if (pQueue && *pQueue) {
        std::unique_lock lock(g_queue_mutex);
        g_queues[reinterpret_cast<uintptr_t>(*pQueue)] = QueueEntry{d};
        ++stats().queue_count;
    }
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkQueueSubmit(
    VkQueue queue, uint32_t submitCount, const VkSubmitInfo* pSubmits, VkFence fence) {
    ++stats().submit_calls;
    stats().submit_batches += submitCount;
    DeviceDispatch* d = find_queue(queue);
    if (d && d->QueueSubmit) return d->QueueSubmit(queue, submitCount, pSubmits, fence);
    return VK_ERROR_DEVICE_LOST;
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkQueueSubmit2(
    VkQueue queue, uint32_t submitCount, const VkSubmitInfo2* pSubmits, VkFence fence) {
    ++stats().submit_calls;
    stats().submit_batches += submitCount;
    DeviceDispatch* d = find_queue(queue);
    if (d && d->QueueSubmit2) return d->QueueSubmit2(queue, submitCount, pSubmits, fence);
    return VK_ERROR_EXTENSION_NOT_PRESENT;
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkQueuePresentKHR(
    VkQueue queue, const VkPresentInfoKHR* pPresentInfo) {
    ++stats().present_calls;
    record_present_interval();
    DeviceDispatch* d = find_queue(queue);
    if (d && d->QueuePresentKHR) return d->QueuePresentKHR(queue, pPresentInfo);
    return VK_ERROR_DEVICE_LOST;
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkAcquireNextImageKHR(
    VkDevice device, VkSwapchainKHR swapchain, uint64_t timeout, VkSemaphore semaphore,
    VkFence fence, uint32_t* pImageIndex) {
    ++stats().acquire_calls;
    DeviceDispatch* d = find_device(device);
    if (d && d->AcquireNextImageKHR)
        return d->AcquireNextImageKHR(device, swapchain, timeout, semaphore, fence, pImageIndex);
    return VK_ERROR_DEVICE_LOST;
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkAcquireNextImage2KHR(
    VkDevice device, const VkAcquireNextImageInfoKHR* pAcquireInfo, uint32_t* pImageIndex) {
    ++stats().acquire_calls;
    DeviceDispatch* d = find_device(device);
    if (d && d->AcquireNextImage2KHR)
        return d->AcquireNextImage2KHR(device, pAcquireInfo, pImageIndex);
    return VK_ERROR_EXTENSION_NOT_PRESENT;
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateSwapchainKHR(
    VkDevice device, const VkSwapchainCreateInfoKHR* pCreateInfo,
    const VkAllocationCallbacks* pAllocator, VkSwapchainKHR* pSwapchain) {
    ++stats().swapchains_created;
    DeviceDispatch* d = find_device(device);
    if (d && d->CreateSwapchainKHR)
        return d->CreateSwapchainKHR(device, pCreateInfo, pAllocator, pSwapchain);
    return VK_ERROR_EXTENSION_NOT_PRESENT;
}

VKAPI_ATTR void VKAPI_CALL velocity_vkDestroySwapchainKHR(
    VkDevice device, VkSwapchainKHR swapchain, const VkAllocationCallbacks* pAllocator) {
    ++stats().swapchains_destroyed;
    DeviceDispatch* d = find_device(device);
    if (d && d->DestroySwapchainKHR) d->DestroySwapchainKHR(device, swapchain, pAllocator);
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateSemaphore(
    VkDevice device, const VkSemaphoreCreateInfo* pCreateInfo,
    const VkAllocationCallbacks* pAllocator, VkSemaphore* pSemaphore) {
    ++stats().semaphores_created;
    DeviceDispatch* d = find_device(device);
    if (d && d->CreateSemaphore)
        return d->CreateSemaphore(device, pCreateInfo, pAllocator, pSemaphore);
    return VK_ERROR_DEVICE_LOST;
}

VKAPI_ATTR void VKAPI_CALL velocity_vkDestroySemaphore(
    VkDevice device, VkSemaphore semaphore, const VkAllocationCallbacks* pAllocator) {
    ++stats().semaphores_destroyed;
    DeviceDispatch* d = find_device(device);
    if (d && d->DestroySemaphore) d->DestroySemaphore(device, semaphore, pAllocator);
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateFence(
    VkDevice device, const VkFenceCreateInfo* pCreateInfo,
    const VkAllocationCallbacks* pAllocator, VkFence* pFence) {
    ++stats().fences_created;
    DeviceDispatch* d = find_device(device);
    if (d && d->CreateFence)
        return d->CreateFence(device, pCreateInfo, pAllocator, pFence);
    return VK_ERROR_DEVICE_LOST;
}

VKAPI_ATTR void VKAPI_CALL velocity_vkDestroyFence(
    VkDevice device, VkFence fence, const VkAllocationCallbacks* pAllocator) {
    ++stats().fences_destroyed;
    DeviceDispatch* d = find_device(device);
    if (d && d->DestroyFence) d->DestroyFence(device, fence, pAllocator);
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkWaitForFences(
    VkDevice device, uint32_t fenceCount, const VkFence* pFences, VkBool32 waitAll,
    uint64_t timeout) {
    auto t0 = std::chrono::steady_clock::now();
    DeviceDispatch* d = find_device(device);
    VkResult res = (d && d->WaitForFences)
                       ? d->WaitForFences(device, fenceCount, pFences, waitAll, timeout)
                       : VK_ERROR_DEVICE_LOST;
    auto t1 = std::chrono::steady_clock::now();
    ++stats().wait_calls;
    stats().wait_time_ns += static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    return res;
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkGetFenceStatus(VkDevice device, VkFence fence) {
    DeviceDispatch* d = find_device(device);
    if (d && d->GetFenceStatus) return d->GetFenceStatus(device, fence);
    return VK_ERROR_DEVICE_LOST;
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateGraphicsPipelines(
    VkDevice device, VkPipelineCache pipelineCache, uint32_t createInfoCount,
    const VkGraphicsPipelineCreateInfo* pCreateInfos,
    const VkAllocationCallbacks* pAllocator, VkPipeline* pPipelines) {
    stats().pipelines_created += createInfoCount;
    DeviceDispatch* d = find_device(device);
    if (d && d->CreateGraphicsPipelines)
        return d->CreateGraphicsPipelines(device, pipelineCache, createInfoCount, pCreateInfos,
                                          pAllocator, pPipelines);
    return VK_ERROR_DEVICE_LOST;
}

VKAPI_ATTR void VKAPI_CALL velocity_vkDestroyPipeline(
    VkDevice device, VkPipeline pipeline, const VkAllocationCallbacks* pAllocator) {
    ++stats().pipelines_destroyed;
    DeviceDispatch* d = find_device(device);
    if (d && d->DestroyPipeline) d->DestroyPipeline(device, pipeline, pAllocator);
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkCreateShaderModule(
    VkDevice device, const VkShaderModuleCreateInfo* pCreateInfo,
    const VkAllocationCallbacks* pAllocator, VkShaderModule* pShaderModule) {
    ++stats().shader_modules_created;
    DeviceDispatch* d = find_device(device);
    if (d && d->CreateShaderModule)
        return d->CreateShaderModule(device, pCreateInfo, pAllocator, pShaderModule);
    return VK_ERROR_DEVICE_LOST;
}

VKAPI_ATTR void VKAPI_CALL velocity_vkDestroyShaderModule(
    VkDevice device, VkShaderModule shaderModule, const VkAllocationCallbacks* pAllocator) {
    ++stats().shader_modules_destroyed;
    DeviceDispatch* d = find_device(device);
    if (d && d->DestroyShaderModule) d->DestroyShaderModule(device, shaderModule, pAllocator);
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkQueueWaitIdle(VkQueue queue) {
    auto t0 = std::chrono::steady_clock::now();
    DeviceDispatch* d = find_queue(queue);
    VkResult res = (d && d->QueueWaitIdle) ? d->QueueWaitIdle(queue) : VK_ERROR_DEVICE_LOST;
    auto t1 = std::chrono::steady_clock::now();
    ++stats().queue_wait_idle_calls;
    stats().queue_wait_idle_ns += static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    return res;
}

VKAPI_ATTR VkResult VKAPI_CALL velocity_vkDeviceWaitIdle(VkDevice device) {
    auto t0 = std::chrono::steady_clock::now();
    DeviceDispatch* d = find_device(device);
    VkResult res = (d && d->DeviceWaitIdle) ? d->DeviceWaitIdle(device) : VK_ERROR_DEVICE_LOST;
    auto t1 = std::chrono::steady_clock::now();
    ++stats().device_wait_idle_calls;
    stats().device_wait_idle_ns += static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    return res;
}
