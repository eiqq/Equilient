// 사용: build/verify_shaderpacks [--cpu]
#include "../addons/addons.h"
#include "../addons/shaders/pack.h"
#include "../addons/shaders/cache.h"
#include "../features.h"
#include "../game.h"
#include "../options.h"
#include "../option_screens.h"
#include "../pipeline_cache.h"
#include "../scene_look.h"
#include "../terrain.h"

#define NOMINMAX
#include <windows.h>
#include <cmath>
#include <chrono>
#include <fstream>
#include <thread>
#include <cstdio>

using namespace mc;
using namespace mc::addons::shaders;
namespace {
int passed=0,total=0;
void available() {require(!fs::exists("build/.playing") || fs::exists("build/.full"),"GPU reserved for play. Use --cpu.");}
const fs::path gameData=MC>=260400?"versions/26.4/data":"data";
void check(bool ok,const std::string& test) {
    total++,passed+=ok;
    if (!ok) std::printf("FAIL %s\n",test.c_str());
}
template<class F> void rejects(const std::string& test,F run) {
    try { run(); check(false,test); }
    catch (const std::exception& e) { check(*e.what()!=0,test); }
}
const fs::path examples="examples/shaders", out="build/shaders";
using Clock=std::chrono::steady_clock;
double ms(Clock::time_point start) { return std::chrono::duration<double,std::milli>(Clock::now()-start).count(); }

// 저장 방식 zip을 만들어 파일과 중앙 목록을 같이 검사한다.
std::vector<std::uint8_t> zip(const Files& files) {
    std::vector<std::uint8_t> bytes;
    auto put=[&](std::size_t n,int count=4) {
        while (count--) bytes.push_back(std::uint8_t(n)),n>>=8;
    };
    std::size_t begin=0;
    std::vector<std::size_t> offsets;
    for (int table:{0,1}) {
        int i=0;
        if (table) begin=bytes.size();
        for (auto& [path,body]:files) {
            std::uint32_t crc=~0u;
            for (unsigned char c:body) {
                crc^=c;
                for (int k=0;k<8;k++) crc=(crc>>1)^((crc&1)?0xedb88320u:0u);
            }
            if (table) put(0x02014b50),put(20,2);
            else offsets.push_back(bytes.size()),put(0x04034b50);
            put(20,2),put(0),put(0),put(std::uint32_t(~crc)),put(body.size()),put(body.size()),put(path.size(),2),put(0,2);
            if (table) put(0,10),put(offsets[i++]);
            bytes.insert(bytes.end(),path.begin(),path.end());
            if (!table) bytes.insert(bytes.end(),body.begin(),body.end());
        }
    }
    auto length=bytes.size()-begin;
    put(0x06054b50),put(0),put(files.size(),2),put(files.size(),2),put(length),put(begin),put(0,2);
    return bytes;
}
void archive(const char* name,const Files& files) {
    auto bytes=zip(files);
    std::ofstream file(out/name,std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    require(bool(file),name);
}
Spec allStages() {
    auto all=load(examples/"meadow",{},"minecraft:overworld");
    for (auto name:{"entities","blockEntities","hand","particles","items","weather","sky","clouds","translucent",
                    "entitiesTranslucent","itemsTranslucent","blockEntitiesTranslucent","particlesTranslucent","handTranslucent"}) all.world[name].vertex="breeze.glsl";
    all.targets["extra"]={};
    all.world.at("solid").outputs={"extra"};
    all.passes[0].inputs.insert({{"nrm","normals"},{"level","light"},{"idMap","material"}});
    all.shadow.translucent=all.shadow.color=all.shadow.auxiliary=true;
    all.files["tint"]="void shadowSurface(inout vec4 a,vec4 c,vec3 p,vec2 uv,int m){a=c;shadowExtra=vec4(p,1);}";
    all.shadow.surface="tint";
    return all;
}

Spec channels() {
    Spec s;
    s.computed={{"level","smooth(.25,.5)"},{"doubleLevel","level*2"}};
    s.noiseSize=32;
    s.images["table"]=slices(std::string({char(0),'\xff'}),1,1,2,false);
    for (int i=0;i<16;i++) s.targets["t"+std::to_string(i)]={};
    s.targets["t15"].size={0,2,3};
    s.targets["t14"].format=VK_FORMAT_R32_UINT;
    s.targets["t10"].mip=true;
    s.targets["t11"].keep=true;
    s.targets["t6"].format=VK_FORMAT_R32G32B32A32_SFLOAT;
    s.files["solid"]="void surface(inout Surface s){s.extra[6]=vec4(VALUE_level.x);}";
    s.world["solid"].surface="solid";
    s.world["solid"].outputs={"t0","t1","t2","t3","t4","t5","t6"};
    s.files["init"]=R"(void screen(vec2 uv) {
        int i=0;while(i<int(frame.screen.x)*10)++i;
        out0=vec4(i==4096 && abs(sampleVolume(layers,vec3(.5),2).r-.5)<.01 && textureSize(randomMap,0).x==32?VALUE_doubleLevel.x:0.);
    })";
    s.files["write"]=R"(void screen(vec2 uv) {
        out0=texture(extraMap,uv);
        out3=texture(seed,uv);
        out4=texture(history,uv)+vec4(.125);
        out7=uvec4(texture(z,uv).r==texture(z0,uv).r?23:0);
    })";
    s.files["update"]="void screen(vec2 uv){out0=texture(front,uv)+vec4(.25);}";
    s.files["check"]=R"(void screen(vec2 uv) {
        float red=texture(front,uv).r+texture(unwritten,uv).r;
        float green=textureLod(pyramid,uv,1.).r*float(texture(integerMap,uv).r==23u && texture(z2,uv).x>0.);
        out0=vec4(red,green,texture(history,uv).r,1.);
    })";
    s.passes={
        {Pass::Prepare,"","init","replace",{{"randomMap","noise"},{"layers","table"}},{"t15"}},
        {Pass::Before,"","write","replace",{{"extraMap","t6"},{"seed","t15"},{"z","depth"},{"z0","opaqueDepth"},{"history","t11"}},
            {"t7","t8","t9","t10","t11","t12","t13","t14"}},
        {Pass::After,"","update","replace",{{"front","t7"}},{"t7"}},
        {Pass::Final,"","check","replace",{{"front","t7"},{"unwritten","t8"},{"pyramid","t10"},{"integerMap","t14"},{"history","t11"},{"z2","translucentDepth"}},{"color"}}
    };
    return s;
}

Spec manifest(const std::string& rest,Values values={},std::string_view dim="minecraft:overworld",Files more={}) {
    more.insert({{"shader.json","{\"api\":1,\"name\":\"test\","+rest+"}"},{"x","void screen(vec2 uv){out0=vec4(1);}"},{"v","void vertex(inout Vertex v){}"}});
    return parse(std::move(more),values,dim);
}
void formatTests() {
    auto s=manifest(R"("settings":[{"type":"toggle","id":"A"},{"type":"slider","id":"B","min":-4,"max":8,"step":4,"default":4,"unit":"%","group":"Light"},
        {"type":"choice","id":"C","options":["one",{"en":"two","ko":"둘"}],"default":2}],
        "presets":[{"name":"low","settings":{"B":-4}},{"name":"high","settings":{"A":true,"B":8,"C":1}}],
        "materials":{"PLANT":["#leaves","fern"],"LAMP":"redstone_lamp[lit=true]","ITEM":"item torch","BEAST":["entity cow","entity #undead"]},
        "frame":[{"screen":"x"}])",{{"B",0}});
    check(s.options.size()==3 && s.options[1].display(2)=="4%" && s.options[1].initial==2 && s.options[1].group.en=="Light" && s.options[2].display(1)==(korean?"둘":"two") && s.options[2].initial==1,"settings");
    std::map<std::string,std::string> defines;
    for (auto& d:s.defines) defines[d.key]=d.value;
    check(defines==std::map<std::string,std::string>{{"A","0"},{"B","-4"},{"C","2"},{"PLANT","1"},{"LAMP","2"},{"ITEM","3"},{"BEAST","4"}},"settings and materials by name");
    check(s.materials.size()==6 && s.materials[0].number==1 && s.materials[0].id=="#minecraft:leaves" && s.materials[2].states==Files{{"lit","true"}} && s.materials[3].kind=="item" &&
          s.materials[5].kind=="entity" && s.materials[5].id=="#minecraft:undead","materials");
    Values v;
    check(s.profile(v)==-1,"no preset fits");
    s.use(v,1);
    check(v==Values{{"A",1},{"B",3},{"C",0}} && s.profile(v)==1,"preset");
    s.set(v,s.options[1],2);
    check(v==Values{{"A",1},{"C",0}} && s.profile(v)==-1,"defaults are not stored");

    // 한 프레임의 차례: 화면 단계는 바로 아래에 적힌 것을 그리기 앞에서 돈다
    const auto stages=[](const Spec& t) { std::string letters; for (auto& pass:t.passes) letters+="PBAF"[pass.stage]; return letters; };
    check(stages(manifest(R"("targets":{"t":{}},"frame":[{"screen":"x","writes":"t"},{"draw":["solid","cutout"],"vertex":"v"},{"screen":"x"},{"screen":"x"},"water",{"screen":"x"},"hand",{"screen":"x"}])"))=="PBBAF","where screen steps run");
    check(stages(manifest(R"("frame":["solid",{"screen":"x"}])"))=="F" && stages(manifest(R"("targets":{"t":{}},"frame":[{"screen":"x","writes":"t"},"solid"])"))=="P","first and last");
    check(manifest(R"("frame":[{"draw":["solid","cutout"],"vertex":"v"}])").world.size()==2,"one step for two");
    check(stages(manifest(R"("frame":[{"draw":["particles","glint","hand"],"vertex":"v"},{"screen":"x"},"particles","water"])"))=="B","the pack draws particles and the hand with the solid world, the game later");
    const std::string conditional=R"("settings":[{"type":"choice","id":"C","options":["a","b","c"]}],"frame":[{"shadow":512,"unless":{"dimension":["the_nether","the_end"]}},
        {"draw":"water","vertex":"v","when":{"C":[2,3]}},{"screen":"x","when":{"C":2,"dimension":"the_nether"}}])";
    const auto plain=manifest(conditional), nether=manifest(conditional,{{"C",1}},"minecraft:the_nether");
    check(plain.shadow.enabled && plain.world.empty() && plain.passes.empty(),"when and unless");
    check(!nether.shadow.enabled && nether.world.count("water") && nether.passes.size()==1,"conditions in another dimension");
    const auto renamed=parse({{"shader.json","{\"api\":1,\"name\":{\"ko\":\"이름\"},"+conditional+"}"},{"x",""},{"v",""}},{{"C",1}},"minecraft:world_nether","minecraft:the_nether");
    check(!renamed.shadow.enabled && renamed.passes.size()==1 && renamed.name.get()=="이름","a Nether with another name");
    check(manifest(R"("frame":[{"shadow":2048,"maps":2,"casts":["terrain","translucent"],"extra":true},{"screen":"x","reads":["color","shadowExtra"]}])").shadow.auxiliary,"shadow");
    for (auto bad:{R"("bogus":2,"frame":[{"screen":"x"}])",R"("frame":[])",R"("frame":[{"screen":"../x"}])",R"("frame":[{"screen":"x","reads":{"a":"no"}}])",R"("frame":[{"screen":"x","bad":1}])",
            R"("frame":["water","solid"])",R"("frame":["solid",{"screen":"x"},"cutout"])",R"("frame":["solid",{"shadow":512}])",R"("frame":[{"draw":"solid"}])",R"("frame":["lava"])",
            R"("frame":[{"draw":"solid","vertex":"v"},{"draw":"solid","vertex":"v"}])",R"("frame":[{"shadow":512,"maps":3}])",R"("frame":[{"shadow":512,"casts":["sky"]}])",
            R"("frame":[{"screen":"x","when":{"NO":1}}])",R"("frame":[{"screen":"x","writes":"no"}])",R"("targets":{"t":{"size":[0,10]}},"frame":["hand"])",
            R"("settings":[{"type":"slider","id":"a","min":0,"max":2,"step":0}],"frame":["hand"])",R"("settings":[{"type":"slider","id":"a","min":0,"max":5,"step":2}],"frame":["hand"])",
            R"("settings":[{"type":"choice","id":"a","options":["b","c"],"default":3}],"frame":["hand"])",R"("settings":[{"type":"toggle","id":"a"},{"type":"toggle","id":"a"}],"frame":["hand"])",
            R"("settings":[{"type":"toggle","id":"color"}],"frame":["hand"])",R"("materials":{"A":"stone[lit"},"frame":["hand"])",R"("materials":{"A":"item torch[lit=true]"},"frame":["hand"])",
            R"("materials":{"A":""},"frame":["hand"])",R"("frame":[{"screen":"x"},"solid"])",R"("frame":[{"screen":"x","when":{"dimension":[]}}])",R"("frame":[{"shadow":512,"casts":["translucent"]}])",
            R"("settings":[{"type":"toggle","id":"dimension"}],"frame":["hand"])",R"("values":{"a":"b"},"frame":["hand"])",R"("values":{"sun":"1"},"frame":["hand"])",R"("presets":[{"name":"p","settings":{"NO":1}}],"frame":["hand"])",R"("frame":[{"light":"x","palette":"x","surface":"x"},"hand"])"})
        rejects(bad,[&]{manifest(bad);});
    for (auto& [files,why]:std::vector<std::pair<Files,std::string>>{{{{"shaders/final.fsh","void main(){}"}},"shader.json"},{{{"shader.json",R"({"api":2,"name":"new","frame":[]})"}},"newer Equilient (api 2)"},
            {{{"shader.json",R"({"api":1,"name":"n","frame":["hand",{"screen":"gone"}]})"}},"frame step 2: Missing file: gone"}}) try { parse(files); check(false,why); }
        catch (const std::exception& e) { check(std::string(e.what()).find(why)!=std::string::npos,why+" / "+e.what()); }

    auto game=std::make_unique<Game>(gameData,nullptr);
    auto& d=const_cast<Dimension&>(game->world.dimension());
    d.name="test:map";
    game->skybox="end";
    check(packDimension(*game)=="minecraft:the_end","server End skybox");
    game->skybox="none",d.netherShade=true;
    check(packDimension(*game)=="minecraft:the_nether","server Nether type");
    game->skybox="overworld",d.netherShade=false;
    check(packDimension(*game)=="minecraft:overworld","server Overworld sky");
    game->skybox="none",d.type=-1;
    check(packDimension(*game)==d.name,"something else");
}

void screenTests() {
    auto game=std::make_unique<Game>(gameData,nullptr);
    auto home=out/"browser";
    fs::remove_all(home/"shaders");
    Settings old=std::move(settings);
    settings=Settings{};
    settings.init(home);
    settings.values.clear(),settings.selected="*",settings.save();
    const auto print=readFiles(examples/"print");
    archive("browser/shaders/print.zip",print);
    archive("browser/shaders/other.zip",{{"shaders/final.fsh","void main(){}"}});  // 다른 로더의 팩은 알아보지 못한다
    const auto spec=load(settings.folder/"print.zip",{},"minecraft:overworld");
    auto play=std::make_unique<Interaction>(*game,gameData);
    auto cwd=fs::current_path();
    if constexpr (MC>=260400) fs::current_path("versions/26.4");
    Options opts;
    fs::current_path(cwd);
    opts.extras["shaders"]=1;
    ScreenHost host{*game,*play,opts};
    std::int64_t clock=1000;
    host.millis=[&]{return clock;};
    std::unique_ptr<Screen> screen;
    host.open=[&](auto next){screen=std::move(next);};
    bool closed=false;
    OptionHooks hooks{};
    hooks.inGame=true;
    addons::enable({"shaders"});
    auto open=[&](bool key=false) {
        screen.reset();
        closed=false;
        for (auto* addon:addons::active()) if (std::string_view(addon->id)=="shaders")
            for (auto& row:addon->settings) if (row.kind==(key?addons::Setting::KeyRow:addons::Setting::ButtonRow) && row.open)
                row.open(host,home,[&]{closed=true;},&hooks);
        require(bool(screen),"Open shader packs");
        screen->layout(500,300);  // 판의 너비 200
    };
    auto wait=[&](int ms) { clock+=ms,screen->tick(); };
    auto press=[&](double x,double y,int button=1) { MousePress e{x,y,button,{0},false}; screen->pressed(e); return e; };
    auto click=[&](double x,double y,int button=1) { screen->released(press(x,y,button)); wait(0); };
    const auto row=[](int i) { return 36+36*i+18; };       // 팩의 줄: 끄기, 기본, other.zip, print.zip
    const auto field=[](int i) { return 36+24*i+12; };     // 설정의 줄: 프리셋, Color, AMOUNT, STOCK, Texture, GRAIN
    const auto& values=settings.values["print.zip"];
    open();
    click(100,row(2)),wait(1000);
    check(settings.selected=="*","a pack of another loader cannot be chosen");
    auto revision=settings.revision;
    click(100,row(3)),wait(100);
    check(settings.selected=="print.zip" && settings.revision==revision,"waits a moment before compiling");
    wait(200),wait(1000);
    check(settings.revision==revision+1 && opts.extra("shaders"),"choosing applies by itself, once");
    click(50,260);
    click(100,field(5)),wait(300);
    check(values==Values{{"GRAIN",0}} && spec.profile(values)==-1 && settings.revision==revision+2,"toggle");
    click(100,field(0)),wait(300);
    check(values.empty() && spec.profile(values)==0,"preset from custom starts with the first");
    click(100,field(0)),wait(300);
    check(values==Values{{"AMOUNT",9},{"STOCK",1},{"GRAIN",0}} && spec.profile(values)==1,"next preset");
    click(100,field(3)),wait(300);
    check(values.at("STOCK")==2 && spec.profile(values)==-1,"choice");
    revision=settings.revision;
    auto held=press(20,field(2));
    for (double x:{60.,120.,190.}) held.x=x,screen->dragged(held,1,0),wait(20);
    check(values.at("AMOUNT")==20 && settings.revision==revision,"slider while dragging");
    screen->released(held),wait(300);
    check(settings.revision==revision+1,"slider applies when it rests");
    click(50,284),wait(300);
    check(values.empty(),"reset");
    screen->key({43,9}),screen->key({80,1073741904}),wait(300);  // Tab 으로 들어가면 마지막에 만진 줄(AMOUNT)이고, 슬라이더는 바로 좌우 키를 받는다
    check(values.size()==1 && values.count("AMOUNT"),"slider with the keyboard");
    press(100,field(5),3),click(50,284),wait(300);
    check(values.empty(),"a right click changes nothing and holds nothing");
    click(150,284);
    check(!closed,"back to the list");
    click(100,row(0)),wait(300);
    check(!opts.extra("shaders") && settings.selected=="print.zip","off keeps the pack for the key");
    revision=settings.revision;
    click(100,row(1)),click(100,284);
    check(closed && settings.selected=="*" && opts.extra("shaders") && settings.revision==revision+1,"closing applies at once");
    open();
    click(100,row(1));
    screen->key({82,1073741906}),screen->key({81,1073741905}),screen->key({81,1073741905});
    check(settings.selected=="print.zip","arrow keys skip what cannot be used");
    screen->key({41,27});
    check(closed,"Escape");
    open(true);
    archive("meadow.zip",readFiles(examples/"meadow"));
    screen->filesDropped({(out/"meadow.zip").u8string(),(home/"shaders/other.zip").u8string(),(out/"meadow.zip").u8string()});
    check(fs::exists(settings.folder/"meadow.zip") && std::distance(fs::directory_iterator(settings.folder),fs::directory_iterator{})==3,"dropped files");
    fs::remove(settings.folder/"meadow.zip"),wait(1500),click(100,row(3)),wait(300);
    check(settings.selected=="print.zip","the list follows the folder");
    screen.reset();
    settings=std::move(old);
    addons::enable({});
}

void cacheTests(const ShaderCompiler& compiler) {
    auto root=out/"cache-test";
    Cache cache(root);
    auto b=prepare(load(examples/"print",{},"minecraft:overworld"));
    auto& first=b.programs.front();
    std::string header;
    for (auto& d:first.info.defines) header+=d.key+'\0'+d.value+'\0';
    auto& source=first.source.sources[1].at(first.info.name);
    std::string extra="\n//different";
    for (auto& suffix:{std::string(),extra}) fs::remove(root/(cache.key("1"+header+'\0'+source+suffix)+".bin"));
    check(b.compile(compiler).empty() && cache.misses>0,"cache cold compile");
    auto old=cache.hits;
    check(b.compile(compiler).empty() && cache.hits>old,"SPIR-V cache hit");
    auto path=root/(cache.key("0"+header+'\0'+first.source.sources[0].at(first.info.name))+".bin");
    auto misses=cache.misses;
    std::ofstream(path,std::ios::binary|std::ios::trunc)<<"damaged";
    check(b.compile(compiler).empty() && cache.misses>misses && fs::file_size(path)>128,"damaged shader repaired");
    auto change=cache.misses;
    source+=extra;
    check(b.compile(compiler).empty() && cache.misses>change,"final source cache invalidation");
    Cache tiny(root/"small");
    for (auto label:{"a","b","c"}) fs::remove(tiny.directory/(tiny.key(label)+".bin"));
    tiny.limit=600;
    auto a=tiny.key("a"),z=tiny.key("b"),q=tiny.key("c");
    std::vector<std::uint8_t> data(128,42);
    tiny.write(a,data);
    tiny.write(z,data);
    tiny.write(z,data);
    check(tiny.stored==512 && tiny.read(a)==data,"cache replacement counts once");
    tiny.write(q,data);
    check(tiny.read(a).empty() && tiny.read(z)==data && tiny.read(q)==data && tiny.stored<=tiny.limit,"oldest eviction and size limit");
    std::ofstream(tiny.directory/(q+".bin"),std::ios::binary|std::ios::app)<<"!";
    check(tiny.read(q).empty(),"checksum mismatch");
}

void tests(const ShaderCompiler& compiler) {
    formatTests();
    screenTests();
    cacheTests(compiler);
    auto embedded=builtin(), disk=readFiles(examples/"basic");
    check(embedded==disk,"embedded files");
    for (auto path:{"","../out","c:/out","a//b","/abs","x/..","x\\y",".","name."}) rejects(path,[&]{safePath(path);});
    auto test=[&](std::string json,std::string source="void screen(vec2 uv){out0=vec4(1);}") {
        return prepare(parse({{"shader.json",std::move(json)},{"x",std::move(source)}}));
    };
    rejects("json",[&]{test("{");});
    rejects("archive",[]{Pack::fromZip({1,2,3},true);});
    rejects("excess targets",[&]{test(R"({"api":1,"name":"big","targets":{"a":{"format":"rgba16f","size":[8192,8192]}},"frame":["hand"]})");});
    const std::string simple=R"({"api":1,"name":"test","frame":[{"screen":"x"}]})";
    rejects("unbounded for",[&]{test(simple,"void screen(vec2 u){for(;;){}}");});
    rejects("unbounded while",[&]{test(simple,"void screen(vec2 u){while(true){}}");});
    rejects("bad volume length",[]{slices("xyz",2,2,2,false);});
    rejects("nonfinite volume",[]{slices(std::string(6,'\xff'),1,1,1,true);});
    rejects("value cycle",[]{Expressions{}.compile({{"a","b*2"},{"b","a"}});});
    rejects("missing field",[]{Expressions{}.compile({{"a","misspelled.x"}});});
    rejects("bad matrix",[]{Expressions{}.compile({{"a","projection.4.0"}});});
    rejects("wrong arity",[]{Expressions{}.compile({{"a","sin(1,2)"}});});
    rejects("world feedback",[]{auto s=channels();s.world["solid"].inputs["bad"]="t0";prepare(std::move(s));});
    rejects("missing texture",[]{auto s=channels();s.passes[0].inputs["bad"]="missing";prepare(std::move(s));});
    rejects("integer mipmaps",[]{auto s=channels();s.targets["t14"].mip=true;prepare(std::move(s));});
    rejects("incompatible size",[]{auto s=channels();s.targets["t9"].size.scale=.25f;prepare(std::move(s));});
    rejects("too many targets",[]{auto s=channels();s.targets["t16"]={};prepare(std::move(s));});
    rejects("duplicate attachment",[]{auto s=channels();s.passes[1].outputs[0]="t10";prepare(std::move(s));});
    Expressions plan;
    plan.compile({{"a","smooth(b,1,2)"},{"b","time.z==1 || time.z==2 ? 1 : 0"},{"c","vec3(sin(pi/2),screen.x,projection.1.1)"},{"d","1/0"}});
    Frame frame{};
    frame.time[3]=1;
    frame.screen[0]=960;
    plan.evaluate(frame,true);
    check(frame.values[0][0]==0 && frame.values[2][0]>.99f && frame.values[2][1]==960 && frame.values[2][2]==1 && !frame.values[3][0],"computed vectors and matrices");
    frame.time[2]=1;
    plan.evaluate(frame,false);
    check(std::abs(frame.values[0][0]-.63212f)<.0001f,"computed rise");
    frame.time[2]=3;
    plan.evaluate(frame,false);
    check(std::abs(frame.values[0][0]-.3834f)<.0001f,"computed fall");
    for (bool pulled:{false,true}) {
        auto multi=prepare(channels(),pulled);
        auto issues=multi.compile(compiler);
        check(issues.empty(),"eight outputs "+issues);
    }
    rejects("reserved binding",[&]{test(simple,"layout(set=3) uniform sampler2D sampler1;");});
    archive("traversal.zip",{{"../outside","no"}});
    rejects("zip traversal",[]{readFiles(out/"traversal.zip");});
    auto print=readFiles(examples/"print");
    archive("valid.zip",print);
    check(readFiles(out/"valid.zip")==print,"stored zip");
    Files folder,mixed{{"readme.txt","hi"}};
    for (auto& [name,data]:print) folder["Fine Print/"+name]=mixed["Fine Print/"+name]=data;
    archive("folder.zip",folder),archive("mixed.zip",mixed);
    check(readFiles(out/"folder.zip")==print && readFiles(out/"mixed.zip")==mixed,"zip of the folder itself");
    archive("invalid.zip",{{"shader.json",simple},{"x","void screen(vec2 uv){out0=typo;}"}});
    auto size=zip(print);
    size[size.size()-12]=255,size[size.size()-11]=255;
    rejects("zip entry count",[&]{Pack::fromZip(std::move(size),true);});
    rejects("recursive",[&]{test(simple,"#include \"x\"");});
    rejects("traversal",[&]{test(simple,"#include \"../z\"");});
    auto broken=prepare(parse({{"shader.json",simple},{"x","#include \"sub/code.glsl\"\n"},{"sub/code.glsl","\n\nvoid screen(vec2 uv){out0=oops;}"}}));
    auto error=broken.compile(compiler);
    std::printf("expected diagnostic: %.300s\n",error.c_str());
    check(error.find("sub/code.glsl:3")!=error.npos,"line mapping");
    auto grade=load(examples/"print",{},"overworld");
    check(grade.profiles.size()==3 && grade.options.size()==3 && grade.passes.size()==2,"profiles");
    auto snow=load(examples/"print",grade.profiles.at(1).values,"overworld");
    check(snow.passes.size()==1 && snow.defines[0].value=="45" && snow.defines[1].value=="2","profile and condition");
    auto garden=load(examples/"meadow",{},"minecraft:overworld");
    check(garden.world.count("water") && garden.shadow.cascades==2,"world");
    check(load(examples/"meadow",{},"minecraft:the_nether").world.empty(),"dimension");
    check(garden.materials.at(4).matches("minecraft:redstone_lamp","lit=true",false) && !garden.materials[4].matches("minecraft:redstone_lamp","lit=false",false),"states");
    check(garden.materials[0].matches("minecraft:oak_leaves","",true) && !garden.materials[0].matches("minecraft:stone","",false),"tags");
    Settings state;
    state.init(out/"first");
    state.selected="test pack.zip",state.values[state.selected]={{"a",2}},state.values["b"]={{"a",3}},state.save();
    Settings restored,other;
    restored.init(out/"first"),other.init(out/"second");
    check(restored.selected==state.selected && state.values==restored.values && other.values.empty(),"instance settings");
    std::string tooMany;
    for (int i=0;i<33;i++) tooMany+=(i?",":"")+std::string(R"({"screen":"x"})");
    rejects("pass limit",[&]{test("{\"api\":1,\"name\":\"many\",\"frame\":["+tooMany+"]}");});
    for (auto name:{"basic","meadow","print","amber"}) for (bool pulled:{false,true}) {
        auto start=Clock::now();
        auto b=prepare(load(examples/name,{},"minecraft:overworld"),pulled);
        auto errors=b.compile(compiler);
        std::printf("%s %s %zu programs %.1f ms\n%s",name,pulled?"pulled":"direct",b.programs.size(),ms(start),errors.c_str());
        check(errors.empty(),name);
    }
    auto stages=parse({{"shader.json",R"({"api":1,"name":"Clear","frame":[{"draw":["handTranslucent","itemsTranslucent","blockEntitiesTranslucent","entitiesTranslucent","particlesTranslucent"],"vertex":"x"}]})"},
        {"x","void vertex(inout Vertex v){}"}});
    for (bool pulled:{false,true}) {
        auto built=prepare(stages,pulled);
        std::set<std::string> kinds;
        for (auto& p:built.programs) {
            auto slash=p.key.find('/');
            auto& info=gpu::PipelineInfo::get("minecraft:pipeline/"+p.key.substr(slash+1));
            require(info.targets[0].blend.blendEnable,"expected blended pipeline");
            kinds.insert(p.key.substr(0,slash));
        }
        check(kinds.size()==5 && built.compile(compiler).empty(),"translucent-only variants");
    }
    auto b=prepare(allStages());
    b.readStates("data");
    check(b.properties.size()==65536,"block property table");
    auto issues=b.compile(compiler);
    check(issues.empty(),"all stages "+issues);
}

struct Scene {
    gpu::Device& device;
    Resources resources{{}};
    RenderContext gfx;
    Registries registries{"data/registries.tsv",nullptr};
    Blocks blocks{"data/blocks.tsv"};
    mc::World world{registries,blocks};
    Mesher mesh{blocks,{},{},{},{},{}};
    Terrain terrain{gfx,world,mesh,1,1,{1,0,false}};
    Features features{device};
    Options options;
    Camera camera;
    SkyState sky;
    Sight::Fog fog{};
    gpu::TexturePtr color,depth,white,light;
    gpu::PipelinePtr plain;
    static inline int w=960,h=540;
    gpu::TexturePtr backgrounds[4];
    int lamp=blocks.defaultState("minecraft:glowstone");
    int grass=blocks.defaultState("minecraft:grass_block"),leaves=blocks.defaultState("minecraft:oak_leaves");
    int river=blocks.defaultState("minecraft:water"),wood=blocks.defaultState("minecraft:oak_log");
    struct Point { float x,y,z; unsigned color; float u,v; unsigned overlay,light,normal; };
    std::vector<Point> vertices;
    void box(float x,float y,float z,float dx,float dy,float dz,unsigned c) {
        auto face=[&](int a,int b,int d,int e,float shade) {
            unsigned rgb=0xff000000u;
            for (int i=0;i<3;i++) rgb|=unsigned(float((c>>(i*8))&255)*shade)<<(i*8);
            int k=0;
            for (int j:{a,b,d,e}) {
                vertices.push_back({x+dx*(j&1),y+dy*((j>>1)&1),z+dz*((j>>2)&1),rgb,k==1 || k==2?1.f:0.f,k<2?1.f:0.f,0,0xf00020u,0});
                ++k;
            }
        };
        face(4,5,7,6,.85f);face(1,0,2,3,.8f);face(0,4,6,2,.72f);face(5,1,3,7,.7f);face(6,7,3,2,1);face(0,1,5,4,.6f);
    }
    Scene(gpu::Device& d,const ShaderCompiler& compiler):device(d),gfx(d,compiler,resources) {
        options.extras["shaders"]=1;
        color=d.createTexture(VK_FORMAT_R8G8B8A8_UNORM,w,h,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        depth=d.createTexture(VK_FORMAT_D32_SFLOAT,w,h,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        white=d.createTexture(VK_FORMAT_R8G8B8A8_UNORM,16,16,0);
        light=d.createTexture(VK_FORMAT_R8G8B8A8_UNORM,16,16,0);
        std::uint32_t pixels[256];
        for (int i=0;i<256;i++) pixels[i]=0xff000000u+0x010101u*(192+((i*i*17+i*7+5)%64));
        d.upload(*white,pixels,16,16);
        for (int i=0;i<4;i++) {
            backgrounds[i]=d.createTexture(VK_FORMAT_R8G8B8A8_UNORM,w,h,0);
            std::vector<unsigned> skyPixels(w*h);
            constexpr int colors[][6]={{192,219,253,70,141,224},{35,42,64,9,12,30},{255,169,100,74,94,160},{36,110,142,25,62,121}};
            for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
                auto& pixel=skyPixels[y*w+x];
                float f=std::clamp((y/float(h)-.64f)*2.7f+.045f*std::sin(x*.016f+y*.03f),0.f,1.f);
                pixel=0xff000000;
                for(int c=0;c<3;c++) pixel|=unsigned(colors[i][c]*(1-f)+colors[i][c+3]*f)<<(8*c);
            }
            d.upload(*backgrounds[i],skyPixels.data(),w,h);
        }
        for (int i=0;i<256;i++) pixels[i]=0xff000000u+0x010101u*unsigned(30+15*std::max(i%16,i/16));
        d.upload(*light,pixels,16,16);
        auto info=gpu::PipelineInfo::get("minecraft:pipeline/entity_cutout");
        ShaderFiles shaders;
        shaders.sources[0][info.vertexShader]=R"(#version 450
layout(location=0)in vec3 Position;layout(location=1)in vec4 Color;layout(location=2)in vec2 UV0;
layout(location=1)out vec2 tc;
layout(std140)uniform Projection{mat4 clip;};layout(location=0)out vec4 c;
void main(){gl_Position=clip*vec4(Position,1);c=Color;tc=UV0;})";
        shaders.sources[1][info.fragmentShader]=R"(#version 450
layout(location=0)in vec4 c;layout(location=0)out vec4 o;
layout(location=1)in vec2 tc;uniform sampler2D Sampler0,Sampler2;
void main(){o=c*texture(Sampler0,tc)*texelFetch(Sampler2,ivec2(2,15),0);})";
        plain=d.createPipeline(info,shaders,compiler);
        require(plain->error.empty(),plain->error);
        camera.projection=Mat4::perspective(58,float(w)/h,.05f,256);
        sky.color={.48f,.72f,.9f};
        sky.sunAngle=.78f,sky.moonAngle=sky.sunAngle+kPi;
        fog.color={.7f,.8f,.9f,1},fog.start=50,fog.end=100,fog.renderStart=50,fog.renderEnd=100,fog.renderSky=true;
        for (int x=-15;x<15;x++) for (int z=-26;z<0;z++) {
            auto c=(x>=1 && x<5)?0xbd8341u:0x549657u+((x*x+z*z+1024)%7)*0x020502u;
            box(float(x),-4,float(z),1,1,1,c);
        }
        for (int i:{-8,-5,-2,6,10}) {
            float x=float(i),z=-8-float(i*i%5)*2;
            box(x,-3,z,1,4,1,0x33537du);
            box(x-1,0,z-1,3,2,3,0x44743fu);
            box(x,2,z,1,1,1,0x518346u);
        }
        box(-1,-3,-6,1,1,1,0x4372b5u);
        box(-1,-2,-6,1,1,1,0xb8edffu);
    }
    bool ground(gpu::RenderPass& pass, SceneLook& look, bool water) {
        if (!look.bind(pass,water?"translucent":"solid",{})) return false;
        pass.setUniform("Globals",gfx.globals);
        std::vector<std::uint32_t> states;
        std::vector<BlockVertex> direct;
        for (std::size_t i=0;i<vertices.size();i+=4) {
            bool wet=(vertices[i-i%24+16].color&0xffffff)==0xbd8341u;
            if ((!wet && water) || (wet && i%24!=16)) continue;
            bool bottom=wet && !water;
            constexpr unsigned normal[]={0x7f0000,0x810000,0x81,0x7f,0x7f00,0x8100};
            constexpr unsigned tangent[]={0x7f,0x81,0x7f0000,0x810000,0x7f,0x7f};
            auto face=i/4%6;
            auto c=vertices[i-i%24+16].color&0xffffff;
            unsigned state=water?(0x80000000u|river):c==0xb8edffu?lamp:c==0x33537du?wood:c==0x44743fu || c==0x518346u?leaves:grass;
            states.insert(states.end(),{state,0x80008000u,normal[face],tangent[face]|0x81000000u});
            for (int j=0;j<4;j++) {
                auto& v=vertices[i+j];
                direct.push_back({v.x,v.y-(bottom?.6f:0.f),v.z,bottom?0xff725334u:v.color,v.u,v.v,int(state)==lamp?0xf000f0u:v.light});
            }
        }
        int n=int(states.size()/4);
        if (!n) return false;
        pass.setUniform("FaceStates",device.transient(states.data(),states.size()*4));
        pass.setTexture("Sampler0",*white,{true,true});
#if MC >= 260400
        std::vector<BlockFace> faces(n*5);
        for (int i=0;i<n;i++) {
            auto& f=faces[i];
            f.at=0x070707u,f.color=direct[4*i].color<<8,f.shade=~0u,f.shape=i;
            unsigned lightBits=direct[4*i].light;
            f.light[0]=f.light[1]=((lightBits&255)|((lightBits>>8)&0xff00))*65537u;
            for (int j=0;j<4;j++) {
                auto& v=direct[4*i+j];
                ShapeCorner c{v.x,v.y,v.z,v.u,v.v};
                std::memcpy(&faces[n+i*4+j],&c,sizeof c);
            }
        }
        struct Chunk {int x,y,z;float fade;int start,corner;} chunk{0,64,0,1,0,n*2};
        pass.setVertexBuffer(0,device.transient(&chunk,sizeof chunk));
        pass.setUniform("TerrainVertexBuffer",device.transient(faces.data(),faces.size()*sizeof(BlockFace)));
#else
        struct {int x,y,z;float fade;} chunk{0,64,0,1};
        pass.setVertexBuffer(1,device.transient(&chunk,sizeof chunk));
        pass.setVertexBuffer(0,device.transient(direct.data(),direct.size()*sizeof(BlockVertex)));
#endif
        pass.setIndexBuffer(device.quadIndices(n));
        pass.drawIndexed(6*n);
        return true;
    }
    void moving(SceneLook& look) {
        struct Layer {const char* base; const char* over; Features::Kind kind;};
        const Layer layers[]={
            {"entity_solid","banner_pattern",Features::Model},{"entity_solid_glint","banner_pattern",Features::Item},
            {"armor_cutout_no_cull_glint","armor_decal_cutout_no_cull",Features::Model},{"armor_cutout_no_cull","glint",Features::Model},
            {"entity_cutout","entity_cutout_cull",Features::Model},{"armor_cutout_no_cull","armor_translucent",Features::Model},
            {"solid_block","crumbling",Features::BlockModel},{"entity_solid","crumbling",Features::Model}
        };
        auto paint=device.createTexture(VK_FORMAT_R8G8B8A8_UNORM,1,1,0);
        auto red=device.createTexture(VK_FORMAT_R8G8B8A8_UNORM,1,1,0);
        unsigned green=0xff00ff00u,baseColor=0xff0000ffu;
        device.upload(*red,&baseColor,1,1);
        device.upload(*paint,&green,1,1);
        camera.view=Mat4{};
        look.resize(w,h);
        int missed[8]{},hits[8]{};
        for (int tick=0;tick<72;tick++) {
            available();
            features.clear();
            features.scene=&look;
            for (int k=0;k<8;k++) {
                auto& l=layers[k];
                features.material=k==0 || k==7?-1:0;
                float a=float(tick)*.091f+float(k);
                auto pose=Mat4{}.translate((float(k%4)-1.5f)*2.f,(k/4?1.f:-1.f)+.08f*std::sin(a),-5+.22f*std::cos(a))
                    .rotateY(.94f*std::sin(a)).rotateX(.4f*std::cos(a*.67f));
                for (int side:{0,1}) {
                    std::string id=side?l.over:l.base;
                    RenderType type{id,side?paint.get():white.get()};
                    if (id.find("_glint")!=id.npos) type.glint=red.get();
                    if (id=="glint") type.pulled=true,type.vertexSize=20;
                    if (id=="solid_block" || id=="crumbling") type.vertexSize=28;
                    auto& v=features.submit(Features::Solid,l.kind,0,side).vertices(type);
                    for (int i:{0,1,3,2}) {
                        auto p=pose.point({i&1?.64f:-.64f,i&2?.64f:-.64f,0});
                        Point q{p[0],p[1],p[2],side?0xffffffffu:0xff0000ffu,.5f,.5f,0,0xf000f0u,0x7f0000u};
                        auto bytes=reinterpret_cast<const std::uint8_t*>(&q);
                        v.insert(v.end(),bytes,bytes+12);
                        if (type.vertexSize==20) v.insert(v.end(),bytes+16,bytes+24);
                        else if (type.vertexSize==28) {
                            v.insert(v.end(),bytes+12,bytes+24);
                            v.insert(v.end(),bytes+28,bytes+32);
                        } else v.insert(v.end(),bytes+12,bytes+36);
                    }
                }
            }
            features.prepare(false,true);
            gfx.globals=gfx.uniform(Std140().ivec3(0,0,0).f(.8f));
            gfx.projection=device.transient(&camera.projection,sizeof(Mat4));
            SceneFrame f{gfx,*color,*depth,camera,&sky,fog,Sight::Fluid::None,0,3,15,1,terrain,features,*white,*light,options};
            f.seconds=tick/60.;
            look.prepare(f),look.before(f);
            gfx.scene=&look;
            {
                gpu::RenderPass pass(device,{{color.get(),Float4{}}},{depth.get(),0.f});
                features.draw(Features::Opaque,pass,gfx,camera.view);
            }
            gfx.scene=nullptr;
            auto data=device.read(*color);
            for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
                int j=(y*w+x)*4,k=x*4/w+(y>=h/2?4:0);
                if (data[j]>24 && data[j+1]<24) ++missed[k];
                if (data[j+3]) ++hits[k];
            }
        }
        features.scene=nullptr;
        for (int k=0;k<8;k++) {
            std::printf("%s/%s: %d missing pixels, %d covered over 72 poses\n",layers[k].base,layers[k].over,missed[k],hits[k]);
            check(missed[k]==0 && hits[k]>72000,std::string("moving ")+layers[k].over);
        }
    }
    Image glint(SceneLook& look,const std::string& name,bool hand,float strength) {
        available();
        features.clear();
        auto add=[&](const std::string& id,int order) {
            RenderType type{id,white.get()};
            if (id.find("_glint")!=id.npos) type.glint=white.get();
            if (id=="glint") type.pulled=true,type.vertexSize=20;
            if (id.find("_special")!=id.npos) type.vertexSize=44;
            auto& v=features.submit(Features::Solid,id.find("item")==0?Features::Item:Features::Model,0,order).vertices(type);
            for (auto i:{0,1,3,2}) {
                Point p{(i&1)?1.f:-1.f,(i&2)?1.f:-1.f,-4,0xff505050u,(i&1)?.7f:.2f,(i&2)?.7f:.2f,0,0xf000f0u,0x7f0000u};
                auto src=reinterpret_cast<const std::uint8_t*>(&p);
                if (type.vertexSize==20) {
                    v.insert(v.end(),src,src+12);
                    v.insert(v.end(),src+16,src+24);
                } else {
                    v.insert(v.end(),src,src+32);
                    if (type.vertexSize==44) v.insert(v.end(),src+16,src+24);
                    v.insert(v.end(),src+32,src+36);
                }
            }
        };
        if (name=="glint") add("armor_cutout_no_cull",0);
        add(name,1);
        features.prepare(false,true);
        camera.view=Mat4{};
        gfx.globals=gfx.uniform(Std140().ivec3(0,0,0).f(strength));
        gfx.projection=device.transient(&camera.projection,sizeof(Mat4));
        auto& worldLight=*light;
        SceneFrame f{gfx,*color,*depth,camera,&sky,fog,Sight::Fluid::None,0,3,15,1,terrain,features,*white,worldLight,options};
        look.resize(w,h);
        look.prepare(f),look.before(f);
        gfx.scene=&look,look.hand=hand,look.late=true;
        {
            gpu::RenderPass pass(device,{{color.get(),Float4{}}},{depth.get(),0.f});
            if (hand) pass.setDepthRange(.4375f,.5625f);
            features.draw(Features::Opaque,pass,gfx,camera.view);
        }
        gfx.scene=nullptr,look.hand=false;
        if (look.owns("glint",name)) look.after(f),look.translucent(f),look.finish(f);
        return {w,h,device.read(*color)};
    }
    Image draw(SceneLook* look,int mode=0, double* elapsed=nullptr,const char* label=nullptr) {
        available();
        camera.position={0,64,0};
        camera.view=Mat4{};
        camera.view.rotateX(.22f);
        features.clear();
        RenderType type{"entity_cutout",white.get()};
        auto& bytes=features.submit(Features::Solid,Features::Model).vertices(type);
        auto p=reinterpret_cast<const std::uint8_t*>(vertices.data());
        bytes.assign(p,p+vertices.size()*sizeof(Point));
        features.prepare(false,true);
        sky.sunAngle=mode==1?3.4f:mode==7?1.49f:.78f,sky.moonAngle=sky.sunAngle+kPi,sky.rainBrightness=mode==2?.35f:1;
        sky.color=mode==1?Float3{.06f,.09f,.2f}:mode==7?Float3{.65f,.48f,.48f}:Float3{.48f,.72f,.9f};
        fog.color=mode==1?Float4{.1f,.12f,.23f,1}:mode==7?Float4{.96f,.61f,.4f,1}:mode==4?Float4{.12f,.35f,.5f,1}:Float4{.7f,.8f,.9f,1};
        fog.start=mode==4?1.f:mode==8?12.f:50.f,fog.end=mode==4?14.f:mode==8?25.f:100.f;
        options.textureFiltering=mode==8?1:0;
        options.improvedTransparency=mode==5;
        fog.renderSky=mode!=6;
        gfx.globals=gfx.uniform(Std140().ivec3(0,64,0).f(0).vec3({}).f(0));  // 카메라가 있는 블록
        gfx.fog=gfx.uniform(Std140().vec4(fog.color).vec4({50,100,50,100}));
        auto clip=camera.projection*camera.view;
        gfx.projection=device.transient(&clip,sizeof clip);
        SceneFrame frame{gfx,*color,*depth,camera,mode==3?nullptr:&sky,fog,mode==4?Sight::Fluid::Water:Sight::Fluid::None,0,3,mode==1?4:15,1,terrain,features,*white,*light,options};
        frame.seconds=12.;frame.brightness=mode==1?.2f:1;
        if (look) look->resize(w,h);
        device.copy(*backgrounds[mode==1?1:mode==7?2:mode==4?3:0],*color);
        if (elapsed) device.mark("setup");
        auto time=Clock::now();
        bool active=look && look->prepare(frame);
        auto& tint=active?look->light(frame):*light;
        if (active) look->before(frame);
        {
            gpu::RenderPass pass(device,{{color.get(),{}}},{depth.get(),0.f});
            if (active && look->customSky && look->bind(pass,"sky","sky")) {
                Float3 fan[]={{0,0,-40},{-64,-40,-40},{64,-40,-40},{64,40,-40},{-64,40,-40},{-64,-40,-40}};
                pass.setUniform("Projection",device.transient(&camera.projection,sizeof(Mat4)));
                pass.setUniform("DynamicTransforms",gfx.transforms(camera.view,{sky.color[0],sky.color[1],sky.color[2],1}));
                pass.setVertexBuffer(0,device.transient(fan,sizeof fan));
                pass.draw(6);
            }
            if (!active || !look->programs || !ground(pass,*look,false)) {
                pass.setPipeline(plain);
                pass.setUniform("Projection",gfx.projection);
                pass.setTexture("Sampler0",*white,{});
                pass.setTexture("Sampler2",tint,{});
                features.visitModels([&](const RenderType&,float,gpu::Slice v,gpu::Slice idx,int n){
                    pass.setVertexBuffer(0,v),pass.setIndexBuffer(idx),pass.drawIndexed(n);
                });
            }
        }
        if (active) {
            if (look->separate) look->after(frame);
            if (look->programs) {
                gpu::RenderPass pass(device,{{color.get(),{}}},{depth.get(),{}});
                ground(pass,*look,true);
            }
            look->translucent(frame),look->finish(frame);
        }
        if (elapsed) {
            *elapsed+=ms(time);
            device.mark(label);
            return {};
        }
        Image img{w,h,device.read(*color)};
        img.flipVertically();
        return img;
    }
};

void switching(Scene& scene) {
    auto data=fs::path(MC>=260400?"versions/26.4/data":"data");
    auto game=std::make_unique<Game>(data,nullptr);
    addons::enable({});
    check(!addons::look(scene.gfx),"disabled add-on");
    addons::enable({"shaders"});
    auto loader=addons::look(scene.gfx);
    require(bool(loader),"No scene provider");
    std::string message;
    double longest=0,install=0,pending=0,resize=0,ready=0;
    int lastWidth=scene.w;
    int width=scene.w,height=scene.h,calls=0;
    auto poll=[&] {
        message.clear();
        auto start=Clock::now();
        auto previous=settings.compiling;
        auto look=loader->update(width,height,*game,scene.options,data,message);
        auto elapsed=ms(start);
        calls++;
        if (previous && !settings.compiling) install=std::max(install,elapsed);
        else if (width!=lastWidth) resize=std::max(resize,elapsed);
        else if (previous && settings.compiling) pending=std::max(pending,elapsed);
        else longest=std::max(longest,elapsed);
        lastWidth=width;
        return look;
    };
    auto wait=[&](SceneLook* old) {
        auto start=Clock::now();
        while (ms(start)<30000) {
            auto current=poll();
            if (current!=old || !message.empty()) {ready=std::max(ready,ms(start)); return current;}
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        throw std::runtime_error("Timed out waiting for shader compiler");
    };
    settings.folder=out;
    archive("print.zip",readFiles(examples/"print"));
    archive("meadow.zip",readFiles(examples/"meadow"));
    archive("basic.zip",readFiles(examples/"basic"));
    settings.selected="print.zip",settings.reload();
    auto print=wait(nullptr);
    require(print!=nullptr,"Failed to start the loader");
    settings.selected="meadow.zip",settings.reload();
    check(poll()==print,"keep previous pack during compilation");
    width=432,height=243;
    check(poll()==print,"resize while compiling keeps active picture");
    width=scene.w,height=scene.h;
    settings.selected="basic.zip",settings.reload();
    poll();
    settings.selected="meadow.zip",settings.reload();
    auto active=wait(print);
    check(active && active->states && message.empty(),"ignore stale revision");
    if (active) {
        int lamp=game->blocks.defaultState("minecraft:glowstone");
        check(active->material("block",lamp)==2,"resolved block material");
    }
    auto& d=const_cast<Dimension&>(game->world.dimension());
    d.name="server:lobby",d.netherShade=true,game->epoch++;
    check(!poll() && settings.compiling,"old pack retired on Nether change");
    width=384,height=216;
    poll();
    game->skybox="end",d.netherShade=false,game->epoch++;
    check(!poll(),"no Nether shader during End change");
    width=scene.w,height=scene.h;
    active=wait(nullptr);
    check(active && message.empty(),"latest dimension ready after resize");
    settings.selected="invalid.zip",settings.reload();
    auto failed=wait(active);
    check(!failed && !message.empty() && settings.failures.count(settings.selected),"failed pack returns to game");
    check(!poll() && message.empty(),"one failure notice");
    settings.selected="valid.zip",settings.reload();
    check(wait(nullptr)!=nullptr,"recover from failed build");
    settings.selected.clear(),settings.reload();
    check(!poll(),"off");
    settings.selected="meadow.zip",settings.reload();
    poll();
    auto release=Clock::now();
    loader.reset();
    double unload=ms(release);
    std::printf("Main thread longest start/off %.3f ms, pending %.3f ms, resize %.3f ms, ready handoff %.3f ms, close during compile %.3f ms, %d updates\n",longest,pending,resize,install,unload,calls);
    const double slack=ready*.1;  // 막혔다면 컴파일이 끝날 때까지다. PC 가 바쁘면 모두 함께 늘어난다
    check(pending<5+slack && unload<20+slack && longest<50+slack,"nonblocking compiler job");
    const auto home=out/"home";
    fs::create_directories(home/"shaders");
    for (auto name:{"shaderpacks.cache/a","shaderpacks"}) fs::create_directories(home/name);
    std::ofstream(home/"shaderpacks/mine.zip")<<"mine",std::ofstream(home/"shaderpacks.txt")<<"old",std::ofstream(home/"options.txt")<<"keep";
    settings.init(home);
    check(!fs::exists(home/"shaderpacks.cache") && !fs::exists(home/"shaderpacks.txt") && fs::exists(home/"shaderpacks/mine.zip") && fs::exists(home/"options.txt"),"old cache goes, the player's files stay");
    settings.values.clear(),settings.init(home);
    settings.selected="bad.zip",settings.save(),settings.trying(true);
    {
        Settings second;  // 그사이에 하나 더 켠 창은 쥐고 있는 표시를 건드리지 않는다
        second.init(home);
        check(second.selected=="bad.zip" && second.recovered.empty(),"a second window leaves the running one alone");
    }
    settings.mark.close();  // 여기서 게임이 꺼졌다
    settings.selected="*",settings.init(home);
    check(settings.selected=="*" && settings.recovered=="bad.zip","a pack the game closed with gives way to Basic");
    settings.recovered.clear(),settings.selected="bad.zip",settings.save(),settings.init(home);
    check(settings.selected=="bad.zip" && settings.recovered.empty(),"a normal end keeps the pack");
    settings.selected="*",settings.save(),settings.trying(true),settings.mark.close(),settings.init(home);
    check(settings.selected.empty() && settings.recovered=="*","Basic itself gives way to no shaders");
    settings.recovered.clear(),settings.selected="*",settings.save();
    addons::enable({});
}

void gpuTests(const ShaderCompiler& compiler,gpu::Device& device) {
    std::printf("GPU %s\n",device.name().c_str());
    auto cwd=fs::current_path();
    if constexpr (MC>=260400) fs::current_path("versions/26.4");
    auto scene=std::make_unique<Scene>(device,compiler);
    fs::current_path(cwd);
    auto clean=scene->draw(nullptr);
    clean.save(out/"off.png");
    auto game=std::make_unique<Game>(gameData,nullptr);
    auto measure=[&](SceneLook* look,const std::string& name) {
        device.waitIdle();
        device.timing=true;
        double cpu=0;
        for (int i=0;i<32;i++) {
            scene->draw(look,0,&cpu,"draw");
            device.submit();
        }
        std::printf("Timing %s CPU %.4f ms\n",name.c_str(),cpu/32);
        device.gpuReport();
        device.timing=false;
    };
    auto make=[&](std::string name) {
        auto b=prepare(load(examples/name,{},"minecraft:overworld"));
        auto time=Clock::now();
        auto errors=b.compile(compiler,&device);
        std::printf("%s: pipeline build %.1f ms\n",name.c_str(),ms(time));
        require(errors.empty(),errors);
        b.readStates(gameData);
        return create(scene->gfx,std::move(b),game.get());
    };
    {
        auto basic=make("basic");
        for (int i=0;i<7;i++) {
            auto baseline=scene->draw(nullptr,i),b=scene->draw(basic.get(),i);
            if (!i) b.save(out/"basic.png"),check(b.rgba!=clean.rgba,"lit scene");
            if (i==1) {
                bool brighter=false;
                for (std::size_t j=0;j<b.rgba.size();j++) if (j%4!=3) brighter|=b.rgba[j]>baseline.rgba[j];
                check(!brighter,"night brightness");
            }
            if (i==3 || i==4 || i==6) check(b.rgba==baseline.rgba,"inactive sky / water / cave");
        }
        measure(nullptr,"off");
        measure(basic.get(),"basic");
        for (std::string name:{"meadow","print"}) {
            auto pack=make(name);
            auto img=scene->draw(pack.get());
            img.save(out/(name+".png"));
            check(img.rgba!=clean.rgba,name);
            if (name=="meadow") {
                scene->draw(pack.get(),7).save(out/"meadow_sunset.png");
                scene->draw(pack.get(),1).save(out/"meadow_night.png");
                scene->draw(pack.get(),8).save(out/"meadow_rgss.png");
            }
            measure(pack.get(),name);
            pack->resize(1,1);
            check(scene->draw(pack.get()).rgba==img.rgba,"resize");
        }
        auto atlas=prepare(parse({
            {"shader.json",R"({"api":1,"name":"atlas","frame":[{"draw":"solid","surface":"test"}]})"},
            {"test","void surface(inout Surface s){s.color=vec4(s.texel.rgb*s.tint.rgb,1.);}"}
        }));
        auto atlasLog=atlas.compile(compiler,&device);
        require(atlasLog.empty(),atlasLog);
        auto block=create(scene->gfx,std::move(atlas),nullptr);
        auto sampled=scene->draw(block.get());
        auto filtered=scene->draw(block.get(),8);
        int exact=0;
        for(int y=400;y<500;y++) for(int x=50;x<250;x++) {
            auto i=4*(x+y*Scene::w);
            exact+=std::abs(int(clean.rgba[i+1])-int(sampled.rgba[i+1]))<2;
        }
        check(exact>10000,"terrain texel centers");
        check(filtered.rgba!=sampled.rgba && filtered.rgba[4*(480+223*Scene::w)]>sampled.rgba[4*(480+223*Scene::w)],"rotated grid and game fog");
        auto open=prepare(manifest(R"("frame":[{"screen":"lit","reads":["shadow"]}])",{},"minecraft:overworld",{{"lit","void screen(vec2 uv){vec3 p=(frame.shadowClip*vec4(3,-2,-20,1)).xyz;out0=vec4(texture(shadow,p.xy*.5+.5).r>p.z+.0008?0.:1.);}"}}));
        auto openLog=open.compile(compiler,&device);
        require(openLog.empty(),openLog);
        auto sunny=scene->draw(create(scene->gfx,std::move(open),nullptr).get());
        check(sunny.rgba[4*(200+300*Scene::w)]==255,"without a shadow step the sun reaches everything");
        auto all=prepare(allStages());
        auto errors=all.compile(compiler,&device);
        require(errors.empty(),errors);
        auto full=create(scene->gfx,std::move(all),nullptr);
        check(!scene->draw(full.get()).rgba.empty(),"multiple targets and colored transmission");
        auto channelsBuild=prepare(channels());
        auto log=channelsBuild.compile(compiler,&device);
        require(log.empty(),log);
        auto chain=create(scene->gfx,std::move(channelsBuild),nullptr);
        auto first=scene->draw(chain.get()),second=scene->draw(chain.get());
        auto k=4*(150+420*Scene::w);
        auto close=[](int v,int n){return std::abs(v-n)<=2;};
        check(close(first.rgba[k],128) && close(first.rgba[k+1],128) && close(first.rgba[k+2],32) &&
              close(second.rgba[k+2],64),"MRT, integer, depth, zero, keep, mipmaps and flip");
        auto layerSpec=parse({
            {"shader.json",R"({"api":1,"name":"Layers","frame":[{"draw":["solid","items","blockEntities","entities"],"vertex":"move"}]})"},
            {"move","void vertex(inout Vertex v){v.position.x+=.035*sin(frame.time.x+v.position.y);}"}
        });
        for (bool dedicated:{false,true}) {
            if (dedicated) layerSpec.world["glint"].vertex="move";
            auto layers=prepare(layerSpec);
            auto issues=layers.compile(compiler,&device);
            require(issues.empty(),issues);
            std::puts(dedicated?"Moving with glint program":"Moving with model glint");
            scene->moving(*create(scene->gfx,std::move(layers),nullptr));
        }
        auto foil=prepare(parse({
            {"shader.json",R"({"api":1,"name":"Glint","frame":[{"draw":["items","entities","hand"],"vertex":"shift"}]})"},
            {"shift","void vertex(inout Vertex v){v.position.x+=.35;}"}
        }));
        auto foilErrors=foil.compile(compiler,&device);
        require(foilErrors.empty(),foilErrors);
        auto shiny=create(scene->gfx,std::move(foil),nullptr);
        for (std::string id:{"armor_cutout_no_cull_glint","entity_solid_glint","item_cutout_glint","item_cutout_glint_special","item_translucent_glint","item_translucent_glint_special","glint"}) {
            for (bool hand:{false,true}) {
                if (hand && id.find("item")!=0) continue;
                auto a=scene->glint(*shiny,id,hand,0),b=scene->glint(*shiny,id,hand,.9f);
                int bright=0,leak=0;
                for (size_t i=0;i<a.rgba.size();i+=4) {
                    if (a.rgba[i] && b.rgba[i]>a.rgba[i]+12) bright++;
                    if (!a.rgba[i] && b.rgba[i]) leak++;
                }
                check(bright>10000 && !leak,id+(hand?" hand":" model")+" lit "+std::to_string(bright));
            }
        }
        {
            auto packed=prepare(parse({
                {"shader.json",R"({"api":1,"name":"Foil","targets":{"bits":{},"shine":{}},"frame":[
                    {"draw":["entities","hand"],"surface":"write","writes":"bits","blend":false},
                    {"draw":"glint","surface":"foil","writes":"shine","blend":false},
                    {"screen":"read","reads":{"packedData":"bits","glow":"shine","early":"opaqueDepth"}}]})"},
                {"write","void surface(inout Surface s){s.extra[0]=vec4(.25,.75,.5,1);}"},
                {"foil","void surface(inout Surface s){s.extra[0]=vec4(s.texel.rgb,1);}"},
                {"read","void screen(vec2 uv){out0=vec4(texture(packedData,uv).rg,texture(glow,uv).r,texture(early,uv).r);}"}
            }));
            auto error=packed.compile(compiler,&device);
            require(error.empty(),error);
            auto custom=create(scene->gfx,std::move(packed),nullptr);
            for (std::string id:{"armor_cutout_no_cull_glint","glint","item_cutout_glint_special"}) {
                bool hand=id.find("item")==0;
                auto img=scene->glint(*custom,id,hand,1);
                const auto* px=&img.rgba[4*((Scene::h/2)*Scene::w+Scene::w/2)];
                check(close(px[0],64) && close(px[1],191) && px[2]>160 && (!hand || (px[3]>=110 && px[3]<=144)),
                      "packed data and solid hand depth "+id);
            }
        }
        {
            gpu::PipelineCache damaged(device,std::vector<std::uint8_t>(128,42));
            check(!damaged.restored,"bad driver cache ignored");
            Cache pipeline(out/"shaders.cache",&device);
            for (int i=0;i<2;i++) {
                auto cached=prepare(load(examples/"print",{},"minecraft:overworld"));
                auto result=cached.compile(compiler,&device);
                check(result.empty() && (!i || (pipeline.restored && pipeline.hits>0)),"driver cache round trip");
            }
        }
        switching(*scene);
    }
    device.waitIdle();
    check(device.validationMessages()==0,"Vulkan validation");
}
}

int main(int argc,char** argv) {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    try {
        fs::create_directories(out);
        const bool cpu=argc>1 && std::string(argv[1])=="--cpu";
        if (!cpu) available();
        ShaderCompiler compiler("dev/natives/shaderc.dll");
        tests(compiler);
        if (!cpu) {
            std::unique_ptr<gpu::Device> device;
            try { device=std::make_unique<gpu::Device>(true,std::vector<const char*>{},true); }
            catch (const std::exception& e) {
                std::printf("Validation unavailable: %s\n",e.what());
                try {device=std::make_unique<gpu::Device>(false,std::vector<const char*>{},true);}
                catch (const std::exception& ex) {std::printf("No Vulkan device: %s\n",ex.what());}
            }
            if (device) gpuTests(compiler,*device);
        }
    } catch (const std::exception& e) { check(false,e.what()); }
    std::printf("%d/%d\n",passed,total);
    return total!=passed;
}
