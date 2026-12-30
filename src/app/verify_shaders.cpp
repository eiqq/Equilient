// 검사: C++ 셰이더 컴파일 결과가 진짜 바닐라(dev/tools/oracle/Oracle.java)와 바이트까지 같은가.
// 사용: verify_shaders packs.txt oracle.tsv shaderc.dll      하나라도 다르면 종료 코드 1
#include "../shader_compiler.h"

#include <algorithm>
#include <cstdio>
#include <execution>
#include <fstream>
#include <map>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using namespace mc;

static std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out(1);
    for (char c : s)
        if (c == sep) out.emplace_back();
        else out.back() += c;
    return out;
}

static std::vector<std::vector<std::string>> readTsv(const wchar_t* path) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) throw std::runtime_error("파일을 열 수 없음: " + std::filesystem::path(path).u8string());
    std::vector<std::vector<std::string>> rows;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) rows.push_back(split(line, '\t'));
    }
    return rows;
}

static std::string fnv(const std::uint8_t* p, std::size_t n) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (std::size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001b3ull;
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

enum Column { PackName, Kind, Location, StageName, Shader, Defines, Status, Size, Hash, Message };

int wmain(int argc, wchar_t** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc != 4) return std::puts("사용: verify_shaders packs.txt oracle.tsv shaderc.dll"), 2;
    const ShaderCompiler compiler(argv[3]);

    std::map<std::string, ShaderFiles> packs;
    for (const NamedResources& p : loadPackList(argv[1])) packs.emplace(p.name, ShaderFiles::load(p.resources));

    struct Job {
        std::vector<std::string> want;
        std::string problem;  // 비어 있으면 같음
    };
    std::vector<Job> jobs;
    for (auto& row : readTsv(argv[2])) {
        row.resize(Message + 1);
        jobs.push_back({std::move(row), {}});
    }

    std::for_each(std::execution::par, jobs.begin(), jobs.end(), [&](Job& job) {
        const auto& w = job.want;
        const Stage stage = w[StageName] == "vertex" ? Stage::Vertex : Stage::Fragment;
        const ShaderFiles& files = packs.at(w[PackName]);
        const auto source = files.sources[int(stage)].find(w[Shader]);
        std::string status = "missing";
        std::vector<std::uint8_t> data;
        if (source != files.sources[int(stage)].end()) {
            std::vector<Define> defines;
            if (!w[Defines].empty())
                for (const std::string& d : split(w[Defines], ';')) {
                    const auto eq = d.find('=');
                    defines.push_back(eq == std::string::npos ? Define{d, ""} : Define{d.substr(0, eq), d.substr(eq + 1)});
                }
            SpvResult r = compiler.compile(w[Shader], source->second, stage, defines, files.includes);
            status = r.ok ? "ok" : "error";
            data = r.ok ? std::move(r.spv) : std::vector<std::uint8_t>(r.error.begin(), r.error.end());
        }
        const std::string size = std::to_string(data.size()), hash = fnv(data.data(), data.size());
        if (status != w[Status] || size != w[Size] || hash != w[Hash])
            job.problem = "바닐라 " + w[Status] + " " + w[Size] + " / C++ " + status + " " + size;
    });

    struct Count { int total = 0, same = 0, vanillaFails = 0; };
    std::map<std::string, Count> counts;
    int shown = 0, bad = 0;
    for (const Job& job : jobs) {
        Count& c = counts[job.want[PackName]];
        c.total++;
        c.same += job.problem.empty();
        c.vanillaFails += job.want[Status] != "ok";
        if (!job.problem.empty() && (bad++, shown++ < 10))
            std::printf("다름  [%s] %s %s {%s}: %s\n", job.want[PackName].c_str(), job.want[Shader].c_str(), job.want[StageName].c_str(),
                        job.want[Defines].c_str(), job.problem.c_str());
    }
    for (const auto& [pack, c] : counts)
        std::printf("%-14s 셰이더 %4d개 중 %4d개 바이트 동일 (바닐라에서도 실패하는 것 %d개)\n", pack.c_str(), c.total, c.same, c.vanillaFails);
    std::printf("%s: 전체 %zu개, 다른 것 %d개\n", bad ? "실패" : "통과", jobs.size(), bad);
    return jobs.empty() || bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 2;
}
