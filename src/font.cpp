#include "font.h"

#include "image.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <random>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace mc {
namespace {

// 자바의 (int) 변환: 넘치면 끝값, NaN 은 0
int javaInt(double v) { return std::isnan(v) ? 0 : int(std::clamp(v, -2147483648.0, 2147483647.0)); }
int ceilInt(float v) { return javaInt(std::ceil(double(v))); }
int floorInt(float v) { return javaInt(std::floor(double(v))); }
int javaRound(float v) { return javaInt(std::floor(double(v) + 0.5)); }

struct Unbaked {
    Glyph glyph;                // 폭만 채워져 있다
    int width = 0, height = 0;  // 그림의 픽셀 크기. 0 이면 그림 없는 글자
    bool colored = true;
    float oversample = 1, left = 0, top = 0;
};

class Provider {
public:
    virtual ~Provider() = default;
    std::vector<char32_t> codepoints;  // 오름차순

    int find(char32_t c) const {
        const auto it = std::lower_bound(codepoints.begin(), codepoints.end(), c);
        return it != codepoints.end() && *it == c ? int(it - codepoints.begin()) : -1;
    }
    virtual Unbaked glyph(int i) = 0;
    virtual void draw(int, std::uint8_t*, std::size_t) {}  // 페이지의 자리에 그린다 (한 줄 바이트 수)

protected:
    // 같은 글자가 여러 번 나오면 마지막 것이 남는다
    template <class T>
    std::vector<T> arrange(std::vector<std::pair<char32_t, T>>& raw) {
        const auto before = [](const auto& a, const auto& b) { return a.first < b.first; };
        if (!std::is_sorted(raw.begin(), raw.end(), before)) std::stable_sort(raw.begin(), raw.end(), before);
        std::vector<T> out;
        for (std::size_t i = 0; i < raw.size(); i++)
            if (i + 1 == raw.size() || raw[i + 1].first != raw[i].first) codepoints.push_back(raw[i].first), out.push_back(std::move(raw[i].second));
        return out;
    }
};

class SpaceProvider : public Provider {
public:
    explicit SpaceProvider(std::vector<std::pair<char32_t, float>> raw) : advances(arrange(raw)) {}
    Unbaked glyph(int i) override {
        Unbaked u;
        u.glyph.advance = advances[std::size_t(i)];
        return u;
    }

private:
    std::vector<float> advances;
};

class BitmapProvider : public Provider {
public:
    BitmapProvider(std::shared_ptr<const Image> source, int height, int ascent, const std::vector<std::u32string>& grid)
        : image(std::move(source)), glyphWidth(image->width / int(grid[0].size())), glyphHeight(image->height / int(grid.size())), scale(float(height) / float(glyphHeight)), ascent(ascent) {
        std::vector<std::pair<char32_t, Cell>> raw;
        for (int row = 0; row < int(grid.size()); row++)
            for (int column = 0; column < int(grid[0].size()); column++)
                if (const char32_t c = grid[std::size_t(row)][std::size_t(column)]) {
                    const int x = column * glyphWidth, y = row * glyphHeight;
                    raw.push_back({c, {x, y, float(javaInt(0.5 + double(float(inkWidth(x, y)) * scale)) + 1)}});
                }
        cells = arrange(raw);
    }

    Unbaked glyph(int i) override {
        Unbaked u;
        u.glyph.advance = cells[std::size_t(i)].advance;
        u.width = glyphWidth, u.height = glyphHeight;
        u.oversample = 1.0f / scale, u.top = 7.0f - float(ascent);
        return u;
    }
    void draw(int i, std::uint8_t* to, std::size_t stride) override {
        const Cell& c = cells[std::size_t(i)];
        for (int y = 0; y < glyphHeight; y++, to += stride)
            std::copy_n(image->rgba.begin() + (std::ptrdiff_t(c.y + y) * image->width + c.x) * 4, glyphWidth * 4, to);
    }

private:
    struct Cell { int x, y; float advance; };
    std::shared_ptr<const Image> image;
    int glyphWidth, glyphHeight;
    float scale;
    int ascent;
    std::vector<Cell> cells;

    int inkWidth(int x0, int y0) const {
        for (int w = glyphWidth; w > 0; w--)
            for (int y = 0; y < glyphHeight; y++)
                if (image->rgba[(std::size_t(y0 + y) * std::size_t(image->width) + std::size_t(x0 + w - 1)) * 4 + 3]) return w;
        return 0;
    }
};

struct SizeOverride { char32_t from, to; int left, right; };

std::uint32_t little(const std::string& s, std::size_t at, int n) {
    if (at + std::size_t(n) > s.size()) throw std::runtime_error("zip 이 깨졌음");
    std::uint32_t v = 0;
    for (int i = n; i-- > 0;) v = v << 8 | std::uint8_t(s[at + std::size_t(i)]);
    return v;
}

// zip 안의 .hex 파일을 든 순서대로 푼다 (바닐라는 ZipInputStream 으로 훑는다. 폴더 안에 있어도 읽는다)
std::vector<std::vector<std::uint8_t>> hexFiles(const std::string& zip) {
    std::map<std::uint32_t, std::array<std::uint32_t, 3>> entries;  // 자리 -> 압축 방식, 압축된 크기, 풀린 크기
    const std::size_t end = zip.rfind("PK\5\6");
    if (end == std::string::npos) return {};
    std::size_t at = little(zip, end + 16, 4);
    for (std::uint32_t n = little(zip, end + 10, 2); n-- > 0;) {
        const std::size_t name = little(zip, at + 28, 2);
        if (name >= 4 && at + 46 + name <= zip.size() && zip.compare(at + 42 + name, 4, ".hex") == 0)
            entries[little(zip, at + 42, 4)] = {little(zip, at + 10, 2), little(zip, at + 20, 4), little(zip, at + 24, 4)};
        at += 46 + name + little(zip, at + 30, 2) + little(zip, at + 32, 2);
    }
    std::vector<std::vector<std::uint8_t>> out;
    for (const auto& [offset, e] : entries) {
        const std::size_t data = std::size_t(offset) + 30 + little(zip, offset + 26, 2) + little(zip, offset + 28, 2);
        if (data + e[1] > zip.size()) throw std::runtime_error("zip 이 깨졌음");
        const auto* packed = reinterpret_cast<const std::uint8_t*>(zip.data()) + data;
        std::vector<std::uint8_t> text(packed, packed + (e[0] == 0 ? e[1] : 0));
        if (e[0] != 0) {
            text.resize(e[2]);
            if (e[0] != 8 || (e[2] && !inflateRaw(packed, e[1], text))) throw std::runtime_error("zip 안의 파일을 풀 수 없음");
        }
        out.push_back(std::move(text));
    }
    return out;
}

class UnihexProvider : public Provider {
public:
    UnihexProvider(const std::string& zip, const std::vector<SizeOverride>& overrides) {
        std::vector<std::pair<char32_t, Cell>> raw;
        for (const auto& file : hexFiles(zip)) read(file, raw);
        cells = arrange(raw);
        for (std::size_t i = 0; i < cells.size(); i++) {
            const auto o = std::find_if(overrides.begin(), overrides.end(), [&](const SizeOverride& s) { return s.from <= codepoints[i] && codepoints[i] <= s.to; });
            if (o != overrides.end()) cells[i].left = o->left, cells[i].right = o->right;
        }
    }

    Unbaked glyph(int i) override {
        const Cell& c = cells[std::size_t(i)];
        Unbaked u;
        u.width = c.right - c.left + 1, u.height = 16, u.oversample = 2;
        u.glyph.advance = float(u.width / 2 + 1), u.glyph.boldOffset = u.glyph.shadowOffset = 0.5f;
        return u;
    }
    void draw(int i, std::uint8_t* to, std::size_t stride) override {
        const Cell& c = cells[std::size_t(i)];
        for (int y = 0; y < 16; y++, to += stride)
            for (int x = c.left; x <= c.right; x++)
                std::fill_n(to + (x - c.left) * 4, 4, x >= 0 && x < 32 && (c.rows[y] >> (31 - x) & 1) ? std::uint8_t(255) : std::uint8_t(0));
    }

private:
    struct Cell { std::uint32_t rows[16]; int left, right; };  // 줄마다 맨 왼쪽 점이 맨 윗자리 비트
    std::vector<Cell> cells;

    // "코드:16진수 그림" 줄들. 바닐라처럼 대문자만 받고, 하나라도 이상하면 파일 전체를 버린다
    static void read(const std::vector<std::uint8_t>& file, std::vector<std::pair<char32_t, Cell>>& out) {
        static const std::array<std::int8_t, 256> hex = [] {
            std::array<std::int8_t, 256> t;
            t.fill(-1);
            for (int i = 0; i < 16; i++) t[std::size_t("0123456789ABCDEF"[i])] = std::int8_t(i);
            return t;
        }();
        const auto digit = [&](std::size_t p) { return hex[file[p]] >= 0 ? std::uint32_t(hex[file[p]]) : throw std::runtime_error("unihex 에 16진수가 아닌 글자가 있음"); };
        for (std::size_t p = 0; p < file.size();) {
            const std::size_t colon = std::size_t(std::find(file.begin() + std::ptrdiff_t(p), file.end(), std::uint8_t(':')) - file.begin());
            if (colon == file.size() || colon - p < 4 || colon - p > 6) throw std::runtime_error("unihex 줄이 잘못됨");
            char32_t c = 0;
            for (; p < colon; p++) c = c << 4 | digit(p);
            const std::size_t end = std::size_t(std::find(file.begin() + std::ptrdiff_t(++p), file.end(), std::uint8_t('\n')) - file.begin()), perRow = (end - p) / 16;
            if (perRow * 16 != end - p || perRow == 0 || perRow > 8 || perRow % 2 || c > 0x10FFFF) throw std::runtime_error("unihex 줄이 잘못됨");
            Cell cell{};
            std::uint32_t mask = 0;
            for (std::uint32_t& row : cell.rows) {
                for (std::size_t i = 0; i < perRow; i++) row = row << 4 | digit(p++);
                mask |= row <<= 32 - perRow * 4;
            }
            cell.right = int(perRow) * 4;  // 빈 글자
            if (mask) {
                for (cell.left = 0; !(mask >> (31 - cell.left) & 1);) cell.left++;
                for (cell.right = 31; !(mask >> (31 - cell.right) & 1);) cell.right--;
            }
            out.emplace_back(c, cell);
            p = end + 1;
        }
    }
};

// FreeType 에서 쓰는 것만. long 이 4바이트인 윈도우 배치라 LWJGL 의 freetype.dll 과 맞는다
struct FtVector { long x, y; };
struct FtBitmap { unsigned rows, width; int pitch; const std::uint8_t* buffer; unsigned short grays; unsigned char pixelMode, paletteMode; void* palette; };
struct FtGlyphSlot { void *library, *face, *next; unsigned index; void* generic[2]; long metrics[8], linearAdvance[2]; FtVector advance; int format; FtBitmap bitmap; int left, top; };
struct FtFace {
    long counts[5];
    char *family, *style;
    int fixedSizes; void* sizes;
    int charmapCount; void* charmaps;
    void* generic[2];
    long box[4];
    unsigned short unitsPerEm; short metrics[7];
    FtGlyphSlot* glyph;
};

struct FreeType {
    HMODULE dll;
    void* library = nullptr;
    int (*FT_Init_FreeType)(void**);
    int (*FT_Done_FreeType)(void*);
    int (*FT_New_Memory_Face)(void*, const void*, long, long, FtFace**);
    int (*FT_Done_Face)(FtFace*);
    const char* (*FT_Get_Font_Format)(FtFace*);
    int (*FT_Select_Charmap)(FtFace*, int);
    int (*FT_Set_Pixel_Sizes)(FtFace*, unsigned, unsigned);
    void (*FT_Set_Transform)(FtFace*, void*, const FtVector*);
    unsigned long (*FT_Get_First_Char)(FtFace*, unsigned*);
    unsigned long (*FT_Get_Next_Char)(FtFace*, unsigned long, unsigned*);
    int (*FT_Load_Glyph)(FtFace*, unsigned, std::int32_t);

    explicit FreeType(const std::filesystem::path& path) : dll(LoadLibraryW(std::filesystem::absolute(path).c_str())) {
        if (!dll) throw std::runtime_error("freetype.dll 을 열 수 없음: " + path.u8string());
        const auto get = [&](auto& f, const char* name) {
            f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(reinterpret_cast<void*>(GetProcAddress(dll, name)));
            if (!f) throw std::runtime_error(std::string("freetype.dll 에 없음: ") + name);
        };
#define GET(name) get(name, #name)
        GET(FT_Init_FreeType), GET(FT_Done_FreeType), GET(FT_New_Memory_Face), GET(FT_Done_Face), GET(FT_Get_Font_Format), GET(FT_Select_Charmap);
        GET(FT_Set_Pixel_Sizes), GET(FT_Set_Transform), GET(FT_Get_First_Char), GET(FT_Get_Next_Char), GET(FT_Load_Glyph);
#undef GET
        if (FT_Init_FreeType(&library)) throw std::runtime_error("FreeType 을 시작할 수 없음");
    }
    ~FreeType() {
        FT_Done_FreeType(library);
        FreeLibrary(dll);
    }
    FreeType(const FreeType&) = delete;
};

class TtfProvider : public Provider {
public:
    TtfProvider(FreeType& ft, std::shared_ptr<const std::string> source, float size, float oversample, float shiftX, float shiftY, const std::u32string& skip)
        : ft(ft), file(std::move(source)), face(nullptr, ft.FT_Done_Face), oversample(oversample) {
        FtFace* opened = nullptr;
        if (ft.FT_New_Memory_Face(ft.library, file->data(), long(file->size()), 0, &opened)) throw std::runtime_error("ttf 를 읽을 수 없음");
        face.reset(opened);
        const char* format = ft.FT_Get_Font_Format(opened);
        if (!format || std::string_view(format) != "TrueType") throw std::runtime_error("TTF 가 아님");
        if (ft.FT_Select_Charmap(opened, 0x756E6963)) throw std::runtime_error("유니코드 글자표가 없음");  // 'unic'
        const unsigned pixels = unsigned(javaRound(size * oversample));
        ft.FT_Set_Pixel_Sizes(opened, pixels, pixels);
        const FtVector shift{javaRound(shiftX * oversample * 64.0f), javaRound(-shiftY * oversample * 64.0f)};
        ft.FT_Set_Transform(opened, nullptr, &shift);
        unsigned index = 0;
        for (unsigned long c = ft.FT_Get_First_Char(opened, &index); index; c = ft.FT_Get_Next_Char(opened, c, &index)) {
            if (c > 0x10FFFF) throw std::runtime_error("ttf 의 글자표가 깨졌음");
            if (skip.find(char32_t(c)) == std::u32string::npos) codepoints.push_back(char32_t(c)), indices.push_back(index);
        }
    }

    Unbaked glyph(int i) override {
        Unbaked u;
        if (ft.FT_Load_Glyph(face.get(), indices[std::size_t(i)], 1 << 22 | 1 << 3)) return u;  // BITMAP_METRICS_ONLY | NO_BITMAP
        const FtGlyphSlot& g = *face->glyph;
        u.glyph.advance = float(g.advance.x) / 64.0f / oversample;
        u.width = int(g.bitmap.width), u.height = int(g.bitmap.rows);
        u.colored = false, u.oversample = oversample;
        u.left = float(g.left) / oversample, u.top = 7.0f - float(g.top) / oversample;
        return u;
    }
    void draw(int i, std::uint8_t* to, std::size_t stride) override {
        const Unbaked u = glyph(i);
        if (ft.FT_Load_Glyph(face.get(), indices[std::size_t(i)], 1 << 2)) return;  // RENDER
        const FtBitmap& b = face->glyph->bitmap;
        if (b.pixelMode != 2 || int(b.width) != u.width || int(b.rows) != u.height) return;  // 바닐라는 여기서 예외로 멈춘다
        for (int y = 0; y < u.height; y++, to += stride) std::copy_n(b.buffer + std::ptrdiff_t(y) * u.width, u.width, to);
    }

private:
    FreeType& ft;
    std::shared_ptr<const std::string> file;  // FreeType 이 계속 들여다본다
    std::unique_ptr<FtFace, int (*)(FtFace*)> face;
    float oversample;
    std::vector<unsigned> indices;
};

struct Slot {  // DynamicAtlasTree
    int x, y, width, height;
    bool occupied = false;
    std::unique_ptr<Slot> first, second;

    const Slot* insert(int w, int h) {
        if (first) {
            const Slot* s = first->insert(w, h);
            return s ? s : second->insert(w, h);
        }
        if (occupied || w > width || h > height) return nullptr;
        if (w == width && h == height) {
            occupied = true;
            return this;
        }
        const bool sideways = width - w > height - h;
        first.reset(sideways ? new Slot{x, y, w, height} : new Slot{x, y, width, h});
        second.reset(sideways ? new Slot{x + w + 1, y, width - w - 1, height} : new Slot{x, y + h + 1, width, height - h - 1});
        return first->insert(w, h);
    }
};

bool isFishy(const Glyph& g) {
    if (g.advance < 0.0f || g.advance > 32.0f) return true;
    const float bold = g.width(true);
    return bold < 0.0f || bold > 32.0f;
}

struct FontSet {  // FontSet + GlyphStitcher
    std::string id;
    std::vector<std::shared_ptr<Provider>> providers;  // 앞의 것이 이긴다
    std::vector<std::unique_ptr<GlyphPage>>* pages = nullptr;
    Glyph missing, white;

    // 처음 쓸 때: 앞의 것들에 모두 가려진 제공자를 빼고, 첫 페이지에 빈 네모와 흰 칸을 붙인다
    void start() {
        if (!sheets.empty()) return;
        std::vector<bool> seen(0x110000);
        std::vector<std::shared_ptr<Provider>> used;
        for (const auto& p : providers) {
            bool any = false;
            for (const char32_t c : p->codepoints)
                if (!seen[c]) seen[c] = any = true;
            if (any) used.push_back(p);
        }
        providers = std::move(used);
        const auto box = [&](bool filled) {
            Unbaked u;
            u.glyph.advance = 6, u.width = 5, u.height = 8;
            return stitch(u, [&](std::uint8_t* to, std::size_t stride) {
                for (int y = 0; y < 8; y++)
                    for (int x = 0; x < 5; x++) std::fill_n(to + std::size_t(y) * stride + x * 4, 4, std::uint8_t(filled || x == 0 || x == 4 || y == 0 || y == 7 ? 255 : 0));
            });
        };
        missing = box(false);
        white = box(true);
    }

    Glyph get(char32_t c, bool strict) {
        start();
        const auto [it, fresh] = cache.try_emplace(c);
        Entry& e = it->second;
        if (fresh) e = find(c);
        Baked& b = strict && !e.same ? e.strict : e.any;
        if (!b.from) return missing;
        if (!b.done) {
            const Unbaked u = b.from->glyph(b.index);
            b.glyph = u.width > 0 && u.height > 0 ? stitch(u, [&](std::uint8_t* to, std::size_t stride) { b.from->draw(b.index, to, stride); }) : u.glyph;
            b.done = true;
        }
        return b.glyph;
    }

    Glyph metrics(char32_t c, bool strict) {
        start();
        const Entry e = find(c);
        const Baked& b = strict && !e.same ? e.strict : e.any;
        return b.from ? b.from->glyph(b.index).glyph : missing;
    }

    // §k 가 바꿔 끼울 후보: 폭(올림)이 같은 글자들. 바닐라의 목록 순서는 해시 순서지만 고르게 뽑으므로 순서는 뜻이 없다
    const std::vector<char32_t>& ofWidth(int width) {
        start();
        if (byWidth.empty()) {
            std::vector<bool> seen(0x110000);
            for (const auto& p : providers)
                for (std::size_t i = 0; i < p->codepoints.size(); i++)
                    if (const char32_t c = p->codepoints[i]; !seen[c]) seen[c] = true, byWidth[ceilInt(p->glyph(int(i)).glyph.advance)].push_back(c);
            for (auto& [w, list] : byWidth) std::sort(list.begin(), list.end());
        }
        return byWidth[width];
    }

private:
    struct Baked { Provider* from = nullptr; int index = 0; bool done = false; Glyph glyph; };
    struct Entry { Baked any, strict; bool same = false; };  // strict: 폭이 이상하지 않은 첫 글자
    struct Sheet { int page; Slot tree; };
    std::unordered_map<char32_t, Entry> cache;
    std::vector<Sheet> sheets;
    std::unordered_map<int, std::vector<char32_t>> byWidth;

    Entry find(char32_t c) const {  // computeGlyphInfo
        Entry e;
        for (const auto& p : providers) {
            const int i = p->find(c);
            if (i < 0) continue;
            const bool fishy = isFishy(p->glyph(i).glyph);
            if (!e.any.from) e.any.from = p.get(), e.any.index = i, e.same = !fishy;
            else if (!fishy) e.strict.from = p.get(), e.strict.index = i;
            if (!fishy) break;
        }
        return e;
    }

    template <class Draw>
    Glyph stitch(const Unbaked& u, Draw&& draw) {
        for (std::size_t i = 0;; i++) {
            const bool fresh = i == sheets.size();
            if (fresh) {
                auto page = std::make_unique<GlyphPage>();
                page->font = id, page->index = int(i), page->colored = u.colored;
                page->pixels.resize(std::size_t(GlyphPage::kSize * GlyphPage::kSize * (u.colored ? 4 : 1)));
                pages->push_back(std::move(page));
                sheets.push_back({int(pages->size()) - 1, {0, 0, GlyphPage::kSize, GlyphPage::kSize}});
            }
            GlyphPage& page = *(*pages)[std::size_t(sheets[i].page)];
            if (const Slot* s = page.colored == u.colored ? sheets[i].tree.insert(u.width, u.height) : nullptr) {
                const std::size_t bytes = u.colored ? 4 : 1, stride = GlyphPage::kSize * bytes;
                draw(page.pixels.data() + std::size_t(s->y) * stride + std::size_t(s->x) * bytes, stride);
                page.revision++;
                Glyph g = u.glyph;
                g.kind = Glyph::Sheet, g.page = sheets[i].page;
                g.u0 = (float(s->x) + 0.01f) / 256.0f, g.u1 = (float(s->x) - 0.01f + float(u.width)) / 256.0f;
                g.v0 = (float(s->y) + 0.01f) / 256.0f, g.v1 = (float(s->y) - 0.01f + float(u.height)) / 256.0f;
                g.left = u.left, g.right = u.left + float(u.width) / u.oversample;
                g.up = u.top, g.down = u.top + float(u.height) / u.oversample;
                return g;
            }
            if (fresh) return missing;  // 256 보다 큰 글자: 바닐라도 빈 페이지만 하나 늘리고 빈 네모를 그린다
        }
    }
};

struct Filter { std::optional<bool> uniform, japanese; };
struct Definition {
    Filter filter;
    std::string reference;                             // 다른 폰트를 끼워 넣는다
    std::function<std::shared_ptr<Provider>()> load;   // reference 가 아니면
    std::shared_ptr<Provider> provider;
};

struct Loader {  // GlyphProviderDefinition 과 그 load 들
    const Resources& resources;
    FreeType& ft;
    std::unordered_map<std::string, std::shared_ptr<const Image>> images;  // 같은 그림을 여러 폰트가 쓴다
    std::unordered_map<std::string, std::shared_ptr<const std::string>> files;

    static std::pair<std::string, std::string> identifier(const Json& j) {
        auto id = splitId(j.string());
        if (id.first == ".." || !validNamespace(id.first) || !validPath(id.second)) throw JsonError("이름이 잘못됨: " + j.string());
        return id;
    }
    static char32_t codepoint(const std::string& s) {
        const std::u32string c = utf32(s);
        return c.size() == 1 ? c[0] : throw JsonError("글자 하나가 아님: " + s);
    }

    std::shared_ptr<const std::string> file(const std::string& id) {
        auto& f = files[id];
        if (!f) {
            auto data = resources.read(id);
            if (!data) throw std::runtime_error("파일이 없음: " + id);
            f = std::make_shared<const std::string>(std::move(*data));
        }
        return f;
    }
    std::shared_ptr<const Image> image(const std::string& id) {
        auto& i = images[id];
        if (!i) {
            const auto data = resources.read(id);
            auto decoded = data ? Image::decode(data->data(), data->size()) : std::nullopt;
            if (!decoded) throw std::runtime_error("그림을 읽을 수 없음: " + id);
            i = std::make_shared<const Image>(std::move(*decoded));
        }
        return i;
    }

    // 모양이 하나라도 틀리면 JsonError. 그러면 바닐라는 그 파일 전체를 없는 것으로 친다
    Definition parse(const Json& j) {
        Definition d;
        if (const Json* f = j.find("filter"))
            for (const auto& [option, on] : f->fields()) {
                if (option != "uniform" && option != "jp") throw JsonError("모르는 filter: " + option);
                (option == "jp" ? d.filter.japanese : d.filter.uniform) = on.boolean();
            }
        const std::string& type = j.at("type").string();
        if (type == "reference") {
            const auto [ns, path] = identifier(j.at("id"));
            d.reference = ns + ":" + path;
        } else if (type == "space") {
            std::vector<std::pair<char32_t, float>> advances;
            for (const auto& [c, advance] : j.at("advances").fields()) advances.emplace_back(codepoint(c), advance.f32());
            d.load = [advances] { return std::make_shared<SpaceProvider>(advances); };
        } else if (type == "bitmap") {
            const auto [ns, path] = identifier(j.at("file"));
            const int height = j.integer("height", 8), ascent = j.at("ascent").integer();
            std::vector<std::u32string> grid;
            for (const Json& row : j.at("chars").items()) grid.push_back(utf32(row.string()));
            if (grid.empty() || grid[0].empty() || std::any_of(grid.begin(), grid.end(), [&](const auto& row) { return row.size() != grid[0].size(); })) throw JsonError("chars 의 줄 길이가 다름");
            if (ascent > height) throw JsonError("ascent 가 height 보다 큼");
            d.load = [this, id = ns + ":textures/" + path, height, ascent, grid] { return std::make_shared<BitmapProvider>(image(id), height, ascent, grid); };
        } else if (type == "ttf") {
            const auto [ns, path] = identifier(j.at("file"));
            const float size = j.f32("size", 11), oversample = j.f32("oversample", 1);
            float shift[2] = {};
            if (const Json* s = j.find("shift")) {
                if (s->items().size() != 2) throw JsonError("shift 는 둘이어야 함");
                for (std::size_t i = 0; i < 2; i++)
                    if (shift[i] = s->items()[i].f32(); !(shift[i] >= -512 && shift[i] <= 512)) throw JsonError("shift 가 너무 큼");
            }
            std::u32string skip;
            if (const Json* s = j.find("skip")) {
                if (s->is(Json::Type::Array)) for (const Json& part : s->items()) skip += utf32(part.string());
                else skip = utf32(s->string());
            }
            d.load = [this, id = ns + ":font/" + path, size, oversample, x = shift[0], y = shift[1], skip] { return std::make_shared<TtfProvider>(ft, file(id), size, oversample, x, y, skip); };
        } else if (type == "unihex") {
            const auto [ns, path] = identifier(j.at("hex_file"));
            std::vector<SizeOverride> overrides;
            if (const Json* list = j.find("size_overrides"))
                for (const Json& o : list->items()) {
                    overrides.push_back({codepoint(o.at("from").string()), codepoint(o.at("to").string()), o.at("left").integer(), o.at("right").integer()});
                    if (overrides.back().from >= overrides.back().to) throw JsonError("size_overrides 의 범위가 잘못됨");
                }
            d.load = [this, id = ns + ":" + path, overrides] { return std::make_shared<UnihexProvider>(*file(id), overrides); };
        } else {
            throw JsonError("모르는 폰트 종류: " + type);
        }
        return d;
    }
};

const std::string kDefault = "minecraft:default", kMissing = "minecraft:missing";

}  // namespace

struct FontManager::Impl {
    FreeType ft;
    std::vector<std::unique_ptr<GlyphPage>> pages;
    std::map<std::string, FontSet> sets;
    FontSet missing;
    FontSet* last = nullptr;

    explicit Impl(const std::filesystem::path& dll) : ft(dll) { missing.id = kMissing, missing.pages = &pages; }

    FontSet& set(const std::string& id) {
        if (last && last->id == id) return *last;
        const auto it = sets.find(id);
        last = it == sets.end() ? &missing : &it->second;
        last->start();
        return *last;
    }
    FontSet& set(const FontDescription* font) { return set(font ? font->id : kDefault); }
};

FontManager::FontManager(const Resources& resources, const std::filesystem::path& freetypeDll, FontOptions options) : impl(std::make_unique<Impl>(freetypeDll)) {
    Loader loader{resources, impl->ft, {}, {}};
    std::map<std::string, std::vector<Definition>> definitions;  // 위 팩부터, 파일에 적힌 순서
    for (const std::string& path : resources.list("font", ".json")) {
        const auto [ns, name] = splitId(path);
        const std::string id = ns + ":" + name.substr(5, name.size() - 10);
        std::vector<Definition>& out = definitions[id];
        const std::vector<std::string> stack = resources.readStack(path);
        for (auto text = stack.rbegin(); text != stack.rend(); ++text) try {
            const Json json = Json::parse(*text, true);
            std::vector<Definition> file;
            for (const Json& j : json.at("providers").items()) file.push_back(loader.parse(j));
            for (Definition& d : file) {
                if (d.load) try {
                    d.provider = d.load();
                } catch (const std::exception& e) {
                    problems.push_back(id + ": " + e.what());
                }
                d.load = nullptr;
                out.push_back(std::move(d));
            }
        } catch (const JsonError& e) {
            problems.push_back(id + ": " + e.what());
        }
    }

    // 제공자 하나라도 못 읽거나 끼워 넣을 폰트가 없으면(고리도) 그 폰트는 없는 것이 된다
    struct Conditional { std::shared_ptr<Provider> provider; Filter filter; };
    std::map<std::string, std::optional<std::vector<Conditional>>> resolved;
    const std::function<const std::vector<Conditional>*(const std::string&)> resolve = [&](const std::string& id) -> const std::vector<Conditional>* {
        const auto [it, fresh] = resolved.try_emplace(id);
        const auto found = definitions.find(id);
        if (!fresh || found == definitions.end()) return it->second ? &*it->second : nullptr;
        std::vector<Conditional> list;
        for (const Definition& d : found->second) {
            if (d.reference.empty()) {
                if (!d.provider) return nullptr;
                list.push_back({d.provider, d.filter});
                continue;
            }
            const std::vector<Conditional>* inner = resolve(d.reference);
            if (!inner) {
                problems.push_back(id + ": 끼워 넣을 폰트를 쓸 수 없음 " + d.reference);
                return nullptr;
            }
            for (Conditional c : *inner) {
                if (d.filter.uniform) c.filter.uniform = d.filter.uniform;  // 바깥 조건이 안쪽을 덮는다
                if (d.filter.japanese) c.filter.japanese = d.filter.japanese;
                list.push_back(std::move(c));
            }
        }
        return &*(it->second = std::move(list));
    };
    for (const auto& [id, list] : definitions) {
        const std::vector<Conditional>* providers = resolve(id);
        if (!providers) continue;
        FontSet& set = impl->sets[id];
        set.id = id, set.pages = &impl->pages;
        for (const Conditional& c : *providers)
            if (c.filter.uniform.value_or(options.uniform) == options.uniform && c.filter.japanese.value_or(options.japanese) == options.japanese) set.providers.push_back(c.provider);
    }
    if (!impl->sets.count(kDefault)) throw std::runtime_error("minecraft:default 폰트를 읽지 못함");  // 바닐라는 이 팩 묶음을 버리고 되돌린다
}

FontManager::~FontManager() = default;

std::vector<std::string> FontManager::fonts() const {
    std::vector<std::string> out;
    for (const auto& [id, set] : impl->sets) out.push_back(id);
    return out;
}

const std::vector<std::unique_ptr<GlyphPage>>& FontManager::pages() const { return impl->pages; }

Glyph FontManager::glyph(const FontDescription* font, char32_t c, bool filterFishy) {
    if (!font || font->kind == FontDescription::Resource) return impl->set(font).get(c, filterFishy);
    Glyph g;
    g.kind = Glyph::Sprite, g.advance = 8;
    if (font->kind == FontDescription::PlayerSprite) {
        g.u0 = g.v0 = 8.0f / 64.0f, g.u1 = g.v1 = 16.0f / 64.0f;  // 얼굴. 모자는 그릴 때 덧붙인다
    } else {
        const auto uv = sprites ? sprites(font->id, font->sprite) : std::nullopt;
        if (!uv) return impl->set(kMissing).get(c, false);
        g.u0 = uv->u0, g.v0 = uv->v0, g.u1 = uv->u1, g.v1 = uv->v1;
    }
    return g;
}

Glyph FontManager::metrics(const std::string& font, char32_t c, bool filterFishy) { return impl->set(font).metrics(c, filterFishy); }

std::vector<char32_t> FontManager::supported(const std::string& font) const {
    std::vector<char32_t> out;
    if (const auto it = impl->sets.find(font); it != impl->sets.end())
        for (const auto& p : it->second.providers) out.insert(out.end(), p->codepoints.begin(), p->codepoints.end());
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::string textPipeline(TextMode mode, bool colored) {
    return std::string(mode == TextMode::Gui ? "gui_text" : "text") + (colored ? "" : "_grayscale") +
           (mode == TextMode::SeeThrough ? "_see_through" : mode == TextMode::PolygonOffset ? "_polygon_offset" : "");
}

bool textSorted(TextMode mode, bool colored) { return mode == TextMode::PolygonOffset || (mode == TextMode::SeeThrough && !colored); }

bool TextQuad::onlyMoves(const Mat4& pose) {
    Mat4 move;
    std::copy_n(pose.m + 12, 3, move.m + 12);
    return std::memcmp(pose.m, move.m, sizeof move.m) == 0;
}

void groupByPage(PreparedText& text) {
    auto& quads = text.quads;
    std::vector<std::pair<int, bool>> seen;
    std::vector<std::size_t> rank;
    for (const TextQuad& q : quads) {
        if (q.page < 0) return;  // 아틀라스 그림과 얼굴은 어느 그림을 쓰는지 여기서 모른다. 그대로 둔다
        const std::pair key{q.page, q.colored};
        const std::size_t at = std::size_t(std::find(seen.begin(), seen.end(), key) - seen.begin());
        if (at == seen.size()) seen.push_back(key);
        rank.push_back(at);
    }
    if (seen.size() < 2) return;
    std::vector<TextQuad> grouped;
    grouped.reserve(quads.size());
    for (std::size_t r = 0; r < seen.size(); r++)
        for (std::size_t i = 0; i < quads.size(); i++)
            if (rank[i] == r) grouped.push_back(std::move(quads[i]));
    quads = std::move(grouped);
}

void TextQuad::write(std::vector<std::uint8_t>& out, const Mat4& pose, int light, TextMode mode, bool onlyMoves) const {
    const bool lit = mode == TextMode::Normal || mode == TextMode::PolygonOffset;
    const std::size_t stride = lit ? 28 : 24, at = out.size();
    out.resize(at + stride * 4);
    const auto& m = pose.m;
    for (int i = 0; i < 4; i++) {
        std::uint8_t* p = out.data() + at + stride * std::size_t(i);
        float f[5] = {x[i], y[i], z, u[i], v[i]};
        for (int k = 0; k < 3; k++) f[k] = onlyMoves ? f[k] + m[12 + k] : m[k] * x[i] + (m[4 + k] * y[i] + (m[8 + k] * z + m[12 + k]));  // Vector3f.mulPosition 의 더하는 순서
        std::memcpy(p, f, 20);
        if (lit) std::memcpy(p + 20, &light, 4);
        const std::uint8_t rgba[4] = {std::uint8_t(color >> 16), std::uint8_t(color >> 8), std::uint8_t(color), std::uint8_t(color >> 24)};
        std::memcpy(p + stride - 4, rgba, 4);
    }
}

namespace {

struct TextBuilder {  // Font.PreparedTextBuilder
    PreparedText out;
    std::vector<TextQuad> effects;
    Glyph white;
    float x, y;
    std::uint32_t color, backgroundColor;
    bool shadow, flat;
    static constexpr float kFar = 3.4028235e38f;
    float left = kFar, top = kFar, right = -kFar, bottom = -kFar;
    float backLeft = kFar, backTop = kFar, backRight = -kFar, backBottom = -kFar;
    struct Area { float left, top, right, bottom; const Style* style; };  // ActiveArea
    Area last{};
    std::vector<Area>*areas = nullptr, *blanks = nullptr;  // 주면 글자마다 눌리는 자리를 적는다

    TextBuilder(const Glyph& white, float x, float y, std::uint32_t color, bool shadow, std::uint32_t background, bool flat)
        : white(white), x(x), y(y), color(color), backgroundColor(background), shadow(shadow), flat(flat) {
        markBackground(0);
    }

    void markSize(float l, float t, float r, float b) { left = std::min(left, l), top = std::min(top, t), right = std::max(right, r), bottom = std::max(bottom, b), last = {l, t, r, b, nullptr}; }
    void markBackground(float advance) {
        if (!(backgroundColor >> 24)) return;
        backLeft = std::min(backLeft, x - 1.0f), backTop = std::min(backTop, y - 1.0f);
        backRight = std::max(backRight, x + advance), backBottom = std::max(backBottom, y + 9.0f);
        markSize(backLeft, backTop, backRight, backBottom);
    }

    TextQuad quad(const Glyph& g, const std::array<float, 4>& xs, const std::array<float, 4>& ys, float z, std::uint32_t argb) const {
        TextQuad q{{}, {}, z, {g.u0, g.u0, g.u1, g.u1}, {g.v0, g.v1, g.v1, g.v0}, argb, g.page, true, nullptr};
        std::copy(xs.begin(), xs.end(), q.x);
        std::copy(ys.begin(), ys.end(), q.y);
        return q;
    }

    void effect(std::vector<TextQuad>& to, float x0, float y0, float x1, float y1, float depth, std::uint32_t argb, std::uint32_t shadowColor, float shadowOffset) const {
        const auto one = [&](float o, float z, std::uint32_t c) { to.push_back(quad(white, {x0 + o, x1 + o, x1 + o, x0 + o}, {y1 + o, y1 + o, y0 + o, y0 + o}, z, c)); };
        if (shadowColor) one(shadowOffset, depth, shadowColor), depth += 0.03f;
        one(0.0f, depth, argb);
    }
    void addEffect(float x0, float y0, float x1, float y1, std::uint32_t argb, std::uint32_t shadowColor, float shadowOffset) {
        effect(effects, x0, y0, x1, y1, 0.01f, argb, shadowColor, shadowOffset);
        markSize(x0, y0, x1 + (shadowColor ? shadowOffset : 0.0f), y1 + (shadowColor ? shadowOffset : 0.0f));
    }

    void sprite(const Glyph& g, const std::shared_ptr<const FontDescription>& source, std::uint32_t argb, std::uint32_t shadowColor) {  // PlainTextRenderable
        const auto one = [&](float o, float z, std::uint32_t c) {
            const float x0 = o + x, x1 = o + (x + 8.0f), y0 = o + (y + 7.0f - 8.0f), y1 = o + (y + 7.0f - 8.0f + 8.0f);
            for (int hat = 0; hat <= (source->kind == FontDescription::PlayerSprite && source->hat ? 1 : 0); hat++) {
                TextQuad q = quad(g, {x0, x0, x1, x1}, {y0, y1, y1, y0}, z, c);
                q.source = source;
                if (hat) q.u[0] = q.u[1] = 40.0f / 64.0f, q.u[2] = q.u[3] = 48.0f / 64.0f;
                out.quads.push_back(std::move(q));
            }
        };
        if (shadowColor) one(g.shadowOffset, 0.0f, shadowColor);
        one(0.0f, shadowColor && !flat ? 0.03f : 0.0f, argb);
        markSize(x, y + 7.0f - 8.0f, x + 8.0f, y + 7.0f - 8.0f + 8.0f);
    }

    void sheet(const Glyph& g, bool colored, bool bold, bool italic, std::uint32_t argb, std::uint32_t shadowColor) {  // BakedSheetGlyph.renderChar
        const float shear0 = italic ? 1.0f - 0.25f * g.up : 0.0f, shear1 = italic ? 1.0f - 0.25f * g.down : 0.0f, extra = bold ? 0.1f : 0.0f;
        const auto one = [&](float px, float py, float z, std::uint32_t c) {
            const float x0 = px + g.left, x1 = px + g.right, y0 = py + g.up, y1 = py + g.down;
            out.quads.push_back(quad(g, {x0 + shear0 - extra, x0 + shear1 - extra, x1 + shear1 + extra, x1 + shear0 + extra}, {y0 - extra, y1 + extra, y1 + extra, y0 - extra}, z, c));
            out.quads.back().colored = colored;
        };
        const float shift = g.shadowOffset, fighter = flat ? 0.0f : 0.001f, depth = shadowColor && !flat ? 0.03f : 0.0f;
        if (shadowColor) {
            one(x + shift, y + shift, 0.0f, shadowColor);
            if (bold) one(x + g.boldOffset + shift, y + shift, fighter, shadowColor);
        }
        one(x, y, depth, argb);
        if (bold) one(x + g.boldOffset, y, depth + fighter, argb);
        const float cast = shadowColor ? shift : 0.0f;
        markSize(x + g.left + std::min(shear0, shear1) - extra, y + g.up - extra, x + g.right + cast + std::max(shear0, shear1) + extra, y + g.down + cast + extra);
    }

    void accept(bool first, const Style& style, const Glyph& g, const FontManager& fonts) {
        const bool bold = style.bold.value_or(false);
        const std::uint32_t text = style.color ? (color & 0xFF000000) | *style.color : color;
        std::uint32_t cast = 0;
        if (style.shadowColor) {
            cast = *style.shadowColor;
            const float alpha = float(text >> 24) / 255.0f;
            if (alpha != 1.0f) cast = std::uint32_t(floorInt(alpha * (float(cast >> 24) / 255.0f) * 255.0f)) << 24 | (cast & 0xFFFFFF);
        } else if (shadow) {
            const auto quarter = [&](int bit) { return std::uint32_t(int(float(text >> bit & 255) * 0.25f)) << bit; };
            cast = (text & 0xFF000000) | quarter(16) | quarter(8) | quarter(0);
        }
        const float advance = g.width(bold), x0 = first ? x - 1.0f : x;
        if (g.kind == Glyph::Sheet) sheet(g, fonts.pages()[std::size_t(g.page)]->colored, bold, style.italic.value_or(false), text, cast);
        else if (g.kind == Glyph::Sprite) sprite(g, style.font, text, cast);
        if (areas) {
            if (g.kind == Glyph::Empty) blanks->push_back({x, y, x + advance, y + 9.0f, &style});
            else areas->push_back({last.left, last.top, g.kind == Glyph::Sheet ? x + advance : last.right, last.bottom, &style});
        }
        markBackground(advance);
        if (style.strikethrough.value_or(false)) addEffect(x0, y + 4.5f - 1.0f, x + advance, y + 4.5f, text, cast, g.shadowOffset);
        if (style.underlined.value_or(false)) addEffect(x0, y + 9.0f - 1.0f, x + advance, y + 9.0f, text, cast, g.shadowOffset);
        out.obfuscated |= style.obfuscated.value_or(false);
        x += advance;
    }

    PreparedText finish() {
        if (backgroundColor >> 24) {
            std::vector<TextQuad> back;
            effect(back, backLeft, backTop, backRight, backBottom, -0.01f, backgroundColor, 0, 0.0f);
            out.quads.insert(out.quads.begin(), back.begin(), back.end());
        }
        out.quads.insert(out.quads.end(), std::make_move_iterator(effects.begin()), std::make_move_iterator(effects.end()));
        out.any = !(left >= right) && !(top >= bottom);
        if (out.any) out.left = floorInt(left), out.top = floorInt(top), out.width = ceilInt(right) - out.left, out.height = ceilInt(bottom) - out.top;
        return std::move(out);
    }
};

}  // namespace

Font::Font(FontManager& fonts, bool filterFishy) : fonts(fonts), filterFishy(filterFishy), random(0) { seed(std::int64_t(std::random_device{}()) << 32 ^ std::random_device{}()); }

void Font::seed(std::int64_t seed) { random = (seed ^ 25214903917) & 281474976710655; }

int Font::nextInt(int bound) {  // LegacyRandomSource
    const auto next31 = [&] {
        random = std::int64_t(std::uint64_t(random) * 25214903917u + 11 & 281474976710655u);
        return int(random >> 17);
    };
    if ((bound & (bound - 1)) == 0) return int(std::int64_t(bound) * next31() >> 31);
    for (;;) {
        const int sample = next31(), modulo = sample % bound;
        if (std::int64_t(sample) - modulo + (bound - 1) <= 2147483647) return modulo;
    }
}

Glyph Font::pick(const Style& style, char32_t c) {
    const FontDescription* font = style.font.get();
    const Glyph g = fonts.glyph(font, c, filterFishy);
    if (!style.obfuscated.value_or(false) || c == U' ' || (font && font->kind != FontDescription::Resource)) return g;
    FontSet& set = fonts.impl->set(font);
    const std::vector<char32_t>& same = set.ofWidth(ceilInt(g.advance));
    return same.empty() ? set.missing : set.get(same[std::size_t(nextInt(int(same.size())))], true);
}

int Font::width(const StyledText& text) {
    float w = 0;
    for (const StyledRun& run : text)
        for (const char32_t c : run.text) w += fonts.glyph(run.style.font.get(), c, filterFishy).width(run.style.bold.value_or(false));
    return ceilInt(w);
}

std::vector<Font::Line> Font::splitLines(std::vector<TextPart> parts, int maxWidth) {
    parts.erase(std::remove_if(parts.begin(), parts.end(), [](const TextPart& p) { return p.text.empty(); }), parts.end());
    std::vector<Line> lines;
    const float limit = std::max(float(maxWidth), 1.0f);
    bool newLine = false, wrapped = false;
    for (bool again = true; again;) {
        again = false;
        // StringSplitter.LineBreakFinder
        int breakAt = 0, lastSpace = -1, offset = 0;
        Style breakStyle, spaceStyle;
        bool started = false;
        char32_t breakChar = 0;
        float w = 0;
        for (const TextPart& part : parts) {
            const bool fits = decompose(part.text, part.style, {}, [&](int position, const Style& style, char32_t c) {
                const auto stop = [&](int at, const Style& s, char32_t tail) { return breakAt = at, breakStyle = s, breakChar = tail, false; };
                if (c == U'\n') return stop(position + offset, style, c);
                if (c == U' ') lastSpace = position + offset, spaceStyle = style;
                const float advance = fonts.glyph(style.font.get(), c, filterFishy).width(style.bold.value_or(false));
                w += advance;
                if (!started || !(w > limit)) return started |= advance != 0.0f, true;
                return lastSpace != -1 ? stop(lastSpace, spaceStyle, U' ') : stop(position + offset, style, c);
            });
            offset += int(part.text.size());
            if (!fits) {
                again = true;
                break;
            }
        }
        if (!again) break;

        // FlatComponents.splitAt: breakAt 앞은 이 줄, 뒤는 다음 줄. 끊은 자리의 공백이나 줄바꿈 하나는 버린다
        Line line{{}, wrapped};
        std::size_t position = std::size_t(breakAt), done = 0;
        for (; position > parts[done].text.size(); done++) {
            position -= parts[done].text.size();
            line.parts.push_back(std::move(parts[done]));
        }
        if (position) line.parts.push_back({parts[done].style, parts[done].text.substr(0, position)});
        position += breakChar == U'\n' || breakChar == U' ';
        for (; done < parts.size() && position > parts[done].text.size(); done++) position -= parts[done].text.size();
        if (done < parts.size()) {
            parts[done].text.erase(0, position);
            if (parts[done].text.empty()) done++;
            else parts[done].style = breakStyle;
        }
        parts.erase(parts.begin(), parts.begin() + std::ptrdiff_t(done));
        lines.push_back(std::move(line));
        newLine = breakChar == U'\n';
        wrapped = !newLine;
    }
    if (!parts.empty()) lines.push_back({std::move(parts), wrapped});
    else if (newLine) lines.push_back({});
    return lines;
}

std::vector<StyledText> Font::split(std::vector<TextPart> text, int maxWidth) {
    std::vector<StyledText> out;
    for (const Line& line : splitLines(std::move(text), maxWidth)) out.push_back(visualOrder(line.parts));
    return out;
}

PreparedText Font::prepare(const StyledText& text, float x, float y, std::uint32_t color, bool shadow, std::uint32_t background, TextMode mode) {
    TextBuilder b(fonts.impl->set(kDefault).white, x, y, color, shadow, background, mode == TextMode::Gui);
    std::size_t length = 0;
    for (const StyledRun& run : text) length += run.text.size();
    b.out.quads.reserve(length * 2);
    for (const StyledRun& run : text)
        for (std::size_t i = 0; i < run.text.size(); i++) b.accept(i == (run.back ? run.text.size() - 1 : 0), run.style, pick(run.style, run.text[i]), fonts);
    return b.finish();
}

const Style* Font::under(const StyledText& text, int x, int y, const Cursor& at, bool (*wanted)(const Style&)) {
    if (std::none_of(text.begin(), text.end(), [&](const StyledRun& run) { return wanted(run.style); })) return nullptr;
    TextBuilder b(fonts.impl->set(kDefault).white, float(x), float(y), 0xffffffff, true, 0, true);
    std::vector<TextBuilder::Area> found, blanks;
    b.areas = &found, b.blanks = &blanks;
    for (const StyledRun& run : text)
        for (std::size_t i = 0; i < run.text.size(); i++) b.accept(i == (run.back ? run.text.size() - 1 : 0), run.style, pick(run.style, run.text[i]), fonts);
    const PreparedText whole = b.finish();
    if (!whole.any) return nullptr;
    // ScreenRectangle.transformMaxBounds. 경계의 반올림까지 같도록 바닐라가 행렬로 셈하는 차례를 따른다
    const float moved = at.scale * at.shift, x0 = at.scale * float(whole.left) + moved, y0 = at.scale * float(whole.top);
    const int left = floorInt(x0), top = floorInt(y0), right = left + ceilInt(at.scale * float(whole.left + whole.width) + moved - x0), bottom = top + ceilInt(at.scale * float(whole.top + whole.height) - y0);
    if (int(at.x) < left || int(at.x) >= right || int(at.y) < top || int(at.y) >= bottom) return nullptr;
    const float s = 1.0f / (at.scale * at.scale), back = at.scale * s, px = back * at.x - moved * at.scale * s, py = back * at.y;  // Matrix3x2f.invert
    const Style* out = nullptr;
    for (const auto* list : {&found, &blanks})
        for (const auto& a : *list) if (px >= a.left && px < a.right && py >= a.top && py < a.bottom && wanted(*a.style)) out = a.style;
    return out;
}

PreparedText Font::outline(const StyledText& text, float x, float y, std::uint32_t color) {
    TextBuilder b(fonts.impl->set(kDefault).white, 0, 0, color, false, 0, false);
    for (int dx = -1; dx <= 1; dx++)
        for (int dy = -1; dy <= 1; dy++) {
            if (!dx && !dy) continue;
            float start = x;
            for (const StyledRun& run : text) {
                Style style = run.style;
                style.color = color & 0xFFFFFF;
                for (std::size_t i = 0; i < run.text.size(); i++) {
                    const Glyph g = pick(run.style, run.text[i]);
                    b.x = start + float(dx) * g.shadowOffset, b.y = y + float(dy) * g.shadowOffset;
                    start += g.width(style.bold.value_or(false));
                    b.accept(i == (run.back ? run.text.size() - 1 : 0), style, g, fonts);
                }
            }
        }
    b.effects.clear();
    return b.finish();
}

TextQuad Font::background(float x0, float y0, float x1, float y1, std::uint32_t color) {
    const TextBuilder b(fonts.impl->set(kDefault).white, 0, 0, color, false, 0, false);
    std::vector<TextQuad> out;
    b.effect(out, x0, y0, x1, y1, -0.01f, color, 0, 0.0f);
    return out[0];
}

}  // namespace mc
