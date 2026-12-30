#pragma once
// 정품 로그인의 암호 (net.minecraft.util.Crypt, CipherEncoder)와 애드온의 crypto 가 쓰는 것. 윈도우에 들어 있는 CNG 를 쓴다
#include "bytes.h"

#include <memory>
#include <optional>

namespace mc {

Bytes randomBytes(std::size_t n);
struct Data {  // 어딘가에 있는 바이트. 들고 있지는 않는다
    const std::uint8_t* at = nullptr;
    std::size_t size = 0;
    Data() = default;
    Data(const std::uint8_t* p, std::size_t n) : at(p), size(n) {}
    Data(const Bytes& b) : at(b.data()), size(b.size()) {}
};
enum class Digest { Md5, Sha1, Sha256, Sha384, Sha512 };
Bytes digest(Digest kind, Data data);
Bytes hmac(Digest kind, Data key, Data data);
// AES. 열쇠는 16, 24, 32바이트
constexpr std::size_t kSealNonce = 12, kSealTag = 16, kBlockSize = 16;
Bytes seal(Data key, Data nonce, Data data, Data extra = {});                    // GCM: 읽을 수도 고칠 수도 없게 봉한다. 원래 것보다 16바이트(태그) 길다. extra: 숨기지는 않고 고치지만 못하게 할 것
std::optional<Bytes> unseal(Data key, Data nonce, Data data, Data extra = {});   // 열쇠가 다르거나 누가 고쳤으면 없다
Bytes encrypt(Data key, Data vector, Data data);                                 // CBC, PKCS#7 채움 (자바의 AES/CBC/PKCS5Padding)
std::optional<Bytes> decrypt(Data key, Data vector, Data data);
Bytes rsaEncrypt(const Bytes& publicKey, const Bytes& data);  // publicKey: 서버가 준 X.509 그대로. PKCS#1 v1.5
bool rsaVerify(const Bytes& publicKey, Data data, Data signature);  // 그 열쇠의 주인이 서명한 것인가 (자바의 SHA256withRSA)
// 세션 서버에 알리는 값: SHA-1 을 자바 BigInteger.toString(16) 처럼 부호 있는 수로 적는다
std::string loginDigest(const std::string& serverId, const Bytes& secret, const Bytes& publicKey);
std::string signedHex(const std::uint8_t (&sha1)[20]);

class StreamCipher {  // AES/CFB8/NoPadding. 26.3 까지는 열쇠가 곧 첫 벡터
public:
    StreamCipher(const Bytes& key, const Bytes& vector, bool encrypt);
    StreamCipher(const Bytes& secret, bool encrypt) : StreamCipher(secret, secret, encrypt) {}
    ~StreamCipher();
    void apply(std::uint8_t* data, std::size_t n);  // 제자리에서. 이어서 부르면 이어진다

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace mc
