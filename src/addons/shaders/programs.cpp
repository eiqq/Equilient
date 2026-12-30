#include "pack.h"
#include <algorithm>
#include <set>

namespace mc::addons::shaders {
namespace {

constexpr auto frame = R"(
layout(std140) uniform Frame {
    mat4 projection, view, previousProjection, previousView;
    mat4 inverseProjection, inverseView, inversePreviousProjection, inversePreviousView;
    mat4 shadowClip, farShadowClip;
    vec4 cameraBlock, cameraOffset, previousBlock, previousOffset;
    vec4 sun, moon, sky, fogColor, fogRange, weather, time, screen, effects, eye;
    mat4 shadowView, shadowProjection;
    vec4 settings;
    vec4 values[128];
    vec4 player;
} frame;
vec4 sampleVolume(sampler2D map,vec3 p,int count) {
    float layers=max(1.,float(count));
    vec2 edge=.5*vec2(1,layers)/vec2(textureSize(map,0));
    vec2 uv=clamp(p.xy,edge,1.-edge);
    float z=clamp(p.z*layers-.5,0.,layers-1.);
    vec2 a=vec2(uv.x,(uv.y+floor(z))/layers);
    vec2 b=vec2(uv.x,(uv.y+ceil(z))/layers);
    return mix(textureLod(map,a,0.),textureLod(map,b,0.),fract(z));
}
float fogAmount(vec3 p) {
    vec2 d=vec2(length(p),max(length(p.xz),abs(p.y)));
    vec2 a=frame.fogRange.xz, b=frame.fogRange.yw;
    vec2 fog=clamp((d-a)/max(b-a,vec2(1e-5)),0.,1.);
    return max(fog.x,fog.y)*frame.fogColor.a;
}
vec3 gameFog(vec3 rgb,vec3 p) { return mix(rgb,frame.fogColor.rgb,fogAmount(p)); }
)";
constexpr auto surface = R"(
struct Vertex {
    vec3 position;
    vec2 uv;
    vec4 color;
    vec2 light;
    vec3 normal;
    int material;
    bool water;
    vec2 midUV;
    vec4 tangent;
};
struct Surface {
    vec3 position;
    vec2 uv;
    vec4 tint;
    vec2 light;
    vec3 normal;
    int material;
    bool water;
    vec4 texel;
    vec4 color;
    vec4 extra[7];
};
)";
constexpr auto flat = R"(#version 450
layout(location=0) out vec2 packUV;
void main() {
    packUV = vec2(gl_VertexIndex == 1 ? 2 : 0, gl_VertexIndex == 2 ? 2 : 0);
    gl_Position = vec4(packUV * 2.0 - 1.0, 0, 1);
}
)";
// 게임의 셰이더와 같은 식으로 셈한다. 게임이 그린 면에 표면 정보를 얹으려면 깊이가 거의 같아야 한다 (geometry 의 data)
constexpr auto direct = R"(
layout(std140) uniform Globals { ivec3 CameraBlockPos; vec3 CameraOffset; };
layout(location=0) in vec3 Position;
layout(location=1) in vec4 Color;
layout(location=2) in vec2 UV0;
layout(location=3) in ivec2 UV2;
layout(location=4) in ivec3 ChunkPosition;
layout(location=5) in float ChunkVisibility;
void decode(inout Vertex v) {
    v.position = Position + (ChunkPosition - CameraBlockPos) + CameraOffset;
    v.color = Color; v.uv = UV0; v.light = vec2(UV2)/240.;
    state(v,gl_VertexIndex/4);
}
)";
constexpr auto pull = R"(
layout(std140) uniform Globals { ivec3 CameraBlockPos; vec3 CameraOffset; };
layout(location=0) in ivec3 ChunkPosition;
layout(location=1) in float ChunkVisibility;
layout(location=2) in ivec2 BufferStartOffsets;
uniform usamplerBuffer TerrainVertexBuffer;
void decode(inout Vertex v) {
    int f = BufferStartOffsets.x + gl_VertexIndex/4*2, i = gl_VertexIndex & 3;
    uvec4 a = texelFetch(TerrainVertexBuffer,f), b = texelFetch(TerrainVertexBuffer,f+1);
    int corner = BufferStartOffsets.y + int(b.y)*8 + i*2;
    vec4 p = uintBitsToFloat(texelFetch(TerrainVertexBuffer,corner));
    v.uv = vec2(p.w,uintBitsToFloat(texelFetch(TerrainVertexBuffer,corner+1).x));
    uint l = (i < 2 ? a.w : b.x) >> ((i & 1)*16);
    v.light = vec2(l & 255u,(l>>8)&255u)/240.;
    ivec3 at = ivec3((a.xxx >> uvec3(0,8,16)) & 255u);
    v.position = p.xyz + vec3(at - 7) / 15.0 + (ChunkPosition - CameraBlockPos) + CameraOffset;
    v.color = vec4(unpackUnorm4x8(a.y).yzw * unpackUnorm4x8(a.z)[i],1);
    state(v,f/2);
}
)";
constexpr auto terrain = R"(
uniform usamplerBuffer FaceStates;
uniform sampler2D StateMaterials;
void state(inout Vertex v, int index) {
    uvec4 face=texelFetch(FaceStates,index);
    uint n=face.x;
    v.midUV=unpackUnorm2x16(face.y);
    v.normal=unpackSnorm4x8(face.z).xyz;
    v.tangent=unpackSnorm4x8(face.w);
    v.water = (n >> 31)!=0;
    int id = int(n & 65535u);
    vec2 rg = round(texelFetch(StateMaterials,ivec2(id%256,id/256),0).rg*255.);
    v.material = int(rg.x+256.*rg.y);
}
)";
constexpr auto cloud = R"(
layout(std140) uniform CloudInfo { vec4 cloudColor; vec3 shift; vec3 size; };
uniform isamplerBuffer CloudFaces;
void decode(inout Vertex v) {
    int i = gl_VertexIndex/4*3, k = gl_VertexIndex%4;
    int bits = texelFetch(CloudFaces,i+2).x & 255, d = bits & 7;
    int x = texelFetch(CloudFaces,i).x*2 + (bits>>7);
    int z = texelFetch(CloudFaces,i+1).x*2 + ((bits>>6)&1);
    vec2 q = vec2(k==1 || k==2, k>=2);
    vec3 p = d<2 ? vec3(q.x,d,q.y) : d<4 ? vec3(q,float(d-2)) : vec3(float(d-4),q);
    v.position = shift + (vec3(x,0,z)+p)*size;
    v.color = cloudColor; v.uv = q;
}
)";
constexpr auto vary = R"(
layout(location=0) DIR vec3 P;
layout(location=1) DIR vec2 UV;
layout(location=2) DIR vec4 Tint;
layout(location=3) DIR vec2 Levels;
layout(location=4) DIR vec3 N;
layout(location=5) flat DIR ivec2 Id;
)";
using Info = gpu::PipelineInfo;
constexpr auto sampler = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
void add(Build& b, std::string key, Info info, std::string vs, std::string fs) {
    info.kind = "external";
    info.name = info.vertexShader = info.fragmentShader = "scene/" + key;
    info.defines = b.pack.defines;
    int index=0;
    for (auto& [id,value]:b.pack.computed)
        info.defines.push_back({"VALUE_"+id,"frame.values["+std::to_string(index++)+"]"});
    info.uniforms.push_back({"Frame"});
    ShaderFiles files;
    files.sources[0][info.name] = std::move(vs);
    files.sources[1][info.name] = std::move(fs);
    std::size_t bytes=0;
    for (auto& p:b.programs) for (auto& stage:p.source.sources) bytes+=stage.at(p.info.name).size();
    require(bytes+files.sources[0].at(info.name).size()+files.sources[1].at(info.name).size()<=128u<<20,"Expanded programs exceed 128 MiB");
    b.programs.push_back({std::move(key),std::move(info),std::move(files),{}});
}
bool integer(const Spec& s,const std::string& id) {
    return s.targets.count(id) && s.targets.at(id).format==VK_FORMAT_R32_UINT;
}
std::string inputs(Info& info, const Files& names,const Spec& spec) {
    std::string s;
    for (const auto& [id, source] : names) {
        require(identifier(id) && std::none_of(info.uniforms.begin(),info.uniforms.end(),[&](auto& u){return u.name==id;}), "Reserved input: "+id);
        info.uniforms.push_back({id,sampler});
        s += (integer(spec,source)?"uniform usampler2D ":"uniform sampler2D ") + id + ";\n";
    }
    return s;
}

void screen(Build& b, const Pass& p, int i) {
    auto info = Info::get("minecraft:post_template");
    info.cull = false;
    auto target = info.targets.front();
    auto& blend = target.blend;
    if (p.blend != "replace") {
        blend.blendEnable = VK_TRUE;
        blend.srcColorBlendFactor = p.blend == "add" ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA;
        blend.dstColorBlendFactor = p.blend == "add" ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE, blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    }
    info.targets.clear();
    auto header = frame + inputs(info,p.inputs,b.pack);
    std::string vs=flat;
    if (!p.vertex.empty()) {
        vs = "#version 450\nlayout(location=0) out vec2 packUV;\n" + header + b.pack.expand(p.vertex);
        vs += R"(
void main(){
    packUV=vec2(gl_VertexIndex==1?2:0,gl_VertexIndex==2?2:0);
    vec4 p=vec4(packUV*2.-1.,0,1);
    fullscreen(packUV,p);
    gl_Position=p;
}
)";
    }
    std::string fs = "#version 450\nlayout(location=0) in vec2 packUV;\n" + header;
    int n = 0;
    for (auto& name : p.outputs) {
        auto num = std::to_string(n++);
        fs += "layout(location=" + num + ") out " + (integer(b.pack,name)?"uvec4":"vec4") + " out" + num + ";\n";
        target.format = name=="color" ? VK_FORMAT_R8G8B8A8_UNORM : b.pack.targets.at(name).format;
        info.targets.push_back(target);
    }
    fs += b.pack.expand(p.fragment) + "void main(){";
    for (int k=0;k<n;k++) fs+="out"+std::to_string(k)+(integer(b.pack,p.outputs[k])?"=uvec4(0);":"=vec4(0);");
    fs+=" screen(packUV); }\n";
    add(b,"pass"+std::to_string(i),std::move(info),std::move(vs),std::move(fs));
}

bool has(const Info& info, std::string_view name) {
    for (auto& binding : info.vertexBindings) for (auto& e : binding.elements) if (e.name==name) return true;
    return false;
}

void geometry(Build& b, bool pulled, const std::string& kind, const std::string& base, const World& w, const World* water = nullptr, bool cast = false, bool data = false) {
    auto& spec = b.pack;
    auto info = Info::get("minecraft:pipeline/"+base);
    const bool ground = base.find("terrain_multidraw")!=base.npos, clouds = kind=="clouds", sky = kind=="sky";
    const bool textured = ground || has(info,"UV0");
    const bool shine=kind=="glint",overlay=base=="glint" && !shine,damage=base=="crumbling";
    const bool foil=base.find("_glint")!=base.npos && !spec.world.count("glint");
    if (shine) {
        info.depthWrite=false;
        info.depthCompare=VK_COMPARE_OP_GREATER_OR_EQUAL;
        info.targets[0].blend=Info::get("minecraft:pipeline/glint").targets[0].blend;
    }
    if (clouds || sky) info.cull = false;
    std::string head = "#version 450\n";
    head += frame;
    head += surface;
    Files merged = w.inputs;
    if (water) for (auto& [id,name] : water->inputs) {
        require(!merged.count(id) || merged.at(id)==name,"Water and translucent inputs conflict");
        merged[id] = name;
    }
    require(merged.size()<=10,"Too many world inputs");
    head += inputs(info,merged,spec);
    std::string vs = head + "\n#define DIR out\n" + vary + "#undef DIR\n";
    std::string fs = head + "\n#define DIR in\n" + vary + "#undef DIR\n";
    if (ground) {
        info.uniforms.push_back({"FaceStates",VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,VK_FORMAT_R32G32B32A32_UINT});
        info.uniforms.push_back({"StateMaterials",sampler});
        vs += terrain;
        vs += pulled ? pull : direct;
    } else if (clouds) vs += cloud;
    else {
        auto input = [&](const char* id,const char* type,int location) {
            if (has(info,id)) vs += "layout(location="+std::to_string(location)+") in "+type+" "+id+";\n";
        };
        input("Position","vec3",0); input("Color","vec4",1); input("UV0","vec2",2); input("UV2","ivec2",3); input("Normal","vec3",4);
        vs += "layout(std140) uniform ObjectId { ivec4 object; };\nvoid decode(inout Vertex v){v.position=Position; v.material=object.x;\n";
        info.uniforms.push_back({"ObjectId"});
        if (has(info,"UV0")) vs += "v.uv=UV0;\n";
        if (has(info,"Color")) vs += "v.color=Color;\n";
        if (has(info,"UV2")) vs += "v.light=vec2(UV2)/240.;\n";
        if (has(info,"Normal")) vs += "v.normal=Normal;\n";
        vs += "}\n";
    }
    if (cast) {
        info.hasDepth = info.depthWrite = true;
        info.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
        if (!spec.shadow.color) info.targets.clear();
        else {
            info.targets[0].blend = Info::get("minecraft:post_template").targets.front().blend;
            if (spec.shadow.auxiliary) info.targets.push_back(info.targets[0]);
        }
        vs += "layout(std140) uniform ShadowView { mat4 lightClip; };\n";
        info.uniforms.push_back({"ShadowView"});
    }
    vs += "invariant gl_Position;\n";
    if (!cast && !ground && !data) {
        vs += "layout(std140) uniform Projection {mat4 proj;};\nlayout(std140) uniform DynamicTransforms {mat4 modelView;mat4 texMatrix;vec4 modifier;vec3 offset;};\n";
    }
    auto function = [&](bool vertex) {
        std::string out;
        auto include = [&](const World& stage, bool wet) {
            const auto& path = vertex ? stage.vertex : stage.surface;
            std::string id = vertex ? "vertex" : "surface";
            if (wet) out += "#define "+id+" waterFn\n";
            if (path.empty()) out += "void "+id+"(inout "+(vertex?"Vertex":"Surface")+" v){}\n";
            else out += spec.expand(path);
            if (wet) out += "#undef "+id+"\n";
        };
        include(w,false);
        if (water) include(*water,true);
        return out;
    };
    // 광택 좌표는 물체와 같은 점에서 구한다. 장식 무늬의 별도 광택은 깊이가 같은 곳에만 더한다.
    if (foil || overlay || shine) {
        vs+="layout(location=1, component=2) out vec2 foilUV;\n";
        fs+="layout(location=1, component=2) in vec2 foilUV; layout(std140) uniform Globals {ivec3 originBlock;float foilStrength;};\n";
        if (foil) fs+="uniform sampler2D GlintSampler;\n";
        if (has(info,"UV3")) vs+="layout(location=5) in vec2 UV3;\n";
    }
    vs += function(true);
    vs += R"(
void main() {
    Vertex v = Vertex(vec3(0),vec2(0),vec4(1),vec2(1),vec3(0),0,false,vec2(0),vec4(1,0,0,1));
    decode(v);
)";
    if (foil || overlay || shine) vs+=has(info,"UV3")?"foilUV=(texMatrix*vec4(UV3,0,1)).xy;\n":"foilUV=(texMatrix*vec4(v.uv,0,1)).xy;\n";
    if (shine) {
        vs+="v.uv=foilUV; foilUV=UV0; v.color=vec4(1);\n";
        if (base!="glint") {
            info.uniforms.push_back({"Coverage",sampler});
            fs+="uniform sampler2D Coverage;\n";
        }
    }
    if (!ground) vs+="v.midUV=v.uv;\n";
    if (sky) vs += "v.color*=modifier;\n";
    vs += water ? "if(v.water)waterFn(v);else vertex(v);\n" : "vertex(v);\n";
    vs += "P=v.position;UV=v.uv;Tint=v.color;Levels=v.light;N=v.normal;Id=ivec2(v.material,int(v.water));\n";
    vs += cast ? "gl_Position=lightClip*vec4(P,1);\n" : ground || data ? "gl_Position=frame.projection*frame.view*vec4(P,1);\n" : "gl_Position=proj*modelView*vec4(P,1);\n";
    // 별도 광택은 다른 투영식의 반올림만큼만 당긴다. 먼 곳에서는 깊이에 비례해 줄인다.
    if (shine) vs+="gl_Position.z+=min(abs(gl_Position.w)*2.4e-7,abs(gl_Position.z)*5e-5);\n";
    vs+="}\n";
    if (textured) fs += "uniform sampler2D Sampler0;\n";
    if (textured && !data) {
        if (foil) {
            fs+="vec4 sampleAtlas(sampler2D atlas,vec2 uv){vec4 c=texture(atlas,uv);c.rgb+=texture(GlintSampler,foilUV).rgb*foilStrength;";
            if (!w.blend || !w.outputs.empty()) fs+="c.rgb=min(c.rgb,vec3(1));";
            fs+="return c;}\n";
        }
        else if (!ground) fs+="vec4 sampleAtlas(sampler2D atlas,vec2 uv){return texture(atlas,uv);}\n";
        else fs+=R"(
vec4 sampleAtlas(sampler2D atlas,vec2 uv) {
    vec2 size=1./vec2(textureSize(atlas,0));
    vec2 du=dFdx(uv),dv=dFdy(uv),foot=max(sqrt(du*du+dv*dv),vec2(1e-12));
    vec2 t=uv/size,center=round(t)-.5;
    vec2 offset=clamp((t-center-.5)*size/foot+.5,0.,1.);
    vec4 c=textureGrad(atlas,(center+offset)*size,du,dv);
    if(frame.settings.x<.5)return c;
    float weight=smoothstep(1.,2.,max(foot.x/size.x,foot.y/size.y));
    if(weight==0.)return c;
    vec2 a=(du+3.*dv)*.125,b=(3.*du-dv)*.125;
    vec4 grid=textureGrad(atlas,uv+a,du*.5,dv*.5)+textureGrad(atlas,uv-a,du*.5,dv*.5)
             +textureGrad(atlas,uv+b,du*.5,dv*.5)+textureGrad(atlas,uv-b,du*.5,dv*.5);
    return mix(c,.25*grid,weight);
}
)";
    }
    std::string sample = textured ? "sampleAtlas(Sampler0,UV)" : "vec4(1)";
    if (cast) {
        if (spec.shadow.auxiliary) fs+="layout(location=1) out vec4 shadowExtra;\n";
        if (!spec.shadow.surface.empty()) fs+=spec.expand(spec.shadow.surface);
        if (spec.shadow.color) fs += "layout(location=0) out vec4 transmission;\n";
        fs += "void main(){vec4 c="+sample+"*Tint; if(c.a<"+std::string(base=="cutout_terrain_multidraw"?"0.5":"0.1")+")discard;\n";
        if (spec.shadow.color) fs += "transmission=vec4(mix(vec3(1),c.rgb,c.a)*(1.-step(.99,c.a)),1);\n";
        if (spec.shadow.auxiliary) fs+="shadowExtra=vec4(0);\n";
        if (!spec.shadow.surface.empty()) fs+="shadowSurface(transmission,c,P,UV,Id.x);\n";
        fs += "}\n";
    } else {
        if (data) {
            // 같은 식이라도 셰이더가 다르면 드라이버가 끝자리를 다르게 내고, 꼭짓점이 1/256 픽셀 옆으로 갈린다. 비스듬한 면일수록 깊이가 크게 달라진다.
            // 조금 당겨서 깊이 검사로 가려진 것을 버리고, 남은 것은 게임이 그린 깊이와 거의 같을 때만 적는다
            info.hasDepth = true, info.depthWrite = false, info.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL, info.depthBiasSlope = .03125f, info.depthBiasConstant = 32;
            info.uniforms.push_back({"SceneDepth",sampler});
            auto t = Info::get("minecraft:post_template").targets.front();
            info.targets.assign(3,t);
            info.targets[2].format = VK_FORMAT_R32_SFLOAT;
            fs += "layout(location=0)out vec4 n; layout(location=1)out vec4 l; layout(location=2)out vec4 m;\n";
            fs += "uniform sampler2D SceneDepth;\nvoid main(){float z=gl_FragCoord.z; vec3 face=cross(dFdx(P),dFdy(P)); if(abs(texelFetch(SceneDepth,ivec2(gl_FragCoord.xy),0).r-z)>fwidth(z)*.125+z*2e-5)discard;\n"
                  "n=vec4(normalize(face)*.5+.5,1);l=vec4(Levels,0,1);m=vec4(Id.x);}\n";
        } else {
            fs += "layout(location=0) out vec4 result;\n";
            if (!sky && !clouds) {
                fs += "uniform sampler2D SceneLight;\n";
                info.uniforms.push_back({"SceneLight",sampler});
            }
            if (damage) {
                fs+="void main(){result=texture(Sampler0,UV); if(result.a<.1)discard;}\n";
                return add(b,kind+"/"+base,std::move(info),std::move(vs),std::move(fs));
            }
            const auto& flags=water && !spec.world.count(kind)?*water:w;
            if (!overlay && !flags.blend) info.targets.front().blend.blendEnable=VK_FALSE;
            auto baseTarget=info.targets.front();
            if (overlay) baseTarget.blend.colorWriteMask=0;
            if (!overlay && flags.depthWrite) info.depthWrite=true;
            auto& outputs = water && w.outputs.empty() ? water->outputs : w.outputs;
            if (water) require(water->outputs.empty() || water->outputs==outputs,"Water outputs must match translucent outputs");
            for (auto& output : outputs) {
                fs += "layout(location="+std::to_string(info.targets.size())+") out vec4 channel"+std::to_string(info.targets.size()-1)+";\n";
                auto t = baseTarget;
                t.format = spec.targets.at(output).format;
                info.targets.push_back(t);
            }
            if (overlay) {
                fs+="void main(){result=vec4(texture(Sampler0,foilUV).rgb*foilStrength,0.);\n";
                for (int i=0;i<int(outputs.size());i++)
                    fs+="channel"+std::to_string(i)+"=vec4(0);\n";
                fs+="}\n";
                return add(b,kind+"/"+base,std::move(info),std::move(vs),std::move(fs));
            }
            fs += function(false);
            fs += R"(
void main(){
    Surface s;
    s.position=P; s.uv=UV; s.tint=Tint; s.light=Levels; s.material=Id.x; s.water=Id.y!=0;
    vec3 n=dot(N,N)>.01 ? N : cross(dFdx(P),dFdy(P));
    s.normal=n*inversesqrt(max(dot(n,n),1e-20));
    for(int i=0;i<7;i++) s.extra[i]=vec4(0);
    s.texel=)" + sample + ";s.color=s.texel*Tint;\n";
            if (shine && base!="glint") fs+="if(texture(Coverage,foilUV).a<.1)discard;\n";
            if (base=="cutout_terrain_multidraw") fs += "if(s.color.a<.5)discard;\n";
            else if (textured && !shine) fs += "if(s.color.a<.1)discard;\n";
            if (!sky && !clouds) fs += "s.color.rgb*=texture(SceneLight,(clamp(Levels,0.,1.)*15.+.5)/16.).rgb;\n";
            fs += water ? "if(s.water)waterFn(s);else surface(s);\n" : "surface(s);\n";
            if (shine) fs+="if(foilStrength<=0.)discard; s.color.rgb*=foilStrength; for(int i=0;i<7;i++)s.extra[i].rgb*=foilStrength;\n";
            if (!sky && !clouds && kind!="hand" && kind!="handTranslucent" && !shine) {
                if (w.fog) fs+=water?"if(!s.water)s.color.rgb=gameFog(s.color.rgb,P);\n":"s.color.rgb=gameFog(s.color.rgb,P);\n";
                if (water && water->fog) fs+="if(s.water)s.color.rgb=gameFog(s.color.rgb,P);\n";
            }
            fs += "result=s.color;\n";
            for (int i=0; i<int(outputs.size()); ++i) fs += "channel"+std::to_string(i)+"=s.extra["+std::to_string(i)+"];\n";
            fs += "}\n";
        }
    }
    add(b,(cast?"cast/":data?"data/":kind+"/")+base,std::move(info),std::move(vs),std::move(fs));
}
}

bool reads(const Spec& s, std::string_view id) {
    for (auto& p : s.passes) for (auto& pair : p.inputs) if (pair.second==id) return true;
    for (auto& [name,w] : s.world) for (auto& pair : w.inputs) if (pair.second==id) return true;
    return false;
}

Build prepare(Spec spec, bool pulled) {
    Build b{std::move(spec),{}};
    auto& s = b.pack;
    if (!s.lighting.empty()) { basicPrograms(b,pulled); return b; }
    require(s.passes.size()<=32 && s.targets.size()<=16,"Too many passes or targets");
    for (auto& [key,t]:s.targets) if (integer(s,key))
        require(!t.mip && t.clear==Float4{},"Integer targets require zero clear and no mipmaps");
    auto validate=[&](const auto& stage,bool world,bool blend) {
        auto& outputs=stage.outputs;
        require(outputs.size()<=(world?7:8) && (world || !outputs.empty()),"Invalid number of attachments");
        std::set<std::string> written;
        Size size{};
        for (auto& id:outputs) {
            require(written.insert(id).second && (s.targets.count(id) || (!world && id=="color")),"Invalid output "+id);
            auto extent=id=="color"?Size{}:s.targets.at(id).size;
            if (!world && written.size()==1) size=extent;
            require(size.width==extent.width && size.height==extent.height && size.scale==extent.scale,"Attachment size mismatch "+id);
            require(!integer(s,id) || (!world && !blend),"Integer output needs a replace screen pass");
        }
        for (auto& [key,id]:stage.inputs) {
            require(!world || !written.count(id),"World input and output alias "+id);
            static const std::set<std::string> fixed{"color","depth","opaqueDepth","translucentDepth","normals","light","material","shadow","farShadow","shadowColor","farShadowColor","shadowExtra","farShadowExtra","noise","lightmap"};
            require(fixed.count(id) || s.targets.count(id) || s.images.count(id),"Missing input "+id);
        }
    };
    for (auto& [key,w]:s.world) validate(w,true,w.blend);
    for (auto& p:s.passes) validate(p,false,p.blend!="replace");
    b.expressions.compile(s.computed);
    int i = 0;
    for (auto& p : s.passes) screen(b,p,i++);
    const World empty{};
    auto stage = [&](const char* name) -> const World& { return s.world.count(name) ? s.world.at(name) : empty; };
    auto each = [&](const char* kind, std::initializer_list<const char*> bases) {
        if (s.world.count(kind)) for (auto name : bases) geometry(b,pulled,kind,name,stage(kind));
    };
    each("solid",{"solid_terrain_multidraw","crumbling"});
    each("cutout",{"cutout_terrain_multidraw"});
    if (s.world.count("translucent") || s.world.count("water"))
        geometry(b,pulled,"translucent","translucent_terrain_multidraw",stage("translucent"),s.world.count("water")?&stage("water"):nullptr);
    each("particles",{"opaque_particle","translucent_particle"});
    each("particlesTranslucent",{"translucent_particle"});
    each("weather",{"weather"});
    each("sky",{"sky","sunrise_sunset","celestial","stars","end_sky"});
    each("clouds",{"clouds","flat_clouds"});
    for (std::string kind : {"entities","blockEntities","items","hand"}) {
        auto clear=kind+"Translucent";
        for (std::string name:{"entity_solid","entity_cutout","entity_cutout_cull","entity_cutout_z_offset","entity_solid_offset_forward",
              "banner_pattern","entity_translucent","entity_translucent_cull","armor_cutout_no_cull","armor_decal_cutout_no_cull",
              "armor_translucent","item_cutout","item_translucent","armor_cutout_no_cull_glint","entity_solid_glint","item_cutout_glint",
              "item_translucent_glint","item_cutout_glint_special","item_translucent_glint_special","glint","solid_block","cutout_block","translucent_block"}) {
            if (name=="glint" && s.world.count("glint")) continue;
            if (s.world.count(kind)) geometry(b,pulled,kind,name,s.world.at(kind));
            if (s.world.count(clear) && Info::get("minecraft:pipeline/"+name).targets.front().blend.blendEnable)
                geometry(b,pulled,clear,name,s.world.at(clear));
        }
    }
    each("blockEntities",{"crumbling"});
    each("glint",{"glint","armor_cutout_no_cull_glint","entity_solid_glint","item_cutout_glint","item_translucent_glint",
                  "item_cutout_glint_special","item_translucent_glint_special"});
    if (s.shadow.enabled) {
        World w;
        w.vertex = s.shadow.vertex;
        if (s.shadow.terrain) {
            for (auto name : {"solid_terrain_multidraw","cutout_terrain_multidraw"}) geometry(b,pulled,"",name,w,nullptr,true);
            if (s.shadow.translucent) geometry(b,pulled,"","translucent_terrain_multidraw",w,nullptr,true);
        }
        if (s.shadow.entities) for (auto name : {"entity_cutout","cutout_block"}) geometry(b,pulled,"",name,w,nullptr,true);
    }
    if (reads(s,"normals") || reads(s,"material") || reads(s,"light")) {
        for (auto name : {"solid","cutout"}) geometry(b,pulled,"",std::string(name)+"_terrain_multidraw",stage(name),nullptr,false,true);
        for (auto name : {"entity_cutout","cutout_block"}) geometry(b,pulled,"",name,empty,nullptr,false,true);
    }
    return b;
}

gpu::PipelinePtr Build::get(const std::string& key) const {
    for (auto& p : programs) if (p.key==key && p.pipeline) return p.pipeline;
    throw std::runtime_error("Missing pipeline: " + key);
}
}  // namespace mc::addons::shaders
