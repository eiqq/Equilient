// 맥의 빌드에서 src/crypto.cpp 대신 들어간다. 같은 함수들을 맥에 든 CommonCrypto 와 Security 로
#include "../crypto.h"
#include "secure.h"

#include <CommonCrypto/CommonCrypto.h>

#include <algorithm>
#include <array>

namespace mc {
namespace {
void check(bool ok, const char* what) { if (!ok) throw std::runtime_error(std::string("암호 처리 실패: ") + what); }

Bytes cipher(CCOperation way, CCMode mode, CCPadding padding, Data key, Data vector, Data data, bool& ok) {
    CCCryptorRef c = nullptr;
    ok = CCCryptorCreateWithMode(way, mode, kCCAlgorithmAES, padding, vector.at, key.at, key.size, nullptr, 0, 0, 0, &c) == kCCSuccess;
    if (!ok) return {};
    Bytes out(CCCryptorGetOutputLength(c, data.size, true) + kBlockSize);
    std::size_t a = 0, b = 0;
    ok = CCCryptorUpdate(c, data.at, data.size, out.data(), out.size(), &a) == kCCSuccess && CCCryptorFinal(c, out.data() + a, out.size() - a, &b) == kCCSuccess;
    CCCryptorRelease(c);
    return out.resize(ok ? a + b : 0), out;
}

// GCM 은 맥의 C 함수에 없다 (Swift 의 CryptoKit 에만). AES 한 덩이씩으로 짓는다. 애드온의 crypto 와 설정의 비밀에만 쓰여 느려도 된다
using Block = std::array<std::uint8_t, 16>;
struct Gcm {
    CCCryptorRef aes = nullptr;
    std::uint64_t hi = 0, lo = 0;  // H
    std::uint64_t yh = 0, yl = 0;
    explicit Gcm(Data key) {
        check(CCCryptorCreateWithMode(kCCEncrypt, kCCModeECB, kCCAlgorithmAES, ccNoPadding, nullptr, key.at, key.size, nullptr, 0, 0, 0, &aes) == kCCSuccess, "AES 열쇠");
        const Block h = one({});
        for (int i = 0; i < 8; i++) hi = hi << 8 | h[std::size_t(i)], lo = lo << 8 | h[std::size_t(i + 8)];
    }
    ~Gcm() { if (aes) CCCryptorRelease(aes); }
    Gcm(const Gcm&) = delete;
    Block one(const Block& in) const {
        Block out{};
        std::size_t done = 0;
        check(CCCryptorUpdate(aes, in.data(), 16, out.data(), 16, &done) == kCCSuccess && done == 16, "AES");
        return out;
    }
    void mix(const std::uint8_t* p, std::size_t n) {  // GHASH 에 한 덩이
        for (std::size_t i = 0; i < n; i++) (i < 8 ? yh : yl) ^= std::uint64_t(p[i]) << (56 - 8 * (i % 8));
        std::uint64_t zh = 0, zl = 0, vh = hi, vl = lo;
        for (int i = 0; i < 128; i++) {
            const std::uint64_t bit = (i < 64 ? yh >> (63 - i) : yl >> (127 - i)) & 1;
            zh ^= vh & (0 - bit), zl ^= vl & (0 - bit);
            const std::uint64_t carry = vl & 1;
            vl = vl >> 1 | vh << 63, vh = vh >> 1 ^ (0xe100000000000000ull & (0 - carry));
        }
        yh = zh, yl = zl;
    }
    void hash(Data d) { for (std::size_t at = 0; at < d.size; at += 16) mix(d.at + at, std::min<std::size_t>(16, d.size - at)); }
    Block start(Data nonce) {
        Block c{};
        if (nonce.size == 12) return std::copy(nonce.at, nonce.at + 12, c.begin()), c[15] = 1, c;
        hash(nonce), lengths(0, nonce.size), put(c.data()), yh = yl = 0;
        return c;
    }
    void lengths(std::size_t a, std::size_t b) {
        std::uint8_t n[16];
        for (int i = 0; i < 8; i++) n[i] = std::uint8_t(std::uint64_t(a) * 8 >> (56 - 8 * i)), n[i + 8] = std::uint8_t(std::uint64_t(b) * 8 >> (56 - 8 * i));
        mix(n, 16);
    }
    void put(std::uint8_t* out) const { for (int i = 0; i < 8; i++) out[i] = std::uint8_t(yh >> (56 - 8 * i)), out[i + 8] = std::uint8_t(yl >> (56 - 8 * i)); }
    void stream(Block c, Data in, std::uint8_t* out) const {
        for (std::size_t at = 0; at < in.size; at += 16) {
            for (int i = 15; i >= 12 && !++c[std::size_t(i)]; i--) {}
            const Block k = one(c);
            for (std::size_t i = 0; i < 16 && at + i < in.size; i++) out[at + i] = in.at[at + i] ^ k[i];
        }
    }
    Block tag(const Block& first, Data extra, Data sealed) {
        yh = yl = 0, hash(extra), hash(sealed), lengths(extra.size, sealed.size);
        Block t, k = one(first);
        put(t.data());
        for (std::size_t i = 0; i < 16; i++) t[i] ^= k[i];
        return t;
    }
};
}  // namespace

Bytes randomBytes(std::size_t n) {
    Bytes out(n);
    return check(SecRandomCopyBytes(kSecRandomDefault, n, out.data()) == errSecSuccess, "난수"), out;
}
Bytes digest(Digest kind, Data d) {
    static constexpr std::size_t kSizes[] = {16, 20, 32, 48, 64};
    Bytes out(kSizes[int(kind)]);
    const auto n = CC_LONG(d.size);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    switch (kind) {
    case Digest::Md5: CC_MD5(d.at, n, out.data()); break;  // 오프라인 UUID 가 바닐라에서 MD5 다
    case Digest::Sha1: CC_SHA1(d.at, n, out.data()); break;
    case Digest::Sha256: CC_SHA256(d.at, n, out.data()); break;
    case Digest::Sha384: CC_SHA384(d.at, n, out.data()); break;
    case Digest::Sha512: CC_SHA512(d.at, n, out.data()); break;
    }
#pragma clang diagnostic pop
    return out;
}
Bytes hmac(Digest kind, Data key, Data d) {
    static constexpr CCHmacAlgorithm kKinds[] = {kCCHmacAlgMD5, kCCHmacAlgSHA1, kCCHmacAlgSHA256, kCCHmacAlgSHA384, kCCHmacAlgSHA512};
    static constexpr std::size_t kSizes[] = {16, 20, 32, 48, 64};
    Bytes out(kSizes[int(kind)]);
    return CCHmac(kKinds[int(kind)], key.at, key.size, d.at, d.size, out.data()), out;
}

Bytes seal(Data key, Data nonce, Data data, Data extra) {
    Bytes out(data.size + kSealTag);
    Gcm g(key);
    const Block first = g.start(nonce);
    g.stream(first, data, out.data());
    const Block t = g.tag(first, extra, {out.data(), data.size});
    return std::copy(t.begin(), t.end(), out.begin() + std::ptrdiff_t(data.size)), out;
}
std::optional<Bytes> unseal(Data key, Data nonce, Data data, Data extra) {
    if (data.size < kSealTag) return std::nullopt;
    Gcm g(key);
    const Block first = g.start(nonce);
    const Data sealed(data.at, data.size - kSealTag);
    const Block t = g.tag(first, extra, sealed);
    std::uint8_t wrong = 0;
    for (std::size_t i = 0; i < 16; i++) wrong |= std::uint8_t(t[i] ^ data.at[sealed.size + i]);
    if (wrong) return std::nullopt;
    Bytes out(sealed.size);
    return g.stream(first, sealed, out.data()), out;
}
Bytes encrypt(Data key, Data vector, Data data) {
    bool ok = false;
    Bytes out = cipher(kCCEncrypt, kCCModeCBC, ccPKCS7Padding, key, vector, data, ok);
    return check(ok, "AES-CBC"), out;
}
std::optional<Bytes> decrypt(Data key, Data vector, Data data) {
    if (!data.size || data.size % kBlockSize) return std::nullopt;
    bool ok = false;
    Bytes plain = cipher(kCCDecrypt, kCCModeCBC, ccNoPadding, key, vector, data, ok);  // 채움은 우리가 본다: CommonCrypto 는 틀린 채움도 받아 준다
    const std::size_t pad = ok && !plain.empty() ? plain.back() : 0;
    if (!pad || pad > kBlockSize || pad > plain.size() || !std::all_of(plain.end() - std::ptrdiff_t(pad), plain.end(), [&](std::uint8_t b) { return b == pad; })) return std::nullopt;
    return plain.resize(plain.size() - pad), plain;
}

Bytes rsaEncrypt(const Bytes& publicKey, const Bytes& data) {
    const mac::Ref<SecKeyRef> key = mac::publicKey(publicKey);
    if (!key) throw std::runtime_error("서버의 공개 키를 쓸 수 없음");
    const mac::Ref<CFDataRef> out(SecKeyCreateEncryptedData(key.get(), kSecKeyAlgorithmRSAEncryptionPKCS1, mac::data(data.data(), data.size()).get(), nullptr));
    return check(bool(out), "RSA"), mac::bytes(out.get());
}
bool rsaVerify(const Bytes& publicKey, Data data, Data signature) {
    const mac::Ref<SecKeyRef> key = mac::publicKey(publicKey);
    if (!key) throw std::runtime_error("서버의 공개 키를 쓸 수 없음");
    return SecKeyVerifySignature(key.get(), kSecKeyAlgorithmRSASignatureMessagePKCS1v15SHA256, mac::data(data.at, data.size).get(), mac::data(signature.at, signature.size).get(), nullptr);
}

std::string signedHex(const std::uint8_t (&sha1)[20]) {  // src/crypto.cpp 의 것 그대로
    std::uint8_t v[20];
    std::copy(std::begin(sha1), std::end(sha1), v);
    const bool negative = v[0] & 0x80;
    if (negative)
        for (int i = 19, carry = 1; i >= 0; i--) {
            const int b = (~v[i] & 255) + carry;
            v[i] = std::uint8_t(b), carry = b >> 8;
        }
    std::string s;
    for (const std::uint8_t b : v) s += "0123456789abcdef"[b >> 4], s += "0123456789abcdef"[b & 15];
    s.erase(0, std::min(s.find_first_not_of('0'), s.size() - 1));
    return negative ? "-" + s : s;
}
std::string loginDigest(const std::string& serverId, const Bytes& secret, const Bytes& publicKey) {
    Bytes all(serverId.begin(), serverId.end());
    all.insert(all.end(), secret.begin(), secret.end()), all.insert(all.end(), publicKey.begin(), publicKey.end());
    const Bytes sum = digest(Digest::Sha1, all);
    std::uint8_t hash[20];
    return std::copy(sum.begin(), sum.end(), hash), signedHex(hash);
}

struct StreamCipher::Impl {
    CCCryptorRef c = nullptr;
    ~Impl() { if (c) CCCryptorRelease(c); }
};
StreamCipher::StreamCipher(const Bytes& secret, const Bytes& vector, bool encrypt) : impl(std::make_unique<Impl>()) {
    if (secret.size() != 16 || vector.size() != 16) throw std::runtime_error("AES 열쇠의 길이가 16이 아님");
    check(CCCryptorCreateWithMode(encrypt ? kCCEncrypt : kCCDecrypt, kCCModeCFB8, kCCAlgorithmAES, ccNoPadding, vector.data(), secret.data(), 16, nullptr, 0, 0, 0, &impl->c) == kCCSuccess, "CFB");
}
StreamCipher::~StreamCipher() = default;
void StreamCipher::apply(std::uint8_t* data, std::size_t n) {
    std::size_t done = 0;
    if (n) check(CCCryptorUpdate(impl->c, data, n, data, n, &done) == kCCSuccess && done == n, "AES 흐름");
}

}  // namespace mc
