#include "json.h"

#include <algorithm>
#include <cstdlib>

namespace mc {

class JsonParser {
public:
    JsonParser(std::string_view s, bool lenient) : s(s), lenient(lenient) {
        if (s.substr(0, 3) == "\xEF\xBB\xBF") at = 3;
    }

    Json document(bool whole = true) {
        Json j = value(0);
        if (!whole) return j;
        space();
        if (at != s.size()) fail("something follows the end");
        return j;
    }

private:
    std::string_view s;
    std::size_t at = 0;
    bool lenient;

    [[noreturn]] void fail(const char* why) const {  // 애드온을 만드는 사람도 본다 (안내서가 영어다)
        const std::string_view before = s.substr(0, at);
        throw JsonError("line " + std::to_string(1 + std::count(before.begin(), before.end(), '\n')) + ", column " + std::to_string(at - (before.rfind('\n') + 1) + 1) + ": " + why);
    }
    void space() {
        for (;;) {
            while (at < s.size() && (s[at] == ' ' || s[at] == '\n' || s[at] == '\r' || s[at] == '\t')) at++;
            if (!lenient) return;
            const std::string_view two = s.substr(at, 2);
            if (two == "/*") {
                const std::size_t end = s.find("*/", at + 2);
                if (end == std::string_view::npos) fail("the comment does not end");
                at = end + 2;
            } else if (two == "//" || peek() == '#') {
                at = std::min(s.find_first_of("\r\n", at), s.size());
            } else {
                return;
            }
        }
    }
    // 느슨할 때만: 따옴표 없는 글자
    std::string bare() {
        const std::size_t start = at;
        at = std::min(s.find_first_of("/\\;#={}[]:, \t\f\r\n", at), s.size());
        if (at == start) fail("a value is missing");
        return std::string(s.substr(start, at - start));
    }
    bool separator() { return take(',') || (lenient && take(';')); }
    bool colon() {
        if (take(':')) return true;
        if (!lenient || !take('=')) return false;
        if (peek() == '>') at++;
        return true;
    }
    static bool number(std::string_view w) {  // JSON 숫자의 꼴인가
        std::size_t i = w[0] == '-';
        auto digits = [&] {
            const std::size_t start = i;
            while (i < w.size() && w[i] >= '0' && w[i] <= '9') i++;
            return i - start;
        };
        const std::size_t first = i, whole = digits();
        if (whole == 0 || (whole > 1 && w[first] == '0')) return false;
        if (i < w.size() && w[i] == '.' && (i++, digits() == 0)) return false;
        if (i < w.size() && (w[i] == 'e' || w[i] == 'E')) {
            i++;
            if (i < w.size() && (w[i] == '+' || w[i] == '-')) i++;
            if (digits() == 0) return false;
        }
        return i == w.size();
    }
    char peek() const { return at < s.size() ? s[at] : '\0'; }
    bool take(char c) {
        space();
        if (peek() != c) return false;
        at++;
        return true;
    }

    Json value(int depth) {
        if (depth > 512) fail("nested too deeply");
        space();
        Json j;
        const char c = peek();
        if (c == '{') {
            at++;
            j.type = Json::Type::Object;
            if (take('}')) return j;
            do {
                space();
                std::string key = lenient && peek() != '"' && peek() != '\'' ? bare() : quoted();
                if (!colon()) fail("':' is missing");
                j.object.emplace_back(std::move(key), value(depth + 1));
            } while (separator());
            if (!take('}')) fail("',' or '}' is missing");
        } else if (c == '[') {
            at++;
            j.type = Json::Type::Array;
            if (take(']')) return j;
            do {
                space();
                const bool missing = lenient && (peek() == ',' || peek() == ';' || peek() == ']');  // [1,,2] 의 빈 자리는 null
                j.list.push_back(missing ? Json() : value(depth + 1));
            } while (separator());
            if (!take(']')) fail("',' or ']' is missing");
        } else if (c == '"' || (lenient && c == '\'')) {
            j.type = Json::Type::String;
            j.text = quoted();
        } else if (lenient) {
            j.text = bare();
            std::string low = j.text;
            for (char& l : low) l = char(l >= 'A' && l <= 'Z' ? l + 32 : l);
            if (low == "null") j.text.clear();
            else if (low == "true" || low == "false") j.type = Json::Type::Bool, j.text = low == "true" ? low : std::string();
            else j.type = number(j.text) ? Json::Type::Number : Json::Type::String;
        } else if (word("true") || word("false")) {
            j.type = Json::Type::Bool;
            if (c == 't') j.text = "true";
        } else if (word("null")) {
        } else {
            const std::size_t start = at;
            while (at < s.size() && (std::string_view("+-.eE").find(s[at]) != std::string_view::npos || (s[at] >= '0' && s[at] <= '9'))) at++;
            if (at == start) fail("a value is missing");
            j.type = Json::Type::Number;
            j.text = std::string(s.substr(start, at - start));
            if (!number(j.text)) fail("not a number");
        }
        return j;
    }

    bool word(std::string_view w) {
        if (s.substr(at, w.size()) != w) return false;
        at += w.size();
        return true;
    }

    unsigned hex4() {
        unsigned v = 0;
        for (int i = 0; i < 4; i++) {
            const char c = peek();
            at++;
            if (c >= '0' && c <= '9') v = v * 16 + unsigned(c - '0');
            else if (c >= 'a' && c <= 'f') v = v * 16 + unsigned(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v = v * 16 + unsigned(c - 'A' + 10);
            else fail("\\u needs four hex digits");
        }
        return v;
    }

    static void utf8(std::string& out, unsigned c) {
        if (c < 0x80) out += char(c);
        else if (c < 0x800) out += {char(0xC0 | c >> 6), char(0x80 | (c & 63))};
        else if (c < 0x10000) out += {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))};
        else out += {char(0xF0 | c >> 18), char(0x80 | (c >> 12 & 63)), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))};
    }

    std::string quoted() {
        const char quote = peek();
        if (quote != '"' && !(lenient && quote == '\'')) fail("a quote is missing");
        at++;
        std::string out;
        for (;;) {
            if (at >= s.size()) fail("the text does not end");
            const char c = s[at++];
            if (c == quote) return out;
            if (!lenient && std::uint8_t(c) < 0x20) fail("a control character inside a text");
            if (c != '\\') {
                out += c;
                continue;
            }
            const char e = peek();
            at++;
            switch (e) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case '"': case '\\': case '/': out += e; break;
                case '\'': case '\n':
                    if (!lenient) fail("unknown character after \\");
                    out += e;
                    break;
                case 'u': {
                    unsigned u = hex4();
                    if (u >= 0xD800 && u < 0xDC00 && s.substr(at, 2) == "\\u") {
                        const std::size_t back = at;
                        at += 2;
                        const unsigned low = hex4();
                        if (low >= 0xDC00 && low < 0xE000) u = 0x10000 + ((u - 0xD800) << 10) + (low - 0xDC00);
                        else at = back;
                    }
                    utf8(out, u >= 0xD800 && u < 0xE000 ? 0xFFFD : u);
                    break;
                }
                default: fail("unknown character after \\");
            }
        }
    }
};

Json Json::parse(std::string_view text, bool lenient) { return JsonParser(text, lenient).document(); }
Json Json::first(std::string_view text) { return JsonParser(text, false).document(false); }

std::string Json::word() const { return is(Type::Bool) ? boolean() ? "true" : "false" : is(Type::Number) ? text : string(); }

static const Json& need(const Json& j, Json::Type t, const char* what) {
    if (j.type != t) throw JsonError(std::string("JSON 값이 ") + what + " 아님");
    return j;
}
bool Json::boolean() const { return !need(*this, Type::Bool, "참/거짓이").text.empty(); }
double Json::number() const { return std::strtod(need(*this, Type::Number, "숫자가").text.c_str(), nullptr); }
float Json::f32() const { return std::strtof(need(*this, Type::Number, "숫자가").text.c_str(), nullptr); }
int Json::integer() const { return int(number()); }
const std::string& Json::string() const { return need(*this, Type::String, "글자가").text; }
const std::vector<Json>& Json::items() const { return need(*this, Type::Array, "배열이").list; }
const std::vector<Json::Field>& Json::fields() const { return need(*this, Type::Object, "객체가").object; }

const Json* Json::find(std::string_view key) const {
    for (auto it = object.rbegin(); it != object.rend(); ++it)
        if (it->first == key) return &it->second;
    return nullptr;
}

const Json& Json::at(std::string_view key) const {
    if (const Json* j = find(key)) return *j;
    throw JsonError("JSON 에 \"" + std::string(key) + "\" 가 없음");
}

}  // namespace mc
