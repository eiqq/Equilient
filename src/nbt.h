#pragma once
// NBT 값. 통신에서는 이름 없이 "종류 1바이트 + 내용" 으로 온다.
#include "bytes.h"

#include <utility>

namespace mc {

class Nbt {
public:
    enum Type : std::uint8_t { End, Byte, Short, Int, Long, Float, Double, ByteArray, String, List, Compound, IntArray, LongArray };

    static Nbt read(Reader& r);             // 통신용 (종류 End 면 빈 값)
    static Nbt read(Reader& r, Type type);  // 내용만

    Type type = End;
    std::int64_t integer = 0;               // Byte, Short, Int, Long
    double real = 0;                        // Float, Double
    std::string text;                       // String (UTF-8)
    std::vector<Nbt> list;                  // List
    std::vector<std::int64_t> numbers;      // ByteArray, IntArray, LongArray
    std::vector<std::pair<std::string, Nbt>> fields;  // Compound, 적힌 순서대로

    explicit operator bool() const { return type != End; }
    bool isNumber() const { return type >= Byte && type <= Double; }
    double number() const { return type >= Float ? real : double(integer); }        // 숫자가 아니면 0
    int i32() const { return type >= Float ? int(real) : int(integer); }
    const Nbt* find(std::string_view key) const;                                    // 없으면 nullptr
    std::string string(std::string_view key, std::string otherwise = {}) const;
    int i32(std::string_view key, int otherwise = 0) const;
    double number(std::string_view key, double otherwise = 0) const;
};

}  // namespace mc
