// 팩을 읽는 단계마다 걸린 시간. 화면은 그리지 않는다. 읽다가 멈추거나 느린 서버 팩이 있을 때 어디서 그런지 본다
//   verify_load [--driver | --effects] <팩.zip>...      팩은 서버가 보낸 차례대로. --driver: 파이프라인을, --effects: 화면 효과의 셰이더를 하나씩 만들어 느린 것부터 적는다 (그래픽 메모리는 거의 쓰지 않는다)
#include "../block_models.h"
#include "../font.h"
#include "../item_models.h"
#include "../json.h"
#include "../render_context.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <set>
using namespace mc;

namespace {
double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
template <class F> auto timed(const char* what, F work) {
    const double t = now();
    auto out = work();
    std::printf("%8.2f초  %s\n", now() - t, what), std::fflush(stdout);
    return out;
}
}  // namespace

int main(int argc, char** argv) try {
    bool driver = false, effects = false;
    std::vector<std::shared_ptr<Pack>> packs{Pack::open("dev/ref/vanilla")};
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "--driver") driver = true;
        else if (std::string(argv[i]) == "--effects") effects = true;
        else packs.push_back(timed("zip 의 목록", [&] { return Pack::open(std::filesystem::u8path(argv[i])); }));
    }
    const Resources resources(packs);
    const ShaderCompiler compiler("dev/natives/shaderc.dll");
    const ShaderFiles files = timed("셰이더 글", [&] { return ShaderFiles::load(resources); });
    struct Row { double time; std::string name; };
    const auto slowest = [](std::vector<Row> rows, const char* what) {
        double sum = 0;
        for (const Row& r : rows) sum += r.time;
        std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.time > b.time; });
        std::printf("%8.2f초  %s %zu개를 하나씩 만든 합\n", sum, what, rows.size());
        for (std::size_t i = 0; i < std::min<std::size_t>(rows.size(), 12); i++) std::printf("            %6.2f초  %s\n", rows[i].time, rows[i].name.c_str());
        std::fflush(stdout);
    };
    if (effects) {  // PostEffects::load 가 만드는 것과 같은 파이프라인. 셰이더와 입력의 이름이 같으면 한 번만
        gpu::Device device(false);
        std::vector<Row> rows;
        std::set<std::string> seen;
        for (const std::string& file : resources.list("post_effect", ".json")) {
            const Json json = Json::parse(*resources.read(file));
            for (const Json& pass : json.at("passes").items()) {
                gpu::PipelineInfo info = gpu::PipelineInfo::get("minecraft:post_template");
                info.vertexShader = fullId(pass.at("vertex_shader").string()), info.fragmentShader = fullId(pass.at("fragment_shader").string());
                info.name = file + " " + info.fragmentShader;
                std::string key = info.vertexShader + info.fragmentShader;
                if (const Json* inputs = pass.find("inputs")) for (const Json& i : inputs->items()) info.uniforms.push_back({i.at("sampler_name").string() + "Sampler", VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_FORMAT_UNDEFINED});
                info.uniforms.push_back({"SamplerInfo", VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_FORMAT_UNDEFINED});
                if (const Json* uniforms = pass.find("uniforms")) for (const auto& [name, values] : uniforms->fields()) info.uniforms.push_back({name, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_FORMAT_UNDEFINED});
                for (const auto& u : info.uniforms) key += "|" + u.name;
                if (!seen.insert(key).second) continue;
                const double t = now();
                const auto made = device.createPipeline(info, files, compiler);
                rows.push_back({now() - t, info.name + (made->error.empty() ? "" : " 실패: " + made->error.substr(0, 90))});
                std::printf("            %6.2f초  %s\n", rows.back().time, rows.back().name.c_str()), std::fflush(stdout);
            }
        }
        return slowest(std::move(rows), "화면 효과의 셰이더"), 0;
    }
    if (driver) {
        gpu::Device device(false);
        std::vector<Row> rows;
        for (const auto& info : gpu::PipelineInfo::all()) if (info.kind != "post") {
            const double t = now();
            const auto made = device.createPipeline(info, files, compiler);
            rows.push_back({now() - t, info.name + " (" + info.fragmentShader + ")" + (made->error.empty() ? "" : " 실패: " + made->error.substr(0, 90))});
            if (rows.back().time > 3) std::printf("            %6.2f초  %s\n", rows.back().time, rows.back().name.c_str()), std::fflush(stdout);
        }
        return slowest(std::move(rows), "파이프라인"), 0;
    }
    std::vector<Row> rows;
    for (const auto& info : gpu::PipelineInfo::all()) if (info.kind != "post") for (const Stage stage : {Stage::Vertex, Stage::Fragment}) {
        const std::string& id = stage == Stage::Vertex ? info.vertexShader : info.fragmentShader;
        const auto source = files.sources[int(stage)].find(id);
        if (source == files.sources[int(stage)].end()) continue;
        const double t = now();
        const SpvResult made = compiler.compile(id, source->second, stage, info.defines, files.includes);
        rows.push_back({now() - t, info.name + " " + id + (made.ok ? " " + std::to_string(made.spv.size() / 1024) + " KB" : " 실패")});
    }
    slowest(std::move(rows), "셰이더(SPIR-V 까지)");
    const Atlas blocks = timed("블록 아틀라스", [&] { return Atlas(resources, "minecraft:blocks", 4); });
    const Atlas items = timed("아이템 아틀라스", [&] { return Atlas(resources, "minecraft:items", 0); });
    std::printf("             블록 %dx%d, 아이템 %dx%d\n", blocks.width, blocks.height, items.width, items.height);
    const auto models = timed("모델", [&] { return std::make_unique<Models>(resources, blocks, items); });
    timed("블록 모델", [&] { return std::make_unique<BlockModels>(resources, *models, "data/block_states.tsv"); });
    const Registries registries("data/registries.tsv", nullptr);
    timed("아이템 모델", [&] { return std::make_unique<ItemModels>(resources, *models, registries); });
    timed("언어", [&] { return Language::load(resources, "ko_kr"); });
    timed("글꼴", [&] { return std::make_unique<FontManager>(resources, "dev/natives/freetype.dll"); });
    return 0;
} catch (const std::exception& e) { return std::printf("멈춤: %s\n", e.what()), 1; }
