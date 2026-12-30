#pragma once
#include "pack.h"
#include <atomic>

namespace mc::addons::shaders {
struct Cache {
    fs::path directory;
    std::string target;
    std::uint64_t limit=256ull<<20;
    unsigned hits=0,misses=0;
    bool restored=false;
    std::uint64_t stored=0;
    bool indexed=false;
    std::multimap<fs::file_time_type,fs::path> files;
    std::atomic<bool>* stop;
    Cache* parent;
    static thread_local Cache* current;
    Cache(fs::path folder,gpu::Device* device=nullptr,std::atomic<bool>* cancel=nullptr);
    ~Cache();
    void check() const;
    std::string key(const std::string& data) const;
    std::vector<std::uint8_t> read(const std::string& key) const;
    void write(const std::string& key,const std::vector<std::uint8_t>& bytes);
};
int workers();
}
