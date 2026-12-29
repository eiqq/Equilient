#pragma once
// 26.4 부터 서버와 열쇠를 나누는 법 (net.minecraft.util.crypto 의 SessionKeyExchange, SessionKeys, StreamCryptoUtils). 26.3 까지는 crypto.h 의 RSA
#include "bytes.h"

namespace mc {

struct SessionKeys {
    Bytes publicKey, signature;           // 서버에 보낼 내 공개 키 (X.509)와 서명 32바이트
    std::string digest;                   // 모장의 세션 서버에 알리는 값
    Bytes inbound, inboundVector, outbound, outboundVector;  // AES 열쇠와 첫 벡터
};
// secret: 내 비밀 열쇠 32바이트. 부를 때마다 새로 뽑은 난수여야 한다
SessionKeys exchangeKeys(const Bytes& secret, const Bytes& serverKey, const std::string& serverId, const std::string& name, int protocol, std::int64_t salt, bool authenticate);

}  // namespace mc
