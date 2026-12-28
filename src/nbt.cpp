#include "nbt.h"

namespace mc {

// 자바의 변형 UTF-8 (0 을 C0 80 으로, BMP 밖 글자를 대리쌍 둘로 적는다) 을 보통 UTF-8 로
static std::string javaText(Reader& r) {
    const std::size_t n = r.u16();
    const std::uint8_t* s = r.take(n);
    std::string out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; i++) {
        if (s[i] == 0xC0 && i + 1 < n && s[i + 1] == 0x80) {
            out += '\0';
            i++;
        } else if (s[i] == 0xED && i + 5 < n && (s[i + 1] & 0xF0) == 0xA0 && s[i + 3] == 0xED && (s[i + 4] & 0xF0) == 0xB0) {
            const unsigned c = 0x10000 + ((s[i + 1] & 0x0Fu) << 16 | (s[i + 2] & 0x3Fu) << 10 | (s[i + 4] & 0x0Fu) << 6 | (s[i + 5] & 0x3Fu));
            out += {char(0xF0 | c >> 18), char(0x80 | (c >> 12 & 63)), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))};
            i += 5;
        } else {
            out += char(s[i]);
        }
    }
    return out;
}

static std::size_t arrayLength(Reader& r, std::size_t each) {
    const std::int32_t n = r.i32();
    if (n < 0 || std::size_t(n) * each > r.remaining()) throw ProtocolError("NBT 배열 길이가 잘못됨");
    return std::size_t(n);
}

static Nbt readTag(Reader& r, Nbt::Type type, int depth) {
    if (depth > 512) throw ProtocolError("NBT 가 너무 깊음");
    Nbt out;
    out.type = type;
    switch (type) {
        case Nbt::End: break;
        case Nbt::Byte: out.integer = std::int8_t(r.u8()); break;
        case Nbt::Short: out.integer = std::int16_t(r.u16()); break;
        case Nbt::Int: out.integer = r.i32(); break;
        case Nbt::Long: out.integer = r.i64(); break;
        case Nbt::Float: out.real = double(r.f32()) + 0.0; break;  // 바닐라 FloatTag.valueOf 처럼 -0.0 을 0.0 으로 바꾼다
        case Nbt::Double: out.real = r.f64() + 0.0; break;
        case Nbt::String: out.text = javaText(r); break;
        case Nbt::ByteArray:
            for (std::size_t n = arrayLength(r, 1); n-- > 0;) out.numbers.push_back(std::int8_t(r.u8()));
            break;
        case Nbt::IntArray:
            for (std::size_t n = arrayLength(r, 4); n-- > 0;) out.numbers.push_back(r.i32());
            break;
        case Nbt::LongArray:
            for (std::size_t n = arrayLength(r, 8); n-- > 0;) out.numbers.push_back(r.i64());
            break;
        case Nbt::List: {
            const auto element = Nbt::Type(r.u8());
            const std::int32_t n = r.i32();
            if (n > 0 && element == Nbt::End) throw ProtocolError("NBT 목록에 종류가 없음");
            for (std::int32_t i = 0; i < n; i++) {
                Nbt e = readTag(r, element, depth + 1);
                if (e.type == Nbt::Compound && e.fields.size() == 1 && e.fields[0].first.empty()) {  // 종류가 섞인 목록은 원소가 {"": 값} 으로 싸여 온다 (ListTag.addAndUnwrap)
                    Nbt inner = std::move(e.fields[0].second);
                    e = std::move(inner);
                }
                out.list.push_back(std::move(e));
            }
            break;
        }
        case Nbt::Compound:
            while (const auto t = Nbt::Type(r.u8())) {
                std::string name = javaText(r);
                out.fields.emplace_back(std::move(name), readTag(r, t, depth + 1));
            }
            break;
        default: throw ProtocolError("모르는 NBT 종류 " + std::to_string(int(type)));
    }
    return out;
}

Nbt Nbt::read(Reader& r) { return readTag(r, Type(r.u8()), 0); }
Nbt Nbt::read(Reader& r, Type type) { return readTag(r, type, 0); }

const Nbt* Nbt::find(std::string_view key) const {
    for (auto it = fields.rbegin(); it != fields.rend(); ++it)
        if (it->first == key) return &it->second;
    return nullptr;
}
std::string Nbt::string(std::string_view key, std::string otherwise) const {
    const Nbt* n = find(key);
    return n && n->type == String ? n->text : otherwise;
}
int Nbt::i32(std::string_view key, int otherwise) const {
    const Nbt* n = find(key);
    return n && n->isNumber() ? n->i32() : otherwise;
}
double Nbt::number(std::string_view key, double otherwise) const {
    const Nbt* n = find(key);
    return n && n->isNumber() ? n->number() : otherwise;
}

}  // namespace mc
