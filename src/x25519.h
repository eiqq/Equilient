#pragma once
// X25519 (RFC 7748): 공개 키만 주고받아 둘만 아는 값을 만든다. 26.4 부터의 접속(crypto_exchange.h)과 애드온의 crypto 가 쓴다
#include <array>
#include <cstdint>

namespace mc {

using Key25519 = std::array<std::uint8_t, 32>;
Key25519 x25519(const Key25519& secret, const Key25519& publicKey);  // 둘만 아는 값. 모두 0 이면 쓸 수 없는 공개 키다
inline Key25519 publicKeyOf(const Key25519& secret) { return x25519(secret, {9}); }

}  // namespace mc
