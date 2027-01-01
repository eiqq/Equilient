#pragma once
// 맥의 빌드에서 app/sampler.h 대신 들어간다. 표본 측정은 윈도우에서만 한다
namespace mc { class Sampler { public: explicit Sampler(const char*) {} }; }
inline void heapCensus(const char*) {}
