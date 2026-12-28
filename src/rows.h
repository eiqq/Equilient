#pragma once
// data 폴더의 표를 읽는다. std::ifstream, std::istringstream 과 쓰는 법이 같고 훨씬 빠르다 (로캘을 거치지 않는다. 접속할 때마다 20만 칸을 읽는다)
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <type_traits>

namespace mc {

class Rows {
public:
    explicit Rows(const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary | std::ios::ate);
        if (!in) return;
        text.resize(std::size_t(in.tellg()));
        in.seekg(0).read(text.data(), std::streamsize(text.size()));
        at = text.data(), end = at + text.size(), good = true;
    }
    explicit Rows(std::string_view row) : at(row.data()), end(row.data() + row.size()), good(true) {}  // 글자는 부르는 쪽이 갖고 있어야 한다
    explicit Rows(std::string&&) = delete;
    Rows(const Rows&) = delete;

    explicit operator bool() const { return good; }
    bool fail() const { return !good; }
    bool eof() const { return at == end; }
    Rows& skipSpace() { while (at != end && space(*at)) at++; return *this; }
    Rows& ignore(std::size_t, char stop) { return at = std::find(at, end, stop), at += at != end, *this; }

    template<class T> Rows& operator>>(T& out) {  // 빈칸을 건너뛰고 한 낱말
        if (!good) return *this;
        if (skipSpace().eof()) return good = false, *this;
        if constexpr (std::is_same_v<T, std::string>) {
            const char* from = at;
            while (at != end && !space(*at)) at++;
            out.assign(from, at);
        } else if constexpr (sizeof(T) == 1 && !std::is_same_v<T, bool>) {
            out = T(*at++);
        } else if constexpr (std::is_same_v<T, bool>) {
            good = *at == '0' || *at == '1', out = *at++ == '1';
        } else {
            const auto r = std::from_chars(at, end, out);
            good = r.ec == std::errc(), at = r.ptr;
        }
        return *this;
    }
    friend Rows& getline(Rows& t, std::string& out, char stop = '\n') {
        if (!t.good || t.at == t.end) return t.good = false, t;
        const char* to = std::find(t.at, t.end, stop);
        out.assign(t.at, to - (stop == '\n' && to != t.at && to[-1] == '\r'));  // 줄 끝이 CRLF 인 표도 있다
        t.at = to + (to != t.end);
        return t;
    }

private:
    std::string text;
    const char *at = nullptr, *end = nullptr;
    bool good = false;

    static bool space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
};

}  // namespace mc
