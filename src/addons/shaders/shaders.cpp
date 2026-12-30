#include "pack.h"
#include "../../log.h"
#include "../addon_api.h"
#include "../../game.h"
#include "../../options.h"
#include "../../scene_look.h"
#include "cache.h"
#include "../../pipeline_cache.h"
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mutex>

namespace mc::addons::shaders {
// 서버가 월드 이름을 다르게 지어도 하늘과 차원 종류로 어떤 곳인지 안다
std::string_view packDimension(const Game& game) {
    auto& d=game.world.dimension();
    auto& type=game.registries.name("minecraft:dimension_type",d.type);
    if (game.skybox=="end" || type=="minecraft:the_end") return "minecraft:the_end";
    if (d.netherShade || type=="minecraft:the_nether") return "minecraft:the_nether";
    if (game.skybox=="overworld" || type=="minecraft:overworld") return "minecraft:overworld";
    return d.name;
}
void open(ScreenHost&, const fs::path&, std::function<void()>, const OptionHooks*);
namespace {

struct Result {
    Build build;
    std::string error;
    std::atomic<bool> ready{false},stop{false};
    unsigned revision=0;
    std::string dimension;
};
class Loader final : public SceneSource {
    RenderContext& gfx;
    std::unique_ptr<SceneLook> active;
    std::shared_ptr<Result> work;
    unsigned requested = ~0u;
    std::string dimension,activeDimension;
    int epoch = -1, tags = -1;
    std::optional<std::chrono::steady_clock::time_point> trial;
    std::chrono::steady_clock::time_point began;
    void start(const std::string& dim,std::string kind,const fs::path& data) {
        auto path = settings.selected == "*" ? fs::path{} : settings.folder / fs::u8path(settings.selected);
        auto values = settings.values.count(settings.selected)?settings.values.at(settings.selected):Values{};
        dimension = dim, requested = settings.revision;
        settings.trying(true), trial = began = std::chrono::steady_clock::now();
        work=std::make_shared<Result>();
        work->revision=requested,work->dimension=dim;
        auto directory=settings.folder.parent_path()/"shaders.cache";
        gpu::buildAsync(gfx.device,work,[path,values,dim,kind,data,directory,out=work,device=&gfx.device] {
            auto& r=*out;
            auto priority=GetThreadPriority(GetCurrentThread());
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
            try {
                static std::mutex slot;
                std::lock_guard guard(slot);
                if (r.stop.load()) throw std::runtime_error("Compile cancelled");
                ShaderCompiler compiler("dev/natives/shaderc.dll");
                Cache cache(directory,device,&r.stop);
                cache.check();
                r.build = prepare(load(path,values,dim,kind));
                cache.check();
                r.build.readStates(data);
                r.error = r.build.compile(compiler,device);
                cache.check();
                if (r.error.empty()) r.build.finish(*device);
                logInfo("Shader cache %u hits, %u compiled, driver %s, %d workers",cache.hits,cache.misses,cache.restored?"hit":"cold",workers());
            } catch (const std::exception& e) { r.error = e.what(); }
            SetThreadPriority(GetCurrentThread(),priority);
            r.ready.store(true);
        });
        settings.compiling=true;
    }
public:
    explicit Loader(RenderContext& ctx) : gfx(ctx) {}
    ~Loader() override {
        if (work) work->stop.store(true);
        settings.compiling=false;
        if (trial && !std::uncaught_exceptions()) settings.trying(false);
    }
    SceneLook* update(int w, int h, const Game& game, const Options& opts, const fs::path& data, std::string& notice) override {
        const auto& dim = game.world.dimension().name;
        const auto& key = settings.selected;
        const bool on = opts.extra("shaders") && !key.empty();
        try {
            if (trial && !work && std::chrono::steady_clock::now() - *trial > std::chrono::minutes(1)) settings.trying(false), trial.reset();
            if (settings.recovered == "*") notice = phrase("The game closed with the shaders on, so they are off now. You can turn them on again in the options.", "쉐이더를 켠 채 게임이 꺼져서 쉐이더를 껐습니다. 설정에서 다시 켤 수 있습니다."), settings.recovered.clear();
            if (settings.selected.empty() && !opts.extra("shaders")) settings.selected = "*", settings.save(false);  // 끈 것을 다시 켜면 기본부터
            if (!settings.recovered.empty()) notice = phrase("The game closed while using this shader pack, so Basic is on instead: ", "이 쉐이더팩을 쓰다가 게임이 꺼져서 기본으로 바꿨습니다: ") + std::exchange(settings.recovered, {});
            if (!w || !h) return nullptr;
            if (active && activeDimension!=dim) active.reset();
            if (!on) active.reset(), requested = ~0u;
            if (work && (!on || work->revision!=settings.revision || work->dimension!=dim)) work->stop.store(true),requested=~0u;
            if (work && work->ready.load()) {
                auto result=std::move(work);
                auto& r=*result;
                auto made=std::move(r.build);  // 결과는 다음 컴파일까지 남는다. 쓰지 않을 것도 여기서 놓는다
                settings.compiling=false;
                if (on && !r.stop.load() && r.revision == settings.revision && r.dimension == dim && requested == r.revision) {
                    require(r.error.empty(),r.error);
                    active = create(gfx,std::move(made),&game);
                    activeDimension=dim;
                    settings.trying(true),trial=std::chrono::steady_clock::now();  // 컴파일이 오래 걸렸어도 그리기 시작한 때부터 1분
                    logInfo("shaders/%s: ready in %.1f s",key.c_str(),std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count());
                    settings.failures.erase(key);
                    epoch = game.epoch, tags = game.registries.tagRevision;
                }
            }
            if (!on) return nullptr;
            if (active && (active->states || active->programs) && (epoch != game.epoch || tags != game.registries.tagRevision) && !work)
                requested = ~0u, epoch = game.epoch, tags = game.registries.tagRevision;
            if (!work && (requested != settings.revision || dimension != dim)) start(dim,std::string(packDimension(game)),data);
            if (active) active->resize(w,h);
            return active.get();
        } catch (const std::exception& e) {
            active.reset();
            requested = settings.revision, dimension = dim;
            settings.compiling=false;
            settings.trying(false),trial.reset();
            logWarn("shaders/%s: %s",key.c_str(),e.what());
            auto why = std::string(e.what());
            settings.failures[key] = why.substr(0,why.find_first_of("\r\n"));
            notice = phrase("Could not load the shader pack. See the log.", "쉐이더팩을 불러오지 못했습니다. 로그를 확인하세요.");
            return nullptr;
        }
    }
};

std::string caption() {
    return settings.selected.empty() ? phrase("Off","꺼짐") : settings.selected == "*" ? phrase("Basic","기본") : settings.selected;
}
const Addon addon{"shaders", {"Shaders","쉐이더"}, {"Load shader packs or use the built-in sun and moon shadows.", "쉐이더팩을 불러오거나 기본 해와 달 그림자를 씁니다."},
    {{"key.equilient.shaders","key.category.equilient",0},{"key.equilient.reloadShaders","key.category.equilient",0},
     {"key.equilient.openShaderPacks","key.category.equilient",0}},
    {{"key.equilient.shaders","Shaders On/Off","쉐이더 켜기/끄기"}, {"key.equilient.reloadShaders","Reload shader pack","쉐이더팩 다시 읽기"},
     {"key.equilient.openShaderPacks","Open Shader Packs","쉐이더팩 화면 열기"},
     {"options.equilient.openShaderPacks","Shader pack screen key","쉐이더팩 화면 여는 키"},
     {"options.equilient.shading","Shaders","쉐이더"}, {"options.equilient.shaders","Shaders","쉐이더"},
     {"options.equilient.shaderPack","Shader pack","쉐이더팩"}, {"options.equilient.shadersKey","Turn on/off key","켜고 끄는 키"},
     {"options.equilient.reloadShaders","Reload key","다시 읽는 키"}},
    nullptr,nullptr,
    {{Setting::Header,"shading"}, {Setting::Toggle,"shaders",1,0,1,1,{"",""},"key.equilient.shaders"},
     {Setting::ButtonRow,"shaderPack",0,0,0,1,{"",""},nullptr,nullptr,open,nullptr,caption},
     {Setting::KeyRow,"shadersKey",0,0,0,0,{"",""},"key.equilient.shaders"},
     {Setting::KeyRow,"reloadShaders",0,0,0,0,{"",""},"key.equilient.reloadShaders",nullptr,nullptr,nullptr,nullptr,[]{settings.reload();}},
     {Setting::KeyRow,"openShaderPacks",0,0,0,0,{"",""},"key.equilient.openShaderPacks",nullptr,open}},
    nullptr,{},[](RenderContext& ctx) -> std::unique_ptr<SceneSource> { return std::make_unique<Loader>(ctx); },
    [](const fs::path& home) { settings.init(home); }};
const Listed listed(addon);
}
}  // namespace mc::addons::shaders
