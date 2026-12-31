#include "bidi.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>

namespace mc {
namespace {

struct Icu {
    using Error = int;  // 0 보다 크면 실패
    int (*shape)(const char16_t*, int, char16_t*, int, std::uint32_t, Error*) = nullptr;
    void* (*open)() = nullptr;
    void (*close)(void*) = nullptr;
    void (*set)(void*, const char16_t*, int, std::uint8_t, std::uint8_t*, Error*) = nullptr;
    int (*runs)(void*, Error*) = nullptr;
    int (*run)(void*, int, int*, int*) = nullptr;  // 1 이면 오른쪽부터
    int (*mirror)(int) = nullptr;
    bool ready = false;

    Icu() {
        const HMODULE dll = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll) return;
        const auto find = [&](auto& to, const char* name) { return (to = reinterpret_cast<std::decay_t<decltype(to)>>(reinterpret_cast<void*>(GetProcAddress(dll, name)))) != nullptr; };
        ready = find(shape, "u_shapeArabic") && find(open, "ubidi_open") && find(close, "ubidi_close") && find(set, "ubidi_setPara") && find(runs, "ubidi_countRuns") &&
                find(run, "ubidi_getVisualRun") && find(mirror, "u_charMirror");
    }
};

}  // namespace

bool turnsText(std::u16string_view text) {
    return std::any_of(text.begin(), text.end(), [](char16_t c) {
        return c >= 0x590 && (c <= 0x8FF || c == 0x200F || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFE) ||
                              c == 0xD802 || c == 0xD803 || c == 0xD83A || c == 0xD83B);  // 뒤의 넷은 U+10800~10FFF 와 U+1E800~1EFFF 의 앞쪽 절반
    });
}

std::optional<StyledText> bidi(const std::vector<TextPart>& parts, bool rightToLeft) {
    static const Icu icu;
    if (!icu.ready) return std::nullopt;
    std::u16string plain;
    std::vector<Style> styles;
    std::vector<int> styleOf;  // 글자마다
    for (const TextPart& part : parts)
        decompose(part.text, part.style, part.style, [&](int, const Style& style, char32_t c) {
            if (styles.empty() || !(styles.back() == style)) styles.push_back(style);
            if (c < 0x10000) plain += char16_t(c);
            else plain += {char16_t(0xD800 + ((c - 0x10000) >> 10)), char16_t(0xDC00 + ((c - 0x10000) & 0x3FF))};
            styleOf.resize(plain.size(), int(styles.size()) - 1);
            return true;
        });
    if (plain.empty()) return StyledText{};
    Icu::Error error = 0;
    std::u16string shaped(plain.size() * 2 + 8, u'\0');
    const int size = icu.shape(plain.data(), int(plain.size()), shaped.data(), int(shaped.size()), 8 /* U_SHAPE_LETTERS_SHAPE */, &error);
    if (error > 0 || size < 0 || std::size_t(size) > shaped.size()) shaped = plain;
    else shaped.resize(std::size_t(size));
    // 이어 쓰다 글자가 줄어도 스타일은 줄기 전의 자리로 찾는다. 바닐라의 버릇이다 (SubStringSource)
    const auto styleAt = [&](int i) { return styleOf[std::min(std::size_t(i), styleOf.size() - 1)]; };
    void* const order = icu.open();
    if (!order) return std::nullopt;
    error = 0;
    icu.set(order, shaped.data(), int(shaped.size()), rightToLeft ? 0xFF : 0xFE, nullptr, &error);  // 첫 글자가 바탕 방향을 정한다. 정할 글자가 없으면 언어의 방향
    const int count = error > 0 ? -1 : icu.runs(order, &error);
    std::optional<StyledText> out;
    if (count >= 0 && error <= 0) out.emplace();
    for (int i = 0; out && i < count; i++) {
        int start = 0, length = 0;
        const bool back = icu.run(order, i, &start, &length) == 1;
        StyledText run;
        for (int at = start; at < start + length;) {
            const char16_t c = shaped[std::size_t(at)], next = at + 1 < start + length ? shaped[std::size_t(at) + 1] : u'\0';
            const bool pair = c >= 0xD800 && c < 0xDC00 && next >= 0xDC00 && next < 0xE000;
            const char32_t whole = pair ? 0x10000 + ((char32_t(c) - 0xD800) << 10) + (char32_t(next) - 0xDC00) : c;
            if (at == start || styleAt(at) != styleAt(at - 1)) run.push_back({styles[std::size_t(styleAt(at))], {}, back});
            run.back().text += back ? char32_t(icu.mirror(int(whole))) : whole;
            at += pair ? 2 : 1;
        }
        if (back) {
            std::reverse(run.begin(), run.end());
            for (StyledRun& one : run) std::reverse(one.text.begin(), one.text.end());
        }
        std::move(run.begin(), run.end(), std::back_inserter(*out));
    }
    icu.close(order);
    return out;
}

}  // namespace mc
