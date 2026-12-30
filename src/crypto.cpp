#include "crypto.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>

#include <algorithm>

#pragma comment(lib, "bcrypt")
#pragma comment(lib, "crypt32")

namespace mc {
namespace {

void check(NTSTATUS status, const char* what) {
    if (status < 0) throw std::runtime_error(std::string("암호 처리 실패: ") + what);
}
PUCHAR raw(const std::uint8_t* p) { return const_cast<PUCHAR>(p); }

}  // namespace

Bytes randomBytes(std::size_t n) {
    Bytes out(n);
    check(BCryptGenRandom(nullptr, out.data(), ULONG(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG), "난수");
    return out;
}

namespace {
Bytes hashed(BCRYPT_ALG_HANDLE algorithm, Digest kind, Data key, Data data) {
    static constexpr std::size_t kSizes[] = {16, 20, 32, 48, 64};
    Bytes out(kSizes[int(kind)]);
    check(BCryptHash(algorithm, raw(key.at), ULONG(key.size), raw(data.at), ULONG(data.size), out.data(), ULONG(out.size())), "해시");
    return out;
}

struct Key {
    BCRYPT_KEY_HANDLE handle = nullptr;
    Key() = default;
    Key(const Key&) = delete;
    ~Key() { if (handle) BCryptDestroyKey(handle); }
};
struct Aes : Key {
    Aes(BCRYPT_ALG_HANDLE algorithm, Data key) { check(BCryptGenerateSymmetricKey(algorithm, &handle, nullptr, 0, raw(key.at), ULONG(key.size), 0), "AES 열쇠"); }
};
struct Rsa : Key {
    explicit Rsa(const Bytes& der) {
        CERT_PUBLIC_KEY_INFO* info = nullptr;
        DWORD size = 0;
        if (!CryptDecodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO, der.data(), DWORD(der.size()), CRYPT_DECODE_ALLOC_FLAG, nullptr, &info, &size)) throw std::runtime_error("서버의 공개 키를 읽을 수 없음");
        const BOOL ok = CryptImportPublicKeyInfoEx2(X509_ASN_ENCODING, info, 0, nullptr, &handle);
        LocalFree(info);
        if (!ok) throw std::runtime_error("서버의 공개 키를 쓸 수 없음");
    }
};
struct Gcm : BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO {
    Gcm(Data nonce, std::uint8_t* tag, Data extra) {
        BCRYPT_INIT_AUTH_MODE_INFO(*this);
        pbNonce = raw(nonce.at), cbNonce = ULONG(nonce.size), pbTag = tag, cbTag = ULONG(kSealTag), pbAuthData = raw(extra.at), cbAuthData = ULONG(extra.size);
    }
};
}  // namespace

Bytes digest(Digest kind, Data data) {
    const BCRYPT_ALG_HANDLE algorithms[] = {BCRYPT_MD5_ALG_HANDLE, BCRYPT_SHA1_ALG_HANDLE, BCRYPT_SHA256_ALG_HANDLE, BCRYPT_SHA384_ALG_HANDLE, BCRYPT_SHA512_ALG_HANDLE};
    return hashed(algorithms[int(kind)], kind, {}, data);
}
Bytes hmac(Digest kind, Data key, Data data) {
    const BCRYPT_ALG_HANDLE algorithms[] = {BCRYPT_HMAC_MD5_ALG_HANDLE, BCRYPT_HMAC_SHA1_ALG_HANDLE, BCRYPT_HMAC_SHA256_ALG_HANDLE, BCRYPT_HMAC_SHA384_ALG_HANDLE, BCRYPT_HMAC_SHA512_ALG_HANDLE};
    return hashed(algorithms[int(kind)], kind, key, data);
}

Bytes seal(Data key, Data nonce, Data data, Data extra) {
    Bytes out(data.size + kSealTag);
    const Aes aes(BCRYPT_AES_GCM_ALG_HANDLE, key);
    Gcm mode(nonce, out.data() + data.size, extra);
    ULONG done = 0;
    check(BCryptEncrypt(aes.handle, raw(data.at), ULONG(data.size), &mode, nullptr, 0, out.data(), ULONG(data.size), &done, 0), "AES-GCM");
    return out;
}
std::optional<Bytes> unseal(Data key, Data nonce, Data data, Data extra) {
    if (data.size < kSealTag) return std::nullopt;
    Bytes out(data.size - kSealTag);
    const Aes aes(BCRYPT_AES_GCM_ALG_HANDLE, key);
    Gcm mode(nonce, raw(data.at + out.size()), extra);
    ULONG done = 0;
    if (BCryptDecrypt(aes.handle, raw(data.at), ULONG(out.size()), &mode, nullptr, 0, out.data(), ULONG(out.size()), &done, 0) < 0) return std::nullopt;
    return out;
}

Bytes encrypt(Data key, Data vector, Data data) {
    Bytes out((data.size / kBlockSize + 1) * kBlockSize), chain(vector.at, vector.at + vector.size);  // chain: CNG 가 고쳐 쓴다
    const Aes aes(BCRYPT_AES_CBC_ALG_HANDLE, key);
    ULONG done = 0;
    check(BCryptEncrypt(aes.handle, raw(data.at), ULONG(data.size), nullptr, chain.data(), ULONG(chain.size()), out.data(), ULONG(out.size()), &done, BCRYPT_BLOCK_PADDING), "AES-CBC");
    return out;
}
std::optional<Bytes> decrypt(Data key, Data vector, Data data) {
    if (!data.size || data.size % kBlockSize) return std::nullopt;
    Bytes out(data.size), chain(vector.at, vector.at + vector.size);
    const Aes aes(BCRYPT_AES_CBC_ALG_HANDLE, key);
    ULONG done = 0;
    if (BCryptDecrypt(aes.handle, raw(data.at), ULONG(data.size), nullptr, chain.data(), ULONG(chain.size()), out.data(), ULONG(out.size()), &done, BCRYPT_BLOCK_PADDING) < 0) return std::nullopt;
    return out.resize(done), out;
}

Bytes rsaEncrypt(const Bytes& publicKey, const Bytes& data) {
    const Rsa key(publicKey);
    ULONG n = 0;
    check(BCryptEncrypt(key.handle, raw(data.data()), ULONG(data.size()), nullptr, nullptr, 0, nullptr, 0, &n, BCRYPT_PAD_PKCS1), "RSA");
    Bytes out(n);
    check(BCryptEncrypt(key.handle, raw(data.data()), ULONG(data.size()), nullptr, nullptr, 0, out.data(), n, &n, BCRYPT_PAD_PKCS1), "RSA");
    out.resize(n);
    return out;
}
bool rsaVerify(const Bytes& publicKey, Data data, Data signature) {
    const Rsa key(publicKey);
    Bytes sum = digest(Digest::Sha256, data);
    BCRYPT_PKCS1_PADDING_INFO padding{BCRYPT_SHA256_ALGORITHM};
    return BCryptVerifySignature(key.handle, &padding, sum.data(), ULONG(sum.size()), raw(signature.at), ULONG(signature.size), BCRYPT_PAD_PKCS1) >= 0;
}

std::string signedHex(const std::uint8_t (&sha1)[20]) {
    std::uint8_t v[20];
    std::copy(std::begin(sha1), std::end(sha1), v);
    const bool negative = v[0] & 0x80;
    if (negative)  // 2의 보수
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
    all.insert(all.end(), secret.begin(), secret.end());
    all.insert(all.end(), publicKey.begin(), publicKey.end());
    std::uint8_t hash[20];
    check(BCryptHash(BCRYPT_SHA1_ALG_HANDLE, nullptr, 0, all.data(), ULONG(all.size()), hash, sizeof hash), "SHA-1");
    return signedHex(hash);
}

struct StreamCipher::Impl {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    std::uint8_t vector[16];
    bool encrypt = false;
    ~Impl() {
        if (key) BCryptDestroyKey(key);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    }
};

StreamCipher::StreamCipher(const Bytes& secret, const Bytes& vector, bool encrypt) : impl(std::make_unique<Impl>()) {
    if (secret.size() != 16 || vector.size() != 16) throw std::runtime_error("AES 열쇠의 길이가 16이 아님");
    impl->encrypt = encrypt;
    std::copy(vector.begin(), vector.end(), impl->vector);
    check(BCryptOpenAlgorithmProvider(&impl->algorithm, BCRYPT_AES_ALGORITHM, nullptr, 0), "AES");
    check(BCryptSetProperty(impl->algorithm, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_CFB)), sizeof BCRYPT_CHAIN_MODE_CFB, 0), "CFB");  // 되먹임 길이의 기본값이 1바이트(CFB8)다
    check(BCryptGenerateSymmetricKey(impl->algorithm, &impl->key, nullptr, 0, raw(secret.data()), 16, 0), "열쇠");
}

StreamCipher::~StreamCipher() = default;

void StreamCipher::apply(std::uint8_t* data, std::size_t n) {
    for (std::size_t at = 0; at < n;) {
        const ULONG part = ULONG(std::min<std::size_t>(n - at, 1 << 20));
        ULONG done = 0;
        check(impl->encrypt ? BCryptEncrypt(impl->key, data + at, part, nullptr, impl->vector, 16, data + at, part, &done, 0) : BCryptDecrypt(impl->key, data + at, part, nullptr, impl->vector, 16, data + at, part, &done, 0), "AES 흐름");
        at += part;
    }
}

}  // namespace mc
