// 검사: 캡처에 든 레지스트리와 태그를 읽어 빠진 내용이 없는가.   사용: verify_registries data/registries.tsv <클라이언트 jar> build/capture.bin
#include "../capture.h"
#include "../gen/packet_ids.h"
#include "../registries.h"

#include <cstdio>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using namespace mc;

int wmain(int argc, wchar_t** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc != 4) return std::puts("사용: verify_registries registries.tsv 클라이언트.jar capture.bin"), 2;
    Registries r(argv[1], Pack::open(argv[2]));
    int synced = 0, entries = 0;
    for (const Captured& c : readCapture(argv[3])) {
        if (c.state != State::Configuration) continue;
        if (c.packet.id == packets::configuration_in::REGISTRY_DATA) {
            const std::string name = fullId(Reader(c.packet.body).utf());
            r.readRegistryData(Reader(c.packet.body));
            synced++, entries += r.size(name);
            for (int i = 0; i < r.size(name); i++)
                if (!r.value(name, i) || !*r.value(name, i)) throw std::runtime_error("내용이 빔: " + name + " " + r.name(name, i));
        }
        if (c.packet.id == packets::configuration_in::UPDATE_TAGS) r.readTags(Reader(c.packet.body));
    }
    const int plains = r.id("minecraft:worldgen/biome", "plains"), overworld = r.id("minecraft:dimension_type", "overworld");
    const bool ok = synced > 20 && plains >= 0 && overworld >= 0 && r.value("minecraft:dimension_type", overworld)->i32("height") == 384 &&
                    r.tagged("minecraft:block", "logs", r.id("minecraft:block", "oak_log"));
    std::printf("%s: 서버 레지스트리 %d개, 항목 %d개\n", ok ? "통과" : "실패", synced, entries);
    return ok ? 0 : 1;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 2;
}
