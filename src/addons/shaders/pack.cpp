#include "pack.h"
#include "../../json.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <sstream>

namespace mc::addons::shaders {
namespace {
void fields(const Json& j, std::initializer_list<std::string_view> keys) {
    std::set<std::string> used;
    for (auto& [key, v] : j.fields())
        require(std::find(keys.begin(), keys.end(), key) != keys.end() && used.insert(key).second, "Unknown or repeated field: " + key);
}
int integer(const Json& j, int lo, int hi) {
    auto v = j.number();
    require(v >= lo && v <= hi && std::floor(v) == v, "Integer outside range");
    return int(v);
}
Label label(const Json& j) {
    if (j.is(Json::Type::String)) return {j.string(), {}};
    fields(j, {"en","ko"});
    const auto en = j.string("en",""), ko = j.string("ko","");
    require(!en.empty() || !ko.empty(), "Expected a text or {\"en\": ..., \"ko\": ...}");
    return {en.empty() ? ko : en, ko};
}
Label text(const Json& j, const char* key, std::string otherwise = {}) {
    return j.find(key) ? label(j.at(key)) : Label{otherwise, {}};
}
std::string validId(const std::string& s) {
    require(identifier(s) && s!="for" && s!="while" && s!="packIterationsLeft" && s!="PACK_LOOP_GUARD", "Invalid name: " + s);
    return s;
}
int pick(const Option& o, const Json& j) {  // 설정에 적은 값이 몇째인가. 고르기는 1부터 센 번호로 적는다
    const auto value = o.kind == Option::Toggle ? std::string(j.boolean() ? "1" : "0") : std::to_string(integer(j,-1000000,1000000));
    const auto at = std::find(o.values.begin(), o.values.end(), value);
    require(at != o.values.end(), o.id + " has no value " + value);
    return int(at - o.values.begin());
}
Material material(std::string s, int number) {  // "#leaves", "redstone_lamp[lit=true]", "item torch", "entity cow"
    Material m{number,"block",{},{}};
    const std::string whole = s;
    for (std::string kind : {"block ","item ","entity "}) if (!s.compare(0,kind.size(),kind)) m.kind = kind.substr(0,kind.size()-1), s.erase(0,kind.size());
    if (const auto at = s.find('['); at != s.npos) {
        require(m.kind=="block" && s.back()==']', "Expected name[property=value]: " + whole);
        std::istringstream list(s.substr(at+1,s.size()-at-2));
        for (std::string part; std::getline(list,part,',');) {
            const auto eq = part.find('=');
            require(eq && eq!=part.npos && eq+1<part.size() && m.states.emplace(part.substr(0,eq),part.substr(eq+1)).second, "Expected name[property=value]: " + whole);
        }
        require(!m.states.empty(), "Expected name[property=value]: " + whole);
        s.resize(at);
    }
    const bool tag = !s.empty() && s[0]=='#';
    require(s.size()>std::size_t(tag) && s.size()<=256 && s.find_first_of(" []=,")==s.npos, "Invalid material: " + whole);
    m.id = tag ? "#" + fullId(s.substr(1)) : fullId(s);
    return m;
}
Size sizeOf(const Json& j) {
    if (j.is(Json::Type::Array)) {
        auto& a = j.items();
        require(a.size() == 2, "Expected width and height");
        return {0, integer(a[0],1,8192), integer(a[1],1,8192)};
    }
    auto scale = j.f32();
    require(scale >= 1.f/64 && scale <= 2, "Scale outside range");
    return {scale};
}
bool same(Size a, Size b) { return a.scale == b.scale && a.width == b.width && a.height == b.height; }
}

int Option::index(const Values& v) const {
    auto i = v.find(id);
    return i == v.end() || i->second < 0 || i->second >= int(values.size()) ? initial : i->second;
}
bool Material::matches(std::string_view name, std::string_view state, bool tagged) const {
    if (id.empty() || (id[0] == '#' ? !tagged : name != id)) return false;
    for (auto& [k, v] : states) {
        const auto token = k + "=" + v;
        auto at = state.find(token);
        if (at == state.npos || (at && state[at-1] != ',') || (at + token.size() < state.size() && state[at+token.size()] != ',')) return false;
    }
    return true;
}
std::pair<int,int> Size::pixels(int w, int h) const {
    if (!scale) return {width,height};
    return {std::max(1, int(w * scale)), std::max(1, int(h * scale))};
}
std::uint64_t Spec::budget(int w, int h) const {
    require(w > 0 && h > 0 && w <= 16384 && h <= 16384, "Invalid screen size");
    std::uint64_t n = std::uint64_t(w) * h * (lighting.empty() ? 32 : 8);
    if (reads(*this,"noise")) n+=4ull*noiseSize*noiseSize;
    if (shadow.enabled) n += std::uint64_t(shadow.resolution) * shadow.resolution * shadow.cascades * (shadow.auxiliary ? 12 : shadow.color ? 8 : 4);
    for (const auto& [key,t] : targets) {
        auto [x,y] = t.size.pixels(w,h);
        require(x && y && x <= 16384 && y <= 16384, "Invalid target size: " + key);
        const auto bytes = t.format==VK_FORMAT_R32G32B32A32_SFLOAT ? 16 : (t.format == VK_FORMAT_R16G16B16A16_SFLOAT || t.format==VK_FORMAT_R16G16B16A16_UNORM) ? 8 : 4;
        n += std::uint64_t(x) * y * bytes * (t.mip ? 4 : 2);
    }
    for (auto& [id,tex] : images)
        n+=std::uint64_t(tex.image.width)*tex.image.height*(tex.format==VK_FORMAT_R8_UNORM?1:tex.format==VK_FORMAT_R16G16B16A16_SFLOAT?8:4);
    require(n <= (768ull << 20), "Render targets exceed 768 MiB");
    return n;
}

// 3차원 표는 Z 순서로 세로로 쌓는다. 슬라이스 사이 보간은 셰이더에서 한다.
Picture slices(const std::string& bytes,int w,int h,int d,bool rgb16) {
    require(w>0 && w<=4096 && h>0 && h<=4096 && d>0 && d<=256 && h*d<=4096,"Invalid volume size");
    auto n=std::size_t(w)*h*d;
    require(bytes.size()==n*(rgb16?6:1),"Volume byte count mismatch");
    Picture pic;
    pic.image.width=w,pic.image.height=h*d;
    pic.format=rgb16?VK_FORMAT_R16G16B16A16_SFLOAT:VK_FORMAT_R8_UNORM;
    auto& out=pic.image.rgba;
    if (!rgb16) out.assign(bytes.begin(),bytes.end());
    else {
        out.resize(n*8);
        for (std::size_t i=0;i<n;i++) {
            for (int c=0;c<6;c++) out[i*8+c]=std::uint8_t(bytes[i*6+c]);
            for (int c:{1,3,5}) require((out[i*8+c]&124)!=124,"Non-finite volume texel");
            out[i*8+7]=60;
        }
    }
    return pic;
}

// 그릴 것마다 한 프레임의 어느 토막에 드는가. 1 불투명한 것, 2 비치는 것, 3 손과 그 뒤. 손과 입자는 게임이 그리면(plain) 더 늦다 (Features::draw 의 early, Renderer 의 splitHand)
int part(const std::string& what, bool plain) {
    static const std::map<std::string,int> parts{{"sky",1},{"solid",1},{"cutout",1},{"entities",1},{"blockEntities",1},{"items",1},{"particles",1},{"glint",1},{"hand",1},{"translucent",2},{"water",2},
        {"weather",2},{"clouds",2},{"entitiesTranslucent",2},{"blockEntitiesTranslucent",2},{"itemsTranslucent",2},{"particlesTranslucent",2},{"handTranslucent",2}};
    const auto at = parts.find(what);
    require(at != parts.end(), "Nothing to draw is called " + what);
    return plain && what=="hand" ? 3 : plain && what=="particles" ? 2 : at->second;
}

Spec parse(Files files, const Values& values, std::string_view dimension, std::string_view kind) {
    require(files.count("shader.json") != 0, phrase("Not an Equilient shader pack. There is no shader.json.", "Equilient 쉐이더팩이 아닙니다. shader.json 이 없습니다."));
    require(files.at("shader.json").size() <= (512 << 10), "shader.json exceeds 512 KiB");
    const auto root = Json::parse(files.at("shader.json"));
    fields(root, {"api","name","description","version","author","icon","settings","presets","materials","values","noise","images","targets","frame"});
    if (const auto api = root.at("api").number(); api != 1) throw std::runtime_error(phrase("This pack needs a newer Equilient", "더 새로운 Equilient 가 필요합니다") + std::string(" (api ") + std::to_string(int(std::clamp(api,0.,1e6))) + ")");
    Spec s;
    s.files = std::move(files);
    s.name = label(root.at("name")), s.description = text(root,"description");
    s.author = root.string("author",""), s.version = root.string("version",""), s.icon = root.string("icon","");
    require(!s.name.en.empty() && s.name.en.size() <= 256 && s.author.size() <= 256 && s.version.size() <= 64, "Invalid name, author or version");
    if (!s.icon.empty()) png(s.files,s.icon,256);
    if (auto n = root.find("noise")) s.noiseSize = integer(*n,1,2048);
    if (auto list = root.find("values")) for (auto& [key,v] : list->fields())
        require(s.computed.size()<128 && s.computed.emplace(validId(key),v.string()).second, "Repeated value or more than 128: " + key);
    auto file = [&](const std::string& path) {
        safePath(path);
        require(s.files.count(path) != 0, "Missing file: " + path);
        return path;
    };
    auto option = [&](const std::string& key) -> const Option& {
        for (auto& o : s.options) if (o.id == key) return o;
        throw std::runtime_error("Unknown setting: " + key);
    };
    // 읽을 수 있는 그림의 이름. 설정, 재료, 그림의 이름과 겹치지 않아야 한다
    std::set<std::string> names{"color","depth","opaqueDepth","translucentDepth","normals","light","material","shadow","farShadow","shadowColor","farShadowColor","shadowExtra","farShadowExtra","noise","lightmap"}, pictures = names;
    names.insert("dimension");  // when 에서 월드를 가리키는 말
    if (auto list = root.find("settings")) for (auto& j : list->items()) {
        Option o;
        o.id = validId(j.at("id").string());
        require(s.options.size() < 128 && names.insert(o.id).second, "Name used twice or more than 128 settings: " + o.id);
        o.label = text(j,"name",o.id), o.tip = text(j,"help"), o.group = text(j,"group");
        const auto type = j.at("type").string();
        const auto* first = j.find("default");
        if (type == "toggle") {
            fields(j, {"type","id","name","help","group","default"});
            o.values = {"0","1"}, o.initial = j.boolean("default",false);
        } else if (type == "choice") {
            fields(j, {"type","id","name","help","group","default","options"});
            o.kind = Option::Choice;
            for (auto& v : j.at("options").items()) o.labels.push_back(label(v)), o.values.push_back(std::to_string(o.labels.size()));
            require(o.values.size() >= 2 && o.values.size() <= 64, "Expected 2 to 64 options: " + o.id);
            if (first) o.initial = pick(o,*first);
        } else {
            require(type == "slider", "Unknown setting type: " + type);
            fields(j, {"type","id","name","help","group","default","min","max","step","unit"});
            o.kind = Option::Slider, o.unit = text(j,"unit");
            const int lo = integer(j.at("min"),-1000000,1000000), hi = integer(j.at("max"),lo+1,1000000), step = j.find("step") ? integer(j.at("step"),1,1000000) : 1;
            require((hi-lo)/step < 1024 && (hi-lo)%step == 0, "min to max must be up to 1023 whole steps: " + o.id);
            for (int i = lo; i <= hi; i += step) o.values.push_back(std::to_string(i));
            if (first) o.initial = pick(o,*first);
        }
        s.defines.push_back({o.id,o.values[o.index(values)]});
        s.options.push_back(std::move(o));
    }
    if (auto list = root.find("presets")) for (auto& j : list->items()) {
        fields(j, {"name","settings"});
        Profile p{label(j.at("name")),{}};
        for (auto& [id,v] : j.at("settings").fields()) require(p.values.emplace(id,pick(option(id),v)).second, "Repeated in a preset: " + id);
        require(!p.values.empty() && s.profiles.size() < 64, "Empty preset or more than 64");
        s.profiles.push_back(std::move(p));
    }
    int number = 0;
    if (auto list = root.find("materials")) for (auto& [id,j] : list->fields()) {
        require(++number < 65536 && names.insert(validId(id)).second, "Name used twice: " + id);
        s.defines.push_back({id,std::to_string(number)});
        const auto add = [&](const Json& v) { require(s.materials.size() < 4096, "More than 4096 materials"), s.materials.push_back(material(v.string(),number)); };
        if (j.is(Json::Type::Array)) for (auto& v : j.items()) add(v); else add(j);
    }
    if (auto t = root.find("targets")) for (auto& [id,j] : t->fields()) {
        fields(j, {"size","format","clear","mipmaps"});
        require(s.targets.size() < 16 && names.insert(validId(id)).second, "Name used twice or more than 16 targets: " + id);
        pictures.insert(id);
        Target& a = s.targets[id];
        auto fmt = j.string("format","rgba8");
        if (fmt == "rgba16") a.format=VK_FORMAT_R16G16B16A16_UNORM;
        else if (fmt == "rgba16f") a.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        else if (fmt == "rgba32f") a.format = VK_FORMAT_R32G32B32A32_SFLOAT;
        else if (fmt == "r32ui") a.format = VK_FORMAT_R32_UINT;
        else if (fmt == "r32f") a.format = VK_FORMAT_R32_SFLOAT;
        else require(fmt == "rgba8", "Unknown target format: " + fmt);
        if (auto size = j.find("size")) a.size = sizeOf(*size);
        a.mip = j.boolean("mipmaps",false);
        if (auto clear = j.find("clear")) {
            if (clear->is(Json::Type::String)) a.keep=clear->string()=="keep",a.fog=clear->string()=="fog",require(a.keep || a.fog,"Invalid clear mode");
            else {
                require(clear->items().size()==4,"Expected clear RGBA");
                for (int i=0;i<4;++i) require(std::isfinite(a.clear[i] = clear->items()[i].f32()),"Invalid clear color");
            }
        }
    }
    std::size_t bytes = 0;
    if (auto images = root.find("images")) for (auto& [id,j] : images->fields()) {
        fields(j, {"file","filter","repeat","volume","format"});
        require(id!="StateMaterials","Reserved name: " + id);
        require(s.images.size() < 16 && names.insert(validId(id)).second, "Name used twice or more than 16 images: " + id);
        pictures.insert(id);
        auto mode = j.string("filter","linear");
        require(mode=="linear" || mode=="nearest", "Unknown filter");
        bool linear = mode=="linear", repeat = j.boolean("repeat",false);
        auto& pic=s.images[id];
        auto path=file(j.at("file").string());
        if (auto size=j.find("volume")) {
            auto& a=size->items();
            auto format=j.string("format","r8");
            require(a.size()==3 && (format=="r8" || format=="rgb16f"),"Invalid volume descriptor");
            pic=slices(s.files.at(path),integer(a[0],1,4096),integer(a[1],1,4096),integer(a[2],1,256),format=="rgb16f");
        } else {
            require(!j.find("format"),"Image format needs volume dimensions");
            pic.image=png(s.files,path,4096);
        }
        require((bytes+=pic.image.rgba.size()) <= 64u << 20,"Decoded images exceed 64 MiB");
        pic.sampler={linear,linear,repeat,repeat,1,0};
    }

    // ---- 한 프레임. 위에서 아래로 그려지는 차례다 ----
    const auto holds = [&](const Json& j) {  // 적은 것이 모두 맞는가. 값이 여럿이면 그 가운데 하나
        bool all = true;
        for (auto& [key,v] : j.fields()) {
            bool any = false;
            const auto one = [&,&key=key](const Json& x) { any |= key=="dimension" ? fullId(x.string())==dimension || fullId(x.string())==kind : pick(option(key),x)==option(key).index(values); };
            require(!v.is(Json::Type::Array) || !v.items().empty(), "Empty list: " + key);
            if (v.is(Json::Type::Array)) for (auto& x : v.items()) one(x); else one(v);
            all &= any;
        }
        return all;
    };
    const auto io = [&](auto& a, const Json& j, bool scene) {
        const auto read = [&](const std::string& sampler, const std::string& id) {
            require(pictures.count(id) != 0, "Nothing to read is called " + id);
            require(!names.count(validId(sampler)) || sampler == id, "Name used twice: " + sampler);
            require(a.inputs.size() < (scene ? 10u : 16u) && a.inputs.emplace(sampler,id).second, "Repeated name or too many to read: " + sampler);
        };
        if (auto reads = j.find("reads")) {
            if (reads->is(Json::Type::Array)) for (auto& v : reads->items()) read(v.string(),v.string());
            else for (auto& [sampler,v] : reads->fields()) read(sampler,v.string());
        }
        std::vector<std::string> list;
        if (auto writes = j.find("writes")) {
            if (writes->is(Json::Type::Array)) for (auto& v : writes->items()) list.push_back(v.string()); else list.push_back(writes->string());
            require(!list.empty(), "writes is empty");
        } else if (!scene) list.push_back("color");
        std::optional<Size> size;
        if (scene) size.emplace();  // 월드를 그리는 것은 창과 같은 크기
        for (auto& id : list) {
            require((s.targets.count(id) || (!scene && id=="color")) && a.outputs.size() < (scene ? 7u : 8u) && std::find(a.outputs.begin(),a.outputs.end(),id)==a.outputs.end(), "Cannot write to " + id);
            const auto extent = id=="color" ? Size{} : s.targets.at(id).size;
            require(!size || same(*size,extent), "Everything a step writes must have one size: " + id);
            size = extent, a.outputs.push_back(id);
        }
    };
    struct Screen { Pass pass; int above, at; bool run; };  // above: 위에 그린 것의 토막. at: 몇째 단계인가
    std::vector<Screen> screens;
    std::vector<std::pair<std::size_t,int>> marks;       // 그리는 것: 그 앞에 있는 화면 단계의 수와 토막
    const auto& steps = root.at("frame").items();
    require(!steps.empty() && steps.size() <= 96, "frame needs 1 to 96 steps");
    int last = 0, at = 0;
    bool shaded = false, relit = false;
    for (auto& step : steps) try {
        ++at;
        const bool plain = step.is(Json::Type::String);  // 이름만 적으면 게임이 그린다
        const auto* what = plain ? &step : step.find("draw");
        bool run = true;
        if (!plain) if (auto v = step.find("when")) run &= holds(*v);
        if (!plain) if (auto v = step.find("unless")) run &= !holds(*v);
        if (what) {
            std::vector<std::string> list;
            if (what->is(Json::Type::Array)) for (auto& v : what->items()) list.push_back(v.string()); else list.push_back(what->string());
            require(!list.empty(), "draw is empty");
            World w;
            if (!plain) {
                fields(step, {"draw","vertex","surface","reads","writes","fog","blend","depthWrite","when","unless"});
                w.fog=step.boolean("fog",true), w.blend=step.boolean("blend",true), w.depthWrite=step.boolean("depthWrite",false);
                if (auto v = step.find("vertex")) w.vertex = file(v->string());
                if (auto v = step.find("surface")) w.surface = file(v->string());
                require(!w.vertex.empty() || !w.surface.empty(), "draw needs a vertex or surface file. Write only the name to let the game draw it");
                io(w,step,true);
            }
            for (auto& name : list) {
                const int now = part(name,plain);
                require(now >= last, name + " is drawn earlier. Move it up in frame");
                last = now, marks.push_back({screens.size(),now});
                if (!plain && run) require(s.world.emplace(name,w).second, name + " is drawn twice");
            }
        } else if (auto side = step.find("shadow")) {
            fields(step, {"shadow","maps","reach","tilt","casts","color","extra","vertex","surface","when","unless"});
            require(marks.empty() && screens.empty(), "shadow comes first in frame");
            Shadow a;
            a.enabled = true, a.resolution = integer(*side,64,4096);
            if (auto v = step.find("maps")) a.cascades = integer(*v,1,2);
            a.distance = step.f32("reach",96), a.rotation = step.f32("tilt",0);
            require(a.distance >= 8 && a.distance <= 512 && std::abs(a.rotation) <= 360, "reach is 8 to 512, tilt -360 to 360");
            if (auto v = step.find("casts")) {
                a.terrain = a.entities = false;
                for (auto& c : v->items()) {
                    const auto name = c.string();
                    require(name=="terrain" || name=="entities" || name=="translucent", "casts takes terrain, entities and translucent");
                    (name=="terrain" ? a.terrain : name=="entities" ? a.entities : a.translucent) = true;
                }
                require(a.terrain || !a.translucent, "casts takes translucent only together with terrain");
            }
            if (auto v = step.find("vertex")) a.vertex = file(v->string());
            if (auto v = step.find("surface")) a.surface = file(v->string());
            a.auxiliary = step.boolean("extra",false), a.color = step.boolean("color",false) || a.auxiliary || !a.surface.empty();
            if (run) require(!std::exchange(shaded,true), "Two shadow steps at once"), s.shadow = std::move(a);
        } else if (auto light = step.find("light")) {  // 기본 팩의 빛: 게임이 그린 그림에 해와 달의 그림자를 얹는다
            fields(step, {"light","palette","surface"});
            require(steps.size() == 1, "light is the only step of its frame");
            s.lighting = {{"resolve",file(light->string())},{"palette",file(step.at("palette").string())},{"surface",file(step.at("surface").string())}};
            s.shadow.enabled = relit = true, s.shadow.resolution = 2048, s.shadow.cascades = 2, s.shadow.distance = 168;
        } else {
            fields(step, {"screen","vertex","reads","writes","blend","when","unless"});
            Pass a;
            a.fragment = file(step.at("screen").string()), a.blend = step.string("blend","replace");
            if (auto v = step.find("vertex")) a.vertex = file(v->string());
            require(a.blend=="replace" || a.blend=="add" || a.blend=="alpha", "blend takes replace, add or alpha");
            io(a,step,false);
            screens.push_back({std::move(a),last,at,run});
        }
    } catch (const std::exception& e) { throw std::runtime_error("frame step " + std::to_string(at) + ": " + e.what()); }
    // 화면 단계는 아래에 적힌 것 가운데 가장 가까운 것을 그리기 바로 앞에서 돈다. 아래에 없으면 맨 끝이다
    for (std::size_t i = 0; i < screens.size(); i++) {
        auto& [pass,above,order,run] = screens[i];
        const std::string where = "frame step " + std::to_string(order) + ": ";
        const auto next = std::find_if(marks.begin(),marks.end(),[&](auto& m) { return m.first > i; });
        const int below = next == marks.end() ? 0 : next->second;
        require(!below || below > above, where + "a screen step cannot run between things the game draws together");
        pass.stage = below==1 ? Pass::Prepare : below==2 ? Pass::Before : below==3 ? Pass::After : Pass::Final;
        require(pass.stage != Pass::Prepare || std::find(pass.outputs.begin(),pass.outputs.end(),"color") == pass.outputs.end(), where + "the solid world is drawn over this. Write to a target, or move the step down");
        if (run) s.passes.push_back(std::move(pass));
    }
    require(s.passes.size() <= 32, "More than 32 screen steps");
    Expressions{}.compile(s.computed);
    s.budget(1,1);
    return s;
}
}  // namespace mc::addons::shaders
