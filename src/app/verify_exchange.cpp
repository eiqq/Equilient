// 26.4 부터의 열쇠 나누기: 진짜 클래스가 낸 답과 같은가 (dev/tools/oracle/Exchange.java)
//   verify_exchange build/exchange.tsv
#include "../crypto_exchange.h"

#include <cstdio>
#include <fstream>

using namespace mc;

static Bytes bytes(const std::string& hex) {
    Bytes out;
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) out.push_back(std::uint8_t(std::stoi(hex.substr(i, 2), nullptr, 16)));
    return out;
}

int main(int argc, char** argv) try {
    std::ifstream in(argc > 1 ? argv[1] : "build/exchange.tsv");
    int count = 0, bad = 0;
    for (std::string line; std::getline(in, line); count++) {
        std::vector<std::string> v{""};
        for (const char c : line) if (c == '\t') v.emplace_back(); else if (c != '\r') v.back() += c;
        const SessionKeys k = exchangeKeys(bytes(v.at(0)), bytes(v[1]), v[2], v[3], std::stoi(v[4]), std::stoll(v[5]), v[6] == "1");
        const bool same = k.publicKey == bytes(v[7]) && k.signature == bytes(v[8]) && k.digest == v[9] && k.inbound == bytes(v[10]) && k.inboundVector == bytes(v[11]) && k.outbound == bytes(v[12]) && k.outboundVector == bytes(v.at(13));
        if (!same && !bad++) std::printf("틀림: %d번째 줄\n", count + 1);
    }
    std::printf("%s 열쇠 나누기 %d번 중 틀린 것 %d\n", count && !bad ? "통과:" : "실패:", count, bad);
    return !count || bad;
} catch (const std::exception& e) {
    std::printf("verify_exchange: %s\n", e.what());
    return 1;
}
