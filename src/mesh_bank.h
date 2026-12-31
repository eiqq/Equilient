#pragma once
// 모델의 면을 그래픽 카드에 한 번만 올려 두고, 프레임마다 행렬만 보내 계산 셰이더로 정점을 편다.
// 펴 놓은 것은 다음 프레임에도 남아 있으므로, 같은 자리에 똑같은 것이 또 들어오면 그대로 쓴다 (서서 보는 동안의 가만히 있는 디스플레이).
// 바닐라는 이 정점을 CPU 로 만든다. 값은 비트까지 같으므로 (MeshInstance::write 와 verify_mesh_bank 로 견준다) 팩의 셰이더는 차이를 볼 수 없다.
#include "features.h"

#include <unordered_map>

namespace mc {

class MeshBank {
public:
    MeshBank(gpu::Device& device, const ShaderCompiler& compiler);
    ~MeshBank();
    MeshBank(const MeshBank&) = delete;

    void begin();
    int add(const MeshInstance& m, int vertexSize = 36);  // 펴 놓을 곳: 이번 프레임의 네 바이트 칸 번호. 이어서 넣은 것은 이어진 자리에 놓인다. 정점 모양은 MeshInstance::write 와 같다
    void run();                                           // 렌더패스 밖에서. 넣은 것을 모두 편다
    gpu::Slice written(int first, std::size_t bytes) const { return {out->handle, VkDeviceSize(first) * 4, bytes}; }  // run 다음에. 정점 버퍼로 쓸 곳

private:
    struct Chunk { std::uint32_t instance, from, count, to; };  // 면 64개까지. count 의 위쪽 절반은 정점 하나의 칸 수
    struct Placed { int at, words, first; };  // at: kept 의 번호. words: 정점 하나의 칸 수
    void expand(std::size_t i);
    gpu::Device& device;
    gpu::ComputePtr program;
    gpu::Arena store;
    const std::uint32_t self;  // 이 저장소의 이름. 0 은 쓰지 않는다
    std::vector<gpu::Arena::Piece> kept;
    std::unordered_map<std::uint32_t, int> where;  // 모델의 id -> kept 의 번호. 모델을 저장소 둘이 함께 쓸 때 (뒤 세션의 움직이는 그림) 쓴다
    std::vector<Placed> placed;            // 넣은 차례대로. 지난 프레임의 것을 그 자리에서 고쳐 간다
    std::vector<std::uint32_t> records;    // 인스턴스마다 32칸. 셰이더의 instances 와 같다
    std::vector<std::uint32_t> sent;       // 그 가운데 이번에 펴야 하는 것
    std::size_t count = 0;
    std::vector<std::vector<Chunk>> chunks;  // 저장소의 장 번호마다
    gpu::BufferPtr out;
    int total = 0;  // 네 바이트 칸
};

}  // namespace mc
