#pragma once
// 구름 (바닐라 CloudRenderer)
#include "camera.h"
#include "render_context.h"

#include <climits>

namespace mc {

class Clouds {
public:
    Clouds(RenderContext& context, const Resources& resources);
    // 렌더패스 밖에서. range 는 청크 단위 (cloudRange 설정)
    void prepare(const Float4& color, bool fancy, float bottomY, int range, double x, double y, double z, std::int64_t gameTime, float partial);
    void draw(gpu::RenderPass& pass, const Mat4& view, const char* oit = nullptr) const;  // oit: 개선된 투명도의 단계. "bounds_only" 는 "depth_bounds" 에서 가까운 쪽과 먼 쪽(RG)만 적는다
    bool inSight(const Camera& camera) const { return quads && camera.sees(-reach, base, -reach, reach, base + 4, reach); }  // prepare 다음에. 카메라의 시야 절두체는 마지막 투영으로

private:
    enum Position { Above, Inside, Below };
    RenderContext& gfx;
    std::vector<std::uint8_t> cells;  // 0 이면 빈 칸, 아니면 0x10 | 북동남서 이웃이 비었는지
    int width = 0, height = 0;
    std::vector<std::int8_t> data;    // 다시 만들 때 쓰는 메모리
    gpu::BufferPtr faces;
    gpu::Slice info;
    int quads = 0, lastX = INT_MIN, lastZ = INT_MIN, lastRange = -1;
    Position lastPosition = Inside;
    bool fancyNow = false;
    float base = 0, reach = 0;  // 카메라에서 본 아랫면의 높이와 가로로 뻗은 거리

    void build(std::vector<std::int8_t>& out, Position position, int cellX, int cellZ, bool fancy, int radius) const;
};

}  // namespace mc
