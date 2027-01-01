#pragma once
// Vulkan 계층. 바닐라 com.mojang.renderpearl 의 Vulkan 쪽과 같은 규칙이다:
// 동적 렌더링, 푸시 디스크립터, 이미지는 늘 GENERAL 레이아웃, 패스 사이에는 전역 장벽 하나, 뷰포트는 뒤집지 않는다
// (그래서 그림의 첫 줄이 화면 맨 아래다. 화면에 낼 때와 PNG 로 저장할 때만 뒤집는다).
#include "shader_compiler.h"
#include "version.h"

#include <vulkan/vulkan_core.h>

#include <array>
#include <atomic>
#include <functional>
#include <initializer_list>
#include <map>
#include <stdexcept>
#include <optional>
#include <tuple>

struct VmaAllocator_T;
struct VmaAllocation_T;

namespace mc::gpu {

struct Buffer {
    VkBuffer handle = VK_NULL_HANDLE;
    VmaAllocation_T* memory = nullptr;
    VkDeviceSize size = 0;
    std::uint8_t* mapped = nullptr;  // CPU 가 볼 수 있는 버퍼만
};
using BufferPtr = std::shared_ptr<Buffer>;

struct Slice {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceSize offset = 0, length = 0;
};

struct SamplerInfo {
    bool linearMin = false, linearMag = false, repeatU = false, repeatV = false;
    int anisotropy = 1;
    float maxLod = 1000.0f;
    bool operator<(const SamplerInfo& o) const {
        return std::tie(linearMin, linearMag, repeatU, repeatV, anisotropy, maxLod) <
               std::tie(o.linearMin, o.linearMag, o.repeatU, o.repeatV, o.anisotropy, o.maxLod);
    }
};

struct Texture {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation_T* memory = nullptr;
    VkFormat format = VK_FORMAT_UNDEFINED;
    int width = 0, height = 0, mips = 1, layers = 1;
    SamplerInfo sampler;  // 따로 정하지 않았을 때 쓰는 것 (바닐라 AbstractTexture.sampler)
    bool depth() const { return format == VK_FORMAT_D32_SFLOAT; }
};
using TexturePtr = std::shared_ptr<Texture>;

int uniformId(std::string_view name);  // 유니폼 이름의 번호. 그릴 때마다 이름을 견주지 않으려고 쓴다 (주 스레드가 아니어도 된다)

struct UniformInfo {
    std::string name;
    VkDescriptorType type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    VkFormat format = VK_FORMAT_UNDEFINED;  // 텍셀 버퍼만
    int id = -1;                            // uniformId(name). 파이프라인을 만들 때 채운다
};

// 바닐라 RenderPipeline 하나 (src/gen/pipelines.h 의 한 줄)
struct PipelineInfo {
    struct Element { std::string name; int offset; VkFormat format; };
    struct VertexBinding { int slot, stride, stepRate; std::vector<Element> elements; };
    struct Target { bool used = false; VkFormat format = VK_FORMAT_UNDEFINED; VkPipelineColorBlendAttachmentState blend{}; };

    std::string name, kind, vertexShader, fragmentShader;
    std::vector<Define> defines;
    std::string topologyName;  // QUADS, LINES 는 공용 인덱스 버퍼로 삼각형이 된다
    VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPolygonMode polygonMode = VK_POLYGON_MODE_FILL;
    bool cull = true, hasDepth = false, depthWrite = false;
    VkCompareOp depthCompare = VK_COMPARE_OP_ALWAYS;
    float depthBiasSlope = 0, depthBiasConstant = 0;
    int pushConstantSize = 0;
    std::vector<Target> targets;
    std::vector<VertexBinding> vertexBindings;
    std::vector<UniformInfo> uniforms;
#if MC >= 260400
    bool readsTargets = false;  // 앞 단계가 그린 것을 같은 픽셀에서 읽는다 (subpassInput)
    bool required(bool improvedFog, bool improvedTransparency) const { return kind == "required" || (kind.size() == 4 && kind[std::size_t(improvedFog) + std::size_t(improvedTransparency) * 2] == '1'); }  // 이 설정에서 못 만들면 팩을 끈다
#endif

    static const std::vector<PipelineInfo>& all();
    static const PipelineInfo& get(std::string_view name);  // "minecraft:pipeline/gui"
};

struct Pipeline {
    VkPipeline withDepth = VK_NULL_HANDLE, withoutDepth = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    std::vector<UniformInfo> uniforms;  // 바인딩 번호 순서. 셰이더가 실제로 쓰는 것만
    std::string error;                  // 비어 있지 않으면 만들지 못한 것
    bool writesDepth = false;           // 조각 셰이더가 깊이를 직접 적는다 (gl_FragDepth)
};
using PipelinePtr = std::shared_ptr<Pipeline>;

struct Compute {  // 계산 셰이더 하나. 저장 버퍼만 받는다 (바인딩 0부터 차례로)
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
};
using ComputePtr = std::shared_ptr<Compute>;

struct OutOfMemory : std::runtime_error {  // 그래픽 카드나 PC 의 메모리가 모자란다
    using std::runtime_error::runtime_error;
};

// 그래픽 메모리가 모자랄 때 무엇을 카드에 남길까. OpenGL 은 드라이버가 알아서 하지만 Vulkan 은 우리가 알려 주어야 한다. 넘치지 않으면 아무것도 달라지지 않는다
enum class Keep {
    Auto,    // 그려 넣는 화면이면 First, 아니면 Normal
    First,   // 화면과 깊이: 매 프레임 여러 번 읽고 쓴다. 밀려나면 가장 아프다
    Normal,
    Last,    // 움직이는 그림의 장면들: 수천 장이지만 한 틱에 몇 장만 읽는다
};

class Device {
public:
    // guarded: 셰이더가 범위 밖을 읽어도 안전하다. 조금 느려서 남이 쓴 셰이더(쉐이더팩)를 돌릴 때만 켠다
    explicit Device(bool validation, const std::vector<const char*>& instanceExtensions = {}, bool guarded = false);
    ~Device();
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    VkInstance instance() const;
    std::string name() const;
    struct Info { std::string name, type, vendor, driver; };  // F3 에 적는 그대로 (VulkanPhysicalDevice)
    Info info() const;  // F3 화면
    int maxTextureSide() const;            // 만들 수 있는 가장 긴 변
    std::int64_t maxAllocation() const;    // 한 번에 잡을 수 있는 메모리
    std::uint32_t maxTexelBufferElements() const;  // 셰이더가 텍셀 버퍼 하나에서 볼 수 있는 칸
    struct Memory { std::int64_t used, budget; };  // 이 프로그램이 쓰는 그래픽 메모리와 윈도우가 지금 허락한 몫 (바이트). 모르면 둘 다 0
    Memory memory() const;
    std::int64_t roomForTexture() const;   // 텍스처 한 장이 차지해도 버벅이지 않을 만큼
    int validationMessages() const;  // 검증 레이어가 지적한 수

    BufferPtr createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool cpuVisible = false);
    TexturePtr createTexture(VkFormat format, int width, int height, VkImageUsageFlags usage, int mips = 1, int layers = 1, Keep keep = Keep::Auto);
    TexturePtr mipView(const TexturePtr& of, int mip, bool opaque = false);  // 밉 한 단계에 그릴 때. opaque: 적힌 투명도와 상관없이 비치지 않는 그림으로 읽는다
    VkSampler sampler(const SamplerInfo& info);
    PipelinePtr createPipeline(const PipelineInfo& info, const ShaderFiles& files, const ShaderCompiler& compiler);  // 여러 스레드에서 불러도 된다

    ComputePtr createCompute(std::string_view name, std::string_view glsl, int buffers, const ShaderCompiler& compiler);
    void dispatch(const Compute& program, const std::vector<Slice>& buffers, int groups);  // 렌더패스 밖에서. 앞뒤의 장벽은 부르는 쪽이

    // 이번 프레임에만 쓰는 메모리 (유니폼, 정점). align 은 2의 거듭제곱
    Slice transient(const void* data, std::size_t size, std::size_t align = 256);
    void upload(const Buffer& to, VkDeviceSize offset, const void* data, std::size_t size, bool wait = true);  // wait 가 거짓이면 장벽을 부른 쪽이 나중에 친다
    void upload(const Texture& to, const void* pixels, int width, int height, int x = 0, int y = 0, int mip = 0, int layer = 0);
    void zero(const Buffer& b);
    void mipmaps(const Texture& t);
    void clear(const Texture& t, float r, float g, float b, float a);
    void clearDepth(const Texture& t, float value);
    void copy(const Texture& from, const Texture& to);
    void blit(const Texture& from, const Texture& to, bool flip = false);  // 크기를 맞춰 옮긴다. flip: 위아래를 뒤집는다 (그린 화면은 아래에서부터, 읽은 그림은 위에서부터다)
    std::uint8_t* reserve(std::size_t size, std::size_t align, Slice& out);  // transient 와 같은 곳을 비워 준다. 받은 자리에 차례로 쓰고(읽지 않는다) flush 를 부른다
    void flush(const Slice& written);
    std::vector<std::uint8_t> read(const Texture& from, int mip = 0);  // 끝날 때까지 기다려 픽셀을 가져온다
    std::vector<std::uint8_t> read(const Slice& from);    // 버퍼도 마찬가지로 (검사용)

    // 사각형(0,1,2,2,3,0)과 선(0,1,2,3,2,1) 공용 인덱스 (32비트)
    Slice quadIndices(int quads);
    Slice lineIndices(int lines);

    // GPU 시간 재기: watching 이면 프레임마다 처음부터 끝까지 든 시간만(F3 의 사용률), timing 을 켜면 mark 를 부른 자리마다 그때까지의 일에 든 시간을 이름에 더한다. gpuReport 가 프레임 평균(ms)을 적고 비운다
    bool timing = false, watching = false;
    double gpuSeconds() const;  // 지난 세 프레임의 평균
    void mark(const char* name);
    void gpuReport();

    VkCommandBuffer commands();  // 지금 기록 중인 명령
    void barrier();
    // 기록한 것을 큐에 넣는다. how 가 있으면 넣는 일을 그것이 한다(명령과 펜스를 받는다). threaded 면 다른 스레드에서 불린다
    using Send = std::function<void(VkCommandBuffer, VkFence)>;
    void submit(Send how = {});
    void drain();     // 다른 스레드에 맡긴 제출이 모두 끝나기를 기다린다. 거기서 난 오류는 여기나 다음 submit 에서 던진다
    void waitIdle();
    void trim();      // 큰 그림을 올리느라 늘어난 임시 메모리를 돌려준다. 팩을 읽은 뒤에
    bool hurry = false;     // 이 프로그램을 끄는 참이다: 뒤에서 만들던 파이프라인(buildAsync)이 남았으면 기다리지 않고 바로 끝낸다. 드라이버 안에서 도는 것은 멈출 수가 없다
    bool threaded = false;  // 제출과 화면 내보내기를 다른 스레드가 하게 한다. 그동안 다음 프레임을 만들 수 있다

    struct Impl;
    Impl& impl() { return *d; }

private:
    std::unique_ptr<Impl> d;
};

// 큰 버퍼 몇 장을 잘라 쓴다. 크기와 자리는 unit 바이트 단위. 돌려준 조각은 GPU 가 다 읽은 뒤에 다시 쓴다
class Arena {
public:
    struct Piece {
        int page = -1;
        std::uint32_t offset = 0, size = 0;
        void* id = nullptr;
        explicit operator bool() const { return page >= 0; }
    };
    Arena(Device& device, VkBufferUsageFlags usage, std::size_t unit, std::uint32_t unitsPerPage);
    ~Arena();
    Arena(const Arena&) = delete;
    Piece upload(const void* data, std::uint32_t units, bool barrier = true);  // barrier 가 거짓이면 다 올린 다음, 읽기 전에 부른 쪽이 Device::barrier 를 한 번 한다
    void release(Piece& piece);  // 빈 조각이면 아무 일도 하지 않는다
    Slice page(int i) const;
    std::size_t bytes() const;   // 잡아 둔 전체 크기

private:
    struct Page;
    Device& device;
    VkBufferUsageFlags usage;
    std::size_t unit;
    std::uint32_t unitsPerPage;
    std::vector<std::shared_ptr<Page>> pages;
};

// 창에 내보내기. 그림을 위아래로 뒤집어 옮긴다 (바닐라 VulkanGpuSurface)
class Swapchain {
public:
    // surface 는 여기서 지운다. aside: 곁의 창이다. 모니터를 기다리지 않고(보낼 자리가 없으면 그 장은 거른다), 그 창만의 오류는 던지지 않고 broken 으로 알린다
    Swapchain(Device& device, VkSurfaceKHR surface, bool aside = false);
    ~Swapchain();
    Swapchain(const Swapchain&) = delete;
    void present(const Texture& image, int windowWidth, int windowHeight, bool vsync);  // 제출까지 한다. 창 크기가 바뀌면 알아서 다시 만든다
    const char* mode() const { return chosen; }
    std::atomic<bool> broken{false};  // 더 내보낼 수 없다

private:
    Device& device;
    VkSurfaceKHR surface;
    const bool aside;
    VkSwapchainKHR chain = VK_NULL_HANDLE;
    std::vector<VkImage> images;
    std::vector<VkSemaphore> acquired, rendered;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer copies[3]{};  // 화면 버퍼로 옮기는 명령. 두 프레임만 앞서 가므로 셋이면 겹치지 않는다
    std::size_t frame = 0;
    std::size_t born = 0;  // 지금 것을 만든 때의 frame
    int width = 0, height = 0;
    bool fifo = false;
    const char* chosen = "";
    std::atomic<bool> stale{false};  // 창이 바뀌어 다시 만들어야 한다

    void create(int w, int h, bool vsync);
    void destroy();
    void show(VkCommandBuffer cmd, VkFence fence, VkImage image, int imageWidth, int imageHeight);
};

class RenderPass {
public:
    struct Color { const Texture* texture = nullptr; std::optional<std::array<float, 4>> clear; };
    struct Depth { const Texture* texture = nullptr; std::optional<float> clear; };

    RenderPass(Device& dev, std::initializer_list<Color> colors, const Depth& depth = {}) : RenderPass(dev, colors.begin(), colors.size(), depth) {}
    RenderPass(Device& dev, const std::vector<Color>& colors, const Depth& depth = {}) : RenderPass(dev, colors.data(), colors.size(), depth) {}
    ~RenderPass();
    RenderPass(const RenderPass&) = delete;

    void setPipeline(const PipelinePtr& pipeline, const Texture* const* extra = nullptr, int count = 0);
    void setUniform(std::string_view name, const Slice& value);  // 셰이더가 안 쓰는 이름은 조용히 넘어간다 (바닐라와 같다)
    void setTexture(std::string_view name, const Texture& texture, const SamplerInfo& sampler);
    void setVertexBuffer(int slot, const Slice& buffer);
    void setIndexBuffer(const Slice& buffer, VkIndexType type = VK_INDEX_TYPE_UINT32);
    void setScissor(int x, int y, int width, int height);
    void setDepthRange(float near, float far);  // 조각의 깊이(0~1)를 이 사이로 옮긴다. 열 때는 0, 1
    void pushConstants(const void* data, std::size_t size);
    void draw(int vertices, int instances = 1, int firstVertex = 0, int firstInstance = 0);
    void drawIndexed(int indices, int instances = 1, int firstIndex = 0, int vertexOffset = 0, int firstInstance = 0);
    void drawIndexedIndirect(const Slice& commands, int count);  // VkDrawIndexedIndirectCommand 들

private:
    friend struct Device::Impl;
    RenderPass(Device& dev, const Color* colors, std::size_t count, const Depth& depth);
    struct Bound {
        Slice buffer;
        VkImageView view = VK_NULL_HANDLE;
        VkSampler sampler = VK_NULL_HANDLE;
        bool operator==(const Bound& o) const { return buffer.buffer == o.buffer.buffer && buffer.offset == o.buffer.offset && buffer.length == o.buffer.length && view == o.view && sampler == o.sampler; }
    };
    Device& device;
    VkCommandBuffer cmd;
    PipelinePtr pipeline;
    std::vector<Bound>& bound;  // [uniformId]
    bool hasDepth, dirty = false;
    int additional = 0;
    VkImageView depthView = VK_NULL_HANDLE;
    void outputs(const Texture* const* extra, int count);
    int width = 0, height = 0;

    void bind(std::string_view name, const Bound& value);
    void pushDescriptors();
};

}  // namespace mc::gpu
