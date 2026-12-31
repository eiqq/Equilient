// 검사: GPU 가 편 정점(MeshBank)이 CPU 로 쓴 것(MeshInstance::write)과 비트까지 같은가, 그것이 다시 한 정점씩 쓴 것(QuadWriter)과 같은가.
// 사용: verify_mesh_bank dev/natives/shaderc.dll [인스턴스 수]
#include "../bytes.h"
#include "../entity_models.h"
#include "../mesh_bank.h"
#include "../random.h"

#include <algorithm>
#include <cstdio>
#include <deque>

using namespace mc;

int main(int argc, char** argv) try {
    if (argc < 2) return std::puts("사용: verify_mesh_bank shaderc.dll [인스턴스 수]"), 2;
    const int count = argc > 2 ? std::stoi(argv[2]) : 3000;
    gpu::Device device(true);
    const ShaderCompiler compiler(argv[1]);
    LegacyRandom random(26);
    auto real = [&](float scale) { return (random.nextFloat() * 2 - 1) * scale; };
    std::deque<QuadMesh> meshes;
    std::deque<std::vector<Quad>> quads;
    MeshBank bank(device, compiler);
    for (int m = 0; m < 40; m++) {
        meshes.emplace_back(), quads.emplace_back();
        for (int n = 1 + random.nextInt(m % 3 ? 20 : 700); n-- > 0;) {
            Quad q;
            for (auto& p : q.pos) for (float& v : p) v = random.nextInt(9) ? real(2) : float(random.nextInt(3)) / 2;
            for (auto& p : q.uv) for (float& v : p) v = random.nextFloat();
            q.direction = Direction(random.nextInt(6)), q.tintIndex = random.nextInt(16) - 1, q.lightEmission = random.nextInt(4) ? 0 : random.nextInt(16);
            meshes.back().add(q), quads.back().push_back(q);
        }
    }
    // 저장소 둘이 같은 모델을 번갈아 그린다 (앞 화면과 뒤 세션의 움직이는 그림). 서로의 번호를 읽으면 죽거나 다른 모델이 나온다 (이슈 38)
    std::size_t mixed = 0;
    {
        std::vector<std::unique_ptr<MeshBank>> pair;
        pair.push_back(std::make_unique<MeshBank>(device, compiler)), pair.push_back(std::make_unique<MeshBank>(device, compiler));
        for (int round = 0; round < 6; round++) {
            if (round == 4) pair[1].reset(), pair[1] = std::make_unique<MeshBank>(device, compiler);  // 하나가 없어졌다 새로 생긴다
            const bool second = round % 2 || round == 4;  // 새로 생긴 것을 바로 쓴다: 앞의 것이 적어 둔 번호를 믿으면 안 된다
            MeshBank& b = *pair[second];
            b.begin();
            std::vector<std::uint8_t> cpu;
            int first = -1;
            for (int k = 0; k < 60; k++) {
                MeshInstance m;
                m.mesh = &meshes[std::size_t(second ? (k * 7 + round) % 40 : (39 - k % 40))];
                m.pose.translate(float(k) * .3f, float(round), float(k % 7));
                const std::size_t at = cpu.size();
                cpu.resize(at + m.mesh->bytes());
                m.write(&cpu[at], false);
                if (const int f = b.add(m); first < 0) first = f;
            }
            b.run();
            mixed += device.read(b.written(first, cpu.size())) != cpu;
        }
    }
    std::printf("저장소 둘: %s\n", mixed ? "틀림" : "맞음");
    std::size_t vertices = 0, wrong = 0, wrongWriter = 0;
    for (int round = 0; round < 3; round++) {
        bank.begin();
        std::vector<std::uint8_t> cpu;
        int first = -1;
        const int size = round == 1 ? 20 : round == 2 ? 24 : 36;  // 반짝임, 외곽선, 보통
        for (int k = 0; k < count; k++) {
            const std::size_t which = std::size_t(random.nextInt(int(meshes.size())));
            MeshInstance m;
            m.mesh = &meshes[which];
            m.pose.translate(real(200), real(80), real(200)).rotate(Quat::yxz(real(4), real(4), real(4))).scale(real(5), real(5), real(5)).rotateZ(real(3)).translate(real(1), real(1), real(1));
            const QuadWriter writer(m.pose);
            for (int i = 0; i < 6; i++) m.normals[i] = packNormal(writer.normal(Direction(i)));
            for (auto& t : m.tints) t = std::uint32_t(random.nextInt());
            m.light = random.nextInt(16) << 4 | random.nextInt(16) << 20, m.overlay = random.nextInt(16) | random.nextInt(16) << 16;
            const std::size_t at = cpu.size();
            cpu.resize(at + m.mesh->bytes(size));
            m.write(&cpu[at], false, size);
            std::vector<std::uint8_t> plain;
            for (const Quad& q : quads[which]) writer.quad(plain, q, q.tintIndex >= 0 && q.tintIndex < MeshInstance::kTints ? m.tints[q.tintIndex] : 0xFFFFFFFFu, m.light, m.overlay);
            for (std::size_t i = 0; i < plain.size() / 36; i++) {
                const std::uint8_t *want = &plain[i * 36], *got = &cpu[at + i * std::size_t(size)];
                const std::uint32_t color = (m.tints[0] & 0xFF00FF00u) | (m.tints[0] >> 16 & 255) | (m.tints[0] & 255) << 16;
                if (size == 36) wrongWriter += std::memcmp(want, got, 36) != 0;
                else wrongWriter += std::memcmp(want, got, 12) != 0 || std::memcmp(want + 16, got + 12, 8) != 0 || (size == 24 && std::memcmp(&color, got + 20, 4) != 0);
            }
            if (const int f = bank.add(m, size); first < 0) first = f;
        }
        bank.run();
        const auto gpu = device.read(bank.written(first, cpu.size()));
        for (std::size_t i = 0; i < cpu.size(); i += std::size_t(size), vertices++)
            if (std::memcmp(&cpu[i], &gpu[i], std::size_t(size)) != 0 && wrong++ < 5) {
                float a[3], b[3];
                std::memcpy(a, &cpu[i], 12), std::memcpy(b, &gpu[i], 12);
                std::printf("다름 %zu: CPU %.9g %.9g %.9g / GPU %.9g %.9g %.9g\n", i / std::size_t(size), double(a[0]), double(a[1]), double(a[2]), double(b[0]), double(b[1]), double(b[2]));
            }
    }
    // 이어지는 프레임: 몇 개만 바꾸거나, 가운데서 빼거나 끼우거나, 확 늘리거나 줄여도 펴 놓은 것이 모두 맞는가 (안 바뀐 것은 다시 펴지 않는다)
    {
        struct Shown { MeshInstance m; int size; };
        const auto make = [&] {
            Shown s{};
            s.m.mesh = &meshes[std::size_t(random.nextInt(int(meshes.size())))], s.size = random.nextInt(4) ? 36 : random.nextInt(2) ? 20 : 24;
            s.m.pose.translate(real(200), real(80), real(200)).rotate(Quat::yxz(real(4), real(4), real(4)));
            for (auto& n : s.m.normals) n = std::uint32_t(random.nextInt());
            for (auto& c : s.m.tints) c = std::uint32_t(random.nextInt());
            s.m.light = random.nextInt(16) << 4;
            return s;
        };
        std::vector<Shown> shown;
        for (int k = 0; k < 60; k++) shown.push_back(make());
        for (int frame = 0; frame < 60; frame++) {
            const auto any = [&] { return std::size_t(random.nextInt(int(shown.size()))); };
            switch (frame ? random.nextInt(8) : 0) {
                case 0: break;
                case 1: for (int k = 0; k < 5; k++) shown[any()].m.tints[std::size_t(random.nextInt(12))] ^= 1u << random.nextInt(32); break;  // 틴트 한 비트. 팩이 거기에 투명도를 숨겨 둔다
                case 2: for (int k = 0; k < 5; k++) shown[any()].m.pose.m[12 + random.nextInt(3)] += 0.001f; break;
                case 3: shown[any()].m.light ^= 16; break;
                case 4: if (shown.size() > 8) shown.erase(shown.begin() + std::ptrdiff_t(any())); break;
                case 5: shown.insert(shown.begin() + std::ptrdiff_t(any()), make()); break;
                case 6: for (int k = 0; k < 40; k++) shown.push_back(make()); break;
                case 7: shown.resize(std::max<std::size_t>(8, shown.size() / 2)); break;
            }
            bank.begin();
            std::vector<std::uint8_t> cpu;
            int first = -1;
            for (const Shown& s : shown) {
                const std::size_t at = cpu.size();
                cpu.resize(at + s.m.mesh->bytes(s.size));
                s.m.write(&cpu[at], false, s.size);
                if (const int f = bank.add(s.m, s.size); first < 0) first = f;
            }
            bank.run();
            const auto gpu = device.read(bank.written(first, cpu.size()));
            vertices += cpu.size() / 36;
            if (cpu != gpu) wrong++, std::printf("이어지는 프레임 %d 에서 다름\n", frame);
        }
    }
    // 먼 것부터 늘어놓기: 같은 거리와 0 이 섞여도 stable_sort 와 같은 답인가
    for (int round = 0; round < 60; round++) {
        std::vector<float> distances(std::size_t(random.nextInt(round % 3 ? 3000 : 70) + 1));
        for (float& d : distances) d = random.nextInt(4) ? random.nextFloat() * (random.nextInt(2) ? 5000 : 1) : float(random.nextInt(5));
        std::vector<std::uint32_t> got, want(distances.size());
        for (std::size_t i = 0; i < want.size(); i++) want[i] = std::uint32_t(i);
        std::stable_sort(want.begin(), want.end(), [&](std::uint32_t l, std::uint32_t r) { return distances[l] > distances[r]; });
        farthestFirst(distances, got);
        if (got != want) wrong++, std::printf("먼 것부터 늘어놓은 답이 다름 (%zu개)\n", distances.size());
    }
    // 엔티티 모델: 마디를 나눠 넣은 것(EntityModel::submit)이 한꺼번에 만든 것(EntityModel::render)과 같은가
    const EntityModels models = EntityModels::load("data/entity_models.bin");
    std::size_t bodyVertices = 0, bodyWrong = 0;
    int layers = 0;
    models.each([&](const std::string& name) {
        EntityModel model = models.bake(name);
        for (auto& p : model.parts) p.xRot += real(1), p.yRot += real(1), p.zRot += real(1), p.x += real(4), p.y += real(4), p.z += real(4), p.visible = random.nextInt(8) != 0, p.skipDraw = random.nextInt(12) == 0;
        EntityPose pose;
        pose.translate(real(60), real(30), real(60)).rotateY(real(3)).scale(-1, -1, 1).rotateX(real(3));
        if (random.nextInt(2)) pose.scale(0.7f, 1.3f, 0.9f);
        const int light = random.nextInt(16) << 4 | random.nextInt(16) << 20;
        const std::uint32_t color = std::uint32_t(random.nextInt());
        Bytes plain;
        model.render(plain, pose, light, 3 << 16, color);
        Features::Submit to;
        model.submit(to, {}, pose, light, 3 << 16, color);
        Bytes parts;
        for (const MeshInstance& m : to.instances()) {
            const std::size_t at = parts.size();
            parts.resize(at + m.mesh->bytes());
            m.write(&parts[at], false);
        }
        layers++, bodyVertices += plain.size() / 36;
        if (parts.size() != plain.size()) bodyWrong += plain.size() / 36 + 1;
        else for (std::size_t i = 0; i < plain.size(); i += 36) bodyWrong += std::memcmp(&plain[i], &parts[i], 36) != 0;
    });
    std::printf("엔티티 모델 %d개, 정점 %zu개, 다른 것 %zu개\n", layers, bodyVertices, bodyWrong);
    wrongWriter += bodyWrong;
    const int complaints = device.validationMessages();
    std::printf("%s: 정점 %zu개, GPU 와 다른 것 %zu개, 한 정점씩 쓴 것과 다른 것 %zu개, Vulkan 검증 지적 %d개\n", wrong || wrongWriter || complaints || mixed ? "실패" : "통과", vertices, wrong, wrongWriter, complaints);
    return wrong || wrongWriter || complaints || mixed ? 1 : 0;
} catch (const std::exception& e) {
    return std::printf("오류: %s\n", e.what()), 1;
}
