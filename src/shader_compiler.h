#pragma once
// GLSL -> SPIR-V. 바닐라 26.3 의 GlslCompiler 와 같은 라이브러리(shaderc.dll), 같은 설정으로 부른다.
// 그래서 바닐라에서 되는 팩 셰이더는 그대로 되고, 안 되는 것은 같은 오류로 안 된다.
#include "pack.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace mc {

enum class Stage { Vertex = 0, Fragment = 1, Compute = 2 };  // shaderc_shader_kind 값과 같다. Compute 는 우리가 만든 것에만

struct Define {
    std::string key, value;  // 값 없는 플래그는 value = ""
};

// 그래픽 장치에 따라 바닐라가 넣는 매크로
struct DeviceMacros {
    bool depthZeroToOne = true;             // RENDERPEARL_DEPTH_IS_ZERO_TO_ONE
    bool explicitDepthInvariance = false;   // RENDERPEARL_EXPLICIT_DEPTH_INVARIANCE
    bool instanceIndexIncludesBase = true;  // RENDERPEARL_INSTANCE_INDEX_INCLUDES_BASE_INSTANCE
};

using Includes = std::unordered_map<std::string, std::string>;  // "minecraft:fog.glsl" -> 본문

struct SpvResult {
    bool ok = false;
    std::vector<std::uint8_t> spv;
    std::string error;  // 바닐라와 같은 문구
};

// 팩들에서 모은 셰이더 파일 (바닐라 ShaderManager.loadConfigs)
struct ShaderFiles {
    std::unordered_map<std::string, std::string> sources[2];  // [Stage] "minecraft:core/text" -> 본문
    Includes includes;

    static ShaderFiles load(const Resources& resources);
};

class ShaderCompiler {
public:
    explicit ShaderCompiler(const std::filesystem::path& shadercDll);
    ~ShaderCompiler();

    // 여러 스레드에서 동시에 불러도 된다
    SpvResult compile(std::string_view name, std::string_view source, Stage stage, const std::vector<Define>& defines,
                      const Includes& includes, const DeviceMacros& device = {}) const;

private:
    struct Api;
    std::unique_ptr<Api> api;
};

}  // namespace mc
