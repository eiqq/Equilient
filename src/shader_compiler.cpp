#include "shader_compiler.h"

#include <mutex>
#include <stdexcept>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace fs = std::filesystem;

namespace mc {
namespace {

constexpr int kTargetVulkan = 0;
constexpr std::uint32_t kVulkan12 = (1u << 22) | (2u << 12);  // 바닐라가 넘기는 4202496

struct IncludeResult {  // shaderc_include_result
    const char* sourceName;
    std::size_t sourceNameLength;
    const char* content;
    std::size_t contentLength;
    void* userData;
};

struct IncludeContext {
    const Includes& includes;
    std::vector<std::unique_ptr<IncludeResult>> results;  // 컴파일이 끝날 때까지 살려 둔다
};

IncludeResult* resolveInclude(void* user, const char* requested, int, const char*, std::size_t) {
    static constexpr std::string_view notFound = "not found", malformed = "malformed id";
    auto& ctx = *static_cast<IncludeContext*>(user);
    auto result = std::make_unique<IncludeResult>(IncludeResult{"", 0, "", 0, nullptr});

    // Identifier.tryParse: 이름공간이 없으면 minecraft
    std::string_view text = requested, ns = "minecraft", path = text;
    if (auto colon = text.find(':'); colon != std::string_view::npos) {
        path = text.substr(colon + 1);
        if (colon != 0) ns = text.substr(0, colon);
    }
    if (!validNamespace(ns) || !validPath(path)) {
        result->content = malformed.data();
        result->contentLength = malformed.size();
    } else if (auto it = ctx.includes.find(std::string(ns) + ":" + std::string(path)); it == ctx.includes.end()) {
        result->content = notFound.data();
        result->contentLength = notFound.size();
    } else {
        *result = {it->first.data(), it->first.size(), it->second.data(), it->second.size(), nullptr};
    }
    ctx.results.push_back(std::move(result));
    return ctx.results.back().get();
}

void releaseInclude(void*, IncludeResult*) {}

bool endsWith(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

}  // namespace

ShaderFiles ShaderFiles::load(const Resources& resources) {
    constexpr std::string_view kShaders = "shaders/", kInclude = "shaders/include/";
    ShaderFiles out;
    for (const std::string& id : resources.list("shaders")) {
        const auto [ns, path] = splitId(id);
        if (endsWith(path, ".vsh") || endsWith(path, ".fsh")) {
            const Stage stage = endsWith(path, ".vsh") ? Stage::Vertex : Stage::Fragment;
            out.sources[int(stage)][ns + ":" + path.substr(kShaders.size(), path.size() - kShaders.size() - 4)] = *resources.read(id);
        } else if (path.compare(0, kInclude.size(), kInclude) == 0 && endsWith(path, ".glsl")) {
            out.includes[ns + ":" + path.substr(kInclude.size())] = *resources.read(id);
        }
    }
    return out;
}

struct ShaderCompiler::Api {
    HMODULE dll = nullptr;
    void* (*compiler_initialize)();
    void (*compiler_release)(void*);
    void* (*options_initialize)();
    void (*options_release)(void*);
    void (*add_macro)(void*, const char*, std::size_t, const char*, std::size_t);
    void (*set_target_env)(void*, int, std::uint32_t);
    void (*set_auto_bind_uniforms)(void*, bool);
    void (*set_preserve_bindings)(void*, bool);
    void (*set_generate_debug_info)(void*);
    void (*set_optimization_level)(void*, int);
    void (*set_include_callbacks)(void*, IncludeResult* (*)(void*, const char*, int, const char*, std::size_t), void (*)(void*, IncludeResult*), void*);
    void* (*compile_into_spv)(void*, const char*, std::size_t, int, const char*, const char*, void*);
    int (*result_status)(void*);
    const char* (*result_error)(void*);
    std::size_t (*result_length)(void*);
    const char* (*result_bytes)(void*);
    void (*result_release)(void*);

    std::mutex lock;
    std::vector<void*> pool;  // 쉬는 컴파일러

    template <class F>
    void bind(F& f, const char* name) {
        f = reinterpret_cast<F>(GetProcAddress(dll, name));
        if (!f) throw std::runtime_error(std::string("shaderc.dll 에 함수가 없음: ") + name);
    }
};

ShaderCompiler::ShaderCompiler(const fs::path& shadercDll) : api(std::make_unique<Api>()) {
    Api& a = *api;
    a.dll = LoadLibraryW(std::filesystem::absolute(shadercDll).c_str());  // 창을 만들면 상대 경로로는 못 찾는다 (SetDllDirectory)
    if (!a.dll) throw std::runtime_error("shaderc.dll 을 열 수 없음: " + shadercDll.u8string());
    a.bind(a.compiler_initialize, "shaderc_compiler_initialize");
    a.bind(a.compiler_release, "shaderc_compiler_release");
    a.bind(a.options_initialize, "shaderc_compile_options_initialize");
    a.bind(a.options_release, "shaderc_compile_options_release");
    a.bind(a.add_macro, "shaderc_compile_options_add_macro_definition");
    a.bind(a.set_target_env, "shaderc_compile_options_set_target_env");
    a.bind(a.set_auto_bind_uniforms, "shaderc_compile_options_set_auto_bind_uniforms");
    a.bind(a.set_preserve_bindings, "shaderc_compile_options_set_preserve_bindings");
    a.bind(a.set_generate_debug_info, "shaderc_compile_options_set_generate_debug_info");
    a.bind(a.set_optimization_level, "shaderc_compile_options_set_optimization_level");
    a.bind(a.set_include_callbacks, "shaderc_compile_options_set_include_callbacks");
    a.bind(a.compile_into_spv, "shaderc_compile_into_spv");
    a.bind(a.result_status, "shaderc_result_get_compilation_status");
    a.bind(a.result_error, "shaderc_result_get_error_message");
    a.bind(a.result_length, "shaderc_result_get_length");
    a.bind(a.result_bytes, "shaderc_result_get_bytes");
    a.bind(a.result_release, "shaderc_result_release");
}

ShaderCompiler::~ShaderCompiler() {
    for (void* c : api->pool) api->compiler_release(c);
    if (api->dll) FreeLibrary(api->dll);
}

SpvResult ShaderCompiler::compile(std::string_view name, std::string_view source, Stage stage, const std::vector<Define>& defines,
                                  const Includes& includes, const DeviceMacros& device) const {
    Api& a = *api;
    // 순서까지 바닐라 createBaseShaderOptions / compileToSpv 그대로
    void* options = a.options_initialize();
    a.set_target_env(options, kTargetVulkan, kVulkan12);
    a.set_auto_bind_uniforms(options, true);
    a.set_preserve_bindings(options, false);
    a.set_generate_debug_info(options);
    a.set_optimization_level(options, 0);
    auto macro = [&](std::string_view k, std::string_view v) { a.add_macro(options, k.data(), k.size(), v.data(), v.size()); };
    if (device.depthZeroToOne) macro("RENDERPEARL_DEPTH_IS_ZERO_TO_ONE", "");
    if (device.explicitDepthInvariance) macro("RENDERPEARL_EXPLICIT_DEPTH_INVARIANCE", "");
    if (device.instanceIndexIncludesBase) macro("RENDERPEARL_INSTANCE_INDEX_INCLUDES_BASE_INSTANCE", "");
    for (const Define& d : defines) macro(d.key, d.value);
    IncludeContext ctx{includes, {}};
    a.set_include_callbacks(options, resolveInclude, releaseInclude, &ctx);

    void* compiler = nullptr;
    {
        std::lock_guard guard(a.lock);
        if (!a.pool.empty()) {
            compiler = a.pool.back();
            a.pool.pop_back();
        }
    }
    if (!compiler) compiler = a.compiler_initialize();
    void* result = a.compile_into_spv(compiler, source.data(), source.size(), int(stage), std::string(name).c_str(), "main", options);
    {
        std::lock_guard guard(a.lock);
        a.pool.push_back(compiler);
    }

    SpvResult out;
    out.ok = a.result_status(result) == 0;
    if (out.ok) {
        const char* bytes = a.result_bytes(result);
        out.spv.assign(bytes, bytes + a.result_length(result));
    } else {
        out.error = std::string("Couldn't parse GLSL: ") + a.result_error(result);
    }
    a.result_release(result);
    a.options_release(options);
    return out;
}

}  // namespace mc
