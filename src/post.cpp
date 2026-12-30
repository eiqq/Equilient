#include "post.h"

#include "image.h"
#include "json.h"
#include "log.h"
#include "pipeline_cache.h"

#include <set>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace mc {
namespace {

constexpr const char* kMain = "minecraft:main";

Std140 uniformBlock(const Json& values) {
    Std140 block;
    for (const Json& u : values.items()) {
        const std::string type = u.at("type").string();
        const Json& v = u.at("value");
        auto f = [&](std::size_t i) { return v.items().at(i).f32(); };
        if (type == "int") block.i(v.integer());
        else if (type == "float") block.f(v.f32());
        else if (type == "ivec3") block.ivec3(v.items().at(0).integer(), v.items().at(1).integer(), v.items().at(2).integer());
        else if (type == "vec2") block.vec2(f(0), f(1));
        else if (type == "vec3") block.vec3({f(0), f(1), f(2)});
        else if (type == "vec4") block.vec4({f(0), f(1), f(2), f(3)});
        else if (type == "matrix4x4") {
            Mat4 m;  // 적힌 순서는 행 우선 (ExtraCodecs.MATRIX4F)
            for (std::size_t i = 0; i < 16; i++) m.m[i % 4 * 4 + i / 4] = f(i);
            block.mat4(m);
        } else {
            throw JsonError("모르는 유니폼 종류: " + type);
        }
    }
    return block;
}

Float4 colorOf(const Json& j) {
    std::uint32_t c = 0;
    if (j.is(Json::Type::Number)) c = std::uint32_t(std::int64_t(j.number()));
    else if (j.is(Json::Type::String)) c = std::uint32_t(std::stoul(j.string().substr(1), nullptr, 16)) | (j.string().size() <= 7 ? 0xFF000000u : 0);
    else return {j.items().at(0).f32(), j.items().at(1).f32(), j.items().at(2).f32(), j.items().at(3).f32()};
    return {float(c >> 16 & 255) / 255.0f, float(c >> 8 & 255) / 255.0f, float(c & 255) / 255.0f, float(c >> 24) / 255.0f};
}

}  // namespace

PostEffects::PostEffects(RenderContext& context, const Resources& all) : gfx(context), resources(all) {
    constexpr std::string_view kDir = "post_effect/", kJson = ".json";
    for (const std::string& file : resources.list("post_effect", kJson)) {
        const auto [ns, path] = splitId(file);
        const std::string id = ns + ":" + path.substr(kDir.size(), path.size() - kDir.size() - kJson.size());
        try {
            chains.emplace(id, load(id, *resources.read(file)));
        } catch (const std::exception& e) {
            problems.push_back(id + ": " + e.what());
        }
    }
    if (stages.empty()) return;
    for (const auto& [key, stage] : stages) warm->stages.push_back(stage);
    warm->files = gfx.shaders;
    gpu::buildAsync(gfx.device, warm, [warm = warm, &device = gfx.device, &compiler = gfx.shaderCompiler()] {
        const int before = GetThreadPriority(GetCurrentThread());  // 빌려 쓰는 스레드라 되돌려 놓는다
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (const auto& stage : warm->stages)
            if (!warm->stop) try { build(*stage, device, warm->files, compiler); } catch (const std::exception&) {}  // 쓸 때 다시 해 보고 알린다
        SetThreadPriority(GetCurrentThread(), before);
    });
}

const gpu::PipelinePtr& PostEffects::build(Stage& s, gpu::Device& device, const ShaderFiles& files, const ShaderCompiler& compiler) {
    std::call_once(s.once, [&] { s.made = device.createPipeline(s.info, files, compiler); });
    return s.made;
}

const gpu::TexturePtr& PostEffects::picture(const std::string& file) {
    gpu::TexturePtr& t = pictures[file];
    if (t) return t;
    const auto png = resources.read(file);
    const auto image = png ? Image::decode(png->data(), png->size()) : std::nullopt;
    if (!image) throw std::runtime_error("그림이 없음: " + file);
    t = gfx.device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, image->width, image->height, 0);
    gfx.device.upload(*t, image->rgba.data(), image->width, image->height);
    return t;
}

bool PostEffects::ready(const std::string& id, Chain& chain) {
    if (chain.ready || chain.broken) return chain.ready;
    try {
        for (Pass& pass : chain.passes) {
            if (const auto& made = build(*pass.stage, gfx.device, gfx.shaders, gfx.shaderCompiler()); !made->error.empty()) throw std::runtime_error(made->error);
            for (Input& in : pass.inputs) if (!in.image.empty()) in.texture = picture(in.image);
        }
        chain.ready = true;
    } catch (const std::exception& e) {
        chain.broken = true;
        logWarn("Failed to load post chain: %s: %s", id.c_str(), e.what());
    }
    return chain.ready;
}


PostEffects::Chain PostEffects::load(const std::string& id, const std::string& text) {
    const Json json = Json::parse(text);
    Chain chain;
    if (const Json* targets = json.find("targets"))
        for (const auto& [name, t] : targets->fields())
            chain.targets[fullId(name)] = {t.integer("width", 0), t.integer("height", 0), t.boolean("persistent", false), t.find("clear_color") ? colorOf(t.at("clear_color")) : Float4{}};
    const Json* passes = json.find("passes");
    if (!passes) return chain;
    for (const Json& p : passes->items()) {
        Pass pass;
        gpu::PipelineInfo info = gpu::PipelineInfo::get("minecraft:post_template");
        info.name = id + "/" + std::to_string(chain.passes.size());
        info.vertexShader = fullId(p.at("vertex_shader").string());
        info.fragmentShader = fullId(p.at("fragment_shader").string());
        pass.output = fullId(p.at("output").string());
        if (const Json* inputs = p.find("inputs"))
            for (const Json& i : inputs->items()) {
                Input in;
                in.sampler = i.at("sampler_name").string() + "Sampler";
                in.linear = i.boolean("bilinear", false);
                if (const Json* location = i.find("location")) {
                    const auto [ns, path] = splitId(location->string());
                    in.image = ns + ":textures/effect/" + path + ".png";
                } else {
                    in.target = fullId(i.at("target").string());
                    in.depth = i.boolean("use_depth_buffer", false);
                }
                info.uniforms.push_back({in.sampler, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_FORMAT_UNDEFINED});
                pass.inputs.push_back(std::move(in));
            }
        info.uniforms.push_back({"SamplerInfo", VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_FORMAT_UNDEFINED});
        if (const Json* uniforms = p.find("uniforms"))
            for (const auto& [name, values] : uniforms->fields()) {
                info.uniforms.push_back({name, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_FORMAT_UNDEFINED});
                pass.uniforms.emplace_back(name, uniformBlock(values));
            }
        const std::vector<std::uint8_t> ones = Std140().vec4({1, 1, 1, 1}).data;
#if MC >= 260400
        const bool plain = info.vertexShader == "minecraft:core/screentriangle" && info.fragmentShader == "minecraft:post/blit" && gfx.untouched({"core/screentriangle.vsh", "include/fullscreen_triangle.glsl", "post/blit.fsh"});
#else
        const bool plain = info.vertexShader == "minecraft:core/screenquad" && info.fragmentShader == "minecraft:post/blit" && gfx.untouched({"core/screenquad.vsh", "post/blit.fsh"});
#endif
        pass.copies = plain && pass.output == kMain && pass.inputs.size() == 1 &&
                      pass.inputs[0].image.empty() && !pass.inputs[0].depth && !pass.inputs[0].linear && pass.inputs[0].target != kMain && pass.uniforms.size() == 1 && pass.uniforms[0].second.data == ones;
        std::string key = info.vertexShader + '\n' + info.fragmentShader;
        for (const auto& u : info.uniforms) key += '\n' + u.name + '\n' + std::to_string(u.type);
        if (auto& stage = stages[key]; stage) pass.stage = stage;
        else pass.stage = stage = std::make_shared<Stage>(), stage->info = std::move(info);
        chain.passes.push_back(std::move(pass));
    }
    for (std::size_t i = 0; i < chain.passes.size(); i++) {  // 베낀 뒤에 그 그림을 또 쓰는 것이 있으면 맞바꿀 수 없다
        Pass& copy = chain.passes[i];
        for (std::size_t k = i + 1; copy.copies && k < chain.passes.size(); k++) {
            const Pass& later = chain.passes[k];
            copy.copies = later.output != copy.inputs[0].target && std::none_of(later.inputs.begin(), later.inputs.end(), [&](const Input& in) { return in.image.empty() && in.target == copy.inputs[0].target; });
        }
    }
    return chain;
}

bool PostEffects::mainOnly(const std::string& id) const {
    const auto it = chains.find(fullId(id));
    if (it == chains.end()) return false;
    const auto valid = [&](const auto& name) { return name == kMain || it->second.targets.count(name); };
    for (const Pass& pass : it->second.passes) {
        if (!valid(pass.output)) return false;
        for (const auto& input : pass.inputs) if (input.image.empty() && !valid(input.target)) return false;
    }
    return true;
}

void PostEffects::forget(const std::string& id) {
    if (const auto c = chains.find(fullId(id)); c != chains.end())
        for (auto it = c->second.images.begin(); it != c->second.images.end();)
            it = c->second.targets[it->first].persistent ? c->second.images.erase(it) : std::next(it);
}

bool PostEffects::apply(const std::string& id, const gpu::TexturePtr& color, const gpu::TexturePtr& depth,
                        const std::map<std::string, std::pair<gpu::TexturePtr, gpu::TexturePtr>>& external) {
    const auto found = chains.find(fullId(id));
    if (found == chains.end() || !ready(found->first, found->second)) return false;
    Chain& chain = found->second;
    gpu::Device& device = gfx.device;

    std::map<std::string, Images> images{{kMain, {color, depth}}};
    for (const auto& [name, e] : external) images[name] = {e.first, e.second};
    for (const auto& [name, t] : chain.targets) {
        const int w = t.width ? t.width : color->width, h = t.height ? t.height : color->height;
        Images& kept = chain.images[name];
        const bool fresh = !kept.color || kept.color->width != w || kept.color->height != h;
        if (fresh) {
            kept.color = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, w, h, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
            kept.depth = device.createTexture(VK_FORMAT_D32_SFLOAT, w, h, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        }
        if (fresh || !t.persistent) device.clear(*kept.color, t.clear[0], t.clear[1], t.clear[2], t.clear[3]);
        if (fresh) device.clearDepth(*kept.depth, 0);  // 후처리의 파이프라인은 깊이를 쓰지 않으므로 한 번이면 된다
        images[name] = kept;
    }

    const gpu::Slice before = gfx.projection;
    gfx.projection = gfx.uniform(Std140().mat4(Mat4::ortho(float(color->width), float(color->height), 0.1f, 1000.0f, false)));
    for (const Pass& p : chain.passes) {
        // 화면으로 그대로 베끼는 단계는 화면 전체를 한 번 더 그리는 대신 그림을 맞바꾼다. 그림의 바이트는 같다
        if (p.copies)
            if (const auto kept = chain.images.find(p.inputs[0].target); kept != chain.images.end() && !chain.targets[p.inputs[0].target].persistent) {
                gpu::Texture &from = *kept->second.color, &to = *color;
                if (from.width == to.width && from.height == to.height && from.format == to.format && from.mips == to.mips && from.layers == to.layers) {
                    std::swap(from, to), std::swap(from.sampler, to.sampler);
                    continue;
                }
            }
        const Images& out = images.at(p.output);
        std::vector<const gpu::Texture*> textures;
        Std140 info;
        info.vec2(float(out.color->width), float(out.color->height));
        for (const Input& i : p.inputs) {
            const gpu::Texture* t = i.texture ? i.texture.get() : i.depth ? images.at(i.target).depth.get() : images.at(i.target).color.get();
            textures.push_back(t);
            info.vec2(float(t->width), float(t->height));
        }
        const gpu::Slice samplerInfo = gfx.uniform(info);
        std::vector<std::pair<std::string, gpu::Slice>> uniforms;
        for (const auto& [name, block] : p.uniforms) uniforms.emplace_back(name, gfx.uniform(block));

        gpu::RenderPass pass(device, {{out.color.get()}}, {out.depth.get()});
        pass.setPipeline(p.stage->made);
        gfx.bindDefaults(pass);
        pass.setUniform("SamplerInfo", samplerInfo);
        for (const auto& [name, slice] : uniforms) pass.setUniform(name, slice);
        for (std::size_t i = 0; i < textures.size(); i++) pass.setTexture(p.inputs[i].sampler, *textures[i], {p.inputs[i].linear, p.inputs[i].linear, false, false, 1, 0});
        pass.draw(3);
    }
    gfx.projection = before;
    return true;
}

}  // namespace mc
