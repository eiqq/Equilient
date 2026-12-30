#include "pack.h"
#include <algorithm>
#include <cctype>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace mc::addons::shaders {

void require(bool ok, const std::string& text) {
    if (!ok) throw std::runtime_error(text);
}

bool identifier(std::string_view s) {
    return !s.empty() && s.size() <= 64 && !(s.front() >= '0' && s.front() <= '9') &&
        s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789") == s.npos && s.substr(0, 3) != "gl_";
}

void safePath(std::string_view s) {
    require(!s.empty() && s.size() <= 240 && s.find_first_of("\\:") == s.npos &&
        std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32; }), "Invalid pack path");
    for (;;) {
        auto at = s.find('/');
        auto leaf = s.substr(0, at);
        require(!leaf.empty() && leaf.back() != '.' && leaf.back() != ' ', "Invalid pack path: " + std::string(s));
        if (at == s.npos) break;
        s.remove_prefix(at + 1);
    }
}

Files readFiles(const fs::path& path) {
    if (path.empty()) return builtin();
    constexpr std::uint64_t mb = 1 << 20;
    auto check = [](const fs::path& p) {
        require(!(GetFileAttributesW(p.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT),"Missing pack or unsafe link");
        auto t = fs::symlink_status(p).type();
        require(t == fs::file_type::regular || t == fs::file_type::directory, "Missing pack or unsafe link");
    };
    check(path);
    if (fs::is_directory(path)) {
        int n = 0;
        for (const auto& e : fs::recursive_directory_iterator(path)) {
            check(e.path());
            require(++n <= 8192, "Too many entries");
        }
    } else require(fs::file_size(path) <= 64 * mb, "Archive exceeds 64 MiB");
    auto pack = Pack::open(path, true);
    Files out;
    std::uint64_t total = 0;
    pack->list("", [&](const std::string& name) {
        safePath(name);
        auto bytes = pack->size(name);
        require(out.size() < 4096 && bytes <= 16 * mb && (total += bytes) <= 64 * mb, "File limit exceeded: " + name);
        auto data = pack->read(name);
        require(data && data->size() == bytes, "Could not read " + name);
        out.emplace(name, std::move(*data));
    });
    // 폴더째 압축한 것도 받는다: 모두가 한 폴더 안에 있고 거기에 shader.json 이 있으면 그 폴더를 벗긴다
    const std::string top = out.empty() ? "" : out.begin()->first.substr(0, out.begin()->first.find('/') + 1);
    if (top.empty() || !out.count(top + "shader.json") || std::any_of(out.begin(), out.end(), [&](auto& f) { return f.first.compare(0, top.size(), top) != 0; })) return out;
    Files inside;
    for (auto& [name, data] : out) inside.emplace(name.substr(top.size()), std::move(data));
    return inside;
}

Image png(const Files& files, const std::string& path, int limit) {
    safePath(path);
    require(files.count(path) != 0, "Missing image: " + path);
    const auto& b = files.at(path);
    const auto why = "Invalid or oversized PNG: " + path;
    require(b.size() >= 33 && b.compare(0, 16, "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16) == 0, why);
    for (int i : {16, 20}) {
        unsigned n = 0;
        for (int k = 0; k < 4; k++) n = (n << 8) | std::uint8_t(b[i+k]);
        require(n && n <= unsigned(limit), why);
    }
    auto image = Image::decode(b.data(), b.size());
    require(bool(image), why);
    return std::move(*image);
}

// 반복 횟수는 한 호출의 모든 루프가 공유한다. 원래 줄 번호는 보존한다.
static std::string limited(std::string code) {
    require(code.find("packIterationsLeft")==code.npos,"Reserved loop counter");
    auto word=[](char c){return c=='_' || std::isalnum((unsigned char)c);};
    std::string result;
    std::size_t last=0;
    for (std::size_t i=0;i<code.size();) {
        if (!word(code[i])) {++i; continue;}
        auto a=i++;
        while (i<code.size() && word(code[i])) ++i;
        auto token=std::string_view(code).substr(a,i-a);
        if (token!="for" && token!="while") continue;
        while (i<code.size() && std::isspace((unsigned char)code[i])) ++i;
        require(i<code.size() && code[i]=='(',"Unsupported loop macro");
        int depth=1;
        std::size_t start=++i;
        bool init=token=="for";
        while (i<code.size()) {
            if (depth==1 && code[i]==';') {
                if (!init) break;
                start=i+1,init=false;
            }
            depth+=(code[i]=='(')-(code[i]==')');
            if (!depth) break;
            ++i;
        }
        require(!init && i<code.size(),"Malformed loop");
        std::string condition=code.substr(start,i-start);
        auto p=condition.find_first_not_of(" \r\t\n");
        require(p!=condition.npos && condition.substr(p,condition.find_last_not_of(" \r\t\n")-p+1)!="true","Unconditional loop");
        result.append(code,last,start-last);
        result+="(packIterationsLeft-- > 0 && ("+condition+"))";
        last=i;
    }
    if (!last) return code;
    return "\n#ifndef PACK_LOOP_GUARD\n#define PACK_LOOP_GUARD\nint packIterationsLeft=4096;\n#endif\n"+result+code.substr(last);
}

std::string Spec::expand(const std::string& file) {
    std::string result;
    std::vector<std::string> stack;
    int count = 0;
    std::function<void(std::string)> add = [&](std::string path) {
        safePath(path);
        require(files.count(path) != 0, "Missing shader: " + path);
        require(stack.size() < 32 && ++count <= 1024 && std::find(stack.begin(), stack.end(), path) == stack.end(), "Recursive or excessive includes: " + path);
        stack.push_back(path);
        if (std::find(paths.begin(), paths.end(), path) == paths.end()) paths.push_back(path);
        auto id = std::to_string(1 + (std::find(paths.begin(), paths.end(), path) - paths.begin()));
        auto mark = [&](int n) { result += "\n#line " + std::to_string(n) + " " + id + "\n"; };
        mark(1);
        const auto& src = files.at(path);
        require(src.size() <= (2 << 20) && src.find('\0') == src.npos, "Invalid GLSL: " + path);
        std::istringstream in(src);
        int n = 0;
        bool block = false;
        for (std::string line; std::getline(in, line);) {
            ++n;
            require(result.size() + line.size() <= (4 << 20), "Expanded source too large: " + path);
            if (n == 1 && !line.compare(0, 3, "\xef\xbb\xbf")) line.erase(0, 3);
            std::string code = line;
            for (size_t i = 0; i < code.size(); ++i) {
                if (block) {
                    if (!code.compare(i, 2, "*/")) code[i++] = ' ', block = false;
                    code[i] = ' ';
                } else if (!code.compare(i, 2, "//")) { code.resize(i); break; }
                else if (!code.compare(i, 2, "/*")) code[i++] = ' ', code[i] = ' ', block = true;
            }
            std::istringstream row(code);
            std::string op, name, rest;
            row >> op;
            if (op == "#") row >> op, op = "#" + op;
            if (op == "#include") {
                row >> std::ws;
                require(row.peek() == '"' && (row >> std::quoted(name)) && !(row >> rest) && code.find('\\') == code.npos && !name.empty(),
                        path + ":" + std::to_string(n) + ": invalid include");
                const auto base = path.substr(0, path.rfind('/') + 1);
                add(name.front() == '/' ? name.substr(1) : base + name);
                mark(n + 1);
            } else {
                require(op != "#version" && op != "#line" && op != "#extension", path + ":" + std::to_string(n) + ": reserved directive " + op);
                require(code.find("PACK_LOOP_GUARD")==code.npos && code.find("##")==code.npos && code.find('\\')==code.npos,
                        path+":"+std::to_string(n)+": unsupported macro");
                if (lighting.empty()) {
                    for (std::size_t p=0; p<code.size();) {
                        if (!std::isalnum((unsigned char)code[p]) && code[p]!='_') { ++p; continue; }
                        auto a=p++;
                        while (p<code.size() && (std::isalnum((unsigned char)code[p]) || code[p]=='_')) ++p;
                        auto token=std::string_view(code).substr(a,p-a);
                        if (token=="layout" || token=="uniform" || token=="shared" || token=="buffer")
                            throw std::runtime_error(path+":"+std::to_string(n)+": reserved declaration "+std::string(token));
                    }
                }
                result += code + "\n";
            }
        }
        require(!block, path + ":" + std::to_string(n) + ": unclosed comment");
        stack.pop_back();
    };
    add(file);
    return limited(std::move(result)) + "\n#line 1 0\n";
}

std::string Spec::errors(std::string message) const {
    std::istringstream lines(message);
    std::string out;
    for (std::string s; std::getline(lines, s);) {
        const auto start = s.find("Couldn't parse GLSL: ");
        if (start == 0) s.erase(0, 21);
        const auto at = s.find(':');
        if (at != s.npos && at && at < 8 && s.find_first_not_of("0123456789") == at) {
            auto id = std::stoul(s.substr(0, at));
            if (id && id <= paths.size()) s.replace(0, at, paths[id-1]);
        }
        out += s + "\n";
    }
    return out;
}

Spec load(const fs::path& path, const Values& v, std::string_view dim, std::string_view kind) { return parse(readFiles(path), v, dim, kind); }

// 팩이 그래픽 드라이버와 함께 게임을 꺼뜨리면 켤 때마다 되풀이된다. 켠 뒤 1분 동안 이름을 적어 두고, 다음에 켤 때 남아 있으면 기본으로 돌린다. 기본이었으면 끈다
static fs::path marker(const Settings& s) { return s.folder.parent_path() / "shaders.trying"; }
void Settings::trying(bool on) {
    std::error_code ec;
    if (mark.is_open()) mark.close();
    if (on && !selected.empty()) mark.open(marker(*this)), mark << selected << std::flush;  // 쥐고 있는 동안 다른 창은 이 파일을 지우지 못한다
    else fs::remove(marker(*this), ec);
}
void Settings::init(const fs::path& home) {
    values.clear(), failures.clear(), recovered.clear(), selected="*";
    folder = home / "shaders";
    std::error_code ec;
    if (fs::exists(home / "shaderpacks.cache", ec)) {  // 2026-12-30 에 이름을 바꿨다. 우리가 만든 옛것만 치우고, 유저가 넣은 팩은 두어 둔다
        fs::remove_all(home / "shaderpacks.cache", ec);
        for (const char* old : {"shaderpacks.txt", "shaderpacks.trying"}) if (fs::is_regular_file(home / old, ec)) fs::remove(home / old, ec);
        if (fs::is_directory(home / "shaderpacks", ec)) fs::remove(home / "shaderpacks", ec);  // 비어 있을 때만 지워진다
    }
    fs::create_directories(folder,ec);
    std::ifstream in(home / "shaders.txt");
    std::string key, id;
    int index;
    if (in >> std::quoted(key)) {
        try {
            if (key!="*" && !key.empty()) safePath(key);
            if (key.find('/')==key.npos) selected=key;
        } catch (const std::exception&) { selected="*"; }
        for (int i = 0; i < 262144 && (in >> std::quoted(key) >> std::quoted(id) >> index); ++i) values[key][id] = index;
    }
    in.close();
    std::string last;
    std::getline(std::ifstream(marker(*this)), last);  // 지우려면 먼저 닫혀야 한다
    if (!last.empty() && last == selected && fs::remove(marker(*this), ec)) recovered = std::exchange(selected, last == "*" ? "" : "*"), save();
    trying(false);
    ++revision;
}
void Settings::save(bool apply) {
    std::ofstream out(folder.parent_path() / "shaders.txt");
    out << std::quoted(selected) << '\n';
    for (const auto& [name, opts] : values) for (const auto& [id, i] : opts)
        out << std::quoted(name) << ' ' << std::quoted(id) << ' ' << i << '\n';
    if (apply) reload();
}
void Settings::reload() { failures.erase(selected); ++revision; }

}  // namespace mc::addons::shaders
