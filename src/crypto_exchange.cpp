#include "crypto_exchange.h"
#include "crypto.h"
#include "random.h"
#include "x25519.h"

#include <algorithm>

namespace mc {
namespace {

Bytes hmac(const Bytes& key, const Bytes& data) { return mc::hmac(Digest::Sha256, key, data); }
constexpr std::uint8_t kX509[]{0x30, 0x2a, 0x30, 0x05, 0x06, 0x03, 0x2b, 0x65, 0x6e, 0x03, 0x21, 0x00};  // X25519 공개 키를 적는 틀. 뒤에 32바이트
Bytes encoded(const Key25519& p) {
    Bytes out(std::begin(kX509), std::end(kX509));
    out.insert(out.end(), p.begin(), p.end());
    return out;
}

}  // namespace

SessionKeys exchangeKeys(const Bytes& secret, const Bytes& serverKey, const std::string& serverId, const std::string& name, int protocol, std::int64_t salt, bool authenticate) {
    if (secret.size() != 32 || serverKey.size() != 44 || !std::equal(std::begin(kX509), std::end(kX509), serverKey.begin())) throw std::runtime_error("서버의 공개 키를 읽을 수 없음");
    Key25519 mine, theirs;
    std::copy(secret.begin(), secret.end(), mine.begin()), std::copy(serverKey.begin() + 12, serverKey.end(), theirs.begin());
    SessionKeys out;
    out.publicKey = encoded(publicKeyOf(mine));
    const Key25519 shared = x25519(mine, theirs);
    if (std::all_of(shared.begin(), shared.end(), [](std::uint8_t b) { return b == 0; })) throw std::runtime_error("서버의 공개 키를 쓸 수 없음");  // 자바도 거절한다

    const Bytes seed = hmac(Writer().i64(salt).i64(3195254534265565831).i64(8302438179253405948).i64(6794457759077931664).data, Bytes(shared.begin(), shared.end()));  // HKDF-SHA256
    const std::string both = "a=" + serverId + ";b=" + name, link = both + ";protocol=" + std::to_string(protocol);  // 서버가 A, 내가 B
    const auto derive = [&](const std::string& what, std::size_t n) {
        Bytes info(what.begin(), what.end());
        info.push_back(1);
        Bytes key = hmac(seed, info);
        return key.resize(n), key;
    };
    out.inbound = derive("a_to_b;" + link, 16), out.outbound = derive("b_to_a;" + link, 16);

    const Bytes proof = hmac(derive("authenticate;" + both, 32), Writer().raw(serverKey.data(), serverKey.size()).u8('+').raw(out.publicKey.data(), out.publicKey.size()).data);
    for (int bit = 0; bit < 200; bit += 5) {  // 앞의 25바이트를 32진수로 (Base32, 0-9A-V)
        const int at = bit / 8, two = proof[std::size_t(at)] << 8 | proof[std::size_t(at) + 1];
        out.digest += "0123456789ABCDEFGHIJKLMNOPQRSTUV"[two >> (11 - bit % 8) & 31];
    }
    const auto text = [](Writer& w, const std::string& s) -> Writer& { return w.raw(reinterpret_cast<const std::uint8_t*>(s.data()), s.size()); };
    Writer all;
    text(all.i32(protocol).u8('+').i64(salt).u8('+').u8(authenticate ? 1 : 2).u8('+'), serverId).u8('+').raw(serverKey.data(), serverKey.size()).u8('+');
    text(all, name).u8('+').raw(out.publicKey.data(), out.publicKey.size());
    out.signature = hmac(derive("verify;" + both, 32), all.data);

    std::uint32_t h = 1;  // Arrays.hashCode(byte[])
    for (const std::uint8_t b : out.signature) h = h * 31 + std::uint32_t(std::int32_t(std::int8_t(b)));
    LegacyRandom random{std::int64_t(std::int32_t(h))};
    for (Bytes* v : {&out.inboundVector, &out.outboundVector})
        for (int i = 0; i < 4; i++) for (std::uint32_t n = std::uint32_t(random.nextInt()), k = 0; k < 4; k++, n >>= 8) v->push_back(std::uint8_t(n));
    return out;
}

}  // namespace mc
