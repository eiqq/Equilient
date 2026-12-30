#pragma once
#include "gpu.h"

namespace mc::gpu {
// 하나의 파이프라인 묶음을 만드는 동안 스레드들이 공유한다.
class PipelineCache {
    Device& device;
    VkPipelineCache cache{};
public:
    static std::string identity(Device&);
    PipelineCache(Device&,const std::vector<std::uint8_t>& initial);
    ~PipelineCache();
    PipelineCache(const PipelineCache&)=delete;
    PipelinePtr create(const PipelineInfo&, const ShaderFiles&, const ShaderCompiler&, const SpvResult* binary) const;
    std::vector<std::uint8_t> data() const;
    bool restored=false;
};
// 큰 고정 입력은 작업 스레드에서 복사한다. 명령 기록은 그리는 스레드에서만 한다.
BufferPtr stagePixels(Device&,const void* pixels,std::size_t bytes);
void uploadStaged(Device&,const Texture&,const Buffer&);
// 결과와 작업을 장치에서 보관한다. 월드가 바뀌어도 장치를 닫을 때까지 기다릴 필요가 없다.
void buildAsync(Device&,std::shared_ptr<void> result,std::function<void()> job);
}
