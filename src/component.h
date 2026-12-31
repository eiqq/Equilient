#pragma once
// 글자 컴포넌트(바닐라 Component): NBT 나 JSON 에서 읽고, 언어 파일로 번역해, 스타일이 붙은 글자 줄로 편다.
// 아랍·히브리 문자를 오른쪽부터 놓고 이어 쓰는 일은 bidi.h 가 한다.
#include "json.h"
#include "nbt.h"
#include "pack.h"

#include <functional>
#include <memory>
#include <optional>

namespace mc {

struct FontDescription {
    enum Kind { Resource, AtlasSprite, PlayerSprite };
    Kind kind = Resource;
    std::string id;      // 폰트 이름 "minecraft:default", 또는 아틀라스 이름 "minecraft:blocks"
    std::string sprite;  // AtlasSprite 의 그림 이름
    Nbt profile;         // PlayerSprite 의 player (ResolvableProfile 모양의 NBT. 이름만 왔으면 {name: ...})
    bool hat = true;
};
bool operator==(const FontDescription& a, const FontDescription& b);

struct Style {  // 비어 있는 칸은 바깥 스타일을 따른다
    std::optional<std::uint32_t> color, shadowColor;  // 0xRRGGBB, 0xAARRGGBB
    std::optional<bool> bold, italic, underlined, strikethrough, obfuscated;
    std::shared_ptr<const Nbt> clickEvent, hoverEvent;  // 내용은 풀지 않고 들고만 있는다
    std::optional<std::string> insertion;
    std::shared_ptr<const FontDescription> font;  // 없으면 minecraft:default

    Style over(const Style& parent) const;  // applyTo: 빈 칸을 parent 로 채운다
    void applyLegacy(char16_t code);        // § 뒤의 글자. 모르는 글자면 그대로 둔다 (r 은 부르는 쪽이 다룬다)
};
bool operator==(const Style& a, const Style& b);

struct Component {
    enum Type { Text, Translate, Keybind, Selector, Object, Nothing };  // Nothing: score 와 nbt. 클라이언트는 아무것도 그리지 않는다
    Type type = Text;
    std::string text;                      // 글자, 번역 키, 키 설정 이름, 선택자 (UTF-8)
    std::optional<std::string> fallback;   // Translate
    std::vector<Component> with;           // Translate
    std::shared_ptr<const FontDescription> object;
    std::vector<Component> extra;
    Style style;

    static Component literal(std::string text);
    static Component translatable(std::string key, std::vector<Component> with = {});
    static Component head(const Uuid& id);       // 그 사람의 머리 하나 (글자 한 칸, 8x8)
    static Component fromNbt(const Nbt& nbt);    // 바닐라 코덱이 거절하는 모양이면 ProtocolError
    static Component fromJson(const Json& json);
};

struct Language {
    std::unordered_map<std::string, std::string> entries;
    std::function<Component(const std::string& name)> keybind;  // key.jump -> 지금 배정된 키의 이름. 없으면 번역 키로 본다

    static inline bool rightToLeft = false;  // 고른 언어를 오른쪽부터 쓴다 (Language.isDefaultRightToLeft)
    static Language load(const Resources& resources, const std::string& code);  // en_us 위에 code 를 얹는다
};

struct TextPart { Style style; std::u16string text; };  // 바닐라 FormattedText 의 한 조각. § 코드가 그대로 들어 있다
std::vector<TextPart> flatten(const Component& component, const Language& language);
std::string plainText(const Component& component, const Language& language);  // Component.getString (UTF-8)

// 같은 스타일로 이어지는 글자들. 바닐라의 position 은 묶음마다 0 부터라, 묶음의 첫 글자만 밑줄이 1 왼쪽에서 시작한다
struct StyledRun { Style style; std::u32string text; bool back = false; };  // back: 뒤집어 놓았다. 묶음의 첫 글자는 맨 오른쪽 것이다
using StyledText = std::vector<StyledRun>;                 // 바닐라 FormattedCharSequence
StyledText visualOrder(const std::vector<TextPart>& parts, bool plain = false);  // Language.getVisualOrder. plain: 글자 그대로 그리는 것 (Font.prepareText(String)). 오른쪽부터 쓰는 언어일 때만 순서를 본다

// StringDecomposer.iterateFormatted: § 코드를 풀며 글자마다 sink(UTF-16 자리, 스타일, 글자). sink 가 거짓을 내면 멈추고 거짓
bool decompose(std::u16string_view text, Style style, const Style& reset, const std::function<bool(int, const Style&, char32_t)>& sink);

std::u16string utf16(std::string_view utf8);
char16_t lowerCase(char16_t c);  // 언어를 따지지 않는다 (Character.toLowerCase, Locale.ROOT)
char16_t upperCase(char16_t c);
std::u32string utf32(std::string_view utf8);

}  // namespace mc
