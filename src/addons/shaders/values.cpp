#include "pack.h"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <set>

namespace mc::addons::shaders {
namespace {
enum Op { Constant,Field,Pick,Vector,Neg,Not,Add,Sub,Mul,Div,Mod,Less,More,Le,Ge,Eq,Ne,And,Or,Choose,
    Min,Max,Clamp,Mix,Abs,Floor,Ceil,Round,Frac,Sqrt,Exp,Log,Pow,Sin,Cos,Tan,Asin,Acos,Atan,Atan2,Sign,Step,
    Curve,Smooth,Length,Dot,Random };
struct Func {const char* name; Op op; int arity;};
constexpr Func functions[]{
    {"min",Min,2},{"max",Max,2},{"clamp",Clamp,3},{"mix",Mix,3},{"abs",Abs,1},
    {"floor",Floor,1},{"ceil",Ceil,1},{"round",Round,1},{"fract",Frac,1},
    {"sqrt",Sqrt,1},{"exp",Exp,1},{"log",Log,1},{"pow",Pow,2},{"mod",Mod,2},
    {"sin",Sin,1},{"cos",Cos,1},{"tan",Tan,1},{"asin",Asin,1},{"acos",Acos,1},{"atan",Atan,1},
    {"atan",Atan2,2},{"sign",Sign,1},{"step",Step,2},{"smoothstep",Curve,3},{"length",Length,1},
    {"dot",Dot,2},{"random",Random,0},{"vec2",Vector,2},{"vec3",Vector,3},{"vec4",Vector,4}
};
constexpr Func operators[]{
    {"||",Or,1},{"&&",And,2},{"==",Eq,3},{"!=",Ne,3},{"<=",Le,4},{">=",Ge,4},{"<",Less,4},{">",More,4},
    {"+",Add,5},{"-",Sub,5},{"*",Mul,6},{"/",Div,6},{"%",Mod,6}
};
struct FieldInfo { const char* name; int offset; bool matrix; };
#define MEMBER(id) {#id,int(offsetof(Frame,id)),sizeof(Frame::id)==sizeof(Mat4)}
constexpr FieldInfo fields[]{
    MEMBER(projection),MEMBER(view),MEMBER(previousProjection),MEMBER(previousView),
    MEMBER(inverseProjection),MEMBER(inverseView),MEMBER(inversePreviousProjection),MEMBER(inversePreviousView),
    MEMBER(shadowClip),MEMBER(farShadowClip),MEMBER(shadowView),MEMBER(shadowProjection),
    MEMBER(cameraBlock),MEMBER(cameraOffset),MEMBER(previousBlock),MEMBER(previousOffset),
    MEMBER(sun),MEMBER(moon),MEMBER(sky),MEMBER(fogColor),MEMBER(fogRange),MEMBER(weather),
    MEMBER(time),MEMBER(screen),MEMBER(effects),MEMBER(eye),MEMBER(player),MEMBER(settings)
};
#undef MEMBER

// 작성 순서와 무관하게 참조부터 펼쳐 한 번씩만 계산한다.
struct Parser {
    Expressions& plan;
    const Files& definitions;
    std::map<std::string,int> known;
    std::set<std::string> busy;
    int depth=0;
    const char* p=nullptr;
    using Node=Expressions::Node;
    int add(Node n) {
        require(plan.nodes.size()<8192,"Too many expression operations");
        plan.nodes.push_back(n);
        return int(plan.nodes.size())-1;
    }
    int number(float n) {
        require(std::isfinite(n),"Non-finite expression constant");
        return add({Constant,{},0,{n,n,n,n}});
    }
    void space(){while (std::isspace((unsigned char)*p)) ++p;}
    bool take(std::string_view s) {
        space();
        if (std::strncmp(p,s.data(),s.size())) return false;
        p+=s.size();
        return true;
    }
    void expect(const char* what) {require(take(what),std::string("Expected ")+what);}
    int resolve(std::string name) {
        if (!name.compare(0,6,"frame.")) name.erase(0,6);
        if (auto it=known.find(name);it!=known.end()) return it->second;
        if (name=="pi" || name=="PI") return number(3.14159265f);
        if (name=="true" || name=="false") return number(name=="true"?1.f:0.f);
        auto dot=name.find('.');
        auto key=name.substr(0,dot);
        int id=-1;
        if (!key.compare(0,8,"biomeId_") && key.size()>8) {
            id=number(-1);
            plan.biomes.emplace_back("minecraft:"+key.substr(8),id);
        }
        for (auto& f:fields) if (key==f.name) {
            int offset=f.offset;
            if (f.matrix) {
                require(dot!=name.npos && dot+1<name.size() && name[dot+1]>='0' && name[dot+1]<='3',"Expected matrix column");
                offset+=16*(name[dot+1]-'0');
                dot=dot+2==name.size()?name.npos:dot+2;
            }
            id=add({Field,{},offset});
            break;
        }
        if (id<0 && dot!=name.npos) id=resolve(key);
        if (id<0) {
            require(definitions.count(key)!=0,"Unknown expression input "+key);
            require(busy.insert(key).second && busy.size()<=48,"Circular or deep expression "+key);
            auto saved=p;
            auto& code=definitions.at(key);
            require(code.size()<=8192 && code.find('\0')==code.npos,"Invalid expression "+key);
            p=code.c_str();
            id=expr();
            space();
            require(!*p,"Unexpected token in "+key);
            p=saved;
            busy.erase(key);
        }
        if (dot!=name.npos) {
            auto index=std::string_view("xyzwrgba0123").find(name.back());
            require(dot+2==name.size() && index!=name.npos,"Invalid component "+name);
            id=add({Pick,{id},int(index%4)});
        }
        known[name]=id;
        return id;
    }
    int call(std::string name) {
        std::vector<int> a;
        if (!take(")")) {
            do {require(a.size()<64,"Too many function arguments");a.push_back(expr());} while (take(","));
            expect(")");
        }
        if (name=="smooth" && (a.size()==2 || a.size()==3)) return add({Smooth,{a[0],a[1],a.back()}});
        for (auto& f:functions) if (name==f.name && f.arity==int(a.size())) {
            Node n{f.op,{},f.arity};
            std::copy(a.begin(),a.end(),n.arg);
            return add(n);
        }
        throw std::runtime_error("Unsupported function or arity "+name);
    }
    int atom() {
        if (take("(")) {int id=expr();expect(")");return id;}
        if (take("-")) return add({Neg,{expr(7)}});
        if (take("+")) return expr(7);
        if (take("!")) return add({Not,{expr(7)}});
        if (std::isdigit((unsigned char)*p) || *p=='.') {
            char* end=nullptr;
            auto n=std::strtof(p,&end);
            require(end!=p,"Invalid expression number");
            p=end;
            return number(n);
        }
        const char* start=p;
        while (std::isalnum((unsigned char)*p) || *p=='_' || *p=='.') ++p;
        require(start!=p,"Expected expression");
        std::string id(start,p);
        return take("(")?call(id):resolve(id);
    }
    int expr(int precedence=0) {
        require(++depth<=96,"Expression nesting limit");
        int id=atom();
        for (;;) {
            const Func* next=nullptr;
            space();
            for (auto& f:operators) if (!std::strncmp(f.name,p,std::strlen(f.name))) {next=&f;break;}
            if (!next || next->arity<precedence) break;
            p+=std::strlen(next->name);
            id=add({next->op,{id,expr(next->arity+1)}});
        }
        if (!precedence && take("?")) {
            int yes=expr();
            expect(":");
            id=add({Choose,{id,yes,expr()}});
        }
        --depth;
        return id;
    }
};
float eval(int op,float a,float b,float c) {
    switch(op) {
    case Neg:return -a;case Not:return !a;case Add:return a+b;case Sub:return a-b;case Mul:return a*b;
    case Div:return b?a/b:0;case Mod:return b?std::fmod(a,b):0;
    case Less:return a<b;case More:return a>b;case Ge:return a>=b;case Le:return a<=b;
    case Eq:return a==b;case Ne:return a!=b;case Or:return a||b;case And:return a&&b;
    case Choose:return a?b:c;case Min:return std::min(a,b);case Max:return std::max(a,b);
    case Clamp:return std::min(std::max(a,b),c);case Mix:return a+(b-a)*c;
    case Abs:return std::abs(a);case Floor:return std::floor(a);case Ceil:return std::ceil(a);
    case Round:return std::round(a);case Frac:return a-std::floor(a);case Sqrt:return std::sqrt(a);
    case Exp:return std::exp(a);case Log:return std::log(a);case Pow:return std::pow(a,b);
    case Sin:return std::sin(a);case Cos:return std::cos(a);case Tan:return std::tan(a);
    case Asin:return std::asin(a);case Acos:return std::acos(a);case Atan:return std::atan(a);
    case Atan2:return std::atan2(a,b);case Sign:return float((a>0)-(a<0));case Step:return b>=a;
    case Curve:{float t=b!=a?std::clamp((c-a)/(b-a),0.f,1.f):float(c>=b);return t*t*(3-2*t);}
    default:return 0;
    }
}
}
void Expressions::compile(const Files& expressions) {
    nodes.clear(),result.clear(),biomes.clear();
    Parser parser{*this,expressions};
    require(expressions.size()<=128,"Too many values");
    for (auto& [id,code]:expressions) {
        require(identifier(id),"Invalid value name "+id);
        for (auto& f:fields) require(id!=f.name,"values."+id+": the name of a frame field");
        require(id!="true" && id!="false" && id!="pi" && id!="PI" && id.compare(0,8,"biomeId_"),"values."+id+": reserved name");
        try {result.push_back(parser.resolve(id));}
        catch (const std::exception& e) { throw std::runtime_error("values."+id+": "+e.what()); }
    }
}
void Expressions::evaluate(Frame& f,bool reset) {
    for (auto& n:nodes) {
        if (n.op==Constant) continue;
        if (n.op==Field) {
            std::memcpy(n.value.data(),reinterpret_cast<const char*>(&f)+n.offset,16);
            continue;
        }
        auto& a=nodes[n.arg[0]].value;
        auto& b=nodes[n.arg[1]].value;
        auto& c=nodes[n.arg[2]].value;
        if (n.op==Pick) n.value.fill(a[n.offset]);
        else if (n.op==Vector) {
            for (int i=0;i<n.offset;i++) n.value[i]=nodes[n.arg[i]].value[0];
        } else if (n.op==Length || n.op==Dot) {
            float d=0;
            for (int i=0;i<4;i++) d+=a[i]*(n.op==Length?a[i]:b[i]);
            if (n.op==Length) d=std::sqrt(d);
            n.value.fill(std::isfinite(d)?d:0);
        } else if (n.op==Random) {
            unsigned seed=unsigned(std::fmod(std::abs(f.time[2]),65536.f))+1;
            seed=(seed^(seed>>7))*2654435761u;
            n.value.fill(float(seed&65535)/65536.f);
        } else for (int i=0;i<4;i++) {
            float v;
            if (n.op==Smooth) {
                auto t=a[i]>n.value[i]?b[i]:c[i];
                v=reset || t<=0?a[i]:a[i]+(n.value[i]-a[i])*std::exp(-std::max(0.f,f.time[3])/t);
            } else v=eval(n.op,a[i],b[i],c[i]);
            n.value[i]=std::isfinite(v)?v:0;
        }
    }
    for (std::size_t i=0;i<result.size();i++) f.values[i]=nodes[result[i]].value;
}
}  // namespace mc::addons::shaders
