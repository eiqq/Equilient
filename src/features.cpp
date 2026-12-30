#include "features.h"
#include "scene_look.h"

#include "mesh_bank.h"

#include <algorithm>
#include <cstring>
#include <numeric>
#include <smmintrin.h>
#include <type_traits>
#include <unordered_map>

namespace mc {

const PipelineName::Known* PipelineName::intern(std::string_view s) {
    static std::unordered_map<std::string_view, std::unique_ptr<const Known>> all;  // 열쇠는 값의 글자를 가리킨다
    if (const auto it = all.find(s); it != all.end()) return it->second.get();
    auto made = std::make_unique<const Known>(Known{std::string(s)});
    const Known* p = made.get();
    return all.emplace(p->text, std::move(made)), p;
}

PipelineName::Shape PipelineName::look() const {
    const auto& info = gpu::PipelineInfo::get("minecraft:pipeline/" + name->text);
    name->write = info.depthWrite;
    name->blend = !info.targets.empty() && info.targets.front().blend.blendEnable;
    const std::string& topology = info.topologyName;
    for (const char* n : {"armor_cutout_no_cull", "armor_cutout_no_cull_glint", "armor_decal_cutout_no_cull", "armor_translucent", "entity_cutout_z_offset", "entity_shadow", "lines", "lines_translucent", "lines_translucent_no_depth_write",
                          "lines_depth_bias", "secondary_block_outline", "debug_filled_box"})
        if (name->text == n) name->pull = 1;
    if (name->text == "entity_solid_z_offset_forward") name->pull = -1;
    return name->shape = topology == "QUADS" ? Shape::Quads : topology == "LINES" ? Shape::Lines : topology == "TRIANGLES" ? Shape::Triangles : Shape::Strip;
}

Features::Submit::Part& Features::Submit::next(const RenderType& type) {
    if (used == parts.size()) parts.emplace_back();
    Part& p = parts[used++];
    p.type = type;
    p.data.clear();
    p.meshes.clear();
    return p;
}

std::vector<std::uint8_t>& Features::Submit::vertices(const RenderType& type) {
    if (used && parts[used - 1].meshes.empty() && parts[used - 1].type == type) return parts[used - 1].data;
    return next(type).data;
}

std::vector<MeshInstance>& Features::Submit::meshes(const RenderType& type) {
    Part& p = used && !parts[used - 1].meshes.empty() && parts[used - 1].type == type ? parts[used - 1] : next(type);
    return p.meshes;
}

Features::Submit& Features::submit(Phase phase, Kind kind, float distanceSq, int order) {
    if (taken == pool.size()) pool.push_back(std::make_unique<Submit>());
    Submit& s = *pool[taken++];
    s.used = 0;
    s.kind = kind, s.front = foreground, s.material = material;
    s.distanceSq = distanceSq;
    s.phase = phase, s.order = order;
    submits[phase == SeeThrough ? 0 : order][phase].push_back(&s);  // 맨 위에 그리는 것은 번호와 상관없이 한 줄로 세운다
    return s;
}

std::vector<Features::Submit> Features::since(std::size_t before) const {
    std::vector<Submit> out(taken - before);
    for (std::size_t i = before; i < taken; i++) {
        const Submit& from = *pool[i];
        Submit& to = out[i - before];
        to.material = from.material, to.kind = from.kind, to.distanceSq = from.distanceSq, to.phase = from.phase, to.order = from.order, to.used = from.used;
        to.parts.assign(from.parts.begin(), from.parts.begin() + std::ptrdiff_t(from.used));
    }
    return out;
}

void Features::clear() {
    for (auto& [order, lists] : submits)
        for (List& l : lists) l.clear();
    taken = 0, material = 0;
    for (auto& d : draws) d.clear();
}

bool RenderType::operator==(const RenderType& o) const {
    return pulled == o.pulled && texture == o.texture && glint == o.glint && mask == o.mask && second == o.second && pipeline == o.pipeline && sampler.has_value() == o.sampler.has_value() && (!sampler || (!(*sampler < *o.sampler) && !(*o.sampler < *sampler))) && std::memcmp(textureMatrix.m, o.textureMatrix.m, sizeof textureMatrix.m) == 0;
}

void farthestFirst(const std::vector<float>& distances, std::vector<std::uint32_t>& sequence) {
    const std::size_t n = distances.size();
    sequence.resize(n);
    if (n < 48) {
        std::iota(sequence.begin(), sequence.end(), 0u);
        return std::stable_sort(sequence.begin(), sequence.end(), [&](std::uint32_t l, std::uint32_t r) { return distances[l] > distances[r]; });
    }
    // 0 이상인 실수는 비트의 크기 순서가 곧 값의 순서다. 뒤집은 비트를 한 바이트씩 네 번 늘어놓는다
    static_assert(sizeof(float) == 4);
    thread_local std::vector<std::uint64_t> from, to;
    from.resize(n), to.resize(n);
    std::uint32_t starts[4][256]{};
    for (std::size_t i = 0; i < n; i++) {
        const float d = distances[i] + 0.0f;  // -0 은 0 으로
        std::uint32_t bits;
        std::memcpy(&bits, &d, 4), bits = ~bits;
        from[i] = std::uint64_t(bits) << 32 | i;
        for (int k = 0; k < 4; k++) starts[k][bits >> k * 8 & 255]++;
    }
    for (int k = 0; k < 4; k++) {
        const int shift = 32 + k * 8;
        if (starts[k][from[0] >> shift & 255] == n) continue;  // 모두 같은 바이트다
        std::uint32_t at = 0;
        for (std::uint32_t& s : starts[k]) at += std::exchange(s, at);
        for (const std::uint64_t v : from) to[starts[k][v >> shift & 255]++] = v;
        from.swap(to);
    }
    for (std::size_t i = 0; i < n; i++) sequence[i] = std::uint32_t(from[i]);
}

// 먼 면부터 (MeshData.sortQuads, VertexSorting.DISTANCE_TO_ORIGIN). 바닐라처럼 정점은 그대로 두고 인덱스만 늘어놓는다
void Features::sort(Draw& d) {
    keys.clear();
    auto add = [&](const Float3& a, const Float3& b) {  // 중심은 마주 보는 두 꼭짓점의 가운데
        const float x = (a[0] + b[0]) / 2, y = (a[1] + b[1]) / 2, z = (a[2] + b[2]) / 2;
        keys.push_back(x * x + y * y + z * z);
    };
    const std::size_t stride = std::size_t(d.type.vertexSize);
    for (const Submit::Part* p : d.parts) {
        for (std::size_t i = 0; i < p->data.size(); i += stride * 4) {
            Float3 a, b;
            std::memcpy(a.data(), &p->data[i], 12), std::memcpy(b.data(), &p->data[i + stride * 2], 12);
            add(a, b);
        }
        for (const MeshInstance& m : p->meshes)
            for (const QuadMesh::Face& f : m.mesh->faces) add(m.pose.point({f.x[0], f.y[0], f.z[0]}), m.pose.point({f.x[2], f.y[2], f.z[2]}));
    }
    farthestFirst(keys, sequence);
    auto* to = reinterpret_cast<std::uint32_t*>(device.reserve(sequence.size() * 24, 16, d.indices));
    for (const std::uint32_t q : sequence)
        for (const std::uint32_t k : {0u, 1u, 2u, 2u, 3u, 0u}) *to++ = q * 4 + k;
    device.flush(d.indices);
}

void Features::arrange(List& list, bool ordered, std::vector<Draw>& out) {
    if (list.empty()) return;
    if (ordered) std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a->distanceSq > b->distanceSq; });
    else if (!std::is_sorted(list.begin(), list.end(), [](const auto& a, const auto& b) { return a->kind < b->kind; })) {  // 종류가 적어 칸에 나눠 담았다가 잇는다
        for (Submit* s : list) kinds[s->kind].push_back(s);
        list.clear();
        for (List& k : kinds) list.insert(list.end(), k.begin(), k.end()), k.clear();
    }
    int kind = -1;
    std::size_t groupStart = out.size(), recent = out.size();
    for (const Submit* s : list) {
        const Kind group = s->front ? Foreground : s->kind;
        if (group != kind) kind = group, groupStart = recent = out.size();
        for (std::size_t i = 0; i < s->used; i++) {
            const Submit::Part& part = s->parts[i];
            std::size_t size = part.data.size();
            for (const MeshInstance& m : part.meshes) size += m.mesh->bytes(part.type.vertexSize);
            if (!size) continue;
            const Shape shape = part.type.pipeline.shape();
            // 순서가 상관없으면 같은 종류끼리 한데 모으고, 상관있으면 바로 앞과 같을 때만 잇는다. 띠는 이어 붙이면 모양이 달라진다
            std::size_t into = out.size();
            if (shape == Shape::Strip) {
            } else if (recent < out.size() && out[recent].material == s->material && out[recent].type == part.type) into = recent;
            else if (!ordered) into = std::size_t(std::find_if(out.begin() + std::ptrdiff_t(groupStart), out.end(), [&](const Draw& d) { return d.material == s->material && d.type == part.type; }) - out.begin());
            if (into == out.size()) out.push_back({part.type, shape, group, part.type.pulled ? 1.0f : part.type.pipeline.pull(), true, {}, 0, {}, {}, 0});
            recent = into;
            Draw& d = out[into];
            d.material = s->material;
            d.parts.push_back(&part);
            d.size += size;
            d.models = d.models && !part.meshes.empty();
        }
    }
}

void Features::prepare(bool mixed, bool separate) {
    auto each = [&](Stage stage, std::initializer_list<Phase> phases) {  // 번호마다 이 단계들을 차례로
        for (auto& [order, lists] : submits)
            for (const Phase p : phases) arrange(lists[p], !mixed && (p == TranslucentModels || p == TranslucentBlocksAndItems) || p == SeeThrough, draws[stage]);
    };
    each(Opaque, {Solid});
    // 깊이를 쓰는 몸체는 두 비침 방식에서 모두 한 번만 먼저 그린다.
    if (separate) for (auto& [order, lists] : submits) {
        auto& list = lists[TranslucentModels];
        receivers.clear();
        list.erase(std::remove_if(list.begin(), list.end(), [&](Submit* s) {
            if (s->front || s->kind != Model || !s->used) return false;
            for (std::size_t i = 0; i < s->used; i++) {
                const auto& pipeline = s->parts[i].type.pipeline;
                if (!pipeline.writesDepth() || (scene && scene->programs && pipeline.blended())) return false;
            }
            receivers.push_back(s);
            return true;
        }), list.end());
        arrange(receivers, true, draws[DepthModels]);
    }
    if (mixed) {
        each(Mixed, {Shadows, TranslucentModels, NameTags, Texts, TranslucentCustom, ShapeOutlines, TranslucentBlocksAndItems, BreakingOverlay, AfterTerrain});
    } else {
        each(Clear, {Shadows, TranslucentModels, NameTags, Texts, TranslucentCustom});
        each(Clear, {ShapeOutlines});
#if MC >= 260400
        each(ClearItems, {TranslucentBlocksAndItems, BreakingOverlay});
#else
        each(ClearItems, {TranslucentBlocksAndItems, BreakingOverlay, WaterMask});
#endif
        each(LateClear, {AfterTerrain});
    }
    if (mixed || MC >= 260400) each(Mask, {WaterMask});  // 26.4 부터는 투명도와 상관없이 따로 그려 둔다 (LevelRenderer.executeWaterMask)
    each(Outlines, {Outline});
    each(OnTop, {SeeThrough});
    if (bank) bank->begin();
    for (auto& stage : draws)
        for (Draw& d : stage) {
            d.vertices = int(d.size) / d.type.vertexSize;
            if (d.shape == Shape::Quads && d.type.sort && (!mixed || &stage == &draws[DepthModels])) sort(d);
            else if (d.shape == Shape::Quads) device.quadIndices(d.vertices / 4);
            else if (d.shape == Shape::Lines) device.lineIndices(d.vertices / 4);
            if (bank && d.models) {  // 모델로만 된 묶음은 GPU 에 맡긴다
                for (const Submit::Part* p : d.parts)
                    for (const MeshInstance& m : p->meshes)
                        if (const int at = bank->add(m, d.type.vertexSize); d.first < 0) d.first = at;
                continue;
            }
            std::uint8_t* to = device.reserve(d.size, 16, d.buffer);
            for (const Submit::Part* p : d.parts) {
                if (!p->data.empty()) std::memcpy(to, p->data.data(), p->data.size()), to += p->data.size();
                for (const MeshInstance& m : p->meshes) m.write(to, true, d.type.vertexSize), to += m.mesh->bytes(d.type.vertexSize);
            }
            _mm_sfence();
            device.flush(d.buffer);
        }
    if (!bank) return;
    bank->run();
    for (auto& stage : draws)
        for (Draw& d : stage)
            if (d.first >= 0) d.buffer = bank->written(d.first, d.size);
}

// 비치는 렌더 타입마다의 개선된 투명도 셰이더 (RenderTypes 의 setOitPipelines). 없으면 그 단계에서 그리지 않는다
static std::string oitName(const std::string& pipeline, const std::string& step) {
    static const std::unordered_map<std::string, const char*> kSets{
        {"entity_translucent", "entity"}, {"entity_translucent_cull", "entity_cull"}, {"entity_translucent_emissive", "entity_emissive"}, {"item_translucent", "item"}, {"item_translucent_glint", "item_glint"},
        {"item_translucent_glint_special", "item_glint_special"}, {"beacon_beam_translucent", "beacon_beam"}, {"entity_shadow", "entity_shadow"}, {"eyes", "eyes"}, {"energy_swirl", "energy_swirl"}, {"breeze_wind", "breeze_wind"},
        {"crumbling", "crumbling"}, {"text", "text"}, {"text_grayscale", "text_grayscale"}, {"text_polygon_offset", "text_polygon_offset"}, {"text_grayscale_polygon_offset", "text_grayscale_polygon_offset"},
        {"lightning", "lightning"}, {"dragon_rays", "dragon_rays"}, {"lines_translucent", "lines_translucent"}, {"lines_translucent_no_depth_write", "lines_translucent"}, {"lines_depth_bias", "lines_translucent"},
        {"debug_filled_box", "debug_filled_box"}, {"debug_points", "debug_points"}, {"debug_quads", "debug_quads"}, {"debug_triangle_fan", "debug_triangle_fan"}, {"translucent_particle", "particle"},
        {"translucent_block", "translucent_block"}, {"translucent_moving_block", "translucent_block"}};
    const auto it = kSets.find(pipeline);
    return it == kSets.end() ? std::string() : "oit_" + std::string(it->second) + "_" + step;
}

void Features::draw(Stage stage, gpu::RenderPass& pass, RenderContext& gfx, const Mat4& view, const char* oit, Subset subset) const {
    bool changed = false, bound = false;
    const Mat4* last = nullptr;
    float pull = 0;
    for (const Draw& d : draws[stage]) {
        if (subset != All) {
            const bool early = d.kind == Particle && gfx.scene && !d.type.pipeline.blended() && gfx.scene->owns("particles", d.type.pipeline.str());
            const bool detail = d.kind == Text || (d.kind == Particle && !early) || d.kind == ShapeOutline || d.kind == Flame || d.kind == Foreground;
            if (detail != (subset == Details)) continue;
        }
        const char* group = "";
        if (gfx.scene && !oit) {
            const auto& key = d.type.pipeline.str();
            const bool clear = (stage == Clear || stage == ClearItems || stage == LateClear || stage == Mixed || d.kind == Particle) && d.type.pipeline.blended();
            if (gfx.scene->handPart != SceneLook::Whole && clear != (gfx.scene->handPart == SceneLook::ClearHand)) continue;
            if (d.kind != Foreground && d.type.texture && d.shape == Shape::Quads) {
                auto select = [&](const char* solid, const char* translucent) {
                    return clear && gfx.scene->owns(translucent, key) ? translucent : solid;
                };
                if (gfx.scene->hand) group = select("hand", "handTranslucent");
                else if (d.kind == Particle) group = select("particles", "particlesTranslucent");
                else if (d.kind == Item) group = select("items", "itemsTranslucent");
                else if (d.material < 0 || d.kind == BlockModel || d.kind == MovingBlock) group = select("blockEntities", "blockEntitiesTranslucent");
                else group = select("entities", "entitiesTranslucent");
                if (d.kind == BlockModel && key == "crumbling" && gfx.scene->owns("solid", key)) group = "solid";
                if (key == "glint" && gfx.scene->owns("glint", key)) group = "glint";
            }
            if (gfx.scene->late) {
                // 발밑 그림자만 건너뛴다. 광택도 원래 물체와 같은 단계에서 그린다.
                if (d.kind == Shadow) continue;
                const bool owned = gfx.scene->owns(group, key);
                if ((owned && key != "crumbling") == gfx.scene->rest) {
                    if (!gfx.scene->rest && gfx.scene->hand) gfx.scene->left = true;
                    continue;
                }
            }
        }
        gpu::PipelinePtr& pipeline = (oit ? oitPipelines[oit] : pipelines)[&d.type.pipeline.str()];
        if (!pipeline) {
            const std::string name = oit ? oitName(d.type.pipeline.str(), oit) : d.type.pipeline.str();
            if (name.empty()) continue;
            pipeline = gfx.pipeline(name);
        }
        const int materialId = d.material < 0 ? -1 - d.material : d.material;
        const bool replaced = gfx.scene && !oit && gfx.scene->bind(pass, group, d.type.pipeline.str(), materialId);
        if (!replaced) {
            if (!pipeline->error.empty()) continue;  // 팩의 셰이더가 틀렸다. 이것만 안 보이게 두고 계속한다
            pass.setPipeline(pipeline);
        }
        if (!std::exchange(bound, true)) gfx.bindDefaults(pass);  // 목록의 첫 것은 위에서 건너뛰었을 수 있다
        if (!last || pull != d.pull || std::memcmp(last->m, d.type.textureMatrix.m, sizeof last->m) != 0) {
            last = &d.type.textureMatrix, pull = d.pull;
            Mat4 seen = view;
            if (pull != 0 && gfx.flat) seen.translate(0, 0, pull / 512);  // ProjectionType.applyLayeringTransform
            else if (pull != 0) seen.scale(1 - pull / 4096, 1 - pull / 4096, 1 - pull / 4096);
            pass.setUniform("DynamicTransforms", gfx.transforms(seen, {1, 1, 1, 1}, *last));
        }
        if (d.type.texture) pass.setTexture("Sampler0", *d.type.texture, d.type.sampler.value_or(d.type.texture->sampler));
        if (d.type.glint) pass.setTexture("GlintSampler", *d.type.glint, {true, true, true, true, 1, 0});
        if (d.type.mask) pass.setTexture("DissolveMaskSampler", *d.type.mask, d.type.mask->sampler);
        if (d.type.second) pass.setTexture("Sampler1", *d.type.second, d.type.second->sampler), changed = true;
        else if (changed && overlay) pass.setTexture("Sampler1", *overlay, {true, true, false, false, 1, 0}), changed = false;
        pass.setVertexBuffer(0, d.buffer);
        if (d.shape == Shape::Quads || d.shape == Shape::Lines) {
            const int count = d.vertices / 4;
            pass.setIndexBuffer(d.indices.buffer ? d.indices : d.shape == Shape::Quads ? gfx.device.quadIndices(count) : gfx.device.lineIndices(count));
            pass.drawIndexed(count * 6);
            if (replaced && d.type.glint && !gfx.scene->rest && gfx.scene->bind(pass, "glint", d.type.pipeline.str(), materialId)) {
                pass.setTexture("Coverage", *d.type.texture, d.type.sampler.value_or(d.type.texture->sampler));
                pass.setTexture("Sampler0", *d.type.glint, {true, true, true, true, 1, 0});
                pass.drawIndexed(count * 6);
            }
        } else {
            pass.draw(d.vertices);
        }
    }
}

bool Features::faint(Stage stage) const {
    for (const Draw& d : draws[stage]) {
        const std::string& name = d.type.pipeline.str();
        if (name != "entity_shadow" && name != "lines_translucent" && name != "lines_translucent_no_depth_write") return false;
        for (const Submit::Part* p : d.parts)
            for (std::size_t i = 15; i < p->data.size(); i += std::size_t(d.type.vertexSize))  // 정점의 색은 자리 다음의 네 바이트
                if (p->data[i] > 252) return false;
    }
    return true;
}

std::string Features::summary() const {
    std::string s;
    for (const auto& stage : draws)
        for (const Draw& d : stage) s += d.type.pipeline.str() + " " + std::to_string(d.vertices) + ", ";
    return s;
}

int lightWithEmission(int light, int emission) {
    if (emission == 0) return light;
    const int sky = std::max(light >> 20 & 15, emission), block = std::max(light >> 4 & 15, emission);
    return block << 4 | sky << 20;
}

float distanceSqOf(const Mat4& pose, const Float3& origin) {
    const Float3 p = pose.point(origin);
    return p[0] * p[0] + p[1] * p[1] + p[2] * p[2];
}

void QuadMesh::add(const Quad& q) {
    Face f{};
    for (int i = 0; i < 4; i++) f.x[i] = q.pos[i][0], f.y[i] = q.pos[i][1], f.z[i] = q.pos[i][2], f.uv[i * 2] = q.uv[i][0], f.uv[i * 2 + 1] = q.uv[i][1];
    f.direction = std::uint8_t(q.direction), f.emission = std::uint8_t(q.lightEmission), f.tint = std::int16_t(q.tintIndex);
    faces.push_back(f);
}

std::uint32_t packNormal(const Float3& n) {
    auto pack = [](float c) { return std::uint32_t(std::uint8_t(std::int8_t(int(std::clamp(c, -1.0f, 1.0f) * 127.0f)))); };
    return pack(n[0]) | pack(n[1]) << 8 | pack(n[2]) << 16;
}

void MeshInstance::write(std::uint8_t* to, bool stream, int vertexSize) const {
    if (vertexSize != 36) {
        const std::uint32_t color = (tints[0] & 0xFF00FF00u) | (tints[0] >> 16 & 255) | (tints[0] & 255) << 16;
        for (const QuadMesh::Face& f : mesh->faces)
            for (int i = 0; i < 4; i++, to += vertexSize) {
                const Float3 at = pose.point({f.x[i], f.y[i], f.z[i]});
                std::memcpy(to, at.data(), 12), std::memcpy(to + 12, &f.uv[i * 2], 8);
                if (vertexSize == 24) std::memcpy(to + 20, &color, 4);
            }
        return;
    }
    __m128 m[12];
    for (int i = 0; i < 12; i++) m[i] = _mm_set1_ps(pose.m[i / 3 * 4 + i % 3]);  // [열*3 + 행]
    auto bits = [](std::uint32_t v) { return _mm_castsi128_ps(_mm_set1_epi32(int(v))); };
    auto rgba = [](std::uint32_t argb) { return (argb & 0xFF00FF00u) | (argb >> 16 & 255) | (argb & 255) << 16; };
    auto after = [](__m128 low, __m128 high, auto count) { return _mm_castsi128_ps(_mm_alignr_epi8(_mm_castps_si128(high), _mm_castps_si128(low), decltype(count)::value)); };  // low 의 뒤쪽에 high 를 잇는다
    const std::integral_constant<int, 12> last;
    const std::integral_constant<int, 4> skip;
    float* out = reinterpret_cast<float*>(to);
    for (const QuadMesh::Face& f : mesh->faces) {
        const __m128 x = _mm_loadu_ps(f.x), y = _mm_loadu_ps(f.y), z = _mm_loadu_ps(f.z);
        // Mat4::point 와 같은 차례로 더한다
        auto row = [&](int r) { return _mm_add_ps(_mm_mul_ps(m[r], x), _mm_add_ps(_mm_mul_ps(m[3 + r], y), _mm_add_ps(_mm_mul_ps(m[6 + r], z), m[9 + r]))); };
        __m128 p0 = row(0), p1 = row(1), p2 = row(2), p3 = bits(rgba(f.tint >= 0 && f.tint < kTints ? tints[f.tint] : 0xFFFFFFFFu));
        _MM_TRANSPOSE4_PS(p0, p1, p2, p3);  // 꼭짓점마다 x y z 색
        const std::uint32_t lit = std::uint32_t(f.emission ? lightWithEmission(light, f.emission) : light);
        const __m128 a = _mm_loadu_ps(f.uv), b = _mm_loadu_ps(f.uv + 4), n = bits(normals[f.direction]);
        const __m128 rest = _mm_castsi128_ps(_mm_setr_epi32(overlay, int(lit), int(normals[f.direction]), 0)), tail = _mm_shuffle_ps(rest, rest, _MM_SHUFFLE(3, 3, 2, 1));
        const __m128 r[9] = {p0, _mm_movelh_ps(a, rest), after(n, p1, last), after(p1, _mm_shuffle_ps(a, rest, _MM_SHUFFLE(0, 0, 3, 2)), last), _mm_movelh_ps(tail, p2), _mm_shuffle_ps(p2, b, _MM_SHUFFLE(1, 0, 3, 2)),
                             _mm_insert_ps(rest, p3, 0x30), after(p3, _mm_movehl_ps(b, b), skip), after(b, rest, last)};
        if (stream) for (int i = 0; i < 9; i++) _mm_stream_ps(out + i * 4, r[i]);
        else for (int i = 0; i < 9; i++) _mm_storeu_ps(out + i * 4, r[i]);
        out += 36;
    }
}

QuadWriter::QuadWriter(const Mat4& p) : pose(p) {
    // 법선은 역행렬의 전치로 옮긴다. 여인수 행렬을 쓰고 뒤집힌 변환이면 부호를 바꾼다
    const float *m = pose.m, a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    const float n[9] = {e * i - f * h, f * g - d * i, d * h - e * g, c * h - b * i, a * i - c * g, b * g - a * h, b * f - c * e, c * d - a * f, a * e - b * d};
    const float sign = a * n[0] + b * n[1] + c * n[2] < 0 ? -1.0f : 1.0f;
    for (int k = 0; k < 9; k++) normals[k] = n[k] * sign;
}

void QuadWriter::vertex(std::vector<std::uint8_t>& out, const Float3& p, std::uint32_t argb, float u, float v, int overlay, int light, const Float3& normal) const {
    struct Vertex {
        float x, y, z;
        std::uint8_t color[4];
        float u, v;
        std::int16_t overlay[2], light[2];
        std::int8_t normal[4];
    };
    static_assert(sizeof(Vertex) == 36);
    auto pack = [](float c) { return std::int8_t(int(std::clamp(c, -1.0f, 1.0f) * 127.0f)); };
    const Vertex w{p[0], p[1], p[2], {std::uint8_t(argb >> 16), std::uint8_t(argb >> 8), std::uint8_t(argb), std::uint8_t(argb >> 24)}, u, v,
                   {std::int16_t(overlay), std::int16_t(overlay >> 16)}, {std::int16_t(light), std::int16_t(light >> 16)}, {pack(normal[0]), pack(normal[1]), pack(normal[2]), 0}};
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(&w);
    out.insert(out.end(), bytes, bytes + sizeof w);
}

Float3 QuadWriter::normal(Direction direction) const {
    static constexpr Float3 kUnit[] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};
    const Float3& d = kUnit[int(direction)];
    Float3 n{normals[0] * d[0] + normals[3] * d[1] + normals[6] * d[2], normals[1] * d[0] + normals[4] * d[1] + normals[7] * d[2], normals[2] * d[0] + normals[5] * d[1] + normals[8] * d[2]};
    const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (length > 0) n = {n[0] / length, n[1] / length, n[2] / length};
    return n;
}

void QuadWriter::quad(std::vector<std::uint8_t>& out, const Quad& q, std::uint32_t argb, int light, int overlay) const {
    const Float3 n = normal(q.direction);
    const int lit = lightWithEmission(light, q.lightEmission);
    for (int i = 0; i < 4; i++) vertex(out, pose.point({q.pos[i][0], q.pos[i][1], q.pos[i][2]}), argb, q.uv[i][0], q.uv[i][1], overlay, lit, n);
}

}  // namespace mc
