#include "pack.h"
#include "../../pipeline_cache.h"
#include "../../features.h"
#include "../../options.h"
#include "../../game.h"
#include "../../interaction.h"
#include "../../scene_look.h"
#include "../../terrain.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <unordered_map>

namespace mc::addons::shaders {
namespace {
using namespace gpu;
constexpr SamplerInfo nearest{false,false,false,false,1,0}, linear{true,true,false,false,1,0};
constexpr VkFormat rgba = VK_FORMAT_R8G8B8A8_UNORM;
static_assert(sizeof(Frame)==3072);

void noisePixels(std::vector<std::uint32_t>& noise,int size) {
    if (!noise.empty()) return;
    std::uint32_t seed=173;
    noise.resize(size*size);
    for (auto& pixel:noise) {
        seed ^= seed<<13,seed ^= seed>>17,seed ^= seed<<5;
        pixel=seed|0xff000000;
    }
}

Mat4 inverse(const Mat4& src) {
    double a[4][8]{};
    for (int i=0;i<4;i++) {
        for (int j=0;j<4;j++) a[i][j]=src.m[j*4+i];
        a[i][4+i]=1;
    }
    for (int i=0;i<4;i++) {
        int best=i;
        for (int j=i+1;j<4;j++) if (std::abs(a[j][i])>std::abs(a[best][i])) best=j;
        if (std::abs(a[best][i])<1e-20) return {};
        if (best!=i) std::swap(a[i],a[best]);
        auto d=a[i][i];
        for (double& v:a[i]) v/=d;
        for (int j=0;j<4;j++) if (j!=i) {
            auto k=a[j][i];
            for (int l=0;l<8;l++) a[j][l]-=k*a[i][l];
        }
    }
    Mat4 result;
    for (int i=0;i<4;i++) for (int j=0;j<4;j++) result.m[j*4+i]=float(a[i][4+j]);
    return result;
}

struct BufferPair {
    TexturePtr front, back, frontView, backView;
    void flip() { front.swap(back), frontView.swap(backView); }
};
struct Draw {
    PipelinePtr pipeline;
    Files inputs;
    std::vector<std::string> outputs;
};
struct Step {
    Pass::Stage stage;
    Draw draw;
    std::vector<RenderPass::Color> attachments;
    bool blend;
};
struct Cascade {
    Camera camera;
    TexturePtr depth, color, auxiliary;
    Mat4 place(const Double3& eye, const Float4& sun, float spin, float distance) {
        const float x = -std::sin(sun[3]), y = std::cos(sun[3]), c = std::cos(spin), s = std::sin(spin);
        camera.position = eye;
        camera.projection.m[0] = camera.projection.m[5] = 1/distance;
        camera.projection.m[10] = .5f/distance, camera.projection.m[14] = .5f;
        camera.view = Mat4{{0,y,x,0, -s,-x*c,y*c,0, c,-x*s,y*s,0, 0,0,0,1}};
        double texel = distance*2/depth->width;
        for (int i=0;i<2;i++) {
            double p=0;
            for (int j=0;j<3;j++) p += eye[j]*camera.view.m[j*4+i];
            camera.view.m[12+i]=float(std::remainder(p,texel));
        }
        camera.updateFrustum();
        return camera.projection*camera.view;
    }
};

class Runtime final : public SceneLook {
    Device& device;
    const Game* game;
    Spec pack;
    Expressions expressions;
    struct Geometry { PipelinePtr solid,cutout,translucent,model,block; } cast,meta;
    std::map<std::string,BufferPair,std::less<>> buffers;
    std::map<std::string,TexturePtr,std::less<>> images;
    std::map<std::string,std::map<std::string,Draw,std::less<>>,std::less<>> world;
    std::vector<Step> steps;
    std::vector<int> blocks, entities;
    std::map<std::string,int,std::less<>> items, emission;
    Cascade maps[2];
    Frame u{};
    Slice uniform;
    const SceneFrame* current = nullptr;
    int width=0,height=0,epoch=-1,worldClock=-1;
    bool info = false, first = true;
    double last = 0;
    std::int64_t shownTick=-1, shownBefore=0, shown=0;  // 애드온이 정한 시각 (camera.time): 받은 틱, 지난 틱의 것, 이번 것
    TexturePtr texture(int w,int h,VkFormat format=rgba,bool mip=false) {
        require(w>0 && h>0 && w<=device.maxTextureSide() && h<=device.maxTextureSide(),"Target exceeds device limit");
        int levels = 1;
        if (mip) for (int n=std::max(w,h); n>1; n>>=1) ++levels;
        return device.createTexture(format,w,h,format==VK_FORMAT_D32_SFLOAT ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,levels);
    }
    void image(const std::string& id,int w,int h,const void* data,SamplerInfo sampler,VkFormat format=rgba,const BufferPtr& staged={}) {
        auto& t=images[id];
        t=device.createTexture(format,w,h,0);
        if (staged) uploadStaged(device,*t,*staged);
        else device.upload(*t,data,w,h);
        device.sampler(t->sampler=sampler);
    }
    void materials(const Build& b) {
        if (states || !pack.materials.empty()) blocks.resize(65536);
        if (game) {
            const auto& r=game->registries;
            entities.resize(r.size("minecraft:entity_type"));
            std::unordered_map<std::string,std::vector<const Material*>> byId;
            for (auto& m : pack.materials) {
                const std::string reg = m.kind=="block"?"minecraft:block":m.kind=="item"?"minecraft:item":"minecraft:entity_type";
                auto put = [&](const std::string& name,int id) {
                    if (m.kind=="block") byId[name].push_back(&m);
                    else if (m.kind=="item") items[name]=m.number;
                    else if (id>=0 && id<int(entities.size())) entities[id]=m.number;
                };
                if (m.id.front()!='#') put(m.id,m.kind=="entity"?r.id(reg,m.id):-1);
                else if (const auto* ids=r.tag(reg,m.id.substr(1))) for (int id:*ids) put(r.name(reg,id),id);
            }
            for (auto& type:game->blocks.types) {
                auto it=byId.find(type.name);
                if (it!=byId.end()) for (auto rule:it->second) {
                    int end=std::min(int(blocks.size()),type.firstState+type.states);
                    for (int state=type.firstState;state<end;++state) {
                        if (!rule->states.empty()) {
                            if (state>=int(b.properties.size())) continue;
                            auto [pos,n]=b.properties[state];
                            if (!rule->matches(type.name,std::string_view(b.table).substr(pos,n),true)) continue;
                        }
                        blocks[state]=rule->number;
                    }
                }
                auto level=game->blocks[type.defaultState].lightEmission;
                if (level) emission[type.name]=level;
            }
        }
        if (states) image("StateMaterials",256,256,blocks.data(),nearest);
    }
    void bindInputs(RenderPass& pass, const Files& inputs, bool writingInfo=false) {
        pass.setUniform("Frame",uniform);
        for (const auto& [name,id]:inputs) {
            if (id=="lightmap") pass.setTexture(name,current->lightmap,linear);
            else if (writingInfo && (id=="light" || id=="material" || id=="normals")) pass.setTexture(name,*images.at("StateMaterials"),nearest);
            else if (auto it=buffers.find(id); it!=buffers.end()) pass.setTexture(name,*it->second.front,it->second.front->sampler);
            else {
                const auto& t=*images.at(id);
                pass.setTexture(name,t,t.sampler);
            }
        }
    }
    void object(RenderPass& pass,int id) {
        const int data[4]{id};
        pass.setUniform("ObjectId",device.transient(data,sizeof data));
    }
    void geometry(const SceneFrame& f, RenderPass& pass, bool casting,int cascade=0) {
        const auto& shadow=pack.shadow;
        const auto& group=casting?cast:meta;
        pass.setUniform("Frame",uniform),pass.setUniform("Globals",f.gfx.globals);
        if (!casting) pass.setTexture("SceneDepth",*buffers.at("opaqueDepth").front,nearest);
        pass.setTexture("StateMaterials",*images.at("StateMaterials"),nearest);
        pass.setTexture("Sampler0",f.blocks,{true,true,false,false,f.options.anisotropy(),1000});
        if (!casting || shadow.terrain) {
            auto& solid=group.solid;
            auto& cut=group.cutout;
            if (!casting) {
                for (auto name:{"solid","cutout"}) if (auto it=pack.world.find(name);it!=pack.world.end()) bindInputs(pass,it->second.inputs,true);
                f.terrain.drawView(pass,Terrain::View::Main,solid,cut);
            } else {
                f.terrain.drawView(pass,cascade?Terrain::View::Outer:Terrain::View::Secondary,solid,cut);
                if (shadow.translucent) f.terrain.drawLayer(pass,2,group.translucent);
            }
        }
        if (casting && !shadow.entities) return;
        f.features.visitModels([&](const RenderType& type,float,const Slice& v,const Slice& indices,int n,int id) {
            if (!type.texture || (type.vertexSize!=36 && type.vertexSize!=28)) return;
            pass.setPipeline(type.vertexSize==36?group.model:group.block);
            object(pass,id<0?-1-id:id);
            pass.setTexture("Sampler0",*type.texture,nearest);
            pass.setVertexBuffer(0,v), pass.setIndexBuffer(indices), pass.drawIndexed(n);
        });
    }
    void run(const SceneFrame& f,Pass::Stage stage) {
        for (auto& step:steps) if (step.stage==stage) {
            int index=0;
            for (auto& id:step.draw.outputs) {
                auto& t=buffers.at(id);
                if (step.blend) device.copy(*t.front,*t.back);
                else step.attachments[index].clear=Float4{};
                step.attachments[index++].texture=t.backView ? t.backView.get() : t.back.get();
            }
            {
                RenderPass pass(device,step.attachments);
                pass.setPipeline(step.draw.pipeline);
                bindInputs(pass,step.draw.inputs);
                pass.draw(3);
            }
            for (auto& id:step.draw.outputs) {
                auto& t=buffers.at(id);
                t.flip();
                if (t.front->mips>1) device.mipmaps(*t.front);
                if (id=="color") device.copy(*t.front,f.color);
            }
        }
    }

public:
    Runtime(RenderContext& ctx, Build b, const Game* g)
        : device(ctx.device),game(g),pack(std::move(b.pack)),expressions(std::move(b.expressions)) {
        info=reads(pack,"normals") || reads(pack,"light") || reads(pack,"material");
        programs=!pack.world.empty();
        states=info || pack.shadow.enabled || pack.world.count("solid") || pack.world.count("cutout") || pack.world.count("translucent") || pack.world.count("water");
        sorted=pack.world.count("translucent") || pack.world.count("water") || pack.world.count("weather") || pack.world.count("clouds") || pack.world.count("particles") ||
               pack.world.count("entities") || pack.world.count("items") || pack.world.count("blockEntities");
        splitHand=pack.world.count("hand") || pack.world.count("handTranslucent");
        for (auto& [key,w]:pack.world) if (key.find("Translucent")!=key.npos) sorted=true;
        customSky=pack.world.count("sky")!=0;
        const bool closes=std::any_of(pack.passes.begin(),pack.passes.end(),[](auto& p){return p.stage==Pass::Final;});
        late=programs && closes && !reads(pack,"color");
        foregroundRadius=.35f;
        separate=info || programs || reads(pack,"opaqueDepth") || reads(pack,"translucentDepth") || std::any_of(pack.passes.begin(),pack.passes.end(),[](auto& p){return p.stage==Pass::Before;});
        materials(b);
        if (game) {
            auto& registry=game->registries;
            if (auto type=registry.value("minecraft:dimension_type",game->world.dimension().type))
                worldClock=registry.id("minecraft:world_clock",type->string("default_clock"));
            for (auto& [id,node]:expressions.biomes)
                expressions.nodes[node].value.fill(float(registry.id("minecraft:worldgen/biome",id)));
        }
        auto& shadow=pack.shadow;
        if (shadow.enabled) for (int i=0;i<shadow.cascades;i++) {
            maps[i].depth=texture(shadow.resolution,shadow.resolution,VK_FORMAT_D32_SFLOAT);
            if (shadow.color) maps[i].color=texture(shadow.resolution,shadow.resolution);
            if (shadow.auxiliary) maps[i].auxiliary=texture(shadow.resolution,shadow.resolution);
        }
        auto group=[&](Geometry& result,std::string prefix,bool casting) {
            if (!casting || shadow.terrain) {
                result.solid=b.get(prefix+"solid_terrain_multidraw");
                result.cutout=b.get(prefix+"cutout_terrain_multidraw");
                if (casting && shadow.translucent) result.translucent=b.get(prefix+"translucent_terrain_multidraw");
            }
            if (!casting || shadow.entities) {
                result.model=b.get(prefix+"entity_cutout");
                result.block=b.get(prefix+"cutout_block");
            }
        };
        if (shadow.enabled) group(cast,"cast/",true);
        if (info) group(meta,"data/",false);
        images["shadow"]=maps[0].depth;
        images["farShadow"]=maps[shadow.cascades-1].depth;
        images["shadowColor"]=maps[0].color;
        images["farShadowColor"]=maps[shadow.cascades-1].color;
        for (auto& map:maps) if (map.depth) map.depth->sampler=nearest;
        std::uint32_t black=0, white=~0u;
        if (!shadow.enabled) {  // 그림자 단계가 없는 월드에서도 같은 셰이더를 쓸 수 있게: 어디든 해가 닿는다
            image("shadow",1,1,&black,nearest), images["farShadow"]=images["shadow"];
            u.shadowClip=Mat4().scale(0,0,0),u.shadowClip.m[14]=1,u.farShadowClip=u.shadowClip;
        }
        if (!shadow.color || !shadow.enabled) image("shadowColor",1,1,&white,nearest),images["farShadowColor"]=images["shadowColor"];
        if (shadow.enabled && shadow.auxiliary) {
            images["shadowExtra"]=maps[0].auxiliary;
            images["farShadowExtra"]=maps[shadow.cascades-1].auxiliary;
        } else images["shadowExtra"]=images["shadowColor"],images["farShadowExtra"]=images["farShadowColor"];
        if (reads(pack,"noise")) {
            if (!b.staged.count("noise")) noisePixels(b.noise,pack.noiseSize);
            image("noise",pack.noiseSize,pack.noiseSize,b.noise.data(),{false,false,true,true,1,0},rgba,b.staged["noise"]);
        }
        for (auto& [name,p]:pack.images) image(name,p.image.width,p.image.height,p.image.rgba.data(),p.sampler,p.format,b.staged[name]);
        pack.files.clear(),pack.materials.clear(),pack.options.clear(),pack.profiles.clear();
        for (auto& [id,t]:pack.images) std::vector<std::uint8_t>().swap(t.image.rgba);
        device.sampler(nearest), device.sampler(linear), device.sampler({true,true}), device.sampler({});
        int i=0;
        for (auto& p:pack.passes) {
            steps.push_back({p.stage,{b.get("pass"+std::to_string(i++)),p.inputs,p.outputs},{},p.blend!="replace"});
            steps.back().attachments.resize(p.outputs.size());
            if (p.stage==Pass::Before) separate=true;
        }
        for (auto& program:b.programs) {
            auto slash=program.key.find('/');
            auto name=program.key.substr(0,slash);
            if (name!="translucent" && !pack.world.count(name)) continue;
            Draw d{program.pipeline,{},{}};
            if (auto w=pack.world.find(name);w!=pack.world.end()) d.inputs=w->second.inputs,d.outputs=w->second.outputs;
            if (name=="translucent" && pack.world.count("water")) {
                auto& water=pack.world.at("water");
                d.inputs.insert(water.inputs.begin(),water.inputs.end());
                if (d.outputs.empty()) d.outputs=water.outputs;
            }
            for (auto& [key,src]:d.inputs) require(std::find(d.outputs.begin(),d.outputs.end(),src)==d.outputs.end(),"World feedback: "+src);
            auto base=slash==std::string::npos?"":program.key.substr(slash+1);
            if (base=="crumbling") d.outputs.clear();
            if (base.find("terrain_multidraw")!=base.npos) base.clear();
            world[name][base]=std::move(d);
        }
    }
    void resize(int w,int h) override {
        if (width==w && height==h) return;
        pack.budget(w,h);
        width=w,height=h,first=true;
        auto make=[&](const std::string& id,int x,int y,VkFormat format,bool pair,bool mip=false) {
            auto& t=buffers[id];
            t.front=texture(x,y,format,mip);
            if (pair) t.back=texture(x,y,format,mip);
            if (mip) t.frontView=device.mipView(t.front,0);
            if (mip && pair) t.backView=device.mipView(t.back,0);
            t.front->sampler=format==VK_FORMAT_D32_SFLOAT || format==VK_FORMAT_R32_SFLOAT || format==VK_FORMAT_R32_UINT ? nearest : SamplerInfo{true,true};
            if (pair) t.back->sampler=t.front->sampler;
            if (format==VK_FORMAT_D32_SFLOAT) device.clearDepth(*t.front,0);
            else device.clear(*t.front,0,0,0,0);
        };
        make("color",w,h,rgba,true);
        for (std::string id:{"depth","opaqueDepth","translucentDepth"}) if (reads(pack,id) || (info && id=="opaqueDepth")) make(id,w,h,VK_FORMAT_D32_SFLOAT,false);
        if (info) {
            make("normals",w,h,rgba,false),make("light",w,h,rgba,false),make("material",w,h,VK_FORMAT_R32_SFLOAT,false);
        }
        for (auto& [name,t]:pack.targets) {
            auto [x,y]=t.size.pixels(w,h);
            const bool pair=std::any_of(steps.begin(),steps.end(),[&](const Step& step){
                return std::find(step.draw.outputs.begin(),step.draw.outputs.end(),name)!=step.draw.outputs.end();
            });
            make(name,x,y,t.format,pair,t.mip);
        }
    }
    int material(std::string_view kind,int id,std::string_view name) const override {
        if (kind=="item") {
            auto i=items.find(name);
            return i==items.end()?0:i->second;
        }
        auto& table=kind=="block"?blocks:entities;
        return unsigned(id)<table.size()?table[id]:0;
    }
    bool owns(std::string_view kind,std::string_view name) const override {
        auto group=world.find(kind);
        return group!=world.end() && group->second.count(name);
    }
    bool bind(RenderPass& pass,std::string_view kind,std::string_view name,int id) override {
        auto group=world.find(kind);
        if (group==world.end()) return false;
        auto it=name.empty()?group->second.begin():group->second.find(name);
        if (it==group->second.end()) return false;
        const auto& d=it->second;
        const Texture* extra[7]{};
        int count=0;
        for (auto& output:d.outputs) {
            auto& t=buffers.at(output);
            extra[count++]=t.frontView?t.frontView.get():t.front.get();
        }
        pass.setPipeline(d.pipeline,extra,count);
        bindInputs(pass,d.inputs);
        if (name.empty()) pass.setTexture("StateMaterials",*images.at("StateMaterials"),nearest);
        else object(pass,id);
        pass.setTexture("SceneLight",current->lightmap,linear);
        return true;
    }
    bool prepare(const SceneFrame& f) override {
        current=&f;
        const bool reset=first || epoch!=f.epoch;
        const auto previous=u;
        u.projection=f.camera.projection,u.view=f.camera.view;
        u.inverseProjection=inverse(u.projection),u.inverseView=inverse(u.view);
        for (int i=0;i<3;i++) {
            double p=f.camera.position[i], hi=std::floor(p/1024)*1024;
            u.cameraBlock[i]=float(hi),u.cameraOffset[i]=float(p-hi);
        }
        const auto& old=reset?u:previous;
        u.previousProjection=old.projection,u.previousView=old.view;
        u.inversePreviousProjection=old.inverseProjection,u.inversePreviousView=old.inverseView;
        u.previousBlock=old.cameraBlock,u.previousOffset=old.cameraOffset;
        const float spin=pack.shadow.rotation*kDegToRad;
        auto body=[&](float a){return Float4{-std::sin(a),std::cos(a)*std::cos(spin),std::cos(a)*std::sin(spin),a};};
        u.sun=body(f.sky?f.sky->sunAngle:0),u.moon=body(f.sky?f.sky->moonAngle:kPi);
        u.fogColor=f.fog.color,u.fogRange={f.fog.start,f.fog.end,f.fog.renderStart,f.fog.renderEnd};
        u.weather={f.sky?1-f.sky->rainBrightness:0,f.thunder,float(f.sky?f.sky->moonPhase:0),float(f.fluid)};
        if (f.sky) u.sky={f.sky->color[0],f.sky->color[1],f.sky->color[2],float(f.skyLight)/15};
        else u.sky={};
        u.screen={float(width),float(height),1.f/width,1.f/height};
        u.time={float(f.seconds),0,reset?0:previous.time[2]+1,reset?0:float(f.seconds-last)};
        u.player={1,20,0,0};
        u.settings={float(f.options.textureFiltering==1),float(pack.noiseSize),0,1};
        u.eye={0,float(f.skyLight),.5f,.5f};
        u.time[1]=std::fmod(u.sun[3]/(2*kPi)*24000+30000,24000.f);
        if (game && game->world.dimension().type>=0) {
            auto& g=*game;
            if (auto me=g.entities.find(g.playerId)) {
                float maximum=std::max(1.f,float(me->attribute("minecraft:max_health",20)));
                u.player={std::clamp(g.health/maximum,0.f,1.f),maximum,0,0};
            }
            auto dim=packDimension(g);
            u.cameraBlock[3]=dim=="minecraft:the_nether"?-1.f:dim=="minecraft:the_end"?1.f:dim=="minecraft:overworld"?0.f:2.f;
            if (const auto& own=g.tweaks.time; own && worldClock>=0) {  // 틱마다 뛰는 값이라 지난 것에서 이어 준다. 멈춰 둔 시각은 멈춰 있다. 한꺼번에 크게 옮기면 해처럼 바로 넘어간다 (Environment::get)
                if (const bool fresh=shownTick<0; fresh || shownTick!=g.clocks.gameTime) shownBefore=fresh?*own:shown, shownTick=g.clocks.gameTime;
                shown=*own;
                const double moved=std::remainder(double(shown-shownBefore),24000.);
                u.time[1]=float(std::fmod(double(shown%24000)+24000-(std::abs(moved)<6000?moved*(1-f.partial):0),24000.));
            } else {
                shownTick=-1;
                if (worldClock>=0) u.time[1]=float(g.clocks.total(worldClock)%24000)+f.partial;
            }
            u.sky[3]=f.brightness;
            u.weather[0]=g.weather.seen(g.tweaks).rainLevel();
            u.effects={g.sight.has(Sight::Effect::Blindness)?1.f:0.f,g.sight.blend(Sight::Effect::Darkness,f.partial),g.sight.nightVision(f.partial),0};
            if (f.interaction) for (int i:{0,1}) {
                auto it=emission.find(f.interaction->inventory.hand(i).item);
                if (it!=emission.end()) u.effects[3]=std::max(u.effects[3],float(it->second));
            }
            auto& p=f.camera.position;
            int x=mth::floor(p[0]),y=mth::floor(p[1]),z=mth::floor(p[2]);
            u.eye[0]=float(g.world.blockLight(x,y,z));
            u.settings[2]=float(g.world.biome(x,y,z));
            if (auto n=g.registries.value("minecraft:worldgen/biome",int(u.settings[2])))
                u.eye[2]=float(n->number("temperature",.5)),u.eye[3]=float(n->number("downfall",.5));
        }
        u.settings[3]=u.eye[3]<=0?0.f:u.eye[2]<.15f?2.f:1.f;
        if (pack.shadow.enabled) {
            auto& light=u.sun[1]>=u.moon[1]?u.sun:u.moon;
            int outer=pack.shadow.cascades-1;
            u.shadowClip=maps[0].place(f.camera.position,light,spin,pack.shadow.distance/(outer?3.f:1.f));
            u.shadowView=maps[0].camera.view,u.shadowProjection=maps[0].camera.projection;
            u.farShadowClip=outer?maps[1].place(f.camera.position,light,spin,pack.shadow.distance):u.shadowClip;
            view=&maps[outer].camera,inner=outer?&maps[0].camera:nullptr;
        }
        first=reset, epoch=f.epoch,last=f.seconds;
        expressions.evaluate(u,reset);
        uniform=device.transient(&u,sizeof u);
        return true;
    }
    float shadowOpacity(int) const override { return 1; }
    const Texture& light(const SceneFrame& f) override { return f.lightmap; }
    void before(const SceneFrame& f) override {
        if (first) for (auto& [id,t]:buffers) {
            if (t.front->depth()) device.clearDepth(*t.front,0);
            else device.clear(*t.front,0,0,0,0);
        }
        for (auto& [name,t]:pack.targets) if (!t.keep || first) {
            const auto& c=t.fog?f.fog.color:t.clear;
            device.clear(*buffers.at(name).front,c[0],c[1],c[2],c[3]);
        }
        first=false;
        if (pack.shadow.enabled) for (int i=0;i<pack.shadow.cascades;i++) {
            auto& map=maps[i];
            auto draw=[&](RenderPass& pass) {
                pass.setUniform("ShadowView",device.transient(i?&u.farShadowClip:&u.shadowClip,sizeof(Mat4)));
                geometry(f,pass,true,i);
            };
            if (map.auxiliary) {
                RenderPass pass(device,{{map.color.get(),Float4{1,1,1,1}},{map.auxiliary.get(),Float4{}}},{map.depth.get(),0.f});
                draw(pass);
            } else if (map.color) {
                RenderPass pass(device,{{map.color.get(),Float4{1,1,1,1}}},{map.depth.get(),0.f});
                draw(pass);
            } else {
                RenderPass pass(device,{},{map.depth.get(),0.f});
                draw(pass);
            }
        }
        run(f,Pass::Prepare);
    }
    void after(const SceneFrame& f) override {
        capture(f);
        if (auto it=buffers.find("opaqueDepth");it!=buffers.end()) device.copy(f.depth,*it->second.front);
        if (auto it=buffers.find("translucentDepth");it!=buffers.end()) device.copy(f.depth,*it->second.front);
        if (info) {
            RenderPass pass(device,{{buffers.at("normals").front.get(),Float4{.5f,1,.5f,1}},{buffers.at("light").front.get(),Float4{}},
                {buffers.at("material").front.get(),Float4{}}},{&f.depth,{}});
            geometry(f,pass,false);
        }
        run(f,Pass::Before);
    }
    void capture(const SceneFrame& f) {
        device.copy(f.color,*buffers.at("color").front);
        if (auto it=buffers.find("depth");it!=buffers.end()) device.copy(f.depth,*it->second.front);
        for (auto& [id,t]:pack.targets) if (t.mip) device.mipmaps(*buffers.at(id).front);
    }
    void translucent(const SceneFrame& f) override {
        if (programs || std::any_of(steps.begin(),steps.end(),[](const Step& s){return s.stage==Pass::After;})) capture(f);  // 읽을 것이 없으면 finish 가 덮는다
        if (auto it=buffers.find("translucentDepth");it!=buffers.end()) device.copy(f.depth,*it->second.front);
        run(f,Pass::After);
    }
    void finish(const SceneFrame& f) override {
        capture(f);
        run(f,Pass::Final);
    }
};
}
void Build::finish(gpu::Device& device) {
    // 검사와 컴파일에만 쓰던 문자열은 작업 스레드가 정리한다.
    for (auto& program:programs) program.source={};
    pack.files.clear(),pack.paths.clear(),pack.defines.clear();
    pack.options.clear(),pack.profiles.clear();
    auto stage=[&](const std::string& name,auto& pixels) {
        auto bytes=pixels.size()*sizeof(pixels.front());
        if (bytes<(128u<<10)) return;
        staged[name]=gpu::stagePixels(device,pixels.data(),bytes);
        std::decay_t<decltype(pixels)>().swap(pixels);
    };
    stage("noise",noise);
    for (auto& [name,p]:pack.images) stage(name,p.image.rgba);
}
void Build::readStates(const fs::path& data) {
    if (reads(pack,"noise")) noisePixels(noise,pack.noiseSize);
    if (std::none_of(pack.materials.begin(),pack.materials.end(),[](auto& m){return !m.states.empty();})) return;
    std::ifstream in(data/"block_states.tsv");
    require(bool(in),"Missing block state table");
    // 한꺼번에 넘기고 해제할 수 있도록 상태 문자열을 한 곳에 모은다.
    table.clear();
    properties.assign(65536,{});
    for (std::string line;std::getline(in,line);) {
        auto first=line.find('\t'),last=line.find('\t',first+1);
        if (last==line.npos) continue;
        auto id=std::stoul(line.substr(0,first));
        if (id>=properties.size()) continue;
        properties[id]={table.size(),line.size()-last-1};
        table.append(line,last+1,std::string::npos);
    }
}
std::unique_ptr<SceneLook> create(RenderContext& gfx,Build b,const Game* game) {
    if (!b.pack.lighting.empty()) return basic(gfx,b);
    return std::make_unique<Runtime>(gfx,std::move(b),game);
}
}  // namespace mc::addons::shaders
