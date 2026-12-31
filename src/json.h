#pragma once
// JSON 읽기. 숫자는 글자 그대로 들고 있다가 쓸 때 바꾼다 (자바처럼 float 로 바로 반올림해야 값이 같다).
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mc {

struct JsonError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using Field = std::pair<std::string, Json>;

    // 틀리면 JsonError. lenient: 바닐라가 폰트와 언어 파일만 느슨하게 읽는 방식 (Gson lenient: 주석, 작은따옴표, 따옴표 없는 글자, ; 와 =)
    static Json parse(std::string_view text, bool lenient = false);
    // 맨 앞의 값 하나만 읽고 그 뒤에 붙은 글은 보지 않는다 (GsonHelper.parse, fromJson). 바닐라는 입자, 모델, sounds.json, .mcmeta, credits.json 을 이렇게 읽고,
    // 블록 상태, 아이템, 아틀라스, 장비, 셰이더 설정은 뒤에 무엇이 있으면 거절한다 (StrictJsonParser). 폰트와 언어 파일도 거절한다
    static Json first(std::string_view text);

    Type type = Type::Null;
    bool is(Type t) const { return type == t; }

    // 형이 다르면 JsonError
    bool boolean() const;
    double number() const;
    const std::string& numberText() const { if (!is(Type::Number)) throw JsonError("숫자가 아님"); return text; }
    float f32() const;
    int integer() const;  // 소수는 버린다 (자바 intValue)
    const std::string& string() const;
    std::string word() const;  // 글, 숫자, 참거짓을 글자로 (GsonHelper.convertToString). 나머지는 JsonError
    const std::vector<Json>& items() const;    // 배열
    const std::vector<Field>& fields() const;  // 객체, 적힌 순서대로

    const Json* find(std::string_view key) const;  // 객체가 아니거나 없으면 nullptr. 같은 이름이 여럿이면 마지막 것
    const Json& at(std::string_view key) const;    // 없으면 JsonError

    // 없으면 기본값
    bool boolean(std::string_view key, bool otherwise) const { const Json* j = find(key); return j ? j->boolean() : otherwise; }
    float f32(std::string_view key, float otherwise) const { const Json* j = find(key); return j ? j->f32() : otherwise; }
    int integer(std::string_view key, int otherwise) const { const Json* j = find(key); return j ? j->integer() : otherwise; }
    std::string string(std::string_view key, std::string otherwise) const { const Json* j = find(key); return j ? j->string() : otherwise; }

private:
    std::string text;  // 문자열, 숫자, "true"
    std::vector<Json> list;
    std::vector<Field> object;
    friend class JsonParser;
};

}  // namespace mc
