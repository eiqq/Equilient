#include "gpu.h"
#include "log.h"
#include "pipeline_cache.h"
#include <future>
#include "profile.h"

#include "gen/pipelines.h"

#include "../third_party/volk/volk.h"

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#pragma warning(push, 0)
#include "../third_party/vma/vk_mem_alloc.h"
#pragma warning(pop)

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <unordered_map>

extern "C" __declspec(dllimport) int __stdcall SetThreadPriority(void*, int);
extern "C" __declspec(dllimport) void* __stdcall GetCurrentProcess();
extern "C" __declspec(dllimport) int __stdcall TerminateProcess(void*, unsigned);

namespace mc::gpu {
namespace {

void check(VkResult r, const char* what) {
    if (r == VK_SUCCESS) return;
    const std::string text = std::string("Vulkan error: ") + what + " (" + std::to_string(int(r)) + ")";
    if (r == VK_ERROR_OUT_OF_DEVICE_MEMORY || r == VK_ERROR_OUT_OF_HOST_MEMORY) throw OutOfMemory(text);
    throw std::runtime_error(text);
}

std::vector<std::string> split(std::string_view s, char sep) {
    std::vector<std::string> out;
    if (s.empty()) return out;
    for (std::size_t at = 0;;) {
        const std::size_t end = s.find(sep, at);
        out.emplace_back(s.substr(at, end - at));
        if (end == std::string_view::npos) return out;
        at = end + 1;
    }
}

std::size_t texelSize(VkFormat f) {
    switch (f) {
        case VK_FORMAT_R8_UNORM: case VK_FORMAT_R8_UINT: case VK_FORMAT_R8_SINT: return 1;
        case VK_FORMAT_R8G8_UNORM: case VK_FORMAT_R16_SFLOAT: return 2;
        case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_B8G8R8A8_UNORM: case VK_FORMAT_R32_UINT: case VK_FORMAT_R32_SFLOAT: case VK_FORMAT_D32_SFLOAT: case VK_FORMAT_R16G16_SFLOAT: return 4;
        case VK_FORMAT_R16G16B16A16_UNORM: case VK_FORMAT_R16G16B16A16_SFLOAT: return 8;
        case VK_FORMAT_R32G32B32A32_UINT: case VK_FORMAT_R32G32B32A32_SFLOAT: return 16;
        default: throw std::runtime_error("크기를 모르는 텍스처 형식 " + std::to_string(int(f)));
    }
}

PipelineInfo parse(std::string_view line) {
    std::vector<std::string> c;
    for (std::size_t at = 0;;) {  // 빈 칸도 살려서 자른다
        const std::size_t end = line.find('\t', at);
        c.emplace_back(line.substr(at, end - at));
        if (end == std::string_view::npos) break;
        at = end + 1;
    }
    PipelineInfo p;
    p.name = c[0], p.kind = c[1], p.vertexShader = c[2], p.fragmentShader = c[3];
    for (const auto& d : split(c[4], ';')) {
        const auto eq = d.find('=');
        p.defines.push_back(eq == std::string::npos ? Define{d, ""} : Define{d.substr(0, eq), d.substr(eq + 1)});
    }
    p.topologyName = c[5];
    p.topology = VkPrimitiveTopology(std::stoi(c[6]));
    p.polygonMode = VkPolygonMode(std::stoi(c[7]));
    p.cull = c[8] == "1";
    if (c[9] != "-") {
        const auto d = split(c[9], ',');
        p.hasDepth = true;
        p.depthCompare = VkCompareOp(std::stoi(d[0]));
        p.depthWrite = d[1] == "1";
        p.depthBiasSlope = std::stof(d[2]);
        p.depthBiasConstant = std::stof(d[3]);
    }
    p.pushConstantSize = std::stoi(c[10]);
    for (const auto& text : split(c[11], '|')) {
        PipelineInfo::Target t;
        if (text != "-") {
            const auto v = split(text, ',');
            t.used = true;
            t.format = VkFormat(std::stoi(v[0]));
            t.blend.colorWriteMask = VkColorComponentFlags(std::stoi(v[1]));
            if (v.size() > 2) {
                t.blend.blendEnable = VK_TRUE;
                t.blend.srcColorBlendFactor = VkBlendFactor(std::stoi(v[2]));
                t.blend.dstColorBlendFactor = VkBlendFactor(std::stoi(v[3]));
                t.blend.colorBlendOp = VkBlendOp(std::stoi(v[4]));
                t.blend.srcAlphaBlendFactor = VkBlendFactor(std::stoi(v[5]));
                t.blend.dstAlphaBlendFactor = VkBlendFactor(std::stoi(v[6]));
                t.blend.alphaBlendOp = VkBlendOp(std::stoi(v[7]));
            }
        }
        p.targets.push_back(t);
    }
    int slot = 0;
    for (const auto& text : split(c[12], '|')) {
        if (text != "-") {
            const auto colon = text.find(':');
            const auto head = split(text.substr(0, colon), ',');
            PipelineInfo::VertexBinding b{slot, std::stoi(head[0]), std::stoi(head[1]), {}};
            for (const auto& e : split(text.substr(colon + 1), ';')) {
                const auto v = split(e, '@');
                b.elements.push_back({v[0], std::stoi(v[1]), VkFormat(std::stoi(v[2]))});
            }
            p.vertexBindings.push_back(std::move(b));
        }
        slot++;
    }
    for (const auto& u : split(c[13], ';')) {
        const auto v = split(u, ':');
        p.uniforms.push_back({v[0], VkDescriptorType(std::stoi(v[1])), VkFormat(std::stoi(v[2]))});
#if MC >= 260400
        if (p.uniforms.back().type == VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT) p.uniforms.back().type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, p.readsTargets = true;
#endif
    }
    return p;
}

// SPIR-V 에서 이름과 바인딩 자리를 찾는다. 바닐라는 spirv-cross 로 하지만 필요한 것은 이것뿐이다.
struct Reflection {
    struct Variable {
        std::string name;
        std::size_t bindingAt = 0, setAt = 0;  // 고쳐 쓸 단어 위치
        int location = -1;
        bool texelBuffer = false, uniformBlock = false;
    };
    std::vector<Variable> inputs, descriptors;

    explicit Reflection(const std::vector<std::uint32_t>& w) {
        enum { OpName = 5, OpTypeImage = 25, OpTypeSampledImage = 27, OpTypePointer = 32, OpVariable = 59, OpDecorate = 71 };
        enum { BuiltIn = 11, Location = 30, Binding = 33, DescriptorSet = 34 };
        enum { UniformConstant = 0, Input = 1, Uniform = 2 };
        struct Decoration { std::size_t binding = 0, set = 0; int location = -1; bool builtin = false; };
        std::map<std::uint32_t, std::string> names;
        std::map<std::uint32_t, Decoration> decorations;
        std::map<std::uint32_t, std::uint32_t> pointee, imageDim, sampledImage;
        struct Raw { std::uint32_t id, type, storage; };
        std::vector<Raw> variables;
        for (std::size_t i = 5; i < w.size(); i += w[i] >> 16) {
            switch (w[i] & 0xffff) {
                case OpName: names[w[i + 1]] = reinterpret_cast<const char*>(&w[i + 2]); break;
                case OpTypeImage: imageDim[w[i + 1]] = w[i + 3]; break;
                case OpTypeSampledImage: sampledImage[w[i + 1]] = w[i + 2]; break;
                case OpTypePointer: pointee[w[i + 1]] = w[i + 3]; break;
                case OpVariable: variables.push_back({w[i + 2], w[i + 1], w[i + 3]}); break;
                case OpDecorate: {
                    Decoration& d = decorations[w[i + 1]];
                    if (w[i + 2] == BuiltIn) d.builtin = true;
                    if (w[i + 2] == Location) d.location = int(w[i + 3]);
                    if (w[i + 2] == Binding) d.binding = i + 3;
                    if (w[i + 2] == DescriptorSet) d.set = i + 3;
                    break;
                }
            }
        }
        for (const Raw& v : variables) {
            const Decoration d = decorations[v.id];
            const std::uint32_t type = pointee[v.type];
            Variable out{names[v.id], d.binding, d.set, d.location};
            if (v.storage == Input && !d.builtin) inputs.push_back(out);
            if (v.storage == Uniform) {
                out.name = names[type];  // 유니폼 블록은 블록 이름으로 찾는다
                out.uniformBlock = true;
                descriptors.push_back(out);
            }
            if (v.storage == UniformConstant) {
                const auto image = sampledImage.count(type) ? sampledImage[type] : type;
                out.texelBuffer = imageDim[image] == 5;  // DimBuffer
                descriptors.push_back(out);
            }
        }
    }
};

}  // namespace

const std::vector<PipelineInfo>& PipelineInfo::all() {
    static const std::vector<PipelineInfo> list = [] {
        std::vector<PipelineInfo> out;
        for (std::string_view line : gen::kPipelines) out.push_back(parse(line));
        return out;
    }();
    return list;
}

const PipelineInfo& PipelineInfo::get(std::string_view name) {
    // 표는 RenderPipelines 의 필드 이름이다. 등록할 때의 이름이 필드와 다른 둘은 그 이름으로도 찾는다
    if (name == "minecraft:pipeline/armor_translucent") name = "minecraft:pipeline/wolf_armor_cracks";
    if (name == "minecraft:pipeline/entity_solid_offset_forward") name = "minecraft:pipeline/entity_solid_z_offset_forward";
    for (const PipelineInfo& p : all())
        if (p.name == name) return p;
    throw std::runtime_error("없는 파이프라인: " + std::string(name));
}

// 일을 받은 차례대로 다른 스레드에서 한다
class Sender {
public:
    ~Sender() {
        {
            std::lock_guard guard(lock);
            stop = true;
        }
        wake.notify_all();
        if (thread.joinable()) thread.join();
    }
    std::uint64_t post(std::function<void()> job) {
        std::unique_lock guard(lock);
        rethrow();
        if (!thread.joinable()) {
            thread = std::thread([this] { run(); });
            if (std::thread::hardware_concurrency() > 4) SetThreadPriority(thread.native_handle(), 2);  // 그리는 스레드가 이 스레드를 기다리므로 같이 올린다 (THREAD_PRIORITY_HIGHEST)
        }
        jobs.push_back(std::move(job));
        const std::uint64_t ticket = ++given;
        guard.unlock();
        wake.notify_one();
        return ticket;
    }
    void wait(std::uint64_t ticket) {  // 그 일까지 끝나기를
        std::unique_lock guard(lock);
        ready.wait(guard, [&] { return done >= ticket || error; });
        rethrow();
    }
    void wait() { wait(given); }

private:
    std::mutex lock;
    std::condition_variable wake, ready;
    std::deque<std::function<void()>> jobs;
    std::uint64_t given = 0, done = 0;
    std::exception_ptr error;
    bool stop = false;
    std::thread thread;

    void rethrow() {
        if (error) std::rethrow_exception(error);
    }
    void run() {
        std::unique_lock guard(lock);
        for (;;) {
            wake.wait(guard, [&] { return stop || !jobs.empty(); });
            if (jobs.empty() || error) return;
            const auto job = std::move(jobs.front());
            jobs.pop_front();
            guard.unlock();
            std::exception_ptr failed;
            try {
                job();
            } catch (...) {
                failed = std::current_exception();
            }
            guard.lock();
            done++, error = failed;
            ready.notify_all();
        }
    }
};

struct Device::Impl {
    bool independentBlend = false;
    Sender sender;
    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    VkDevice device = VK_NULL_HANDLE;
    std::uint32_t family = 0;
    VkQueue queue = VK_NULL_HANDLE;
    VmaAllocator vma = nullptr;
    VmaPool last = nullptr;  // Keep::Last 가 모이는 덩이. 순위는 덩이째로 매긴다
    bool ranked = false, counted = false;  // 순위를 줄 수 있나, 몫을 물을 수 있나
    std::atomic<int> messages{0};

    struct Frame {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        bool recording = false, pending = false;
        std::uint64_t ticket = 0;  // 다른 스레드에 맡긴 제출
        std::vector<std::function<void()>> garbage;
        std::vector<Buffer> blocks;  // 이번 프레임에만 쓰는 메모리
        std::size_t block = 0, used = 0;
        VkQueryPool times = VK_NULL_HANDLE;
        std::vector<const char*> marks;
    };
    std::map<std::string, double> spent;  // 단계 이름 -> 밀리초
    int timed = 0;
    Frame frames[2];  // 바닐라 MAX_SUBMITS_IN_FLIGHT
    struct Job {
        std::shared_ptr<void> result;
        std::future<void> worker;
    };
    std::deque<Job> jobs;
    bool closing = false;
    int current = 0;
    bool inPass = false;
    // 패스는 겹치지 않으므로 임시 메모리만 돌려 쓴다.
    std::vector<RenderPass::Bound> bindings;
    std::vector<VkRenderingAttachmentInfo> attachments;
    std::recursive_mutex lock;
    std::array<double, 3> lately{};  // 프레임 하나에 GPU 가 쓴 시간 (TimerQuery)
    std::size_t took = 0;
    std::map<SamplerInfo, VkSampler> samplers;
    BufferPtr quads, lines;
    int quadCount = 0, lineCount = 0;

    VkCommandBuffer commands() {
        Frame& f = frames[current];
        if (!f.recording) {
            finish(f);
            check(vkResetCommandPool(device, f.pool, 0), "명령 풀 되감기");
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            check(vkBeginCommandBuffer(f.cmd, &begin), "명령 기록 시작");
            f.recording = true;
            f.block = f.used = 0;
        }
        return f.cmd;
    }

    void finish(Frame& f) {
        if (f.pending) {
            { PROFILE(" GPU 기다리기"); sender.wait(f.ticket), check(vkWaitForFences(device, 1, &f.fence, VK_TRUE, UINT64_MAX), "GPU 기다리기"); }
            check(vkResetFences(device, 1, &f.fence), "펜스 되감기");
            f.pending = false;
            if (f.marks.size() > 1) {
                std::vector<std::uint64_t> at(f.marks.size());
                if (vkGetQueryPoolResults(device, f.times, 0, std::uint32_t(at.size()), at.size() * 8, at.data(), 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS) {
                    lately[took++ % lately.size()] = double(at.back() - at.front()) * double(properties.limits.timestampPeriod) / 1e9;
                    for (std::size_t i = 1; i < at.size(); i++) spent[f.marks[i]] += double(at[i] - at[i - 1]) * double(properties.limits.timestampPeriod) / 1e6;
                    timed++;
                }
            }
        }
        f.marks.clear();
        std::vector<std::function<void()>> garbage;
        {
            std::lock_guard guard(lock);
            garbage.swap(f.garbage);
        }
        for (auto& g : garbage) g();
    }

    // 버퍼의 뷰(구름의 면 목록)는 한 번만 만들고 버퍼와 함께 지운다. 그릴 때마다 만들면, 내보내는 스레드가 다음 화면 버퍼를 기다리며
    // 드라이버의 자물쇠를 쥐고 있는 동안 그리는 스레드가 여기서 같이 멈춘다 (창을 숨기고 잴 때 프레임마다 4.5 ms 였다)
    std::map<std::tuple<VkBuffer, VkDeviceSize, VkDeviceSize, VkFormat>, VkBufferView> views;
    VkBufferView bufferView(const Slice& s, VkFormat format) {
        const auto [it, fresh] = views.try_emplace({s.buffer, s.offset, s.length, format});
        if (fresh) {
            VkBufferViewCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO};
            info.buffer = s.buffer, info.format = format, info.offset = s.offset, info.range = s.length;
            check(vkCreateBufferView(device, &info, nullptr, &it->second), "버퍼 뷰 만들기");
        }
        return it->second;
    }
    void destroy(VkBuffer buffer, VmaAllocation memory) {
        for (auto it = views.lower_bound({buffer, 0, 0, VK_FORMAT_UNDEFINED}); it != views.end() && std::get<0>(it->first) == buffer; it = views.erase(it)) vkDestroyBufferView(device, it->second, nullptr);
        vmaDestroyBuffer(vma, buffer, memory);
    }

    // GPU 가 다 쓴 뒤에 지운다
    void retire(std::function<void()> destroy) {
        if (closing) return destroy();  // GPU 는 이미 쉬고 있다
        std::lock_guard guard(lock);
        commands();
        frames[current].garbage.push_back(std::move(destroy));
    }

    Buffer makeBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VmaAllocationCreateFlags flags) {
        Buffer b;
        b.size = size;
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = usage;
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO;
        alloc.priority = 0.5f;
        alloc.flags = flags;
        VmaAllocationInfo got{};
        check(vmaCreateBuffer(vma, &info, &alloc, &b.handle, &b.memory, &got), "버퍼 만들기");
        b.mapped = static_cast<std::uint8_t*>(got.pMappedData);
        return b;
    }
};

static VKAPI_ATTR VkBool32 VKAPI_CALL onMessage(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT,
                                                const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    auto& messages = *static_cast<std::atomic<int>*>(user);
    if (messages++ < 10) logWarn("[Vulkan 검증] %s", data->pMessage);
    return VK_FALSE;
}

Device::Device(bool validation, const std::vector<const char*>& instanceExtensions, bool guarded) : d(std::make_unique<Impl>()) {
    check(volkInitialize(), "opening vulkan-1.dll");
    std::vector<const char*> layers, extensions = instanceExtensions;
    if (validation) {
        layers.push_back("VK_LAYER_KHRONOS_validation");
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    info.enabledLayerCount = std::uint32_t(layers.size());
    info.ppEnabledLayerNames = layers.data();
    info.enabledExtensionCount = std::uint32_t(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    check(vkCreateInstance(&info, nullptr, &d->instance), validation ? "인스턴스 만들기 (검증 레이어를 못 찾았을 수 있음)" : "인스턴스 만들기");
    volkLoadInstance(d->instance);
    if (validation) {
        VkDebugUtilsMessengerCreateInfoEXT m{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        m.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        m.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
        m.pfnUserCallback = onMessage;
        m.pUserData = &d->messages;
        check(vkCreateDebugUtilsMessengerEXT(d->instance, &m, nullptr, &d->messenger), "검증 알림 만들기");
    }

    std::uint32_t count = 0;
    vkEnumeratePhysicalDevices(d->instance, &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(d->instance, &count, devices.data());
    if (devices.empty()) throw std::runtime_error("No graphics card with Vulkan support was found");
    d->physical = devices[0];
    for (VkPhysicalDevice p : devices) {
        vkGetPhysicalDeviceProperties(p, &d->properties);
        if (d->properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            d->physical = p;
            break;
        }
    }
    vkGetPhysicalDeviceProperties(d->physical, &d->properties);

    vkGetPhysicalDeviceQueueFamilyProperties(d->physical, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(d->physical, &count, families.data());
    for (std::uint32_t i = count; i-- > 0;)
        if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) d->family = i;

    // 바닐라 VulkanFeatureSets 의 필수 기능 + 와이어프레임
    VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT divisor{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT};
    divisor.vertexAttributeInstanceRateDivisor = VK_TRUE;
    VkPhysicalDeviceDynamicRenderingFeatures dynamic{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES, &divisor};
    dynamic.dynamicRendering = VK_TRUE;
    VkPhysicalDeviceSynchronization2Features sync2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES, &dynamic};
    sync2.synchronization2 = VK_TRUE;
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &sync2};
    v12.timelineSemaphore = VK_TRUE;
    v12.hostQueryReset = VK_TRUE;
    VkPhysicalDeviceVulkan11Features v11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &v12};
    v11.shaderDrawParameters = VK_TRUE;
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v11};
    VkPhysicalDeviceFeatures available{};
    vkGetPhysicalDeviceFeatures(d->physical,&available);
    d->independentBlend = guarded && available.independentBlend;
    features.features.independentBlend = d->independentBlend;
    features.features.robustBufferAccess = guarded && available.robustBufferAccess;
    features.features.multiDrawIndirect = VK_TRUE;
    features.features.drawIndirectFirstInstance = VK_TRUE;
    features.features.samplerAnisotropy = VK_TRUE;
    features.features.fillModeNonSolid = VK_TRUE;
    std::vector<const char*> deviceExtensions = {VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME, VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME,
                                                 VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME};
    if (!instanceExtensions.empty()) deviceExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);  // 창에 그릴 때만
    vkEnumerateDeviceExtensionProperties(d->physical, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> offered(count);
    vkEnumerateDeviceExtensionProperties(d->physical, nullptr, &count, offered.data());
    const auto offers = [&](const char* name) { return std::any_of(offered.begin(), offered.end(), [&](const VkExtensionProperties& e) { return !std::strcmp(e.extensionName, name); }); };
    VkPhysicalDevicePageableDeviceLocalMemoryFeaturesEXT pageable{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PAGEABLE_DEVICE_LOCAL_MEMORY_FEATURES_EXT};  // 모자라면 윈도우가 순위대로 PC 의 메모리로 옮긴다
    pageable.pageableDeviceLocalMemory = VK_TRUE;
    VkPhysicalDeviceMemoryPriorityFeaturesEXT priorities{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PRIORITY_FEATURES_EXT};
    priorities.memoryPriority = VK_TRUE;
    d->ranked = offers(VK_EXT_MEMORY_PRIORITY_EXTENSION_NAME), d->counted = offers(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    if (d->ranked) {
        deviceExtensions.push_back(VK_EXT_MEMORY_PRIORITY_EXTENSION_NAME), divisor.pNext = &priorities;
        if (offers(VK_EXT_PAGEABLE_DEVICE_LOCAL_MEMORY_EXTENSION_NAME)) deviceExtensions.push_back(VK_EXT_PAGEABLE_DEVICE_LOCAL_MEMORY_EXTENSION_NAME), priorities.pNext = &pageable;
    }
    if (d->counted) deviceExtensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    const float priority = 1;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue.queueFamilyIndex = d->family;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    VkDeviceCreateInfo create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &features};
    create.queueCreateInfoCount = 1;
    create.pQueueCreateInfos = &queue;
    create.enabledExtensionCount = std::uint32_t(deviceExtensions.size());
    create.ppEnabledExtensionNames = deviceExtensions.data();
    check(vkCreateDevice(d->physical, &create, nullptr, &d->device), "creating the device. Updating the graphics driver may help");
    volkLoadDevice(d->device);
    vkGetDeviceQueue(d->device, d->family, 0, &d->queue);

    VmaVulkanFunctions functions{};
    functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo vma{};
    vma.physicalDevice = d->physical;
    vma.device = d->device;
    vma.instance = d->instance;
    vma.vulkanApiVersion = VK_API_VERSION_1_2;
    vma.pVulkanFunctions = &functions;
    if (d->ranked) vma.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_PRIORITY_BIT;
    check(vmaCreateAllocator(&vma, &d->vma), "메모리 관리자 만들기");

    for (Impl::Frame& f : d->frames) {
        VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool.queueFamilyIndex = d->family;
        check(vkCreateCommandPool(d->device, &pool, nullptr, &f.pool), "명령 풀 만들기");
        VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        alloc.commandPool = f.pool;
        alloc.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(d->device, &alloc, &f.cmd), "명령 버퍼 만들기");
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        check(vkCreateFence(d->device, &fence, nullptr, &f.fence), "펜스 만들기");
    }
}

// 치우기 전에 다 끝나기를 기다린다. 이미 고장 났으면 기다릴 것이 없다
static void settle(Device& device) {
    try {
        device.waitIdle();
    } catch (const std::exception&) {}
}

Device::~Device() {
    if (!d->device) return;
    if (hurry && std::any_of(d->jobs.begin(), d->jobs.end(), [](const Impl::Job& j) { return j.worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready; })) std::fflush(nullptr), TerminateProcess(GetCurrentProcess(), 0);
    d->jobs.clear();
    d->quads.reset();
    d->lines.reset();
    settle(*this);
    d->closing = true;
    for (Impl::Frame& f : d->frames) {
        d->finish(f);
        if (f.times) vkDestroyQueryPool(d->device, f.times, nullptr);
        for (Buffer& b : f.blocks) vmaDestroyBuffer(d->vma, b.handle, b.memory);
        vkDestroyFence(d->device, f.fence, nullptr);
        vkDestroyCommandPool(d->device, f.pool, nullptr);
    }
    for (auto& [info, s] : d->samplers) vkDestroySampler(d->device, s, nullptr);
    if (d->last) vmaDestroyPool(d->vma, d->last);
    vmaDestroyAllocator(d->vma);
    vkDestroyDevice(d->device, nullptr);
    if (d->messenger) vkDestroyDebugUtilsMessengerEXT(d->instance, d->messenger, nullptr);
    vkDestroyInstance(d->instance, nullptr);
}

VkInstance Device::instance() const { return d->instance; }
Device::Info Device::info() const {
    const VkPhysicalDeviceProperties& p = d->properties;
    VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 all{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver};
    vkGetPhysicalDeviceProperties2(d->physical, &all);
    char vendor[16];
    std::snprintf(vendor, sizeof vendor, "0x%x", p.vendorID);
    static const std::map<std::uint32_t, const char*> known{{0x1002, "AMD"}, {0x1022, "AMD"}, {0x1010, "IMGTEC"}, {0x106b, "APPLE"}, {0x10de, "NVIDIA"}, {0x12d2, "NVIDIA"}, {0x13b5, "ARM"},
        {0x1414, "MICROSOFT"}, {0x14e4, "BROADCOM"}, {0x168c, "QUALCOMM"}, {0x17cb, "QUALCOMM"}, {0x1969, "QUALCOMM"}, {0x5143, "QUALCOMM"}, {0x8086, "INTEL"}};
    const auto name = known.find(p.vendorID);
    static constexpr const char* types[]{"", "iGPU", "dGPU", "vGPU", "software"};
    const std::uint32_t v = p.apiVersion;
    return {p.deviceName, p.deviceType <= VK_PHYSICAL_DEVICE_TYPE_CPU ? types[p.deviceType] : "", name == known.end() ? vendor : name->second,
            std::to_string(v >> 22 & 127) + "." + std::to_string(v >> 12 & 1023) + "." + std::to_string(v & 4095) + " " + driver.driverName + " " + driver.driverInfo};
}
int Device::maxTextureSide() const { return int(d->properties.limits.maxImageDimension2D); }
std::int64_t Device::maxAllocation() const {
    VkPhysicalDeviceMaintenance3Properties once{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES};
    VkPhysicalDeviceProperties2 all{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &once};
    vkGetPhysicalDeviceProperties2(d->physical, &all);
    return std::int64_t(std::min<VkDeviceSize>(once.maxMemoryAllocationSize, INT64_MAX));
}
std::uint32_t Device::maxTexelBufferElements() const { return d->properties.limits.maxTexelBufferElements; }
Device::Memory Device::memory() const {
    if (!d->counted) return {};
    VkPhysicalDeviceMemoryBudgetPropertiesEXT now{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 m{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &now};
    vkGetPhysicalDeviceMemoryProperties2(d->physical, &m);
    std::uint32_t own = 0;
    for (std::uint32_t i = 0; i < m.memoryProperties.memoryHeapCount; i++) {
        const VkMemoryHeap &a = m.memoryProperties.memoryHeaps[i], &b = m.memoryProperties.memoryHeaps[own];
        if ((a.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && (!(b.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) || a.size > b.size)) own = i;
    }
    return {std::int64_t(now.heapUsage[own]), std::int64_t(now.heapBudget[own])};
}
std::int64_t Device::roomForTexture() const {  // 그래픽 메모리의 절반. 내장 그래픽은 PC 의 메모리를 나눠 쓰므로 모두 합친 것의 4분의 1
    VkPhysicalDeviceMemoryProperties m;
    vkGetPhysicalDeviceMemoryProperties(d->physical, &m);
    VkDeviceSize all = 0, own = 0;
    for (std::uint32_t i = 0; i < m.memoryHeapCount; i++) {
        all += m.memoryHeaps[i].size;
        if (m.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) own = std::max(own, m.memoryHeaps[i].size);
    }
    return std::int64_t(d->properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? own / 2 : all / 4);
}
std::string Device::name() const { return d->properties.deviceName; }
int Device::validationMessages() const { return d->messages; }
VkCommandBuffer Device::commands() { return d->commands(); }

void Device::mark(const char* name) {
    if (!timing && !watching) return;
    const VkCommandBuffer cmd = commands();
    Impl::Frame& f = d->frames[d->current];
    constexpr std::uint32_t kMost = 256;
    if (!f.times) {
        VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        info.queryType = VK_QUERY_TYPE_TIMESTAMP, info.queryCount = kMost;
        check(vkCreateQueryPool(d->device, &info, nullptr, &f.times), "시간 재기");
    }
    if (f.marks.empty() && !d->inPass) vkCmdResetQueryPool(cmd, f.times, 0, kMost);
    if (f.marks.size() == kMost) return;
    vkCmdWriteTimestamp2KHR(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, f.times, std::uint32_t(f.marks.size()));
    f.marks.push_back(name);
}

double Device::gpuSeconds() const { return (d->lately[0] + d->lately[1] + d->lately[2]) / 3; }

void Device::gpuReport() {
    waitIdle();
    for (Impl::Frame& f : d->frames) d->finish(f);
    double sum = 0;
    for (const auto& [name, ms] : d->spent) sum += ms;
    if (d->timed) std::printf("GPU 한 프레임 %.3f ms\n", sum / d->timed);
    for (const auto& [name, ms] : d->spent) std::printf("   GPU %7.3f ms %s\n", ms / d->timed, name.c_str());
    d->spent.clear(), d->timed = 0;
}

BufferPtr Device::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool cpuVisible) {
    Buffer b = d->makeBuffer(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                             cpuVisible ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT : 0);
    Impl* impl = d.get();
    return BufferPtr(new Buffer(b), [impl](Buffer* p) {
        impl->retire([impl, handle = p->handle, memory = p->memory] { impl->destroy(handle, memory); });
        delete p;
    });
}

TexturePtr Device::createTexture(VkFormat format, int width, int height, VkImageUsageFlags usage, int mips, int layers, Keep keep) {
    if (d->inPass) throw std::runtime_error("렌더패스 안에서 텍스처를 만들 수 없음");
    if (width<=0 || height<=0 || mips<1 || width>maxTextureSide() || height>maxTextureSide())
        throw std::runtime_error("Invalid texture dimensions");
    Texture t;
    t.format = format, t.width = width, t.height = height, t.mips = mips, t.layers = layers;
    if (mips>1 && (usage&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
        VkFormatProperties supported{};
        vkGetPhysicalDeviceFormatProperties(d->physical,format,&supported);
        constexpr auto required=VK_FORMAT_FEATURE_BLIT_SRC_BIT|VK_FORMAT_FEATURE_BLIT_DST_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if ((supported.optimalTilingFeatures&required)!=required) throw std::runtime_error("Unsupported mipmap format");
    }
    const VkImageAspectFlags aspect = t.depth() ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {std::uint32_t(width), std::uint32_t(height), 1};
    info.mipLevels = std::uint32_t(mips);
    info.arrayLayers = std::uint32_t(layers);
    if (layers == 6) info.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;  // 파노라마
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.usage = usage | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    alloc.priority = 0.5f;
    if (keep == Keep::Auto && (usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) && width * height >= 256 * 256) keep = Keep::First;
    if (keep == Keep::First && d->ranked) {  // 순위는 따로 잡은 것에만 듣는다. 따로 잡을 자리가 없으면 아래에서 나눠 쓴다
        VmaAllocationCreateInfo own = alloc;
        own.priority = 1, own.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
        if (vmaCreateImage(d->vma, &info, &own, &t.image, &t.memory, nullptr) != VK_SUCCESS) t.image = VK_NULL_HANDLE, t.memory = nullptr;
    }
    if (keep == Keep::Last && d->ranked) {
        if (!d->last) {
            VmaPoolCreateInfo pool{};
            pool.priority = 0.1f;
            if (vmaFindMemoryTypeIndexForImageInfo(d->vma, &info, &alloc, &pool.memoryTypeIndex) == VK_SUCCESS) vmaCreatePool(d->vma, &pool, &d->last);
        }
        VmaAllocationCreateInfo low = alloc;
        low.pool = d->last;
        if (d->last && vmaCreateImage(d->vma, &info, &low, &t.image, &t.memory, nullptr) != VK_SUCCESS) t.image = VK_NULL_HANDLE, t.memory = nullptr;
    }
    if (!t.image) check(vmaCreateImage(d->vma, &info, &alloc, &t.image, &t.memory, nullptr), "텍스처 만들기");
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = t.image;
    view.viewType = layers == 1 ? VK_IMAGE_VIEW_TYPE_2D : layers == 6 ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    view.format = format;
    view.subresourceRange = {aspect, 0, std::uint32_t(mips), 0, std::uint32_t(layers)};
    check(vkCreateImageView(d->device, &view, nullptr, &t.view), "텍스처 뷰 만들기");

    VkImageMemoryBarrier2 toGeneral{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    toGeneral.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    toGeneral.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    toGeneral.srcQueueFamilyIndex = toGeneral.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toGeneral.image = t.image;
    toGeneral.subresourceRange = view.subresourceRange;
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &toGeneral;
    vkCmdPipelineBarrier2KHR(commands(), &dependency);

    Impl* impl = d.get();
    return TexturePtr(new Texture(t), [impl](Texture* p) {
        impl->retire([impl, t = *p] {
            vkDestroyImageView(impl->device, t.view, nullptr);
            vmaDestroyImage(impl->vma, t.image, t.memory);
        });
        delete p;
    });
}

TexturePtr Device::mipView(const TexturePtr& of, int mip, bool opaque) {
    Texture t = *of;
    t.width = std::max(1, of->width >> mip), t.height = std::max(1, of->height >> mip), t.mips = 1, t.memory = nullptr;
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = of->image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = of->format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, std::uint32_t(mip), 1, 0, 1};
    if (opaque) view.components.a = VK_COMPONENT_SWIZZLE_ONE;
    check(vkCreateImageView(d->device, &view, nullptr, &t.view), "텍스처 뷰 만들기");
    Impl* impl = d.get();
    return TexturePtr(new Texture(t), [impl, of](Texture* p) {
        impl->retire([impl, view = p->view] { vkDestroyImageView(impl->device, view, nullptr); });
        delete p;
    });
}

VkSampler Device::sampler(const SamplerInfo& s) {
    VkSampler& out = d->samplers[s];
    if (out) return out;
    auto address = [](bool repeat) { return repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; };
    VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    info.magFilter = s.linearMag ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    info.minFilter = s.linearMin ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    info.mipmapMode = s.maxLod > 0.25f ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.addressModeU = address(s.repeatU);
    info.addressModeV = address(s.repeatV);
    info.maxLod = std::max(0.25f, s.maxLod);
    info.anisotropyEnable = s.anisotropy > 1;
    info.maxAnisotropy = float(s.anisotropy);
    check(vkCreateSampler(d->device, &info, nullptr, &out), "샘플러 만들기");
    return out;
}

int uniformId(std::string_view name) {
    // 이름은 거의 코드에 적힌 글자라 주소가 늘 같다. 주소로 먼저 찾고 글자까지 같은지 확인한다
    struct Recent { const char* at = nullptr; std::string_view text; int id = 0; };
    thread_local std::array<Recent, 64> recent;
    Recent& r = recent[reinterpret_cast<std::uintptr_t>(name.data()) >> 3 & 63];
    if (r.at == name.data() && r.text == name) return r.id;

    static std::shared_mutex lock;
    static std::unordered_map<std::string_view, int> ids;
    static std::deque<std::string> names;  // ids 의 열쇠가 가리키는 글자
    const auto known = [&](const auto& it) { r = {name.data(), it->first, it->second}; return r.id; };
    {
        std::shared_lock guard(lock);
        if (const auto it = ids.find(name); it != ids.end()) return known(it);
    }
    std::unique_lock guard(lock);
    if (const auto it = ids.find(name); it != ids.end()) return known(it);
    names.emplace_back(name);
    return known(ids.emplace(names.back(), int(ids.size())).first);
}

void buildAsync(Device& device,std::shared_ptr<void> result,std::function<void()> job) {
    auto& jobs=device.impl().jobs;
    // 완료한 결과의 마지막 참조는 그리는 스레드에서 놓는다.
    for (auto it=jobs.begin();it!=jobs.end();) {
        if (it->worker.wait_for(std::chrono::seconds(0))==std::future_status::ready) it=jobs.erase(it);
        else ++it;
    }
    jobs.push_back({std::move(result),std::async(std::launch::async,std::move(job))});
}

std::string PipelineCache::identity(Device& device) {
    auto& p=device.impl().properties;
    return std::to_string(p.vendorID)+"/"+std::to_string(p.deviceID)+"/"+std::to_string(p.driverVersion)+"/"+
           std::string(reinterpret_cast<char*>(p.pipelineCacheUUID),VK_UUID_SIZE);
}

PipelineCache::PipelineCache(Device& owner,const std::vector<std::uint8_t>& initial):device(owner) {
    auto& d=device.impl();
    VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    VkPipelineCacheHeaderVersionOne header{};
    if (initial.size()>=sizeof header) {
        std::memcpy(&header,initial.data(),sizeof header);
        if (header.headerSize==sizeof header && header.headerVersion==VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
            header.vendorID==d.properties.vendorID && header.deviceID==d.properties.deviceID &&
            !std::memcmp(header.pipelineCacheUUID,d.properties.pipelineCacheUUID,VK_UUID_SIZE)) {
            info.initialDataSize=initial.size(),info.pInitialData=initial.data();
            if (vkCreatePipelineCache(d.device,&info,nullptr,&cache)==VK_SUCCESS) {restored=true;return;}
        }
    }
    info.initialDataSize=0,info.pInitialData=nullptr;
    if (vkCreatePipelineCache(d.device,&info,nullptr,&cache)!=VK_SUCCESS) cache={};
}
PipelineCache::~PipelineCache() { if (cache) vkDestroyPipelineCache(device.impl().device,cache,nullptr); }
std::vector<std::uint8_t> PipelineCache::data() const {
    std::size_t size=0;
    auto vk=device.impl().device;
    if (!cache || vkGetPipelineCacheData(vk,cache,&size,nullptr)!=VK_SUCCESS || !size || size>128u<<20) return {};
    std::vector<std::uint8_t> bytes(size);
    if (vkGetPipelineCacheData(vk,cache,&size,bytes.data())!=VK_SUCCESS) return {};
    bytes.resize(size);
    return bytes;
}

static PipelinePtr createGraphics(Device::Impl* d, const PipelineInfo& info, const ShaderFiles& files, const ShaderCompiler& compiler,
                                  const SpvResult* binary,VkPipelineCache cache) {
    auto* impl = d;
    PipelinePtr out(new Pipeline, [impl](Pipeline* p) {
        impl->retire([impl, a = p->withDepth, b = p->withoutDepth, layout = p->layout, set = p->setLayout] {
            vkDestroyPipeline(impl->device, a, nullptr);
            vkDestroyPipeline(impl->device, b, nullptr);
            vkDestroyPipelineLayout(impl->device, layout, nullptr);
            vkDestroyDescriptorSetLayout(impl->device, set, nullptr);
        });
        delete p;
    });
    auto fail = [&](std::string why) { return out->error = std::move(why), out; };

    const bool external = info.kind == "external";
    if (external) {
        auto& limits=d->properties.limits;
        if (info.targets.size()>std::min(limits.maxColorAttachments,limits.maxFragmentOutputAttachments)) return fail("Too many color outputs");
        for (auto& t:info.targets) {
            if (!d->independentBlend && std::memcmp(&info.targets.front().blend,&t.blend,sizeof t.blend))
                return fail("Different blend modes require independentBlend");
            VkFormatProperties properties{};
            vkGetPhysicalDeviceFormatProperties(d->physical,t.format,&properties);
            auto flags=properties.optimalTilingFeatures;
            if (!(flags&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) || !(flags&VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) ||
                (t.blend.blendEnable && !(flags&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT))) return fail("Unsupported render target format");
        }
    }
    std::vector<Define> defines = info.defines;
#if MC >= 260400
    // 바닐라는 개선된 투명도의 단계들을 렌더패스 하나에 넣고 앞 단계의 그림을 subpassInput 으로 읽는다. 우리는 단계마다 패스를 나누므로 보통 그림으로 읽는다: 같은 픽셀의 같은 값이다
    if (info.readsTargets) defines.insert(defines.end(), {{"subpassInput", "sampler2D"}, {"subpassLoad(target)", "texelFetch(target, ivec2(gl_FragCoord.xy), 0)"}, {"input_attachment_index", "set"}});
#endif
    std::vector<std::uint32_t> code[2];
    std::vector<Reflection> reflections;
    for (const Stage stage : {Stage::Vertex, Stage::Fragment}) {
        const std::string& id = stage == Stage::Vertex ? info.vertexShader : info.fragmentShader;
        const auto source = files.sources[int(stage)].find(id);
        if (source == files.sources[int(stage)].end()) return fail("셰이더 파일이 없음: " + id);
        SpvResult compiled;
        if (!binary) compiled=compiler.compile(id,source->second,stage,defines,files.includes);
        auto& spv=binary?binary[int(stage)]:compiled;
        if (!spv.ok) return fail(spv.error);
        auto& words = code[int(stage)];
        words.resize(spv.spv.size() / 4);
        std::memcpy(words.data(), spv.spv.data(), spv.spv.size());
        if (stage == Stage::Fragment)
            for (std::size_t at = 5; at + 2 < words.size() && words[at] >> 16; at += words[at] >> 16) out->writesDepth = out->writesDepth || ((words[at] & 0xFFFF) == 16 && words[at + 2] == 12);  // OpExecutionMode, DepthReplacing
        if (external) {
            std::set<std::uint32_t> arrays, pointers;
            for (std::size_t i = 5; i < words.size(); i += words[i] >> 16) {
                const int op = words[i] & 65535;
                if (op == 28 || op == 29) arrays.insert(words[i+1]);
                if (op == 32 && arrays.count(words[i+3])) pointers.insert(words[i+1]);
                if (op == 59 && (words[i+3] == 9 || words[i+3] == 12 || ((words[i+3] == 0 || words[i+3] == 2) && pointers.count(words[i+1]))))
                    return fail("Storage buffers, push constants and sampler arrays are unsupported");
                if (op==25 && (words[i+7]!=1 || (words[i+3]!=1 && words[i+3]!=5) || words[i+4]==1 || words[i+5] || words[i+6]))
                    return fail("Unsupported sampled image type");
            }
        }
        reflections.emplace_back(words);
        // 두 단계가 쓰는 유니폼에 이름 순서대로 번호를 붙여 고쳐 쓴다 (바닐라 PipelineBuilder)
        for (const auto& v : reflections.back().descriptors) {
            auto known = std::find_if(out->uniforms.begin(), out->uniforms.end(), [&](const UniformInfo& u) { return u.name == v.name; });
            if (known == out->uniforms.end()) {
                const auto declared = std::find_if(info.uniforms.begin(), info.uniforms.end(), [&](const UniformInfo& u) { return u.name == v.name; });
                if (declared == info.uniforms.end()) return fail("Unable to find shader defined uniform (" + v.name + ")");
                const VkDescriptorType type = v.uniformBlock ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
                                              : v.texelBuffer ? VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                if (declared->type != type) return fail("Uniform type in shader does not match expected type from RenderPipeline for (" + v.name + ")");
                known = out->uniforms.insert(out->uniforms.end(), *declared);
                known->id = uniformId(known->name);
            }
            if (external && (v.uniformBlock != (known->type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) ||
                v.texelBuffer != (known->type == VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER))) return fail("Conflicting shader descriptor " + v.name);
            if (!v.bindingAt || !v.setAt) return fail("Invalid shader descriptor");
            words[v.bindingAt] = std::uint32_t(known - out->uniforms.begin());
            words[v.setAt] = 0;
        }
    }

    if (external) {
        const auto images = std::count_if(out->uniforms.begin(),out->uniforms.end(),[](const auto& u) { return u.type == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; });
        auto buffers=std::count_if(out->uniforms.begin(),out->uniforms.end(),[](const auto& u){return u.type==VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;});
        auto& limits=d->properties.limits;
        if (out->uniforms.size() > 32 || images > limits.maxPerStageDescriptorSamplers ||
            buffers+images > limits.maxPerStageDescriptorSampledImages || out->uniforms.size()-buffers-images > limits.maxPerStageDescriptorUniformBuffers) return fail("Too many shader resources");
    }
    std::vector<VkVertexInputBindingDescription> buffers;
    std::vector<VkVertexInputBindingDivisorDescriptionEXT> divisors;
    std::vector<VkVertexInputAttributeDescription> attributes;
    std::set<int> given;
    std::string previous;
    int previousLocation = 0;
    for (const auto& b : info.vertexBindings) {
        buffers.push_back({std::uint32_t(b.slot), std::uint32_t(b.stride), b.stepRate > 0 ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX});
        if (b.stepRate > 0) divisors.push_back({std::uint32_t(b.slot), std::uint32_t(b.stepRate)});
        for (const auto& e : b.elements) {
            for (const auto& input : reflections[0].inputs) {
                if (input.name != e.name) continue;
                const int location = e.name == previous ? previousLocation + 1 : input.location;
                attributes.push_back({std::uint32_t(location), std::uint32_t(b.slot), e.format, std::uint32_t(e.offset)});
                given.insert(location);
                previous = e.name;
                previousLocation = location;
            }
        }
    }
    for (const auto& input : reflections[0].inputs)
        if (!given.count(input.location)) return fail("vertex shader (" + info.vertexShader + ") attrib (" + input.name + ") does not have a matching vertex buffer element");

    std::vector<VkDescriptorSetLayoutBinding> bindings;
    for (std::size_t i = 0; i < out->uniforms.size(); i++)
        bindings.push_back({std::uint32_t(i), out->uniforms[i].type, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
    VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    set.bindingCount = std::uint32_t(bindings.size());
    set.pBindings = bindings.data();
    auto setResult=vkCreateDescriptorSetLayout(d->device, &set, nullptr, &out->setLayout);
    if (external && setResult!=VK_SUCCESS) return fail("Cannot create descriptor set layout");
    check(setResult, "디스크립터 레이아웃 만들기");
    VkPushConstantRange push{VK_SHADER_STAGE_ALL, 0, std::uint32_t(info.pushConstantSize)};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &out->setLayout;
    layout.pushConstantRangeCount = info.pushConstantSize ? 1u : 0u;
    layout.pPushConstantRanges = &push;
    auto layoutResult=vkCreatePipelineLayout(d->device, &layout, nullptr, &out->layout);
    if (external && layoutResult!=VK_SUCCESS) return fail("Cannot create pipeline layout");
    check(layoutResult, "파이프라인 레이아웃 만들기");

    VkShaderModule modules[2]{};
    VkPipelineShaderStageCreateInfo stages[2]{};
    for (int i = 0; i < 2; i++) {
        VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module.codeSize = code[i].size() * 4;
        module.pCode = code[i].data();
        auto made=vkCreateShaderModule(d->device, &module, nullptr, &modules[i]);
        if (made!=VK_SUCCESS && i) vkDestroyShaderModule(d->device, modules[0], nullptr);
        if (external && made!=VK_SUCCESS) return fail("Cannot create shader module");
        check(made, "셰이더 모듈 만들기");
        stages[i] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT, modules[i], "main", nullptr};
    }
    VkPipelineVertexInputDivisorStateCreateInfoEXT divisorState{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT};
    divisorState.vertexBindingDivisorCount = std::uint32_t(divisors.size());
    divisorState.pVertexBindingDivisors = divisors.data();
    VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, divisors.empty() ? nullptr : &divisorState};
    vertexInput.vertexBindingDescriptionCount = std::uint32_t(buffers.size());
    vertexInput.pVertexBindingDescriptions = buffers.data();
    vertexInput.vertexAttributeDescriptionCount = std::uint32_t(attributes.size());
    vertexInput.pVertexAttributeDescriptions = attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = info.topology;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = info.polygonMode;
    raster.cullMode = info.cull ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    raster.lineWidth = 1;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    if (info.hasDepth) {
        raster.depthBiasEnable = info.depthBiasConstant != 0 || info.depthBiasSlope != 0;
        raster.depthBiasConstantFactor = info.depthBiasConstant;
        raster.depthBiasSlopeFactor = info.depthBiasSlope;
        depth.depthTestEnable = VK_TRUE;
        depth.depthWriteEnable = info.depthWrite;
        depth.depthCompareOp = info.depthCompare;
    }
    std::vector<VkPipelineColorBlendAttachmentState> blends;
    std::vector<VkFormat> formats;
    for (const auto& t : info.targets) {
        blends.push_back(t.blend);
        formats.push_back(t.format);
    }
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = std::uint32_t(blends.size());
    blend.pAttachments = blends.data();
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_VIEWPORT};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = std::uint32_t(formats.size());
    rendering.pColorAttachmentFormats = formats.data();
    rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;

    VkGraphicsPipelineCreateInfo create{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rendering};
    create.stageCount = 2;
    create.pStages = stages;
    create.pVertexInputState = &vertexInput;
    create.pInputAssemblyState = &assembly;
    create.pViewportState = &viewport;
    create.pRasterizationState = &raster;
    create.pMultisampleState = &multisample;
    create.pDepthStencilState = &depth;
    create.pColorBlendState = &blend;
    create.pDynamicState = &dynamic;
    create.layout = out->layout;
    VkResult result = vkCreateGraphicsPipelines(d->device, cache, 1, &create, nullptr, &out->withDepth);
    if (result == VK_SUCCESS && !info.hasDepth) {
        rendering.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
        result = vkCreateGraphicsPipelines(d->device, cache, 1, &create, nullptr, &out->withoutDepth);
    }
    for (VkShaderModule m : modules) vkDestroyShaderModule(d->device, m, nullptr);
    return result == VK_SUCCESS ? out : fail("Can't compile pipeline " + info.name);
}

PipelinePtr Device::createPipeline(const PipelineInfo& info,const ShaderFiles& files,const ShaderCompiler& compiler) {
    return createGraphics(d.get(),info,files,compiler,nullptr,VK_NULL_HANDLE);
}
PipelinePtr PipelineCache::create(const PipelineInfo& info,const ShaderFiles& files,const ShaderCompiler& compiler,const SpvResult* binary) const {
    return createGraphics(&device.impl(),info,files,compiler,binary,cache);
}

ComputePtr Device::createCompute(std::string_view name, std::string_view glsl, int buffers, const ShaderCompiler& compiler) {
    const SpvResult spv = compiler.compile(name, glsl, Stage::Compute, {}, {});
    if (!spv.ok) throw std::runtime_error("계산 셰이더 " + std::string(name) + ": " + spv.error);
    Impl* impl = d.get();
    ComputePtr out(new Compute, [impl](Compute* p) {
        impl->retire([impl, a = *p] {
            vkDestroyPipeline(impl->device, a.pipeline, nullptr);
            vkDestroyPipelineLayout(impl->device, a.layout, nullptr);
            vkDestroyDescriptorSetLayout(impl->device, a.setLayout, nullptr);
        });
        delete p;
    });
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    for (int i = 0; i < buffers; i++) bindings.push_back({std::uint32_t(i), VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    set.bindingCount = std::uint32_t(bindings.size()), set.pBindings = bindings.data();
    check(vkCreateDescriptorSetLayout(d->device, &set, nullptr, &out->setLayout), "디스크립터 레이아웃 만들기");
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1, layout.pSetLayouts = &out->setLayout;
    check(vkCreatePipelineLayout(d->device, &layout, nullptr, &out->layout), "파이프라인 레이아웃 만들기");
    std::vector<std::uint32_t> words(spv.spv.size() / 4);
    std::memcpy(words.data(), spv.spv.data(), spv.spv.size());
    VkShaderModuleCreateInfo code{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    code.codeSize = spv.spv.size(), code.pCode = words.data();
    VkShaderModule module = VK_NULL_HANDLE;
    check(vkCreateShaderModule(d->device, &code, nullptr, &module), "셰이더 모듈 만들기");
    VkComputePipelineCreateInfo create{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    create.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
    create.layout = out->layout;
    const VkResult result = vkCreateComputePipelines(d->device, VK_NULL_HANDLE, 1, &create, nullptr, &out->pipeline);
    vkDestroyShaderModule(d->device, module, nullptr);
    check(result, "계산 파이프라인 만들기");
    return out;
}

void Device::dispatch(const Compute& program, const std::vector<Slice>& buffers, int groups) {
    if (d->inPass) throw std::runtime_error("렌더패스 안에서 계산할 수 없음");
    std::vector<VkDescriptorBufferInfo> infos;
    for (const Slice& s : buffers) infos.push_back({s.buffer, s.offset, s.length});
    std::vector<VkWriteDescriptorSet> writes;
    for (std::size_t i = 0; i < infos.size(); i++) {
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstBinding = std::uint32_t(i), w.descriptorCount = 1, w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, w.pBufferInfo = &infos[i];
        writes.push_back(w);
    }
    VkCommandBuffer cmd = commands();
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, program.pipeline);
    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, program.layout, 0, std::uint32_t(writes.size()), writes.data());
    vkCmdDispatch(cmd, std::uint32_t(groups), 1, 1);
}

Slice Device::transient(const void* data, std::size_t size, std::size_t align) {
    Slice out;
    std::memcpy(reserve(size, align, out), data, size);
    flush(out);
    return out;
}

void Device::flush(const Slice& s) {
    for (const Buffer& b : d->frames[d->current].blocks)
        if (b.handle == s.buffer) vmaFlushAllocation(d->vma, b.memory, s.offset, s.length);
}

std::uint8_t* Device::reserve(std::size_t size, std::size_t align, Slice& out) {
    commands();
    Impl::Frame& f = d->frames[d->current];
    f.used = (f.used + align - 1) & ~(align - 1);
    while (f.block < f.blocks.size() && f.used + size > f.blocks[f.block].size) {
        f.block++;
        f.used = 0;
    }
    if (f.block == f.blocks.size())
        f.blocks.push_back(d->makeBuffer(std::max<std::size_t>(size, 4 << 20),
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT));
    Buffer& b = f.blocks[f.block];
    out = {b.handle, f.used, size};
    f.used += size;
    return static_cast<std::uint8_t*>(b.mapped) + out.offset;
}

void Device::upload(const Buffer& to, VkDeviceSize offset, const void* data, std::size_t size, bool wait) {
    const Slice from = transient(data, size, 16);
    const VkBufferCopy region{from.offset, offset, size};
    vkCmdCopyBuffer(commands(), from.buffer, to.handle, 1, &region);
    if (wait) barrier();
}

BufferPtr stagePixels(Device& device,const void* pixels,std::size_t bytes) {
    auto buffer=device.createBuffer(bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,true);
    std::memcpy(buffer->mapped,pixels,bytes);
    check(vmaFlushAllocation(device.impl().vma,buffer->memory,0,bytes),"그림 버퍼 쓰기");
    return buffer;
}
static void uploadPixels(Device& device,const Texture& to,Slice from,int width,int height,int x,int y,int mip,int layer) {
    VkBufferImageCopy region{};
    region.bufferOffset = from.offset;
    region.imageSubresource = {VkImageAspectFlags(to.depth() ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), std::uint32_t(mip), std::uint32_t(layer), 1};
    region.imageOffset = {x, y, 0};
    region.imageExtent = {std::uint32_t(width), std::uint32_t(height), 1};
    vkCmdCopyBufferToImage(device.commands(), from.buffer, to.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    device.barrier();
}
void uploadStaged(Device& device,const Texture& to,const Buffer& from) {
    if (from.size!=std::size_t(to.width)*to.height*texelSize(to.format)) throw std::runtime_error("Wrong pixel buffer length");
    uploadPixels(device,to,{from.handle,0,from.size},to.width,to.height,0,0,0,0);
}
void Device::upload(const Texture& to, const void* pixels, int width, int height, int x, int y, int mip, int layer) {
    const Slice from = transient(pixels, std::size_t(width) * std::size_t(height) * texelSize(to.format), 16);
    uploadPixels(*this,to,from,width,height,x,y,mip,layer);
}

void Device::zero(const Buffer& b) {
    vkCmdFillBuffer(commands(), b.handle, 0, VK_WHOLE_SIZE, 0);
    barrier();
}

void Device::mipmaps(const Texture& t) {
    for (int i = 1; i < t.mips; i++) {
        VkImageBlit region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, unsigned(i-1), 0, 1};
        region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, unsigned(i), 0, 1};
        auto end = [&](int m) { return VkOffset3D{std::max(1,t.width >> m), std::max(1,t.height >> m), 1}; };
        region.srcOffsets[1] = end(i-1), region.dstOffsets[1] = end(i);
        vkCmdBlitImage(commands(), t.image, VK_IMAGE_LAYOUT_GENERAL, t.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region, VK_FILTER_LINEAR);
        barrier();
    }
}

void Device::clear(const Texture& t, float r, float g, float b, float a) {
    const VkClearColorValue value{{r, g, b, a}};
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, std::uint32_t(t.mips), 0, std::uint32_t(t.layers)};
    vkCmdClearColorImage(commands(), t.image, VK_IMAGE_LAYOUT_GENERAL, &value, 1, &range);
    barrier();
}

void Device::clearDepth(const Texture& t, float value) {
    const VkClearDepthStencilValue clear{value, 0};
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    vkCmdClearDepthStencilImage(commands(), t.image, VK_IMAGE_LAYOUT_GENERAL, &clear, 1, &range);
    barrier();
}

void Device::blit(const Texture& from, const Texture& to, bool flip) {
    VkImageBlit region{};
    region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.srcOffsets[1] = {from.width, from.height, 1};
    region.dstOffsets[0].y = flip ? to.height : 0, region.dstOffsets[1] = {to.width, flip ? 0 : to.height, 1};
    vkCmdBlitImage(commands(), from.image, VK_IMAGE_LAYOUT_GENERAL, to.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region, VK_FILTER_LINEAR);
    barrier();
}

void Device::copy(const Texture& from, const Texture& to) {
    VkImageCopy region{};
    region.srcSubresource = region.dstSubresource = {VkImageAspectFlags(from.depth() ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, 0, 1};
    region.extent = {std::uint32_t(from.width), std::uint32_t(from.height), 1};
    vkCmdCopyImage(commands(), from.image, VK_IMAGE_LAYOUT_GENERAL, to.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    barrier();
}

std::vector<std::uint8_t> Device::read(const Slice& from) {
    const BufferPtr to = createBuffer(from.length, 0, true);
    const VkBufferCopy region{from.offset, 0, from.length};
    barrier();
    vkCmdCopyBuffer(commands(), from.buffer, to->handle, 1, &region);
    waitIdle();
    vmaInvalidateAllocation(d->vma, to->memory, 0, from.length);
    return {to->mapped, to->mapped + from.length};
}

std::vector<std::uint8_t> Device::read(const Texture& from, int mip) {
    if (mip < 0 || mip >= from.mips) throw std::out_of_range("텍스처 밉 단계");
    const int w = std::max(1, from.width >> mip), h = std::max(1, from.height >> mip);
    const std::size_t size = std::size_t(w) * std::size_t(h) * texelSize(from.format);
    const BufferPtr to = createBuffer(size, 0, true);
    VkBufferImageCopy region{};
    region.imageSubresource = {VkImageAspectFlags(from.depth() ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), std::uint32_t(mip), 0, 1};
    region.imageExtent = {std::uint32_t(w), std::uint32_t(h), 1};
    vkCmdCopyImageToBuffer(commands(), from.image, VK_IMAGE_LAYOUT_GENERAL, to->handle, 1, &region);
    VkMemoryBarrier2 toHost{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT};
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &toHost;
    vkCmdPipelineBarrier2KHR(commands(), &dependency);
    waitIdle();
    vmaInvalidateAllocation(d->vma, to->memory, 0, size);
    return {to->mapped, to->mapped + size};
}

static BufferPtr sharedIndices(Device& device, int shapes, const std::array<std::uint32_t, 6>& pattern) {
    std::vector<std::uint32_t> index;
    index.reserve(std::size_t(shapes) * 6);
    for (std::uint32_t i = 0; i < std::uint32_t(shapes); i++)
        for (const std::uint32_t k : pattern) index.push_back(i * 4 + k);
    BufferPtr b = device.createBuffer(index.size() * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    device.upload(*b, 0, index.data(), index.size() * 4);
    return b;
}

Slice Device::quadIndices(int quads) {
    if (quads > d->quadCount) {
        d->quadCount = std::max({quads, d->quadCount * 2, 16384});
        d->quads = sharedIndices(*this, d->quadCount, {0, 1, 2, 2, 3, 0});
    }
    return {d->quads->handle, 0, d->quads->size};
}

Slice Device::lineIndices(int lines) {
    if (lines > d->lineCount) {
        d->lineCount = std::max({lines, d->lineCount * 2, 1024});
        d->lines = sharedIndices(*this, d->lineCount, {0, 1, 2, 3, 2, 1});
    }
    return {d->lines->handle, 0, d->lines->size};
}

void Device::barrier() {
    const VkMemoryBarrier2 all{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
                               VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT};
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &all;
    vkCmdPipelineBarrier2KHR(commands(), &dependency);
}

void Device::submit(Send how) {
    commands();
    Impl::Frame& f = d->frames[d->current];
    check(vkEndCommandBuffer(f.cmd), "명령 기록 끝");
    if (!how)
        how = [queue = d->queue](VkCommandBuffer cmd, VkFence fence) {
            VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            info.commandBufferCount = 1;
            info.pCommandBuffers = &cmd;
            check(vkQueueSubmit(queue, 1, &info, fence), "명령 제출");
        };
    if (threaded) f.ticket = d->sender.post([how = std::move(how), cmd = f.cmd, fence = f.fence] { how(cmd, fence); });
    else how(f.cmd, f.fence);
    f.recording = false;
    f.pending = true;
    d->current ^= 1;
}

void Device::drain() { d->sender.wait(); }

void Device::waitIdle() {
    if (d->frames[d->current].recording) submit();
    drain();
    check(vkDeviceWaitIdle(d->device), "GPU 기다리기");
}

void Device::trim() {
    waitIdle();
    for (Impl::Frame& f : d->frames) {
        d->finish(f);
        for (const Buffer& b : f.blocks) d->destroy(b.handle, b.memory);
        f.blocks.clear(), f.block = f.used = 0;
    }
}

Swapchain::Swapchain(Device& dev, VkSurfaceKHR s, bool side) : device(dev), surface(s), aside(side) {
    VkBool32 supported = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(device.impl().physical, device.impl().family, surface, &supported);
    if (!supported) throw std::runtime_error("This graphics card cannot draw to the window");
    VkCommandPoolCreateInfo info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    info.queueFamilyIndex = device.impl().family;
    check(vkCreateCommandPool(device.impl().device, &info, nullptr, &pool), "명령 풀 만들기");
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool = pool;
    alloc.commandBufferCount = std::uint32_t(std::size(copies));
    check(vkAllocateCommandBuffers(device.impl().device, &alloc, copies), "명령 버퍼 만들기");
}

Swapchain::~Swapchain() {
    settle(device);
    destroy();
    vkDestroyCommandPool(device.impl().device, pool, nullptr);
    vkDestroySurfaceKHR(device.impl().instance, surface, nullptr);
}

void Swapchain::destroy() {
    for (auto* list : {&acquired, &rendered}) {
        for (VkSemaphore s : *list) vkDestroySemaphore(device.impl().device, s, nullptr);
        list->clear();
    }
    if (chain) vkDestroySwapchainKHR(device.impl().device, chain, nullptr);  // 빈 것도 지울 수 있지만 반디캠의 레이어는 죽는다 (이슈 1)
    chain = VK_NULL_HANDLE;
}

void Swapchain::create(int w, int h, bool vsync) {
    Device::Impl& d = device.impl();
    device.waitIdle();
    destroy();
    VkSurfaceCapabilitiesKHR caps;
    check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(d.physical, surface, &caps), "창 정보 읽기");
    if (caps.currentExtent.width != UINT32_MAX) w = int(caps.currentExtent.width), h = int(caps.currentExtent.height);
    width = w, height = h, fifo = vsync, stale = false, born = frame;
    if (w == 0 || h == 0) return;  // 최소화
    std::uint32_t n = 0;
    const auto sure = [&](VkResult r) { if (aside) check(r, "곁의 창 읽기"); };
    sure(vkGetPhysicalDeviceSurfaceFormatsKHR(d.physical, surface, &n, nullptr));
    std::vector<VkSurfaceFormatKHR> formats(n);
    sure(vkGetPhysicalDeviceSurfaceFormatsKHR(d.physical, surface, &n, formats.data()));
    VkSurfaceFormatKHR format = formats.at(0);
    for (const auto& f : formats)
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) format = f;
    sure(vkGetPhysicalDeviceSurfacePresentModesKHR(d.physical, surface, &n, nullptr));
    std::vector<VkPresentModeKHR> modes(n);
    sure(vkGetPhysicalDeviceSurfacePresentModesKHR(d.physical, surface, &n, modes.data()));
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync)
        for (const auto m : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
            if (std::find(modes.begin(), modes.end(), m) != modes.end()) mode = m;
    chosen = mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "immediate" : mode == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox" : "fifo";
    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = surface;
    info.minImageCount = std::max(3u, caps.minImageCount);
    if (caps.maxImageCount) info.minImageCount = std::min(info.minImageCount, caps.maxImageCount);
    info.imageFormat = format.format;
    info.imageColorSpace = format.colorSpace;
    info.imageExtent = {std::uint32_t(w), std::uint32_t(h)};
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = mode;
    info.clipped = VK_TRUE;
    check(vkCreateSwapchainKHR(d.device, &info, nullptr, &chain), "화면 버퍼 만들기");
    sure(vkGetSwapchainImagesKHR(d.device, chain, &n, nullptr));
    images.resize(n);
    sure(vkGetSwapchainImagesKHR(d.device, chain, &n, images.data()));
    const VkSemaphoreCreateInfo s{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    acquired.resize(3);
    rendered.resize(images.size());
    for (auto* list : {&acquired, &rendered})
        for (VkSemaphore& x : *list) check(vkCreateSemaphore(d.device, &s, nullptr, &x), "세마포어 만들기");
}

void Swapchain::present(const Texture& image, int w, int h, bool vsync) {
    if (!chain || w != width || h != height || vsync != fifo || stale) create(w, h, vsync);  // 창을 가진 이 스레드에서 만든다
    if (!chain) return device.submit();
    device.submit([this, source = image.image, iw = image.width, ih = image.height](VkCommandBuffer cmd, VkFence fence) { show(cmd, fence, source, iw, ih); });
    if (vsync) device.drain();  // 화면을 기다리는 동안 앞서 만들어 두면 손보다 늦게 보인다
}

void Swapchain::show(VkCommandBuffer cmd, VkFence fence, VkImage image, int imageWidth, int imageHeight) {
    Device::Impl& d = device.impl();
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    std::uint32_t index = 0;
    const std::size_t turn = frame++;
    const VkSemaphore wait = acquired[turn % acquired.size()];
    const VkResult got = vkAcquireNextImageKHR(d.device, chain, aside ? 0 : UINT64_MAX, wait, VK_NULL_HANDLE, &index);
    if (got == VK_ERROR_OUT_OF_DATE_KHR || (aside && got != VK_SUCCESS && got != VK_SUBOPTIMAL_KHR && got != VK_ERROR_DEVICE_LOST)) {
        if (got == VK_ERROR_OUT_OF_DATE_KHR) stale = true;
        else if (got != VK_NOT_READY && got != VK_TIMEOUT) broken = true;
        return check(vkQueueSubmit(d.queue, 1, &submit, fence), "명령 제출");
    }
    if (got != VK_SUBOPTIMAL_KHR) check(got, "화면 버퍼 얻기");

    const VkCommandBuffer copy = copies[turn % std::size(copies)];
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    const auto skip = [&] {  // 곁의 창: 옮기지 못하면 그린 것만 제출한다. 얻은 세마포어는 기다려서 비운다
        const VkPipelineStageFlags all = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        broken = true, submit.waitSemaphoreCount = 1, submit.pWaitSemaphores = &wait, submit.pWaitDstStageMask = &all;
        check(vkQueueSubmit(d.queue, 1, &submit, fence), "명령 제출");
    };
    const VkResult begun = vkBeginCommandBuffer(copy, &begin);
    if (aside && begun != VK_SUCCESS) return skip();
    check(begun, "명령 기록 시작");
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = images[index];
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2KHR(copy, &dependency);
    VkImageBlit blit{};
    blit.srcSubresource = blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {imageWidth, imageHeight, 1};
    blit.dstOffsets[0] = {0, height, 0};  // 뒤집기
    blit.dstOffsets[1] = {width, 0, 1};
    vkCmdBlitImage(copy, image, VK_IMAGE_LAYOUT_GENERAL, images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
    b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.dstAccessMask = 0;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    vkCmdPipelineBarrier2KHR(copy, &dependency);
    const VkResult ended = vkEndCommandBuffer(copy);
    if (aside && ended != VK_SUCCESS) return skip();
    check(ended, "명령 기록 끝");

    const VkCommandBuffer both[] = {cmd, copy};
    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    submit.commandBufferCount = 2;
    submit.pCommandBuffers = both;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &wait;
    submit.pWaitDstStageMask = &stage;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &rendered[index];
    check(vkQueueSubmit(d.queue, 1, &submit, fence), "명령 제출");

    VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &rendered[index];
    info.swapchainCount = 1;
    info.pSwapchains = &chain;
    info.pImageIndices = &index;
    const VkResult shown = vkQueuePresentKHR(d.queue, &info);
    if (shown == VK_ERROR_OUT_OF_DATE_KHR) stale = true;  // 다음 프레임에 다시 만든다
    else if (shown == VK_SUBOPTIMAL_KHR) stale = frame - born > 60;  // 새로 만들어도 그렇다는 드라이버에서 프레임마다 다시 만들지 않게
    else if (aside && shown != VK_SUCCESS && shown != VK_ERROR_DEVICE_LOST) broken = true;
    else check(shown, "화면에 내보내기");
}

RenderPass::RenderPass(Device& dev, const Color* colors, std::size_t count, const Depth& depth)
    : device(dev), cmd(dev.commands()), bound(dev.impl().bindings), hasDepth(depth.texture != nullptr) {
    Device::Impl& impl = device.impl();
    if (impl.inPass) throw std::runtime_error("렌더패스가 겹침");
    impl.inPass = true;
    if (depth.texture) width = depth.texture->width, height = depth.texture->height;
    auto& attachments = impl.attachments;
    bound.clear(), attachments.clear();
    for (std::size_t i = 0; i < count; ++i) {
        const Color& c = colors[i];
        VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        if (c.texture) {
            width = c.texture->width, height = c.texture->height;
            a.imageView = c.texture->view;
            a.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            a.loadOp = c.clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
            a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            if (c.clear) std::copy(c.clear->begin(), c.clear->end(), a.clearValue.color.float32);
        }
        attachments.push_back(a);
    }
    VkRenderingAttachmentInfo depthInfo{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    if (depth.texture) {
        depthInfo.imageView = depthView = depth.texture->view;
        depthInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        depthInfo.loadOp = depth.clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        depthInfo.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depthInfo.clearValue.depthStencil.depth = depth.clear.value_or(0);
    }
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea.extent = {std::uint32_t(width), std::uint32_t(height)};
    info.layerCount = 1;
    info.colorAttachmentCount = std::uint32_t(attachments.size());
    info.pColorAttachments = attachments.data();
    info.pDepthAttachment = depth.texture ? &depthInfo : nullptr;
    vkCmdBeginRenderingKHR(cmd, &info);
    setDepthRange(0, 1);
    setScissor(0, 0, width, height);
}

RenderPass::~RenderPass() {
    vkCmdEndRenderingKHR(cmd);
    device.impl().inPass = false;
    device.barrier();
}

// 같은 깊이와 첫 색을 두고 뒤쪽 출력만 바꾼다.
void RenderPass::outputs(const Texture* const* extra, int count) {
    auto& a = device.impl().attachments;
    if (count<0 || count>7 || a.size()!=std::size_t(1+additional)) throw std::runtime_error("Invalid attachment count");
    for (int i=0;i<count;i++) if (!extra[i] || extra[i]->width!=width || extra[i]->height!=height)
        throw std::runtime_error("Invalid attachment extent");
    for (int i=0;i<count;i++) {
        if (extra[i]->view==a.front().imageView || extra[i]->depth()) throw std::runtime_error("Invalid output binding");
        for (int j=0;j<i;j++) if (extra[i]->view==extra[j]->view) throw std::runtime_error("Repeated output binding");
    }
    if (count == additional) {
        int i = 0;
        while (i < count && extra[i]->view == a[i+1].imageView) ++i;
        if (i == count) return;
    }
    vkCmdEndRenderingKHR(cmd);
    device.barrier();
    additional = count;
    a.resize(1);
    a.front().loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    for (int i = 0; i < count; i++) {
        auto color = a.front();
        color.imageView = extra[i]->view;
        a.push_back(color);
    }
    VkRenderingAttachmentInfo z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    z.imageView = depthView, z.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    z.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD, z.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea.extent = {unsigned(width),unsigned(height)};
    info.layerCount = 1, info.colorAttachmentCount = unsigned(a.size());
    info.pColorAttachments = a.data(), info.pDepthAttachment = depthView ? &z : nullptr;
    vkCmdBeginRenderingKHR(cmd,&info);
}

void RenderPass::setPipeline(const PipelinePtr& p, const Texture* const* extra, int count) {
    if (additional || count) outputs(extra,count);
    if (!p || !p->error.empty()) throw std::runtime_error("쓸 수 없는 파이프라인" + (p ? ": " + p->error : std::string()));
    if (p == pipeline) return;
    pipeline = p;
    dirty = true;
    const VkPipeline handle = hasDepth ? p->withDepth : p->withoutDepth;
    if (!handle) throw std::runtime_error("깊이 버퍼가 필요한 파이프라인을 깊이 없이 씀");
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, handle);
}

void RenderPass::setUniform(std::string_view name, const Slice& value) {
    bind(name, {value, VK_NULL_HANDLE, VK_NULL_HANDLE});
}

void RenderPass::bind(std::string_view name, const Bound& value) {
    const std::size_t id = std::size_t(uniformId(name));
    if (id >= bound.size()) bound.resize(id + 16);
    if (bound[id] == value) return;
    bound[id] = value;
    dirty = true;
}

void RenderPass::setTexture(std::string_view name, const Texture& texture, const SamplerInfo& sampler) {
    bind(name, {{}, texture.view, device.sampler(sampler)});
}

void RenderPass::setVertexBuffer(int slot, const Slice& b) { vkCmdBindVertexBuffers(cmd, std::uint32_t(slot), 1, &b.buffer, &b.offset); }
void RenderPass::setIndexBuffer(const Slice& b, VkIndexType type) { vkCmdBindIndexBuffer(cmd, b.buffer, b.offset, type); }

void RenderPass::setDepthRange(float near, float far) {
    const VkViewport viewport{0, 0, float(width), float(height), near, far};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
}

void RenderPass::setScissor(int x, int y, int w, int h) {
    const VkRect2D rect{{x, y}, {std::uint32_t(w), std::uint32_t(h)}};
    vkCmdSetScissor(cmd, 0, 1, &rect);
}

void RenderPass::pushConstants(const void* data, std::size_t size) {
    vkCmdPushConstants(cmd, pipeline->layout, VK_SHADER_STAGE_ALL, 0, std::uint32_t(size), data);
}

void RenderPass::pushDescriptors() {
    if (!dirty) return;
    dirty = false;
    constexpr std::size_t kMost = 32;
    const std::size_t n = pipeline->uniforms.size();
    if (n == 0) return;
    if (n > kMost) throw std::runtime_error("유니폼이 너무 많음");
    VkWriteDescriptorSet writes[kMost];
    VkDescriptorBufferInfo buffers[kMost];
    VkDescriptorImageInfo images[kMost];
    VkBufferView views[kMost];
    for (std::size_t i = 0; i < n; i++) {
        const UniformInfo& u = pipeline->uniforms[i];
        if (std::size_t(u.id) >= bound.size() || (!bound[std::size_t(u.id)].buffer.buffer && !bound[std::size_t(u.id)].view)) throw std::runtime_error("Missing uniform " + u.name);
        const Bound& b = bound[std::size_t(u.id)];
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[i].dstBinding = std::uint32_t(i);
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = u.type;
        if (u.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) {
            buffers[i] = {b.buffer.buffer, b.buffer.offset, b.buffer.length};
            writes[i].pBufferInfo = &buffers[i];
        } else if (u.type == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) {
            images[i] = {b.sampler, b.view, VK_IMAGE_LAYOUT_GENERAL};
            writes[i].pImageInfo = &images[i];
        } else {
            views[i] = device.impl().bufferView(b.buffer, u.format);
            writes[i].pTexelBufferView = &views[i];
        }
    }
    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->layout, 0, std::uint32_t(n), writes);
}

void RenderPass::draw(int vertices, int instances, int firstVertex, int firstInstance) {
    pushDescriptors();
    vkCmdDraw(cmd, std::uint32_t(vertices), std::uint32_t(instances), std::uint32_t(firstVertex), std::uint32_t(firstInstance));
}

void RenderPass::drawIndexed(int indices, int instances, int firstIndex, int vertexOffset, int firstInstance) {
    pushDescriptors();
    vkCmdDrawIndexed(cmd, std::uint32_t(indices), std::uint32_t(instances), std::uint32_t(firstIndex), vertexOffset, std::uint32_t(firstInstance));
}

void RenderPass::drawIndexedIndirect(const Slice& commands, int count) {
    pushDescriptors();
    vkCmdDrawIndexedIndirect(cmd, commands.buffer, commands.offset, std::uint32_t(count), sizeof(VkDrawIndexedIndirectCommand));
}

struct Arena::Page {
    BufferPtr buffer;
    VmaVirtualBlock block = VK_NULL_HANDLE;
    ~Page() {
        vmaClearVirtualBlock(block);
        vmaDestroyVirtualBlock(block);
    }
};

Arena::Arena(Device& device, VkBufferUsageFlags usage, std::size_t unit, std::uint32_t unitsPerPage) : device(device), usage(usage), unit(unit), unitsPerPage(unitsPerPage) {}
Arena::~Arena() = default;

Arena::Piece Arena::upload(const void* data, std::uint32_t units, bool barrier) {
    if (units == 0) return {};
    VmaVirtualAllocationCreateInfo info{};
    info.size = units;
    VmaVirtualAllocation id = VK_NULL_HANDLE;
    VkDeviceSize at = 0;
    std::size_t page = 0;
    while (page < pages.size() && vmaVirtualAllocate(pages[page]->block, &info, &id, &at) != VK_SUCCESS) page++;
    if (page == pages.size()) {
        auto p = std::make_shared<Page>();
        VmaVirtualBlockCreateInfo block{};
        block.size = std::max(units, unitsPerPage);
        p->buffer = device.createBuffer(block.size * unit, usage);
        check(vmaCreateVirtualBlock(&block, &p->block), "버퍼 나누기");
        check(vmaVirtualAllocate(p->block, &info, &id, &at), "버퍼 나누기");
        pages.push_back(std::move(p));
    }
    device.upload(*pages[page]->buffer, at * unit, data, std::size_t(units) * unit, barrier);
    return {int(page), std::uint32_t(at), units, id};
}

void Arena::release(Piece& piece) {
    if (!piece) return;
    device.impl().retire([page = pages[std::size_t(piece.page)], id = static_cast<VmaVirtualAllocation>(piece.id)] { vmaVirtualFree(page->block, id); });
    piece = {};
}

Slice Arena::page(int i) const {
    const Buffer& b = *pages[std::size_t(i)]->buffer;
    return {b.handle, 0, b.size};
}

std::size_t Arena::bytes() const {
    std::size_t n = 0;
    for (const auto& p : pages) n += p->buffer->size;
    return n;
}

}  // namespace mc::gpu
