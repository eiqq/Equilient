#pragma once
// 통신으로 온 아이템 읽기. 구성요소 값은 바닐라 영구 코덱이 쓰는 모양 그대로의 NBT 로 바꾼다 (숫자 종류까지 같다, item_stack.h).
// 다른 함수를 쓰기 전에 loadItems 를 한 번 부른다.
#include "item_stack.h"
#include "registries.h"

#include <optional>

namespace mc {

struct ItemInfo {
    Components components;  // 기본 구성요소
    std::string block;                      // 이 아이템이 놓는 블록. 없으면 ""
};

void loadItems(const std::filesystem::path& tsv);   // data/item_components.tsv
const ItemInfo& itemInfo(const std::string& item);  // 모르는 아이템이면 빈 것

ItemStack newItemStack(const std::string& item, int count = 1);  // 기본 구성요소만 든 것
ItemStack readItemStack(Reader& r, const Registries& reg);       // ItemStack.(OPTIONAL_)STREAM_CODEC. 빈 칸이면 empty()
ItemStack readItemTemplate(Reader& r, const Registries& reg);    // ItemStackTemplate.STREAM_CODEC. 빈 칸은 ProtocolError
ItemStack itemFromNbt(const Nbt& tag);                           // {id, count, components}. 묶음·상자·장전된 화살처럼 구성요소 안에 든 아이템
Nbt readComponentValue(Reader& r, const Registries& reg, const std::string& type);  // 구성요소 하나의 값

// 글(Component)과 그 밖의 NBT. 종류가 섞인 목록은 통신에서 {"": 값} 으로 감싸여 오므로 벗겨 준다 (ListTag.addAndUnwrap)
Nbt readTag(Reader& r);  // 비어 있으면 ProtocolError

std::string snbt(const Nbt& tag);      // 바닐라 Tag.toString() 과 글자까지 같다 (키는 이름순). 값 비교에도 쓴다
Nbt takeSnbt(std::string_view& text);  // 구성요소 하나만 읽고 쉼표나 닫는 괄호는 남긴다
Nbt parseSnbt(std::string_view text);  // SNBT 를 읽는다 (TagParser.parseFully). 틀리면 std::runtime_error 나 std::out_of_range
std::string javaText(float v);         // Float.toString, Double.toString
std::string javaText(double v);

// 엔티티, 입자, 패킷이 함께 쓰는 읽기 (FriendlyByteBuf, ByteBufCodecs)
namespace wire {

inline int i8(Reader& r) { return std::int8_t(r.u8()); }
inline int i16(Reader& r) { return std::int16_t(r.u16()); }
inline float degrees(Reader& r) { return float(i8(r) * 360) / 256.0f; }  // Mth.unpackDegrees
std::int64_t varlong(Reader& r);
int count(Reader& r);                                                           // 목록 길이
int blockState(Reader& r, int otherwise = -1);                                  // 블록 상태 번호. 없는 번호면 otherwise, 그것도 없으면 ProtocolError
std::string id(Reader& r);                                                      // Identifier
// 레지스트리 번호와 그 이름. 없는 번호면 otherwise (바닐라의 DefaultedRegistry), 그것도 없으면 ProtocolError
int index(Reader& r, const Registries& reg, const std::string& registry, std::string_view otherwise = {});
std::string name(Reader& r, const Registries& reg, const std::string& registry, std::string_view otherwise = {});

template <class F> auto list(Reader& r, F each) {
    std::vector<decltype(each())> out;
    for (int n = count(r); n > 0; n--) out.push_back(each());
    return out;
}
template <class F> auto optional(Reader& r, F each) {
    return r.boolean() ? std::optional<decltype(each())>(each()) : std::nullopt;
}

// 자바 enum 의 번호와 이름. 표에 없는 번호를 다루는 법도 바닐라와 같다. 표 이름은 "DyeColor", "Fox.Variant" 처럼 자바 이름이다
void addEnum(const std::string& line);  // 표 파일의 "@이름..." 줄
int enumId(std::string_view table, int id);
const std::string& enumName(std::string_view table, int id);

}  // namespace wire
}  // namespace mc
