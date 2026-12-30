#include "cache.h"
#include "../../pipeline_cache.h"
#include <algorithm>
#include <fstream>
#include <mutex>
#include <thread>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib,"bcrypt.lib")

namespace mc::addons::shaders {
namespace {
using Data=std::vector<std::uint8_t>;
constexpr auto maxFile=128u<<20;
std::string digest(const void* data,size_t n) {
    unsigned char sum[32]{};
    require(BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,(PUCHAR)data,ULONG(n),sum,32)>=0,"Cannot hash shader");
    std::string out;
    for (auto c:sum) for (int i:{4,0}) out+="0123456789abcdef"[c>>i&15];
    return out;
}
bool regular(const fs::path& path) {
    auto flags=GetFileAttributesW(path.c_str());
    return !(flags&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY));
}
bool managed(std::string_view name) {
    return name.size()==68 && name.substr(64)==".bin" && name.find_first_not_of("0123456789abcdef")==64;
}
std::mutex writing;
int cores() {
    DWORD bytes=0;
    GetLogicalProcessorInformationEx(RelationProcessorCore,nullptr,&bytes);
    Data raw(bytes);
    int n=0;
    if (bytes && GetLogicalProcessorInformationEx(RelationProcessorCore,reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(raw.data()),&bytes))
        for (DWORD i=0;i<bytes;) {
            i+=reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(raw.data()+i)->Size;
            ++n;
        }
    return n?n:1;
}
struct Low {
    int previous=GetThreadPriority(GetCurrentThread());
    Low(){SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);}
    ~Low(){SetThreadPriority(GetCurrentThread(),previous);}
};
}
int workers() {
    static int n=std::clamp(cores()/2,1,8);
    return n;
}
thread_local Cache* Cache::current=nullptr;
Cache::Cache(fs::path folder,gpu::Device* device,std::atomic<bool>* cancel):directory(std::move(folder)),stop(cancel),parent(current) {
    target="shaderc-v3/"+std::to_string(MC)+"/"+(device?gpu::PipelineCache::identity(*device):"cpu");
    if (auto dll=GetModuleHandleW(L"shaderc.dll")) {
        wchar_t path[32768]{};
        WIN32_FILE_ATTRIBUTE_DATA a{};
        if (GetModuleFileNameW(dll,path,32768) && GetFileAttributesExW(path,GetFileExInfoStandard,&a))
            target.append(reinterpret_cast<const char*>(&a.ftLastWriteTime),sizeof(FILETIME));
    }
    std::error_code ec;
    fs::create_directories(directory,ec);
    if (ec || (GetFileAttributesW(directory.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)) directory.clear();
    current=this;
}
Cache::~Cache(){current=parent;}
void Cache::check() const {if (stop && stop->load()) throw std::runtime_error("Compile cancelled");}
std::string Cache::key(const std::string& data) const {
    auto s=target+data;
    return digest(s.data(),s.size());
}
Data Cache::read(const std::string& id) const try {
    if (directory.empty() || !managed(id+".bin")) return {};
    auto path=directory/(id+".bin");
    if (!regular(path)) return {};
    auto size=fs::file_size(path);
    if (size<=128 || size>maxFile+128 || size>limit) return {};
    std::ifstream in(path,std::ios::binary);
    std::string head(128,0);
    Data data(size-128);
    if (!in.read(head.data(),128) || !in.read(reinterpret_cast<char*>(data.data()),data.size()) ||
        head!=id+digest(data.data(),data.size())) return {};
    return data;
} catch(const std::exception&) {return {};}

void Cache::write(const std::string& id,const Data& data) try {
    if (directory.empty() || data.empty() || data.size()>maxFile || data.size()+128>limit || !managed(id+".bin")) return;
    std::lock_guard guard(writing);
    auto path=directory/(id+".bin");
    if (fs::exists(path) && !regular(path)) return;
    if (!indexed) {
        stored=0,files.clear();
        for (auto& e:fs::directory_iterator(directory)) {
            if (!managed(e.path().filename().u8string()) || !regular(e.path())) continue;
            stored+=e.file_size();
            files.emplace(e.last_write_time(),e.path());
        }
        indexed=true;
    }
    auto replaced=files.end();
    std::uint64_t previous=0;
    if (fs::exists(path)) {
        replaced=std::find_if(files.begin(),files.end(),[&](auto& entry){return entry.second==path;});
        if (replaced!=files.end()) previous=std::min(stored,fs::file_size(path));
    }
    while (stored-previous+data.size()+128>limit && !files.empty()) {
        auto it=files.begin();
        if (it==replaced && ++it==files.end()) break;
        if (regular(it->second)) {
            auto n=fs::file_size(it->second);
            if (fs::remove(it->second)) stored-=std::min(n,stored);
        }
        files.erase(it);
    }
    if (stored-previous+data.size()+128>limit) return;
    auto tmp=path;
    tmp+=L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    auto header=id+digest(data.data(),data.size());
    auto f=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (f==INVALID_HANDLE_VALUE) return;
    DWORD n=0;
    bool ok=WriteFile(f,header.data(),128,&n,nullptr) && n==128 && WriteFile(f,data.data(),DWORD(data.size()),&n,nullptr) && n==data.size();
    CloseHandle(f);
    if (!ok || !MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)) fs::remove(tmp);
    else {
        if (replaced!=files.end()) files.erase(replaced);
        stored=stored-previous+data.size()+128;
        files.emplace(fs::last_write_time(path),path);
    }
} catch (const std::exception&) {indexed=false;}

// 완성된 두 소스를 먼저 번역한다. 드라이버에 넘기기 전에는 캐시에서 읽은 코드도 같은 검사를 거친다.
std::string Build::compile(const ShaderCompiler& compiler,gpu::Device* device) {
    auto cache=Cache::current;
    if (cache) cache->check();
    std::string group="pipelines/";
    struct Code {SpvResult stages[2]; std::string id[2],error; bool hit[2]{}; int from[2]={-1,-1};};
    std::map<std::string,int> unique;
    std::vector<Code> code(programs.size());
    if (cache) for (size_t i=0;i<programs.size();i++) {
        auto& p=programs[i];
        std::string header;
        for (auto& d:p.info.defines) header+=d.key+'\0'+d.value+'\0';
        for (int j=0;j<2;j++) {
            auto& src=p.source.sources[j].at(p.info.name);
            group+=code[i].id[j]=cache->key(std::to_string(j)+header+'\0'+src);
            auto [it,added]=unique.emplace(code[i].id[j],int(i));
            if (!added) code[i].from[j]=it->second;
        }
    }
    auto key=cache?cache->key(group):"";
    std::unique_ptr<gpu::PipelineCache> driver;
    if (device) {
        driver=std::make_unique<gpu::PipelineCache>(*device,cache?cache->read(key):Data{});
        if (cache) cache->restored=driver->restored;
    }
    bool linking=false;
    auto compile=[&](size_t i) {
        if (cache) cache->check();
        auto& p=programs[i];
        auto& result=code[i];
        if (linking) {
            for (int j=0;j<2;j++) if (result.from[j]>=0) {
                auto& other=code[result.from[j]].stages[j];
                if (!other.ok) return;
                result.stages[j]=other;
            }
            if (result.error.empty()) {
                p.pipeline=driver->create(p.info,p.source,compiler,result.stages);
                if (!p.pipeline->error.empty()) result.error=p.key+" "+pack.errors(p.pipeline->error);
            }
            return;
        }
        for (int j=0;j<2;j++) {
            if (result.from[j]>=0) continue;
            auto& binary=result.stages[j];
            if (cache) binary.spv=cache->read(result.id[j]);
            auto& bytes=binary.spv;
            if (bytes.size()>=20 && !(bytes.size()%4) && !std::memcmp(bytes.data(),"\x03\x02\x23\x07",4))
                binary.ok=result.hit[j]=true;
            else {
                binary=compiler.compile(p.info.name,p.source.sources[j].at(p.info.name),Stage(j),p.info.defines,{});
                if (!binary.ok) result.error+=p.key+" "+pack.errors(binary.error);
            }
        }
    };
    std::atomic<size_t> next{0};
    auto work=[&] {
        Low low;
        for (;;) {
            auto i=next++;
            if (i>=programs.size()) break;
            try {compile(i);} catch (const std::exception& ex) {code[i].error=ex.what();}
        }
    };
    auto batch=[&] {
        std::vector<std::thread> threads;
        next=0;
        for (int i=1;i<std::min(int(programs.size()),workers());i++) {
            try {threads.emplace_back(work);} catch (...) {break;}
        }
        work();
        for (auto& thread:threads) thread.join();
    };
    batch();
    if (driver) linking=true,batch();
    if (cache) cache->check();
    std::string errors;
    for (auto& c:code) {
        if (errors.size()<(4u<<20)) errors+=c.error;
        if (cache) for (int j=0;j<2;j++) {
            if (c.from[j]>=0) continue;
            if (c.hit[j]) ++cache->hits;
            else if (c.stages[j].ok) ++cache->misses,cache->write(c.id[j],c.stages[j].spv);
        }
    }
    if (driver && cache && errors.empty() && !cache->restored) cache->write(key,driver->data());
    return errors;
}
}
