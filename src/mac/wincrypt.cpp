// 맥의 빌드에서만: shim/bcrypt.h 와 shim/wincrypt.h 의 몸통
#include "secure.h"
#include "../log.h"
#include "../app_name.h"
#include "../crypto.h"

#include <wincrypt.h>

#include <cstdlib>
#include <cstring>

using namespace mc;
namespace {
struct Key { mac::Ref<SecKeyRef> key; };
SecKeyAlgorithm algorithm(void* padding) { return std::wstring(static_cast<BCRYPT_PKCS1_PADDING_INFO*>(padding)->pszAlgId) == L"SHA1" ? kSecKeyAlgorithmRSASignatureDigestPKCS1v15SHA1 : kSecKeyAlgorithmRSASignatureDigestPKCS1v15SHA256; }
constexpr std::uint8_t kRsa[] = {0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01};  // szOID_RSA_RSA
BOOL give(const Bytes& b, DATA_BLOB* out) {
    out->pbData = static_cast<BYTE*>(std::malloc(b.size() + 1)), out->cbData = DWORD(b.size());
    return out->pbData && (std::memcpy(out->pbData, b.data(), b.size()), true);
}
// 이 사람의 키체인에 둔 열쇠. 없으면 만든다. 계정 파일은 이것으로 잠근다. 물을 때마다 맥이 사람에게 창으로 물을 수 있어 한 번만 묻고, 거절도 끌 때까지 기억한다
Bytes askChain();
const Bytes& chainKey() { static const Bytes k = askChain(); return k; }
Bytes askChain() {
    const mac::Ref<CFStringRef> service(CFStringCreateWithCString(nullptr, APP_NAME, kCFStringEncodingUTF8)), account(CFStringCreateWithCString(nullptr, "accounts", kCFStringEncodingUTF8));
    const auto table = [](std::initializer_list<std::pair<const void*, const void*>> all) {
        mac::Ref<CFMutableDictionaryRef> d(CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
        for (const auto& [k, v] : all) CFDictionarySetValue(d.get(), k, v);
        return d;
    };
    const auto find = table({{kSecClass, kSecClassGenericPassword}, {kSecAttrService, service.get()}, {kSecAttrAccount, account.get()}, {kSecReturnData, kCFBooleanTrue}});
    CFTypeRef found = nullptr;
    const OSStatus answer = SecItemCopyMatching(find.get(), &found);
    if (answer != errSecSuccess && answer != errSecItemNotFound) return logWarn("키체인이 열쇠를 주지 않음: %d. 이번에는 로그인을 적지 않는다", int(answer)), Bytes();
    if (answer == errSecSuccess && found) {
        const mac::Ref<CFTypeRef> held(found);
        if (const Bytes k = mac::bytes(static_cast<CFDataRef>(found)); k.size() == 32) return k;
    }
    const Bytes fresh = randomBytes(32);
    const auto value = mac::data(fresh.data(), fresh.size());
    const auto add = table({{kSecClass, kSecClassGenericPassword}, {kSecAttrService, service.get()}, {kSecAttrAccount, account.get()}, {kSecValueData, value.get()}});
    return SecItemAdd(add.get(), nullptr) == errSecSuccess ? fresh : Bytes();
}
}  // namespace

NTSTATUS BCryptHash(BCRYPT_ALG_HANDLE kind, PUCHAR, ULONG, PUCHAR in, ULONG n, PUCHAR out, ULONG size) {
    const Bytes sum = digest(kind == BCRYPT_MD5_ALG_HANDLE ? Digest::Md5 : kind == BCRYPT_SHA1_ALG_HANDLE ? Digest::Sha1 : Digest::Sha256, {in, n});
    return sum.size() == size ? (std::memcpy(out, sum.data(), size), 0) : -1;
}
NTSTATUS BCryptDestroyKey(BCRYPT_KEY_HANDLE key) { return delete static_cast<Key*>(key), 0; }
NTSTATUS BCryptImportKeyPair(BCRYPT_ALG_HANDLE, BCRYPT_KEY_HANDLE, const wchar_t*, BCRYPT_KEY_HANDLE* out, PUCHAR blob, ULONG n, ULONG) {
    if (n <= sizeof(BCRYPT_RSAKEY_BLOB)) return -1;
    auto key = mac::rsa(blob + sizeof(BCRYPT_RSAKEY_BLOB), n - sizeof(BCRYPT_RSAKEY_BLOB), true);
    return key ? (*out = new Key{std::move(key)}, 0) : -1;
}
NTSTATUS BCryptSignHash(BCRYPT_KEY_HANDLE key, void* padding, PUCHAR hash, ULONG n, PUCHAR out, ULONG size, ULONG* done, ULONG) {
    const mac::Ref<CFDataRef> made(SecKeyCreateSignature(static_cast<Key*>(key)->key.get(), algorithm(padding), mac::data(hash, n).get(), nullptr));
    const Bytes b = mac::bytes(made.get());
    if (b.empty() || b.size() > size) return -1;
    return std::memcpy(out, b.data(), b.size()), *done = ULONG(b.size()), 0;
}
NTSTATUS BCryptVerifySignature(BCRYPT_KEY_HANDLE key, void* padding, PUCHAR hash, ULONG n, PUCHAR signature, ULONG size, ULONG) {
    return SecKeyVerifySignature(static_cast<Key*>(key)->key.get(), algorithm(padding), mac::data(hash, n).get(), mac::data(signature, size).get(), nullptr) ? 0 : -1;
}

BOOL CryptDecodeObjectEx(DWORD, LPCSTR type, const BYTE* in, DWORD n, DWORD, void*, void* out, DWORD* size) {
    const std::uint8_t *p = in, *end = in + n, *a = nullptr, *ae = nullptr, *b = nullptr, *be = nullptr;
    const auto rsaOnly = [&] { return be - b >= std::ptrdiff_t(sizeof kRsa) && !std::memcmp(b, kRsa, sizeof kRsa) ? szOID_RSA_RSA : ""; };
    const std::string kind = type;
    if (!mac::der(p, end, 0x30, a, ae)) return FALSE;
    const auto make = [&](std::size_t head, std::size_t extra) { *size = DWORD(head + extra); return *static_cast<void**>(out) = std::calloc(1, head + extra + 1); };
    if (kind == X509_PUBLIC_KEY_INFO) {  // 통째로 뒤에 붙여 둔다. 들일 때 다시 읽는다
        if (!mac::der(a, ae, 0x30, b, be)) return FALSE;
        auto* made = static_cast<CERT_PUBLIC_KEY_INFO*>(make(sizeof(CERT_PUBLIC_KEY_INFO), n));
        made->Algorithm.pszObjId = rsaOnly(), made->PublicKey = {n, reinterpret_cast<BYTE*>(made + 1)};
        return std::memcpy(made + 1, in, n), TRUE;
    }
    if (kind == PKCS_PRIVATE_KEY_INFO) {
        if (!mac::der(a, ae, 0x02, b, be) || !mac::der(a, ae, 0x30, b, be)) return FALSE;
        const char* id = rsaOnly();
        if (!mac::der(a, ae, 0x04, b, be)) return FALSE;
        auto* made = static_cast<CRYPT_PRIVATE_KEY_INFO*>(make(sizeof(CRYPT_PRIVATE_KEY_INFO), std::size_t(be - b)));
        made->Algorithm.pszObjId = id, made->PrivateKey = {DWORD(be - b), reinterpret_cast<BYTE*>(made + 1)};
        return std::memcpy(made + 1, b, std::size_t(be - b)), TRUE;
    }
    if (!mac::der(a, ae, 0x02, b, be) || !mac::der(a, ae, 0x02, b, be)) return FALSE;  // PKCS#1: 판, 나눌 수
    while (b < be && !*b) b++;
    int bits = int(be - b) * 8;
    for (int top = b < be ? *b : 0; top && !(top & 0x80); top <<= 1) bits--;
    auto* made = static_cast<BCRYPT_RSAKEY_BLOB*>(make(sizeof(BCRYPT_RSAKEY_BLOB), n));
    made->Magic = BCRYPT_RSAFULLPRIVATE_MAGIC, made->BitLength = ULONG(bits);
    return std::memcpy(made + 1, in, n), TRUE;
}
BOOL CryptImportPublicKeyInfoEx2(DWORD, CERT_PUBLIC_KEY_INFO* info, DWORD, void*, BCRYPT_KEY_HANDLE* out) {
    auto key = mac::publicKey(Bytes(info->PublicKey.pbData, info->PublicKey.pbData + info->PublicKey.cbData));
    return key ? (*out = new Key{std::move(key)}, TRUE) : FALSE;
}

BOOL CryptStringToBinaryA(const char* in, DWORD n, DWORD flags, BYTE* out, DWORD* size, DWORD*, DWORD*) {
    std::string text(in, n ? n : std::strlen(in));
    if ((flags & 0xff) == CRYPT_STRING_BASE64_ANY && text.find("-----BEGIN") != text.npos) {  // PEM 의 머리말과 꼬리말
        const auto from = text.find('\n', text.find("-----BEGIN")), to = text.find("-----END");
        if (from == text.npos || to == text.npos || to < from) return FALSE;
        text = text.substr(from, to - from);
    }
    Bytes made;
    unsigned bits = 0, have = 0, pad = 0;
    std::size_t count = 0;
    for (const char c : text) {
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
        if (c == '=') { pad++, count++; continue; }
        const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0 || pad) return FALSE;
        bits = bits << 6 | unsigned(v), have += 6, count++;
        if (have >= 8) have -= 8, made.push_back(std::uint8_t(bits >> have));
    }
    if (count % 4 || pad > 2 || !count) return FALSE;
    const DWORD room = *size;
    *size = DWORD(made.size());
    if (!out) return TRUE;
    return room >= made.size() && (std::memcpy(out, made.data(), made.size()), true);
}
BOOL CryptBinaryToStringA(const BYTE* in, DWORD n, DWORD, char* out, DWORD* size) {
    static constexpr char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string made;
    for (DWORD i = 0; i < n; i += 3) {
        const unsigned v = unsigned(in[i]) << 16 | (i + 1 < n ? unsigned(in[i + 1]) << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        made += k[v >> 18], made += k[v >> 12 & 63], made += i + 1 < n ? k[v >> 6 & 63] : '=', made += i + 2 < n ? k[v & 63] : '=';
    }
    const DWORD room = *size;
    if (!out) return *size = DWORD(made.size() + 1), TRUE;
    if (room < made.size() + 1) return FALSE;
    return std::memcpy(out, made.c_str(), made.size() + 1), *size = DWORD(made.size()), TRUE;
}

BOOL CryptProtectData(DATA_BLOB* in, const wchar_t*, DATA_BLOB*, void*, void*, DWORD, DATA_BLOB* out) try {
    const Bytes key = chainKey(), nonce = randomBytes(kSealNonce);
    if (key.empty()) return FALSE;
    Bytes all = nonce;
    const Bytes sealed = seal(key, nonce, {in->pbData, in->cbData});
    return all.insert(all.end(), sealed.begin(), sealed.end()), give(all, out);
} catch (const std::exception&) { return FALSE; }
BOOL CryptUnprotectData(DATA_BLOB* in, wchar_t**, DATA_BLOB*, void*, void*, DWORD, DATA_BLOB* out) try {
    const Bytes key = chainKey();
    if (key.empty() || in->cbData < kSealNonce) return FALSE;
    const auto plain = unseal(key, {in->pbData, kSealNonce}, {in->pbData + kSealNonce, in->cbData - kSealNonce});
    return plain && give(*plain, out);
} catch (const std::exception&) { return FALSE; }
