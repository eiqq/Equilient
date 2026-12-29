#pragma once
// 정품 로그인의 암호 (net.minecraft.util.Crypt, CipherEncoder). 윈도우에 들어 있는 CNG 를 쓴다
#include "bytes.h"

#include <memory>

namespace mc {

Bytes randomBytes(std::size_t n);
Bytes rsaEncrypt(const Bytes& publicKey, const Bytes& data);  // publicKey: 서버가 준 X.509 그대로. PKCS#1 v1.5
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
