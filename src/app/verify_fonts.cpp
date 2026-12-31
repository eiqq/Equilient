// 검사: 컴포넌트 읽기, 언어, 폰트, 줄 나누기, 글자 정점, 글자 페이지가 진짜 바닐라(dev/tools/oracle/Fonts.java)와 비트까지 같은가.
// 사용: verify_fonts build/fonts/oracle dev/natives/freetype.dll      하나라도 다르면 종료 코드 1
#include "../bidi.h"
#include "../font.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <numeric>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

using namespace mc;

constexpr std::uint64_t kSeed = 0xcbf29ce484222325;
static std::uint64_t mix(std::uint64_t h, std::uint64_t v) { return (h ^ v) * 0x100000001b3; }
template <class Bytes>
static std::uint64_t hashOf(const Bytes& b) {
    std::uint64_t h = kSeed;
    for (const auto x : b) h = mix(h, std::uint8_t(x));
    return h;
}
static std::uint64_t bits(float f) {
    std::int32_t i;
    std::memcpy(&i, &f, 4);
    return std::uint64_t(std::int64_t(i));  // 자바의 int -> long 은 부호를 늘린다
}

struct Run {
    int flags = 0, events = 0;
    std::int64_t color = -1, shadow = -1;
    std::string insertion, font;
    std::u32string text;
    bool operator==(const Run& o) const {
        return flags == o.flags && events == o.events && color == o.color && shadow == o.shadow && insertion == o.insertion && font == o.font && text == o.text;
    }
};
struct Face {
    std::string texture, pipeline;
    std::vector<std::uint8_t> vertices;
    bool operator==(const Face& o) const { return texture == o.texture && pipeline == o.pipeline && vertices == o.vertices; }
};
struct Line {
    bool wrapped = false;
    std::vector<Run> runs;
    int width = 0;
    std::vector<Face> faces;
    std::array<int, 5> bounds{};
    struct Press { float scale, shift; int x, y, px, py, found; };
    std::vector<Press> presses;  // 아무 데나 눌렀을 때 바닐라가 찾은 글자의 차례
};

static std::string show(const Face& f) {
    std::string s = f.texture + " " + f.pipeline;
    char b[128];
    for (std::size_t at = 0, stride = f.vertices.size() / 4; at < f.vertices.size(); at += stride) {
        float v[5];
        std::memcpy(v, &f.vertices[at], 20);
        std::snprintf(b, sizeof b, " (%.9g %.9g %.9g uv %.9g %.9g ", v[0], v[1], v[2], v[3], v[4]);
        s += b;
        for (std::size_t i = 20; i < stride; i++) std::snprintf(b, sizeof b, "%02x", f.vertices[at + i]), s += b;
        s += ")";
    }
    return s;
}
static std::string show(const Run& r) {
    std::string s = "[" + std::to_string(r.flags) + " 색 " + std::to_string(r.color) + " 그림자 " + std::to_string(r.shadow) + " 사건 " + std::to_string(r.events) + " " + r.insertion + " " + r.font + "]";
    char b[16];
    for (const char32_t c : r.text.substr(0, 24)) std::snprintf(b, sizeof b, " %X", unsigned(c)), s += b;
    return s + " (" + std::to_string(r.text.size()) + ")";
}

struct Checker {
    std::string pack;
    double load = 0;
    std::map<std::string, std::pair<int, int>> counts;  // 무엇 -> 전체, 같은 것
    std::vector<std::string> problems;

    void check(const char* what, bool same, const std::string& detail) {
        auto& [total, good] = counts[what];
        total++;
        good += same;
        if (!same && problems.size() < 12) problems.push_back(std::string(what) + ": " + detail);
    }

    // ---- 정답 읽기
    std::vector<std::string> names;
    const std::string& name(Reader& r) {
        const std::size_t i = std::size_t(r.varint());
        if (i == names.size()) names.push_back(r.utf());
        return names.at(i);
    }
    std::vector<Face> readFaces(Reader& r, TextMode mode) {
        std::vector<Face> out;
        const std::size_t size = (mode == TextMode::Normal || mode == TextMode::PolygonOffset ? 28 : 24) * 4;
        for (int n = r.varint(); n-- > 0;) {
            Face f;
            f.texture = name(r), f.pipeline = name(r);
            for (int quads = r.varint(); quads-- > 0; out.push_back(f)) {
                const std::uint8_t* p = r.take(size);
                f.vertices.assign(p, p + size);
            }
        }
        return out;
    }
    Line readLine(Reader& r, TextMode mode) {
        Line l;
        l.wrapped = r.boolean();
        l.runs.resize(std::size_t(r.varint()));
        for (Run& run : l.runs) {
            run.flags = r.u8(), run.color = r.i64(), run.shadow = r.i64(), run.events = r.u8();
            run.insertion = r.utf(), run.font = name(r);
            for (int n = r.varint(); n-- > 0;) run.text += char32_t(r.varint());
        }
        l.width = r.i32();
        l.faces = readFaces(r, mode);
        if (r.boolean()) l.bounds = {1, r.i32(), r.i32(), r.i32(), r.i32()};
        return l;
    }

    // ---- 우리 것
    static Face face(const TextQuad& q, const FontManager& fonts, const Mat4& pose, int light, TextMode mode) {
        Face f;
        const GlyphPage* page = q.page >= 0 ? fonts.pages()[std::size_t(q.page)].get() : nullptr;
        f.texture = page ? page->font + "/" + std::to_string(page->index) : q.source->kind == FontDescription::PlayerSprite ? "player" : q.source->id;
        f.pipeline = "pipeline/" + textPipeline(mode, q.colored) + (textSorted(mode, q.colored) ? " 정렬" : "");
        q.write(f.vertices, pose, light, mode);
        return f;
    }
    static Run describe(const StyledRun& s) {
        Run r;
        for (const auto field : {&Style::bold, &Style::italic, &Style::underlined, &Style::strikethrough, &Style::obfuscated})
            r.flags = r.flags * 3 + (s.style.*field ? *(s.style.*field) ? 2 : 1 : 0);
        if (s.style.color) r.color = *s.style.color;
        if (s.style.shadowColor) r.shadow = *s.style.shadowColor;
        r.events = (s.style.clickEvent ? 1 : 0) + (s.style.hoverEvent ? 2 : 0);
        r.insertion = s.style.insertion ? "+" + *s.style.insertion : "-";
        const FontDescription* f = s.style.font.get();
        r.font = !f ? "minecraft:default" : f->kind == FontDescription::Resource ? f->id : f->kind == FontDescription::AtlasSprite ? f->id + " " + f->sprite
               : std::string("player ") + (f->hat ? "true " : "false ") + f->profile.string("name");
        r.text = s.text;
        return r;
    }

    void run(const std::filesystem::path& file, const std::filesystem::path& freetype) {
        std::ifstream in(file, std::ios::binary);
        const Bytes data{std::istreambuf_iterator<char>(in), {}};
        Reader r(data);
        pack = r.utf();
        std::vector<std::shared_ptr<Pack>> stack;
        for (int n = r.varint(); n-- > 0;) stack.push_back(Pack::open(std::filesystem::u8path(r.utf())));
        if (stack.size() > 1) stack[1]->launcher = true;  // 둘째는 언제나 에셋 인덱스, 게임에 든 것 (Fonts.java 의 "index")
        const Resources resources(std::move(stack));
        FontOptions options;
        options.uniform = r.boolean(), options.japanese = r.boolean();
        const auto start = std::chrono::steady_clock::now();
        FontManager fonts(resources, freetype, options);
        load = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        // Fonts.java 의 가짜 아틀라스와 같은 자리
        fonts.sprites = [](const std::string& atlas, const std::string& sprite) -> std::optional<FontManager::Uv> {
            if (atlas != "minecraft:blocks" && atlas != "minecraft:items") return std::nullopt;
            const int i = sprite == "minecraft:block/stone" ? 1 : sprite == "minecraft:item/diamond" ? 2 : 0, x = i * 17 + i, y = (atlas == "minecraft:items" ? 20 : 0) + i;
            return FontManager::Uv{float(x) / 100.0f, float(y) / 60.0f, float(x + 16) / 100.0f, float(y + 16) / 60.0f};
        };
        Font any(fonts), strict(fonts, true);
        Language language;

        for (int op; (op = r.u8()) != 0;) {
            if (op == 1) {
                const std::string code = r.utf();
                language = Language::load(resources, code);
                std::uint64_t sum = 0;
                int ours = 0;  // 바닐라에 없는 옵션의 글
                for (const auto& [k, v] : language.entries) k.find("equilient") == k.npos ? sum += hashOf(k + '\0' + v) : ours++;
                const int count = r.i32();
                check("언어", count == int(language.entries.size()) - ours && std::uint64_t(r.i64()) == sum, code + " 바닐라 " + std::to_string(count) + "개, C++ " + std::to_string(language.entries.size()) + "개");
            } else if (op == 2) {
                std::vector<std::string> want(std::size_t(r.varint()));
                for (std::string& s : want) s = r.utf();
                const std::vector<std::string> got = fonts.fonts();
                std::string difference;
                for (const auto& s : want) if (!std::count(got.begin(), got.end(), s)) difference += " 없음 " + s;
                for (const auto& s : got) if (!std::count(want.begin(), want.end(), s)) difference += " 남음 " + s;
                check("폰트 목록", want == got, difference);
            } else if (op == 3) {
                const std::string id = r.utf();
                fonts.metrics(id, 'a');  // 바닐라는 안 쓴 폰트도 첫 페이지를 만들어 둔다
                const std::vector<char32_t> all = fonts.supported(id);
                std::uint64_t h = kSeed;
                for (const char32_t c : all) {
                    h = mix(h, c);
                    for (const bool filter : {false, true}) {
                        const Glyph g = fonts.metrics(id, c, filter);
                        h = mix(mix(mix(h, bits(g.advance)), bits(g.width(true))), bits(g.shadowOffset));
                    }
                }
                const int count = r.i32();
                check("폰트의 모든 글자 폭", count == int(all.size()) && std::uint64_t(r.i64()) == h, id + " 바닐라 " + std::to_string(count) + "자, C++ " + std::to_string(all.size()) + "자");
            } else if (op == 4) {
                text(r, any, strict, fonts, language);
            } else if (op == 6) {
                float v[4];
                for (float& f : v) f = r.f32();
                const auto color = std::uint32_t(r.i32());
                const auto mode = TextMode(r.u8());
                const int light = r.i32();
                Mat4 pose;
                for (float& f : pose.m) f = r.f32();
                const std::vector<Face> want = readFaces(r, mode), got{face(any.background(v[0], v[1], v[2], v[3], color), fonts, pose, light, mode)};
                check("텍스트 판", want == got, "\n    바닐라 " + show(want.at(0)) + "\n    C++    " + show(got[0]));
            } else if (op == 5) {
                std::map<std::string, const GlyphPage*> mine;
                fonts.metrics("minecraft:missing", 'a');
                for (const auto& p : fonts.pages()) mine[p->font + "/" + std::to_string(p->index)] = p.get();
                const int n = r.varint();
                check("페이지 수", n == int(mine.size()), "바닐라 " + std::to_string(n) + ", C++ " + std::to_string(mine.size()));
                for (int i = 0; i < n; i++) {
                    const std::string id = r.utf();
                    const bool colored = r.boolean();
                    const std::uint64_t h = std::uint64_t(r.i64());
                    const auto p = mine.find(id);
                    check("페이지 그림", p != mine.end() && p->second->colored == colored && hashOf(p->second->pixels) == h, id + (p == mine.end() ? " 없음" : ""));
                }
            }
        }
    }

    void text(Reader& r, Font& any, Font& strict, FontManager& fonts, const Language& language) {
        const bool nbt = r.u8() != 0;
        std::string json;
        Bytes bytes;
        if (nbt) {
            const std::size_t n = std::size_t(r.varint());
            const std::uint8_t* p = r.take(n);
            bytes.assign(p, p + n);
        } else {
            json = r.utf();
        }
        const int maxWidth = r.i32();
        const float x = r.f32(), y = r.f32();
        const auto color = std::uint32_t(r.i32());
        const bool shadow = r.boolean();
        const auto background = std::uint32_t(r.i32());
        const auto mode = TextMode(r.u8());
        const int light = r.i32();
        Mat4 pose;
        for (float& f : pose.m) f = r.f32();
        const auto seed = r.i64();
        Font& font = [&]() -> Font& { Font& f = r.boolean() ? strict : any; return f.seed(seed), f; }();
        const bool outline = r.boolean(), valid = r.boolean();

        std::vector<Line> want;
        if (valid) {
            want.resize(std::size_t(r.varint()));
            for (Line& l : want) l = readLine(r, mode);
            if (!outline) for (Line& l : want) for (int i = 0; i < 6; i++) l.presses.push_back({r.f32(), r.f32(), r.i32(), r.i32(), r.i32(), r.i32(), r.i32()});
        }

        std::string id = (nbt ? "NBT " : "JSON ") + (nbt ? std::string(bytes.begin(), bytes.begin() + std::min<std::ptrdiff_t>(90, std::ptrdiff_t(bytes.size()))) : json);
        for (char& c : id) if (std::uint8_t(c) < 32) c = '.';
        std::vector<Line> got;
        std::vector<StyledText> marked;
        bool parsed = true;
        try {
            const Component c = nbt ? Component::fromNbt([&] { Reader b(bytes); return Nbt::read(b); }()) : Component::fromJson(Json::parse(json));
            std::vector<Font::Line> lines;
            if (maxWidth < 0) lines.push_back({flatten(c, language), false});
            else lines = font.splitLines(flatten(c, language), maxWidth);
            for (const Font::Line& line : lines) {
                Line& l = got.emplace_back();
                l.wrapped = line.wrapped;
                const StyledText t = visualOrder(line.parts, true);  // 정답의 아랍 · 히브리 글자는 일부러 순서를 바꾸지 않은 것이다 (Fonts.java 의 Route.FORWARD). 순서는 rightToLeft 가 본다
                for (const StyledRun& s : t) l.runs.push_back(describe(s));
                l.width = font.width(t);
                const PreparedText p = outline ? font.outline(t, x, y, color) : font.prepare(t, x, y, color, shadow, background, mode);
                for (const TextQuad& q : p.quads) l.faces.push_back(face(q, fonts, pose, light, mode));
                if (p.any) l.bounds = {1, p.left, p.top, p.width, p.height};
                StyledText& m = marked.emplace_back();
                for (const StyledRun& s : t) for (const char32_t c : s.text) m.push_back({s.style, std::u32string(1, c)}), m.back().style.insertion = std::to_string(m.size() - 1);
            }
        } catch (const std::exception& e) {
            parsed = false;
            json = e.what();
        }
        check("컴포넌트 읽기", parsed == valid, id + (valid ? " 바닐라는 받음: " + json : " 바닐라는 거절함"));
        if (!valid || !parsed) return;
        check("줄 수", want.size() == got.size(), id + " 바닐라 " + std::to_string(want.size()) + ", C++ " + std::to_string(got.size()));
        for (std::size_t i = 0; i < std::min(want.size(), got.size()); i++) {
            const Line &w = want[i], &g = got[i];
            std::size_t bad = 0;
            while (bad < std::min(w.runs.size(), g.runs.size()) && w.runs[bad] == g.runs[bad]) bad++;
            check("줄의 글자와 스타일", w.runs == g.runs && w.wrapped == g.wrapped, id + " 줄 " + std::to_string(i) + " 묶음 " + std::to_string(bad) + "\n    바닐라 " + (bad < w.runs.size() ? show(w.runs[bad]) : "-") + "\n    C++    " + (bad < g.runs.size() ? show(g.runs[bad]) : "-"));
            check("줄의 폭", w.width == g.width, id + " 바닐라 " + std::to_string(w.width) + ", C++ " + std::to_string(g.width));
            check("줄의 테두리", w.bounds == g.bounds, id);
            for (const Line::Press& p : w.presses) {
                font.seed(seed);
                const Style* s = font.under(marked[i], p.x, p.y, {float(p.px), float(p.py), p.scale, p.shift}, [](const Style&) { return true; });
                const int found = s ? std::stoi(*s->insertion) : -1;
                check(p.found < 0 ? "빈 데를 누름" : "글자를 누름", found == p.found, id + " 줄 " + std::to_string(i) + " 크기 " + std::to_string(p.scale) + " (" + std::to_string(p.px - p.x) + ", " + std::to_string(p.py - p.y) + ") 바닐라 " + std::to_string(p.found) + ", C++ " + std::to_string(found));
            }
            for (std::size_t q = 0; q < std::max(w.faces.size(), g.faces.size()); q++) {
                const bool both = q < w.faces.size() && q < g.faces.size();
                const bool same = both && w.faces[q] == g.faces[q];
                check("면 (정점 넷, 페이지, 파이프라인)", same, same ? "" : id + " 줄 " + std::to_string(i) + " 면 " + std::to_string(q) + "\n    바닐라 " + (q < w.faces.size() ? show(w.faces[q]) : "-") + "\n    C++    " + (q < g.faces.size() ? show(g.faces[q]) : "-"));
            }
        }
    }
};

// 오른쪽부터 쓰는 글. 답은 진짜 바닐라의 FormattedBidiReorder.reorder 에서 받았다 (26.3 과 26.4 가 같다). "글자:색", | 는 묶음의 첫 글자
static void rightToLeft() {
    struct Row { bool rtl; std::vector<std::u16string> parts; const char* want; };
    static const Row kRows[] = {
        {false, {u"\u0645\u0631\u062d\u0628\u0627"}, "fe8e:1 fe92:1 fea3:1 feae:1 |fee3:1"},
        {false, {u"Wave 3: ", u"\u0645\u0631\u062d\u0628\u0627", u" 5/10"}, "|57:1 61:1 76:1 65:1 20:1 33:1 3a:1 20:1 |35:3 2f:3 31:3 30:3 |20:3 fe8e:2 fe92:2 fea3:2 feae:2 |fee3:2"},
        {false, {u"\u05e9\u05dc\u05d5\u05dd (abc) 12"}, "|31:1 32:1 20:1 |28:1 |61:1 62:1 63:1 29:1 20:1 5dd:1 5d5:1 5dc:1 |5e9:1"},
        {false, {u"\u0644\u0627 ok"}, "|6f:1 6b:1 20:1 |fefb:1"},
        {false, {u"\u0645\u0631", u"\u062d\u0628\u0627"}, "fe8e:2 fe92:2 |fea3:2 feae:1 |fee3:1"},
        {false, {u"5/10 (3)"}, "|35:1 2f:1 31:1 30:1 20:1 28:1 33:1 29:1"},
        {false, {u"\ue001\ue002 \u05e9\u05dc\u05d5\u05dd \ue003"}, "|e001:1 e002:1 20:1 5dd:1 5d5:1 5dc:1 |5e9:1 |20:1 e003:1"},
        {false, {u"\u00a7a\u05e9\u05dc\u00a7c\u05d5\u05dd x"}, "|78:ff5555 20:ff5555 5dd:ff5555 |5d5:ff5555 5dc:55ff55 |5e9:55ff55"},
        {false, {u"\u0644\u0627", u"\u0628\u0628"}, "|fe90:2 fe91:1 |fefb:1"},
        {false, {u"Hello [x]"}, "|48:1 65:1 6c:1 6c:1 6f:1 20:1 5b:1 78:1 5d:1"},
        {false, {u"\U0001e900\U0001e901 a"}, "|61:1 20:1 1e901:1 |1e900:1"},
        {false, {u"x\u202eabc\u202c y"}, "|78:1 63:1 62:1 61:1 |202e:1 |202c:1 20:1 79:1"},
        {false, {u"\ud55c\uae00 ", u"\u05e9\u05dc\u05d5\u05dd", u"!"}, "|d55c:1 ae00:1 20:1 5dd:2 5d5:2 5dc:2 |5e9:2 |21:3"},
        {false, {u"- "}, "|2d:1 20:1"},
        {false, {u""}, ""},
        {true, {u"\u0645\u0631\u062d\u0628\u0627"}, "fe8e:1 fe92:1 fea3:1 feae:1 |fee3:1"},
        {true, {u"Wave 3: ", u"\u0645\u0631\u062d\u0628\u0627", u" 5/10"}, "|57:1 61:1 76:1 65:1 20:1 33:1 3a:1 20:1 |35:3 2f:3 31:3 30:3 |20:3 fe8e:2 fe92:2 fea3:2 feae:2 |fee3:2"},
        {true, {u"\u05e9\u05dc\u05d5\u05dd (abc) 12"}, "|31:1 32:1 20:1 |28:1 |61:1 62:1 63:1 29:1 20:1 5dd:1 5d5:1 5dc:1 |5e9:1"},
        {true, {u"\u0644\u0627 ok"}, "|6f:1 6b:1 20:1 |fefb:1"},
        {true, {u"\u0645\u0631", u"\u062d\u0628\u0627"}, "fe8e:2 fe92:2 |fea3:2 feae:1 |fee3:1"},
        {true, {u"5/10 (3)"}, "|28:1 |33:1 29:1 |20:1 |35:1 2f:1 31:1 30:1"},
        {true, {u"\ue001\ue002 \u05e9\u05dc\u05d5\u05dd \ue003"}, "|e001:1 e002:1 20:1 5dd:1 5d5:1 5dc:1 |5e9:1 |20:1 e003:1"},
        {true, {u"\u00a7a\u05e9\u05dc\u00a7c\u05d5\u05dd x"}, "|78:ff5555 20:ff5555 5dd:ff5555 |5d5:ff5555 5dc:55ff55 |5e9:55ff55"},
        {true, {u"\u0644\u0627", u"\u0628\u0628"}, "|fe90:2 fe91:1 |fefb:1"},
        {true, {u"Hello [x]"}, "|48:1 65:1 6c:1 6c:1 6f:1 20:1 5b:1 78:1 5d:1"},
        {true, {u"\U0001e900\U0001e901 a"}, "|61:1 20:1 1e901:1 |1e900:1"},
        {true, {u"x\u202eabc\u202c y"}, "|78:1 63:1 62:1 61:1 |202e:1 |202c:1 20:1 79:1"},
        {true, {u"\ud55c\uae00 ", u"\u05e9\u05dc\u05d5\u05dd", u"!"}, "|d55c:1 ae00:1 20:1 5dd:2 5d5:2 5dc:2 |5e9:2 |21:3"},
        {true, {u"- "}, "20:1 |2d:1"},
        {true, {u""}, ""},
    };
    for (const Row& row : kRows) {
        std::vector<mc::TextPart> parts;
        for (const auto& text : row.parts) {
            mc::Style style;
            style.color = std::uint32_t(parts.size() + 1);
            parts.push_back({style, text});
        }
        mc::Language::rightToLeft = row.rtl;
        std::string got;
        for (const mc::StyledRun& run : mc::visualOrder(parts))
            for (std::size_t i = 0; i < run.text.size(); i++) {
                char one[40];
                std::snprintf(one, sizeof one, "%s%s%x:%x", got.empty() ? "" : " ", i == (run.back ? run.text.size() - 1 : 0) ? "|" : "", unsigned(run.text[i]), run.style.color.value_or(0));
                got += one;
            }
        mc::Language::rightToLeft = false;
        if (got != row.want) throw std::runtime_error(std::string("오른쪽부터 쓰는 글: 바닐라 ") + row.want + " / 우리 " + got);
    }
}

int wmain(int argc, wchar_t** argv) try {
    rightToLeft();
    SetConsoleOutputCP(CP_UTF8);
    if (argc != 3) return std::puts("사용: verify_fonts <oracle 폴더> <freetype.dll>"), 2;
    std::vector<std::filesystem::path> files;
    for (const auto& f : std::filesystem::directory_iterator(argv[1])) files.push_back(f.path());
    std::sort(files.begin(), files.end());
    std::vector<Checker> results(files.size());
    // 폰트가 많은 팩은 혼자 메모리를 500MB 쯤 쓴다. 가장 큰 것을 따로 돌리고 나머지는 둘씩 돌린다
    std::vector<std::size_t> order(files.size());
    std::iota(order.begin(), order.end(), std::size_t(0));
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return std::filesystem::file_size(files[a]) > std::filesystem::file_size(files[b]); });
    std::atomic<std::size_t> next{0};
    const auto work = [&](std::size_t end) {
        for (std::size_t n; (n = next++) < end;) try {
            results[order[n]].run(files[order[n]], argv[2]);
        } catch (const std::exception& e) {
            results[order[n]].check("검사 진행", false, e.what());
        }
    };
    work(std::min<std::size_t>(1, files.size()));
    next = 1;
    std::thread other([&] { work(files.size()); });
    work(files.size());
    other.join();

    std::map<std::string, std::pair<int, int>> sums;
    int bad = 0;
    for (const Checker& c : results) {
        int total = 0, same = 0;
        for (const auto& [what, n] : c.counts) total += n.first, same += n.second, sums[what].first += n.first, sums[what].second += n.second;
        bad += total - same;
        std::printf("%-20s 비교 %7d개 중 %7d개 같음 (폰트 불러오기 %.0fms)\n", c.pack.c_str(), total, same, c.load * 1000);
        for (const std::string& p : c.problems) std::printf("  다름  %s\n", p.c_str());
    }
    for (const auto& [what, n] : sums) std::printf("  %s: %d / %d\n", what.c_str(), n.second, n.first);
    std::printf("%s: 팩 %zu개, 다른 것 %d개\n", bad || files.empty() ? "실패" : "통과", files.size(), bad);
    return bad || files.empty() ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 2;
}
