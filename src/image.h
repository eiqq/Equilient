#pragma once
// PNG 읽기·쓰기와 zlib 풀기 (stb). 바닐라도 PNG 를 stb_image 로 읽는다.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mc {

struct Image {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba;  // 첫 줄이 맨 위

    static std::optional<Image> decode(const void* png, std::size_t size);  // PNG 가 아니면 빈 값
    static std::optional<Image> load(const std::filesystem::path& path);
    void save(const std::filesystem::path& path) const;
    void flipVertically();
};

// out 의 크기만큼 정확히 풀려야 참
bool inflateZlib(const std::uint8_t* in, std::size_t size, std::vector<std::uint8_t>& out);
bool inflateRaw(const std::uint8_t* in, std::size_t size, std::vector<std::uint8_t>& out);  // zip 안의 것 (머리 없는 deflate)
std::optional<std::size_t> inflateUpTo(const std::uint8_t* in, std::size_t size, std::vector<std::uint8_t>& out, bool zlib);  // 푼 크기. 깨졌거나 out 이 모자라면 없다
std::vector<std::uint8_t> deflateRaw(const std::uint8_t* in, std::size_t size);              // 그 반대
std::vector<std::uint8_t> inflateRaw(const std::uint8_t* in, std::size_t size);             // 풀린 크기를 믿을 수 없을 때. 못 풀면 비었다

}  // namespace mc
