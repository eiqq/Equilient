#include "image.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>

#pragma warning(push, 0)
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "../third_party/stb/stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../third_party/stb/stb_image_write.h"
#pragma warning(pop)

namespace mc {

std::optional<Image> Image::decode(const void* png, std::size_t size) {
    Image out;
    int channels = 0;
    stbi_uc* p = stbi_load_from_memory(static_cast<const stbi_uc*>(png), int(size), &out.width, &out.height, &channels, 4);
    if (!p) return std::nullopt;
    out.rgba.assign(p, p + std::size_t(out.width) * std::size_t(out.height) * 4);
    stbi_image_free(p);
    return out;
}

std::optional<Image> Image::load(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(in), {}};
    return decode(bytes.data(), bytes.size());
}

void Image::save(const std::filesystem::path& path) const {
    std::ofstream out(path, std::ios::binary);
    if (!out) throw std::runtime_error("그림을 저장할 수 없음: " + path.u8string());
    const int ok = stbi_write_png_to_func([](void* to, void* data, int n) { static_cast<std::ofstream*>(to)->write(static_cast<const char*>(data), n); },
                                         &out, width, height, 4, rgba.data(), width * 4);
    out.close();
    if (!ok || !out) throw std::runtime_error("그림을 저장할 수 없음: " + path.u8string());
}

void Image::flipVertically() {
    const std::ptrdiff_t row = std::ptrdiff_t(width) * 4;
    for (int y = 0; y < height / 2; y++)
        std::swap_ranges(rgba.begin() + y * row, rgba.begin() + (y + 1) * row, rgba.begin() + (height - 1 - y) * row);
}

bool inflateZlib(const std::uint8_t* in, std::size_t size, std::vector<std::uint8_t>& out) {
    return inflateUpTo(in, size, out, true) == out.size();
}
std::optional<std::size_t> inflateUpTo(const std::uint8_t* in, std::size_t size, std::vector<std::uint8_t>& out, bool zlib) {
    const int n = (zlib ? stbi_zlib_decode_buffer : stbi_zlib_decode_noheader_buffer)(reinterpret_cast<char*>(out.data()), int(out.size()), reinterpret_cast<const char*>(in), int(size));
    return n < 0 ? std::nullopt : std::optional(std::size_t(n));
}

std::vector<std::uint8_t> deflateRaw(const std::uint8_t* in, std::size_t size) {
    int length = 0;
    unsigned char* zlib = size <= 0x7fffffff ? stbi_zlib_compress(const_cast<unsigned char*>(in), int(size), &length, 8) : nullptr;
    std::vector<std::uint8_t> out;
    if (zlib && length > 6) out.assign(zlib + 2, zlib + length - 4);  // zlib 의 머리 둘과 꼬리 넷
    return std::free(zlib), out;
}

bool inflateRaw(const std::uint8_t* in, std::size_t size, std::vector<std::uint8_t>& out) {
    return inflateUpTo(in, size, out, false) == out.size();
}

std::vector<std::uint8_t> inflateRaw(const std::uint8_t* in, std::size_t size) {
    int n = 0;
    char* p = stbi_zlib_decode_noheader_malloc(reinterpret_cast<const char*>(in), int(size), &n);
    std::vector<std::uint8_t> out(p, p + (p ? n : 0));
    stbi_image_free(p);
    return out;
}

}  // namespace mc
