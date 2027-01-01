#pragma once
// 맥의 빌드에서만: Security 프레임워크를 C++ 에서 쓰기 좋게
#include "../bytes.h"

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

#include <memory>

namespace mc::mac {

struct Release { void operator()(const void* p) const { if (p) CFRelease(p); } };
template <class T> struct Ref {  // CFRelease 로 놓는 것
    T at = nullptr;
    Ref() = default;
    explicit Ref(T p) : at(p) {}
    Ref(Ref&& o) noexcept : at(std::exchange(o.at, nullptr)) {}
    Ref& operator=(Ref&& o) noexcept { return std::swap(at, o.at), *this; }
    Ref(const Ref&) = delete;
    ~Ref() { if (at) CFRelease(at); }
    T get() const { return at; }
    explicit operator bool() const { return at != nullptr; }
};
inline Ref<CFDataRef> data(const void* p, std::size_t n) { return Ref<CFDataRef>(CFDataCreate(nullptr, static_cast<const UInt8*>(p), CFIndex(n))); }
inline Bytes bytes(CFDataRef d) { return d ? Bytes(CFDataGetBytePtr(d), CFDataGetBytePtr(d) + CFDataGetLength(d)) : Bytes(); }

// DER 의 한 칸: 머리를 넘기고 내용의 범위를 준다. 틀리면 거짓
inline bool der(const std::uint8_t*& p, const std::uint8_t* end, std::uint8_t tag, const std::uint8_t*& inner, const std::uint8_t*& innerEnd) {
    if (end - p < 2 || *p++ != tag) return false;
    std::size_t n = *p++;
    if (n & 0x80) {
        const int more = int(n & 0x7f);
        if (more < 1 || more > 4 || end - p < more) return false;
        n = 0;
        for (int i = 0; i < more; i++) n = n << 8 | *p++;
    }
    if (std::size_t(end - p) < n) return false;
    return inner = p, innerEnd = p += n, true;
}
inline Ref<SecKeyRef> rsa(const std::uint8_t* p, std::size_t n, bool secret) {  // PKCS#1
    const void* names[] = {kSecAttrKeyType, kSecAttrKeyClass};
    const void* values[] = {kSecAttrKeyTypeRSA, secret ? kSecAttrKeyClassPrivate : kSecAttrKeyClassPublic};
    const Ref<CFDictionaryRef> how(CFDictionaryCreate(nullptr, names, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
    return Ref<SecKeyRef>(SecKeyCreateWithData(data(p, n).get(), how.get(), nullptr));
}
inline Ref<SecKeyRef> publicKey(const Bytes& x509) {  // SEQUENCE { SEQUENCE 알고리즘, BIT STRING { 0, PKCS#1 } }
    const std::uint8_t *p = x509.data(), *end = p + x509.size(), *a = nullptr, *ae = nullptr, *b = nullptr, *be = nullptr;
    if (!der(p, end, 0x30, a, ae) || !der(a, ae, 0x30, b, be) || !der(a, ae, 0x03, b, be) || be - b < 2 || *b != 0) return {};
    return rsa(b + 1, std::size_t(be - b - 1), false);
}
inline Ref<SecKeyRef> privateKey(const Bytes& pkcs8) {  // SEQUENCE { INTEGER, SEQUENCE 알고리즘, OCTET STRING { PKCS#1 } }
    const std::uint8_t *p = pkcs8.data(), *end = p + pkcs8.size(), *a = nullptr, *ae = nullptr, *b = nullptr, *be = nullptr;
    if (!der(p, end, 0x30, a, ae) || !der(a, ae, 0x02, b, be) || !der(a, ae, 0x30, b, be) || !der(a, ae, 0x04, b, be)) return {};
    return rsa(b, std::size_t(be - b), true);
}

}  // namespace mc::mac
