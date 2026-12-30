#pragma once
// 바이트를 글이나 작은 꾸러미로 바꾸고 되돌린다: base64, 압축
#include "bytes.h"

#include <optional>
#include <string>
#include <string_view>

namespace mc {

enum class Base64 { Plain, Url };             // Url: + / 대신 - _ 를 쓰고 끝의 = 가 없다
std::string base64(const std::uint8_t* data, std::size_t n, Base64 kind = Base64::Plain);
std::optional<Bytes> unbase64(std::string_view text, Base64 kind = Base64::Plain);  // 자바의 Base64.Decoder 처럼 엄격하다. 끝의 = 는 모두 있거나 없어야 한다

enum class Packing { Raw, Zlib, Gzip };       // deflate 를 싸는 법: 그대로, zlib, gzip
Bytes compress(Packing kind, const std::uint8_t* data, std::size_t n);
std::optional<Bytes> decompress(Packing kind, const std::uint8_t* data, std::size_t n, std::size_t most);  // 깨졌거나 푼 것이 most 보다 크면 없다

}  // namespace mc
