#pragma once
// 글꼴: 폰트 정의(assets/*/font/*.json), 글자 그림을 256x256 페이지에 붙이기, 줄 나누기, 그릴 면 만들기 (바닐라 FontManager, FontSet, Font)
// 그래픽 카드는 쓰지 않는다. 폭만 재도 바닐라처럼 글자가 페이지에 붙으니, 페이지는 글자를 다 다룬 뒤에 올린다.
#include "component.h"
#include "matrix.h"

namespace mc {

struct FontOptions { bool uniform = false, japanese = false; };  // 설정의 forceUnicodeFont, japaneseGlyphVariants

struct GlyphPage {
    static constexpr int kSize = 256;
    std::string font;      // 바닐라 텍스처 이름은 "폰트/번호"
    int index = 0;
    bool colored = true;   // RGBA8. 거짓이면 R8 (ttf 글자, 이름에 grayscale 이 붙는 파이프라인)
    std::vector<std::uint8_t> pixels;
    int revision = 0;      // 글자가 붙을 때마다 커진다. 올려 둔 것과 다르면 다시 올린다
};

struct Glyph {  // GlyphInfo + BakedGlyph
    enum Kind : std::uint8_t { Empty, Sheet, Sprite };  // 빈칸, 페이지에 붙은 글자, 아틀라스 그림이나 플레이어 머리(8x8)
    Kind kind = Empty;
    float advance = 0, boldOffset = 1, shadowOffset = 1;
    int page = -1;
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    float left = 0, right = 0, up = 0, down = 0;

    float width(bool bold) const { return advance + (bold ? boldOffset : 0.0f); }
};

class FontManager {
public:
    // 바닐라의 자원은 [클라이언트 jar, 에셋 인덱스, 팩...] 순서로 쌓는다. unifont.zip(한글)과 ko_kr.json 은 에셋 인덱스에만 있다
    FontManager(const Resources& resources, const std::filesystem::path& freetypeDll, FontOptions options = {});
    ~FontManager();

    std::vector<std::string> problems;  // 읽지 못한 폰트와 그 까닭 (바닐라라면 경고 로그)

    // 글자 속 그림. 모르는 아틀라스면 빈 값, 아틀라스에 없는 그림이면 그 아틀라스의 missing 자리를 준다
    struct Uv { float u0, v0, u1, v1; };
    std::function<std::optional<Uv>(const std::string& atlas, const std::string& sprite)> sprites;

    std::vector<std::string> fonts() const;  // 이름순
    const std::vector<std::unique_ptr<GlyphPage>>& pages() const;  // 늘기만 한다

    Glyph glyph(const FontDescription* font, char32_t c, bool filterFishy = false);  // font 가 없으면 minecraft:default
    Glyph metrics(const std::string& font, char32_t c, bool filterFishy = false);    // 폭만. 페이지에 붙이지 않는다
    std::vector<char32_t> supported(const std::string& font) const;                  // 그 폰트가 가진 글자, 오름차순

private:
    friend class Font;
    struct Impl;
    std::unique_ptr<Impl> impl;
};

enum class TextMode { Normal, SeeThrough, PolygonOffset, Gui };  // Font.DisplayMode + GUI
std::string textPipeline(TextMode mode, bool colored);           // "text_grayscale_polygon_offset" 등. 정점은 SeeThrough 와 Gui 만 24바이트(빛 없음)
bool textSorted(TextMode mode, bool colored);                    // RenderType.sortOnUpload: 올릴 때 먼 면부터 늘어놓는가

struct TextQuad {
    float x[4], y[4], z;  // 바닐라 꼭짓점 순서
    float u[4], v[4];
    std::uint32_t color;  // ARGB
    int page;             // FontManager::pages 번호. -1 이면 source 가 가리키는 아틀라스나 플레이어 스킨
    bool colored;
    std::shared_ptr<const FontDescription> source;

    // POSITION_TEX_LIGHTMAP_COLOR(28바이트) 또는 POSITION_TEX_COLOR(24바이트) 정점 넷을 이어 붙인다
    void write(std::vector<std::uint8_t>& out, const Mat4& pose, int light, TextMode mode) const { write(out, pose, light, mode, onlyMoves(pose)); }
    void write(std::vector<std::uint8_t>& out, const Mat4& pose, int light, TextMode mode, bool moves) const;  // moves: onlyMoves(pose). 한 줄에 한 번만 셈하려고
    static bool onlyMoves(const Mat4& pose);  // 이동뿐인 행렬인가. JOML 은 이동뿐이면 더하기만 한다 (좌표가 무한대일 때 다르다)
};

struct PreparedText {
    std::vector<TextQuad> quads;   // 바닐라가 내보내는 순서: 배경, 글자마다(그림자, 본문), 밑줄과 취소선
    bool obfuscated = false;       // §k 가 있으면 프레임마다 다시 만들어야 글자가 바뀐다
    bool any = false;              // 아래 테두리가 있는가 (GUI 가 겹침을 따질 때 쓴다)
    int left = 0, top = 0, width = 0, height = 0;
};

// 같은 글자판(page)의 면끼리 모은다. 먼저 나온 판이 앞이고 판 안의 순서는 그대로다. 한글은 글자마다 판이 갈려 조각이 많아진다.
// 순서를 따지지 않는 단계(Features::arrange 가 어차피 같은 그림끼리 모은다)에 낼 글에만 쓴다. 그러면 그려지는 차례가 모으지 않은 것과 같다
void groupByPage(PreparedText& text);

class Font {
public:
    explicit Font(FontManager& fonts, bool filterFishy = false);  // filterFishy: 폭이 음수이거나 32 를 넘는 글자를 막는다 (채팅 입력 칸)

    static constexpr int kLineHeight = 9;
    const auto& pages() const { return fonts.pages(); }
    void seed(std::int64_t seed);  // §k 글자를 고르는 난수

    int width(const StyledText& text);

    struct Line { std::vector<TextPart> parts; bool wrapped = false; };  // wrapped: 앞줄에서 넘어온 줄 (채팅은 한 칸 들여 쓴다)
    std::vector<Line> splitLines(std::vector<TextPart> text, int maxWidth);
    std::vector<StyledText> split(std::vector<TextPart> text, int maxWidth);  // splitLines + visualOrder

    PreparedText prepare(const StyledText& text, float x, float y, std::uint32_t color, bool shadow, std::uint32_t background = 0, TextMode mode = TextMode::Normal);
    PreparedText outline(const StyledText& text, float x, float y, std::uint32_t color);  // 빛나는 표지판의 테두리 (prepare8xTextOutline)
    TextQuad background(float x0, float y0, float x1, float y1, std::uint32_t color);      // 텍스트 디스플레이의 판 (prepareBackground)

    // 화면의 그 자리에 그려진 글자의 모양. 글꼴 그림이 줄 밖에 있어도 그림이 있는 곳이다 (ActiveTextCollector.findElementUnderCursor). 여럿이면 마지막 것
    struct Cursor { int x, y; float scale = 1, shift = 0; };  // 글을 shift 만큼 옮기고 scale 배로 그렸다 (채팅)
    const Style* under(const StyledText& text, int x, int y, const Cursor& at, bool (*wanted)(const Style&));

private:
    FontManager& fonts;
    bool filterFishy;
    std::int64_t random;

    int nextInt(int bound);
    Glyph pick(const Style& style, char32_t c);
};

}  // namespace mc
