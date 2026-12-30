#pragma once
#include "../../gpu.h"
#include "../../image.h"
#include "../../matrix.h"
#include "../../words.h"

#include <fstream>

namespace mc {
class Game;
class SceneLook;
class RenderContext;
}

namespace mc::addons::shaders {
namespace fs = std::filesystem;
using Files = std::map<std::string, std::string, std::less<>>;
using Values = std::map<std::string, int>;

struct Label {
    std::string en, ko;
    const std::string& get() const { return korean && !ko.empty() ? ko : en; }
};
struct Option {
    enum Kind { Toggle, Choice, Slider } kind = Toggle;
    std::string id;
    Label label, tip, group, unit;
    std::vector<std::string> values;
    std::vector<Label> labels;
    int initial = 0;
    int index(const Values& v) const;
    std::string display(int i) const;
};
struct Profile { Label name; Values values; };
struct Menu {
    std::vector<Option> options;
    std::vector<Profile> profiles;
    int profile(const Values& v) const;         // 지금 값과 맞는 프리셋. 없으면 -1
    void set(Values& v, const Option& o, int i) const;
    void use(Values& v, int profile) const;
};
struct Material {
    int number = 0;
    std::string kind, id;
    Files states;
    bool matches(std::string_view name, std::string_view state, bool tagged) const;
};
struct Size {
    float scale = 1;
    int width = 0, height = 0;
    std::pair<int, int> pixels(int w, int h) const;
};
struct Target {
    Size size;
    VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
    Float4 clear{};
    bool keep = false, mip = false, fog = false;  // fog: 안개색으로 지운다
};
struct Picture {
    Image image;
    gpu::SamplerInfo sampler;
    VkFormat format=VK_FORMAT_R8G8B8A8_UNORM;
};
Picture slices(const std::string& bytes,int width,int height,int depth,bool rgb16);
struct Shadow {
    int resolution = 1024, cascades = 1;
    float distance = 96, rotation = 0;
    bool enabled = false, terrain = true, entities = true, translucent = false, color = false, auxiliary = false;
    std::string vertex, surface;
};
struct World {
    std::string vertex, surface;
    Files inputs;
    std::vector<std::string> outputs;
    bool fog = true, blend = true, depthWrite = false;
};
struct Pass {
    enum Stage { Prepare, Before, After, Final } stage = Final;
    std::string vertex, fragment, blend = "replace";
    Files inputs;
    std::vector<std::string> outputs;
};
struct Frame {
    Mat4 projection, view, previousProjection, previousView;
    Mat4 inverseProjection, inverseView, inversePreviousProjection, inversePreviousView;
    Mat4 shadowClip, farShadowClip;
    Float4 cameraBlock, cameraOffset, previousBlock, previousOffset;
    Float4 sun, moon, sky, fogColor, fogRange, weather, time, screen, effects, eye;
    Mat4 shadowView, shadowProjection;
    Float4 settings; // RGSS, 잡음 크기, 바이옴, 강수
    Float4 values[128];
    Float4 player;
};
struct Expressions {
    struct Node {
        int op=0, arg[4]{}, offset=0;
        Float4 value{};
    };
    std::vector<Node> nodes;
    std::vector<int> result;
    std::vector<std::pair<std::string,int>> biomes;
    void compile(const Files& expressions);
    void evaluate(Frame& frame,bool reset);
};
struct Spec : Menu {
    Files computed;
    int noiseSize=256;
    Label name, description;
    std::string author, version, icon;
    std::vector<Material> materials;
    std::map<std::string, Target> targets;
    std::map<std::string, Picture> images;
    std::map<std::string, World> world;
    std::vector<Pass> passes;
    Shadow shadow;
    Files lighting, files;
    std::vector<Define> defines;
    std::vector<std::string> paths;
    std::string expand(const std::string& file);
    std::string errors(std::string message) const;
    std::uint64_t budget(int width, int height) const;
};
struct Program {
    std::string key;
    gpu::PipelineInfo info;
    ShaderFiles source;
    gpu::PipelinePtr pipeline;
};
struct Build {
    Spec pack;
    std::vector<Program> programs;
    std::string table;
    std::vector<std::pair<size_t,size_t>> properties;
    std::vector<std::uint32_t> noise;
    std::map<std::string,gpu::BufferPtr> staged;
    void finish(gpu::Device& device);
    Expressions expressions;
    void readStates(const fs::path& data);
    gpu::PipelinePtr get(const std::string& key) const;
    std::string compile(const ShaderCompiler&, gpu::Device* device = nullptr);
};
void require(bool ok, const std::string& text);
bool identifier(std::string_view s);
void safePath(std::string_view s);
Image png(const Files& files, const std::string& path, int limit);
Files readFiles(const fs::path& path);
Files builtin();
// dimension: 서버가 부르는 이름. kind: 이름이 무엇이든 어떤 곳인가 (packDimension)
Spec parse(Files files, const Values& values = {}, std::string_view dimension = "minecraft:overworld", std::string_view kind = {});
bool reads(const Spec&, std::string_view);
Build prepare(Spec spec, bool pulled = MC >= 260400);
void basicPrograms(Build&, bool pulled);
std::unique_ptr<SceneLook> basic(RenderContext&, const Build&);
std::unique_ptr<SceneLook> create(RenderContext&, Build, const Game*);
std::string_view packDimension(const Game&);
Spec load(const fs::path& path, const Values& values, std::string_view dimension, std::string_view kind = {});
struct Settings {
    fs::path folder;
    std::string selected = "*";
    std::map<std::string, Values> values;
    std::map<std::string, std::string> failures;
    unsigned revision = 0;
    std::string recovered;  // 지난번에 쓰다가 게임이 꺼진 팩
    std::ofstream mark;     // 켠 뒤 1분 동안 쥐고 있는 표시 (trying)
    void init(const fs::path& home);
    bool compiling = false;
    void save(bool apply=true);
    void trying(bool on);
    void reload();
};
inline Settings settings;
}  // namespace mc::addons::shaders
