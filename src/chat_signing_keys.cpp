#include "chat_signing.h"
#include "json.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <dpapi.h>

#include <fstream>

#pragma comment(lib, "bcrypt")
#pragma comment(lib, "crypt32")

namespace mc::signing {
namespace {

constexpr DWORD maxJson = 65536;

void require(bool ok) {
    if (!ok) throw ProtocolError("채팅 키 형식 또는 서명이 잘못됨");
}

// PKCS#8을 풀 때 나온 임시 버퍼도 반납 전에 지운다.
template<class T>
struct Decoded {
    T* p = nullptr;
    DWORD size = 0;
    Decoded(const Decoded&) = delete;
    Decoded& operator=(const Decoded&) = delete;
    Decoded(LPCSTR type, const BYTE* data, DWORD n) {
        require(CryptDecodeObjectEx(X509_ASN_ENCODING, type, data, n, CRYPT_DECODE_ALLOC_FLAG, nullptr, &p, &size) != 0);
    }
    ~Decoded() {
        SecureZeroMemory(p, size);
        LocalFree(p);
    }
};

struct Wipe {
    void* data;
    std::size_t size;
    template<class T> explicit Wipe(T& value) : data(value.data()), size(value.size()) {}
    ~Wipe() { SecureZeroMemory(data, size); }
};

Bytes decode(std::string_view text, bool pem = false) {
    require(!text.empty() && text.size() <= maxJson && text.find('\0') == text.npos);
    DWORD n = DWORD(text.size());
    Bytes out(n);
    // 모장의 PEM은 PKCS#8·X.509인데도 머리말에 RSA가 붙는다.
    const DWORD mode = pem ? CRYPT_STRING_BASE64_ANY : CRYPT_STRING_BASE64;
    require(CryptStringToBinaryA(text.data(), n, mode | CRYPT_STRING_STRICT, out.data(), &n, nullptr, nullptr) && n);
    out.resize(n);
    return out;
}

std::string encode(const Bytes& data) {
    DWORD n = DWORD((data.size() + 2) / 3 * 4 + 1);
    std::string out(n, '\0');
    require(CryptBinaryToStringA(data.data(), DWORD(data.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, out.data(), &n) != 0);
    out.resize(n);
    return out;
}

void appendPem(std::string& json, const Bytes& der, const char* type) {
    auto b64 = encode(der);
    Wipe wipe{b64};
    json.append("-----BEGIN RSA ").append(type).append(" KEY-----\\n");
    for (std::size_t i = 0; i < b64.size(); i += 76) json.append(b64, i, 76).append("\\n");
    json.append("-----END RSA ").append(type).append(" KEY-----\\n");
}

std::int64_t millis(std::string_view s) {
    auto number = [&](int count) {
        int n = 0;
        while (count--) {
            require(!s.empty() && s.front() >= '0' && s.front() <= '9');
            n = 10 * n + (s.front() - '0');
            s.remove_prefix(1);
        }
        return WORD(n);
    };
    auto expect = [&](char c) {
        require(!s.empty() && s.front() == c);
        s.remove_prefix(1);
    };
    SYSTEMTIME t{};
    t.wYear = number(4); expect('-');
    t.wMonth = number(2); expect('-');
    t.wDay = number(2); expect(!s.empty() && s.front() == 't' ? 't' : 'T');
    t.wHour = number(2); expect(':');
    t.wMinute = number(2); expect(':');
    t.wSecond = number(2);
    if (!s.empty() && s.front() == '.') {
        s.remove_prefix(1);
        for (int i = 0, unit = 100; !s.empty() && s.front() >= '0' && s.front() <= '9'; ++i, unit /= 10) {
            require(i < 9);
            t.wMilliseconds = WORD(t.wMilliseconds + number(1) * unit);
        }
    }
    int offset = 0;
    if (s != "Z" && s != "z") {
        const bool west = !s.empty() && s.front() == '-';
        expect(west ? '-' : '+');
        const int h = number(2); expect(':');
        const int m = number(2);
        int sec = 0;
        if (!s.empty()) { expect(':'); sec = number(2); }
        require(s.empty() && h <= 18 && m < 60 && sec < 60 && (h < 18 || (!m && !sec)));
        offset = (west ? -1 : 1) * (h * 3600 + m * 60 + sec);
    }
    // ISO_INSTANT의 윤초와 자정. FILETIME 범위 밖이면 400년 주기를 이용한다.
    if (t.wHour == 23 && t.wMinute == 59 && t.wSecond == 60) t.wSecond = 59;
    if (t.wHour == 24 && !t.wMinute && !t.wSecond && !t.wMilliseconds) t.wHour = 0, offset -= 86400;
    const bool early = t.wYear < 1601;
    if (early) t.wYear += 2000;
    FILETIME file{};
    require(SystemTimeToFileTime(&t, &file) != 0);
    const auto ticks = (std::int64_t(file.dwHighDateTime) << 32) | file.dwLowDateTime;
    return ticks / 10000 - 11644473600000ll - offset * 1000 - (early ? 5 * 146097 * 86400000ll : 0);
}

std::filesystem::path keyPath(const std::filesystem::path& root, const Uuid& id) {
    std::string name;
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) name += '-';
        name += "0123456789abcdef"[id[i] >> 4];
        name += "0123456789abcdef"[id[i] & 15];
    }
    return root / "profilekeys" / (name + ".json");
}

template<std::size_t N>
std::array<BYTE, N> digest(const Bytes& payload) {
    std::array<BYTE, N> out;
    require(payload.size() <= MAXDWORD &&
            BCryptHash(N == 20 ? BCRYPT_SHA1_ALG_HANDLE : BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
                       const_cast<PUCHAR>(payload.data()), ULONG(payload.size()), out.data(), ULONG(N)) >= 0);
    return out;
}

}  // namespace

struct KeyHandle {
    BCRYPT_KEY_HANDLE key = nullptr;
    std::string cache;
    ~KeyHandle() {
        if (key) BCryptDestroyKey(key);
        SecureZeroMemory(cache.data(), cache.size());
    }
};

PublicKey::PublicKey(const Bytes& der) : handle(std::make_shared<KeyHandle>()) {
    require(!der.empty() && der.size() <= maxJson);
    Decoded<CERT_PUBLIC_KEY_INFO> info(X509_PUBLIC_KEY_INFO, der.data(), DWORD(der.size()));
    require(info.p->Algorithm.pszObjId && std::strcmp(info.p->Algorithm.pszObjId, szOID_RSA_RSA) == 0 &&
            CryptImportPublicKeyInfoEx2(X509_ASN_ENCODING, info.p, 0, nullptr, &handle->key));
}

bool PublicKey::verify(const Bytes& payload, const Signature& signature) const {
    auto hash = digest<32>(payload);
    BCRYPT_PKCS1_PADDING_INFO padding{BCRYPT_SHA256_ALGORITHM};
    return BCryptVerifySignature(handle->key, &padding, hash.data(), ULONG(hash.size()),
                                 const_cast<PUCHAR>(signature.data()), ULONG(signature.size()), BCRYPT_PAD_PKCS1) >= 0;
}

bool PublicKey::verifyProfile(const Uuid& id, const ProfilePublicKey& profile) const {
    if (profile.key.empty() || profile.key.size() > 512 || profile.signature.empty() || profile.signature.size() > 4096) return false;
    Writer payload;
    payload.data.reserve(24 + profile.key.size());
    payload.uuid(id).i64(profile.expiresAt).raw(profile.key.data(), profile.key.size());
    // 서비스가 프로필 키를 인증할 때만 SHA-1을 사용한다.
    auto hash = digest<20>(payload.data);
    BCRYPT_PKCS1_PADDING_INFO padding{BCRYPT_SHA1_ALGORITHM};
    return BCryptVerifySignature(handle->key, &padding, hash.data(), ULONG(hash.size()),
                                 const_cast<PUCHAR>(profile.signature.data()), ULONG(profile.signature.size()), BCRYPT_PAD_PKCS1) >= 0;
}

Signature ProfileKeyPair::sign(const Bytes& payload) const {
    Signature signature;
    auto hash = digest<32>(payload);
    BCRYPT_PKCS1_PADDING_INFO padding{BCRYPT_SHA256_ALGORITHM};
    ULONG n = 0;
    require(handle && BCryptSignHash(handle->key, &padding, hash.data(), ULONG(hash.size()),
                                    signature.data(), ULONG(signature.size()), &n, BCRYPT_PAD_PKCS1) >= 0 && n == signature.size());
    return signature;
}

ProfileKeyPair ProfileKeyPair::parse(std::string_view text) {
    require(text.size() <= maxJson);
    auto json = Json::parse(text);
    const bool cached = json.find("private_key") != nullptr;
    const auto& info = cached ? json.at("public_key") : json;
    const auto& expires = info.at(cached ? "expires_at" : "expiresAt").string();
    const auto& refresh = json.at(cached ? "refreshed_after" : "refreshedAfter").string();
    const auto& keys = cached ? json : json.at("keyPair");
    ProfileKeyPair out;
    out.refreshedAfter = millis(refresh);
    auto& pub = out.publicKey;
    pub.expiresAt = millis(expires);
    pub.key = decode((cached ? info.at("key") : keys.at("publicKey")).string(), true);
    pub.signature = decode(info.at(cached ? "signature_v2" : "publicKeySignatureV2").string());
    require(pub.key.size() <= 512 && pub.signature.size() <= 4096);
    PublicKey verifier(pub.key);

    auto& secret = const_cast<std::string&>(keys.at(cached ? "private_key" : "privateKey").string());
    Wipe wipe{secret};
    auto der = decode(secret, true);
    Wipe clear{der};
    Decoded<CRYPT_PRIVATE_KEY_INFO> pkcs8(PKCS_PRIVATE_KEY_INFO, der.data(), DWORD(der.size()));
    require(pkcs8.p->Algorithm.pszObjId && std::strcmp(pkcs8.p->Algorithm.pszObjId, szOID_RSA_RSA) == 0);
    const auto& key = pkcs8.p->PrivateKey;
    Decoded<BCRYPT_RSAKEY_BLOB> rsa(CNG_RSA_PRIVATE_KEY_BLOB, key.pbData, key.cbData);
    require(rsa.size >= sizeof(BCRYPT_RSAKEY_BLOB) && rsa.p->BitLength == 2048);
    out.handle = std::make_shared<KeyHandle>();
    const auto kind = rsa.p->Magic == BCRYPT_RSAFULLPRIVATE_MAGIC ? BCRYPT_RSAFULLPRIVATE_BLOB : BCRYPT_RSAPRIVATE_BLOB;
    require(BCryptImportKeyPair(BCRYPT_RSA_ALG_HANDLE, nullptr, kind, &out.handle->key,
                                reinterpret_cast<PUCHAR>(rsa.p), rsa.size, 0) >= 0);
    require(verifier.verify(pub.key, out.sign(pub.key)));

    // 명시적으로 저장할 때까지 캐시에 쓸 사본은 같은 프로세스에서만 풀 수 있게 둔다.
    auto& cache = out.handle->cache;
    cache.reserve(2 * text.size() + 1024);
    cache += "{\"private_key\":\"";
    appendPem(cache, der, "PRIVATE");
    cache.append("\",\"public_key\":{\"expires_at\":\"").append(expires).append("\",\"key\":\"");
    appendPem(cache, pub.key, "PUBLIC");
    cache.append("\",\"signature_v2\":\"").append(encode(pub.signature)).append("\"},\"refreshed_after\":\"").append(refresh).append("\"}");
    while (cache.size() % CRYPTPROTECTMEMORY_BLOCK_SIZE) cache += ' ';
    require(CryptProtectMemory(cache.data(), DWORD(cache.size()), CRYPTPROTECTMEMORY_SAME_PROCESS) != 0);
    return out;
}

std::optional<ProfileKeyPair> ProfileKeyPair::load(const std::filesystem::path& root, const Uuid& id) {
    std::ifstream file(keyPath(root, id), std::ios::binary | std::ios::ate);
    const std::streamoff size = file.tellg();
    if (size <= 0 || size > maxJson) return {};
    std::string text(std::size_t(size), '\0');
    Wipe wipe{text};
    if (!file.seekg(0).read(text.data(), size)) return {};
    try {
        return parse(text);
    } catch (const std::runtime_error&) {
        return {};
    }
}

void ProfileKeyPair::save(const std::filesystem::path& root, const Uuid& id) const {
    require(handle != nullptr);
    auto data = handle->cache;
    Wipe wipe{data};
    require(CryptUnprotectMemory(data.data(), DWORD(data.size()), CRYPTPROTECTMEMORY_SAME_PROCESS) != 0);
    const auto path = keyPath(root, id);
    std::filesystem::create_directories(path.parent_path());
    // 쓰다가 중단되어도 이전 키는 남긴다.
    wchar_t temp[MAX_PATH];
    if (GetTempFileNameW(path.parent_path().c_str(), L"key", 0, temp)) {
        std::ofstream file(temp, std::ios::binary);
        file.write(data.data(), std::streamsize(data.size()));
        file.close();
        if (file && MoveFileExW(temp, path.c_str(), MOVEFILE_REPLACE_EXISTING)) return;
        DeleteFileW(temp);
    }
    throw std::runtime_error("채팅 키 캐시 저장 실패");
}

}  // namespace mc::signing
