#include "maps.h"
#include "connection.h"
#include "gen/packet_ids.h"
#include "skins.h"
#include <algorithm>
#include <charconv>

namespace mc {

void Maps::clear() {
    sheets.clear();
    pages.clear();
    target = nullptr;
    uploadCount = 0;
}

void Maps::reload(Assets a) {
    assets.emplace(a);
    pages.clear();
    for (auto& [id, s] : sheets) {
        s.texture = nullptr;
        s.madeFrame = s.madeHand = false;
        for (auto& m : s.markers) if (m.label) m.label->ready = false;
    }
}

bool Maps::handle(const Packet& p) {
    if (p.id == packets::play_in::LOGIN) { clear(); return true; }
    if (p.id != packets::play_in::MAP_ITEM_DATA) return false;
    apply(Reader(p.body));
    return true;
}

int Maps::apply(Reader r) {
    const int id = r.varint(), scale = std::int8_t(r.u8());
    const bool locked = r.boolean();
    auto it = sheets.find(id);
    std::vector<Marker> markers;
    const std::uint8_t *start = nullptr, *end = nullptr;
    if (r.boolean()) {
        // 바뀌지 않은 장식 목록은 컴포넌트까지 다시 읽지 않는다.
        const Bytes* old = it == sheets.end() ? nullptr : &it->second.markerBytes;
        if (old && !old->empty() && old->size() <= r.remaining() && !std::memcmp(old->data(), r.take(0), old->size())) {
            r.take(old->size());
        } else {
            start = r.take(0);
            const int count = r.varint();
            if (count < 0 || std::size_t(count) > r.remaining() / 5) throw ProtocolError("지도 장식 수");
            markers.reserve(std::size_t(count));
            for (int i = 0; i < count; ++i) {
                Marker m{r.varint(), std::int8_t(r.u8()), std::int8_t(r.u8()), r.u8() & 15, {}};
                if (m.type < 0 || m.type >= iconCount) throw ProtocolError("지도 장식 종류");
                if (r.boolean()) {
                    m.label = std::make_unique<Label>();
                    m.label->component = Component::fromNbt(Nbt::read(r));
                }
                markers.push_back(std::move(m));
            }
            end = r.take(0);
        }
    }
    const int w = r.u8();
    int h = 0, x = 0, y = 0;
    const std::uint8_t* patch = nullptr;
    if (w) {
        h = r.u8(), x = r.u8(), y = r.u8();
        const int size = r.varint();
        if (x + w > 128 || y + h > 128 || size < w * h) throw ProtocolError("지도 패치 범위");
        patch = r.take(std::size_t(size));
    }
    if (r.remaining()) throw ProtocolError("지도 패킷 뒤에 남은 바이트");

    // 패킷을 다 읽은 뒤에만 적용한다. 축척과 잠금은 처음 본 번호에만 쓰인다.
    if (it == sheets.end()) {
        it = sheets.try_emplace(id).first;
        it->second.scale = scale;
        it->second.locked = locked;
        it->second.name = "map/" + std::to_string(id);
    }
    Sheet& s = it->second;
    if (start) {
        s.markerBytes.assign(start, end);
        s.markers = std::move(markers);
        s.madeFrame = s.madeHand = false;
    }
    for (int j = 0; j < h; ++j, patch += w) {
        auto* dst = s.pixels.data() + (y + j) * 128 + x;
        if (!std::memcmp(dst, patch, std::size_t(w))) continue;
        std::memcpy(dst, patch, std::size_t(w));
        s.left = std::min(s.left, x), s.right = std::max(s.right, x + w);
        s.top = std::min(s.top, y + j), s.bottom = std::max(s.bottom, y + j + 1);
    }
    return id;
}

std::optional<std::pair<int, bool>> Maps::info(int id) const {
    const auto it = sheets.find(id);
    if (it == sheets.end()) return {};
    return std::pair{it->second.scale, it->second.locked};
}

Maps::Sheet* Maps::prepare(int id) {
    const auto it = sheets.find(id);
    if (it == sheets.end() || !assets) return nullptr;
    Sheet& s = it->second;
    if (s.texture && (s.right <= s.left || s.lastUpload == frameNumber)) return &s;
    if (!s.texture) {
        if (!s.sent) s.sent = std::make_unique<Pixels>();
        s.left = s.top = 0;
        s.right = s.bottom = 128;
    }
    // 같은 프레임에 덮어쓴 패치와 투명색 별칭도 실제 RGBA가 바뀌어야 올린다.
    bool changed = !s.texture;
    const int w = s.right - s.left, h = s.bottom - s.top;
    scratch.rgba.resize(std::size_t(w * h) * 4);
    auto* out = scratch.rgba.data();
    for (int y = s.top; y < s.bottom; ++y)
        for (int x = s.left; x < s.right; ++x) {
            const int i = y * 128 + x;
            const auto c = rgba[s.pixels[i]];
            changed |= c != rgba[(*s.sent)[i]];
            (*s.sent)[i] = s.pixels[i];
            std::memcpy(out, &c, 4);
            out += 4;
        }
    if (changed) {
        if (!s.texture) {
            scratch.width = scratch.height = 128;
            s.texture = assets->textures.add(fullId(s.name), scratch, {false, false, true, true, 1, 0}).texture.get();
        } else assets->device.upload(*s.texture, scratch.rgba.data(), w, h, s.left, s.top);
        ++uploadCount;
        s.lastUpload = frameNumber;
    }
    s.left = s.top = 128;
    s.right = s.bottom = 0;
    return &s;
}

void Maps::decorate(Sheet& s, int id, bool onFrame) {
    if (onFrame) s.framed.texture = s.name, s.framed.decorations.clear();
    else s.held.texture = s.name, s.held.decorations.clear();
    for (std::size_t i = 0; i < s.markers.size(); ++i) {
        auto& m = s.markers[i];
        const Icon& icon = icons[m.type];
        if (onFrame && !icon.onFrame) continue;
        const auto& a = assets->decorations.find(icon.sprite);
        auto fill = [&](auto& d) {
            d.x = m.x, d.y = m.y, d.rotation = m.rotation;
            d.atlas = "textures/atlas/map_decorations.png";
            d.uv = {a.u0, a.v0, a.u1, a.v1};
            if (m.label) {
                // 같은 글자라도 스타일이 다를 수 있어 콜백에는 지도와 장식 번호를 보낸다.
                d.label = std::to_string(id) + "/" + std::to_string(i);
                m.label->text = visualOrder(flatten(m.label->component, assets->language));
                d.labelWidth = float(assets->font.width(m.label->text));
            }
        };
        if (onFrame) {
            auto& d = s.framed.decorations.emplace_back();
            d.renderOnFrame = true;
            fill(d);
        } else fill(s.held.decorations.emplace_back());
    }
    (onFrame ? s.madeFrame : s.madeHand) = true;
}

const EntityMap& Maps::frame(int id) {
    static const EntityMap empty;
    auto* s = prepare(id);
    if (!s) return empty;
    if (!s->madeFrame) decorate(*s, id, true);
    return s->framed;
}

const FirstPersonHands::Map& Maps::hand(int id) {
    static const FirstPersonHands::Map empty;
    auto* s = prepare(id);
    if (!s) return empty;
    if (!s->madeHand) decorate(*s, id, false);
    return s->held;
}

const gpu::Texture* Maps::glyph(const TextQuad& q) {
    auto& a = *assets;
    if (q.page < 0) {
        if (q.source && q.source->kind == FontDescription::AtlasSprite && a.atlases) {
            if (auto* t = a.atlases->find(q.source->id)) return &t->texture();
        } else if (q.source && a.skins) return a.skins->get(q.source->profile, {}, false).body;
        return nullptr;
    }
    const GlyphPage& g = *a.fonts.pages()[q.page];
    if (std::size_t(q.page) >= pages.size()) pages.resize(std::size_t(q.page) + 1);
    Page& p = pages[q.page];
    constexpr int n = GlyphPage::kSize;
    if (!p.texture) p.texture = a.device.createTexture(g.colored ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8_UNORM, n, n, 0);
    if (p.revision != g.revision) {
        a.device.upload(*p.texture, g.pixels.data(), n, n);
        p.revision = g.revision;
    }
    return p.texture.get();
}

void Maps::drawLabel(Features* out, const std::string& key, const EntityPose& pose, int light, int order) {
    if (!out || !assets) return;
    int id;
    std::size_t index;
    const char* end = key.data() + key.size();
    auto split = std::from_chars(key.data(), end, id);
    if (split.ec != std::errc{} || split.ptr == end || *split.ptr != '/') return;
    auto n = std::from_chars(split.ptr + 1, end, index);
    auto it = sheets.find(id);
    if (n.ec != std::errc{} || n.ptr != end || it == sheets.end() || index >= it->second.markers.size()) return;
    auto& label = it->second.markers[index].label;
    if (!label) return;
    if (!label->ready || label->prepared.obfuscated) {
        label->prepared = assets->font.prepare(label->text, 0, 0, 0xffffffff, false, 0x80000000);
        label->ready = true;
    }
    // 지도 본체와 아이콘은 0번, 반투명 배경과 글자는 모두 1번이다.
    auto& submit = out->submit(Features::Texts, Features::Text, distanceSqOf(pose.pose), order);
    RenderType type;
    type.vertexSize = 28;
    type.sampler = gpu::SamplerInfo{false, false, true, true, 1, 0};
    for (const auto& q : label->prepared.quads) {
        type.texture = glyph(q);
        if (!type.texture) continue;
        type.pipeline = q.colored ? "text" : "text_grayscale";
        q.write(submit.vertices(type), pose.pose, light, TextMode::Normal);
    }
}

void Maps::bind(EntityCallbacks& cb) {
    cb.map = Framed{this};
    cb.mapLabel = [this](const std::string& key, const EntityPose& p, int light, int order) { drawLabel(target, key, p, light, order); };
}

bool Maps::submitFrame(Features* out, const EntityCallbacks& cb, int id, const EntityPose& pose, int light) {
    const auto* bound = cb.map.target<Framed>();
    if (!bound || !out || cb.observe) return false;
    Maps& maps = *bound->maps;
    auto* s = maps.prepare(id);
    if (!s) return true;
    if (!s->madeFrame) maps.decorate(*s, id, true);
    // 액자마다 장식 배열이나 정점 버퍼를 복사하지 않고 Features가 가진 자리를 재사용한다.
    static const RenderType base = [] {
        RenderType t;
        t.pipeline = "text", t.vertexSize = 28;
        return t;
    }();
    RenderType type = base;
    auto& submit = out->submit(Features::TranslucentCustom, Features::Custom, distanceSqOf(pose.pose));
    auto quad = [&](const EntityPose& p, float a, float b, float z, const Float4& uv) {
        struct Vertex { Float3 pos; float u, v; int light; std::uint32_t color; };
        static_assert(sizeof(Vertex) == 28);
        Vertex face[4];
        for (int i=0; i<4; ++i) {
            const bool right = i == 1 || i == 2, bottom = i < 2;
            face[i] = {p.point({right ? b : a,bottom ? b : a,z}),uv[right ? 2 : 0],uv[bottom ? 3 : 1],light,0xffffffff};
        }
        auto& data = submit.vertices(type);
        const auto n = data.size();
        data.resize(n + sizeof face);
        std::memcpy(data.data() + n, face, sizeof face);
    };
    type.texture = s->texture;
    quad(pose,0,128,-.01f,{0,0,1,1});
    if (s->framed.decorations.empty()) return true;
    if (maps.assets->atlases) type.texture = &maps.assets->atlases->at("minecraft:map_decorations").texture();
    else type.texture = cb.texture ? cb.texture(s->framed.decorations.front().atlas) : nullptr;
    int count = 0;
    for (const auto& d : s->framed.decorations) {
        const float x = float(d.x)/2+64, y = float(d.y)/2+64;
        auto icon = pose;
        icon.translate(x,y,-.02f).rotateZ(float(d.rotation*360)/16*kDegToRad).scale(4,4,3).translate(-.125f,.125f,0);
        quad(icon,-1,1,float(count++)*-.001f,{d.uv[0],d.uv[3],d.uv[2],d.uv[1]});
        if (!d.label.empty()) {
            const float k = d.labelWidth > 0 ? std::min(25/d.labelWidth,6.f/9) : 6.f/9;
            auto label = pose;
            label.translate(x-d.labelWidth*k/2,y+4,-.025f).scale(k,k,-1).translate(0,0,.1f);
            maps.drawLabel(out,d.label,label,light,1);
        }
    }
    return true;
}

void Maps::bind(FirstPersonHands::Callbacks& cb) {
    cb.map = [this](int id) { return hand(id); };
    cb.mapLabel = [this](Features* out, const std::string& key, const EntityPose& p, int light, int order) { drawLabel(out, key, p, light, order); };
}

void Maps::prepareTurns(float scale) {
    // Matrix3x2f는 cos를 직접 구하고 공용 GUI는 sin에서 복원한다.
    // 배율이 바뀔 때만 같은 두 열을 만드는 회전 둘로 나눈다.
    guiScale = scale;
    for (int i=0; i<16; ++i) {
        const float angle = kDegToRad * float(i) * 360 / 16;
        const float x = scale * float(std::cos(double(angle))), y = scale * joml::sin(angle);
        auto& turn = turns[i];
        turn = {angle,0};
        const auto exact = [&](float a, float b) {
            const float sa = joml::sin(a), sb = joml::sin(b);
            const float u = scale * joml::cosFromSin(sa,a), v = scale * sa, c = joml::cosFromSin(sb,b);
            return u*c-v*sb == x && v*c+u*sb == y;
        };
        if (exact(angle,0)) continue;
        const float delta = (scale * joml::cosFromSin(joml::sin(angle),angle) - x) / y;
        if (exact(angle,delta)) turn.b = delta;
        else for (int j=1; j<128; ++j) {
            const float a = angle * float(j) / 128;
            if (exact(a,angle-a)) { turn = {a,angle-a}; break; }
        }
    }
}

void Maps::picture(GuiGraphics& g, const ItemStack& stack, GuiRect box, float scale) {
    const auto* mid = stack.component("minecraft:map_id");
    if (!mid) return;
    g.live = true;
    auto* s = prepare(mid->i32());
    if (!s) return;
    if (!s->madeFrame) decorate(*s, mid->i32(), true);
    g.push();
    g.translate(float(box.x), float(box.y));
    g.scale(scale, scale);
    g.blit(s->name, 0, 0, 128, 128, 0, 1, 0, 1);
    const float zoom = g.pose().m[0];
    if (guiScale != zoom && !s->framed.decorations.empty()) prepareTurns(zoom);
    std::size_t i = 0;
    for (const auto& m : s->markers) {
        if (!icons[m.type].onFrame) continue;
        const auto& d = s->framed.decorations[i++];
        const float x = float(d.x) / 2 + 64, y = float(d.y) / 2 + 64;
        g.push();
        g.translate(x, y);
        const auto turn = turns[d.rotation];
        g.rotate(turn.a);
        if (turn.b) g.rotate(turn.b);
        g.scale(4, 4);
        g.translate(-.125f, .125f);
        g.blit("minecraft:map_decorations", -1, -1, 1, 1, d.uv[0], d.uv[2], d.uv[3], d.uv[1]);
        g.pop();
        if (m.label) {
            const float k = d.labelWidth > 0 ? std::min(25 / d.labelWidth, 6.f / 9) : 6.f / 9;
            g.push();
            g.translate(x - d.labelWidth * k / 2, y + 4);
            g.scale(k, k);
            g.text(m.label->text, 0, 0, 0xffffffff, false, 0x80000000);
            g.pop();
        }
    }
    g.pop();
}
}  // namespace mc
